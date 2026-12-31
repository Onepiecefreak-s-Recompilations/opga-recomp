using Translator.Core.Sites;

namespace Translator.Tests;

/// <summary>
/// Mod system phase 0: the translator's side of the runtime site layer. The rows as the translation's only view of host
/// code (step 11), check-sites' scan of the runtime sources (OPGA_PLATFORM lines, provider effects, hub bindings) and
/// its differences, the site identifiers and the generated site table.
/// </summary>
public sealed class SiteLayerTests : IDisposable
{
    private readonly string _root = Path.Combine(Path.GetTempPath(), $"opga-site-layer-{Guid.NewGuid():N}");
    private readonly string _sources;

    private const string Manifest = """
        schema = 1

        [[site]]
        address   = 0x80000010
        name      = "sdk.OSGetTime"
        kind      = "platform"
        provider  = "OS_Time"
        source    = "hle/os/os.cpp"
        signature = "raw"
        effects   = "full"
        base      = false
        thread    = "game"
        users     = []

        [[site]]
        address   = 0x80000014
        name      = "sdk.OSFatal"
        kind      = "platform"
        provider  = "OS_Fatal"
        source    = "hle/os/os.cpp"
        signature = "raw"
        effects   = "full"
        base      = true
        thread    = "game"
        users     = []

        [[site]]
        address   = 0x80000020
        name      = "game.KSBattleMenu::OpenPortraits"
        kind      = "wrap"
        provider  = "hub"
        source    = "hle/opga/menu_pictures.cpp"
        signature = "raw"
        effects   = "full"
        thread    = "game"
        users     = ["runtime:menu-pictures"]
        """;

