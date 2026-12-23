using System.Buffers.Binary;
using System.IO.Compression;
using OpgaRecomp.Setup.Common.Disc;

namespace OpgaRecomp.Setup.Windows;

/// <summary>
/// Self-tests of the setup's disc reader (Common/Disc) without game data: a small GameCube disc is built in memory
/// (header, bi2, apploader, main.dol, a file table with a directory) and extracted from ISO, CISO, GCZ and TGC, which must
/// give the same tree.
/// </summary>
internal static class DiscSelfTests
{
    private const int Sector = 0x8000;
    private const int DolOffset = 0x2800, FstOffset = 0x3000, FirstOffset = 0x4000, SecondOffset = 0x1A004;
    private const int DiscSize = 4 * Sector;

    public static void TestJunkGenerator()
    {
        // A seed counting up from 1; the bytes come from an independent implementation of the published generator (lags
        // 521 and 32, output from bits 24, 18, 8 and 0). RVZ stores junk as such a seed.
        var seed = new byte[17 * 4];
        for (var i = 0; i < 17; i++) BinaryPrimitives.WriteUInt32BigEndian(seed.AsSpan(i * 4), (uint)(i + 1) * 0x01234567);
        var junk = new LaggedFibonacci();
        junk.InitWithSeed(seed);
        junk.Skip(3000); // past one full state
        var bytes = new byte[16];
        junk.Fill(bytes);
        if (Convert.ToHexStringLower(bytes) != "82af8e637c36ca5a5a8eff5e8fce9369")
            throw new Exception($"The junk generator produced {Convert.ToHexStringLower(bytes)}.");
    }

