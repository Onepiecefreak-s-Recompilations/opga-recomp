// Character probe (mods/chara_probe.h; docs/test-entry.md, docs/mod-system-phase6.md I16): what the game holds for the
// fighters of a battle, for the phase 6 game checks. Tests only: without OPGA_TEST_CHARA_PROBE Arm subscribes nothing.
//
// Game facts (main.dol / Ghidra opga, read-only, 2027-01-01; vault references/character-ids "File names built from the
// character code", "Argument-borne id tests (phase 6 RQ1)"):
// - Fighter i is the Chara *(0x803F7E18 + 4i) (r13-0x7F88, stored by the Chara creation at 80023A30 before its first
//   update); +0xC character, +0x10 costume, +0x1C variant, +0x94 the four pack slot handles.
// - CharaLoad::RequestCharaPac 80040000(slots, letter, id, costume, flags) builds chara/%s%s%s_%s%dp_%s.pac
//   (0x802EDF80; code from GetCharaCode 80073784, n = GetModelVariant 80098678 + 1, n = 1 for letter b outside the
//   pack_b_per_costume ids and for letter c) and stores LibFile::ReadFileAsyncToHandle 8029AD24's request at slots +
//   4 letter (80040140); the request holds the path at +0xC (0x40 bytes), as the stage loader's does.
// - Chara::UpdateLoad asks letter 2 (c), 0 (a), then 1 (b) or 3 (d) for fighter +0x94.
// - GetCharaSoundIdOffset 800AD41C(id, variant) = u16 0x80302568[6 id + 2 variant] (tables: vanilla,
//   the game reads the copy).
// - GetCharaTableEntry 800AD438(id, variant) = 0x80302448[0xC id + 4 variant] (tables: vanilla), variant 0
//   when that word is -1 (the voice bank word).
#include "mods/chara_probe.h"

#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/costume_battle.h"
#include "mods/hook_hub.h"
#include "mods/points/ai.h"
#include "mods/points/battle.h"
#include "mods/points/fighter.h"
#include "mods/points/scene.h"
#include "mods/sites.h"
#include "mods/tables_layout.h"

#include <cstdint>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <string>

OPGA_SITE(game_CpuAI__Update)             // 800177A0
OPGA_SITE(game_CpuAI__SelectAttack)       // 80010390
OPGA_SITE(game_CpuAI__SelectChaseAttack)  // 80010F4C

