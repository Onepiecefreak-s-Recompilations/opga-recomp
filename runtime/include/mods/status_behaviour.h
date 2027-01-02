#pragma once

// Status behaviour (mod system phase 9 step 10, docs/mod-system-phase9.md step 10; design 12.8 item 3): the behaviour
// fields of statuses and item effects that are not the tick, and the hook points status.speed / input / contact /
// environment / cleanse (mods/points/status.h). The rules and the arithmetic are here (unit-tested on plain memory);
// the game side is mods/status_behaviour_guest.cpp.
//
//   speed        CharaAction::GetMoveSpeedRate 8002FE40(fighter) -> f1 (RunMain / AirMoveMain): after the base body
//                the rate is multiplied by the product of `speed` of every active status (added, or a vanilla one an
//                edit gave `speed`) and every active extended item effect, then status.speed filters it. The game's
//                rate starts at 1.0; only when BattleParam::GetFighterCount 800599A0 answers 2 come the facing and
//                distance factors, both measured towards the other slot's fighter (GetOriginPosition 800974A4 of
//                1 - fighter +0x8): the angle off it x0.95 past 1.178 rad and x0.9 past 1.963 (both branches past
//                1.963, below and above 2.749, load 0.9 from 0x803F9444), the distance x0.9 within 2.0 and a ramp to
//                1.0 at 5.0. Then x1.5 (item-effect slot 2 or 8, or cp +0x130 >= 3), x0.8 (slot 1, or status 5 or
//                6), x fighter +0x64C4 x +0x1FD0, clamped to 1.5 and then 0.75 (0x803F9460 / 0x803F93F0). The product
//                comes after that clamp, so a factor 0.5 halves a rate of 1.0 (the clamp is the game's rule for its
//                own factors).
//   input        rotate: fighter +0x228 bit 4 while the status is on; CharaAction::RemapInput 80034844(fighter, &x, &z,
//                &buttons) turns the stick by the float at fighter +0x6060 whenever +0x228 & 0x84 (RQ10a: the bit
//                alone makes the base body rotate, with whatever angle +0x6060 holds; the game writes it only when
//                status 2 / 7 / 0xE starts, CharaStateFx::Update 8008398C / 80084090 / 80083A98). So the runtime
//                writes +0x6060 on the first frame a rotate status is on and no vanilla 2 / 7 / 0xE is (one of -pi/2,
//                +pi/2, pi, as the game's floats 0x803F9CF8-0x803F9D00, chosen by a runtime counter so the game's
//                rand sequence is not touched). shuffle: bit 0x80 and the button table +0x6064-+0x6070, built the same
//                way as the game's (80083ABC-80083B84: 8 swaps, a table that keeps the first three in place replaced
//                by the fixed order). status.input (phased) runs around RemapInput.
//   contact      after HitContMan::ResolveHitResult 800543A0: a hit whose result (defender hit object +0x80) is 0, 1,
//                5 or 6 and whose attack class (attack word 0) is 9 or 10, from a fighter to a fighter, passes each
//                active `contact` status of the attacker on to the defender (CharaStatus::Set with the status's
//                duration) and clears it on the attacker (status.contact, phased, may stop or widen it). Results 0, 1,
//                5 and 6 always reach the game's own burning tail 80054994; results 2 and 3 reach it too when the
//                hitter hit object's type (+0x8) is 6-8 and its +0x34 & 0x800000 is clear (r27 = 0 at 80054574, then
//                80054914 / 80054918; type 5 returns at 80054544 before any result). A fighter's hit object has type
//                1, so from a fighter only 0, 1, 5 and 6 reach it.
//   environment  ends_on = ["water"]: on status.fx_after (inside UpdatePreAction 80034E4C, after the game's own water
//                test 80035060-80035094) the status ends when Stage::HasWater 8005FE34() answers true and the
//                fighter's y (Hit::GetPosition(fighter +0x280) +4) is at or below Stage::GetWaterHeight 8005FE00()
//                (f1), as burning does; status.environment filters the answer. Both use the stage manager word at
//                r13-0x77F0 only as a null check; the height is StageTable::GetFloat08 8012999C (lwz r3,-0x7660(r13);
//                lfs f1,0x8(r3): the float at +8 of the record StageTable::SetData 80129AA8 stored, 0.0 without one).
//                HasWater returns the bool height != -10000.0 (0x803F98F4), 0 without the stage manager;
//                GetWaterHeight returns 0.0 (0x803F98EC) without it.
//   cleanse      while fighter +0x64D8 (the cleanse counter, state command 0x35) was non-zero when CharaStateFx::Update
//                began, the statuses of the list status.cleanse are cleared: the game's own 1, 6, 2, 0xE, 0xF, 0x10
//                (80082FF4-80083030, which the game has cleared already) plus every status with cleansed = true. The
//                game's test is a per-frame if, not a loop: on each frame the counter is non-zero (beq on 0 at
//                80082E30, so a negative counter clears too) it clears the six, then counts the counter down by 1
//                only while it is above 0 (ble 8008303C; subi / sth 80083040-80083044).
//   ai           ai.mirror / ai.mirror_22c: ORed into fighter +0x228 / +0x22C after CharaStateFx::Update while the
//                status is on; AiStatus::Update 800073B4 copies them to the AI block (+0xF0 / +0xF4 at 800074FC /
//                800074F8), and the game's own readers act on them (bit 4 / 0x80: RemapInput and the CPU's mash flag
//                +0x140). AiStatus::Update tests +0xF0 & 4 or & 0x80 (80007520-80007548): with neither it zeroes the
//                counter +0x134, sets the off period +0x138 to 0xF + rand % ((8 - level) x 6) and +0x140 to 0
//                (800075FC-8000762C); with either, a counter equal to +0x138 sets +0x140 to 1 and the counter to 0
//                (8000754C-80007590) and a smaller one counts up. The toggle branch (counter above +0x138,
//                8000759C-800075B8) is never reached: +0x138 is written only where the counter is zeroed and the
//                counter stops at it. So the flag goes on once and stays on until both bits are off. The bits the
//                runtime added are taken out just before the next CharaStateFx::Update (status.fx_before), as the item
//                effects' mirror bits are (step 5).

