using System.Globalization;

namespace Translator.Core.Tables;

/// <summary>The runtime word of one rewritten <c>[[bound]]</c> row (docs/mod-system-phase4.md G7, step 4): the instruction
/// compares with, counts to or adds the word instead of its <c>vanilla</c> immediate.</summary>
public sealed record TableBoundWord(BoundRow Bound, uint Address);

/// <summary>The runtime word of one relocated table's end site (G5): the site forms <c>copy + word * stride</c>.</summary>
public sealed record TableEndWord(uint At, TableCopy Copy, uint Address);

/// <summary>The 256-byte table of one registry field (G8): byte <c>id</c> is the field's value for id <c>id</c>.</summary>
public sealed record TableFlagTable(string Key, string Field, uint Address);

/// <summary>
/// The 256-byte table of one <c>split</c> / <c>range</c> compare (G8): byte <c>id</c> = 1 when id <c>id</c> takes the
/// compare's forced outcome (a split's extended ranges, a range's ids at or above <c>hi</c>).
/// </summary>
/// <param name="Split">The split row at the instruction, if any.</param>
/// <param name="Range">The range row at the instruction, if any.</param>
public sealed record TableSplitTable(uint At, string Key, uint Address, QuirkRow? Split, QuirkRow? Range);

/// <summary>The 256-word table of one <c>mask</c> instruction (G8 <c>mask_bits</c>): word <c>id</c> is the mask bits of id <c>id</c>.</summary>
public sealed record TableMaskTable(uint At, string Key, uint Address, IReadOnlyList<QuirkRow> Rows);

/// <summary>The halfword table of one <c>remap</c> key (phase 9 step 8, L8): entry <c>id</c> is the id's base, 0 = the id
/// itself (so a region the runtime never wrote is the identity).</summary>
public sealed record TableRemapTable(string Key, uint Address, uint Entries);

/// <summary>
/// Phase 9 step 9 (docs/mod-system-phase9.md L11, TQ2): the bit table of one field of key <c>object_type</c> (the 16-bit
/// object-type ids of type records): bit <c>id &amp; 7</c> of byte <c>id &gt;&gt; 3</c> is the field of type <c>id</c>, 0x10000
/// bits in 0x2000 bytes. The runtime sets <c>support_actor</c> for 0x2000-0x203B and every support registry type.
/// </summary>
public sealed record TableBitTable(string Key, string Field, uint Address);

/// <summary>A row the translator checks but does not rewrite, and why.</summary>
public sealed record TableKeptRow(string Kind, uint At, string What, string Reason);

/// <summary>
/// The words and flag tables of the tables region (docs/mod-system-phase4.md G4, G7, G8; phase 4 step 4), laid out after
/// the copies: the bound words, the end words, the registry fields' byte tables, the split tables and the mask word
/// tables, each block 32-byte aligned. A pure function of the map, like the copies: which rows get a word or a table
/// is decided from the rows alone; the translator then proves each rewrite on the code (<see cref="TableCodePlan"/>).
/// <list type="bullet">
/// <item>A bound gets a word unless its body is <c>fixed</c> (not a count of the key) or its <c>over</c> is <c>split</c>
/// (a quirk at the same instruction).</item>
/// <item>An <c>eq</c>, <c>tree</c> or <c>arith</c> quirk is rewritten when every flag it names is a field whose vanilla
/// set is exactly the ids the row sends to that flag's exit, and every id is below 0x100 (the byte tables). A field that
/// several rows test with different ids is a paired test (<c>ride_sound_owner</c>: a character id together with a
/// support id); a row of another key whose ids are above 0xFF has no byte table. Those rows and the <c>encoding</c> rows
/// are kept.</item>
/// <item>A <c>tree</c> row of key <c>object_type</c> (phase 9 step 9) reads a bit table of its field instead (0x2000 bytes,
/// laid out after the mask tables) when its field's vanilla set is exactly its ids.</item>
/// <item><c>split</c> and <c>range</c> rows get one table per instruction, <c>mask</c> rows one word table per
/// instruction.</item>
/// <item><c>remap</c> rows (phase 9 step 8) are rewritten unless they carry <c>kept</c> (a census line); each key with a
/// rewritten row gets one halfword table of its <see cref="TablesManifest.RemapKeys"/> entries.</item>
/// </list>
/// </summary>
public sealed class TablesWords
{
    public const uint FlagTableBytes = 0x100;
    public const uint MaskTableBytes = 0x400;
    public const uint BitTableBytes = 0x2000;
    /// <summary>The key whose ids are 16-bit object types (phase 9 step 9): its tree rows read bit tables.</summary>
    public const string ObjectTypeKey = "object_type";

    private TablesWords(uint start, uint end, IReadOnlyList<TableBoundWord> bounds, IReadOnlyList<TableEndWord> ends,
        IReadOnlyList<TableFlagTable> flagTables, IReadOnlyList<TableSplitTable> splitTables, IReadOnlyList<TableMaskTable> maskTables,
        IReadOnlyList<TableRemapTable> remapTables, IReadOnlyList<QuirkRow> rewritten, IReadOnlyList<TableKeptRow> kept, IReadOnlyList<TableBitTable> bitTables)
    {
        BitTables = bitTables;
        Start = start;
        End = end;
        Bounds = bounds;
        Ends = ends;
        FlagTables = flagTables;
        SplitTables = splitTables;
        MaskTables = maskTables;
        RemapTables = remapTables;
        RewrittenQuirks = rewritten;
        Kept = kept;
    }

