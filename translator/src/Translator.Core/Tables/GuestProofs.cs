using System.Numerics;
using Translator.Core.Loading;

namespace Translator.Core.Tables;

/// <summary>
/// A concrete Gekko interpreter over the integer instructions a compare-and-branch span or an arithmetic test uses
/// (docs/mod-system-phase4.md G9: the translator proves each quirk by running its span for every id 0-0xFF). Registers
/// and CR fields are known or unknown; an instruction the interpreter does not evaluate forgets every register and CR
/// field it may write, so a proof never depends on a value it did not compute.
/// </summary>
internal sealed class GuestMachine
{
    public const uint ReturnExit = 0xFFFFFFFFu;
    public const uint IndirectExit = 0xFFFFFFFEu;

    private readonly uint?[] _gpr = new uint?[32];
    private readonly int?[] _cr = new int?[8];

    public uint? this[int register]
    {
        get => _gpr[register];
        set => _gpr[register] = value;
    }

    public int? Cr(int field) => _cr[field];

    /// <summary>Whether the condition bit <paramref name="bi"/> is set; null when its field is unknown.</summary>
    public bool? ConditionBit(int bi) => _cr[bi >> 2] is { } field ? ((field >> (3 - (bi & 3))) & 1) != 0 : null;

    private static int CompareSigned(int left, int right) => left < right ? 8 : left > right ? 4 : 2;
    private static int CompareUnsigned(uint left, uint right) => left < right ? 8 : left > right ? 4 : 2;

    private void RecordCr0(uint? value) => _cr[0] = value is { } result ? CompareSigned((int)result, 0) : null;

    /// <summary>Executes one non-branch instruction; returns the GPR it set to a known value, or -1.</summary>
    public int Execute(GuestWord word)
    {
        uint? S(int register) => _gpr[register];
        int Set(int register, uint? value, bool record = false)
        {
            _gpr[register] = value;
            if (record)
                RecordCr0(value);
            return value is null ? -1 : register;
        }

        switch (word.Op)
        {
            case 14:
                return Set(word.D, word.A == 0 ? (uint?)(uint)(int)word.Simm : S(word.A) is { } a ? unchecked(a + (uint)(int)word.Simm) : null);
            case 15:
                return Set(word.D, word.A == 0 ? (uint?)(uint)(word.Simm << 16) : S(word.A) is { } a2 ? unchecked(a2 + (uint)(word.Simm << 16)) : null);
            case 12 or 13:
                return Set(word.D, S(word.A) is { } a3 ? unchecked(a3 + (uint)(int)word.Simm) : null, word.Op == 13);
            case 8:
                return Set(word.D, S(word.A) is { } a4 ? unchecked((uint)(int)word.Simm - a4) : null);
            case 7:
                return Set(word.D, S(word.A) is { } a5 ? unchecked((uint)((int)a5 * word.Simm)) : null);
            case 24:
                return Set(word.A, S(word.D) is { } s1 ? s1 | word.Uimm : null);
            case 25:
                return Set(word.A, S(word.D) is { } s2 ? s2 | ((uint)word.Uimm << 16) : null);
            case 26:
                return Set(word.A, S(word.D) is { } s3 ? s3 ^ word.Uimm : null);
            case 27:
                return Set(word.A, S(word.D) is { } s4 ? s4 ^ ((uint)word.Uimm << 16) : null);
            case 28:
                return Set(word.A, S(word.D) is { } s5 ? s5 & word.Uimm : null, record: true);
            case 29:
                return Set(word.A, S(word.D) is { } s6 ? s6 & ((uint)word.Uimm << 16) : null, record: true);
            case 21:
                return Set(word.A, S(word.D) is { } s7 ? BitOperations.RotateLeft(s7, word.Sh) & GuestWords.RotateMask(word.Mb, word.Me) : null, word.Rc);
            case 10 or 11:
                _cr[word.Crf] = S(word.A) is { } left
                    ? word.Op == 11 ? CompareSigned((int)left, word.Simm) : CompareUnsigned(left, word.Uimm)
                    : null;
                return -1;
            case 31:
                if (Execute31(word, S, out var register))
                    return register;
                break;
        }

        Forget(word);
        return -1;
    }

