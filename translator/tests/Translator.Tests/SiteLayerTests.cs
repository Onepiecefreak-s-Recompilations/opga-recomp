using Translator.Core;
using Translator.Core.Sites;

namespace Translator.Tests;

/// <summary>
/// Mod system phase 0, step 5: the translator's side of the runtime site layer. OPGA_PLATFORM and Sites::Attach in
/// the scan, <c>provider = "hub"</c> rows in the cross-check, the site identifiers, the generated site table and
/// emit-sites as a diff that never rewrites hand-written rows.
/// </summary>
public sealed class SiteLayerTests : IDisposable
{
    private readonly string _root = Path.Combine(Path.GetTempPath(), $"opga-site-layer-{Guid.NewGuid():N}");
    private readonly string _sources;
    private readonly string _map;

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
        _map = Path.Combine(_root, "MAP.txt");
        File.WriteAllText(_map, "80000010 OSGetTime\n80000014 OSFatal\n80000020 g_KSBattleMenu__OpenPortraits\n");
    }

    public void Dispose()
    {
        if (Directory.Exists(_root))
            Directory.Delete(_root, recursive: true);
    }

    [Fact]
    public void TheScanReadsOpgaPlatformAndSitesAttach()
    {
        var scan = RuntimeNativeIndexBuilder.Build(_sources);

        var time = Assert.Single(scan.Registrations, static registration => registration.Address == 0x80000010);
        Assert.Equal(new RuntimeNativeRegistration(0x80000010, "OS_Time", "hle/os/os.cpp", false, true, IsSiteProvider: true), time);
        var fatal = Assert.Single(scan.Registrations, static registration => registration.Address == 0x80000014);
        Assert.False(fatal.ExcludesBaseTranslation);
        Assert.True(fatal.IsSiteProvider);
        Assert.Equal(2, scan.Registrations.Length);

        // Effects as REGISTER_NATIVE_FUNCTION's: a CpuContext* provider that passes the context on is "full".
        Assert.Equal(SiteEffects.Full, SiteEffects.FromContract(
            Assert.Single(scan.Effects, static entry => entry.Address == 0x80000010).Contract, false));
        Assert.False(Assert.Single(scan.Effects, static entry => entry.Address == 0x80000014).IsPrecise);

        // A typed provider is analyzed from its definition, as REGISTER_NATIVE_FUNCTION's are.
        File.WriteAllText(Path.Combine(_sources, "hle", "os", "typed.cpp"), """
            uint32_t OS_Typed(uint32_t low) { return low; }
            OPGA_PLATFORM(0x80000030, OS_Typed);
            """);
        File.WriteAllText(Path.Combine(_sources, "hle", "os", "typed_old.cpp"), """
            uint32_t OS_TypedOld(uint32_t low) { return low; }
            REGISTER_NATIVE_FUNCTION(0x80000034, OS_TypedOld);
            """);
        var typed = RuntimeNativeIndexBuilder.Build(_sources).Effects;
        var platformEffects = Assert.Single(typed, static entry => entry.Address == 0x80000030);
        var macroEffects = Assert.Single(typed, static entry => entry.Address == 0x80000034);
        Assert.True(platformEffects.IsPrecise);
        Assert.True(SiteEffects.ContractsEqual(macroEffects.Contract, platformEffects.Contract));
        File.Delete(Path.Combine(_sources, "hle", "os", "typed.cpp"));
        File.Delete(Path.Combine(_sources, "hle", "os", "typed_old.cpp"));

        Assert.Equal([new RuntimeSiteAttachment("game_KSBattleMenu__OpenPortraits", "hle/opga/menu_pictures.cpp")],
            scan.SiteAttachments);

        // The cached form keeps both facts.
        var path = Path.Combine(_root, "native-index.json");
        RuntimeNativeIndexFile.Write(path, scan, "digest");
        Assert.True(RuntimeNativeIndexFile.TryLoad(path, "digest", out var loaded, out var reason), reason);
        Assert.Equal(scan.Registrations, loaded.Registrations);
        Assert.Equal(scan.SiteAttachments, loaded.SiteAttachments);
    }

    [Fact]
    public void AnOpgaPlatformAddressMustBeUpperCaseHex()
    {
        File.AppendAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), "\nOPGA_PLATFORM(0x8000001c, OS_Time);\n");
        var error = Assert.Throws<InvalidDataException>(() => RuntimeNativeIndexBuilder.Build(_sources));
        Assert.Contains("OPGA_PLATFORM(0x8000001c, OS_Time)", error.Message);
    }

    [Fact]
    public void AHubRowNeedsSitesAttachAndNoMacro()
    {
        var manifest = SitesManifest.Parse(Manifest);
        var scan = RuntimeNativeIndexBuilder.Build(_sources);
        Assert.Empty(SitesNativeIndex.CrossCheck(manifest, scan));

        // The rows give the translator a native at the hub site, as the old wrapper macro did; the flags carry over.
        var index = SitesNativeIndex.Resolve(manifest, scan, "sites.toml");
        var hub = Assert.Single(index.Registrations, static registration => registration.Address == 0x80000020);
        Assert.False(hub.ExcludesBaseTranslation);
        Assert.True(Assert.Single(index.Registrations, static registration => registration.Address == 0x80000010).IsSiteProvider);

        // No Sites::Attach: an error.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), "void Nothing() {}\n");
        var bare = RuntimeNativeIndexBuilder.Build(_sources);
        Assert.Contains(SitesNativeIndex.CrossCheck(manifest, bare), static line =>
            line.Contains("0x80000020 game.KSBattleMenu::OpenPortraits: provider \"hub\", but no HookHub::AttachRuntime, HookHub::BindSite or Sites::Attach(mods::site::game_KSBattleMenu__OpenPortraits"));

        // Attached from another file than the row's source.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "other.cpp"),
            "void A() { Sites::Attach(site::game_KSBattleMenu__OpenPortraits, &B, \"B\"); }\n");
        Assert.Contains(SitesNativeIndex.CrossCheck(manifest, RuntimeNativeIndexBuilder.Build(_sources)), static line =>
            line.Contains("source 'hle/opga/menu_pictures.cpp', the hub binding of mods::site::game_KSBattleMenu__OpenPortraits is in 'hle/opga/other.cpp'"));

        // A macro on a hub row, and an attachment of a row that is not hub or of no row at all.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), """
            void Old(CpuContext* ctx) { Helper(ctx); }
            REGISTER_NATIVE_WRAPPER_AS(0x80000020, Old, "Old");
            void A() { Sites::Attach(mods::site::sdk_OSFatal, &B, "B"); Sites::Attach(site::game_Nothing, &B, "B"); }
            """);
        File.Delete(Path.Combine(_sources, "hle", "opga", "other.cpp"));
        var problems = SitesNativeIndex.CrossCheck(manifest, RuntimeNativeIndexBuilder.Build(_sources));
        Assert.Contains(problems, static line => line.Contains("provider \"hub\" (attached at run time), but the runtime registers it with a macro (hle/opga/menu_pictures.cpp Old)"));
        Assert.Contains(problems, static line => line.Contains("0x80000014 sdk.OSFatal: hle/opga/menu_pictures.cpp binds it through the Hook Hub, but its provider is 'OS_Fatal'"));
        Assert.Contains(problems, static line => line == "hle/opga/menu_pictures.cpp: a hub binding of game_Nothing names no sites.toml row");
    }

    [Fact]
    public void TheHookHubsBindingsAcceptAHubRow()
    {
        // Step 7: an integrated fix binds its site with HookHub::AttachRuntime, a hook point group with
        // HookHub::BindSite (possibly in another file than the row's source); the hub's own loop attaches *row.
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
        var scan = RuntimeNativeIndexBuilder.Build(_sources);
        Assert.Equal(
            [new RuntimeSiteAttachment("game_KSBattleMenu__OpenPortraits", "hle/opga/menu_pictures.cpp"),
             new RuntimeSiteAttachment("game_KSBattleMenu__OpenPortraits", "mods/points/menu.cpp")],
            scan.SiteAttachments);
        Assert.Empty(SitesNativeIndex.CrossCheck(SitesManifest.Parse(Manifest), scan));

        // Bound only from a file that is not the row's source: the row must name a file that binds it.
        File.WriteAllText(Path.Combine(_sources, "hle", "opga", "menu_pictures.cpp"), "void Nothing() {}\n");
        Assert.Contains(SitesNativeIndex.CrossCheck(SitesManifest.Parse(Manifest), RuntimeNativeIndexBuilder.Build(_sources)),
            static line => line.Contains("the hub binding of mods::site::game_KSBattleMenu__OpenPortraits is in 'mods/points/menu.cpp'"));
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
        var files = SitesTableEmitter.Render(manifest, RuntimeNativeIndexBuilder.Build(_sources), Manifest);

        var header = Assert.Single(files, static file => file.RelativePath == "sites/sites.h");
        Assert.False(header.Compile);
        Assert.Contains("#define OPGA_SITE_COUNT 3u", header.Content);
        Assert.Contains("extern const ::mods::Site game_KSBattleMenu__OpenPortraits;  // 0x80000020 wrap", header.Content);

        var table = Assert.Single(files, static file => file.RelativePath == "sites/sites_table.cpp");
        Assert.True(table.Compile);
        Assert.Contains("extern const ::mods::PlatformProvider opga_platform_0x80000010;", table.Content);
        Assert.Contains("extern const ::mods::PlatformProvider opga_platform_0x80000014;", table.Content);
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

        // A row still on an old macro is listed without a provider reference.
        File.WriteAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), """
            void OS_Time(CpuContext* ctx) { Helper(ctx); }
            void OS_Fatal(CpuContext* ctx) { Helper(ctx); }
            REGISTER_NATIVE_FUNCTION(0x80000010, OS_Time);
            REGISTER_NATIVE_WRAPPER_AS(0x80000014, OS_Fatal, "OS_Fatal");
            """);
        var old = SitesTableEmitter.Render(manifest, RuntimeNativeIndexBuilder.Build(_sources), Manifest)
            .Single(static file => file.Compile).Content;
        Assert.DoesNotContain("opga_platform_", old);
    }

    [Fact]
    public void EmitSitesComparesAndMergesWithoutTouchingHandWrittenRows()
    {
        // CRLF whatever the checkout gives the raw string literal.
        var text = Manifest.Replace("\r\n", "\n", StringComparison.Ordinal).Replace("\n", "\r\n", StringComparison.Ordinal) + "\r\n";
        var current = SitesManifest.Parse(text);
        var scanned = SitesGenerator.Generate(new SitesGeneratorOptions(_sources, _map, null));

        // The hub row has no macro and is expected; the hand-written signature and users of the others may differ.
        var diff = SitesGenerator.Diff(current, scanned);
        Assert.True(diff.RowsAgree);
        Assert.Equal(1, diff.Hub);
        Assert.Empty(diff.Missing);

        // A macro the file lacks is reported, and --merge adds just that row, in address order.
        File.AppendAllText(Path.Combine(_sources, "hle", "os", "os.cpp"), "\nvoid OS_Tick(CpuContext* ctx) { Helper(ctx); }\nOPGA_PLATFORM(0x80000018, OS_Tick);\n");
        File.WriteAllText(_map, File.ReadAllText(_map) + "80000018 OSTick\n");
        scanned = SitesGenerator.Generate(new SitesGeneratorOptions(_sources, _map, null));
        diff = SitesGenerator.Diff(current, scanned);
        Assert.False(diff.RowsAgree);
        var missing = Assert.Single(diff.Missing);
        Assert.Equal("sdk.OSTick", missing.Name);

        var merged = SitesGenerator.Merge(text, current, diff.Missing);
        Assert.StartsWith(text[..text.IndexOf("[[site]]\r\naddress   = 0x80000020", StringComparison.Ordinal)], merged);
        Assert.EndsWith(text[text.IndexOf("[[site]]\r\naddress   = 0x80000020", StringComparison.Ordinal)..], merged);
        Assert.DoesNotContain("\n", merged.Replace("\r\n", "", StringComparison.Ordinal));
        var reread = SitesManifest.Parse(merged);
        Assert.Equal([0x80000010u, 0x80000014u, 0x80000018u, 0x80000020u], reread.Sites.Select(static site => site.Address));
        Assert.Equal(current.Sites.Single(static site => site.IsHub), reread.Sites.Single(static site => site.IsHub));
        Assert.True(SitesGenerator.Diff(reread, scanned).RowsAgree);

        // A row no macro declares and that is not hub.
        var extra = SitesManifest.Parse(Manifest.Replace("provider  = \"hub\"", "provider  = \"Gone\"", StringComparison.Ordinal));
        Assert.Equal("game.KSBattleMenu::OpenPortraits", Assert.Single(SitesGenerator.Diff(extra, scanned).Extra).Name);
    }
}
