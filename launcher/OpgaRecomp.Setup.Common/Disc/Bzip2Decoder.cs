namespace OpgaRecomp.Setup.Common.Disc;

/// <summary>
/// Buffer-to-buffer bzip2 decoding for WIA groups (WIA compression 2; nod <c>nod/src/util/compress.rs</c>
/// <c>bzip2_api</c> calls libbzip2's one-shot decompressor). Implements the bzip2 1.0 format: Huffman-coded MTF/RLE2
/// symbols, the inverse Burrows-Wheeler transform and the final RLE1 runs, with the block and stream CRCs checked.
/// Concatenated streams are decoded in turn; randomized blocks (written only by bzip2 0.9.0) are refused.
/// </summary>
internal static class Bzip2Decoder
{
    private const int MaxGroups = 6;
    private const int GroupSize = 50;
    private const int MaxAlphaSize = 258;
    private const int MaxCodeLength = 20;
    private const int MaxSelectors = 18002;

    private static readonly uint[] CrcTable = BuildCrcTable();

    private static InvalidDataException Corrupt(string reason) => new($"disc format error: bzip2 data is corrupt ({reason})");

    public static int Decode(byte[] input, int inputLength, byte[] output)
    {
        var bits = new BitReader(input, inputLength);
        var written = 0;
        uint[]? tt = null;
        do
        {
            if (bits.Read(8) != 'B' || bits.Read(8) != 'Z' || bits.Read(8) != 'h') throw Corrupt("no BZh signature");
            var level = (int)bits.Read(8) - '0';
            if (level is < 1 or > 9) throw Corrupt("invalid block size");
            var blockSizeMax = level * 100000;
            if (tt is null || tt.Length < blockSizeMax) tt = new uint[blockSizeMax];
            uint combinedCrc = 0;
            while (true)
            {
                var magic = ((ulong)bits.Read(24) << 24) | bits.Read(24);
                if (magic == 0x177245385090)
                {
                    var storedCombined = bits.Read(32);
                    if (storedCombined != combinedCrc) throw Corrupt("the stream CRC does not match");
                    bits.AlignToByte();
                    break;
                }
                if (magic != 0x314159265359) throw Corrupt("bad block signature");
                var blockCrc = bits.Read(32);
                var start = written;
                written = DecodeBlock(ref bits, tt, blockSizeMax, output, written);
                var crc = Crc(output.AsSpan(start, written - start));
                if (crc != blockCrc) throw Corrupt("a block CRC does not match");
                combinedCrc = ((combinedCrc << 1) | (combinedCrc >> 31)) ^ blockCrc;
            }
        } while (bits.BytesRemaining >= 4 && input[bits.BytePosition] == 'B');
        return written;
    }

