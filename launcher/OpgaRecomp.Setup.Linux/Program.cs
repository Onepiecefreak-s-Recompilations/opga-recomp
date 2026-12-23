using System.Runtime.InteropServices;
using OpgaRecomp.Setup.Common.Disc;

namespace OpgaRecomp.Setup.Linux;

internal static class Program
{
    private static async Task<int> Main(string[] args)
    {
        // Checked anywhere in argv, not just args[0]: AppRun (launcher/build-appimage.sh) and the macOS entry point
        // prepend --workspace <cache> and the bundled tool paths ahead of whatever the caller passed.
        if (args.Contains("-h") || args.Contains("--help")) { PrintUsage(); return 0; }
        if (args.Contains("--version")) { Console.WriteLine(ProductInfo.Version); return 0; }

        using var cts = new CancellationTokenSource();
        // SIGINT/SIGTERM are the portable way for a parent (a shell or a frontend) to cancel this process and the
        // build it spawned.
        using var sigint = PosixSignalRegistration.Create(PosixSignal.SIGINT,
            context => { context.Cancel = true; cts.Cancel(); });
        using var sigterm = PosixSignalRegistration.Create(PosixSignal.SIGTERM,
            context => { context.Cancel = true; cts.Cancel(); });
        return await RunAsync(args, cts);
    }

