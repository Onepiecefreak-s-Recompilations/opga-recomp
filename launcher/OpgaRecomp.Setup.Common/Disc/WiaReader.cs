using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;

namespace OpgaRecomp.Setup.Common.Disc;

/// <summary>
/// WIA and RVZ (Dolphin) images of GameCube discs; ported from nod <c>nod/src/io/wia.rs</c> <c>BlockReaderWIA</c>. Format
/// reference: Dolphin <c>docs/WiaAndRvz.md</c>. A GameCube disc is raw data groups only. Compression: none, bzip2, LZMA,
/// LZMA2 and (RVZ) Zstandard, as in nod; WIA's "purge" is refused like nod refuses it.
/// </summary>
internal sealed class WiaReader : IBlockReader
{
    private const int FileHeaderSize = 0x48;
    private const int DiscStructSize = 0xDC;
    private const int DiscHeadSize = 0x80;
    private const uint CompressedBit = 1u << 31;

    private enum Compression { None = 0, Purge = 1, Bzip2 = 2, Lzma = 3, Lzma2 = 4, Zstandard = 5 }

    private readonly record struct RawData(ulong Offset, ulong Size, uint GroupIndex, uint NumGroups)
    {
        public ulong StartOffset => Offset / BlockReader.SectorSize * BlockReader.SectorSize;
        public uint StartSector => (uint)(StartOffset / BlockReader.SectorSize);
        public ulong EndOffset => Offset + Size;
        public uint EndSector => (uint)((EndOffset + BlockReader.SectorSize - 1) / BlockReader.SectorSize);
        public bool ContainsSector(uint sector) => sector >= StartSector && sector < EndSector;
    }

    private readonly record struct Group(uint DataOffset, uint DataSize, bool IsCompressed, uint RvzPackedSize);

    private readonly record struct GroupInfo(uint Index, uint Sector, uint NumSectors, uint Size, ulong DiscOffset);

    private readonly SplitFile _file;
    private readonly bool _rvz;
    private readonly Compression _compression;
    private readonly byte[] _compressionData;
    private readonly uint _chunkSize;
    private readonly byte[] _discHead;
    private readonly long _isoFileSize;
    private readonly RawData[] _rawData;
    private readonly Group[] _groups;

