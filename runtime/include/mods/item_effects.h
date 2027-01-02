#pragma once

// The item-effect side block (mod system phase 9 step 5, docs/mod-system-phase9.md L3 and step 5; design 12.8 item 2,
// A.17 item_effect.route): the slots of the extended item effects 0x10-0x3F, kept per CHARAPARAM in mod RAM and run by
// the same code paths as the game's ten slots, and `acts_as` / `mirror`, with which an extended effect reuses what the
// game's readers of the fixed slots and of the mirror word already do.
//
// Game facts (Ghidra opga, read-only, 2027-01-01; vault entities/status-effects "Item effects (slots 0-9)"):
// - A slot is CHARAPARAM +0x1C + 8 slot {u32 active, s16 frames left}, slots 0-9. GetStatusTimer 80092708 (lhax +0x20),
//   GetStatusValue 80092728 (lwzx +0x1C) and ClearStatus 80092748 (stw 0 / sth 0) return / do nothing for cp 0 and have
//   no bound on the slot.
// - SetStatusForDuration 8009276C(cp, slot, s16 frames) and SetStatusDefaultDuration 80092824(cp, slot): slot 9 or 0-3
//   first clear slots 0-3 and 9, both words (800927A8-800927FC / 80092860-800928B4), then store active 1 and the frames
//   (the argument at 80092808; 900 = li 0x384 at 800928BC); slots 4-8 store active 1 and frames 0 (the argument is not
//   read, 80092810 / 800928CC); above 9 and below 0 return (bgelr 80092788, bltlr 80092798).
// - CharaParam::Update 80093460 counts each slot down (8009356C-8009363C): frames 0 is skipped, else frames - 1 and at
//   <= 0 the active word is cleared. UpdatePreAction 80034E4C calls it at 80035740 and, later in the same call,
//   CharaStateFx::Update 80082BE4(fighter) at 80035A9C: once per fighter per frame, the countdown first.
// - CharaStateFx::Update's slot loop (80085154-80085330, slots 0-9 without 8): GetStatusValue(cp, slot) (return address
//   80085184); while it is non-zero the mask (0x80300B58 + 0x50 + 4 slot, tables: vanilla) is ORed into fighter
//   +0x230 every frame (80085248-80085254) and GetStatusTimer (return 80085224) is asked for the 180-frame warning;
//   while it is 0 and the mask is still set, the end path runs once (ClearHitFlags 800855A4, SetItemEffectIcon(slot, 0)
//   for 0-3, SetPlayerValue50 for 3, andc of the mask at 80085300-8008530C). The mask bit is the loop's only "was
//   active" state.
// - The 27 callers of GetStatusValue read fixed slots (CallerName's table in mods/item_effects.cpp) except CmdBranch
//   80024360 (condition 0x1C, a script value) and CharaStateFx::Update 80085180 (the loop). No inline reader of the
//   slot words was found; besides the setters, ClearStatus, the countdown and CharaParam::Reset 8009333C store them.
//
// Rules of the side block (L3):
// - An extended id with an entry in the plan (Configure) is routed to the side block by all six functions; every other
//   id runs the game's code (slots 0-9 as vanilla; an id without an entry keeps the game's unbounded read).
// - Frames: SetStatusForDuration gives the frames of the call; SetStatusDefaultDuration the entry's `duration`, or 900
//   frames when the entry has none (the game's default of the timed slots; effect-add:wall); `duration = 0` is an
//   untimed effect, set with frames 0 by both setters (as slots 4-8). The countdown after the game's is the game's rule.
// - `acts_as`: GetStatusValue(cp, n) for a vanilla slot n that is 0 answers 1 while an active extended slot lists n,
//   for every caller but CharaStateFx::Update's loop (so the vanilla slot's particle, icon, warning and end path stay
//   the vanilla slot's; the look is step 13's). ClearStatus(cp, n) also clears the active extended slots that act as n
//   (the KO, AttackExit and DamageMain clears end them as they end the slot they stand for).
// - `mirror`: after CharaStateFx::Update the bits of the active extended slots are ORed into fighter +0x230. The bits
//   the runtime added (not already set by the game) are taken out again just before the next call, so the loop never
//   sees a bit it did not set and its end path does not run for them.
// - `group = "item"`: setting a vanilla 0-3 / 9 slot clears the extended slots of the group (after the game's code);
//   setting an extended slot of the group clears slots 0-3 and 9 as the game's own group clear does (both words) and
//   the other extended slots of the group.
// - A side block is made for a CHARAPARAM on fighter.param_reset (Create) and zeroed on Reset; the block of a player's
//   earlier CHARAPARAM is freed when a new one is created for that player.
//
// Internal event status.fx_after (runtime tier, steps 10 and 13): after CharaStateFx::Update and the mirror bits.

#include "mods/hook_hub.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

struct CpuContext;

namespace mods::statuses {
struct Plan;
}

