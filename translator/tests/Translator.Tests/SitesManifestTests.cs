using Translator.Core.Analysis;
using Translator.Core.Sites;

namespace Translator.Tests;

public sealed class SitesTomlTests
{
    [Fact]
    public void ParsesTheSubsetSitesTomlUses()
    {
        var document = SitesToml.Parse("""
            # comment
            schema = 1   # trailing comment
            "quoted key" = 'literal \n'

            [[site]]
            address = 0x8000_0010
            negative = -12
            binary = 0b101
            octal = 0o17
            flag = true
            text = "a\"b\\c\u00e9"
            list = [
              "one",   # comment inside an array
              "two",
            ]
            empty = []
            nested = [[1, 2], [3]]
            effects = { gpr_read = 0x18, precise = false }

            [[site]]
            address = 0x80000020

            [thunks]
            count = 4096
            """);

        Assert.Equal(1L, Assert.IsType<TomlInteger>(document.Get("schema")).Value);
        Assert.Equal("literal \\n", Assert.IsType<TomlString>(document.Get("quoted key")).Value);
        var sites = Assert.IsType<TomlArray>(document.Get("site"));
        Assert.True(sites.IsArrayOfTables);
        Assert.Equal(2, sites.Items.Count);
        var first = Assert.IsType<TomlTable>(sites.Items[0]);
        Assert.Equal(5, first.Line);
        Assert.Equal(0x80000010L, Assert.IsType<TomlInteger>(first.Get("address")).Value);
        Assert.Equal(6, first.Get("address")!.Line);
        Assert.Equal(-12L, Assert.IsType<TomlInteger>(first.Get("negative")).Value);
        Assert.Equal(5L, Assert.IsType<TomlInteger>(first.Get("binary")).Value);
        Assert.Equal(15L, Assert.IsType<TomlInteger>(first.Get("octal")).Value);
        Assert.True(Assert.IsType<TomlBoolean>(first.Get("flag")).Value);
        Assert.Equal("a\"b\\c\u00e9", Assert.IsType<TomlString>(first.Get("text")).Value);
        var list = Assert.IsType<TomlArray>(first.Get("list"));
        Assert.Equal(["one", "two"], list.Items.Select(static item => ((TomlString)item).Value));
        Assert.Empty(Assert.IsType<TomlArray>(first.Get("empty")).Items);
        Assert.Equal(2, Assert.IsType<TomlArray>(first.Get("nested")).Items.Count);
        var effects = Assert.IsType<TomlTable>(first.Get("effects"));
        Assert.True(effects.IsInline);
        Assert.Equal(0x18L, Assert.IsType<TomlInteger>(effects.Get("gpr_read")).Value);
        var thunks = Assert.IsType<TomlTable>(document.Get("thunks"));
        Assert.Equal(4096L, Assert.IsType<TomlInteger>(thunks.Get("count")).Value);
    }

    [Fact]
    public void AcceptsCrLfLineEnds()
    {
        var document = SitesToml.Parse("schema = 1\r\n[[site]]\r\naddress = 0x80000010\r\n");
        var site = Assert.IsType<TomlTable>(Assert.IsType<TomlArray>(document.Get("site")).Items[0]);
        Assert.Equal(3, site.Get("address")!.Line);
    }

    [Theory]
    [InlineData("a.b = 1", 1, "dotted keys")]
    [InlineData("a = 1\na = 2", 2, "defined twice")]
    [InlineData("a = 1.5", 1, "unsupported value")]
    [InlineData("a = 1979-05-27", 1, "unsupported value")]
    [InlineData("a = 007", 1, "unsupported value")]
    [InlineData("a = 1__0", 1, "unsupported value")]
    [InlineData("a = 0x", 1, "unsupported value")]
    [InlineData("a = 99999999999999999999", 1, "unsupported value")]
    [InlineData("a = \"\"\"x\"\"\"", 1, "multi-line strings")]
    [InlineData("a = \"open", 1, "unterminated string")]
    [InlineData("a = \"\\q\"", 1, "unknown escape")]
    [InlineData("a = [1, 2", 1, "unterminated array")]
    [InlineData("a = [1 2]", 1, "expected ',' or ']'")]
    [InlineData("a = { b = 1,\n c = 2 }", 1, "end on the line")]
    [InlineData("a = { b = 1, }", 1, "trailing comma")]
    [InlineData("a = { b = 1, b = 2 }", 1, "defined twice")]
    [InlineData("[t]\n[t]", 2, "already defined")]
    [InlineData("t = 1\n[[t]]", 2, "not an array of tables")]
    [InlineData("[a.b]", 1, "dotted table names")]
    [InlineData("a = 1 b = 2", 1, "end of the line")]
    [InlineData("a =", 1, "expected a value")]
    [InlineData("= 1", 1, "expected a key")]
    public void RejectsWhatTheSubsetDoesNotCover(string text, int line, string message)
    {
        var error = Assert.Throws<TomlException>(() => SitesToml.Parse(text, "test.toml"));
        Assert.Equal(line, error.Line);
        Assert.Contains(message, error.Reason);
        Assert.StartsWith($"test.toml:{line}:", error.Message);
    }
}

