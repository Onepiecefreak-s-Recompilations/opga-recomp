using Microsoft.Win32.SafeHandles;

namespace OpgaRecomp.Setup.Common.Disc;

/// <summary>
/// A disc image read by offset, possibly split over several files. Ported from nod (encounter/nod, MIT/Apache-2.0)
/// <c>nod/src/io/split.rs</c>: after the named file it looks for <c>image.iso.1</c>, <c>.iso.2</c>, …, else
/// <c>image.part1.iso</c>, …, else <c>image.wbf1</c>, … (the first scheme that finds a part wins, at most 9 parts).
/// </summary>
internal sealed class SplitFile : IDisposable
{
    private readonly List<(SafeFileHandle Handle, long Begin, long Size)> _parts = [];

    private SplitFile() { }

    public long Length => _parts.Count == 0 ? 0 : _parts[^1].Begin + _parts[^1].Size;

    public static SplitFile Open(string path)
    {
        var file = new SplitFile();
        try
        {
            file.Add(path);
            foreach (var scheme in new Func<string, int, string>[] { SplitPath1, SplitPath2, SplitPath3 })
            {
                var index = 1;
                while (index <= 9 && File.Exists(scheme(path, index)))
                {
                    file.Add(scheme(path, index));
                    index++;
                }
                if (index > 1) break;
            }
            return file;
        }
        catch
        {
            file.Dispose();
            throw;
        }
    }

    private void Add(string path)
    {
        var handle = File.OpenHandle(path, FileMode.Open, FileAccess.Read, FileShare.Read, FileOptions.RandomAccess);
        _parts.Add((handle, Length, RandomAccess.GetLength(handle)));
    }

    // .iso.1, .iso.2, ...
    private static string SplitPath1(string input, int index) => input + "." + index;

    // .part1.iso, .part2.iso, ...
    private static string SplitPath2(string input, int index)
    {
        var extension = Path.GetExtension(input);
        if (string.IsNullOrEmpty(extension)) extension = ".iso";
        return Path.ChangeExtension(input, null) + ".part" + index + extension;
    }

    // .wbf1, .wbf2, ...
    private static string SplitPath3(string input, int index) => input[..^1] + index;

    /// <summary>Reads exactly <paramref name="buffer"/>.Length bytes at <paramref name="offset"/>.</summary>
    public void ReadExactly(long offset, Span<byte> buffer)
    {
        while (!buffer.IsEmpty)
        {
            var part = _parts.FindIndex(p => offset >= p.Begin && offset < p.Begin + p.Size);
            if (part < 0) throw new EndOfStreamException($"The disc image ends before offset {offset:N0}.");
            var (handle, begin, size) = _parts[part];
            var length = (int)Math.Min(buffer.Length, size - (offset - begin));
            var read = RandomAccess.Read(handle, buffer[..length], offset - begin);
            if (read <= 0) throw new EndOfStreamException($"The disc image ends before offset {offset:N0}.");
            buffer = buffer[read..];
            offset += read;
        }
    }

    public void Dispose()
    {
        foreach (var part in _parts) part.Handle.Dispose();
        _parts.Clear();
    }
}
