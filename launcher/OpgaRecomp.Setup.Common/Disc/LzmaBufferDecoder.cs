using System.Buffers.Binary;

namespace OpgaRecomp.Setup.Common.Disc;

/// <summary>
/// Buffer-to-buffer LZMA and LZMA2 decoding for WIA groups, which are compressed one group at a time (nod
/// <c>nod/src/util/compress.rs</c> <c>lzma_api</c>: liblzma raw decoders with the 7-Zip-style properties of the WIA
/// header). The output buffer is the dictionary, so unlike the payload's streaming <see cref="XzDecoderStream"/> no
/// window is kept. LZMA (WIA compression 3) runs to its end marker; LZMA2 (4) to its end chunk.
/// </summary>
internal sealed class LzmaBufferDecoder
{
    private const int NumStates = 12;
    private const int PosStatesMax = 1 << 4;
    private const int EndPosModelIndex = 14;
    private const int NumFullDistances = 128;
    private const int AlignBits = 4;
    private const int MatchMinLength = 2;

    private int _lc, _lp, _pb;
    private ushort[] _literal = [];
    private readonly ushort[] _isMatch = new ushort[NumStates * PosStatesMax];
    private readonly ushort[] _isRep = new ushort[NumStates];
    private readonly ushort[] _isRepG0 = new ushort[NumStates];
    private readonly ushort[] _isRepG1 = new ushort[NumStates];
    private readonly ushort[] _isRepG2 = new ushort[NumStates];
    private readonly ushort[] _isRep0Long = new ushort[NumStates * PosStatesMax];
    private readonly ushort[] _posSlot = new ushort[4 * 64];
    private readonly ushort[] _posSpecial = new ushort[NumFullDistances - EndPosModelIndex + 1];
    private readonly ushort[] _align = new ushort[1 << AlignBits];
    private readonly ushort[][] _length = NewLengthCoder();
    private readonly ushort[][] _repLength = NewLengthCoder();
    private int _state;
    private uint _rep0, _rep1, _rep2, _rep3;

    private byte[] _out = [];
    private int _outPosition;
    private int _dictionaryStart;
    private uint _dictionarySize;

    private byte[] _in = [];
    private int _inPosition;
    private int _inEnd;
    private uint _range;
    private uint _code;

    private static InvalidDataException Corrupt(string reason) => new($"disc format error: LZMA data is corrupt ({reason})");

    /// <summary>Decodes raw LZMA (5 property bytes: lc/lp/pb, dictionary size LE) up to its end marker.</summary>
    public static int DecodeLzma(ReadOnlySpan<byte> properties, byte[] input, int inputLength, byte[] output)
    {
        if (properties.Length != 5) throw Corrupt($"{properties.Length} property bytes instead of 5");
        var decoder = new LzmaBufferDecoder { _out = output, _dictionarySize = BinaryPrimitives.ReadUInt32LittleEndian(properties[1..]) };
        decoder.SetProperties(properties[0]);
        decoder.ResetState();
        decoder.StartRange(input, 0, inputLength);
        if (!decoder.Decode(output.Length, allowEndMarker: true)) throw Corrupt("the output ends before the end marker");
        return decoder._outPosition;
    }

    /// <summary>Decodes raw LZMA2 (one dictionary-size property byte) up to its end chunk.</summary>
    public static int DecodeLzma2(ReadOnlySpan<byte> properties, byte[] input, int inputLength, byte[] output)
    {
        if (properties.Length != 1 || properties[0] > 40) throw Corrupt("invalid LZMA2 properties");
        var p = properties[0];
        var decoder = new LzmaBufferDecoder
        {
            _out = output,
            _dictionarySize = p == 40 ? uint.MaxValue : (uint)(2 | (p & 1)) << (p / 2 + 11),
        };
        var position = 0;
        var needDictionaryReset = true;
        var needProperties = true;
        while (true)
        {
            if (position >= inputLength) throw Corrupt("LZMA2 data ends without its end chunk");
            var control = input[position++];
            if (control == 0x00) return decoder._outPosition;
            if (position + 2 > inputLength) throw Corrupt("an LZMA2 chunk header is cut off");
            if (control is 0x01 or 0x02)
            {
                if (control == 0x01) { decoder._dictionaryStart = decoder._outPosition; needDictionaryReset = false; needProperties = true; }
                else if (needDictionaryReset) throw Corrupt("the first LZMA2 chunk does not reset the dictionary");
                var size = ((input[position] << 8) | input[position + 1]) + 1;
                position += 2;
                if (position + size > inputLength || decoder._outPosition + size > output.Length)
                    throw Corrupt("an uncompressed LZMA2 chunk does not fit");
                input.AsSpan(position, size).CopyTo(output.AsSpan(decoder._outPosition));
                decoder._outPosition += size;
                position += size;
                continue;
            }
            if (control < 0x80) throw Corrupt($"LZMA2 control byte 0x{control:X2} is invalid");
            if (position + 4 > inputLength) throw Corrupt("an LZMA2 chunk header is cut off");
            var unpacked = ((control & 0x1F) << 16) + ((input[position] << 8) | input[position + 1]) + 1;
            var packed = ((input[position + 2] << 8) | input[position + 3]) + 1;
            position += 4;
            var reset = (control >> 5) & 0x03;
            if (reset == 3) { decoder._dictionaryStart = decoder._outPosition; needDictionaryReset = false; }
            else if (needDictionaryReset) throw Corrupt("the first LZMA2 chunk does not reset the dictionary");
            if (reset >= 2)
            {
                if (position >= inputLength) throw Corrupt("an LZMA2 chunk header is cut off");
                decoder.SetProperties(input[position++]);
                if (decoder._lc + decoder._lp > 4) throw Corrupt("LZMA2 literal properties exceed lc + lp = 4");
                needProperties = false;
            }
            else if (needProperties) throw Corrupt("an LZMA2 chunk needs properties that were never set");
            if (reset >= 1) decoder.ResetState();
            if (position + packed > inputLength || decoder._outPosition + unpacked > output.Length)
                throw Corrupt("an LZMA2 chunk does not fit");
            decoder.StartRange(input, position, position + packed);
            decoder.Decode(decoder._outPosition + unpacked, allowEndMarker: false);
            if (decoder._inPosition != decoder._inEnd || decoder._code != 0)
                throw Corrupt("an LZMA2 chunk's size does not match its data");
            position += packed;
        }
    }

