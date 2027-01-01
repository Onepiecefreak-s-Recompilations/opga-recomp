using System.Buffers.Binary;
using Translator.Core.Loading;
using Translator.Core.Tables;

namespace Translator.Tests;

/// <summary>check-tables on small synthetic functions: the fold forms of G5, the matching rule and the G9 proofs.</summary>
public sealed class TablesCheckerTests
{
    private const uint Code = 0x80003000;
    private const uint CodeEnd = 0x80005000;
    private const uint TableA = 0x80010000;   // 24 rows of 4
    private const uint TableB = 0x80010060;   // starts at TableA's end: 8 rows of 8
    private const uint TableC = 0x80011000;   // reached through the SDA bases
    private const uint Sda = 0x80019000;      // r13
    private const uint Sda2 = 0x80018000;     // r2
    private const uint LimitWord = 0x80012000;
    private const int ImageSize = 0x20000;

    // --- a minimal PowerPC encoder ---------------------------------------
    private static uint D(int op, int d, int a, int imm) => ((uint)op << 26) | ((uint)d << 21) | ((uint)a << 16) | (uint)(imm & 0xFFFF);
    private static uint X(int d, int a, int b, int xo, bool rc = false) => (31u << 26) | ((uint)d << 21) | ((uint)a << 16) | ((uint)b << 11) | ((uint)xo << 1) | (rc ? 1u : 0u);
    private static uint Li(int d, int imm) => D(14, d, 0, imm);
    private static uint Lis(int d, int imm) => D(15, d, 0, imm);
    private static uint Addi(int d, int a, int imm) => D(14, d, a, imm);
    private static uint Addic(int d, int a, int imm, bool dot) => D(dot ? 13 : 12, d, a, imm);
    private static uint Ori(int a, int s, int imm) => D(24, s, a, imm);
    private static uint Subfic(int d, int a, int imm) => D(8, d, a, imm);
    private static uint Lwz(int d, int a, int offset) => D(32, d, a, offset);
    private static uint Lbz(int d, int a, int offset) => D(34, d, a, offset);
    private static uint Stw(int s, int a, int offset) => D(36, s, a, offset);
    private static uint Cmpwi(int crf, int a, int imm) => D(11, crf << 2, a, imm);
    private static uint Cmplwi(int crf, int a, int imm) => D(10, crf << 2, a, imm);
    private static uint Cmplw(int crf, int a, int b) => X(crf << 2, a, b, 32);
    private static uint Andis(int a, int s, int imm) => D(29, s, a, imm);
    private static uint Slw(int a, int s, int b) => X(s, a, b, 24);
    private static uint Cntlzw(int a, int s) => X(s, a, 0, 26);
    private static uint Or(int a, int s, int b) => X(s, a, b, 444);
    private static uint Rlwinm(int a, int s, int sh, int mb, int me) => (21u << 26) | ((uint)s << 21) | ((uint)a << 16) | ((uint)sh << 11) | ((uint)mb << 6) | ((uint)me << 1);
    private static uint Mtctr(int s) => 0x7C0903A6u | ((uint)s << 21);
    private static uint Blr() => 0x4E800020u;
    private static uint Bl(uint from, uint to) => 0x48000001u | ((to - from) & 0x03FFFFFCu);
    private static uint B(uint from, uint to) => 0x48000000u | ((to - from) & 0x03FFFFFCu);
    private static uint Bc(int bo, int bi, uint from, uint to) => (16u << 26) | ((uint)bo << 21) | ((uint)bi << 16) | ((to - from) & 0xFFFCu);
    private static uint Beq(int crf, uint from, uint to) => Bc(12, crf * 4 + 2, from, to);
    private static uint Bne(int crf, uint from, uint to) => Bc(4, crf * 4 + 2, from, to);
    private static uint Blt(int crf, uint from, uint to) => Bc(12, crf * 4, from, to);
    private static uint Bge(int crf, uint from, uint to) => Bc(4, crf * 4, from, to);
    private static int Hi(uint address) => (int)((address + 0x8000) >> 16);
    private static int Lo(uint address) => unchecked((short)(address & 0xFFFF));
    private static int Off(uint address, uint from) => unchecked((int)(address - from));

    /// <summary>A synthetic program: functions placed one after another from <see cref="Code"/>.</summary>
    private sealed class Guest
    {
        private readonly byte[] _memory = new byte[ImageSize];
        private readonly List<uint> _starts = [];
        private uint _next = Code;

