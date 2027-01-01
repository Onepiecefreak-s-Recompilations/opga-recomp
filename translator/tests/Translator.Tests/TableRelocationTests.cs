using System.Buffers.Binary;
using Translator.Core.Ir;
using Translator.Core.Loading;
using Translator.Core.Tables;
using Translator.Core.Translation;

namespace Translator.Tests;

/// <summary>
/// The tables relocation of mod system phase 4 step 2 (docs/mod-system-phase4.md G4, G5, G17) on small synthetic
/// functions: the layout, the rewrite of each address form, the refusal of a stale map, an inlined leaf rewritten in its
/// caller (TQ1), no difference without a relocation, and the guard's emission.
/// </summary>
public sealed class TableRelocationTests
{
    private const uint Code = 0x80003000;
    private const uint CodeEnd = 0x80005000;
    private const uint TableA = 0x80010000;   // 24 rows of 4
    private const uint TableB = 0x80010060;   // starts at TableA's end: 8 rows of 8
    private const uint TableC = 0x80011000;   // reached through the SDA bases
    private const uint Sda = 0x80019000;      // r13
    private const uint Sda2 = 0x80018000;     // r2
    private const int ImageSize = 0x20000;

    // --- a minimal PowerPC encoder ---------------------------------------
    private static uint D(int op, int d, int a, int imm) => ((uint)op << 26) | ((uint)d << 21) | ((uint)a << 16) | (uint)(imm & 0xFFFF);
    private static uint X(int d, int a, int b, int xo, bool rc = false) => (31u << 26) | ((uint)d << 21) | ((uint)a << 16) | ((uint)b << 11) | ((uint)xo << 1) | (rc ? 1u : 0u);
    private static uint Lis(int d, int imm) => D(15, d, 0, imm);
    private static uint Addi(int d, int a, int imm) => D(14, d, a, imm);
    private static uint Addic(int d, int a, int imm, bool dot) => D(dot ? 13 : 12, d, a, imm);
    private static uint Lwz(int d, int a, int offset) => D(32, d, a, offset);
    private static uint Lbz(int d, int a, int offset) => D(34, d, a, offset);
    private static uint Stw(int s, int a, int offset) => D(36, s, a, offset);
    private static uint Or(int a, int s, int b) => X(s, a, b, 444);
    private static uint Lbzx(int d, int a, int b) => X(d, a, b, 87);
    private static uint Blr() => 0x4E800020u;
    private static uint Bl(uint from, uint to) => 0x48000001u | ((to - from) & 0x03FFFFFCu);
    private static int Hi(uint address) => (int)((address + 0x8000) >> 16);
    private static int Lo(uint address) => unchecked((short)(address & 0xFFFF));
    private static int Off(uint address, uint from) => unchecked((int)(address - from));

    private sealed class Guest
    {
        private readonly byte[] _memory = new byte[ImageSize];
        private readonly List<uint> _starts = [];
        private uint _next = Code;

        public uint Function(params uint[] words)
        {
            var start = _next;
            _starts.Add(start);
            for (var i = 0; i < words.Length; i++)
                BinaryPrimitives.WriteUInt32BigEndian(_memory.AsSpan((int)(start + 4 * i - MemoryLayout.RamBase), 4), words[i]);
            _next = start + (uint)(4 * words.Length + 0x10);
            return start;
        }

        public uint Next => _next;

        public GuestCode Build()
        {
            var image = new ProgramImage(_memory, AddressRange.FromStartAndSize(MemoryLayout.RamBase, ImageSize),
                AddressRange.FromStartAndSize(MemoryLayout.RamBase, ImageSize), "relocation");
            return new GuestCode(image, [new AddressRange(Code, CodeEnd)], _starts, Sda, Sda2);
        }
    }

    private static string Table(string name, uint address, uint stride, uint rows, string sites, string extra = "", string endSites = "") => $"""

        [[table]]
        name = "{name}"
        key = "character"
        address = 0x{address:X8}
        stride = {stride}
        rows = {rows}
        capacity = 256
        writable = false
        sites = [{sites}]
        end_sites = [{endSites}]
        data_refs = []
        {extra}
        """;

    private static TablesManifest Manifest(string body) => TablesManifest.Parse("[format]\nversion = 1\n" + body);

    private static TranslationOptions Options(GuestCode code, TableRelocation? relocation, bool guard = false, bool inlining = false) =>
        TranslationOptions.Default with
        {
            AllowUnsupportedInstructions = true,
            KnownFunctionEntryPoints = code.FunctionStarts.ToHashSet(),
            EnableLeafInlining = inlining,
            TableRelocation = relocation,
            TableGuard = guard
        };

    private static string Cxx(GuestCode code, uint entry, TableRelocation? relocation, bool guard = false, bool inlining = false) =>
        new FunctionTranslator(code.Image).Translate(entry, Options(code, relocation, guard, inlining)).CxxCode;

