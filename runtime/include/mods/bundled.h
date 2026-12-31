#pragma once

// Bundled mods (docs/mod-system-design.md 9.6; mod system phase 0 step 8 in docs/mod-system-phase0.md): the runtime's
// optional game features written as mods in C++ against the Hook Hub (mods/hook_hub.h). Each is one
//
//   OPGA_BUNDLED_MOD("cheats-menu", "Cheats menu", SubscribeCheatsMenu);
//
// line in runtime/src/mods/bundled/<id>.cpp, where `void SubscribeCheatsMenu(mods::OwnerId owner)` subscribes the
// mod's handlers to hook points. At boot every bundled mod that is not turned off gets an owner of tier Bundled (its
// id) and subscribes, in id order (that is the bundled tier's load order); then the hub freezes. A mod is turned off by
// Config.toml `[mods] disabled = ["<id>", ...]` or by `--disable-mod <id>` on the command line (test runs); its hook
// points then have no subscriber, and the hub sites only it used run the game's code. Ids are [a-z0-9-]; an id in the
// disabled list that names no bundled mod is reported and ignored.
//
// A mod with options for the Mods page (F10 > Mods, runtime/src/mods_page.cpp; docs/mod-system-phase1.md D7) declares
// them with a second macro and a static array of BundledModOption:
//
//   const mods::BundledModOption kOptions[] = {{"skip_logos", "Skip the logos", mods::BundledOptionType::Bool, true}};
//   OPGA_BUNDLED_MOD_WITH_OPTIONS("quick-start", "Quick start", SubscribeQuickStart, kOptions);
//
// Each option is the key `[mods.<id>] <key>` of Config.toml, which the mod reads itself (runtime_config.h). The page
// writes it; the change applies at the next start unless the option has an `apply` function.

#include "mods/hook_hub.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace mods {

enum class BundledOptionType { Bool };

// One option of a bundled mod: [mods.<id>] <key> in Config.toml (phase 1 D7). Only bool options so far.
struct BundledModOption {
    const char* key;                    // "skip_logos"
    const char* label;                  // "Skip the logos": the Mods page's checkbox
    BundledOptionType type = BundledOptionType::Bool;
    bool defaultValue = false;          // the value without the key
    const char* description = nullptr;  // the checkbox's tooltip; may be null
    // For an option that takes effect at once (model-outline's switch, also on F10 > Graphics): its current value and
    // how to change it while the game runs. Both null for an option the mod reads at the start.
    bool (*current)() = nullptr;
    void (*apply)(bool value) = nullptr;
};

struct BundledMod {
    const char* id;                    // "cheats-menu": the owner id, the key of [mods] disabled and --disable-mod
    const char* name;                  // "Cheats menu": for the Mods page (phase 1) and the log
    void (*subscribe)(OwnerId owner);  // subscribes the mod to hook points, before HookHub::Freeze
    const BundledModOption* options = nullptr;  // OPGA_BUNDLED_MOD_WITH_OPTIONS; null without options
    size_t optionCount = 0;
};

namespace bundled {

// The OPGA_BUNDLED_MOD lines, by id.
std::vector<const BundledMod*> All();
const BundledMod* Find(std::string_view id);

struct Selection {
    std::vector<std::string> enabled;   // in load order (id order)
    std::vector<std::string> disabled;  // bundled mods turned off
    std::vector<std::string> unknown;   // ids of the disabled list that name no bundled mod
};

// Registers an owner and runs `subscribe` for every bundled mod whose id is not in `disabled`. Once, before
// HookHub::Freeze (mods::Boot). A malformed or repeated id is a HookError.
Selection Subscribe(const std::vector<std::string>& disabled);

// Whether a bundled mod is on (after Subscribe).
bool Enabled(std::string_view id);

}  // namespace bundled

namespace detail {
void RegisterBundledMod(const BundledMod* mod);
struct BundledModRegistrar {
    explicit BundledModRegistrar(const BundledMod* mod) { RegisterBundledMod(mod); }
};
// Tests only: forget which mods Subscribe turned on (the OPGA_BUNDLED_MOD lines stay).
void ResetBundledModsForTesting();
}  // namespace detail

}  // namespace mods

#define OPGA_DETAIL_BUNDLED_CAT(a, b) a##b
#define OPGA_DETAIL_BUNDLED_UNIQUE(a, b) OPGA_DETAIL_BUNDLED_CAT(a, b)

// One bundled mod: its id, its display name and its subscribe function. At namespace scope, once per mod. The objects
// are named by __COUNTER__, so two mods in one translation unit (the runtime's unity build) do not collide.
#define OPGA_BUNDLED_MOD(id, name, subscribe) OPGA_DETAIL_BUNDLED_MOD(id, name, subscribe, nullptr, 0, __COUNTER__)
// The same with options: `options` names a static array of mods::BundledModOption.
#define OPGA_BUNDLED_MOD_WITH_OPTIONS(id, name, subscribe, options) \
    OPGA_DETAIL_BUNDLED_MOD(id, name, subscribe, options, sizeof(options) / sizeof((options)[0]), __COUNTER__)
#define OPGA_DETAIL_BUNDLED_MOD(id, name, subscribe, options, count, n)                                               \
    static const ::mods::BundledMod OPGA_DETAIL_BUNDLED_UNIQUE(opga_bundled_mod_, n){id, name, &subscribe, options,  \
                                                                                     count};                          \
    static const ::mods::detail::BundledModRegistrar OPGA_DETAIL_BUNDLED_UNIQUE(opga_bundled_mod_registrar_, n)(   \
        &OPGA_DETAIL_BUNDLED_UNIQUE(opga_bundled_mod_, n))
