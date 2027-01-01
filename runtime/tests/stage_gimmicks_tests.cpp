// Gimmicks (runtime/src/mods/stage_gimmicks.cpp; docs/mod-system-phase5.md H9, step 5) on fake guest memory with the
// real thunk pool, hub and stage slot writer: the gimmick files, the checks after the freeze, one thunk per provided
// callback, the slot 0 thunk of a stage without a stage.load provider, the registration after the base's Load (the
// base's own words saved, so a mod's callback wins and the report says so; a pack type without callbacks), the search
// order of SetCallbacks 801252F4 (first row of the first list that has the type), the dispatch (object fields, vanilla()
// on the saved word with the game's registers, init's answer, a null word), a thunk reached on another stage, a
// persistent row on a second load, and the script bindings.
#include "mods_test_support.h"

#include "mods/script_bindings.h"
#include "mods/stage_gimmicks.h"
#include "mods/stage_slots.h"
#include "mods/tables.h"
#include "mods/thunks.h"

#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gimmicks = mods::stage_gimmicks;
namespace slots = mods::stage_slots;
namespace thunks = mods::thunks;
using test::Check;

namespace {

// Sparse guest memory (every address readable, 0 until written).
class Sparse final : public mods::tables::GuestMemory {
public:
    bool Read(uint32_t address, uint8_t* out, size_t size) const override {
        for (size_t i = 0; i < size; ++i) {
            const auto it = bytes_.find(address + static_cast<uint32_t>(i));
            out[i] = it == bytes_.end() ? 0 : it->second;
        }
        return true;
    }
    bool Write(uint32_t address, const uint8_t* in, size_t size) override {
        for (size_t i = 0; i < size; ++i) bytes_[address + static_cast<uint32_t>(i)] = in[i];
        return true;
    }
    void Clear() { bytes_.clear(); }

private:
    std::map<uint32_t, uint8_t> bytes_;
};

Sparse g_memory;

uint32_t Read32(uint32_t address) {
    uint8_t b[4] = {};
    g_memory.Read(address, b, 4);
    return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
}

void Write32(uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    g_memory.Write(address, b, 4);
}

void WriteFloat(uint32_t address, float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, 4);
    Write32(address, bits);
}

// The stage.hooks copy: record 0 (id 0xA, arb_a), record 1 (the extended 0x40 with arb_a's words), a terminator.
constexpr uint32_t kCopy = 0x81800000u;
constexpr uint32_t kStride = 0x4Cu;
constexpr uint32_t kRows = 4;
constexpr uint32_t kArbLoad = 0x800B57C4u;

// SetCallbacks' lists: list 1 at kList1 (3 rows), list 2 at kList2 (1 row), list 3 null.
constexpr uint32_t kList1 = 0x81000000u;
constexpr uint32_t kList2 = 0x81010000u;
constexpr uint32_t kStageMan = 0x81200000u;
constexpr uint32_t kObject = 0x81300000u;

// What the base's Load registers (brt's 0x114: init, exit, update).
constexpr uint32_t kBaseInit = 0x800E1D10u, kBaseExit = 0x800E1C94u, kBaseUpdate = 0x800E13B8u;

uint32_t RowOf(uint32_t base, uint32_t i) { return base + i * gimmicks::kTypeRowBytes; }
uint32_t WordOf(uint32_t row, uint32_t callback) { return Read32(row + gimmicks::kCallbackOffset + 4 * callback); }

