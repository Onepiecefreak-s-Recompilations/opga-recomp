using Translator.Core;
using Translator.Core.Sites;

namespace Translator.Tests;

public sealed class SitesNativeIndexTests : IDisposable
{
    private readonly string _root = Path.Combine(Path.GetTempPath(), $"opga-sites-index-{Guid.NewGuid():N}");
    private readonly string _sources;
    private readonly string _map;

    public SitesNativeIndexTests()
    {
        _sources = Path.Combine(_root, "src");
        Directory.CreateDirectory(Path.Combine(_sources, "hle", "os"));
        Directory.CreateDirectory(Path.Combine(_sources, "hle", "opga"));
        File.WriteAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), """
            uint32_t OS_Time(uint32_t low) { return low; }
            void OS_Raw(CpuContext* ctx) { Helper(ctx); }
            void OS_Fatal(CpuContext* ctx) { Helper(ctx); }
            PPC_NATIVE_OVERRIDE(80000010 /*mkw:801AAD7C*/, OS_Time, uint32_t, (uint32_t low), (low));
            REGISTER_NATIVE_FUNCTION(0x80000014, OS_Raw);
            REGISTER_NATIVE_WRAPPER_AS(0x80000018, OS_Fatal, "OS_Fatal");
            """);
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "credits.cpp"), """
            void Opga_Credits(CpuContext* ctx) { GuestFunctions::NextTranslation(0x80000020, ctx); }
            REGISTER_NATIVE_WRAPPER_AS(0x80000020, Opga_Credits, "Opga_Credits");
            """);
        _map = Path.Combine(_root, "MAP.txt");
        File.WriteAllText(_map, "80000010 __OSGetSystemTime\n80000014 OSRaw\n80000018 OSFatal\n80000020 g_KSTopMenu__Credits\n");
    }

    public void Dispose()
    {
        if (Directory.Exists(_root))
            Directory.Delete(_root, recursive: true);
    }

    private SitesManifest Generate() => SitesGenerator.Generate(new SitesGeneratorOptions(_sources, _map, null));

    private static SitesManifest Edit(SitesManifest manifest, uint address, Func<SiteRow, SiteRow?> edit) =>
        manifest with
        {
            Sites = manifest.Sites.Select(site => site.Address == address ? edit(site) : site)
                .Where(static site => site is not null).Select(static site => site!).ToArray()
        };

    [Fact]
    public void TheRowsGiveTheIndexTheScanGives()
    {
        var scan = RuntimeNativeIndexBuilder.Build(_sources);
        var manifest = Generate();
        Assert.Empty(SitesNativeIndex.CrossCheck(manifest, scan));

        var index = SitesNativeIndex.Resolve(manifest, scan, "sites.toml");
        Assert.Equal(scan.Registrations, index.Registrations);
        Assert.Equal(scan.VoidStubAbis, index.VoidStubAbis);
        Assert.Equal(scan.Effects.Length, index.Effects.Length);
        foreach (var (left, right) in scan.Effects.Zip(index.Effects))
        {
            Assert.Equal(left.Address, right.Address);
            Assert.Equal(left.IsPrecise, right.IsPrecise);
            Assert.True(SiteEffects.ContractsEqual(left.Contract, right.Contract));
        }

        // The serialized index, the form the launcher caches, is byte-identical.
        Assert.Equal(RuntimeNativeIndexFile.Serialize(scan, "d"), RuntimeNativeIndexFile.Serialize(index, "d"));
    }

    [Fact]
    public void EveryDifferenceNamesItsRow()
    {
        var scan = RuntimeNativeIndexBuilder.Build(_sources);
        var manifest = Generate();
        var edited = Edit(manifest, 0x80000010, static site => site with { Provider = "OS_Other", Source = "hle/os/other.cpp" });
        edited = Edit(edited, 0x80000014, static site => site with { Base = true });
        edited = Edit(edited, 0x80000018, static site => site with { Effects = SiteEffects.FromContract(
            new Translator.Core.Analysis.GuestAbiContract(8, 8, 8, 0, 0, 0, 0, 0, false, false, false, false, false, false,
                Translator.Core.Analysis.GuestCallBoundaryFlags.None, Array.Empty<uint>()), true) });
        edited = Edit(edited, 0x80000020, static _ => null);
        edited = edited with
        {
            Sites = [.. edited.Sites, new SiteRow(0x80000030, "sdk.Extra", SiteKind.Platform, "Extra", "hle/os/os.cpp", "raw",
                SiteEffects.Full, false, null, SiteThread.Game, [], null, Line: 99)]
        };

        var problems = SitesNativeIndex.CrossCheck(edited, scan);
        Assert.Contains(problems, static line => line.Contains("0x80000010 sdk.__OSGetSystemTime: provider 'OS_Other', the runtime registers 'OS_Time'"));
        Assert.Contains(problems, static line => line.Contains("0x80000010 sdk.__OSGetSystemTime: source 'hle/os/other.cpp'"));
        Assert.Contains(problems, static line => line.Contains("0x80000014 sdk.OSRaw: the runtime drops the guest body"));
        Assert.Contains(problems, static line => line.Contains("0x80000018 sdk.OSFatal: effects { gpr_read = 0x8") && line.Contains("the runtime's are \"full\""));
        Assert.Contains(problems, static line => line.StartsWith("0x80000020 (hle/opga/credits.cpp Opga_Credits): registered in the runtime but has no sites.toml row"));
        Assert.Contains(problems, static line => line == "sites.toml:99: 0x80000030 sdk.Extra: no registration in the runtime sources");
        Assert.Equal(6, problems.Count);

        var error = Assert.Throws<InvalidDataException>(() => SitesNativeIndex.Resolve(edited, scan, "projects/x/sites.toml"));
        Assert.Contains("projects/x/sites.toml does not match the runtime's registration macros (6 difference(s))", error.Message);
    }

    [Fact]
    public void TwoRegistrationsOnOneAddressAreAnError()
    {
        File.AppendAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), "\nREGISTER_NATIVE_FUNCTION(0x80000014, OS_Time);\n");
        var scan = RuntimeNativeIndexBuilder.Build(_sources);
        var manifest = SitesManifest.Parse("schema = 1\n");
        Assert.Contains(SitesNativeIndex.CrossCheck(manifest, scan),
            static line => line.StartsWith("0x80000014: registered 2 times in the runtime"));
    }

    [Fact]
    public void ThunkAndEabiRowsAreNotTranslatedYet()
    {
        var manifest = SitesManifest.Parse("""
            schema = 1
            [[site]]
            address = 0x81FFC000
            name = "thunk.pool"
            kind = "thunk"
            signature = "raw"
            [[site]]
            address = 0x80000010
            name = "sdk.A"
            kind = "platform"
            provider = "A"
            source = "a.cpp"
            signature = "raw"
            effects = "eabi"
            """);
        var error = Assert.Throws<InvalidDataException>(() => SitesNativeIndex.ToNativeIndex(manifest, []));
        Assert.Contains("0x81FFC000 thunk.pool: thunk sites need mod RAM (phase 3)", error.Message);
        Assert.Contains("0x80000010 sdk.A: effects = \"eabi\" is not supported", error.Message);
    }
}