#include "mods/tables.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mods::statuses {
struct Plan;
}

namespace mods::status_behaviour {

inline constexpr const char* kOwner = "runtime:status-behaviour";

// Fighter fields (vault entities/status-effects).
inline constexpr uint32_t kMirror228 = 0x228, kMirror22C = 0x22C;
inline constexpr uint32_t kAngle = 0x6060;          // float: RemapInput's rotation
inline constexpr uint32_t kButtonTable = 0x6064;    // 4 words: the shuffled face buttons
inline constexpr uint32_t kCleanse = 0x64D8;        // s16: the cleanse counter (frames)
inline constexpr uint32_t kRotateBits = 0x84;       // RemapInput's rotation test
inline constexpr uint32_t kRotateBit = 0x4, kShuffleBit = 0x80;
inline constexpr uint32_t kCleansedVanilla[] = {1, 6, 2, 0xE, 0xF, 0x10};   // 80082FF4-80083030
inline constexpr uint32_t kRotatingVanilla[] = {2, 7, 0xE};                 // the game writes +0x6060 for these
inline constexpr uint32_t kFaceButtons[4] = {0x40000, 0x20000, 0x8000, 0x10000};   // 80083ABC-80083AD4
inline constexpr uint32_t kFixedButtons[4] = {0x8000, 0x40000, 0x10000, 0x20000};  // 80083B78-80083B84

// What one status or item effect does here.
struct Rule {
    uint32_t id = 0;
    std::string stringId;
    bool effect = false;         // an item effect (only `speed`)
    double speed = 1.0;          // 1.0: none
    bool rotate = false, shuffle = false, contact = false, cleansed = false, water = false;
    uint32_t ai228 = 0, ai22c = 0;
    uint32_t Bits228() const { return ai228 | (rotate ? kRotateBit : 0u) | (shuffle ? kShuffleBit : 0u); }
};

struct Rules {
    std::vector<Rule> statuses;  // statuses with any behaviour (vanilla edits with speed / cleansed / water / ...)
    std::vector<Rule> effects;   // extended item effects with speed
    bool live = false;           // any rule
    bool AnySpeed() const;
    const Rule* Status(uint32_t id) const;
};
Rules FromPlan(const statuses::Plan& plan);

// The product of the speeds of the active rules (`activeStatus(id)`, `activeEffect(id)` answer whether one is on).
template <typename A, typename B>
double SpeedFactor(const Rules& rules, A&& activeStatus, B&& activeEffect) {
    double factor = 1.0;
    for (const Rule& r : rules.statuses) {
        if (r.speed != 1.0 && activeStatus(r.id)) factor *= r.speed;
    }
    for (const Rule& r : rules.effects) {
        if (r.speed != 1.0 && activeEffect(r.id)) factor *= r.speed;
    }
    return factor;
}

// Contact passing: the hit results that reach the game's burning tail from a fighter (0, 1, 5, 6; jump table
// 0x80329F0C; 2 and 3 reach it only from hitter types 6-8) and the attack classes 9 / 10 (800549BC-800549CC).
bool ContactPasses(uint32_t result, uint32_t attackClass);
// Water: the status ends when the stage has water and y <= the water height (80035080-80035094).
bool EndsInWater(bool hasWater, float y, float waterHeight);
// The cleanse list: the game's six, then each status with cleansed = true (in rule order, no repeats).
std::vector<uint32_t> CleanseIds(const Rules& rules);
// The n-th rotation angle (n % 3: -pi/2, +pi/2, pi, as the floats at 0x803F9CF8 / 0x803F9CFC / 0x803F9D00).
float AngleOf(uint32_t n);
// The shuffled button table for a sequence of 16 two-bit picks (the game's 8 swaps of [a] with [b]); a result whose
// first three entries are unchanged is the fixed order.
std::vector<uint32_t> ShuffleButtons(const std::vector<uint32_t>& picks);

// The mirror bits the runtime adds to a fighter's +0x228 / +0x22C: After ORs `bits` in and remembers the ones that were
// not set; Before takes those out again (over guest memory; one state per fighter).
struct Added {
    uint32_t w228 = 0, w22c = 0;
};
Added MirrorAfter(tables::GuestMemory& memory, uint32_t fighter, uint32_t bits228, uint32_t bits22c);
void MirrorBefore(tables::GuestMemory& memory, uint32_t fighter, const Added& added);

// ---- the game side (mods/status_behaviour_guest.cpp) ----

// The wraps (GetMoveSpeedRate, the ResolveHitResult runtime handler) and the status.fx_before / fx_after subscribers;
// RemapInput's adapter for status.input (before the freeze, mods::Boot).
void Attach();
// After PlanRegistries.
void Plan(const statuses::Plan& plan);
const Rules& LiveRules();

// Phase 9 step 11 (mods/points/item_effect.h): a wrapper around the game's ResolveHitResult inside this module's
// runtime handler (one handler per site): item_effect.guard_break runs there. `base` runs what lies under.
using HitAround = void (*)(struct CpuContext* cpu, void (*base)(struct CpuContext*));
void SetHitAround(HitAround around);

}  // namespace mods::status_behaviour
