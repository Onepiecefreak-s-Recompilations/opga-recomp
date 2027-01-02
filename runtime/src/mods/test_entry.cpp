// Direct test entry (mods/test_entry.h, docs/test-entry.md): OPGA_TEST_ENTER puts the game at the scene a check tests,
// OPGA_TEST_FORCE ends a battle through the game's own damage call. Tests only: without the switches Arm subscribes
// nothing.
//
// Game facts (Ghidra opga, read-only, 2027-01-01; vault entities/menu-framework, entities/grand-battle-menu,
// entities/battle-flow-and-hud, entities/adventure-captain-select):
// - PrjRoot::UpdateSceneManager 8006D934(rootWork, child, result, data), menu branch (child +0xA 0x40): `cmplwi r5,0xE`
//   at 8006E4B0, `bgt 8006EC88` (the epilogue: nothing queued). Case 6 (8006E7D0, also 9 and 10) calls
//   SetupMenuBattle 8007143C(rootWork +0x70, rootWork +0x8BC) and BuildBattleParam 80070BB0(rootWork, +0x70, sp+0xF8,
//   kind), writes ring entry (1, 0, sp+0xF8) and starts it at once (80071DCC at 8006E868; PrjScene::CreateBattle
//   80077510 copies the 0x170-byte block). It reads nothing of the child or the data. Case 0xC (8006E9BC) writes (3, 6,
//   0), the main menu, and reads and frees nothing either.
// - PrjRoot::OnSceneEnd 80072730 always calls StartNextScene 80071DCC after the router; StartNextScene takes the entry at
//   the read index (+4) when no scene runs (+0 == 0) and, for subs 8, 9, 0xC and 0xD, hands KSTopMenu the settings block
//   rootWork +0x8BC (SetBattleBlock). So an entry written at the write index (+8) with a router result above 0xE starts
//   next.
// - The settings block rootWork +0x8BC (0x104 bytes; PrjRoot::ReportBattleResult 80072138(3, 6, block) copies it there
//   at 80072658): +0 the menu result (SetupMenuBattle switches on it: 6 Versus), per side i at +4 + 0x64 i: +0
//   character, +4 costume, +8 support, +0xC CPU level (0 human), +0x14 handicap, +0x18 Luffy flag (1 when the
//   character is 0: SetSecretAttackValues 801CF758), +0x1C custom stats used (0: level 30, all fives), +0x28 15 rule
//   words; +0xCC rules valid, +0xD0 wins, +0xD4 time code (1 = 60, 2 = 99, 3 = none, 4 = 10, 5 = 30), +0xD8 items,
//   +0xDC gauge, +0xE4 stage id, +0xE8 stage mode (0 fixed, 2 random: PickStage 80071848 draws it).
// - KSCapSel (80192BEC(topWork), task class byte 0x42, work = task +0x14): state work +0x6C, input state 80191B80 calls
//   HandleInput 801915CC, which takes a latched A (work +0xC = 1, +0x10 = 0x8000) once the list (work +0x4CC) stopped
//   (+0x4FC and +0x51C zero) and work +0xAC is 0, and acts on the item value at work +0x58C + 0x2C * work[+0x53C]: 5 is
//   RESET (StateSetupList 801926C8 puts it at position 5) and runs the HasJoinedCrew loop 80191978-80191994.
// - Fighters *(0x803F7E18 + 4i), active when +0x38 & 5 == 5 (IsFighterActive 800975A0), CHARAPARAM at +0x1E8 (+0x120
//   max HP, +0x122 HP taken, s16). CharaParam::ChangeHp 80092F88(cp, s16 amount, flags, attack, fx) accepts attack 0
//   (the KO style falls to its default 7); BattleMain::CheckKnockout 800A2958 reads max - taken of every active fighter.
// - stage_select (phase 5 step 8, RQ8; Ghidra opga, read-only, 2027-01-01): the Versus character select (3, 8) is
//   KSCharSelect (Create 801C13B4, Task::Create 80258D90 class 0x46 at 801C13FC, work = task +0x14, 0x39F78 bytes), a
//   child of KSBattleMenu (class 0x41, li r4,0x41 at 801B04F4; menu work +0x82C / +0x830 / +0x834 = KSMenuObj child
//   slots 0-2, SetChildTask 801C4E74 stores obj +0xC + 4 slot; +0x830 is the character select). Its state word is work
//   +0x39F74; with the cursors made it idles in StateIdle 801BEC38 (set at 801BF388) while the cursor tasks (work +0xF0
//   + 4i, cursor work = task +0x14) take input: cursor state +0x108 = UpdateActiveGrid 801B8B18 (the grid; seen in the game), sub-state +0x18 = 0.
//   KSCharSelectCursor::HandleDecide 801B59AC ends a pick with cursor +0x18 = 5, +0x1C = 2 (costume) or 3 (support),
//   +8 = 1 (done), work +0xE8 + 1, and once max(work +0xE0, +0xE4) == +0xE8 it sets the state to StateMoveCursorsOut
//   801BF16C and cursor +0x108 = 0 (801B6038, 801B6AEC). The exit runs 801BF16C > 801BEF7C > 801BEE74 > 801BECBC (the
//   faces fade) > StateFinishAndExit 801BEC3C, which calls OnCharSelectDecided 801AE330(*(work +0x39F68) +0x824, the menu
//   task; bl at 801BECA4). 801AE330 suspends the select (SuspendForStageSelect 801C1218) and, for menu +0x7F4 = 0 or 2,
//   creates KSStageSelect 801CA8C8 (class 0x47 at 801CA908, 0x2314 bytes) as child 2 with the menu work as its settings
//   block (SetSettingsBlock 801CA8A4 at 801AE3C4). Nothing after it reads what the picks wrote except the block words
//   (+4 / +8 / +0xC, +0x68 / +0x6C / +0x70), which the entry's settings already hold. So the entry writes what
//   HandleDecide writes and the game runs its own exit; its anchor is the stage select's input state 801C9CCC
//   (menu.update, screen StageSelect). B on the stage select (801C9C24 > 801AE2C4 > ResumeSelections 801C063C) reopens
//   the last picker's support list, as after a real support pick.
#include "mods/test_entry.h"

