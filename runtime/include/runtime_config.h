#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <toml.hpp>
#include "platform/host_platform.h"
#include "host_file.h"
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <cstdlib>
#include <unistd.h>
#endif

struct RuntimeUserConfig {
    std::optional<bool> widescreen;
    std::optional<bool> forceAspect;
    bool legacyForceAspect = false;
    std::optional<int32_t> windowPosX;
    std::optional<int32_t> windowPosY;
    std::optional<uint32_t> windowWidth;
    std::optional<uint32_t> windowHeight;
    std::optional<float> resolutionMultiplier;
    std::optional<std::string> graphicsApi;
    std::optional<std::string> displayMode;
    std::optional<uint32_t> frameInterpolationFps;
    std::optional<bool> metalFxSpatialUpscaling;
    std::optional<bool> skipUnreadyPipelines;
    std::optional<bool> vsync;
    std::optional<bool> gxWorker;
    std::optional<bool> disableCopyFilter;
    // [video] msaa: samples per pixel of the scene framebuffer (1 = off, 4 = edge smoothing). Read once, at startup.
    std::optional<uint32_t> msaa;
    std::optional<bool> textureReplacements;
    std::optional<bool> textureDumps;
    std::optional<bool> keyboardPrompts;
    // [video] button_prompts: whose buttons the game's prompts show (button_prompts.h).
    std::optional<std::string> buttonPrompts;
    // [keyboard]: the keyboard and mouse bindings by control name (input_mapping.h), the controller port they drive
    // (1-4, 0 = none) and the mouse button that drags the C-stick.
    std::map<std::string, std::vector<std::string>> keyboardBindings;
    std::optional<int32_t> keyboardPort;
    std::optional<std::string> keyboardCameraDrag;
    // [mods.quick-start] auto_load_save / skip_logos / skip_opening_movie: the quicker start
    // (mods/bundled/quick-start.cpp).
    std::optional<bool> autoLoadSave;
    std::optional<bool> skipLogos;
    std::optional<bool> skipOpeningMovie;
    // [mods.adventure-autosave] adventure_auto_save: saves during Grand Adventure (mods/bundled/adventure-autosave.cpp).
    // Off by default.
    std::optional<bool> adventureAutoSave;
    // [mods] disabled: the bundled mods turned off, by id (mods/bundled.h). Read once, at startup.
    std::optional<std::vector<std::string>> modsDisabled;
    // [mods] enabled: the user mods that are on, by id, in the user's load order (mods/loader.h, mod system phase 1
    // D1). A mod in the mods folder that is not listed is off. Read once, at startup.
    std::optional<std::vector<std::string>> modsEnabled;
    // [paths] mods_root: the folder of the user mods; relative to Config.toml (ModsRoot).
    std::optional<std::string> modsRoot;
    std::optional<bool> showFps;
    // [mods.model-outline] model_outline: the dark line the game draws around models (mods/bundled/model-outline.cpp).
    // Off by default.
    std::optional<bool> modelOutline;
    // What MigrateLegacyModKeys moved when the file was read (one line each), and the file's text after the move;
    // empty when the file had none of the old keys. LoadConfigFile writes the text back once.
    std::vector<std::string> migrationNotes;
    std::string migratedText;
    std::optional<float> audioVolume;
    std::optional<float> audioMusicVolume;
    std::optional<float> audioSoundEffectsVolume;
    std::optional<float> audioVoicesVolume;
    // [audio] mix_worker: the AX voice mix runs on a thread of its own (hle/audio/ax_mix.cpp).
    std::optional<bool> audioMixWorker;
    std::optional<bool> audioMuted;
    std::optional<bool> discordPresenceEnabled;
    // The application ID of the Discord application for Rich Presence; presence stays off without one.
    std::optional<std::string> discordClientId;
    std::optional<std::string> dvdRoot;
    // [controller] rumble: the one vibration switch for the GameCube controllers (PADControlMotor in
    // hle/opga/pad.cpp turns PAD_MOTOR_RUMBLE into PAD_MOTOR_STOP while it is off).
    std::optional<bool> rumbleEnabled;
    std::optional<int32_t> muteHotkey;
};
// Keys an older Config.toml may still carry are ignored on load (ParseConfigDocument only reads the keys
// above): [controller] wii_remotes, wii_auto_pair, wii_sensor_bar, wii_ir_sensitivity, wii_speaker_volume,
// wii_rumble; [paths] nand_root, overlay_roots (mods come with the mod system, docs/mod-system-design.md);
// [game] mouse_camera,
// mouse_camera_sensitivity, mouse_camera_invert_y, pc_button_art, dev_menu. A settings write keeps them in the
// file untouched (UpdateSettingText only rewrites the key it sets). The bundled mods' keys of before the mod system
// ([game] cheats_menu, mouse_menus, auto_load_save, skip_logos, skip_opening_movie, adventure_auto_save; [video]
// model_outline) are moved to [mods] / [mods.<id>] when the file is read (MigrateLegacyModKeys).