        public uint Function(params Func<uint, uint>[] words)
        {
            var start = _next;
            _starts.Add(start);
            for (var i = 0; i < words.Length; i++)
                Write(start + (uint)(4 * i), words[i](start + (uint)(4 * i)));
            _next = start + (uint)(4 * words.Length + 0x10);
            return start;
        }

        public void Write(uint address, uint word) =>
            BinaryPrimitives.WriteUInt32BigEndian(_memory.AsSpan((int)(address - MemoryLayout.RamBase), 4), word);

        public GuestCode Build()
        {
            var image = new ProgramImage(_memory, AddressRange.FromStartAndSize(MemoryLayout.RamBase, ImageSize),
                AddressRange.FromStartAndSize(MemoryLayout.RamBase, ImageSize), "tables");
            return new GuestCode(image, [new AddressRange(Code, CodeEnd)], _starts, Sda, Sda2);
        }
    }

    private static Func<uint, uint> W(uint word) => _ => word;

    private static string Table(string name, uint address, uint stride, uint rows, string sites, string extra = "") => $"""

        [[table]]
        name = "{name}"
        key = "character"
        address = 0x{address:X8}
        stride = {stride}
        rows = {rows}
        capacity = 256
        writable = false
        sites = [{sites}]
        end_sites = []
        data_refs = []
        {extra}
        """;

    private static TablesCheckResult Check(GuestCode code, string body) =>
        TablesChecker.Check(TablesManifest.Parse("[format]\nversion = 1\n" + body), code, runtimeSourceDirectory: null);

    private static TablesCheckRow Row(TablesCheckResult result, string kind, string id) =>
        result.Rows.Single(row => row.Kind == kind && row.Id.StartsWith(id, StringComparison.Ordinal));

    // --- the fold forms ---------------------------------------------------

    [Fact]
    public void AcceptsEveryAddressFormAtItsSite()
    {
        var program = new Guest();
        // lis + addi pair (the getter form)
        var pair = program.Function(W(Lis(3, Hi(TableA))), W(Addi(3, 3, Lo(TableA) + 8)), W(Blr()));
        // lis + D-form load
        var dform = program.Function(W(Lis(4, Hi(TableA))), W(Lbz(3, 4, Lo(TableA) + 0x10)), W(Blr()));
        // SDA: addi off r13, lwz off r2
        var sda13 = program.Function(W(Addi(3, 13, Off(TableC, Sda))), W(Blr()));
        var sda2 = program.Function(W(Lwz(3, 2, Off(TableC + 4, Sda2))), W(Blr()));
        // addic. (the null test of an inlined table pointer)
        var addic = program.Function(W(Lis(4, Hi(TableB))), W(Addic(3, 4, Lo(TableB), dot: true)), W(Blr()));
        // one lis feeding two tables
        var shared = program.Function(W(Lis(5, Hi(TableA))), W(Addi(3, 5, Lo(TableA))), W(Addi(4, 5, Lo(TableB) + 8)), W(Blr()));
        // ori pair, and a step from the site's register (relative: not a new site)
        var ori = program.Function(W(Lis(3, (int)(TableA >> 16))), W(Ori(3, 3, (int)(TableA & 0xFFFF) + 4)), W(Lwz(0, 3, 8)), W(Blr()));
        var code = program.Build();
        var result = Check(code,
            Table("a", TableA, 4, 24, $"0x{pair + 4:X8}, 0x{dform + 4:X8}, 0x{shared + 4:X8}, 0x{ori + 4:X8}") +
            Table("b", TableB, 8, 8, $"0x{addic + 4:X8}, 0x{shared + 8:X8}") +
            Table("c", TableC, 4, 4, $"0x{sda13:X8}, 0x{sda2:X8}"));

        Assert.All(result.Rows, row => Assert.True(row.Ok, string.Join("; ", row.Problems)));
        Assert.Empty(result.Unlisted);
        Assert.Contains($"{pair + 4:X8}=+0x8", Row(result, "table", "a").Evidence, StringComparison.Ordinal);
        Assert.Contains($"{dform + 4:X8}=+0x10(ea)", Row(result, "table", "a").Evidence, StringComparison.Ordinal);
        Assert.Contains($"{sda2:X8}=+0x4(ea)", Row(result, "table", "c").Evidence, StringComparison.Ordinal);
        Assert.Contains($"{addic + 4:X8}=+0x0", Row(result, "table", "b").Evidence, StringComparison.Ordinal);
    }

