#pragma once

// Group item_effect of Appendix A.10 (docs/mod-system-phase9.md step 11; vault entities/status-effects "Item effects
// (slots 0-9)"): what an item effect does where `acts_as` and `mirror` (step 5) cannot say it. Fired by runtime-tier
// handlers (owner runtime:item-effect-filters) and by the step 5 wraps (mods/item_effects_guest.cpp), for vanilla slots
// 0-9 and extended 0x10-0x3F alike; players 0-based (CHARAPARAM +0x132).
//
//   item_effect.applying    filter (phased) CharaParam::SetStatusForDuration 8009276C / SetStatusDefaultDuration
//                                           80092824: a before half may deny the set (allow = false: the game's code
//                                           does not run) or change its frames (frames; a vanilla slot 4-8 keeps no
//                                           timer, as the game's setters); an after half sees what was asked.
//   item_effect.mirror      filter          the bits an active extended slot ORs into fighter +0x230 after
//                                           CharaStateFx::Update (its `mirror`); bits 0x80 and 0x800 are AttackMain's
//                                           own (P225) and are taken out of the answer with a hub note.
//   item_effect.guard_break filter (phased) HitContMan::ResolveHitResult 800543A0, fighter against fighter: breaks (the
//                                           hitter's +0x230 & 0x481, 80054494: the sword, the jewel's move) and shielded
//                                           (the defender's +0x230 & 2, 800544CC: the shield) are writable in a before
//                                           half; the game's code then runs with the bits set or cleared for the call;
//                                           an after half sees result (defender hit object +0x80: 1 guard broken).
//   item_effect.armor       filter (phased) CharaDamage::TryArmorAbsorb 8003E220(fighter) -> r3: armored (slot 1 or
//                                           fighter +0x28 & 0x40000000, 8003E25C / 8003E290) is writable in a before
//                                           half; the game's code then runs with the armour given or hidden (its own
//                                           exclusions stay: attack class 0x18-0x1B, reactions 7, 8, 0x10-0x13, 0x15);
//                                           an after half sees absorbed (the result: 1, the hit taken without a
//                                           reaction).
//   item_effect.free_skill  filter          keyed by move: CharaAction::AttackCheck 80033CAC(fighter, first, last)
//                                           (phase "check": the moves first..last start without skill charges, as the
//                                           jewel's +0x230 & 0x100 or, for move 0x15, slot 9's & 0x1000 give them) and
//                                           CharaAction::AttackExit 80032278 (phase "use_up": the jewel / slot 9 used by
//                                           the move is cleared, +0x230 & 0x80 / 0x800 -> ClearStatus 3 / 9 at
//                                           80032390 / 800323B0). The value is free / used up.
//   item_effect.can_guard   veto            CharaAction::CheckCommand 800343DC(fighter, 0x25) and GuardMain 80031C20:
//                                           may the fighter guard now (the game's own refusals, slot 0 or 4, come
//                                           first; a denial makes CheckCommand answer 0 and GuardMain take the
//                                           game's own "slot 0 is on" exit). Not asked for a grab: CheckCommand(0x30),
//                                           or a 0x25 query the game answers as the grab 0x30 (pending grab +0x28 &
//                                           0x40 with a target, told by the mark +0x28 0x80 it sets), and the
//                                           GuardMain run that answer starts (P239).
//
// Queries and actions (Luau opga.status.effect_get / effect_set / effect_clear, mods/script_status.cpp): Get, Set,
// Clear of a player's slot (vanilla 0-9, extended with an entry), through the game's setters and the step 5 wraps.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>
#include <optional>
#include <string>

namespace mods::points::item_effect {

struct Applying {
    uint32_t cp = 0;
    uint32_t player = 0;
    uint32_t slot = 0;
    std::string slotId;        // "vanilla:shoes", "effect-add:haste"
    int32_t frames = 0;        // writable (the call's, or the default's)
    bool byDefault = false;    // SetStatusDefaultDuration
    bool allow = true;         // writable in a before half
};
struct Mirror {
    uint32_t player = 0;
    uint32_t slot = 0;
    std::string slotId;
};
struct GuardBreak {
    uint32_t attacker = 0, defender = 0;  // players
    bool breaks = false;       // writable in a before half
    bool shielded = false;     // writable in a before half
    uint32_t attackClass = 0;
    uint32_t result = 0;       // after: defender hit object +0x80
};
struct Armor {
    uint32_t player = 0;
    uint32_t attackClass = 0;  // fighter +0x1FD4 (the pending attack record's word 0)
    uint32_t reaction = 0;     // fighter +0x1FD8
    bool armored = false;      // writable in a before half
    bool absorbed = false;     // after: the result
};
struct FreeSkill {
    uint32_t player = 0;
    std::string phase;         // "check" (AttackCheck) or "use_up" (AttackExit)
    uint32_t first = 0, last = 0;  // the moves (AttackCheck's r4 / r5; use_up: the move +0x61B0 twice)
};
struct CanGuard {
    uint32_t player = 0;
    std::string where;         // "command" (CheckCommand 0x25) or "guard" (GuardMain)
};

extern PhasedFilterPoint<Applying> applying;   // "item_effect.applying"
extern FilterPoint<Mirror, uint32_t> mirror;   // "item_effect.mirror"
extern PhasedFilterPoint<GuardBreak> guardBreak;  // "item_effect.guard_break"
extern PhasedFilterPoint<Armor> armor;         // "item_effect.armor"
extern FilterPoint<FreeSkill, bool> freeSkill; // "item_effect.free_skill"
extern VetoPoint<CanGuard> canGuard;           // "item_effect.can_guard"

// item_effect.get: a player's slot; nothing without a fighter or for a slot without an entry.
struct View {
    uint32_t slot = 0;
    std::string slotId;
    bool active = false;
    int32_t frames = 0;
};
std::optional<View> Get(uint32_t player, uint32_t slot);
// item_effect.set (frames < 0: SetStatusDefaultDuration) / item_effect.clear. False with `why` without a fighter or
// guest context, for a slot without an entry, or (Set) when the slot did not go on.
bool Set(uint32_t player, uint32_t slot, int32_t frames, std::string* why);
bool Clear(uint32_t player, uint32_t slot, std::string* why);
std::string StringIdOf(uint32_t slot);
bool HasSlot(uint32_t slot);

}  // namespace mods::points::item_effect

namespace mods::points {
// The five wraps' handlers, the ResolveHitResult around-hook of status_behaviour, and the script bindings (mods::Boot,
// before the freeze, after status_behaviour::Attach).
void BindItemEffect();
}  // namespace mods::points