    // --- the layout ---------------------------------------------------------

    [Fact]
    public void LaysTheCopiesOutFromTheBase()
    {
        var inPlace = $"""

            [[table]]
            name = "c"
            key = "captain"
            address = 0x{TableC:X8}
            stride = 3
            rows = 5
            capacity = 5
            writable = false
            relocate = false
            sites = []
            end_sites = []
            data_refs = []
            """;
        const string bound = """

            [[bound]]
            at = 0x80003000
            key = "character"
            vanilla = 3
            delta = 0
            over = "entries"
            body = "write"
            step_bytes = 0x60
            row_bytes = 4
            """;
        var manifest = Manifest(Table("a", TableA, 4, 24, string.Empty) + Table("b", TableB, 8, 8, string.Empty) + inPlace + bound);
        var layout = TablesLayout.Build(manifest);
        Assert.Equal(2, layout.Copies.Count);
        Assert.Equal(0x81800000u, layout.Copies[0].Copy);
        // 256 x 4 = 0x400, widened to whole copy steps of 0x60 of the character key: 11 x 0x60 = 0x420
        Assert.Equal(0x420u, layout.Copies[0].Size);
        Assert.Equal(0x81800420u, layout.Copies[1].Copy);
        // 256 x 8 = 0x800 -> 0x840 (0x60 steps), then the region rounds to 32
        Assert.Equal(0x840u, layout.Copies[1].Size);
        Assert.Equal(0x420u + 0x840u, layout.CopiesSize);
        // Phase 4 step 4: the bound's word follows the copies (one 32-byte block).
        Assert.Equal(0x420u + 0x840u + 0x20u, layout.Size);
        Assert.Equal(0x81800000u + 0x420u + 0x840u, layout.Words.Bounds.Single().Address);
        Assert.Null(layout.CopyOf("c"));
        Assert.Equal(0x81800028u, layout.CopyOf("a")!.Relocate(TableA + 0x28));
        Assert.Same(layout.Copies[1], layout.CopyHolding(TableB + 0x3F));
    }

    // --- the rewrite -----------------------------------------------------

