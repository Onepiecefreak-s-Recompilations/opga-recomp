// The phase 9 actions of OPGA_TEST_FORCE (mods/test_forces.h; docs/test-entry.md, docs/mod-system-phase9.md step 1). Tests
// only: mods/test_entry.cpp hands them over; without them nothing here runs.
//
// Game facts (Ghidra opga, read-only, 2027-01-01; vault entities/status-effects, entities/battle-items):
// - CharaStatus::Set 800921F0(cp, id, s16 frames): ids 0-0x13, others return (800921F8, 80092200); active +0x6C + 8 id,
//   duration +0x6E (halfword), the order byte +0x104 + id.
// - CharaDamage::ApplyStatusEffect 8003B178(fighter, hit type): reads fighter +0x234 (bit 0x20000000: burning first),
//   +0x1E8 and +8; the frames are scaled by CharaParam::GetDamageStatFactor 80094750(*(fighter +8), 6) (8003B35C).
// - CharaParam::SetStatusForDuration 8009276C(cp, slot, s16 frames) / SetStatusDefaultDuration 80092824(cp, slot) (900):
//   slots 0-3 and 9 clear 0-3 and 9 first, 4-8 are set without a timer, others return (phase 9 step 5: an extended
//   item effect 0x10-0x3F goes to the side block of mods/item_effects.h, its slots appended to the "effects" text).
// - StageItemDrop::SpawnItem 800BCD80: desc (0x588 bytes) on its stack at r1+8; Clear 8010F318(desc) (800BCEA4), SetType
//   8010F148(desc, type, -1, -1, -1) (800BCEBC), SetPosition 8010EE34(desc, &pos) (800BCEC8: desc +0xA0, +4 |= 2,
//   +0xC |= 0x40), GetRotationForWrite 8010ED34(desc) (800BCED0: returns desc +0xAC; the yaw is stored at +4, 800BCED4),
//   StageObj::Create 800D1F70(desc) (800BCEDC; returns the object, or 0). Nothing else of the desc is written.
// - Fighter body: *(Chara +0x200) is the body Hit (Chara +0x280, set by 80058A68 from SetupFighter), its position
//   Hit +0x178 / +0x17C / +0x180 (Hit::GetPosition 8006C6C8).
// - CharaAction::PickUpItem 8002EEA8(fighter, entry, hit) -> 1 / 0: returns 0 for a null argument, a held object (fighter
//   +0x10D4 != 0) or a refused grab (HitContMan::GrabTarget 80052E3C); on success fighter +0x10D4 = entry (8002EF14),
//   +0x2C |= 0x100 | 0x800000. OnEffectCommand (bl at 80029148) passes StageObj::GetStatusArea2E8 800CD014 (obj +0x194
//   -> +0x2E8) and StageObj::GetHitObject 800CD030 (obj +0x194 -> +0x10).
// - CharaAction::ReleaseHeldItem 8002E2DC(fighter, mode) -> 0 without a grab link of kind 3 (HasGrabLink 80053144,
//   8002E308), 1 with +0x10D4 = 0 (nothing done); it does not clear +0x10D4 (UpdatePreAction 8003582C does). Its switch
//   takes modes 0-6 (`cmplwi r29,6` 8002E62C / `bgt` 8002E638, 7 words at 0x80326AF0); others go to the default 8002EE6C.
// - CharaDamage::ApplyStatusEffect: `cmplwi r28,0x12` 8003B240 / `bgt` 8003B244 to the "no status" exit 8003B34C; an
//   extended hit type (0x20-0xFF) gives its status through the side block's wrap (phase 9 step 4, mods/status_side.h),
//   and status:<id> takes an added status's id (0x20-0xFF) the side block holds.
// - StageObj::Create keeps the desc pointer at obj +0x4D4 (800D29CC) when obj +0x24 has bit 0x200000, and (800D29E4)
//   when the desc is one of the stage's own records (Stage::IsObjectRecord 8005ADD4; never a stack desc). obj +0x24 is
//   the type record's word +0x14 (StageObjType::CloneToList 8012504C copies record +8 .. +0xD0 to obj +0x18, 801252B8),
//   ORed with / set to desc +0xC when desc +4 has bit 2 / 8 (800D20E4-800D215C). The records are searched in the heap
//   tables r13-0x7678 (0x803F8728 base, 0x803F872C count: the stage file's records, then the 117 built-ins),
//   r13-0x7680 and r13-0x7688; none of the 117 built-ins has 0x200000 (record +0x15 is 0 in all), a stage file's record
//   may. The desc is read again later through +0x4D4 (StageObj::Respawn 800CEC74, Exit 800D0F20 writes desc +4, class
//   updates each frame), so a stack desc must not be kept: item: refuses such a type (below).
#include "mods/test_forces.h"

#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/item_appear.h"  // P240: the contact force observes StageObj::Create
#include "mods/item_effects.h"
#include "mods/registry.h"
#include "mods/status_content.h"
#include "mods/status_side.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace mods::test_forces {

