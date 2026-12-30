using System.Globalization;
using System.Security.Cryptography;
using System.Text;

namespace Translator.Core.Sites;

/// <summary>One file of the generated site table, relative to the build-shard root.</summary>
/// <param name="Compile">A translation unit (listed in <c>MKW_BASE_REGISTRATION_SOURCES</c>), else a header.</param>
public sealed record SitesTableFile(string RelativePath, string Content, bool Compile);

/// <summary>
/// The site table of <c>sites.toml</c> for the runtime's site layer (runtime/include/mods/sites.h; mod system phase 0,
/// step 5), written by <c>emit-build-shards</c> into <c>sites/</c> of the build-shard root:
/// <list type="bullet">
/// <item><c>sites/sites.h</c>: <c>extern const mods::Site mods::site::&lt;identifier&gt;</c> for every row;</item>
/// <item><c>sites/sites_table.cpp</c>: the rows, the wrap slots, the <c>WrapEntry</c> of every <c>provider = "hub"</c>
/// row, and a reference to <c>opga_platform_0x&lt;address&gt;</c> for every platform row its source registers with
/// <c>OPGA_PLATFORM</c> / <c>OPGA_PLATFORM_BASE</c>, so a missing or second provider fails the link (correction B4).
/// Rows still on an old registration macro have no reference; they go with steps 6 and 11.</item>
/// </list>
/// </summary>
public static class SitesTableEmitter
{
    public const string Directory = "sites";
    public const string HeaderPath = Directory + "/sites.h";
    public const string TablePath = Directory + "/sites_table.cpp";

    /// <summary>The two files for <paramref name="manifest"/>; <paramref name="manifestText"/> gives the digest.</summary>
    public static IReadOnlyList<SitesTableFile> Render(SitesManifest manifest, RuntimeNativeIndex scan, string manifestText)
    {
        var rows = manifest.Sites.OrderBy(static site => site.Address).ToArray();
        var providers = scan.Registrations.Where(static registration => registration.IsSiteProvider)
            .ToDictionary(static registration => registration.Address);
        foreach (var (address, registration) in providers)
        {
            var row = manifest.Find(address);
            if (row is null || row.Kind != SiteKind.Platform)
            {
                throw new InvalidDataException(
                    $"{registration.SourceFile}: OPGA_PLATFORM(0x{address:X8}, {registration.Symbol}) is not on a platform row of sites.toml");
            }
        }
        var digest = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(
            manifestText.Replace("\r\n", "\n", StringComparison.Ordinal)))).ToLowerInvariant();

        var header = new StringBuilder();
        header.Append("// Translator-owned site table of sites.toml (mod system phase 0, step 5); do not edit.\n");
        header.Append("// Every row as mods::site::<identifier> (runtime/include/mods/sites.h).\n");
        header.Append("#pragma once\n\n#include \"mods/sites.h\"\n\n");
        header.Append(CultureInvariant($"#define OPGA_SITE_COUNT {rows.Length}u\n\nnamespace mods::site {{\n"));
        foreach (var row in rows)
            header.Append(CultureInvariant($"extern const ::mods::Site {row.Identifier};  // 0x{row.Address:X8} {KindName(row.Kind)}\n"));
        header.Append("}  // namespace mods::site\n");

        var table = new StringBuilder();
        table.Append("// Translator-owned site table of sites.toml (mod system phase 0, step 5); do not edit.\n");
        table.Append(CultureInvariant($"// sites.toml sha256 {digest}\n"));
        table.Append("#include \"guest_abi/guest_abi.h\"\n#include \"mods/site_adapter.h\"\n#include \"sites.h\"\n\n");
        table.Append("#include <cstddef>\n\n");
        if (providers.Count > 0)
        {
            table.Append("// The OPGA_PLATFORM providers (runtime/include/mods/site_adapter.h): one definition each, or the link fails.\n");
            foreach (var address in providers.Keys.Order())
                table.Append(CultureInvariant($"extern const ::mods::PlatformProvider opga_platform_0x{address:X8};\n"));
            table.Append('\n');
        }
        table.Append(CultureInvariant($"namespace mods::detail {{\n::mods::SiteEntry opga_site_slots[{Math.Max(rows.Length, 1)}] = {{}};\n}}  // namespace mods::detail\n\n"));
        table.Append("namespace mods::site {\n");
        for (var index = 0; index < rows.Length; index++)
        {
            var row = rows[index];
            var platform = providers.ContainsKey(row.Address) ? $"&::opga_platform_0x{row.Address:X8}" : "nullptr";
            var entry = row.IsHub && row.Kind is SiteKind.Wrap or SiteKind.Thunk
                ? CultureInvariant($"&::mods::detail::WrapEntry<{index}u>")
                : "nullptr";
            table.Append(CultureInvariant(
                $"const ::mods::Site {row.Identifier}{{0x{row.Address:X8}u, {index}u, {Quote(row.Name)}, {Quote(row.Identifier)}, "));
            table.Append(CultureInvariant(
                $"::mods::SiteKind::{KindEnum(row.Kind)}, ::mods::SiteThread::{ThreadEnum(row.Thread)}, {Bool(row.Base)}, {Bool(row.IsHub)}, "));
            table.Append(CultureInvariant(
                $"{Quote(row.Provider)}, {Quote(row.Source)}, {Quote(row.Signature)}, {platform}, {entry}}};\n"));
        }
        table.Append("}  // namespace mods::site\n\nnamespace {\n");
        table.Append(CultureInvariant($"const ::mods::Site* const kOpgaSites[{Math.Max(rows.Length, 1)}] = {{\n"));
        foreach (var row in rows)
            table.Append("    &::mods::site::").Append(row.Identifier).Append(",\n");
        if (rows.Length == 0)
            table.Append("    nullptr,\n");
        table.Append("};\n");
        table.Append(CultureInvariant(
            $"const ::mods::SiteTable kOpgaSiteTable{{{manifest.Schema}u, kOpgaSites, {rows.Length}u, ::mods::detail::opga_site_slots, \"{digest}\"}};\n"));
        table.Append("const ::mods::detail::SiteTableRegistrar kOpgaSiteTableRegistrar(&kOpgaSiteTable);\n");
        table.Append("}  // namespace\n");

        return
        [
            new SitesTableFile(HeaderPath, header.ToString(), Compile: false),
            new SitesTableFile(TablePath, table.ToString(), Compile: true)
        ];
    }

    private static string CultureInvariant(FormattableString text) => text.ToString(CultureInfo.InvariantCulture);

    private static string Bool(bool value) => value ? "true" : "false";

    private static string KindName(SiteKind kind) => kind switch
    {
        SiteKind.Platform => "platform",
        SiteKind.Wrap => "wrap",
        _ => "thunk"
    };

    private static string KindEnum(SiteKind kind) => kind switch
    {
        SiteKind.Platform => "Platform",
        SiteKind.Wrap => "Wrap",
        _ => "Thunk"
    };

    private static string ThreadEnum(SiteThread thread) => thread switch
    {
        SiteThread.Game => "Game",
        SiteThread.Job => "Job",
        _ => "Interrupt"
    };

    private static string Quote(string value)
    {
        var output = new StringBuilder(value.Length + 2).Append('"');
        foreach (var character in value)
        {
            switch (character)
            {
                case '"': output.Append("\\\""); break;
                case '\\': output.Append("\\\\"); break;
                default:
                    if (character < ' ' || character > '~')
                        output.Append(CultureInfo.InvariantCulture, $"\\u{(int)character:X4}");
                    else
                        output.Append(character);
                    break;
            }
        }
        return output.Append('"').ToString();
    }
}
