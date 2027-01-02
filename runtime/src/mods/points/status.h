#pragma once

// Group status of Appendix A.10 (docs/mod-system-phase9.md step 7; vault entities/status-effects): the status hook
// points for C++ owners and scripts, without the look and behaviour rows (steps 10, 13, 14). No adapter of their own:
// the runtime-tier wraps of the status side block (mods/status_side.h, owner runtime:status, always attached) fire them,
// so the points see vanilla and added statuses alike (ids: vanilla 0-0x12, added 0x20-0xFF; players 0-based, as cp
// +0x132).
//
//   status.from_hit   filter (phased)  CharaDamage::ApplyStatusEffect 8003B178(fighter, hit type): which status and how
//                                      many frames a hit type gives, before the stat scaling. The context starts as the
//                                      plan's answer (the game's case, a vanilla edit's duration / scaled_by_stat, an
//                                      added status's hit type); a before half may write hit_type, status (-1: none),
//                                      frames and scaled. A changed hit_type with the rest unchanged takes the new hit
//                                      type's answer. The base body always runs with the (new) hit type (its burning
//                                      contact, status 9 and oil parts run for every type); when the answer differs from
//                                      the game's case, the game's Set at 8003B398 gets the answer (or is skipped for
//                                      -1), and a hit type without a case gets a Set after the base body. frames x
//                                      GetDamageStatFactor(defender player, 6) 80094750 (fctiwz) when scaled. After
//                                      halves see what was asked.
//   status.applying   veto             CharaStatus::Set 800921F0(cp, id, frames), after the rule refusals (hidden,
//                                      blocks): may this fighter get this status now. "Keyed by status": the context's
//                                      status / status_id; every Set of a status with a slot is asked, re-sets of an
//                                      active slot included (rule words 8 / 9 set every frame). A denial returns
//                                      without the base (probe: "refused <id> (denied by status.applying)").
//   status.applied    event            a slot became active (Set of an inactive slot); cause "hit" (ApplyStatusEffect's
//                                      Set at 8003B398 or the one after its base), "contact" (its burning contact at
//                                      8003B1EC), "rule" (UpdatePreAction's rule words 8 / 9, 80034F1C / 80034F3C),
//                                      "reaction" (the frozen reactions, 80039A84 / 80039CC8), "set" (any other call:
//                                      test forces, opga.status.set)
//   status.ended      event            an active slot went off in one of the wrapped functions: cause "time"
//                                      (UpdateTimedEffects 800922DC: elapsed passed a positive duration), "clear"
//                                      (CharaStatus::Clear 800921D4), "group" (Set of another member of its group,
//                                      0xE-0x10 or a mod group), "ends_on" (the set of a status it ends on). Not seen:
//                                      inline writes of the active halfword outside these functions, and the round
//                                      reset (CharaParam::Reset clears the block as a whole).
//   status.tick       provider         keyed by status string id ("vanilla:poison", "<mod>:<name>"): the per-frame work
//                                      of one active status in UpdateTimedEffects, asked every pass after elapsed + 1
//                                      (not on the pass it ends). The result is an HP amount given to
//                                      CharaParam::ChangeHp 80092F88(cp, amount, can_ko ? 0 : 2, 0, 1) when non-zero
//                                      (negative: damage; positive: a heal, which the game clamps at 0 taken). vanilla():
//                                      an added status's or an edited vanilla status's data tick (returns its amount,
//                                      not applied), else the game's case of a vanilla status, run alone by the
//                                      hide-and-run of L4 (it applies its own damage; returns 0). A vanilla status with a
//                                      provider or a data tick is hidden across the base body (its case and elapsed do
//                                      not run there); nothing vanilla is touched while no provider or edit names it.
//
// Phase 9 step 10 (mods/status_behaviour.h): the behaviour points, fired by the status behaviour's wraps and handlers
// (owner runtime:status-behaviour), each whether or not a mod gives a behaviour field:
//
//   status.speed       filter          CharaAction::GetMoveSpeedRate 8002FE40(fighter) -> f1: the rate after the
//                                      game's body and the product of the active statuses' and extended item effects'
//                                      speed; the value is the rate (a float), ctx the vanilla rate and the factor.
//   status.input       filter (phased) CharaAction::RemapInput 80034844(fighter, &x, &z, &buttons), the pad callback: a
//                                      before half may write x, z and buttons (the game then rotates / shuffles them
//                                      when fighter +0x228 & 0x84 / 0x80), an after half sees and may write the result.
//                                      rotate / shuffle: what the game will do (+0x228 bits, +0x24 bit 1 clear).
//   status.contact     filter (phased) after HitContMan::ResolveHitResult 800543A0, one call per active contact status
//                                      of the attacker: pass (writable in a before half; default: result 0, 1, 5 or 6
//                                      and attack class 9 / 10) moves the status to the defender (its duration) and
//                                      clears it on the attacker; an after half sees what was done.
//   status.environment filter          per active status with ends_on = ["water"], each frame (status.fx_after):
//                                      whether it ends now (default: Stage::HasWater and y <= the water height).
//   status.cleanse     list            while the cleanse counter (fighter +0x64D8) runs: the statuses it clears, ids
//                                      by string id ("vanilla:poison"); the game's six first (it has cleared them
//                                      itself, so removing one of them does not keep it), then cleansed = true.
//
// Queries and actions (design 10.4; C++ here, Luau in mods/script_status.cpp): Get, Set, Clear take a player 0-1 and a
// status id. Set / Clear call the game's CharaStatus::Set / Clear through the wraps (refusals, vetoes, groups, order,
// events) at once, on the caller's guest context: from a hook handler of a battle (the game fiber), false outside a
// battle.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>
#include <optional>
#include <string>

