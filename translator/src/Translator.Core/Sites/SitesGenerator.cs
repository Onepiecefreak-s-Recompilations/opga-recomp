using System.Text.RegularExpressions;
using Translator.Core.Analysis;
using Translator.Core.Loading;

namespace Translator.Core.Sites;

/// <summary>Where <see cref="SitesGenerator"/> reads from.</summary>
/// <param name="NativeSourceDirectory">The runtime sources the regex scan reads (<c>runtime/src</c>).</param>
/// <param name="FunctionMapPath">The project's <c>MAP.txt</c>: the names of the sites.</param>
/// <param name="VaultDirectory">The game's vault; a wrap row cites the page that names its address most.</param>
public sealed record SitesGeneratorOptions(string NativeSourceDirectory, string FunctionMapPath, string? VaultDirectory);

/// <summary>One field in which a row of <c>sites.toml</c> differs from the row the macros give.</summary>
public sealed record SiteFieldDifference(SiteRow Row, SiteRow Scanned, IReadOnlyList<string> Fields);

/// <summary>
/// <c>sites.toml</c> against the rows the registration macros give (<see cref="SitesGenerator.Diff"/>):
/// <see cref="Missing"/> rows the macros declare and the file lacks, <see cref="Extra"/> rows the file has and no
/// macro declares (a <c>provider = "hub"</c> row is expected there and counted in <see cref="Hub"/>), and the fields
/// of common rows that differ (hand-written fields such as <c>signature</c>, <c>users</c> or <c>vault</c> may).
/// </summary>
public sealed record SitesDiff(
    IReadOnlyList<SiteRow> Missing,
    IReadOnlyList<SiteRow> Extra,
    IReadOnlyList<SiteFieldDifference> Changed,
    int Hub)
{
    public bool RowsAgree => Missing.Count == 0 && Extra.Count == 0;
}

/// <summary>
/// The rows today's registration macros give (mod system phase 0, step 2: they wrote the initial <c>sites.toml</c>).
/// Since step 5 <c>sites.toml</c> also holds hand-written rows (<c>provider = "hub"</c>), so <c>emit-sites</c> no longer
/// writes the file: it compares it with these rows (<see cref="Diff"/>) and, asked to, adds the missing ones
/// (<see cref="Merge"/>), never changing or removing a row. Temporary: it goes with the macros (phase 0 step 11).
/// </summary>
public static partial class SitesGenerator
{
    /// <summary>
    /// The game-module files: their registrations wrap game functions (<c>kind = "wrap"</c>, the guest body stays),
    /// docs/mod-system-design.md 17.2 with correction B1 of docs/mod-system-phase0.md (sound mode wraps its base).
    /// Every other registration is an SDK replacement (<c>kind = "platform"</c>).
    /// </summary>
    public static readonly IReadOnlyDictionary<string, string> WrapSourceUsers = new Dictionary<string, string>(StringComparer.Ordinal)
    {
        ["hle/opga/menu_pictures.cpp"] = "runtime:menu-pictures",
        ["hle/opga/stream_stop.cpp"] = "runtime:stream-stop",
        ["hle/opga/sound_mode.cpp"] = "runtime:sound-mode",
        ["hle/opga/heap_watch.cpp"] = "runtime:heap-watch",
        ["hle/opga/cheats_menu.cpp"] = "bundled:cheats-menu",
        ["hle/opga/mouse_menus.cpp"] = "bundled:mouse-menus",
        ["hle/opga/adventure_save.cpp"] = "bundled:adventure-autosave",
        ["hle/opga/quick_start.cpp"] = "bundled:quick-start",
        ["hle/opga/credits.cpp"] = "bundled:credits-skip",
        ["hle/opga/model_outline.cpp"] = "bundled:model-outline",
    };

    /// <summary>
    /// The header through which other modules' wrappers call into adventure_save.cpp; every address it names is
    /// also a site of <c>bundled:adventure-autosave</c>.
    /// </summary>
    public const string SharedHooksHeader = "hle/opga/adventure_save_hooks.h";

    /// <summary>
    /// Sites whose provider runs on the pack job thread. Vault: references/fsm ("Unpack job and thread": the job
    /// thread calls <c>handler[type]</c>) and entities/main-dol-layout (<c>801B0F30</c> is the type 0x2A handler of
    /// KSBattleMenu, set with <c>80252638</c>).
    /// </summary>
    public static readonly IReadOnlySet<uint> JobThreadSites = new HashSet<uint> { 0x801B0F30 };