public sealed class SitesManifestTests
{
    private const string TwoRows = """
        schema = 1

        [[site]]
        address   = 0x801FD620
        name      = "sdk.__OSGetSystemTime"
        kind      = "platform"
        provider  = "OS____GetSystemTime_801aad7c"
        source    = "hle/os/os_time.cpp"
        signature = "u32(u32 r3_low, u32 r4_high)"
        effects   = { gpr_read = 0x18, gpr_write = 0x8, gpr_return = 0x8, precise = true }
        base      = false
        mkw       = 0x801AAD7C
        thread    = "game"
        users     = []
        vault     = "entities/main-dol-layout"

        [[site]]
        address   = 0x801B0F30
        name      = "game.KSBattleMenu::Unpack"
        kind      = "wrap"
        provider  = "OpgaPictures_Unpack"
        source    = "hle/opga/menu_pictures.cpp"
        signature = "raw"
        effects   = "full"
        thread    = "job"
        users     = ["runtime:menu-pictures"]
        """;

    [Fact]
    public void ParsesRowsWithEveryField()
    {
        var manifest = SitesManifest.Parse(TwoRows);
        Assert.Equal(1, manifest.Schema);
        Assert.Equal(2, manifest.Sites.Count);

        var platform = manifest.Sites[0];
        Assert.Equal(0x801FD620u, platform.Address);
        Assert.Equal("sdk.__OSGetSystemTime", platform.Name);
        Assert.Equal(SiteKind.Platform, platform.Kind);
        Assert.Equal("OS____GetSystemTime_801aad7c", platform.Provider);
        Assert.Equal("hle/os/os_time.cpp", platform.Source);
        Assert.Equal("u32(u32 r3_low, u32 r4_high)", platform.Signature);
        Assert.Equal(SiteEffectsKind.Explicit, platform.Effects.Kind);
        Assert.True(platform.Effects.Precise);
        Assert.Equal(0x18u, platform.Effects.Contract!.GprReadBeforeWriteMask);
        Assert.Equal(0x8u, platform.Effects.Contract.GprPossibleWriteMask);
        Assert.Equal(0x8u, platform.Effects.Contract.GprReturnMask);
        Assert.False(platform.Base);
        Assert.True(platform.ExcludesBaseTranslation);
        Assert.Equal(0x801AAD7Cu, platform.Mkw);
        Assert.Equal(SiteThread.Game, platform.Thread);
        Assert.Empty(platform.Users);
        Assert.Equal("entities/main-dol-layout", platform.Vault);
        Assert.Equal(3, platform.Line);

        var wrap = manifest.Sites[1];
        Assert.Equal(SiteKind.Wrap, wrap.Kind);
        Assert.Equal(SiteEffects.Full, wrap.Effects);
        Assert.False(wrap.ExcludesBaseTranslation);
        Assert.Null(wrap.Mkw);
        Assert.Null(wrap.Vault);
        Assert.Equal(SiteThread.Job, wrap.Thread);
        Assert.Equal(["runtime:menu-pictures"], wrap.Users);
        Assert.Equal(manifest.Sites[1], manifest.Find(0x801B0F30));
        Assert.Null(manifest.Find(0x80000000));
    }

