using Translator.Core.Sites;

namespace Translator.Tests;

public sealed class SitesGeneratorTests
{
    [Fact]
    public void WritesOneRowPerRegistrationWithKindNamesAndMarkers()
    {
        var root = Path.Combine(Path.GetTempPath(), $"opga-sites-{Guid.NewGuid():N}");
        var sources = Path.Combine(root, "src");
        try
        {
            Directory.CreateDirectory(Path.Combine(sources, "hle", "os"));
            Directory.CreateDirectory(Path.Combine(sources, "hle", "opga"));
            File.WriteAllText(Path.Combine(sources, "hle", "os", "os_time.cpp"), """
                #include "ppc_runtime.h"

                extern "C" uint32_t OS_Now() { return 1; }
                uint32_t OS_Time(uint32_t low, int32_t high) { return low + high; }
                void OS_Fatal(CpuContext* ctx) { ctx->gpr[3] = 0; }
                PPC_NATIVE_OVERRIDE(80000010 /*mkw:801AAD7C*/, OS_Time, uint32_t, (uint32_t low, int32_t high), (low, high));
                PPC_NATIVE_OVERRIDE_VOID(80000014, OS_Raw, (CpuContext* ctx), (ctx));
                REGISTER_NATIVE_FUNCTION(0x80000018 /*mkw:801A98B0*/, OS_Now);
                REGISTER_NATIVE_WRAPPER_AS(0x8000001C, OS_Fatal, "OS_Fatal");
                """);
            File.WriteAllText(Path.Combine(sources, "hle", "opga", "credits.cpp"), """
                void Opga_Credits(CpuContext* ctx) { GuestFunctions::NextTranslation(0x80000020, ctx); }
                REGISTER_NATIVE_WRAPPER_AS(0x80000020, Opga_Credits, "Opga_Credits");
                """);
            File.WriteAllText(Path.Combine(sources, "hle", "opga", "menu_pictures.cpp"), """
                void Opga_Unpack(CpuContext* ctx) { GuestFunctions::NextTranslation(0x801B0F30, ctx); }
                REGISTER_NATIVE_WRAPPER_AS(0x801B0F30, Opga_Unpack, "Opga_Unpack");
                """);
            var map = Path.Combine(root, "MAP.txt");
            File.WriteAllText(map, """
                # map
                80000010 __OSGetSystemTime
                80000014 0x80000014
                80000018 OSGetCurrentThread
                8000001c OSFatal
                80000020 g_KSTopMenu__UpdateCredits
                801b0f30 g_KSTopMenu__UpdateCredits
                """);
            var vault = Path.Combine(root, "wiki");
            Directory.CreateDirectory(Path.Combine(vault, "entities"));
            File.WriteAllText(Path.Combine(vault, "entities", "top-menu.md"), "80000020 and 80000020");
            File.WriteAllText(Path.Combine(vault, "entities", "function-map.md"), "80000020 80000020 80000020");

            var manifest = SitesGenerator.Generate(new SitesGeneratorOptions(sources, map, vault));

            Assert.Equal([0x80000010u, 0x80000014u, 0x80000018u, 0x8000001Cu, 0x80000020u, 0x801B0F30u],
                manifest.Sites.Select(static site => site.Address));
            var time = manifest.Sites[0];
            Assert.Equal("sdk.__OSGetSystemTime", time.Name);
            Assert.Equal(SiteKind.Platform, time.Kind);
            Assert.Equal("OS_Time", time.Provider);
            Assert.Equal("hle/os/os_time.cpp", time.Source);
            Assert.Equal("u32(u32 low, s32 high)", time.Signature);
            Assert.Equal(0x801AAD7Cu, time.Mkw);
            Assert.True(time.Effects.Precise);
            Assert.False(time.Base);
            Assert.Equal(SitesGenerator.PlatformVaultPage, time.Vault);

            Assert.Equal("sdk.fn_80000014", manifest.Sites[1].Name);
            Assert.Equal("raw", manifest.Sites[1].Signature);
            Assert.Null(manifest.Sites[1].Mkw);
            Assert.Equal("u32()", manifest.Sites[2].Signature);
            Assert.Equal(0x801A98B0u, manifest.Sites[2].Mkw);

            var fatal = manifest.Sites[3];
            Assert.Equal(SiteKind.Platform, fatal.Kind);
            Assert.True(fatal.Base);
            Assert.Equal(0x8u, fatal.Effects.Contract!.GprPossibleWriteMask);

            var credits = manifest.Sites[4];
            Assert.Equal(SiteKind.Wrap, credits.Kind);
            Assert.Equal("game.KSTopMenu::UpdateCredits@80000020", credits.Name);
            Assert.Equal(["bundled:credits-skip"], credits.Users);
            Assert.Equal("entities/top-menu", credits.Vault);
            Assert.Equal(SiteThread.Game, credits.Thread);

            var unpack = manifest.Sites[5];
            Assert.Equal("game.KSTopMenu::UpdateCredits@801B0F30", unpack.Name);
            Assert.Equal(SiteThread.Job, unpack.Thread);
            Assert.Equal(["runtime:menu-pictures"], unpack.Users);
            Assert.Equal(SitesGenerator.PlatformVaultPage, unpack.Vault);

            var text = manifest.Serialize(SitesGenerator.Header);
            Assert.Equal(manifest.Sites, SitesManifest.Parse(text).Sites);
        }
        finally
        {
            if (Directory.Exists(root))
                Directory.Delete(root, recursive: true);
        }
    }

    [Fact]
    public void AGameModuleRegistrationThatDropsTheBodyIsAnError()
    {
        var root = Path.Combine(Path.GetTempPath(), $"opga-sites-{Guid.NewGuid():N}");
        try
        {
            Directory.CreateDirectory(Path.Combine(root, "src", "hle", "opga"));
            File.WriteAllText(Path.Combine(root, "src", "hle", "opga", "cheats_menu.cpp"),
                "void Cheat(CpuContext* ctx) {}\nREGISTER_NATIVE_FUNCTION(0x80000040, Cheat);\n");
            File.WriteAllText(Path.Combine(root, "MAP.txt"), "80000040 g_Battle__Tick\n");
            var error = Assert.Throws<InvalidDataException>(() => SitesGenerator.Generate(
                new SitesGeneratorOptions(Path.Combine(root, "src"), Path.Combine(root, "MAP.txt"), null)));
            Assert.Contains("0x80000040 (hle/opga/cheats_menu.cpp Cheat)", error.Message);
        }
        finally
        {
            if (Directory.Exists(root))
                Directory.Delete(root, recursive: true);
        }
    }

    [Theory]
    [InlineData(0x80092F88u, "g_CharaParam__ChangeHp", "CharaParam::ChangeHp")]
    [InlineData(0x80003100u, "g___check_pad3", "__check_pad3")]
    [InlineData(0x802B6F64u, "g_GCRNA_SetPlaySw", "GCRNA_SetPlaySw")]
    [InlineData(0x801FD620u, "__OSGetSystemTime", "__OSGetSystemTime")]
    [InlineData(0x80000014u, null, "fn_80000014")]
    public void SourceNamesComeFromTheMap(uint address, string? mapName, string expected)
    {
        Assert.Equal(expected, SiteNames.SourceName(address, mapName));
    }
}
