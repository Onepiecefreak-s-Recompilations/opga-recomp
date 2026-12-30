namespace Translator.Core.Sites;

/// <summary>
/// The translator's view of <c>sites.toml</c>: the same <see cref="RuntimeNativeIndex"/> the regex scan of the
/// runtime sources produces, built from the rows. Until the registration macros are ported (mod system phase 0,
/// steps 6-11) both exist, and <see cref="CrossCheck"/> keeps them equal (docs/mod-system-phase0.md correction B8).
/// </summary>
/// <summary>One difference between <c>sites.toml</c> and the registration macros, at <paramref name="Address"/>.</summary>
public sealed record SiteDifference(uint Address, string Message);

public static class SitesNativeIndex
{
    /// <summary>
    /// The index of <paramref name="manifest"/>. Void-stub ABIs are not a site field; they come from
    /// <paramref name="voidStubAbis"/> (the scan's) and are only read for <c>runtime.native_abi_directories</c>.
    /// </summary>
    public static RuntimeNativeIndex ToNativeIndex(SitesManifest manifest, IReadOnlyList<RuntimeNativeAbiEntry> voidStubAbis)
    {
        var unsupported = manifest.Sites
            .Where(static site => site.Kind == SiteKind.Thunk || site.Effects.Kind == SiteEffectsKind.Eabi)
            .Select(static site => $"sites.toml:{site.Line}: 0x{site.Address:X8} {site.Name}: " +
                (site.Kind == SiteKind.Thunk
                    ? "thunk sites need mod RAM (phase 3)"
                    : "effects = \"eabi\" is not supported by this translator yet"))
            .ToArray();
        if (unsupported.Length > 0)
            throw new InvalidDataException(string.Join(Environment.NewLine, unsupported));

        return new RuntimeNativeIndex(
            manifest.Sites
                .Select(static site => new RuntimeNativeRegistration(
                    site.Address, site.Provider, site.Source, IsTranslatedOverride: false, site.ExcludesBaseTranslation))
                .OrderBy(static registration => registration.Address)
                .ThenBy(static registration => registration.Symbol, StringComparer.Ordinal)
                .ThenBy(static registration => registration.SourceFile, StringComparer.Ordinal)
                .ToArray(),
            voidStubAbis.ToArray(),
            manifest.Sites
                .OrderBy(static site => site.Address)
                .Select(static site => new RuntimeNativeEffectEntry(site.Address, site.Effects.Contract!, site.Effects.Precise))
                .ToArray());
    }

    /// <summary>
    /// Every difference between the rows and the registrations the runtime sources declare, one line each, naming
    /// the row (line, address, name) or the registration (file, symbol). Empty when they agree.
    /// </summary>
    public static IReadOnlyList<string> CrossCheck(SitesManifest manifest, RuntimeNativeIndex scan) =>
        Differences(manifest, scan).Select(static difference => difference.Message).ToArray();

    /// <summary><see cref="CrossCheck"/> with the address each difference belongs to.</summary>
    public static IReadOnlyList<SiteDifference> Differences(SitesManifest manifest, RuntimeNativeIndex scan)
    {
        var problems = new List<SiteDifference>();
        var sites = manifest.Sites.ToDictionary(static site => site.Address);
        var effects = scan.Effects.ToDictionary(static entry => entry.Address);
        foreach (var group in scan.Registrations.GroupBy(static registration => registration.Address).OrderBy(static group => group.Key))
        {
            var registrations = group.ToArray();
            var where = string.Join(", ", registrations.Select(static registration => $"{registration.SourceFile} {registration.Symbol}"));
            if (registrations.Length > 1)
            {
                problems.Add(new(group.Key, $"0x{group.Key:X8}: registered {registrations.Length} times in the runtime ({where}); one declaration per address"));
                continue;
            }
            var registration = registrations[0];
            if (!sites.TryGetValue(group.Key, out var site))
            {
                problems.Add(new(group.Key, $"0x{group.Key:X8} ({where}): registered in the runtime but has no sites.toml row"));
                continue;
            }
            var row = $"sites.toml:{site.Line}: 0x{site.Address:X8} {site.Name}";
            if (registration.IsTranslatedOverride)
                problems.Add(new(site.Address, $"{row}: the runtime registers it with REGISTER_TRANSLATED_FUNCTION, which has no site form"));
            if (site.Provider != registration.Symbol)
                problems.Add(new(site.Address, $"{row}: provider '{site.Provider}', the runtime registers '{registration.Symbol}'"));
            if (site.Source != registration.SourceFile)
                problems.Add(new(site.Address, $"{row}: source '{site.Source}', the registration is in '{registration.SourceFile}'"));
            if (site.ExcludesBaseTranslation != registration.ExcludesBaseTranslation)
            {
                problems.Add(new(site.Address, $"{row}: " + (registration.ExcludesBaseTranslation
                    ? "the runtime drops the guest body (a non-_AS macro), the row keeps it"
                    : "the runtime keeps the guest body (an _AS macro), the row drops it")));
            }
            if (!effects.TryGetValue(group.Key, out var effect))
            {
                problems.Add(new(site.Address, $"{row}: the runtime derives no register effects for it"));
            }
            else
            {
                var declared = SiteEffects.FromContract(effect.Contract, effect.IsPrecise);
                if (!declared.Equals(site.Effects))
                {
                    problems.Add(new(site.Address, $"{row}: effects {SitesManifest.FormatEffects(site.Effects)}, the runtime's are " +
                        SitesManifest.FormatEffects(declared)));
                }
            }
        }
        var registered = scan.Registrations.Select(static registration => registration.Address).ToHashSet();
        foreach (var site in manifest.Sites.Where(site => !registered.Contains(site.Address)).OrderBy(static site => site.Address))
            problems.Add(new(site.Address, $"sites.toml:{site.Line}: 0x{site.Address:X8} {site.Name}: no registration in the runtime sources"));
        return problems;
    }

    /// <summary>
    /// The index the translator uses when the project names a <c>sites.toml</c>: the rows', after
    /// <see cref="CrossCheck"/> against <paramref name="scan"/> found no difference. A difference is an error.
    /// </summary>
    public static RuntimeNativeIndex Resolve(SitesManifest manifest, RuntimeNativeIndex scan, string manifestPath)
    {
        var problems = CrossCheck(manifest, scan);
        if (problems.Count > 0)
        {
            throw new InvalidDataException(
                $"{manifestPath} does not match the runtime's registration macros ({problems.Count} difference(s)); " +
                "regenerate it with `translator emit-sites` or fix the row:" + Environment.NewLine + "  " +
                string.Join(Environment.NewLine + "  ", problems));
        }
        return ToNativeIndex(manifest, scan.VoidStubAbis);
    }
}
