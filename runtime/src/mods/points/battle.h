#pragma once

// Group battle of Appendix A.8: rounds and rules (vault: entities/battle-pause-menu-and-cheats,
// entities/battle-flow-and-hud). Bundled mod cheats-menu.
//
//   battle.tick        event           BattleMain::Update 800A2EBC(battle): the round task's tick, every frame of a
//                                      battle, before the game's.
//   battle.damage      filter (phased) CharaParam::ChangeHp 80092F88(cp, amount): damage taken -= amount, so a
//                                      negative amount is damage; `amount` (s16 r4) is writable in a before half.
//                                      cp +0x132 is the player (0: player 1), +0x120 max HP, +0x122 HP taken.
//   battle.hit_result  filter (phased) HitContMan::ResolveHitResult 800543A0(defender hit object, hit info): the hit
//                                      result +0x80 is chosen inline from the attack (*(info)) and the defender; a
//                                      before half may set the fields it reads, an after half put them back.
//   battle.clock       filter (phased) BattleMain::UpdateTimer 800A2C38(round controller): the clock, a float at
//                                      controller +0xC copied to the battle parameters +0x194 (*(0x803F85A0)); the
//                                      step is 10/9 (0x803FA180) per tick, <= 0 ends the round.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::battle {

struct Tick {
    CpuContext* cpu;
    uint32_t battle;  // r3
};

struct Damage {
    CpuContext* cpu;
    uint32_t cp;     // r3: CHARAPARAM of the fighter
    int32_t amount;  // r4 (s16): writable in a before half
};

struct HitResult {
    CpuContext* cpu;
    uint32_t defender;  // r3: the defender's hit object
    uint32_t info;      // r4: the hit info (+0 attack, +4 hitter)
};

struct Clock {
    CpuContext* cpu;
    uint32_t controller;  // r3: the round controller
};

extern EventPoint<Tick> tick;                    // "battle.tick"
extern PhasedFilterPoint<Damage> damage;         // "battle.damage"
extern PhasedFilterPoint<HitResult> hitResult;   // "battle.hit_result"
extern PhasedFilterPoint<Clock> clock;           // "battle.clock"

}  // namespace mods::points::battle
