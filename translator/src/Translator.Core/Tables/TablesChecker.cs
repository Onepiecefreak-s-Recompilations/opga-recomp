using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;

namespace Translator.Core.Tables;

/// <summary>What <see cref="TablesChecker"/> reads.</summary>
/// <param name="TablesPath">The project's <c>tables.toml</c>.</param>
/// <param name="Code">The guest code: image, executable ranges, MAP.txt starts, SDA bases.</param>
/// <param name="RuntimeSourceDirectory"><c>runtime/src</c>, for the literal scan; null skips it.</param>
/// <param name="Folds">A fold index built beforehand (tests); null builds one over every MAP.txt function.</param>
public sealed record TablesCheckOptions(string TablesPath, GuestCode Code, string? RuntimeSourceDirectory, GuestFoldIndex? Folds = null);

/// <summary>One checked row: its kind, its identity (name or address), problems (none = ok), warnings and evidence.</summary>
public sealed record TablesCheckRow(string Kind, string Id, int Line, IReadOnlyList<string> Problems, IReadOnlyList<string> Warnings, string Evidence)
{
    public bool Ok => Problems.Count == 0;
}

/// <summary>A folded constant or effective address inside a mapped table at an instruction the map does not list (the matching rule).</summary>
public sealed record UnlistedFold(uint Address, uint Function, string FunctionName, IReadOnlyList<string> Tables, uint Value, GuestFoldKind Kind, string Disassembly);

/// <summary>A folded value equal to a table's end at an instruction that is not one of its <c>end_sites</c> (a warning for review).</summary>
public sealed record EndConstant(uint Address, string FunctionName, string Table, uint Value, string Disassembly);

/// <summary>
/// The tables region (docs/mod-system-phase4.md G4) against <c>runtime/include/mods/mod_ram.h</c>: the layout's base must
/// be <c>kTablesBase</c> = <c>kBase</c> (the start of mod RAM and of the runtime arena, which reserves it first) and the region
/// must end below <c>kThunkPoolBase</c>. <see cref="ModRamBase"/> etc. are null when the header does not say.
/// </summary>
public sealed record TablesRegion(uint Base, uint Size, int Copies, uint? ModRamBase, uint? TablesBase, uint? ArenaEnd, IReadOnlyList<string> Problems)
{
    public bool Ok => Problems.Count == 0;
}

/// <summary>
/// A hex literal in <c>runtime/src</c> or <c>runtime/include</c> inside a mapped table (HLE that reads a game table
/// directly, phase 4 step 1). <see cref="Moved"/>: its line reads the table through <c>mods::tables</c>
/// (<c>tables::Resolve(</c>, <c>tables::Address(</c>), phase 4 step 2. <see cref="Relocated"/>: the table has a copy, so
/// a literal that is neither moved nor marked <c>tables: vanilla</c> fails the check.
/// </summary>
public sealed record RuntimeLiteral(string File, int Line, uint Value, string Table, bool MarkedVanilla, bool Moved = false, bool Relocated = false)
{
    public bool Settled => MarkedVanilla || Moved || !Relocated;
}

/// <summary>
/// The bound and quirk rewrites of phase 4 step 4 (<see cref="TablesWords"/>, <see cref="TableCodePlan"/>): how many rows get
/// a word or are rewritten, how many are kept (checked only), the instructions rewritten, and the tables of the region.
/// </summary>
/// <param name="RemapTables">Phase 9 step 8: the remap tables of the region.</param>
/// <param name="RemapCovered">The instructions of the remap census that a remap row selects (rewritten or kept).</param>
public sealed record TablesRewriteSummary(int BoundWords, int KeptBounds, int EndWords, int Quirks, int KeptQuirks, int Instructions,
    int FlagTables, int SplitTables, int MaskTables, uint WordsStart, uint WordsEnd, int RemapTables = 0, int RemapCovered = 0);

public sealed record TablesCheckResult(
    TablesManifest? Manifest,
    IReadOnlyList<TablesCheckRow> Rows,
    IReadOnlyList<UnlistedFold> Unlisted,
    IReadOnlyList<EndConstant> EndConstants,
    IReadOnlyList<RuntimeLiteral> RuntimeLiterals,
    IReadOnlyList<string> Problems,
    int Functions,
    IReadOnlyList<(uint Function, string Reason)> Unliftable,
    TablesRegion? Region = null,
    TablesRewriteSummary? Rewrites = null)
{
    public int Bad => Rows.Count(static row => !row.Ok) + Unlisted.Count + Problems.Count;
    public int Warnings => Rows.Sum(static row => row.Warnings.Count) + EndConstants.Count;
}

/// <summary>
/// <c>check-tables</c> (mod system phase 4, step 1; docs/mod-system-phase4.md). Every row of <c>tables.toml</c> is checked
/// against the code:
/// <list type="bullet">
/// <item>every <c>at</c>, site, anchor, end site and reader is an instruction inside a <c>MAP.txt</c> function, and every
/// <c>[[unmapped]]</c> <c>entry</c> a function start;</item>
/// <item>tables: each site folds (the translator's own fold, r13 / r2 = the SDA bases) to a value or effective address
/// inside the table, each anchor inside it, each end site to its end, each data ref holds an address inside it;</item>
/// <item>bounds and limits: the instruction holds the <c>vanilla</c> immediate (<c>cmpwi</c> / <c>cmplwi</c>, <c>li</c>,
/// <c>addi</c>, or <c>mtctr</c> of a <c>li</c>; a limit with <c>word</c> compares registers and the data word holds it);</item>
/// <item>quirks, proved before any rewrite (G9): <c>eq</c> compares with <c>vanilla_id</c> and its CR field feeds only
/// <c>beq</c> / <c>bne</c>; <c>tree</c>, <c>split</c> and <c>range</c> run their compare-and-branch span for ids 0-0xFF
/// and the ids that do not take the default exit must be exactly <c>vanilla_id</c> (or the ranges); <c>arith</c> runs the
/// straight line after its <c>subfic</c> and must compute "id == vanilla_id" or its negation; <c>mask</c> is an
/// <c>slw</c> of 1 whose result is ANDed with <c>mask</c> = the bits of <c>vanilla_id</c>; <c>encoding</c> compares with
/// <c>vanilla_id</c> and is never rewritten;</item>
/// <item>the matching rule (design 8.3): every folded value or effective address inside a table, at an instruction the
/// table does not list (sites, anchors, end sites, or a load in a reader of a table with relocate = false), is an error,
/// unless it steps from a register that already points into that table (a site's register, the base - stride of an
/// update loop); a value equal to a table's end is a warning;</item>
/// <item>hex literals in <c>runtime/src</c> inside a table are listed (step 2 moves them to <c>mods::tables::Address</c>
/// or marks them <c>tables: vanilla</c>).</item>
/// </list>
/// </summary>
public static class TablesChecker
{
    /// <summary>How far below a table a register may point and still only step into it (the base - stride of an lwzu loop).</summary>
    public const uint UpdateLoopSlack = 0x10;

    public const string VanillaMarker = "tables: vanilla";

    public static TablesCheckResult Check(TablesCheckOptions options)
    {
        TablesManifest manifest;
        try
        {
            manifest = TablesManifest.Load(options.TablesPath);
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException)
        {
            return new TablesCheckResult(null, [], [], [], [], [ex.Message], 0, []);
        }
        return Check(manifest, options.Code, options.RuntimeSourceDirectory, options.Folds);
    }

