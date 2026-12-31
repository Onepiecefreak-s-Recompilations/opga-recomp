using System.Globalization;
using System.Text;
using Translator.Core.Analysis;

namespace Translator.Core.Sites;

/// <summary>How a hook site meets host code (docs/mod-system-design.md 9.1).</summary>
public enum SiteKind
{
    /// <summary>SDK function: one C++ provider; the guest body is dropped unless the row says <c>base = true</c>.</summary>
    Platform,
    /// <summary>Game function: the body stays; the provider (later the Hook Hub chain) wraps it.</summary>
    Wrap,
    /// <summary>
    /// A per-address thunk row: parses, but <c>check-sites</c> and the translator reject it. The thunk pool is the one
    /// <c>[thunks]</c> table instead (<see cref="ThunkPool"/>, docs/mod-system-phase3.md F2): its addresses are not
    /// MAP.txt function starts.
    /// </summary>
    Thunk
}

/// <summary>The guest thread a site's provider runs on (docs/mod-system-design.md 9.7).</summary>
public enum SiteThread
{
    Game,
    Job,
    Interrupt
}

public enum SiteEffectsKind
{
    /// <summary><c>"full"</c>: the complete-context contract (every register may be read and written).</summary>
    Full,
    /// <summary><c>"eabi"</c>: follows the EABI. Parses; the translator does not accept it in phase 0.</summary>
    Eabi,
    /// <summary>An inline table: an explicit register contract.</summary>
    Explicit
}

/// <summary>
/// The register effects a site declares. <see cref="Contract"/> is the translator's contract for
/// <see cref="SiteEffectsKind.Full"/> and <see cref="SiteEffectsKind.Explicit"/>, null for
/// <see cref="SiteEffectsKind.Eabi"/>. <see cref="Precise"/> marks a contract the translator may trust exactly.
/// </summary>
public sealed record SiteEffects(SiteEffectsKind Kind, GuestAbiContract? Contract, bool Precise)
{
    public static GuestAbiContract FullContract(GuestCallBoundaryFlags extra = GuestCallBoundaryFlags.None) =>
        RuntimeNativeGuestEffectAnalyzer.CompleteContextContract(extra);

    public static SiteEffects Full { get; } = new(SiteEffectsKind.Full, FullContract(), false);
    public static SiteEffects Eabi { get; } = new(SiteEffectsKind.Eabi, null, false);

    /// <summary>The shortest spelling of a translator contract: <c>"full"</c> when it is exactly that.</summary>
    public static SiteEffects FromContract(GuestAbiContract contract, bool precise) =>
        !precise && ContractsEqual(contract, FullContract())
            ? Full
            : new SiteEffects(SiteEffectsKind.Explicit, contract, precise);

    public bool Equals(SiteEffects? other) =>
        other is not null && Kind == other.Kind && Precise == other.Precise &&
        (Contract is null ? other.Contract is null : other.Contract is not null && ContractsEqual(Contract, other.Contract));

    public override int GetHashCode() => HashCode.Combine(Kind, Precise, Contract?.GprReadBeforeWriteMask);

    /// <summary>Field-wise equality (the record's own compares <c>DirectCallTargets</c> by reference).</summary>
    public static bool ContractsEqual(GuestAbiContract left, GuestAbiContract right) =>
        left with { DirectCallTargets = Array.Empty<uint>() } == right with { DirectCallTargets = Array.Empty<uint>() } &&
        left.DirectCallTargets.SequenceEqual(right.DirectCallTargets);
}