namespace mods::chara_probe {

namespace {

namespace scene = ::mods::points::scene;
namespace battle = ::mods::points::battle;

constexpr uint32_t kFighterTable = 0x803F7E18;
constexpr uint32_t kSlots = 0x94;
constexpr uint32_t kGetCharaCode = 0x80073784;
constexpr uint32_t kGetModelVariant = 0x80098678;
constexpr uint32_t kGetSoundIdOffset = 0x800AD41C;
constexpr uint32_t kGetTableEntry = 0x800AD438;
constexpr uint32_t kGameOrder[4] = {2, 0, 1, 3};   // the order Chara::UpdateLoad asks for the slots (d shares slot 1)

int64_t g_frames = 0;
int64_t g_fightFrames = 0;
bool g_fight = false;
bool g_done = false;
uint32_t g_lastHandle[2][4] = {};
std::string g_lastPath[2][4];

void Line(const std::string& text) {
    std::fprintf(stderr, "[chara-probe] %s\n", text.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

uint32_t Word(uint32_t at) {
    uint32_t v = 0;
    return Memory::TryRead32(at, v) ? v : 0;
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

uint32_t Fighter(uint32_t player) { return Word(kFighterTable + 4 * player); }

// frame: each new pack slot handle of the two fighters, once, in the game's slot order.
void OnFrame(scene::Frame&) {
    for (uint32_t player = 0; player < 2; ++player) {
        const uint32_t chara = Fighter(player);
        if (chara == 0 || !Memory::Contains(chara + kSlots, 0x10)) continue;
        for (uint32_t slot : kGameOrder) {
            const uint32_t handle = Word(chara + kSlots + 4 * slot);
            if (handle == g_lastHandle[player][slot]) continue;
            g_lastHandle[player][slot] = handle;
            if (handle == 0 || !Memory::Contains(handle + 0xC, 0x40)) continue;
            const std::string path = GuestString(handle + 0xC, 0x40);
            if (path == g_lastPath[player][slot]) continue;
            g_lastPath[player][slot] = path;
            // The letter from the path: RequestCharaPac keeps letter d (3) in slot 1 (80040034).
            const size_t under = path.rfind('_');
            const std::string letter = under == std::string::npos || under + 1 >= path.size() ? "?" : path.substr(under + 1, 1);
            Line("pack request: P" + std::to_string(player + 1) + " slot " + std::to_string(slot) + " letter " + letter +
                 " id " + Hex(Word(chara + 0xC)) + " costume " +
                 Hex(Word(chara + 0x10)) + " \"" + path + "\"");
        }
    }
}

uint32_t ParamWord(uint32_t offset) {
    uint32_t params = 0, v = 0;
    if (!Memory::TryRead32(battle::kBattleParamPtr, params) || params == 0 || !Memory::TryRead32(params + offset, v)) return 0;
    return v;
}

// The id's row of a relocated table as hex bytes (words when the stride is a multiple of 4).
std::string Row(const char* name, uint32_t id) {
    const tables::TableCopy* table = tables::FindCopy(name);
    if (table == nullptr || id >= table->capacity) return "(no copy)";
    const uint32_t row = table->copy + id * table->stride;
    std::string text;
    if (table->stride % 4 == 0) {
        for (uint32_t o = 0; o < table->stride && o < 0x40; o += 4) text += (o ? " " : "") + Hex(Word(row + o));
    } else {
        char b[4];
        for (uint32_t o = 0; o < table->stride; ++o) {
            std::snprintf(b, sizeof(b), "%02X", Memory::Read8(row + o));
            text += b;
        }
    }
    return text;
}

// The vanilla ids whose DOL row (the table as main.dol loaded it) equals the copy's row of `id`.
std::string SameAs(const tables::TableCopy& table, uint32_t id) {
    if (id >= table.capacity) return "-";
    const uint32_t mine = table.copy + id * table.stride;
    std::string same;
    for (uint32_t r = 0; r < table.rows; ++r) {
        const uint32_t row = table.address + r * table.stride;
        bool equal = true;
        for (uint32_t o = 0; o < table.stride && equal; ++o) equal = Memory::Read8(row + o) == Memory::Read8(mine + o);
        if (equal) same += (same.empty() ? "" : "|") + Hex(r);
    }
    return same.empty() ? "none" : same;
}

void ReportFighter(battle::Tick& tick, uint32_t player) {
    const std::string who = "P" + std::to_string(player + 1);
    const uint32_t chara = Fighter(player);
    if (chara == 0 || !Memory::Contains(chara + 0x94, 4)) {
        Line(who + ": no fighter");
        return;
    }
    const uint32_t id = Word(chara + 0xC), costume = Word(chara + 0x10), variant = Word(chara + 0x1C);
    const uint32_t codeAt = OpgaGuest::Call(*tick.cpu, kGetCharaCode, {id});
    const uint32_t model = OpgaGuest::Call(*tick.cpu, kGetModelVariant, {id, costume});
    const uint32_t sound = OpgaGuest::Call(*tick.cpu, kGetSoundIdOffset, {id, variant}) & 0xFFFFu;
    const uint32_t entry = OpgaGuest::Call(*tick.cpu, kGetTableEntry, {id, variant});
    Line(who + ": +0xC " + Hex(id) + " +0x10 " + Hex(costume) + " +0x1C " + Hex(variant) + " code \"" + GuestString(codeAt, 4) +
         "\" model variant " + Hex(model) + " sound offset " + Hex(sound) + " table entry " + Hex(entry));
    // Phase 6 step 4: the part record the readers use (mods/costume_battle.h) and the head offset GetCharaHeadOffsetY
    // answers for the model variant (as DrawPlayerMarker asks, 80041428 / 80041434), both through the costume wraps.
    const std::optional<float> head = costume_battle::HeadOffset(*tick.cpu, id, model);
    char headText[32];
    std::snprintf(headText, sizeof(headText), "%g", head ? static_cast<double>(*head) : -1.0);
    Line(who + " costume " + Hex(costume) + ": part " + costume_battle::DescribeRecord(id, costume) + "; head offset " + headText);
    for (const char* name : {"character.code", "character.model_number", "character.special_hooks", "character.table_entry",
                             "character.sound_id_offset", "character.head_offset_y", "character.attributes"}) {
        Line(who + " row " + name + ": " + Row(name, id));
    }
    // Every relocated character table filled by id: which vanilla rows the id's row equals.
    std::string same;
    if (const tables::Layout* layout = tables::LinkedLayout(); layout != nullptr) {
        for (uint32_t i = 0; i < layout->count; ++i) {
            const tables::TableCopy& table = layout->tables[i];
            if (std::string(table.key) != "character" || table.fill != tables::Fill::Id) continue;
            same += (same.empty() ? "" : " ") + std::string(table.name).substr(10) + "=" + SameAs(table, id);
        }
    }
    Line(who + " rows equal vanilla: " + (same.empty() ? std::string("(no layout)") : same));
    std::string flags;
    uint32_t tablesOfKey = 0;
    if (const tables::Words* words = tables::LinkedWords(); words != nullptr && id < 0x100) {
        for (uint32_t i = 0; i < words->flagTableCount; ++i) {
            const tables::FlagTable& table = words->flagTables[i];
            if (std::string(table.key) != "character") continue;
            ++tablesOfKey;
            const uint32_t value = Memory::Read8(table.address + id);
            if (value != 0) flags += (flags.empty() ? "" : " ") + std::string(table.field) + "=" + std::to_string(value);
        }
    }
    Line(who + " flags " + Hex(id) + " (" + std::to_string(tablesOfKey) + " character flag tables): " + (flags.empty() ? "none" : flags));
}

// ---- phase 6 step 10: the AI (mods/points/ai.h) ----
// Runtime-tier handlers on CpuAI::Update 800177A0 (counted per player) and the two pickers CpuAI::SelectAttack 80010390
// / SelectChaseAttack 80010F4C (each pick logged as it returns 1: AI_MAN +8 fighter, +0x20 attack id, +0x34 step), over
// the ai.choose_command adapter when one is linked, and each change of the mode AI_MAN +0x192 across an update. At
// battle.ko the counts per player with the AI point's counters (mods::points::ai::CountersOf) and the mode. (A seed of
// rand, r13-0x7918 = 0x803F8488, set at the first AI update does not make two runs pick alike: the first pick of two
// such runs came at AI update 215 and 196, so the probe sets none.)

uint32_t g_aiUpdates[2] = {};
uint32_t g_aiPicks[2] = {};
uint32_t g_aiPickerCalls[2] = {};  // every SelectAttack / SelectChaseAttack call, numbered as it enters (P189)
uint32_t g_lastAi[2] = {};
int32_t g_lastMode[2] = {-1, -1};

uint32_t AiSlot(uint32_t ai) { return ai != 0 && Memory::Contains(ai, 0x1B0) ? (Word(ai + 4) & 1u) : 2u; }

void ProbeCpuUpdate(CpuContext* cpu) {
    const uint32_t ai = cpu->gpr[3];
    const uint32_t slot = AiSlot(ai);
    if (slot < 2) {
        ++g_aiUpdates[slot];
        g_lastAi[slot] = ai;
        if (g_lastMode[slot] < 0) g_lastMode[slot] = Memory::Read16(ai + 0x192);
    }
    HookHub::Next(site::game_CpuAI__Update)(cpu);
    if (slot < 2 && Memory::Contains(ai + 0x192, 2)) {
        const int32_t mode = Memory::Read16(ai + 0x192);
        if (mode != g_lastMode[slot]) {
            Line("ai mode: P" + std::to_string(slot + 1) + " " + Hex(static_cast<uint32_t>(g_lastMode[slot])) + " -> " +
                 Hex(static_cast<uint32_t>(mode)) + " at update " + std::to_string(g_aiUpdates[slot]));
            g_lastMode[slot] = mode;
        }
    }
}

void ProbePick(CpuContext* cpu, const Site& site, const char* what) {
    const uint32_t ai = cpu->gpr[3];
    const uint32_t slot = AiSlot(ai);
    const uint32_t call = slot < 2 ? ++g_aiPickerCalls[slot] : 0;
    HookHub::Next(site)(cpu);
    if (slot >= 2 || cpu->gpr[3] == 0) return;
    ++g_aiPicks[slot];
    Line("ai pick: P" + std::to_string(slot + 1) + " " + what + " fighter " + Hex(Word(ai + 8)) + " attack " +
         Hex(Memory::Read16(ai + 0x20)) + " step " + Hex(Word(ai + 0x34)) + " at update " + std::to_string(g_aiUpdates[slot]) +
         " call " + std::to_string(call));
}
void ProbeSelectAttack(CpuContext* cpu) { ProbePick(cpu, site::game_CpuAI__SelectAttack, "select_attack"); }
void ProbeSelectChaseAttack(CpuContext* cpu) { ProbePick(cpu, site::game_CpuAI__SelectChaseAttack, "select_chase_attack"); }

// Each ChooseTarget / ChooseTargetAndAttack call that returned 1 (mods::points::ai::SetTargetTrace), by its number.
void ProbeTarget(uint32_t player, uint32_t call, int32_t plan, int32_t handled) {
    if (player >= 2 || handled == 0) return;
    Line("ai target: P" + std::to_string(player + 1) + " call " + std::to_string(call) + " plan " + std::to_string(plan) +
         " returned 1");
}

void OnKo(battle::Ko&) {
    for (uint32_t player = 0; player < 2; ++player) {
        const ::mods::points::ai::Counters& c = ::mods::points::ai::CountersOf(player);
        const uint32_t ai = g_lastAi[player];
        const std::string mode = ai != 0 && Memory::Contains(ai + 0x190, 4) ? Hex(Memory::Read16(ai + 0x192)) : "-";
        Line("ai P" + std::to_string(player + 1) + ": updates " + std::to_string(g_aiUpdates[player]) + " picks " +
             std::to_string(g_aiPicks[player]) + " command answers " + std::to_string(c.commandAnswers) + " target calls " +
             std::to_string(c.targetCalls) + " target swaps " + std::to_string(c.targetSwaps) + " target handled " +
             std::to_string(c.targetHandled) + " mode answers " +
             std::to_string(c.modeAnswers) + " mode " + mode + " picker calls " + std::to_string(g_aiPickerCalls[player]));
    }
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
    Line("fight frame " + std::to_string(g_fightFrames));
    ReportFighter(tick, 0);
    ReportFighter(tick, 1);
}

}  // namespace

void Arm() {
    const char* probe = std::getenv("OPGA_TEST_CHARA_PROBE");
    if (probe == nullptr || *probe == '\0') return;
    char* end = nullptr;
    const long frames = std::strtol(probe, &end, 0);
    g_frames = (end != nullptr && *end == '\0' && frames > 0) ? frames : 180;
    const OwnerId owner = HookHub::RegisterOwner("runtime:chara-probe", Tier::Runtime);
    scene::frame.Subscribe(owner, &OnFrame);
    battle::tick.Subscribe(owner, &OnTick);
    ::mods::points::fighter::SetVoiceTrace(true);  // phase 6 step 9: the voice picks
    // Phase 6 step 10: the AI updates, picks and mode changes, the counts at battle.ko.
    battle::ko.Subscribe(owner, &OnKo);
    ::mods::points::ai::SetTargetTrace(&ProbeTarget);
    HookHub::AttachRuntime(site::game_CpuAI__Update, &ProbeCpuUpdate, "runtime:chara-probe cpu_update");
    HookHub::AttachRuntime(site::game_CpuAI__SelectAttack, &ProbeSelectAttack, "runtime:chara-probe select_attack");
    HookHub::AttachRuntime(site::game_CpuAI__SelectChaseAttack, &ProbeSelectChaseAttack,
                           "runtime:chara-probe select_chase_attack");
    Line("armed: report at fight frame " + std::to_string(g_frames));
}

}  // namespace mods::chara_probe
