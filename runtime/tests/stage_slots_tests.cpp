// Stage slot providers 0-5 (runtime/src/mods/stage_slots.cpp; docs/mod-system-phase5.md H7, step 3) on a fake
// stage.hooks copy in a buffer: thunks written only into the provided slots of the keyed stage's record (the other
// words and records unchanged, no write at all without a provider), a key that names no stage, exclusivity and the
// override conflict of the hub, the thunk's call (the context fields, vanilla() on the saved word with the game's
// registers and its r3, vanilla() on a null word, a provider that replaces the function), the frame count of Update and
// Draw, and the script bindings (vanillaRequired for load / init / exit).
#include "mods_test_support.h"

#include "mods/script_bindings.h"
#include "mods/stage_slots.h"
#include "mods/tables.h"
#include "mods/thunks.h"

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
};
std::vector<GameCall> g_gameCalls;

}  // namespace

// The game build runs the word through guest_call.h; here it is recorded and returns 0x55.
uint32_t mods::stage_slots::detail::CallGame(uint32_t address, const CpuContext& caller) {
    g_gameCalls.push_back({address, caller.gpr[3], caller.gpr[4], caller.gpr[1]});
    return 0x55u;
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

// Records 0-0x21 (row r: id r, slot k = SlotWord(r, k); record 0x21's slot 4 is 0), record 0x22 the extended 0x40 with
// arb_a's (row 0xA's) words, a terminator, then zero rows.
Buffer MakeCopy() {
    Buffer memory(kCopy, kRows * kStride);
    for (uint32_t row = 0; row < 0x22; ++row) {
        Write32(memory, kCopy + row * kStride, row);
        for (uint32_t slot = 0; slot < 18; ++slot) Write32(memory, kCopy + row * kStride + 4 + slot * 4, SlotWord(row, slot));
    }
    Write32(memory, kCopy + 0x21 * kStride + 4 + 4 * 4, 0);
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

void Bindings() {
    namespace b = mods::scripts::bindings;
    b::detail::ResetBindingsForTesting();
    slots::Bind();
    const char* names[slots::kSlotCount] = {"stage.load", "stage.init", "stage.handle_event", "stage.exit", "stage.update",
                                            "stage.draw"};
    for (uint32_t slot = 0; slot < slots::kSlotCount; ++slot) {
        const b::Binding* binding = b::Find(names[slot]);
        Check(binding != nullptr && std::string(slots::PointName(slot)) == names[slot], "a binding per slot");
        if (binding == nullptr) continue;
        Check(binding->kind == mods::HookKind::Provider && binding->key == b::ValueType::String &&
                  binding->value == b::ValueType::Nil,
              "a provider keyed by the stage's string id, no result");
        Check(binding->vanillaRequired == (slot == slots::Load || slot == slots::Init || slot == slots::Exit),
              "vanilla() required for load, init and exit only");
        Check(binding->FindField("stage") && binding->FindField("id") && binding->FindField("stage_man"),
              "fields stage, id, stage_man");
        Check((binding->FindField("work") != nullptr) == (slot == slots::Load), "work on load only");
        Check((binding->FindField("event") != nullptr) == (slot == slots::HandleEvent), "event on handle_event only");
        Check((binding->FindField("frame") != nullptr) == (slot == slots::Update || slot == slots::Draw),
              "frame on update and draw");
    }
    Check(test::Throws<std::out_of_range>([] { slots::Point(6); }, "stage slot 6"), "slot 6 has no point in step 3");
}

}  // namespace

int main() {
    NoProviderWritesNothing();
    WritesOnlyProvidedSlots();
    Exclusive();
    ThunkCall();
    Bindings();
    Reset();
    if (test::g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", test::g_failures);
        return 1;
    }
    std::printf("stage slot tests passed\n");
    return 0;
}