    private static int DecodeBlock(ref BitReader bits, uint[] tt, int blockSizeMax, byte[] output, int written)
    {
        if (bits.Read(1) != 0) throw Corrupt("randomized blocks are not supported");
        var origPtr = (int)bits.Read(24);

        // Symbol map: which byte values occur.
        Span<byte> seqToUnseq = stackalloc byte[256];
        var inUse = 0;
        var inUse16 = bits.Read(16);
        for (var i = 0; i < 16; i++)
        {
            if ((inUse16 & (0x8000u >> i)) == 0) continue;
            var row = bits.Read(16);
            for (var j = 0; j < 16; j++)
                if ((row & (0x8000u >> j)) != 0) seqToUnseq[inUse++] = (byte)(i * 16 + j);
        }
        if (inUse == 0) throw Corrupt("a block uses no symbols");
        var alphaSize = inUse + 2;

        var groupCount = (int)bits.Read(3);
        if (groupCount is < 2 or > MaxGroups) throw Corrupt("invalid Huffman group count");
        var selectorCount = (int)bits.Read(15);
        if (selectorCount < 1) throw Corrupt("no selectors");
        var selectors = new byte[Math.Min(selectorCount, MaxSelectors)];
        Span<byte> mtfGroups = stackalloc byte[MaxGroups];
        for (var i = 0; i < groupCount; i++) mtfGroups[i] = (byte)i;
        for (var i = 0; i < selectorCount; i++)
        {
            var j = 0;
            while (bits.Read(1) == 1)
                if (++j >= groupCount) throw Corrupt("invalid selector");
            var value = mtfGroups[j];
            for (; j > 0; j--) mtfGroups[j] = mtfGroups[j - 1];
            mtfGroups[0] = value;
            if (i < MaxSelectors) selectors[i] = value;
        }

        // Code lengths and decode tables per group.
        var limit = new int[MaxGroups][];
        var bases = new int[MaxGroups][];
        var perm = new int[MaxGroups][];
        var minLengths = new int[MaxGroups];
        Span<byte> lengths = stackalloc byte[MaxAlphaSize];
        for (var g = 0; g < groupCount; g++)
        {
            var current = (int)bits.Read(5);
            for (var i = 0; i < alphaSize; i++)
            {
                while (true)
                {
                    if (current is < 1 or > MaxCodeLength) throw Corrupt("invalid code length");
                    if (bits.Read(1) == 0) break;
                    current += bits.Read(1) == 0 ? 1 : -1;
                }
                lengths[i] = (byte)current;
            }
            var minLength = 32;
            var maxLength = 0;
            for (var i = 0; i < alphaSize; i++)
            {
                minLength = Math.Min(minLength, lengths[i]);
                maxLength = Math.Max(maxLength, lengths[i]);
            }
            (limit[g], bases[g], perm[g]) = CreateDecodeTables(lengths[..alphaSize], minLength, maxLength);
            minLengths[g] = minLength;
        }

        // MTF / RLE2 symbols.
        Span<byte> mtf = stackalloc byte[256];
        for (var i = 0; i < 256; i++) mtf[i] = (byte)i;
        Span<int> counts = stackalloc int[256];
        counts.Clear();
        var endOfBlock = inUse + 1;
        var blockLength = 0;
        var selectorIndex = -1;
        var groupRemaining = 0;
        int[] currentLimit = [], currentBase = [], currentPerm = [];
        var currentMin = 0;
        int NextSymbol(ref BitReader reader)
        {
            if (groupRemaining == 0)
            {
                if (++selectorIndex >= selectors.Length) throw Corrupt("too few selectors");
                var group = selectors[selectorIndex];
                currentLimit = limit[group];
                currentBase = bases[group];
                currentPerm = perm[group];
                currentMin = minLengths[group];
                groupRemaining = GroupSize;
            }
            groupRemaining--;
            var length = currentMin;
            var code = (int)reader.Read(length);
            while (code > currentLimit[length])
            {
                if (++length > MaxCodeLength) throw Corrupt("invalid Huffman code");
                code = (code << 1) | (int)reader.Read(1);
            }
            var index = code - currentBase[length];
            if (index < 0 || index >= MaxAlphaSize) throw Corrupt("invalid Huffman code");
            return currentPerm[index];
        }

        var symbol = NextSymbol(ref bits);
        while (symbol != endOfBlock)
        {
            if (symbol <= 1)
            {
                var run = 0;
                var weight = 1;
                do
                {
                    run += symbol == 0 ? weight : weight * 2;
                    weight <<= 1;
                    if (run > blockSizeMax) throw Corrupt("a run is too long");
                    symbol = NextSymbol(ref bits);
                } while (symbol <= 1);
                var value = seqToUnseq[mtf[0]];
                counts[value] += run;
                if (blockLength + run > blockSizeMax) throw Corrupt("a block is too long");
                for (var i = 0; i < run; i++) tt[blockLength++] = value;
                continue;
            }
            var position = symbol - 1;
            if (position >= inUse) throw Corrupt("invalid MTF index");
            var front = mtf[position];
            for (var i = position; i > 0; i--) mtf[i] = mtf[i - 1];
            mtf[0] = front;
            var b = seqToUnseq[front];
            counts[b]++;
            if (blockLength >= blockSizeMax) throw Corrupt("a block is too long");
            tt[blockLength++] = b;
            symbol = NextSymbol(ref bits);
        }
        if (origPtr >= blockLength) throw Corrupt("the BWT origin is out of range");

        // Inverse BWT.
        Span<int> cumulative = stackalloc int[256];
        var sum = 0;
        for (var i = 0; i < 256; i++) { cumulative[i] = sum; sum += counts[i]; }
        for (var i = 0; i < blockLength; i++)
        {
            var b = (int)(tt[i] & 0xFF);
            tt[cumulative[b]++] |= (uint)i << 8;
        }

        // Undo the initial RLE1: four equal bytes are followed by a repeat count.
        var pos = tt[origPtr] >> 8;
        var last = -1;
        var runLength = 0;
        for (var k = 0; k < blockLength; k++)
        {
            pos = tt[pos];
            var b = (int)(pos & 0xFF);
            pos >>= 8;
            if (runLength == 4)
            {
                if (written + b > output.Length) throw Corrupt("the output buffer is too small");
                output.AsSpan(written, b).Fill((byte)last);
                written += b;
                runLength = 0;
                continue;
            }
            if (written >= output.Length) throw Corrupt("the output buffer is too small");
            output[written++] = (byte)b;
            if (b == last) runLength++;
            else { last = b; runLength = 1; }
        }
        return written;
    }

