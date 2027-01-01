using System.Buffers.Binary;
using Translator.Core.Ir;
using Translator.Core.Loading;
using Translator.Core.Tables;
using Translator.Core.Translation;

namespace Translator.Tests;

/// <summary>
/// The widened bounds and quirk flags of mod system phase 4 step 4 (docs/mod-system-phase4.md G7-G9) on small synthetic
/// functions: the words and flag tables of the region, each rewrite form (bound compare, li, addi, mtctr; end site; eq,
/// tree, arith, split / range, mask), the rows kept as code (paired tests, encodings, object types), and the refusals
/// (an eq whose CR field has another reader, a tree whose exits do not match, a tree whose CR field is read after an
/// exit).
/// </summary>
public sealed class TableCodeTests
{
    private const uint Code = 0x80003000;
    private const uint CodeEnd = 0x80006000;
    private const uint TableA = 0x80010000;   // 24 rows of 4, with an end site
    private const uint Sda = 0x80019000;
    private const uint Sda2 = 0x80018000;
    private const int ImageSize = 0x20000;

    // --- a minimal PowerPC encoder ---------------------------------------
    private static uint D(int op, int d, int a, int imm) => ((uint)op << 26) | ((uint)d << 21) | ((uint)a << 16) | (uint)(imm & 0xFFFF);
    private static uint X(int d, int a, int b, int xo, bool rc = false) => (31u << 26) | ((uint)d << 21) | ((uint)a << 16) | ((uint)b << 11) | ((uint)xo << 1) | (rc ? 1u : 0u);
    private static uint Li(int d, int imm) => D(14, d, 0, imm);
    private static uint Lis(int d, int imm) => D(15, d, 0, imm);
    private static uint Addi(int d, int a, int imm) => D(14, d, a, imm);
    private static uint Subfic(int d, int a, int imm) => D(8, d, a, imm);
    private static uint Lwz(int d, int a, int offset) => D(32, d, a, offset);
    private static uint Cmpwi(int crf, int a, int imm) => D(11, crf << 2, a, imm);
    private static uint Cmplwi(int crf, int a, int imm) => D(10, crf << 2, a, imm);
    private static uint Andis(int a, int s, int imm) => D(29, s, a, imm);
    private static uint Slw(int a, int s, int b) => X(s, a, b, 24);
    private static uint Or(int a, int s, int b) => X(s, a, b, 444);
    private static uint Rlwinm(int a, int s, int sh, int mb, int me) => (21u << 26) | ((uint)s << 21) | ((uint)a << 16) | ((uint)sh << 11) | ((uint)mb << 6) | ((uint)me << 1);
    private static uint Mtctr(int s) => 0x7C0903A6u | ((uint)s << 21);
    private static uint Blr() => 0x4E800020u;
    private static uint B(uint from, uint to) => 0x48000000u | ((to - from) & 0x03FFFFFCu);
    private static uint Bc(int bo, int bi, uint from, uint to) => (16u << 26) | ((uint)bo << 21) | ((uint)bi << 16) | ((to - from) & 0xFFFCu);
    private static uint Beq(int crf, uint from, uint to) => Bc(12, crf * 4 + 2, from, to);
    private static uint Bne(int crf, uint from, uint to) => Bc(4, crf * 4 + 2, from, to);
    private static uint Blt(int crf, uint from, uint to) => Bc(12, crf * 4, from, to);
    private static uint Bge(int crf, uint from, uint to) => Bc(4, crf * 4, from, to);
    private static int Hi(uint address) => (int)((address + 0x8000) >> 16);
    private static int Lo(uint address) => unchecked((short)(address & 0xFFFF));

    private sealed class Guest
    {
        private readonly byte[] _memory = new byte[ImageSize];
        private readonly List<uint> _starts = [];
        private uint _next = Code;

        /// <summary>Places a function; each word gets its own address (for relative branches).</summary>
        public uint Function(params Func<uint, uint>[] words)
        {
            var start = _next;
            _starts.Add(start);
            for (var i = 0; i < words.Length; i++)
            {
                var at = start + (uint)(4 * i);
                BinaryPrimitives.WriteUInt32BigEndian(_memory.AsSpan((int)(at - MemoryLayout.RamBase), 4), words[i](at));
            }
            _next = start + (uint)(4 * words.Length + 0x10);
            return start;
        }

