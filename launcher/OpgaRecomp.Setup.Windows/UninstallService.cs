using System.Diagnostics;
using System.Runtime.InteropServices;
using OpgaRecomp.Setup.Common;

namespace OpgaRecomp.Setup.Windows;

internal static class UninstallService
{
    public static void StartWorker(string installDirectory, bool quiet = false)
    {
        var source = Environment.ProcessPath ?? throw new InvalidOperationException("Cannot locate the uninstaller.");
        var temporary = Path.Combine(Path.GetTempPath(), $"{ProductNames.SetupBaseName}-uninstall-{Guid.NewGuid():N}.exe");
        File.Copy(source, temporary, overwrite: true);
        var info = new ProcessStartInfo
        {
            FileName = temporary,
            UseShellExecute = false,
            CreateNoWindow = true,
            WindowStyle = ProcessWindowStyle.Hidden
        };
        info.ArgumentList.Add("--uninstall-worker");
        info.ArgumentList.Add("--install-dir");
        info.ArgumentList.Add(Path.GetFullPath(installDirectory));
        if (quiet) info.ArgumentList.Add("--quiet");
        _ = Process.Start(info) ?? throw new InvalidOperationException("Could not start the uninstall worker.");
    }

    public static int RunWorker(string installDirectory, bool quiet)
    {
        installDirectory = Path.GetFullPath(installDirectory);
        Thread.Sleep(750);
        TryCleanup("remove shortcuts", quiet, () => ShellIntegration.RemoveShortcuts(installDirectory));

        // A portable installation never registered an uninstall entry, and the single machine-wide
        // key may belong to a normal installation on the same account. Removing it here would
        // uninstall that one from Windows' point of view.
        bool? isPortable = null;
        TryCleanup("determine whether the installation is portable", quiet,
            () => isPortable = PortableRoot.TryFind(installDirectory) is not null);
        if (isPortable == false)
            TryCleanup("remove the Add/Remove Programs entry", quiet,
                ShellIntegration.UnregisterUninstaller);

        var installation = new Installation(installDirectory);
        string? configPath = null;
        // The memory card folders hold the user's saves. They live in the runtime's user-data directory, outside the
        // installation folder (a portable installation keeps them in UserData beside Install), and are never removed.
        string? savesDirectory = null;
        string? userDataDirectory = null;
        TryCleanup("locate the runtime configuration", quiet, () =>
        {
            configPath = RuntimeConfiguration.ResolveConfigPath(installDirectory);
            userDataDirectory = MemoryCardFolder.UserDataDirectory(installDirectory);
            savesDirectory = MemoryCardFolder.SavesDirectory(installDirectory);
        });

        if (configPath is not null)
        {
            // The legacy path covers an installation of the old layout that was never updated.
            foreach (var owned in new[]
                     {
                         InstalledLayout.GameData(installDirectory), InstalledLayout.LegacyGameData(installDirectory)
                     })
                TryCleanup("remove the installed game path from the runtime configuration", quiet,
                    () => RuntimeConfiguration.RemoveDvdRootIfOwned(configPath, owned));
        }

        Exception? lastError = null;
        for (var attempt = 0; attempt < 20; attempt++)
        {
            try
            {
                if (Directory.Exists(installDirectory))
                    DeleteInstallation(installDirectory, userDataDirectory);
                lastError = null;
                break;
            }
            catch (Exception ex)
            {
                lastError = ex;
                Thread.Sleep(250);
            }
        }

        var current = Environment.ProcessPath;
        if (current is not null) MoveFileEx(current, null, MoveFileFlags.DelayUntilReboot);
        if (lastError is not null)
        {
            if (!quiet)
                Console.Error.WriteLine("Uninstall could not remove every file. " + lastError.Message);
            return 1;
        }

        if (!quiet)
            Console.Out.WriteLine(ProductNames.DisplayName + " was removed from this computer. Your settings stay in " +
                                  (configPath is null ? "the user data folder" : Path.GetDirectoryName(configPath)) +
                                  " and your memory card saves in " + (savesDirectory ?? "the memory card folder") +
                                  ".");
        return 0;
    }

    /// <summary>
    /// Deletes <paramref name="installDirectory"/>, except the runtime's user-data directory (settings and the memory
    /// card saves) when the user chose an installation folder that contains it: that subtree and the folders on the
    /// way to it stay, everything else goes. Without that overlap this is a plain recursive delete.
    /// </summary>
    internal static void DeleteInstallation(string installDirectory, string? userDataDirectory) =>
        FileSystemUtilities.DeleteDirectoryExcept(installDirectory, userDataDirectory);

    private static void TryCleanup(string description, bool quiet, Action cleanup)
    {
        try
        {
            cleanup();
        }
        catch (Exception ex)
        {
            if (!quiet)
                Console.Error.WriteLine($"Uninstall could not {description}; continuing. {ex.Message}");
        }
    }

    [Flags]
    private enum MoveFileFlags : uint { DelayUntilReboot = 0x4 }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool MoveFileEx(string existingFileName, string? newFileName, MoveFileFlags flags);
}