    public WiaReader(SplitFile file, bool rvz)
    {
        _file = file;
        _rvz = rvz;
        var header = new byte[FileHeaderSize];
        file.ReadExactly(0, header);
        var version = BinaryPrimitives.ReadUInt32BigEndian(header.AsSpan(4));
        var versionCompatible = BinaryPrimitives.ReadUInt32BigEndian(header.AsSpan(8));
        var ownVersion = rvz ? 0x01000000u : 0x01000000u;
        var readCompatible = rvz ? 0x00030000u : 0x00080000u;
        if (ownVersion < versionCompatible || readCompatible > version)
            throw Format($"Unsupported WIA/RVZ version: {version:X}");
        VerifyHash(header.AsSpan(0, FileHeaderSize - 20), header.AsSpan(FileHeaderSize - 20));
        if (versionCompatible < 0x30000) throw Format($"WIA/RVZ version {versionCompatible:X} is not supported");
        var discSize = (int)BinaryPrimitives.ReadUInt32BigEndian(header.AsSpan(0xC));
        _isoFileSize = (long)BinaryPrimitives.ReadUInt64BigEndian(header.AsSpan(0x24));

        // The WIADisc struct (shorter in old versions: missing bytes are zero).
        var discBytes = new byte[Math.Max(discSize, DiscStructSize)];
        file.ReadExactly(FileHeaderSize, discBytes.AsSpan(0, discSize));
        VerifyHash(discBytes.AsSpan(0, discSize), header.AsSpan(0x10, 20));
        var disc = discBytes.AsSpan();
        var discType = BinaryPrimitives.ReadUInt32BigEndian(disc);
        if (discType != 1) throw new InvalidDataException("This file is not a GameCube disc image.");
        var compression = BinaryPrimitives.ReadUInt32BigEndian(disc[4..]);
        if (compression > 5) throw Format($"Invalid compression type {compression}");
        _compression = (Compression)compression;
        _chunkSize = BinaryPrimitives.ReadUInt32BigEndian(disc[0xC..]);
        if (rvz)
        {
            if (_chunkSize < BlockReader.SectorSize || !uint.IsPow2(_chunkSize))
                throw Format($"Invalid RVZ chunk size: {_chunkSize:X}");
        }
        else if (_chunkSize < 0x200000 || _chunkSize % 0x200000 != 0)
        {
            throw Format($"Invalid WIA chunk size: {_chunkSize:X}");
        }
        _discHead = disc.Slice(0x10, DiscHeadSize).ToArray();
        var numRawData = (int)BinaryPrimitives.ReadUInt32BigEndian(disc[0xB4..]);
        var rawDataOffset = (long)BinaryPrimitives.ReadUInt64BigEndian(disc[0xB8..]);
        var rawDataSize = (int)BinaryPrimitives.ReadUInt32BigEndian(disc[0xC0..]);
        var numGroups = (int)BinaryPrimitives.ReadUInt32BigEndian(disc[0xC4..]);
        var groupOffset = (long)BinaryPrimitives.ReadUInt64BigEndian(disc[0xC8..]);
        var groupSize = (int)BinaryPrimitives.ReadUInt32BigEndian(disc[0xD0..]);
        var compressionDataLength = Math.Min(disc[0xD4], (byte)7);
        _compressionData = disc.Slice(0xD5, compressionDataLength).ToArray();
        if (_compression == Compression.Purge) throw Format($"Unsupported WIA/RVZ compression: {_compression}");

        // Raw data and group tables (compressed).
        var raw = ReadCompressedTable(rawDataOffset, rawDataSize, numRawData * 0x18);
        _rawData = new RawData[numRawData];
        for (var i = 0; i < numRawData; i++)
        {
            var entry = raw.AsSpan(i * 0x18);
            _rawData[i] = new RawData(BinaryPrimitives.ReadUInt64BigEndian(entry), BinaryPrimitives.ReadUInt64BigEndian(entry[8..]),
                BinaryPrimitives.ReadUInt32BigEndian(entry[16..]), BinaryPrimitives.ReadUInt32BigEndian(entry[20..]));
            var isLast = i == numRawData - 1;
            if (_rawData[i].StartOffset % BlockReader.SectorSize != 0 ||
                (!isLast && _rawData[i].EndOffset % BlockReader.SectorSize != 0))
                throw Format($"WIA/RVZ raw data {i} not aligned to sector: {_rawData[i].StartOffset:X}..{_rawData[i].EndOffset:X}");
        }
        var groupEntrySize = rvz ? 12 : 8;
        var groups = ReadCompressedTable(groupOffset, groupSize, numGroups * groupEntrySize);
        _groups = new Group[numGroups];
        for (var i = 0; i < numGroups; i++)
        {
            var entry = groups.AsSpan(i * groupEntrySize);
            var offset = BinaryPrimitives.ReadUInt32BigEndian(entry);
            var size = BinaryPrimitives.ReadUInt32BigEndian(entry[4..]);
            _groups[i] = rvz
                ? new Group(offset, size & ~CompressedBit, (size & CompressedBit) != 0, BinaryPrimitives.ReadUInt32BigEndian(entry[8..]))
                : new Group(offset, size, true, 0);
        }
    }

    public int BlockSize => (int)_chunkSize;
    public long? DiscSize => _isoFileSize;

    private static InvalidDataException Format(string reason) => new("disc format error: " + reason);

    private static void VerifyHash(ReadOnlySpan<byte> data, ReadOnlySpan<byte> expected)
    {
        Span<byte> hash = stackalloc byte[20];
        SHA1.HashData(data, hash);
        if (!hash.SequenceEqual(expected))
            throw Format($"WIA/RVZ hash mismatch: {Convert.ToHexStringLower(hash)}, expected {Convert.ToHexStringLower(expected)}");
    }

    private byte[] ReadCompressedTable(long offset, int compressedSize, int size)
    {
        var compressed = new byte[compressedSize];
        _file.ReadExactly(offset, compressed);
        var output = new byte[size];
        var written = Decompress(compressed, compressedSize, output);
        if (written != size) throw Format($"WIA/RVZ table is {written} bytes, expected {size}");
        return output;
    }

    private int Decompress(byte[] input, int inputLength, byte[] output)
    {
        switch (_compression)
        {
            case Compression.None:
                if (inputLength > output.Length)
                    throw new InvalidDataException($"Decompressed data too large: {inputLength} > {output.Length}");
                input.AsSpan(0, inputLength).CopyTo(output);
                return inputLength;
            case Compression.Bzip2:
                return Bzip2Decoder.Decode(input, inputLength, output);
            case Compression.Lzma:
                return LzmaBufferDecoder.DecodeLzma(_compressionData, input, inputLength, output);
            case Compression.Lzma2:
                return LzmaBufferDecoder.DecodeLzma2(_compressionData, input, inputLength, output);
            case Compression.Zstandard:
                if (!ZstandardDecoder.TryDecompress(input.AsSpan(0, inputLength), output, out var written))
                    throw new InvalidDataException("Zstandard decompression failed");
                return written;
            default:
                throw Format($"Unsupported WIA/RVZ compression: {_compression}");
        }
    }

