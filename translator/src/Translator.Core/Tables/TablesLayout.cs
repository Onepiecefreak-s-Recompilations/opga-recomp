using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using Translator.Core.Ir;

namespace Translator.Core.Tables;

/// <summary>The copy of one relocated table in the tables region (docs/mod-system-phase4.md G4).</summary>
/// <param name="Copy">The first byte of the copy's row 0 (cached mod RAM window).</param>
/// <param name="Size">The bytes the copy takes: <c>capacity x stride</c>, widened to whole copy steps of a
/// <c>[[bound]]</c> with <c>step_bytes</c> on the table's key (<c>texman.slots</c>: 11 steps of 0x60 = 264 words).</param>
public sealed record TableCopy(TableRow Table, uint Copy, uint Size)
{
    /// <summary>The copy address of the byte at <paramref name="address"/> of the vanilla table.</summary>
    public uint Relocate(uint address) => unchecked(Copy + (address - Table.Address));

    public uint End => Copy + Size;
}

/// <summary>
/// The tables region (docs/mod-system-phase4.md G4): every relocated table's copy, laid out in <c>tables.toml</c> order
/// from <see cref="Base"/>, each 32-byte aligned. A pure function of the map, so the translator (which rewrites the
/// sites to these addresses), the generated <c>tables_layout</c> files (which the runtime fills and reserves) and
/// <c>check-tables</c> (which checks the region against <c>mods/mod_ram.h</c>) agree by construction. The size is
/// information only: a PC has no memory limit (phase 4 "Memory rule").
/// </summary>
public sealed class TablesLayout
{
    /// <summary>The fixed base of the region: the start of mod RAM (<c>mods/mod_ram.h</c> <c>kBase</c>), Q6.</summary>
    public const uint Base = 0x81800000u;

    public const uint Alignment = 32u;

    private readonly Dictionary<string, TableCopy> _byName;

    private TablesLayout(IReadOnlyList<TableCopy> copies, uint size, IReadOnlyList<TableFlagSet> flags, IReadOnlyList<TableMaskRow> masks,
        TablesWords words)
    {
        Copies = copies;
        Size = size;
        Flags = flags;
        Masks = masks;
        Words = words;
        _byName = copies.ToDictionary(static copy => copy.Table.Name, StringComparer.Ordinal);
    }

    public IReadOnlyList<TableCopy> Copies { get; }

    /// <summary>The vanilla sets of the registry fields the quirks name (phase 4 step 3, <see cref="TablesFlags"/>): the
    /// runtime's registries give vanilla entries these values.</summary>
    public IReadOnlyList<TableFlagSet> Flags { get; }

    /// <summary>The <c>mask</c> quirk rows, for the OR words of extended ids (G8).</summary>
    public IReadOnlyList<TableMaskRow> Masks { get; }

    /// <summary>The words and flag tables after the copies (phase 4 step 4, G7 / G8).</summary>
    public TablesWords Words { get; }

    /// <summary>The bytes of the copies (the region up to the words).</summary>
    public uint CopiesSize => Words.Start - Base;

    /// <summary>The region's size from <see cref="Base"/>, a multiple of <see cref="Alignment"/>: the copies, then the
    /// words and flag tables.</summary>
    public uint Size { get; }

    public uint End => Base + Size;

    public TableCopy? CopyOf(string name) => _byName.GetValueOrDefault(name);

    /// <summary>The relocated table whose vanilla rows hold <paramref name="address"/>, or null.</summary>
    public TableCopy? CopyHolding(uint address) => Copies.FirstOrDefault(copy => copy.Table.Contains(address));

    public static TablesLayout Build(TablesManifest manifest)
    {
        var copies = new List<TableCopy>();
        var cursor = (ulong)Base;
        foreach (var table in manifest.Tables.Where(static table => table.Relocate))
        {
            var size = (ulong)table.Capacity * table.Stride;
            foreach (var bound in manifest.Bounds.Where(bound => bound.StepBytes is > 0 && bound.Key == table.Key))
            {
                var step = (ulong)bound.StepBytes!.Value;
                size = Math.Max(size, (size + step - 1) / step * step);
            }
            cursor = AlignUp(cursor);
            if (cursor + size > uint.MaxValue)
                throw new InvalidDataException($"tables.toml: the copy of {table.Name} does not fit below 4 GiB");
            copies.Add(new TableCopy(table, (uint)cursor, (uint)size));
            cursor += size;
        }
        var (flags, masks) = TablesFlags.Build(manifest);
        var words = TablesWords.Build(manifest, copies, flags, (uint)AlignUp(cursor));
        return new TablesLayout(copies, words.End - Base, flags, masks, words);
    }