    [Fact]
    public void PlatformRowsMayKeepTheBaseBody()
    {
        var manifest = SitesManifest.Parse(TwoRows.Replace("base      = false", "base      = true", StringComparison.Ordinal));
        Assert.True(manifest.Sites[0].Base);
        Assert.False(manifest.Sites[0].ExcludesBaseTranslation);
    }

    [Fact]
    public void SerializeRoundTripsAndIsCanonical()
    {
        var manifest = SitesManifest.Parse(TwoRows);
        var text = manifest.Serialize(["header line", ""]);
        Assert.StartsWith("# header line\n#\nschema = 1\n\n[[site]]\naddress   = 0x801B0F30\n", text);
        Assert.DoesNotContain('\r', text);
        var reread = SitesManifest.Parse(text);
        Assert.Equal(manifest.Sites.OrderBy(static site => site.Address), reread.Sites);
        Assert.Equal(text, reread.Serialize(["header line", ""]));
    }

    [Fact]
    public void EffectsSpellingsRoundTrip()
    {
        var fullWithCalls = SiteEffects.FullContract(GuestCallBoundaryFlags.InvokesGuestCode);
        var precise = new GuestAbiContract(0x78, 0x8, 0x8, 0x7E, 0, 0, 0, 0, false, false, false, false, false, false,
            GuestCallBoundaryFlags.None, Array.Empty<uint>());
        var everything = new GuestAbiContract(1, 2, 3, 4, 5, 6, 7, 8, true, true, true, true, true, true,
            GuestCallBoundaryFlags.CanSuspend | GuestCallBoundaryFlags.CanSwitchThreads, Array.Empty<uint>());
        var cases = new[]
        {
            (SiteEffects.Full, "\"full\""),
            (SiteEffects.Eabi, "\"eabi\""),
            (SiteEffects.FromContract(SiteEffects.FullContract(), false), "\"full\""),
            (SiteEffects.FromContract(fullWithCalls, false), "{ full = true, boundary = [\"invokes_guest_code\"] }"),
            (SiteEffects.FromContract(precise, true), "{ gpr_read = 0x78, gpr_write = 0x8, gpr_return = 0x8, fpr_read = 0x7E, precise = true }"),
            (SiteEffects.FromContract(everything, false),
                "{ gpr_read = 0x1, gpr_write = 0x2, gpr_return = 0x3, fpr_read = 0x4, fpr_write = 0x5, fpr_return = 0x6, cr_read = 0x7, cr_write = 0x8, xer_read = true, xer_write = true, ctr_read = true, ctr_write = true, lr_read = true, lr_write = true, boundary = [\"can_suspend\", \"can_switch_threads\"], precise = false }")
        };
        foreach (var (effects, spelling) in cases)
        {
            Assert.Equal(spelling, SitesManifest.FormatEffects(effects));
            var row = SitesManifest.Parse(TwoRows.Replace(
                "{ gpr_read = 0x18, gpr_write = 0x8, gpr_return = 0x8, precise = true }", spelling, StringComparison.Ordinal)).Sites[0];
            Assert.Equal(effects, row.Effects);
            Assert.Equal(effects.Precise, row.Effects.Precise);
            if (effects.Contract is not null)
                Assert.True(SiteEffects.ContractsEqual(effects.Contract, row.Effects.Contract!), spelling);
            else
                Assert.Null(row.Effects.Contract);
        }
    }

    [Fact]
    public void AThunkRowParses()
    {
        var manifest = SitesManifest.Parse("""
            schema = 1
            [[site]]
            address = 0x81FFC000
            name = "thunk.pool"
            kind = "thunk"
            signature = "raw"
            """);
        var thunk = Assert.Single(manifest.Sites);
        Assert.Equal(SiteKind.Thunk, thunk.Kind);
        Assert.Equal(string.Empty, thunk.Provider);
    }

    [Fact]
    public void AnEmptyManifestHasNoSites()
    {
        var manifest = SitesManifest.Parse("schema = 1\n");
        Assert.Empty(manifest.Sites);
        Assert.Null(manifest.Thunks);
    }

    private const string ThunkTable = """
        schema = 1

        [thunks]
        base      = 0x81FFC000
        count     = 4096

        [[site]]
        address   = 0x801B0F30
        name      = "game.KSBattleMenu::Unpack"
        kind      = "wrap"
        provider  = "hub"
        source    = "hle/opga/menu_pictures.cpp"
        signature = "raw"
        effects   = "full"
        thread    = "game"
        users     = []

        """;