namespace {

constexpr uint32_t kFighters = 0x803F7E18;
constexpr uint32_t kStatusSet = 0x800921F0, kApplyStatusEffect = 0x8003B178;
constexpr uint32_t kSetStatusForDuration = 0x8009276C, kSetStatusDefaultDuration = 0x80092824;
constexpr uint32_t kDescClear = 0x8010F318, kDescSetType = 0x8010F148, kDescSetPosition = 0x8010EE34;
constexpr uint32_t kDescRotation = 0x8010ED34, kObjCreate = 0x800D1F70;
constexpr uint32_t kPickUpItem = 0x8002EEA8, kReleaseHeldItem = 0x8002E2DC;
// Phase 9 step 9: the Den Den Mushi's call (ApplyItemEffect case 0x1023, 8003C35C-8003C384).
constexpr uint32_t kSpawnSupportActor = 0x80041A3C, kUpdateSupportCameraMode = 0x800419D8;
constexpr uint32_t kFighterSupportId = 0x14, kFighterSupportObject = 0x6450;
// P211 (phase 9 step 12 fix): StageObjEvent::RemoveHandler 80117EDC(obj, event, handler), SetHandler 80117F7C(obj, event,
// handler, nth), Dispatch 801180E0(obj, event, a, b); the list at obj +0x33C (first node +0x340; node +4 next, +8 event,
// +0xC one-shot, +0x10 handler).
constexpr uint32_t kRemoveHandler = 0x80117EDC, kSetHandler = 0x80117F7C, kDispatch = 0x801180E0;
// P211: hp:p<n>:<amount> takes HP with CharaParam::ChangeHp 80092F88(cp, -amount, 0, 0, 0), as the ko force does.
constexpr uint32_t kChangeHp = 0x80092F88;
// P240: seed:<n> calls MSL srand 80226D4C(n) (stw r3,-0x7918(r13); blr), the state rand 80226D54 steps (next = next *
// 0x41C64E6D + 0x3039, returns (next >> 16) & 0x7FFF), so the random choices after it (a support's condition-2
// transitions, the item drops) follow the seed and not the loading time before the fight.
constexpr uint32_t kSrand = 0x80226D4C;
constexpr uint32_t kRandNext = 0x7918;  // r13 - 0x7918: rand's state word
constexpr uint32_t kDescSize = 0x588;
constexpr uint32_t kHeld = 0x10D4;
constexpr uint32_t kStatusLast = 0x12;      // the last CharaStatus slot (Set accepts 0x13: the order bytes at +0x104)
constexpr uint32_t kSideFirst = 0x20, kSideLast = 0xFF;  // the extended statuses of the side block (phase 9 step 4)
constexpr uint32_t kReleaseModeLast = 6;    // ReleaseHeldItem's switch (8002E62C)
constexpr uint32_t kObjKeptDesc = 0x4D4, kObjFlags = 0x24, kKeepsDesc = 0x200000;
constexpr uint32_t kRecordSize = 0xD0, kRecordFlags = 0x14;
// StageObjType::CloneToList's tables, in its search order: base and count words.
constexpr uint32_t kTypeTables[3][2] = {{0x803F8728, 0x803F872C}, {0x803F8720, 0x803F8724}, {0x803F8718, 0x803F871C}};

// P240: contact:p<n> places the next object a support spawns (an allocated hit type with attack records, as
// Support::SpawnActionObject 8011BDAC gives them; obj +0x198 the hit row, row +4 bits 0x80001000, +0x18 the records) on
// fighter n's body position (Hit +0x178 / +0x17C / +0x180), from the item spawning's StageObj::Create observer, so the
// game's own hit test brings its attack record's hit type to that fighter. Ghidra opga (read-only, 2027-01-02): an
// object with a hit block keeps its position in the Hit *(obj +0x194) +0x10 at +0x178 (Hit::SetPosition 8006C5EC writes
// it and keeps the velocity; Hit::WarpTo 8006C638 zeroes it). StageObj::Update 800CF630 (P254) copies the Hit's position
// to obj +0x104 on each update, except while obj +0 mask 0x20000 is set or on the StageObjMotion::UpdateFlaggedBody
// path, and back into obj +0xE0 only when obj +0x24 & 0x8000000; with obj +0 mask 0x2 set and mask 0x1 clear
// (StageObj::SetPosition 800CBF94 sets it) it pushes obj +0xE0 into the Hit once, through SetBodyTransform and
// Hit::WarpTo (zeroing the velocity), and clears the bit. Support::SpawnActionObject writes no position after Create
// (the flight's velocity, set by StageObj::InitFlightMotion 800C52C4, stays: the fire flies on from P2's body). So the
// Hit's position is written, which the hit test reads, and obj +0xE0 with it; mask 0x2 is not set, so the velocity stays.
constexpr uint32_t kObjPosition = 0xE0, kObjHitBlock = 0x194, kHitBlockHit = 0x10, kHitPosition = 0x178;
constexpr uint32_t kObjHitRow = 0x198, kRowAllocatedRecords = 0x80001000u, kRowRecords = 0x18;

enum class Kind { Status, Hit, ItemEffect, Item, Pickup, Release, Support /* phase 9 step 9 */, Handler /* P211 */, Hp /* P211 */, Seed /* P240 */, Contact /* P240 */ };

struct Action {
    Kind kind = Kind::Status;
    std::string text;         // the action as written
    std::string id;           // <id>, <hit type>, <slot>, <type> as written (number or string id)
    int player = 0;
    bool hasNumber = false;   // frames (status, item_effect), dx (item), mode (release) given
    double number = 0;
    std::string condition;
    int64_t value = 0;
    int32_t doneRound = -1;
    bool dead = false;        // a string id that does not resolve: never acts
    std::optional<uint32_t> resolved;
};

std::vector<Action> g_actions;
uint32_t g_lastObject = 0, g_lastType = 0;
// P240: the armed contact (the player whose body the next support object is placed on) and its action's line head.
int g_contactPlayer = -1;
std::string g_contactHead;

void Line(const std::string& text) {
    std::fprintf(stderr, "[test-entry] %s\n", text.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

std::string FloatText(float f) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.3f", f);
    return b;
}

float ReadFloat(uint32_t at) {
    const uint32_t bits = Memory::Read32(at);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

void WriteFloat(uint32_t at, float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    Memory::Write32(at, bits);
}

// P240: the item spawning's StageObj::Create observer (mods/item_appear.h), after the call: the first support object
// (allocated hit type with records) after the contact action acted goes onto the armed fighter's body.
void ContactObserve(uint32_t descType, float x, float y, float z, uint32_t obj) {
    if (g_contactPlayer < 0 || obj == 0 || !Memory::Contains(obj + kObjHitRow, 4)) return;
    const uint32_t row = Memory::Read32(obj + kObjHitRow);
    if (row == 0 || !Memory::Contains(row + kRowRecords, 4) || (Memory::Read32(row + 4) & kRowAllocatedRecords) != kRowAllocatedRecords) return;
    const uint32_t records = Memory::Read32(row + kRowRecords);
    if (records == 0 || !Memory::Contains(records + 8, 4)) return;
    const uint32_t fighter = Memory::Read32(kFighters + 4u * static_cast<uint32_t>(g_contactPlayer));
    const uint32_t body = fighter != 0 ? Memory::Read32(fighter + 0x200) : 0;
    const uint32_t block = Memory::Contains(obj + kObjHitBlock, 4) ? Memory::Read32(obj + kObjHitBlock) : 0;
    const uint32_t hit = block != 0 ? block + kHitBlockHit : 0;
    if (body == 0 || !Memory::Contains(body + 0x178, 12) || hit == 0 || !Memory::Contains(hit + kHitPosition, 12) ||
        !Memory::Contains(obj + kObjPosition, 12)) {
        return;
    }
    const float bx = ReadFloat(body + 0x178), by = ReadFloat(body + 0x17C), bz = ReadFloat(body + 0x180);
    for (const uint32_t at : {hit + kHitPosition, obj + kObjPosition}) {
        WriteFloat(at, bx);
        WriteFloat(at + 4, by);
        WriteFloat(at + 8, bz);
    }
    Line(g_contactHead + ": object " + Hex(obj) + " type " + Hex(Memory::Read32(obj + 0x18)) + " (desc type " + Hex(descType) +
         ") hit type " + Hex(Memory::Read32(records + 8)) + " placed from (" + FloatText(x) + ", " + FloatText(y) + ", " +
         FloatText(z) + ") on P" + std::to_string(g_contactPlayer + 1) + "'s body (" + FloatText(bx) + ", " + FloatText(by) + ", " +
         FloatText(bz) + ")");
    g_contactPlayer = -1;
}

std::vector<std::string> Split(const std::string& text) {
    std::vector<std::string> parts;
    size_t pos = 0;
    while (true) {
        const size_t colon = text.find(':', pos);
        parts.push_back(text.substr(pos, colon == std::string::npos ? std::string::npos : colon - pos));
        if (colon == std::string::npos) break;
        pos = colon + 1;
    }
    return parts;
}

bool IsPlayer(const std::string& token) { return token == "p1" || token == "p2"; }

std::optional<uint32_t> Number(const std::string& text) {
    if (text.empty()) return std::nullopt;
    char* stop = nullptr;
    const unsigned long v = std::strtoul(text.c_str(), &stop, 0);
    if (stop == nullptr || *stop != '\0') return std::nullopt;
    return static_cast<uint32_t>(v);
}

// <id> in the kinds' live registries (a number stays as it is). Hit types (P224): the status's hit type as
// mods::statuses plans it (an added status's own id or its free vanilla value), else the vanilla entry's value
// Entry::values["hit_type"] (registries/status.toml); not its flags, which hold tables.toml's quirk fields only.
std::optional<uint32_t> Resolve(const Action& a) {
    if (const auto n = Number(a.id)) return n;
    std::vector<registry::Kind> kinds;
    switch (a.kind) {
    case Kind::Status: case Kind::Hit: kinds = {registry::Kind::Status}; break;
    case Kind::ItemEffect: kinds = {registry::Kind::ItemEffect}; break;
    case Kind::Item: kinds = {registry::Kind::Item, registry::Kind::Hazard}; break;
    default: return std::nullopt;
    }
    for (const registry::Kind kind : kinds) {
        const registry::Entry* entry = registry::Live().Of(kind).Find(a.id);
        if (entry == nullptr) continue;
        if (a.kind != Kind::Hit) {
            Line("force: " + a.text + ": " + a.id + " = " + Hex(entry->id));
            return entry->id;
        }
        std::optional<uint32_t> hit = statuses::Live().HitTypeOf(entry->stringId);
        if (!hit) {
            if (const std::optional<int64_t> value = entry->Value("hit_type")) hit = static_cast<uint32_t>(*value);
        }
        if (!hit) {
            Line("force: " + a.text + ": status " + a.id + " has no hit type; skipped");
            return std::nullopt;
        }
        Line("force: " + a.text + ": " + a.id + " hit type " + Hex(*hit));
        return hit;
    }
    Line("force: " + a.text + ": '" + a.id + "' is no entry of the " + registry::KindName(kinds[0]) + " registry; skipped");
    return std::nullopt;
}

// P224: the flags word (+0x14) of every type record StageObjType::CloneToList could take for `type` that has
// kKeepsDesc; 0 when none has. A conservative test: any record of the type id in the three tables counts, whatever
// desc +0x94 / +0x72 pick.
uint32_t KeepsDescRecord(uint32_t type, uint32_t& flags) {
    for (const auto& table : kTypeTables) {
        const uint32_t base = Memory::Read32(table[0]), count = Memory::Read32(table[1]);
        if (base == 0 || count == 0 || count > 0x1000 || !Memory::Contains(base, count * kRecordSize)) continue;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t record = base + i * kRecordSize;
            if (Memory::Read32(record + 8) != type) continue;
            const uint32_t f = Memory::Read32(record + kRecordFlags);
            if (f & kKeepsDesc) {
                flags = f;
                return record;
            }
        }
    }
    return 0;
}

// The flags word of the first record of `type` in the first table (for the log line); nothing when none.
std::optional<uint32_t> FirstRecordFlags(uint32_t type) {
    for (const auto& table : kTypeTables) {
        const uint32_t base = Memory::Read32(table[0]), count = Memory::Read32(table[1]);
        if (base == 0 || count == 0 || count > 0x1000 || !Memory::Contains(base, count * kRecordSize)) continue;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t record = base + i * kRecordSize;
            if (Memory::Read32(record + 8) == type) return Memory::Read32(record + kRecordFlags);
        }
    }
    return std::nullopt;
}

std::string StatusSlots(uint32_t cp) {
    std::string text;
    for (uint32_t i = 0; i < 0x13; ++i) {
        const uint32_t at = cp + 0x6C + 8 * i;
        if (Memory::Read16(at) == 0) continue;
        text += (text.empty() ? "" : ", ") + Hex(i) + " dur " + std::to_string(static_cast<int16_t>(Memory::Read16(at + 2))) +
                " elapsed " + std::to_string(static_cast<int16_t>(Memory::Read16(at + 4))) + " order " +
                std::to_string(Memory::Read8(cp + 0x104 + i));
    }
    // Phase 9 step 4: the side slots of the extended statuses (mods/status_side.h).
    const std::string side = status_side::SlotsText(cp);
    if (!side.empty()) text += (text.empty() ? "" : ", ") + side;
    return text.empty() ? "none" : text;
}

std::string EffectSlots(uint32_t cp) {
    std::string text;
    for (uint32_t i = 0; i < 10; ++i) {
        const uint32_t at = cp + 0x1C + 8 * i;
        if (Memory::Read32(at) == 0) continue;
        text += (text.empty() ? "" : ", ") + std::to_string(i) + " left " + std::to_string(static_cast<int16_t>(Memory::Read16(at + 4)));
    }
    // Phase 9 step 5: the extended slots of the side block (mods/item_effects.h).
    const std::string side = item_effects::SlotsText(cp);
    if (!side.empty()) text += (text.empty() ? "" : ", ") + side;
    return text.empty() ? "none" : text;
}

// A call context with room for the spawn's desc and position between its r1 and the caller's r1: the callees build
// their frames below it (OpgaGuest::Call leaves kCallGap more).
constexpr uint32_t kScratch = 0x1000, kDescAt = 0x100, kPosAt = 0x800;

void SpawnItem(const CpuContext& cpu, const Action& a, uint32_t type, uint32_t fighter, const std::string& head) {
    CpuContext c = cpu;
    c.gpr[1] = (cpu.gpr[1] - kScratch) & ~0xFu;
    Memory::Write32(c.gpr[1], cpu.gpr[1]);  // back chain
    const uint32_t desc = c.gpr[1] + kDescAt, pos = c.gpr[1] + kPosAt;
    const uint32_t body = Memory::Read32(fighter + 0x200);
    if (body == 0 || !Memory::Contains(body + 0x178, 12)) {
        Line(head + ": the fighter has no body hit; skipped");
        return;
    }
    // P224: StageObj::Create keeps the desc pointer at obj +0x4D4 for a type whose record flags have 0x200000
    // (800D29CC) and reads it again later; this desc is on a stack that is gone after the call, so such a type is
    // refused rather than left with a dangling pointer.
    uint32_t keepsFlags = 0;
    if (const uint32_t record = KeepsDescRecord(type, keepsFlags)) {
        Line(head + ": type " + Hex(type) + " record " + Hex(record) + " flags " + Hex(keepsFlags) +
             " has 0x200000: StageObj::Create would keep the stack desc at obj +0x4D4; refused (skipped)");
        return;
    }
    const float dx = a.hasNumber ? static_cast<float>(a.number) : 0.0f;
    const float x = ReadFloat(body + 0x178) + dx, y = ReadFloat(body + 0x17C), z = ReadFloat(body + 0x180);
    OpgaGuest::Call(c, kDescClear, {desc});
    OpgaGuest::Call(c, kDescSetType, {desc, type, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu});
    WriteFloat(pos, x);
    WriteFloat(pos + 4, y);
    WriteFloat(pos + 8, z);
    OpgaGuest::Call(c, kDescSetPosition, {desc, pos});
    const uint32_t rotation = OpgaGuest::Call(c, kDescRotation, {desc});
    if (rotation != 0) WriteFloat(rotation + 4, 0.0f);
    // desc +0xC reaches obj +0x24 when desc +4 has bit 2 or 8 (800D20E4, 800D2144); SetPosition sets +0xC 0x40 only.
    if (Memory::Read32(desc + 0xC) & kKeepsDesc) {
        Line(head + ": desc +0xC " + Hex(Memory::Read32(desc + 0xC)) +
             " has 0x200000: StageObj::Create would keep the stack desc at obj +0x4D4; refused (skipped)");
        return;
    }
    const uint32_t obj = OpgaGuest::Call(c, kObjCreate, {desc});
    std::string what = head + " at (" + FloatText(x) + ", " + FloatText(y) + ", " + FloatText(z) + "): ";
    if (obj == 0 || !Memory::Contains(obj + 0x198, 4)) {
        Line(what + "StageObj::Create returned " + Hex(obj));
        return;
    }
    // Should an init callback (desc +0x3C) have set the bit, the object must not keep this desc: clear the pointer
    // (its readers test it against 0 first: 800CEBC4, 800D0F20) and say so.
    std::string kept;
    if (Memory::Contains(obj + kObjKeptDesc, 4) && Memory::Read32(obj + kObjKeptDesc) == desc) {
        Memory::Write32(obj + kObjKeptDesc, 0);
        kept = "; obj +0x4D4 held the stack desc (flags +0x24 " + Hex(Memory::Read32(obj + kObjFlags)) + "): cleared";
    }
    g_lastObject = obj;
    g_lastType = Memory::Read32(obj + 0x18);
    const std::optional<uint32_t> recordFlags = FirstRecordFlags(type);
    Line(what + "object " + Hex(obj) + " type " + Hex(g_lastType) + " category " + Hex(Memory::Read32(obj + 0x1C)) +
         " hit " + Hex(Memory::Read32(obj + 0x194)) + " hit row " + Hex(Memory::Read32(obj + 0x198)) + " flags +0x24 " +
         Hex(Memory::Read32(obj + kObjFlags)) + " (record " + (recordFlags ? Hex(*recordFlags) : std::string("none")) + ")" +
         kept);
}

// The handlers of `event` in the object's list ("0x801009AC*": a one-shot node).
std::string EventNodes(uint32_t obj, uint32_t event) {
    std::string text;
    uint32_t node = Memory::Read32(obj + 0x340);
    for (uint32_t guard = 0; node != 0 && guard < 0x81 && Memory::Contains(node, 0x14); ++guard, node = Memory::Read32(node + 4)) {
        if (Memory::Read32(node + 8) != event) continue;
        text += (text.empty() ? "" : " ") + Hex(Memory::Read32(node + 0x10)) + (Memory::Read32(node + 0xC) == 1 ? "*" : "");
    }
    return "[" + text + "]";
}

void Act(const CpuContext& cpu, Action& a, uint32_t fighter, uint32_t cp, const std::string& head) {
    switch (a.kind) {
    case Kind::Seed: {
        const uint32_t seed = static_cast<uint32_t>(a.number);
        const uint32_t word = cpu.gpr[13] - kRandNext;
        const uint32_t before = Memory::Read32(word);
        OpgaGuest::Call(cpu, kSrand, {seed});
        Line(head + ": srand(" + Hex(seed) + "): rand state " + Hex(word) + " " + Hex(before) + " -> " + Hex(Memory::Read32(word)));
        break;
    }
    case Kind::Hp: {
        const int32_t amount = static_cast<int32_t>(a.number);
        const int16_t before = static_cast<int16_t>(Memory::Read16(cp + 0x122));
        OpgaGuest::Call(cpu, kChangeHp, {cp, static_cast<uint32_t>(-amount) & 0xFFFFu, 0, 0, 0});
        Line(head + ": ChangeHp(cp " + Hex(cp) + ", " + std::to_string(-amount) + "): hp taken " + std::to_string(before) + " -> " +
             std::to_string(static_cast<int16_t>(Memory::Read16(cp + 0x122))));
        break;
    }
    case Kind::Handler: {
        // handler:remove:<event>:<handler>, handler:set:<event>:<handler>:<nth>, handler:dispatch:<event> on the last
        // forced object (P211: the item.event thunks' kept handlers follow the game's own RemoveHandler / SetHandler).
        const uint32_t obj = g_lastObject;
        if (obj == 0 || !Memory::Contains(obj + 0x340, 4) || Memory::Read32(obj + 0x18) != g_lastType) {
            Line(head + ": no forced object (last " + Hex(obj) + " type " + Hex(g_lastType) + "); skipped");
            break;
        }
        const std::vector<std::string> t = Split(a.id);
        const uint32_t event = Number(t[1]).value_or(0);
        const std::string before = EventNodes(obj, event);
        std::string call;
        if (t[0] == "remove") {
            OpgaGuest::Call(cpu, kRemoveHandler, {obj, event, Number(t[2]).value_or(0)});
            call = "RemoveHandler(" + Hex(obj) + ", " + Hex(event) + ", " + t[2] + ")";
        } else if (t[0] == "set") {
            OpgaGuest::Call(cpu, kSetHandler, {obj, event, Number(t[2]).value_or(0), Number(t[3]).value_or(0)});
            call = "SetHandler(" + Hex(obj) + ", " + Hex(event) + ", " + t[2] + ", " + t[3] + ")";
        } else {
            OpgaGuest::Call(cpu, kDispatch, {obj, event, 0xFFFFFFFFu, 0xFFFFFFFFu});
            call = "Dispatch(" + Hex(obj) + ", " + Hex(event) + ", -1, -1)";
        }
        Line(head + ": " + call + " object type " + Hex(g_lastType) + "; nodes of " + Hex(event) + " " + before + " -> " +
             EventNodes(obj, event));
        break;
    }
    case Kind::Status: {
        const uint32_t frames = a.hasNumber ? static_cast<uint32_t>(static_cast<int32_t>(a.number)) : 300u;
        OpgaGuest::Call(cpu, kStatusSet, {cp, *a.resolved, frames & 0xFFFFu});
        Line(head + ": CharaStatus::Set(cp " + Hex(cp) + ", " + Hex(*a.resolved) + ", " + std::to_string(static_cast<int16_t>(frames)) +
             "): statuses " + StatusSlots(cp));
        break;
    }
    case Kind::Hit: {
        const std::string before = StatusSlots(cp);
        OpgaGuest::Call(cpu, kApplyStatusEffect, {fighter, *a.resolved});
        Line(head + ": ApplyStatusEffect(" + Hex(fighter) + ", " + Hex(*a.resolved) + "): statuses " + before + " -> " +
             StatusSlots(cp));
        break;
    }
    case Kind::ItemEffect: {
        if (a.hasNumber) {
            const uint32_t frames = static_cast<uint32_t>(static_cast<int32_t>(a.number)) & 0xFFFFu;
            OpgaGuest::Call(cpu, kSetStatusForDuration, {cp, *a.resolved, frames});
            Line(head + ": SetStatusForDuration(cp " + Hex(cp) + ", " + Hex(*a.resolved) + ", " + std::to_string(frames) +
                 "): effects " + EffectSlots(cp));
        } else {
            OpgaGuest::Call(cpu, kSetStatusDefaultDuration, {cp, *a.resolved});
            Line(head + ": SetStatusDefaultDuration(cp " + Hex(cp) + ", " + Hex(*a.resolved) + "): effects " + EffectSlots(cp));
        }
        break;
    }
    case Kind::Item: SpawnItem(cpu, a, *a.resolved, fighter, head); break;
    case Kind::Pickup: {
        const uint32_t obj = g_lastObject;
        if (obj == 0 || !Memory::Contains(obj + 0x198, 4) || Memory::Read32(obj + 0x18) != g_lastType) {
            Line(head + ": no forced object (last " + Hex(obj) + " type " + Hex(g_lastType) + "); skipped");
            break;
        }
        const uint32_t hit = Memory::Read32(obj + 0x194);
        if (hit == 0 || !Memory::Contains(hit + 0x2E8, 4)) {
            Line(head + ": object " + Hex(obj) + " has no hit block; skipped");
            break;
        }
        const uint32_t held = Memory::Read32(fighter + kHeld);
        const uint32_t r = OpgaGuest::Call(cpu, kPickUpItem, {fighter, hit + 0x2E8, hit + 0x10});
        Line(head + ": PickUpItem(" + Hex(fighter) + ", " + Hex(hit + 0x2E8) + ", " + Hex(hit + 0x10) + ") object " + Hex(obj) +
             " type " + Hex(g_lastType) + " = " + std::to_string(r) + "; held " + Hex(held) + " -> " +
             Hex(Memory::Read32(fighter + kHeld)));
        break;
    }
    case Kind::Support: {
        // Phase 9 step 9 (RQ9a): as the Den Den Mushi calls it, without its voice (PlayVoice 80097834) and its sound: a
        // support already out (fighter +0x6450) is not called again (the item recalls it, Support::RecallAll 80119A34).
        const uint32_t out = Memory::Read32(fighter + kFighterSupportObject);
        const uint32_t id = Memory::Read32(fighter + kFighterSupportId);
        if (out != 0) {
            Line(head + ": support " + Hex(id) + " is out (object " + Hex(out) + "); skipped");
            break;
        }
        OpgaGuest::Call(cpu, kSpawnSupportActor, {fighter, 0});
        OpgaGuest::Call(cpu, kUpdateSupportCameraMode, {fighter});
        // Fighter +0x6450 is the support's handle (Support::Spawn's result), not its StageObj: the item probe's create
        // and support lines name the object and its type.
        std::string where;
        for (uint32_t p = 0; p < 2; ++p) {
            const uint32_t f = Memory::Read32(kFighters + 4u * p);
            const uint32_t body = f != 0 ? Memory::Read32(f + 0x200) : 0;
            if (body == 0 || !Memory::Contains(body + 0x178, 12)) continue;
            where += "; P" + std::to_string(p + 1) + " at (" + FloatText(ReadFloat(body + 0x178)) + ", " +
                     FloatText(ReadFloat(body + 0x17C)) + ", " + FloatText(ReadFloat(body + 0x180)) + ")";
        }
        Line(head + ": SpawnSupportActor(" + Hex(fighter) + ", 0): support " + Hex(id) + " handle " +
             Hex(Memory::Read32(fighter + kFighterSupportObject)) + where);
        break;
    }
    case Kind::Contact: {
        g_contactPlayer = a.player;
        g_contactHead = head;
        Line(head + ": armed: the next object a support spawns goes onto P" + std::to_string(a.player + 1) + "'s body");
        break;
    }
    case Kind::Release: {
        const uint32_t mode = static_cast<uint32_t>(static_cast<int32_t>(a.number));
        const uint32_t held = Memory::Read32(fighter + kHeld);
        const uint32_t r = OpgaGuest::Call(cpu, kReleaseHeldItem, {fighter, mode});
        Line(head + ": ReleaseHeldItem(" + Hex(fighter) + ", " + std::to_string(mode) + ") = " + std::to_string(r) + "; held " +
             Hex(held) + " -> " + Hex(Memory::Read32(fighter + kHeld)));
        break;
    }
    }
}

}  // namespace