/// <summary>One <c>[[site]]</c> row of <c>sites.toml</c> (docs/mod-system-phase0.md section C).</summary>
public sealed record SiteRow(
    uint Address,
    string Name,
    SiteKind Kind,
    string Provider,
    string Source,
    string Signature,
    SiteEffects Effects,
    bool Base,
    uint? Mkw,
    SiteThread Thread,
    IReadOnlyList<string> Users,
    string? Vault,
    int Line = 0)
{
    /// <summary>True when the translator drops the guest body (a platform row without <c>base = true</c>).</summary>
    public bool ExcludesBaseTranslation => Kind == SiteKind.Platform && !Base;

    /// <summary>
    /// <c>provider = "hub"</c>: no provider line; the runtime binds the site at run time through the Hook Hub (<c>Sites::Attach</c>)
    /// from <see cref="Source"/> (wrap and thunk rows only; docs/mod-system-phase0.md section C).
    /// </summary>
    public bool IsHub => Provider == SitesManifest.HubProvider;

    /// <summary>The site's C++ name, <c>mods::site::&lt;Identifier&gt;</c> (<see cref="SiteIdentifiers"/>).</summary>
    public string Identifier => SiteIdentifiers.Of(Name);

    public bool Equals(SiteRow? other) =>
        other is not null && Address == other.Address && Name == other.Name && Kind == other.Kind &&
        Provider == other.Provider && Source == other.Source && Signature == other.Signature &&
        Effects.Equals(other.Effects) && Base == other.Base && Mkw == other.Mkw && Thread == other.Thread &&
        Users.SequenceEqual(other.Users) && Vault == other.Vault;

    public override int GetHashCode() => HashCode.Combine(Address, Name, Kind, Provider);
}

/// <summary>
/// The <c>[thunks]</c> table of <c>sites.toml</c> (docs/mod-system-design.md 9.1, 9.5; docs/mod-system-phase3.md F2):
/// <see cref="Count"/> callback thunks, 4 bytes apart from <see cref="Base"/>. The runtime registers one native entry per
/// thunk through the function registry (runtime/include/mods/thunks.h), so the translator emits nothing for them;
/// <c>check-sites</c> compares the table with the runtime's constants and with mod RAM.
/// </summary>
public sealed record ThunkPool(uint Base, uint Count, int Line = 0)
{
    public const uint Stride = 4;

    /// <summary>One past the last byte of the pool.</summary>
    public ulong End => Base + (ulong)Count * Stride;

    public bool Contains(uint address) => address >= Base && address < End;

    public bool Equals(ThunkPool? other) => other is not null && Base == other.Base && Count == other.Count;

    public override int GetHashCode() => HashCode.Combine(Base, Count);
}

/// <summary>
/// <c>projects/&lt;project&gt;/sites.toml</c>: every address where host code meets a guest function, and the thunk pool
/// (<see cref="Thunks"/>, the <c>[thunks]</c> table; null without one). Parsing is strict: unknown keys, wrong types, a
/// missing field, a second row on one address or one name, a row inside the pool are errors that name the line.
/// </summary>
public sealed record SitesManifest(int Schema, IReadOnlyList<SiteRow> Sites, ThunkPool? Thunks = null)
{
    public const int CurrentSchema = 1;
    public const string PlatformNamePrefix = "sdk.";
    public const string WrapNamePrefix = "game.";
    public const string ThunkNamePrefix = "thunk.";

    /// <summary>Why a <c>kind = "thunk"</c> row is refused (check-sites and the translator).</summary>
    public const string ThunkRowRefusal =
        "kind = \"thunk\" rows are not used: the thunk pool is the [thunks] table (docs/mod-system-phase3.md F2)";

    /// <summary>
    /// The <c>provider</c> of a wrap or thunk row, which has no provider line: the runtime attaches it at run
    /// time with <c>Sites::Attach</c> (the integrated fixes today, the Hook Hub's chains from phase 0 step 7).
    /// </summary>
    public const string HubProvider = "hub";

    private static readonly string[] RowKeys =
    [
        "address", "name", "kind", "provider", "source", "signature", "effects", "base", "mkw", "thread", "users", "vault"
    ];

