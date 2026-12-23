using System.Buffers.Binary;
using System.Text;

namespace OpgaRecomp.Setup.Common.Disc;

/// <summary>The disc header facts the setup checks a disc by.</summary>
/// <param name="GameId">Header bytes 0-5, e.g. GOQEAF.</param>
/// <param name="Title">The game title at 0x20.</param>
/// <param name="DiscNumber">Header byte 6.</param>
/// <param name="Revision">Header byte 7, the disc version.</param>
public sealed record DiscInfo(string GameId, string Title, int DiscNumber, int Revision);

/// <summary>
/// Reads the user's GameCube disc image in the setup itself: the parts of nod (encounter/nod v2.0.0-alpha.10, MIT OR
/// Apache-2.0) that the setup used through the bundled nodtool, ported to C#. Containers: ISO / GCM (also split), CISO,
/// GCZ, WIA, RVZ and TGC (<see cref="BlockReader.Open"/>). <see cref="Extract"/> writes the same tree as
/// <c>nodtool extract &lt;image&gt; &lt;dir&gt;</c>: <c>sys/</c> (boot.bin, bi2.bin, apploader.img, fst.bin, main.dol) and
/// <c>files/</c>.
/// </summary>
public static class DiscImage
{
    /// <summary>The disc header of an image.</summary>
    public static DiscInfo ReadInfo(string imagePath)
    {
        using var disc = DiscReader.Open(imagePath);
        return disc.Info;
    }

    /// <summary>
    /// Extracts a GameCube disc image into <paramref name="outputDirectory"/>. <paramref name="progress"/> receives
    /// (bytes written, total bytes).
    /// </summary>
    public static void Extract(string imagePath, string outputDirectory, Action<long, long>? progress = null,
        CancellationToken cancellationToken = default)
    {
        using var disc = DiscReader.Open(imagePath);
        disc.Extract(Path.GetFullPath(outputDirectory), progress, cancellationToken);
    }
}

internal sealed class DiscReader : IDisposable
{
    private const int SectorSize = BlockReader.SectorSize;
    private const int BootSize = 0x440;
    private const int Bi2Size = 0x2000;
    private const int DolHeaderSize = 0x100;
    private const int MaxFstSize = 0x1000000; // far above any GameCube disc's; it has to fit the console's 24 MiB

    private readonly IBlockReader _io;
    private byte[] _block;
    private Block _cached;
    private bool _hasCached;

    // Blocks read ahead on worker threads while files are extracted in disc order (nod's preloader does the same
    // with 4 threads): compressed containers then decompress in parallel. Plain ISO sectors are not worth it.
    private readonly List<(uint Sector, Task<(Block Block, byte[] Buffer)> Read)> _prefetch = [];
    private readonly List<Task> _retired = [];
    private readonly int _prefetchDepth;

    private DiscReader(IBlockReader io)
    {
        _io = io;
        _block = new byte[io.BlockSize];
        _prefetchDepth = io.BlockSize > SectorSize ? Math.Clamp(Environment.ProcessorCount - 1, 0, 4) : 0;
    }

    private byte[] Boot { get; } = new byte[BootSize];

    public DiscInfo Info => new(Encoding.ASCII.GetString(Boot, 0, 6), Text(Boot.AsSpan(0x20, 0x40)), Boot[6], Boot[7]);

    public static DiscReader Open(string path)
    {
        var io = BlockReader.Open(path);
        var reader = new DiscReader(io);
        try
        {
            reader.Read(0, reader.Boot);
            if (Word(reader.Boot, 0x1C) != BlockReader.GameCubeMagic)
                throw new InvalidDataException("This file is not a GameCube disc image.");
            return reader;
        }
        catch
        {
            reader.Dispose();
            throw;
        }
    }

    private static InvalidDataException Format(string reason) => new("disc format error: " + reason);