#include "hle/opga/guest_call.h"
#include "hle/opga/pad_script.h"
#include "memory.h"
#include "mods/costumes.h"
#include "mods/hook_hub.h"
#include "mods/points/battle.h"
#include "mods/points/menu.h"
#include "mods/points/scene.h"
#include "mods/points/stage.h"
#include "mods/registry.h"
#include "mods/test_forces.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mods::test_entry {

namespace {

namespace scene = ::mods::points::scene;
namespace battle = ::mods::points::battle;
namespace menu = ::mods::points::menu;

constexpr uint32_t kMenuBranch = 0x40;
constexpr uint32_t kSettings = 0x8BC;          // rootWork +0x8BC: the Grand Battle menu's settings block
constexpr uint32_t kSettingsSize = 0x104;
constexpr uint32_t kResultVersus = 6;
constexpr uint32_t kResultTraining = 10;     // phase 5 step 10: router case 8006E7D0 as 6, SetupMenuBattle: series type 3
constexpr uint32_t kAdventureCopy = 0x9C0;     // ReportBattleResult case 10 falls into 0xB: the block at root +0x9C0 too
constexpr uint32_t kResultMainMenu = 0xC;      // router case 8006E9BC: (3, 6, 0)
constexpr uint32_t kResultNothing = 0xFF;      // above 0xE: the router queues nothing (bgt 8006EC88)
constexpr uint32_t kFighters = 0x803F7E18;
constexpr uint32_t kChangeHp = 0x80092F88;
constexpr uint32_t kTaskList = 0x80395948;     // *(...) +4: the first task; each task's next at +4 (Task::FindByPriority 802587C8)
constexpr uint32_t kCapSelClass = 0x42;
constexpr uint32_t kCapSelInput = 0x80191B80;
constexpr uint32_t kTopMenuClass = 0x40;
constexpr uint32_t kCharSelClass = 0x46;       // KSCharSelect (801C13FC)
constexpr uint32_t kCharSelSize = 0x39F78;
constexpr uint32_t kCharSelState = 0x39F74, kCharSelIdle = 0x801BEC38, kCharSelMoveCursorsOut = 0x801BF16C;
constexpr uint32_t kCharSelCursors = 0xF0, kCursorGrid = 0x801B8B18;  // KSCharSelectCursor::UpdateActiveGrid
constexpr uint32_t kStageSelItems = 0x1864, kStageSelIndex = 0x22C0;  // KSStageSelect work: 0x2C-byte items, list selected

enum class Target { None, Versus, FighterSelect, StageSelect, MainMenu, CaptainSelect, Training, Dump };

struct Entry {
    Target target = Target::None;
    std::map<std::string, int32_t> keys;
    std::map<std::string, std::string> texts;  // values that are no number: stage=<mod>:<name> (phase 5 H14)
    int32_t Key(const char* name, int32_t fallback) const {
        const auto it = keys.find(name);
        return it == keys.end() ? fallback : it->second;
    }
};

struct Force {
    bool esoteric = false;    // P192: esoteric:pN starts the side's Secret Attack instead of a knock-out
    int player = -1;          // ko: 0 or 1
    std::string condition;    // frames, p1hits, p2hits
    int64_t value = 0;
};

Entry g_entry;
std::vector<Force> g_forces;
bool g_entered = false;       // the entry was made
uint32_t g_root = 0;          // rootWork of the router call that made it
bool g_fight = false;         // the round is running (the fight anchor)
int64_t g_fightFrames = 0;
int64_t g_hits[2] = {0, 0};
int32_t g_koRound[2] = {-1, -1};
bool g_esotericDone[2] = {false, false};  // P192: esoteric:pN fires once a run
bool g_resetDecided = false;

void Line(const std::string& text) {
    std::fprintf(stderr, "[test-entry] %s\n", text.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

Entry ParseEntry(const char* text) {
    Entry e;
    const std::string all = text ? text : "";
    const size_t colon = all.find(':');
    const std::string name = all.substr(0, colon);
    if (name == "versus") e.target = Target::Versus;
    else if (name == "fighter_select") e.target = Target::FighterSelect;
    else if (name == "stage_select") e.target = Target::StageSelect;
    else if (name == "main_menu") e.target = Target::MainMenu;
    else if (name == "captain_select") e.target = Target::CaptainSelect;
    else if (name == "training") e.target = Target::Training;
    else if (name == "dump") e.target = Target::Dump;
    else if (!name.empty()) Line("unknown scene '" + name + "' in OPGA_TEST_ENTER (ignored)");
    if (colon == std::string::npos) return e;
    size_t pos = colon + 1;
    while (pos < all.size()) {
        size_t end = all.find(',', pos);
        if (end == std::string::npos) end = all.size();
        const std::string item = all.substr(pos, end - pos);
        pos = end + 1;
        const size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        const std::string value = item.substr(eq + 1);
        char* stop = nullptr;
        const long number = std::strtol(value.c_str(), &stop, 0);
        if (!value.empty() && stop != nullptr && *stop == '\0') {
            e.keys[item.substr(0, eq)] = static_cast<int32_t>(number);
        } else {
            e.keys[item.substr(0, eq)] = 0;
            e.texts[item.substr(0, eq)] = value;
        }
    }
    return e;
}

// A condition's value: the whole text is one integer (decimal, 0x hex or 0 octal, as strtoll with base 0). P224: text
// after the number ("60:120", "60x") is refused, not dropped, so a mistyped force never fires at the leading number.
std::optional<int64_t> ConditionValue(const std::string& text) {
    if (text.empty()) return std::nullopt;
    char* stop = nullptr;
    errno = 0;
    const long long v = std::strtoll(text.c_str(), &stop, 0);
    if (stop == text.c_str() || stop == nullptr || *stop != '\0' || errno == ERANGE) return std::nullopt;
    return static_cast<int64_t>(v);
}

std::vector<Force> ParseForces(const char* text) {
    std::vector<Force> forces;
    const std::string all = text ? text : "";
    size_t pos = 0;
    while (pos < all.size()) {
        size_t end = all.find(';', pos);
        if (end == std::string::npos) end = all.size();
        const std::string item = all.substr(pos, end - pos);
        pos = end + 1;
        if (item.empty()) continue;
        const size_t at = item.find('@');
        const size_t eq = at == std::string::npos ? std::string::npos : item.find('=', at);
        if (eq == std::string::npos) {
            Line("force: " + item + ": no @<condition>=<value> (ignored)");
            continue;
        }
        const std::string action = item.substr(0, at);
        const std::string condition = item.substr(at + 1, eq - at - 1);
        const std::string valueText = item.substr(eq + 1);
        const std::optional<int64_t> value = ConditionValue(valueText);
        if (!value) {
            Line("force: " + item + ": the condition value '" + valueText +
                 "' is not one whole number (text after the number is refused) (ignored)");
            continue;
        }
        Force f;
        if (action == "ko:p1") f.player = 0;
        else if (action == "ko:p2") f.player = 1;
        else if (action == "esoteric:p1" || action == "esoteric:p2") f.esoteric = true, f.player = action.back() - '1';
        // Phase 9 step 1 (mods/test_forces.h): status:, hit:, item_effect:, item:, pickup:, release:.
        else if (test_forces::Parse(action, condition, *value)) continue;
        else { Line("unknown action '" + action + "' in OPGA_TEST_FORCE (ignored)"); continue; }
        f.condition = condition;
        f.value = *value;
        if (f.condition != "frames" && f.condition != "p1hits" && f.condition != "p2hits") {
            Line("unknown condition '" + f.condition + "' in OPGA_TEST_FORCE (ignored)");
            continue;
        }
        forces.push_back(f);
    }
    return forces;
}

// Phase 6 step 1 (I16): p1=<mod>:<name> / p2=... (or vanilla:<code>) is a string id of the character registry, which
// mods::Boot built before the game started; a number stays the id as it is.
int32_t CharacterKey(const Entry& e, const char* key, int32_t fallback) {
    const auto text = e.texts.find(key);
    if (text == e.texts.end()) return e.Key(key, fallback);
    const registry::Entry* entry = registry::Live().Of(registry::Kind::Character).Find(text->second);
    if (entry == nullptr) {
        Line(std::string(key) + " '" + text->second + "' is no entry of the character registry; " + Hex(static_cast<uint32_t>(fallback)) + " used");
        return fallback;
    }
    Line(std::string(key) + " " + text->second + " = " + Hex(entry->id));
    return static_cast<int32_t>(entry->id);
}

// Phase 9 step 9 (docs/mod-system-phase9.md): p1support=<mod>:<name> / p2support=... (or vanilla:<code>) is a string id of
// the support registry; a number stays the id as it is.
int32_t SupportKey(const Entry& e, const char* key, int32_t fallback) {
    const auto text = e.texts.find(key);
    if (text == e.texts.end()) return e.Key(key, fallback);
    const registry::Entry* entry = registry::Live().Of(registry::Kind::Support).Find(text->second);
    if (entry == nullptr) {
        Line(std::string(key) + " '" + text->second + "' is no entry of the support registry; " + Hex(static_cast<uint32_t>(fallback)) + " used");
        return fallback;
    }
    Line(std::string(key) + " " + text->second + " = " + Hex(entry->id));
    return static_cast<int32_t>(entry->id);
}

// Phase 6 step 4 (I16): p1costume=<costume id> ("costume-add:sun-vest", "vanilla:luf/1") is a string id of the costume
// registry (mods/costumes.h) and gives the costume's index; it must be a costume of the side's fighter. A number is the
// index as before.
int32_t CostumeKey(const Entry& e, const char* key, int32_t fighter) {
    const auto text = e.texts.find(key);
    if (text == e.texts.end()) return e.Key(key, 0);
    const costumes::Costume* costume = costumes::Live().Find(text->second);
    if (costume == nullptr || static_cast<int32_t>(costume->fighter) != fighter) {
        Line(std::string(key) + " '" + text->second + "' is no costume of fighter " + Hex(static_cast<uint32_t>(fighter)) +
             "; costume 0 used");
        return 0;
    }
    Line(std::string(key) + " " + text->second + " = index " + std::to_string(costume->index) + ", model number " +
         std::to_string(costume->ModelNumber()));
    return static_cast<int32_t>(costume->index);
}

// The side's +0x18 as KSTopMenu::SetSecretAttackValues 801CF758 leaves it without the hidden L: 1 (Gum Gum Cannon) for
// a fighter with the gum_gum_storm flag (Luffy, or one based on him: tables.toml phase 6 step 1), else 0.
uint32_t StormWord(int32_t id) {
    if (id >= 0 && id < 0x18) return id == 0 ? 1u : 0u;
    const registry::Entry* entry = registry::Live().Of(registry::Kind::Character).FindId(static_cast<uint32_t>(id));
    return entry != nullptr && entry->Flag("gum_gum_storm") != 0 ? 1u : 0u;
}

// The Versus settings block as the Grand Battle menu leaves it at root +0x8BC (the defaults of InitBattleSettings
// 80075108, the route's picks, then KSBattleMenu's destructor 801ADA80).
void WriteVersusSettings(uint32_t root, const Entry& e) {
    const uint32_t s = root + kSettings;
    for (uint32_t o = 0; o < kSettingsSize; o += 4) Memory::Write32(s + o, 0);
    Memory::Write32(s + 0x0, kResultVersus);
    const int32_t chars[2] = {CharacterKey(e, "p1", 0), CharacterKey(e, "p2", 9)};
    const int32_t cpus[2] = {e.Key("p1cpu", 0), e.Key("p2cpu", 1)};
    const int32_t supports[2] = {SupportKey(e, "p1support", 0), SupportKey(e, "p2support", 0x12)};
    const int32_t costumes[2] = {CostumeKey(e, "p1costume", chars[0]), CostumeKey(e, "p2costume", chars[1])};
    for (uint32_t i = 0; i < 2; ++i) {
        const uint32_t side = s + 4 + 0x64 * i;
        Memory::Write32(side + 0x00, static_cast<uint32_t>(chars[i]));
        Memory::Write32(side + 0x04, static_cast<uint32_t>(costumes[i]));
        Memory::Write32(side + 0x08, static_cast<uint32_t>(supports[i]));
        Memory::Write32(side + 0x0C, static_cast<uint32_t>(cpus[i]));
        Memory::Write32(side + 0x18, StormWord(chars[i]));  // SetSecretAttackValues 801CF758
    }
    int32_t timeCode = 1;
    switch (e.Key("time", 60)) {
    case 60: timeCode = 1; break;
    case 99: timeCode = 2; break;
    case 0: timeCode = 3; break;
    case 10: timeCode = 4; break;
    case 30: timeCode = 5; break;
    default: Line("time must be 60, 99, 0, 10 or 30; 60 used"); break;
    }
    const bool fixedStage = e.keys.count("stage") != 0;
    int32_t stage = e.Key("stage", 0);
    // Phase 5 H14: stage=<mod>:<name> (or vanilla:<code>) is a string id of the stage registry (mods/registry.h), which
    // mods::Boot built before the game started.
    if (const auto text = e.texts.find("stage"); text != e.texts.end()) {
        const registry::Entry* entry = registry::Live().Of(registry::Kind::Stage).Find(text->second);
        if (entry != nullptr) {
            stage = static_cast<int32_t>(entry->id);
            Line("stage " + text->second + " = " + Hex(entry->id));
        } else {
            Line("stage '" + text->second + "' is no entry of the stage registry; stage 0 used");
        }
    }
    Memory::Write32(s + 0xCC, 1);
    Memory::Write32(s + 0xD0, static_cast<uint32_t>(e.Key("wins", 1)));
    Memory::Write32(s + 0xD4, static_cast<uint32_t>(timeCode));
    Memory::Write32(s + 0xD8, static_cast<uint32_t>(e.Key("items", 0)));
    Memory::Write32(s + 0xDC, static_cast<uint32_t>(e.Key("gauge", 1)));
    Memory::Write32(s + 0xE4, static_cast<uint32_t>(stage));
    Memory::Write32(s + 0xE8, static_cast<uint32_t>(e.Key("stage_mode", fixedStage ? 0 : 2)));
}

// Phase 5 step 10 (H13, H14): the Training block as KSBattleMenu::ApplyExitSettings 801ADA80 leaves it for request 10
// (801ADE90-801ADEBC: +0xCC = 1, +0xD4 = 3 no time limit, +0xD0 = 1 win, +0x74 = 1 the CPU's level, +0xE4 = 0xC, +0xE8 =
// 0; the menu work's +0 is the request), with the stage training.stage answers (mods/points/stage.h TrainingStage) and
// copied to root +0x8BC and +0x9C0 as ReportBattleResult(3, 10, block) 80072138 does (0x104 bytes of it here).
void WriteTrainingSettings(uint32_t root, const Entry& e) {
    Entry versus = e;
    versus.keys.erase("stage");
    versus.texts.erase("stage");
    WriteVersusSettings(root, versus);
    const uint32_t s = root + kSettings;
    Memory::Write32(s + 0x0, kResultTraining);
    Memory::Write32(s + 0xCC, 1);
    Memory::Write32(s + 0xD0, 1);
    Memory::Write32(s + 0xD4, 3);
    Memory::Write32(s + 0x74, static_cast<uint32_t>(e.Key("p2cpu", 1)));
    const uint32_t stage = ::mods::points::stage::TrainingStage(0xC);
    Memory::Write32(s + 0xE4, stage);
    Memory::Write32(s + 0xE8, 0);
    for (uint32_t o = 0; o < kSettingsSize; o += 4) Memory::Write32(root + kAdventureCopy + o, Memory::Read32(s + o));
    if (stage != 0xC) Line("training: training.stage = " + Hex(stage));
}

std::string SettingsText(uint32_t root) {
    std::string text;
    for (uint32_t o = 0; o < kSettingsSize; o += 4) {
        const uint32_t v = Memory::Read32(root + kSettings + o);
        if (v != 0) text += " +" + Hex(o) + "=" + Hex(v);
    }
    return text.empty() ? " (all zero)" : text;
}

// P196 (Ghidra opga, read-only, 2027-01-01): a fixed stage (+0xE8 = 0) the stage select does not list. BuildStageList
// 801C95CC writes each cell's stage id to item +0 (work +0x1864 + 0x2C i) only when the better of the two records
// (GetStageState 801936BC, which asks PrjRecord::GetStageState 800758FC of both) gives state 0 or 1; a locked stage's cell
// holds -1. StateSetupCursor 801C9FE4 then looks the fixed stage up (801C4BEC, -1 when no item has it) and stores the
// result at work +0x22C0 unchecked (801CA0A0). The first reader of item -1 (work +0x1838, a float: 0x40A2E199 was seen)
// is StateWaitFirstCursor 801C9E4C, when the cursor first arrives, before any A: it hands it to 801936BC as a stage id at
// 801C9F88 (the dump's saved LR 801C9F8C; StateInput 801C9CCC's call at 801C9E08 has the same body) and 800758FC reads
// record +0x1548 + 4 id, unmapped. The game's own route should not get there (inferred: its fixed stage is the one last picked on this stage select), but a fresh
// save locks stage 0xA (InitDefaults 80076610: mask 0xBE666 over the 20 stages, state 2 for 1, 2, 5, 6, 9, 0xA, 0xD-0x11,
// 0x13). So the entry asks 801936BC as the stage select will (the records are the ones the autoload scene, the first
// menu scene, whose end the entry turns, loaded or made) and, for a stage it would not list, starts the stage select on
// RANDOM (stage mode 2), as the runtime's stage pages do for an extended one. The current record word
// (r13-0x77B0, 0x803F85F0), which 801936BC leaves on record 0, is put back.
constexpr uint32_t kStageStateQuery = 0x801936BC;
constexpr uint32_t kCurrentRecord = 0x803F85F0;
constexpr uint32_t kVanillaStages = 0x14;

void RefuseUnlistedStage(CpuContext& cpu, uint32_t root, const char* name) {
    const uint32_t s = root + kSettings;
    const uint32_t stage = Memory::Read32(s + 0xE4);
    if (Memory::Read32(s + 0xE8) != 0 || stage >= kVanillaStages) return;  // extended ids: mods/stage_pages.cpp
    const uint32_t current = Memory::Read32(kCurrentRecord);
    const uint32_t state = OpgaGuest::Call(cpu, kStageStateQuery, {stage});
    Memory::Write32(kCurrentRecord, current);
    if (state <= 1) return;
    Memory::Write32(s + 0xE8, 2);
    Line(std::string(name) + ": stage " + Hex(stage) + " has state " + std::to_string(state) +
         " on this save (the stage select lists no cell for it); stage mode 2, the cursor starts on RANDOM");
}

// Appends {type, sub, 0} to the root's ring at the write index (the way the router's cases do).
void QueueScene(uint32_t root, uint32_t type, uint32_t sub) {
    const uint32_t write = Memory::Read32(root + 8) & 7u;
    const uint32_t entry = root + 0xC + write * 12u;
    Memory::Write32(entry, type);
    Memory::Write32(entry + 4, sub);
    Memory::Write32(entry + 8, 0);
    Memory::Write32(root + 8, (write + 1) & 7u);
}

// scene.result (before): the first menu scene's end is turned into the entry.
void BeforeResult(scene::Result& end) {
    if (end.branch != kMenuBranch) return;
    if (g_entry.target == Target::Dump) {
        if (end.result >= 6 && end.result <= 10) Line("dump: result " + std::to_string(end.result) + " settings" + SettingsText(end.root));
        return;
    }
    if (g_entered) {
        // stage_select and fighter_select: the battle the stage select started (the Grand Battle menu's destructor
        // 801ADA80 reported result 6 with the block the stage select wrote: +0xE4 stage, +0xE8 mode).
        if ((g_entry.target == Target::StageSelect || g_entry.target == Target::FighterSelect) && end.root == g_root &&
            end.result == kResultVersus) {
            Line(std::string(g_entry.target == Target::FighterSelect ? "fighter_select" : "stage_select") + ": result 6, stage " +
                 Hex(Memory::Read32(end.root + kSettings + 0xE4)) + " mode " +
                 std::to_string(Memory::Read32(end.root + kSettings + 0xE8)) + ", settings" + SettingsText(end.root));
        }
        return;
    }
    g_entered = true;
    g_root = end.root;
    const uint32_t was = end.result;
    switch (g_entry.target) {
    case Target::Versus:
        WriteVersusSettings(end.root, g_entry);
        end.result = kResultVersus;
        Line("versus: result " + std::to_string(was) + " -> 6, settings" + SettingsText(end.root));
        break;
    case Target::Training:
        WriteTrainingSettings(end.root, g_entry);
        end.result = kResultTraining;
        Line("training: result " + std::to_string(was) + " -> 10, settings" + SettingsText(end.root));
        break;
    case Target::FighterSelect:
    case Target::StageSelect:
        WriteVersusSettings(end.root, g_entry);
        RefuseUnlistedStage(*end.cpu, end.root, g_entry.target == Target::FighterSelect ? "fighter_select" : "stage_select");
        QueueScene(end.root, 3, 8);
        end.result = kResultNothing;
        Line(std::string(g_entry.target == Target::FighterSelect ? "fighter_select" : "stage_select") + ": result " +
             std::to_string(was) + " -> (3, 8), settings" + SettingsText(end.root));
        break;
    case Target::MainMenu:
    case Target::CaptainSelect:
        end.result = kResultMainMenu;
        Line(std::string(g_entry.target == Target::MainMenu ? "main_menu" : "captain_select") + ": result " +
             std::to_string(was) + " -> 0xC (3, 6)");
        break;
    default: break;
    }
}

// scene.change: a menu entry's scene has started (the anchor of fighter_select and main_menu).
void OnChange(scene::Result& c) {
    static bool done = false;
    if (!g_entered || done || c.root != g_root) return;
    if (g_entry.target != Target::FighterSelect && g_entry.target != Target::MainMenu &&
        g_entry.target != Target::StageSelect) {
        return;
    }
    done = true;
    Line("scene (" + std::to_string(c.to.type) + ", " + Hex(c.to.sub) + ") queued");
    if (g_entry.target != Target::StageSelect) OpgaPad::SetScriptAnchor();  // stage_select: at the stage select's input
}

uint32_t FindTask(uint32_t cls) {
    uint32_t head = 0, t = 0;
    if (!Memory::TryRead32(kTaskList, head) || head == 0 || !Memory::TryRead32(head + 4, t)) return 0;
    for (int n = 0; t != 0 && n < 4096; ++n) {
        if (!Memory::Contains(t, 0x18)) return 0;
        if (Memory::Read8(t + 0xA) == cls) return t;
        t = Memory::Read32(t + 4);
    }
    return 0;
}

// frame: the captain select's anchor (the top menu takes input on the main menu) and the RESET decide.
void OnFrame(scene::Frame&) {
    if (!g_entered || g_entry.target != Target::CaptainSelect) return;
    static bool anchored = false;
    if (!anchored) {
        // KSTopMenu (class 0x40) in mode 6 (+0x50E8) with input allowed (+8) and its main list (+0x4F68) stopped.
        const uint32_t top = FindTask(kTopMenuClass);
        const uint32_t work = top ? Memory::Read32(top + 0x14) : 0;
        if (work && Memory::Contains(work, 0x5320) && Memory::Read32(work + 0x50E8) == 6 && Memory::Read32(work + 8) != 0 &&
            Memory::Read32(work + 0x4F68 + 0x30) == 0 && Memory::Read32(work + 0x4F68 + 0x50) == 0) {
            anchored = true;
            Line("captain_select: the main menu takes input (top menu work " + Hex(work) + ")");
            OpgaPad::SetScriptAnchor();
        }
        return;
    }
    if (g_resetDecided || g_entry.Key("reset", 0) == 0) return;
    const uint32_t task = FindTask(kCapSelClass);
    const uint32_t work = task ? Memory::Read32(task + 0x14) : 0;
    if (!work || !Memory::Contains(work, 0x2AC8)) return;
    if (Memory::Read32(work + 0x6C) != kCapSelInput || Memory::Read32(work + 0xAC) != 0 || Memory::Read32(work + 0x4FC) != 0 ||
        Memory::Read32(work + 0x51C) != 0 || Memory::Read32(work + 0x58C + 0x2C * 5) != 5) {
        return;
    }
    g_resetDecided = true;
    Memory::Write32(work + 0x53C, 5);
    Memory::Write32(work + 0x10, 0x8000);
    Memory::Write32(work + 0xC, 1);
    Line("captain_select: decide on RESET (KSCapSel work " + Hex(work) + ", item 5 value 5)");
}

// frame (stage_select): once the character select has idled with its cursors on the grid for kSettle frame points, the
// entry ends the picks the way HandleDecide 801B59AC does (see the facts at the top) and the game runs its own exit
// into OnCharSelectDecided 801AE330 and the stage select.
void OnStageSelectFrame(scene::Frame&) {
    static int settled = 0;
    static bool decided = false;
    constexpr int kSettle = 30;
    if (!g_entered || decided) return;
    const uint32_t task = FindTask(kCharSelClass);
    const uint32_t work = task ? Memory::Read32(task + 0x14) : 0;
    if (!work || !Memory::Contains(work, kCharSelSize) || Memory::Read32(work + kCharSelState) != kCharSelIdle) {
        settled = 0;
        return;
    }
    const uint32_t first = Memory::Read32(work + kCharSelCursors);
    const uint32_t cursor = first ? Memory::Read32(first + 0x14) : 0;
    if (!cursor || !Memory::Contains(cursor, 0x110) || Memory::Read32(cursor + 0x108) != kCursorGrid ||
        Memory::Read32(cursor + 0x18) != 0) {
        settled = 0;
        return;
    }
    if (++settled < kSettle) return;
    decided = true;
    const uint32_t pickers =
        std::max<uint32_t>(1, std::min<uint32_t>(4, std::max(Memory::Read32(work + 0xE0), Memory::Read32(work + 0xE4))));
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t t = Memory::Read32(work + kCharSelCursors + 4 * i);
        const uint32_t c = t ? Memory::Read32(t + 0x14) : 0;
        if (!c || !Memory::Contains(c, 0x110)) continue;
        Memory::Write32(c + 0x18, 5);    // the pick is done
        Memory::Write32(c + 0x1C, 3);    // at the support step (ResumeFromTask 801B8CC4 reopens it after B)
        Memory::Write32(c + 0x08, 1);    // done
        Memory::Write32(c + 0x108, 0);   // no cursor state
    }
    Memory::Write32(work + 0xE8, pickers);
    Memory::Write32(work + kCharSelState, kCharSelMoveCursorsOut);
    Line("stage_select: the character select decides (KSCharSelect work " + Hex(work) + ", " + std::to_string(pickers) +
         " pick(s)): StateMoveCursorsOut 801BF16C");
}

// menu.update on KSStageSelect::StateInput 801C9CCC (r3 = work): the stage select takes input (the anchor).
void OnStageSelectInput(menu::Update& u) {
    static bool anchored = false;
    if (anchored || u.screen != menu::Screen::StageSelect || !g_entered || u.work == 0) return;
    anchored = true;
    const int32_t index = static_cast<int32_t>(Memory::Read32(u.work + kStageSelIndex));
    const uint32_t value =
        index >= 0 && index < 22 ? Memory::Read32(u.work + kStageSelItems + 0x2C * static_cast<uint32_t>(index)) : 0xFFFFFFFFu;
    std::string values;
    for (uint32_t i = 0; i < 22; ++i) {
        const int32_t v = static_cast<int32_t>(Memory::Read32(u.work + kStageSelItems + 0x2C * i));
        values += (i ? " " : "") + (v < 0 ? std::string("-1") : Hex(static_cast<uint32_t>(v))) + "/" +
                  std::to_string(Memory::Read32(u.work + kStageSelItems + 0x2C * i + 8));
    }
    Line("stage_select: the stage select takes input (work " + Hex(u.work) + ", cursor item " + std::to_string(index) +
         " value " + Hex(value) + "); items " + values);
    OpgaPad::SetScriptAnchor();
}

uint32_t ParamWord(uint32_t offset) {
    uint32_t params = 0, v = 0;
    if (!Memory::TryRead32(battle::kBattleParamPtr, params) || params == 0 || !Memory::TryRead32(params + offset, v)) return 0;
    return v;
}

// StageMan *(0x803F85B0) +4: the stage the battle runs (phase 5 step 10: the round draw changes it, label 8).
uint32_t StageManStage() {
    uint32_t man = 0, v = 0;
    if (!Memory::TryRead32(0x803F85B0u, man) || man == 0 || !Memory::TryRead32(man + 4, v)) return 0xFFFFFFFFu;
    return v;
}

// P192: esoteric:pN@<condition>=<n> starts the side's Secret Attack as a landed Secret hit does (CharaDamage::OnAttackContact
// 8003DA7C at 8003E0D8-8003E110, CharaItem OnAttackHit 8008B9FC at 8008BE10-8008BE48: HasSkillCharges 800928E0(cp, 3),
// the two HitContMan::ReleaseGrab 80052810 calls, Battle::StartSecretAttack 8004D1F8(fighter +8)). The side's gauge is
// filled first (CharaParam::AddSkillCharges 800928F8(cp, 3): +0x12A, capped by the side's stat); no grab is held, so the
// release calls are left out. StartSecretAttack runs only with the battle work *(0x803F8590) +0x3D4 (the
// EsotericDataload object, CreateSubsystems 80050088) set, battle flag 1 and none of 0x100, 8, 4, 0x10; it sets flag 0x10
// and the sequence state +0x404 to 1 (attacker at +0x400), and Battle::UpdateSecretAttackSequence 8004C834 plays the scene.
constexpr uint32_t kBattleWork = 0x803F8590;
constexpr uint32_t kAddSkillCharges = 0x800928F8, kStartSecretAttack = 0x8004D1F8;

void ForceSecretAttack(const CpuContext& cpu, const Force& f, int64_t now, uint32_t fighter, uint32_t cp) {
    g_esotericDone[f.player] = true;
    const uint32_t work = Memory::Read32(kBattleWork);
    const uint32_t player = Memory::Read32(fighter + 8);
    const uint16_t before = Memory::Read16(cp + 0x12A);
    OpgaGuest::Call(cpu, kAddSkillCharges, {cp, 3});
    const uint16_t charges = Memory::Read16(cp + 0x12A);
    const uint32_t state = work ? Memory::Read32(work + 0x404) : 0xFFFFFFFFu;
    OpgaGuest::Call(cpu, kStartSecretAttack, {player});
    Line("force: esoteric P" + std::to_string(f.player + 1) + " (" + f.condition + " " + std::to_string(now) + ", fight frame " +
         std::to_string(g_fightFrames) + "): skill charges " + std::to_string(before) + " -> " + std::to_string(charges) +
         "; StartSecretAttack(" + std::to_string(player) + "): dataload " + Hex(work ? Memory::Read32(work + 0x3D4) : 0) +
         ", flags " + Hex(ParamWord(0x180)) + ", state " + Hex(state) + " -> " + Hex(work ? Memory::Read32(work + 0x404) : 0) +
         ", attacker " + Hex(work ? Memory::Read32(work + 0x400) : 0));
}

// battle.tick: the fight anchor, then the forced knock-outs.
void OnTick(battle::Tick& tick) {
    if (!g_fight) {
        if ((ParamWord(0x180) & 1u) == 0) return;
        g_fight = true;
        Line("versus: the round is running");
        if (g_entry.target == Target::Training) {
            // The battle parameter words of a Training battle (vault entities/battle-flow-and-hud): +4 type (0), +0x10
            // stage, +0x18 wins, +0x54 time limit, +0x7C / +0x80 P1 / P2 controlled by (0 human, else the CPU level),
            // +0x180 flags (0x8000000 no time limit, 0x20000000 / 0x40000000 health and gauge refilled).
            Line("training: type " + Hex(ParamWord(4)) + " stage " + Hex(ParamWord(0x10)) + " wins " + Hex(ParamWord(0x18)) +
                 " time " + Hex(ParamWord(0x54)) + " p1 " + Hex(ParamWord(0x7C)) + " p2 " + Hex(ParamWord(0x80)) + " flags " + Hex(ParamWord(0x180)));
        }
        OpgaPad::SetScriptAnchor();
    }
    if ((ParamWord(0x180) & 1u) != 0) ++g_fightFrames;
    const int32_t round = static_cast<int32_t>(ParamWord(0x17C));
    // Phase 9 step 1: the forced statuses, item effects and items of this tick act before its knock-outs.
    if (test_forces::Any()) test_forces::Tick(*tick.cpu, {g_fightFrames, {g_hits[0], g_hits[1]}, round});
    for (const Force& f : g_forces) {
        if (f.esoteric ? g_esotericDone[f.player] : g_koRound[f.player] == round) continue;
        const int64_t now = f.condition == "frames" ? g_fightFrames : g_hits[f.condition == "p1hits" ? 0 : 1];
        if (now < f.value) continue;
        const uint32_t fighter = Memory::Read32(kFighters + 4u * static_cast<uint32_t>(f.player));
        if (!fighter || (Memory::Read32(fighter + 0x38) & 5u) != 5u) continue;
        const uint32_t cp = Memory::Read32(fighter + 0x1E8);
        if (!cp || !Memory::Contains(cp + 0x120, 4)) continue;
        if (f.esoteric) {
            ForceSecretAttack(*tick.cpu, f, now, fighter, cp);
            break;
        }
        const int16_t maxHp = static_cast<int16_t>(Memory::Read16(cp + 0x120));
        const int16_t taken = static_cast<int16_t>(Memory::Read16(cp + 0x122));
        g_koRound[f.player] = round;
        OpgaGuest::Call(*tick.cpu, kChangeHp, {cp, static_cast<uint32_t>(-static_cast<int32_t>(maxHp)), 0, 0, 0});
        const int16_t after = static_cast<int16_t>(Memory::Read16(cp + 0x122));
        Line("force: ko P" + std::to_string(f.player + 1) + " (" + f.condition + " " + std::to_string(now) + ", fight frame " +
             std::to_string(g_fightFrames) + ", round " + std::to_string(round) + "): hp taken " + std::to_string(taken) +
             " -> " + std::to_string(after) + " of " + std::to_string(maxHp) + "; stage " + Hex(ParamWord(0x10)) + " StageMan " +
             Hex(StageManStage()));
        break;
    }
}

}  // namespace

void Arm() {
    const char* enter = std::getenv("OPGA_TEST_ENTER");
    const char* force = std::getenv("OPGA_TEST_FORCE");
    if ((enter == nullptr || *enter == '\0') && (force == nullptr || *force == '\0')) return;
    g_entry = ParseEntry(enter);
    g_forces = ParseForces(force);
    const OwnerId owner = HookHub::RegisterOwner("runtime:test-entry", Tier::Runtime);
    if (g_entry.target != Target::None) {
        scene::result.Subscribe(owner, &BeforeResult, nullptr);
        scene::change.Subscribe(owner, &OnChange);
    }
    if (g_entry.target == Target::CaptainSelect) scene::frame.Subscribe(owner, &OnFrame);
    if (g_entry.target == Target::StageSelect) {
        scene::frame.Subscribe(owner, &OnStageSelectFrame);
        menu::update.Subscribe(owner, &OnStageSelectInput);
    }
    if (g_entry.target == Target::Versus || g_entry.target == Target::Training || !g_forces.empty() || test_forces::Any()) {
        battle::tick.Subscribe(owner, &OnTick);
        battle::damage.Subscribe(owner, nullptr, [](battle::Damage& d) {
            if (d.cp == 0 || !Memory::Contains(d.cp + 0x132, 2) || d.vanilla >= 0) return;
            const uint32_t player = Memory::Read16(d.cp + 0x132);
            if (player < 2 && g_fight) ++g_hits[player];
        });
    }
    Line(std::string("armed: OPGA_TEST_ENTER=") + (enter ? enter : "") + " OPGA_TEST_FORCE=" + (force ? force : ""));
}

}  // namespace mods::test_entry
