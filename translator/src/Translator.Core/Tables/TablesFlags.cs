using System.Globalization;

namespace Translator.Core.Tables;

/// <summary>
/// The vanilla set of one registry field that a <c>[[quirk]]</c> flag names (docs/mod-system-phase4.md G8, step 3;
/// design 8.1 "Quirk flags are registry fields"): the ids whose vanilla code takes the flag's exit, and the value the
/// field holds for them (1 for a boolean flag; the number after the colon of a value flag, <c>duck_race_mount:4</c>).
/// </summary>
/// <param name="Mask">A <c>mask</c> quirk names the field (<c>1 &lt;&lt; id</c> at an <c>slw</c>): a vanilla entry's
/// value cannot be edited (G8).</param>
public sealed record TableFlagSet(string Key, string Field, uint Value, bool Mask, IReadOnlyList<uint> Ids);

/// <summary>One <c>mask</c> quirk row: the OR word of an extended id at <see cref="At"/> gets <see cref="Mask"/> when the
/// entry sets <see cref="Field"/> (G8 <c>mask_bits</c>).</summary>
public sealed record TableMaskRow(uint At, string Key, string Field, uint Mask);

/// <summary>
/// The flag sets of a map (phase 4 step 3), in key, field and value order. The quirks of the tests <c>eq</c>,
/// <c>tree</c>, <c>mask</c> and <c>arith</c> carry registry fields; <c>split</c>, <c>range</c> and <c>encoding</c> are
/// encodings no entry sets (design 8.1) and give none. A flag's ids:
/// <list type="bullet">
/// <item><c>as:&lt;id&gt;</c> / <c>as:&lt;a&gt;-&lt;b&gt;</c> ("plays as", design 8.3 "Stages"): the ids its name says, which must
/// lie in the row's <c>vanilla_id</c>;</item>
/// <item>the only flag of its row: the row's <c>vanilla_id</c>;</item>
/// <item>one of several flags (<c>a|b</c>): the id at its position, when the row has one id per flag.</item>
/// </list>
/// The sets of one field are the union over its rows. A map whose flags cannot be given ids, or that gives one id two
/// values of one field, fails.
/// </summary>
public static class TablesFlags
{
    public const string AsPrefix = "as:";

    public static (IReadOnlyList<TableFlagSet> Sets, IReadOnlyList<TableMaskRow> Masks) Build(TablesManifest manifest)
    {
        var sets = new SortedDictionary<(string Key, string Field, uint Value), (bool Mask, SortedSet<uint> Ids)>();
        var masks = new List<TableMaskRow>();
        foreach (var quirk in manifest.Quirks)
        {
            if (quirk.Test is not (QuirkTest.Eq or QuirkTest.Tree or QuirkTest.Mask or QuirkTest.Arith))
                continue;
            foreach (var (_, field, value, ids) in RowFlags(quirk))
            {
                var slot = (quirk.Key, field, value);
                if (!sets.TryGetValue(slot, out var set))
                    sets[slot] = set = (false, new SortedSet<uint>());
                set.Ids.UnionWith(ids);
                sets[slot] = (set.Mask || quirk.Test == QuirkTest.Mask, set.Ids);
                if (quirk.Test == QuirkTest.Mask)
                    masks.Add(new TableMaskRow(quirk.At, quirk.Key, field, quirk.Mask!.Value));
            }
        }
        // One id, one value per field.
        foreach (var group in sets.GroupBy(static pair => (pair.Key.Key, pair.Key.Field)))
        {
            var seen = new Dictionary<uint, uint>();
            foreach (var (slot, set) in group)
            {
                foreach (var id in set.Ids)
                {
                    if (seen.TryGetValue(id, out var other) && other != slot.Value)
                        throw new InvalidDataException(Invariant($"tables.toml: {slot.Key} id 0x{id:X} gets two values of the field '{slot.Field}' (0x{other:X} and 0x{slot.Value:X})"));
                    seen[id] = slot.Value;
                }
            }
        }
        var list = sets.Select(static pair => new TableFlagSet(pair.Key.Key, pair.Key.Field, pair.Key.Value, pair.Value.Mask, pair.Value.Ids.ToArray())).ToArray();
        return (list, masks.OrderBy(static row => row.At).ThenBy(static row => row.Field, StringComparer.Ordinal).ToArray());
    }