    private GroupInfo? FindGroupForSector(uint sector)
    {
        var sectorsPerChunk = _chunkSize / BlockReader.SectorSize;
        foreach (var rd in _rawData)
        {
            if (!rd.ContainsSector(sector)) continue;
            var index = rd.GroupIndex + (sector - rd.StartSector) / sectorsPerChunk;
            var rel = index - rd.GroupIndex;
            var start = rd.StartSector + rel * sectorsPerChunk;
            var size = (uint)Math.Min(rd.EndOffset - (ulong)start * BlockReader.SectorSize, _chunkSize);
            var numSectors = (size + BlockReader.SectorSize - 1) / BlockReader.SectorSize;
            return new GroupInfo(index, start, numSectors, size, (ulong)start * BlockReader.SectorSize);
        }
        return null;
    }

    public Block ReadBlock(byte[] output, uint sector)
    {
        if (FindGroupForSector(sector) is not { } info) return new Block(sector, 1, BlockKind.None);
        if (info.Size > output.Length)
            throw new InvalidDataException($"Output buffer too small for WIA/RVZ group data: {output.Length} < {info.Size}");
        if (info.Index >= _groups.Length)
            throw new InvalidDataException($"Couldn't find WIA/RVZ group index {info.Index}");
        var group = _groups[info.Index];
        if (group.DataSize == 0)
        {
            // All zeroes (nod BlockKind::Zero); returned as data so sector 0 still gets the stored disc head.
            output.AsSpan(0, (int)(info.NumSectors * BlockReader.SectorSize)).Clear();
            if (info.Sector == 0) _discHead.CopyTo(output, 0);
            return new Block(info.Sector, info.NumSectors, BlockKind.Raw);
        }

        var groupData = new byte[group.DataSize];
        _file.ReadExactly((long)group.DataOffset * 4, groupData);
        var data = groupData;
        var dataStart = 0;
        var dataEnd = groupData.Length;
        if (group.IsCompressed)
        {
            var maxSize = (int)_chunkSize;
            if (_compression == Compression.Zstandard &&
                ZstandardDecoder.TryGetMaxDecompressedLength(groupData, out var contentSize) &&
                contentSize > 0 && contentSize <= int.MaxValue)
            {
                maxSize = (int)contentSize;
            }
            data = new byte[maxSize];
            dataEnd = Decompress(groupData, groupData.Length, data);
        }

        if (group.RvzPackedSize > 0)
        {
            dataStart = RvzUnpack(data, dataStart, dataEnd, output, info);
        }
        else
        {
            if (dataEnd - dataStart != info.Size)
                throw new InvalidDataException(
                    $"WIA/RVZ group {info.Index} data size mismatch: {dataEnd - dataStart} != {info.Size}");
            data.AsSpan(dataStart, (int)info.Size).CopyTo(output);
            dataStart += (int)info.Size;
        }
        if (dataStart != dataEnd) throw new InvalidDataException("Failed to consume all group data");

        // The tail of a partial last sector is not stored.
        var filled = info.NumSectors * BlockReader.SectorSize;
        if (filled > info.Size) output.AsSpan((int)info.Size, (int)(filled - info.Size)).Clear();
        if (info.Sector == 0) _discHead.CopyTo(output, 0);
        return new Block(info.Sector, info.NumSectors, BlockKind.Raw);
    }

    /// <summary>RVZ packing: u32 sizes, real data as is or (top bit set) junk regenerated from a 68-byte seed.</summary>
    private static int RvzUnpack(byte[] data, int position, int end, byte[] output, GroupInfo info)
    {
        var read = 0;
        LaggedFibonacci? lfg = null;
        while (end - position >= 4)
        {
            var size = BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(position));
            position += 4;
            var remain = output.Length - read;
            if ((size & CompressedBit) != 0)
            {
                size &= ~CompressedBit;
                if (size > remain) throw new InvalidDataException($"RVZ packed junk size too large: {size} > {remain}");
                if (end - position < LaggedFibonacci.SeedSizeBytes) throw new InvalidDataException("Filling LFG seed");
                lfg ??= new LaggedFibonacci();
                lfg.InitWithSeed(data.AsSpan(position, LaggedFibonacci.SeedSizeBytes));
                position += LaggedFibonacci.SeedSizeBytes;
                lfg.Skip((int)((info.DiscOffset + (ulong)read) % BlockReader.SectorSize));
                lfg.Fill(output.AsSpan(read, (int)size));
            }
            else
            {
                if (size > remain) throw new InvalidDataException($"RVZ packed data size too large: {size} > {remain}");
                if (end - position < size) throw new InvalidDataException("RVZ packed data is cut off");
                data.AsSpan(position, (int)size).CopyTo(output.AsSpan(read));
                position += (int)size;
            }
            read += (int)size;
        }
        if (read != info.Size) throw new InvalidDataException($"RVZ packed data size mismatch: {read} != {info.Size}");
        return position;
    }

    public void Dispose() => _file.Dispose();
}
