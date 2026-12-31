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
        Assert.Contains("thunk sites need mod RAM (phase 3)", Row(unique, 0x81FFC000).Problems);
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
