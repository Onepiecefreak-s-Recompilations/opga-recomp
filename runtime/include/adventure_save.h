#pragma once

// Auto Save during Grand Adventure ([mods.adventure-autosave] adventure_auto_save, off by default; the bundled mod
// adventure-autosave, mods/bundled/adventure-autosave.cpp, opga-recomp issue 5). Not in the game.

#include "runtime_config.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace AdventureSave {

// Guest memory for the "Saving" texture (record, image and palette headers, palette, texels and the draw colour): a
// block of the runtime arena in mod RAM (mods/mod_ram.h, docs/mod-system-phase3.md step 1), taken when the bundled mod
// subscribes (mods::Boot), whether or not the option is on. ArenaLo stays the game's.
inline constexpr uint32_t kBlockSize = 0x1000;  // the layout in adventure-autosave.cpp takes 0x3A0

// The block's cached address; 0 before the mod subscribed (or when the arena had no room).
inline std::atomic<uint32_t>& BlockAddress() {
    static std::atomic<uint32_t> address{0};
    return address;
}
inline uint32_t BlockBase() { return BlockAddress().load(std::memory_order_relaxed); }

// Set by the bundled mod's subscribe at boot (mods::Boot): the mod is on (not in [mods] disabled, no --disable-mod
// adventure-autosave) and has its block.
inline std::atomic<bool>& ModOn() {
    static std::atomic<bool> on{false};
    return on;
}

// Whether the option is on for this run: the bundled mod on and [mods.adventure-autosave] adventure_auto_save (read
// once).
inline bool Enabled() {
    if (!ModOn().load(std::memory_order_relaxed)) return false;
    static const bool enabled = RuntimeConfigFile::AdventureAutoSave();
    return enabled;
}

} // namespace AdventureSave