namespace RuntimeConfigFile {

// Narrow path strings are UTF-8 everywhere in the runtime; string() and the
// char path constructor would use the ANSI codepage on Windows, which drops
// characters the codepage cannot represent.
inline std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

inline std::filesystem::path PathFromUtf8(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

inline constexpr const char* kConfigFileName = "Config.toml";
// The per-user folder of this game: Config.toml, the memory card GCI folders (aurora::card, <dir>/USA/Card A),
// the keyboard bindings, gamecontrollerdb.txt, Logs and Cache all live in it.
inline constexpr const char* kApplicationDirectoryName = "One Piece Grand Recompilation";

// Portable layout. A directory holding kPortableMarkerFileName is a portable root; every piece of
// runtime user state (Config.toml, memory cards, Cache, Logs) lives in <root>/UserData instead of
// %LOCALAPPDATA%. The marker is searched for from the executable's directory upwards, which is what
// makes an installation survive being moved or carried on removable media.
inline constexpr const char* kPortableMarkerFileName = "portable.txt";
inline constexpr const char* kPortableUserDataDirectoryName = "UserData";

// The installed layout puts products two levels below the root (<root>/Install/Base/game.exe). The
// bound is deliberately small so an unrelated marker far up a drive can never capture an ordinary
// installation.
inline constexpr int kPortableSearchDepth = 4;

inline std::string Trim(std::string_view text) {
    size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

inline bool IsSupportedResolutionMultiplier(float value) {
    static constexpr std::array values{0.0f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f};
    return std::find(values.begin(), values.end(), value) != values.end();
}

// Must stay in step with the backend table in main.cpp, which is what actually
// maps these to AuroraBackend.
inline bool IsSupportedGraphicsApi(std::string_view value) {
#if defined(__APPLE__)
    static constexpr std::array<std::string_view, 2> values{"auto", "metal"};
// only vulkan for linux
#elif defined(__linux__)
    static constexpr std::array<std::string_view, 2> values{"auto", "vulkan"};
#elif defined(_WIN32)
    static constexpr std::array<std::string_view, 4> values{"auto", "d3d12", "d3d11", "vulkan"};
#endif
    return std::find(values.begin(), values.end(), value) != values.end();
}

// The F10 page offers Off (1) and 4x; WebGPU guarantees exactly these two sample counts on every adapter.
inline bool IsSupportedMsaa(uint32_t value) {
    return value == 1 || value == 4;
}

inline bool IsSupportedDisplayMode(std::string_view value) {
    static constexpr std::array<std::string_view, 3> values{
        "windowed", "borderless", "exclusive",
    };
    return std::find(values.begin(), values.end(), value) != values.end();
}

// 240 was offered by an early build and is no longer supported; a saved 240 is
// migrated to 180 at the parse site.
inline bool IsSupportedFrameInterpolationFps(uint32_t value) {
    return value == 0 || value == 120 || value == 180;
}

inline std::optional<std::filesystem::path> ExecutableDirectory() {
#ifdef _WIN32
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return std::nullopt;
        }
        if (length < buffer.size() - 1) {
            buffer.resize(length);
            return std::filesystem::path(buffer).parent_path();
        }
        buffer.resize(buffer.size() * 2);
    }
#elif defined(__APPLE__)
    return RuntimePlatform::ExecutableDirectory();
#else
    // /proc/self/exe is a Linux-specific magic symlink to the running executable; readlink()
    // does not NUL-terminate and silently truncates if the buffer is too small, so this grows
    // the buffer until the result no longer fills it completely, the same doubling strategy as
    // the Windows branch above uses for GetModuleFileNameW.
    std::string buffer(256, '\0');
    for (;;) {
        const ssize_t length = readlink("/proc/self/exe", buffer.data(), buffer.size());
        if (length < 0) {
            return std::nullopt;
        }
        if (static_cast<size_t>(length) < buffer.size()) {
            buffer.resize(static_cast<size_t>(length));
            return std::filesystem::path(buffer).parent_path();
        }
        buffer.resize(buffer.size() * 2);
    }
#endif
}

// The portable root this executable lives under, or nullopt for a normal installation. The answer
// cannot change while the process runs, so it is resolved exactly once: every user-state path
// derives from it and they must not disagree with each other.
inline const std::optional<std::filesystem::path>& PortableRootDirectory() {
    static const std::optional<std::filesystem::path> root = []() -> std::optional<std::filesystem::path> {
        const auto executableDirectory = ExecutableDirectory();
        if (!executableDirectory) {
            return std::nullopt;
        }
        std::filesystem::path current = *executableDirectory;
        for (int level = 0; level <= kPortableSearchDepth; ++level) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(current / kPortableMarkerFileName, ec)) {
                return current;
            }
            const auto parent = current.parent_path();
            if (parent.empty() || parent == current) {
                break;
            }
            current = parent;
        }
        return std::nullopt;
    }();
    return root;
}

// <per-user data>/<directoryName>, ignoring the portable layout: %LOCALAPPDATA% on Windows,
// ~/Library/Application Support on macOS, $XDG_DATA_HOME (default ~/.local/share) elsewhere.
inline std::filesystem::path PerUserDataDirectory(const char* directoryName) {
#ifdef _WIN32
    PWSTR rawPath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &rawPath)) && rawPath) {
        const std::filesystem::path directory = std::filesystem::path(rawPath) / directoryName;
        CoTaskMemFree(rawPath);
        return directory;
    }
#elif defined(__APPLE__)
    return RuntimePlatform::ApplicationDataDirectory(directoryName);
#else
    // XDG Base Directory spec equivalent of FOLDERID_LocalAppData: $XDG_DATA_HOME if set and
    // non-empty, otherwise its default of $HOME/.local/share.
    if (const char* xdgDataHome = std::getenv("XDG_DATA_HOME"); xdgDataHome && *xdgDataHome) {
        return std::filesystem::path(xdgDataHome) / directoryName;
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".local" / "share" / directoryName;
    }
#endif
    return std::filesystem::current_path() / directoryName;
}

// Test runs only: OPGA_TEST_USER_DATA_DIR, when set and not empty, is the user data folder in place of the portable
// UserData or the per-user folder, so a check (tools/mods-check.mjs, tools/cli-check.mjs) can boot the runtime on a
// temporary Config.toml, Logs and Cache without touching build/native/UserData. Read once, like the portable root.
inline constexpr const char* kTestUserDataEnvironmentVariable = "OPGA_TEST_USER_DATA_DIR";

inline const std::optional<std::filesystem::path>& TestUserDataDirectory() {
    static const std::optional<std::filesystem::path> directory = []() -> std::optional<std::filesystem::path> {
#ifdef _WIN32
        const wchar_t* value = _wgetenv(L"OPGA_TEST_USER_DATA_DIR");
#else
        const char* value = std::getenv(kTestUserDataEnvironmentVariable);
#endif
        if (value == nullptr || *value == 0) return std::nullopt;
        return std::filesystem::path(value).lexically_normal();
    }();
    return directory;
}

inline std::filesystem::path ApplicationDataDirectory() {
    if (const auto& testDirectory = TestUserDataDirectory()) {
        return *testDirectory;
    }
    if (const auto& portableRoot = PortableRootDirectory()) {
        return *portableRoot / kPortableUserDataDirectoryName;
    }
    return PerUserDataDirectory(kApplicationDirectoryName);
}

inline std::filesystem::path ResolveConfigPath() {
    return ApplicationDataDirectory() / kConfigFileName;
}

inline std::mutex& ConfigWriteMutex() {
    static std::mutex mutex;
    return mutex;
}