    private bool Execute31(GuestWord word, Func<int, uint?> s, out int register)
    {
        register = -1;
        uint? result;
        var destination = word.A;
        var rs = s(word.D);
        var rb = s(word.B);
        switch (word.Xo10)
        {
            case 0 or 32:
                _cr[word.Crf] = s(word.A) is { } left && rb is { } right
                    ? word.Xo10 == 0 ? CompareSigned((int)left, (int)right) : CompareUnsigned(left, right)
                    : null;
                return true;
            case 28: result = rs & rb; break;
            case 444: result = rs | rb; break;
            case 316: result = rs ^ rb; break;
            case 124: result = rs is { } n1 && rb is { } n2 ? ~(n1 | n2) : null; break;
            case 60: result = rs is { } c1 && rb is { } c2 ? c1 & ~c2 : null; break;
            case 24: result = rs is { } l1 && rb is { } l2 ? (l2 & 0x20) != 0 ? 0 : l1 << (int)(l2 & 31) : null; break;
            case 536: result = rs is { } r1 && rb is { } r2 ? (r2 & 0x20) != 0 ? 0 : r1 >> (int)(r2 & 31) : null; break;
            case 824: result = rs is { } a1 ? (uint)((int)a1 >> word.Sh) : null; break;
            case 26: result = rs is { } z ? (uint)BitOperations.LeadingZeroCount(z) : null; break;
            case 954: result = rs is { } b1 ? (uint)(sbyte)b1 : null; break;
            case 922: result = rs is { } h1 ? (uint)(short)h1 : null; break;
            default:
                destination = word.D;
                var ra = s(word.A);
                switch (word.Xo9)
                {
                    case 266: result = ra is { } x1 && rb is { } x2 ? unchecked(x1 + x2) : null; break;
                    case 40: result = ra is { } y1 && rb is { } y2 ? unchecked(y2 - y1) : null; break;
                    case 104: result = ra is { } w1 ? unchecked(0u - w1) : null; break;
                    case 235: result = ra is { } m1 && rb is { } m2 ? unchecked(m1 * m2) : null; break;
                    default: return false;
                }
                if ((word.Raw & 0x400) != 0)
                    return false; // OE forms write XER[OV]: not needed by any proof
                break;
        }
        _gpr[destination] = result;
        if (word.Rc)
            RecordCr0(result);
        register = result is null ? -1 : destination;
        return true;
    }

    /// <summary>What a call leaves: r0, r3-r12 and cr0, cr1, cr5-cr7 unknown.</summary>
    public void ForgetCall()
    {
        foreach (var register in new[] { 0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 })
            _gpr[register] = null;
        foreach (var field in new[] { 0, 1, 5, 6, 7 })
            _cr[field] = null;
    }

    private void Forget(GuestWord word)
    {
        var gprs = word.GprWrites;
        for (var register = 0; register < 32; register++)
        {
            if ((gprs & (1u << register)) != 0)
                _gpr[register] = null;
        }
        var fields = word.CrWritesWhole | word.CrWritesPart;
        for (var field = 0; field < 8; field++)
        {
            if ((fields & (1 << field)) != 0)
                _cr[field] = null;
        }
    }
}

/// <summary>The end of one simulated run: the exit address (or a refusal) and the registers each step set.</summary>
internal sealed record GuestRun(uint? Exit, string? Refusal, IReadOnlyList<(uint Address, int Register, uint Value)> Steps, GuestMachine Machine);