        public uint Next => _next;

        public GuestCode Build()
        {
            var image = new ProgramImage(_memory, AddressRange.FromStartAndSize(MemoryLayout.RamBase, ImageSize),
                AddressRange.FromStartAndSize(MemoryLayout.RamBase, ImageSize), "quirks");
            return new GuestCode(image, [new AddressRange(Code, CodeEnd)], _starts, Sda, Sda2);
        }
    }

    private static Func<uint, uint> W(uint word) => _ => word;

    private static TablesManifest Manifest(string body) => TablesManifest.Parse("[format]\nversion = 1\n" + body);

    private static string Bound(uint at, uint vanilla, string over = "ids", string body = "read", string key = "character", int delta = 0) => $"""

        [[bound]]
        at = 0x{at:X8}
        key = "{key}"
        vanilla = 0x{vanilla:X}
        delta = {delta}
        over = "{over}"
        body = "{body}"
        """;

    private static string Quirk(uint at, string key, string flag, string test, string fields) => $"""

        [[quirk]]
        at = 0x{at:X8}
        key = "{key}"
        flag = "{flag}"
        test = "{test}"
        {fields}
        """;

    private static TranslationOptions Options(GuestCode code, TableRelocation? relocation) =>
        TranslationOptions.Default with
        {
            AllowUnsupportedInstructions = true,
            KnownFunctionEntryPoints = code.FunctionStarts.ToHashSet(),
            EnableLeafInlining = false,
            TableRelocation = relocation
        };

    private static string Cxx(GuestCode code, uint entry, TableRelocation? relocation) =>
        new FunctionTranslator(code.Image).Translate(entry, Options(code, relocation)).CxxCode;

    private static TableRelocation Relocate(TablesManifest manifest, GuestCode code) =>
        TableRelocation.Build(manifest, TablesLayout.Build(manifest), GuestFoldIndex.Build(code), code);

    private static string Signed(uint address) => unchecked((int)address).ToString(System.Globalization.CultureInfo.InvariantCulture);

    // --- the words layout --------------------------------------------------