    private static ulong AlignUp(ulong value) => (value + Alignment - 1) / Alignment * Alignment;
}

/// <summary>How a site's rewrite forms its address (docs/mod-system-phase4.md G5).</summary>
public enum TableSiteForm
{
    /// <summary>A register result (<c>addi</c> / <c>subi</c> / <c>ori</c> / <c>addic</c> / <c>add</c> / <c>mr</c>): <c>rD = copy + (v - address)</c>.</summary>
    Value,
    /// <summary>A load or store: its effective address becomes the constant <c>copy + (v - address)</c>.</summary>
    EffectiveAddress,
    /// <summary>An <c>end_sites</c> value <c>address + rows * stride</c>: <c>rD = copy + word * stride</c>, the word the
    /// runtime writes for the table's key (step 4; <c>rows</c> until a registry widens it).</summary>
    End
}

/// <summary>One rewrite at a guest instruction: the folded value <see cref="Value"/> becomes <see cref="NewValue"/>.</summary>
/// <param name="EndWord">An end site's word (<see cref="TableEndWord"/>); <see cref="NewValue"/> is then the copy's
/// vanilla end, for the comment.</param>
public sealed record TableSiteRewrite(uint Address, string Table, TableSiteForm Form, string? Register, uint Value, uint NewValue,
    uint? EndWord = null, uint Copy = 0, uint Stride = 0);

/// <summary>
/// The site rewrites of docs/mod-system-phase4.md G5, keyed by the guest address of the completing instruction (design
/// 8.3 "Matching rule"). Each site's value comes from the fold <c>check-tables</c> uses (<see cref="GuestFoldIndex"/>:
/// the translator's front end, SSA, r13 / r2 = the SDA bases, no value across a call; a fold that survives there folds
/// in the emitter too). A site that does not fold, folds outside its table, or folds to two values fails the build.
/// <see cref="Rewrite"/> runs where <c>FunctionTranslator.BuildLinearIr</c> collects the lifted instructions by address,
/// so a leaf inlined into its callers (its candidate goes through the same <c>BuildLinearIr</c>) is rewritten in every
/// copy (TQ1). The <c>lis</c> is never touched.
/// </summary>
public sealed class TableRelocation
{
    public const string CommentPrefix = "tables: ";

    private readonly Dictionary<uint, TableSiteRewrite[]> _bySite;
    private readonly Dictionary<uint, TableCodeRewrite> _byCode;

    private TableRelocation(TablesLayout layout, Dictionary<uint, TableSiteRewrite[]> bySite, TableCodePlan? plan)
    {
        Layout = layout;
        _bySite = bySite;
        Plan = plan;
        _byCode = plan?.Rewrites.ToDictionary(static rewrite => rewrite.Address) ?? new Dictionary<uint, TableCodeRewrite>();
    }

    public TablesLayout Layout { get; }

    /// <summary>The bound and quirk rewrites (phase 4 step 4); null when the relocation was built without the code.</summary>
    public TableCodePlan? Plan { get; }

    public IReadOnlyDictionary<uint, TableSiteRewrite[]> Sites => _bySite;

    public int SiteCount => _bySite.Count;

    public int RewriteCount(TableSiteForm form) => _bySite.Values.Sum(rewrites => rewrites.Count(rewrite => rewrite.Form == form));

    public int CodeRewriteCount(TableCodeForm form) => _byCode.Values.Count(rewrite => rewrite.Form == form);

    public int CodeRewriteCount() => _byCode.Count;

    public bool HasSite(uint address) => _bySite.ContainsKey(address) || _byCode.ContainsKey(address);

