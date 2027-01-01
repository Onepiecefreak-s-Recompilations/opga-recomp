using System.Globalization;
using System.Text;
using Translator.Core.Sites;

namespace Translator.Core.Tables;

/// <summary>How the runtime fills the rows of a relocated table's copy (docs/mod-system-phase4.md G3).</summary>
public enum TableFill
{
    /// <summary><c>"id"</c> (default): rows by id; gap rows below the first extended id hold the vanilla bytes past the table, gap rows between id blocks a copy of row 0 (design 8.3 R5m).</summary>
    Id,
    /// <summary><c>"searched"</c>: the game searches the rows by content up to a terminator: vanilla rows, then extended rows, then the terminator moved behind them.</summary>
    Searched,
    /// <summary><c>"order"</c>: a dense order or grid table; extended entries are appended by their system's hook, so the copy holds the vanilla rows only.</summary>
    Order,
    /// <summary><c>"zero"</c>: a BSS table the game clears and fills itself (<c>texman.slots</c>); the copy starts zeroed.</summary>
    Zero
}

public enum BoundOver
{
    Ids,
    Entries,
    Split
}

public enum BoundBody
{
    Order,
    Read,
    Write,
    Fixed
}

public enum QuirkTest
{
    Eq,
    Tree,
    Mask,
    Split,
    Range,
    Arith,
    Encoding,
    /// <summary>Mod system phase 9 step 8 (L8): a compare of an id with an immediate, or the <c>subi</c> before a switch on
    /// one, reads <c>base_of(id)</c> from the key's halfword remap table (<see cref="TablesManifest.RemapKeys"/>).</summary>
    Remap
}

/// <summary>One <c>[[table]]</c> row: a per-id table at a constant address (design 8.3 "The relocation map").</summary>
public sealed record TableRow(
    string Name,
    string Key,
    uint Address,
    uint Stride,
    uint Rows,
    uint Capacity,
    bool Writable,
    bool Relocate,
    TableFill Fill,
    IReadOnlyList<uint> Sites,
    IReadOnlyList<uint> EndSites,
    IReadOnlyList<uint> DataRefs,
    IReadOnlyList<uint> Anchors,
    IReadOnlyList<uint> Readers,
    int Line = 0)
{
    /// <summary>One past the last byte of the vanilla rows: the table is <c>[Address, End)</c>.</summary>
    public ulong End => Address + (ulong)Rows * Stride;

    public bool Contains(uint value) => value >= Address && value < End;
}

/// <summary>One <c>[[bound]]</c> row: a compare or count against the vanilla size of a registry (8.3 "widens each bound").</summary>
public sealed record BoundRow(
    uint At,
    string Key,
    uint Vanilla,
    int Delta,
    BoundOver Over,
    BoundBody Body,
    uint? StepBytes,
    uint? RowBytes,
    int Line = 0);

/// <summary>
/// One <c>[[limit]]</c> row: compares and loop ends against a fixed limit that is never widened (design 8.3 R5d).
/// <see cref="Word"/>: the limit is a copy of this data word (the instruction compares two registers), not an immediate.
/// </summary>
public sealed record LimitRow(IReadOnlyList<uint> At, string Key, uint Vanilla, uint? Word, int Line = 0);

/// <summary>A range of a <c>split</c> quirk: <c>[Start, End)</c>, <c>End = -1</c> for the registry limit.</summary>
public sealed record QuirkRange(long Start, long End);

/// <summary>One <c>[[quirk]]</c> row: a hard-coded test of one id (or a few) that becomes a flag (8.3 "turns each quirk into data").</summary>
public sealed record QuirkRow(
    uint At,
    string Key,
    string Flag,
    QuirkTest Test,
    IReadOnlyList<uint> VanillaIds,
    uint? SpanStart,
    uint? SpanEnd,
    uint? Mask,
    string? Form,
    IReadOnlyList<QuirkRange> Ranges,
    string? Branch,
    uint? Lo,
    uint? Hi,
    bool VanillaIdIsList,
    int Line = 0,
    string? Kept = null);

/// <summary>One <c>[[unmapped]]</c> row: a per-id use the map cannot rewrite; a hook handles it (8.3 "Address forms").</summary>
public sealed record UnmappedRow(
    uint At,
    string Key,
    string Reason,
    string Fallback,
    string Hook,
    uint Entry,
    string Proto,
    string Kind,
    string NoMod,
    int Line = 0);

/// <summary>One <c>[[record_field]]</c> row: an id-valued field of the save record that the sanitiser rewrites (design 13).</summary>
/// <param name="Empty">The field's empty value; null for <c>empty = "none"</c>.</param>
public sealed record RecordFieldRow(
    string Name,
    string Key,
    uint Offset,
    uint Stride,
    uint Rows,
    uint Count,
    uint Width,
    uint? Empty,
    int Line = 0);

