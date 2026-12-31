using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;
using Translator.Core.Loading;

namespace Translator.Core.Sites;

/// <summary>What <see cref="SitesChecker"/> reads.</summary>
/// <param name="SitesPath">The project's <c>sites.toml</c>.</param>
/// <param name="Runtime">The runtime sources' OPGA_PLATFORM lines, provider effects and hub bindings.</param>
/// <param name="FunctionMapPath">The project's <c>MAP.txt</c>.</param>
/// <param name="MkwMapPath">The upstream MKWii symbol map (<c>projects/mkwii-reference/MAP.txt</c>).</param>
/// <param name="OverridesPath">The project's <c>rebind_overrides.tsv</c> (may be missing).</param>
/// <param name="VaultDirectory">The game's vault; when given, every row's <c>vault</c> page must exist.</param>
public sealed record SitesCheckOptions(
    string SitesPath,
    RuntimeSourceScan Runtime,
    string FunctionMapPath,
    string MkwMapPath,
    string? OverridesPath,
    string? VaultDirectory);

/// <summary>One checked row: its problems (none = ok) and the evidence it was accepted on.</summary>
public sealed record SiteCheckRow(SiteRow Site, IReadOnlyList<string> Problems, string Evidence)
{
    public bool Ok => Problems.Count == 0;
}

/// <summary>
/// The rows, the problems that belong to no row (an OPGA_PLATFORM line or a hub binding without a row, the [thunks] table
/// against the runtime), and the manifest's <c>[thunks]</c> table (null without one).
/// </summary>
public sealed record SitesCheckResult(IReadOnlyList<SiteCheckRow> Rows, IReadOnlyList<string> Problems, ThunkPool? Thunks = null)
{
    public int Bad => Rows.Count(static row => !row.Ok) + Problems.Count;
}