    public const string PlatformVaultPage = "entities/main-dol-layout";

    public static readonly string[] Header =
    [
        "Hook sites of One Piece Grand Adventure (GOQEAF): every address where host code meets a guest function",
        "(docs/mod-system-design.md 9.1, row schema docs/mod-system-phase0.md section C).",
        "",
        "Phase 0: the translator reads this file and cross-checks it against the runtime's registration macros",
        "(OPGA_PLATFORM and the old ones), so a change to one needs the other (tools/check-sites.mjs). A wrap row with",
        "provider = \"hub\" has no macro: the Hook Hub binds it at run time (HookHub::AttachRuntime or BindSite in its",
        "source). `translator emit-sites` compares",
        "this file with what the macros declare and, with --merge, adds missing rows; it never rewrites the file.",
        "kind: platform = SDK replacement (base = true keeps the translated body for its provider), wrap = game function",
        "whose body stays. effects: \"full\" = complete guest context, or the register contract of a typed provider.",
    ];

    private const string MacroPattern =
        @"(?<![A-Za-z_])(?:PPC_NATIVE_OVERRIDE(?:_VOID)?|REGISTER_NATIVE_(?:FUNCTION(?:_AS)?|WRAPPER_AS|REPLACEMENT_AS)|OPGA_PLATFORM(?:_BASE)?)\(\s*(?:0x)?(?<address>[0-9A-Fa-f]{8})(?:\s*/\*mkw:(?<mkw>[0-9A-Fa-f]{8})\*/)?\s*,";

    [GeneratedRegex(MacroPattern, RegexOptions.CultureInvariant)]
    private static partial Regex MarkedRegistrationPattern();

    [GeneratedRegex(@"\b(?<address>8[0-9A-Fa-f]{7})\b", RegexOptions.CultureInvariant)]
    private static partial Regex AddressPattern();

    public static SitesManifest Generate(SitesGeneratorOptions options)
    {
        var sourceRoot = Path.GetFullPath(options.NativeSourceDirectory);
        if (!Directory.Exists(sourceRoot))
            throw new DirectoryNotFoundException(sourceRoot);
        var index = RuntimeNativeIndexBuilder.Build(sourceRoot);
        var map = FunctionMap.Load(options.FunctionMapPath);
        var stripped = NativeSourceParsing.ReadDirectory(sourceRoot)
            .ToDictionary(static file => file.RelativePath, static file => file.Content, StringComparer.Ordinal);
        var markers = ReadMkwMarkers(sourceRoot);
        var sharedUsers = ReadSharedHookAddresses(sourceRoot);
        var vault = options.VaultDirectory is { } directory && Directory.Exists(directory)
            ? VaultIndex.Load(directory)
            : null;

        var errors = new List<string>();
        foreach (var group in index.Registrations.GroupBy(static registration => registration.Address).Where(static group => group.Count() > 1))
        {
            errors.Add($"0x{group.Key:X8} is registered {group.Count()} times: " +
                string.Join(", ", group.Select(static registration => $"{registration.SourceFile} {registration.Symbol}")));
        }
        var effects = index.Effects.ToDictionary(static entry => entry.Address);

        var rows = new List<SiteRow>();
        foreach (var registration in index.Registrations.DistinctBy(static registration => registration.Address))
        {
            var where = $"0x{registration.Address:X8} ({registration.SourceFile} {registration.Symbol})";
            if (registration.IsTranslatedOverride)
            {
                errors.Add($"{where}: REGISTER_TRANSLATED_FUNCTION has no sites.toml form");
                continue;
            }
            if (!effects.TryGetValue(registration.Address, out var effect))
            {
                errors.Add($"{where}: no register effects in the native index");
                continue;
            }
            if (!SitesManifest.IsDeclarable(effect.Contract))
            {
                errors.Add($"{where}: its effect contract uses fields sites.toml cannot declare");
                continue;
            }

            var isWrap = WrapSourceUsers.TryGetValue(registration.SourceFile, out var owner);
            if (isWrap && registration.ExcludesBaseTranslation)
            {
                errors.Add($"{where}: a game-module registration that drops the guest body is not a wrap");
                continue;
            }
            var kind = isWrap ? SiteKind.Wrap : SiteKind.Platform;
            var users = new SortedSet<string>(StringComparer.Ordinal);
            if (owner is not null)
                users.Add(owner);
            if (isWrap && sharedUsers.Contains(registration.Address))
                users.Add(WrapSourceUsers["hle/opga/adventure_save.cpp"]);

            rows.Add(new SiteRow(
                registration.Address,
                SiteNames.FromMap(kind, registration.Address, map.NameOf(registration.Address)),
                kind,
                registration.Symbol,
                registration.SourceFile,
                stripped.TryGetValue(registration.SourceFile, out var source)
                    ? DeriveSignature(source, registration.Address, registration.Symbol)
                    : "raw",
                SiteEffects.FromContract(effect.Contract, effect.IsPrecise),
                Base: kind == SiteKind.Platform && !registration.ExcludesBaseTranslation,
                Mkw: markers.TryGetValue(registration.Address, out var mkw) ? mkw : null,
                Thread: JobThreadSites.Contains(registration.Address) ? SiteThread.Job : SiteThread.Game,
                Users: users.ToArray(),
                Vault: kind == SiteKind.Platform ? PlatformVaultPage : vault?.BestPage(registration.Address) ?? PlatformVaultPage));
        }

        foreach (var group in rows.GroupBy(static row => row.Name, StringComparer.Ordinal).Where(static group => group.Count() > 1))
        {
            // Two functions with one MAP name: the address keeps each name unique.
            foreach (var row in group)
                rows[rows.IndexOf(row)] = row with { Name = $"{row.Name}@{row.Address:X8}" };
        }

        if (errors.Count > 0)
            throw new InvalidDataException("emit-sites: " + string.Join(Environment.NewLine + "  ", errors));
        // Through the parser once, so what is written is what the translator reads.
        var manifest = new SitesManifest(SitesManifest.CurrentSchema, rows.OrderBy(static row => row.Address).ToArray());
        return SitesManifest.Parse(manifest.Serialize(Header), "emit-sites");
    }