bool Parse(const std::string& action, const std::string& condition, int64_t value) {
    const auto StatusIdRefusal = [](uint32_t id) {
        return "status " + Hex(id) + " is above 0x12: the slots are 0-0x12 (CharaStatus::Set 800921F0 takes up to 0x13 at " +
               "80092200, and 0x13 writes over the order bytes at +0x104)";
    };
    const std::vector<std::string> t = Split(action);
    Action a;
    const std::string& name = t[0];
    if (name == "status") a.kind = Kind::Status;
    else if (name == "hit") a.kind = Kind::Hit;
    else if (name == "item_effect") a.kind = Kind::ItemEffect;
    else if (name == "item") a.kind = Kind::Item;
    else if (name == "pickup") a.kind = Kind::Pickup;
    else if (name == "release") a.kind = Kind::Release;
    else if (name == "support") a.kind = Kind::Support;  // phase 9 step 9
    else if (name == "handler") a.kind = Kind::Handler;
    else if (name == "hp") a.kind = Kind::Hp;
    else if (name == "seed") a.kind = Kind::Seed;  // P240
    else if (name == "contact") a.kind = Kind::Contact;  // P240
    else return false;
    a.text = action;
    a.condition = condition;
    a.value = value;
    auto refuse = [&](const std::string& why) {
        Line("force: " + action + ": " + why + " (ignored)");
        return true;
    };
    if (condition != "frames" && condition != "p1hits" && condition != "p2hits") {
        return refuse("unknown condition '" + condition + "'");
    }
    if (a.kind == Kind::Handler) {
        // handler:remove:<event>:<handler> | handler:set:<event>:<handler>:<nth> | handler:dispatch:<event> (no player: the
        // last forced object).
        const bool ok = t.size() >= 3 && Number(t[2]) &&
                        ((t[1] == "remove" && t.size() == 4 && Number(t[3])) ||
                         (t[1] == "set" && t.size() == 5 && Number(t[3]) && Number(t[4])) || (t[1] == "dispatch" && t.size() == 3));
        if (!ok) return refuse("expected handler:remove:<event>:<handler>, handler:set:<event>:<handler>:<nth> or handler:dispatch:<event>");
        for (size_t i = 1; i < t.size(); ++i) a.id += (i > 1 ? ":" : "") + t[i];
        g_actions.push_back(a);
        return true;
    }
    if (a.kind == Kind::Seed) {
        // seed:<n> (no player; P240): n one number, decimal or 0x hex.
        const auto n = t.size() == 2 ? Number(t[1]) : std::nullopt;
        if (!n) return refuse("expected seed:<n> (one number)");
        a.number = static_cast<double>(*n);
        a.hasNumber = true;
        g_actions.push_back(a);
        return true;
    }
    // The player token splits the id (which may hold ':' as a string id does) from the rest.
    size_t p = 1;
    while (p < t.size() && !IsPlayer(t[p])) ++p;
    std::string rest;
    if (a.kind == Kind::Pickup || a.kind == Kind::Release || a.kind == Kind::Support || a.kind == Kind::Hp || a.kind == Kind::Contact) {
        if (p != 1 || p >= t.size()) return refuse("expected " + name + ":p<n>" + (a.kind == Kind::Release ? ":<mode>" : a.kind == Kind::Hp ? ":<amount>" : ""));
    } else {
        for (size_t i = 1; i < p; ++i) a.id += (i > 1 ? ":" : "") + t[i];
        if (a.id.empty()) return refuse("no id");
        if (p >= t.size() && a.kind != Kind::Item) return refuse("no player (p1 / p2)");
    }
    if (p < t.size()) {
        a.player = t[p] == "p2" ? 1 : 0;
        for (size_t i = p + 1; i < t.size(); ++i) rest += (i > p + 1 ? ":" : "") + t[i];
    }
    if (!rest.empty()) {
        if (a.kind == Kind::Hit || a.kind == Kind::Pickup || a.kind == Kind::Support || a.kind == Kind::Contact) return refuse("unexpected '" + rest + "'");
        char* stop = nullptr;
        a.number = a.kind == Kind::Item ? std::strtod(rest.c_str(), &stop) : static_cast<double>(std::strtol(rest.c_str(), &stop, 0));
        if (stop == nullptr || *stop != '\0') return refuse("'" + rest + "' is no number");
        a.hasNumber = true;
    }
    if (a.kind == Kind::Release && (!a.hasNumber || a.number < 0 || a.number > kReleaseModeLast)) {
        return refuse("release needs a mode 0-6");
    }
    if (a.kind == Kind::Hp && (!a.hasNumber || a.number < 1 || a.number > 9999)) return refuse("hp needs an amount 1-9999");
    if (a.kind == Kind::Status) {
        // An extended id (0x20-0xFF) waits for the side block's plan (after the registries): checked when it acts.
        if (const auto n = Number(a.id); n && *n > kStatusLast && (*n < kSideFirst || *n > kSideLast)) return refuse(StatusIdRefusal(*n));
    }
    if (a.kind == Kind::Contact) item_appear::AddCreateObserver(&ContactObserve);
    g_actions.push_back(a);
    return true;
}

