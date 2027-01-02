using System.Globalization;
using Translator.Core.Ir;
using Translator.Core.Loading;

namespace Translator.Core.Tables;

/// <summary>The IR form of one bound or quirk rewrite (docs/mod-system-phase4.md step 4, G7 / G8).</summary>
public enum TableCodeForm
{
    /// <summary><c>cmpwi</c> / <c>cmplwi crN, rA, vanilla</c>: <c>rA</c> is compared with the word.</summary>
    BoundCompare,
    /// <summary><c>li rD, vanilla</c> (a count, also the <c>li</c> of an <c>mtctr</c>): <c>rD</c> = the word.</summary>
    BoundLi,
    /// <summary><c>addi rD, rA, vanilla</c> (a count): <c>rD = rA + word</c>.</summary>
    BoundAddi,
    /// <summary>An <c>eq</c> compare, a compare of a <c>tree</c> span, or a <c>split</c> / <c>range</c> compare: the compare
    /// reads a synthetic id instead of the id register.</summary>
    QuirkCompare,
    /// <summary>An instruction of an <c>arith</c> chain (the <c>subfic</c> and the instructions after it that read the id):
    /// every read of the id register reads the synthetic id.</summary>
    QuirkChain,
    /// <summary>A <c>mask</c> <c>slw</c>: <c>rD</c> = the mask word of the id for ids 0-0xFF.</summary>
    Mask,
    /// <summary>A <c>remap</c> compare (<c>cmpwi</c> / <c>cmplwi rA, imm</c>) or <c>subi rD, rA, imm</c> (phase 9 step 8, L8):
    /// the instruction reads <c>base_of(rA)</c> instead of <c>rA</c>.</summary>
    Remap
}

/// <summary>
/// How a quirk rewrite forms its synthetic id <c>s</c> from the id <c>x</c> (G8: the flag bytes are read inline, a byte
/// table per registry field, index <c>x</c> for <c>x</c> below 0x100, 0 above):
/// <list type="bullet">
/// <item><see cref="Exact"/> (eq, arith): <c>e</c> = (field byte of <c>x</c> == value), <c>q</c> = (<c>x</c> == vanilla);
/// <c>s = x</c> when <c>e == q</c>, else <c>vanilla</c> (<c>e</c>) or <c>vanilla ^ 1</c> (not <c>e</c>). So every register
/// and CR bit is the vanilla one wherever the flag agrees with vanilla, and the test's outcome is the flag's.</item>
/// <item><see cref="Tree"/>: the first flag of the row that is set picks its exit's representative id, none the default
/// exit's; <c>s</c> = that id for <c>x</c> below 0x100, <c>x</c> above. The span only compares and branches, and the CR
/// fields it writes are dead at every exit (proved), so only the exit is observable.</item>
/// <item><see cref="Split"/> (split, range): <c>f</c> = the split table's byte of <c>x</c> (<see cref="ForceOut"/> above
/// 0xFF); <c>s = f ? Target : x</c>.</item>
/// <item><see cref="Remap"/> (remap, phase 9 step 8): <c>h</c> = the halfword of <c>x</c> in the key's remap table
/// (<see cref="SplitTable"/> holds its address; 0 for <c>x</c> at or above the table's <see cref="Target"/> entries);
/// <c>s = h != 0 ? h : x</c>, so a table entry 0 (every id without a base) is the identity.</item>
/// <item><see cref="BitTree"/> (phase 9 step 9, an <c>object_type</c> tree): <c>f</c> = bit <c>x &amp; 7</c> of byte
/// <c>x &gt;&gt; 3</c> of the bit table (<c>Flags[0].Table</c>) for <c>x</c> below 0x10000; <c>s = f ? Rep : DefaultRep</c>
/// below 0x10000, <c>x</c> above.</item>
/// </list>
/// </summary>
public sealed record TableSynthetic(
    TableSyntheticKind Kind,
    uint Vanilla,
    IReadOnlyList<(uint Table, uint Value, uint Rep)> Flags,
    uint DefaultRep,
    uint SplitTable,
    bool ForceOut,
    uint Target)
{
    public static TableSynthetic Exact(uint table, uint value, uint vanilla) =>
        new(TableSyntheticKind.Exact, vanilla, [(table, value, vanilla)], 0, 0, false, 0);

    public static TableSynthetic Tree(IReadOnlyList<(uint Table, uint Value, uint Rep)> flags, uint defaultRep) =>
        new(TableSyntheticKind.Tree, 0, flags, defaultRep, 0, false, 0);

    public static TableSynthetic Split(uint table, bool forceOut, uint target) =>
        new(TableSyntheticKind.Split, 0, [], 0, table, forceOut, target);

    public static TableSynthetic Remap(uint table, uint entries) =>
        new(TableSyntheticKind.Remap, 0, [], 0, table, false, entries);

    public static TableSynthetic BitTree(uint table, uint rep, uint defaultRep) =>
        new(TableSyntheticKind.BitTree, 0, [(table, 1, rep)], defaultRep, 0, false, 0);
}

public enum TableSyntheticKind
{
    Exact,
    Tree,
    Split,
    Remap,
    BitTree
}

/// <summary>One rewrite of a bound or quirk instruction.</summary>
/// <param name="Register">The id register (quirks), the count's destination (li / addi), or the mask's destination.</param>
/// <param name="Word">The bound's word, or the mask's word table.</param>
/// <param name="Source">The <c>slw</c>'s shifted register and shift register of a mask (<c>Register</c> = its destination).</param>
public sealed record TableCodeRewrite(
    uint Address,
    TableCodeForm Form,
    string What,
    string Register,
    uint Word,
    TableSynthetic? Synthetic = null,
    string? ShiftRegister = null);

/// <summary>What an entries bound walks (the runtime's word: an order table holds only the entries its system's hook appends).</summary>
public sealed record TableBoundWalk(uint At, TableFill? Fill, string? Table);

/// <summary>
/// The bound and quirk rewrites of phase 4 step 4 (docs/mod-system-phase4.md G7-G9), proved on the code. Each row the
/// words layout rewrites (<see cref="TablesWords"/>) becomes one or more <see cref="TableCodeRewrite"/>s at guest
/// instructions; a row whose instruction does not have the expected form, or a tree whose span does more than compare
/// and branch or whose CR fields are read at an exit, fails the build (check-tables lists the same refusals).
/// </summary>
public sealed class TableCodePlan
{
    private TableCodePlan(IReadOnlyList<TableCodeRewrite> rewrites, IReadOnlyList<TableBoundWalk> walks, IReadOnlyList<string> problems,
        IReadOnlyDictionary<uint, string> evidence)
    {
        Rewrites = rewrites;
        Walks = walks;
        Problems = problems;
        Evidence = evidence;
    }