    [Fact]
    public void RewritesEveryAddressForm()
    {
        var program = new Guest();
        var pair = program.Function(Lis(3, Hi(TableA)), Addi(3, 3, Lo(TableA) + 8), Blr());
        var dform = program.Function(Lis(4, Hi(TableA)), Lbz(3, 4, Lo(TableA) + 0x10), Blr());
        var sda13 = program.Function(Addi(3, 13, Off(TableC, Sda)), Blr());
        var sda2 = program.Function(Lwz(3, 2, Off(TableC + 4, Sda2)), Blr());
        var addic = program.Function(Lis(4, Hi(TableB)), Addic(3, 4, Lo(TableB), dot: true), Blr());
        var store = program.Function(Lis(5, Hi(TableA)), Stw(3, 5, Lo(TableA) + 0x14), Blr());
        var end = program.Function(Lis(4, Hi(TableA)), Addi(4, 4, Lo(TableA) + 0x60), Or(5, 4, 4), Blr());
        var code = program.Build();
        var manifest = Manifest(
            Table("a", TableA, 4, 24, $"0x{pair + 4:X8}, 0x{dform + 4:X8}, 0x{store + 4:X8}", endSites: $"0x{end + 4:X8}") +
            Table("b", TableB, 8, 8, $"0x{addic + 4:X8}") +
            Table("c", TableC, 4, 2, $"0x{sda13:X8}, 0x{sda2:X8}"));
        var layout = TablesLayout.Build(manifest);
        var relocation = TableRelocation.Build(manifest, layout, GuestFoldIndex.Build(code));
        var a = layout.CopyOf("a")!.Copy;
        var b = layout.CopyOf("b")!.Copy;
        var c = layout.CopyOf("c")!.Copy;

        Assert.Equal(7, relocation.SiteCount);
        Assert.Equal(3, relocation.RewriteCount(TableSiteForm.Value));
        Assert.Equal(3, relocation.RewriteCount(TableSiteForm.EffectiveAddress));
        Assert.Equal(1, relocation.RewriteCount(TableSiteForm.End));

        // A pair completes to one constant: rD = copy + (value - address).
        Assert.Contains($"0x{a + 8:X8}u", Cxx(code, pair, relocation));
        Assert.Contains("// tables: a r3", Cxx(code, pair, relocation));
        // A D-form load and a store take the constant as their effective address (a temporary, printed signed).
        Assert.Contains($"r3_ea_0 = {unchecked((int)(a + 0x10))};", Cxx(code, dform, relocation));
        Assert.Contains("FlatRead8(r3_ea_0)", Cxx(code, dform, relocation));
        Assert.Contains($"r3_ea_0 = {unchecked((int)(a + 0x14))};", Cxx(code, store, relocation));
        // SDA forms: value = the SDA base + offset, rewritten like a D-form.
        Assert.Contains($"0x{c:X8}u", Cxx(code, sda13, relocation));
        Assert.Contains($"r3_ea_0 = {unchecked((int)(c + 4))};", Cxx(code, sda2, relocation));
        // addic.: the carry from the original operands, the result and CR0 from the new value.
        var addicCxx = Cxx(code, addic, relocation);
        Assert.Contains($"0x{b:X8}u", addicCxx);
        Assert.Contains($"static_cast<uint64_t>(static_cast<uint32_t>(r4)) + static_cast<uint64_t>(static_cast<uint32_t>({Lo(TableB)}))", addicCxx);
        Assert.Contains("SetCRResident(cr, xer, 0, static_cast<int32_t>(r3)", addicCxx);
        // An end site: copy + word * stride (phase 4 step 4: the word after the copies holds the rows).
        Assert.Contains($"-> 0x{a:X8} + word 0x{relocation.Layout.Words.Ends.Single().Address:X8} x 0x4", Cxx(code, end, relocation));
        // The vanilla addresses are gone from the rewritten instructions (the lis stays).
        Assert.DoesNotContain($"= 0x{TableA + 8:X8}u", Cxx(code, pair, relocation), StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public void RefusesAMapThatDoesNotMatchTheCode()
    {
        var program = new Guest();
        var pair = program.Function(Lis(3, Hi(TableA)), Addi(3, 3, Lo(TableA) + 8), Blr());
        var outside = program.Function(Lis(3, Hi(TableA)), Addi(3, 3, Lo(TableA) + 0x100), Blr());
        var noFold = program.Function(Lbzx(3, 3, 4), Blr());
        var code = program.Build();
        var manifest = Manifest(Table("a", TableA, 4, 24, $"0x{pair + 4:X8}, 0x{outside + 4:X8}, 0x{noFold:X8}"));
        var error = Assert.Throws<InvalidDataException>(() => TableRelocation.Build(manifest, TablesLayout.Build(manifest), GuestFoldIndex.Build(code)));
        Assert.Contains($"0x{outside + 4:X8} of a folds to 0x{TableA + 0x100:X8}, outside", error.Message, StringComparison.Ordinal);
        Assert.Contains($"0x{noFold:X8} of a does not fold", error.Message, StringComparison.Ordinal);

        // A stale rewrite (the instruction does not write the register the map names) stops the translation.
        var layout = TablesLayout.Build(manifest);
        var stale = TableRelocation.FromRewrites(layout, [new TableSiteRewrite(pair + 4, "a", TableSiteForm.Value, "r9", TableA + 8, 0x81800008)]);
        var thrown = Assert.ThrowsAny<Exception>(() => Cxx(code, pair, stale));
        Assert.Contains("does not write r9", thrown.ToString(), StringComparison.Ordinal);
        var twoAccesses = TableRelocation.FromRewrites(layout, [new TableSiteRewrite(pair + 4, "a", TableSiteForm.EffectiveAddress, null, TableA + 8, 0x81800008)]);
        Assert.Contains("has 0 loads / stores", Assert.ThrowsAny<Exception>(() => Cxx(code, pair, twoAccesses)).ToString(), StringComparison.Ordinal);
    }

    [Fact]
    public void RewritesALeafInlinedIntoItsCaller()
    {
        var program = new Guest();
        var leaf = program.Function(Lis(4, Hi(TableA)), Addi(4, 4, Lo(TableA)), Lbzx(3, 4, 3), Blr());
        var caller = program.Function(Bl(program.Next, leaf), Blr());
        var code = program.Build();
        var manifest = Manifest(Table("a", TableA, 4, 24, $"0x{leaf + 4:X8}"));
        var relocation = TableRelocation.Build(manifest, TablesLayout.Build(manifest), GuestFoldIndex.Build(code));
        var inlined = Cxx(code, caller, relocation, inlining: true);
        Assert.DoesNotContain($"func_{leaf:X8}(", inlined, StringComparison.Ordinal);
        Assert.Contains("0x81800000u", inlined);
        Assert.Contains("// tables: a r4", inlined);
    }

    [Fact]
    public void ChangesNothingWithoutARelocationOrOutsideItsSites()
    {
        var program = new Guest();
        var pair = program.Function(Lis(3, Hi(TableA)), Addi(3, 3, Lo(TableA) + 8), Blr());
        var other = program.Function(Lis(3, Hi(TableB)), Lwz(3, 3, Lo(TableB)), Blr());
        var code = program.Build();
        var manifest = Manifest(Table("a", TableA, 4, 24, $"0x{pair + 4:X8}"));
        var relocation = TableRelocation.Build(manifest, TablesLayout.Build(manifest), GuestFoldIndex.Build(code));
        var plain = new FunctionTranslator(code.Image).Translate(other, TranslationOptions.Default with
        {
            AllowUnsupportedInstructions = true,
            KnownFunctionEntryPoints = code.FunctionStarts.ToHashSet(),
            EnableLeafInlining = false
        }).CxxCode;
        Assert.Equal(plain, Cxx(code, other, null));
        Assert.Equal(plain, Cxx(code, other, relocation));
        Assert.NotEqual(Cxx(code, pair, null), Cxx(code, pair, relocation));
        Assert.DoesNotContain("MKW_TABLE_GUARD", Cxx(code, pair, relocation));
        Assert.DoesNotContain("table_guard.h", Cxx(code, pair, relocation));
    }

    [Fact]
    public void GuardsOnlyAccessesThatDoNotFold()
    {
        var program = new Guest();
        // lbzx off an argument (no fold), a folded load, a stack store
        var f = program.Function(Lbzx(5, 3, 4), Lis(6, Hi(TableA)), Lwz(7, 6, Lo(TableA)), Stw(5, 1, 8), Blr());
        var code = program.Build();
        var manifest = Manifest(Table("a", TableA, 4, 24, $"0x{f + 8:X8}"));
        var relocation = TableRelocation.Build(manifest, TablesLayout.Build(manifest), GuestFoldIndex.Build(code));
        var guarded = Cxx(code, f, relocation, guard: true);
        Assert.Contains("#include \"guest_abi/table_guard.h\"", guarded);
        Assert.Single(guarded.Split('\n'), line => line.Contains("MKW_TABLE_GUARD(", StringComparison.Ordinal));
        Assert.Contains($"0x{f:X8}u);", guarded.Split('\n').Single(line => line.Contains("MKW_TABLE_GUARD(", StringComparison.Ordinal)));
    }

    [Fact]
    public void RendersTheLayoutFiles()
    {
        var manifest = Manifest(Table("character.attributes", TableA, 4, 24, string.Empty) +
            Table("stage.hooks", TableB, 8, 8, string.Empty, "fill = \"searched\""));
        var layout = TablesLayout.Build(manifest);
        var relocation = TableRelocation.FromRewrites(layout, []);
        var files = TablesLayoutEmitter.Render(layout, relocation, guard: false, "text");
        Assert.Equal([TablesLayoutEmitter.HeaderPath, TablesLayoutEmitter.TablePath], files.Select(static file => file.RelativePath));
        var header = files[0].Content;
        var table = files[1].Content;
        Assert.Contains("#define OPGA_TABLES_BASE 0x81800000u", header);
        Assert.Contains("kCharacterAttributes = 0x81800000u", header);
        Assert.Contains("kStageHooks = 0x81800400u", header);
        Assert.Contains("{\"stage.hooks\", \"character\", 0x80010060u, 0x8u, 8u, 256u, 0x81800400u, 0x800u, ::mods::tables::Fill::Searched, false, nullptr, 0u},", table);
        Assert.Contains("const ::mods::tables::LayoutRegistrar kOpgaTablesLayoutRegistrar(&kOpgaTablesLayout);", table);
        Assert.Contains("kOpgaTablesLayout{1u, 0x81800000u, 0xC00u, kOpgaTableCopies, 2u, 0u, false,", table);
    }

    [Fact]
    public void RewriteKeepsOtherInstructionsOfTheIr()
    {
        var layout = TablesLayout.Build(Manifest(Table("a", TableA, 4, 24, string.Empty)));
        var relocation = TableRelocation.FromRewrites(layout,
        [
            new TableSiteRewrite(0x80003004, "a", TableSiteForm.Value, "r3", TableA + 8, 0x81800008),
            new TableSiteRewrite(0x80003004, "a", TableSiteForm.EffectiveAddress, null, TableA + 8, 0x81800008)
        ]);
        // lwzu r0, 8(r3): the update and the load
        IrInstruction[] lowered =
        [
            new IrBinary("r3", IrValue.Register("r3"), IrValue.Imm(8), "add"),
            new IrLoad("r0", new IrAddress("r3", 0), 4)
        ];
        var rewritten = relocation.Rewrite(0x80003004, lowered);
        Assert.IsType<IrComment>(rewritten[0]);
        Assert.Equal(new IrAssign("r3", IrValue.Imm(unchecked((int)0x81800008u))), rewritten[1]);
        Assert.Equal(new IrAssign("r0_ea", IrValue.Imm(unchecked((int)0x81800008u))), rewritten[2]);
        Assert.Equal(new IrLoad("r0", new IrAddress("r0_ea", 0), 4), rewritten[3]);
        Assert.Same(lowered, relocation.Rewrite(0x80003008, lowered));
    }
}