    private static readonly string[] EffectKeys =
    [
        "full", "gpr_read", "gpr_write", "gpr_return", "fpr_read", "fpr_write", "fpr_return", "cr_read", "cr_write",
        "xer_read", "xer_write", "ctr_read", "ctr_write", "lr_read", "lr_write", "boundary", "precise"
    ];

    private static readonly (string Name, GuestCallBoundaryFlags Flag)[] BoundaryNames =
    [
        ("complete_context", GuestCallBoundaryFlags.RequiresCompleteContext),
        ("can_suspend", GuestCallBoundaryFlags.CanSuspend),
        ("can_switch_threads", GuestCallBoundaryFlags.CanSwitchThreads),
        ("invokes_guest_code", GuestCallBoundaryFlags.InvokesGuestCode)
    ];

    public SiteRow? Find(uint address) => Sites.FirstOrDefault(site => site.Address == address);

    public static SitesManifest Load(string path) =>
        Parse(File.ReadAllText(path), Path.GetFileName(path));

    public static SitesManifest Parse(string text, string sourceName = "sites.toml")
    {
        TomlTable document;
        try
        {
            document = SitesToml.Parse(text, sourceName);
        }
        catch (TomlException ex)
        {
            throw new InvalidDataException(ex.Message, ex);
        }
        var errors = new List<string>();
        void Fail(int line, string message) => errors.Add($"{sourceName}:{line}: {message}");

        foreach (var (key, value) in document.Entries)
        {
            if (key is not ("schema" or "site" or "thunks"))
                Fail(value.Line, $"unknown top-level key '{key}' (schema, [[site]] and [thunks] only)");
        }

        var schema = 0;
        switch (document.Get("schema"))
        {
            case null:
                Fail(1, "missing 'schema'");
                break;
            case TomlInteger { Value: CurrentSchema }:
                schema = CurrentSchema;
                break;
            case TomlInteger other:
                Fail(other.Line, $"schema {other.Value} is not supported (this translator reads schema {CurrentSchema})");
                break;
            case { } other:
                Fail(other.Line, $"'schema' must be an integer, not {other.TypeName}");
                break;
        }

        var sites = new List<SiteRow>();
        switch (document.Get("site"))
        {
            case null:
                break;
            case TomlArray { IsArrayOfTables: true } rows:
                foreach (var row in rows.Items.Cast<TomlTable>())
                {
                    if (ParseRow(row, Fail) is { } site)
                        sites.Add(site);
                }
                break;
            case { } other:
                Fail(other.Line, "'site' must be written as [[site]] tables");
                break;
        }

        ThunkPool? thunks = null;
        switch (document.Get("thunks"))
        {
            case null:
                break;
            case TomlTable { IsInline: false } table:
                thunks = ParseThunks(table, Fail);
                break;
            case { } other:
                Fail(other.Line, $"'thunks' must be written as a [thunks] table, not {other.TypeName}");
                break;
        }
        if (thunks is not null)
        {
            foreach (var site in sites.Where(site => thunks.Contains(site.Address)))
            {
                Fail(site.Line, $"address 0x{site.Address:X8} lies in the thunk pool 0x{thunks.Base:X8}-0x{thunks.End - 1:X8} " +
                    $"([thunks], line {thunks.Line}); a thunk has no [[site]] row");
            }
        }

        foreach (var group in sites.GroupBy(static site => site.Address).Where(static group => group.Count() > 1))
        {
            Fail(group.Skip(1).First().Line,
                $"address 0x{group.Key:X8} has {group.Count()} rows (lines {string.Join(", ", group.Select(static site => site.Line))}); one declaration per address");
        }
        foreach (var group in sites.GroupBy(static site => site.Name, StringComparer.Ordinal).Where(static group => group.Count() > 1))
        {
            Fail(group.Skip(1).First().Line,
                $"name '{group.Key}' is used by {group.Count()} rows (lines {string.Join(", ", group.Select(static site => site.Line))})");
        }
        foreach (var group in sites.DistinctBy(static site => site.Name, StringComparer.Ordinal)
                     .GroupBy(static site => site.Identifier, StringComparer.Ordinal).Where(static group => group.Count() > 1))
        {
            Fail(group.Skip(1).First().Line,
                $"names {string.Join(", ", group.Select(static site => $"'{site.Name}'"))} give the same C++ identifier '{group.Key}'");
        }

        if (errors.Count > 0)
            throw new InvalidDataException(string.Join(Environment.NewLine, errors));
        return new SitesManifest(schema, sites, thunks);
    }