    [Fact]
    public void LaysOutTheWordsAndFlagTablesAfterTheCopies()
    {
        var manifest = Manifest(
            Bound(0x80003000, 0x18) + Bound(0x80003004, 0x18, "entries", "fixed") + Bound(0x80003008, 0x18, "split") +
            Bound(0x8000300C, 0x18, body: "write") +
            Quirk(0x80003010, "character", "guard_special", "eq", "vanilla_id = 0x12") +
            Quirk(0x80003014, "character", "ride_sound_owner", "eq", "vanilla_id = 2") +
            Quirk(0x80003018, "character", "ride_sound_owner", "eq", "vanilla_id = 0x11") +
            Quirk(0x8000301C, "character", "event_byte", "encoding", "vanilla_id = 0x18") +
            Quirk(0x80003020, "object_type", "support_actor", "tree", "vanilla_id = [0x2000, 0x2001]\nspan = [0x80003020, 0x80003030]") +
            Quirk(0x80003030, "character", "character_cell", "split", "vanilla_id = 0x18\nranges = [[0x00, 0x18], [0x20, -1]]\nbranch = \"lt\"") +
            Quirk(0x80003030, "character", "data_slot", "range", "lo = 0x18\nhi = 0x1C") +
            Quirk(0x80003034, "character", "default_hidden", "mask", "vanilla_id = [16, 18]\nmask = 0x50000"));
        var layout = TablesLayout.Build(manifest);
        var words = layout.Words;
        Assert.Equal(TablesLayout.Base, words.Start);   // no tables: the words start the region
        // Two bound words (ids / read, write); fixed and split are kept.
        Assert.Equal([0x80003000u, 0x8000300Cu], words.Bounds.Select(static word => word.Bound.At));
        Assert.Equal([0x81800000u, 0x81800004u], words.Bounds.Select(static word => word.Address));
        Assert.Contains(words.Kept, static row => row.Kind == "bound" && row.At == 0x80003004 && row.Reason.StartsWith("fixed", StringComparison.Ordinal));
        Assert.Contains(words.Kept, static row => row.Kind == "bound" && row.At == 0x80003008 && row.Reason.StartsWith("split:", StringComparison.Ordinal));
        // The paired test and the encoding are kept; eq, the object_type tree (phase 9 step 9: a bit table), split, range and
        // mask are rewritten.
        Assert.Contains(words.Kept, static row => row.At == 0x80003014 && row.Reason.StartsWith("a paired test", StringComparison.Ordinal));
        Assert.Contains(words.Kept, static row => row.At == 0x80003018 && row.Reason.StartsWith("a paired test", StringComparison.Ordinal));
        Assert.Contains(words.Kept, static row => row.At == 0x8000301C && row.Reason.StartsWith("encoding", StringComparison.Ordinal));
        Assert.DoesNotContain(words.Kept, static row => row.At == 0x80003020);
        Assert.Equal(5, words.RewrittenQuirks.Count);
        // One flag table (guard_special), one split table for the two rows at one compare, one mask table.
        Assert.Equal(["guard_special"], words.FlagTables.Select(static table => table.Field));
        Assert.Equal(0x81800020u, words.FlagTables[0].Address);
        Assert.Single(words.SplitTables);
        Assert.NotNull(words.SplitTables[0].Split);
        Assert.NotNull(words.SplitTables[0].Range);
        Assert.Equal(0x81800120u, words.SplitTables[0].Address);
        Assert.Equal(0x81800220u, words.MaskTables[0].Address);
        // Phase 9 step 9: the object_type bit table (0x2000 bytes) after the mask tables.
        Assert.Equal(["support_actor"], words.BitTables.Select(static table => table.Field));
        Assert.Equal(0x81800620u, words.BitTables[0].Address);
        Assert.Equal(0x81802620u, words.End);
        Assert.Equal(0x2620u, layout.Size);
    }

    // --- bounds --------------------------------------------------------------

    [Fact]
    public void RewritesEveryBoundForm()
    {
        var program = new Guest();
        var compare = program.Function(W(Cmpwi(0, 3, 0x18)), at => Blt(0, at, at + 12), W(Li(3, 0)), W(Blr()), W(Li(3, 1)), W(Blr()));
        var li = program.Function(W(Li(4, 0x18)), W(Or(3, 4, 4)), W(Blr()));
        var addi = program.Function(W(Addi(29, 28, 0x75)), W(Or(3, 29, 29)), W(Blr()));
        var ctr = program.Function(W(Li(0, 0x22)), W(Mtctr(0)), W(Blr()));
        var code = program.Build();
        var manifest = Manifest(Bound(compare, 0x18) + Bound(li, 0x18, "entries", "write") + Bound(addi, 0x75, "entries", key: "item") +
            Bound(ctr + 4, 0x22, "entries", "order", "stage"));
        var relocation = Relocate(manifest, code);
        var words = relocation.Layout.Words.Bounds.ToDictionary(static word => word.Bound.At, static word => word.Address);
        Assert.Equal(1, relocation.CodeRewriteCount(TableCodeForm.BoundCompare));
        Assert.Equal(2, relocation.CodeRewriteCount(TableCodeForm.BoundLi));
        Assert.Equal(1, relocation.CodeRewriteCount(TableCodeForm.BoundAddi));

        // cmpwi r3, 0x18: compared with the word (signed), the immediate gone.
        var compareCxx = Cxx(code, compare, relocation);
        Assert.Contains("// tables: bound character ids/read 0x18 r3 vs word", compareCxx);
        Assert.Contains(Signed(words[compare]), compareCxx);
        Assert.Contains("FlatRead32(", compareCxx);
        Assert.DoesNotContain("static_cast<int32_t>(24)", compareCxx);
        // li: the register is the word.
        var liCxx = Cxx(code, li, relocation);
        Assert.Contains(Signed(words[li]), liCxx);
        Assert.Contains("r4 = MemoryInline::FlatRead32(", liCxx);
        // addi: rD = rA + word.
        var addiCxx = Cxx(code, addi, relocation);
        Assert.Contains(Signed(words[addi]), addiCxx);
        Assert.DoesNotContain("+ 117)", addiCxx);
        // mtctr of a li: the li is rewritten (the row names the mtctr).
        var ctrCxx = Cxx(code, ctr, relocation);
        Assert.Contains($"// tables: bound stage entries/order 0x22", ctrCxx);
        Assert.Contains(Signed(words[ctr + 4]), ctrCxx);
        // The walk of an entries row: no table of the key has a site in the function.
        Assert.Contains(relocation.Plan!.Walks, walk => walk.At == ctr + 4 && walk.Fill is null);
    }

