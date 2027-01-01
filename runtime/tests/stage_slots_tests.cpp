// Stage slot providers 0-17 (runtime/src/mods/stage_slots.cpp; docs/mod-system-phase5.md H7, steps 3 and 4) on a fake
// stage.hooks copy in a buffer: thunks written only into the provided slots of the keyed stage's record (the other
// words and records unchanged, no write at all without a provider), a key that names no stage, exclusivity and the
// override conflict of the hub, the thunk's call (the context fields, vanilla() on the saved word with the game's
// registers and its r3, vanilla() on a null word, a provider that replaces the function), the frame count of Update and
// Draw, and the script bindings (vanillaRequired for load / init / exit). Step 4: the null defaults of slots 6-17, each
// slot's context and result on saved words (ground / line query result blocks, the push added to HitMove, the fighter
// found by its node), the bindings of 9-17 and none for 6-8.
#include "mods_test_support.h"

#include "mods/script_bindings.h"
#include "mods/stage_slots.h"
#include "mods/tables.h"
#include "mods/thunks.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace slots = mods::stage_slots;
namespace thunks = mods::thunks;
using test::Check;

namespace {

struct GameCall {
    uint32_t address;
    uint32_t r3;
    uint32_t r4;
    uint32_t r1;
    double f1 = 0;
    double f2 = 0;
};
std::vector<GameCall> g_gameCalls;
uint32_t g_attributeAnswer = 0x55u;  // what GetGroundAttribute 80136F2C answers (over_floor's null default)

// Guest RAM of the thunks (0x80300000-0x804FFFFF: the fighter table, StageMan's pointer, the query blocks).
constexpr uint32_t kGuestBase = 0x80300000u;
std::vector<uint8_t> g_guest(0x200000, 0);
bool InGuest(uint32_t address, uint32_t size) { return address >= kGuestBase && address - kGuestBase + size <= g_guest.size(); }

}  // namespace