    private static readonly string[] ThunkKeys = ["base", "count"];

    private static ThunkPool? ParseThunks(TomlTable table, Action<int, string> fail)
    {
        var failed = false;
        void ThunkFail(int line, string message)
        {
            failed = true;
            fail(line, message);
        }
        foreach (var (key, value) in table.Entries)
        {
            if (Array.IndexOf(ThunkKeys, key) < 0)
                ThunkFail(value.Line, $"unknown [thunks] key '{key}' (base and count only)");
        }
        var poolBase = RequiredUInt32(table, "base", ThunkFail);
        var count = RequiredUInt32(table, "count", ThunkFail);
        if (poolBase is { } aligned && aligned % ThunkPool.Stride != 0)
            ThunkFail(table.Get("base")!.Line, $"[thunks] base 0x{aligned:X8} is not 4-aligned");
        if (count == 0)
            ThunkFail(table.Get("count")!.Line, "[thunks] count = 0 (leave the table out for no pool)");
        if (poolBase is { } start && count is { } number && start + (ulong)number * ThunkPool.Stride > 0x1_0000_0000UL)
            ThunkFail(table.Get("count")!.Line, $"[thunks] {number} thunks from 0x{start:X8} run past 0xFFFFFFFF");
        return failed || poolBase is null || count is null ? null : new ThunkPool(poolBase.Value, count.Value, table.Line);
    }

    private static SiteRow? ParseRow(TomlTable row, Action<int, string> fail)
    {
        var failed = false;
        void RowFail(int line, string message)
        {
            failed = true;
            fail(line, message);
        }

        foreach (var (key, value) in row.Entries)
        {
            if (Array.IndexOf(RowKeys, key) < 0)
                RowFail(value.Line, $"unknown site key '{key}'");
        }

        var address = RequiredUInt32(row, "address", RowFail);
        var name = RequiredString(row, "name", RowFail);
        var kindText = RequiredString(row, "kind", RowFail);
        var kind = SiteKind.Platform;
        switch (kindText)
        {
            case null:
                break;
            case "platform": kind = SiteKind.Platform; break;
            case "wrap": kind = SiteKind.Wrap; break;
            case "thunk": kind = SiteKind.Thunk; break;
            default:
                RowFail(row.Get("kind")!.Line, $"kind '{kindText}' is not platform, wrap or thunk");
                break;
        }

        string? provider;
        string? source;
        if (kind == SiteKind.Thunk)
        {
            provider = OptionalString(row, "provider", RowFail) ?? string.Empty;
            source = OptionalString(row, "source", RowFail) ?? string.Empty;
        }
        else
        {
            provider = RequiredString(row, "provider", RowFail);
            source = RequiredString(row, "source", RowFail);
        }
        var signature = RequiredString(row, "signature", RowFail);
        var effects = ParseEffects(row, kind, RowFail);
        var baseValue = OptionalBoolean(row, "base", RowFail);
        if (baseValue is not null && kind != SiteKind.Platform)
            RowFail(row.Get("base")!.Line, "'base' belongs to platform rows (wrap rows always keep the guest body)");
        var mkw = OptionalUInt32(row, "mkw", RowFail);
        var thread = SiteThread.Game;
        switch (OptionalString(row, "thread", RowFail))
        {
            case null or "game": break;
            case "job": thread = SiteThread.Job; break;
            case "interrupt": thread = SiteThread.Interrupt; break;
            case var other:
                RowFail(row.Get("thread")!.Line, $"thread '{other}' is not game, job or interrupt");
                break;
        }
        var users = OptionalStringArray(row, "users", RowFail) ?? [];
        var vault = OptionalString(row, "vault", RowFail);

        if (address is { } aligned && aligned % 4 != 0)
            RowFail(row.Get("address")!.Line, $"address 0x{aligned:X8} is not 4-aligned");
        if (name is not null && kindText is not null)
        {
            var prefix = kind switch
            {
                SiteKind.Platform => PlatformNamePrefix,
                SiteKind.Wrap => WrapNamePrefix,
                _ => ThunkNamePrefix
            };
            if (!name.StartsWith(prefix, StringComparison.Ordinal) || name.Length == prefix.Length)
                RowFail(row.Get("name")!.Line, $"a {kindText} site's name starts with '{prefix}': '{name}'");
            if (name.Any(static character => char.IsWhiteSpace(character) || char.IsControl(character)))
                RowFail(row.Get("name")!.Line, $"name '{name}' contains white space");
        }
        if (kind != SiteKind.Thunk && provider is { Length: 0 })
            RowFail(row.Get("provider")!.Line, "'provider' is empty");
        if (kind != SiteKind.Thunk && source is { Length: 0 })
            RowFail(row.Get("source")!.Line, "'source' is empty");
        if (kind == SiteKind.Platform && provider == HubProvider)
            RowFail(row.Get("provider")!.Line, "provider \"hub\" (attached at run time by Sites::Attach) is for wrap and thunk rows; a platform site has exactly one provider");
        if (signature is { Length: 0 })
            RowFail(row.Get("signature")!.Line, "'signature' is empty (a C-like prototype or \"raw\")");

        if (failed || address is null || name is null || provider is null || source is null || signature is null || effects is null)
            return null;
        return new SiteRow(address.Value, name, kind, provider, source, signature, effects, baseValue ?? false, mkw,
            thread, users, vault, row.Line);
    }