namespace mods::item_effects {

inline constexpr uint32_t kFirstId = 0x10, kLastId = 0x3F;     // the extended ids (L1)
inline constexpr uint32_t kSideSlots = kLastId - kFirstId + 1;  // 0x30
inline constexpr uint32_t kVanillaSlots = 10;
inline constexpr uint32_t kGroupSlots = 0x20F;                  // slots 0-3 and 9 (bits)
inline constexpr int16_t kDefaultFrames = 900;                  // SetStatusDefaultDuration 800928BC
inline constexpr uint32_t kSlots = 0x1C;                        // CHARAPARAM +0x1C + 8 slot
inline constexpr uint32_t kCp = 0x1E8;                          // fighter +0x1E8: the CHARAPARAM
inline constexpr uint32_t kMirror = 0x230;                      // fighter +0x230: the item-effect mirror word
inline constexpr uint32_t kFxLoopCall = 0x80085184;             // CharaStateFx::Update's GetStatusValue return address
inline constexpr uint32_t kBlockSize = kSideSlots * 8;          // one side block: {u32 active, s16 frames, u16 0} x 0x30

// An extended item effect as the side block runs it (from the item_effect plan, mods/status_content.h).
struct Definition {
    uint32_t id = 0;
    std::string stringId;
    bool timed = true;                     // false: duration = 0 (no timer)
    int16_t frames = kDefaultFrames;       // SetStatusDefaultDuration's frames
    std::optional<int64_t> duration;       // as given (none: 900 by default)
    uint32_t actsAs = 0;                   // bit n: vanilla slot n
    uint32_t mirror = 0;
    bool group = false;                    // group = "item"
};

// The extended entries of the live item_effect plan (vanilla entries skipped).
std::vector<Definition> FromPlan(const statuses::Plan& plan);

// The definitions the side block runs (boot, after the registries; tests). An empty list: every function runs the
// game's code and no block is made.
void Configure(std::vector<Definition> definitions);
bool Active();
const Definition* Find(uint32_t id);
const std::vector<Definition>& Definitions();

// The side block of a CHARAPARAM (0 when none). fighter.param_reset: Create makes one (frees the player's earlier one),
// Reset zeroes it.
uint32_t BlockOf(uint32_t cp);
void OnParamReset(uint32_t cp, uint32_t player, bool create);
void ForgetAll();  // tests

// The operations on guest memory (the handlers of mods/item_effects_guest.cpp call them; so do the unit tests).
// `id` is an extended id with a definition.
void SetFor(uint32_t cp, uint32_t id, int16_t frames);  // SetStatusForDuration
void SetDefault(uint32_t cp, uint32_t id);              // SetStatusDefaultDuration
void Clear(uint32_t cp, uint32_t id);
uint32_t Value(uint32_t cp, uint32_t id);
int16_t Timer(uint32_t cp, uint32_t id);
void Countdown(uint32_t cp);                             // after CharaParam::Update's own
// After a vanilla setter of `slot` ran: a group slot clears the extended slots of the group.
void AfterVanillaSet(uint32_t cp, uint32_t slot);
// After ClearStatus(cp, slot) of a vanilla slot: the active extended slots that act as it are cleared.
void AfterVanillaClear(uint32_t cp, uint32_t slot);
// The first active extended slot that acts as vanilla `slot` (0: none).
uint32_t ActingFor(uint32_t cp, uint32_t slot);
// The mirror bits of the active extended slots (through the mirror filter when one is set).
uint32_t MirrorBits(uint32_t cp);
// Phase 9 step 11 (item_effect.mirror): a filter of one active extended slot's bits (none: its mirror field).
using MirrorFilter = uint32_t (*)(uint32_t cp, const Definition& d, uint32_t bits);
void SetMirrorFilter(MirrorFilter filter);
// Phase 9 step 11 (item_effect.armor / can_guard): for the duration of one game call, GetStatusValue(cp, slot) answers 1
// (Force) or 0 (Hide, acts_as included) for that vanilla slot; -1: none. Used by mods/points/item_effect.cpp.
void ForceValue(int32_t slot);
void HideValue(int32_t slot);
int32_t ForcedValue();
int32_t HiddenValue();
// CharaStateFx::Update around the game's code: Before takes the bits the runtime added out of fighter +0x230, After ORs
// the active slots' bits in and keeps the ones it added.
void MirrorBefore(uint32_t fighter);
void MirrorAfter(uint32_t fighter);

// The counts of acts_as answers: per CHARAPARAM, extended id, vanilla slot and caller (return address), since the
// extended slot was last set; `Record` is called by the GetStatusValue handler.
void Record(uint32_t cp, uint32_t id, uint32_t slot, uint32_t caller);
// (vanilla slot, caller) -> answers, since the extended slot was last set.
std::map<std::pair<uint32_t, uint32_t>, uint64_t> ActsOf(uint32_t cp, uint32_t id);
// "GetMoveSpeedRate" for a return address of the table above, else "0x8002FFA4".
std::string CallerName(uint32_t returnAddress);

// "0x10 effect-add:haste left 599" for each active extended slot ("" when none), for the force lines.
std::string SlotsText(uint32_t cp);

// Boot: the runtime-tier handlers of the six functions and CharaStateFx::Update, the fighter.param_reset subscription
// and the status probe's extra lines (before the Hook Hub freezes; mods/item_effects_guest.cpp).
void Attach();

// status.fx_after: after CharaStateFx::Update's game code and the mirror bits, for each fighter (runtime tier).
// status.fx_before (phase 9 step 10): before the game's code and before the item effects' mirror bits are taken out
// (the status behaviour's own added bits come out there).
struct FxAfter {
    CpuContext* cpu = nullptr;
    uint32_t fighter = 0;
    uint32_t cp = 0;
    int16_t cleanseBefore = 0;  // step 10: fighter +0x64D8 when the game's code began (it counts down inside)
};
extern EventPoint<FxAfter> fxAfter;   // "status.fx_after"
extern EventPoint<FxAfter> fxBefore;  // "status.fx_before"

}  // namespace mods::item_effects