// The game build runs the word through guest_call.h; here it is recorded and returns r3 0x55, f1 2.5.
mods::stage_slots::detail::GameResult mods::stage_slots::detail::CallGame(uint32_t address, const CpuContext& caller) {
    g_gameCalls.push_back({address, caller.gpr[3], caller.gpr[4], caller.gpr[1], caller.fpr[1].d, caller.fpr[2].d});
    if (address == mods::stage_slots::kGetGroundAttribute) return {g_attributeAnswer, 0.0};
    return {0x55u, 2.5};
}
bool mods::stage_slots::detail::ReadWord(uint32_t address, uint32_t& value) {
    if (!InGuest(address, 4)) return false;
    const uint8_t* p = &g_guest[address - kGuestBase];
    value = (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
    return true;
}
bool mods::stage_slots::detail::WriteWord(uint32_t address, uint32_t value) {
    if (!InGuest(address, 4)) return false;
    uint8_t* p = &g_guest[address - kGuestBase];
    p[0] = static_cast<uint8_t>(value >> 24), p[1] = static_cast<uint8_t>(value >> 16), p[2] = static_cast<uint8_t>(value >> 8),
    p[3] = static_cast<uint8_t>(value);
    return true;
}
bool mods::stage_slots::detail::ReadHalf(uint32_t address, uint16_t& value) {
    if (!InGuest(address, 2)) return false;
    value = static_cast<uint16_t>((g_guest[address - kGuestBase] << 8) | g_guest[address - kGuestBase + 1]);
    return true;
}
bool mods::stage_slots::detail::WriteHalf(uint32_t address, uint16_t value) {
    if (!InGuest(address, 2)) return false;
    g_guest[address - kGuestBase] = static_cast<uint8_t>(value >> 8);
    g_guest[address - kGuestBase + 1] = static_cast<uint8_t>(value);
    return true;
}

namespace {

// Guest RAM from `base` (tables.cpp's BufferMemory would pull the table schemas into this test).
class Buffer final : public mods::tables::GuestMemory {
public:
    Buffer(uint32_t base, size_t size) : base_(base), bytes_(size, 0) {}
    bool Read(uint32_t address, uint8_t* out, size_t size) const override {
        if (address < base_ || address - base_ + size > bytes_.size()) return false;
        for (size_t i = 0; i < size; ++i) out[i] = bytes_[address - base_ + i];
        return true;
    }
    bool Write(uint32_t address, const uint8_t* in, size_t size) override {
        if (address < base_ || address - base_ + size > bytes_.size()) return false;
        for (size_t i = 0; i < size; ++i) bytes_[address - base_ + i] = in[i];
        return true;
    }

private:
    uint32_t base_;
    std::vector<uint8_t> bytes_;
};

constexpr uint32_t kCopy = 0x81800000u;
constexpr uint32_t kStride = 0x4Cu;
constexpr uint32_t kRows = 40;  // 34 vanilla records, 0x40, a terminator, zero rows

uint32_t SlotWord(uint32_t row, uint32_t slot) { return 0x80060000u + row * 0x100u + slot * 4u; }

uint32_t Read32(const Buffer& memory, uint32_t address) {
    uint8_t b[4] = {};
    memory.Read(address, b, 4);
    return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
}

void Write32(Buffer& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    memory.Write(address, b, 4);
}

// Records 0-0x21 (row r: id r, slot k = SlotWord(r, k); record 0x21's slots 4 and 6-17 are 0), record 0x22 the extended 0x40 with
// arb_a's (row 0xA's) words, a terminator, then zero rows.
Buffer MakeCopy() {
    Buffer memory(kCopy, kRows * kStride);
    for (uint32_t row = 0; row < 0x22; ++row) {
        Write32(memory, kCopy + row * kStride, row);
        for (uint32_t slot = 0; slot < 18; ++slot) Write32(memory, kCopy + row * kStride + 4 + slot * 4, SlotWord(row, slot));
    }
    Write32(memory, kCopy + 0x21 * kStride + 4 + 4 * 4, 0);
    for (uint32_t slot = 6; slot < 18; ++slot) Write32(memory, kCopy + 0x21 * kStride + 4 + slot * 4, 0);
    Write32(memory, kCopy + 0x22 * kStride, 0x40);
    for (uint32_t slot = 0; slot < 18; ++slot) Write32(memory, kCopy + 0x22 * kStride + 4 + slot * 4, SlotWord(0xA, slot));
    Write32(memory, kCopy + 0x23 * kStride, 0xFFFFFFFFu);
    return memory;
}

std::vector<uint8_t> Bytes(const Buffer& memory) {
    std::vector<uint8_t> bytes(kRows * kStride);
    memory.Read(kCopy, bytes.data(), bytes.size());
    return bytes;
}

std::optional<uint32_t> Resolve(const std::string& stage) {
    static const std::map<std::string, uint32_t> ids = {
        {"vanilla:fsm_a", 0}, {"vanilla:fsm_b", 1}, {"vanilla:arb_a", 0xA}, {"vanilla:last", 0x21}, {"mod-a:arena", 0x40},
        {"mod-a:unplaced", 0x41}};
    const auto it = ids.find(stage);
    if (it == ids.end()) return std::nullopt;
    return it->second;
}

void Reset() {
    slots::detail::ResetForTests();
    test::Reset();
    thunks::ResetForTests();
    g_gameCalls.clear();
    std::fill(g_guest.begin(), g_guest.end(), 0);
    g_attributeAnswer = 0x55u;
}

void Freeze() {
    mods::HookHub::Freeze();
    thunks::Freeze();
}

uint32_t WordAt(const Buffer& memory, uint32_t row, uint32_t slot) {
    return Read32(memory, kCopy + row * kStride + 4 + slot * 4);
}

void NoProviderWritesNothing() {
    Reset();
    Freeze();
    Buffer memory = MakeCopy();
    const std::vector<uint8_t> before = Bytes(memory);
    const slots::InstallResult result = slots::Install(memory, kCopy, kRows, kStride, &Resolve);
    Check(result.installed.empty() && result.problems.empty(), "no provider: nothing installed, no problem");
    Check(Bytes(memory) == before, "no provider: the copy is byte-identical");
    Check(thunks::Taken().empty(), "no provider: no thunk taken");
    Check(slots::Plan(&Resolve).empty(), "no provider: nothing planned");
}

void WritesOnlyProvidedSlots() {
    Reset();
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    auto pass = [](slots::Call& call, const slots::SlotPoint::Vanilla& vanilla) { vanilla(call); };
    slots::Point(slots::Update).Provide(a, "mod-a:arena", pass);
    slots::Point(slots::HandleEvent).Provide(a, "mod-a:arena", pass);
    slots::Point(slots::Update).Provide(a, "vanilla:fsm_a", pass);
    slots::Point(slots::Draw).Provide(a, "mod-a:nowhere", pass);    // names no stage
    slots::Point(slots::Init).Provide(a, "mod-a:unplaced", pass);   // a stage without a record
    Freeze();

    const std::vector<slots::Planned> planned = slots::Plan(&Resolve);
    Check(planned.size() == 5, "Plan: one row per (key, slot)");
    bool nowhere = false;
    for (const slots::Planned& row : planned) {
        if (row.stage == "mod-a:nowhere") {
            nowhere = !row.id && row.problem.find("stage.draw: the key 'mod-a:nowhere' (mod-a) names no stage") == 0;
        } else {
            Check(row.owner == "mod-a" && row.id.has_value() && row.problem.empty(), "Plan: a known key has its id");
        }
    }
    Check(nowhere, "Plan: a key that names no stage is a problem naming the point, key and mod");

    Buffer memory = MakeCopy();
    const std::vector<uint8_t> before = Bytes(memory);
    const slots::InstallResult result = slots::Install(memory, kCopy, kRows, kStride, &Resolve);
    Check(result.installed.size() == 3, "three slots installed");
    Check(result.problems.size() == 2, "two problems: the unknown key and the stage without a record");
    bool recordless = false;
    for (const std::string& problem : result.problems) {
        recordless = recordless || problem.find("mod-a:unplaced (0x41) has no record in the stage.hooks copy") != std::string::npos;
    }
    Check(recordless, "a stage without a record in the copy is named");
    Check(thunks::Taken().size() == 3, "one thunk per installed slot");
    for (const thunks::Thunk& thunk : thunks::Taken()) {
        Check(thunk.owner == slots::kOwner, "the thunks belong to runtime:stage-slots");
    }

    // 0x40 (row 0x22): slots 2 and 4 are thunks, the saved words arb_a's; fsm_a (row 0): slot 4.
    bool fsm = false, arenaUpdate = false, arenaEvent = false;
    for (const slots::Installed& at : result.installed) {
        Check(thunks::IsThunk(at.thunk), "an installed word is a thunk");
        if (at.stage == "vanilla:fsm_a" && at.slot == slots::Update) {
            fsm = at.record == kCopy && at.word == SlotWord(0, 4) && WordAt(memory, 0, 4) == at.thunk;
        }
        if (at.stage == "mod-a:arena" && at.slot == slots::Update) {
            arenaUpdate = at.id == 0x40 && at.record == kCopy + 0x22 * kStride && at.word == SlotWord(0xA, 4) &&
                          WordAt(memory, 0x22, 4) == at.thunk;
        }
        if (at.stage == "mod-a:arena" && at.slot == slots::HandleEvent) {
            arenaEvent = at.word == SlotWord(0xA, 2) && WordAt(memory, 0x22, 2) == at.thunk;
        }
    }
    Check(fsm, "vanilla:fsm_a: record 0 slot 4 holds the thunk, its old word saved");
    Check(arenaUpdate, "mod-a:arena: record 0x40 slot 4 holds the thunk, arb_a's word saved");
    Check(arenaEvent, "mod-a:arena: record 0x40 slot 2 holds the thunk");
    Check(WordAt(memory, 0xA, 4) == SlotWord(0xA, 4) && WordAt(memory, 0xA, 2) == SlotWord(0xA, 2),
          "arb_a's own record (the base) keeps its words");

    // Every byte but the three slots is unchanged.
    std::vector<uint8_t> after = Bytes(memory);
    const uint32_t changed[3] = {0 * kStride + 4 + 16, 0x22 * kStride + 4 + 16, 0x22 * kStride + 4 + 8};
    for (const uint32_t offset : changed) {
        for (uint32_t i = 0; i < 4; ++i) after[offset + i] = before[offset + i];
    }
    Check(after == before, "only the provided slots changed");
}

void Exclusive() {
    Reset();
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    const mods::OwnerId b = mods::HookHub::RegisterOwner("mod-b", mods::Tier::User);
    auto pass = [](slots::Call& call, const slots::SlotPoint::Vanilla& vanilla) { vanilla(call); };
    slots::Point(slots::Update).Provide(a, "vanilla:fsm_a", pass);
    Check(test::Throws<mods::HookError>([&] { slots::Point(slots::Update).Provide(b, "vanilla:fsm_a", pass); },
                                        "mod-b provides it without override = true, but mod-a already provides it"),
          "a second provider of a (stage, slot) without override is the hub's error");
    slots::Point(slots::Update).Provide(b, "vanilla:fsm_a", pass, true);
    slots::Point(slots::Draw).Provide(b, "vanilla:fsm_a", pass);  // another slot of the same stage: no conflict
    Freeze();
    Check(mods::HookHub::Owner(slots::Point(slots::Update).Holder("vanilla:fsm_a")).id == "mod-b",
          "with override the later mod runs first");
    Buffer memory = MakeCopy();
    const slots::InstallResult result = slots::Install(memory, kCopy, kRows, kStride, &Resolve);
    Check(result.installed.size() == 2, "one thunk per (stage, slot), whoever provides it");
}

void ThunkCall() {
    Reset();
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    std::vector<std::string> seen;
    slots::Point(slots::HandleEvent).Provide(a, "mod-a:arena", [&](slots::Call& call, const slots::SlotPoint::Vanilla& vanilla) {
        seen.push_back("event " + std::to_string(call.event) + " stage " + call.stage + " id " + std::to_string(call.id) +
                       " sm " + std::to_string(call.stageMan));
        vanilla(call);
    });
    slots::Point(slots::Load).Provide(a, "mod-a:arena", [&](slots::Call& call, const slots::SlotPoint::Vanilla& vanilla) {
        seen.push_back("work " + std::to_string(call.work));
        vanilla(call);
        vanilla(call);  // twice: the game's function runs twice
    });
    slots::Point(slots::Init).Provide(a, "mod-a:arena", [&](slots::Call& call, const slots::SlotPoint::Vanilla& vanilla) {
        vanilla(call);
    });
    slots::Point(slots::Update).Provide(a, "mod-a:arena", [&](slots::Call& call, const slots::SlotPoint::Vanilla& vanilla) {
        seen.push_back("update " + std::to_string(call.frame));
        if (call.frame != 2) vanilla(call);  // frame 2 replaces the game's function
    });
    slots::Point(slots::Draw).Provide(a, "mod-a:arena", [&](slots::Call& call, const slots::SlotPoint::Vanilla& vanilla) {
        seen.push_back("draw " + std::to_string(call.frame));
        vanilla(call);
    });
    slots::Point(slots::Update).Provide(a, "vanilla:last", [&](slots::Call& call, const slots::SlotPoint::Vanilla& vanilla) {
        seen.push_back("null");
        vanilla(call);
    });
    Freeze();
    Buffer memory = MakeCopy();
    const slots::InstallResult result = slots::Install(memory, kCopy, kRows, kStride, &Resolve);
    Check(result.installed.size() == 6 && result.problems.empty(), "six slots installed");

    CpuContext cpu{};
    cpu.gpr[1] = 0x80F00000u;
    cpu.gpr[3] = 0x81234560u;
    cpu.gpr[4] = 5;
    cpu.gpr[31] = 0x1234u;
    Check(test::Call(WordAt(memory, 0x22, 2), cpu), "the thunk of 0x40 slot 2 is registered");
    Check(seen.size() == 1 && seen[0] == "event 5 stage mod-a:arena id 64 sm " + std::to_string(0x81234560u),
          "handle_event: stage, id, StageMan and the event from r3 / r4");
    Check(g_gameCalls.size() == 1 && g_gameCalls[0].address == SlotWord(0xA, 2) && g_gameCalls[0].r3 == 0x81234560u &&
              g_gameCalls[0].r4 == 5 && g_gameCalls[0].r1 == 0x80F00000u,
          "vanilla(): the saved word (arb_a's) with the game's registers");
    Check(cpu.gpr[3] == 0x55u && cpu.gpr[31] == 0x1234u, "the thunk returns the game's r3 and keeps r31");

    g_gameCalls.clear();
    seen.clear();
    cpu.gpr[4] = 0x81300000u;
    test::Call(WordAt(memory, 0x22, 0), cpu);
    Check(seen.size() == 1 && seen[0] == "work " + std::to_string(0x81300000u), "load: the unpack work from r4");
    Check(g_gameCalls.size() == 2 && g_gameCalls[1].address == SlotWord(0xA, 0), "vanilla() twice runs the game twice");

    g_gameCalls.clear();
    seen.clear();
    test::Call(WordAt(memory, 0x22, 1), cpu);  // Init: the frame count starts again
    for (int i = 0; i < 3; ++i) {
        test::Call(WordAt(memory, 0x22, 4), cpu);
        test::Call(WordAt(memory, 0x22, 5), cpu);
    }
    const std::vector<std::string> frames = {"update 1", "draw 1", "update 2", "draw 2", "update 3", "draw 3"};
    Check(seen == frames, "update / draw: the frame is the Update count since Init");
    Check(g_gameCalls.size() == 1 + 5, "Init and 5 of 6 update / draw calls ran the game (frame 2's update replaced it)");
    const slots::Counts counts = slots::CountsOf(0x40);
    Check(counts.calls[slots::Update] == 3 && counts.vanilla[slots::Update] == 2 && counts.calls[slots::Draw] == 3 &&
              counts.vanilla[slots::Draw] == 3 && counts.calls[slots::Load] == 1 && counts.vanilla[slots::Load] == 2,
          "the counts of calls and vanilla() per slot");

    g_gameCalls.clear();
    seen.clear();
    cpu.gpr[3] = 0x81234560u;
    test::Call(WordAt(memory, 0x21, 4), cpu);
    Check(seen.size() == 1 && g_gameCalls.empty() && cpu.gpr[3] == 0x81234560u,
          "vanilla() on a null word calls nothing and leaves r3");
    Check(slots::CountsOf(0x21).vanilla[slots::Update] == 1, "vanilla() on a null word is counted");
}

float F(uint32_t address) {
    uint32_t bits = 0;
    slots::detail::ReadWord(address, bits);
    float f = 0;
    std::memcpy(&f, &bits, 4);
    return f;
}
void SetF(uint32_t address, float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, 4);
    slots::detail::WriteWord(address, bits);
}
uint16_t H(uint32_t address) {
    uint16_t v = 0;
    slots::detail::ReadHalf(address, v);
    return v;
}

constexpr uint32_t kQuery = 0x80400000u, kResult = 0x80400100u, kPosition = 0x80400200u, kChara = 0x80401000u,
                   kBody = 0x80402000u, kStageMan = 0x80403000u;

// Slots 6-17 of record 0x21 (all null): vanilla() is the slot's null default (RQ4 part 2).
uint32_t Read32Guest(uint32_t address) {
    uint32_t v = 0;
    slots::detail::ReadWord(address, v);
    return v;
}

void NullDefaults() {
    Reset();
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    for (uint32_t slot = 6; slot < slots::kSlotCount; ++slot) {
        switch (slots::ResultOf(slot)) {
        case slots::Result::None:
            slots::Point(slot).Provide(a, "vanilla:last", [](slots::Call& c, const slots::SlotPoint::Vanilla& v) { v(c); });
            break;
        case slots::Result::Number:
            slots::NumberSlot(slot).Provide(a, "vanilla:last",
                                            [](slots::Call& c, const slots::NumberPoint::Vanilla& v) { return v(c); });
            break;
        case slots::Result::Boolean:
            slots::BooleanSlot(slot).Provide(a, "vanilla:last",
                                             [](slots::Call& c, const slots::BooleanPoint::Vanilla& v) { return v(c); });
            break;
        case slots::Result::Integer:
            slots::IntegerSlot(slot).Provide(a, "vanilla:last",
                                             [](slots::Call& c, const slots::IntegerPoint::Vanilla& v) { return v(c); });
            break;
        }
    }
    Freeze();
    Buffer memory = MakeCopy();
    const slots::InstallResult result = slots::Install(memory, kCopy, kRows, kStride, &Resolve);
    Check(result.installed.size() == 12 && result.problems.empty(), "twelve null slots of record 0x21 installed");
    for (const slots::Installed& at : result.installed) Check(at.word == 0, "the saved words are 0");

    auto run = [&](uint32_t slot, CpuContext& cpu) {
        g_gameCalls.clear();
        cpu.gpr[1] = 0x80F00000u;
        Check(test::Call(WordAt(memory, 0x21, slot), cpu), "a null slot's thunk is registered");
    };
    // 9 / 10 / 17: the part's default function with the game's registers.
    const uint32_t defaults[3][2] = {{slots::GroundQuery, slots::kGroundTestRecursive},
                                     {slots::LineQuery, slots::kLineTestRecursive},
                                     {slots::MaterialAt, slots::kGetAttributeRecursive}};
    for (const auto& [slot, function] : defaults) {
        CpuContext cpu{};
        cpu.gpr[3] = 0x80400400u;
        cpu.gpr[4] = kQuery;
        cpu.gpr[5] = kResult;
        cpu.fpr[1].d = 1.5;
        cpu.fpr[2].d = -2.0;
        run(slot, cpu);
        Check(g_gameCalls.size() == 1 && g_gameCalls[0].address == function && g_gameCalls[0].r3 == 0x80400400u &&
                  g_gameCalls[0].r4 == kQuery && g_gameCalls[0].f1 == 1.5 && g_gameCalls[0].f2 == -2.0,
              (std::string("null ") + slots::PointName(slot) + ": vanilla() is the part's default with the registers").c_str());
        if (slot == slots::GroundQuery) Check(cpu.fpr[1].d == 2.5, "null ground_query: the default's f1");
        if (slot == slots::LineQuery) Check(cpu.gpr[3] == 1, "null line_query: the default's hit (r3 1)");
        if (slot == slots::MaterialAt) Check(cpu.gpr[3] == 0x55u, "null material_at: the default's material");
    }
    // 11: the previous value stays (the caller skips a null slot); 14: no item; 16: 0.0.
    CpuContext cpu{};
    cpu.gpr[3] = kChara + 0x1F0;
    cpu.gpr[8] = 0x1234u;
    run(slots::AttackContact, cpu);
    Check(g_gameCalls.empty() && cpu.gpr[3] == 0x1234u, "null attack_contact: no call, r3 the previous value (r8)");
    cpu.gpr[3] = kChara + 0x1F0;
    run(slots::FighterLate, cpu);
    Check(g_gameCalls.empty() && cpu.gpr[3] == 0, "null fighter_late: no call, r3 0 (no item)");
    cpu.fpr[1].d = 7.0;
    run(slots::Slot16, cpu);
    Check(g_gameCalls.empty() && cpu.fpr[1].d == 0.0, "null slot16: no call, f1 0.0");
    // 6-8, 12, 13: nothing runs, r3 is left.
    for (const uint32_t slot : {6u, 7u, 8u, 12u, 13u}) {
        cpu.gpr[3] = 0x80400400u;
        run(slot, cpu);
        Check(g_gameCalls.empty() && cpu.gpr[3] == 0x80400400u,
              (std::string("null ") + slots::PointName(slot) + ": vanilla() does nothing").c_str());
    }
    // 15: GetGroundAttribute(GetStageCollision(), x, z) != 0x16.
    SetF(kPosition, 4.0f);
    SetF(kPosition + 4, 5.0f);
    SetF(kPosition + 8, 6.0f);
    cpu.gpr[3] = kStageMan;
    cpu.gpr[4] = kPosition;
    run(slots::OverFloor, cpu);
    Check(g_gameCalls.size() == 2 && g_gameCalls[0].address == slots::kGetStageCollision &&
              g_gameCalls[1].address == slots::kGetGroundAttribute && g_gameCalls[1].r3 == 0x55u &&
              g_gameCalls[1].f1 == 4.0 && g_gameCalls[1].f2 == 6.0 && cpu.gpr[3] == 1,
          "null over_floor: GetGroundAttribute(GetStageCollision(), x, z) != 0x16 -> 1");
    g_attributeAnswer = slots::kNoMaterial;
    cpu.gpr[3] = kStageMan;
    run(slots::OverFloor, cpu);
    Check(cpu.gpr[3] == 0, "null over_floor: material 0x16 -> 0");
    const slots::Counts counts = slots::CountsOf(0x21);
    for (uint32_t slot = 6; slot < slots::kSlotCount; ++slot) {
        Check(counts.calls[slot] >= 1 && counts.calls[slot] == counts.vanilla[slot], "null slots: vanilla() is counted");
    }
}

// Slots 9-17 of record 0x40 (arb_a's saved words): the context from the registers and blocks, the result written back.
void SlotContexts() {
    Reset();
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    std::vector<std::string> seen;
    bool flat = false;
    slots::NumberSlot(slots::GroundQuery).Provide(a, "mod-a:arena", [&](slots::Call& c, const slots::NumberPoint::Vanilla& v) {
        seen.push_back("ground " + std::to_string(c.x) + " " + std::to_string(c.y) + " " + std::to_string(c.z) + " kind " +
                       std::to_string(c.kind) + " material " + std::to_string(c.material));
        if (flat) return 0.0;  // the provider's own floor
        const double h = v(c);
        seen.push_back("after vanilla kind " + std::to_string(c.kind) + " material " + std::to_string(c.material));
        c.material = 2;
        return h + 1.0;
    });
    slots::BooleanSlot(slots::LineQuery).Provide(a, "mod-a:arena", [&](slots::Call& c, const slots::BooleanPoint::Vanilla& v) {
        seen.push_back("line d " + std::to_string(c.dx));
        const bool hit = v(c);
        c.hitX = 9.0;
        return hit;
    });
    slots::IntegerSlot(slots::AttackContact).Provide(a, "mod-a:arena", [&](slots::Call& c, const slots::IntegerPoint::Vanilla&) {
        seen.push_back("attack player " + std::to_string(c.player) + " attack " + std::to_string(c.attack));
        return c.previous + 1;
    });
    slots::Point(slots::Push).Provide(a, "mod-a:arena", [&](slots::Call& c, const slots::SlotPoint::Vanilla& v) {
        seen.push_back("push player " + std::to_string(c.player) + " kind " + std::to_string(c.nodeKind) + " x " +
                       std::to_string(c.x) + " sm " + std::to_string(c.stageMan == kStageMan));
        v(c);
        c.pushX = 0.5;
    });
    slots::IntegerSlot(slots::FighterLate).Provide(a, "mod-a:arena", [&](slots::Call& c, const slots::IntegerPoint::Vanilla& v) {
        seen.push_back("late player " + std::to_string(c.player));
        return v(c);
    });
    slots::BooleanSlot(slots::OverFloor).Provide(a, "mod-a:arena", [&](slots::Call& c, const slots::BooleanPoint::Vanilla&) {
        seen.push_back("over " + std::to_string(c.x) + " " + std::to_string(c.z));
        return false;
    });
    slots::NumberSlot(slots::Slot16).Provide(a, "mod-a:arena", [](slots::Call&, const slots::NumberPoint::Vanilla&) { return 4.0; });
    slots::IntegerSlot(slots::MaterialAt).Provide(a, "mod-a:arena", [&](slots::Call& c, const slots::IntegerPoint::Vanilla&) {
        seen.push_back("material " + std::to_string(c.x) + " " + std::to_string(c.z) + " mode " + std::to_string(c.mode));
        return 0x12345u;
    });
    Freeze();
    Buffer memory = MakeCopy();
    const slots::InstallResult result = slots::Install(memory, kCopy, kRows, kStride, &Resolve);
    Check(result.installed.size() == 8 && result.problems.empty(), "eight slots of 0x40 installed");
    slots::detail::WriteWord(slots::kFighters, 0x80409000u);  // P1 some other Chara
    slots::detail::WriteWord(slots::kFighters + 4, kChara);   // P2
    slots::detail::WriteWord(kChara + 0x1F0 + 8, 1);          // the node's kind: a fighter
    slots::detail::WriteWord(0x803F85B0u, kStageMan);

    auto run = [&](uint32_t slot, CpuContext& cpu) {
        g_gameCalls.clear();
        seen.clear();
        cpu.gpr[1] = 0x80F00000u;
        Check(test::Call(WordAt(memory, 0x22, slot), cpu), "the thunk is registered");
    };
    // Ground query: the point from query +4, kind / material from the result, refreshed after vanilla(), the height
    // returned in f1 and result +4, the material written to result +0x1C.
    SetF(kQuery + 4, 1.0f), SetF(kQuery + 8, 2.0f), SetF(kQuery + 0xC, 3.0f);
    slots::detail::WriteHalf(kResult + 0x1A, 0);
    slots::detail::WriteHalf(kResult + 0x1C, 0x16);
    CpuContext cpu{};
    cpu.gpr[3] = 0x80400400u, cpu.gpr[4] = kQuery, cpu.gpr[5] = kResult;
    // The fake game call does not write the block: set what "vanilla" leaves before the call by writing it first.
    slots::detail::WriteHalf(kResult + 0x1A, 7);
    slots::detail::WriteHalf(kResult + 0x1C, 5);
    run(slots::GroundQuery, cpu);
    Check(seen.size() == 2 && seen[0] == "ground 1.000000 2.000000 3.000000 kind 7 material 5" &&
              seen[1] == "after vanilla kind 7 material 5",
          "ground_query: the query point and the result's kind / material");
    Check(g_gameCalls.size() == 1 && g_gameCalls[0].address == SlotWord(0xA, 9), "ground_query: vanilla() runs arb_a's word");
    Check(cpu.fpr[1].d == 3.5 && F(kResult + 4) == 3.5f && H(kResult + 0x1C) == 2 && H(kResult + 0x1A) == 7,
          "ground_query: f1 and result +4 the provider's height, +0x1C its material");
    flat = true;
    run(slots::GroundQuery, cpu);
    Check(g_gameCalls.empty() && cpu.fpr[1].d == 0.0 && F(kResult) == 1.0f && F(kResult + 4) == 0.0f &&
              F(kResult + 8) == 3.0f && F(kResult + 0x10) == 1.0f && Read32Guest(kResult + 0x20) == 0x80400400u,
          "ground_query without vanilla(): the hit under the point, normal up, the part at +0x20");
    // Line query: the delta, the hit position written back.
    SetF(kQuery + 0x10, -1.5f);
    run(slots::LineQuery, cpu);
    Check(seen.size() == 1 && seen[0] == "line d -1.500000" && cpu.gpr[3] == 1 && F(kResult) == 9.0f,
          "line_query: the delta, r3 the hit, the provider's hit x at result +0");
    // Attack contact: (node, body, part, attack, StageMan, previous); the fighter from its node.
    cpu.gpr[3] = kChara + 0x1F0, cpu.gpr[4] = kBody, cpu.gpr[5] = 0x80400500u, cpu.gpr[6] = 0x77, cpu.gpr[7] = kStageMan,
    cpu.gpr[8] = 41;
    run(slots::AttackContact, cpu);
    Check(seen.size() == 1 && seen[0] == "attack player 2 attack 119" && cpu.gpr[3] == 42 && g_gameCalls.empty(),
          "attack_contact: the player of the node, the attack, r3 the provider's value");
    // Push: (node, body, StageMan); the body's position; push_x added to HitMove +0xB8 after vanilla().
    SetF(kBody + 0x178, 12.0f);
    SetF(kBody + 0x20 + 0xB8, 0.25f);
    cpu.gpr[3] = kChara + 0x1F0, cpu.gpr[4] = kBody, cpu.gpr[5] = kStageMan;
    run(slots::Push, cpu);
    Check(seen.size() == 1 && seen[0] == "push player 2 kind 1 x 12.000000 sm 1", "push: player, node kind, position, StageMan");
    Check(g_gameCalls.size() == 1 && g_gameCalls[0].address == SlotWord(0xA, 13) && F(kBody + 0x20 + 0xB8) == 0.75f,
          "push: arb_a's word ran, then push_x was added to the push velocity");
    // Fighter late: (node, StageMan) -> the game's item node.
    cpu.gpr[3] = kChara + 0x1F0, cpu.gpr[4] = kStageMan;
    run(slots::FighterLate, cpu);
    Check(seen.size() == 1 && seen[0] == "late player 2" && cpu.gpr[3] == 0x55u, "fighter_late: the player, vanilla()'s r3");
    // Over floor: (StageMan, position).
    cpu.gpr[3] = kStageMan, cpu.gpr[4] = kPosition;
    SetF(kPosition, 4.0f), SetF(kPosition + 8, 6.0f);
    run(slots::OverFloor, cpu);
    Check(seen.size() == 1 && seen[0] == "over 4.000000 6.000000" && cpu.gpr[3] == 0 && g_gameCalls.empty(),
          "over_floor: the position from r4, r3 the provider's answer");
    // Slot 16 and material_at (f1 x, f2 z, r4 mode; the material masked to 16 bits).
    run(slots::Slot16, cpu);
    Check(cpu.fpr[1].d == 4.0, "slot16: f1 the provider's number");
    cpu.gpr[4] = 1, cpu.fpr[1].d = -3.0, cpu.fpr[2].d = 8.0;
    run(slots::MaterialAt, cpu);
    Check(seen.size() == 1 && seen[0] == "material -3.000000 8.000000 mode 1" && cpu.gpr[3] == 0x2345u,
          "material_at: x, z, mode; r3 the material in 16 bits");
}

void Bindings() {
    namespace b = mods::scripts::bindings;
    b::detail::ResetBindingsForTesting();
    slots::Bind();
    const char* names[slots::kSlotCount] = {"stage.load",          "stage.init",       "stage.handle_event",
                                            "stage.exit",          "stage.update",     "stage.draw",
                                            "stage.collision_alloc", "stage.collision_free", "stage.collision_update",
                                            "stage.ground_query",  "stage.line_query", "stage.attack_contact",
                                            "stage.body_contact",  "stage.push",       "stage.fighter_late",
                                            "stage.over_floor",    "stage.slot16",     "stage.material_at"};
    const b::ValueType results[slots::kSlotCount] = {
        b::ValueType::Nil,    b::ValueType::Nil,     b::ValueType::Nil,     b::ValueType::Nil,    b::ValueType::Nil,
        b::ValueType::Nil,    b::ValueType::Nil,     b::ValueType::Nil,     b::ValueType::Nil,    b::ValueType::Number,
        b::ValueType::Boolean, b::ValueType::Integer, b::ValueType::Nil,    b::ValueType::Nil,    b::ValueType::Integer,
        b::ValueType::Boolean, b::ValueType::Number,  b::ValueType::Integer};
    for (uint32_t slot = 0; slot < slots::kSlotCount; ++slot) {
        Check(std::string(slots::PointName(slot)) == names[slot], "a point per slot");
        const b::Binding* binding = b::Find(names[slot]);
        if (slot >= 6 && slot <= 8) {
            Check(binding == nullptr, "slots 6-8 are C++ only");
            continue;
        }
        Check(binding != nullptr, "a binding per script slot");
        if (binding == nullptr) continue;
        Check(binding->kind == mods::HookKind::Provider && binding->key == b::ValueType::String &&
                  binding->value == results[slot],
              "a provider keyed by the stage's string id, the slot's result type");
        Check(binding->vanillaRequired == (slot == slots::Load || slot == slots::Init || slot == slots::Exit),
              "vanilla() required for load, init and exit only");
        Check(binding->FindField("stage") && binding->FindField("id") && binding->FindField("stage_man"),
              "fields stage, id, stage_man");
        Check((binding->FindField("work") != nullptr) == (slot == slots::Load), "work on load only");
        Check((binding->FindField("event") != nullptr) == (slot == slots::HandleEvent), "event on handle_event only");
        Check((binding->FindField("frame") != nullptr) == (slot == slots::Update || slot == slots::Draw),
              "frame on update and draw");
    }
    const b::Binding* ground = b::Find("stage.ground_query");
    Check(ground && ground->FindField("kind")->writable && ground->FindField("material")->writable &&
              !ground->FindField("x")->writable,
          "ground_query: kind and material writable, the point read-only");
    const b::Binding* push = b::Find("stage.push");
    Check(push && push->FindField("push_x")->writable && push->FindField("player") && !push->FindField("x")->writable,
          "push: push_x writable, player and the position read-only");
    std::string why;
    const b::Binding* material = b::Find("stage.material_at");
    Check(material && material->check && !material->check(b::Value(int64_t{0x10000}), &why) &&
              material->check(b::Value(int64_t{0x16}), &why),
          "material_at: a material is 0 to 0xFFFF");
    slots::detail::WriteWord(kChara, 1);
    const b::Binding* late = b::Find("stage.fighter_late");
    Check(late && late->check && late->check(b::Value(int64_t{0}), &why) && late->check(b::Value(int64_t{kChara}), &why) &&
              !late->check(b::Value(int64_t{0x1234}), &why),
          "fighter_late: 0 or a node in guest RAM");
    Check(test::Throws<std::out_of_range>([] { slots::Point(slots::GroundQuery); }, "stage slot 9"),
          "Point() refuses a slot with a result");
    Check(test::Throws<std::out_of_range>([] { slots::NumberSlot(slots::Push); }, "stage slot 13"),
          "NumberSlot() refuses a slot without a number");
}

}  // namespace

int main() {
    NoProviderWritesNothing();
    WritesOnlyProvidedSlots();
    Exclusive();
    ThunkCall();
    NullDefaults();
    SlotContexts();
    Bindings();
    Reset();
    if (test::g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", test::g_failures);
        return 1;
    }
    std::printf("stage slot tests passed\n");
    return 0;
}
