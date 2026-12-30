using Translator.Core;
using Translator.Core.Sites;

namespace Translator.Tests;

public sealed class SitesCheckerTests : IDisposable
{
    private readonly string _root = Path.Combine(Path.GetTempPath(), $"opga-check-sites-{Guid.NewGuid():N}");
    private readonly string _sources;

    public SitesCheckerTests()
    {
        _sources = Path.Combine(_root, "src");
        Directory.CreateDirectory(Path.Combine(_sources, "hle", "os"));
        Directory.CreateDirectory(Path.Combine(_sources, "hle", "opga"));
        File.WriteAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), """
            void OS_A(CpuContext* ctx) { Helper(ctx); }
            void OS_B(CpuContext* ctx) { Helper(ctx); }
            void OS_C(CpuContext* ctx) { Helper(ctx); }
            REGISTER_NATIVE_FUNCTION(0x80001000 /*mkw:801A0000*/, OS_A);
            REGISTER_NATIVE_FUNCTION(0x80001010 /*mkw:801A0010*/, OS_B);
            REGISTER_NATIVE_FUNCTION(0x80000100, OS_C);
            """);
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "credits.cpp"), """
            void Opga_Credits(CpuContext* ctx) { GuestFunctions::NextTranslation(0x80002000, ctx); }
            REGISTER_NATIVE_WRAPPER_AS(0x80002000, Opga_Credits, "Opga_Credits");
            """);
        File.WriteAllText(Path.Combine(_root, "MAP.txt"),
            "80001000 OSDisableInterrupts\n80001010 g_OS__Other\n80002000 g_KSTopMenu__Credits\n");
        File.WriteAllText(Path.Combine(_root, "mkw.txt"),
            "801a0000 RVL::OS::DisableInterrupts\n801a0010 OSSomethingElse\n");
        File.WriteAllText(Path.Combine(_root, "overrides.tsv"), "# header\n801A0010\t80001010\tGhidra: same body at 80001010\n");
        File.WriteAllText(Path.Combine(_root, "native_entries.tsv"), "# header\n80000100\tslot\tlow-memory slot\n80000200\tslot\tunused\n");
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
        var manifest = SitesGenerator.Generate(new SitesGeneratorOptions(_sources, Path.Combine(_root, "MAP.txt"), null));
        var text = manifest.Serialize();
        var sites = Path.Combine(_root, "sites.toml");
        File.WriteAllText(sites, edit?.Invoke(text) ?? text);
        return SitesChecker.Check(new SitesCheckOptions(sites, RuntimeNativeIndexBuilder.Build(_sources),
            Path.Combine(_root, "MAP.txt"), Path.Combine(_root, "mkw.txt"), Path.Combine(_root, "overrides.tsv"),
            Path.Combine(_root, "native_entries.tsv"), Path.Combine(_root, "wiki")));
    }

    private static SiteCheckRow Row(SitesCheckResult result, uint address) =>
        result.Rows.Single(row => row.Site.Address == address);

    [Fact]
    public void AcceptsNameMatchesOverridesAndNativeSlots()
    {
        var result = Check();
        Assert.True(Row(result, 0x80001000).Ok, string.Join("; ", Row(result, 0x80001000).Problems));
        Assert.Contains("name: OSDisableInterrupts = mkw:801A0000", Row(result, 0x80001000).Evidence);
        Assert.Contains("override: Ghidra: same body at 80001010", Row(result, 0x80001010).Evidence);
        Assert.Contains("slot: low-memory slot", Row(result, 0x80000100).Evidence);
        Assert.Contains("OPGA-native: g_KSTopMenu__Credits", Row(result, 0x80002000).Evidence);
        // The one bad item is the native entry that no site uses.
        Assert.Equal(["80000200 native_entries.tsv entry with no OPGA-native site (slot)"], result.Problems);
        Assert.Equal(1, result.Bad);
        Assert.Contains("\"sites\":4,\"ok\":4,\"bad\":1,\"platform\":3,\"wrap\":1", SitesChecker.SummaryJson(result));
    }

    [Fact]
    public void RejectsEachKindOfBadRow()
    {
        File.WriteAllText(Path.Combine(_root, "native_entries.tsv"), "80000100\tslot\tlow-memory slot\n");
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
        Assert.Contains(wrap.Problems, static problem => problem.Contains("the runtime's are \"full\""));
        Assert.Equal(3, result.Bad);
    }

    [Fact]
    public void ARegistrationWithoutARowAndARowOffTheMapAreBad()
    {
        var result = Check(text => text.Replace("address   = 0x80002000", "address   = 0x80002004", StringComparison.Ordinal));
        Assert.Contains("not a function start in MAP.txt", Row(result, 0x80002004).Problems);
        Assert.Contains(Row(result, 0x80002004).Problems, static problem => problem.Contains("no registration in the runtime sources"));
        Assert.Contains(result.Problems, static problem => problem.StartsWith("0x80002000 (hle/opga/credits.cpp Opga_Credits): registered in the runtime but has no sites.toml row"));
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