    private static async Task<int> RunAsync(string[] args, CancellationTokenSource cts)
    {
        // The command word is whichever token isn't part of a --flag/value pair, not strictly args[0].
        var (command, flags) = ParseArgs(args);
        if (command is null)
        {
            // Started with no command: from a terminal (double-clicked AppImage with Terminal=true, or typed without
            // arguments) this is the guided flow; anything else - a script, a pipe - gets the usage text.
            if (IsInteractive) return await GuidedAsync(flags, cts.Token);
            PrintUsage();
            return args.Length == 0 ? 0 : 1;
        }

        var progressJson = flags.ContainsKey("progress-json");
        IInstallReporter reporter = progressJson
            ? new NdjsonInstallReporter(ProductInfo.Version)
            : new ConsoleInstallReporter();

        try
        {
            switch (command)
            {
                case "install":
                    await InstallAsync(flags, reporter, cts.Token);
                    break;
                case "uninstall":
                    Uninstall();
                    break;
                case "launch":
                    return Launch();
                case "check-products":
                    CheckProducts();
                    break;
                case "make-icon":
                    MakeIcon(flags);
                    break;
                case "disc-info":
                    // The lines macos/extract-disc.command reads, in the format of `nodtool info`.
                    var info = DiscImage.ReadInfo(Path.GetFullPath(
                        NonEmpty(flags, "game") ?? throw new ArgumentException("disc-info requires --game IMAGE.")));
                    Console.WriteLine($"Title: {info.Title}");
                    Console.WriteLine($"Game ID: {info.GameId}");
                    Console.WriteLine($"Disc {info.DiscNumber + 1}, Revision {info.Revision}");
                    return 0;
                case "extract-disc":
                    DiscImage.Extract(
                        Path.GetFullPath(NonEmpty(flags, "game") ?? throw new ArgumentException("extract-disc requires --game IMAGE.")),
                        NonEmpty(flags, "out") ?? throw new ArgumentException("extract-disc requires --out DIR."),
                        cancellationToken: cts.Token);
                    break;
                case "unpack-payload":
                    PayloadBundle.Extract(
                        NonEmpty(flags, "payload") ?? throw new ArgumentException("unpack-payload requires --payload FILE."),
                        NonEmpty(flags, "into") ?? throw new ArgumentException("unpack-payload requires --into DIR."));
                    break;
                default:
                    Console.Error.WriteLine($"Unknown command: {command}");
                    PrintUsage();
                    return 1;
            }
            (reporter as NdjsonInstallReporter)?.Success(InstallDirectory(flags));
            return 0;
        }
        catch (OperationCanceledException)
        {
            Console.Error.WriteLine("Cancelled.");
            (reporter as NdjsonInstallReporter)?.Failure("cancelled");
            return 130;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"error: {ex.Message}");
            (reporter as NdjsonInstallReporter)?.Failure(ex.Message);
            return 1;
        }
    }

    private static async Task InstallAsync(Dictionary<string, string?> flags, IInstallReporter reporter,
        CancellationToken token)
    {
        // local-build.sh falls back to an x86-64-v2 build when this CPU lacks v3.
        HostCpuRequirement.EnsureSupported(X86CpuProfile.V2);

        var workspace = flags.GetValueOrDefault("workspace") ?? WorkspaceLocator.FindFrom(AppContext.BaseDirectory);
        workspace = Path.GetFullPath(workspace);
        var releases = ProjectManifest.LoadAll(workspace);
        var assetsDir = Path.Combine(workspace, "Assets");
        var installDir = InstallDirectory(flags);

        reporter.Progress(InstallStages.Validate, "Checking prerequisites", 1);
        if (NonEmpty(flags, "game") is { } isoPath)
        {
            await DiscTool.ValidateAndExtractAsync(Path.GetFullPath(isoPath), releases, assetsDir,
                reporter, token);
        }
        else
        {
            if (!File.Exists(Path.Combine(assetsDir, "main.dol")))
            {
                throw new InvalidOperationException(
                    "No --game disc image was given and no extracted disc is present in the workspace yet. " +
                    $"Pass --game <path to your {ProductNames.GameTitle} (NTSC-U, {ProductNames.GameId}) disc image>.");
            }
            DiscTool.SelectExtracted(releases, assetsDir);
        }

        var dataDir = Path.Combine(assetsDir, "DATA");
        var iconDir = Path.Combine(workspace, "build", "icon");
        reporter.Progress(InstallStages.Validate, "Creating the game icon from the disc banner (opening.bnr)", 7);
        ProductIcon.Generate(dataDir, iconDir);

        var sysroot = flags.GetValueOrDefault("sysroot");
        // --sysroot given as a bare flag (ParseArgs stores null) must carry a path; omitting it entirely is fine.
        if (flags.ContainsKey("sysroot") && string.IsNullOrWhiteSpace(sysroot))
            throw new ArgumentException("--sysroot requires a non-empty directory path.");

        var tools = new BuildTools(
            NonEmpty(flags, "translator-bin"), NonEmpty(flags, "cc"), NonEmpty(flags, "cxx"),
            NonEmpty(flags, "fuse-ld"), NonEmpty(flags, "cmake"), NonEmpty(flags, "ninja"),
            NonEmpty(flags, "native-prebuilt-dir"), sysroot);
        await BuildRunner.RunAsync(workspace, installDir, iconDir, flags.ContainsKey("force-clean-build"), tools,
            reporter, token);

        reporter.Progress(InstallStages.Shortcuts, "Creating shortcuts", 98);
        var exeName = ExecutableRelativePath;
        var exePath = Path.Combine(installDir, exeName);
        if (!File.Exists(exePath))
            throw new InvalidDataException($"The build finished without producing {exePath}.");

        var state = JsonState.TryRead<InstallState>(StatePath, StateJsonContext.Default) ?? new InstallState();
        state.Workspace = workspace;
        state.Game = new ProductInstallRecord
        {
            InstallDirectory = installDir,
            ExecutableName = exeName,
            DolSha256 = DiscTool.Sha256Of(Path.Combine(assetsDir, "main.dol")),
            BuiltUtc = DateTime.UtcNow.ToString("O"),
            SetupVersion = ProductInfo.Version,
        };
        var installedIcon = Path.Combine(installDir, ProductIcon.BaseName + ".png");
        DesktopEntry.Create(exePath, File.Exists(installedIcon) ? installedIcon : null);
        JsonState.Write(StatePath, state, StateJsonContext.Default);

        // The runtime reads the game files from dvd_root at every launch, not just at translation time.
        RuntimeConfiguration.SetDvdRoot(RuntimeConfiguration.ResolveConfigPath(installDir), dataDir);
        // The keyboard / mouse button prompts and the Cheats pause-menu item, unless the player turned them off.
        RuntimeConfiguration.EnsureFeatureDefaults(RuntimeConfiguration.ResolveConfigPath(installDir));

        reporter.Progress(InstallStages.Shortcuts, "Install complete", 99);
    }

    private static void Uninstall()
    {
        var state = JsonState.TryRead<InstallState>(StatePath, StateJsonContext.Default);
        if (state?.Game is { } record)
        {
            // Keeps the runtime's user data (Config.toml, the memory-card saves) if it sits inside the install folder.
            if (Directory.Exists(record.InstallDirectory))
                FileSystemUtilities.DeleteDirectoryExcept(record.InstallDirectory, UserDataDirectory);
            Console.WriteLine($"Removed the game from {record.InstallDirectory}");
            if (!string.IsNullOrEmpty(state.Workspace))
            {
                RuntimeConfiguration.RemoveDvdRootIfOwned(
                    RuntimeConfiguration.ResolveConfigPath(record.InstallDirectory),
                    Path.Combine(state.Workspace, "Assets", "DATA"));
            }
            state.Game = null;
            JsonState.Write(StatePath, state, StateJsonContext.Default);
        }
        else
        {
            Console.WriteLine("Nothing is installed.");
        }
        DesktopEntry.Remove();
        // The memory card (saves), Config.toml and the build workspace stay: they belong to the user, not to one build.
        Console.WriteLine($"Your settings in {UserDataDirectory} and your memory card saves in {MemoryCardDirectory} were kept.");
    }

    private static int Launch()
    {
        var record = JsonState.TryRead<InstallState>(StatePath, StateJsonContext.Default)?.Game;
        if (record is null)
        {
            Console.Error.WriteLine("The game is not installed. Run 'install --game <disc image>' first.");
            return 1;
        }
        var exePath = Path.Combine(record.InstallDirectory, record.ExecutableName);
        if (!File.Exists(exePath))
        {
            Console.Error.WriteLine($"The installed executable is missing: {exePath}. Run 'install' again.");
            return 1;
        }
        var startInfo = new System.Diagnostics.ProcessStartInfo(exePath)
        {
            WorkingDirectory = Path.GetDirectoryName(exePath)!,
            UseShellExecute = false,
        };
        using var process = System.Diagnostics.Process.Start(startInfo);
        process?.WaitForExit();
        return process?.ExitCode ?? 1;
    }

    private enum ProductStatus { Absent, Missing, Stale, Current }

    private static (ProductStatus Status, string Detail) InspectProduct()
    {
        var state = JsonState.TryRead<InstallState>(StatePath, StateJsonContext.Default);
        if (state?.Game is not { } record) return (ProductStatus.Absent, "not installed");
        if (!File.Exists(Path.Combine(record.InstallDirectory, record.ExecutableName)))
            return (ProductStatus.Missing, "the installed executable is missing");
        var dol = Path.Combine(state.Workspace, "Assets", "main.dol");
        if (!File.Exists(dol) || DiscTool.Sha256Of(dol) != record.DolSha256)
            return (ProductStatus.Stale, "the extracted game changed since the last build");
        if (record.SetupVersion != ProductInfo.Version)
            return (ProductStatus.Stale, $"built by setup {record.SetupVersion}, this is {ProductInfo.Version}");
        return (ProductStatus.Current, "current");
    }

    private static void CheckProducts()
    {
        var (status, detail) = InspectProduct();
        var record = JsonState.TryRead<InstallState>(StatePath, StateJsonContext.Default)?.Game;
        Console.WriteLine(status == ProductStatus.Absent
            ? "Nothing installed."
            : $"game  {status.ToString().ToLowerInvariant(),-8} {detail}  {record?.InstallDirectory}");
    }

    private static void MakeIcon(Dictionary<string, string?> flags)
    {
        var dataRoot = NonEmpty(flags, "data-root") ?? throw new ArgumentException("make-icon requires --data-root DIR.");
        var output = NonEmpty(flags, "out") ?? throw new ArgumentException("make-icon requires --out DIR.");
        Console.WriteLine(ProductIcon.Generate(dataRoot, output));
    }

    /// <summary>
    /// No-argument start from a terminal: launch straight away when the installed game is current, otherwise ask for
    /// the disc image, install or update, then offer to launch.
    /// </summary>
    private static async Task<int> GuidedAsync(Dictionary<string, string?> flags, CancellationToken token)
    {
        Console.WriteLine($"{ProductNames.DisplayName} setup {ProductInfo.Version}");
        var (status, detail) = InspectProduct();
        if (status == ProductStatus.Current)
        {
            Console.WriteLine("The game is installed and current. Starting it...");
            return Launch();
        }
        if (status != ProductStatus.Absent) Console.WriteLine($"The installed game needs an update: {detail}.");

        var workspace = flags.GetValueOrDefault("workspace") ?? WorkspaceLocator.FindFrom(AppContext.BaseDirectory);
        var haveExtraction = File.Exists(Path.Combine(workspace, "Assets", "main.dol"));
        Console.WriteLine();
        Console.WriteLine($"This builds {ProductNames.GameTitle} from your own disc image (NTSC-U, {ProductNames.GameId}).");
        Console.WriteLine("GameCube disc images in ISO (GCM), RVZ, WIA, GCZ or CISO format are accepted. The first build takes a while.");
        while (true)
        {
            var prompt = haveExtraction
                ? "Disc image path (Enter to reuse the disc already extracted): "
                : "Disc image path: ";
            var game = ReadPath(prompt);
            if (game is null && haveExtraction) break;
            if (game is not null && File.Exists(game)) { flags["game"] = game; break; }
            Console.WriteLine(game is null ? "A disc image is required." : $"No file at {game}.");
        }

        var reporter = new ConsoleInstallReporter();
        try
        {
            await InstallAsync(flags, reporter, token);
        }
        catch (OperationCanceledException)
        {
            Console.Error.WriteLine("Cancelled.");
            return 130;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"error: {ex.Message}");
            WaitForEnter();
            return 1;
        }

        Console.WriteLine();
        Console.Write("Installation complete. Start the game now? [Y/n] ");
        var answer = Console.ReadLine()?.Trim();
        return string.IsNullOrEmpty(answer) || answer.StartsWith('y') || answer.StartsWith('Y') ? Launch() : 0;
    }

    /// <summary>
    /// Reads a path typed or dropped into the terminal: surrounding quotes and backslash-escaped spaces (what terminals
    /// insert for a dropped file) are removed and a leading ~ is expanded. Empty input returns null.
    /// </summary>
    private static string? ReadPath(string prompt)
    {
        Console.Write(prompt);
        var text = Console.ReadLine()?.Trim();
        if (string.IsNullOrEmpty(text)) return null;
        if (text.Length >= 2 && (text[0] == '\'' || text[0] == '"') && text[^1] == text[0])
            text = text[1..^1];
        else
            text = text.Replace("\\ ", " ");
        if (text == "~" || text.StartsWith("~/", StringComparison.Ordinal))
            text = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile) + text[1..];
        return Path.GetFullPath(text);
    }

    private static void WaitForEnter()
    {
        Console.Write("Press Enter to close.");
        Console.ReadLine();
    }

    private static bool IsInteractive => !Console.IsInputRedirected && !Console.IsOutputRedirected;

    private static string? NonEmpty(Dictionary<string, string?> flags, string name) =>
        flags.GetValueOrDefault(name) is { Length: > 0 } value ? value : null;

    /// <summary>The runtime's per-user directory (Config.toml, Logs, Cache and the memory card); this tool keeps its state there too.</summary>
    public static string UserDataDirectory => RuntimeConfiguration.UserDataDirectory(null);

    /// <summary>Where the saves are: the GCI folder of memory card slot A (one .gci file per save) in <see cref="UserDataDirectory"/>.</summary>
    public static string MemoryCardDirectory => RuntimeConfiguration.MemoryCardDirectory(null);

    private static string StatePath => Path.Combine(UserDataDirectory, "install-state.json");

    private static string InstallDirectory(Dictionary<string, string?> flags) =>
        Path.GetFullPath(NonEmpty(flags, "install-dir") ?? Path.Combine(UserDataDirectory, "Install", "Game"));

    /// <summary>The game binary relative to the install directory; macOS builds an .app bundle (publish-app.command).</summary>
    private static string ExecutableRelativePath => OperatingSystem.IsMacOS()
        ? Path.Combine(ProductNames.FileSystemName + ".app", "Contents", "MacOS", ProductNames.GameExecutableBaseName)
        : ProductNames.GameExecutableBaseName;

    /// <summary>
    /// A single pass that finds both the command word and every --flag[=value] pair, regardless of order. The first
    /// token that is neither a --flag nor a value consumed by the preceding --flag is the command.
    /// </summary>
    private static (string? Command, Dictionary<string, string?> Flags) ParseArgs(string[] args)
    {
        string? command = null;
        var flags = new Dictionary<string, string?>();
        for (var i = 0; i < args.Length; i++)
        {
            var arg = args[i];
            if (arg.StartsWith("--", StringComparison.Ordinal))
            {
                var name = arg[2..];
                if (i + 1 < args.Length && !args[i + 1].StartsWith("--", StringComparison.Ordinal))
                    flags[name] = args[++i];
                else
                    flags[name] = null; // boolean flag
            }
            else if (command is null)
            {
                command = arg;
            }
        }
        return (command, flags);
    }

    private static void PrintUsage()
    {
        Console.WriteLine($"""
        {ProductNames.DisplayName} setup {ProductInfo.Version}

        Usage: {ProductNames.SetupBaseName} <command> [options]
               {ProductNames.SetupBaseName}            (from a terminal: guided install, or start the game when current)

          install [--game DISC_IMAGE] [--install-dir DIR] [--force-clean-build]
                  [--translator-bin PATH] [--cc PATH] [--cxx PATH]
                  [--fuse-ld NAME_OR_PATH] [--cmake PATH] [--ninja PATH] [--native-prebuilt-dir DIR]
                  [--sysroot PATH] [--progress-json] [--workspace DIR]
                Verify and extract your own {ProductNames.GameId} GameCube disc image, translate and compile
                the game locally, and install it.
          uninstall        Remove the installed game and its menu entry (memory card saves and settings are kept)
          launch           Start the installed game
          check-products   Report whether the installed game is current
          make-icon --data-root DIR --out DIR    Write the product icon from an extracted disc's DATA root
          disc-info --game IMAGE                 Print the disc's title, game ID and revision
          extract-disc --game IMAGE --out DIR    Extract a GameCube disc image into DIR (sys/ and files/)
          unpack-payload --payload FILE --into DIR
                           Unpack a setup payload (.tar.xz) into a new or empty directory (used by the AppImage)
          --version
        """);
    }
}