    public IReadOnlyList<TableCodeRewrite> Rewrites { get; }
    public IReadOnlyList<TableBoundWalk> Walks { get; }
    public IReadOnlyList<string> Problems { get; }
    /// <summary>Per row address, how it is rewritten (check-tables' evidence).</summary>
    public IReadOnlyDictionary<uint, string> Evidence { get; }

    /// <param name="folds">The fold index of the rows' functions: every rewritten quirk row is proved first, as
    /// check-tables proves it (G9; the mask proof reads the slw's 1 from it or a li); null skips the proofs (tests).</param>
    public static TableCodePlan Build(TablesManifest manifest, TablesLayout layout, GuestCode code, GuestFoldIndex? folds = null)
    {
        var words = layout.Words;
        var rewrites = new List<TableCodeRewrite>();
        var walks = new List<TableBoundWalk>();
        var problems = new List<string>();
        var evidence = new Dictionary<uint, string>();
        void Note(uint at, string text) => evidence[at] = evidence.TryGetValue(at, out var old) ? old + "; " + text : text;

        foreach (var word in words.Bounds)
        {
            var bound = word.Bound;
            var what = $"bound {bound.Key} {TablesManifest.OverName(bound.Over)}/{TablesManifest.BodyName(bound.Body)} 0x{bound.Vanilla:X}";
            if (GuestWords.At(code, bound.At) is not { } instruction)
            {
                problems.Add($"bound 0x{bound.At:X8}: no code");
                continue;
            }
            if (instruction.IsCompareImmediate && instruction.CompareImmediate == bound.Vanilla)
            {
                rewrites.Add(new TableCodeRewrite(bound.At, TableCodeForm.BoundCompare, what, $"r{instruction.A}", word.Address));
                Note(bound.At, $"compare with word 0x{word.Address:X8}");
            }
            else if (instruction.IsLi && instruction.Simm == bound.Vanilla)
            {
                rewrites.Add(new TableCodeRewrite(bound.At, TableCodeForm.BoundLi, what, $"r{instruction.D}", word.Address));
                Note(bound.At, $"li = word 0x{word.Address:X8}");
            }
            else if (instruction.IsAddi && instruction.Simm == bound.Vanilla)
            {
                rewrites.Add(new TableCodeRewrite(bound.At, TableCodeForm.BoundAddi, what, $"r{instruction.D}", word.Address));
                Note(bound.At, $"addi of word 0x{word.Address:X8}");
            }
            else if (instruction.IsMtctr && GuestWords.LiBefore(code, bound.At, instruction.D) is { } li && li.Value == bound.Vanilla)
            {
                rewrites.Add(new TableCodeRewrite(li.Address, TableCodeForm.BoundLi, what, $"r{instruction.D}", word.Address));
                Note(bound.At, $"li at {li.Address:X8} = word 0x{word.Address:X8}");
            }
            else
            {
                problems.Add($"bound 0x{bound.At:X8} ({GuestWords.Disassemble(code, bound.At)}) is not a compare / li / addi / mtctr of vanilla 0x{bound.Vanilla:X}");
                continue;
            }
            if (bound.Over == BoundOver.Entries && bound.Body is BoundBody.Order or BoundBody.Read)
            {
                // The table the count walks: the key's table with a site in the bound's function.
                var function = code.FunctionOf(bound.At);
                var tables = manifest.Tables
                    .Where(table => table.Key == bound.Key && table.Sites.Concat(table.EndSites).Any(site => code.FunctionOf(site) == function))
                    .ToArray();
                var fills = tables.Select(static table => table.Fill).Distinct().ToArray();
                if (fills.Length > 1)
                    problems.Add($"bound 0x{bound.At:X8}: its function holds sites of tables with different fills ({string.Join(", ", tables.Select(static table => table.Name))})");
                walks.Add(new TableBoundWalk(bound.At, fills.Length == 1 ? fills[0] : null, tables.Length > 0 ? tables[0].Name : null));
                Note(bound.At, tables.Length > 0 ? $"walks {tables[0].Name} ({TablesManifest.FillName(tables[0].Fill)})" : "walks no mapped table");
            }
        }

        if (folds is not null)
        {
            foreach (var quirk in words.RewrittenQuirks)
            {
                if (TablesChecker.ProveQuirk(quirk, code, folds) is { } refusal)
                    problems.Add($"quirk 0x{quirk.At:X8} {TablesManifest.TestName(quirk.Test)} {quirk.Flag}: {refusal}");
            }
        }
        foreach (var quirk in words.RewrittenQuirks.Where(static quirk => quirk.Test is QuirkTest.Eq or QuirkTest.Arith or QuirkTest.Tree))
        {
            try
            {
                switch (quirk.Test)
                {
                    case QuirkTest.Eq:
                        PlanEq(quirk, words, code, rewrites, Note);
                        break;
                    case QuirkTest.Arith:
                        PlanArith(quirk, words, code, rewrites, Note);
                        break;
                    case QuirkTest.Tree when quirk.Key == TablesWords.ObjectTypeKey:
                        PlanBitTree(quirk, words, code, rewrites, Note);
                        break;
                    default:
                        PlanTree(quirk, words, code, rewrites, Note);
                        break;
                }
            }
            catch (InvalidDataException ex)
            {
                problems.Add(ex.Message);
            }
        }
        foreach (var table in words.SplitTables)
        {
            try
            {
                PlanSplit(table, code, rewrites, Note);
            }
            catch (InvalidDataException ex)
            {
                problems.Add(ex.Message);
            }
        }
        foreach (var quirk in words.RewrittenQuirks.Where(static quirk => quirk.Test == QuirkTest.Remap))
        {
            try
            {
                PlanRemap(quirk, words, code, rewrites, Note);
            }
            catch (InvalidDataException ex)
            {
                problems.Add(ex.Message);
            }
        }
        foreach (var table in words.MaskTables)
        {
            if (GuestWords.At(code, table.At) is not { IsSlw: true } slw)
            {
                problems.Add($"mask 0x{table.At:X8} is not an slw");
                continue;
            }
            rewrites.Add(new TableCodeRewrite(table.At, TableCodeForm.Mask, $"mask {table.Key} {string.Join("|", table.Rows.Select(static row => row.Flag))}",
                $"r{slw.A}", table.Address, ShiftRegister: $"r{slw.B}"));
            Note(table.At, $"r{slw.A} = mask word of r{slw.B} at 0x{table.Address:X8} below 0x100");
        }

        var duplicates = rewrites.GroupBy(static rewrite => rewrite.Address).Where(static group => group.Count() > 1).ToArray();
        foreach (var group in duplicates)
            problems.Add($"0x{group.Key:X8} is rewritten by {group.Count()} rows ({string.Join(", ", group.Select(static rewrite => rewrite.What))})");
        return new TableCodePlan(rewrites, walks, problems, evidence);
    }