    private static uint Word(byte[] data, int offset) => BinaryPrimitives.ReadUInt32BigEndian(data.AsSpan(offset));

    /// <summary>A zero-terminated string; bytes outside ASCII become '?'.</summary>
    private static string Text(ReadOnlySpan<byte> bytes)
    {
        var end = bytes.IndexOf((byte)0);
        return Encoding.ASCII.GetString(end < 0 ? bytes : bytes[..end]);
    }

    private Block LoadBlock(uint sector)
    {
        if (_hasCached && _cached.Contains(sector)) return _cached;
        _hasCached = false;
        Block block;
        var index = _prefetch.FindIndex(p =>
            p.Sector == sector || (p.Read.IsCompletedSuccessfully && p.Read.Result.Block.Contains(sector)));
        if (index >= 0)
        {
            (block, var buffer) = _prefetch[index].Read.GetAwaiter().GetResult();
            _prefetch.RemoveAt(index);
            _block = buffer;
        }
        else
        {
            block = _io.ReadBlock(_block, sector);
        }
        if (block.Kind != BlockKind.None && !block.Contains(sector))
            throw new InvalidDataException($"Block read for sector {sector} returned sectors {block.Sector}+{block.Count}");
        _cached = block;
        _hasCached = true;
        Prefetch(block);
        return block;
    }

    /// <summary>Starts reads of the blocks after <paramref name="current"/>; drops read-ahead the reader left behind.</summary>
    private void Prefetch(Block current)
    {
        if (_prefetchDepth == 0 || current.Kind == BlockKind.None) return;
        var end = current.Sector + current.Count;
        var step = (uint)(_io.BlockSize / SectorSize);
        var horizon = end + step * (uint)_prefetchDepth * 2;
        _retired.RemoveAll(task => task.IsCompleted);
        foreach (var (sector, read) in _prefetch)
            if (sector < end || sector >= horizon) _retired.Add(read);
        _prefetch.RemoveAll(p => p.Sector < end || p.Sector >= horizon);
        for (var next = end; _prefetch.Count < _prefetchDepth; next += step)
        {
            if (_prefetch.Exists(p => p.Sector == next)) continue;
            var request = next;
            var io = _io;
            var buffer = new byte[io.BlockSize];
            _prefetch.Add((request, Task.Run(() => (io.ReadBlock(buffer, request), buffer))));
        }
    }

    /// <summary>Disc bytes from <paramref name="offset"/> on.</summary>
    private void Read(long offset, Span<byte> destination)
    {
        while (!destination.IsEmpty)
        {
            var sector = (uint)(offset / SectorSize);
            var inSector = (int)(offset % SectorSize);
            var length = Math.Min(destination.Length, SectorSize - inSector);
            var block = LoadBlock(sector);
            switch (block.Kind)
            {
                case BlockKind.None:
                    throw new EndOfStreamException($"The disc image ends before offset {offset:N0}.");
                case BlockKind.Zero:
                    destination[..length].Clear();
                    break;
                default:
                    _block.AsSpan((int)(sector - block.Sector) * SectorSize + inSector, length).CopyTo(destination);
                    break;
            }
            destination = destination[length..];
            offset += length;
        }
    }

    private byte[] ReadArray(long offset, long length, string what)
    {
        if (length is < 0 or > int.MaxValue) throw Format($"{what} has an unusable size");
        var data = new byte[length];
        Read(offset, data);
        return data;
    }