inline void EnsureConfigFile() {
    std::lock_guard<std::mutex> lock(ConfigWriteMutex());
    const std::filesystem::path path = ResolveConfigPath();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec || std::filesystem::exists(path, ec)) {
        return;
    }

    std::ostringstream output;
    output << "# One Piece: Grand Recompilation user configuration\n"
              "# Set paths.dvd_root to an extracted One Piece Grand Adventure DATA directory.\n\n"
              "[video]\n"
              "widescreen = true\n"
              "force_aspect = false\n"
              "resolution_multiplier = 1.0\n"
              "frame_interpolation_fps = 0\n"
              "display_mode = \"windowed\"\n"
              "graphics_api = \"auto\"\n"
              "skip_unready_pipelines = true\n"
              "vsync = false\n"
              "# Runs GX command processing on its own thread. Read once, at startup.\n"
              "gx_worker = true\n"
              "disable_copy_filter = true\n"
              "# Edge smoothing (multisample anti-aliasing): 1 = off, 4 = 4x. Read once, at startup.\n"
              "msaa = 4\n"
              "show_fps = true\n"
              "# Dolphin-style custom textures. When enabled, the renderer indexes\n"
              "# texture_replacements/ next to this file at startup and substitutes\n"
              "# any tex1_<W>x<H>_<hash>[_<tlut hash>]_<format>.dds or .png it finds\n"
              "# there for the matching game texture. texture_dumps writes every\n"
              "# unmatched texture to Cache/texture_dumps under the name a\n"
              "# replacement would need. Both are read once, at startup.\n"
              "texture_replacements = false\n"
              "texture_dumps = false\n"
              "# Button prompts: the Command Chart glyphs, the Secret Attack clash\n"
              "# icons and the help line of Treasure's character viewer show what is\n"
              "# bound to the GameCube buttons (F10 > Controls).\n"
              "# button_prompts: auto (the device used last), keyboard, xbox,\n"
              "# playstation, switch, steam or gamecube. Your own texture_replacements win over them.\n"
              "# keyboard_prompts = false keeps the game's own art for good.\n"
              "keyboard_prompts = true\n"
              "button_prompts = \"auto\"\n\n"
              "[audio]\n"
              "volume = 1.0\n"
              "# Category volumes: music (background music, movies), sound effects, voices (spoken lines).\n"
              "music_volume = 1.0\n"
              "sound_effects_volume = 1.0\n"
              "voices_volume = 1.0\n"
              "# Mixes the voices on a thread of their own. false mixes on the game thread.\n"
              "mix_worker = true\n"
              "muted = false\n"
              "\n"
              "[controller]\n"
              "# GameCube controller vibration (the game's PADControlMotor calls).\n"
              "rumble = true\n\n"
              "[mods]\n"
              "# Bundled mods to turn off, by id, e.g. [\"cheats-menu\", \"mouse-menus\"]. Read once, at startup.\n"
              "#   cheats-menu         a Cheats item in the battle pause menu (Infinite HP, Infinite Gauge, No\n"
              "#                       Knockdown, Always Defense Break for player 1, Infinite time; not in the game)\n"
              "#   mouse-menus         point and click in menus: an arrow follows the mouse, pointing at an item\n"
              "#                       selects it and a left click on it accepts it (hidden in fights)\n"
              "#   credits-skip        a left click (or the gamepad button that does the same) skips the staff roll\n"
              "#   quick-start         the quicker start, [mods.quick-start] below\n"
              "#   adventure-autosave  Auto Save during Grand Adventure, [mods.adventure-autosave] below\n"
              "#   model-outline       the switch for the line around models, [mods.model-outline] below\n"
              "disabled = []\n"
              "# User mods: the folders of the mods folder ([paths] mods_root) that are on, by id, in load\n"
              "# order. A mod that is not listed stays off (it shows as new in Logs/mods-report.md). Read once,\n"
              "# at startup.\n"
              "# enabled = [\"my-mod\", \"other-mod\"]\n\n"
              "[mods.quick-start]\n"
              "# auto_load_save loads the save at power-on without the memory-card\n"
              "# windows; with no save, or a corrupt one, it deletes the corrupt file and\n"
              "# creates a new save; any other problem with the card still shows the\n"
              "# windows. skip_logos leaves out the Bandai Namco, Ganbarion and CRI logos,\n"
              "# skip_opening_movie the opening movie at power-on (the title screen still\n"
              "# plays it when left alone).\n"
              "auto_load_save = true\n"
              "skip_logos = true\n"
              "skip_opening_movie = true\n\n"
              "[mods.adventure-autosave]\n"
              "# With the game's own Options > Auto Save on, the adventure (map progress\n"
              "# included) is also saved after each battle once the sea map is back, after\n"
              "# moving to a new area and after an adventure is cleared. \"Saving\" shows\n"
              "# in a corner meanwhile; no windows. Read once, at startup.\n"
              "adventure_auto_save = false\n\n"
              "[mods.model-outline]\n"
              "# The dark green-brown line the game draws around characters and other\n"
              "# models (F10 > Graphics). Off by default; true keeps the original look.\n"
              "model_outline = false\n\n"
              "[discord]\n"
              "# Rich Presence talks only to a locally-running Discord client.\n"
              "# Off until client_id is set: put a Discord application ID there\n"
              "# to show basic presence for the game.\n"
              "enabled = true\n"
              "# client_id = \"123456789012345678\"\n\n"
              "[paths]\n"
              "# dvd_root = \"D:\\\\OPGA\\\\DATA\"\n"
              "# The user mods folder; default: mods beside the executable. A relative path is relative to\n"
              "# this file.\n"
              "# mods_root = \"mods\"\n";
    RuntimeHostFile::WriteAtomically(path, output.str(), false);
}