    private static uint FlagTable(TablesWords words, QuirkRow quirk, string field) =>
        words.FlagTable(quirk.Key, field)?.Address ?? throw new InvalidDataException($"quirk 0x{quirk.At:X8}: no flag table for {quirk.Key}.{field}");

    private static void PlanEq(QuirkRow quirk, TablesWords words, GuestCode code, List<TableCodeRewrite> rewrites, Action<uint, string> note)
    {
        if (GuestWords.At(code, quirk.At) is not { IsCompareImmediate: true } compare || compare.CompareImmediate != quirk.VanillaIds[0])
            throw new InvalidDataException($"eq 0x{quirk.At:X8} ({GuestWords.Disassemble(code, quirk.At)}) is not a compare with 0x{quirk.VanillaIds[0]:X}");
        var (_, field, value, _) = TablesFlags.RowFlags(quirk)[0];
        var table = FlagTable(words, quirk, field);
        rewrites.Add(new TableCodeRewrite(quirk.At, TableCodeForm.QuirkCompare, $"eq {quirk.Key}.{quirk.Flag}", $"r{compare.A}", 0,
            TableSynthetic.Exact(table, value, quirk.VanillaIds[0])));
        note(quirk.At, $"cr{compare.Crf} from the synthetic id of r{compare.A} ({quirk.Key}.{field} at 0x{table:X8} == 0x{value:X})");
    }

    private static void PlanArith(QuirkRow quirk, TablesWords words, GuestCode code, List<TableCodeRewrite> rewrites, Action<uint, string> note)
    {
        if (GuestWords.At(code, quirk.At) is not { IsSubfic: true } subfic || subfic.Simm != quirk.VanillaIds[0])
            throw new InvalidDataException($"arith 0x{quirk.At:X8} ({GuestWords.Disassemble(code, quirk.At)}) is not a subfic of 0x{quirk.VanillaIds[0]:X}");
        var vanilla = quirk.VanillaIds[0];
        var idRegister = subfic.A;
        // The step at which a register holds (id == vanilla) or its negation (the proof of check-tables).
        var runs = new List<GuestRun>();
        for (uint id = 0; id <= 0xFF; id++)
        {
            runs.Add(GuestProofs.Run(code, quirk.At, idRegister, id, _ => true, maxSteps: 12,
                stopBefore: next => next.IsBranch || next.IsConditionalBranch || next.IsBranchToRegister || next.IsCall));
        }
        uint? proven = null;
        for (var index = 0; index < runs[0].Steps.Count && proven is null; index++)
        {
            var (address, register, _) = runs[0].Steps[index];
            var values = new uint[0x100];
            var aligned = true;
            for (var id = 0; id <= 0xFF && aligned; id++)
            {
                if (runs[id].Steps.Count <= index || runs[id].Steps[index].Address != address || runs[id].Steps[index].Register != register)
                    aligned = false;
                else
                    values[id] = runs[id].Steps[index].Value;
            }
            if (!aligned || values.Any(static value => value > 1))
                continue;
            var ones = Enumerable.Range(0, 0x100).Count(id => values[id] == 1);
            if ((ones == 1 && values[vanilla] == 1) || (ones == 0xFF && values[vanilla] == 0))
                proven = address;
        }
        if (proven is not { } end)
            throw new InvalidDataException($"arith 0x{quirk.At:X8}: no register of the straight line computes id == 0x{vanilla:X}");
        var (_, field, value, _) = TablesFlags.RowFlags(quirk)[0];
        var table = FlagTable(words, quirk, field);
        var synthetic = TableSynthetic.Exact(table, value, vanilla);
        var chain = new List<uint>();
        for (var at = quirk.At; at <= end; at += 4)
        {
            chain.Add(at);
            if (GuestWords.At(code, at) is { } word && (word.GprWrites & (1u << idRegister)) != 0)
                break;
        }
        foreach (var at in chain)
            rewrites.Add(new TableCodeRewrite(at, TableCodeForm.QuirkChain, $"arith {quirk.Key}.{quirk.Flag} (0x{quirk.At:X8})", $"r{idRegister}", 0, synthetic));
        note(quirk.At, $"r{idRegister} reads the synthetic id ({quirk.Key}.{field} at 0x{table:X8}) at {string.Join(", ", chain.Select(static at => at.ToString("X8", CultureInfo.InvariantCulture)))}; result at {end:X8}");
    }