    private static SiteEffects? ParseEffects(TomlTable row, SiteKind kind, Action<int, string> fail)
    {
        var value = row.Get("effects");
        switch (value)
        {
            case null:
                if (kind == SiteKind.Thunk)
                    return SiteEffects.Full;
                fail(row.Line, "missing 'effects'");
                return null;
            case TomlString { Value: "full" }:
                return SiteEffects.Full;
            case TomlString { Value: "eabi" }:
                return SiteEffects.Eabi;
            case TomlString other:
                fail(other.Line, $"effects '{other.Value}' is not \"full\", \"eabi\" or an inline table");
                return null;
            case TomlTable { IsInline: true } table:
                return ParseExplicitEffects(table, fail);
            default:
                fail(value.Line, $"'effects' must be \"full\", \"eabi\" or an inline table, not {value.TypeName}");
                return null;
        }
    }

    private static SiteEffects? ParseExplicitEffects(TomlTable table, Action<int, string> fail)
    {
        var failed = false;
        void EffectFail(int line, string message)
        {
            failed = true;
            fail(line, message);
        }
        foreach (var (key, value) in table.Entries)
        {
            if (Array.IndexOf(EffectKeys, key) < 0)
                EffectFail(value.Line, $"unknown effects key '{key}'");
        }

        var boundary = GuestCallBoundaryFlags.None;
        switch (table.Get("boundary"))
        {
            case null:
                break;
            case TomlArray { IsArrayOfTables: false } array:
                foreach (var item in array.Items)
                {
                    var match = BoundaryNames.Where(entry => item is TomlString text && text.Value == entry.Name).ToArray();
                    if (match.Length == 0)
                        EffectFail(item.Line, $"boundary flag {Describe(item)} is not one of {string.Join(", ", BoundaryNames.Select(static entry => entry.Name))}");
                    else
                        boundary |= match[0].Flag;
                }
                break;
            case var other:
                EffectFail(other.Line, $"'boundary' must be an array of strings, not {other.TypeName}");
                break;
        }
        var precise = OptionalBoolean(table, "precise", EffectFail) ?? false;

        GuestAbiContract contract;
        if (OptionalBoolean(table, "full", EffectFail) == true)
        {
            foreach (var (key, value) in table.Entries)
            {
                if (key is not ("full" or "boundary" or "precise"))
                    EffectFail(value.Line, $"'{key}' cannot be combined with 'full = true' (full sets every register)");
            }
            if (precise)
                EffectFail(table.Line, "a full contract is never precise");
            contract = SiteEffects.FullContract(boundary & ~GuestCallBoundaryFlags.RequiresCompleteContext);
        }
        else
        {
            contract = new GuestAbiContract(
                OptionalUInt32(table, "gpr_read", EffectFail) ?? 0,
                OptionalUInt32(table, "gpr_write", EffectFail) ?? 0,
                OptionalUInt32(table, "gpr_return", EffectFail) ?? 0,
                OptionalUInt32(table, "fpr_read", EffectFail) ?? 0,
                OptionalUInt32(table, "fpr_write", EffectFail) ?? 0,
                OptionalUInt32(table, "fpr_return", EffectFail) ?? 0,
                OptionalByte(table, "cr_read", EffectFail) ?? 0,
                OptionalByte(table, "cr_write", EffectFail) ?? 0,
                OptionalBoolean(table, "xer_read", EffectFail) ?? false,
                OptionalBoolean(table, "xer_write", EffectFail) ?? false,
                OptionalBoolean(table, "ctr_read", EffectFail) ?? false,
                OptionalBoolean(table, "ctr_write", EffectFail) ?? false,
                OptionalBoolean(table, "lr_read", EffectFail) ?? false,
                OptionalBoolean(table, "lr_write", EffectFail) ?? false,
                boundary,
                Array.Empty<uint>());
            if (precise && contract.HasFullSynchronizationFence)
                EffectFail(table.Line, "a contract with the complete_context boundary is never precise");
        }
        return failed ? null : new SiteEffects(SiteEffectsKind.Explicit, contract, precise);
    }

