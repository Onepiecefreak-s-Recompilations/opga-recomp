using Translator.Core.Analysis;

namespace Translator.Core.Sites;

/// <summary>
/// One row of <c>sites.toml</c> as the translator uses it: the address where host code meets a guest function, the
/// row's provider and source (for messages), whether the guest body is dropped (a platform row without
/// <c>base = true</c>), and whether the row is a platform row (its <c>OPGA_PLATFORM</c> provider is linked by the
/// generated site table).
/// </summary>
public sealed record SiteBinding(
    uint Address,
    string Provider,
    string Source,
    bool ExcludesBaseTranslation,
    bool IsPlatform);

/// <summary>The register effects a row declares, as the translator's contract.</summary>
public sealed record SiteEffectEntry(uint Address, GuestAbiContract Contract, bool IsPrecise);

/// <summary>
/// What the translation knows about host code: the rows of <c>sites.toml</c>, nothing else (mod system phase 0, step 11:
/// the regex scan of the runtime sources and its native index are gone). Every site address stays dynamic for the
/// translator (correction B14 of docs/mod-system-phase0.md), the platform rows without <c>base = true</c> drop their
/// guest body, and calls to a site see the effects its row declares.
/// </summary>
public sealed record SiteIndex(SiteBinding[] Bindings, SiteEffectEntry[] Effects)
{
    /// <summary>
    /// The index of <paramref name="manifest"/>. A thunk row (the pool is the <c>[thunks]</c> table, which needs nothing
    /// from the translator) or <c>effects = "eabi"</c> is refused.
    /// </summary>
    public static SiteIndex From(SitesManifest manifest)
    {
        var unsupported = manifest.Sites
            .Where(static site => site.Kind == SiteKind.Thunk || site.Effects.Kind == SiteEffectsKind.Eabi)
            .Select(static site => $"sites.toml:{site.Line}: 0x{site.Address:X8} {site.Name}: " +
                (site.Kind == SiteKind.Thunk
                    ? SitesManifest.ThunkRowRefusal
                    : "effects = \"eabi\" is not supported by this translator yet"))
            .ToArray();
        if (unsupported.Length > 0)
            throw new InvalidDataException(string.Join(Environment.NewLine, unsupported));

        var rows = manifest.Sites.OrderBy(static site => site.Address).ToArray();
        return new SiteIndex(
            rows.Select(static site => new SiteBinding(
                    site.Address, site.Provider, site.Source, site.ExcludesBaseTranslation, site.Kind == SiteKind.Platform))
                .ToArray(),
            rows.Select(static site => new SiteEffectEntry(site.Address, site.Effects.Contract!, site.Effects.Precise))
                .ToArray());
    }

    /// <summary><see cref="From(SitesManifest)"/> of the file at <paramref name="path"/>.</summary>
    public static SiteIndex Load(string path) => From(SitesManifest.Load(path));

    public RuntimeNativeGuestEffectSet ToGuestEffectSet()
    {
        var contracts = Effects.ToDictionary(static entry => entry.Address, static entry => entry.Contract);
        var precise = Effects.Where(static entry => entry.IsPrecise)
            .Select(static entry => entry.Address).ToHashSet();
        var conservative = Effects.Where(static entry => !entry.IsPrecise)
            .Select(static entry => entry.Address).ToHashSet();
        return new RuntimeNativeGuestEffectSet(contracts, precise, conservative);
    }
}