    private static void PlanTree(QuirkRow quirk, TablesWords words, GuestCode code, List<TableCodeRewrite> rewrites, Action<uint, string> note)
    {
        var start = quirk.SpanStart!.Value;
        var end = quirk.SpanEnd!.Value;
        if (GuestWords.At(code, quirk.At) is not { IsCompareImmediate: true } first)
            throw new InvalidDataException($"tree 0x{quirk.At:X8} is not a compare");
        var idRegister = first.A;
        var function = code.FunctionRange(code.FunctionOf(quirk.At) ?? throw new InvalidDataException($"tree 0x{quirk.At:X8} is in no function"));
        // The span may only compare the id and branch (so the synthetic id changes nothing but the exit); an instruction
        // before its first branch (the scheduler's stores, 8005DF24) runs on every path whatever the id, so it may do
        // anything but write the id register, a CR field, or call.
        var compares = new List<uint>();
        var fields = 0;
        var branched = false;
        for (var at = start; at < end; at += 4)
        {
            if (GuestWords.At(code, at) is not { } word)
                throw new InvalidDataException($"tree 0x{quirk.At:X8}: no code at 0x{at:X8}");
            if (word.IsCompareImmediate && word.A == idRegister)
            {
                compares.Add(at);
                fields |= 1 << word.Crf;
            }
            else if ((word.IsConditionalBranch && !word.IsCall && !word.DecrementsCtr) || (word.IsBranch && !word.Lk))
            {
                branched = true;
            }
            else if (branched || word.IsCall || word.IsBranchToRegister || (word.GprWrites & (1u << idRegister)) != 0 ||
                     (word.CrWritesWhole | word.CrWritesPart) != 0)
            {
                throw new InvalidDataException($"tree 0x{quirk.At:X8}: {at:X8} ({GuestWords.Disassemble(code, at)}) is neither a compare of r{idRegister} nor a branch" +
                    (branched ? "" : ", and writes the id register or a CR field before the first branch"));
            }
        }
        // Every id's exit.
        var exitOf = new Dictionary<uint, uint>();
        for (uint id = 0; id < TablesWords.FlagTableBytes; id++)
        {
            var run = GuestProofs.Run(code, start, idRegister, id, pc => pc >= start && pc < end);
            if (run.Exit is not { } exit)
                throw new InvalidDataException($"tree 0x{quirk.At:X8}: id 0x{id:X}: {run.Refusal}");
            exitOf[id] = ResolveExit(code, exit);
        }
        var vanillaIds = quirk.VanillaIds.ToHashSet();
        var outside = Enumerable.Range(0, (int)TablesWords.FlagTableBytes).Select(static id => (uint)id).Where(id => !vanillaIds.Contains(id)).ToArray();
        if (outside.Length == 0 || outside.Select(id => exitOf[id]).Distinct().Count() != 1)
            throw new InvalidDataException($"tree 0x{quirk.At:X8}: the ids outside vanilla_id do not share one exit");
        var defaultRep = outside[0];
        var defaultExit = exitOf[defaultRep];
        var flags = new List<(uint Table, uint Value, uint Rep)>();
        var exits = new List<uint> { defaultExit };
        foreach (var (name, field, value, ids) in TablesFlags.RowFlags(quirk))
        {
            var flagExits = ids.Select(id => exitOf[id]).Distinct().ToArray();
            if (flagExits.Length != 1 || flagExits[0] == defaultExit)
                throw new InvalidDataException($"tree 0x{quirk.At:X8}: the ids of flag '{name}' do not take one exit of their own");
            flags.Add((FlagTable(words, quirk, field), value, ids.Min()));
            exits.Add(flagExits[0]);
        }
        // The CR fields the span writes are dead at every exit: nothing reads them before they are written again.
        foreach (var exit in exits.Distinct())
        {
            if (exit is GuestMachine.ReturnExit or GuestMachine.IndirectExit)
                continue;
            for (var field = 0; field < 8; field++)
            {
                if ((fields & (1 << field)) != 0 && FieldReadFrom(code, exit, field, function) is { } reader)
                    throw new InvalidDataException($"tree 0x{quirk.At:X8}: cr{field} of the span is read at 0x{reader:X8} after the exit 0x{exit:X8}");
            }
        }
        var synthetic = TableSynthetic.Tree(flags, defaultRep);
        foreach (var at in compares)
            rewrites.Add(new TableCodeRewrite(at, TableCodeForm.QuirkCompare, $"tree {quirk.Key}.{quirk.Flag} (0x{quirk.At:X8})", $"r{idRegister}", 0, synthetic));
        note(quirk.At, $"{compares.Count} compare(s) of r{idRegister} read the synthetic id (default 0x{defaultRep:X} -> {defaultExit:X8}; " +
            string.Join(", ", flags.Select((flag, i) => $"0x{flag.Rep:X} -> {exits[i + 1]:X8}")) + "); the span's CR fields are dead at its exits");
    }

    /// <summary>
    /// The instructions a <c>remap</c> row selects (phase 9 step 8): <c>at</c> alone, or with a <c>span</c> every compare of
    /// <c>at</c>'s register with an immediate in the key's range and every <c>addi rD, rA, -imm</c> of it with <c>imm</c> in
    /// the range, in address order, with the immediate each holds. Null when <c>at</c> is neither form.
    /// </summary>
    internal static IReadOnlyList<(uint At, GuestWord Word, uint Immediate)>? RemapSelection(QuirkRow quirk, GuestCode code)
    {
        if (!TablesManifest.RemapKeys.TryGetValue(quirk.Key, out var range) || GuestWords.At(code, quirk.At) is not { } first)
            return null;
        if (RemapImmediate(first, range.Lo, range.Hi) is null)
            return null;
        var register = first.A;
        var selected = new List<(uint, GuestWord, uint)>();
        var start = quirk.SpanStart ?? quirk.At;
        var end = quirk.SpanEnd ?? quirk.At + 4;
        for (var at = start; at < end; at += 4)
        {
            if (GuestWords.At(code, at) is { } word && word.A == register && RemapImmediate(word, range.Lo, range.Hi) is { } immediate)
                selected.Add((at, word, immediate));
        }
        return selected;
    }

    /// <summary>The immediate of a compare (<c>cmpwi</c> / <c>cmplwi</c>) in <c>[lo, hi)</c>, or of an
    /// <c>addi rD, rA, -imm</c> (rA not r0) with <c>imm</c> in <c>[lo, hi)</c>; null for any other instruction.</summary>
    internal static uint? RemapImmediate(GuestWord word, uint lo, uint hi)
    {
        if (word.IsCompareImmediate && word.CompareImmediate >= lo && word.CompareImmediate < hi)
            return (uint)word.CompareImmediate;
        if (word.IsAddi && -word.Simm >= lo && -word.Simm < hi)
            return (uint)-word.Simm;
        return null;
    }