    // ------------------------------------------------------------------
    // Writing
    // ------------------------------------------------------------------

    /// <summary>
    /// The canonical text of this manifest: <paramref name="header"/> comment lines, <c>schema</c>, then one
    /// <c>[[site]]</c> per row in address order, LF line ends. <see cref="Parse"/> reads it back to an equal manifest.
    /// </summary>
    public string Serialize(IEnumerable<string>? header = null)
    {
        var output = new StringBuilder();
        foreach (var line in header ?? [])
            output.Append(line.Length == 0 ? "#" : "# " + line).Append('\n');
        output.Append("schema = ").Append(Schema.ToString(CultureInfo.InvariantCulture)).Append('\n');
        if (Thunks is { } pool)
        {
            output.Append('\n').Append("[thunks]").Append('\n');
            Field("base", Hex(pool.Base));
            Field("count", pool.Count.ToString(CultureInfo.InvariantCulture));
        }
        foreach (var site in Sites.OrderBy(static site => site.Address))
        {
            output.Append('\n').Append("[[site]]").Append('\n');
            Field("address", Hex(site.Address));
            Field("name", Quote(site.Name));
            Field("kind", Quote(site.Kind switch
            {
                SiteKind.Platform => "platform",
                SiteKind.Wrap => "wrap",
                _ => "thunk"
            }));
            Field("provider", Quote(site.Provider));
            Field("source", Quote(site.Source));
            Field("signature", Quote(site.Signature));
            Field("effects", FormatEffects(site.Effects));
            if (site.Kind == SiteKind.Platform)
                Field("base", site.Base ? "true" : "false");
            if (site.Mkw is { } mkw)
                Field("mkw", Hex(mkw));
            Field("thread", Quote(site.Thread switch
            {
                SiteThread.Game => "game",
                SiteThread.Job => "job",
                _ => "interrupt"
            }));
            Field("users", "[" + string.Join(", ", site.Users.Select(Quote)) + "]");
            if (site.Vault is not null)
                Field("vault", Quote(site.Vault));
        }
        return output.ToString();

        void Field(string key, string value) => output.Append(key.PadRight(9)).Append(" = ").Append(value).Append('\n');
    }

