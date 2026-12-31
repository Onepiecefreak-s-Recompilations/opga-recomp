#pragma once

// Auto Save during Grand Adventure ([game] adventure_auto_save, off by default; the bundled mod adventure-autosave,
// mods/bundled/adventure-autosave.cpp, opga-recomp issue 5). Not in the game.

#include "cheats_menu.h"
#include "guest_abi/guest_region.h"
#include "runtime_config.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace AdventureSave {

// Guest memory for the "Saving" texture (record, image and palette headers, palette, texels and the draw colour):
// right after the Cheats block at the start of the OS arena. With the option on, the runtime seeds arenaLo this much
// higher (system_bridge.cpp), so the game's heaps start after it.
inline constexpr uint32_t kBlockSize = 0x1000;  // the layout in adventure_save.cpp takes 0x3A0
inline uint32_t BlockBase() {
    return ::GuestRegion::CurrentFacts().mem1ArenaLo + (CheatsMenu::Enabled() ? CheatsMenu::kBlockSize : 0u);
}

// Set by the bundled mod's subscribe at boot (mods::Boot, before system_bridge.cpp lays out the arena): the mod is on
// (not in [mods] disabled, no --disable-mod adventure-autosave).
inline std::atomic<bool>& ModOn() {
    static std::atomic<bool> on{false};
    return on;
}

// Whether the option is on for this run: the bundled mod on and [game] adventure_auto_save (OPGA_HLE_ADVENTURE_SAVE=0
// turns it off for one run, =1 on). Inline, so system_bridge.cpp can decide the arena without linking the mod.
inline bool Enabled() {
    if (!ModOn().load(std::memory_order_relaxed)) return false;
    static const bool enabled = [] {
        const char* v = std::getenv("OPGA_HLE_ADVENTURE_SAVE");
        if (v && v[0] == '0') return false;
        if (v && v[0] == '1') return true;
        return RuntimeConfigFile::AdventureAutoSave();
    }();
    return enabled;
}

} // namespace AdventureSave