    private static void PlanRemap(QuirkRow quirk, TablesWords words, GuestCode code, List<TableCodeRewrite> rewrites, Action<uint, string> note)
    {
        var table = words.RemapTable(quirk.Key) ?? throw new InvalidDataException($"remap 0x{quirk.At:X8}: no remap table for {quirk.Key}");
        var selected = RemapSelection(quirk, code) ??
            throw new InvalidDataException($"remap 0x{quirk.At:X8} ({GuestWords.Disassemble(code, quirk.At)}) is not a compare or subi of an id in the {quirk.Key} range");
        var synthetic = TableSynthetic.Remap(table.Address, table.Entries);
        foreach (var (at, word, _) in selected)
            rewrites.Add(new TableCodeRewrite(at, TableCodeForm.Remap, $"remap {quirk.Key}.{quirk.Flag} (0x{quirk.At:X8})", $"r{word.A}", 0, synthetic));
        note(quirk.At, $"{selected.Count} instruction(s) read base_of(r{selected[0].Word.A}) from the halfword table 0x{table.Address:X8}: " +
            string.Join(", ", selected.Select(static item => $"{item.At:X8} {(item.Word.IsAddi ? "subi" : "cmp")} 0x{item.Immediate:X}")));
    }

    /// <summary>
    /// Phase 9 step 9 (docs/mod-system-phase9.md TQ2): a tree of key <c>object_type</c>, the eight <c>support_actor</c> blocks
    /// (<c>cmpwi r3,0x2000</c> / <c>blt</c>, <c>mr r3,rX</c>, <c>bl</c> the getter again, <c>cmpwi r3,0x203B</c> / <c>ble</c>). The
    /// span may compare the id register and branch, and call again the getter that produced the id (the <c>bl</c> right
    /// before the span), with one instruction before that call that writes only the id register (its argument). Every
    /// compare reads the synthetic id: the bit table's flag picks the vanilla ids' exit (their lowest id) or the default
    /// exit (the lowest id of the domain outside them). The getter returns the same id on every path (it is pure: check-tables
    /// proves the tree with it), so only the exit is observable; the CR fields the span writes are dead at the exits.
    /// </summary>
    private static void PlanBitTree(QuirkRow quirk, TablesWords words, GuestCode code, List<TableCodeRewrite> rewrites, Action<uint, string> note)
    {
        var start = quirk.SpanStart!.Value;
        var end = quirk.SpanEnd!.Value;
        if (GuestWords.At(code, quirk.At) is not { IsCompareImmediate: true } first)
            throw new InvalidDataException($"tree 0x{quirk.At:X8} is not a compare");
        var idRegister = first.A;
        if (idRegister != 3)
            throw new InvalidDataException($"tree 0x{quirk.At:X8}: an {TablesWords.ObjectTypeKey} tree compares r3 (the getter's result), not r{idRegister}");
        uint? getter = GuestWords.At(code, start - 4) is { IsCall: true, IsBranch: true } before ? before.BranchTarget : null;
        var function = code.FunctionRange(code.FunctionOf(quirk.At) ?? throw new InvalidDataException($"tree 0x{quirk.At:X8} is in no function"));
        var compares = new List<uint>();
        var fields = 0;
        for (var at = start; at < end; at += 4)
        {
            if (GuestWords.At(code, at) is not { } word)
                throw new InvalidDataException($"tree 0x{quirk.At:X8}: no code at 0x{at:X8}");
            if (word.IsCompareImmediate && word.A == idRegister)
            {
                compares.Add(at);
                fields |= 1 << word.Crf;
            }
            else if ((word.IsConditionalBranch && !word.IsCall && !word.DecrementsCtr) || (word.IsBranch && !word.Lk))
            {
            }
            else if (word.IsCall && word.IsBranch && getter == word.BranchTarget)
            {
            }
            else if (!word.IsCall && !word.IsBranchToRegister && word.GprWrites == 1u << idRegister &&
                     (word.CrWritesWhole | word.CrWritesPart) == 0 && at + 4 < end &&
                     GuestWords.At(code, at + 4) is { IsCall: true, IsBranch: true } call && call.BranchTarget == getter)
            {
            }
            else
            {
                throw new InvalidDataException($"tree 0x{quirk.At:X8}: {at:X8} ({GuestWords.Disassemble(code, at)}) is neither a compare of r{idRegister}, a branch, " +
                    "the getter's call nor its argument");
            }
        }
        var (_, field, _, ids) = TablesFlags.RowFlags(quirk)[0];
        if (TablesFlags.RowFlags(quirk).Count != 1)
            throw new InvalidDataException($"tree 0x{quirk.At:X8}: an {TablesWords.ObjectTypeKey} tree names one flag");
        var table = words.BitTable(quirk.Key, field)?.Address ?? throw new InvalidDataException($"quirk 0x{quirk.At:X8}: no bit table for {quirk.Key}.{field}");
        // The exits of the vanilla ids and of the ids around them (check-tables' domain).
        var vanillaIds = ids.ToHashSet();
        var low = ids.Min() > 0x200 ? ids.Min() - 0x100 : 0u;
        var high = ids.Max() + 0x100;
        uint? trueExit = null, defaultExit = null;
        uint defaultRep = 0;
        for (var id = low; id <= high; id++)
        {
            var run = GuestProofs.Run(code, start, idRegister, id, pc => pc >= start && pc < end, reloadCall: getter);
            if (run.Exit is not { } exit)
                throw new InvalidDataException($"tree 0x{quirk.At:X8}: id 0x{id:X}: {run.Refusal}");
            exit = ResolveExit(code, exit);
            if (vanillaIds.Contains(id))
            {
                if (trueExit is not null && trueExit != exit)
                    throw new InvalidDataException($"tree 0x{quirk.At:X8}: the ids of flag '{field}' do not take one exit");
                trueExit = exit;
            }
            else
            {
                if (defaultExit is not null && defaultExit != exit)
                    throw new InvalidDataException($"tree 0x{quirk.At:X8}: the ids outside vanilla_id do not share one exit");
                if (defaultExit is null)
                    defaultRep = id;
                defaultExit = exit;
            }
        }
        if (trueExit is not { } flagExit || defaultExit is not { } otherExit || flagExit == otherExit)
            throw new InvalidDataException($"tree 0x{quirk.At:X8}: the vanilla ids and the others do not take two exits");
        foreach (var exit in new[] { flagExit, otherExit })
        {
            if (exit is GuestMachine.ReturnExit or GuestMachine.IndirectExit)
                continue;
            for (var crf = 0; crf < 8; crf++)
            {
                if ((fields & (1 << crf)) != 0 && FieldReadFrom(code, exit, crf, function) is { } reader)
                    throw new InvalidDataException($"tree 0x{quirk.At:X8}: cr{crf} of the span is read at 0x{reader:X8} after the exit 0x{exit:X8}");
            }
        }
        var synthetic = TableSynthetic.BitTree(table, ids.Min(), defaultRep);
        foreach (var at in compares)
            rewrites.Add(new TableCodeRewrite(at, TableCodeForm.QuirkCompare, $"tree {quirk.Key}.{quirk.Flag} (0x{quirk.At:X8})", $"r{idRegister}", 0, synthetic));
        note(quirk.At, $"{compares.Count} compare(s) of r{idRegister} read the synthetic id of the bit table 0x{table:X8} (set 0x{ids.Min():X} -> {flagExit:X8}, " +
            $"clear 0x{defaultRep:X} -> {otherExit:X8}; ids from 0x10000 as they are); the span's CR fields are dead at its exits");
    }

