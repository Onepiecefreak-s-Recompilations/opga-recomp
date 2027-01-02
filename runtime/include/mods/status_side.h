#pragma once

// The status side block (mod system phase 9 step 4, docs/mod-system-phase9.md L2 and step 4; design 12.8 item 2,
// A.17 status.route): the slots of the extended statuses (registry `status`, ids 0x20-0xFF, mods/status_content.h) kept
// per CHARAPARAM in mod RAM and run by the same game functions as the 19 vanilla slots, through runtime-tier wraps
// (owner runtime:status, projects/opga/sites.toml):
//
//   CharaStatus::Set 800921F0(cp, id, s16 frames)   ids 0-0x12: the base body (a hidden entry or an active status that
//                                                   `blocks` it refuses first); an extended id: the side slot; then the
//                                                   group clears, the one order and `ends_on`; other ids the base body
//   CharaStatus::Clear 800921D4(cp, id)              an extended id: its side slot; others the base body
//   CharaStatus::GetActive 8009215C(cp, id) -> s16   an extended id: its side slot's active word (RQ8: the base has no
//                                                   bound, CmdBranch condition 0x1A passes a script's number)
//   CharaStatus::GetOrder 80092048(cp, id) -> u8     an extended id: its order while active, else 0 (as the base)
//   CharaParam::UpdateTimedEffects 800922DC(cp)      the base body, then each active side slot: elapsed + 1, the end when
//                                                   elapsed passes a positive duration, else the tick (percent of max
//                                                   HP every interval) through CharaParam::ChangeHp 80092F88(cp, delta,
//                                                   flags 2 or 0 with can_ko, 0, 1), so battle.damage sees it
//   CharaDamage::ApplyStatusEffect 8003B178(f, type) the base body always (its pre-switch parts run for every type:
//                                                   the burning contact, status 9 and oil clears); then a hit type an
//                                                   added status owns (0x20-0xFF or a claimed 4 / 5 / 0xB) sets that
//                                                   status through CharaStatus::Set with its duration, x
//                                                   GetDamageStatFactor 80094750(fighter +8, 6) when scaled_by_stat
//                                                   (fctiwz: truncated), as the base does at 8003B354-8003B398
//
// and the lifetime event fighter.param_reset (mods/points/fighter_param.h): Create allocates the block of a new
// CHARAPARAM address (reused when the address recurs), Create and Reset clear it (RQ9: both clear the vanilla slots).
// With no mod status rule live (no added status, no hidden or edited vanilla status) and no subscriber of the step 7
// points every wrap is the base body alone.
//
// Phase 9 step 7 (mods/points/status.h): the wraps fire the status hook points: status.from_hit (phased, on
// ApplyStatusEffect: a changed answer replaces the game's Set at 8003B398 or adds one after the base body),
// status.applying (veto on Set, after the rule refusals), status.applied / status.ended (events with a cause),
// status.tick (provider keyed by string id: an added status's data tick, or a vanilla status's case through the
// hide-and-run of L4); a vanilla edit's duration, scaled_by_stat and tick run through the same paths.
//
// One order across both arrays (L2). The base Set (Ghidra opga, read-only, 2027-01-01) writes order[id] = 1 + max(1, the
// order bytes of the active slots, its own included), zeroing the byte of each inactive slot as it goes (800922A8), so
// the first status on a fresh CHARAPARAM gets 2. A side set does the same over both arrays (vanilla bytes of active
// vanilla slots, side orders of active side slots; inactive side orders zeroed); after a vanilla set while a side slot
// is active the vanilla byte becomes at least 1 + the highest active side order. When an order would pass 0xF0 every
// active order (both arrays) is renumbered from 2 in its old sequence. With no side slot active nothing of this runs, so
// vanilla bytes stay the base's (the base itself wraps at 0xFF).
//
// Side block layout (mod RAM, one block per CHARAPARAM address, 8 bytes per extended status in registry order):
//   +0 s16 active (1), +2 s16 duration (0 = no limit), +4 s16 elapsed, +6 u8 order, +7 u8 0.

#include "mods/tables.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mods::statuses { struct Plan; }