template <typename T>
inline std::optional<T> FindConfigValue(
    const toml::value& document, std::string_view section, std::string_view key) {
    try {
        return toml::find<T>(document, std::string(section), std::string(key));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

inline std::optional<uint32_t> FindConfigUint(
    const toml::value& document, std::string_view section, std::string_view key) {
    const auto value = FindConfigValue<int64_t>(document, section, key);
    if (!value || *value < 0 || static_cast<uint64_t>(*value) > UINT32_MAX) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(*value);
}

inline std::optional<int32_t> FindConfigInt(
    const toml::value& document, std::string_view section, std::string_view key) {
    const auto value = FindConfigValue<int64_t>(document, section, key);
    if (!value || *value < INT32_MIN || *value > INT32_MAX) {
        return std::nullopt;
    }
    return static_cast<int32_t>(*value);
}

inline std::optional<float> FindConfigFloat(
    const toml::value& document, std::string_view section, std::string_view key) {
    std::optional<double> value = FindConfigValue<double>(document, section, key);
    if (!value) {
        if (const auto integer = FindConfigValue<int64_t>(document, section, key)) {
            value = static_cast<double>(*integer);
        }
    }
    if (!value || !std::isfinite(*value) ||
        *value < -static_cast<double>(std::numeric_limits<float>::max()) ||
        *value > static_cast<double>(std::numeric_limits<float>::max())) {
        return std::nullopt;
    }
    return static_cast<float>(*value);
}

// [mods.<mod>] <key>: an option of a bundled mod (docs/mod-system-design.md 11.4).
template <typename T>
inline std::optional<T> FindModOption(const toml::value& document, std::string_view mod, std::string_view key) {
    try {
        return toml::find<T>(document, "mods", std::string(mod), std::string(key));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// The bundled mods' keys of before the mod system (docs/mod-system-design.md 9.6, mod system phase 0 step 10). The
// two switches move to [mods] disabled (false names the mod there; true is the default and is just dropped), the
// options to [mods.<id>] under the same key.
struct LegacyModKey {
    const char* section;
    const char* key;
    const char* mod;
    bool isSwitch;
};
inline constexpr LegacyModKey kLegacyModKeys[] = {
    {"game", "cheats_menu", "cheats-menu", true},
    {"game", "mouse_menus", "mouse-menus", true},
    {"game", "auto_load_save", "quick-start", false},
    {"game", "skip_logos", "quick-start", false},
    {"game", "skip_opening_movie", "quick-start", false},
    {"game", "adventure_auto_save", "adventure-autosave", false},
    {"video", "model_outline", "model-outline", false},
};

struct ConfigMigration {
    std::string text;                // the document after the move
    std::vector<std::string> notes;  // one line per key moved or dropped
};

// Moves the old keys of `text` (kLegacyModKeys) to their new place, keeping the rest of the document, its order and
// its comments (a moved key takes its comment along). A key the new place already has is dropped, the new one wins;
// a table the move leaves empty goes. nullopt when the document has none of the old keys or does not parse, or its
// [mods] is not a table.
inline std::optional<ConfigMigration> MigrateLegacyModKeys(const std::string& text) {
    try {
        auto root = toml::parse_str<toml::ordered_type_config>(text);
        if (!root.is_table()) return std::nullopt;
        auto& top = root.as_table();
        const auto asTable = [](toml::ordered_value& value) -> toml::ordered_value& {
            if (!value.is_table()) value = toml::ordered_value(toml::ordered_table{});
            if (value.as_table_fmt().fmt == toml::table_format::implicit) {
                value.as_table_fmt().fmt = toml::table_format::multiline;
            }
            return value;
        };
        if (top.contains("mods") && !top.at("mods").is_table()) return std::nullopt;

        ConfigMigration migration;
        for (const auto& legacy : kLegacyModKeys) {
            if (!top.contains(legacy.section) || !top.at(legacy.section).is_table()) continue;
            auto& section = top.at(legacy.section).as_table();
            if (!section.contains(legacy.key)) continue;
            toml::ordered_value value = section.at(legacy.key);
            section.erase(legacy.key);
            const std::string from = std::string("[") + legacy.section + "] " + legacy.key;
            if (top.at(legacy.section).as_table().empty()) top.erase(legacy.section);

            if (legacy.isSwitch && !(value.is_boolean() && !value.as_boolean())) {
                migration.notes.push_back(from + " dropped (the mod is on unless [mods] disabled names it)");
                continue;
            }
            auto& mods = asTable(top["mods"]);
            if (legacy.isSwitch) {
                auto& disabled = mods.as_table()["disabled"];
                if (!disabled.is_array()) {
                    if (!disabled.is_empty()) {
                        migration.notes.push_back(from + " = false dropped: [mods] disabled is not a list");
                        continue;
                    }
                    disabled = toml::ordered_value(toml::ordered_array{});
                }
                auto& ids = disabled.as_array();
                const bool listed = std::any_of(ids.begin(), ids.end(), [&](const toml::ordered_value& id) {
                    return id.is_string() && id.as_string() == legacy.mod;
                });
                if (!listed) ids.push_back(toml::ordered_value(std::string(legacy.mod)));
                migration.notes.push_back(from + " = false moved to [mods] disabled (\"" + legacy.mod + "\")");
                continue;
            }
            auto& options = asTable(mods.as_table()[legacy.mod]).as_table();
            const std::string to = std::string("[mods.") + legacy.mod + "] " + legacy.key;
            if (options.contains(legacy.key)) {
                migration.notes.push_back(from + " dropped: " + to + " is set");
                continue;
            }
            options[legacy.key] = std::move(value);
            migration.notes.push_back(from + " moved to " + to);
        }
        if (migration.notes.empty()) return std::nullopt;
        migration.text = toml::format(root);
        return migration;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// Reads every supported setting out of a parsed Config.toml document. Unknown keys (including the removed
// Wii-era ones listed under RuntimeUserConfig) are ignored.
inline RuntimeUserConfig ParseConfigDocument(const toml::value& document) {
    RuntimeUserConfig config;

    config.rumbleEnabled = FindConfigValue<bool>(document, "controller", "rumble");
    if (auto value = FindConfigInt(document, "audio", "mute_key")) {
        config.muteHotkey = *value;
    }

    config.widescreen = FindConfigValue<bool>(document, "video", "widescreen");
    config.forceAspect = FindConfigValue<bool>(document, "video", "force_aspect");
    if (!config.forceAspect) {
        // Legacy key; it always forced a 16:9 game.
        config.forceAspect = FindConfigValue<bool>(document, "video", "force_16_9");
        config.legacyForceAspect = config.forceAspect.has_value();
        if (config.forceAspect.value_or(false)) {
            config.widescreen = true;
        }
    }
    config.windowPosX = FindConfigInt(document, "video", "window_x");
    config.windowPosY = FindConfigInt(document, "video", "window_y");
    if (auto value = FindConfigUint(document, "video", "window_width"); value && *value != 0) {
        config.windowWidth = *value;
    }
    if (auto value = FindConfigUint(document, "video", "window_height"); value && *value != 0) {
        config.windowHeight = *value;
    }
    if (auto value = FindConfigFloat(document, "video", "resolution_multiplier");
        value && IsSupportedResolutionMultiplier(*value)) {
        config.resolutionMultiplier = *value;
    }
    if (auto value = FindConfigValue<std::string>(document, "video", "graphics_api")) {
        if (IsSupportedGraphicsApi(*value)) {
            config.graphicsApi = *value;
        } else {
            std::cerr << "[runtime] Unknown video.graphics_api=\"" << *value
                      << "\", using the automatic backend" << std::endl;
        }
    }
    if (auto value = FindConfigValue<std::string>(document, "video", "display_mode");
        value && IsSupportedDisplayMode(*value)) {
        config.displayMode = *value;
    }
    if (auto value = FindConfigUint(document, "video", "frame_interpolation_fps")) {
        const uint32_t migrated = *value == 240u ? 180u : *value;
        if (IsSupportedFrameInterpolationFps(migrated)) {
            config.frameInterpolationFps = migrated;
        }
    }
    config.metalFxSpatialUpscaling =
        FindConfigValue<bool>(document, "video", "metalfx_spatial_upscaling");
    config.skipUnreadyPipelines = FindConfigValue<bool>(document, "video", "skip_unready_pipelines");
    config.vsync = FindConfigValue<bool>(document, "video", "vsync");
    config.gxWorker = FindConfigValue<bool>(document, "video", "gx_worker");
    config.disableCopyFilter = FindConfigValue<bool>(document, "video", "disable_copy_filter");
    if (auto value = FindConfigUint(document, "video", "msaa")) {
        if (IsSupportedMsaa(*value)) {
            config.msaa = *value;
        } else {
            std::cerr << "[runtime] Unsupported video.msaa=" << *value << ", using 4" << std::endl;
        }
    }
    config.showFps = FindConfigValue<bool>(document, "video", "show_fps");
    config.modelOutline = FindModOption<bool>(document, "model-outline", "model_outline");
    config.textureReplacements = FindConfigValue<bool>(document, "video", "texture_replacements");
    config.textureDumps = FindConfigValue<bool>(document, "video", "texture_dumps");
    config.keyboardPrompts = FindConfigValue<bool>(document, "video", "keyboard_prompts");
    config.buttonPrompts = FindConfigValue<std::string>(document, "video", "button_prompts");
    config.autoLoadSave = FindModOption<bool>(document, "quick-start", "auto_load_save");
    config.skipLogos = FindModOption<bool>(document, "quick-start", "skip_logos");
    config.skipOpeningMovie = FindModOption<bool>(document, "quick-start", "skip_opening_movie");
    config.adventureAutoSave = FindModOption<bool>(document, "adventure-autosave", "adventure_auto_save");
    config.modsDisabled = FindConfigValue<std::vector<std::string>>(document, "mods", "disabled");
    config.modsEnabled = FindConfigValue<std::vector<std::string>>(document, "mods", "enabled");

    config.keyboardPort = FindConfigInt(document, "keyboard", "port");
    config.keyboardCameraDrag = FindConfigValue<std::string>(document, "keyboard", "camera_drag");
    if (document.is_table() && document.contains("keyboard") && document.at("keyboard").is_table()) {
        for (const auto& [key, value] : document.at("keyboard").as_table()) {
            if (auto names = FindConfigValue<std::vector<std::string>>(document, "keyboard", key)) {
                config.keyboardBindings[key] = std::move(*names);
            }
        }
    }

    auto readVolume = [&](std::string_view key) -> std::optional<float> {
        auto value = FindConfigFloat(document, "audio", key);
        return value && *value >= 0.0f && *value <= 1.0f ? value : std::nullopt;
    };
    config.audioVolume = readVolume("volume");
    config.audioMusicVolume = readVolume("music_volume");
    config.audioSoundEffectsVolume = readVolume("sound_effects_volume");
    config.audioVoicesVolume = readVolume("voices_volume");
    config.audioMixWorker = FindConfigValue<bool>(document, "audio", "mix_worker");
    config.audioMuted = FindConfigValue<bool>(document, "audio", "muted");
    config.discordPresenceEnabled = FindConfigValue<bool>(document, "discord", "enabled");
    config.discordClientId = FindConfigValue<std::string>(document, "discord", "client_id");

    config.dvdRoot = FindConfigValue<std::string>(document, "paths", "dvd_root");
    config.modsRoot = FindConfigValue<std::string>(document, "paths", "mods_root");

    return config;
}

// The document's settings, after MigrateLegacyModKeys moved the old bundled-mod keys (the config then carries the notes
// and the moved text).
inline RuntimeUserConfig ParseConfig(std::istream& input, std::string sourceName = "Config.toml") {
    try {
        const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        auto migration = MigrateLegacyModKeys(text);
        std::istringstream migrated(migration ? migration->text : text);
        RuntimeUserConfig config = ParseConfigDocument(toml::parse(migrated, std::move(sourceName)));
        if (migration) {
            config.migrationNotes = std::move(migration->notes);
            config.migratedText = std::move(migration->text);
        }
        return config;
    } catch (const std::exception& exception) {
        std::cerr << "[runtime-config] Invalid TOML; using built-in defaults: "
                  << exception.what() << std::endl;
        return {};
    }
}

// Writes the moved keys back, once: the old ones are gone from the file afterwards (a failed write only leaves the move
// to the next start).
inline void SaveMigratedConfig(const RuntimeUserConfig& config) {
    if (config.migrationNotes.empty()) return;
    for (const auto& note : config.migrationNotes) {
        std::cerr << "[runtime-config] Config.toml: " << note << std::endl;
    }
    std::lock_guard<std::mutex> lock(ConfigWriteMutex());
    if (!RuntimeHostFile::WriteAtomically(ResolveConfigPath(), config.migratedText)) {
        std::cerr << "[runtime-config] Unable to write the moved keys to " << PathToUtf8(ResolveConfigPath())
                  << "; they are moved again at the next start" << std::endl;
    }
}

inline RuntimeUserConfig LoadConfigFile() {
    EnsureConfigFile();
    std::ifstream file(ResolveConfigPath(), std::ios::binary);
    if (!file) return RuntimeUserConfig{};
    RuntimeUserConfig config = ParseConfig(file, PathToUtf8(ResolveConfigPath()));
    file.close();
    SaveMigratedConfig(config);
    config.migratedText.clear();
    return config;
}

inline const RuntimeUserConfig& Get() {
    static RuntimeUserConfig config = LoadConfigFile();
    return config;
}

inline RuntimeUserConfig& Mutable() {
    return const_cast<RuntimeUserConfig&>(Get());
}

// Sets section.key (section may be a dotted table path) to a TOML literal, keeping the rest of the
// document's keys, order and comments. Returns nullopt when the document or value does not parse.
inline std::optional<std::string> UpdateSettingText(const std::string& text, std::string_view section,
                                                    std::string_view key, std::string_view value) {
    try {
        auto root = toml::parse_str<toml::ordered_type_config>(text);
        auto literal = toml::parse_str<toml::ordered_type_config>("v = " + std::string(value));
        auto* table = &root;
        std::istringstream path{std::string(section)};
        for (std::string part; std::getline(path, part, '.');) {
            auto& parent = table->as_table();
            if (!parent.contains(part)) {
                parent[part] = toml::ordered_value(toml::ordered_table{});
            }
            table = &parent.at(part);
            if (!table->is_table()) {
                return std::nullopt;
            }
        }
        if (table->as_table_fmt().fmt == toml::table_format::implicit) {
            table->as_table_fmt().fmt = toml::table_format::multiline;
        }
        auto& slot = table->as_table()[std::string(key)];
        auto& updated = literal.as_table().at("v");
        updated.comments() = slot.comments();
        slot = std::move(updated);
        return toml::format(root);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// Update one TOML value without discarding unrelated settings or user-specific paths. This is
// used by the in-game F10 settings bar. An unparseable file is left untouched.
template <class Operations = RuntimeHostFile::FileOperations>
inline bool WriteSettingFile(const std::filesystem::path& path, std::string_view section,
                             std::string_view key, std::string_view value) {
    std::lock_guard<std::mutex> lock(ConfigWriteMutex());
    std::error_code ec;
    const auto target = RuntimeHostFile::WriteTarget(path, ec);
    if (ec || target.empty()) return false;
    std::string existing;
    std::unique_ptr<FILE, decltype(&std::fclose)> input(RuntimeHostFile::Open(target, "rb"), &std::fclose);
    if (input) {
        char buffer[4096];
        size_t count;
        while ((count = std::fread(buffer, 1, sizeof(buffer), input.get())) != 0) existing.append(buffer, count);
        const bool read = std::feof(input.get()) && !std::ferror(input.get());
        const bool closed = std::fclose(input.release()) == 0;
        if (!read || !closed) return false;
    } else if (errno != ENOENT) {
        return false;
    }
    const auto updated = UpdateSettingText(existing, section, key, value);
    if (!updated) {
        std::cerr << "[runtime-config] Not updating invalid " << PathToUtf8(path) << std::endl;
        return false;
    }

    if (!RuntimeHostFile::WriteAtomically<Operations>(target, *updated)) {
        std::cerr << "[runtime-config] Unable to write " << PathToUtf8(path) << std::endl;
        return false;
    }
    return true;
}

// Settings are written on a thread of their own. Every write replaces the file and waits for the disk, often 50 ms and more
// for the window's size and position after a resize; on the game thread that froze the game and cut the sound.
// Never destroyed: the process may end while the thread waits.
struct SettingWriter {
    struct Item {
        std::string section;
        std::string key;
        std::string value;
    };
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Item> items;
    bool started = false;
    bool writing = false;
};

inline SettingWriter& SettingQueue() {
    static auto* writer = new SettingWriter;
    return *writer;
}

// Waits until every setting changed so far is in the file. Called where the process ends.
inline void FlushSettings() {
    auto& writer = SettingQueue();
    std::unique_lock lock{writer.mutex};
    writer.changed.wait(lock, [&] { return writer.items.empty() && !writer.writing; });
}

// True once the change is queued.
inline bool WriteSetting(std::string_view section, std::string_view key, std::string_view value) {
    auto& writer = SettingQueue();
    {
        std::lock_guard lock{writer.mutex};
        const auto same = std::find_if(writer.items.begin(), writer.items.end(), [&](const SettingWriter::Item& item) {
            return item.section == section && item.key == key;
        });
        if (same != writer.items.end()) {
            same->value = value;
        } else {
            writer.items.push_back({std::string(section), std::string(key), std::string(value)});
        }
        if (!writer.started) {
            writer.started = true;
            std::atexit([] { FlushSettings(); });
            std::thread([&writer] {
                std::unique_lock lock{writer.mutex};
                for (;;) {
                    writer.changed.wait(lock, [&] { return !writer.items.empty(); });
                    const auto item = std::move(writer.items.front());
                    writer.items.pop_front();
                    writer.writing = true;
                    lock.unlock();
                    if (!WriteSettingFile(ResolveConfigPath(), item.section, item.key, item.value)) {
                        std::cerr << "[runtime-config] Setting not saved: " << item.section << "." << item.key << std::endl;
                    }
                    lock.lock();
                    writer.writing = false;
                    writer.changed.notify_all();
                }
            }).detach();
        }
    }
    writer.changed.notify_all();
    return true;
}

inline std::string FormatString(std::string_view value) {
    return toml::format(toml::value(std::string(value)));
}

inline bool SetResolutionMultiplier(float value) {
    Mutable().resolutionMultiplier = value;
    std::ostringstream formatted;
    formatted << value;
    return WriteSetting("video", "resolution_multiplier", formatted.str());
}

inline bool SetWindowSize(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) {
        return false;
    }
    Mutable().windowWidth = width;
    Mutable().windowHeight = height;
    const bool wroteWidth = WriteSetting("video", "window_width", std::to_string(width));
    const bool wroteHeight = WriteSetting("video", "window_height", std::to_string(height));
    return wroteWidth && wroteHeight;
}

inline bool SetWindowPosition(int32_t x, int32_t y) {
    Mutable().windowPosX = x;
    Mutable().windowPosY = y;
    const bool wroteX = WriteSetting("video", "window_x", std::to_string(x));
    const bool wroteY = WriteSetting("video", "window_y", std::to_string(y));
    return wroteX && wroteY;
}

inline bool SetFrameInterpolationFps(uint32_t value) {
    if (!IsSupportedFrameInterpolationFps(value)) {
        return false;
    }
    Mutable().frameInterpolationFps = value;
    return WriteSetting("video", "frame_interpolation_fps", std::to_string(value));
}

inline bool SetMetalFxSpatialUpscaling(bool value) {
    Mutable().metalFxSpatialUpscaling = value;
    return WriteSetting("video", "metalfx_spatial_upscaling", value ? "true" : "false");
}

// Read at startup only: a change takes effect at the next start.
inline bool SetGraphicsApi(std::string value) {
    if (!IsSupportedGraphicsApi(value)) {
        return false;
    }
    Mutable().graphicsApi = value;
    return WriteSetting("video", "graphics_api", FormatString(value));
}

inline bool SetDisplayMode(std::string value) {
    if (!IsSupportedDisplayMode(value)) {
        return false;
    }
    Mutable().displayMode = value;
    return WriteSetting("video", "display_mode", FormatString(value));
}

inline bool SetSkipUnreadyPipelines(bool value) {
    Mutable().skipUnreadyPipelines = value;
    return WriteSetting("video", "skip_unready_pipelines", value ? "true" : "false");
}

inline bool SetVsync(bool value) {
    Mutable().vsync = value;
    return WriteSetting("video", "vsync", value ? "true" : "false");
}

inline bool SetDisableCopyFilter(bool value) {
    Mutable().disableCopyFilter = value;
    return WriteSetting("video", "disable_copy_filter", value ? "true" : "false");
}

inline bool SetMsaa(uint32_t value) {
    if (!IsSupportedMsaa(value)) {
        return false;
    }
    Mutable().msaa = value;
    return WriteSetting("video", "msaa", std::to_string(value));
}

inline bool SetShowFps(bool value) {
    Mutable().showFps = value;
    return WriteSetting("video", "show_fps", value ? "true" : "false");
}

inline bool SetModelOutline(bool value) {
    Mutable().modelOutline = value;
    return WriteSetting("mods.model-outline", "model_outline", value ? "true" : "false");
}

inline bool RumbleEnabled(bool fallback = true) {
    return Get().rumbleEnabled.value_or(fallback);
}

inline bool SetRumbleEnabled(bool value) {
    Mutable().rumbleEnabled = value;
    return WriteSetting("controller", "rumble", value ? "true" : "false");
}

inline int32_t MuteHotkey(int32_t fallback) {
    return Get().muteHotkey.value_or(fallback);
}

inline bool SetMuteHotkey(int32_t value) {
    Mutable().muteHotkey = value;
    return WriteSetting("audio", "mute_key", std::to_string(value));
}

inline bool SetAudioVolume(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    Mutable().audioVolume = value;
    std::ostringstream formatted;
    formatted << value;
    return WriteSetting("audio", "volume", formatted.str());
}

inline bool SetMusicVolume(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    Mutable().audioMusicVolume = value;
    std::ostringstream formatted;
    formatted << value;
    return WriteSetting("audio", "music_volume", formatted.str());
}

inline bool SetSoundEffectsVolume(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    Mutable().audioSoundEffectsVolume = value;
    std::ostringstream formatted;
    formatted << value;
    return WriteSetting("audio", "sound_effects_volume", formatted.str());
}

inline bool SetVoicesVolume(float value) {
    value = std::clamp(value, 0.0f, 1.0f);
    Mutable().audioVoicesVolume = value;
    std::ostringstream formatted;
    formatted << value;
    return WriteSetting("audio", "voices_volume", formatted.str());
}

inline bool SetAudioMixWorker(bool value) {
    Mutable().audioMixWorker = value;
    return WriteSetting("audio", "mix_worker", value ? "true" : "false");
}

inline bool AudioMixWorkerEnabled(bool fallback = true) {
    return Get().audioMixWorker.value_or(fallback);
}

inline bool SetAudioMuted(bool value) {
    Mutable().audioMuted = value;
    return WriteSetting("audio", "muted", value ? "true" : "false");
}

inline bool WidescreenEnabled(bool fallback = false) {
    return Get().widescreen.value_or(fallback);
}

inline bool ForceAspectEnabled(bool fallback = false) {
    return Get().forceAspect.value_or(fallback);
}

inline bool SetForceAspect(bool value) {
    Mutable().forceAspect = value;
    return WriteSetting("video", "force_aspect", value ? "true" : "false");
}

// The in-memory value stays as booted: the window and the dynamic aspect are set up from it once at startup.
inline bool SetWidescreen(bool value) {
    return WriteSetting("video", "widescreen", value ? "true" : "false");
}

// Rewrites a legacy force_16_9 as force_aspect plus the widescreen it implied.
inline void MigrateLegacyForceAspect() {
    if (!Get().legacyForceAspect) {
        return;
    }
    const bool force = ForceAspectEnabled();
    if ((!force || WriteSettingFile(ResolveConfigPath(), "video", "widescreen", "true")) &&
        WriteSettingFile(ResolveConfigPath(), "video", "force_aspect", force ? "true" : "false")) {
        Mutable().legacyForceAspect = false;
    }
}

inline bool WindowPosition(int32_t& x, int32_t& y) {
    if (!Get().windowPosX || !Get().windowPosY) {
        return false;
    }
    x = *Get().windowPosX;
    y = *Get().windowPosY;
    return true;
}

inline uint32_t WindowWidth(uint32_t fallback) {
    return Get().windowWidth.value_or(fallback);
}

inline uint32_t WindowHeight(uint32_t fallback) {
    return Get().windowHeight.value_or(fallback);
}

inline float ResolutionMultiplier(float fallback = 1.0f) {
    return std::max(0.0f, Get().resolutionMultiplier.value_or(fallback));
}

inline bool MetalFxSpatialUpscaling(bool fallback = false) {
    return Get().metalFxSpatialUpscaling.value_or(fallback);
}

inline float AudioVolume(float fallback = 1.0f) {
    return std::clamp(Get().audioVolume.value_or(fallback), 0.0f, 1.0f);
}

inline float MusicVolume(float fallback = 1.0f) {
    return std::clamp(Get().audioMusicVolume.value_or(fallback), 0.0f, 1.0f);
}

inline float SoundEffectsVolume(float fallback = 1.0f) {
    return std::clamp(Get().audioSoundEffectsVolume.value_or(fallback), 0.0f, 1.0f);
}

inline float VoicesVolume(float fallback = 1.0f) {
    return std::clamp(Get().audioVoicesVolume.value_or(fallback), 0.0f, 1.0f);
}

inline bool AudioMuted(bool fallback = false) {
    return Get().audioMuted.value_or(fallback);
}

inline bool GxWorkerEnabled(bool fallback = true) {
    return Get().gxWorker.value_or(fallback);
}

// Target frame rate for frame interpolation, or 0 to disable it.
inline uint32_t FrameInterpolationFps(uint32_t fallback = 0) {
    return Get().frameInterpolationFps.value_or(fallback);
}

// Whether to skip draws whose graphics pipeline has not finished compiling yet.
inline bool SkipUnreadyPipelines(bool fallback = true) {
    return Get().skipUnreadyPipelines.value_or(fallback);
}

inline bool Vsync(bool fallback = false) {
    return Get().vsync.value_or(fallback);
}

inline bool DisableCopyFilter(bool fallback = true) {
    return Get().disableCopyFilter.value_or(fallback);
}

// Samples per pixel the renderer starts with (1 or 4). 4 by default.
inline uint32_t Msaa(uint32_t fallback = 4) {
    return Get().msaa.value_or(fallback);
}

inline bool ShowFps(bool fallback = true) {
    return Get().showFps.value_or(fallback);
}

// The outline around models (mods/bundled/model-outline.cpp). Off by default (opga-recomp issue 4).
inline bool ModelOutline(bool fallback = false) {
    return Get().modelOutline.value_or(fallback);
}

inline bool TextureReplacements(bool fallback = false) {
    return Get().textureReplacements.value_or(fallback);
}

// Dumping only produces the names a replacement would need, so main.cpp
// gates it on TextureReplacements() as well.
inline bool TextureDumps(bool fallback = false) {
    return Get().textureDumps.value_or(fallback);
}

// The master switch of the button prompts (runtime/src/button_prompts.cpp). On by default; off keeps the game's own
// art and loads no icons.
inline bool KeyboardPrompts(bool fallback = true) {
    return Get().keyboardPrompts.value_or(fallback);
}

// auto, keyboard, xbox, playstation, switch, steam or gamecube.
inline std::string ButtonPrompts() {
    return Get().buttonPrompts.value_or("auto");
}

inline bool SetButtonPrompts(std::string value) {
    Mutable().buttonPrompts = value;
    return WriteSetting("video", "button_prompts", FormatString(value));
}

// The options of the bundled mods ([mods.<id>], docs/mod-system-design.md 11.4). Whether a bundled mod is on at all
// is [mods] disabled (DisabledMods) and --disable-mod.
// quick-start (mods/bundled/quick-start.cpp): all three on by default.
inline bool AutoLoadSave(bool fallback = true) {
    return Get().autoLoadSave.value_or(fallback);
}

inline bool SkipLogos(bool fallback = true) {
    return Get().skipLogos.value_or(fallback);
}

inline bool SkipOpeningMovie(bool fallback = true) {
    return Get().skipOpeningMovie.value_or(fallback);
}

// adventure-autosave (mods/bundled/adventure-autosave.cpp, opga-recomp issue 5): off by default.
inline bool AdventureAutoSave(bool fallback = false) {
    return Get().adventureAutoSave.value_or(fallback);
}

inline std::string GraphicsApi(std::string fallback = "auto") {
    return Get().graphicsApi.value_or(std::move(fallback));
}

inline std::string DisplayMode(std::string fallback = "windowed") {
    return Get().displayMode.value_or(std::move(fallback));
}

inline std::string DvdRoot(std::string fallback = "") {
    return Get().dvdRoot.value_or(std::move(fallback));
}

// The one resolver for configured paths. A relative value means the same thing
// everywhere it can be configured: relative to the config file that named it,
// never to the process working directory (docs/WHEELWIZARD_CONTRACT.md).
inline std::filesystem::path ResolveRelativeTo(const std::filesystem::path& base,
                                               const std::string& value) {
    std::filesystem::path path = PathFromUtf8(value);
    if (path.is_relative()) {
        path = base / path;
    }
    return path.lexically_normal();
}

inline std::filesystem::path ResolveRelativeToConfig(const std::string& value) {
    return ResolveRelativeTo(ResolveConfigPath().parent_path(), value);
}

// The extracted DATA directory: [paths] dvd_root when it is set, otherwise
// assets/DATA beside the executable, where the Windows setup installs the disc
// (game/opga-recomp.exe + game/assets/DATA). Empty when neither exists.
inline std::filesystem::path ResolvedDvdRoot() {
    const std::string configured = DvdRoot();
    if (!configured.empty()) {
        return ResolveRelativeToConfig(configured);
    }
    if (const auto executableDirectory = ExecutableDirectory()) {
        std::error_code ec;
        const auto bundled = (*executableDirectory / "assets" / "DATA").lexically_normal();
        if (std::filesystem::is_directory(bundled, ec)) {
            return bundled;
        }
    }
    return {};
}

// [mods] disabled (mods/bundled.h); empty when the key is missing or not a list of strings.
inline std::vector<std::string> DisabledMods() {
    return Get().modsDisabled.value_or(std::vector<std::string>{});
}

// [mods] enabled (mods/loader.h, mod system phase 1 D1): the user mods that are on, in load order; empty when the key
// is missing or not a list of strings.
inline std::vector<std::string> EnabledMods() {
    return Get().modsEnabled.value_or(std::vector<std::string>{});
}

// The user mods folder: [paths] mods_root when it is set (relative to Config.toml, like dvd_root), otherwise mods
// beside the executable (game/mods in the Windows setup). The folder need not exist.
inline std::filesystem::path ModsRoot() {
    const std::string configured = Get().modsRoot.value_or("");
    if (!configured.empty()) {
        return ResolveRelativeToConfig(configured);
    }
    if (const auto executableDirectory = ExecutableDirectory()) {
        return (*executableDirectory / "mods").lexically_normal();
    }
    return ApplicationDataDirectory() / "mods";
}

inline bool DiscordPresenceEnabled(bool fallback = true) {
    return Get().discordPresenceEnabled.value_or(fallback);
}

inline std::string DiscordClientId(std::string fallback = "") {  // no default app: presence stays off until [discord] client_id is set
    return Get().discordClientId.value_or(std::move(fallback));
}

inline void LogLoadedConfig() {
    static const bool logged = [] {
        const auto& config = Get();
        const auto configPath = ResolveConfigPath();
        std::cout << "[runtime-config] " << PathToUtf8(configPath);
        if (!std::filesystem::exists(configPath)) {
            std::cout << " not found; using built-in defaults";
        } else {
            std::cout << " loaded";
            if (config.widescreen) {
                std::cout << " widescreen=" << (*config.widescreen ? "true" : "false");
            }
            if (config.windowWidth || config.windowHeight) {
                std::cout << " window=" << config.windowWidth.value_or(0) << "x"
                          << config.windowHeight.value_or(0);
            }
            if (config.resolutionMultiplier) {
                std::cout << " resolution_multiplier=" << *config.resolutionMultiplier;
            }
            if (config.dvdRoot) {
                std::cout << " dvd_root=" << *config.dvdRoot;
            }
            if (config.graphicsApi) {
                std::cout << " graphics_api=" << *config.graphicsApi;
            }
            if (config.frameInterpolationFps) {
                std::cout << " frame_interpolation_fps=" << *config.frameInterpolationFps;
            }
            if (config.skipUnreadyPipelines) {
                std::cout << " skip_unready_pipelines=" << (*config.skipUnreadyPipelines ? "true" : "false");
            }
            if (config.vsync) {
                std::cout << " vsync=" << (*config.vsync ? "true" : "false");
            }
            if (config.disableCopyFilter) {
                std::cout << " disable_copy_filter=" << (*config.disableCopyFilter ? "true" : "false");
            }
            if (config.msaa) {
                std::cout << " msaa=" << *config.msaa;
            }
            if (config.showFps) {
                std::cout << " show_fps=" << (*config.showFps ? "true" : "false");
            }
            if (config.modelOutline) {
                std::cout << " model_outline=" << (*config.modelOutline ? "true" : "false");
            }
            if (config.textureReplacements) {
                std::cout << " texture_replacements=" << (*config.textureReplacements ? "true" : "false");
            }
            if (config.modsDisabled) {
                std::cout << " mods_disabled=[";
                for (size_t i = 0; i < config.modsDisabled->size(); ++i) {
                    std::cout << (i == 0 ? "" : ",") << (*config.modsDisabled)[i];
                }
                std::cout << "]";
            }
            if (config.autoLoadSave) {
                std::cout << " auto_load_save=" << (*config.autoLoadSave ? "true" : "false");
            }
            if (config.skipLogos) {
                std::cout << " skip_logos=" << (*config.skipLogos ? "true" : "false");
            }
            if (config.adventureAutoSave) {
                std::cout << " adventure_auto_save=" << (*config.adventureAutoSave ? "true" : "false");
            }
            if (config.skipOpeningMovie) {
                std::cout << " skip_opening_movie=" << (*config.skipOpeningMovie ? "true" : "false");
            }
            if (config.keyboardPrompts) {
                std::cout << " keyboard_prompts=" << (*config.keyboardPrompts ? "true" : "false");
            }
            if (config.textureDumps) {
                std::cout << " texture_dumps=" << (*config.textureDumps ? "true" : "false");
            }
            if (config.audioVolume) {
                std::cout << " audio_volume=" << *config.audioVolume;
            }
            if (config.audioMuted) {
                std::cout << " audio_muted=" << (*config.audioMuted ? "true" : "false");
            }
            if (config.discordPresenceEnabled) {
                std::cout << " discord_enabled=" << (*config.discordPresenceEnabled ? "true" : "false");
            }
            if (config.rumbleEnabled) {
                std::cout << " rumble=" << (*config.rumbleEnabled ? "true" : "false");
            }
        }
        std::cout << std::endl;
        return true;
    }();
    (void)logged;
}

} // namespace RuntimeConfigFile