    /// <summary>
    /// The rewrites for every site and end site of every relocated table. A site listed by a relocated and an in-place
    /// table is rewritten for the relocated one (check-tables refuses one listed by two relocated tables).
    /// </summary>
    /// <param name="code">The guest code, for the bound and quirk rewrites of step 4 (<see cref="TableCodePlan"/>); null
    /// rewrites the table sites only.</param>
    public static TableRelocation Build(TablesManifest manifest, TablesLayout layout, GuestFoldIndex folds, GuestCode? code = null)
    {
        var problems = new List<string>();
        var bySite = new Dictionary<uint, List<TableSiteRewrite>>();
        foreach (var copy in layout.Copies)
        {
            var table = copy.Table;
            foreach (var site in table.Sites)
            {
                var inside = folds.At(site).Where(fold => table.Contains(fold.Value)).ToArray();
                if (inside.Length == 0)
                {
                    problems.Add(folds.At(site).Count == 0
                        ? $"site 0x{site:X8} of {table.Name} does not fold to a constant"
                        : $"site 0x{site:X8} of {table.Name} folds to {string.Join(", ", folds.At(site).Select(static fold => $"0x{fold.Value:X8}"))}, outside [0x{table.Address:X8}, 0x{table.End:X8})");
                    continue;
                }
                foreach (var group in inside.GroupBy(static fold => (fold.Kind, fold.Register)))
                {
                    var values = group.Select(static fold => fold.Value).Distinct().ToArray();
                    if (values.Length != 1)
                    {
                        problems.Add($"site 0x{site:X8} of {table.Name} folds to {string.Join(" and ", values.Select(static value => $"0x{value:X8}"))}: one instruction cannot point at two rows");
                        continue;
                    }
                    var form = group.Key.Kind == GuestFoldKind.EffectiveAddress ? TableSiteForm.EffectiveAddress : TableSiteForm.Value;
                    Add(bySite, new TableSiteRewrite(site, table.Name, form, form == TableSiteForm.Value ? group.Key.Register : null,
                        values[0], copy.Relocate(values[0])), problems);
                }
            }
            foreach (var endSite in table.EndSites)
            {
                var atEnd = folds.At(endSite).Where(fold => fold.Kind == GuestFoldKind.Value && fold.Value == table.End).ToArray();
                if (atEnd.Length == 0)
                {
                    problems.Add($"end site 0x{endSite:X8} of {table.Name} does not fold to the table's end 0x{table.End:X8}");
                    continue;
                }
                var word = layout.Words.Ends.FirstOrDefault(end => end.At == endSite && end.Copy == copy)
                    ?? throw new InvalidDataException($"tables.toml: the end site 0x{endSite:X8} of {table.Name} has no word");
                Add(bySite, new TableSiteRewrite(endSite, table.Name, TableSiteForm.End, atEnd[0].Register, (uint)table.End,
                    copy.Copy + table.Rows * table.Stride, word.Address, copy.Copy, table.Stride), problems);
            }
        }
        TableCodePlan? plan = null;
        if (code is not null)
        {
            plan = TableCodePlan.Build(manifest, layout, code, folds);
            problems.AddRange(plan.Problems);
            foreach (var rewrite in plan.Rewrites.Where(rewrite => bySite.ContainsKey(rewrite.Address)))
                problems.Add($"0x{rewrite.Address:X8} is a table site and the {rewrite.What}");
        }
        if (problems.Count > 0)
            throw new InvalidDataException("tables.toml: the relocation map does not match the code (run node tools/check-tables.mjs):\n  " + string.Join("\n  ", problems));
        return new TableRelocation(layout, bySite.ToDictionary(static pair => pair.Key, static pair => pair.Value.ToArray()), plan);
    }

    /// <summary>A relocation from explicit rewrites (tests).</summary>
    public static TableRelocation FromRewrites(TablesLayout layout, IEnumerable<TableSiteRewrite> rewrites)
    {
        var problems = new List<string>();
        var bySite = new Dictionary<uint, List<TableSiteRewrite>>();
        foreach (var rewrite in rewrites)
            Add(bySite, rewrite, problems);
        if (problems.Count > 0)
            throw new InvalidDataException(string.Join("\n", problems));
        return new TableRelocation(layout, bySite.ToDictionary(static pair => pair.Key, static pair => pair.Value.ToArray()), null);
    }