    /// <summary>
    /// The flags of one <c>eq</c> / <c>tree</c> / <c>mask</c> / <c>arith</c> row, in the order of its <c>flag</c> names: each
    /// name, the field and value it sets, and the ids of the row that take its exit (see the class summary).
    /// </summary>
    public static IReadOnlyList<(string Name, string Field, uint Value, IReadOnlyList<uint> Ids)> RowFlags(QuirkRow quirk)
    {
        var names = quirk.Flag.Split('|');
        var flags = new List<(string, string, uint, IReadOnlyList<uint>)>(names.Length);
        for (var i = 0; i < names.Length; i++)
        {
            var name = names[i];
            IReadOnlyList<uint> ids;
            if (name.StartsWith(AsPrefix, StringComparison.Ordinal))
                ids = AsIds(name, quirk);
            else if (names.Length == 1)
                ids = quirk.VanillaIds;
            else if (names.Length == quirk.VanillaIds.Count)
                ids = [quirk.VanillaIds[i]];
            else
                throw new InvalidDataException(Invariant($"tables.toml:{quirk.Line}: quirk 0x{quirk.At:X8} names {names.Length} flags for {quirk.VanillaIds.Count} vanilla ids: flag '{name}' has no id"));
            var (field, value) = FieldOf(name, quirk);
            flags.Add((name, field, value, ids));
        }
        return flags;
    }

    /// <summary>The field and value a flag name sets: <c>duck_race_mount:4</c> = (<c>duck_race_mount</c>, 4); an
    /// <c>as:</c> flag and a plain name are booleans (value 1).</summary>
    public static (string Field, uint Value) FieldOf(string name, QuirkRow quirk)
    {
        if (name.StartsWith(AsPrefix, StringComparison.Ordinal))
            return (name, 1u);
        var colon = name.IndexOf(':', StringComparison.Ordinal);
        if (colon < 0)
            return (name, 1u);
        var field = name[..colon];
        if (field.Length == 0 || !TryNumber(name[(colon + 1)..], out var value) || value == 0)
            throw new InvalidDataException(Invariant($"tables.toml:{quirk.Line}: quirk 0x{quirk.At:X8}: flag '{name}' is not <field>:<value> with a value above 0"));
        return (field, value);
    }

    private static IReadOnlyList<uint> AsIds(string name, QuirkRow quirk)
    {
        var text = name[AsPrefix.Length..];
        var dash = text.IndexOf('-', StringComparison.Ordinal);
        uint first, last;
        bool ok;
        if (dash < 0)
        {
            ok = TryNumber(text, out first);
            last = first;
        }
        else
        {
            ok = TryNumber(text[..dash], out first);
            ok = TryNumber(text[(dash + 1)..], out last) && ok && first <= last;
        }
        if (!ok)
            throw new InvalidDataException(Invariant($"tables.toml:{quirk.Line}: quirk 0x{quirk.At:X8}: flag '{name}' is not as:<id> or as:<a>-<b>"));
        var ids = new List<uint>();
        for (var id = first; id <= last; id++)
        {
            if (!quirk.VanillaIds.Contains(id))
                throw new InvalidDataException(Invariant($"tables.toml:{quirk.Line}: quirk 0x{quirk.At:X8}: flag '{name}' names id 0x{id:X}, which is not in its vanilla_id"));
            ids.Add(id);
        }
        return ids;
    }

    private static bool TryNumber(string text, out uint value)
    {
        value = 0;
        return text.StartsWith("0x", StringComparison.OrdinalIgnoreCase)
            ? uint.TryParse(text.AsSpan(2), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out value)
            : uint.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out value);
    }

    private static string Invariant(FormattableString text) => text.ToString(CultureInfo.InvariantCulture);
}