    /// <summary>
    /// <paramref name="current"/> (the file) against <paramref name="scanned"/> (<see cref="Generate"/>): rows by
    /// address. Never fails on hand-written fields; <see cref="SitesDiff.RowsAgree"/> says whether the rows match.
    /// </summary>
    public static SitesDiff Diff(SitesManifest current, SitesManifest scanned)
    {
        var have = current.Sites.ToDictionary(static site => site.Address);
        var want = scanned.Sites.ToDictionary(static site => site.Address);
        var missing = scanned.Sites.Where(site => !have.ContainsKey(site.Address)).OrderBy(static site => site.Address).ToArray();
        var extra = current.Sites.Where(site => !want.ContainsKey(site.Address) && !site.IsHub)
            .OrderBy(static site => site.Address).ToArray();
        var hub = current.Sites.Count(site => !want.ContainsKey(site.Address) && site.IsHub);
        var changed = new List<SiteFieldDifference>();
        foreach (var site in current.Sites.OrderBy(static site => site.Address))
        {
            if (!want.TryGetValue(site.Address, out var other))
                continue;
            var fields = new List<string>();
            void Compare(string field, bool equal)
            {
                if (!equal)
                    fields.Add(field);
            }
            Compare("name", site.Name == other.Name);
            Compare("kind", site.Kind == other.Kind);
            Compare("provider", site.Provider == other.Provider);
            Compare("source", site.Source == other.Source);
            Compare("signature", site.Signature == other.Signature);
            Compare("effects", site.Effects.Equals(other.Effects));
            Compare("base", site.Base == other.Base);
            Compare("mkw", site.Mkw == other.Mkw);
            Compare("thread", site.Thread == other.Thread);
            Compare("users", site.Users.SequenceEqual(other.Users));
            Compare("vault", site.Vault == other.Vault);
            if (fields.Count > 0)
                changed.Add(new SiteFieldDifference(site, other, fields));
        }
        return new SitesDiff(missing, extra, changed, hub);
    }