    [Fact]
    public void TheMatchingRuleFailsAnUnlistedConstant()
    {
        var program = new Guest();
        var listed = program.Function(W(Lis(3, Hi(TableA))), W(Addi(3, 3, Lo(TableA))), W(Blr()));
        var unlisted = program.Function(W(Lis(3, Hi(TableA))), W(Addi(3, 3, Lo(TableA) + 0x20)), W(Lbz(0, 13, Off(TableC + 2, Sda))), W(Blr()));
        var code = program.Build();
        var result = Check(code, Table("a", TableA, 4, 24, $"0x{listed + 4:X8}") + Table("c", TableC, 4, 4, string.Empty));

        Assert.Equal(2, result.Unlisted.Count);
        var fold = result.Unlisted.Single(fold => fold.Address == unlisted + 4);
        Assert.Equal(TableA + 0x20, fold.Value);
        Assert.Equal(["a +0x20"], fold.Tables);
        Assert.Contains(result.Unlisted, fold => fold.Address == unlisted + 8 && fold.Kind == GuestFoldKind.EffectiveAddress && fold.Tables[0] == "c +0x2");
        Assert.True(result.Bad >= 2);
        Assert.Contains(TablesChecker.AuditLines(result), line => line.Contains($"0x{unlisted + 4:X8},", StringComparison.Ordinal));
    }

    [Fact]
    public void AnAnchorIsExemptAndAnEndConstantIsAWarning()
    {
        var program = new Guest();
        // anchor: forms TableA + 0x10 but only as the base of an addi into another object (TableC here, its own site)
        var anchor = program.Function(W(Lis(4, Hi(TableA))), W(Addi(4, 4, Lo(TableA) + 0x10)), W(Addi(3, 4, (int)(TableC - TableA - 0x10))), W(Blr()));
        // the end of table c, once listed as its end site and once not
        var endListed = program.Function(W(Lis(3, Hi(TableC))), W(Addi(3, 3, Lo(TableC) + 0x10)), W(Blr()));
        var endLoose = program.Function(W(Lis(3, Hi(TableC))), W(Addi(5, 3, Lo(TableC) + 0x10)), W(Blr()));
        var code = program.Build();
        var result = Check(code,
            Table("a", TableA, 4, 24, string.Empty, $"anchors = [0x{anchor + 4:X8}]") +
            Table("c", TableC, 4, 4, $"0x{anchor + 8:X8}").Replace("end_sites = []", $"end_sites = [0x{endListed + 4:X8}]"));

        Assert.Empty(result.Unlisted);
        Assert.All(result.Rows, row => Assert.True(row.Ok, string.Join("; ", row.Problems)));
        var end = Assert.Single(result.EndConstants);
        Assert.Equal((endLoose + 4, "c", TableC + 0x10), (end.Address, end.Table, end.Value));
        Assert.Equal(1, result.Warnings);
    }

    [Fact]
    public void RefusesASiteThatDoesNotFoldIntoItsTable()
    {
        var program = new Guest();
        var elsewhere = program.Function(W(Lis(3, Hi(TableC))), W(Addi(3, 3, Lo(TableC))), W(Blr()));
        var noFold = program.Function(W(Addi(3, 3, 0x40)), W(Blr()));
        var code = program.Build();
        var result = Check(code, Table("a", TableA, 4, 24, $"0x{elsewhere + 4:X8}, 0x{noFold:X8}, 0x{CodeEnd + 0x100:X8}"));
        var row = Row(result, "table", "a");
        Assert.Contains(row.Problems, problem => problem.Contains("outside [0x80010000, 0x80010060)", StringComparison.Ordinal));
        Assert.Contains(row.Problems, problem => problem.Contains("does not fold to a constant", StringComparison.Ordinal));
        Assert.Contains(row.Problems, problem => problem.Contains("is not an instruction inside a MAP.txt function", StringComparison.Ordinal));
    }

    [Fact]
    public void ACallEndsTheVolatileRegisters()
    {
        var program = new Guest();
        var callee = program.Function(W(Blr()));
        // r3 holds TableA before the call; after it, addi r3,r3,4 is not a fold (the callee may have changed r3)
        var caller = program.Function(W(Lis(3, Hi(TableA))), W(Addi(3, 3, Lo(TableA))), a => Bl(a, callee), W(Addi(3, 3, 4)), W(Blr()));
        var code = program.Build();
        var folds = GuestFoldIndex.Build(code);
        Assert.Single(folds.At(caller + 4));
        Assert.Empty(folds.At(caller + 12));
    }