    private static void PlanSplit(TableSplitTable table, GuestCode code, List<TableCodeRewrite> rewrites, Action<uint, string> note)
    {
        if (GuestWords.At(code, table.At) is not { IsCompareImmediate: true } compare)
            throw new InvalidDataException($"split 0x{table.At:X8} is not a compare");
        var value = (uint)compare.CompareImmediate;
        var branch = table.Split?.Branch ?? "lt";
        var target = branch is "gt" or "ge" ? value + 1 : value - 1;
        if (table.Range is not null && branch is "gt" or "ge")
            throw new InvalidDataException($"split 0x{table.At:X8}: a {branch} split and a range row force different outcomes");
        if (value == 0 && target == uint.MaxValue)
            throw new InvalidDataException($"split 0x{table.At:X8}: a compare with 0 has no value below it");
        rewrites.Add(new TableCodeRewrite(table.At, TableCodeForm.QuirkCompare,
            $"{(table.Split is not null ? "split" : "range")} {table.Key}.{string.Join("|", new[] { table.Split?.Flag, table.Range?.Flag }.OfType<string>())}",
            $"r{compare.A}", 0, TableSynthetic.Split(table.Address, table.Range is not null, target)));
        note(table.At, $"cr{compare.Crf} from r{compare.A}, or 0x{target:X} where the split table 0x{table.Address:X8} says (ids above 0xFF: {(table.Range is not null ? "forced" : "vanilla")})");
    }

    /// <summary>An exit that is an unconditional <c>b</c> is the same exit as its target.</summary>
    private static uint ResolveExit(GuestCode code, uint exit)
    {
        for (var hop = 0; hop < 8 && GuestWords.At(code, exit) is { IsBranch: true, Lk: false } word; hop++)
            exit = word.BranchTarget;
        return exit;
    }

    /// <summary>
    /// The first instruction on any path from <paramref name="start"/> (inclusive) inside <paramref name="function"/> that
    /// reads CR field <paramref name="field"/> before it is written whole; null when none does. A call ends the paths of a
    /// volatile field (cr0, cr1, cr5-cr7); a return or an indirect branch ends a path.
    /// </summary>
    internal static uint? FieldReadFrom(GuestCode code, uint start, int field, AddressRange function)
    {
        var visited = new HashSet<uint>();
        var pending = new Stack<uint>();
        pending.Push(start);
        var bit = 1 << field;
        var volatileField = field is 0 or 1 or 5 or 6 or 7;
        while (pending.Count > 0)
        {
            var pc = pending.Pop();
            if (!function.Contains(pc) || !visited.Add(pc))
                continue;
            if (GuestWords.At(code, pc) is not { } word)
                continue;
            if ((word.CrReads & bit) != 0 || (word.CrWritesPart & bit) != 0)
                return pc;
            if ((word.CrWritesWhole & bit) != 0)
                continue;
            if (word.IsCall)
            {
                if (!volatileField)
                    pending.Push(pc + 4);
                continue;
            }
            if (word.IsBranch)
            {
                pending.Push(word.BranchTarget);
                continue;
            }
            if (word.IsConditionalBranch)
            {
                pending.Push(word.BranchTarget);
                if (!word.BranchAlways)
                    pending.Push(pc + 4);
                continue;
            }
            if (word.IsBranchToRegister)
            {
                if (!word.BranchAlways)
                    pending.Push(pc + 4);
                continue;
            }
            pending.Push(pc + 4);
        }
        return null;
    }

    // ------------------------------------------------------------------
    // The IR
    // ------------------------------------------------------------------

    /// <summary>
    /// Builds the IR of a rewrite. Temporaries are the lifter's block-local form <c>addr_tq&lt;n&gt;_&lt;address&gt;_loc</c>:
    /// SSA gives them no phi (SsaTransformer.IsBlockLocalTemp), and each is defined before its uses in the one
    /// instruction.
    /// </summary>
    private sealed class Ops(uint address)
    {
        private int _next;

        public List<IrInstruction> List { get; } = [];

        public string Temp() => string.Create(CultureInfo.InvariantCulture, $"addr_tq{_next++}_{address:X8}_loc");

        public string Bin(string op, IrValue left, IrValue right)
        {
            var destination = Temp();
            List.Add(new IrBinary(destination, left, right, op));
            return destination;
        }

        public string Bin(string op, string left, uint right) => Bin(op, IrValue.Register(left), Imm(right));

        public string Bin(string op, string left, string right) => Bin(op, IrValue.Register(left), IrValue.Register(right));

        /// <summary>1 when <paramref name="value"/> is 0, else 0 (<c>cntlzw(x) &gt;&gt; 5</c>).</summary>
        public string IsZero(string value)
        {
            var count = Temp();
            List.Add(new IrCall(count, "PPC_Cntlzw", [IrValue.Register(value)]));
            return Bin("shr", count, 5);
        }

        public string Load(uint address, int size)
        {
            var ea = Temp();
            List.Add(new IrAssign(ea, Imm(address)));
            var destination = Temp();
            List.Add(new IrLoad(destination, new IrAddress(ea, 0), size));
            return destination;
        }

        public string LoadAt(string address, int size)
        {
            var destination = Temp();
            List.Add(new IrLoad(destination, new IrAddress(address, 0), size));
            return destination;
        }

        /// <summary><c>mix(a, b, c)</c> = <c>c ? b : a</c> for <c>c</c> in {0, 1}: <c>a ^ (c * (a ^ b))</c>.</summary>
        public string Select(string a, string b, string condition) => Bin("xor", a, Bin("mul", condition, Bin("xor", a, b)));