    private static void Add(Dictionary<uint, List<TableSiteRewrite>> bySite, TableSiteRewrite rewrite, List<string> problems)
    {
        if (!bySite.TryGetValue(rewrite.Address, out var list))
            bySite[rewrite.Address] = list = [];
        if (list.Any(other => other.Form == rewrite.Form && other.Register == rewrite.Register))
        {
            problems.Add($"0x{rewrite.Address:X8} is rewritten twice ({list[0].Table} and {rewrite.Table})");
            return;
        }
        list.Add(rewrite);
    }

    /// <summary>
    /// The lifted IR of the guest instruction at <paramref name="address"/> with its rewrites applied (G5):
    /// <list type="bullet">
    /// <item>a value site: the last write of its register in the instruction becomes <c>rD = NewValue</c>; an
    /// <c>addic</c>'s carry is computed from its original operands (a separate call in the lifted IR) and is unchanged,
    /// and a record form's CR0 reads the new value;</item>
    /// <item>an effective-address site: its load or store reads a temporary that holds <c>NewValue</c>;</item>
    /// <item>an end site: as a value site.</item>
    /// </list>
    /// An IR that does not have the expected shape (a stale map) throws. A comment naming the table leads the rewritten
    /// IR, so the generated code shows every rewritten instruction (<c>// tables: ...</c>).
    /// </summary>
    /// <summary>A 32-bit constant the way the lifter writes a <c>lis</c> result (sign-extended), so the emitter prints a
    /// guest address as <c>0x818xxxxxu</c>.</summary>
    private static IrValue Immediate(uint value) => IrValue.Imm(unchecked((int)value));

    private static string CodeDetail(TableCodeRewrite rewrite) => rewrite.Form switch
    {
        TableCodeForm.BoundCompare => $"{rewrite.Register} vs word 0x{rewrite.Word:X8}",
        TableCodeForm.BoundLi => $"{rewrite.Register} = word 0x{rewrite.Word:X8}",
        TableCodeForm.BoundAddi => $"{rewrite.Register} += word 0x{rewrite.Word:X8}",
        TableCodeForm.Mask => $"{rewrite.Register} = mask word of {rewrite.ShiftRegister} at 0x{rewrite.Word:X8}",
        _ => rewrite.Synthetic switch
        {
            { Kind: TableSyntheticKind.Split } split => $"{rewrite.Register} -> synthetic id (split table 0x{split.SplitTable:X8}, forced 0x{split.Target:X})",
            { Kind: TableSyntheticKind.Remap } remap => $"{rewrite.Register} -> base_of({rewrite.Register}) (remap table 0x{remap.SplitTable:X8}, 0x{remap.Target:X} halfwords)",
            { } synthetic => $"{rewrite.Register} -> synthetic id (" + string.Join(", ", synthetic.Flags.Select(static flag => $"flags 0x{flag.Table:X8} == 0x{flag.Value:X}")) + ")",
            _ => rewrite.Register
        }
    };

