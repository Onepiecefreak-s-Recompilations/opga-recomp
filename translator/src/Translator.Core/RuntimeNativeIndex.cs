using System.Text.RegularExpressions;
using Translator.Core.Analysis;
using Translator.Core.CodeGen;

namespace Translator.Core;

// todo: the entire reading of cpp/h files using regex is a bit fragile, but it works for now. 
// however this does eventually need to be replaced with another solution.
/// <param name="IsSiteProvider">
/// Registered with <c>OPGA_PLATFORM</c> / <c>OPGA_PLATFORM_BASE</c> (the provider of a platform site, mod system phase 0
/// step 5): the generated site table links it by name, and the runtime registers it from that table at
/// <c>Sites::Freeze</c> instead of from a static constructor.
/// </param>
public sealed record RuntimeNativeRegistration(
    uint Address,
    string Symbol,
    string SourceFile,
    bool IsTranslatedOverride,
    bool ExcludesBaseTranslation,
    bool IsSiteProvider = false);

/// <summary>
/// One <c>Sites::Attach(mods::site::&lt;Site&gt;, …)</c> in the runtime sources: a handler the runtime binds to a
/// <c>provider = "hub"</c> site at run time (runtime/include/mods/sites.h). <paramref name="Site"/> is the site's C++
/// identifier (<see cref="Sites.SiteIdentifiers"/>).
/// </summary>
public sealed record RuntimeSiteAttachment(string Site, string SourceFile);

public sealed record RuntimeNativeAbiEntry(
    uint Address,
    string[] ArgumentRegisters,
    string[] ScalarFloatArgumentRegisters);

public sealed record RuntimeNativeEffectEntry(
    uint Address,
    GuestAbiContract Contract,
    bool IsPrecise);