    private void SetProperties(int properties)
    {
        if (properties >= 9 * 5 * 5) throw Corrupt("the LZMA properties byte is invalid");
        _lc = properties % 9;
        properties /= 9;
        _lp = properties % 5;
        _pb = properties / 5;
        var literalSize = 0x300 << (_lc + _lp);
        if (_literal.Length != literalSize) _literal = new ushort[literalSize];
    }

    private void ResetState()
    {
        Array.Fill(_literal, (ushort)1024);
        Array.Fill(_isMatch, (ushort)1024);
        Array.Fill(_isRep, (ushort)1024);
        Array.Fill(_isRepG0, (ushort)1024);
        Array.Fill(_isRepG1, (ushort)1024);
        Array.Fill(_isRepG2, (ushort)1024);
        Array.Fill(_isRep0Long, (ushort)1024);
        Array.Fill(_posSlot, (ushort)1024);
        Array.Fill(_posSpecial, (ushort)1024);
        Array.Fill(_align, (ushort)1024);
        foreach (var table in _length) Array.Fill(table, (ushort)1024);
        foreach (var table in _repLength) Array.Fill(table, (ushort)1024);
        _state = 0;
        _rep0 = _rep1 = _rep2 = _rep3 = 0;
    }

    private void StartRange(byte[] input, int start, int end)
    {
        if (end - start < 5 || input[start] != 0) throw Corrupt("invalid range coder start");
        _in = input;
        _code = BinaryPrimitives.ReadUInt32BigEndian(input.AsSpan(start + 1));
        _range = 0xFFFFFFFF;
        _inPosition = start + 5;
        _inEnd = end;
    }

    /// <summary>Decodes until <paramref name="target"/> output bytes; true when an end marker stopped it first.</summary>
    private bool Decode(int target, bool allowEndMarker)
    {
        var pbMask = (1 << _pb) - 1;
        var lpMask = (1 << _lp) - 1;
        var output = _out;
        while (true)
        {
            if (_outPosition >= target)
            {
                if (!allowEndMarker) return false;
                // Raw LZMA must still end with its marker: one more match symbol decoding to distance 0xFFFFFFFF.
                if (!TryDecodeEndMarker(pbMask)) throw Corrupt("the output buffer is full before the end marker");
                return true;
            }
            var dictionaryPosition = _outPosition - _dictionaryStart;
            var posState = dictionaryPosition & pbMask;
            if (DecodeBit(_isMatch, (_state << 4) + posState) == 0)
            {
                var previous = dictionaryPosition == 0 ? 0 : output[_outPosition - 1];
                var probabilities = 0x300 * (((dictionaryPosition & lpMask) << _lc) + (previous >> (8 - _lc)));
                var symbol = 1;
                if (_state < 7)
                {
                    while (symbol < 0x100) symbol = (symbol << 1) | DecodeBit(_literal, probabilities + symbol);
                }
                else
                {
                    int matchByte = output[_outPosition - 1 - (int)_rep0];
                    while (symbol < 0x100)
                    {
                        var matchBit = (matchByte >> 7) & 1;
                        matchByte <<= 1;
                        var bit = DecodeBit(_literal, probabilities + 0x100 + (matchBit << 8) + symbol);
                        symbol = (symbol << 1) | bit;
                        if (matchBit != bit)
                        {
                            while (symbol < 0x100) symbol = (symbol << 1) | DecodeBit(_literal, probabilities + symbol);
                            break;
                        }
                    }
                }
                output[_outPosition++] = (byte)symbol;
                _state = _state < 4 ? 0 : _state < 10 ? _state - 3 : _state - 6;
                continue;
            }

            int length;
            if (DecodeBit(_isRep, _state) == 1)
            {
                if (dictionaryPosition == 0) throw Corrupt("a repeat before any data");
                if (DecodeBit(_isRepG0, _state) == 0)
                {
                    if (DecodeBit(_isRep0Long, (_state << 4) + posState) == 0)
                    {
                        if (_rep0 >= dictionaryPosition) throw Corrupt("a repeat before the start of the dictionary");
                        _state = _state < 7 ? 9 : 11;
                        output[_outPosition] = output[_outPosition - 1 - (int)_rep0];
                        _outPosition++;
                        continue;
                    }
                }
                else
                {
                    uint distance;
                    if (DecodeBit(_isRepG1, _state) == 0) distance = _rep1;
                    else
                    {
                        if (DecodeBit(_isRepG2, _state) == 0) distance = _rep2;
                        else { distance = _rep3; _rep3 = _rep2; }
                        _rep2 = _rep1;
                    }
                    _rep1 = _rep0;
                    _rep0 = distance;
                }
                length = DecodeLength(_repLength, posState);
                _state = _state < 7 ? 8 : 11;
            }
            else
            {
                _rep3 = _rep2;
                _rep2 = _rep1;
                _rep1 = _rep0;
                length = DecodeLength(_length, posState);
                _state = _state < 7 ? 7 : 10;
                _rep0 = DecodeDistance(length);
                if (_rep0 == 0xFFFFFFFF)
                {
                    if (!allowEndMarker) throw Corrupt("an LZMA2 chunk contains an end marker");
                    return true;
                }
            }

            length += MatchMinLength;
            if (_rep0 >= dictionaryPosition || _rep0 >= _dictionarySize) throw Corrupt("a match before the start of the dictionary");
            if (_outPosition + length > target) throw Corrupt("a match runs past the end of the output");
            var source = _outPosition - 1 - (int)_rep0;
            for (var i = 0; i < length; i++) output[_outPosition + i] = output[source + i];
            _outPosition += length;
        }
    }