    // --- bounds and limits -------------------------------------------------

    [Fact]
    public void ChecksTheImmediateOfBoundsAndLimits()
    {
        var program = new Guest();
        var f = program.Function(W(Cmpwi(0, 30, 0x18)), W(Li(0, 0x18)), W(Mtctr(0)), W(Cmplwi(0, 3, 0x17)), W(Cmplw(0, 3, 0)), W(Blr()));
        var code = program.Build();
        program.Write(LimitWord, 0x18);
        string Bound(uint at, int vanilla) => $"\n[[bound]]\nat = 0x{at:X8}\nkey = \"character\"\nvanilla = {vanilla}\ndelta = 0\nover = \"ids\"\nbody = \"read\"\n";
        var result = Check(code, Bound(f, 0x18) + Bound(f + 8, 0x18) + Bound(f + 12, 0x18) +
            $"\n[[limit]]\nat = [0x{f + 4:X8}]\nkey = \"character\"\nvanilla = 0x18\n" +
            $"\n[[limit]]\nat = [0x{f + 16:X8}]\nkey = \"character\"\nvanilla = 0x18\nword = 0x{LimitWord:X8}\n");

        Assert.True(Row(result, "bound", $"0x{f:X8}").Ok);
        Assert.Contains("mtctr of li", Row(result, "bound", $"0x{f + 8:X8}").Evidence, StringComparison.Ordinal);
        Assert.Contains("holds 0x17, not vanilla 0x18", Row(result, "bound", $"0x{f + 12:X8}").Problems.Single(), StringComparison.Ordinal);
        Assert.All(result.Rows.Where(row => row.Kind == "limit"), row => Assert.True(row.Ok, string.Join("; ", row.Problems)));
    }

    // --- quirks (G9) -------------------------------------------------------

    private static string Quirk(uint at, string test, string fields, string flag = "f") =>
        $"\n[[quirk]]\nat = 0x{at:X8}\nkey = \"character\"\nflag = \"{flag}\"\ntest = \"{test}\"\n{fields}\n";

    [Fact]
    public void ProvesAnEqQuirkAndRefusesOneWithAnotherReader()
    {
        var program = new Guest();
        var good = program.Function(W(Cmpwi(0, 3, 4)), a => Bne(0, a, a + 8), W(Li(3, 1)), W(Blr()));
        // the same compare read by a blt: not an equality test
        var bad = program.Function(W(Cmpwi(0, 3, 4)), a => Beq(0, a, a + 8), a => Blt(0, a, a + 4), W(Blr()));
        // cr2 survives a call: its reader after the call counts
        var callee = program.Function(W(Blr()));
        var nonVolatile = program.Function(W(Cmpwi(2, 3, 4)), a => Bl(a, callee), a => Bc(12, 2 * 4 + 1, a, a + 4), W(Blr()));
        var code = program.Build();
        var result = Check(code,
            Quirk(good, "eq", "vanilla_id = 4") + Quirk(bad, "eq", "vanilla_id = 4") + Quirk(nonVolatile, "eq", "vanilla_id = 4") +
            Quirk(good, "encoding", "vanilla_id = 5", "e"));

        Assert.True(Row(result, "quirk", $"0x{good:X8} eq").Ok);
        Assert.Contains("not by a beq / bne", Row(result, "quirk", $"0x{bad:X8} eq").Problems.Single(), StringComparison.Ordinal);
        Assert.Contains($"read at 0x{nonVolatile + 8:X8}", Row(result, "quirk", $"0x{nonVolatile:X8} eq").Problems.Single(), StringComparison.Ordinal);
        Assert.Contains("the compare holds 0x4, not 0x5", Row(result, "quirk", $"0x{good:X8} encoding").Problems.Single(), StringComparison.Ordinal);
        Assert.Contains(result.Rows, row => row.Kind == "quirk" && row.Warnings.Any(warning => warning.Contains("2 quirk rows on one instruction", StringComparison.Ordinal)));
    }