        public string Select(string a, uint b, string condition) => Bin("xor", a, Bin("mul", condition, Bin("xor", a, b)));

        /// <summary>1 when <paramref name="id"/> is below 0x100.</summary>
        public string Below256(string id) => IsZero(Bin("shr", id, 8));

        /// <summary>The byte of <paramref name="id"/> in a 256-byte table (ids below 0x100; the caller masks the others).</summary>
        public string TableByte(uint table, string id) => LoadAt(Bin("add", Bin("and", id, 0xFF), table), 1);

        /// <summary>The field byte of a flag table, 0 above 0xFF.</summary>
        public string Flag(uint table, string id, string below) => Bin("mul", TableByte(table, id), below);

        public string IsEqual(string value, uint constant) => IsZero(Bin("xor", value, constant));
    }

    private static IrValue Imm(uint value) => IrValue.Imm(unchecked((int)value));

    /// <summary>The synthetic id of <paramref name="id"/> (see <see cref="TableSynthetic"/>).</summary>
    private static string Synthesize(Ops ops, string id, TableSynthetic synthetic)
    {
        if (synthetic.Kind == TableSyntheticKind.Remap)
            return SynthesizeRemap(ops, id, synthetic);
        var below = ops.Below256(id);
        switch (synthetic.Kind)
        {
            case TableSyntheticKind.Exact:
                {
                    var (table, value, _) = synthetic.Flags[0];
                    var set = ops.IsEqual(ops.Flag(table, id, below), value);
                    var vanilla = ops.IsEqual(id, synthetic.Vanilla);
                    var differs = ops.Bin("xor", set, vanilla);
                    var target = ops.Bin("xor", set, synthetic.Vanilla ^ 1u);   // set ? vanilla : vanilla ^ 1
                    return ops.Select(id, target, differs);
                }
            case TableSyntheticKind.Tree:
                {
                    var pick = ops.Temp();
                    ops.List.Add(new IrAssign(pick, Imm(synthetic.DefaultRep)));
                    for (var i = synthetic.Flags.Count - 1; i >= 0; i--)
                    {
                        var (table, value, rep) = synthetic.Flags[i];
                        var set = ops.IsEqual(ops.Flag(table, id, below), value);
                        pick = ops.Select(pick, rep, set);
                    }
                    return ops.Select(id, pick, below);
                }
            case TableSyntheticKind.BitTree:
                {
                    var (table, _, rep) = synthetic.Flags[0];
                    var inside = ops.IsZero(ops.Bin("shr", id, 16));
                    var index = ops.Bin("shr", ops.Bin("and", id, 0xFFFF), 3);
                    var bits = ops.LoadAt(ops.Bin("add", index, table), 1);
                    var set = ops.Bin("and", ops.Bin("shr", bits, ops.Bin("and", id, 7)), 1);
                    var pick = ops.Temp();
                    ops.List.Add(new IrAssign(pick, Imm(synthetic.DefaultRep)));
                    pick = ops.Select(pick, rep, ops.Bin("mul", set, inside));
                    return ops.Select(id, pick, inside);
                }
            default:
                {
                    var forced = ops.TableByte(synthetic.SplitTable, id);
                    var outside = synthetic.ForceOut ? 1u : 0u;
                    var force = ops.Bin("xor", ops.Bin("mul", below, ops.Bin("xor", forced, outside)), outside); // below ? byte : outside
                    return ops.Select(id, synthetic.Target, force);
                }
        }
    }

    /// <summary>The remap of <paramref name="id"/> (phase 9 step 8): <c>h = id &lt; entries ? table[id] : 0</c> (a big-endian
    /// halfword, zero-extended; entries is a power of two), <c>s = h != 0 ? h : id</c>.</summary>
    private static string SynthesizeRemap(Ops ops, string id, TableSynthetic synthetic)
    {
        var entries = synthetic.Target;
        if (entries == 0 || (entries & (entries - 1)) != 0)
            throw new InvalidDataException($"tables: a remap table of 0x{entries:X} entries (a power of two is needed)");
        var inside = ops.IsZero(ops.Bin("shr", id, (uint)System.Numerics.BitOperations.Log2(entries)));
        var offset = ops.Bin("shl", ops.Bin("and", id, entries - 1), 1);
        var entry = ops.Bin("mul", ops.LoadAt(ops.Bin("add", offset, synthetic.SplitTable), 2), inside);
        return ops.Select(entry, id, ops.IsZero(entry));
    }

    private static bool Uses(IrInstruction instruction, string register) =>
        IrRegisterDataFlow.Uses(instruction).Any(use => string.Equals(use, register, StringComparison.OrdinalIgnoreCase));

    private static IrValue Substitute(IrValue value, string register, string replacement) =>
        value.Kind == "register" && string.Equals(value.RegisterName, register, StringComparison.OrdinalIgnoreCase) ? IrValue.Register(replacement) : value;

    private static IrAddress Substitute(IrAddress address, string register, string replacement) =>
        string.Equals(address.Base, register, StringComparison.OrdinalIgnoreCase) ? address with { Base = replacement } : address;

    private static IrInstruction SubstituteUses(IrInstruction instruction, string register, string replacement) => instruction switch
    {
        IrAssign assign => assign with { Value = Substitute(assign.Value, register, replacement) },
        IrBinary binary => binary with { Left = Substitute(binary.Left, register, replacement), Right = Substitute(binary.Right, register, replacement) },
        IrSetCrField compare => compare with { Left = Substitute(compare.Left, register, replacement), Right = Substitute(compare.Right, register, replacement) },
        IrCall call => call with { Arguments = call.Arguments.Select(argument => Substitute(argument, register, replacement)).ToArray() },
        IrLoad load => load with { Address = Substitute(load.Address, register, replacement) },
        IrStore store => store with { Address = Substitute(store.Address, register, replacement), Source = Substitute(store.Source, register, replacement) },
        _ => Uses(instruction, register)
            ? throw new InvalidDataException($"tables: cannot substitute {register} in {instruction.Kind}")
            : instruction
    };

    private static bool Defines(IrInstruction instruction, string register) =>
        IrRegisterDataFlow.Definitions(instruction).Any(definition => string.Equals(definition, register, StringComparison.OrdinalIgnoreCase));