    public uint Start { get; }
    public uint End { get; }
    public IReadOnlyList<TableBoundWord> Bounds { get; }
    public IReadOnlyList<TableEndWord> Ends { get; }
    public IReadOnlyList<TableFlagTable> FlagTables { get; }
    public IReadOnlyList<TableSplitTable> SplitTables { get; }
    public IReadOnlyList<TableMaskTable> MaskTables { get; }
    /// <summary>The remap tables, one per key with a rewritten <c>remap</c> row (phase 9 step 8).</summary>
    public IReadOnlyList<TableRemapTable> RemapTables { get; }
    /// <summary>The quirk rows that are rewritten (eq, tree, arith, split, range, mask, remap).</summary>
    public IReadOnlyList<QuirkRow> RewrittenQuirks { get; }
    /// <summary>The bound and quirk rows that are checked only.</summary>
    public IReadOnlyList<TableKeptRow> Kept { get; }
    /// <summary>Phase 9 step 9: the bit tables of the <c>object_type</c> fields, after the mask tables.</summary>
    public IReadOnlyList<TableBitTable> BitTables { get; }

    public TableBitTable? BitTable(string key, string field) =>
        BitTables.FirstOrDefault(table => table.Key == key && table.Field == field);

    public TableFlagTable? FlagTable(string key, string field) =>
        FlagTables.FirstOrDefault(table => table.Key == key && table.Field == field);

    public TableBoundWord? BoundAt(uint at) => Bounds.FirstOrDefault(word => word.Bound.At == at);

    public TableRemapTable? RemapTable(string key) => RemapTables.FirstOrDefault(table => table.Key == key);