    public static TablesCheckResult Check(TablesManifest manifest, GuestCode code, string? runtimeSourceDirectory, GuestFoldIndex? folds = null)
    {
        folds ??= GuestFoldIndex.Build(code);
        var rows = new List<TablesCheckRow>();
        var global = new List<string>();

        var siteOwners = manifest.Tables
            .SelectMany(static table => table.Sites.Select(site => (Site: site, Table: table)))
            .GroupBy(static pair => pair.Site)
            .ToDictionary(static group => group.Key, static group => group.Select(static pair => pair.Table).ToArray());

        foreach (var table in manifest.Tables)
            rows.Add(CheckTable(table, code, folds, siteOwners));
        foreach (var bound in manifest.Bounds)
            rows.Add(CheckBound(bound, code));
        foreach (var limit in manifest.Limits)
            rows.Add(CheckLimit(limit, code));
        var quirkAddresses = manifest.Quirks.GroupBy(static quirk => quirk.At).ToDictionary(static group => group.Key, static group => group.Count());
        foreach (var quirk in manifest.Quirks)
            rows.Add(CheckQuirk(quirk, code, folds, quirkAddresses[quirk.At]));
        foreach (var row in manifest.Unmapped)
            rows.Add(CheckUnmapped(row, code));
        foreach (var field in manifest.RecordFields)
        {
            rows.Add(new TablesCheckRow("record_field", field.Name, field.Line, [], [],
                $"record +0x{field.Offset:X} + 0x{field.Stride:X} x row (rows {field.Rows}), {field.Count} x {field.Width} byte(s), empty {(field.Empty is { } empty ? $"0x{empty:X}" : "none")}"));
        }

        // Phase 4 step 4: every bound and quirk row the translator rewrites is planned on the code here too (the same
        // TableCodePlan the translation uses); a refusal is a problem, the plan's evidence joins the row's.
        TablesRewriteSummary? rewrites = null;
        try
        {
            var layout = TablesLayout.Build(manifest);
            var plan = TableCodePlan.Build(manifest, layout, code, folds);
            global.AddRange(plan.Problems.Select(static problem => "rewrite: " + problem));
            var words = layout.Words;
            var kept = words.Kept.ToLookup(static row => (row.Kind, row.At));
            for (var i = 0; i < rows.Count; i++)
            {
                var row = rows[i];
                if (row.Kind is not ("bound" or "quirk") || !uint.TryParse(row.Id.AsSpan(2, 8), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out var at))
                    continue;
                var keptRow = kept[(row.Kind, at)].FirstOrDefault(keptRow => row.Kind == "bound" || row.Id.EndsWith(keptRow.What.Split(' ')[^1], StringComparison.Ordinal));
                var note = keptRow is not null ? "kept: " + keptRow.Reason : plan.Evidence.TryGetValue(at, out var text) ? "rewritten: " + text : null;
                if (note is not null)
                    rows[i] = row with { Evidence = row.Evidence.Length == 0 ? note : row.Evidence + " | " + note };
            }
            // Phase 9 step 8: every instruction that tests a remap key's range is selected by a remap row.
            var (census, covered) = RemapCensus(manifest, code);
            global.AddRange(census);
            rewrites = new TablesRewriteSummary(words.Bounds.Count, words.Kept.Count(static row => row.Kind == "bound"), words.Ends.Count,
                words.RewrittenQuirks.Count, words.Kept.Count(static row => row.Kind == "quirk"), plan.Rewrites.Count,
                words.FlagTables.Count, words.SplitTables.Count, words.MaskTables.Count, words.Start, words.End,
                words.RemapTables.Count, covered);
        }
        catch (InvalidDataException ex)
        {
            global.Add("rewrite: " + ex.Message);
        }

        var (unlisted, ends) = MatchingRule(manifest, code, folds);
        var literals = runtimeSourceDirectory is null ? [] : ScanRuntime(manifest, runtimeSourceDirectory);
        var region = CheckRegion(manifest, runtimeSourceDirectory);
        global.AddRange(region.Problems);
        foreach (var literal in literals.Where(static literal => !literal.Settled))
        {
            global.Add($"runtime literal {literal.File}:{literal.Line} 0x{literal.Value:X8} lies in the relocated table {literal.Table}: " +
                "read it through mods::tables::Resolve / Address (the game reads the copy) or mark the line \"tables: vanilla\"");
        }
        foreach (var (function, reason) in folds.Failed)
        {
            if (RowAddresses(manifest).Any(address => code.FunctionOf(address) == function))
                global.Add($"{code.Describe(function)} holds a row address but could not be lifted: {reason}");
        }
        return new TablesCheckResult(manifest, rows, unlisted, ends, literals, global, folds.Functions, folds.Failed, region, rewrites);
    }

    /// <summary>The tables region (G4) against <c>mods/mod_ram.h</c> next to <paramref name="runtimeSourceDirectory"/>
    /// (<c>runtime/src</c> -> <c>runtime/include</c>); without a runtime directory only the layout is reported.</summary>
    public static TablesRegion CheckRegion(TablesManifest manifest, string? runtimeSourceDirectory)
    {
        var layout = TablesLayout.Build(manifest);
        var problems = new List<string>();
        uint? modRamBase = null, tablesBase = null, arenaEnd = null;
        if (runtimeSourceDirectory is not null)
        {
            var header = Path.Combine(runtimeSourceDirectory, "..", "include", "mods", "mod_ram.h");
            if (!File.Exists(header))
            {
                problems.Add($"tables region: {header} does not exist");
            }
            else
            {
                var constants = Sites.RuntimeSourceScan.ReadConstants(header);
                modRamBase = constants.TryGetValue("kBase", out var value) ? value : null;
                tablesBase = constants.TryGetValue("kTablesBase", out value) ? value : null;
                arenaEnd = constants.TryGetValue("kThunkPoolBase", out value) ? value : null;
                if (modRamBase is null || arenaEnd is null)
                    problems.Add("tables region: mods/mod_ram.h has no literal kBase / kThunkPoolBase");
                if (tablesBase != TablesLayout.Base)
                    problems.Add($"tables region: mods/mod_ram.h kTablesBase is {(tablesBase is { } t ? Hex(t) : "missing")}, the layout's base is {Hex(TablesLayout.Base)}");
                if (modRamBase is { } start && TablesLayout.Base < start)
                    problems.Add($"tables region: {Hex(TablesLayout.Base)} lies below mod RAM ({Hex(start)})");
                if (arenaEnd is { } end && (ulong)TablesLayout.Base + layout.Size > end)
                    problems.Add($"tables region: [{Hex(TablesLayout.Base)}, 0x{(ulong)TablesLayout.Base + layout.Size:X8}) runs into the thunk pool at {Hex(end)}");
            }
        }
        return new TablesRegion(TablesLayout.Base, layout.Size, layout.Copies.Count, modRamBase, tablesBase, arenaEnd, problems);
    }

    private static IEnumerable<uint> RowAddresses(TablesManifest manifest) =>
        manifest.Tables.SelectMany(static table => table.Sites.Concat(table.Anchors).Concat(table.EndSites))
            .Concat(manifest.Bounds.Select(static bound => bound.At))
            .Concat(manifest.Limits.SelectMany(static limit => limit.At))
            .Concat(manifest.Quirks.Select(static quirk => quirk.At));

    private static bool InFunction(GuestCode code, uint address, string what, List<string> problems)
    {
        if (code.FunctionOf(address) is not null)
            return true;
        problems.Add($"{what} 0x{address:X8} is not an instruction inside a MAP.txt function");
        return false;
    }