namespace mods::status_side {

inline constexpr const char* kOwner = "runtime:status";

// CHARAPARAM fields (vault entities/status-effects "Storage").
inline constexpr uint32_t kSlots = 0x6C;        // + 8 id: s16 active, s16 duration, s16 elapsed, s16 0
inline constexpr uint32_t kOrderBytes = 0x104;  // + id
inline constexpr uint32_t kVanillaCount = 0x13; // ids 0-0x12
inline constexpr uint32_t kMaxHp = 0x120;       // s16
inline constexpr uint32_t kPlayer = 0x132;      // u16
inline constexpr uint32_t kSlotBytes = 8;
inline constexpr uint32_t kOrderLimit = 0xF0;   // renumber when an order would pass it
inline constexpr uint32_t kOrderFloor = 1;      // the base's running max starts at 1
inline constexpr int64_t kDefaultInterval = 20; // a tick without interval: every 20 frames, as burning

// What the side block does for one status (vanilla or added), from the live plan.
struct Rule {
    uint32_t id = 0;
    std::string stringId;
    bool vanilla = true;
    bool visible = true;
    int64_t duration = 0;
    bool scaledByStat = false;
    bool tick = false;             // percent given
    double percent = 0.0;
    int64_t interval = kDefaultInterval;
    bool canKo = false;
    std::optional<uint32_t> hitType;
    std::vector<uint32_t> blocks;  // status ids that cannot be set while this one is on
    std::vector<uint32_t> endsOn;  // status ids whose set ends this one
    std::string group;             // an exclusive set ("0xE-0x10" for the vanilla 0xE-0x10)
    // Phase 9 step 7 (L4): the keys an edit of a vanilla status gave. An edited duration / scaled_by_stat changes what
    // its vanilla hit type gives (ApplyStatusEffect's case frames); an edited tick replaces the game's case of
    // UpdateTimedEffects (the data tick, hide-and-run; vanilla() of a status.tick provider above it is the data tick).
    bool editDuration = false, editScaled = false, editTick = false;
};

// What a hit type gives (ApplyStatusEffect 8003B178): the status (-1: none), its frames before the stat scaling and
// whether GetDamageStatFactor(defender, 6) scales them.
struct HitAnswer {
    int32_t status = -1;
    int64_t frames = 0;
    bool scaled = false;
    friend bool operator==(const HitAnswer&, const HitAnswer&) = default;
};
// The game's case of a hit type (jump table 0x80327058, 0x13 words; tables: vanilla): hit types 0, 4, 5, 0xB and
// above 0x12 have none (RQ8). The rows of registries/status.toml are checked against the same table.
std::optional<HitAnswer> GameCase(uint32_t hitType);

struct Rules {
    std::map<uint32_t, Rule> byId;          // every status entry with a slot (vanilla 0-0x12, added 0x20-0xFF)
    std::vector<uint32_t> side;             // the added statuses' ids, in slot order
    std::map<uint32_t, uint32_t> hitTypes;  // hit type -> added status id
    bool live = false;                      // any rule the base does not do (added status, hidden or edited vanilla)
    std::vector<uint32_t> dataTicks;        // vanilla ids whose edit gives a tick (step 7, L4), in id order

    const Rule* Find(uint32_t id) const;
    int SlotOf(uint32_t id) const;          // the side slot of an added status, -1 otherwise
    uint32_t BlockBytes() const { return static_cast<uint32_t>(side.size()) * kSlotBytes; }
    // The plan's answer for a hit type (step 7): an added visible status's hit type gives it with its duration and
    // scaled_by_stat; a vanilla case gives its status, with the edit's duration / scaled_by_stat where an edit gave
    // them, else the game's values; anything else none.
    HitAnswer FromHit(uint32_t hitType) const;
};

// The rules of the live plan (status entries of mods/status_content.h).
Rules FromPlan(const statuses::Plan& plan);

// One side slot as stored.
struct Slot {
    int16_t active = 0, duration = 0, elapsed = 0;
    uint8_t order = 0;
};

// The side block of one CHARAPARAM in guest memory (`block` 0: none, every side slot reads inactive).
class Block {
public:
    Block(tables::GuestMemory& memory, const Rules& rules, uint32_t cp, uint32_t block)
        : memory_(memory), rules_(rules), cp_(cp), block_(block) {}

    Slot Side(int slot) const;
    void WriteSide(int slot, const Slot& value);
    bool VanillaActive(uint32_t id) const;
    // A vanilla slot (CHARAPARAM +0x6C + 8 id; order: the byte +0x104 + id) as stored, and its write (active,
    // duration, elapsed; +6 and the order byte stay). Ids 0-0x12 (step 7).
    Slot Vanilla(uint32_t id) const;
    void WriteVanilla(uint32_t id, const Slot& value);
    uint8_t VanillaOrder(uint32_t id) const;
    bool Active(uint32_t id) const;       // a vanilla or side slot
    uint8_t Order(uint32_t id) const;     // its order while active, else 0

    // Why CharaStatus::Set(cp, id, ...) is refused: "hidden" (the entry is off), "blocked by <string id>"; nothing when
    // it may go on (an id with no rule: nothing).
    std::optional<std::string> Refusal(uint32_t id) const;
    // The members of id's group other than id: active halfword / side active to 0. The ids it cleared.
    std::vector<uint32_t> ClearGroup(uint32_t id);
    // A side set: active 1, duration, elapsed 0, order 1 + max over both arrays (inactive side orders zeroed first).
    void SetSide(uint32_t id, int16_t frames);
    void ClearSide(uint32_t id);
    // After the base Set of vanilla id while a side slot is active: its byte at least 1 + the highest active side order.
    void AfterVanillaSet(uint32_t id);
    // After id went on: the active statuses that end on it, ended (vanilla: the active halfword, as Clear). Their ids.
    std::vector<uint32_t> EndsOn(uint32_t id);
    // Every side slot to 0 (fighter.param_reset). The ids that were active.
    std::vector<uint32_t> Reset();