    public static TablesWords Build(TablesManifest manifest, IReadOnlyList<TableCopy> copies, IReadOnlyList<TableFlagSet> flagSets, uint start)
    {
        var cursor = (ulong)start;
        var kept = new List<TableKeptRow>();

        var bounds = new List<TableBoundWord>();
        foreach (var bound in manifest.Bounds)
        {
            if (bound.Body == BoundBody.Fixed)
            {
                kept.Add(new TableKeptRow("bound", bound.At, $"{bound.Key} {TablesManifest.OverName(bound.Over)} / {TablesManifest.BodyName(bound.Body)}", "fixed: not a count of the key, never widened"));
                continue;
            }
            if (bound.Over == BoundOver.Split)
            {
                kept.Add(new TableKeptRow("bound", bound.At, $"{bound.Key} {TablesManifest.OverName(bound.Over)} / {TablesManifest.BodyName(bound.Body)}", "split: values from the vanilla count up mean something else, never widened as one range (a split or range quirk at the instruction rewrites it)"));
                continue;
            }
            bounds.Add(new TableBoundWord(bound, (uint)cursor));
            cursor += 4;
        }
        var ends = new List<TableEndWord>();
        foreach (var copy in copies)
        {
            foreach (var endSite in copy.Table.EndSites)
            {
                ends.Add(new TableEndWord(endSite, copy, (uint)cursor));
                cursor += 4;
            }
        }
        cursor = AlignUp(cursor);

        // The vanilla set of each (key, field, value), as TablesFlags gives it to the registries.
        var fieldSets = flagSets.ToDictionary(static set => (set.Key, set.Field, set.Value), static set => set.Ids.ToHashSet());
        var rewritten = new List<QuirkRow>();
        var flagFields = new List<(string Key, string Field)>();
        var bitFields = new List<(string Key, string Field)>();
        foreach (var quirk in manifest.Quirks)
        {
            switch (quirk.Test)
            {
                case QuirkTest.Encoding:
                    kept.Add(new TableKeptRow("quirk", quirk.At, $"{quirk.Key} {quirk.Flag}", "encoding: checked only, never rewritten"));
                    continue;
                case QuirkTest.Split or QuirkTest.Range or QuirkTest.Mask:
                    rewritten.Add(quirk);
                    continue;
                case QuirkTest.Remap when quirk.Kept is { } keptReason:
                    kept.Add(new TableKeptRow("quirk", quirk.At, $"{quirk.Key} remap {quirk.Flag}", "remap census: " + keptReason));
                    continue;
                case QuirkTest.Remap:
                    rewritten.Add(quirk);
                    continue;
            }
            string? reason = null;
            // Phase 9 step 9 (TQ2): an object_type tree reads a bit table when each of its fields' vanilla sets is its ids.
            var bits = quirk.Key == ObjectTypeKey && quirk.Test == QuirkTest.Tree;
            foreach (var (name, field, value, ids) in TablesFlags.RowFlags(quirk))
            {
                if (bits)
                {
                    if (value != 1 || ids.Any(static id => id > 0xFFFF))
                        reason = $"an {ObjectTypeKey} field must be a boolean of ids below 0x10000 ('{name}')";
                    else if (!fieldSets[(quirk.Key, field, value)].SetEquals(ids))
                        reason = $"a paired test: field '{field}' holds {Describe(fieldSets[(quirk.Key, field, value)])}, this row tests {Describe(ids)}";
                    if (reason is not null)
                        break;
                    continue;
                }
                if (ids.Any(static id => id >= FlagTableBytes))
                {
                    reason = $"ids above 0xFF ({quirk.Key}): no byte table; the flag is kept as code (phase 6)";
                    break;
                }
                var set = fieldSets[(quirk.Key, field, value)];
                if (!set.SetEquals(ids))
                {
                    reason = $"a paired test: field '{field}' holds {Describe(set)}, this row tests {Describe(ids)}";
                    break;
                }
            }
            if (reason is not null)
            {
                kept.Add(new TableKeptRow("quirk", quirk.At, $"{quirk.Key} {TablesManifest.TestName(quirk.Test)} {quirk.Flag}", reason));
                continue;
            }
            rewritten.Add(quirk);
            foreach (var (_, field, _, _) in TablesFlags.RowFlags(quirk))
            {
                var fields = bits ? bitFields : flagFields;
                if (!fields.Contains((quirk.Key, field)))
                    fields.Add((quirk.Key, field));
            }
        }

        var flagTables = new List<TableFlagTable>();
        foreach (var (key, field) in flagFields.OrderBy(static pair => pair.Key, StringComparer.Ordinal).ThenBy(static pair => pair.Field, StringComparer.Ordinal))
        {
            flagTables.Add(new TableFlagTable(key, field, (uint)cursor));
            cursor += FlagTableBytes;
        }
        var splitTables = new List<TableSplitTable>();
        foreach (var group in manifest.Quirks.Where(static quirk => quirk.Test is QuirkTest.Split or QuirkTest.Range).GroupBy(static quirk => quirk.At).OrderBy(static group => group.Key))
        {
            var splits = group.Where(static quirk => quirk.Test == QuirkTest.Split).ToArray();
            var ranges = group.Where(static quirk => quirk.Test == QuirkTest.Range).ToArray();
            if (splits.Length > 1 || ranges.Length > 1)
                throw new InvalidDataException(Invariant($"tables.toml: 0x{group.Key:X8} holds {splits.Length} split and {ranges.Length} range rows (one of each at most)"));
            if (splits.Length == 1 && ranges.Length == 1 && (splits[0].Key != ranges[0].Key || splits[0].VanillaIds[0] != ranges[0].Lo))
                throw new InvalidDataException(Invariant($"tables.toml: the split and range rows at 0x{group.Key:X8} do not test one key against one value"));
            splitTables.Add(new TableSplitTable(group.Key, group.First().Key, (uint)cursor, splits.SingleOrDefault(), ranges.SingleOrDefault()));
            cursor += FlagTableBytes;
        }
        cursor = AlignUp(cursor);
        var maskTables = new List<TableMaskTable>();
        foreach (var group in manifest.Quirks.Where(static quirk => quirk.Test == QuirkTest.Mask).GroupBy(static quirk => quirk.At).OrderBy(static group => group.Key))
        {
            if (group.Select(static quirk => quirk.Key).Distinct().Count() != 1)
                throw new InvalidDataException(Invariant($"tables.toml: the mask rows at 0x{group.Key:X8} name two keys"));
            maskTables.Add(new TableMaskTable(group.Key, group.First().Key, (uint)cursor, group.ToArray()));
            cursor += MaskTableBytes;
        }
        cursor = AlignUp(cursor);
        var remapTables = new List<TableRemapTable>();
        foreach (var key in rewritten.Where(static quirk => quirk.Test == QuirkTest.Remap).Select(static quirk => quirk.Key).Distinct().Order(StringComparer.Ordinal))
        {
            var entries = TablesManifest.RemapKeys[key].Entries;
            remapTables.Add(new TableRemapTable(key, (uint)cursor, entries));
            cursor = AlignUp(cursor + 2UL * entries);
        }
        var bitTables = new List<TableBitTable>();
        foreach (var (key, field) in bitFields.OrderBy(static pair => pair.Key, StringComparer.Ordinal).ThenBy(static pair => pair.Field, StringComparer.Ordinal))
        {
            bitTables.Add(new TableBitTable(key, field, (uint)cursor));
            cursor += BitTableBytes;
        }
        cursor = AlignUp(cursor);
        if (cursor > uint.MaxValue)
            throw new InvalidDataException("tables.toml: the tables region does not fit below 4 GiB");
        return new TablesWords(start, (uint)cursor, bounds, ends, flagTables, splitTables, maskTables, remapTables, rewritten, kept, bitTables);
    }

    private static ulong AlignUp(ulong value) => (value + TablesLayout.Alignment - 1) / TablesLayout.Alignment * TablesLayout.Alignment;

    internal static string Describe(IEnumerable<uint> ids) => "{" + string.Join(", ", ids.Order().Select(static id => $"0x{id:X}")) + "}";

    private static string Invariant(FormattableString text) => text.ToString(CultureInfo.InvariantCulture);
}
