#pragma once

// The Cheats item in the battle pause menu: the bundled mod cheats-menu (mods/bundled/cheats-menu.cpp; on unless
// [mods] disabled or --disable-mod names it), the Dolphin patch BP-001 (programs/CheatsMenu, opga-work catalog) done by
// the runtime instead of in main.dol.

#include "runtime_config.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace CheatsMenu {

// Guest memory for the cheat flags and the selector table: a block of the runtime arena in mod RAM (mods/mod_ram.h,
// docs/mod-system-phase3.md step 1), taken when the bundled mod subscribes (mods::Boot). It is outside every game heap,
// so the flags keep their value from battle to battle, and ArenaLo stays the game's. The 11 label textures are the text
// service's blocks since phase 3 step 9 (mods/text_service.h).
inline constexpr uint32_t kBlockSize = 0x100;  // flags 8, x offset 4, selector table 5 x 12

// The block's cached address; 0 before the mod subscribed (or when the arena had no room).
inline std::atomic<uint32_t>& BlockAddress() {
    static std::atomic<uint32_t> address{0};
    return address;
}
inline uint32_t BlockBase() { return BlockAddress().load(std::memory_order_relaxed); }

// Set by the bundled mod's subscribe at boot (mods::Boot): the mod is on (not in [mods] disabled, no --disable-mod
// cheats-menu) and has its block.
inline std::atomic<bool>& ModOn() {
    static std::atomic<bool> on{false};
    return on;
}

// Whether the menu is on for this run: the bundled mod is on.
inline bool Enabled() {
    return ModOn().load(std::memory_order_relaxed);
}

} // namespace CheatsMenu