    /// <summary>The lifted IR of the instruction at <paramref name="address"/> with <paramref name="rewrite"/> applied.</summary>
    public static IReadOnlyList<IrInstruction> Apply(uint address, IReadOnlyList<IrInstruction> lowered, TableCodeRewrite rewrite)
    {
        var output = lowered.ToList();
        var ops = new Ops(address);
        string Stale(string what) => throw new InvalidDataException($"tables: the instruction at 0x{address:X8} {what} (a stale {rewrite.What})");
        switch (rewrite.Form)
        {
            case TableCodeForm.BoundCompare:
                {
                    var index = output.FindIndex(static instruction => instruction is IrSetCrField);
                    if (index < 0 || output.Count(static instruction => instruction is IrSetCrField) != 1)
                        Stale("has no single compare");
                    var compare = (IrSetCrField)output[index];
                    var word = ops.Load(rewrite.Word, 4);
                    output[index] = compare with { Right = IrValue.Register(word) };
                    output.InsertRange(index, ops.List);
                    break;
                }
            case TableCodeForm.BoundLi:
                {
                    var index = output.FindLastIndex(instruction => instruction is IrAssign assign && string.Equals(assign.Destination, rewrite.Register, StringComparison.OrdinalIgnoreCase));
                    if (index < 0)
                        Stale($"does not set {rewrite.Register}");
                    var ea = ops.Temp();
                    ops.List.Add(new IrAssign(ea, Imm(rewrite.Word)));
                    ops.List.Add(new IrLoad(rewrite.Register, new IrAddress(ea, 0), 4));
                    output.RemoveAt(index);
                    output.InsertRange(index, ops.List);
                    break;
                }
            case TableCodeForm.BoundAddi:
                {
                    var index = output.FindLastIndex(instruction => instruction is IrBinary { Op: "add" } binary && string.Equals(binary.Destination, rewrite.Register, StringComparison.OrdinalIgnoreCase));
                    if (index < 0)
                        Stale($"does not add into {rewrite.Register}");
                    var binary = (IrBinary)output[index];
                    var word = ops.Load(rewrite.Word, 4);
                    output[index] = binary with { Right = IrValue.Register(word) };
                    output.InsertRange(index, ops.List);
                    break;
                }
            case TableCodeForm.QuirkCompare:
                {
                    var index = output.FindIndex(static instruction => instruction is IrSetCrField);
                    if (index < 0 || output.Count(static instruction => instruction is IrSetCrField) != 1 ||
                        ((IrSetCrField)output[index]).Left is not { Kind: "register" } left ||
                        !string.Equals(left.RegisterName, rewrite.Register, StringComparison.OrdinalIgnoreCase))
                    {
                        Stale($"has no single compare of {rewrite.Register}");
                    }
                    var compare = (IrSetCrField)output[index];
                    var synthetic = Synthesize(ops, rewrite.Register, rewrite.Synthetic!);
                    output[index] = compare with { Left = IrValue.Register(synthetic) };
                    output.InsertRange(index, ops.List);
                    break;
                }
            case TableCodeForm.Remap:
                {
                    // A compare of the register, or the add of an addi (subi) that reads it: that one read becomes base_of.
                    var compareIndex = output.FindIndex(instruction => instruction is IrSetCrField { Left: { Kind: "register" } left } &&
                        string.Equals(left.RegisterName, rewrite.Register, StringComparison.OrdinalIgnoreCase));
                    var addIndex = output.FindIndex(instruction => instruction is IrBinary { Op: "add", Left: { Kind: "register" } left } &&
                        string.Equals(left.RegisterName, rewrite.Register, StringComparison.OrdinalIgnoreCase));
                    var index = compareIndex >= 0 ? compareIndex : addIndex;
                    if (index < 0 || (compareIndex >= 0 && addIndex >= 0))
                        Stale($"has no single compare or add of {rewrite.Register}");
                    var synthetic = Synthesize(ops, rewrite.Register, rewrite.Synthetic!);
                    output[index] = output[index] switch
                    {
                        IrSetCrField compare => compare with { Left = IrValue.Register(synthetic) },
                        IrBinary binary => binary with { Left = IrValue.Register(synthetic) },
                        var other => other
                    };
                    output.InsertRange(index, ops.List);
                    break;
                }
            case TableCodeForm.QuirkChain:
                {
                    if (!output.Any(instruction => Uses(instruction, rewrite.Register)))
                        return lowered;
                    var synthetic = Synthesize(ops, rewrite.Register, rewrite.Synthetic!);
                    for (var i = 0; i < output.Count; i++)
                    {
                        var defines = Defines(output[i], rewrite.Register);
                        output[i] = SubstituteUses(output[i], rewrite.Register, synthetic);
                        if (defines)
                            break;
                    }
                    output.InsertRange(0, ops.List);
                    break;
                }
            case TableCodeForm.Mask:
                {
                    var index = output.FindIndex(instruction => instruction is IrBinary { Op: "ppc_slw" } binary && string.Equals(binary.Destination, rewrite.Register, StringComparison.OrdinalIgnoreCase));
                    if (index < 0)
                        Stale($"has no slw into {rewrite.Register}");
                    // Read the id (and the table word) before the slw, which may overwrite the shift register.
                    var id = rewrite.ShiftRegister!;
                    var below = ops.Below256(id);
                    var offset = ops.Bin("shl", ops.Bin("and", id, 0xFF), 2);
                    var word = ops.LoadAt(ops.Bin("add", offset, rewrite.Word), 4);
                    var before = ops.List.ToArray();
                    ops.List.Clear();
                    var shifted = ops.Temp();
                    ops.List.Add(new IrAssign(shifted, IrValue.Register(rewrite.Register)));
                    var mixed = ops.Select(shifted, word, below);
                    ops.List.Add(new IrAssign(rewrite.Register, IrValue.Register(mixed)));
                    output.InsertRange(index + 1, ops.List);
                    output.InsertRange(index, before);
                    break;
                }
        }
        return output;
    }

    /// <summary>The IR of an end site (G5, step 4): <paramref name="register"/> = copy + word * stride.</summary>
    public static IReadOnlyList<IrInstruction> EndValue(uint address, string register, uint copy, uint stride, uint word)
    {
        var ops = new Ops(address);
        var rows = ops.Load(word, 4);
        var bytes = ops.Bin("mul", rows, stride);
        ops.List.Add(new IrBinary(register, IrValue.Register(bytes), Imm(copy), "add"));
        return ops.List;
    }
}
