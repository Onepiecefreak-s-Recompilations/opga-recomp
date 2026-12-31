#pragma once

// Group battle of Appendix A.8: rounds and rules (vault: entities/battle-pause-menu-and-cheats,
// entities/battle-flow-and-hud). Bundled mod cheats-menu; scripts (phase 3 step 8).
//
//   battle.tick        event           BattleMain::Update 800A2EBC(battle): the round task's tick, every frame of a
//                                      battle, before the game's.
//   battle.damage      filter (phased) CharaParam::ChangeHp 80092F88(cp, amount): damage taken -= amount, so a
//                                      negative amount is damage; `amount` (s16 r4) is writable in a before half.
//                                      cp +0x132 is the player (u16, 0: player 1), +0x120 max HP, +0x122 HP taken (s16).
//   battle.hit_result  filter (phased) HitContMan::ResolveHitResult 800543A0(defender hit object, hit info): the hit
//                                      result +0x80 is chosen inline from the attack (*(info)) and the defender; a
//                                      before half may set the fields it reads, an after half put them back.
//   battle.clock       filter (phased) BattleMain::UpdateTimer 800A2C38(round controller): the clock, a float at
//                                      controller +0xC copied to the battle parameters +0x194 (*(0x803F85A0)); the
//                                      step is 10/9 (0x803FA180) per tick, <= 0 ends the round. `clock` is the float
//                                      before the game's step, writable in a before half (written back when changed).
//
// Once-per-event points (phase 3 step 8; vault entities/battle-flow-and-hud "Once-per-event sites"), each fired after
// the game's code of its site:
//   battle.start       event           Battle::Create 800522C0: the battle work *(0x803F8590) and the battle parameter
//                                      block *(0x803F85A0) exist (Battle::Setup 80051864 made it). Once per battle.
//   battle.round_start event           BattleMain::Create 800A3D00(mode): the round task; `round` is
//                                      BattleParam::GetRoundIndex 80059914 (parameter +0x17C), 0 for the first round
//                                      (AdvanceRound 80059930 runs from StepStartRoundCall before the next round's
//                                      StepStartRound). Not fired when the game's task allocation failed (r3 0).
//   battle.ko          event           BattleMain::CheckKnockout 800A2958(round work), when it returns non-zero (work +4
//                                      bit 2, at most once per round): `winner` = work +8 (1 player 1 won, 2 player 2
//                                      won, 3 both down; types 8 and 0xD write 1 for both down). Time Up does not come
//                                      here (the clock 800A2C38 decides it).
//   battle.end         event           Battle::SetBattleOver 800501D4(void), only when the battle work's flags
//                                      +0 & 0x70000000 were clear before the call (the game's own guard; it then sets
//                                      0x10000000): once per battle. `reason` comes from the call's return address:
//                                      the pause menu's Main Menu / Fighter Select / Forfeit (bl at 800A40B0, 800A40C8,
//                                      800A40EC, after BattleParam 800594C0(4 / 5 / 6)), else the battle's own end.
//                                      The end record (parameter +0x1CC) is written about 400 ms later and is not read.
//
// Script bindings (mods/script_bindings.h, phase 3 step 8):
//   battle.tick        event           remaining, elapsed (the clock words +0x194 / +0x198 of the parameter block)
//   battle.damage      phased filter   player, max_hp, hp_taken (before the call), amount (writable, -32768..32767)
//   battle.clock       phased filter   clock (writable number in the before half; the after half reads the clock the
//                                      game's step left: lower after a tick, unchanged while the round is paused)
//   battle.start       event           type, stage, adventure, wins_needed, p1, p2 (records {character, support,
//                                      costume, cpu}: cpu = parameter +0x7C, 0 for a human)
//   battle.round_start event           round, p1_wins, p2_wins
//   battle.ko          event           round, winner
//   battle.end         event           reason ("finished", "main_menu", "fighter_select", "forfeit"), round, p1_wins,
//                                      p2_wins
// battle.hit_result is not bound (its context is the game's hit objects).
//
// OPGA_TEST_BATTLE_PROBE=1 (tests only, SubscribeBattleProbe): a runtime-tier owner "runtime:battle-probe" logs each
// damage call ("[mods] battle probe damage P<n> amount <vanilla> applied <final> hp_taken <t>/<max>") and each of the
// four events ("[mods] battle probe <point> ...").

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>
#include <string>

namespace mods::points::battle {

struct Tick {
    CpuContext* cpu;
    uint32_t battle;  // r3
};

struct Damage {
    CpuContext* cpu;
    uint32_t cp;     // r3: CHARAPARAM of the fighter
    int32_t amount;  // r4 (s16): writable in a before half
    int32_t vanilla = 0;  // the game's r4 (s16), before any subscriber
};

struct HitResult {
    CpuContext* cpu;
    uint32_t defender;  // r3: the defender's hit object
    uint32_t info;      // r4: the hit info (+0 attack, +4 hitter)
};

struct Clock {
    CpuContext* cpu;
    uint32_t controller;  // r3: the round controller
    float clock = 0.0f;   // controller +0xC before the game's step: writable in a before half (scripts)
};

// One player of the battle parameter block (per-player words, stride 4).
struct Player {
    int32_t character = -1;  // +0x64
    int32_t support = -1;    // +0x6C
    int32_t costume = -1;    // +0x74
    int32_t cpu = -1;        // +0x7C: 0 human, 1-4 the CPU level the AI uses
};

struct Start {
    uint32_t task;        // Battle::Create's result: the battle task
    int32_t type = -1;    // +4 the battle type (vault entities/battle-flow-and-hud "Kinds and types")
    int32_t stage = -1;   // +0x10
    bool adventure = false;  // +8 non-zero: a Grand Adventure battle
    int32_t winsNeeded = -1;  // +0x18
    Player p1, p2;
};

struct Round {
    uint32_t task;        // BattleMain::Create's result: the round task (work at task +0x14)
    uint32_t mode;        // r3 of the call: 1 for types 0 and 0x13, else 0
    int32_t round = -1;   // GetRoundIndex: 0 for the first round
    int32_t p1Wins = -1;  // +0x19C
    int32_t p2Wins = -1;  // +0x1A0
};

struct Ko {
    uint32_t work;        // r3: the round work
    int32_t winner = 0;   // work +8: 1, 2 or 3
    int32_t round = -1;
};

struct End {
    std::string reason;   // "finished", "main_menu", "fighter_select", "forfeit"
    int32_t round = -1;
    int32_t p1Wins = -1;
    int32_t p2Wins = -1;
};

extern EventPoint<Tick> tick;                    // "battle.tick"
extern PhasedFilterPoint<Damage> damage;         // "battle.damage"
extern PhasedFilterPoint<HitResult> hitResult;   // "battle.hit_result"
extern PhasedFilterPoint<Clock> clock;           // "battle.clock"
extern EventPoint<Start> start;                  // "battle.start"
extern EventPoint<Round> roundStart;             // "battle.round_start"
extern EventPoint<Ko> ko;                        // "battle.ko"
extern EventPoint<End> end;                      // "battle.end"

// The guest words the points read (vault entities/battle-flow-and-hud).
inline constexpr uint32_t kBattleWorkPtr = 0x803F8590;  // *(...): the battle work (0x808 bytes), +0 flags
inline constexpr uint32_t kBattleParamPtr = 0x803F85A0; // *(...): the battle parameter block (0x1D0 bytes)

// OPGA_TEST_BATTLE_PROBE=1: the runtime-tier probe (tests). Call before the hub freezes.
void SubscribeBattleProbe();

}  // namespace mods::points::battle
