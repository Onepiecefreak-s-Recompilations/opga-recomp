using Translator.Core.Sites;

namespace Translator.Tests;

public sealed class SitesCheckerTests : IDisposable
{
    private readonly string _root = Path.Combine(Path.GetTempPath(), $"opga-check-sites-{Guid.NewGuid():N}");
    private readonly string _sources;

    private const string Manifest = """
        schema = 1

        [[site]]
        address   = 0x80001000
        name      = "sdk.OSDisableInterrupts"
        kind      = "platform"
        provider  = "OS_A"
        source    = "hle/os/os.cpp"
        signature = "raw"
        effects   = "full"
        base      = false
        mkw       = 0x801A0000
        thread    = "game"
        users     = []
        vault     = "entities/main-dol-layout"

        [[site]]
        address   = 0x80001010
        name      = "sdk.OS::Other"
        kind      = "platform"
        provider  = "OS_B"
        source    = "hle/os/os.cpp"
        signature = "raw"
        effects   = "full"
        base      = false
        mkw       = 0x801A0010
        thread    = "game"
        users     = []
        vault     = "entities/main-dol-layout"

        [[site]]
        address   = 0x80002000
        name      = "game.KSTopMenu::Credits"
        kind      = "wrap"
        provider  = "hub"
        source    = "mods/points/adventure.cpp"
        signature = "raw"
        effects   = "full"
        thread    = "game"
        users     = ["bundled:credits-skip"]
        vault     = "entities/main-dol-layout"

        """;

