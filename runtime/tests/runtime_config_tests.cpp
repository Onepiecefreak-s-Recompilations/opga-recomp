#include "runtime_config.h"

#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {
bool Require(bool value, const char* message) {
    if (!value) {
        std::cerr << message << '\n';
        return false;
    }
    return true;
}
std::optional<toml::ordered_value> Update(const std::string& original, const char* section, const char* key,
                                          const char* value, std::string* text = nullptr) {
    const auto updated = RuntimeConfigFile::UpdateSettingText(original, section, key, value);
    if (!updated) return std::nullopt;
    if (text) *text = *updated;
    return toml::parse_str<toml::ordered_type_config>(*updated);
}
bool SetsFps(const std::string& original, const char* message) {
    const auto document = Update(original, "video", "show_fps", "true");
    return Require(document && document->at("video").at("show_fps").as_boolean() &&
                       document->at("video").as_table().size() == 1,
                   message);
}
bool SetsOffset(const std::string& original, const char* message) {
    const auto document = Update(original, "controller.port_1", "x", "0.5");
    return Require(document && document->at("controller").at("port_1").at("x").as_floating() == 0.5,
                   message);
}
} // namespace

int main() {
#if defined(_WIN32)
    for (const char* api : {"auto", "d3d12", "d3d11", "vulkan"}) {
        std::istringstream input("[video]\ngraphics_api = \"" + std::string(api) + "\"\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "graphics_api.toml");
        if (!Require(config.graphicsApi == std::optional<std::string>{api},
                     "a supported graphics API was not loaded")) return 1;
    }
#endif
    {
        std::istringstream input("[video]\ngraphics_api = \"d3d9\"\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "graphics_api.toml");
        if (!Require(!config.graphicsApi, "an unknown graphics API was accepted")) return 1;
    }
    for (const uint32_t samples : {1u, 4u}) {
        std::istringstream input("[video]\nmsaa = " + std::to_string(samples) + "\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "msaa.toml");
        if (!Require(config.msaa == std::optional<uint32_t>{samples}, "a supported msaa value was not loaded")) return 1;
    }
    for (const char* value : {"0", "2", "8", "-4", "true"}) {
        std::istringstream input("[video]\nmsaa = " + std::string(value) + "\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "msaa.toml");
        if (!Require(!config.msaa, "an unsupported msaa value was accepted")) return 1;
    }
    {
        std::istringstream input("[game]\nauto_load_save = false\nskip_logos = true\nskip_opening_movie = false\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "quick_start.toml");
        if (!Require(config.autoLoadSave == std::optional<bool>{false} && config.skipLogos == std::optional<bool>{true} &&
                         config.skipOpeningMovie == std::optional<bool>{false},
                     "the quick start settings were not loaded")) return 1;
    }
    {
        std::istringstream input("[game]\nauto_load_save = 1\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "quick_start.toml");
        if (!Require(!config.autoLoadSave && !config.skipLogos, "a quick start setting that is not a boolean was accepted"))
            return 1;
    }
    {
        std::istringstream input("[mods]\ndisabled = [\"cheats-menu\", \"mouse-menus\"]\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "mods.toml");
        if (!Require(config.modsDisabled == std::optional<std::vector<std::string>>{{"cheats-menu", "mouse-menus"}},
                     "[mods] disabled was not loaded")) return 1;
    }
    {
        std::istringstream input("[mods]\ndisabled = \"cheats-menu\"\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "mods.toml");
        if (!Require(!config.modsDisabled, "a [mods] disabled that is not a list was accepted")) return 1;
    }
    {
        std::istringstream input("[video]\nmetalfx_spatial_upscaling = true\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "enabled.toml");
        if (!Require(config.metalFxSpatialUpscaling == std::optional<bool>{true},
                     "valid MetalFX setting was not loaded")) return 1;
    }
    {
        std::istringstream input("[video]\nmetalfx_spatial_upscaling = false\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "disabled.toml");
        if (!Require(config.metalFxSpatialUpscaling == std::optional<bool>{false},
                     "false MetalFX setting was not loaded")) return 1;
    }
    {
        std::istringstream input("[video]\nmetalfx_spatial_upscaling = \"yes\"\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "invalid.toml");
        if (!Require(!config.metalFxSpatialUpscaling, "invalid MetalFX setting was accepted")) return 1;
    }
    {
        std::istringstream input("[video]\nwidescreen = false\nforce_16_9 = true\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "legacy.toml");
        if (!Require(config.forceAspect == std::optional<bool>{true} &&
                         config.widescreen == std::optional<bool>{true} && config.legacyForceAspect,
                     "legacy force_16_9 did not force a 16:9 game")) return 1;
    }
    {
        std::istringstream input("[video]\nwidescreen = false\nforce_aspect = true\nforce_16_9 = true\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "migrated.toml");
        if (!Require(config.forceAspect == std::optional<bool>{true} &&
                         config.widescreen == std::optional<bool>{false} && !config.legacyForceAspect,
                     "legacy force_16_9 overrode force_aspect")) return 1;
    }
    {
        std::istringstream input("[video]\nwindow_width = 0\nwindow_height = 720\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "window-zero.toml");
        if (!Require(!config.windowWidth && config.windowHeight == std::optional<uint32_t>{720},
                     "zero window width was accepted")) return 1;
    }
    {
        // A Config.toml written by an earlier build still loads: the keys of removed settings (the Wii-era
        // [controller] / [paths] keys and the [game] table listed in runtime_config.h) are ignored and the
        // settings around them are read. Stand-in names of every shape (bool, string, int, float, table).
        std::istringstream input(
            "[video]\nshow_fps = false\n\n"
            "[controller]\nrumble = false\nremoved_switch = true\nremoved_choice = \"above\"\n"
            "removed_level = 5\n\n"
            "[controller.removed_table]\nx = 0.1\n\n"
            "[game]\nremoved_scale = 2.0\nremoved_flag = false\n\n"
            "[paths]\nremoved_root = \"D:/old\"\ndvd_root = \"D:/OPGA/DATA\"\noverlay_roots = [\" D:/Mods \", \"\"]\n");
        const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "old-keys.toml");
        if (!Require(config.showFps == std::optional<bool>{false} &&
                         config.rumbleEnabled == std::optional<bool>{false} &&
                         config.dvdRoot == std::optional<std::string>{"D:/OPGA/DATA"},
                     "a config with removed keys did not load its remaining settings")) return 1;
    }
    if (!SetsFps("[video]\nshow_fps = false\n", "bare key was not replaced")) return 1;
    if (!SetsFps("[video]\n\"show_fps\" = false\n", "basic-quoted key was not replaced")) return 1;
    if (!SetsFps("[video]\n'show_fps'=false\n", "literal-quoted key was not replaced")) return 1;
    if (!SetsFps("[video]\n\"show\\u005Ffps\" = false\n", "escaped key was not replaced")) return 1;
    if (!SetsFps("[\"video\"]\n  show_fps = false\n", "quoted table header was not matched")) return 1;
    if (!SetsFps("[video]\nshow_fps = [\n  1,\n]\n", "multi-line value was not replaced")) return 1;
    if (!SetsFps("[video]\n", "missing key was not created")) return 1;
    if (!SetsFps("", "missing table was not created")) return 1;
    {
        std::string text;
        const auto document = Update("# top\nfoo = 1\n\n[video]\nzzz = 2 # keep\nshow_fps = false # note\naaa = 3\n\n"
                                     "[audio]\nshow_fps = 1\n",
                                     "video", "show_fps", "true", &text);
        if (!Require(document && document->at("foo").as_integer() == 1 &&
                         document->at("audio").at("show_fps").as_integer() == 1 &&
                         document->at("video").at("zzz").as_integer() == 2 &&
                         document->at("video").at("aaa").as_integer() == 3 &&
                         document->at("video").at("show_fps").as_boolean(),
                     "unrelated settings were not preserved")) return 1;
        const size_t zzz = text.find("zzz"), fps = text.find("show_fps"), aaa = text.find("aaa");
        if (!Require(text.find("# top") != std::string::npos && text.find("# keep") != std::string::npos &&
                         text.find("# note") != std::string::npos && zzz < fps && fps < aaa,
                     "comments or key order were not preserved")) return 1;
    }
    if (!Require(!RuntimeConfigFile::UpdateSettingText("[video]\nshow_fps = 1\nshow_fps = 2\n", "video", "show_fps", "true"),
                 "a document with a duplicate key was rewritten")) return 1;
    if (!Require(!RuntimeConfigFile::UpdateSettingText("[video\nshow_fps = 1\n", "video", "show_fps", "true"),
                 "an unparseable document was rewritten")) return 1;
    if (!SetsOffset("[controller]\nrumble = true\n\n[controller.port_1]\nx = 0.1\ny = 2\n",
                    "key in an existing nested table was not replaced")) return 1;
    if (!SetsOffset("[controller.port_1]\ny = 2\n", "key was not added to a nested table")) return 1;
    if (!SetsOffset("[controller]\nrumble = true\n", "missing nested table was not created")) return 1;
    if (!SetsOffset("[controller.\"port_1\"]\nx = 0.1\n", "quoted nested header was not matched")) return 1;
    if (!SetsOffset("[controller]\nport_1.y = 2\n", "dotted-key table was not extended")) return 1;
    if (!SetsOffset("controller.port_1.y = 2\n", "root-level dotted table was not extended")) return 1;
    if (!Require(!RuntimeConfigFile::UpdateSettingText("controller = \"custom\"\n", "controller.port_1",
                                                       "x", "0.5"),
                 "a scalar was replaced by a table")) return 1;
    {
        const auto document = Update("[video.advanced]\nfoo = 1\n", "video", "show_fps", "true");
        if (!Require(document && document->at("video").at("show_fps").as_boolean() &&
                         document->at("video").at("advanced").at("foo").as_integer() == 1,
                     "key was not added to an implicit table")) return 1;
    }
    return 0;
}
