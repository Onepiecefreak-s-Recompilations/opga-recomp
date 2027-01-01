#pragma once

// Status probe (tests only; docs/test-entry.md, docs/mod-system-phase9.md step 1):
//
//   OPGA_TEST_STATUS_PROBE=<frames>[,<frames>...]
//     From the fight anchor (the first battle.tick with the round running, battle parameter +0x180 bit 0: the anchor of
//     OPGA_TEST_ENTER=versus), at each battle.tick, per fighter (Chara *(0x803F7E18 + 4i), active when +0x38 & 5 == 5,
//     CHARAPARAM at +0x1E8), "fighter: P1 <Chara> cp <cp> hp <taken>/<max> at <n>" at its first tick and for a new
//     CHARAPARAM, then a line for every change since the previous tick of:
//     - the 19 status slots CHARAPARAM +0x6C + 8 id {s16 active, s16 duration, s16 elapsed}:
//         "status: P2 set 0 dur 300 order 1 at 61"          (active 0 -> non-zero, or elapsed went back while active)
//         "status: P2 end 0 dur 300 elapsed 299 at 361"     (active -> 0; elapsed as last seen)
//         "status: P2 dur 0 300 -> 600 at 90"               (the duration changed while active)
//     - the order bytes +0x104 + id: "order: P2 0:1 4:2 at 61" (the non-zero bytes);
//     - the 10 item-effect slots +0x1C + 8 slot {u32 active, s16 frames left}:
//         "effect: P1 slot 2 on 900 at 61" (" value <v>" when the active word is not 1; "(again)" for a re-set, frames
//         left went up), "effect: P1 slot 2 off at 961";
//     - the mirror words of the fighter +0x228, +0x22C, +0x230: "mirror: P1 +0x230 0x0 -> 0x4 at 61";
//     - HP taken +0x122 (s16, of max +0x120): "hp: P2 taken 0 -> 13 at 81".
//     A change made during fight frame N (by the game or an OPGA_TEST_FORCE action) shows "at N + 1": the probe reads at
//     the start of each tick, before the forces of that tick (mods::Boot arms it before the test entry).
//     At each listed fight frame one line per fighter: "snapshot at 300: P1 hp 195/2600; status 0 dur 300 elapsed 239
//     order 1; effects 2 left 661; mirror 0x0 0x2000000 0x4; order 0:1" ("status -" / "effects -" when none).
//   fighter.param_reset (mods/points/fighter_param.h): "reset: P<n> create|reset cp <addr> at <frame|setup>"; the probe
//   then takes the slots as they are without change lines.
//
// Each line starts with "[status-probe] ". Without the switch nothing subscribes.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mods::status_probe {

// Reads the switch and subscribes (before the Hook Hub freezes, mods::Boot). Does nothing without it.
void Arm();
bool Armed();

// Phase 9 steps 4 and 5: the side slots of extended statuses and item effects on the same lines. `changes` runs at
// every tick after the vanilla slots (push lines without the prefix and without " at <n>", the probe appends it);
// `reset` after a fighter.param_reset (take the slots as they are); `snapshot` adds text to the snapshot line.
struct Fighter {
    uint32_t player = 0;   // 0 or 1
    uint32_t fighter = 0;  // the Chara
    uint32_t cp = 0;       // its CHARAPARAM
};
struct Extra {
    std::function<void(const Fighter&, std::vector<std::string>& lines)> changes;
    std::function<void(const Fighter&)> reset;
    std::function<std::string(const Fighter&)> snapshot;
};
void AddExtra(Extra extra);

}  // namespace mods::status_probe
