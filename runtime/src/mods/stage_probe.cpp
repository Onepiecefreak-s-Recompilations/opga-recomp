// Stage probe (mods/stage_probe.h; docs/test-entry.md, docs/mod-system-phase5.md H14): what the game holds for the
// stage of a battle, for the phase 5 game checks. Tests only: without OPGA_TEST_STAGE_PROBE Arm subscribes nothing.
//
// Game facts (Ghidra opga / main.dol, read-only, 2027-01-01; vault references/stage-collision "Stage file slots and hook
// slots", references/character-ids "Stage-id tests read through StageMan"):
// - StageMan is *(0x803F85B0) (r13-0x77F0); +4 its stage id, +0x14 the StageFileLoader (Stage::Init 800644E4 stores
//   StageFileLoader::Create 800C0FB0's result), +0x1C the hook record ChangeStage 80064154 / Init 80064394 copy from
//   stage.hooks (word 0 the id, 18 slots).
// - StageFileLoader::Request 800C0E3C(loader, id): loader +4 = id, then GetPacPath(+4, +8) (StageTable::GetPacPath
//   801299F4: stage.files + id * 0xA0 + n * 0x20) goes to LibFile::ReadFileAsyncToHandle 8029AD24, whose request is
//   stored at loader +0xC (path strcpy'd at request +0xC, 0x40 bytes), and +8 = n + 1.
// - HitStage::SetSetupTable 80131BE0(v) stores v at 0x80347E58, HitStage::SetFaceHitCallback 80131BD0(v) at 0x80347E60
//   (0x80347E58 + 8); Stage::Update 80062ABC state 3 calls both (80062BE4 / 80062BF0, 80062C30 / 80062C3C).
// - Battle::GetStageLightColor 8004BEA8(GXColor* out) writes 4 bytes r, g, b, a.
// - StageObjType::GetSideValue 80124774(type) = 0x80347C2C[type * 8 + side * 4], the side from the switch words of
//   stage.side_cases by StageMan +4 (0 for the even ids 0-0x12, 1 for the odd ones; the split and the relocated table of
//   tables.toml give an extended id its base's side).
#include "mods/stage_probe.h"

#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/points/battle.h"
#include "mods/points/scene.h"
#include "mods/tables_layout.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace mods::stage_probe {