    public SitesCheckerTests()
    {
        _sources = Path.Combine(_root, "src");
        Directory.CreateDirectory(Path.Combine(_sources, "hle", "os"));
        Directory.CreateDirectory(Path.Combine(_sources, "mods", "points"));
        File.WriteAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), """
            void OS_A(CpuContext* ctx) { Helper(ctx); }
            void OS_B(CpuContext* ctx) { Helper(ctx); }
            OPGA_PLATFORM(0x80001000 /*mkw:801A0000*/, OS_A);
            OPGA_PLATFORM(0x80001010 /*mkw:801A0010*/, OS_B);
            """);
        File.WriteAllText(Path.Combine(_sources, "mods", "points", "adventure.cpp"), """
            void mods::points::BindAdventure() {
                HookHub::BindSite(site::game_KSTopMenu__Credits, &Adapter, "adventure", {&point});
            }
            """);
        File.WriteAllText(Path.Combine(_root, "MAP.txt"),
            "80001000 OSDisableInterrupts\n80001010 g_OS__Other\n80002000 g_KSTopMenu__Credits\n");
        File.WriteAllText(Path.Combine(_root, "mkw.txt"),
            "801a0000 RVL::OS::DisableInterrupts\n801a0010 OSSomethingElse\n");
        File.WriteAllText(Path.Combine(_root, "overrides.tsv"), "# header\n801A0010\t80001010\tGhidra: same body at 80001010\n");
        Directory.CreateDirectory(Path.Combine(_root, "wiki", "entities"));
        File.WriteAllText(Path.Combine(_root, "wiki", "entities", "main-dol-layout.md"), "page");
    }

    public void Dispose()
    {
        if (Directory.Exists(_root))
            Directory.Delete(_root, recursive: true);
    }

    private SitesCheckResult Check(Func<string, string>? edit = null)
    {
        var text = Manifest.Replace("\r\n", "\n", StringComparison.Ordinal);
        var sites = Path.Combine(_root, "sites.toml");
        File.WriteAllText(sites, edit?.Invoke(text) ?? text);
        return SitesChecker.Check(new SitesCheckOptions(sites, RuntimeSourceScan.Build(_sources),
            Path.Combine(_root, "MAP.txt"), Path.Combine(_root, "mkw.txt"), Path.Combine(_root, "overrides.tsv"),
            Path.Combine(_root, "wiki")));
    }

    private static SiteCheckRow Row(SitesCheckResult result, uint address) =>
        result.Rows.Single(row => row.Site.Address == address);

    [Fact]
    public void AcceptsNameMatchesOverridesAndHubRows()
    {
        var result = Check();
        Assert.True(Row(result, 0x80001000).Ok, string.Join("; ", Row(result, 0x80001000).Problems));
        Assert.Contains("name: OSDisableInterrupts = mkw:801A0000", Row(result, 0x80001000).Evidence);
        Assert.Contains("= OPGA_PLATFORM", Row(result, 0x80001000).Evidence);
        Assert.Contains("override: Ghidra: same body at 80001010", Row(result, 0x80001010).Evidence);
        Assert.Contains("OPGA-native: g_KSTopMenu__Credits", Row(result, 0x80002000).Evidence);
        Assert.Contains("= hub binding in mods/points/adventure.cpp", Row(result, 0x80002000).Evidence);
        Assert.Empty(result.Problems);
        Assert.Equal(0, result.Bad);
        Assert.Contains("\"sites\":3,\"ok\":3,\"bad\":0,\"platform\":2,\"wrap\":1", SitesChecker.SummaryJson(result));
    }

    [Fact]
    public void RejectsEachKindOfBadRow()
    {
        File.WriteAllText(Path.Combine(_root, "overrides.tsv"), "");
        var result = Check(text => text
            .Replace("name      = \"sdk.OSDisableInterrupts\"", "name      = \"sdk.OSDisable\"", StringComparison.Ordinal)
            .Replace("effects   = \"full\"\nthread    = \"game\"\nusers     = [\"bundled:credits-skip\"]\nvault     = \"entities/main-dol-layout\"",
                "effects   = { gpr_read = 0x8, precise = true }\nthread    = \"interrupt\"\nusers     = [\"bundled:credits-skip\"]\nvault = \"entities/none\"",
                StringComparison.Ordinal));

        Assert.Contains("name 'sdk.OSDisable', MAP.txt names the function 'sdk.OSDisableInterrupts'", Row(result, 0x80001000).Problems);
        Assert.Contains("name mismatch: OPGA 'OSOther' vs MKWii 'OSSomethingElse' (mkw:801A0010)", Row(result, 0x80001010).Problems);
        var wrap = Row(result, 0x80002000);
        Assert.Contains(wrap.Problems, static problem => problem.StartsWith("a wrap row keeps effects = \"full\""));
        Assert.Contains("thread = \"interrupt\" is for platform rows only", wrap.Problems);
        Assert.Contains("vault page 'entities/none' does not exist", wrap.Problems);
        Assert.Equal(3, result.Bad);
    }

    [Fact]
    public void AProviderWithoutARowAndARowOffTheMapAreBad()
    {
        var result = Check(text => text.Replace("address   = 0x80001010", "address   = 0x80001014", StringComparison.Ordinal));
        Assert.Contains("not a function start in MAP.txt", Row(result, 0x80001014).Problems);
        Assert.Contains(Row(result, 0x80001014).Problems, static problem => problem.Contains("no OPGA_PLATFORM line in the runtime sources"));
        Assert.Contains(result.Problems, static problem => problem == "0x80001010 (hle/os/os.cpp OS_B): an OPGA_PLATFORM line without a sites.toml row");
    }

    [Fact]
    public void ThunkRowsAreRejectedAndAnUnreadableManifestIsOneProblem()
    {
        var thunk = Check(text => text + "\n[[site]]\naddress = 0x80001010\nname = \"thunk.x\"\nkind = \"thunk\"\nsignature = \"raw\"\n");
        Assert.Single(thunk.Problems);
        Assert.Contains("has 2 rows", thunk.Problems[0]);

        var unique = Check(text => text + "\n[[site]]\naddress = 0x81FFC000\nname = \"thunk.x\"\nkind = \"thunk\"\nsignature = \"raw\"\n");
        Assert.Contains(SitesManifest.ThunkRowRefusal, Row(unique, 0x81FFC000).Problems);
    }

    // The runtime's constants as runtime/include/mods/thunks.h and mods/mod_ram.h spell them.
    private void WriteRuntimeHeaders(uint poolBase = 0x81FFC000, uint poolCount = 4096, uint arenaEnd = 0x81FFC000)
    {
        var mods = Path.Combine(_root, "include", "mods");
        Directory.CreateDirectory(mods);
        File.WriteAllText(Path.Combine(mods, "thunks.h"),
            $"inline constexpr uint32_t kPoolBase = 0x{poolBase:X8}u;\ninline constexpr uint32_t kPoolCount = {poolCount}u;\n" +
            "inline constexpr uint32_t kStride = 4u;\n");
        File.WriteAllText(Path.Combine(mods, "mod_ram.h"),
            "inline constexpr uint32_t kPhysicalBase = 0x01800000u;\ninline constexpr uint32_t kBase = 0x81800000u;\n" +
            $"inline constexpr uint32_t kSize = 0x00800000u;\ninline constexpr uint32_t kThunkPoolBase = 0x{arenaEnd:X8}u;\n" +
            "inline constexpr uint32_t kArenaBase = kBase;\n");
    }

    private static Func<string, string> WithThunks(string table = "base = 0x81FFC000\ncount = 4096") =>
        text => text.Replace("schema = 1\n", $"schema = 1\n\n[thunks]\n{table}\n", StringComparison.Ordinal);

    [Fact]
    public void TheThunkTableMatchesTheRuntime()
    {
        WriteRuntimeHeaders();
        var result = Check(WithThunks());
        Assert.Empty(result.Problems);
        Assert.Equal(0, result.Bad);
        Assert.Equal(new ThunkPool(0x81FFC000, 4096), result.Thunks);
        Assert.EndsWith(",\"base\":0,\"thunks\":4096}", SitesChecker.SummaryJson(result));
        // The pool is not a MAP.txt function start, and no row was checked for it.
        Assert.Equal(3, result.Rows.Count);
    }

    [Fact]
    public void TheThunkTableAndTheRuntimeMustBothHaveAPool()
    {
        var noHeader = Check(WithThunks());
        Assert.Contains(noHeader.Problems, static problem => problem.EndsWith("[thunks], but the runtime has no mods/thunks.h", StringComparison.Ordinal));

        WriteRuntimeHeaders();
        var noTable = Check();
        Assert.Contains("mods/thunks.h defines a thunk pool, but sites.toml has no [thunks] table", noTable.Problems);
        Assert.EndsWith(",\"thunks\":0}", SitesChecker.SummaryJson(noTable));
    }

    [Fact]
    public void TheThunkTableIsComparedWithTheRuntimeConstants()
    {
        WriteRuntimeHeaders();
        var other = Check(WithThunks("base = 0x81FFD000\ncount = 1024"));
        Assert.Contains(other.Problems, static problem => problem.EndsWith("mods/thunks.h kPoolBase is 0x81FFC000", StringComparison.Ordinal));
        Assert.Contains(other.Problems, static problem => problem.EndsWith("mods/thunks.h kPoolCount is 4096", StringComparison.Ordinal));
        Assert.Equal(2, other.Bad);
    }

    [Fact]
    public void ThePoolLiesInModRamAboveTheArena()
    {
        // A pool that reaches down into the runtime arena (the runtime agrees, mod_ram.h's arena does not).
        WriteRuntimeHeaders(poolBase: 0x81FF8000, poolCount: 4096);
        var overlap = Check(WithThunks("base = 0x81FF8000\ncount = 4096"));
        Assert.Contains(overlap.Problems, static problem =>
            problem.Contains("the pool overlaps the runtime arena 0x81800000-0x81FFBFFF", StringComparison.Ordinal));

        // A pool above mod RAM.
        WriteRuntimeHeaders(poolBase: 0x82000000, poolCount: 4096);
        var outside = Check(WithThunks("base = 0x82000000\ncount = 4096"));
        Assert.Contains(outside.Problems, static problem =>
            problem.Contains("the pool 0x82000000-0x82003FFF is not inside mod RAM 0x81800000-0x81FFFFFF", StringComparison.Ordinal));
        Assert.DoesNotContain(outside.Problems, static problem => problem.Contains("overlaps", StringComparison.Ordinal));
    }

    [Theory]
    [InlineData(0x80092F88u, "g_CharaParam__ChangeHp", "CharaParam::ChangeHp")]
    [InlineData(0x80003100u, "g___check_pad3", "__check_pad3")]
    [InlineData(0x802B6F64u, "g_GCRNA_SetPlaySw", "GCRNA_SetPlaySw")]
    [InlineData(0x801FD620u, "__OSGetSystemTime", "__OSGetSystemTime")]
    [InlineData(0x80000014u, null, "fn_80000014")]
    public void SourceNamesComeFromTheMap(uint address, string? mapName, string expected) =>
        Assert.Equal(expected, SiteNames.SourceName(address, mapName));

    [Theory]
    [InlineData("RVL::OS::DisableInterrupts", "OSDisableInterrupts")]
    [InlineData("GX::SetTevOp", "GXSetTevOp")]
    [InlineData("__OS::__Init", "__OSInit")]
    [InlineData("plain", "plain")]
    public void NormalizesMkwSymbolsLikeTheRebindTool(string name, string expected)
    {
        Assert.Equal(expected, SitesChecker.Normalize(name));
    }

    [Theory]
    [InlineData("g_OS__Other", "OSOther")]
    [InlineData("g___check_pad3", "__check_pad3")]
    [InlineData("OSFatal", "OSFatal")]
    public void ReadsMapNamesLikeTheRebindTool(string name, string expected)
    {
        Assert.Equal(expected, SitesChecker.OpgaName(name));
    }
}