    private static string Hex(uint value) => $"0x{value:X8}";

    // ------------------------------------------------------------------
    // Tables
    // ------------------------------------------------------------------

    private static TablesCheckRow CheckTable(TableRow table, GuestCode code, GuestFoldIndex folds, IReadOnlyDictionary<uint, TableRow[]> siteOwners)
    {
        var problems = new List<string>();
        var warnings = new List<string>();
        var evidence = new List<string>();
        if (!code.Image.Contains(table.Address, (int)Math.Min(int.MaxValue, (long)table.Rows * table.Stride)))
            problems.Add($"[{Hex(table.Address)}, 0x{table.End:X8}) is not inside the program image");

        foreach (var site in table.Sites)
        {
            if (!InFunction(code, site, "site", problems))
                continue;
            var atSite = folds.At(site);
            var inside = atSite.Where(fold => table.Contains(fold.Value)).ToArray();
            if (inside.Length > 0)
            {
                evidence.Add($"{site:X8}=+0x{inside[0].Value - table.Address:X}{(inside[0].Kind == GuestFoldKind.EffectiveAddress ? "(ea)" : string.Empty)}");
            }
            else if (atSite.Count > 0)
            {
                problems.Add($"site {Hex(site)} ({GuestWords.Disassemble(code, site)}) folds to {string.Join(", ", atSite.Select(static fold => Hex(fold.Value)))}, outside [{Hex(table.Address)}, 0x{table.End:X8})");
            }
            else
            {
                problems.Add($"site {Hex(site)} ({GuestWords.Disassemble(code, site)}) does not fold to a constant");
            }
            if (siteOwners.TryGetValue(site, out var owners) && owners.Length > 1 && owners[0] == table)
            {
                var relocated = owners.Count(static owner => owner.Relocate);
                var message = $"site {Hex(site)} is listed by {string.Join(", ", owners.Select(static owner => owner.Name))}";
                if (relocated > 1)
                    problems.Add(message + ": one instruction cannot point at two copies");
                else
                    warnings.Add(message + (relocated == 1 ? " (one relocated: the site is rewritten for it)" : string.Empty));
            }
        }
        foreach (var anchor in table.Anchors)
        {
            if (!InFunction(code, anchor, "anchor", problems))
                continue;
            var atAnchor = folds.At(anchor);
            if (!atAnchor.Any(fold => table.Contains(fold.Value)))
            {
                problems.Add(atAnchor.Count > 0
                    ? $"anchor {Hex(anchor)} folds to {string.Join(", ", atAnchor.Select(static fold => Hex(fold.Value)))}, outside the table"
                    : $"anchor {Hex(anchor)} ({GuestWords.Disassemble(code, anchor)}) does not fold to a constant");
            }
        }
        foreach (var endSite in table.EndSites)
        {
            if (!InFunction(code, endSite, "end site", problems))
                continue;
            var atEnd = folds.At(endSite);
            if (!atEnd.Any(fold => fold.Value == table.End))
            {
                problems.Add(atEnd.Count > 0
                    ? $"end site {Hex(endSite)} folds to {string.Join(", ", atEnd.Select(static fold => Hex(fold.Value)))}, not the end 0x{table.End:X8}"
                    : $"end site {Hex(endSite)} ({GuestWords.Disassemble(code, endSite)}) does not fold to a constant");
            }
            else
            {
                evidence.Add($"end {endSite:X8}");
            }
        }
        foreach (var dataRef in table.DataRefs)
        {
            if (!code.TryReadWord(dataRef, out var word))
                problems.Add($"data ref {Hex(dataRef)} is outside the program image");
            else if (!table.Contains(word))
                problems.Add($"data ref {Hex(dataRef)} holds {Hex(word)}, outside the table");
        }
        foreach (var reader in table.Readers)
            InFunction(code, reader, "reader", problems);

        var summary = $"[{Hex(table.Address)}, 0x{table.End:X8}) {(table.Relocate ? $"relocated x{table.Capacity} fill {TablesManifest.FillName(table.Fill)}" : "in place")}; " +
                      $"{table.Sites.Count} site(s), {table.Anchors.Count} anchor(s)";
        return new TablesCheckRow("table", table.Name, table.Line, problems, warnings,
            evidence.Count == 0 ? summary : summary + ": " + string.Join(" ", evidence));
    }

    // ------------------------------------------------------------------
    // Bounds and limits
    // ------------------------------------------------------------------

    /// <summary>The immediate a count or compare instruction holds, with its form; null when the form is none of them.</summary>
    private static (long Value, string Form)? Immediate(GuestCode code, uint address)
    {
        if (GuestWords.At(code, address) is not { } word)
            return null;
        if (word.IsCompareImmediate)
            return (word.CompareImmediate, word.Op == 11 ? "cmpwi" : "cmplwi");
        if (word.IsLi)
            return (word.Simm, "li");
        if (word.IsAddi)
            return (word.Simm, "addi");
        if (word.IsMtctr && GuestWords.LiBefore(code, address, word.D) is { } li)
            return (li.Value, $"mtctr of li at {li.Address:X8}");
        return null;
    }

    private static TablesCheckRow CheckBound(BoundRow bound, GuestCode code)
    {
        var problems = new List<string>();
        var warnings = new List<string>();
        var evidence = string.Empty;
        if (InFunction(code, bound.At, "at", problems))
        {
            switch (Immediate(code, bound.At))
            {
                case { } immediate when immediate.Value == bound.Vanilla:
                    evidence = $"{immediate.Form} 0x{immediate.Value:X} ({GuestWords.Disassemble(code, bound.At)})";
                    break;
                case { } immediate:
                    problems.Add($"{immediate.Form} holds 0x{immediate.Value:X}, not vanilla 0x{bound.Vanilla:X} ({GuestWords.Disassemble(code, bound.At)})");
                    break;
                default:
                    problems.Add($"{GuestWords.Disassemble(code, bound.At)} is not a cmpwi / cmplwi / li / addi / mtctr of a li");
                    break;
            }
        }
        if (bound.StepBytes is { } step && bound.RowBytes is { } rowBytes)
        {
            var bytes = (ulong)bound.Vanilla * step;
            if (bytes % rowBytes != 0)
                warnings.Add($"{bound.Vanilla} steps of 0x{step:X} bytes are not whole rows of 0x{rowBytes:X}");
            else
                evidence += $"; {bound.Vanilla} x 0x{step:X} bytes = {bytes / rowBytes} rows of 0x{rowBytes:X}";
        }
        return new TablesCheckRow("bound", Hex(bound.At), bound.Line, problems, warnings, evidence);
    }