    public void Extract(string outputDirectory, Action<long, long>? progress, CancellationToken cancellationToken)
    {
        var bi2 = ReadArray(BootSize, Bi2Size, "bi2.bin");
        const int apploaderOffset = BootSize + Bi2Size;
        var apploaderHeader = ReadArray(apploaderOffset, 0x20, "the apploader header");
        var apploader = ReadArray(apploaderOffset, 0x20L + Word(apploaderHeader, 0x14) + Word(apploaderHeader, 0x18), "the apploader");
        long fstSize = Word(Boot, 0x428);
        if (fstSize is < 12 or > MaxFstSize) throw Format("the file table has an unusable size");
        var fst = ReadArray(Word(Boot, 0x424), fstSize, "the file table");
        long dolOffset = Word(Boot, 0x420);
        var dolHeader = ReadArray(dolOffset, DolHeaderSize, "the main.dol header");
        long dolSize = DolHeaderSize;
        for (var i = 0; i < 18; i++) dolSize = Math.Max(dolSize, (long)Word(dolHeader, i * 4) + Word(dolHeader, 0x90 + i * 4));
        var dol = ReadArray(dolOffset, dolSize, "main.dol");

        var count = Word(fst, 8);
        if (count == 0 || (long)count * 12 > fst.Length) throw Format("the file table is cut off");
        long total = Boot.Length + bi2.Length + apploader.Length + fst.Length + dol.Length;
        for (var i = 1; i < count; i++) if (fst[i * 12] == 0) total += Word(fst, i * 12 + 8);
        long done = 0;
        void Write(string path, byte[] bytes)
        {
            File.WriteAllBytes(path, bytes);
            done += bytes.Length;
            progress?.Invoke(done, total);
        }

        var sys = Path.Combine(outputDirectory, "sys");
        Directory.CreateDirectory(sys);
        Write(Path.Combine(sys, "boot.bin"), Boot);
        Write(Path.Combine(sys, "bi2.bin"), bi2);
        Write(Path.Combine(sys, "apploader.img"), apploader);
        Write(Path.Combine(sys, "fst.bin"), fst);
        Write(Path.Combine(sys, "main.dol"), dol);

        // files/: the table lists each directory before its contents; its length is the index after its last entry.
        var files = Path.Combine(outputDirectory, "files");
        Directory.CreateDirectory(files);
        var names = fst.AsSpan((int)count * 12);
        var directories = new Stack<(string Path, uint End)>();
        directories.Push((files, count));
        var buffer = new byte[1 << 20];
        for (uint i = 1; i < count; i++)
        {
            cancellationToken.ThrowIfCancellationRequested();
            while (i >= directories.Peek().End) directories.Pop();
            var node = (int)i * 12;
            var kind = fst[node];
            var nameOffset = (int)(Word(fst, node) & 0xFFFFFF);
            var name = nameOffset < names.Length ? Text(names[nameOffset..]) : "";
            // A name is one path component; anything that would leave files/ is refused.
            if (name is "" or "." or ".." || name.IndexOfAny(['/', '\\', ':', '?']) >= 0)
                throw Format($"file table entry {i} has an unusable name \"{name}\"");
            var path = Path.Combine(directories.Peek().Path, name);
            long length = Word(fst, node + 8);
            if (kind == 1)
            {
                if (length <= i || length > directories.Peek().End) throw Format($"directory {name} has an unusable end");
                Directory.CreateDirectory(path);
                directories.Push((path, (uint)length));
                continue;
            }
            if (kind != 0) throw Format($"file table entry {i} is neither a file nor a directory");
            long position = Word(fst, node + 4);
            using var output = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 16);
            while (length > 0)
            {
                cancellationToken.ThrowIfCancellationRequested();
                var chunk = (int)Math.Min(buffer.Length, length);
                Read(position, buffer.AsSpan(0, chunk));
                output.Write(buffer, 0, chunk);
                position += chunk;
                length -= chunk;
                done += chunk;
                progress?.Invoke(done, total);
            }
        }
    }

    public void Dispose()
    {
        // Read-ahead still running uses the container; let it finish before the files close.
        foreach (var read in _prefetch.Select(p => (Task)p.Read).Concat(_retired))
        {
            try { read.Wait(); }
            catch (AggregateException) { }
        }
        _prefetch.Clear();
        _retired.Clear();
        _io.Dispose();
    }
}