    [Fact]
    public void AnEndSiteReadsItsWord()
    {
        var program = new Guest();
        var end = program.Function(W(Lis(4, Hi(TableA))), W(Addi(4, 4, Lo(TableA) + 0x60)), W(Or(5, 4, 4)), W(Blr()));
        var code = program.Build();
        var manifest = Manifest($"""

            [[table]]
            name = "a"
            key = "hit_type"
            address = 0x{TableA:X8}
            stride = 4
            rows = 24
            capacity = 256
            writable = false
            sites = []
            end_sites = [0x{end + 4:X8}]
            data_refs = []
            """);
        var relocation = Relocate(manifest, code);
        var word = relocation.Layout.Words.Ends.Single();
        Assert.Equal(0x81800400u, word.Address);   // after the copy (256 x 4)
        var cxx = Cxx(code, end, relocation);
        Assert.Contains("// tables: a end 0x80010060 -> 0x81800000 + word 0x81800400 x 0x4", cxx);
        Assert.Contains(Signed(word.Address), cxx);
        Assert.Contains("* 4", cxx);
        Assert.DoesNotContain("0x81800060u", cxx, StringComparison.OrdinalIgnoreCase);
    }

    // --- quirks --------------------------------------------------------------

    [Fact]
    public void AnEqCompareReadsTheFlagByteThroughASyntheticId()
    {
        var program = new Guest();
        var eq = program.Function(W(Lwz(0, 3, 0xC)), W(Cmplwi(0, 0, 0xC)), at => Bne(0, at, at + 12), W(Li(3, 1)), W(Blr()), W(Li(3, 0)), W(Blr()));
        var code = program.Build();
        var manifest = Manifest(Quirk(eq + 4, "character", "flag_200", "eq", "vanilla_id = 0xC"));
        var relocation = Relocate(manifest, code);
        var table = relocation.Layout.Words.FlagTable("character", "flag_200")!;
        Assert.Equal(1, relocation.CodeRewriteCount(TableCodeForm.QuirkCompare));
        var cxx = Cxx(code, eq, relocation);
        Assert.Contains("// tables: eq character.flag_200 r0 -> synthetic id", cxx);
        // The byte of the id in the field's table (id & 0xFF + table), 0 above 0xFF (id >> 8 == 0), and the compare of
        // the synthetic id with 0xC.
        Assert.Contains($"+ {Signed(table.Address)})", cxx);
        Assert.Contains("FlatRead8(", cxx);
        Assert.Contains("& 255)", cxx);
        Assert.Contains(">> 8)", cxx);
        Assert.Contains("static_cast<uint32_t>(12)", cxx);
        // Without the relocation: the plain compare of r0.
        Assert.DoesNotContain("FlatRead8(", Cxx(code, eq, null));
    }

    [Fact]
    public void RefusesAnEqWhoseFieldHasAnotherReader()
    {
        var program = new Guest();
        var eq = program.Function(W(Cmpwi(0, 3, 0xC)), at => Blt(0, at, at + 12), W(Li(3, 1)), W(Blr()), W(Li(3, 0)), W(Blr()));
        var code = program.Build();
        var manifest = Manifest(Quirk(eq, "character", "flag_200", "eq", "vanilla_id = 0xC"));
        var error = Assert.Throws<InvalidDataException>(() => Relocate(manifest, code));
        Assert.Contains($"quirk 0x{eq:X8} eq flag_200", error.Message, StringComparison.Ordinal);
        Assert.Contains("not by a beq / bne", error.Message, StringComparison.Ordinal);
    }

