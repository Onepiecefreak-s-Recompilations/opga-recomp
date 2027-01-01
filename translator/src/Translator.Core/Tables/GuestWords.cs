using System.Numerics;

namespace Translator.Core.Tables;

/// <summary>
/// The raw-word view of the Gekko instructions that <c>check-tables</c> proves rows on: compares, immediates, branches
/// and the condition-register fields each instruction reads and writes. Only the forms the checks need are named; every
/// other instruction is still classified by which GPRs and CR fields it may write, so a proof never runs over an
/// instruction it does not understand.
/// </summary>
public readonly record struct GuestWord(uint Address, uint Raw)
{
    public int Op => (int)(Raw >> 26);
    public int D => (int)((Raw >> 21) & 31);
    public int A => (int)((Raw >> 16) & 31);
    public int B => (int)((Raw >> 11) & 31);
    public short Simm => unchecked((short)(Raw & 0xFFFF));
    public ushort Uimm => (ushort)(Raw & 0xFFFF);
    public bool Rc => (Raw & 1) != 0;
    public int Xo10 => (int)((Raw >> 1) & 0x3FF);
    public int Xo9 => (int)((Raw >> 1) & 0x1FF);
    public int Crf => D >> 2;
    public int Sh => B;
    public int Mb => (int)((Raw >> 6) & 31);
    public int Me => (int)((Raw >> 1) & 31);
    public int Spr => ((int)(Raw >> 16) & 31) | (((int)(Raw >> 11) & 31) << 5);
    public bool Lk => (Raw & 1) != 0;

    /// <summary><c>cmpwi</c> (signed) or <c>cmplwi</c> (unsigned) of <see cref="A"/> with an immediate.</summary>
    public bool IsCompareImmediate => (Op is 10 or 11) && (D & 1) == 0;
    public bool IsSignedCompare => Op == 11 || Op == 31 && Xo10 == 0;
    /// <summary><c>cmpw</c> / <c>cmplw</c> of two registers.</summary>
    public bool IsCompareRegister => Op == 31 && Xo10 is 0 or 32 && (D & 1) == 0;
    public long CompareImmediate => Op == 11 ? Simm : Uimm;

    public bool IsLi => Op == 14 && A == 0;
    public bool IsAddi => Op == 14 && A != 0;
    public bool IsLis => Op == 15 && A == 0;
    public bool IsMtctr => Op == 31 && Xo10 == 467 && Spr == 9;
    public bool IsSubfic => Op == 8;
    /// <summary><c>slw rA, rS, rB</c>: rS = <see cref="D"/>, shift register <see cref="B"/>, result <see cref="A"/>.</summary>
    public bool IsSlw => Op == 31 && Xo10 == 24;

    public bool IsBranch => Op == 18;
    public bool IsConditionalBranch => Op == 16;
    public bool IsBranchToRegister => Op == 19 && Xo10 is 16 or 528;
    public bool IsCall => (Op is 16 or 18 && Lk) || (IsBranchToRegister && Lk);

    /// <summary>BO of a <c>bc</c> / <c>bclr</c> / <c>bcctr</c>: tests the condition bit when bit 0x10 is clear.</summary>
    public int Bo => D;
    public int Bi => A;
    public bool TestsCondition => (Op == 16 || IsBranchToRegister) && (Bo & 0x10) == 0;
    public bool DecrementsCtr => (Op == 16 || IsBranchToRegister) && (Bo & 0x04) == 0;
    public bool BranchAlways => (Op == 16 || IsBranchToRegister) && (Bo & 0x14) == 0x14;

    public uint BranchTarget
    {
        get
        {
            if (Op == 18)
            {
                var li = (int)(Raw & 0x03FFFFFC);
                if ((li & 0x02000000) != 0)
                    li -= 0x04000000;
                return (Raw & 2) != 0 ? (uint)li : unchecked(Address + (uint)li);
            }
            var bd = (int)(Raw & 0xFFFC);
            if ((bd & 0x8000) != 0)
                bd -= 0x10000;
            return (Raw & 2) != 0 ? (uint)bd : unchecked(Address + (uint)bd);
        }
    }

    /// <summary>The CR fields (bit 0 = cr0) this instruction reads.</summary>
    public int CrReads
    {
        get
        {
            if (TestsCondition)
                return 1 << (Bi >> 2);
            if (Op == 19)
            {
                if (Xo10 == 0)
                    return 1 << ((int)(Raw >> 18) & 7); // mcrf
                if (IsCrLogical)
                    return (1 << (A >> 2)) | (1 << (B >> 2));
            }
            if (Op == 31 && Xo10 == 19)
                return 0xFF; // mfcr
            return 0;
        }
    }

    public bool IsCrLogical => Op == 19 && Xo10 is 33 or 129 or 193 or 225 or 257 or 289 or 417 or 449;

    /// <summary>The CR fields this instruction writes completely.</summary>
    public int CrWritesWhole
    {
        get
        {
            switch (Op)
            {
                case 10 or 11:
                    return 1 << Crf;
                case 13 or 28 or 29:
                    return 1;
                case 20 or 21 or 23:
                    return Rc ? 1 : 0;
                case 19 when Xo10 == 0:
                    return 1 << Crf;
                case 31:
                    if (Xo10 is 0 or 32 or 512)
                        return 1 << Crf;
                    if (Xo10 == 144)
                    {
                        var crm = (int)((Raw >> 12) & 0xFF);
                        var fields = 0;
                        for (var bit = 0; bit < 8; bit++)
                        {
                            if ((crm & (0x80 >> bit)) != 0)
                                fields |= 1 << bit;
                        }
                        return fields;
                    }
                    return Rc ? 1 : 0;
                case 63 when Xo10 is 0 or 32 or 64:
                    return 1 << Crf;
                case 4 when Xo10 is 0 or 32 or 64 or 96:
                    return 1 << Crf;
                case 59 or 63 or 4:
                    return Rc ? 2 : 0;
                default:
                    return 0;
            }
        }
    }

    /// <summary>The CR fields this instruction changes in part (a CR logical operation on one bit).</summary>
    public int CrWritesPart => IsCrLogical ? 1 << (D >> 2) : 0;

    /// <summary>
    /// The GPRs this instruction may write, as a bit mask (bit n = rn); <see cref="uint.MaxValue"/> when the form is not
    /// classified (the caller then forgets every register).
    /// </summary>
    public uint GprWrites
    {
        get
        {
            uint Bit(int register) => 1u << register;
            switch (Op)
            {
                case 7 or 8 or 12 or 13 or 14 or 15:
                    return Bit(D);
                case 20 or 21 or 23 or 24 or 25 or 26 or 27 or 28 or 29:
                    return Bit(A);
                case 32 or 34 or 40 or 42:
                    return Bit(D);
                case 33 or 35 or 41 or 43:
                    return Bit(D) | Bit(A);
                case 46:
                    return uint.MaxValue << D; // lmw
                case 36 or 38 or 44 or 47 or 48 or 50 or 52 or 54 or 56 or 60:
                    return 0;
                case 37 or 39 or 45 or 49 or 51 or 53 or 55 or 57 or 61:
                    return Bit(A);
                case 10 or 11 or 16 or 18 or 19 or 3 or 17 or 59 or 63:
                    return 0;
                case 4:
                    return ((Raw >> 1) & 0x3F) is 38 or 39 ? Bit(A) : 0; // psq_lux / psq_stux update rA; ps_* write FPRs
                case 31:
                    return Op31Writes(Bit);
                default:
                    return uint.MaxValue;
            }
        }
    }

    private uint Op31Writes(Func<int, uint> bit)
    {
        switch (Xo10)
        {
            case 23 or 87 or 279 or 343 or 20 or 534 or 790 or 339 or 371 or 19 or 83 or 595 or 659:
                return bit(D);
            case 55 or 119 or 311 or 375:
                return bit(D) | bit(A);
            case 183 or 247 or 439 or 695 or 759 or 567 or 631:
                return bit(A);
            case 151 or 215 or 407 or 663 or 727 or 150 or 662 or 918 or 983 or 535 or 599:
                return 0;
            case 28 or 60 or 124 or 284 or 316 or 412 or 444 or 476 or 24 or 536 or 792 or 824 or 26 or 922 or 954:
                return bit(A);
            case 0 or 32 or 512 or 144 or 467 or 146 or 210 or 242 or 4 or 86 or 54 or 470 or 1014 or 982 or 598 or 854 or 278 or 246 or 306 or 566 or 370:
                return 0;
        }
        return Xo9 is 266 or 10 or 138 or 234 or 202 or 40 or 8 or 136 or 232 or 200 or 104 or 235 or 75 or 11 or 491 or 459
            ? bit(D)
            : uint.MaxValue;
    }

    public override string ToString() => $"{Address:X8} {Raw:X8}";
}