    private static TablesCheckRow CheckLimit(LimitRow limit, GuestCode code)
    {
        var problems = new List<string>();
        var evidence = new List<string>();
        foreach (var at in limit.At)
        {
            if (!InFunction(code, at, "at", problems))
                continue;
            if (limit.Word is { } dataWord)
            {
                if (GuestWords.At(code, at) is not { IsCompareRegister: true })
                    problems.Add($"{Hex(at)} ({GuestWords.Disassemble(code, at)}) is not a register compare (the row names a limit word)");
                else if (!code.TryReadWord(dataWord, out var held) || held != limit.Vanilla)
                    problems.Add($"limit word {Hex(dataWord)} holds 0x{held:X}, not vanilla 0x{limit.Vanilla:X}");
                else
                    evidence.Add($"{at:X8} {GuestWords.Disassemble(code, at)}, word {dataWord:X8} = 0x{held:X}");
                continue;
            }
            switch (Immediate(code, at))
            {
                case { } immediate when immediate.Value == limit.Vanilla:
                    evidence.Add($"{at:X8} {immediate.Form}");
                    break;
                case { } immediate:
                    problems.Add($"{Hex(at)} {immediate.Form} holds 0x{immediate.Value:X}, not vanilla 0x{limit.Vanilla:X}");
                    break;
                default:
                    problems.Add($"{Hex(at)} ({GuestWords.Disassemble(code, at)}) holds no immediate (cmpwi / cmplwi / li / addi / mtctr of a li)");
                    break;
            }
        }
        return new TablesCheckRow("limit", string.Join(",", limit.At.Select(Hex)), limit.Line, problems, [], string.Join("; ", evidence));
    }

    // ------------------------------------------------------------------
    // Quirks (G9)
    // ------------------------------------------------------------------

    private static TablesCheckRow CheckQuirk(QuirkRow quirk, GuestCode code, GuestFoldIndex folds, int rowsAtAddress)
    {
        var problems = new List<string>();
        var warnings = new List<string>();
        var evidence = string.Empty;
        var id = $"{Hex(quirk.At)} {TablesManifest.TestName(quirk.Test)} {quirk.Flag}";
        if (rowsAtAddress > 1)
            warnings.Add($"{rowsAtAddress} quirk rows on one instruction");
        if (InFunction(code, quirk.At, "at", problems) && GuestWords.At(code, quirk.At) is { } word)
        {
            var function = code.FunctionRange(code.FunctionOf(quirk.At)!.Value);
            var refusal = quirk.Test switch
            {
                QuirkTest.Eq => ProveEq(quirk, code, word, function, out evidence),
                QuirkTest.Encoding => ProveCompare(quirk, word, quirk.VanillaIds[0], out evidence),
                QuirkTest.Tree => ProveTree(quirk, code, word, out evidence),
                QuirkTest.Split => ProveSplit(quirk, code, word, function, out evidence),
                QuirkTest.Range => ProveRange(quirk, code, word, function, out evidence),
                QuirkTest.Arith => ProveArith(quirk, code, word, out evidence),
                QuirkTest.Remap => ProveRemap(quirk, code, out evidence),
                _ => ProveMask(quirk, code, folds, word, out evidence)
            };
            if (refusal is not null)
                problems.Add(refusal);
        }
        return new TablesCheckRow("quirk", id, quirk.Line, problems, warnings, evidence);
    }

    /// <summary>The G9 proof of one quirk row (what <c>check-tables</c> runs): the refusal, or null. The translation runs
    /// it for every row it rewrites (<see cref="TableCodePlan"/>).</summary>
    internal static string? ProveQuirk(QuirkRow quirk, GuestCode code, GuestFoldIndex folds)
    {
        if (code.FunctionOf(quirk.At) is not { } start || GuestWords.At(code, quirk.At) is not { } word)
            return $"at 0x{quirk.At:X8} is not an instruction inside a MAP.txt function";
        var function = code.FunctionRange(start);
        return quirk.Test switch
        {
            QuirkTest.Eq => ProveEq(quirk, code, word, function, out _),
            QuirkTest.Encoding => ProveCompare(quirk, word, quirk.VanillaIds[0], out _),
            QuirkTest.Tree => ProveTree(quirk, code, word, out _),
            QuirkTest.Split => ProveSplit(quirk, code, word, function, out _),
            QuirkTest.Range => ProveRange(quirk, code, word, function, out _),
            QuirkTest.Arith => ProveArith(quirk, code, word, out _),
            QuirkTest.Remap => ProveRemap(quirk, code, out _),
            _ => ProveMask(quirk, code, folds, word, out _)
        };
    }

    private static string? ProveCompare(QuirkRow quirk, GuestWord word, long expected, out string evidence)
    {
        evidence = string.Empty;
        if (!word.IsCompareImmediate)
            return $"{word.Address:X8} is not a cmpwi / cmplwi";
        if (word.CompareImmediate != expected)
            return $"the compare holds 0x{word.CompareImmediate:X}, not 0x{expected:X}";
        evidence = $"{(word.Op == 11 ? "cmpwi" : "cmplwi")} cr{word.Crf},r{word.A},0x{word.CompareImmediate:X}";
        return null;
    }

    private static string? ProveEq(QuirkRow quirk, GuestCode code, GuestWord word, Loading.AddressRange function, out string evidence)
    {
        if (ProveCompare(quirk, word, quirk.VanillaIds[0], out evidence) is { } refusal)
            return refusal;
        var (readers, readRefusal) = GuestProofs.EqualityReaders(code, word.Address, word.Crf, function);
        if (readRefusal is not null)
            return readRefusal;
        evidence += $"; beq / bne only: {string.Join(", ", readers.Select(static reader => reader.ToString("X8", CultureInfo.InvariantCulture)))}";
        return null;
    }

    private static string DescribeIds(IEnumerable<uint> ids)
    {
        var sorted = ids.Order().ToArray();
        var parts = new List<string>();
        for (var i = 0; i < sorted.Length;)
        {
            var j = i;
            while (j + 1 < sorted.Length && sorted[j + 1] == sorted[j] + 1)
                j++;
            parts.Add(i == j ? $"0x{sorted[i]:X}" : $"0x{sorted[i]:X}-0x{sorted[j]:X}");
            i = j + 1;
        }
        return "{" + string.Join(", ", parts) + "}";
    }

    private static string DescribeExit(uint exit) => exit switch
    {
        GuestMachine.ReturnExit => "return",
        GuestMachine.IndirectExit => "bctr",
        _ => exit.ToString("X8", CultureInfo.InvariantCulture)
    };

    /// <summary>The ids a proof runs: 0-0xFF, and for ids above 0xFF (object types) the range around them as well.</summary>
    private static IEnumerable<uint> IdDomain(IReadOnlyList<uint> vanillaIds)
    {
        var ids = Enumerable.Range(0, 0x100).Select(static id => (uint)id);
        if (vanillaIds.Count == 0 || vanillaIds.Max() <= 0xFF)
            return ids;
        var low = vanillaIds.Min() > 0x200 ? vanillaIds.Min() - 0x100 : 0x100u;
        var high = vanillaIds.Max() + 0x100;
        return ids.Concat(Enumerable.Range((int)low, (int)(high - low + 1)).Select(static id => (uint)id)).Distinct();
    }

    /// <summary>An exit that is an unconditional <c>b</c> is the same exit as its target (a compiled tree's "b default").</summary>
    private static uint ResolveExit(GuestCode code, uint exit)
    {
        for (var hop = 0; hop < 8 && GuestWords.At(code, exit) is { IsBranch: true, Lk: false } word; hop++)
            exit = word.BranchTarget;
        return exit;
    }

    /// <summary>Runs every id of <paramref name="ids"/>; the exits (through unconditional branches) and the ids each takes, or a refusal.</summary>
    private static (Dictionary<uint, List<uint>>? Exits, string? Refusal) Exits(GuestCode code, IEnumerable<uint> ids, Func<uint, GuestRun> run)
    {
        var exits = new Dictionary<uint, List<uint>>();
        foreach (var id in ids)
        {
            var result = run(id);
            if (result.Exit is not { } exit)
                return (null, $"id 0x{id:X}: {result.Refusal}");
            exit = ResolveExit(code, exit);
            if (!exits.TryGetValue(exit, out var taking))
                exits[exit] = taking = [];
            taking.Add(id);
        }
        return (exits, null);
    }