    /// <summary>ids {0, 1} -> T1, {5} -> T2, every other id -> D; the exits only set r4 and return.</summary>
    private static uint Tree(Guest program, bool readCrAfterExit = false)
    {
        return program.Function(
            W(Cmpwi(0, 3, 5)),                              // +0
            at => Beq(0, at, at + 36),                      // +4  -> T2 (+40)
            at => Bge(0, at, at + 40),                      // +8  -> D  (+48)
            W(Cmpwi(0, 3, 0)),                              // +12
            at => Blt(0, at, at + 32),                      // +16 -> D
            W(Cmpwi(0, 3, 2)),                              // +20
            at => Blt(0, at, at + 8),                       // +24 -> T1 (+32)
            at => B(at, at + 20),                           // +28 -> D
            W(Li(4, 1)), at => B(at, at + 16),              // +32 T1, +36 -> E (+52)
            W(Li(4, 2)), at => B(at, at + 8),               // +40 T2, +44 -> E
            readCrAfterExit ? at => Beq(0, at, at + 4) : W(Li(4, 0)),   // +48 D (reads cr0 when asked)
            W(Blr()));                                      // +52 E
    }

    [Fact]
    public void ATreeReadsItsFlagsAndKeepsItsExits()
    {
        var program = new Guest();
        var tree = Tree(program);
        var code = program.Build();
        var manifest = Manifest(Quirk(tree, "stage", "as:0x0-0x1|as:0x5", "tree", $"vanilla_id = [0, 1, 5]\nspan = [0x{tree:X8}, 0x{tree + 32:X8}]"));
        var relocation = Relocate(manifest, code);
        var words = relocation.Layout.Words;
        Assert.Equal(["as:0x0-0x1", "as:0x5"], words.FlagTables.Select(static table => table.Field));
        // Every compare of the span reads the synthetic id: three compares.
        Assert.Equal(3, relocation.CodeRewriteCount(TableCodeForm.QuirkCompare));
        var rewrite = relocation.Plan!.Rewrites.First();
        Assert.Equal(TableSyntheticKind.Tree, rewrite.Synthetic!.Kind);
        Assert.Equal(2u, rewrite.Synthetic.DefaultRep);                       // the first id of the default exit
        Assert.Equal([0u, 5u], rewrite.Synthetic.Flags.Select(static flag => flag.Rep));
        var cxx = Cxx(code, tree, relocation);
        foreach (var table in words.FlagTables)
            Assert.Contains($"+ {Signed(table.Address)})", cxx);
        Assert.Contains("// tables: tree stage.as:0x0-0x1|as:0x5", cxx);
    }

    [Fact]
    public void RefusesATreeWhoseExitsDoNotMatchOrWhoseFieldIsReadAfterAnExit()
    {
        var program = new Guest();
        var tree = Tree(program);
        var live = Tree(program, readCrAfterExit: true);
        var code = program.Build();
        // vanilla_id without 5: the ids outside it leave by two exits.
        var mismatch = Manifest(Quirk(tree, "stage", "as:0x0-0x1", "tree", $"vanilla_id = [0, 1]\nspan = [0x{tree:X8}, 0x{tree + 32:X8}]"));
        var error = Assert.Throws<InvalidDataException>(() => Relocate(mismatch, code));
        Assert.Contains("leave by 2 exits", error.Message, StringComparison.Ordinal);
        // cr0 of the span read at the default exit.
        var read = Manifest(Quirk(live, "stage", "as:0x0-0x1|as:0x5", "tree", $"vanilla_id = [0, 1, 5]\nspan = [0x{live:X8}, 0x{live + 32:X8}]"));
        var liveError = Assert.Throws<InvalidDataException>(() => Relocate(read, code));
        Assert.Contains($"cr0 of the span is read at 0x{live + 48:X8}", liveError.Message, StringComparison.Ordinal);
    }

    private static uint Bl(uint from, uint to) => B(from, to) | 1u;