    public SiteLayerTests()
    {
        _sources = Path.Combine(_root, "src");
        Directory.CreateDirectory(Path.Combine(_sources, "hle", "os"));
        Directory.CreateDirectory(Path.Combine(_sources, "hle", "opga"));
        File.WriteAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), """
            void OS_Time(CpuContext* ctx) { Helper(ctx); }
            void OS_Fatal(CpuContext* ctx) { Helper(ctx); }
            OPGA_PLATFORM(0x80000010 /*mkw:801AAD7C*/, OS_Time);
            OPGA_PLATFORM_BASE(0x80000014, OS_Fatal);
            """);
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), """
            OPGA_SITE(game_KSBattleMenu__OpenPortraits)
            extern "C" void OpgaPictures_Open(CpuContext* ctx) { mods::Sites::Base(mods::site::game_KSBattleMenu__OpenPortraits)(ctx); }
            void mods::integrated::AttachMenuPictures() {
                Sites::Attach(site::game_KSBattleMenu__OpenPortraits, &OpgaPictures_Open, "OpgaPictures_Open");
            }
            """);
    }

    public void Dispose()
    {
        if (Directory.Exists(_root))
            Directory.Delete(_root, recursive: true);
    }

    [Fact]
    public void TheIndexIsTheRows()
    {
        // The translation reads only sites.toml: every row is a binding, a platform row without base = true drops
        // its body, and the effects are the rows'.
        var index = SiteIndex.From(SitesManifest.Parse(Manifest));
        Assert.Equal(
            [new SiteBinding(0x80000010, "OS_Time", "hle/os/os.cpp", ExcludesBaseTranslation: true, IsPlatform: true),
             new SiteBinding(0x80000014, "OS_Fatal", "hle/os/os.cpp", ExcludesBaseTranslation: false, IsPlatform: true),
             new SiteBinding(0x80000020, "hub", "hle/opga/menu_pictures.cpp", ExcludesBaseTranslation: false, IsPlatform: false)],
            index.Bindings);
        Assert.Equal([0x80000010u, 0x80000014u, 0x80000020u], index.Effects.Select(static entry => entry.Address));
        Assert.All(index.Effects, static entry => Assert.False(entry.IsPrecise));
        Assert.Equal(3, index.ToGuestEffectSet().ConservativeContracts.Count);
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
        var error = Assert.Throws<InvalidDataException>(() => SiteIndex.From(manifest));
        Assert.Contains("0x81FFC000 thunk.pool: thunk sites need mod RAM (phase 3)", error.Message);
        Assert.Contains("0x80000010 sdk.A: effects = \"eabi\" is not supported", error.Message);
    }

    [Fact]
    public void TheScanReadsOpgaPlatformAndTheHubBindings()
    {
        var scan = RuntimeSourceScan.Build(_sources);

        Assert.Equal(
            [new PlatformRegistration(0x80000010, "OS_Time", "hle/os/os.cpp", KeepsBase: false),
             new PlatformRegistration(0x80000014, "OS_Fatal", "hle/os/os.cpp", KeepsBase: true)],
            scan.Registrations);

        // A CpuContext* provider that passes the context on is "full".
        Assert.Equal(SiteEffects.Full, SiteEffects.FromContract(
            Assert.Single(scan.Effects, static entry => entry.Address == 0x80000010).Contract, false));
        Assert.False(Assert.Single(scan.Effects, static entry => entry.Address == 0x80000014).IsPrecise);

        // A typed provider is analyzed from its definition.
        File.WriteAllText(Path.Combine(_sources, "hle", "os", "typed.cpp"), """
            uint32_t OS_Typed(uint32_t low) { return low; }
            OPGA_PLATFORM(0x80000030, OS_Typed);
            """);
        var typed = Assert.Single(RuntimeSourceScan.Build(_sources).Effects, static entry => entry.Address == 0x80000030);
        Assert.True(typed.IsPrecise);
        Assert.Equal(1u << 3, typed.Contract.GprReadBeforeWriteMask);
        File.Delete(Path.Combine(_sources, "hle", "os", "typed.cpp"));

        Assert.Equal([new RuntimeSiteAttachment("game_KSBattleMenu__OpenPortraits", "hle/opga/menu_pictures.cpp")],
            scan.Attachments);
        Assert.Empty(scan.Differences(SitesManifest.Parse(Manifest)));
    }

    [Fact]
    public void AnOpgaPlatformAddressMustBeUpperCaseHex()
    {
        File.AppendAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), "\nOPGA_PLATFORM(0x8000001c, OS_Time);\n");
        var error = Assert.Throws<InvalidDataException>(() => RuntimeSourceScan.Build(_sources));
        Assert.Contains("OPGA_PLATFORM(0x8000001c, OS_Time)", error.Message);
    }

    [Fact]
    public void EveryDifferenceNamesItsRow()
    {
        var manifest = SitesManifest.Parse(Manifest);
        static SitesManifest Edit(SitesManifest manifest, uint address, Func<SiteRow, SiteRow?> edit) =>
            manifest with
            {
                Sites = manifest.Sites.Select(site => site.Address == address ? edit(site) : site)
                    .Where(static site => site is not null).Select(static site => site!).ToArray()
            };
        var edited = Edit(manifest, 0x80000010, static site => site with { Provider = "OS_Other", Source = "hle/os/other.cpp" });
        edited = Edit(edited, 0x80000014, static site => site with
        {
            Base = false,
            Effects = SiteEffects.FromContract(new Translator.Core.Analysis.GuestAbiContract(8, 8, 8, 0, 0, 0, 0, 0, false,
                false, false, false, false, false, Translator.Core.Analysis.GuestCallBoundaryFlags.None, Array.Empty<uint>()), true)
        });
        edited = edited with
        {
            Sites = [.. edited.Sites, new SiteRow(0x80000030, "sdk.Extra", SiteKind.Platform, "Extra", "hle/os/os.cpp", "raw",
                SiteEffects.Full, false, null, SiteThread.Game, [], null, Line: 99)]
        };

        var problems = RuntimeSourceScan.Build(_sources).Differences(edited).Select(static difference => difference.Message).ToArray();
        Assert.Contains(problems, static line => line.Contains("0x80000010 sdk.OSGetTime: provider 'OS_Other', the OPGA_PLATFORM line names 'OS_Time'"));
        Assert.Contains(problems, static line => line.Contains("0x80000010 sdk.OSGetTime: source 'hle/os/other.cpp', the OPGA_PLATFORM line is in 'hle/os/os.cpp'"));
        Assert.Contains(problems, static line => line.Contains("0x80000014 sdk.OSFatal: the provider is OPGA_PLATFORM_BASE (the guest body stays), the row has no base = true"));
        Assert.Contains(problems, static line => line.Contains("0x80000014 sdk.OSFatal: effects { gpr_read = 0x8") && line.Contains("the provider's are \"full\""));
        Assert.Contains(problems, static line => line == "sites.toml:99: 0x80000030 sdk.Extra: no OPGA_PLATFORM line in the runtime sources");
        Assert.Equal(5, problems.Length);

        // A line without a row, and two lines on one address.
        File.AppendAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), "\nOPGA_PLATFORM(0x80000040, OS_Time);\nOPGA_PLATFORM(0x80000014, OS_Time);\n");
        problems = RuntimeSourceScan.Build(_sources).Differences(manifest).Select(static difference => difference.Message).ToArray();
        Assert.Contains(problems, static line => line == "0x80000040 (hle/os/os.cpp OS_Time): an OPGA_PLATFORM line without a sites.toml row");
        Assert.Contains(problems, static line => line.StartsWith("0x80000014: 2 OPGA_PLATFORM lines", StringComparison.Ordinal));
    }

    [Fact]
    public void AHubRowNeedsAHubBindingInItsSource()
    {
        var manifest = SitesManifest.Parse(Manifest);

        // No binding: an error.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), "void Nothing() {}\n");
        Assert.Contains(RuntimeSourceScan.Build(_sources).Differences(manifest), static difference =>
            difference.Message.Contains("0x80000020 game.KSBattleMenu::OpenPortraits: provider \"hub\", but no HookHub::AttachRuntime, HookHub::BindSite or Sites::Attach(mods::site::game_KSBattleMenu__OpenPortraits"));

        // Bound from another file than the row's source.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "other.cpp"),
            "void A() { Sites::Attach(site::game_KSBattleMenu__OpenPortraits, &B, \"B\"); }\n");
        Assert.Contains(RuntimeSourceScan.Build(_sources).Differences(manifest), static difference =>
            difference.Message.Contains("source 'hle/opga/menu_pictures.cpp', the hub binding of mods::site::game_KSBattleMenu__OpenPortraits is in 'hle/opga/other.cpp'"));

        // An OPGA_PLATFORM line on a wrap row, a wrap row that is not hub, and bindings of a row that is not hub or of
        // no row at all.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), """
            void Old(CpuContext* ctx) { Helper(ctx); }
            OPGA_PLATFORM(0x80000020, Old);
            void A() { Sites::Attach(mods::site::sdk_OSFatal, &B, "B"); Sites::Attach(site::game_Nothing, &B, "B"); }
            """);
        File.Delete(Path.Combine(_sources, "hle", "opga", "other.cpp"));
        var problems = RuntimeSourceScan.Build(_sources).Differences(manifest).Select(static difference => difference.Message).ToArray();
        Assert.Contains(problems, static line => line.Contains("0x80000020 game.KSBattleMenu::OpenPortraits: a wrap row, but the runtime has an OPGA_PLATFORM line for it (hle/opga/menu_pictures.cpp Old)"));
        Assert.Contains(problems, static line => line.Contains("0x80000014 sdk.OSFatal: hle/opga/menu_pictures.cpp binds it through the Hook Hub, but its provider is 'OS_Fatal'"));
        Assert.Contains(problems, static line => line == "hle/opga/menu_pictures.cpp: a hub binding of game_Nothing names no sites.toml row");
        var notHub = SitesManifest.Parse(Manifest.Replace("provider  = \"hub\"", "provider  = \"Gone\"", StringComparison.Ordinal));
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), "void Nothing() {}\n");
        Assert.Contains(RuntimeSourceScan.Build(_sources).Differences(notHub), static difference =>
            difference.Message.EndsWith("0x80000020 game.KSBattleMenu::OpenPortraits: a wrap row needs provider = \"hub\" (the Hook Hub binds it)", StringComparison.Ordinal));
    }

    [Fact]
    public void TheHookHubsBindingsAcceptAHubRow()
    {
        // An integrated fix binds its site with HookHub::AttachRuntime, a hook point group with HookHub::BindSite
        // (possibly in another file than the row's source); the hub's own loop attaches *row.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), """
            void mods::integrated::AttachMenuPictures() {
                HookHub::AttachRuntime(site::game_KSBattleMenu__OpenPortraits, &OpgaPictures_Open, "OpgaPictures_Open");
            }
            """);
        Directory.CreateDirectory(Path.Combine(_sources, "mods", "points"));
        File.WriteAllText(Path.Combine(_sources, "mods", "points", "menu.cpp"), """
            void mods::points::BindMenu() {
                mods::HookHub::BindSite(mods::site::game_KSBattleMenu__OpenPortraits, &Adapter, "menu", {&point});
            }
            """);
        File.WriteAllText(Path.Combine(_sources, "mods", "hook_hub.cpp"), """
            void HookHub::AttachRuntime(const Site& site, SiteEntry handler, const char* name) {}
            void HookHub::Freeze() { for (const Site* row : rows) Sites::Attach(*row, top, name); }
            """);
        var scan = RuntimeSourceScan.Build(_sources);
        Assert.Equal(
            [new RuntimeSiteAttachment("game_KSBattleMenu__OpenPortraits", "hle/opga/menu_pictures.cpp"),
             new RuntimeSiteAttachment("game_KSBattleMenu__OpenPortraits", "mods/points/menu.cpp")],
            scan.Attachments);
        Assert.Empty(scan.Differences(SitesManifest.Parse(Manifest)));

        // Bound only from a file that is not the row's source: the row must name a file that binds it.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), "void Nothing() {}\n");
        Assert.Contains(RuntimeSourceScan.Build(_sources).Differences(SitesManifest.Parse(Manifest)),
            static difference => difference.Message.Contains("the hub binding of mods::site::game_KSBattleMenu__OpenPortraits is in 'mods/points/menu.cpp'"));
    }

    [Fact]
    public void HubIsForWrapAndThunkRows()
    {
        var error = Assert.Throws<InvalidDataException>(() => SitesManifest.Parse(Manifest.Replace(
            "provider  = \"OS_Time\"", "provider  = \"hub\"", StringComparison.Ordinal)));
        Assert.Contains("provider \"hub\" (attached at run time by Sites::Attach) is for wrap and thunk rows", error.Message);
    }

    [Theory]
    [InlineData("game.KSBattleMenu::OpenPortraits", "game_KSBattleMenu__OpenPortraits")]
    [InlineData("sdk.__OSGetSystemTime", "sdk___OSGetSystemTime")]
    [InlineData("sdk.OSReport@801F9E44", "sdk_OSReport_at_801F9E44")]
    [InlineData("game.A::B::C", "game_A__B__C")]
    [InlineData("game.op<", "game_op_x3C_")]
    public void SiteNamesBecomeCppIdentifiers(string name, string identifier) =>
        Assert.Equal(identifier, SiteIdentifiers.Of(name));

    [Fact]
    public void TwoNamesWithOneIdentifierAreAnError()
    {
        var text = Manifest + """


            [[site]]
            address   = 0x80000024
            name      = "game.KSBattleMenu__OpenPortraits"
            kind      = "wrap"
            provider  = "hub"
            source    = "hle/opga/menu_pictures.cpp"
            signature = "raw"
            effects   = "full"
            """;
        var error = Assert.Throws<InvalidDataException>(() => SitesManifest.Parse(text));
        Assert.Contains("give the same C++ identifier 'game_KSBattleMenu__OpenPortraits'", error.Message);
    }

    [Fact]
    public void TheSiteTableLinksOpgaPlatformProvidersAndHubEntries()
    {
        var manifest = SitesManifest.Parse(Manifest);
        var files = SitesTableEmitter.Render(manifest, Manifest);

        var header = Assert.Single(files, static file => file.RelativePath == "sites/sites.h");
        Assert.False(header.Compile);
        Assert.Contains("#define OPGA_SITE_COUNT 3u", header.Content);
        Assert.Contains("extern const ::mods::Site game_KSBattleMenu__OpenPortraits;  // 0x80000020 wrap", header.Content);

        var table = Assert.Single(files, static file => file.RelativePath == "sites/sites_table.cpp");
        Assert.True(table.Compile);
        Assert.Contains("extern const ::mods::PlatformProvider opga_platform_0x80000010;", table.Content);
        Assert.Contains("extern const ::mods::PlatformProvider opga_platform_0x80000014;", table.Content);
        Assert.DoesNotContain("opga_platform_0x80000020", table.Content);
        Assert.Contains(
            "const ::mods::Site sdk_OSFatal{0x80000014u, 1u, \"sdk.OSFatal\", \"sdk_OSFatal\", ::mods::SiteKind::Platform, " +
            "::mods::SiteThread::Game, true, false, \"OS_Fatal\", \"hle/os/os.cpp\", \"raw\", &::opga_platform_0x80000014, nullptr};",
            table.Content);
        Assert.Contains(
            "const ::mods::Site game_KSBattleMenu__OpenPortraits{0x80000020u, 2u, \"game.KSBattleMenu::OpenPortraits\", " +
            "\"game_KSBattleMenu__OpenPortraits\", ::mods::SiteKind::Wrap, ::mods::SiteThread::Game, false, true, \"hub\", " +
            "\"hle/opga/menu_pictures.cpp\", \"raw\", nullptr, &::mods::detail::WrapEntry<2u>};",
            table.Content);
        Assert.Contains("::mods::SiteEntry opga_site_slots[3] = {};", table.Content);
        Assert.Contains("const ::mods::detail::SiteTableRegistrar kOpgaSiteTableRegistrar(&kOpgaSiteTable);", table.Content);
    }
}