/// <summary>
/// <c>projects/&lt;project&gt;/tables.toml</c>, the relocation map of the mod system (docs/mod-system-design.md 8.3,
/// docs/mod-system-phase4.md G2 / G3): tables, bounds, limits, quirks, unmapped uses and record fields. Parsing is strict:
/// an unknown key, a key that is not valid for the row kind (or the quirk's test), a wrong type or value, a missing field
/// or a duplicate name is an error that names the line. The header comment of the project's file is the format reference.
/// </summary>
public sealed record TablesManifest(
    int Version,
    IReadOnlyList<TableRow> Tables,
    IReadOnlyList<BoundRow> Bounds,
    IReadOnlyList<LimitRow> Limits,
    IReadOnlyList<QuirkRow> Quirks,
    IReadOnlyList<UnmappedRow> Unmapped,
    IReadOnlyList<RecordFieldRow> RecordFields)
{
    public const int CurrentVersion = 1;

    /// <summary>The size of the save record (vault entities/save-record): a record field must lie inside it.</summary>
    public const uint RecordSize = 0x2218;

    public static readonly string[] TableKeys =
    [
        "name", "key", "address", "stride", "rows", "capacity", "writable", "relocate", "fill", "sites", "end_sites",
        "data_refs", "anchors", "readers"
    ];

    public static readonly string[] BoundKeys = ["at", "key", "vanilla", "delta", "over", "body", "step_bytes", "row_bytes"];
    public static readonly string[] LimitKeys = ["at", "key", "vanilla", "word"];
    public static readonly string[] QuirkKeys = ["at", "key", "flag", "test", "vanilla_id", "span", "mask", "form", "ranges", "branch", "lo", "hi", "kept"];

    /// <summary>
    /// The keys a <c>remap</c> quirk may name (phase 9 step 8, L8): the immediates its compares and <c>subi</c>s hold lie in
    /// <c>[Lo, Hi)</c>, and the remap table has <c>Entries</c> halfwords (entry id = the id's base, 0 = the id itself).
    /// <c>object_type</c>: the battle item and hazard types 0x1000-0x12FF (and the stage effect types beside them), so a
    /// type 0x1300-0x1FFF with a base takes its base's outcome; a compare with a stage type below 0x1000 or a support
    /// type from 0x2000 has the same outcome for the id and its base and is not a row.
    /// </summary>
    public static readonly IReadOnlyDictionary<string, (uint Lo, uint Hi, uint Entries)> RemapKeys =
        new Dictionary<string, (uint Lo, uint Hi, uint Entries)>(StringComparer.Ordinal)
        {
            ["object_type"] = (0x1000u, 0x1300u, 0x10000u)
        };
    public static readonly string[] UnmappedKeys = ["at", "key", "reason", "fallback", "hook", "entry", "proto", "kind", "no_mod"];
    public static readonly string[] RecordFieldKeys = ["name", "key", "offset", "stride", "rows", "count", "width", "empty"];
    public static readonly string[] UnmappedKinds = ["internal", "list", "provider", "filter", "data-only", "record_route"];
    public static readonly string[] SplitBranches = ["lt", "le", "gt", "ge"];

    /// <summary>The keys a quirk of each test takes besides <c>at</c>, <c>key</c>, <c>flag</c> and <c>test</c>.</summary>
    private static readonly Dictionary<QuirkTest, (string[] Required, string[] Optional)> QuirkFields = new()
    {
        [QuirkTest.Eq] = (["vanilla_id"], []),
        [QuirkTest.Encoding] = (["vanilla_id"], []),
        [QuirkTest.Arith] = (["vanilla_id"], []),
        [QuirkTest.Tree] = (["vanilla_id", "span"], []),
        [QuirkTest.Mask] = (["vanilla_id", "mask"], ["form"]),
        [QuirkTest.Split] = (["vanilla_id", "ranges", "branch"], []),
        [QuirkTest.Range] = (["lo", "hi"], []),
        [QuirkTest.Remap] = (["vanilla_id"], ["span", "kept"])
    };

    public static string FillName(TableFill fill) => fill switch
    {
        TableFill.Id => "id",
        TableFill.Searched => "searched",
        TableFill.Order => "order",
        _ => "zero"
    };

    public static string TestName(QuirkTest test) => test switch
    {
        QuirkTest.Eq => "eq",
        QuirkTest.Tree => "tree",
        QuirkTest.Mask => "mask",
        QuirkTest.Split => "split",
        QuirkTest.Range => "range",
        QuirkTest.Arith => "arith",
        QuirkTest.Remap => "remap",
        _ => "encoding"
    };

    public static string OverName(BoundOver over) => over switch
    {
        BoundOver.Ids => "ids",
        BoundOver.Entries => "entries",
        _ => "split"
    };

    public static string BodyName(BoundBody body) => body switch
    {
        BoundBody.Order => "order",
        BoundBody.Read => "read",
        BoundBody.Write => "write",
        _ => "fixed"
    };

    public int RelocatedCount => Tables.Count(static table => table.Relocate);

    /// <summary>Every <c>sites</c> entry of every table (the site total of check-tables).</summary>
    public int SiteCount => Tables.Sum(static table => table.Sites.Count);

    public static TablesManifest Load(string path) => Parse(File.ReadAllText(path), Path.GetFileName(path));

    public static TablesManifest Parse(string text, string sourceName = "tables.toml")
    {
        TomlTable document;
        try
        {
            document = SitesToml.Parse(text, sourceName);
        }
        catch (TomlException ex)
        {
            throw new InvalidDataException(ex.Message, ex);
        }
        var errors = new List<string>();
        void Fail(int line, string message) => errors.Add($"{sourceName}:{line}: {message}");

        foreach (var (key, value) in document.Entries)
        {
            if (key is not ("format" or "table" or "bound" or "limit" or "quirk" or "unmapped" or "record_field"))
                Fail(value.Line, $"unknown top-level key '{key}' ([format], [[table]], [[bound]], [[limit]], [[quirk]], [[unmapped]] and [[record_field]] only)");
        }

        var version = 0;
        switch (document.Get("format"))
        {
            case null:
                Fail(1, "missing [format] (version = 1)");
                break;
            case TomlTable { IsInline: false } format:
                foreach (var (key, value) in format.Entries)
                {
                    if (key != "version")
                        Fail(value.Line, $"unknown [format] key '{key}' (version only)");
                }
                switch (format.Get("version"))
                {
                    case null:
                        Fail(format.Line, "missing [format] version");
                        break;
                    case TomlInteger { Value: CurrentVersion }:
                        version = CurrentVersion;
                        break;
                    case TomlInteger other:
                        Fail(other.Line, $"format version {other.Value} is not supported (this translator reads version {CurrentVersion})");
                        break;
                    case { } other:
                        Fail(other.Line, $"[format] version must be an integer, not {other.TypeName}");
                        break;
                }
                break;
            case { } other:
                Fail(other.Line, $"'format' must be written as a [format] table, not {other.TypeName}");
                break;
        }

        var tables = ParseRows(document, "table", Fail, ParseTable);
        var bounds = ParseRows(document, "bound", Fail, ParseBound);
        var limits = ParseRows(document, "limit", Fail, ParseLimit);
        var quirks = ParseRows(document, "quirk", Fail, ParseQuirk);
        var unmapped = ParseRows(document, "unmapped", Fail, ParseUnmapped);
        var recordFields = ParseRows(document, "record_field", Fail, ParseRecordField);

        foreach (var group in tables.GroupBy(static table => table.Name, StringComparer.Ordinal).Where(static group => group.Count() > 1))
        {
            Fail(group.Skip(1).First().Line,
                $"table name '{group.Key}' is used by {group.Count()} rows (lines {string.Join(", ", group.Select(static table => table.Line))})");
        }
        foreach (var group in recordFields.GroupBy(static field => field.Name, StringComparer.Ordinal).Where(static group => group.Count() > 1))
        {
            Fail(group.Skip(1).First().Line,
                $"record field name '{group.Key}' is used by {group.Count()} rows (lines {string.Join(", ", group.Select(static field => field.Line))})");
        }
        foreach (var group in bounds.GroupBy(static bound => bound.At).Where(static group => group.Count() > 1))
        {
            Fail(group.Skip(1).First().Line,
                $"bound at 0x{group.Key:X8} has {group.Count()} rows (lines {string.Join(", ", group.Select(static bound => bound.Line))})");
        }

        if (errors.Count > 0)
            throw new InvalidDataException(string.Join(Environment.NewLine, errors));
        return new TablesManifest(version, tables, bounds, limits, quirks, unmapped, recordFields);
    }

    private delegate T? RowParser<T>(TomlTable row, Action<int, string> fail) where T : class;

    private static List<T> ParseRows<T>(TomlTable document, string name, Action<int, string> fail, RowParser<T> parse)
        where T : class
    {
        var rows = new List<T>();
        switch (document.Get(name))
        {
            case null:
                break;
            case TomlArray { IsArrayOfTables: true } array:
                foreach (var row in array.Items.Cast<TomlTable>())
                {
                    if (parse(row, fail) is { } parsed)
                        rows.Add(parsed);
                }
                break;
            case { } other:
                fail(other.Line, $"'{name}' must be written as [[{name}]] tables");
                break;
        }
        return rows;
    }

    /// <summary>A failure sink for one row: remembers whether the row failed.</summary>
    private sealed class RowErrors(Action<int, string> fail)
    {
        public bool Failed { get; private set; }

        public void Fail(int line, string message)
        {
            Failed = true;
            fail(line, message);
        }
    }

    private static void RejectUnknown(TomlTable row, string kind, string[] keys, RowErrors errors)
    {
        foreach (var (key, value) in row.Entries)
        {
            if (Array.IndexOf(keys, key) < 0)
                errors.Fail(value.Line, $"unknown [[{kind}]] key '{key}'");
        }
    }

    private static TableRow? ParseTable(TomlTable row, Action<int, string> fail)
    {
        var errors = new RowErrors(fail);
        RejectUnknown(row, "table", TableKeys, errors);
        var name = Fields.RequiredString(row, "name", errors.Fail);
        var key = Fields.RequiredString(row, "key", errors.Fail);
        var address = Fields.RequiredUInt32(row, "address", errors.Fail);
        var stride = Fields.RequiredUInt32(row, "stride", errors.Fail);
        var rows = Fields.RequiredUInt32(row, "rows", errors.Fail);
        var capacity = Fields.RequiredUInt32(row, "capacity", errors.Fail);
        var writable = Fields.RequiredBoolean(row, "writable", errors.Fail);
        var relocate = Fields.OptionalBoolean(row, "relocate", errors.Fail) ?? true;
        var fill = TableFill.Id;
        switch (Fields.OptionalString(row, "fill", errors.Fail))
        {
            case null or "id": break;
            case "searched": fill = TableFill.Searched; break;
            case "order": fill = TableFill.Order; break;
            case "zero": fill = TableFill.Zero; break;
            case var other:
                errors.Fail(row.Get("fill")!.Line, $"fill '{other}' is not id, searched, order or zero");
                break;
        }
        var sites = Fields.RequiredAddressArray(row, "sites", errors.Fail);
        var endSites = Fields.RequiredAddressArray(row, "end_sites", errors.Fail);
        var dataRefs = Fields.RequiredAddressArray(row, "data_refs", errors.Fail);
        var anchors = Fields.OptionalAddressArray(row, "anchors", errors.Fail) ?? [];
        var readers = Fields.OptionalAddressArray(row, "readers", errors.Fail) ?? [];

        if (name is { Length: 0 })
            errors.Fail(row.Get("name")!.Line, "'name' is empty");
        if (name is not null && name.Any(static character => char.IsWhiteSpace(character) || char.IsControl(character)))
            errors.Fail(row.Get("name")!.Line, $"table name '{name}' contains white space");
        if (key is { Length: 0 })
            errors.Fail(row.Get("key")!.Line, "'key' is empty");
        if (stride == 0)
            errors.Fail(row.Get("stride")!.Line, "stride = 0");
        if (rows == 0)
            errors.Fail(row.Get("rows")!.Line, "rows = 0");
        if (rows is { } rowCount && capacity is { } capacityCount && capacityCount < rowCount)
            errors.Fail(row.Get("capacity")!.Line, $"capacity {capacityCount} is below rows {rowCount}");
        if (address is { } start && stride is { } width && rows is { } count && start + (ulong)width * count > 0x1_0000_0000UL)
            errors.Fail(row.Get("rows")!.Line, $"{count} rows of 0x{width:X} from 0x{start:X8} run past 0xFFFFFFFF");
        if (!relocate)
        {
            if (row.Get("fill") is { } fillValue)
                errors.Fail(fillValue.Line, "'fill' is not valid for a table with relocate = false (it has no copy)");
            if (rows is { } rowCount2 && capacity is { } capacityCount2 && capacityCount2 != rowCount2)
                errors.Fail(row.Get("capacity")!.Line, $"a table with relocate = false has no copy: capacity {capacityCount2} must equal rows {rowCount2}");
        }
        else if (row.Get("readers") is { } readersValue)
        {
            errors.Fail(readersValue.Line, "'readers' is valid only with relocate = false (the readers of a table that stays in place)");
        }
        if (fill == TableFill.Zero && writable == false)
            errors.Fail(row.Get("fill")!.Line, "fill = \"zero\" is for a table the game writes itself (writable = true)");
        Fields.CheckAligned(row, "sites", sites, errors.Fail);
        Fields.CheckAligned(row, "end_sites", endSites, errors.Fail);
        Fields.CheckAligned(row, "anchors", anchors, errors.Fail);
        Fields.CheckAligned(row, "readers", readers, errors.Fail);
        Fields.CheckDistinct(row, "sites", sites, errors.Fail);
        Fields.CheckDistinct(row, "anchors", anchors, errors.Fail);
        Fields.CheckDistinct(row, "end_sites", endSites, errors.Fail);
        if (sites is not null)
        {
            foreach (var overlap in sites.Intersect(anchors).Concat(sites.Intersect(endSites ?? [])))
                errors.Fail(row.Get("sites")!.Line, $"0x{overlap:X8} is listed as a site and as an anchor or end site");
        }

        if (errors.Failed || name is null || key is null || address is null || stride is null || rows is null ||
            capacity is null || writable is null || sites is null || endSites is null || dataRefs is null)
            return null;
        return new TableRow(name, key, address.Value, stride.Value, rows.Value, capacity.Value, writable.Value, relocate, fill,
            sites, endSites, dataRefs, anchors, readers, row.Line);
    }

    private static BoundRow? ParseBound(TomlTable row, Action<int, string> fail)
    {
        var errors = new RowErrors(fail);
        RejectUnknown(row, "bound", BoundKeys, errors);
        var at = Fields.RequiredUInt32(row, "at", errors.Fail);
        var key = Fields.RequiredString(row, "key", errors.Fail);
        var vanilla = Fields.RequiredUInt32(row, "vanilla", errors.Fail);
        var delta = Fields.RequiredInt32(row, "delta", errors.Fail);
        BoundOver? over = Fields.RequiredString(row, "over", errors.Fail) switch
        {
            null => null,
            "ids" => BoundOver.Ids,
            "entries" => BoundOver.Entries,
            "split" => BoundOver.Split,
            var other => Fields.Invalid<BoundOver>(row, "over", $"over '{other}' is not ids, entries or split", errors.Fail)
        };
        BoundBody? body = Fields.RequiredString(row, "body", errors.Fail) switch
        {
            null => null,
            "order" => BoundBody.Order,
            "read" => BoundBody.Read,
            "write" => BoundBody.Write,
            "fixed" => BoundBody.Fixed,
            var other => Fields.Invalid<BoundBody>(row, "body", $"body '{other}' is not order, read, write or fixed", errors.Fail)
        };
        var stepBytes = Fields.OptionalUInt32(row, "step_bytes", errors.Fail);
        var rowBytes = Fields.OptionalUInt32(row, "row_bytes", errors.Fail);
        if ((stepBytes is null) != (rowBytes is null))
            errors.Fail(row.Line, "'step_bytes' and 'row_bytes' come together (a count of copy steps, not of rows)");
        if (stepBytes == 0 || rowBytes == 0)
            errors.Fail(row.Line, "'step_bytes' and 'row_bytes' must not be 0");
        if (at is { } address && address % 4 != 0)
            errors.Fail(row.Get("at")!.Line, $"at 0x{address:X8} is not 4-aligned");
        if (errors.Failed || at is null || key is null || vanilla is null || delta is null || over is null || body is null)
            return null;
        return new BoundRow(at.Value, key, vanilla.Value, delta.Value, over.Value, body.Value, stepBytes, rowBytes, row.Line);
    }

    private static LimitRow? ParseLimit(TomlTable row, Action<int, string> fail)
    {
        var errors = new RowErrors(fail);
        RejectUnknown(row, "limit", LimitKeys, errors);
        var at = Fields.RequiredAddressArray(row, "at", errors.Fail);
        var key = Fields.RequiredString(row, "key", errors.Fail);
        var vanilla = Fields.RequiredUInt32(row, "vanilla", errors.Fail);
        var word = Fields.OptionalUInt32(row, "word", errors.Fail);
        if (at is { Count: 0 })
            errors.Fail(row.Get("at")!.Line, "'at' is empty");
        Fields.CheckAligned(row, "at", at, errors.Fail);
        Fields.CheckDistinct(row, "at", at, errors.Fail);
        if (word is { } dataWord && dataWord % 4 != 0)
            errors.Fail(row.Get("word")!.Line, $"word 0x{dataWord:X8} is not 4-aligned");
        if (errors.Failed || at is null || key is null || vanilla is null)
            return null;
        return new LimitRow(at, key, vanilla.Value, word, row.Line);
    }

    private static QuirkRow? ParseQuirk(TomlTable row, Action<int, string> fail)
    {
        var errors = new RowErrors(fail);
        RejectUnknown(row, "quirk", QuirkKeys, errors);
        var at = Fields.RequiredUInt32(row, "at", errors.Fail);
        var key = Fields.RequiredString(row, "key", errors.Fail);
        var flag = Fields.RequiredString(row, "flag", errors.Fail);
        QuirkTest? test = Fields.RequiredString(row, "test", errors.Fail) switch
        {
            null => null,
            "eq" => QuirkTest.Eq,
            "tree" => QuirkTest.Tree,
            "mask" => QuirkTest.Mask,
            "split" => QuirkTest.Split,
            "range" => QuirkTest.Range,
            "arith" => QuirkTest.Arith,
            "encoding" => QuirkTest.Encoding,
            "remap" => QuirkTest.Remap,
            var other => Fields.Invalid<QuirkTest>(row, "test", $"test '{other}' is not eq, tree, mask, split, range, arith, encoding or remap", errors.Fail)
        };
        if (flag is { Length: 0 })
            errors.Fail(row.Get("flag")!.Line, "'flag' is empty");
        if (at is { } address && address % 4 != 0)
            errors.Fail(row.Get("at")!.Line, $"at 0x{address:X8} is not 4-aligned");

        IReadOnlyList<uint> vanillaIds = [];
        var vanillaIsList = false;
        uint? spanStart = null, spanEnd = null, mask = null, lo = null, hi = null;
        string? form = null, branch = null;
        IReadOnlyList<QuirkRange> ranges = [];
        if (test is { } kind)
        {
            var (required, optional) = QuirkFields[kind];
            foreach (var (name, value) in row.Entries)
            {
                if (name is "at" or "key" or "flag" or "test")
                    continue;
                if (Array.IndexOf(QuirkKeys, name) >= 0 && Array.IndexOf(required, name) < 0 && Array.IndexOf(optional, name) < 0)
                    errors.Fail(value.Line, $"'{name}' is not valid for test = \"{TestName(kind)}\"");
            }
            foreach (var name in required)
            {
                if (row.Get(name) is null)
                    errors.Fail(row.Line, $"missing '{name}' (test = \"{TestName(kind)}\")");
            }

            switch (row.Get("vanilla_id"))
            {
                case null:
                    break;
                case TomlInteger:
                    vanillaIds = [Fields.OptionalUInt32(row, "vanilla_id", errors.Fail) ?? 0];
                    break;
                case TomlArray { IsArrayOfTables: false }:
                    vanillaIsList = true;
                    vanillaIds = Fields.OptionalAddressArray(row, "vanilla_id", errors.Fail) ?? [];
                    if (vanillaIds.Count == 0)
                        errors.Fail(row.Get("vanilla_id")!.Line, "'vanilla_id' is empty");
                    if (kind != QuirkTest.Remap)   // a remap row lists the immediates of its compares in order (repeats allowed)
                        Fields.CheckDistinct(row, "vanilla_id", vanillaIds, errors.Fail);
                    break;
                case var other:
                    errors.Fail(other.Line, $"'vanilla_id' must be an integer or an array of integers, not {other.TypeName}");
                    break;
            }
            if (vanillaIsList && kind is QuirkTest.Eq or QuirkTest.Encoding or QuirkTest.Arith or QuirkTest.Split)
                errors.Fail(row.Get("vanilla_id")!.Line, $"test = \"{TestName(kind)}\" compares one id: 'vanilla_id' is an integer (one row per compare)");

            if (row.Get("span") is { } spanValue)
            {
                var span = Fields.OptionalAddressArray(row, "span", errors.Fail);
                if (span is { Count: 2 })
                {
                    spanStart = span[0];
                    spanEnd = span[1];
                    if (span[1] <= span[0])
                        errors.Fail(spanValue.Line, $"span [0x{span[0]:X8}, 0x{span[1]:X8}) is empty");
                    else if (at is { } first && (first < span[0] || first >= span[1]))
                        errors.Fail(spanValue.Line, $"at 0x{first:X8} lies outside its span [0x{span[0]:X8}, 0x{span[1]:X8})");
                    Fields.CheckAligned(row, "span", span, errors.Fail);
                }
                else if (span is not null)
                {
                    errors.Fail(spanValue.Line, "'span' is [first, end): two addresses");
                }
            }
            mask = Fields.OptionalUInt32(row, "mask", errors.Fail);
            if (mask == 0)
                errors.Fail(row.Get("mask")!.Line, "mask = 0");
            form = Fields.OptionalString(row, "form", errors.Fail);
            if (form is not null && form is not ("and." or "andi." or "andis." or "rlwinm."))
                errors.Fail(row.Get("form")!.Line, $"form '{form}' is not and., andi., andis. or rlwinm.");
            branch = Fields.OptionalString(row, "branch", errors.Fail);
            if (branch is not null && Array.IndexOf(SplitBranches, branch) < 0)
                errors.Fail(row.Get("branch")!.Line, $"branch '{branch}' is not lt, le, gt or ge");
            lo = Fields.OptionalUInt32(row, "lo", errors.Fail);
            hi = Fields.OptionalUInt32(row, "hi", errors.Fail);
            if (lo is { } low && hi is { } high && high <= low)
                errors.Fail(row.Get("hi")!.Line, $"range [0x{low:X}, 0x{high:X}) is empty");
            if (row.Get("ranges") is { } rangesValue)
                ranges = ParseRanges(rangesValue, errors);
        }

        // Phase 9 step 8: a remap row names a key of RemapKeys, its immediates lie in the key's range, and `kept` (a
        // census line checked only) gives its reason.
        var kept = Fields.OptionalString(row, "kept", errors.Fail);
        if (kept is { Length: 0 })
            errors.Fail(row.Get("kept")!.Line, "'kept' is empty (the reason the instruction stays as code)");
        if (test == QuirkTest.Remap && key is not null)
        {
            if (!RemapKeys.TryGetValue(key, out var remap))
                errors.Fail(row.Get("key")!.Line, $"a remap row's key is one of {string.Join(", ", RemapKeys.Keys)}, not '{key}'");
            else
            {
                foreach (var outside in vanillaIds.Where(id => id < remap.Lo || id >= remap.Hi).Take(1))
                    errors.Fail(row.Get("vanilla_id")!.Line, $"vanilla_id 0x{outside:X} lies outside the {key} remap range [0x{remap.Lo:X}, 0x{remap.Hi:X})");
            }
        }

        if (errors.Failed || at is null || key is null || flag is null || test is null)
            return null;
        return new QuirkRow(at.Value, key, flag, test.Value, vanillaIds, spanStart, spanEnd, mask, form, ranges, branch, lo, hi,
            vanillaIsList, row.Line, kept);
    }

    private static IReadOnlyList<QuirkRange> ParseRanges(TomlValue value, RowErrors errors)
    {
        if (value is not TomlArray { IsArrayOfTables: false } array || array.Items.Count == 0)
        {
            errors.Fail(value.Line, "'ranges' is an array of [start, end] pairs (end -1 = the registry limit)");
            return [];
        }
        var ranges = new List<QuirkRange>();
        foreach (var item in array.Items)
        {
            if (item is TomlArray { Items: [TomlInteger start, TomlInteger end] } &&
                start.Value is >= 0 and <= uint.MaxValue && (end.Value == -1 || end.Value > start.Value && end.Value <= uint.MaxValue))
            {
                ranges.Add(new QuirkRange(start.Value, end.Value));
            }
            else
            {
                errors.Fail(item.Line, "a 'ranges' entry is [start, end] with start < end (end -1 = the registry limit)");
            }
        }
        for (var i = 1; i < ranges.Count; i++)
        {
            if (ranges[i - 1].End == -1 || ranges[i].Start < ranges[i - 1].End)
                errors.Fail(value.Line, "'ranges' must be ascending and disjoint; only the last may end at -1");
        }
        return ranges;
    }

    private static UnmappedRow? ParseUnmapped(TomlTable row, Action<int, string> fail)
    {
        var errors = new RowErrors(fail);
        RejectUnknown(row, "unmapped", UnmappedKeys, errors);
        var at = Fields.RequiredUInt32(row, "at", errors.Fail);
        var key = Fields.RequiredString(row, "key", errors.Fail);
        var reason = Fields.RequiredString(row, "reason", errors.Fail);
        var fallback = Fields.RequiredString(row, "fallback", errors.Fail);
        var hook = Fields.RequiredString(row, "hook", errors.Fail);
        var entry = Fields.RequiredUInt32(row, "entry", errors.Fail);
        var proto = Fields.RequiredString(row, "proto", errors.Fail);
        var kind = Fields.RequiredString(row, "kind", errors.Fail);
        var noMod = Fields.RequiredString(row, "no_mod", errors.Fail);
        if (fallback is not null and not ("hook" or "extended_record"))
            errors.Fail(row.Get("fallback")!.Line, $"fallback '{fallback}' is not hook or extended_record");
        if (kind is not null && Array.IndexOf(UnmappedKinds, kind) < 0)
            errors.Fail(row.Get("kind")!.Line, $"kind '{kind}' is not {string.Join(", ", UnmappedKinds)}");
        if (hook is { Length: 0 })
            errors.Fail(row.Get("hook")!.Line, "'hook' is empty");
        if (at is { } address && address % 4 != 0)
            errors.Fail(row.Get("at")!.Line, $"at 0x{address:X8} is not 4-aligned");
        if (entry is { } start && start % 4 != 0)
            errors.Fail(row.Get("entry")!.Line, $"entry 0x{start:X8} is not 4-aligned");
        if (errors.Failed || at is null || key is null || reason is null || fallback is null || hook is null || entry is null ||
            proto is null || kind is null || noMod is null)
            return null;
        return new UnmappedRow(at.Value, key, reason, fallback, hook, entry.Value, proto, kind, noMod, row.Line);
    }

    private static RecordFieldRow? ParseRecordField(TomlTable row, Action<int, string> fail)
    {
        var errors = new RowErrors(fail);
        RejectUnknown(row, "record_field", RecordFieldKeys, errors);
        var name = Fields.RequiredString(row, "name", errors.Fail);
        var key = Fields.RequiredString(row, "key", errors.Fail);
        var offset = Fields.RequiredUInt32(row, "offset", errors.Fail);
        var stride = Fields.RequiredUInt32(row, "stride", errors.Fail);
        var rows = Fields.RequiredUInt32(row, "rows", errors.Fail);
        var count = Fields.RequiredUInt32(row, "count", errors.Fail);
        var width = Fields.RequiredUInt32(row, "width", errors.Fail);
        uint? empty = null;
        switch (row.Get("empty"))
        {
            case null:
                errors.Fail(row.Line, "missing 'empty' (the field's empty value, or \"none\")");
                break;
            case TomlString { Value: "none" }:
                break;
            case TomlInteger { Value: >= 0 and <= uint.MaxValue } integer:
                empty = (uint)integer.Value;
                break;
            case var other:
                errors.Fail(other.Line, "'empty' is an integer (the field's empty value) or \"none\"");
                break;
        }
        if (width is not null and not (1 or 2 or 4))
            errors.Fail(row.Get("width")!.Line, $"width {width} is not 1, 2 or 4");
        if (rows == 0 || count == 0)
            errors.Fail(row.Line, "'rows' and 'count' must not be 0");
        if (offset is { } start && stride is { } step && rows is { } rowCount and > 0 && count is { } fields and > 0 && width is { } size &&
            start + (ulong)step * (rowCount - 1) + (ulong)fields * size > RecordSize)
            errors.Fail(row.Get("offset")!.Line, $"the field's last row ends past the 0x{RecordSize:X}-byte record");
        if (empty is { } emptyValue && width is { } fieldWidth and < 4 && emptyValue >> (int)(fieldWidth * 8) != 0)
            errors.Fail(row.Get("empty")!.Line, $"empty 0x{emptyValue:X} does not fit {fieldWidth} byte(s)");
        if (errors.Failed || name is null || key is null || offset is null || stride is null || rows is null || count is null || width is null)
            return null;
        return new RecordFieldRow(name, key, offset.Value, stride.Value, rows.Value, count.Value, width.Value, empty, row.Line);
    }

    // ------------------------------------------------------------------
    // Writing
    // ------------------------------------------------------------------

    /// <summary>
    /// The canonical text of this manifest: <paramref name="header"/> comment lines, <c>[format]</c>, then every row kind
    /// in file order (tables, bounds, limits, quirks, unmapped, record fields), LF line ends. <see cref="Parse"/> reads it
    /// back to the same rows.
    /// </summary>
    public string Serialize(IEnumerable<string>? header = null)
    {
        var output = new StringBuilder();
        foreach (var line in header ?? [])
            output.Append(line.Length == 0 ? "#" : "# " + line).Append('\n');
        output.Append("[format]\nversion = ").Append(Version.ToString(CultureInfo.InvariantCulture)).Append('\n');
        foreach (var table in Tables)
        {
            Begin("table");
            Field("name", SitesManifest.Quote(table.Name));
            Field("key", SitesManifest.Quote(table.Key));
            Field("address", Hex(table.Address));
            Field("stride", Small(table.Stride));
            Field("rows", Decimal(table.Rows));
            Field("capacity", Decimal(table.Capacity));
            Field("writable", Bool(table.Writable));
            if (!table.Relocate)
                Field("relocate", "false");
            else if (table.Fill != TableFill.Id)
                Field("fill", SitesManifest.Quote(FillName(table.Fill)));
            Field("sites", List(table.Sites));
            Field("end_sites", List(table.EndSites));
            Field("data_refs", List(table.DataRefs));
            if (table.Anchors.Count > 0)
                Field("anchors", List(table.Anchors));
            if (table.Readers.Count > 0)
                Field("readers", List(table.Readers));
        }
        foreach (var bound in Bounds)
        {
            Begin("bound");
            Field("at", Hex(bound.At));
            Field("key", SitesManifest.Quote(bound.Key));
            Field("vanilla", Small(bound.Vanilla));
            Field("delta", bound.Delta.ToString(CultureInfo.InvariantCulture));
            Field("over", SitesManifest.Quote(OverName(bound.Over)));
            Field("body", SitesManifest.Quote(BodyName(bound.Body)));
            if (bound.StepBytes is { } step && bound.RowBytes is { } rowBytes)
            {
                Field("step_bytes", Small(step));
                Field("row_bytes", Small(rowBytes));
            }
        }
        foreach (var limit in Limits)
        {
            Begin("limit");
            Field("at", List(limit.At));
            Field("key", SitesManifest.Quote(limit.Key));
            Field("vanilla", Small(limit.Vanilla));
            if (limit.Word is { } word)
                Field("word", Hex(word));
        }
        foreach (var quirk in Quirks)
        {
            Begin("quirk");
            Field("at", Hex(quirk.At));
            Field("key", SitesManifest.Quote(quirk.Key));
            Field("flag", SitesManifest.Quote(quirk.Flag));
            if (quirk.Test != QuirkTest.Range)
                Field("vanilla_id", quirk.VanillaIdIsList ? "[" + string.Join(", ", quirk.VanillaIds.Select(Small)) + "]" : Small(quirk.VanillaIds[0]));
            Field("test", SitesManifest.Quote(TestName(quirk.Test)));
            if (quirk.SpanStart is { } start && quirk.SpanEnd is { } end)
                Field("span", $"[{Hex(start)}, {Hex(end)}]");
            if (quirk.Mask is { } mask)
                Field("mask", Small(mask));
            if (quirk.Form is { } form)
                Field("form", SitesManifest.Quote(form));
            if (quirk.Ranges.Count > 0)
                Field("ranges", "[" + string.Join(", ", quirk.Ranges.Select(static range =>
                    $"[{Small((uint)range.Start)}, {(range.End < 0 ? "-1" : Small((uint)range.End))}]")) + "]");
            if (quirk.Branch is { } branch)
                Field("branch", SitesManifest.Quote(branch));
            if (quirk.Lo is { } lo)
                Field("lo", Small(lo));
            if (quirk.Hi is { } hi)
                Field("hi", Small(hi));
            if (quirk.Kept is { } kept)
                Field("kept", SitesManifest.Quote(kept));
        }
        foreach (var row in Unmapped)
        {
            Begin("unmapped");
            Field("at", Hex(row.At));
            Field("key", SitesManifest.Quote(row.Key));
            Field("reason", SitesManifest.Quote(row.Reason));
            Field("fallback", SitesManifest.Quote(row.Fallback));
            Field("hook", SitesManifest.Quote(row.Hook));
            Field("entry", Hex(row.Entry));
            Field("proto", SitesManifest.Quote(row.Proto));
            Field("kind", SitesManifest.Quote(row.Kind));
            Field("no_mod", SitesManifest.Quote(row.NoMod));
        }
        foreach (var field in RecordFields)
        {
            Begin("record_field");
            Field("name", SitesManifest.Quote(field.Name));
            Field("key", SitesManifest.Quote(field.Key));
            Field("offset", Small(field.Offset));
            Field("stride", Small(field.Stride));
            Field("rows", Decimal(field.Rows));
            Field("count", Decimal(field.Count));
            Field("width", Decimal(field.Width));
            Field("empty", field.Empty is { } empty ? Small(empty) : SitesManifest.Quote("none"));
        }
        return output.ToString();

        void Begin(string kind) => output.Append('\n').Append("[[").Append(kind).Append("]]").Append('\n');
        void Field(string key, string value) => output.Append(key.PadRight(10)).Append(" = ").Append(value).Append('\n');
    }

    private static string Hex(uint value) => $"0x{value:X8}";
    private static string Small(uint value) => value < 10 ? value.ToString(CultureInfo.InvariantCulture) : $"0x{value:X}";
    private static string Decimal(uint value) => value.ToString(CultureInfo.InvariantCulture);
    private static string Bool(bool value) => value ? "true" : "false";
    private static string List(IReadOnlyList<uint> values) => "[" + string.Join(", ", values.Select(Hex)) + "]";

    // ------------------------------------------------------------------
    // Typed field access
    // ------------------------------------------------------------------

    private static class Fields
    {
        public static T? Invalid<T>(TomlTable row, string key, string message, Action<int, string> fail) where T : struct
        {
            fail(row.Get(key)!.Line, message);
            return null;
        }

        public static string? RequiredString(TomlTable table, string key, Action<int, string> fail)
        {
            if (table.Get(key) is null)
            {
                fail(table.Line, $"missing '{key}'");
                return null;
            }
            return OptionalString(table, key, fail);
        }

        public static string? OptionalString(TomlTable table, string key, Action<int, string> fail)
        {
            switch (table.Get(key))
            {
                case null:
                    return null;
                case TomlString text:
                    return text.Value;
                case var other:
                    fail(other.Line, $"'{key}' must be a string, not {other.TypeName}");
                    return null;
            }
        }

        public static uint? RequiredUInt32(TomlTable table, string key, Action<int, string> fail)
        {
            if (table.Get(key) is null)
            {
                fail(table.Line, $"missing '{key}'");
                return null;
            }
            return OptionalUInt32(table, key, fail);
        }

        public static uint? OptionalUInt32(TomlTable table, string key, Action<int, string> fail)
        {
            switch (table.Get(key))
            {
                case null:
                    return null;
                case TomlInteger { Value: >= 0 and <= uint.MaxValue } integer:
                    return (uint)integer.Value;
                case TomlInteger integer:
                    fail(integer.Line, $"'{key}' = {integer.Value} is not an unsigned 32-bit value");
                    return null;
                case var other:
                    fail(other.Line, $"'{key}' must be an integer, not {other.TypeName}");
                    return null;
            }
        }

        public static int? RequiredInt32(TomlTable table, string key, Action<int, string> fail)
        {
            switch (table.Get(key))
            {
                case null:
                    fail(table.Line, $"missing '{key}'");
                    return null;
                case TomlInteger { Value: >= int.MinValue and <= int.MaxValue } integer:
                    return (int)integer.Value;
                case TomlInteger integer:
                    fail(integer.Line, $"'{key}' = {integer.Value} does not fit 32 bits");
                    return null;
                case var other:
                    fail(other.Line, $"'{key}' must be an integer, not {other.TypeName}");
                    return null;
            }
        }

        public static bool? RequiredBoolean(TomlTable table, string key, Action<int, string> fail)
        {
            if (table.Get(key) is null)
            {
                fail(table.Line, $"missing '{key}'");
                return null;
            }
            return OptionalBoolean(table, key, fail);
        }

        public static bool? OptionalBoolean(TomlTable table, string key, Action<int, string> fail)
        {
            switch (table.Get(key))
            {
                case null:
                    return null;
                case TomlBoolean boolean:
                    return boolean.Value;
                case var other:
                    fail(other.Line, $"'{key}' must be true or false, not {other.TypeName}");
                    return null;
            }
        }

        public static IReadOnlyList<uint>? RequiredAddressArray(TomlTable table, string key, Action<int, string> fail)
        {
            if (table.Get(key) is null)
            {
                fail(table.Line, $"missing '{key}' (write {key} = [] for none)");
                return null;
            }
            return OptionalAddressArray(table, key, fail);
        }

        public static IReadOnlyList<uint>? OptionalAddressArray(TomlTable table, string key, Action<int, string> fail)
        {
            switch (table.Get(key))
            {
                case null:
                    return null;
                case TomlArray { IsArrayOfTables: false } array:
                    var values = new List<uint>();
                    var ok = true;
                    foreach (var item in array.Items)
                    {
                        if (item is TomlInteger { Value: >= 0 and <= uint.MaxValue } integer)
                        {
                            values.Add((uint)integer.Value);
                        }
                        else
                        {
                            ok = false;
                            fail(item.Line, $"'{key}' holds unsigned 32-bit integers only, not {item.TypeName}");
                        }
                    }
                    return ok ? values : null;
                case var other:
                    fail(other.Line, $"'{key}' must be an array of integers, not {other.TypeName}");
                    return null;
            }
        }

        public static void CheckAligned(TomlTable table, string key, IReadOnlyList<uint>? values, Action<int, string> fail)
        {
            foreach (var value in values ?? [])
            {
                if (value % 4 != 0)
                    fail(table.Get(key)!.Line, $"'{key}' address 0x{value:X8} is not 4-aligned");
            }
        }

        public static void CheckDistinct(TomlTable table, string key, IReadOnlyList<uint>? values, Action<int, string> fail)
        {
            foreach (var group in (values ?? []).GroupBy(static value => value).Where(static group => group.Count() > 1))
                fail(table.Get(key)!.Line, $"'{key}' lists 0x{group.Key:X8} {group.Count()} times");
        }
    }
}