    public IReadOnlyList<IrInstruction> Rewrite(uint address, IReadOnlyList<IrInstruction> lowered)
    {
        if (_byCode.TryGetValue(address, out var code))
        {
            // Phase 4 step 4: a bound or quirk instruction (never also a table site, Build refuses that).
            var rewritten = TableCodePlan.Apply(address, lowered, code);
            if (ReferenceEquals(rewritten, lowered))
                return lowered;
            var withComment = new List<IrInstruction>(rewritten.Count + 1)
            {
                new IrComment(CommentPrefix + code.What + " " + CodeDetail(code))
            };
            withComment.AddRange(rewritten);
            return withComment;
        }
        if (!_bySite.TryGetValue(address, out var rewrites))
            return lowered;
        var output = new List<IrInstruction>(lowered.Count + 2 * rewrites.Length);
        output.AddRange(lowered);
        foreach (var rewrite in rewrites)
        {
            switch (rewrite.Form)
            {
                case TableSiteForm.Value:
                case TableSiteForm.End:
                    {
                        var register = rewrite.Register ?? throw new InvalidDataException($"tables: 0x{address:X8} has a value rewrite without a register");
                        var index = output.FindLastIndex(instruction => instruction switch
                        {
                            IrAssign assign => string.Equals(assign.Destination, register, StringComparison.OrdinalIgnoreCase),
                            IrBinary binary => string.Equals(binary.Destination, register, StringComparison.OrdinalIgnoreCase),
                            _ => false
                        });
                        if (index < 0)
                            throw new InvalidDataException($"tables: the instruction at 0x{address:X8} does not write {register} (a stale site of {rewrite.Table})");
                        if (rewrite.Form == TableSiteForm.End && rewrite.EndWord is { } endWord)
                        {
                            output.RemoveAt(index);
                            output.InsertRange(index, TableCodePlan.EndValue(address, register, rewrite.Copy, rewrite.Stride, endWord));
                        }
                        else
                        {
                            output[index] = new IrAssign(register, Immediate(rewrite.NewValue));
                        }
                        break;
                    }
                case TableSiteForm.EffectiveAddress:
                    {
                        var accesses = output.Select(static (instruction, index) => (instruction, index))
                            .Where(static item => item.instruction is IrLoad or IrStore).ToArray();
                        if (accesses.Length != 1)
                            throw new InvalidDataException($"tables: the instruction at 0x{address:X8} has {accesses.Length} loads / stores, not one (a stale site of {rewrite.Table})");
                        var (access, at) = accesses[0];
                        var temp = access switch
                        {
                            IrLoad load => $"{load.Destination}_ea",
                            IrStore store => $"{store.Source.RegisterName ?? "addr"}_ea",
                            _ => "addr_ea"
                        };
                        output[at] = access switch
                        {
                            IrLoad load => load with { Address = new IrAddress(temp, 0) },
                            IrStore store => store with { Address = new IrAddress(temp, 0) },
                            _ => access
                        };
                        output.Insert(at, new IrAssign(temp, Immediate(rewrite.NewValue)));
                        break;
                    }
            }
        }
        output.Insert(0, new IrComment(CommentPrefix + string.Join("; ", rewrites.Select(static rewrite => rewrite.Form switch
        {
            TableSiteForm.End => rewrite.EndWord is { } word
                ? $"{rewrite.Table} end 0x{rewrite.Value:X8} -> 0x{rewrite.Copy:X8} + word 0x{word:X8} x 0x{rewrite.Stride:X}"
                : $"{rewrite.Table} end 0x{rewrite.Value:X8} -> 0x{rewrite.NewValue:X8}",
            TableSiteForm.EffectiveAddress => $"{rewrite.Table} ea 0x{rewrite.Value:X8} -> 0x{rewrite.NewValue:X8}",
            _ => $"{rewrite.Table} {rewrite.Register} 0x{rewrite.Value:X8} -> 0x{rewrite.NewValue:X8}"
        }))));
        return output;
    }
}

/// <summary>One generated file of the tables layout (relative to the layout directory).</summary>
public sealed record TablesLayoutFile(string RelativePath, string Content);

/// <summary>
/// <c>tables/tables_layout.h</c> and <c>tables/tables_layout.cpp</c> (docs/mod-system-phase4.md G4), written by
/// <c>translate-recursive</c> next to the base metadata when it relocates the tables, and compiled by
/// <c>emit-build-shards</c> into the product: the region, every copy (name, key, vanilla address, stride, rows,
/// capacity, copy address and size, fill, writable, data refs) and the registration of the layout with the runtime
/// (<c>runtime/include/mods/tables_layout.h</c>); since phase 4 step 3 also the registry fields' vanilla sets and the
/// mask rows (<see cref="TablesFlags"/>) with a registrar of their own. Without relocation (<c>--no-tables</c>, or no <c>runtime.tables</c>)
/// the files are absent and the runtime keeps every table in place.
/// </summary>
public static class TablesLayoutEmitter
{
    public const string Directory = "tables";
    public const string HeaderPath = Directory + "/tables_layout.h";
    public const string TablePath = Directory + "/tables_layout.cpp";