    /// <summary>
    /// <paramref name="text"/> (the file) with <paramref name="rows"/> added, each before the first row of a higher
    /// address (or at the end), in the canonical row form. Every other byte of the file stays as it is.
    /// </summary>
    public static string Merge(string text, SitesManifest current, IReadOnlyList<SiteRow> rows)
    {
        var newline = text.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : "\n";
        var lines = text.Replace("\r\n", "\n", StringComparison.Ordinal).Split('\n').ToList();
        var trailingNewline = lines.Count > 0 && lines[^1].Length == 0;
        if (trailingNewline)
            lines.RemoveAt(lines.Count - 1);
        var headers = current.Sites.OrderBy(static site => site.Address)
            .Select(static site => (site.Address, Index: site.Line - 1)).ToArray();
        // From the highest insertion point down, so earlier line indexes stay valid.
        foreach (var row in rows.OrderByDescending(static row => row.Address))
        {
            var block = RowText(row).Split('\n').ToList();
            var next = headers.FirstOrDefault(header => header.Address > row.Address);
            if (next.Address != 0)
            {
                block.Add(string.Empty);
                lines.InsertRange(next.Index, block);
            }
            else
            {
                if (lines.Count > 0 && lines[^1].Length != 0)
                    lines.Add(string.Empty);
                lines.AddRange(block);
            }
        }
        return string.Join(newline, lines) + (trailingNewline || lines.Count > 0 ? newline : string.Empty);
    }

    /// <summary>One row in the canonical form of <see cref="SitesManifest.Serialize"/>, from <c>[[site]]</c> on.</summary>
    public static string RowText(SiteRow row)
    {
        var text = new SitesManifest(SitesManifest.CurrentSchema, [row]).Serialize();
        return text[(text.IndexOf("[[site]]", StringComparison.Ordinal))..].TrimEnd('\n');
    }

    /// <summary>
    /// The signature of a registration as its C++ declares it: <c>"raw"</c> for a provider that takes the guest
    /// context (<c>CpuContext*</c>), else the typed prototype in the short type names of section C.
    /// </summary>
    internal static string DeriveSignature(string strippedSource, uint address, string symbol)
    {
        string? returnType = null;
        string? arguments = null;
        foreach (Match match in GeneratedMarkers.NativeOverrideSignaturePattern().Matches(strippedSource))
        {
            if (GuestTargetParser.ParseHexAddress(match.Groups["address"].Value) != address ||
                match.Groups["symbol"].Value != symbol)
                continue;
            if (RuntimeNativeGuestEffectAnalyzer.TryParseStubTail(
                    match.Groups["tail"].Value, match.Groups["void"].Success, out var stubReturn, out var stubArguments))
            {
                returnType = stubReturn;
                arguments = stubArguments;
            }
            break;
        }
        if (arguments is null &&
            RuntimeNativeGuestEffectAnalyzer.TryExtractFunction(strippedSource, symbol, out var definition))
        {
            returnType = definition.ReturnRepresentation;
            arguments = definition.Arguments;
        }
        if (arguments is null || returnType is null || arguments.Contains("CpuContext", StringComparison.Ordinal))
            return "raw";
        // The definition pattern may start on an earlier line (a stripped #include "..." before extern "C").
        returnType = returnType.Split('\n')[^1];

        var parameters = NativeSourceParsing.SplitArguments(arguments)
            .Select(static argument => Regex.Replace(argument.Trim(), @"\s+", " "))
            .Where(static argument => argument.Length > 0 && argument != "void")
            .Select(FormatParameter);
        return $"{ShortType(returnType)}({string.Join(", ", parameters)})";
    }

    private static string FormatParameter(string parameter)
    {
        var match = Regex.Match(parameter, @"^(?<type>.*?[\s*&])(?<name>[A-Za-z_][A-Za-z0-9_]*)$", RegexOptions.CultureInvariant);
        if (!match.Success || ShortType(match.Groups["type"].Value) is not { } type || IsTypeWord(match.Groups["name"].Value))
            return ShortType(parameter);
        return $"{type} {match.Groups["name"].Value}";
    }

    private static bool IsTypeWord(string word) => word is "int" or "unsigned" or "long" or "short" or "char" or "float" or "double" or "bool";

    private static string ShortType(string type)
    {
        var text = Regex.Replace(type, @"\b(static|inline|extern|constexpr|noexcept|const|volatile|struct)\b", " ", RegexOptions.CultureInvariant);
        text = Regex.Replace(text, @"\[\[[^\]]*\]\]", " ").Trim();
        text = Regex.Replace(text, @"\s+", " ");
        if (text.Contains('*', StringComparison.Ordinal) || text.Contains('&', StringComparison.Ordinal))
            return "ptr";
        return text switch
        {
            "uint32_t" or "u32" or "unsigned" or "unsigned int" or "std::uint32_t" => "u32",
            "int32_t" or "s32" or "int" or "std::int32_t" => "s32",
            "uint16_t" or "u16" or "unsigned short" => "u16",
            "int16_t" or "s16" or "short" => "s16",
            "uint8_t" or "u8" or "unsigned char" => "u8",
            "int8_t" or "s8" or "char" or "signed char" => "s8",
            "uint64_t" or "u64" => "u64",
            "int64_t" or "s64" => "s64",
            "float" or "f32" => "f32",
            "double" or "f64" => "f64",
            _ => text
        };
    }