    [Fact]
    public void ProvesATreeAndRefusesAMismatch()
    {
        var program = new Guest();
        // The third Super tree of 80162E98: ids 0-5 and 10 go to `yes`, every other id to `no`.
        //   cmpwi 0xA; beq yes; bge no; cmpwi 6; bge no; cmpwi 0; bge yes; b no
        var tree = program.Function(
            W(Cmpwi(0, 3, 0xA)), a => Beq(0, a, a + 28), a => Bge(0, a, a + 32), W(Cmpwi(0, 3, 6)), a => Bge(0, a, a + 24),
            W(Cmpwi(0, 3, 0)), a => Bge(0, a, a + 8), a => B(a, a + 12), W(Li(0, 1)), W(Blr()), W(Li(0, 0)), W(Blr()));
        var code = program.Build();
        var span = $"span = [0x{tree:X8}, 0x{tree + 32:X8}]";
        var result = Check(code,
            Quirk(tree, "tree", "vanilla_id = [0, 1, 2, 3, 4, 5, 10]\n" + span) +
            Quirk(tree, "tree", "vanilla_id = [0, 1, 2, 3, 4, 5]\n" + span, "wrong"));

        var good = result.Rows.First(row => row.Kind == "quirk" && row.Id.EndsWith(" f", StringComparison.Ordinal));
        Assert.True(good.Ok, string.Join("; ", good.Problems));
        Assert.Contains($"default {tree + 40:X8}", good.Evidence, StringComparison.Ordinal);
        var wrong = result.Rows.First(row => row.Kind == "quirk" && row.Id.EndsWith(" wrong", StringComparison.Ordinal));
        Assert.Contains("vanilla_id", wrong.Problems.Single(), StringComparison.Ordinal);
    }

    [Fact]
    public void ProvesSplitRangeAndArith()
    {
        var program = new Guest();
        var split = program.Function(W(Cmpwi(0, 3, 0x18)), a => Blt(0, a, a + 12), W(Li(3, 0)), W(Blr()), W(Li(3, 1)), W(Blr()));
        // range: the >= branch sits after two instructions that do not touch cr0 or the id
        var range = program.Function(W(Cmpwi(0, 4, 0x18)), W(Lwz(0, 31, 0x18)), W(Li(6, 0)), a => Blt(0, a, a + 12), W(Li(3, 1)), W(Blr()), W(Blr()));
        // arith, the two forms of the stage code: cntlzw / srwi 5 (== k) and subfic / subi / or / srwi 31 (!= k)
        var equal = program.Function(W(Subfic(5, 3, 3)), W(Addi(4, 4, 0x1AF3)), W(Cntlzw(5, 5)), W(Rlwinm(6, 5, 27, 5, 31)), W(Blr()));
        var notEqual = program.Function(W(Subfic(4, 3, 0xC)), W(Addi(0, 3, -0xC)), W(Or(0, 4, 0)), W(Rlwinm(0, 0, 1, 31, 31)), W(Blr()));
        var code = program.Build();
        var result = Check(code,
            Quirk(split, "split", "vanilla_id = 0x18\nranges = [[0, 0x18], [0x20, -1]]\nbranch = \"lt\"") +
            Quirk(range, "range", "lo = 0x18\nhi = 0x1C") +
            Quirk(equal, "arith", "vanilla_id = 3") +
            Quirk(notEqual, "arith", "vanilla_id = 0xC") +
            Quirk(equal, "arith", "vanilla_id = 4", "wrong"));

        Assert.All(result.Rows.Where(row => !row.Id.EndsWith(" wrong", StringComparison.Ordinal)), row => Assert.True(row.Ok, $"{row.Id}: {string.Join("; ", row.Problems)}"));
        Assert.Contains("= (id == 0x3)", Row(result, "quirk", $"0x{equal:X8} arith f").Evidence, StringComparison.Ordinal);
        Assert.Contains("= (id != 0xC)", Row(result, "quirk", $"0x{notEqual:X8}").Evidence, StringComparison.Ordinal);
        Assert.Contains("not 0x4", Row(result, "quirk", $"0x{equal:X8} arith wrong").Problems.Single(), StringComparison.Ordinal);
    }

