namespace Translator.Core.Sites;

/// <summary>Site names: <c>sdk.&lt;MAP name&gt;</c> for platform rows, <c>game.&lt;MAP name&gt;</c> for wrap rows.</summary>
public static class SiteNames
{
    /// <summary>
    /// The MAP.txt name in source form: Ghidra's <c>g_</c> names of C++ members (<c>g_CharaParam__ChangeHp</c>) become
    /// <c>CharaParam::ChangeHp</c>; SDK names stay as they are; an unnamed function is <c>fn_&lt;address&gt;</c>.
    /// </summary>
    public static string SourceName(uint address, string? mapName)
    {
        if (string.IsNullOrEmpty(mapName))
            return $"fn_{address:X8}";
        if (!mapName.StartsWith("g_", StringComparison.Ordinal))
            return mapName;
        var body = mapName[2..];
        var leading = body.Length - body.TrimStart('_').Length;
        return body[..leading] + body[leading..].Replace("__", "::", StringComparison.Ordinal);
    }

    public static string FromMap(SiteKind kind, uint address, string? mapName) =>
        (kind switch
        {
            SiteKind.Platform => SitesManifest.PlatformNamePrefix,
            SiteKind.Wrap => SitesManifest.WrapNamePrefix,
            _ => SitesManifest.ThunkNamePrefix
        }) + SourceName(address, mapName);
}