    /// <summary>
    /// The ids that leave by another exit than the one every other id takes must be exactly <paramref name="expected"/>:
    /// the default exit is the one the ids outside <paramref name="expected"/> share (it must be one exit).
    /// </summary>
    private static string? MatchExits(Dictionary<uint, List<uint>> exits, IReadOnlySet<uint> expected, bool singleTrueExit, out string evidence)
    {
        var description = string.Join(", ", exits.OrderBy(static pair => pair.Value[0]).Select(static pair => $"{DescribeExit(pair.Key)} {DescribeIds(pair.Value)}"));
        evidence = description;
        var outside = exits.Where(pair => pair.Value.Any(id => !expected.Contains(id))).Select(static pair => pair.Key).ToArray();
        if (outside.Length != 1)
            return $"the ids outside vanilla_id leave by {outside.Length} exits ({description})";
        var defaultExit = outside[0];
        var falseIds = exits[defaultExit];
        var trueIds = exits.Where(pair => pair.Key != defaultExit).SelectMany(static pair => pair.Value).ToHashSet();
        if (falseIds.Any(expected.Contains) || !trueIds.SetEquals(expected))
            return $"the true set {DescribeIds(trueIds)} is not vanilla_id {DescribeIds(expected)} ({description})";
        var trueExits = exits.Count - 1;
        if (singleTrueExit && trueExits != 1)
            return $"one flag, but the vanilla ids take {trueExits} exits ({description}); give one flag per exit (\"a|b\")";
        evidence = $"default {DescribeExit(defaultExit)}; " + string.Join(", ",
            exits.Where(pair => pair.Key != defaultExit).Select(static pair => $"{DescribeExit(pair.Key)} {DescribeIds(pair.Value)}"));
        return null;
    }

    private static string? ProveTree(QuirkRow quirk, GuestCode code, GuestWord word, out string evidence)
    {
        evidence = string.Empty;
        if (!word.IsCompareImmediate)
            return $"{word.Address:X8} is not a cmpwi / cmplwi (the first compare of the tree)";
        var start = quirk.SpanStart!.Value;
        var end = quirk.SpanEnd!.Value;
        var register = word.A;
        // A span may call the getter that produced the id again (bl X right before the tree, the same bl inside it).
        uint? getter = GuestWords.At(code, start - 4) is { IsCall: true, IsBranch: true } before ? before.BranchTarget : null;
        var (exits, refusal) = Exits(code, IdDomain(quirk.VanillaIds), id => GuestProofs.Run(code, start, register, id, pc => pc >= start && pc < end, reloadCall: getter));
        if (refusal is not null)
            return refusal;
        var flags = quirk.Flag.Split('|').Length;
        return MatchExits(exits!, quirk.VanillaIds.ToHashSet(), singleTrueExit: flags == 1, out evidence);
    }

    /// <summary>The implicit span of a split or range compare: from the compare to its first branch on the compare's CR field.</summary>
    private static (Dictionary<uint, List<uint>>? Exits, string? Refusal) CompareExits(GuestCode code, GuestWord word, Loading.AddressRange function)
    {
        var field = word.Crf;
        return Exits(code, IdDomain([]), id => GuestProofs.Run(code, word.Address, word.A, id, function.Contains,
            stopAfter: branch => branch.TestsCondition && branch.Bi >> 2 == field, maxSteps: 64));
    }

    private static string? ProveSplit(QuirkRow quirk, GuestCode code, GuestWord word, Loading.AddressRange function, out string evidence)
    {
        if (ProveCompare(quirk, word, quirk.VanillaIds[0], out evidence) is { } refusal)
            return refusal;
        var compare = evidence;
        var first = quirk.Ranges[0];
        var limit = quirk.VanillaIds[0];
        var truth = quirk.Branch switch
        {
            "lt" => (Func<uint, bool>)(id => id < limit),
            "le" => id => id <= limit,
            "gt" => id => id > limit,
            _ => id => id >= limit
        };
        var expected = Enumerable.Range(0, 0x100).Select(static id => (uint)id).Where(truth).ToHashSet();
        var firstRange = Enumerable.Range(0, 0x100).Select(static id => (uint)id)
            .Where(id => id >= first.Start && (first.End < 0 || id < first.End)).ToHashSet();
        if (!firstRange.SetEquals(expected))
            return $"ranges[0] [0x{first.Start:X}, {(first.End < 0 ? "limit" : $"0x{first.End:X}")}) is not the vanilla {quirk.Branch} 0x{limit:X} set";
        var (exits, exitRefusal) = CompareExits(code, word, function);
        if (exitRefusal is not null)
            return exitRefusal;
        if (MatchExits(exits!, expected, singleTrueExit: true, out var exitEvidence) is { } mismatch)
            return mismatch;
        evidence = $"{compare}; {exitEvidence}";
        return null;
    }

    private static string? ProveRange(QuirkRow quirk, GuestCode code, GuestWord word, Loading.AddressRange function, out string evidence)
    {
        if (ProveCompare(quirk, word, quirk.Lo!.Value, out evidence) is { } refusal)
            return refusal;
        var compare = evidence;
        var low = quirk.Lo!.Value;
        var expected = Enumerable.Range((int)low, 0x100 - (int)Math.Min(low, 0x100)).Select(static id => (uint)id).ToHashSet();
        var (exits, exitRefusal) = CompareExits(code, word, function);
        if (exitRefusal is not null)
            return exitRefusal;
        if (MatchExits(exits!, expected, singleTrueExit: true, out var exitEvidence) is { } mismatch)
            return mismatch;
        evidence = $"{compare}; vanilla >= 0x{low:X}: {exitEvidence}; rewritten to [0x{low:X}, 0x{quirk.Hi:X})";
        return null;
    }

    private static string? ProveArith(QuirkRow quirk, GuestCode code, GuestWord word, out string evidence)
    {
        evidence = string.Empty;
        if (!word.IsSubfic)
            return $"{word.Address:X8} ({GuestWords.Disassemble(code, word.Address)}) is not a subfic";
        var vanilla = quirk.VanillaIds[0];
        if (word.Simm != vanilla)
            return $"the subfic holds 0x{word.Simm:X}, not 0x{vanilla:X}";
        var runs = new List<GuestRun>();
        for (uint id = 0; id <= 0xFF; id++)
        {
            runs.Add(GuestProofs.Run(code, word.Address, word.A, id, _ => true, maxSteps: 12,
                stopBefore: next => next.IsBranch || next.IsConditionalBranch || next.IsBranchToRegister || next.IsCall));
        }
        var steps = runs[0].Steps.Count;
        for (var index = 0; index < steps; index++)
        {
            var (address, register, _) = runs[0].Steps[index];
            var values = new uint[0x100];
            var aligned = true;
            for (var id = 0; id <= 0xFF; id++)
            {
                if (runs[id].Steps.Count <= index || runs[id].Steps[index].Address != address || runs[id].Steps[index].Register != register)
                {
                    aligned = false;
                    break;
                }
                values[id] = runs[id].Steps[index].Value;
            }
            if (!aligned || values.Any(static value => value > 1))
                continue;
            var ones = Enumerable.Range(0, 0x100).Where(id => values[id] == 1).Select(static id => (uint)id).ToArray();
            if (ones.Length == 1 && ones[0] == vanilla)
            {
                evidence = $"subfic 0x{vanilla:X}; r{register} at {address:X8} = (id == 0x{vanilla:X})";
                return null;
            }
            if (ones.Length == 0xFF && !ones.Contains(vanilla))
            {
                evidence = $"subfic 0x{vanilla:X}; r{register} at {address:X8} = (id != 0x{vanilla:X})";
                return null;
            }
        }
        return $"no register of the straight line after {word.Address:X8} computes id == 0x{vanilla:X} or its negation";
    }