    public static void TestSyntheticDisc()
    {
        var (disc, expected) = BuildDisc();
        var root = Path.Combine(Path.GetTempPath(), "opga-disc-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            foreach (var (name, bytes) in new[]
                     {
                         ("disc.iso", disc), ("disc.ciso", ToCiso(disc)), ("disc.gcz", ToGcz(disc, Sector)), ("disc.tgc", ToTgc(disc)),
                     })
            {
                var image = Path.Combine(root, name);
                File.WriteAllBytes(image, bytes);
                var info = DiscImage.ReadInfo(image);
                if (info is not { GameId: "GTSTAF", Revision: 1, DiscNumber: 0, Title: "SELF TEST DISC" })
                    throw new Exception($"{name}: the disc header read back as {info}.");
                var output = Path.Combine(root, name + ".out");
                DiscImage.Extract(image, output);
                foreach (var (relative, content) in expected)
                {
                    var path = Path.Combine(output, relative);
                    if (!File.Exists(path)) throw new Exception($"{name}: {relative} was not extracted.");
                    if (!File.ReadAllBytes(path).AsSpan().SequenceEqual(content))
                        throw new Exception($"{name}: {relative} differs from the disc.");
                }
                var count = Directory.GetFiles(output, "*", SearchOption.AllDirectories).Length;
                if (count != expected.Count) throw new Exception($"{name}: {count} files extracted, expected {expected.Count}.");
            }

            // Not a GameCube disc, a cut-off image and a file name that leaves files/ are refused.
            var other = (byte[])disc.Clone();
            other.AsSpan(0x1C, 4).Clear();
            var climbing = (byte[])disc.Clone();
            "../ab"u8.CopyTo(climbing.AsSpan(FstOffset + 4 * 12 + 1));
            foreach (var (name, bytes) in new[] { ("other.iso", other), ("cut.iso", disc[..(3 * Sector)]), ("climbing.iso", climbing) })
            {
                var image = Path.Combine(root, name);
                File.WriteAllBytes(image, bytes);
                try
                {
                    DiscImage.Extract(image, Path.Combine(root, name + ".out"));
                }
                catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException)
                {
                    continue;
                }
                throw new Exception($"{name} was accepted.");
            }
        }
        finally
        {
            Directory.Delete(root, recursive: true);
        }
    }

    private static void Node(byte[] fst, int index, byte kind, int nameOffset, uint offset, uint length)
    {
        BinaryPrimitives.WriteUInt32BigEndian(fst.AsSpan(index * 12), (uint)(kind << 24 | nameOffset));
        BinaryPrimitives.WriteUInt32BigEndian(fst.AsSpan(index * 12 + 4), offset);
        BinaryPrimitives.WriteUInt32BigEndian(fst.AsSpan(index * 12 + 8), length);
    }

    private static (byte[] Disc, Dictionary<string, byte[]> Expected) BuildDisc()
    {
        var random = new Random(1234);
        byte[] Bytes(int length) { var b = new byte[length]; random.NextBytes(b); return b; }
        var disc = new byte[DiscSize];

        var boot = disc.AsSpan(0, 0x440);
        "GTSTAF"u8.CopyTo(boot);
        boot[7] = 1;
        BinaryPrimitives.WriteUInt32BigEndian(boot[0x1C..], 0xC2339F3D);
        "SELF TEST DISC"u8.CopyTo(boot[0x20..]);
        var bi2 = Bytes(0x2000);
        bi2.CopyTo(disc, 0x440);
        var apploader = Bytes(0x20 + 0x180);
        BinaryPrimitives.WriteUInt32BigEndian(apploader.AsSpan(0x14), 0x100);
        BinaryPrimitives.WriteUInt32BigEndian(apploader.AsSpan(0x18), 0x80);
        apploader.CopyTo(disc, 0x2440);
        var dol = Bytes(0x100 + 0x400);
        dol.AsSpan(0, 0x100).Clear();
        BinaryPrimitives.WriteUInt32BigEndian(dol.AsSpan(0), 0x100); // text0 offset
        BinaryPrimitives.WriteUInt32BigEndian(dol.AsSpan(0x90), 0x400); // text0 size
        dol.CopyTo(disc, DolOffset);
        var first = Bytes(0x15001); // crosses sectors, odd length
        var second = Bytes(0x300);
        first.CopyTo(disc, FirstOffset);
        second.CopyTo(disc, SecondOffset);

        // Nodes: root, "a.bin", "sub/", "sub/b.bin".
        var names = "\0a.bin\0sub\0b.bin\0"u8;
        var fst = new byte[4 * 12 + names.Length];
        Node(fst, 0, 1, 0, 0, 4);
        Node(fst, 1, 0, 1, FirstOffset, (uint)first.Length);
        Node(fst, 2, 1, 7, 0, 4);
        Node(fst, 3, 0, 11, SecondOffset, (uint)second.Length);
        names.CopyTo(fst.AsSpan(4 * 12));
        fst.CopyTo(disc, FstOffset);
        BinaryPrimitives.WriteUInt32BigEndian(boot[0x420..], DolOffset);
        BinaryPrimitives.WriteUInt32BigEndian(boot[0x424..], FstOffset);
        BinaryPrimitives.WriteUInt32BigEndian(boot[0x428..], (uint)fst.Length);

        return (disc, new Dictionary<string, byte[]>
        {
            [Path.Combine("sys", "boot.bin")] = boot.ToArray(),
            [Path.Combine("sys", "bi2.bin")] = bi2,
            [Path.Combine("sys", "apploader.img")] = apploader,
            [Path.Combine("sys", "fst.bin")] = fst,
            [Path.Combine("sys", "main.dol")] = dol,
            [Path.Combine("files", "a.bin")] = first,
            [Path.Combine("files", "sub", "b.bin")] = second,
        });
    }

    /// <summary>
    /// The same disc as a TGC: the disc up to main.dol, main.dol, the file table and the files, one after the other in an
    /// order of their own.
    /// </summary>
    private static byte[] ToTgc(byte[] disc)
    {
        const int start = Sector, dolSize = 0x500;
        var fstSize = BinaryPrimitives.ReadInt32BigEndian(disc.AsSpan(0x428));
        const int fst = start + DolOffset + 0x40;
        var dol = fst + fstSize;
        var files = dol + dolSize;
        var tgc = new byte[files + disc.Length - FirstOffset];
        disc.AsSpan(0, DolOffset).CopyTo(tgc.AsSpan(start));
        disc.AsSpan(FstOffset, fstSize).CopyTo(tgc.AsSpan(fst));
        disc.AsSpan(DolOffset, dolSize).CopyTo(tgc.AsSpan(dol));
        disc.AsSpan(FirstOffset).CopyTo(tgc.AsSpan(files));
        void Word(int offset, int value) => BinaryPrimitives.WriteInt32BigEndian(tgc.AsSpan(offset), value);
        BinaryPrimitives.WriteUInt32BigEndian(tgc, 0xAE0F38A2);
        Word(0x08, start);
        Word(0x0C, DolOffset);
        Word(0x10, fst);
        Word(0x14, fstSize);
        Word(0x18, fstSize);
        Word(0x1C, dol);
        Word(0x20, dolSize);
        Word(0x24, files);
        Word(0x28, disc.Length - FirstOffset);
        Word(0x34, FirstOffset);
        return tgc;
    }

    private static byte[] ToCiso(byte[] disc)
    {
        var header = new byte[Sector];
        "CISO"u8.CopyTo(header);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(4), Sector);
        var blocks = new List<byte>(header);
        for (var b = 0; b < disc.Length / Sector; b++)
        {
            var block = disc.AsSpan(b * Sector, Sector);
            if (!block.ContainsAnyExcept((byte)0)) continue; // absent blocks read as zeroes
            header[8 + b] = 1;
            blocks.AddRange(block.ToArray());
        }
        var result = blocks.ToArray();
        header.CopyTo(result, 0);
        return result;
    }

    /// <summary>GCZ with <paramref name="blockSize"/>-byte blocks.</summary>
    private static byte[] ToGcz(byte[] disc, int blockSize)
    {
        var count = (disc.Length + blockSize - 1) / blockSize;
        var data = new MemoryStream();
        var pointers = new ulong[count];
        var hashes = new uint[count];
        for (var b = 0; b < count; b++)
        {
            var block = new byte[blockSize];
            disc.AsSpan(b * blockSize, Math.Min(blockSize, disc.Length - b * blockSize)).CopyTo(block);
            var compressed = new MemoryStream();
            using (var zlib = new ZLibStream(compressed, CompressionLevel.Fastest, leaveOpen: true)) zlib.Write(block);
            // Odd blocks are stored as they are, flagged by the top bit of their pointer.
            var stored = b % 2 == 1 || compressed.Length >= blockSize ? block : compressed.ToArray();
            pointers[b] = (ulong)data.Length | (ReferenceEquals(stored, block) ? 1UL << 63 : 0);
            hashes[b] = Adler32(stored);
            data.Write(stored);
        }
        var result = new byte[32 + count * 12 + data.Length];
        BinaryPrimitives.WriteUInt32LittleEndian(result, 0xB10BC001);
        BinaryPrimitives.WriteUInt32LittleEndian(result.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt64LittleEndian(result.AsSpan(8), (ulong)data.Length);
        BinaryPrimitives.WriteUInt64LittleEndian(result.AsSpan(16), (ulong)disc.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(result.AsSpan(24), (uint)blockSize);
        BinaryPrimitives.WriteUInt32LittleEndian(result.AsSpan(28), (uint)count);
        for (var b = 0; b < count; b++)
        {
            BinaryPrimitives.WriteUInt64LittleEndian(result.AsSpan(32 + b * 8), pointers[b]);
            BinaryPrimitives.WriteUInt32LittleEndian(result.AsSpan(32 + count * 8 + b * 4), hashes[b]);
        }
        data.ToArray().CopyTo(result, 32 + count * 12);
        return result;
    }

    private static uint Adler32(ReadOnlySpan<byte> data)
    {
        uint a = 1, b = 0;
        foreach (var value in data)
        {
            a = (a + value) % 65521;
            b = (b + a) % 65521;
        }
        return (b << 16) | a;
    }
}