/// <summary>Reads guest words for the proofs.</summary>
internal static class GuestWords
{
    public static GuestWord? At(GuestCode code, uint address) =>
        code.TryReadWord(address, out var raw) ? new GuestWord(address, raw) : null;

    /// <summary>A short disassembly for evidence and problem lines (the translator's decoder).</summary>
    public static string Disassemble(GuestCode code, uint address)
    {
        if (!code.TryReadWord(address, out var raw))
            return "?";
        try
        {
            var instruction = Disassembly.PpcDecoder.Decode(address, raw);
            return $"{instruction.Mnemonic} {instruction.OperandText}".Trim();
        }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or NotSupportedException)
        {
            return $".word 0x{raw:X8}";
        }
    }

    /// <summary>
    /// The value <paramref name="register"/> holds before <paramref name="address"/> when the straight-line code before it
    /// sets it with <c>li</c> (searched back up to <paramref name="limit"/> instructions, stopping at a branch or branch
    /// target is not attempted: the search stops at any branch instruction).
    /// </summary>
    public static (uint Address, long Value)? LiBefore(GuestCode code, uint address, int register, int limit = 16)
    {
        for (var step = 1; step <= limit; step++)
        {
            var at = address - (uint)(4 * step);
            if (At(code, at) is not { } word)
                return null;
            if (word.IsBranch || word.IsConditionalBranch || word.IsBranchToRegister)
                return null;
            if ((word.GprWrites & (1u << register)) == 0)
                continue;
            return word.IsLi && word.D == register ? (at, word.Simm) : null;
        }
        return null;
    }

    /// <summary>The bits a <c>rlwinm rA, rS, 0, MB, ME</c> keeps.</summary>
    public static uint RotateMask(int mb, int me)
    {
        var start = 0xFFFFFFFFu >> mb;
        var end = me == 31 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> (me + 1));
        return mb <= me ? start & end : start | end;
    }

    public static int PopCount(uint value) => BitOperations.PopCount(value);
}