    /// <summary>
    /// The proof of a <c>remap</c> row (phase 9 step 8, L8): <c>at</c> is a <c>cmpwi</c> / <c>cmplwi</c> of a register with
    /// an immediate in the key's range, or an <c>addi rD, rA, -imm</c> of one; the instructions the row selects (at, or
    /// every compare / subi of that register in <c>span</c>, <see cref="TableCodePlan.RemapSelection"/>) hold exactly
    /// <c>vanilla_id</c> in address order; and every selected subi feeds a <c>cmplwi rD, n</c> right after it (the bound of
    /// a switch or a range test), so its result is only a switch index or a range test. A kept row is proved the same way.
    /// </summary>
    private static string? ProveRemap(QuirkRow quirk, GuestCode code, out string evidence)
    {
        evidence = string.Empty;
        var selected = TableCodePlan.RemapSelection(quirk, code);
        if (selected is null)
            return $"{quirk.At:X8} ({GuestWords.Disassemble(code, quirk.At)}) is not a compare or subi of an id in the {quirk.Key} remap range";
        var immediates = selected.Select(static item => item.Immediate).ToArray();
        if (!immediates.SequenceEqual(quirk.VanillaIds))
            return $"the selected instructions hold {DescribeList(immediates)}, not vanilla_id {DescribeList(quirk.VanillaIds)}";
        foreach (var (at, word, _) in selected.Where(static item => item.Word.IsAddi))
        {
            if (GuestWords.At(code, at + 4) is not { } next || next.Op != 10 || (next.D & 1) != 0 || next.A != word.D)
                return $"the subi at {at:X8} does not feed a cmplwi r{word.D} (a switch bound or range test) right after it";
        }
        evidence = $"r{selected[0].Word.A}: " + string.Join(", ", selected.Select(static item =>
            $"{item.At:X8} {(item.Word.IsAddi ? "subi" : item.Word.Op == 11 ? "cmpwi" : "cmplwi")} 0x{item.Immediate:X}"));
        return null;
    }

    private static string DescribeList(IEnumerable<uint> ids) => "[" + string.Join(", ", ids.Select(static id => $"0x{id:X}")) + "]";

    /// <summary>
    /// The remap census (phase 9 step 8): for every key with a <c>remap</c> row, every instruction of the text that tests the
    /// key's range (<see cref="TableCodePlan.RemapImmediate"/>: a compare with an immediate in it, or an <c>addi rD, rA,
    /// -imm</c> with rA not r1 / r2 / r13 whose rA was not just formed by a <c>lis</c> / <c>addis</c>, the low half of an
    /// address) must be selected by a remap row of the key, rewritten or kept (<c>kept = "..."</c> with its reason). A new
    /// test that no row covers fails check-tables. Returns the problems and the number of instructions covered.
    /// </summary>
    internal static (IReadOnlyList<string> Problems, int Covered) RemapCensus(TablesManifest manifest, GuestCode code)
    {
        var problems = new List<string>();
        var covered = 0;
        foreach (var key in manifest.Quirks.Where(static quirk => quirk.Test == QuirkTest.Remap).Select(static quirk => quirk.Key).Distinct().Order(StringComparer.Ordinal))
        {
            if (!TablesManifest.RemapKeys.TryGetValue(key, out var range))
                continue;
            var selectedBy = new Dictionary<uint, int>();
            foreach (var quirk in manifest.Quirks.Where(quirk => quirk.Test == QuirkTest.Remap && quirk.Key == key))
            {
                foreach (var item in TableCodePlan.RemapSelection(quirk, code) ?? [])
                    selectedBy[item.At] = selectedBy.GetValueOrDefault(item.At) + 1;
            }
            foreach (var (at, count) in selectedBy.Where(static pair => pair.Value > 1))
                problems.Add($"remap census: {at:X8} is selected by {count} {key} remap rows");
            foreach (var text in code.Text)
            {
                for (var at = text.Start; at < text.End; at += 4)
                {
                    if (GuestWords.At(code, at) is not { } word || TableCodePlan.RemapImmediate(word, range.Lo, range.Hi) is null)
                        continue;
                    if (word.IsAddi && (word.A is 1 or 2 or 13 || FormsAddressHigh(code, at, word.A)))
                        continue;
                    if (code.FunctionOf(at) is not { } function)
                        continue;
                    if (selectedBy.ContainsKey(at))
                    {
                        covered++;
                        continue;
                    }
                    problems.Add($"remap census: {at:X8} ({GuestWords.Disassemble(code, at)}) in {code.Describe(function)} tests the {key} range " +
                        $"[0x{range.Lo:X}, 0x{range.Hi:X}) and no remap row selects it (add a remap row, or one with kept = \"<reason>\")");
                }
            }
        }
        return (problems, covered);
    }

    /// <summary>The nearest earlier writer of <paramref name="register"/> in the straight line (up to 32 instructions, inside
    /// the function) is a <c>lis</c> or <c>addis</c>: the addi completes an address, it does not subtract an id.</summary>
    private static bool FormsAddressHigh(GuestCode code, uint address, int register)
    {
        var start = code.FunctionOf(address) ?? address;
        for (var step = 1; step <= 32 && address - 4u * (uint)step >= start; step++)
        {
            if (GuestWords.At(code, address - 4u * (uint)step) is not { } before)
                return false;
            if ((before.GprWrites & (1u << register)) != 0)
                return before.Op == 15;
            if (before.IsBranch || before.IsBranchToRegister)
                return false;
        }
        return false;
    }

    private static string? ProveMask(QuirkRow quirk, GuestCode code, GuestFoldIndex folds, GuestWord word, out string evidence)
    {
        evidence = string.Empty;
        if (!word.IsSlw)
            return $"{word.Address:X8} ({GuestWords.Disassemble(code, word.Address)}) is not an slw";
        var one = ValueBefore(code, folds, word.Address, word.D);
        if (one != 1)
            return $"the slw shifts r{word.D}, which is {(one is { } value ? $"0x{value:X}" : "not a known constant")}, not 1";
        var bits = quirk.VanillaIds.Aggregate(0u, static (mask, id) => id < 32 ? mask | (1u << (int)id) : mask);
        if (quirk.VanillaIds.Any(static id => id >= 32))
            return "a mask quirk tests ids below 0x20 only";
        if (bits != quirk.Mask)
            return $"mask 0x{quirk.Mask:X} is not the bits of vanilla_id (0x{bits:X})";
        var result = word.A;
        for (var step = 1; step <= 16; step++)
        {
            var at = word.Address + (uint)(4 * step);
            if (GuestWords.At(code, at) is not { } next)
                break;
            uint? tested = null;
            string? form = null;
            if (next.Op == 28 && next.D == result) { tested = next.Uimm; form = "andi."; }
            else if (next.Op == 29 && next.D == result) { tested = (uint)next.Uimm << 16; form = "andis."; }
            else if (next.Op == 21 && next.D == result && next.Sh == 0) { tested = GuestWords.RotateMask(next.Mb, next.Me); form = next.Rc ? "rlwinm." : "rlwinm"; }
            else if (next.Op == 31 && next.Xo10 == 28 && (next.D == result || next.B == result))
            {
                tested = ValueBefore(code, folds, at, next.D == result ? next.B : next.D);
                form = next.Rc ? "and." : "and";
            }
            if (tested == quirk.Mask && (quirk.Form is null || quirk.Form == form))
            {
                evidence = $"slw of 1 by r{word.B}; {form} 0x{tested:X} at {at:X8} = bits of {DescribeIds(quirk.VanillaIds)}";
                return null;
            }
            if ((next.GprWrites & (1u << result)) != 0)
                break;
        }
        return $"no and / andi. / andis. / rlwinm with 0x{quirk.Mask:X}{(quirk.Form is { } wanted ? $" ({wanted})" : string.Empty)} reads the slw result r{result} in the 16 instructions after it";
    }