namespace mods::points::status {

struct FromHit {
    CpuContext* cpu;
    uint32_t fighter = 0;      // r3
    uint32_t cp = 0;           // fighter +0x1E8
    uint32_t player = 0;       // cp +0x132
    uint32_t hitType = 0;      // r4: writable in a before half (0-0xFF)
    int32_t status = -1;       // the answer: writable (-1 none, a status with a slot)
    int32_t frames = 0;        // writable, before the scaling
    bool scaled = false;       // writable
    uint32_t vanillaHitType = 0;  // the game's r4
};

struct Applying {
    uint32_t cp = 0;
    uint32_t player = 0;
    uint32_t status = 0;
    std::string statusId;
    int32_t frames = 0;        // Set's r5 (s16)
    std::string cause;         // as status.applied
};

struct Change {
    uint32_t cp = 0;
    uint32_t player = 0;
    uint32_t status = 0;
    std::string statusId;
    int32_t duration = 0;
    int32_t elapsed = 0;
    std::string cause;
};

struct Tick {
    uint32_t cp = 0;
    uint32_t player = 0;
    uint32_t status = 0;
    std::string statusId;
    int32_t duration = 0;
    int32_t elapsed = 0;       // after this pass's + 1
    bool canKo = false;        // writable: ChangeHp flags 0 instead of 2 for the result
};

extern PhasedFilterPoint<FromHit> fromHit;                  // "status.from_hit"
extern VetoPoint<Applying> applying;                        // "status.applying"
extern EventPoint<Change> applied;                          // "status.applied"
extern EventPoint<Change> ended;                            // "status.ended"
extern ProviderPoint<std::string, Tick, int32_t> tick;      // "status.tick"

// Phase 9 step 10.
struct Speed {
    uint32_t fighter = 0;
    uint32_t player = 0;
    float vanilla = 1.0f;      // the game's rate
    float factor = 1.0f;       // the product of the speed fields
};
struct Input {
    CpuContext* cpu;
    uint32_t fighter = 0;
    uint32_t player = 0;
    float x = 0.0f, z = 0.0f;  // the stick vector (writable)
    uint32_t buttons = 0;      // the pad's button word (writable)
    bool rotate = false, shuffle = false;
};
struct Contact {
    uint32_t attacker = 0;     // players
    uint32_t defender = 0;
    uint32_t status = 0;
    std::string statusId;
    uint32_t attackClass = 0;  // attack word 0
    uint32_t result = 0;       // defender hit object +0x80
    bool pass = false;         // writable in a before half
};
struct Environment {
    uint32_t player = 0;
    uint32_t status = 0;
    std::string statusId;
    std::string kind;          // "water"
    float y = 0.0f;            // the fighter's y (Hit::GetPosition(fighter +0x280) +4)
    float level = 0.0f;        // Stage::GetWaterHeight
    bool hasWater = false;
};
struct Cleanse {
    uint32_t player = 0;
    int32_t counter = 0;       // fighter +0x64D8 before the game's count-down
};
extern FilterPoint<Speed, float> speed;                     // "status.speed"
extern PhasedFilterPoint<Input> input;                      // "status.input"
extern PhasedFilterPoint<Contact> contact;                  // "status.contact"
extern FilterPoint<Environment, bool> environment;          // "status.environment"
extern ListPoint<Cleanse, uint32_t> cleanse;                // "status.cleanse"

// Whether any of the five has a subscriber (after the freeze).
bool AnySubscribed();

// status.get: the slot of `status` of a player's fighter; nothing without a fighter (outside a battle) or for a status
// without a slot (the read-only states, unknown ids).
struct View {
    uint32_t id = 0;
    std::string stringId;
    bool active = false;
    int32_t duration = 0, elapsed = 0;
    uint32_t order = 0;
};
std::optional<View> Get(uint32_t player, uint32_t status);
// status.set / status.clear. False with `why` when there is no fighter or guest context, the status has no slot, or
// (Set) the status did not go on (refused, vetoed). Clear: true when the slot was on and is off.
bool Set(uint32_t player, uint32_t status, int32_t frames, std::string* why);
bool Clear(uint32_t player, uint32_t status, std::string* why);
// The CHARAPARAM of a player's fighter (*(0x803F7E18 + 4 player) +0x1E8), or 0.
uint32_t CpOf(uint32_t player);
// The status entry's string id ("vanilla:burning") or "status 0x<id>".
std::string StringIdOf(uint32_t status);

}  // namespace mods::points::status

namespace mods::points {
// The script bindings of the five points (mods::Boot, after status_side::Attach; not in BindAll: the group has no site
// of its own and reads the status plan, which the hub's unit tests do not link).
void BindStatus();
}  // namespace mods::points