    /// <summary>
    /// Phase 9 step 9: the support_actor block of Support::UpdateAction 80122BA4 on a small range (types 0x2000-0x2001): the
    /// getter, then cmpwi r3,0x2000 / blt D, mr r3,r30, bl getter, cmpwi r3,0x2001 / ble T, D: li r29,1, T: blr.
    /// </summary>
    [Fact]
    public void AnObjectTypeTreeReadsItsBitTableAndMayCallItsGetterAgain()
    {
        var program = new Guest();
        var getter = program.Function(W(Lwz(3, 3, 8)), W(Blr()));
        var block = program.Function(
            W(Or(3, 30, 30)),                               // +0  mr r3,r30
            at => Bl(at, getter),                           // +4  bl getter
            W(Cmpwi(0, 3, 0x2000)),                         // +8  span start
            at => Blt(0, at, at + 24),                      // +12 -> D (+36)
            W(Or(3, 30, 30)),                               // +16
            at => Bl(at, getter),                           // +20
            W(Cmpwi(0, 3, 0x2001)),                         // +24
            at => Bc(4, 1, at, at + 12),                    // +28 ble -> T (+40)
            at => B(at, at + 4),                            // +32 -> D
            W(Li(29, 1)),                                   // +36 D
            W(Blr()));                                      // +40 T
        var code = program.Build();
        var manifest = Manifest(Quirk(block + 8, "object_type", "support_actor", "tree", $"vanilla_id = [0x2000, 0x2001]\nspan = [0x{block + 8:X8}, 0x{block + 36:X8}]"));
        var relocation = Relocate(manifest, code);
        var words = relocation.Layout.Words;
        Assert.Empty(words.FlagTables);
        Assert.Equal(["support_actor"], words.BitTables.Select(static table => table.Field));
        Assert.Equal(2, relocation.CodeRewriteCount(TableCodeForm.QuirkCompare));
        var rewrite = relocation.Plan!.Rewrites.First();
        Assert.Equal(TableSyntheticKind.BitTree, rewrite.Synthetic!.Kind);
        Assert.Equal(0x2000u, rewrite.Synthetic.Flags[0].Rep);
        Assert.True(rewrite.Synthetic.DefaultRep < 0x2000u);
        var cxx = Cxx(code, block, relocation);
        Assert.Contains($"+ {Signed(words.BitTables[0].Address)})", cxx);
        Assert.Contains("// tables: tree object_type.support_actor", cxx);
    }

    [Fact]
    public void AnArithChainReadsTheSyntheticIdInEveryInstructionThatReadsTheId()
    {
        var program = new Guest();
        // id != 0xC: (0xC - id) | (id - 0xC), the sign bit.
        var arith = program.Function(W(Subfic(4, 3, 0xC)), W(Addi(0, 3, -0xC)), W(Or(0, 4, 0)), W(Rlwinm(3, 0, 1, 31, 31)), W(Blr()));
        var code = program.Build();
        var manifest = Manifest(Quirk(arith, "stage", "as:0xC", "arith", "vanilla_id = 0xC"));
        var relocation = Relocate(manifest, code);
        // The subfic and the addi read the id; the or and the rlwinm do not (no rewrite is listed past the result).
        Assert.Equal([arith, arith + 4, arith + 8, arith + 12], relocation.Plan!.Rewrites.Select(static rewrite => rewrite.Address));
        var cxx = Cxx(code, arith, relocation);
        Assert.Equal(2, cxx.Split('\n').Count(static line => line.Contains("// tables: arith stage.as:0xC", StringComparison.Ordinal)));
        Assert.Contains($"+ {Signed(relocation.Layout.Words.FlagTables.Single().Address)})", cxx);
    }