    // One UpdateTimedEffects pass over the side slots.
    struct Damage {
        uint32_t id = 0;
        int16_t delta = 0;   // ChangeHp's amount (negative: damage)
        uint32_t flags = 2;  // 2 stops at 1 HP, 0 may KO (can_ko)
    };
    struct TickResult {
        std::vector<uint32_t> ended;
        std::vector<Damage> damage;
        std::vector<uint32_t> running;  // step 7: the side slots whose tick ran this pass (active, not ended); a
                                        // status.tick provider is asked for each
    };
    TickResult Tick();

    bool AnySideActive() const;
    uint32_t MaxOrder(bool sideOnly) const;   // over the active slots, at least kOrderFloor when !sideOnly
    // Every active order renumbered from 2 in its sequence (ties: vanilla before side, lower id first).
    void Renumber();

private:
    uint16_t Read16(uint32_t at) const;
    uint8_t Read8(uint32_t at) const;
    void Write16(uint32_t at, uint16_t v);
    void Write8(uint32_t at, uint8_t v);
    void SetOrder(uint32_t id, uint8_t order);
    void End(uint32_t id);

    tables::GuestMemory& memory_;
    const Rules& rules_;
    uint32_t cp_;
    uint32_t block_;
};

// The tick's amount: -(trunc(float(percent) x float(max HP)) / 100) as s16, as the base's case 0 computes 0.5 % at
// 800923CC-80092424 (fctiwz, then a signed divide by 100).
int16_t TickDelta(double percent, int16_t maxHp);
// ApplyStatusEffect's scaled frames: fctiwz(float(frames) x factor).
int16_t ScaledFrames(int64_t frames, float factor);
// The data tick of a rule on one pass (step 7: an edited vanilla tick; the side block's Tick uses the same rule): its
// amount when elapsed % interval == 0, else 0.
int16_t DataTick(const Rule& rule, int16_t elapsed, int16_t maxHp);

// The hide-and-run of L4 (step 7, TQ3) over guest memory, for one CHARAPARAM:
//   Hide(ids)         before the base body of UpdateTimedEffects: the active words of the active ids among `ids` to 0;
//                     returns {id, word} of each one hidden (the base skips a slot whose word is 0: lha at 800922FC,
//                     beq to the loop tail 800926C8; it touches nothing of it)
//   Restore(hidden)   after it: the words back
//   Isolate(id, flags) before a second base body that runs only id's case (vanilla()): every other active word of the
//                     19 to 0 (returned for Restore), id's elapsed - 1 (the base adds 1 back), and the per-frame flags
//                     +0x118 & 0x36000 of `flags` (the word before the first base body, which cleared them at
//                     800926DC-800926F0) ORed back, so cases 1 / 6 (0x2000) and 3 / 5 (0x20000 / 0x10000) see them
inline constexpr uint32_t kFrameFlags = 0x118;
inline constexpr uint32_t kFrameFlagsCleared = 0x36000;  // the two rlwinm clears at 800926E0 / 800926EC
using Hidden = std::vector<std::pair<uint32_t, int16_t>>;
Hidden Hide(tables::GuestMemory& memory, uint32_t cp, const std::vector<uint32_t>& ids);
void Restore(tables::GuestMemory& memory, uint32_t cp, const Hidden& hidden);
Hidden Isolate(tables::GuestMemory& memory, uint32_t cp, uint32_t id, uint32_t flags);

// ---- the game side (mods/status_side_guest.cpp) ----

// Attaches the six wraps and subscribes fighter.param_reset (before the freeze, mods::Boot; always, since the plan
// comes after the freeze: a wrap with no live rule is the base body alone).
void Attach();
// After PlanRegistries: the rules of the live plan; logs them when live.
void Plan(const statuses::Plan& plan);
const Rules& LiveRules();
// An added status the side block holds (test forces: status:<id> above 0x12).
bool Holds(uint32_t id);
// The active side slots of a CHARAPARAM: "status-add:soaked (0x20) dur 300 elapsed 0 order 2, ..." (empty: none).
std::string SlotsText(uint32_t cp);
// Phase 9 step 14 (mods/points/hud.h): the active side slots of a CHARAPARAM as {id, order}, in slot order (empty: none,
// or no block).
std::vector<std::pair<uint32_t, uint8_t>> ActiveSide(uint32_t cp);
// Step 7 (status.get): the slot of a status with a slot (vanilla 0-0x12, an added one of the side block) of a
// CHARAPARAM; nothing for an id without one. A side slot of a CHARAPARAM without a block reads all 0.
std::optional<Slot> Read(uint32_t cp, uint32_t id);
// Whether the wraps do more than the base body: a live rule, a vanilla data tick, a status.tick provider or a
// subscriber of the step 7 points (set by Plan, after the freeze).
bool Active();

}  // namespace mods::status_side