    private bool TryDecodeEndMarker(int pbMask)
    {
        var posState = (_outPosition - _dictionaryStart) & pbMask;
        if (DecodeBit(_isMatch, (_state << 4) + posState) == 0) return false;
        if (DecodeBit(_isRep, _state) == 1) return false;
        var length = DecodeLength(_length, posState);
        return DecodeDistance(length) == 0xFFFFFFFF;
    }

    private uint DecodeDistance(int length)
    {
        var lengthState = length < 4 ? length : 3;
        var slot = BitTree(_posSlot, lengthState << 6, 6);
        if (slot < 4) return (uint)slot;
        var directBits = (slot >> 1) - 1;
        var distance = (uint)((2 | (slot & 1)) << directBits);
        if (slot < EndPosModelIndex) return distance + ReverseBitTree(_posSpecial, (int)distance - slot - 1, directBits);
        distance += DirectBits(directBits - AlignBits) << AlignBits;
        return distance + ReverseBitTree(_align, 0, AlignBits);
    }

    private static ushort[][] NewLengthCoder() =>
        [new ushort[2], new ushort[PosStatesMax << 3], new ushort[PosStatesMax << 3], new ushort[256]];

    private int DecodeLength(ushort[][] coder, int posState)
    {
        if (DecodeBit(coder[0], 0) == 0) return BitTree(coder[1], posState << 3, 3);
        if (DecodeBit(coder[0], 1) == 0) return 8 + BitTree(coder[2], posState << 3, 3);
        return 16 + BitTree(coder[3], 0, 8);
    }

    private int DecodeBit(ushort[] probabilities, int index)
    {
        uint probability = probabilities[index];
        var bound = (_range >> 11) * probability;
        int bit;
        if (_code < bound)
        {
            _range = bound;
            probabilities[index] = (ushort)(probability + ((2048 - probability) >> 5));
            bit = 0;
        }
        else
        {
            _range -= bound;
            _code -= bound;
            probabilities[index] = (ushort)(probability - (probability >> 5));
            bit = 1;
        }
        if (_range < (1u << 24))
        {
            _range <<= 8;
            _code = (_code << 8) | NextInput();
        }
        return bit;
    }

    private uint DirectBits(int count)
    {
        uint result = 0;
        for (; count > 0; count--)
        {
            _range >>= 1;
            var t = (_code - _range) >> 31;
            _code -= _range & (t - 1);
            result = (result << 1) | (1 - t);
            if (_range < (1u << 24))
            {
                _range <<= 8;
                _code = (_code << 8) | NextInput();
            }
        }
        return result;
    }

    private int BitTree(ushort[] probabilities, int offset, int bits)
    {
        var m = 1;
        for (var i = 0; i < bits; i++) m = (m << 1) | DecodeBit(probabilities, offset + m);
        return m - (1 << bits);
    }

    private uint ReverseBitTree(ushort[] probabilities, int offset, int bits)
    {
        var m = 1;
        uint symbol = 0;
        for (var i = 0; i < bits; i++)
        {
            var bit = DecodeBit(probabilities, offset + m);
            m = (m << 1) | bit;
            symbol |= (uint)bit << i;
        }
        return symbol;
    }

    private uint NextInput()
    {
        if (_inPosition >= _inEnd) throw Corrupt("the data reads past its end");
        return _in[_inPosition++];
    }
}