namespace {

namespace scene = ::mods::points::scene;
namespace battle = ::mods::points::battle;

constexpr uint32_t kStageManPtr = 0x803F85B0;
constexpr uint32_t kGetStageLightColor = 0x8004BEA8;
constexpr uint32_t kGetSideValue = 0x80124774;       // StageObjType::GetSideValue(type)
constexpr uint32_t kHitStageSetupTable = 0x80347E58;   // HitStage::SetSetupTable's word
constexpr uint32_t kHitStageFaceHit = 0x80347E60;      // HitStage::SetFaceHitCallback's word
constexpr uint32_t kFilesStride = 0xA0;                // five 0x20-byte slots per stage
constexpr uint32_t kSlotBytes = 0x20;

int64_t g_frames = 0;          // the probe's frame count from the fight anchor
int64_t g_fightFrames = 0;
bool g_fight = false;
bool g_done = false;
uint32_t g_lastLoader = 0, g_lastId = 0xFFFFFFFFu, g_lastSlot = 0xFFFFFFFFu, g_lastRequest = 0;

void Line(const std::string& text) {
    std::fprintf(stderr, "[stage-probe] %s\n", text.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

std::string GuestString(uint32_t at, uint32_t max) {
    std::string s;
    for (uint32_t i = 0; i < max && Memory::Contains(at + i, 1); ++i) {
        const char c = static_cast<char>(Memory::Read8(at + i));
        if (c == '\0') break;
        s += c;
    }
    return s;
}

uint32_t Word(uint32_t at) {
    uint32_t v = 0;
    return Memory::TryRead32(at, v) ? v : 0;
}

uint32_t StageMan() { return Word(kStageManPtr); }

// The slot string GetPacPath gives for (id, n): the relocated stage.files row (the game reads the copy).
std::string Slot(uint32_t id, uint32_t n) {
    const uint32_t row = tables::Address("stage.files", id);
    if (row == 0) return "(no stage.files copy)";
    return GuestString(row + n * kSlotBytes, kSlotBytes);
}

// frame: each request of the stage file loader, once.
void OnFrame(scene::Frame&) {
    const uint32_t sm = StageMan();
    if (sm == 0 || !Memory::Contains(sm + 0x14, 4)) return;
    const uint32_t loader = Word(sm + 0x14);
    if (loader == 0 || !Memory::Contains(loader + 0xC, 4)) return;
    const uint32_t id = Word(loader + 4), next = Word(loader + 8), request = Word(loader + 0xC);
    if (next == 0 || request == 0) return;
    if (loader == g_lastLoader && id == g_lastId && next == g_lastSlot && request == g_lastRequest) return;
    g_lastLoader = loader;
    g_lastId = id;
    g_lastSlot = next;
    g_lastRequest = request;
    const std::string asked = Memory::Contains(request + 0xC, 0x40) ? GuestString(request + 0xC, 0x40) : std::string("?");
    Line("loader request: stage " + Hex(id) + " slot " + std::to_string(next - 1) + " \"" + asked + "\" (stage.files \"" +
         Slot(id, next - 1) + "\")");
}

uint32_t ParamWord(uint32_t offset) {
    uint32_t params = 0, v = 0;
    if (!Memory::TryRead32(battle::kBattleParamPtr, params) || params == 0 || !Memory::TryRead32(params + offset, v)) return 0;
    return v;
}

void Report(battle::Tick& tick) {
    const uint32_t sm = StageMan();
    const uint32_t param = ParamWord(0x10);
    const uint32_t id = sm ? Word(sm + 4) : 0xFFFFFFFFu;
    Line("fight frame " + std::to_string(g_fightFrames) + ": parameter +0x10 " + Hex(param) + ", StageMan +4 " + Hex(id) +
         " (StageMan " + Hex(sm) + ")");
    if (sm == 0) return;
    std::string record;
    for (uint32_t k = 0; k < 19; ++k) record += (k ? " " : "") + Hex(Word(sm + 0x1C + 4 * k));
    Line("StageMan +0x1C record: " + record);
    // Which vanilla records (the DOL's stage.hooks rows, not the copy) hold the same 18 slots.
    if (const tables::TableCopy* hooks = tables::FindCopy("stage.hooks"); hooks != nullptr) {
        std::string same;
        for (uint32_t r = 0; r < hooks->rows; ++r) {
            const uint32_t row = hooks->address + r * hooks->stride;
            bool equal = true;
            for (uint32_t k = 1; k < 19 && equal; ++k) equal = Word(row + 4 * k) == Word(sm + 0x1C + 4 * k);
            if (equal) same += (same.empty() ? "" : " ") + Hex(Word(row));
        }
        Line("slots equal the vanilla record of: " + (same.empty() ? std::string("none") : same));
    }
    std::string files;
    for (uint32_t n = 0; n < kFilesStride / kSlotBytes; ++n) files += (n ? ", " : "") + std::to_string(n) + " \"" + Slot(id, n) + "\"";
    Line("stage.files " + Hex(id) + ": " + files);
    // The light colour through the game's own getter, into scratch below the caller's frame.
    const uint32_t out = OpgaGuest::ScratchBelow(*tick.cpu, 0x10);
    Memory::Write32(out, 0xDEADBEEFu);
    OpgaGuest::Call(*tick.cpu, kGetStageLightColor, {out});
    char colour[64];
    std::snprintf(colour, sizeof(colour), "light colour: %u %u %u %u", Memory::Read8(out), Memory::Read8(out + 1),
                  Memory::Read8(out + 2), Memory::Read8(out + 3));
    Line(colour);
    // StageObjType::GetSideValue(4) (StageDrm::Load 800BB97C asks it): the switch of stage.side_cases for the id.
    Line("side value (type 4): " + Hex(OpgaGuest::Call(*tick.cpu, kGetSideValue, {4})));
    Line("hit stage: setup table " + Hex(Word(kHitStageSetupTable)) + ", face-hit callback " + Hex(Word(kHitStageFaceHit)));
    std::string flags;
    uint32_t tablesOfStage = 0;
    if (const tables::Words* words = tables::LinkedWords(); words != nullptr && id < 0x100) {
        for (uint32_t i = 0; i < words->flagTableCount; ++i) {
            const tables::FlagTable& table = words->flagTables[i];
            if (std::string(table.key) != "stage") continue;
            ++tablesOfStage;
            const uint32_t value = Memory::Read8(table.address + id);
            if (value != 0) flags += (flags.empty() ? "" : " ") + std::string(table.field) + "=" + std::to_string(value);
        }
    }
    Line("flags " + Hex(id) + " (" + std::to_string(tablesOfStage) + " stage flag tables): " + (flags.empty() ? "none" : flags));
}

// battle.tick: the fight anchor (as the test entry's), then the report at anchor + N.
void OnTick(battle::Tick& tick) {
    if (g_done) return;
    if (!g_fight) {
        if ((ParamWord(0x180) & 1u) == 0) return;
        g_fight = true;
    }
    if ((ParamWord(0x180) & 1u) != 0) ++g_fightFrames;
    if (g_fightFrames < g_frames) return;
    g_done = true;
    Report(tick);
}

// ---- Phase 5 step 4: OPGA_TEST_FIGHTER_PROBE=<frames>[,<frames>...] (the fighters' positions) ----
// Fighter i is the Chara *(0x803F7E18 + 4i) (test_entry.cpp); its HitContMan node is Chara +0x1F0, the node's body
// *(node +0x10), the body's world position +0x178 / +0x17C / +0x180 (Ghidra opga: HitBody::SnapToGround 8012E520;
// vault references/stage-collision "Hook slots 6-17").
constexpr uint32_t kFighterTable = 0x803F7E18;
std::vector<int64_t> g_fighterFrames;
size_t g_fighterNext = 0;
int64_t g_fighterFight = 0;
bool g_fighterAnchor = false;

std::string FighterPosition(uint32_t player) {
    const uint32_t chara = Word(kFighterTable + 4 * player);
    const uint32_t body = chara ? Word(chara + 0x1F0 + 0x10) : 0;
    if (body == 0 || !Memory::Contains(body + 0x178, 12)) return "P" + std::to_string(player + 1) + " none";
    char text[96];
    std::snprintf(text, sizeof(text), "P%u %.4f %.4f %.4f", player + 1, Memory::ReadFloat32(body + 0x178),
                  Memory::ReadFloat32(body + 0x17C), Memory::ReadFloat32(body + 0x180));
    return text;
}

void OnFighterTick(battle::Tick&) {
    if (g_fighterNext >= g_fighterFrames.size()) return;
    if (!g_fighterAnchor) {
        if ((ParamWord(0x180) & 1u) == 0) return;
        g_fighterAnchor = true;
    }
    if ((ParamWord(0x180) & 1u) != 0) ++g_fighterFight;
    while (g_fighterNext < g_fighterFrames.size() && g_fighterFight >= g_fighterFrames[g_fighterNext]) {
        Line("fighters at fight frame " + std::to_string(g_fighterFight) + ": " + FighterPosition(0) + ", " + FighterPosition(1));
        ++g_fighterNext;
    }
}

}  // namespace

void Arm() {
    // The owner only when a switch is set (without one nothing is registered).
    OwnerId owner;
    auto own = [&owner] {
        if (!owner.Valid()) owner = HookHub::RegisterOwner("runtime:stage-probe", Tier::Runtime);
        return owner;
    };
    if (const char* fighters = std::getenv("OPGA_TEST_FIGHTER_PROBE"); fighters != nullptr && *fighters != '\0') {
        for (const char* at = fighters; *at != '\0';) {
            char* end = nullptr;
            const long frames = std::strtol(at, &end, 0);
            if (end == at) break;
            if (frames > 0) g_fighterFrames.push_back(frames);
            at = *end == ',' ? end + 1 : end;
            if (*end != ',') break;
        }
        std::sort(g_fighterFrames.begin(), g_fighterFrames.end());
        if (!g_fighterFrames.empty()) {
            battle::tick.Subscribe(own(), &OnFighterTick);
            Line("armed: fighter positions at " + std::to_string(g_fighterFrames.size()) + " fight frame(s)");
        }
    }
    const char* probe = std::getenv("OPGA_TEST_STAGE_PROBE");
    if (probe == nullptr || *probe == '\0') return;
    char* end = nullptr;
    const long frames = std::strtol(probe, &end, 0);
    g_frames = (end != nullptr && *end == '\0' && frames > 0) ? frames : 180;
    scene::frame.Subscribe(own(), &OnFrame);
    battle::tick.Subscribe(own(), &OnTick);
    Line("armed: report at fight frame " + std::to_string(g_frames));
}

}  // namespace mods::stage_probe