void MakeMemory() {
    g_memory.Clear();
    for (uint32_t r = 0; r < 2; ++r) {
        Write32(kCopy + r * kStride, r == 0 ? 0xA : 0x40);
        for (uint32_t slot = 0; slot < 18; ++slot) Write32(kCopy + r * kStride + 4 + slot * 4, kArbLoad + slot * 0x10);
    }
    Write32(kCopy + 2 * kStride, 0xFFFFFFFFu);
    // List 1: 0x300 (a pack type), 0x114, 0x114 again (a second variant row: SetCallbacks never reaches it).
    Write32(0x803F8728, kList1);
    Write32(0x803F872C, 3);
    Write32(RowOf(kList1, 0) + 8, 0x300);
    Write32(RowOf(kList1, 1) + 8, 0x114);
    Write32(RowOf(kList1, 2) + 8, 0x114);
    // List 2: 0x114 (after list 1's, never found) and 0x777 (only here).
    Write32(0x803F8720, kList2);
    Write32(0x803F8724, 2);
    Write32(RowOf(kList2, 0) + 8, 0x114);
    Write32(RowOf(kList2, 1) + 8, 0x777);
    // List 3: a count but a null pointer (skipped, as the game tests it).
    Write32(0x803F8718, 0);
    Write32(0x803F871C, 5);
    Write32(0x803F85B0, kStageMan);
    Write32(kStageMan + 4, 0x40);
}

struct GameCall {
    uint32_t address;
    uint32_t r3;
    uint32_t r4;
};
std::vector<GameCall> g_gameCalls;

std::optional<uint32_t> Resolve(const std::string& stage) {
    static const std::map<std::string, uint32_t> ids = {{"vanilla:arb_a", 0xA}, {"mod-a:arena", 0x40}};
    const auto it = ids.find(stage);
    if (it == ids.end()) return std::nullopt;
    return it->second;
}

std::vector<mods::ReportLine> g_notes;

void Reset() {
    gimmicks::detail::ResetForTests();
    slots::detail::ResetForTests();
    test::Reset();
    thunks::ResetForTests();
    g_gameCalls.clear();
    g_notes.clear();
    MakeMemory();
}

void Freeze() {
    mods::HookHub::Freeze();
    thunks::Freeze();
}