    /// <summary>Canonical Huffman tables as libbzip2's BZ2_hbCreateDecodeTables builds them.</summary>
    private static (int[] Limit, int[] Base, int[] Perm) CreateDecodeTables(ReadOnlySpan<byte> lengths, int minLength, int maxLength)
    {
        var perm = new int[MaxAlphaSize];
        var limit = new int[MaxCodeLength + 2];
        var bases = new int[MaxCodeLength + 2];
        var p = 0;
        for (var i = minLength; i <= maxLength; i++)
            for (var j = 0; j < lengths.Length; j++)
                if (lengths[j] == i) perm[p++] = j;
        foreach (var length in lengths) bases[length + 1]++;
        for (var i = 1; i < bases.Length; i++) bases[i] += bases[i - 1];
        var vector = 0;
        for (var i = minLength; i <= maxLength; i++)
        {
            vector += bases[i + 1] - bases[i];
            limit[i] = vector - 1;
            vector <<= 1;
        }
        for (var i = minLength + 1; i <= maxLength; i++) bases[i] = ((limit[i - 1] + 1) << 1) - bases[i];
        for (var i = maxLength + 1; i < limit.Length; i++) limit[i] = int.MaxValue;
        return (limit, bases, perm);
    }

    private static uint Crc(ReadOnlySpan<byte> data)
    {
        var crc = 0xFFFFFFFFu;
        foreach (var b in data) crc = (crc << 8) ^ CrcTable[(crc >> 24) ^ b];
        return ~crc;
    }

    private static uint[] BuildCrcTable()
    {
        var table = new uint[256];
        for (uint i = 0; i < 256; i++)
        {
            var c = i << 24;
            for (var k = 0; k < 8; k++) c = (c & 0x80000000) != 0 ? (c << 1) ^ 0x04C11DB7 : c << 1;
            table[i] = c;
        }
        return table;
    }

    /// <summary>Most-significant-bit-first reader over the compressed bytes.</summary>
    private struct BitReader(byte[] data, int length)
    {
        private ulong _buffer;
        private int _count;
        private int _position;

        public readonly int BytePosition => _position - _count / 8;
        public readonly int BytesRemaining => length - BytePosition;

        public uint Read(int bits)
        {
            while (_count < bits)
            {
                if (_position >= length) throw Corrupt("the data ends early");
                _buffer = (_buffer << 8) | data[_position++];
                _count += 8;
            }
            _count -= bits;
            return (uint)((_buffer >> _count) & ((1UL << bits) - 1));
        }

        public void AlignToByte() => _count -= _count % 8;
    }
}
