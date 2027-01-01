using System.Buffers.Binary;
using Translator.Core.Ir;
using Translator.Core.Loading;
using Translator.Core.Tables;
using Translator.Core.Translation;

namespace Translator.Tests;

/// <summary>
/// The <c>remap</c> quirk of mod system phase 9 step 8 (docs/mod-system-phase9.md L8): a compare of an object type with an
/// item / hazard id, or the <c>subi</c> before a switch on one, reads <c>base_of(type)</c> from the object_type halfword
/// table. The rows parse (key, range, <c>kept</c>, repeated immediates), lay out one table per key, are proved on the code
/// (the immediates in order, a subi feeding a cmplwi), the census fails an uncovered test, and the rewritten IR computes
/// <c>table[id] != 0 ? table[id] : id</c> for every id.
/// </summary>
public sealed class TablesRemapTests
{
    private const uint Code = 0x80003000;
    private const uint CodeEnd = 0x80006000;
    private const uint Sda = 0x80019000;
    private const uint Sda2 = 0x80018000;
    private const int ImageSize = 0x20000;

    private static uint D(int op, int d, int a, int imm) => ((uint)op << 26) | ((uint)d << 21) | ((uint)a << 16) | (uint)(imm & 0xFFFF);
    private static uint Li(int d, int imm) => D(14, d, 0, imm);
    private static uint Lis(int d, int imm) => D(15, d, 0, imm);
    private static uint Addi(int d, int a, int imm) => D(14, d, a, imm);
    private static uint Lwz(int d, int a, int offset) => D(32, d, a, offset);
    private static uint Cmpwi(int crf, int a, int imm) => D(11, crf << 2, a, imm);
    private static uint Cmplwi(int crf, int a, int imm) => D(10, crf << 2, a, imm);
    private static uint Blr() => 0x4E800020u;
    private static uint Bc(int bo, int bi, uint from, uint to) => (16u << 26) | ((uint)bo << 21) | ((uint)bi << 16) | ((to - from) & 0xFFFCu);
    private static uint Beq(int crf, uint from, uint to) => Bc(12, crf * 4 + 2, from, to);
    private static uint Bgt(int crf, uint from, uint to) => Bc(12, crf * 4 + 1, from, to);
    private static uint Blt(int crf, uint from, uint to) => Bc(12, crf * 4, from, to);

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
            {
                var at = start + (uint)(4 * i);
                BinaryPrimitives.WriteUInt32BigEndian(_memory.AsSpan((int)(at - MemoryLayout.RamBase), 4), words[i](at));
            }
            _next = start + (uint)(4 * words.Length + 0x10);
            return start;
        }

        public GuestCode Build()
        {
            var image = new ProgramImage(_memory, AddressRange.FromStartAndSize(MemoryLayout.RamBase, ImageSize),
                AddressRange.FromStartAndSize(MemoryLayout.RamBase, ImageSize), "remap");
            return new GuestCode(image, [new AddressRange(Code, CodeEnd)], _starts, Sda, Sda2);
        }
    }

    private static Func<uint, uint> W(uint word) => _ => word;

    private static string Remap(uint at, string vanilla, string extra = "", string key = "object_type") => $"""

        [[quirk]]
        at = 0x{at:X8}
        key = "{key}"
        flag = "base"
        test = "remap"
        vanilla_id = {vanilla}
        {extra}
        """;

    private static TablesManifest Manifest(string body) => TablesManifest.Parse("[format]\nversion = 1\n" + body);

    private static TablesCheckResult Check(GuestCode code, string body) =>
        TablesChecker.Check(Manifest(body), code, runtimeSourceDirectory: null);

    /// <summary>A switch on <c>type - 0x1010</c> (<c>subi</c> / <c>cmplwi 0x13</c>) and a compare tree 0x1016 / 0x1010 / 0x1019
    /// of the same register (the shape of CharaDamage::ApplyItemEffect 8003BD20).</summary>
    private static (GuestCode Code, uint Tree, uint Switch) ApplyItemEffectShape()
    {
        var program = new Guest();
        var tree = program.Function(
            W(Lwz(29, 3, 8)),
            W(Cmpwi(0, 29, 0x1016)), a => Blt(0, a, a + 12), W(Cmpwi(0, 29, 0x1019)), a => Blt(0, a, a + 12),
            W(Cmpwi(0, 29, 0x1010)), a => Beq(0, a, a + 8),
            W(Addi(0, 29, -0x1010)), W(Cmplwi(0, 0, 0x13)), a => Bgt(0, a, a + 8), W(Li(3, 1)), W(Blr()));
        return (program.Build(), tree + 4, tree + 28);
    }

    [Fact]
    public void ParsesRemapRowsAndRefusesWrongOnes()
    {
        var manifest = Manifest(Remap(0x80003004, "[0x1016, 0x1019, 0x1010, 0x1010]", "span = [0x80003004, 0x80003024]") +
            Remap(0x80004000, "0x1000", "kept = \"a constant argument\""));
        var row = manifest.Quirks[0];
        Assert.Equal(QuirkTest.Remap, row.Test);
        Assert.Equal([0x1016u, 0x1019u, 0x1010u, 0x1010u], row.VanillaIds);   // repeats allowed: the immediates in order
        Assert.Null(row.Kept);
        Assert.Equal("a constant argument", manifest.Quirks[1].Kept);
        // The canonical text keeps kept and span.
        var again = TablesManifest.Parse(manifest.Serialize());
        Assert.Equal("a constant argument", again.Quirks[1].Kept);
        Assert.Equal(0x80003024u, again.Quirks[0].SpanEnd);

        string Error(string body) => Assert.Throws<InvalidDataException>(() => Manifest(body)).Message;
        Assert.Contains("a remap row's key is one of object_type", Error(Remap(0x80003004, "0x1016", key: "character")), StringComparison.Ordinal);
        Assert.Contains("lies outside the object_type remap range [0x1000, 0x1300)", Error(Remap(0x80003004, "[0x1016, 0x2025]")), StringComparison.Ordinal);
        Assert.Contains("'kept' is not valid for test = \"eq\"", Error("""

            [[quirk]]
            at = 0x80003004
            key = "character"
            flag = "f"
            test = "eq"
            vanilla_id = 4
            kept = "no"
            """), StringComparison.Ordinal);
        Assert.Contains("'kept' is empty", Error(Remap(0x80003004, "0x1016", "kept = \"\"")), StringComparison.Ordinal);
    }

    [Fact]
    public void LaysOutOneHalfwordTablePerKeyAndKeepsTheCensusLines()
    {
        var manifest = Manifest(Remap(0x80003004, "0x1016") + Remap(0x80003008, "0x1010") + Remap(0x80004000, "0x1000", "kept = \"a sound number\""));
        var words = TablesLayout.Build(manifest).Words;
        var table = Assert.Single(words.RemapTables);
        Assert.Equal("object_type", table.Key);
        Assert.Equal(0x10000u, table.Entries);
        Assert.Equal(table.Address + 0x20000u, words.End);
        Assert.Equal(2, words.RewrittenQuirks.Count(static quirk => quirk.Test == QuirkTest.Remap));
        var kept = Assert.Single(words.Kept, static row => row.Kind == "quirk");
        Assert.Equal(0x80004000u, kept.At);
        Assert.Equal("remap census: a sound number", kept.Reason);
        // No rewritten remap row: no table.
        Assert.Empty(TablesLayout.Build(Manifest(Remap(0x80004000, "0x1000", "kept = \"x\""))).Words.RemapTables);
    }

    [Fact]
    public void ProvesTheRowsAndRefusesAMismatch()
    {
        var (code, tree, subi) = ApplyItemEffectShape();
        var span = $"span = [0x{tree:X8}, 0x{subi + 4:X8}]";
        var good = Check(code, Remap(tree, "[0x1016, 0x1019, 0x1010, 0x1010]", span));
        var row = good.Rows.Single(static row => row.Kind == "quirk");
        Assert.True(row.Ok, string.Join("; ", row.Problems));
        Assert.Contains($"r29: {tree:X8} cmpwi 0x1016", row.Evidence, StringComparison.Ordinal);
        Assert.Contains($"{subi:X8} subi 0x1010", row.Evidence, StringComparison.Ordinal);
        Assert.Contains("rewritten: 4 instruction(s) read base_of(r29)", row.Evidence, StringComparison.Ordinal);
        Assert.Empty(good.Problems);
        Assert.Equal(4, good.Rewrites!.RemapCovered);

        var wrong = Check(code, Remap(tree, "[0x1016, 0x1010, 0x1019, 0x1010]", span));
        Assert.Contains("not vanilla_id [0x1016, 0x1010, 0x1019, 0x1010]", wrong.Rows.Single(static row => row.Kind == "quirk").Problems.Single(), StringComparison.Ordinal);
        // A row at an instruction that is no compare or subi of the range.
        var notOne = Check(code, Remap(tree - 4, "0x1016"));
        Assert.Contains("is not a compare or subi of an id in the object_type remap range", notOne.Rows.Single(static row => row.Kind == "quirk").Problems[0], StringComparison.Ordinal);
    }

    [Fact]
    public void ASubiMustFeedACmplwi()
    {
        var program = new Guest();
        var f = program.Function(W(Addi(0, 3, -0x1006)), W(Li(4, 0)), W(Cmplwi(0, 0, 0x1E)), W(Blr()));
        var result = Check(program.Build(), Remap(f, "0x1006"));
        Assert.Contains($"the subi at {f:X8} does not feed a cmplwi r0", result.Rows.Single(static row => row.Kind == "quirk").Problems.Single(), StringComparison.Ordinal);
    }

    [Fact]
    public void TheCensusFailsATestNoRowCovers()
    {
        var program = new Guest();
        var covered = program.Function(W(Cmpwi(0, 3, 0x1022)), W(Blr()));
        var uncovered = program.Function(W(Cmpwi(0, 4, 0x1100)), W(Blr()));
        var kept = program.Function(W(Cmpwi(0, 5, 0x1284)), W(Blr()));
        // Not tests of the range: the low half of a lis address, an r13 offset, a compare with a stage or support type.
        program.Function(W(Lis(6, 0x8033)), W(Addi(6, 6, -0x1010)), W(Addi(7, 13, -0x1010)), W(Cmpwi(0, 3, 0x900)), W(Cmpwi(0, 3, 0x2025)), W(Blr()));
        var code = program.Build();
        var result = Check(code, Remap(covered, "0x1022") + Remap(kept, "0x1284", "kept = \"a sound number\""));
        var census = Assert.Single(result.Problems, static problem => problem.StartsWith("remap census:", StringComparison.Ordinal));
        Assert.Contains($"{uncovered:X8} (", census, StringComparison.Ordinal);
        Assert.Equal(2, result.Rewrites!.RemapCovered);
        // Without a remap row of the key the census does not run.
        Assert.DoesNotContain(Check(code, "").Problems, static problem => problem.StartsWith("remap census:", StringComparison.Ordinal));
    }

    // --- the rewrite --------------------------------------------------------

    /// <summary>Runs the straight-line IR of one rewritten instruction: registers in <paramref name="registers"/>, loads from
    /// <paramref name="memory"/> (big-endian bytes by address), the compare's left operand and the add's result returned.</summary>
    private static (long? CompareLeft, long? AddResult) Run(IReadOnlyList<IrInstruction> ir, Dictionary<string, uint> registers, Dictionary<uint, byte> memory)
    {
        long? compareLeft = null, addResult = null;
        uint Value(IrValue value) => value.Kind == "register" ? registers[value.RegisterName!] : unchecked((uint)value.Constant!.Value);
        foreach (var instruction in ir)
        {
            switch (instruction)
            {
                case IrComment:
                    break;
                case IrAssign assign:
                    registers[assign.Destination] = Value(assign.Value);
                    break;
                case IrBinary binary:
                    {
                        var (a, b) = (Value(binary.Left), Value(binary.Right));
                        registers[binary.Destination] = binary.Op switch
                        {
                            "add" => unchecked(a + b),
                            "and" => a & b,
                            "xor" => a ^ b,
                            "mul" => unchecked(a * b),
                            "shr" => a >> (int)b,
                            "shl" => a << (int)b,
                            var other => throw new InvalidOperationException($"op {other}")
                        };
                        if (binary.Op == "add" && binary.Destination == "r0")
                            addResult = registers["r0"];
                        break;
                    }
                case IrCall { Target: "PPC_Cntlzw" } call:
                    registers[call.Destination] = (uint)System.Numerics.BitOperations.LeadingZeroCount(Value(call.Arguments[0]));
                    break;
                case IrLoad load:
                    {
                        var at = unchecked(registers[load.Address.Base] + (uint)load.Address.Offset);
                        uint word = 0;
                        for (var i = 0; i < load.SizeBytes; i++)
                            word = (word << 8) | memory.GetValueOrDefault(at + (uint)i);
                        registers[load.Destination] = word;
                        break;
                    }
                case IrSetCrField compare:
                    compareLeft = Value(compare.Left);
                    break;
                default:
                    throw new InvalidOperationException($"instruction {instruction.Kind}");
            }
        }
        return (compareLeft, addResult);
    }

    [Fact]
    public void TheRewriteReadsTheBaseOrTheIdItself()
    {
        var (code, tree, subi) = ApplyItemEffectShape();
        var manifest = Manifest(Remap(tree, "[0x1016, 0x1019, 0x1010, 0x1010]", $"span = [0x{tree:X8}, 0x{subi + 4:X8}]"));
        var layout = TablesLayout.Build(manifest);
        var relocation = TableRelocation.Build(manifest, layout, GuestFoldIndex.Build(code), code);
        var table = layout.Words.RemapTable("object_type")!;
        Assert.Equal(4, relocation.CodeRewriteCount(TableCodeForm.Remap));
        var compare = relocation.Plan!.Rewrites.Single(rewrite => rewrite.Address == tree);
        var add = relocation.Plan.Rewrites.Single(rewrite => rewrite.Address == subi);
        Assert.Equal("r29", compare.Register);
        Assert.Equal(TableSyntheticKind.Remap, compare.Synthetic!.Kind);

        // Guest memory: the table holds 0x1301 -> 0x1013 (a based tonic), 0x1016 -> 0x1016 (identity written), the rest 0.
        var memory = new Dictionary<uint, byte>
        {
            [table.Address + 2 * 0x1301] = 0x10, [table.Address + 2 * 0x1301 + 1] = 0x13,
            [table.Address + 2 * 0x1016] = 0x10, [table.Address + 2 * 0x1016 + 1] = 0x16
        };
        IReadOnlyList<IrInstruction> compareIr = [new IrSetCrField(0, IrValue.Register("r29"), IrValue.Imm(0x1016), false)];
        IReadOnlyList<IrInstruction> addIr = [new IrBinary("r0", IrValue.Register("r29"), IrValue.Imm(-0x1010), "add")];
        foreach (var (id, expected) in new (uint Id, uint Base)[] { (0x1301, 0x1013), (0x1016, 0x1016), (0x1011, 0x1011), (0, 0), (0xFFFF, 0xFFFF),
                     (0x11301, 0x11301), (0xFFFFFFFF, 0xFFFFFFFF) })
        {
            var left = Run(TableCodePlan.Apply(tree, compareIr, compare), new Dictionary<string, uint> { ["r29"] = id }, memory).CompareLeft;
            Assert.Equal(expected, (uint)left!.Value);
            var sum = Run(TableCodePlan.Apply(subi, addIr, add), new Dictionary<string, uint> { ["r29"] = id }, memory).AddResult;
            Assert.Equal(unchecked(expected - 0x1010u), (uint)sum!.Value);
        }

        // The translated function: each rewritten instruction names the table, the vanilla build does not.
        var options = TranslationOptions.Default with
        {
            AllowUnsupportedInstructions = true,
            KnownFunctionEntryPoints = code.FunctionStarts.ToHashSet(),
            EnableLeafInlining = false,
            TableRelocation = relocation
        };
        var cxx = new FunctionTranslator(code.Image).Translate(tree - 4, options).CxxCode;
        Assert.Contains($"// tables: remap object_type.base (0x{tree:X8}) r29 -> base_of(r29) (remap table 0x{table.Address:X8}, 0x10000 halfwords)", cxx, StringComparison.Ordinal);
        Assert.Equal(4, cxx.Split("-> base_of(r29)").Length - 1);
        var vanilla = new FunctionTranslator(code.Image).Translate(tree - 4, options with { TableRelocation = null }).CxxCode;
        Assert.DoesNotContain("base_of", vanilla, StringComparison.Ordinal);
    }
}