    /// <summary>The constant <paramref name="register"/> holds before <paramref name="address"/>: its nearest earlier writer in the straight line, by the fold index or a <c>li</c>.</summary>
    private static uint? ValueBefore(GuestCode code, GuestFoldIndex folds, uint address, int register)
    {
        for (var step = 1; step <= 24; step++)
        {
            var at = address - (uint)(4 * step);
            if (GuestWords.At(code, at) is not { } word)
                return null;
            if ((word.GprWrites & (1u << register)) == 0)
                continue;
            if (word.IsLi && word.D == register)
                return (uint)(int)word.Simm;
            var fold = folds.At(at).FirstOrDefault(fold => fold.Kind == GuestFoldKind.Value && fold.Register == $"r{register}");
            return fold?.Value;
        }
        return null;
    }

    // ------------------------------------------------------------------
    // Unmapped
    // ------------------------------------------------------------------

    private static TablesCheckRow CheckUnmapped(UnmappedRow row, GuestCode code)
    {
        var problems = new List<string>();
        InFunction(code, row.At, "at", problems);
        if (!code.IsFunctionStart(row.Entry))
            problems.Add($"entry 0x{row.Entry:X8} is not a MAP.txt function start");
        var evidence = $"{row.Fallback} {row.Hook} ({row.Kind}), entry {code.Describe(row.Entry)}";
        return new TablesCheckRow("unmapped", $"{Hex(row.At)} {row.Hook}", row.Line, problems, [], evidence);
    }

    // ------------------------------------------------------------------
    // The matching rule
    // ------------------------------------------------------------------

    private static (List<UnlistedFold> Unlisted, List<EndConstant> Ends) MatchingRule(TablesManifest manifest, GuestCode code, GuestFoldIndex folds)
    {
        var unlisted = new List<UnlistedFold>();
        var ends = new List<EndConstant>();
        var listed = manifest.Tables.ToDictionary(
            static table => table,
            static table => table.Sites.Concat(table.Anchors).Concat(table.EndSites).ToHashSet());
        var readerFunctions = manifest.Tables.ToDictionary(
            static table => table,
            table => table.Readers.Select(code.FunctionOf).OfType<uint>().ToHashSet());
        var ordered = manifest.Tables.OrderBy(static table => table.Address).ToArray();

        bool Accepts(TableRow table, GuestFold fold) =>
            listed[table].Contains(fold.Address) ||
            fold.Kind == GuestFoldKind.EffectiveAddress && readerFunctions[table].Contains(fold.Function) ||
            fold.Sources.Any(source => source + UpdateLoopSlack >= table.Address && source < table.End);

        foreach (var address in folds.ByAddress.Keys.Order())
        {
            foreach (var fold in folds.At(address))
            {
                var holders = ordered.Where(table => table.Contains(fold.Value)).ToArray();
                if (holders.Length > 0)
                {
                    if (!holders.Any(table => Accepts(table, fold)))
                    {
                        unlisted.Add(new UnlistedFold(address, fold.Function, code.Describe(fold.Function),
                            holders.Select(table => $"{table.Name} +0x{fold.Value - table.Address:X}").ToArray(),
                            fold.Value, fold.Kind, GuestWords.Disassemble(code, address)));
                    }
                    continue;
                }
                foreach (var table in ordered.Where(table => table.End == fold.Value))
                {
                    if (!listed[table].Contains(address) && !Accepts(table, fold))
                        ends.Add(new EndConstant(address, code.Describe(fold.Function), table.Name, fold.Value, GuestWords.Disassemble(code, address)));
                }
            }
        }
        return (unlisted.DistinctBy(static fold => (fold.Address, fold.Value)).ToList(),
            ends.DistinctBy(static end => (end.Address, end.Table)).ToList());
    }

    // ------------------------------------------------------------------
    // Runtime source scan
    // ------------------------------------------------------------------

    private static readonly Regex HexLiteral = new(@"\b0[xX](?<value>[0-9A-Fa-f]{8})[uU]?\b", RegexOptions.CultureInvariant);
    private static readonly string[] SourceExtensions = [".cpp", ".cc", ".c", ".h", ".hpp", ".inc", ".inl"];