    private static Dictionary<uint, uint> ReadMkwMarkers(string sourceRoot)
    {
        var markers = new Dictionary<uint, uint>();
        foreach (var path in NativeSourceParsing.EnumerateSourcePaths(sourceRoot).Order(StringComparer.OrdinalIgnoreCase))
        {
            foreach (var line in File.ReadLines(path))
            {
                if (Regex.IsMatch(line, @"^\s*#\s*define\b", RegexOptions.CultureInvariant))
                    continue;
                foreach (Match match in MarkedRegistrationPattern().Matches(line))
                {
                    if (match.Groups["mkw"].Success)
                        markers[GuestTargetParser.ParseHexAddress(match.Groups["address"].Value)] =
                            GuestTargetParser.ParseHexAddress(match.Groups["mkw"].Value);
                }
            }
        }
        return markers;
    }

    private static HashSet<uint> ReadSharedHookAddresses(string sourceRoot)
    {
        var path = Path.Combine(sourceRoot, SharedHooksHeader);
        if (!File.Exists(path))
            return [];
        return AddressPattern().Matches(File.ReadAllText(path))
            .Select(static match => GuestTargetParser.ParseHexAddress(match.Groups["address"].Value))
            .ToHashSet();
    }

    /// <summary>The vault's entities/ and references/ pages, upper-cased, for address lookups.</summary>
    private sealed class VaultIndex(IReadOnlyList<(string Page, string Text)> pages)
    {
        private static readonly string[] Excluded = ["entities/function-map"];

        public static VaultIndex Load(string directory)
        {
            var root = Path.GetFullPath(directory);
            var pages = new List<(string, string)>();
            foreach (var folder in new[] { "entities", "references" })
            {
                var path = Path.Combine(root, folder);
                if (!Directory.Exists(path))
                    continue;
                foreach (var file in Directory.EnumerateFiles(path, "*.md", SearchOption.TopDirectoryOnly))
                {
                    var page = $"{folder}/{Path.GetFileNameWithoutExtension(file)}";
                    if (!Excluded.Contains(page, StringComparer.Ordinal))
                        pages.Add((page, File.ReadAllText(file).ToUpperInvariant()));
                }
            }
            return new VaultIndex(pages.OrderBy(static page => page.Item1, StringComparer.Ordinal).ToArray());
        }

        /// <summary>The page that names <paramref name="address"/> most often (ties: first by name), or null.</summary>
        public string? BestPage(uint address)
        {
            var needle = $"{address:X8}";
            string? best = null;
            var bestCount = 0;
            foreach (var (page, text) in pages)
            {
                var count = 0;
                for (var at = text.IndexOf(needle, StringComparison.Ordinal); at >= 0; at = text.IndexOf(needle, at + needle.Length, StringComparison.Ordinal))
                    count++;
                if (count > bestCount)
                {
                    best = page;
                    bestCount = count;
                }
            }
            return best;
        }
    }
}

/// <summary>Site names: <c>sdk.&lt;MAP name&gt;</c> for platform rows, <c>game.&lt;MAP name&gt;</c> for wrap rows.</summary>
public static class SiteNames
{
    /// <summary>
    /// The MAP.txt name in source form: Ghidra's <c>g_</c> names of C++ members (<c>g_CharaParam__ChangeHp</c>) become
    /// <c>CharaParam::ChangeHp</c>; SDK names stay as they are; an unnamed function is <c>fn_&lt;address&gt;</c>.
    /// </summary>
    public static string SourceName(uint address, string? mapName)
    {
        if (string.IsNullOrEmpty(mapName))
            return $"fn_{address:X8}";
        if (!mapName.StartsWith("g_", StringComparison.Ordinal))
            return mapName;
        var body = mapName[2..];
        var leading = body.Length - body.TrimStart('_').Length;
        return body[..leading] + body[leading..].Replace("__", "::", StringComparison.Ordinal);
    }

    public static string FromMap(SiteKind kind, uint address, string? mapName) =>
        (kind switch
        {
            SiteKind.Platform => SitesManifest.PlatformNamePrefix,
            SiteKind.Wrap => SitesManifest.WrapNamePrefix,
            _ => SitesManifest.ThunkNamePrefix
        }) + SourceName(address, mapName);
}
