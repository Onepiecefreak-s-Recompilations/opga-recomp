#pragma once

// Group ai of Appendix A.12: computer fighters (vault: entities/battle-flow-and-hud "CPU level: where the AI reads it",
// entities/training-mode). Phase 3 step 8.
//
//   ai.level  filter  BattleParam::GetPlayerCpuLevel 8005A3F4(player): the word +0x7C + 4 * player of the battle
//                     parameter block *(0x803F85A0), 0 for a human, 1-4 for a CPU (-1 without a block). Every reader of
//                     the CPU level goes through it (AISystem::InitAiMan 8001FB68 copies it into AI work +0x1A and
//                     derives +0x1E; CharaAction::SetupFighter 80035F48 logs "[AI] P%d cpu level %d" from it; the VS
//                     screen, Battle::Setup and StepStartRoundCall read it too), so a filter on its result changes the
//                     level the AI uses and every place that shows it.
//
//                     The value is the CPU level 0-3, the game's own scale of the "[AI] P%d cpu level" line (the word
//                     less 1: SetupFighter's switch at 8003625C-80036310 logs 2 -> 1, 3 -> 2, 4 -> 3, and 1 -> 0). The
//                     filter runs only for a CPU player (a word of 1-4): a human (0) stays human and the -1 of no block
//                     is kept, so no subscriber can turn a player into a CPU. A result is kept within 0-3 (scripts: a
//                     result out of 0-3 is the script's error).
//
//                     AISystem::SetCpuLevel 8001F6B4 (Training's CPU behaviour, the Krieg armour) and SetupFighter
//                     return nothing; they are not filtered (docs/mod-system-phase3.md step 8, RQ).
//
// Script binding: ai.level (filter, integer 0-3), fields player (0 or 1).

#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::ai {

struct Level {
    uint32_t player;  // r3: 0 or 1
    int32_t word;     // the game's word (1-4)
};

extern FilterPoint<Level, int32_t> level;  // "ai.level"

}  // namespace mods::points::ai
