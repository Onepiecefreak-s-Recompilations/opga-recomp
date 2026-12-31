using System.Text.RegularExpressions;
using Translator.Core.Analysis;

namespace Translator.Core.Sites;

/// <summary>One <c>OPGA_PLATFORM(0x…, symbol)</c> / <c>OPGA_PLATFORM_BASE</c> line of the runtime sources.</summary>
public sealed record PlatformRegistration(uint Address, string Symbol, string SourceFile, bool KeepsBase);

/// <summary>
/// One hub binding in the runtime sources: <c>HookHub::AttachRuntime</c> / <c>HookHub::BindSite</c> /
/// <c>Sites::Attach</c> of <c>mods::site::&lt;Site&gt;</c> (runtime/include/mods/hook_hub.h, sites.h).
/// <paramref name="Site"/> is the site's C++ identifier (<see cref="SiteIdentifiers"/>).
/// </summary>
public sealed record RuntimeSiteAttachment(string Site, string SourceFile);

/// <summary>One difference between <c>sites.toml</c> and the runtime sources, at <paramref name="Address"/>.</summary>
public sealed record SiteDifference(uint Address, string Message);

/// <summary>
/// <c>check-sites</c>' view of the runtime sources (<c>runtime/src</c>): their <c>OPGA_PLATFORM</c> lines, the register
/// effects their providers' definitions give (<see cref="RuntimeNativeGuestEffectAnalyzer"/>) and their hub bindings.
/// <see cref="Differences"/> compares them with the rows, so a row and the code it names cannot drift apart. The
/// translation never reads the runtime sources: it reads only <c>sites.toml</c> (<see cref="SiteIndex"/>), and the link
/// and <c>Sites::Freeze</c> check the providers the generated site table names.
/// </summary>
public sealed record RuntimeSourceScan(
    PlatformRegistration[] Registrations,
    RuntimeSiteAttachment[] Attachments,
    SiteEffectEntry[] Effects)
{
    public static RuntimeSourceScan Build(string runtimeSourceDirectory)
    {
        var sourceRoot = Path.GetFullPath(runtimeSourceDirectory);
        if (!Directory.Exists(sourceRoot))
            throw new DirectoryNotFoundException(sourceRoot);

        var sources = NativeSourceParsing.ReadDirectory(sourceRoot);
        var effects = RuntimeNativeGuestEffectAnalyzer.AnalyzeSources(sources);
        return new RuntimeSourceScan(
            ScanRegistrations(sources),
            ScanAttachments(sources),
            effects.Contracts.OrderBy(static item => item.Key)
                .Select(item => new SiteEffectEntry(item.Key, item.Value, effects.PreciseContracts.Contains(item.Key)))
                .ToArray());
    }

    private static PlatformRegistration[] ScanRegistrations(IReadOnlyList<NativeSourceFile> sources)
    {
        var registrations = new List<PlatformRegistration>();
        foreach (var sourceFile in sources)
        {
            foreach (Match match in GeneratedMarkers.SitePlatformRegistrationPattern().Matches(sourceFile.Content))
            {
                var spelled = match.Groups["prefix"].Value + match.Groups["address"].Value;
                if (spelled != "0x" + match.Groups["address"].Value.ToUpperInvariant())
                {
                    throw new InvalidDataException(
                        $"{sourceFile.RelativePath}: OPGA_PLATFORM({spelled}, {match.Groups["symbol"].Value}): write the " +
                        "address as 0x and eight upper-case hex digits; the generated site table links the provider by that spelling.");
                }
                registrations.Add(new PlatformRegistration(
                    GuestTargetParser.ParseHexAddress(match.Groups["address"].Value), match.Groups["symbol"].Value,
                    sourceFile.RelativePath, match.Groups["base"].Success));
            }
        }
        return registrations
            .Distinct()
            .OrderBy(static registration => registration.Address)
            .ThenBy(static registration => registration.Symbol, StringComparer.Ordinal)
            .ThenBy(static registration => registration.SourceFile, StringComparer.Ordinal)
            .ThenBy(static registration => registration.KeepsBase)
            .ToArray();
    }

    private static RuntimeSiteAttachment[] ScanAttachments(IReadOnlyList<NativeSourceFile> sources) =>
        sources
            .SelectMany(static sourceFile => GeneratedMarkers.SiteAttachPattern().Matches(sourceFile.Content)
                .Select(match => new RuntimeSiteAttachment(match.Groups["site"].Value, sourceFile.RelativePath)))
            .Distinct()
            .OrderBy(static attachment => attachment.Site, StringComparer.Ordinal)
            .ThenBy(static attachment => attachment.SourceFile, StringComparer.Ordinal)
            .ToArray();

    /// <summary>
    /// Every difference between the rows of <paramref name="manifest"/> and the runtime sources, one line each, naming
    /// the row (line, address, name) or the source (file, symbol). Empty when they agree.
    /// </summary>
    public IReadOnlyList<SiteDifference> Differences(SitesManifest manifest)
    {
        var problems = new List<SiteDifference>();
        var sites = manifest.Sites.ToDictionary(static site => site.Address);
        var effects = Effects.ToDictionary(static entry => entry.Address);
        foreach (var group in Registrations.GroupBy(static registration => registration.Address).OrderBy(static group => group.Key))
        {
            var registrations = group.ToArray();
            var where = string.Join(", ", registrations.Select(static registration => $"{registration.SourceFile} {registration.Symbol}"));
            if (registrations.Length > 1)
            {
                problems.Add(new(group.Key, $"0x{group.Key:X8}: {registrations.Length} OPGA_PLATFORM lines ({where}); one provider per address"));
                continue;
            }
            var registration = registrations[0];
            if (!sites.TryGetValue(group.Key, out var site))
            {
                problems.Add(new(group.Key, $"0x{group.Key:X8} ({where}): an OPGA_PLATFORM line without a sites.toml row"));
                continue;
            }
            var row = $"sites.toml:{site.Line}: 0x{site.Address:X8} {site.Name}";
            if (site.Kind != SiteKind.Platform)
            {
                problems.Add(new(site.Address, $"{row}: a {site.Kind.ToString().ToLowerInvariant()} row, but the runtime has an OPGA_PLATFORM line for it ({where})"));
                continue;
            }
            if (site.Provider != registration.Symbol)
                problems.Add(new(site.Address, $"{row}: provider '{site.Provider}', the OPGA_PLATFORM line names '{registration.Symbol}'"));
            if (site.Source != registration.SourceFile)
                problems.Add(new(site.Address, $"{row}: source '{site.Source}', the OPGA_PLATFORM line is in '{registration.SourceFile}'"));
            if (site.Base != registration.KeepsBase)
            {
                problems.Add(new(site.Address, $"{row}: " + (registration.KeepsBase
                    ? "the provider is OPGA_PLATFORM_BASE (the guest body stays), the row has no base = true"
                    : "the provider is OPGA_PLATFORM (the guest body is dropped), the row says base = true")));
            }
            if (!effects.TryGetValue(group.Key, out var effect))
            {
                problems.Add(new(site.Address, $"{row}: no register effects derived from its provider"));
            }
            else
            {
                var declared = SiteEffects.FromContract(effect.Contract, effect.IsPrecise);
                if (!declared.Equals(site.Effects))
                {
                    problems.Add(new(site.Address, $"{row}: effects {SitesManifest.FormatEffects(site.Effects)}, the provider's are " +
                        SitesManifest.FormatEffects(declared)));
                }
            }
        }
        var registered = Registrations.Select(static registration => registration.Address).ToHashSet();
        var attachments = Attachments.ToLookup(static attachment => attachment.Site, StringComparer.Ordinal);
        foreach (var site in manifest.Sites.Where(site => !registered.Contains(site.Address)).OrderBy(static site => site.Address))
        {
            var row = $"sites.toml:{site.Line}: 0x{site.Address:X8} {site.Name}";
            if (!site.IsHub)
            {
                problems.Add(new(site.Address, site.Kind == SiteKind.Platform
                    ? $"{row}: no OPGA_PLATFORM line in the runtime sources"
                    : $"{row}: a {site.Kind.ToString().ToLowerInvariant()} row needs provider = \"hub\" (the Hook Hub binds it)"));
                continue;
            }
            // provider = "hub": a wrap or thunk row the Hook Hub binds at run time (HookHub::AttachRuntime,
            // HookHub::BindSite or Sites::Attach in its source).
            var files = attachments[site.Identifier].Select(static attachment => attachment.SourceFile).ToArray();
            if (site.Kind == SiteKind.Platform)
                problems.Add(new(site.Address, $"{row}: provider \"hub\" is for wrap and thunk rows; a platform site needs an OPGA_PLATFORM line"));
            else if (files.Length == 0)
                problems.Add(new(site.Address, $"{row}: provider \"hub\", but no HookHub::AttachRuntime, HookHub::BindSite or Sites::Attach(mods::site::{site.Identifier}, ...) in the runtime sources"));
            else if (!files.Contains(site.Source, StringComparer.Ordinal))
                problems.Add(new(site.Address, $"{row}: source '{site.Source}', the hub binding of mods::site::{site.Identifier} is in '{string.Join("', '", files)}'"));
        }
        var identifiers = manifest.Sites.ToDictionary(static site => site.Identifier, StringComparer.Ordinal);
        foreach (var attachment in Attachments)
        {
            if (!identifiers.TryGetValue(attachment.Site, out var site))
                problems.Add(new(0, $"{attachment.SourceFile}: a hub binding of {attachment.Site} names no sites.toml row"));
            else if (!site.IsHub)
                problems.Add(new(site.Address, $"sites.toml:{site.Line}: 0x{site.Address:X8} {site.Name}: {attachment.SourceFile} binds it through the Hook Hub, but its provider is '{site.Provider}', not \"hub\""));
        }
        return problems;
    }
}