bool Any() { return !g_actions.empty(); }

void Tick(const CpuContext& cpu, const Clock& clock) {
    for (Action& a : g_actions) {
        if (a.dead || a.doneRound == clock.round) continue;
        const int64_t now = a.condition == "frames" ? clock.fightFrames : clock.hits[a.condition == "p1hits" ? 0 : 1];
        if (now < a.value) continue;
        const uint32_t fighter = Memory::Read32(kFighters + 4u * static_cast<uint32_t>(a.player));
        if (!fighter || (Memory::Read32(fighter + 0x38) & 5u) != 5u) continue;
        const uint32_t cp = Memory::Read32(fighter + 0x1E8);
        if (!cp || !Memory::Contains(cp, 0x138)) continue;
        if (a.kind != Kind::Pickup && a.kind != Kind::Release && a.kind != Kind::Support && a.kind != Kind::Handler && a.kind != Kind::Hp && a.kind != Kind::Seed && a.kind != Kind::Contact && !a.resolved) {
            a.resolved = Resolve(a);
            if (!a.resolved) {
                a.dead = true;
                continue;
            }
            if (a.kind == Kind::Status && *a.resolved > kStatusLast && !status_side::Holds(*a.resolved)) {
                Line("force: " + a.text + ": status " + Hex(*a.resolved) + " is above 0x12: the slots are 0-0x12 " +
                     "(CharaStatus::Set 800921F0 takes up to 0x13 at 80092200, and 0x13 writes over the order bytes at " +
                     "+0x104) and no added status of the side block has it; skipped");
                a.dead = true;
                a.resolved.reset();
                continue;
            }
        }
        a.doneRound = clock.round;
        const std::string head = "force: " + a.text + " P" + std::to_string(a.player + 1) + " (" + a.condition + " " +
                                 std::to_string(now) + ", fight frame " + std::to_string(clock.fightFrames) + ", round " +
                                 std::to_string(clock.round) + ")";
        Act(cpu, a, fighter, cp, head);
    }
}

}  // namespace mods::test_forces