    [Fact]
    public void ASplitAndARangeShareOneTableAndAMaskReadsItsWords()
    {
        var program = new Guest();
        var split = program.Function(W(Cmpwi(0, 3, 0x18)), at => Bge(0, at, at + 12), W(Li(3, 1)), W(Blr()), W(Li(3, 0)), W(Blr()));
        var mask = program.Function(W(Li(0, 1)), W(Slw(0, 0, 3)), W(Andis(0, 0, 0x5)), at => Beq(0, at, at + 12), W(Li(3, 1)), W(Blr()), W(Li(3, 0)), W(Blr()));
        var code = program.Build();
        var manifest = Manifest(
            Quirk(split, "character", "character_cell", "split", "vanilla_id = 0x18\nranges = [[0x00, 0x18], [0x20, -1]]\nbranch = \"lt\"") +
            Quirk(split, "character", "data_slot", "range", "lo = 0x18\nhi = 0x1C") +
            Quirk(mask + 4, "character", "default_hidden", "mask", "vanilla_id = [16, 18]\nmask = 0x50000"));
        var relocation = Relocate(manifest, code);
        var words = relocation.Layout.Words;
        var splitRewrite = relocation.Plan!.Rewrites.Single(static rewrite => rewrite.Form == TableCodeForm.QuirkCompare);
        Assert.Equal(TableSyntheticKind.Split, splitRewrite.Synthetic!.Kind);
        Assert.True(splitRewrite.Synthetic.ForceOut);            // a range row: ids above 0xFF are forced to "<"
        Assert.Equal(0x17u, splitRewrite.Synthetic.Target);      // lt: the compare's value - 1
        var splitCxx = Cxx(code, split, relocation);
        Assert.Contains($"+ {Signed(words.SplitTables.Single().Address)})", splitCxx);
        var maskCxx = Cxx(code, mask, relocation);
        Assert.Contains("// tables: mask character default_hidden r0 = mask word of r3", maskCxx);
        Assert.Contains($"+ {Signed(words.MaskTables.Single().Address)})", maskCxx);
        Assert.Contains("FlatRead32(", maskCxx);
        Assert.Contains("<< 2)", maskCxx);
    }

    [Fact]
    public void ApplyRefusesAStaleInstruction()
    {
        var rewrite = new TableCodeRewrite(0x80003000, TableCodeForm.BoundCompare, "bound x", "r3", 0x81800000);
        IrInstruction[] notACompare = [new IrAssign("r3", IrValue.Imm(1))];
        var error = Assert.Throws<InvalidDataException>(() => TableCodePlan.Apply(0x80003000, notACompare, rewrite));
        Assert.Contains("has no single compare", error.Message, StringComparison.Ordinal);
        // A chain instruction that does not read the id stays as lifted.
        var chain = new TableCodeRewrite(0x80003000, TableCodeForm.QuirkChain, "arith x", "r3", 0, TableSynthetic.Exact(0x81800000, 1, 3));
        IrInstruction[] other = [new IrBinary("r0", IrValue.Register("r4"), IrValue.Register("r5"), "or")];
        Assert.Same(other, TableCodePlan.Apply(0x80003000, other, chain));
    }

    [Fact]
    public void RendersTheWordsForTheRuntime()
    {
        var program = new Guest();
        var compare = program.Function(W(Cmpwi(0, 3, 0x18)), at => Blt(0, at, at + 12), W(Li(3, 0)), W(Blr()), W(Li(3, 1)), W(Blr()));
        var eq = program.Function(W(Cmpwi(0, 3, 0xC)), at => Bne(0, at, at + 12), W(Li(3, 1)), W(Blr()), W(Li(3, 0)), W(Blr()));
        var code = program.Build();
        var manifest = Manifest(Bound(compare, 0x18) + Quirk(eq, "character", "flag_200", "eq", "vanilla_id = 0xC"));
        var relocation = Relocate(manifest, code);
        var table = TablesLayoutEmitter.Render(relocation.Layout, relocation, guard: false, "text")[1].Content;
        Assert.Contains($"{{0x{compare:X8}u, \"character\", 0x18u, 0, ::mods::tables::BoundOver::Ids, ::mods::tables::BoundBody::Read, -1, 0x0u, 0x0u, 0u, 0x81800000u}},", table);
        Assert.Contains("{\"character\", \"flag_200\", 0x81800020u},", table);
        Assert.Contains("const ::mods::tables::WordsRegistrar kOpgaWordsRegistrar(&kOpgaWords);", table);
        Assert.Contains("kOpgaWords{1u, 0x81800000u, 0x81800120u, kOpgaBoundWords, 1u, kOpgaEndWords, 0u, kOpgaFlagTables, 1u,", table);
    }
}