internal static class GuestProofs
{
    /// <summary>
    /// Runs from <paramref name="start"/> with <paramref name="idRegister"/> = <paramref name="id"/> while the program counter
    /// stays where <paramref name="inside"/> says; the first address outside is the exit. <paramref name="stopAfter"/> ends
    /// the run after a branch it accepts (the exit is then the branch's outcome). A call, a CTR branch or a branch on an
    /// unknown condition refuses the run.
    /// </summary>
    public static GuestRun Run(GuestCode code, uint start, int idRegister, uint id, Func<uint, bool> inside,
        Func<GuestWord, bool>? stopAfter = null, int maxSteps = 512, Func<GuestWord, bool>? stopBefore = null, uint? reloadCall = null)
    {
        var machine = new GuestMachine { [idRegister] = id };
        var steps = new List<(uint, int, uint)>();
        var pc = start;
        for (var step = 0; step < maxSteps; step++)
        {
            if (!inside(pc))
                return new GuestRun(pc, null, steps, machine);
            if (GuestWords.At(code, pc) is not { } word)
                return new GuestRun(null, $"no code at 0x{pc:X8}", steps, machine);
            if (stopBefore?.Invoke(word) == true)
                return new GuestRun(pc, null, steps, machine);
            if (word.IsCall && word.IsBranch && reloadCall == word.BranchTarget && idRegister == 3)
            {
                // The getter that produced the id before the span, called again (the support trees call
                // GetObjType 800C9260 once per compare): r3 is the id again, every other volatile register and field unknown.
                machine.ForgetCall();
                machine[3] = id;
                pc += 4;
                continue;
            }
            if (word.IsCall)
                return new GuestRun(null, $"a call at 0x{pc:X8} inside the span", steps, machine);
            if (word.IsConditionalBranch || word.IsBranchToRegister)
            {
                bool taken;
                if (word.BranchAlways)
                {
                    taken = true;
                }
                else
                {
                    if (word.DecrementsCtr)
                        return new GuestRun(null, $"a CTR branch at 0x{pc:X8} inside the span", steps, machine);
                    if (machine.ConditionBit(word.Bi) is not { } bit)
                        return new GuestRun(null, $"the branch at 0x{pc:X8} tests cr{word.Bi >> 2}, which the span does not set from the id", steps, machine);
                    taken = bit == (((word.Bo >> 3) & 1) != 0);
                }
                var next = !taken ? pc + 4 : word.IsConditionalBranch ? word.BranchTarget : word.Xo10 == 16 ? GuestMachine.ReturnExit : GuestMachine.IndirectExit;
                if (stopAfter?.Invoke(word) == true || next is GuestMachine.ReturnExit or GuestMachine.IndirectExit)
                    return new GuestRun(next, null, steps, machine);
                pc = next;
                continue;
            }
            if (word.IsBranch)
            {
                pc = word.BranchTarget;
                continue;
            }
            var register = machine.Execute(word);
            if (register >= 0)
                steps.Add((pc, register, machine[register]!.Value));
            pc += 4;
        }
        return new GuestRun(null, $"no exit after {maxSteps} steps", steps, machine);
    }

    /// <summary>
    /// Follows every path from the compare at <paramref name="at"/> inside <paramref name="function"/> while CR field
    /// <paramref name="field"/> still holds its result, and checks that every reader is a <c>beq</c> / <c>bne</c> (a
    /// conditional branch on the EQ bit, no CTR). A call ends a path for a volatile field (cr0, cr1, cr5-cr7).
    /// Returns the readers, or the refusal.
    /// </summary>
    public static (IReadOnlyList<uint> Readers, string? Refusal) EqualityReaders(GuestCode code, uint at, int field, AddressRange function)
    {
        var readers = new SortedSet<uint>();
        var visited = new HashSet<uint>();
        var pending = new Stack<uint>();
        pending.Push(at + 4);
        var volatileField = field is 0 or 1 or 5 or 6 or 7;
        while (pending.Count > 0)
        {
            var pc = pending.Pop();
            if (!function.Contains(pc) || !visited.Add(pc))
                continue;
            if (GuestWords.At(code, pc) is not { } word)
                continue;
            var fieldBit = 1 << field;
            if ((word.CrReads & fieldBit) != 0)
            {
                if (!(word.TestsCondition && (word.Bi & 3) == 2 && !word.DecrementsCtr))
                    return (readers.ToArray(), $"cr{field} of 0x{at:X8} is read at 0x{pc:X8} ({GuestWords.Disassemble(code, pc)}), not by a beq / bne");
                readers.Add(pc);
            }
            if ((word.CrWritesPart & fieldBit) != 0)
                return (readers.ToArray(), $"cr{field} of 0x{at:X8} is changed in part at 0x{pc:X8} ({GuestWords.Disassemble(code, pc)})");
            if ((word.CrWritesWhole & fieldBit) != 0)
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
        return readers.Count == 0
            ? (readers.ToArray(), $"cr{field} of 0x{at:X8} is never read by a branch")
            : (readers.ToArray(), null);
    }
}