    public static string FormatEffects(SiteEffects effects)
    {
        switch (effects.Kind)
        {
            case SiteEffectsKind.Full:
                return Quote("full");
            case SiteEffectsKind.Eabi:
                return Quote("eabi");
        }

        var contract = effects.Contract!;
        var parts = new List<string>();
        var extra = contract.BoundaryFlags & ~GuestCallBoundaryFlags.RequiresCompleteContext;
        if (!effects.Precise && SiteEffects.ContractsEqual(contract, SiteEffects.FullContract(extra)))
        {
            if (extra == GuestCallBoundaryFlags.None)
                return Quote("full");
            parts.Add("full = true");
            parts.Add("boundary = " + FormatBoundary(extra));
            return "{ " + string.Join(", ", parts) + " }";
        }

        Mask("gpr_read", contract.GprReadBeforeWriteMask);
        Mask("gpr_write", contract.GprPossibleWriteMask);
        Mask("gpr_return", contract.GprReturnMask);
        Mask("fpr_read", contract.FprReadBeforeWriteMask);
        Mask("fpr_write", contract.FprPossibleWriteMask);
        Mask("fpr_return", contract.FprReturnMask);
        Mask("cr_read", contract.CrReadBeforeWriteMask);
        Mask("cr_write", contract.CrPossibleWriteMask);
        Flag("xer_read", contract.ReadsXerBeforeWrite);
        Flag("xer_write", contract.MayWriteXer);
        Flag("ctr_read", contract.ReadsCtrBeforeWrite);
        Flag("ctr_write", contract.MayWriteCtr);
        Flag("lr_read", contract.ReadsLrBeforeWrite);
        Flag("lr_write", contract.MayWriteLr);
        if (contract.BoundaryFlags != GuestCallBoundaryFlags.None)
            parts.Add("boundary = " + FormatBoundary(contract.BoundaryFlags));
        parts.Add("precise = " + (effects.Precise ? "true" : "false"));
        return "{ " + string.Join(", ", parts) + " }";

        void Mask(string key, uint value)
        {
            if (value != 0)
                parts.Add($"{key} = 0x{value:X}");
        }

        void Flag(string key, bool value)
        {
            if (value)
                parts.Add($"{key} = true");
        }
    }

    private static string FormatBoundary(GuestCallBoundaryFlags flags) =>
        "[" + string.Join(", ", BoundaryNames.Where(entry => (flags & entry.Flag) != 0).Select(entry => Quote(entry.Name))) + "]";

    /// <summary>
    /// Only the positional contract fields can be written to <c>sites.toml</c>; a contract that uses others
    /// (the translator's own analyses fill them, native contracts never do) cannot be declared.
    /// </summary>
    public static bool IsDeclarable(GuestAbiContract contract) =>
        SiteEffects.ContractsEqual(contract, new GuestAbiContract(
            contract.GprReadBeforeWriteMask, contract.GprPossibleWriteMask, contract.GprReturnMask,
            contract.FprReadBeforeWriteMask, contract.FprPossibleWriteMask, contract.FprReturnMask,
            contract.CrReadBeforeWriteMask, contract.CrPossibleWriteMask,
            contract.ReadsXerBeforeWrite, contract.MayWriteXer,
            contract.ReadsCtrBeforeWrite, contract.MayWriteCtr,
            contract.ReadsLrBeforeWrite, contract.MayWriteLr,
            contract.BoundaryFlags, Array.Empty<uint>()));

    private static string Hex(uint value) => $"0x{value:X8}";