    public static IReadOnlyList<TablesLayoutFile> Render(TablesLayout layout, TableRelocation relocation, bool guard, string manifestText)
    {
        var digest = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(
            manifestText.Replace("\r\n", "\n", StringComparison.Ordinal)))).ToLowerInvariant();
        var header = new StringBuilder();
        header.Append("// Translator-owned tables layout of tables.toml (mod system phase 4 step 2, G4); do not edit.\n");
        header.Append("// The region and every copy's address, for reading; the runtime takes the layout from tables_layout.cpp's\n");
        header.Append("// registration (runtime/include/mods/tables_layout.h), so it also builds without this file (--no-tables).\n");
        header.Append("#pragma once\n\n#include <cstdint>\n\n");
        header.Append(Invariant($"#define OPGA_TABLES_BASE 0x{TablesLayout.Base:X8}u\n"));
        header.Append(Invariant($"#define OPGA_TABLES_SIZE 0x{layout.Size:X}u\n"));
        header.Append(Invariant($"#define OPGA_TABLES_COUNT {layout.Copies.Count}u\n"));
        header.Append(Invariant($"#define OPGA_TABLES_GUARD {(guard ? 1 : 0)}\n\n"));
        header.Append("namespace mods::tables::layout {\n");
        foreach (var copy in layout.Copies)
            header.Append(Invariant($"inline constexpr uint32_t k{Identifier(copy.Table.Name)} = 0x{copy.Copy:X8}u;  // {copy.Table.Name}: 0x{copy.Table.Address:X8} x {copy.Table.Rows} -> +0x{copy.Size:X}\n"));
        header.Append("}  // namespace mods::tables::layout\n");

        var table = new StringBuilder();
        table.Append("// Translator-owned tables layout of tables.toml (mod system phase 4 step 2, G4); do not edit.\n");
        table.Append(Invariant($"// tables.toml sha256 {digest}\n"));
        table.Append("#include \"mods/tables_layout.h\"\n\n#include <cstdint>\n\nnamespace {\n\n");
        var refArrays = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var copy in layout.Copies.Where(static copy => copy.Table.DataRefs.Count > 0))
        {
            var name = $"kDataRefs_{Identifier(copy.Table.Name)}";
            refArrays[copy.Table.Name] = name;
            table.Append(Invariant($"const uint32_t {name}[] = {{{string.Join(", ", copy.Table.DataRefs.Select(static word => $"0x{word:X8}u"))}}};\n"));
        }
        table.Append(Invariant($"const ::mods::tables::TableCopy kOpgaTableCopies[{Math.Max(layout.Copies.Count, 1)}] = {{\n"));
        foreach (var copy in layout.Copies)
        {
            var row = copy.Table;
            var refs = refArrays.TryGetValue(row.Name, out var array) ? $"{array}, {row.DataRefs.Count}u" : "nullptr, 0u";
            table.Append(Invariant(
                $"    {{\"{row.Name}\", \"{row.Key}\", 0x{row.Address:X8}u, 0x{row.Stride:X}u, {row.Rows}u, {row.Capacity}u, 0x{copy.Copy:X8}u, 0x{copy.Size:X}u, ") + Invariant(
                $"::mods::tables::Fill::{FillEnum(row.Fill)}, {(row.Writable ? "true" : "false")}, {refs}}},\n"));
        }
        if (layout.Copies.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n\n");
        table.Append(Invariant(
            $"const ::mods::tables::Layout kOpgaTablesLayout{{1u, 0x{TablesLayout.Base:X8}u, 0x{layout.Size:X}u, kOpgaTableCopies, {layout.Copies.Count}u, ") + Invariant(
            $"{relocation.SiteCount}u, {(guard ? "true" : "false")}, \"{digest}\"}};\n"));
        table.Append("const ::mods::tables::LayoutRegistrar kOpgaTablesLayoutRegistrar(&kOpgaTablesLayout);\n\n");
        // Phase 4 step 3: the vanilla sets of the registry fields the quirks name, and the mask rows (G8).
        for (var i = 0; i < layout.Flags.Count; i++)
            table.Append(Invariant($"const uint32_t kFlagIds{i}[] = {{{string.Join(", ", layout.Flags[i].Ids.Select(static id => $"0x{id:X}u"))}}};\n"));
        table.Append(Invariant($"const ::mods::tables::FlagSet kOpgaFlagSets[{Math.Max(layout.Flags.Count, 1)}] = {{\n"));
        for (var i = 0; i < layout.Flags.Count; i++)
        {
            var set = layout.Flags[i];
            table.Append(Invariant($"    {{\"{set.Key}\", \"{set.Field}\", 0x{set.Value:X}u, {(set.Mask ? "true" : "false")}, kFlagIds{i}, {set.Ids.Count}u}},\n"));
        }
        if (layout.Flags.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        table.Append(Invariant($"const ::mods::tables::MaskRow kOpgaMaskRows[{Math.Max(layout.Masks.Count, 1)}] = {{\n"));
        foreach (var mask in layout.Masks)
            table.Append(Invariant($"    {{0x{mask.At:X8}u, \"{mask.Key}\", \"{mask.Field}\", 0x{mask.Mask:X}u}},\n"));
        if (layout.Masks.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        table.Append(Invariant($"const ::mods::tables::Flags kOpgaFlags{{kOpgaFlagSets, {layout.Flags.Count}u, kOpgaMaskRows, {layout.Masks.Count}u}};\n"));
        table.Append("const ::mods::tables::FlagsRegistrar kOpgaFlagsRegistrar(&kOpgaFlags);\n\n");
        RenderWords(table, layout, relocation);
        table.Append("}  // namespace\n");
        return [new TablesLayoutFile(HeaderPath, header.ToString()), new TablesLayoutFile(TablePath, table.ToString())];
    }

    /// <summary>
    /// Phase 4 step 4 (G7, G8): the words and flag tables of the region, with what the runtime needs to write them: each
    /// bound word's row (and, for an entries row, the fill of the table it walks), each end word's table, each registry
    /// field's byte table, each split table's ranges, each mask table's instruction.
    /// </summary>
    private static void RenderWords(StringBuilder table, TablesLayout layout, TableRelocation relocation)
    {
        var words = layout.Words;
        var walks = relocation.Plan?.Walks.ToDictionary(static walk => walk.At) ?? new Dictionary<uint, TableBoundWalk>();
        table.Append("// Phase 4 step 4: the bound and end words, the registry fields' byte tables, the split and mask tables.\n");
        table.Append(Invariant($"const ::mods::tables::BoundWord kOpgaBoundWords[{Math.Max(words.Bounds.Count, 1)}] = {{\n"));
        foreach (var word in words.Bounds)
        {
            var bound = word.Bound;
            var walk = walks.TryGetValue(bound.At, out var found) && found.Fill is { } fill ? (int)FillIndex(fill) : -1;
            var steps = 0u;
            if (bound.StepBytes is { } step)
            {
                var keyed = layout.Copies.Where(copy => copy.Table.Key == bound.Key).ToArray();
                if (keyed.Length == 1)
                    steps = keyed[0].Size / step;
            }
            var over = bound.Over == BoundOver.Ids ? "Ids" : "Entries";
            var body = bound.Body switch
            {
                BoundBody.Order => "Order",
                BoundBody.Read => "Read",
                _ => "Write"
            };
            table.Append(Invariant(
                $"    {{0x{bound.At:X8}u, \"{bound.Key}\", 0x{bound.Vanilla:X}u, {bound.Delta}, ::mods::tables::BoundOver::{over}, ") + Invariant(
                $"::mods::tables::BoundBody::{body}, {walk}, ") + Invariant(
                $"0x{bound.StepBytes ?? 0:X}u, 0x{bound.RowBytes ?? 0:X}u, {steps}u, 0x{word.Address:X8}u}},\n"));
        }
        if (words.Bounds.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        table.Append(Invariant($"const ::mods::tables::EndWord kOpgaEndWords[{Math.Max(words.Ends.Count, 1)}] = {{\n"));
        foreach (var end in words.Ends)
            table.Append(Invariant($"    {{0x{end.At:X8}u, \"{end.Copy.Table.Name}\", \"{end.Copy.Table.Key}\", {end.Copy.Table.Rows}u, 0x{end.Address:X8}u}},\n"));
        if (words.Ends.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        table.Append(Invariant($"const ::mods::tables::FlagTable kOpgaFlagTables[{Math.Max(words.FlagTables.Count, 1)}] = {{\n"));
        foreach (var flag in words.FlagTables)
            table.Append(Invariant($"    {{\"{flag.Key}\", \"{flag.Field}\", 0x{flag.Address:X8}u}},\n"));
        if (words.FlagTables.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        for (var i = 0; i < words.SplitTables.Count; i++)
        {
            var ranges = words.SplitTables[i].Split?.Ranges.Skip(1).ToArray() ?? [];
            table.Append(Invariant($"const int64_t kSplitRanges{i}[] = {{{(ranges.Length == 0 ? "0" : string.Join(", ", ranges.Select(static range => $"{range.Start}, {range.End}")))}}};\n"));
        }
        table.Append(Invariant($"const ::mods::tables::SplitTable kOpgaSplitTables[{Math.Max(words.SplitTables.Count, 1)}] = {{\n"));
        for (var i = 0; i < words.SplitTables.Count; i++)
        {
            var split = words.SplitTables[i];
            var ranges = split.Split?.Ranges.Skip(1).Count() ?? 0;
            var compare = split.Split?.VanillaIds[0] ?? split.Range!.Lo!.Value;
            table.Append(Invariant(
                $"    {{0x{split.At:X8}u, \"{split.Key}\", 0x{compare:X}u, kSplitRanges{i}, {ranges}u, {(split.Range is not null ? "true" : "false")}, ") + Invariant(
                $"0x{split.Range?.Hi ?? 0:X}u, 0x{split.Address:X8}u}},\n"));
        }
        if (words.SplitTables.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        table.Append(Invariant($"const ::mods::tables::MaskTable kOpgaMaskTables[{Math.Max(words.MaskTables.Count, 1)}] = {{\n"));
        foreach (var mask in words.MaskTables)
            table.Append(Invariant($"    {{0x{mask.At:X8}u, \"{mask.Key}\", 0x{mask.Address:X8}u}},\n"));
        if (words.MaskTables.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        // Phase 9 step 8: the remap tables (halfword entry id = the id's base, 0 = the id itself).
        table.Append(Invariant($"const ::mods::tables::RemapTable kOpgaRemapTables[{Math.Max(words.RemapTables.Count, 1)}] = {{\n"));
        foreach (var remap in words.RemapTables)
            table.Append(Invariant($"    {{\"{remap.Key}\", 0x{remap.Address:X8}u, 0x{remap.Entries:X}u}},\n"));
        if (words.RemapTables.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        // Phase 9 step 9: the object_type bit tables (0x2000 bytes each).
        table.Append(Invariant($"const ::mods::tables::FlagTable kOpgaBitTables[{Math.Max(words.BitTables.Count, 1)}] = {{\n"));
        foreach (var bits in words.BitTables)
            table.Append(Invariant($"    {{\"{bits.Key}\", \"{bits.Field}\", 0x{bits.Address:X8}u}},\n"));
        if (words.BitTables.Count == 0)
            table.Append("    {},\n");
        table.Append("};\n");
        table.Append(Invariant(
            $"const ::mods::tables::Words kOpgaWords{{1u, 0x{words.Start:X8}u, 0x{words.End:X8}u, kOpgaBoundWords, {words.Bounds.Count}u, kOpgaEndWords, {words.Ends.Count}u, ") + Invariant(
            $"kOpgaFlagTables, {words.FlagTables.Count}u, kOpgaSplitTables, {words.SplitTables.Count}u, kOpgaMaskTables, {words.MaskTables.Count}u, ") + Invariant(
            $"{relocation.CodeRewriteCount()}u, {words.RewrittenQuirks.Count}u, {words.Kept.Count(static kept => kept.Kind == "quirk")}u, ") + Invariant(
            $"kOpgaRemapTables, {words.RemapTables.Count}u, kOpgaBitTables, {words.BitTables.Count}u}};\n"));
        table.Append("const ::mods::tables::WordsRegistrar kOpgaWordsRegistrar(&kOpgaWords);\n\n");
    }

    private static int FillIndex(TableFill fill) => fill switch
    {
        TableFill.Id => 0,
        TableFill.Searched => 1,
        TableFill.Order => 2,
        _ => 3
    };

    private static string FillEnum(TableFill fill) => fill switch
    {
        TableFill.Id => "Id",
        TableFill.Searched => "Searched",
        TableFill.Order => "Order",
        _ => "Zero"
    };

    private static string Identifier(string name)
    {
        var output = new StringBuilder(name.Length);
        var upper = true;
        foreach (var character in name)
        {
            if (!char.IsLetterOrDigit(character))
            {
                upper = true;
                continue;
            }
            output.Append(upper ? char.ToUpperInvariant(character) : character);
            upper = false;
        }
        return output.ToString();
    }

    private static string Invariant(FormattableString text) => text.ToString(CultureInfo.InvariantCulture);
}