    [Fact]
    public void ParsesTheThunkTable()
    {
        var manifest = SitesManifest.Parse(ThunkTable);
        var pool = Assert.IsType<ThunkPool>(manifest.Thunks);
        Assert.Equal(0x81FFC000u, pool.Base);
        Assert.Equal(4096u, pool.Count);
        Assert.Equal(3, pool.Line);
        Assert.Equal(0x82000000UL, pool.End);
        Assert.True(pool.Contains(0x81FFC000) && pool.Contains(0x81FFFFFC) && pool.Contains(0x81FFFFFF));
        Assert.False(pool.Contains(0x81FFBFFC) || pool.Contains(0x82000000));
        Assert.Single(manifest.Sites);
    }

    [Fact]
    public void TheThunkTableRoundTrips()
    {
        var manifest = SitesManifest.Parse(ThunkTable);
        var text = manifest.Serialize();
        Assert.StartsWith("schema = 1\n\n[thunks]\nbase      = 0x81FFC000\ncount     = 4096\n\n[[site]]\n", text);
        var reread = SitesManifest.Parse(text);
        Assert.Equal(manifest.Thunks, reread.Thunks);
        Assert.Equal(text, reread.Serialize());
        Assert.DoesNotContain("[thunks]", SitesManifest.Parse("schema = 1\n").Serialize());
    }

    [Theory]
    [InlineData("base      = 0x81FFC000", "base      = 0x81FFC002", "[thunks] base 0x81FFC002 is not 4-aligned")]
    [InlineData("count     = 4096", "count     = 0", "[thunks] count = 0")]
    [InlineData("count     = 4096", "", "missing 'count'")]
    [InlineData("base      = 0x81FFC000", "", "missing 'base'")]
    [InlineData("count     = 4096", "count     = 4096\nstride    = 4", "unknown [thunks] key 'stride'")]
    [InlineData("count     = 4096", "count     = \"4096\"", "'count' must be an integer, not string")]
    [InlineData("base      = 0x81FFC000", "base      = 0xFFFFF000", "[thunks] 4096 thunks from 0xFFFFF000 run past 0xFFFFFFFF")]
    [InlineData("address   = 0x801B0F30", "address   = 0x81FFC010", "address 0x81FFC010 lies in the thunk pool 0x81FFC000-0x81FFFFFF")]
    [InlineData("[thunks]\nbase      = 0x81FFC000\ncount     = 4096", "thunks = { base = 0x81FFC000, count = 4096 }", "'thunks' must be written as a [thunks] table, not inline table")]
    public void RejectsBadThunkTables(string find, string replace, string message)
    {
        var text = ThunkTable.Replace("\r\n", "\n", StringComparison.Ordinal).Replace(find, replace, StringComparison.Ordinal);
        var error = Assert.Throws<InvalidDataException>(() => SitesManifest.Parse(text));
        Assert.Contains(message, error.Message);
    }