    public static string Quote(string value)
    {
        var output = new StringBuilder(value.Length + 2).Append('"');
        foreach (var character in value)
        {
            switch (character)
            {
                case '"': output.Append("\\\""); break;
                case '\\': output.Append("\\\\"); break;
                case '\n': output.Append("\\n"); break;
                case '\t': output.Append("\\t"); break;
                case '\r': output.Append("\\r"); break;
                default:
                    if (char.IsControl(character))
                        output.Append($"\\u{(int)character:X4}");
                    else
                        output.Append(character);
                    break;
            }
        }
        return output.Append('"').ToString();
    }

    // ------------------------------------------------------------------
    // Typed field access
    // ------------------------------------------------------------------

    private static string Describe(TomlValue value) => value switch
    {
        TomlString text => Quote(text.Value),
        TomlInteger integer => integer.Value.ToString(CultureInfo.InvariantCulture),
        TomlBoolean boolean => boolean.Value ? "true" : "false",
        _ => value.TypeName
    };

    private static string? RequiredString(TomlTable table, string key, Action<int, string> fail)
    {
        if (table.Get(key) is null)
        {
            fail(table.Line, $"missing '{key}'");
            return null;
        }
        return OptionalString(table, key, fail);
    }

    private static string? OptionalString(TomlTable table, string key, Action<int, string> fail)
    {
        switch (table.Get(key))
        {
            case null:
                return null;
            case TomlString text:
                return text.Value;
            case var other:
                fail(other.Line, $"'{key}' must be a string, not {other.TypeName}");
                return null;
        }
    }

    private static uint? RequiredUInt32(TomlTable table, string key, Action<int, string> fail)
    {
        if (table.Get(key) is null)
        {
            fail(table.Line, $"missing '{key}'");
            return null;
        }
        return OptionalUInt32(table, key, fail);
    }

    private static uint? OptionalUInt32(TomlTable table, string key, Action<int, string> fail)
    {
        switch (table.Get(key))
        {
            case null:
                return null;
            case TomlInteger { Value: >= 0 and <= uint.MaxValue } integer:
                return (uint)integer.Value;
            case TomlInteger integer:
                fail(integer.Line, $"'{key}' = {integer.Value} does not fit 32 bits");
                return null;
            case var other:
                fail(other.Line, $"'{key}' must be an integer, not {other.TypeName}");
                return null;
        }
    }

    private static byte? OptionalByte(TomlTable table, string key, Action<int, string> fail)
    {
        switch (table.Get(key))
        {
            case null:
                return null;
            case TomlInteger { Value: >= 0 and <= byte.MaxValue } integer:
                return (byte)integer.Value;
            case TomlInteger integer:
                fail(integer.Line, $"'{key}' = {integer.Value} does not fit 8 bits");
                return null;
            case var other:
                fail(other.Line, $"'{key}' must be an integer, not {other.TypeName}");
                return null;
        }
    }

    private static bool? OptionalBoolean(TomlTable table, string key, Action<int, string> fail)
    {
        switch (table.Get(key))
        {
            case null:
                return null;
            case TomlBoolean boolean:
                return boolean.Value;
            case var other:
                fail(other.Line, $"'{key}' must be true or false, not {other.TypeName}");
                return null;
        }
    }

    private static IReadOnlyList<string>? OptionalStringArray(TomlTable table, string key, Action<int, string> fail)
    {
        switch (table.Get(key))
        {
            case null:
                return null;
            case TomlArray { IsArrayOfTables: false } array:
                var values = new List<string>();
                foreach (var item in array.Items)
                {
                    if (item is TomlString text)
                        values.Add(text.Value);
                    else
                        fail(item.Line, $"'{key}' holds strings only, not {item.TypeName}");
                }
                return values;
            case var other:
                fail(other.Line, $"'{key}' must be an array of strings, not {other.TypeName}");
                return null;
        }
    }
}