/// <summary>
/// One process-local view of the runtime's native registrations and their guest
/// ABI contracts. C++ remains the only source of truth: the translator builds
/// this index once and shares it across all consumers. Only emit-native-index
/// persists it (<see cref="RuntimeNativeIndexFile"/>).
/// </summary>
public sealed record RuntimeNativeIndex(
    RuntimeNativeRegistration[] Registrations,
    RuntimeNativeAbiEntry[] VoidStubAbis,
    RuntimeNativeEffectEntry[] Effects)
{
    /// <summary>The <c>Sites::Attach</c> calls of the runtime sources, ordered by site, then file.</summary>
    public RuntimeSiteAttachment[] SiteAttachments { get; init; } = [];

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

public static class RuntimeNativeIndexBuilder
{
    public static RuntimeNativeIndex Build(string nativeSourceDirectory)
    {
        var sourceRoot = Path.GetFullPath(nativeSourceDirectory);
        if (!Directory.Exists(sourceRoot))
            return new RuntimeNativeIndex([], [], []);

        var sources = NativeSourceParsing.ReadDirectory(sourceRoot);
        var effects = RuntimeNativeGuestEffectAnalyzer.AnalyzeSources(sources);
        var abis = RuntimeNativeFunctionAbiProvider.AnalyzeVoidStubAbis(sources);
        return new RuntimeNativeIndex(
            ScanRegistrations(sources).ToArray(),
            abis.OrderBy(static item => item.Key)
                .Select(static item => new RuntimeNativeAbiEntry(
                    item.Key,
                    item.Value.ArgumentRegisters.Order(StringComparer.OrdinalIgnoreCase).ToArray(),
                    item.Value.ScalarFloatArgumentRegisters.Order(StringComparer.OrdinalIgnoreCase).ToArray()))
                .ToArray(),
            effects.Contracts.OrderBy(static item => item.Key)
                .Select(item => new RuntimeNativeEffectEntry(
                    item.Key, item.Value, effects.PreciseContracts.Contains(item.Key)))
                .ToArray())
        {
            SiteAttachments = ScanSiteAttachments(sources)
        };
    }

    private static RuntimeSiteAttachment[] ScanSiteAttachments(IReadOnlyList<NativeSourceFile> sources) =>
        sources
            .SelectMany(static sourceFile => GeneratedMarkers.SiteAttachPattern().Matches(sourceFile.Content)
                .Select(match => new RuntimeSiteAttachment(match.Groups["site"].Value, sourceFile.RelativePath)))
            .Distinct()
            .OrderBy(static attachment => attachment.Site, StringComparer.Ordinal)
            .ThenBy(static attachment => attachment.SourceFile, StringComparer.Ordinal)
            .ToArray();

    /// <summary>
    /// The index for <paramref name="nativeSourceDirectory"/>: the serialized index at
    /// <paramref name="indexPath"/> when it matches the sources (or the sources are absent),
    /// otherwise a fresh scan.
    /// </summary>
    public static RuntimeNativeIndex Resolve(
        string nativeSourceDirectory, string? indexPath, TextWriter? diagnostics = null)
    {
        var sourceRoot = Path.GetFullPath(nativeSourceDirectory);
        if (string.IsNullOrWhiteSpace(indexPath) || !File.Exists(indexPath))
            return Build(sourceRoot);

        var expectedDigest = Directory.Exists(sourceRoot)
            ? RuntimeNativeIndexFile.ComputeSourceDigest(sourceRoot)
            : null;
        if (RuntimeNativeIndexFile.TryLoad(indexPath, expectedDigest, out var index, out var reason))
            return index;
        if (expectedDigest is null)
            throw new InvalidOperationException(
                $"The native index {indexPath} is unusable ({reason}) and the native sources it describes are missing: {sourceRoot}");

        diagnostics?.WriteLine($"[translator] ignoring native index {indexPath} ({reason}); scanning {sourceRoot}");
        return Build(sourceRoot);
    }

    private static IEnumerable<RuntimeNativeRegistration> ScanRegistrations(
        IReadOnlyList<NativeSourceFile> sources)
    {
        var registrations = new List<RuntimeNativeRegistration>();
        foreach (var sourceFile in sources)
        {
            var source = sourceFile.Content;
            foreach (Match match in GeneratedMarkers.NativeFunctionRegistrationPattern().Matches(source))
                Add(match, match.Groups["symbol"].Value, false, !match.Groups["as"].Success);
            foreach (Match match in GeneratedMarkers.TranslatedFunctionRegistrationPattern().Matches(source))
                Add(match, match.Groups["symbol"].Value, true, true);
            foreach (Match match in GeneratedMarkers.NativeOverridePattern().Matches(source))
                Add(match, match.Groups["symbol"].Value, false, true);
            foreach (Match match in GeneratedMarkers.FatalStubPattern().Matches(source))
                Add(match, $"GX_FATAL_STUB_{match.Groups["address"].Value}", false, true);
            foreach (Match match in GeneratedMarkers.SitePlatformRegistrationPattern().Matches(source))
            {
                var spelled = match.Groups["prefix"].Value + match.Groups["address"].Value;
                if (spelled != "0x" + match.Groups["address"].Value.ToUpperInvariant())
                {
                    throw new InvalidDataException(
                        $"{sourceFile.RelativePath}: OPGA_PLATFORM({spelled}, {match.Groups["symbol"].Value}): write the " +
                        "address as 0x and eight upper-case hex digits; the generated site table links the provider by that spelling.");
                }
                Add(match, match.Groups["symbol"].Value, false, !match.Groups["base"].Success, siteProvider: true);
            }

            void Add(Match match, string symbol, bool translated, bool excludesBase, bool siteProvider = false) =>
                registrations.Add(new RuntimeNativeRegistration(
                    ParseAddress(match.Groups["address"].Value), symbol, sourceFile.RelativePath,
                    translated, excludesBase, siteProvider));
        }

        return registrations
            .Distinct()
            .OrderBy(static registration => registration.Address)
            .ThenBy(static registration => registration.Symbol, StringComparer.Ordinal)
            .ThenBy(static registration => registration.SourceFile, StringComparer.Ordinal)
            .ThenBy(static registration => registration.IsTranslatedOverride)
            .ThenBy(static registration => registration.ExcludesBaseTranslation)
            .ThenBy(static registration => registration.IsSiteProvider);
    }

    private static uint ParseAddress(string value) => GuestTargetParser.ParseHexAddress(value);
}