bool Has(const std::vector<mods::ReportLine>& lines, const std::string& needle) {
    for (const mods::ReportLine& line : lines) {
        if (line.text.find(needle) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

// The game build runs the word through guest_call.h; here the base's Load "registers" 0x114 as the game would, and every
// call is recorded and returns 0x55.
mods::stage_slots::detail::GameResult mods::stage_slots::detail::CallGame(uint32_t address, const CpuContext& caller) {
    g_gameCalls.push_back({address, caller.gpr[3], caller.gpr[4]});
    if (address == kArbLoad) {
        const uint32_t row = RowOf(kList1, 1);
        Write32(row + 0x50, kBaseInit);
        Write32(row + 0x54, kBaseExit);
        Write32(row + 0x58, kBaseUpdate);
    }
    return {0x55u, 0.0};
}

// Phase 5 step 4 made the slot thunks read and write guest memory through these; here they use the sparse memory.
bool mods::stage_slots::detail::ReadWord(uint32_t address, uint32_t& value) {
    uint8_t b[4];
    if (!g_memory.Read(address, b, 4)) return false;
    value = (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
    return true;
}
bool mods::stage_slots::detail::WriteWord(uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
                          static_cast<uint8_t>(value)};
    return g_memory.Write(address, b, 4);
}
bool mods::stage_slots::detail::ReadHalf(uint32_t address, uint16_t& value) {
    uint8_t b[2];
    if (!g_memory.Read(address, b, 2)) return false;
    value = static_cast<uint16_t>((b[0] << 8) | b[1]);
    return true;
}
bool mods::stage_slots::detail::WriteHalf(uint32_t address, uint16_t value) {
    const uint8_t b[2] = {static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    return g_memory.Write(address, b, 2);
}
uint32_t mods::stage_gimmicks::detail::CallGame(uint32_t address, const CpuContext& caller) {
    g_gameCalls.push_back({address, caller.gpr[3], caller.gpr[4]});
    return 0x55u;
}
mods::tables::GuestMemory& mods::stage_gimmicks::detail::GameMemory() { return g_memory; }

namespace {

void Files() {
    Reset();
    std::vector<mods::ReportLine> report;
    const char* good = "stages = [\"vanilla:arb_a\", \"mod-a:arena\"]\n"
                       "[[gimmick]]\nname = \"wheel\"\ntype = 0x114\n"
                       "[[gimmick]]\nname = \"crate\"\ntype = 0x300\nscript = \"old\"\n";
    const std::vector<gimmicks::Gimmick> parsed = gimmicks::ParseFile(good, "content/gimmicks/a.toml", "mod-a", "", report);
    Check(parsed.size() == 2 && parsed[0].key == "mod-a:wheel" && parsed[0].type == 0x114 && parsed[0].stages.size() == 2 &&
              parsed[1].key == "mod-a:crate" && parsed[1].shown == "content/gimmicks/a.toml:5",
          "a gimmick file: keys <mod>:<name>, types, the file's stages, where each was declared");
    Check(report.size() == 1 && report[0].level == mods::ReportLine::Level::Warning && Has(report, "'script' is not a key"),
          "an unknown key is a warning");

    report.clear();
    const std::vector<gimmicks::Gimmick> stage =
        gimmicks::ParseFile("stages = [\"vanilla:fsm_a\"]\n[[gimmick]]\nname = \"w\"\ntype = 0x114\n",
                            "content/stages/arena/gimmicks.toml", "mod-a", "mod-a:arena", report);
    Check(stage.size() == 1 && stage[0].stages == std::vector<std::string>{"mod-a:arena"} &&
              Has(report, "stages is read only in content/gimmicks/"),
          "a stage folder's file: its stage only, stages ignored with a warning");

    report.clear();
    Check(gimmicks::ParseFile("[[gimmick]]\nname = \"w\"\ntype = 1\n", "content/gimmicks/b.toml", "mod-a", "", report).empty() &&
              Has(report, "no stages = [...]"),
          "content/gimmicks/ without stages: skipped");
    report.clear();
    const std::vector<gimmicks::Gimmick> bad = gimmicks::ParseFile(
        "stages = [\"vanilla:arb_a\"]\n[[gimmick]]\nname = \"Big\"\ntype = 1\n[[gimmick]]\nname = \"t\"\ntype = 0xFFFF\n"
        "[[gimmick]]\nname = \"ok\"\ntype = 2\n[[gimmick]]\nname = \"ok\"\ntype = 3\n",
        "content/gimmicks/c.toml", "mod-a", "", report);
    Check(bad.size() == 1 && bad[0].key == "mod-a:ok" && bad[0].type == 2 && report.size() == 3,
          "a bad name, a type 0xFFFF and a repeated name are errors, the rest kept");

    std::string why;
    Check(gimmicks::Declare(parsed[0], &why), "Declare: a new key");
    Check(!gimmicks::Declare(parsed[0], &why) && why.find("declared twice") != std::string::npos, "Declare: a key twice");
    gimmicks::Gimmick zero = parsed[1];
    zero.type = 0;
    Check(!gimmicks::Declare(zero, &why) && why.find("not an object type") != std::string::npos, "Declare: type 0");
}

void SearchOrder() {
    Reset();
    const auto a = gimmicks::FindTypeRow(g_memory, 0x114);
    Check(a && a->first == RowOf(kList1, 1) && a->second == 1, "0x114: the first row of list 1 (not the variant, not list 2)");
    const auto b = gimmicks::FindTypeRow(g_memory, 0x777);
    Check(b && b->first == RowOf(kList2, 1) && b->second == 2, "0x777: list 2");
    Check(!gimmicks::FindTypeRow(g_memory, 0x999), "a type in no list: none (list 3's null pointer skipped)");
}

// The whole path: files, providers, Check, Install, the stage slot writer, the Load, the callbacks.
void Registration() {
    Reset();
    gimmicks::SetReportSink([](mods::ReportLine line) { g_notes.push_back(std::move(line)); });
    const mods::OwnerId a = mods::HookHub::RegisterOwner("mod-a", mods::Tier::User);
    std::vector<mods::ReportLine> report;
    for (gimmicks::Gimmick& g : gimmicks::ParseFile(
             "stages = [\"mod-a:arena\", \"mod-a:nowhere\"]\n[[gimmick]]\nname = \"wheel\"\ntype = 0x114\n"
             "[[gimmick]]\nname = \"crate\"\ntype = 0x300\n[[gimmick]]\nname = \"ghost\"\ntype = 0x999\n"
             "[[gimmick]]\nname = \"idle\"\ntype = 0x777\n",
             "content/gimmicks/a.toml", "mod-a", "", report)) {
        Check(gimmicks::Declare(std::move(g)), "declared");
    }
    std::vector<std::string> seen;
    gimmicks::InitHook().Provide(a, "mod-a:wheel", [&](gimmicks::Object& o, const gimmicks::InitPoint::Vanilla& vanilla) {
        seen.push_back("init " + std::to_string(o.record));
        return vanilla(o);
    });
    gimmicks::InitHook().Provide(a, "mod-a:crate", [&](gimmicks::Object& o, const gimmicks::InitPoint::Vanilla& vanilla) {
        return vanilla(o);  // the pack type has no init: 1
    });
    gimmicks::CallHook(gimmicks::Update).Provide(a, "mod-a:wheel", [&](gimmicks::Object& o, const gimmicks::CallPoint::Vanilla& vanilla) {
        seen.push_back("update " + o.gimmick + " " + o.stage + " type " + std::to_string(o.type) + " obj " +
                       std::to_string(o.object) + " x " + std::to_string(static_cast<int>(o.x)) + " state " +
                       std::to_string(o.state));
        vanilla(o);
    });
    gimmicks::CallHook(gimmicks::Update).Provide(a, "mod-a:crate", [&](gimmicks::Object& o, const gimmicks::CallPoint::Vanilla& vanilla) {
        seen.push_back("update crate");
        vanilla(o);
    });
    gimmicks::CallHook(gimmicks::Exit).Provide(a, "mod-a:wheel", [&](gimmicks::Object&, const gimmicks::CallPoint::Vanilla&) {
        seen.push_back("exit (replaced)");
    });
    gimmicks::CallHook(gimmicks::Draw).Provide(a, "mod-a:ghost", [](gimmicks::Object& o, const gimmicks::CallPoint::Vanilla& v) { v(o); });
    gimmicks::CallHook(gimmicks::Draw).Provide(a, "mod-a:undeclared", [](gimmicks::Object& o, const gimmicks::CallPoint::Vanilla& v) { v(o); });
    Freeze();

    const std::vector<mods::ReportLine> checked = gimmicks::Check(&Resolve);
    Check(Has(checked, "names the stage 'mod-a:nowhere'"), "Check: a stage no registry entry is");
    Check(Has(checked, "no provider of gimmick.init / exit / update / draw holds the key mod-a:idle"), "Check: a gimmick without provider");
    Check(Has(checked, "gimmick.draw: the key 'mod-a:undeclared' is declared by no gimmick"), "Check: a provider without gimmick");

    std::vector<std::string> problems;
    const std::vector<gimmicks::Installed> installed = gimmicks::Install(&Resolve, problems);
    Check(installed.size() == 6 && problems.empty(), "one thunk per provided callback (wheel 3, crate 2, ghost 1)");
    for (const thunks::Thunk& t : thunks::Taken()) Check(t.owner == gimmicks::kOwner, "the thunks belong to runtime:stage-gimmicks");
    uint32_t wheelInit = 0, wheelExit = 0, wheelUpdate = 0, crateUpdate = 0, crateInit = 0;
    for (const gimmicks::Installed& at : installed) {
        if (at.gimmick == "mod-a:wheel" && at.callback == gimmicks::Init) wheelInit = at.thunk;
        if (at.gimmick == "mod-a:wheel" && at.callback == gimmicks::Exit) wheelExit = at.thunk;
        if (at.gimmick == "mod-a:wheel" && at.callback == gimmicks::Update) wheelUpdate = at.thunk;
        if (at.gimmick == "mod-a:crate" && at.callback == gimmicks::Update) crateUpdate = at.thunk;
        if (at.gimmick == "mod-a:crate" && at.callback == gimmicks::Init) crateInit = at.thunk;
    }

    // The stage slot writer: 0x40 gets a slot 0 thunk although no stage.load provider exists; arb_a's record none.
    const slots::InstallResult written = slots::Install(g_memory, kCopy, kRows, kStride, &Resolve);
    Check(written.installed.size() == 1 && written.installed[0].stage == "mod-a:arena" && written.installed[0].slot == 0 &&
              written.installed[0].owner == slots::kLoadListenerOwner && written.installed[0].word == kArbLoad,
          "the slot 0 thunk of the gimmick stage (owner runtime:stage-gimmicks, arb_a's Load saved)");
    Check(Read32(kCopy + 4) == kArbLoad, "arb_a's own record keeps its Load");

    // The Load: the game's Load registers 0x114 first, then the gimmicks replace it.
    CpuContext cpu{};
    cpu.gpr[1] = 0x80F00000u;
    cpu.gpr[3] = kStageMan;
    cpu.gpr[4] = 0x81400000u;
    Check(test::Call(Read32(kCopy + kStride + 4), cpu), "the slot 0 thunk is registered");
    Check(!g_gameCalls.empty() && g_gameCalls[0].address == kArbLoad, "the base's Load ran first");
    const uint32_t wheel = RowOf(kList1, 1), crate = RowOf(kList1, 0);
    Check(WordOf(wheel, 0) == wheelInit && WordOf(wheel, 1) == wheelExit && WordOf(wheel, 2) == wheelUpdate &&
              WordOf(wheel, 3) == 0,
          "0x114's first row: the three provided callbacks are thunks, draw (no provider) untouched");
    Check(WordOf(RowOf(kList1, 2), 2) == 0 && WordOf(RowOf(kList2, 0), 2) == 0, "the variant row and list 2's row untouched");
    Check(WordOf(crate, 0) == crateInit && WordOf(crate, 2) == crateUpdate, "0x300: init and update thunks");
    Check(Has(g_notes, "gimmick mod-a:wheel on mod-a:arena: its update of type 0x114 replaces the stage's 0x800E13B8"),
          "the report says the mod's update replaces the stage's");
    Check(Has(g_notes, "gimmick mod-a:crate on mod-a:arena: its update of type 0x300 is added (the type had none)"),
          "the report says the pack type had none");
    Check(Has(g_notes, "gimmick mod-a:ghost on mod-a:arena: type 0x999 has no type row"), "a type without a row is a warning");

    // An update of a wheel object.
    g_gameCalls.clear();
    seen.clear();
    WriteFloat(kObject + 0xE0, 7.0f);
    Write32(kObject + 0x350, 3);
    cpu.gpr[3] = kObject;
    cpu.gpr[31] = 0x1234u;
    test::Call(wheelUpdate, cpu);
    Check(seen.size() == 1 && seen[0] == "update mod-a:wheel mod-a:arena type 276 obj " + std::to_string(kObject) + " x 7 state 3",
          "update: the gimmick, stage, type, object, position and state word");
    Check(g_gameCalls.size() == 1 && g_gameCalls[0].address == kBaseUpdate && g_gameCalls[0].r3 == kObject,
          "vanilla(): the stage's update with the game's registers");
    Check(cpu.gpr[31] == 0x1234u, "r31 kept");

    // init: the answer of the stage's init (0x55 here); the pack type's init without a word: 1.
    g_gameCalls.clear();
    cpu.gpr[4] = 0x81500000u;
    test::Call(wheelInit, cpu);
    Check(cpu.gpr[3] == 0x55u && g_gameCalls.size() == 1 && g_gameCalls[0].address == kBaseInit && g_gameCalls[0].r4 == 0x81500000u,
          "init: the stage's init with (object, record), its answer returned");
    g_gameCalls.clear();
    cpu.gpr[3] = kObject;
    test::Call(crateInit, cpu);
    Check(cpu.gpr[3] == 1 && g_gameCalls.empty(), "init of a type without one: vanilla() is 1, no game call");
    cpu.gpr[3] = kObject;
    test::Call(crateUpdate, cpu);
    Check(g_gameCalls.empty(), "update of a type without one: vanilla() calls nothing");
    test::Call(wheelExit, cpu);
    Check(g_gameCalls.empty() && seen.back() == "exit (replaced)", "a provider that does not call vanilla() replaces the callback");

    // On another stage (StageMan +4 = 0xA) the thunk runs only the saved word.
    g_gameCalls.clear();
    seen.clear();
    Write32(kStageMan + 4, 0xA);
    cpu.gpr[3] = kObject;
    test::Call(wheelUpdate, cpu);
    Check(seen.empty() && g_gameCalls.size() == 1 && g_gameCalls[0].address == kBaseUpdate,
          "another stage: no provider, the saved word runs");
    Write32(kStageMan + 4, 0x40);

    const gimmicks::Counts counts = gimmicks::CountsOf("mod-a:wheel");
    Check(counts.calls[gimmicks::Update] == 1 && counts.vanilla[gimmicks::Update] == 1 && counts.calls[gimmicks::Init] == 1 &&
              counts.calls[gimmicks::Exit] == 1 && counts.vanilla[gimmicks::Exit] == 0 && counts.objects == 1,
          "the counts per callback (the other stage's call not counted)");

    // A second Load with the row still holding the thunks (a persistent row): the saved words stay the stage's.
    Write32(wheel + 0x50, wheelInit);
    Write32(wheel + 0x54, wheelExit);
    Write32(wheel + 0x58, wheelUpdate);
    const std::vector<gimmicks::Registered> again = gimmicks::Register(g_memory, "mod-a:arena", 0x40);
    bool kept = false;
    for (const gimmicks::Registered& r : again) {
        if (r.gimmick == "mod-a:wheel" && r.callback == gimmicks::Update) kept = r.was == kBaseUpdate && r.thunk == wheelUpdate;
    }
    Check(kept, "a row that kept the thunk: the saved word is still the stage's");
    Check(gimmicks::Register(g_memory, "vanilla:arb_a", 0xA).empty(), "a stage without gimmicks registers nothing");
}

void Bindings() {
    gimmicks::Bind();
    for (uint32_t c = 0; c < gimmicks::kCallbacks; ++c) {
        const mods::scripts::bindings::Binding* binding = mods::scripts::bindings::Find(gimmicks::PointName(c));
        Check(binding != nullptr && binding->kind == mods::HookKind::Provider && binding->FindField("object") &&
                  binding->FindField("x") && binding->FindField("state") && binding->FindField("gimmick") &&
                  (c == gimmicks::Init) == (binding->FindField("record") != nullptr) && !binding->vanillaRequired,
              "gimmick.* bindings: object fields, record for init only");
        if (c == gimmicks::Init) {
            Check(binding->value == mods::scripts::bindings::ValueType::Integer, "gimmick.init returns an integer");
        }
    }
    Check(test::Throws<std::out_of_range>([] { gimmicks::CallHook(gimmicks::Init); }, "not exit, update or draw"),
          "CallHook(Init) is refused");
}

// The id block of new gimmick types (step 6, RQ7): 0xF80-0xFFF, below the item banks of 0x1000.
void NewTypeRange() {
    Check(gimmicks::IsNewType(0xF80) && gimmicks::IsNewType(0xFFF), "0xF80 and 0xFFF are new-type ids");
    Check(!gimmicks::IsNewType(0xF24) && !gimmicks::IsNewType(0xF7F) && !gimmicks::IsNewType(0x1000) && !gimmicks::IsNewType(0x1300),
          "the last stage id 0xF24, 0xF7F, the item ids 0x1000 and 0x1300 are not");
}

}  // namespace

int main() {
    Files();
    SearchOrder();
    Registration();
    Bindings();
    NewTypeRange();
    Reset();
    if (test::g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", test::g_failures);
        return 1;
    }
    std::printf("opga_stage_gimmicks_tests: all checks passed\n");
    return 0;
}