    [Theory]
    [InlineData("schema = 1", "", "missing 'schema'")]
    [InlineData("schema = 1", "schema = 2", "schema 2 is not supported")]
    [InlineData("schema = 1", "schema = \"1\"", "must be an integer")]
    [InlineData("schema = 1", "schema = 1\ncolour = 3", "unknown top-level key 'colour'")]
    [InlineData("schema = 1", "schema = 1\nthunks = 3", "'thunks' must be written as a [thunks] table, not integer")]
    [InlineData("vault     = \"entities/main-dol-layout\"", "colour = 1", "unknown site key 'colour'")]
    [InlineData("address   = 0x801FD620", "address   = 0x801FD622", "not 4-aligned")]
    [InlineData("address   = 0x801FD620", "address   = 0x1801FD620", "does not fit 32 bits")]
    [InlineData("address   = 0x801FD620", "address   = 0x801B0F30", "has 2 rows")]
    [InlineData("name      = \"sdk.__OSGetSystemTime\"", "name      = \"game.KSBattleMenu::Unpack\"", "starts with 'sdk.'")]
    [InlineData("name      = \"sdk.__OSGetSystemTime\"", "name      = \"sdk.\"", "starts with 'sdk.'")]
    [InlineData("name      = \"game.KSBattleMenu::Unpack\"", "name      = \"game.a b\"", "white space")]
    [InlineData("kind      = \"wrap\"", "kind      = \"hook\"", "is not platform, wrap or thunk")]
    [InlineData("kind      = \"wrap\"", "kind      = \"wrap\"\nbase = true", "belongs to platform rows")]
    [InlineData("provider  = \"OpgaPictures_Unpack\"", "", "missing 'provider'")]
    [InlineData("provider  = \"OpgaPictures_Unpack\"", "provider = \"\"", "'provider' is empty")]
    [InlineData("source    = \"hle/opga/menu_pictures.cpp\"", "", "missing 'source'")]
    [InlineData("signature = \"raw\"", "", "missing 'signature'")]
    [InlineData("effects   = \"full\"", "", "missing 'effects'")]
    [InlineData("effects   = \"full\"", "effects = \"some\"", "is not \"full\", \"eabi\"")]
    [InlineData("effects   = \"full\"", "effects = 3", "must be \"full\", \"eabi\" or an inline table")]
    [InlineData("effects   = \"full\"", "effects = { full = true, gpr_read = 1 }", "cannot be combined")]
    [InlineData("effects   = \"full\"", "effects = { full = true, precise = true }", "never precise")]
    [InlineData("effects   = \"full\"", "effects = { boundary = [\"complete_context\"], precise = true }", "never precise")]
    [InlineData("effects   = \"full\"", "effects = { boundary = [\"sometimes\"] }", "boundary flag \"sometimes\"")]
    [InlineData("effects   = \"full\"", "effects = { cr_read = 0x100 }", "does not fit 8 bits")]
    [InlineData("effects   = \"full\"", "effects = { gpr_reads = 1 }", "unknown effects key 'gpr_reads'")]
    [InlineData("thread    = \"job\"", "thread = \"audio\"", "is not game, job or interrupt")]
    [InlineData("users     = [\"runtime:menu-pictures\"]", "users = [1]", "holds strings only")]
    [InlineData("users     = [\"runtime:menu-pictures\"]", "users = \"x\"", "must be an array of strings")]
    [InlineData("users     = [\"runtime:menu-pictures\"]", "mkw = \"x\"", "'mkw' must be an integer")]
    public void RejectsInvalidRows(string original, string replacement, string message)
    {
        var text = TwoRows.Replace(original, replacement, StringComparison.Ordinal);
        Assert.NotEqual(TwoRows, text);
        var error = Assert.Throws<InvalidDataException>(() => SitesManifest.Parse(text, "sites.toml"));
        Assert.Contains(message, error.Message);
        Assert.StartsWith("sites.toml:", error.Message);
    }

    [Fact]
    public void DuplicateNamesAreRejected()
    {
        var text = TwoRows.Replace("game.KSBattleMenu::Unpack", "sdk.__OSGetSystemTime", StringComparison.Ordinal)
            .Replace("kind      = \"wrap\"", "kind      = \"platform\"", StringComparison.Ordinal);
        var error = Assert.Throws<InvalidDataException>(() => SitesManifest.Parse(text));
        Assert.Contains("name 'sdk.__OSGetSystemTime' is used by 2 rows (lines 3, 17)", error.Message);
    }

    [Fact]
    public void EveryErrorIsReportedAtOnce()
    {
        var text = TwoRows.Replace("kind      = \"wrap\"", "kind      = \"hook\"", StringComparison.Ordinal)
            .Replace("thread    = \"game\"", "thread    = \"audio\"", StringComparison.Ordinal);
        var error = Assert.Throws<InvalidDataException>(() => SitesManifest.Parse(text));
        Assert.Contains("audio", error.Message);
        Assert.Contains("hook", error.Message);
    }

    [Fact]
    public void TomlSyntaxErrorsSurfaceAsFormatErrors()
    {
        var error = Assert.Throws<InvalidDataException>(() => SitesManifest.Parse("schema = 1\n[[site]\n"));
        Assert.IsType<TomlException>(error.InnerException);
        Assert.StartsWith("sites.toml:2:", error.Message);
    }
}