    public static IReadOnlyList<RuntimeLiteral> ScanRuntime(TablesManifest manifest, string runtimeSourceDirectory)
    {
        var literals = new List<RuntimeLiteral>();
        var root = Path.GetFullPath(runtimeSourceDirectory);
        if (!Directory.Exists(root))
            return literals;
        var tables = manifest.Tables.OrderBy(static table => table.Address).ToArray();
        // runtime/src and, since phase 4 step 2, runtime/include (a header constant is read as often as a source one).
        var include = Path.GetFullPath(Path.Combine(root, "..", "include"));
        var roots = Path.GetFileName(root.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)) == "src" && Directory.Exists(include)
            ? new[] { root, include }
            : new[] { root };
        foreach (var file in roots.SelectMany(static directory => Directory.EnumerateFiles(directory, "*", SearchOption.AllDirectories)
                     .Where(static path => SourceExtensions.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase))
                     .Order(StringComparer.Ordinal)))
        {
            var relative = (file.StartsWith(include, StringComparison.OrdinalIgnoreCase) && include != root
                ? "../include/" + Path.GetRelativePath(include, file)
                : Path.GetRelativePath(root, file)).Replace('\\', '/');
            var lineNumber = 0;
            foreach (var line in File.ReadLines(file))
            {
                lineNumber++;
                foreach (Match match in HexLiteral.Matches(line))
                {
                    var value = uint.Parse(match.Groups["value"].Value, NumberStyles.HexNumber, CultureInfo.InvariantCulture);
                    if (tables.FirstOrDefault(table => table.Contains(value)) is { } table)
                        literals.Add(new RuntimeLiteral(relative, lineNumber, value, $"{table.Name} +0x{value - table.Address:X}",
                            line.Contains(VanillaMarker, StringComparison.Ordinal),
                            line.Contains("tables::Resolve(", StringComparison.Ordinal) || line.Contains("tables::Address(", StringComparison.Ordinal),
                            table.Relocate));
                }
            }
        }
        return literals;
    }

    // ------------------------------------------------------------------
    // Output
    // ------------------------------------------------------------------

    public static string SummaryJson(TablesCheckResult result)
    {
        var manifest = result.Manifest;
        var rows = result.Rows;
        int Count(string kind) => rows.Count(row => row.Kind == kind);
        int Bad(string kind) => rows.Count(row => row.Kind == kind && !row.Ok);
        return "{" + string.Join(",",
            $"\"tables\":{Count("table")}",
            $"\"relocated\":{manifest?.RelocatedCount ?? 0}",
            $"\"in_place\":{(manifest is null ? 0 : manifest.Tables.Count - manifest.RelocatedCount)}",
            $"\"bounds\":{Count("bound")}",
            $"\"quirks\":{Count("quirk")}",
            $"\"unmapped\":{Count("unmapped")}",
            $"\"limits\":{Count("limit")}",
            $"\"record_fields\":{Count("record_field")}",
            $"\"sites\":{manifest?.SiteCount ?? 0}",
            $"\"anchors\":{manifest?.Tables.Sum(static table => table.Anchors.Count) ?? 0}",
            $"\"end_sites\":{manifest?.Tables.Sum(static table => table.EndSites.Count) ?? 0}",
            $"\"ok\":{rows.Count(static row => row.Ok)}",
            $"\"bad\":{result.Bad}",
            $"\"bad_rows\":{{\"table\":{Bad("table")},\"bound\":{Bad("bound")},\"limit\":{Bad("limit")},\"quirk\":{Bad("quirk")},\"unmapped\":{Bad("unmapped")}}}",
            $"\"unlisted\":{result.Unlisted.Count}",
            $"\"end_constants\":{result.EndConstants.Count}",
            $"\"warnings\":{result.Warnings}",
            $"\"runtime_literals\":{result.RuntimeLiterals.Count}",
            $"\"runtime_literals_vanilla\":{result.RuntimeLiterals.Count(static literal => literal.MarkedVanilla)}",
            $"\"runtime_literals_moved\":{result.RuntimeLiterals.Count(static literal => literal.Moved)}",
            $"\"runtime_literals_open\":{result.RuntimeLiterals.Count(static literal => !literal.Settled)}",
            $"\"functions\":{result.Functions}",
            $"\"unliftable\":{result.Unliftable.Count}",
            result.Region is { } region
                ? $"\"region\":{{\"base\":\"{region.Base:X8}\",\"size\":\"{region.Size:X}\",\"end\":\"{(ulong)region.Base + region.Size:X8}\",\"copies\":{region.Copies},\"ok\":{(region.Ok ? "true" : "false")}}}"
                : "\"region\":null",
            result.Rewrites is { } rewrites
                ? $"\"rewrites\":{{\"bound_words\":{rewrites.BoundWords},\"kept_bounds\":{rewrites.KeptBounds},\"end_words\":{rewrites.EndWords},\"quirks\":{rewrites.Quirks}," +
                  $"\"kept_quirks\":{rewrites.KeptQuirks},\"instructions\":{rewrites.Instructions},\"flag_tables\":{rewrites.FlagTables},\"split_tables\":{rewrites.SplitTables}," +
                  $"\"mask_tables\":{rewrites.MaskTables},\"remap_tables\":{rewrites.RemapTables},\"remap_census\":{rewrites.RemapCovered}," +
                  $"\"words\":\"{rewrites.WordsStart:X8}-{rewrites.WordsEnd:X8}\"}}"
                : "\"rewrites\":null") + "}";
    }

    public static string ListLine(TablesCheckRow row) =>
        $"{(row.Ok ? "ok " : "BAD")} {row.Kind,-12} {row.Id} :: {(row.Ok ? row.Evidence : string.Join("; ", row.Problems))}" +
        (row.Warnings.Count > 0 ? $" [warn: {string.Join("; ", row.Warnings)}]" : string.Empty);

    public static string UnlistedLine(UnlistedFold fold) =>
        $"BAD unlisted     {fold.Address:X8} {(fold.Kind == GuestFoldKind.EffectiveAddress ? "ea   " : "value")} {Hex(fold.Value)} in {string.Join(" / ", fold.Tables)} :: {fold.FunctionName}: {fold.Disassembly}";

    /// <summary>The unlisted constants as rows ready for <c>tables.toml</c> (<c>--table-audit</c>).</summary>
    public static IEnumerable<string> AuditLines(TablesCheckResult result)
    {
        foreach (var group in result.Unlisted.GroupBy(static fold => fold.Tables[0].Split(' ')[0]).OrderBy(static group => group.Key, StringComparer.Ordinal))
        {
            yield return $"# {group.Key}: sites or anchors";
            foreach (var fold in group.OrderBy(static fold => fold.Address))
                yield return $"  0x{fold.Address:X8},   # {fold.FunctionName}: {fold.Disassembly} = {Hex(fold.Value)} ({fold.Tables[0]}{(fold.Kind == GuestFoldKind.EffectiveAddress ? ", effective address" : string.Empty)})";
        }
        foreach (var end in result.EndConstants.OrderBy(static end => end.Address))
            yield return $"# {end.Table}: end constant 0x{end.Value:X8} at 0x{end.Address:X8} ({end.FunctionName}: {end.Disassembly}): end_sites after review, or the start of the next object";
    }

    public static string Json(TablesCheckResult result)
    {
        var output = new StringBuilder();
        output.Append("{\"summary\":").Append(SummaryJson(result)).Append(",\"problems\":[");
        output.Append(string.Join(",", result.Problems.Select(JsonString)));
        output.Append("],\"rows\":[");
        output.Append(string.Join(",", result.Rows.Select(static row =>
            $"{{\"kind\":\"{row.Kind}\",\"id\":{JsonString(row.Id)},\"line\":{row.Line},\"ok\":{(row.Ok ? "true" : "false")}," +
            $"\"evidence\":{JsonString(row.Evidence)},\"problems\":[{string.Join(",", row.Problems.Select(JsonString))}]," +
            $"\"warnings\":[{string.Join(",", row.Warnings.Select(JsonString))}]}}")));
        output.Append("],\"unlisted\":[");
        output.Append(string.Join(",", result.Unlisted.Select(static fold =>
            $"{{\"address\":\"{fold.Address:X8}\",\"function\":{JsonString(fold.FunctionName)},\"value\":\"{fold.Value:X8}\"," +
            $"\"kind\":\"{(fold.Kind == GuestFoldKind.EffectiveAddress ? "ea" : "value")}\",\"tables\":[{string.Join(",", fold.Tables.Select(JsonString))}]," +
            $"\"disassembly\":{JsonString(fold.Disassembly)}}}")));
        output.Append("],\"end_constants\":[");
        output.Append(string.Join(",", result.EndConstants.Select(static end =>
            $"{{\"address\":\"{end.Address:X8}\",\"function\":{JsonString(end.FunctionName)},\"table\":{JsonString(end.Table)},\"value\":\"{end.Value:X8}\",\"disassembly\":{JsonString(end.Disassembly)}}}")));
        output.Append("],\"runtime_literals\":[");
        output.Append(string.Join(",", result.RuntimeLiterals.Select(static literal =>
            $"{{\"file\":{JsonString(literal.File)},\"line\":{literal.Line},\"value\":\"{literal.Value:X8}\",\"table\":{JsonString(literal.Table)},\"vanilla\":{(literal.MarkedVanilla ? "true" : "false")},\"moved\":{(literal.Moved ? "true" : "false")}}}")));
        output.Append("],\"unliftable\":[");
        output.Append(string.Join(",", result.Unliftable.Select(static item => $"{{\"function\":\"{item.Function:X8}\",\"reason\":{JsonString(item.Reason)}}}")));
        return output.Append("]}").ToString();
    }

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
