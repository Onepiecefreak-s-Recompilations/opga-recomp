using System.Buffers.Binary;

namespace OpgaRecomp.Setup.Windows;

/// <summary>
/// What an extracted GameCube disc (<c>DiscImage.Extract</c>: one <c>sys\</c> and one <c>files\</c> tree) must hold
/// before setup builds from it. GOQEAF's own disc: <c>sys\boot.bin</c> starts with <c>GOQEAF</c> and carries the
/// GameCube disc magic <c>C2339F3D</c> at 0x1C; <c>files\opening.bnr</c> is a 6,496-byte <c>BNR1</c> banner.
/// </summary>
internal static class GameCubeDisc
{
    /// <summary>The GameCube disc magic, big-endian at <see cref="DiscMagicOffset"/> of the disc header.</summary>
    public const uint DiscMagic = 0xC2339F3D;
    public const int DiscMagicOffset = 0x1C;
    public const int GameIdLength = 6;

    public static readonly string MainDolRelativePath = Path.Combine("sys", "main.dol");
    public static readonly string FstRelativePath = Path.Combine("sys", "fst.bin");
    public static readonly string DiscHeaderRelativePath = Path.Combine("sys", "boot.bin");

    /// <summary>The disc banner (BNR1 on NTSC discs, BNR2 on PAL discs); the product icon is made from it.</summary>
    public static readonly string BannerRelativePath = Path.Combine("files", "opening.bnr");

    /// <summary>The files setup requires in an extracted disc, relative to its root (the runtime's dvd_root).</summary>
    public static IReadOnlyList<string> RequiredFiles { get; } =
        [MainDolRelativePath, FstRelativePath, DiscHeaderRelativePath, BannerRelativePath];

    /// <summary>Whether <paramref name="header"/> (the start of <c>sys\boot.bin</c>) is a GameCube disc header.</summary>
    public static bool HasDiscMagic(ReadOnlySpan<byte> header) =>
        header.Length >= DiscMagicOffset + 4 &&
        BinaryPrimitives.ReadUInt32BigEndian(header[DiscMagicOffset..]) == DiscMagic;

    /// <summary>Whether <paramref name="banner"/> starts with a GameCube banner magic (BNR1 or BNR2).</summary>
    public static bool HasBannerMagic(ReadOnlySpan<byte> banner) =>
        banner.Length >= 4 && (banner[..4].SequenceEqual("BNR1"u8) || banner[..4].SequenceEqual("BNR2"u8));

    /// <summary>The first <paramref name="length"/> bytes of a file, or fewer when it is shorter.</summary>
    public static byte[] ReadPrefix(string path, int length)
    {
        using var stream = File.OpenRead(path);
        var buffer = new byte[length];
        var read = stream.ReadAtLeast(buffer, length, throwOnEndOfStream: false);
        return read == length ? buffer : buffer[..read];
    }
}