/// <summary>
/// <c>check-sites</c> (mod system phase 0, step 4). Every row of <c>sites.toml</c>:
/// <list type="bullet">
/// <item>sits on a function start of <c>MAP.txt</c> and carries the MAP name (<c>sdk.</c> / <c>game.</c> + name);</item>
/// <item>with <c>mkw</c>: its MAP name normalizes to the MKWii symbol of that address, or
/// <c>rebind_overrides.tsv</c> maps the MKWii address to it (the override note is the evidence);</item>
/// <item>a platform row equals the <c>OPGA_PLATFORM</c> line on its address (provider, source, base, the effects of the
/// provider's definition; one per address); a wrap or thunk row has <c>provider = "hub"</c> and is bound by the Hook Hub
/// (<c>HookHub::AttachRuntime</c>, <c>HookHub::BindSite</c> or <c>Sites::Attach</c>) in its <c>source</c>
/// (<see cref="RuntimeSourceScan.Differences"/>);</item>
/// <item>is not a <c>kind = "thunk"</c> row (the pool is the <c>[thunks]</c> table, F2), has no <c>effects = "eabi"</c>
/// yet, a wrap row keeps <c>"full"</c>
/// (docs/mod-system-phase0.md B3, B5), <c>thread = "interrupt"</c> only on platform rows (design 9.7);</item>
/// <item>cites a vault page that exists (when the vault is given).</item>
/// </list>
/// The <c>[thunks]</c> table (docs/mod-system-phase3.md step 2) must equal <c>runtime/include/mods/thunks.h</c> and lie in
/// mod RAM above the runtime arena (<see cref="RuntimeSourceScan.ThunkDifferences"/>); its problems belong to no row.
/// The Ghidra prototype check is opt-in (<c>tools/check-sites.mjs --ghidra</c>, B6).
/// </summary>
public static class SitesChecker
{
    public static SitesCheckResult Check(SitesCheckOptions options)
    {
        SitesManifest manifest;
        try
        {
            manifest = SitesManifest.Load(options.SitesPath);
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException)
        {
            return new SitesCheckResult([], [ex.Message]);
        }

        var global = new List<string>();
        var map = FunctionMap.Load(options.FunctionMapPath);
        var mkw = File.Exists(options.MkwMapPath) ? ReadMkwMap(options.MkwMapPath) : null;
        if (mkw is null)
            global.Add($"{options.MkwMapPath} is missing: the mkw rows cannot be checked");
        var overrides = ReadTsv(options.OverridesPath);
        var differences = options.Runtime.Differences(manifest)
            .GroupBy(static difference => difference.Address)
            .ToDictionary(static group => group.Key, static group => group.Select(static difference => difference.Message).ToArray());
        var siteAddresses = manifest.Sites.Select(static site => site.Address).ToHashSet();
        foreach (var (address, messages) in differences.Where(pair => !siteAddresses.Contains(pair.Key)).OrderBy(static pair => pair.Key))
            global.AddRange(messages);
        global.AddRange(options.Runtime.ThunkDifferences(manifest));

        var rows = new List<SiteCheckRow>();
        foreach (var site in manifest.Sites.OrderBy(static site => site.Address))
        {
            var problems = new List<string>();
            var evidence = new List<string>();

            if (site.Kind == SiteKind.Thunk)
                problems.Add(SitesManifest.ThunkRowRefusal);
            if (site.Effects.Kind == SiteEffectsKind.Eabi)
                problems.Add("effects = \"eabi\" is not supported yet");
            if (site.Kind == SiteKind.Wrap && site.Effects.Kind != SiteEffectsKind.Full)
                problems.Add($"a wrap row keeps effects = \"full\" in phase 0, not {SitesManifest.FormatEffects(site.Effects)}");
            if (site.Thread == SiteThread.Interrupt && site.Kind != SiteKind.Platform)
                problems.Add("thread = \"interrupt\" is for platform rows only");

            var mapName = map.NameOf(site.Address);
            if (!map.Contains(site.Address))
            {
                problems.Add("not a function start in MAP.txt");
            }
            else
            {
                var expected = SiteNames.FromMap(site.Kind, site.Address, mapName);
                if (site.Name != expected && site.Name != $"{expected}@{site.Address:X8}")
                    problems.Add($"name '{site.Name}', MAP.txt names the function '{expected}'");
            }

            if (site.Mkw is { } mkwAddress)
            {
                var opga = mapName is null ? string.Empty : OpgaName(mapName);
                var want = mkw is not null && mkw.TryGetValue(mkwAddress, out var mkwName) ? Normalize(mkwName) : string.Empty;
                if (overrides.TryGetValue(mkwAddress, out var rebind) &&
                    string.Equals(rebind.Target, $"{site.Address:X8}", StringComparison.OrdinalIgnoreCase))
                    evidence.Add($"override: {rebind.Note}");
                else if (want.Length > 0 && opga == want)
                    evidence.Add($"name: {opga} = mkw:{mkwAddress:X8}");
                else if (mkw is not null)
                    problems.Add($"name mismatch: OPGA '{(opga.Length > 0 ? opga : "?")}' vs MKWii '{(want.Length > 0 ? want : "?")}' (mkw:{mkwAddress:X8})");
            }
            else if (evidence.Count == 0)
            {
                evidence.Add($"OPGA-native: {mapName ?? "unnamed"}");
            }

            if (differences.TryGetValue(site.Address, out var messages))
                problems.AddRange(messages);
            else
                evidence.Add(site.IsHub ? $"= hub binding in {site.Source}" : "= OPGA_PLATFORM");

            if (options.VaultDirectory is { } vault && site.Vault is { } page &&
                !File.Exists(Path.Combine(vault, page.Replace('/', Path.DirectorySeparatorChar) + ".md")))
                problems.Add($"vault page '{page}' does not exist");

            rows.Add(new SiteCheckRow(site, problems, string.Join("; ", evidence)));
        }

        return new SitesCheckResult(rows, global, manifest.Thunks);
    }

    /// <summary>The upstream normalization of an MKWii symbol (<c>RVL::OS::Foo</c> and friends) to the SDK spelling.</summary>
    public static string Normalize(string name)
    {
        name = name.StartsWith("RVL::", StringComparison.Ordinal) ? name[5..] : name;
        var match = Regex.Match(name, @"^(__)?([A-Za-z0-9]+)::(.*)$", RegexOptions.CultureInvariant);
        if (!match.Success)
            return name;
        var prefix = match.Groups[1].Value;
        var library = match.Groups[2].Value;
        var parts = match.Groups[3].Value.Split("::");
        var last = parts[^1];
        var middle = string.Concat(parts[..^1]);
        return last.StartsWith("__", StringComparison.Ordinal)
            ? "__" + library + middle + last[2..]
            : prefix + library + middle + last;
    }

    /// <summary>The MAP.txt name in the spelling the MKWii symbols normalize to (as tools/rebind-runtime.mjs reads it).</summary>
    public static string OpgaName(string mapName)
    {
        if (!mapName.StartsWith("g_", StringComparison.Ordinal))
            return mapName;
        var body = mapName[2..].Replace("__", "::", StringComparison.Ordinal);
        if (body.StartsWith("::", StringComparison.Ordinal))
            body = "__" + body[2..];
        return Normalize(body);
    }