    [Fact]
    public void ProvesAMaskQuirk()
    {
        var program = new Guest();
        // li r0,1; slw r4,r0,r22; andis. r0,r4,0xC5 (InitDefaults 8007665C); and a second test through a folded register
        var mask = program.Function(W(Li(0, 1)), W(Slw(4, 0, 22)), W(Andis(0, 4, 0xC5)), W(Lis(3, 2)), W(Addi(0, 3, 0x45C0)), W(X(4, 0, 0, 28, rc: true)), W(Blr()));
        var code = program.Build();
        var result = Check(code,
            Quirk(mask + 4, "mask", "vanilla_id = [16, 18, 22, 23]\nmask = 0xC50000", "hidden") +
            Quirk(mask + 4, "mask", "vanilla_id = [6, 7, 8, 10, 14, 17]\nmask = 0x245C0\nform = \"and.\"", "locked") +
            Quirk(mask + 4, "mask", "vanilla_id = [1]\nmask = 0x4", "wrong"));

        Assert.True(Row(result, "quirk", $"0x{mask + 4:X8} mask hidden").Ok);
        Assert.True(Row(result, "quirk", $"0x{mask + 4:X8} mask locked").Ok, string.Join("; ", Row(result, "quirk", $"0x{mask + 4:X8} mask locked").Problems));
        Assert.Contains("is not the bits of vanilla_id", Row(result, "quirk", $"0x{mask + 4:X8} mask wrong").Problems.Single(), StringComparison.Ordinal);
    }

    [Fact]
    public void ChecksUnmappedEntriesAndRuntimeLiterals()
    {
        var program = new Guest();
        var f = program.Function(W(Cmpwi(0, 3, 0x17)), W(Blr()));
        var code = program.Build();
        var result = Check(code,
            $"\n[[unmapped]]\nat = 0x{f:X8}\nkey = \"character\"\nreason = \"r\"\nfallback = \"hook\"\nhook = \"h\"\nentry = 0x{f + 4:X8}\nproto = \"p\"\nkind = \"list\"\nno_mod = \"n\"\n");
        Assert.Contains("is not a MAP.txt function start", Row(result, "unmapped", $"0x{f:X8}").Problems.Single(), StringComparison.Ordinal);

        var root = Path.Combine(Path.GetTempPath(), $"opga-check-tables-{Guid.NewGuid():N}");
        Directory.CreateDirectory(Path.Combine(root, "hle"));
        try
        {
            File.WriteAllText(Path.Combine(root, "hle", "a.cpp"),
                $"constexpr uint32_t kTable = 0x{TableA + 8:X8}u;\nconstexpr uint32_t kOther = 0x80020000;\nauto v = 0x{TableA:X8}; // tables: vanilla\n" +
                $"auto w = R32(mods::tables::Resolve(0x{TableA + 4:X8}));\n");
            var manifest = TablesManifest.Parse("[format]\nversion = 1\n" + Table("a", TableA, 4, 24, string.Empty));
            var literals = TablesChecker.ScanRuntime(manifest, root);
            Assert.Equal(3, literals.Count);
            Assert.Equal(("hle/a.cpp", 1, "a +0x8", false), (literals[0].File, literals[0].Line, literals[0].Table, literals[0].MarkedVanilla));
            Assert.False(literals[0].Settled);
            Assert.True(literals[1].MarkedVanilla);
            Assert.True(literals[2].Moved && literals[2].Settled);
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void ChecksTheTablesRegionAgainstModRam()
    {
        var root = Path.Combine(Path.GetTempPath(), $"opga-check-tables-region-{Guid.NewGuid():N}");
        var src = Path.Combine(root, "src");
        Directory.CreateDirectory(src);
        Directory.CreateDirectory(Path.Combine(root, "include", "mods"));
        try
        {
            var manifest = TablesManifest.Parse("[format]\nversion = 1\n" + Table("a", TableA, 4, 24, string.Empty));
            var header = Path.Combine(root, "include", "mods", "mod_ram.h");
            File.WriteAllText(header, "inline constexpr uint32_t kBase = 0x81800000u;\ninline constexpr uint32_t kThunkPoolBase = 0x81FFC000u;\ninline constexpr uint32_t kTablesBase = 0x81800000u;\n");
            var good = TablesChecker.CheckRegion(manifest, src);
            Assert.True(good.Ok, string.Join("; ", good.Problems));
            Assert.Equal((0x81800000u, 0x400u, 1), (good.Base, good.Size, good.Copies));

            File.WriteAllText(header, "inline constexpr uint32_t kBase = 0x81800000u;\ninline constexpr uint32_t kThunkPoolBase = 0x81800200u;\n");
            var bad = TablesChecker.CheckRegion(manifest, src);
            Assert.Contains(bad.Problems, problem => problem.Contains("kTablesBase is missing", StringComparison.Ordinal));
            Assert.Contains(bad.Problems, problem => problem.Contains("runs into the thunk pool at 0x81800200", StringComparison.Ordinal));
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }
}
