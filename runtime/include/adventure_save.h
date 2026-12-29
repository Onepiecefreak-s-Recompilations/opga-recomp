#pragma once

// Auto Save during Grand Adventure ([game] adventure_auto_save, off by default; hle/opga/adventure_save.cpp,
// opga-recomp issue 5). Not in the game.

#include "cheats_menu.h"
#include "guest_abi/guest_region.h"
#include "runtime_config.h"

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

// Whether the option is on for this run ([game] adventure_auto_save; OPGA_HLE_ADVENTURE_SAVE=0 turns it off for one
// run, =1 on). Inline, so system_bridge.cpp can decide the arena without linking adventure_save.cpp.
inline bool Enabled() {
    static const bool enabled = [] {
        const char* v = std::getenv("OPGA_HLE_ADVENTURE_SAVE");
        if (v && v[0] == '0') return false;
        if (v && v[0] == '1') return true;
        return RuntimeConfigFile::AdventureAutoSave();
    }();
    return enabled;
}

} // namespace AdventureSave
