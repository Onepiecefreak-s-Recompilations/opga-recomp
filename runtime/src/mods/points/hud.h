#pragma once

// Group hud (A.10 / A.11; docs/mod-system-phase9.md L6 and step 14): the icons of statuses and item effects in the
// runtime HUD layer (mods/status_hud.h: content, layout; mods/status_hud_overlay.cpp: drawing). mods::Boot calls Attach
// before the freeze and Configure after the registries.
//
//   status.icon       provider  the picture of a status, keyed by its string id ("status-add:soaked", "vanilla:burning").
//                               Context: player (0 / 1), id, stringId. The answer is a PNG path (UTF-8), empty for no
//                               icon. Default: the entry's look.icon (the last mod's), else none: vanilla statuses have
//                               no icon until a mod gives one (RQ11: the game draws none).
//   item_effect.icon  provider  the same for an item effect (vanilla slots 0-9 and the extended 0x10-0x3F).
//
// The reader (runtime owner runtime:status-hud, battle.tick): while a round runs (battle parameter +0x180 bit 0), per
// fighter (Chara *(0x803F7E18 + 4 p), +0x38 & 5 == 5, CHARAPARAM +0x1E8) whose fighter window shows (the HUD block
// *(0x803F8590) + 0x1F4 + 8 + 0x90 p, word +0x44: 1 while the bars are in, 0 once SlideBars 800B079C slides them out,
// as in pause and at the end of a round), the active statuses (vanilla +0x6C + 8 id with their order bytes +0x104, the
// side slots of mods/status_side.h) and item effects (+0x1C + 8 slot, the side slots of mods/item_effects.h) with a
// picture, placed by status_hud::Layout and published for the overlay thread. Nothing is read when no icon is planned
// and no provider holds a key.
//
//   OPGA_TEST_HUD_PROBE=1 (tests): "[status-hud] shown: P1 0 -> 1 at <n>" when a window's word changes and
//   "[status-hud] icon: P2 status-add:soaked (0x20) order 2 at (0.870, 0.205) size 0.035 picture icons/drop.png at <n>"
//   / "[status-hud] icons: P2 none at <n>" when a fighter's placed icons change (n: fight frames, as the status probe).

#include "mods/hook_hub.h"
#include "mods/status_hud.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mods::points::hud {

inline constexpr uint32_t kHudPtr = 0x803F8590;   // *(...) + 0x1F4: BtlWndMan (Battle::InitHud 8004FA64)
inline constexpr uint32_t kHudOffset = 0x1F4;
inline constexpr uint32_t kBlock = 8, kBlockStride = 0x90;   // the player's HUD block
inline constexpr uint32_t kShown = 0x44;                     // block +0x44: the bars are in (SlideBars 800B079C)

struct IconCtx {
    uint32_t player = 0;
    uint32_t id = 0;
    std::string stringId;
};
extern ProviderPoint<std::string, IconCtx, std::string> statusIcon;   // "status.icon"
extern ProviderPoint<std::string, IconCtx, std::string> effectIcon;   // "item_effect.icon"

// Subscribes the reader to battle.tick (before the freeze, always; it reads nothing while nothing has an icon).
void Attach();
// The planned content icons (after PlanRegistries).
void Configure(status_hud::IconPlan plan);

// What the overlay draws: the placed icons of the last tick, fresh for 200 ms (empty after the round).
struct Frame {
    bool fresh = false;
    std::vector<status_hud::Placed> icons;
};
Frame Current();
// The overlay (mods/status_hud_overlay.cpp, settings_overlay.cpp Draw): nothing while `overlayOpen`.
void DrawOverlay(bool overlayOpen);

}  // namespace mods::points::hud