    private static Dictionary<uint, string> ReadMkwMap(string path)
    {
        var names = new Dictionary<uint, string>();
        foreach (var line in File.ReadLines(path))
        {
            var fields = line.Trim().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
            if (fields.Length < 2 || fields[1].StartsWith("0x", StringComparison.Ordinal) ||
                !uint.TryParse(fields[0], NumberStyles.HexNumber, CultureInfo.InvariantCulture, out var address))
                continue;
            names[address] = fields[1];
        }
        return names;
    }

    private sealed record TsvRow(string Target, string Note);

    private static Dictionary<uint, TsvRow> ReadTsv(string? path)
    {
        var rows = new Dictionary<uint, TsvRow>();
        if (path is null || !File.Exists(path))
            return rows;
        foreach (var line in File.ReadLines(path))
        {
            if (line.Trim().Length == 0 || line.StartsWith('#'))
                continue;
            var fields = line.Split('\t');
            if (!uint.TryParse(fields[0].Trim(), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out var address))
                continue;
            rows[address] = new TsvRow(fields.Length > 1 ? fields[1].Trim() : string.Empty, fields.Length > 2 ? fields[2].Trim() : string.Empty);
        }
        return rows;
    }

    // ------------------------------------------------------------------
    // Output
    // ------------------------------------------------------------------

    public static string SummaryJson(SitesCheckResult result) =>
        $"{{\"sites\":{result.Rows.Count},\"ok\":{result.Rows.Count(static row => row.Ok)},\"bad\":{result.Bad}," +
        $"\"platform\":{result.Rows.Count(static row => row.Site.Kind == SiteKind.Platform)}," +
        $"\"wrap\":{result.Rows.Count(static row => row.Site.Kind == SiteKind.Wrap)}," +
        $"\"thunk\":{result.Rows.Count(static row => row.Site.Kind == SiteKind.Thunk)}," +
        $"\"base\":{result.Rows.Count(static row => row.Site.Base)},\"thunks\":{result.Thunks?.Count ?? 0}}}";

    public static string ListLine(SiteCheckRow row) =>
        $"{(row.Ok ? "ok " : "BAD")} {row.Site.Address:X8} {KindName(row.Site.Kind),-8} {row.Site.Name} " +
        $"{row.Site.Provider} {row.Site.Source} :: {(row.Ok ? row.Evidence : string.Join("; ", row.Problems))}";

    /// <summary>The whole result as one JSON document (rows with their check), for tools/check-sites.mjs.</summary>
    public static string Json(SitesCheckResult result)
    {
        var output = new StringBuilder();
        output.Append("{\"summary\":").Append(SummaryJson(result)).Append(",\"problems\":[");
        output.Append(string.Join(",", result.Problems.Select(JsonString)));
        output.Append("],\"rows\":[");
        output.Append(string.Join(",", result.Rows.Select(static row =>
            $"{{\"address\":\"{row.Site.Address:X8}\",\"name\":{JsonString(row.Site.Name)},\"kind\":\"{KindName(row.Site.Kind)}\"," +
            $"\"provider\":{JsonString(row.Site.Provider)},\"source\":{JsonString(row.Site.Source)}," +
            $"\"signature\":{JsonString(row.Site.Signature)},\"ok\":{(row.Ok ? "true" : "false")}," +
            $"\"evidence\":{JsonString(row.Evidence)},\"problems\":[{string.Join(",", row.Problems.Select(JsonString))}]}}")));
        return output.Append("]}").ToString();
    }

    private static string KindName(SiteKind kind) => kind switch
    {
        SiteKind.Platform => "platform",
        SiteKind.Wrap => "wrap",
        _ => "thunk"
    };

    private static string JsonString(string value)
    {
        var output = new StringBuilder(value.Length + 2).Append('"');
        foreach (var character in value)
        {
            switch (character)
            {
                case '"': output.Append("\\\""); break;
                case '\\': output.Append("\\\\"); break;
                case '\n': output.Append("\\n"); break;
                case '\r': output.Append("\\r"); break;
                case '\t': output.Append("\\t"); break;
                default:
                    if (character < ' ')
                        output.Append($"\\u{(int)character:X4}");
                    else
                        output.Append(character);
                    break;
            }
        }
        return output.Append('"').ToString();
    }
}
