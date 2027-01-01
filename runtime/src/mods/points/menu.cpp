// Group menu (mods/points/menu.h): the entry lists of the main menu and the Grand Battle menu (menu.top,
// menu.grand_battle), the top menu's mode and auto-save test, the texture lookup, the battle pause menu's item list,
// input and selectors, and menu.update on the per-frame process of each screen (the sea map's is in group adventure,
// which fires adventure.map.idle first). The script bindings of menu.top, menu.grand_battle and menu.top.mode (phase 3
// step 7), and of menu.pause with its scripted items (phase 3 step 9).
#include "mods/points/menu.h"

#include "memory.h"
#include "mods/menu_entries.h"
#include "mods/points/guest.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"
#include "mods/tables_layout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

OPGA_SITE(game_KSTopMenu__SetupMainMenuItems)     // 801CCD48
OPGA_SITE(game_KSTopMenu__StateBuildMainMenu)     // 801D37B4
OPGA_SITE(game_KSTopMenu__StateSlideInMainMenu)   // 801D38F8
OPGA_SITE(game_KSBattleMenu__RefreshGameStates)   // 801B0234
OPGA_SITE(game_KSBattleMenu__Resume)              // 801B03BC
OPGA_SITE(game_KSBattleMenu__Init)                // 801B04B4
OPGA_SITE(game_KSBattleMenu__ShowHelpText)        // 801B171C
OPGA_SITE(game_KSTopMenu__Create)                 // 801CF608
OPGA_SITE(game_KSTopMenu__DispatchMode)           // 801CEC28
OPGA_SITE(game_KSTopMenu__StateAutoSave)          // 801CE744
OPGA_SITE(game_TexMan__Get)                       // 802CC200
OPGA_SITE(game_PauseMenu__BuildItemList)          // 8015F70C
OPGA_SITE(game_PauseMenu__Update)                 // 8015FBA8
OPGA_SITE(game_PauseMenuSelect__Update)           // 8015EA5C
OPGA_SITE(game_KSMenuCursor__HandleInput)         // 801C19DC
OPGA_SITE(game_KSMenuCursor__ListHandleInput)     // 801C320C
OPGA_SITE(game_KSCharSelectCursor__Update)        // 801B8FD4
OPGA_SITE(game_KSStageSelect__StateInput)         // 801C9CCC
OPGA_SITE(game_KSStageSelect__BuildStageList)     // 801C95CC
OPGA_SITE(game_KSCharSelect__BuildCellList)       // 801BD518
OPGA_SITE(game_KSCharSelect__StatePlaceCells)     // 801BF874
OPGA_SITE(game_KSCharSelectCursor__UpdateRandomPick) // 801B7850
OPGA_SITE(game_KSCharSelect__StateRandomFillCpu)   // 801BE6BC
OPGA_SITE(game_KSAdvPartySel__StateSelectFighter) // 80180EC0
OPGA_SITE(game_PauseMenu__UpdateItemLayout)       // 8016046C
OPGA_SITE(game_KSAdvWorldMap__StateSelectPoint)   // 80176F10
OPGA_SITE(game_KSNameInput__Update)               // 8016F96C
OPGA_SITE(game_Treasure__Update)                  // 801DB1F8
OPGA_SITE(game_TreasureCharData__Update)          // 801ED520
OPGA_SITE(game_TreasureCharMenu__Update)          // 801EF530
OPGA_SITE(game_TreasureScrollMenu__Update)        // 801DD12C
OPGA_SITE(game_TreasureGallery__Update)           // 801DF088
OPGA_SITE(game_Card__Update)                      // 801EB908
OPGA_SITE(game_ArenaWindow__Update)               // 801DA1EC
OPGA_SITE(game_ConfirmMessage__Update)            // 801D62C0

namespace mods::points::menu {

TopList top("menu.top");
GrandBattleList grandBattle("menu.grand_battle");
StageList stages("select.stages");
CharacterList characters("select.characters");
FilterPoint<TopMenuCreate, uint32_t> topMode("menu.top.mode");
FilterPoint<TopMenu, bool> topAutoSave("menu.top.auto_save");
PhasedFilterPoint<TopMenu> topAutoSaveTest("menu.top.auto_save_test");
TexturePoint texture("menu.texture");
PauseList pause("menu.pause");
EventPoint<PauseTask> pauseInput("menu.pause.input");
PhasedFilterPoint<PauseTask> pauseSelector("menu.pause.selector");
EventPoint<Update> update("menu.update");

namespace {

// KSTopMenu work
constexpr uint32_t kTopFromCredits = 0x10, kTopFlags = 0x1AB8, kTopMode = 0x50E8, kTopState = 0x5318;
constexpr uint32_t kTopMainMenu = 6, kStateMenuOpen = 0x801CE634, kStateAutoSaveTest = 0x801CE744;
// Pause menu work
constexpr uint32_t kPauseCount = 0x8, kPauseRows = 0xC, kPauseItems = 0x310;
constexpr size_t kPauseMaxItems = 8;
constexpr uint32_t kR2 = 0x80400FC0;  // SDA2 base (projects/opga/recomp.yml)

float ReadFloat(uint32_t address) {
    const uint32_t bits = Memory::Read32(address);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
void WriteFloat(uint32_t address, float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    Memory::Write32(address, bits);
}

// ---------------------------------------------------------------------------------------------------------- top menu

void TopMenuCreateAdapter(CpuContext* cpu) {
    TopMenuCreate ctx{cpu};
    cpu->gpr[4] = topMode.Apply(ctx, cpu->gpr[4]);
    Sites::Base(site::game_KSTopMenu__Create)(cpu);
}

// After 801CEC28 the main menu goes to the auto-save test 801CE744 unless it came from the credits, which go to
// 801CE634 at once (801CECA0-801CECD8).
void DispatchModeAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_KSTopMenu__DispatchMode)(cpu);
    if (work == 0) return;
    if (Memory::Read32(work + kTopMode) != kTopMainMenu || Memory::Read32(work + kTopFromCredits) == 0 ||
        Memory::Read32(work + kTopState) != kStateMenuOpen) {
        return;
    }
    TopMenu ctx{cpu, work};
    if (!topAutoSave.Apply(ctx, false)) return;
    Memory::Write32(work + kTopFlags, Memory::Read32(work + kTopFlags) | 1);
    Memory::Write32(work + kTopState, kStateAutoSaveTest);
}

void StateAutoSaveAdapter(CpuContext* cpu) {
    TopMenu ctx{cpu, cpu->gpr[3]};
    topAutoSaveTest.Run(ctx, [cpu](TopMenu&) { Sites::Base(site::game_KSTopMenu__StateAutoSave)(cpu); });
}

// ------------------------------------------------------------------------------------ menu.top, menu.grand_battle

namespace entries = mods::menu_entries;

constexpr uint32_t kItemSize = 0x2C, kItemState = 8, kSpriteSize = 0xB4, kHelpEntrySize = 0x14;
constexpr uint32_t kSpriteKind = 8, kSpriteObject = 0x24, kSpriteModel = 2;
constexpr uint32_t kNoDraw = 0x2000000;  // KSSprite::Draw 801C5CE4 skips the sprite (vault menu-framework)
// KSTopMenu work (vault entities/top-menu)
constexpr uint32_t kTopPacLoaded = 0x04, kTopCursorOnBattle = 0x20, kTopLabels = 0x1C20, kTopItems = 0x4940;
constexpr uint32_t kTopHelp = 0x4B94, kTopHelpTable = 0x4B98, kTopHelpLine = 0x4EB8, kTopList = 0x4F68;
// KSBattleMenu work (vault entities/grand-battle-menu)
constexpr uint32_t kBattleWork = 0x14, kBattleHelpTable = 0x87C, kBattleHelpLine = 0xB9C, kBattleItems = 0xEA4;
constexpr uint32_t kBattleLabels = 0x28FC, kBattleLabelGroup = 2, kBattleLabelBase = 0x58;
// Game functions
constexpr uint32_t kListRefreshItemTextures = 0x801C3178, kHelpSetText = 0x801C4C90, kSetNodeTexture = 0x801C515C;
constexpr uint32_t kScrollTelopSetText = 0x8019A670;

std::function<void(const std::string&)>& WarningSink() {
    static std::function<void(const std::string&)> sink;
    return sink;
}
// The warnings given to the sink (once each; SetWarningSink starts again).
std::vector<std::string>& Warned() {
    static std::vector<std::string> warned;
    return warned;
}

// The owners subscribed to a list point, in chain order ("runtime:hidden-content, script-a").
std::string SubscriberNames(const HookPoint& point) {
    std::string names;
    for (const OwnerId owner : point.Subscribers()) names += (names.empty() ? "" : ", ") + HookHub::Owner(owner).id;
    return names.empty() ? std::string("none") : names;
}

std::vector<uint32_t> SlotIds(uint32_t items, size_t count) {
    std::vector<uint32_t> ids;
    for (size_t k = 0; k < count; ++k) ids.push_back(Memory::Read32(items + kItemSize * static_cast<uint32_t>(k)));
    return ids;
}

// A slot of state 0 is a hidden one (the game writes 1 or 2): its label is not drawn.
void SetLabelFlags(uint32_t items, uint32_t labels, size_t count) {
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t sprite = labels + kSpriteSize * k;
        const uint32_t flags = Memory::Read32(sprite);
        const bool hidden = Memory::Read32(items + kItemSize * k + kItemState) == 0;
        Memory::Write32(sprite, hidden ? flags | kNoDraw : flags & ~kNoDraw);
    }
}

// Runs the list point on the slots the game just filled and writes the arrangement into the work items: shown
// entries first with their state, hidden ones last with state 0; then the label flags. True when the slots changed.
template <typename Ctx>
bool ArrangeSlots(const ListPoint<Ctx, uint32_t>& point, Ctx& ctx, const entries::MenuList& list, uint32_t items,
                  uint32_t labels) {
    const std::vector<uint32_t> ids = SlotIds(items, list.Count());
    if (!entries::SlotsAreEntries(list, ids)) {
        HookHub::Note(std::string("list ") + list.point +
                      ": the game's slots do not hold each entry once; the list is left as the game made it");
        return false;
    }
    std::vector<typename ListPoint<Ctx, uint32_t>::Item> listItems;
    for (const uint32_t id : ids) listItems.push_back({list.Id(id), id});
    point.Apply(ctx, listItems);
    std::vector<std::string> edited;
    for (const auto& item : listItems) edited.push_back(item.id);
    const entries::Arrangement arranged = entries::Arrange(list, ids, edited);
    for (const std::string& note : arranged.notes) HookHub::Note(note);
    if (arranged.keptGame) {
        // The hub notes each text once; the sink (the report) is told once per list.
        const std::string warning = std::string(list.point) + ": its subscribers (" + SubscriberNames(point) +
                                    ") left no entry to show; the list needs one, so the game's list is kept";
        std::vector<std::string>& warned = Warned();
        if (std::find(warned.begin(), warned.end(), warning) == warned.end()) {
            warned.push_back(warning);
            if (WarningSink()) WarningSink()(warning);
            else std::fprintf(stderr, "[mods] warning: %s\n", warning.c_str());
        }
    }
    if (!arranged.changed) return false;
    std::vector<uint32_t> states(list.Count(), 1);
    for (uint32_t k = 0; k < list.Count(); ++k) states[ids[k]] = Memory::Read32(items + kItemSize * k + kItemState);
    std::string hidden;
    for (uint32_t k = 0; k < list.Count(); ++k) {
        const uint32_t id = arranged.ids[k];
        Memory::Write32(items + kItemSize * k, id);
        Memory::Write32(items + kItemSize * k + kItemState, k < arranged.visible ? states[id] : 0);
        if (k >= arranged.visible) hidden += (hidden.empty() ? "" : ", ") + list.Id(id);
    }
    SetLabelFlags(items, labels, list.Count());
    std::fprintf(stderr, "[mods] %s: %zu of %zu entries shown (hidden: %s)\n", list.point, arranged.visible,
                 list.Count(), hidden.empty() ? "none" : hidden.c_str());
    return true;
}

// Word 0 of each slot's help table entry = its id + 1 (mods/menu_entries.h HelpWord). True when a word changed.
bool RewriteHelp(uint32_t table, uint32_t items, size_t count) {
    bool changed = false;
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t id = Memory::Read32(items + kItemSize * k);
        if (id >= count) continue;
        const uint32_t entry = table + kHelpEntrySize * k;
        if (Memory::Read32(entry) == entries::HelpWord(id)) continue;
        Memory::Write32(entry, entries::HelpWord(id));
        changed = true;
    }
    return changed;
}

bool LabelModelsLoaded(uint32_t labels, size_t count) {
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t sprite = labels + kSpriteSize * k;
        if (Memory::Read32(sprite + kSpriteKind) != kSpriteModel || Memory::Read32(sprite + kSpriteObject) == 0) {
            return false;
        }
    }
    return true;
}

// SetupMainMenuItems 801CCD48(work): the only reader of record +0x15D8 (Create before the pac, RefreshAfterCardLoad
// with the scene up). When the scene exists and a slot got another id than it had, its label texture follows.
void SetupMainMenuItemsAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    const size_t count = entries::TopList().Count();
    const std::vector<uint32_t> before = work != 0 ? SlotIds(work + kTopItems, count) : std::vector<uint32_t>{};
    Sites::Base(site::game_KSTopMenu__SetupMainMenuItems)(cpu);
    if (work == 0) return;
    TopMenu ctx{cpu, work};
    ArrangeSlots(top, ctx, entries::TopList(), work + kTopItems, work + kTopLabels);
    if (Memory::Read32(work + kTopPacLoaded) != 0 && SlotIds(work + kTopItems, count) != before &&
        LabelModelsLoaded(work + kTopLabels, count)) {
        detail::CallGuest(*cpu, kListRefreshItemTextures, {work + kTopList});
    }
}

// StateBuildMainMenu 801D37B4(work), each frame of the state: once the help line exists (+0x4EB8, created by
// HelpCreate 801C4D14, which writes entry k = {k + 1, -1}), each slot's entry shows its id's help; the line shown is
// set again from the corrected table.
void StateBuildMainMenuAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_KSTopMenu__StateBuildMainMenu)(cpu);
    if (work == 0 || Memory::Read32(work + kTopHelpLine) == 0) return;
    if (RewriteHelp(work + kTopHelpTable, work + kTopItems, entries::TopList().Count())) {
        detail::CallGuest(*cpu, kHelpSetText, {work + kTopHelp, Memory::Read32(work + kTopHelp)});
    }
}

// StateSlideInMainMenu 801D38F8(work) selects slot 1 when +0x20 is set (back from Grand Battle, ReactivateMainMenu
// 801CD9BC); with Grand Battle elsewhere the default, slot 0, is selected instead.
void StateSlideInMainMenuAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    if (work != 0 && Memory::Read32(work + kTopCursorOnBattle) != 0 &&
        Memory::Read32(work + kTopItems + kItemSize) != 1) {
        Memory::Write32(work + kTopCursorOnBattle, 0);
    }
    Sites::Base(site::game_KSTopMenu__StateSlideInMainMenu)(cpu);
}

uint32_t BattleWork(uint32_t task) { return task != 0 ? Memory::Read32(task + kBattleWork) : 0; }

// KSBattleMenu::Init 801B04B4() returns the task; the items are filled and the sprites set up (SetupSprites 801AD17C)
// before the pac is requested, and UpdateWaitLoad 801AFA4C later puts label texture 0x58 + item id on each slot.
void BattleMenuInitAdapter(CpuContext* cpu) {
    Sites::Base(site::game_KSBattleMenu__Init)(cpu);
    const uint32_t work = BattleWork(cpu->gpr[3]);
    if (work == 0) return;
    BattleMenu ctx{cpu, work};
    ArrangeSlots(grandBattle, ctx, entries::GrandBattleList(), work + kBattleItems, work + kBattleLabels);
}

// RefreshGameStates 801B0234(task), after a card load in Options: the items again, no sprite or texture work.
void BattleMenuRefreshAdapter(CpuContext* cpu) {
    const uint32_t work = BattleWork(cpu->gpr[3]);
    const size_t count = entries::GrandBattleList().Count();
    const std::vector<uint32_t> before = work != 0 ? SlotIds(work + kBattleItems, count) : std::vector<uint32_t>{};
    Sites::Base(site::game_KSBattleMenu__RefreshGameStates)(cpu);
    if (work == 0) return;
    BattleMenu ctx{cpu, work};
    ArrangeSlots(grandBattle, ctx, entries::GrandBattleList(), work + kBattleItems, work + kBattleLabels);
    const std::vector<uint32_t> after = SlotIds(work + kBattleItems, count);
    if (after == before || !LabelModelsLoaded(work + kBattleLabels, count)) return;
    for (uint32_t k = 0; k < count; ++k) {
        if (after[k] == before[k]) continue;
        detail::CallGuest(*cpu, kSetNodeTexture,
                          {work + kBattleLabels + kSpriteSize * k, kBattleLabelGroup, kBattleLabelBase + after[k], 1});
    }
}

// Resume 801B03BC(task) runs SetupSprites 801AD17C again, which sets the label models up with their own flags.
void BattleMenuResumeAdapter(CpuContext* cpu) {
    const uint32_t work = BattleWork(cpu->gpr[3]);
    Sites::Base(site::game_KSBattleMenu__Resume)(cpu);
    if (work == 0) return;
    SetLabelFlags(work + kBattleItems, work + kBattleLabels, entries::GrandBattleList().Count());
}

// ShowHelpText 801B171C(work): the help line (+0xB9C) is created or faded in and shows entry 0; entries 0-5 of its
// table belong to the rows, 6-13 to the special games.
void BattleMenuHelpAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_KSBattleMenu__ShowHelpText)(cpu);
    if (work == 0) return;
    const uint32_t line = Memory::Read32(work + kBattleHelpLine);
    if (RewriteHelp(work + kBattleHelpTable, work + kBattleItems, entries::GrandBattleList().Count()) && line != 0) {
        detail::CallGuest(*cpu, kScrollTelopSetText, {line, work + kBattleHelpTable});
    }
}

// ----------------------------------------------------------------------------------------------------- select.stages

// KSStageSelect work (vault entities/stage-select): items +0x1864 (0x2C each: +0 value, +4 dark icon id, +8 state), icon
// sprites +0x77C + 0xB4 i, the settings block pointer +0x2308 (the menu work: +0xE4 stage, +0xE8 mode).
constexpr uint32_t kStageItems = 0x1864, kStageIcons = 0x77C, kStageSettings = 0x2308;
constexpr uint32_t kStageCells = 22, kStagePlaces = 20, kRandomCell = 10, kVariousCell = 11;
constexpr uint32_t kSelectOrder = 0x80318360;  // tables: vanilla (stage.select_order, 20 ids by place; read through Resolve)
constexpr uint32_t kHiddenState = 4;
constexpr const char* kStageCodes[kStagePlaces] = {"fsm_a", "fsm_b", "brt_a", "brt_b", "arp_a", "arp_b", "lgt_a",
                                                   "lgt_b", "drm_a", "drm_b", "arb_a", "arb_b", "mrj_a", "mrj_b",
                                                   "sky_a", "sky_b", "mxm_a", "mxm_b", "sfx_a", "sfx_b"};

// The stage registry's string id of a vanilla selectable stage (runtime/src/mods/registries/stage.toml).
std::string StageStringId(uint32_t id) { return id < kStagePlaces ? std::string("vanilla:") + kStageCodes[id] : std::string(); }

// Item index of place p (0-19): places 10 and 11 are RANDOM and VARIOUS.
uint32_t CellOfPlace(uint32_t p) { return p < kRandomCell ? p : p + 2; }

void BuildStageListAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_KSStageSelect__BuildStageList)(cpu);
    if (work == 0 || stages.SubscriberCount() == 0 || !Memory::Contains(work, 0x2314)) return;
    std::vector<uint32_t> order;
    std::vector<bool> seen(kStagePlaces, false);
    for (uint32_t p = 0; p < kStagePlaces; ++p) {
        const uint32_t id = Memory::Read32(mods::tables::Resolve(kSelectOrder + 4 * p));  // the copy BuildStageList 801C95DC reads
        if (id >= kStagePlaces || seen[id]) {
            HookHub::Note("list select.stages: stage.select_order is not the 20 stages once each; the page is left as the game made it");
            return;
        }
        seen[id] = true;
        order.push_back(id);
    }
    std::vector<StageList::Item> items;
    for (const uint32_t id : order) items.push_back({StageStringId(id), id});
    StageSelect ctx{cpu, work};
    stages.Apply(ctx, items);
    std::vector<uint32_t> shown;
    std::vector<std::string> notes;
    for (const auto& item : items) {
        if (item.id.rfind("vanilla:", 0) != 0 || item.entry >= kStagePlaces || StageStringId(item.entry) != item.id) {
            notes.push_back("list select.stages: '" + item.id + "' is no stage of the vanilla page; extended stages come on runtime pages (ignored)");
            continue;
        }
        shown.push_back(item.entry);
    }
    const std::vector<int32_t> page = StagePage(order, shown, &notes);
    for (const std::string& note : notes) HookHub::Note(note);
    // The game's words of each stage's cell, then the page written over them.
    struct Words { uint32_t value, dark, state; };
    std::vector<Words> byStage(kStagePlaces);
    for (uint32_t p = 0; p < kStagePlaces; ++p) {
        const uint32_t item = work + kStageItems + 0x2C * CellOfPlace(p);
        byStage[order[p]] = {Memory::Read32(item), Memory::Read32(item + 4), Memory::Read32(item + 8)};
    }
    bool changed = false;
    std::string layout, hidden;
    for (uint32_t p = 0; p < kStagePlaces; ++p) {
        const uint32_t cell = CellOfPlace(p);
        const uint32_t item = work + kStageItems + 0x2C * cell;
        const uint32_t sprite = work + kStageIcons + kSpriteSize * cell;
        const int32_t stage = page[cell];
        Words w{};
        if (stage < 0) {
            w = {0xFFFFFFFFu, order[p], kHiddenState};
            hidden += (hidden.empty() ? "" : ", ") + StageStringId(order[p]);
            Memory::Write32(sprite, Memory::Read32(sprite) | kNoDraw);
        } else {
            w = byStage[static_cast<uint32_t>(stage)];
            Memory::Write32(sprite, Memory::Read32(sprite) & ~kNoDraw);
        }
        changed = changed || stage != static_cast<int32_t>(order[p]);
        Memory::Write32(item, w.value);
        Memory::Write32(item + 4, w.dark);
        Memory::Write32(item + 8, w.state);
        char text[16];
        std::snprintf(text, sizeof(text), stage < 0 ? "%u:-" : "%u:0x%X", cell, static_cast<uint32_t>(stage));
        layout += (layout.empty() ? "" : " ") + std::string(text);
    }
    if (!changed) return;
    // A fixed stage (the last battle's) that left the page: the cursor starts on RANDOM instead of at index -1.
    const uint32_t settings = Memory::Read32(work + kStageSettings);
    if (settings != 0 && Memory::Contains(settings + 0xE4, 8) && Memory::Read32(settings + 0xE8) == 0) {
        const uint32_t fixed = Memory::Read32(settings + 0xE4);
        bool onPage = false;
        for (uint32_t cell = 0; cell < kStageCells; ++cell) onPage = onPage || Memory::Read32(work + kStageItems + 0x2C * cell) == fixed;
        if (!onPage) {
            Memory::Write32(settings + 0xE8, 2);
            HookHub::Note("list select.stages: the fixed stage " + StageStringId(fixed) + " is not on the page; the cursor starts on RANDOM");
        }
    }
    std::fprintf(stderr, "[mods] select.stages: %zu of %u stages shown (hidden: %s); cells %s\n", shown.size(), kStagePlaces,
                 hidden.empty() ? "none" : hidden.c_str(), layout.c_str());
}

// ------------------------------------------------------------------------------------------------- select.characters

// KSCharSelect work (vault entities/character-select "Cursors, input and hit areas"): +0x14 the DATA row is present
// (Versus), cell count +0x31F80 (24 / 28), cells +0x31F88 (0x2C each: +0 value, +4 picture id, +8 state), face sprites
// +0x21CC + 0xB4 i, the settings block +0x39F6C (side i's character at +4 + 0x64 i) and the default start fighters
// *(+0x39F70) + 0xC i (the menu work +0x7AC; StateCreateCursors 801BF388).
constexpr uint32_t kCharSelSize = 0x39F78, kCharDataRow = 0x14, kCharCount = 0x31F80, kCharCells = 0x31F88;
constexpr uint32_t kCharFaces = 0x21CC, kCharBlock = 0x39F6C, kCharDefaults = 0x39F70;
constexpr uint32_t kCharFighters = 24, kDataFirst = 0x18, kDataLast = 0x1B, kStartMarker = 0x19;
constexpr uint32_t kSelectGrid = 0x803180A8;         // tables: vanilla (character.select_grid, 24 ids; read through Resolve)
constexpr uint32_t kSelectGridVersus = 0x80318108;   // tables: vanilla (character.select_grid_versus, 28; read through Resolve)
constexpr uint32_t kRandSeed = 0x803F8488;           // rand 80226D54: seed * 0x41C64E6D + 0x3039, returns (seed >> 16) & 0x7FFF
constexpr uint32_t kRandomPickFrames = 0x803FC880;   // the float UpdateRandomPick 801B7850 compares its frame count with
constexpr uint32_t kCursorCounter = 0x40, kCursorWork = 0xFC;
constexpr const char* kCharaCodes[kCharFighters] = {"luf", "zor", "nam", "uso", "snj", "cho", "smk", "syn",
                                                    "bon", "crc", "nic", "bgy", "kro", "krk", "mhk", "arn",
                                                    "enl", "ace", "orm", "wpo", "bib", "tsg", "kui", "zef"};

// The character registry's string id of a vanilla fighter (runtime/src/mods/registries/character.toml).
std::string CharacterStringId(uint32_t id) { return id < kCharFighters ? std::string("vanilla:") + kCharaCodes[id] : std::string(); }

// The page select.characters laid out last: the work, which fighters the game opened (value = id, the same test as
// UpdateRandomPick's IsStateOpen loop) and which of them are on the page. Read by the two other sites.
struct CharacterPageState {
    uint32_t work = 0;
    uint32_t open = 0;        // bit id: the base wrote value = id
    uint32_t openShown = 0;   // bit id: open and on the page
};
CharacterPageState& CurrentCharacterPage() {
    static CharacterPageState state;
    return state;
}

void BuildCellListAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_KSCharSelect__BuildCellList)(cpu);
    if (work == 0 || characters.SubscriberCount() == 0 || !Memory::Contains(work, kCharSelSize)) return;
    CurrentCharacterPage() = {};
    const uint32_t count = Memory::Read32(work + kCharCount);
    const uint32_t grid = Memory::Read32(work + kCharDataRow) != 0 ? kSelectGridVersus : kSelectGrid;
    // The fighter cells in cell order, from the grid the base read (the copy BuildCellList 801BD528 / 801BD560 reads).
    std::vector<uint32_t> cells, order;
    std::vector<bool> seen(kCharFighters, false);
    for (uint32_t c = 0; c < count && c < 28; ++c) {
        const uint32_t id = Memory::Read32(mods::tables::Resolve(grid + 4 * c));
        if (id >= kDataFirst && id <= kDataLast) continue;
        if (id >= kCharFighters || seen[id]) {
            HookHub::Note("list select.characters: the select grid is not the 24 fighters once each; the page is left as the game made it");
            return;
        }
        seen[id] = true;
        cells.push_back(c);
        order.push_back(id);
    }
    if (order.size() != kCharFighters) {
        HookHub::Note("list select.characters: the select grid is not the 24 fighters once each; the page is left as the game made it");
        return;
    }
    std::vector<CharacterList::Item> items;
    for (const uint32_t id : order) items.push_back({CharacterStringId(id), id});
    CharSelect ctx{cpu, work};
    characters.Apply(ctx, items);
    std::vector<uint32_t> shown;
    std::vector<std::string> notes;
    for (const auto& item : items) {
        if (item.id.rfind("vanilla:", 0) != 0 || item.entry >= kCharFighters || CharacterStringId(item.entry) != item.id) {
            notes.push_back("list select.characters: '" + item.id + "' is no fighter of the vanilla page; extended fighters come on runtime pages (ignored)");
            continue;
        }
        shown.push_back(item.entry);
    }
    const std::vector<int32_t> page = CharacterPage(order, shown, &notes);
    for (const std::string& note : notes) HookHub::Note(note);
    // The game's words of each fighter's cell.
    struct Words { uint32_t value, picture, state; };
    std::vector<Words> byFighter(kCharFighters);
    uint32_t open = 0, openShown = 0;
    for (size_t k = 0; k < cells.size(); ++k) {
        const uint32_t item = work + kCharCells + kItemSize * cells[k];
        byFighter[order[k]] = {Memory::Read32(item), Memory::Read32(item + 4), Memory::Read32(item + 8)};
        if (byFighter[order[k]].value == order[k]) open |= 1u << order[k];
    }
    for (const int32_t id : page) {
        if (id >= 0) openShown |= open & (1u << id);
    }
    if (openShown == 0) {
        const std::string warning = "select.characters: its subscribers (" + SubscriberNames(characters) +
                                    ") left no open fighter on the page; the page needs one, so the game's page is kept";
        std::vector<std::string>& warned = Warned();
        if (std::find(warned.begin(), warned.end(), warning) == warned.end()) {
            warned.push_back(warning);
            if (WarningSink()) WarningSink()(warning);
            else std::fprintf(stderr, "[mods] warning: %s\n", warning.c_str());
        }
        return;
    }
    bool changed = false;
    std::string layout, hidden;
    for (size_t k = 0; k < cells.size(); ++k) {
        const uint32_t cell = cells[k];
        const uint32_t item = work + kCharCells + kItemSize * cell;
        const uint32_t face = work + kCharFaces + kSpriteSize * cell;
        const int32_t id = page[k];
        Words w{};
        if (id < 0) {
            w = {0xFFFFFFFFu, 0xFFFFFFFFu, kHiddenState};
            hidden += (hidden.empty() ? "" : ", ") + CharacterStringId(order[k]);
            Memory::Write32(face, Memory::Read32(face) | kNoDraw);
        } else {
            w = byFighter[static_cast<uint32_t>(id)];
            Memory::Write32(face, Memory::Read32(face) & ~kNoDraw);
        }
        changed = changed || id != static_cast<int32_t>(order[k]);
        Memory::Write32(item, w.value);
        Memory::Write32(item + 4, w.picture);
        Memory::Write32(item + 8, w.state);
        char text[16];
        std::snprintf(text, sizeof(text), id < 0 ? "%u:-" : "%u:0x%X", cell, static_cast<uint32_t>(id));
        layout += (layout.empty() ? "" : " ") + std::string(text);
    }
    if (!changed) return;
    CurrentCharacterPage() = {work, open, openShown};
    // The start cells (StateCreateCursors 801BF388): side i looks for its block fighter (unless it is 0 or 0x19, which
    // take the default first), then for its default, and stores -1 unchecked when neither is a cell value.
    const auto onPage = [&](uint32_t value) {
        for (uint32_t c = 0; c < count; ++c) if (Memory::Read32(work + kCharCells + kItemSize * c) == value) return true;
        return false;
    };
    uint32_t firstOpen = 0xFFFFFFFFu;
    for (const int32_t id : page) {
        if (id >= 0 && (openShown >> id & 1u) != 0) { firstOpen = static_cast<uint32_t>(id); break; }
    }
    const uint32_t block = Memory::Read32(work + kCharBlock), defaults = Memory::Read32(work + kCharDefaults);
    for (uint32_t side = 0; side < 2; ++side) {
        if (!Memory::Contains(block + 4 + 0x64 * side, 4) || !Memory::Contains(defaults + 0xC * side, 4)) continue;
        const uint32_t start = Memory::Read32(block + 4 + 0x64 * side);
        const uint32_t fallback = Memory::Read32(defaults + 0xC * side);
        const bool found = (start != 0 && start != kStartMarker && onPage(start)) || onPage(fallback);
        if (found) continue;
        Memory::Write32(defaults + 0xC * side, firstOpen);
        HookHub::Note("list select.characters: side " + std::to_string(side + 1) + "'s start fighter is not on the page; the cursor starts on " +
                      CharacterStringId(firstOpen));
    }
    std::fprintf(stderr, "[mods] select.characters: %zu of %u fighters shown (hidden: %s); cells %s\n", shown.size(), kCharFighters,
                 hidden.empty() ? "none" : hidden.c_str(), layout.c_str());
}

// Restart 801C0E80 runs SetupSprites (SpriteDef::SetupFlat rewrites each face's flag word) and then places the cells
// again from the words BuildCellList left: the empty cells lose their flag, so it is set again once the cells are placed.
void StatePlaceCellsAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_KSCharSelect__StatePlaceCells)(cpu);
    if (work == 0 || characters.SubscriberCount() == 0 || CurrentCharacterPage().work != work || !Memory::Contains(work, kCharSelSize)) return;
    const uint32_t count = std::min<uint32_t>(Memory::Read32(work + kCharCount), 28);
    for (uint32_t c = 0; c < count; ++c) {
        const uint32_t item = work + kCharCells + kItemSize * c;
        if (Memory::Read32(item) != 0xFFFFFFFFu || Memory::Read32(item + 8) != kHiddenState) continue;
        const uint32_t face = work + kCharFaces + kSpriteSize * c;
        Memory::Write32(face, Memory::Read32(face) | kNoDraw);
    }
}

// Y (UpdateRandomPick 801B7850, r3 = cursor): every fifth frame below the limit it draws id = rand() % 24 until
// IsStateOpen(GetCharaState(id)), then looks for the id's cell (FindItemByValue) and stores the index unchecked. A hidden
// open fighter has no cell, so before such a frame the seed skips each draw whose first open id is a hidden one.
void UpdateRandomPickAdapter(CpuContext* cpu) {
    const uint32_t cursor = cpu->gpr[3];
    const CharacterPageState page = CurrentCharacterPage();
    if (characters.SubscriberCount() != 0 && page.work != 0 && page.openShown != 0 && page.open != page.openShown &&
        Memory::Contains(cursor + kCursorCounter, 4) && Memory::Read32(cursor + kCursorWork) == page.work) {
        const int32_t frame = static_cast<int32_t>(Memory::Read32(cursor + kCursorCounter)) + 1;
        const uint32_t bits = Memory::Read32(kRandomPickFrames);
        float limit = 0.0f;
        std::memcpy(&limit, &bits, sizeof(limit));
        if (static_cast<float>(frame) < limit && frame % 5 == 0) {
            const auto next = [](uint32_t s) { return s * 0x41C64E6Du + 0x3039u; };
            uint32_t seed = Memory::Read32(kRandSeed);
            int skipped = 0;
            for (int tries = 0; tries < 4096; ++tries) {
                uint32_t s = seed, id = kCharFighters;
                for (int n = 0; n < 100000; ++n) {
                    s = next(s);
                    const uint32_t c = ((s >> 16) & 0x7FFFu) % kCharFighters;
                    if ((page.open >> c & 1u) != 0) { id = c; break; }
                }
                if (id >= kCharFighters || (page.openShown >> id & 1u) != 0) break;
                seed = next(seed);
                ++skipped;
            }
            if (skipped != 0) {
                Memory::Write32(kRandSeed, seed);
                std::fprintf(stderr, "[mods] select.characters: the random pick skipped %d draw(s) of hidden fighters\n", skipped);
            }
        }
    }
    Sites::Base(site::game_KSCharSelectCursor__UpdateRandomPick)(cpu);
}

// The Tournament's "Leave it to CPU" (StateRandomFillCpu 801BE6BC, r3 = work; phase 6 step 5): for each CPU entrant it
// draws id = rand() % 24 until open, a costume and an own support, and CommitEntrant 801B56B0 copies the block's side 0
// (+4 id, +8 costume, +0xC support) to the entrant (block +0x108 + 0x64 n) and sets its face (sprite + (n + 0xD) x 0xB4 +
// 0x228, index id + 0xBD). No cell is looked up, so the draw can name a hidden open fighter: after the base each such
// entrant is drawn again among the open fighters shown (the game's rand), with costume 0 (costume.owned's draw is the
// costume picker's, mods/costume_picker.h, the layer over this one) and the support it drew.
constexpr uint32_t kCharEntrants = 0x108, kCharMode = 0x7F4, kCharPicks = 0xE8, kTournamentMode = 2;
constexpr uint32_t kEntrantFace = 0x228, kTournamentFace = 0xBD;

void StateRandomFillCpuAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    const bool known = Memory::Contains(work, kCharSelSize);
    const uint32_t first = known ? Memory::Read32(work + kCharPicks) : 0;
    Sites::Base(site::game_KSCharSelect__StateRandomFillCpu)(cpu);
    const CharacterPageState page = CurrentCharacterPage();
    if (!known || characters.SubscriberCount() == 0 || page.work != work || page.openShown == 0 || page.open == page.openShown) return;
    const uint32_t block = Memory::Read32(work + kCharBlock), end = Memory::Read32(work + kCharPicks);
    if (!Memory::Contains(block + kCharMode, 4) || Memory::Read32(block + kCharMode) != kTournamentMode || end <= first || end - first > 16) return;
    std::vector<uint32_t> shown;
    for (uint32_t id = 0; id < kCharFighters; ++id) {
        if ((page.openShown >> id & 1u) != 0) shown.push_back(id);
    }
    uint32_t seed = Memory::Read32(kRandSeed);
    int redrawn = 0;
    for (uint32_t n = first; n < end; ++n) {
        const uint32_t entrant = block + kCharEntrants + 0x64 * n;
        if (!Memory::Contains(entrant, 8)) break;
        const uint32_t id = Memory::Read32(entrant);
        if (id >= kCharFighters || (page.open >> id & 1u) == 0 || (page.openShown >> id & 1u) != 0) continue;
        seed = seed * 0x41C64E6Du + 0x3039u;
        const uint32_t pick = shown[((seed >> 16) & 0x7FFFu) % shown.size()];
        Memory::Write32(entrant, pick);
        Memory::Write32(entrant + 4, 0);
        const uint32_t face = work + (n + 0xD) * kSpriteSize + kEntrantFace + 0x10;
        if (Memory::Contains(face, 4)) Memory::Write32(face, pick + kTournamentFace);
        if (n + 1 == end && Memory::Read32(block + 4) == id) {
            Memory::Write32(block + 4, pick);
            Memory::Write32(block + 8, 0);
        }
        ++redrawn;
    }
    if (redrawn != 0) {
        Memory::Write32(kRandSeed, seed);
        std::fprintf(stderr, "[mods] select.characters: the Tournament roll drew %d hidden fighter(s) again\n", redrawn);
    }
}

// ---------------------------------------------------------------------------------------------------------- textures

void TexManGetAdapter(CpuContext* cpu) {
    Texture ctx{cpu, static_cast<int16_t>(cpu->gpr[3]), static_cast<int16_t>(cpu->gpr[4])};
    cpu->gpr[3] = texture.Call(TextureKey(ctx.group, ctx.index), ctx, [cpu](Texture&) -> uint32_t {
        Sites::Base(site::game_TexMan__Get)(cpu);
        return cpu->gpr[3];
    });
}

// -------------------------------------------------------------------------------------------------------- pause menu

std::string PauseItemId(uint32_t type, const std::vector<PauseList::Item>& items) {
    std::string id = "item." + std::to_string(type);
    for (int n = 2;; ++n) {
        bool taken = false;
        for (const auto& item : items) taken = taken || item.id == id;
        if (!taken) return id;
        id = "item." + std::to_string(type) + "#" + std::to_string(n);
    }
}

// The row layout of 8015FA58-8015FAE8 for `count` items (with the same float steps as the game: fadds, fmuls, fmsubs).
void LayOutPauseRows(uint32_t work, int count) {
    const float step = ReadFloat(kR2 - 0x5278) + ReadFloat(0x80311874);
    const float half = ReadFloat(kR2 - 0x527C), x = ReadFloat(kR2 - 0x5268), lift = ReadFloat(kR2 - 0x5264);
    const float span = half * (step * static_cast<float>(count + 1));
    for (int i = 0; i < count + 2; ++i) {
        const float y = static_cast<float>(
            std::fma(static_cast<double>(step), static_cast<double>(i), -static_cast<double>(span)));
        WriteFloat(work + kPauseRows + 8 * static_cast<uint32_t>(i), x);
        WriteFloat(work + kPauseRows + 4 + 8 * static_cast<uint32_t>(i), y);
    }
    WriteFloat(work + kPauseRows + 4, ReadFloat(work + kPauseRows + 4) - lift);
}

// --- scripted items (phase 3 step 9) ---

constexpr uint32_t kPauseLabelTable9 = 0x803118CA;  // the draw's label table, entry 9 (types 0-9 at 0x803118B8)
constexpr int32_t kPauseRowsKey = 0x10F, kPauseTitleKey = 0x22, kPauseGroup = 0xB;
constexpr uint32_t kPads = 0x80392430;  // per player, stride 0x34: +8 trigger, +0x10 repeat
constexpr uint32_t kCursorPackLoaded = 0x8016E890, kPlaySe = 0x800A6040, kPlaySeChannel = 0x800A75A8;

std::function<uint32_t(uint32_t)>& PictureResolver() {
    static std::function<uint32_t(uint32_t)> resolver;
    return resolver;
}
std::vector<ScriptItem>& ScriptItemTable() {
    static std::vector<ScriptItem> items;
    return items;
}
struct PauseRowsState {
    ScriptRows rows;
    uint32_t drawn = 0;  // the 0xB:0x10F lookups since the draw fetched the title
};
PauseRowsState& PauseRows() {
    static PauseRowsState state;
    return state;
}

uint32_t ResolvePicture(uint32_t picture) {
    return PictureResolver() ? PictureResolver()(picture) : 0;
}

// Nothing after the item switch of 8015F70C calls out; the rest of the function only lays the rows out, and its one
// caller PAUSE_MENU_Init 80160CC0 reads them after the return.
void BuildItemListAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_PauseMenu__BuildItemList)(cpu);
    if (work == 0) return;
    PauseRowsState& rowsState = PauseRows();
    rowsState = PauseRowsState{};
    const int16_t count = static_cast<int16_t>(Memory::Read16(work + kPauseCount));
    if (count < 0 || static_cast<size_t>(count) > kPauseMaxItems) return;
    std::vector<PauseList::Item> items;
    std::vector<uint32_t> vanilla;
    for (int i = 0; i < count; ++i) {
        const uint32_t type = Memory::Read32(work + kPauseItems + 4 * static_cast<uint32_t>(i));
        items.push_back({PauseItemId(type, items), type});
        vanilla.push_back(type);
    }
    Pause ctx{cpu, work};
    pause.Apply(ctx, items);
    // A scripted item becomes type 9 in its slot; one whose picture cannot be drawn, or past the 8th row, stays out.
    std::vector<uint32_t> types;
    ScriptRows rows;
    rows.work = work;
    size_t gameItems = 0, scriptedKept = 0;
    for (const auto& item : items) gameItems += (item.entry & kScriptItemTag) == 0 ? 1 : 0;
    for (const auto& item : items) {
        if ((item.entry & kScriptItemTag) == 0) {
            types.push_back(item.entry);
            continue;
        }
        const uint32_t index = item.entry & ~kScriptItemTag;
        const std::vector<ScriptItem>& table = ScriptItemTable();
        if (index >= table.size()) continue;
        if (gameItems + scriptedKept >= kPauseMaxItems) {
            HookHub::Note("list menu.pause: '" + item.id + "' left out: the pause menu holds " +
                          std::to_string(kPauseMaxItems) + " rows");
            continue;
        }
        if (ResolvePicture(table[index].picture) == 0) {
            HookHub::Note("list menu.pause: '" + item.id + "' left out: its label cannot be drawn yet");
            continue;
        }
        if (types.size() < kPauseMaxItems) {
            rows.item[types.size()] = static_cast<int32_t>(index);
            rows.id[types.size()] = item.id;
        }
        types.push_back(kScriptItemType);
        ++scriptedKept;
    }
    if (types == vanilla) return;
    if (types.empty()) {
        const std::string warning = "menu.pause: its subscribers (" + SubscriberNames(pause) +
                                    ") left no item; the pause menu needs one, so the game's list is kept";
        std::vector<std::string>& warned = Warned();
        if (std::find(warned.begin(), warned.end(), warning) == warned.end()) {
            warned.push_back(warning);
            if (WarningSink()) WarningSink()(warning);
            else std::fprintf(stderr, "[mods] warning: %s\n", warning.c_str());
        }
        return;
    }
    if (types.size() > kPauseMaxItems) {
        HookHub::Note("list menu.pause: " + std::to_string(types.size()) + " items, the pause menu holds " +
                      std::to_string(kPauseMaxItems) + "; the game's list is kept");
        return;
    }
    for (size_t i = 0; i < kPauseMaxItems; ++i) {
        Memory::Write32(work + kPauseItems + 4 * static_cast<uint32_t>(i), i < types.size() ? types[i] : 0xFFFFFFFFu);
    }
    Memory::Write16(work + kPauseCount, static_cast<uint16_t>(types.size()));
    LayOutPauseRows(work, static_cast<int>(types.size()));
    bool scripted = false;
    for (size_t i = 0; i < types.size(); ++i) {
        if (rows.item[i] < 0) continue;
        scripted = true;
        std::fprintf(stderr, "[mods] menu.pause: scripted item '%s' in slot %zu of %zu\n", rows.id[i].c_str(), i,
                     types.size());
    }
    if (scripted && Memory::Read16(kPauseLabelTable9) != kPauseRowsKey) {
        Memory::Write16(kPauseLabelTable9, static_cast<uint16_t>(kPauseRowsKey));
    }
    rowsState.rows = rows;
}

// TexMan::Get(0xB, 0x22): the draw's title, fetched before its rows (PauseMenu::Draw 801605B0).
uint32_t ProvidePauseTitle(Texture& lookup, const TexturePoint::Vanilla& vanilla) {
    PauseRows().drawn = 0;
    return vanilla(lookup);
}

// TexMan::Get(0xB, 0x10F): the label of the scripted row being drawn. The draw fetches the highlighted row first, then
// the others in slot order without it; the n-th lookup since the title is the n-th scripted row in that order.
uint32_t ProvidePauseRow(Texture& lookup, const TexturePoint::Vanilla& vanilla) {
    PauseRowsState& state = PauseRows();
    const ScriptRows& rows = state.rows;
    std::vector<int32_t> order;
    if (rows.work != 0) {
        const int16_t cursor = static_cast<int16_t>(Memory::Read16(rows.work + 2));
        if (cursor >= 0 && cursor < 8 && rows.item[cursor] >= 0) order.push_back(rows.item[cursor]);
        for (int i = 0; i < 8; ++i) {
            if (i != cursor && rows.item[i] >= 0) order.push_back(rows.item[i]);
        }
    }
    const uint32_t n = state.drawn++;
    if (!order.empty()) {
        const int32_t item = order[std::min<size_t>(n, order.size() - 1)];
        const std::vector<ScriptItem>& table = ScriptItemTable();
        if (static_cast<size_t>(item) < table.size()) {
            const uint32_t record = ResolvePicture(table[static_cast<size_t>(item)].picture);
            if (record != 0) return record;
        }
    }
    // No scripted row (a stale table entry): the game's entry 9, Command Chart.
    if (lookup.cpu != nullptr) lookup.cpu->gpr[4] = 0x23;
    return vanilla(lookup);
}

// menu.pause.input for the scripted items: A on one runs its on_select.
void OnPauseInputForItems(PauseTask& pause) {
    const uint32_t task = pause.task;
    const uint32_t work = task ? Memory::Read32(task + 0x14) : 0;
    const ScriptRows& rows = PauseRows().rows;
    if (work == 0 || work != rows.work || Memory::Read32(work + 0xE8) != 0 || Memory::Read32(work + 0xF0) == 0 ||
        Memory::Read32(work + 0xE4) != 0) {
        return;
    }
    const uint32_t player = Memory::Read32(work + 4);
    const uint32_t trigger = Memory::Read32(kPads + 0x34 * player + 8);
    const int16_t cursor = static_cast<int16_t>(Memory::Read16(work + 2));
    if (!(trigger & 0x8000) || (trigger & 0x40) || cursor < 0 || cursor >= 8 || rows.item[cursor] < 0 ||
        Memory::Read32(work + kPauseItems + 4 * static_cast<uint32_t>(cursor)) != kScriptItemType) {
        return;
    }
    if (detail::CallGuest(*pause.cpu, kCursorPackLoaded, {Memory::Read32(work + 0x354)}) == 0) return;
    const std::vector<ScriptItem>& table = ScriptItemTable();
    const size_t index = static_cast<size_t>(rows.item[cursor]);
    if (index >= table.size()) return;
    const std::string id = rows.id[cursor];
    pause.TakeInput();
    detail::CallGuest(*pause.cpu, kPlaySe, {1});
    detail::CallGuest(*pause.cpu, kPlaySeChannel, {0, 1});
    std::fprintf(stderr, "[mods] menu.pause: '%s' selected\n", id.c_str());
    if (table[index].callback != 0) {
        ::mods::scripts::bindings::RunCallback(table[index].callback, "menu.pause item '" + id + "' on_select");
    }
}

void PauseUpdateAdapter(CpuContext* cpu) {
    PauseTask ctx{cpu, cpu->gpr[3]};
    pauseInput.Fire(ctx);
    const uint32_t work = ctx.takeInput && ctx.task ? Memory::Read32(ctx.task + 0x14) : 0;
    if (work == 0) {
        Sites::Base(site::game_PauseMenu__Update)(cpu);
        return;
    }
    const uint32_t pad = kPads + 0x34 * Memory::Read32(work + 4);
    const uint32_t trigger = Memory::Read32(pad + 8), repeat = Memory::Read32(pad + 0x10);
    Memory::Write32(pad + 8, 0);
    Memory::Write32(pad + 0x10, 0);
    Sites::Base(site::game_PauseMenu__Update)(cpu);
    Memory::Write32(pad + 8, trigger);
    Memory::Write32(pad + 0x10, repeat);
}

void PauseSelectorAdapter(CpuContext* cpu) {
    PauseTask ctx{cpu, cpu->gpr[3]};
    pauseSelector.Run(ctx, [cpu](PauseTask&) { Sites::Base(site::game_PauseMenuSelect__Update)(cpu); });
}

// ------------------------------------------------------------------------------------------------------- menu.update

void FireUpdate(CpuContext* cpu, const Site& site, Screen screen, bool afterBase) {
    Update ctx{cpu, screen, cpu->gpr[3]};
    if (afterBase) {
        Sites::Base(site)(cpu);
        update.Fire(ctx);
        return;
    }
    update.Fire(ctx);
    Sites::Base(site)(cpu);
}

void MenuCursorAdapter(CpuContext* c) { FireUpdate(c, site::game_KSMenuCursor__HandleInput, Screen::MenuCursor, true); }
void SecondListAdapter(CpuContext* c) { FireUpdate(c, site::game_KSMenuCursor__ListHandleInput, Screen::SecondList, false); }
void CharSelectAdapter(CpuContext* c) { FireUpdate(c, site::game_KSCharSelectCursor__Update, Screen::CharSelect, false); }
void StageSelectAdapter(CpuContext* c) { FireUpdate(c, site::game_KSStageSelect__StateInput, Screen::StageSelect, false); }
void PartySelFighterAdapter(CpuContext* c) {
    FireUpdate(c, site::game_KSAdvPartySel__StateSelectFighter, Screen::PartySelFighter, false);
}
void PauseLayoutAdapter(CpuContext* c) { FireUpdate(c, site::game_PauseMenu__UpdateItemLayout, Screen::Pause, false); }
void WorldMapAdapter(CpuContext* c) { FireUpdate(c, site::game_KSAdvWorldMap__StateSelectPoint, Screen::WorldMap, false); }
void NameInputAdapter(CpuContext* c) { FireUpdate(c, site::game_KSNameInput__Update, Screen::NameInput, false); }
void TreasureMainAdapter(CpuContext* c) { FireUpdate(c, site::game_Treasure__Update, Screen::TreasureMain, false); }
void TreasureEntriesAdapter(CpuContext* c) {
    FireUpdate(c, site::game_TreasureCharData__Update, Screen::TreasureEntries, false);
}
void TreasureWheelAdapter(CpuContext* c) { FireUpdate(c, site::game_TreasureCharMenu__Update, Screen::TreasureWheel, false); }
void TreasureScrollAdapter(CpuContext* c) {
    FireUpdate(c, site::game_TreasureScrollMenu__Update, Screen::TreasureScroll, false);
}
void TreasureGalleryAdapter(CpuContext* c) {
    FireUpdate(c, site::game_TreasureGallery__Update, Screen::TreasureGallery, false);
}
void CardCollectionAdapter(CpuContext* c) { FireUpdate(c, site::game_Card__Update, Screen::CardCollection, false); }
void ArenaOpponentAdapter(CpuContext* c) { FireUpdate(c, site::game_ArenaWindow__Update, Screen::ArenaOpponent, false); }
void ConfirmMessageAdapter(CpuContext* c) {
    FireUpdate(c, site::game_ConfirmMessage__Update, Screen::ConfirmMessage, false);
}

// ----------------------------------------------------------------------------------------------------- script bindings

namespace bindings = ::mods::scripts::bindings;

// What an add to menu.top or menu.grand_battle is refused with (docs/mod-system-phase3.md F14).
constexpr const char* kAddRefusal =
    "adding entries comes with mod screens; scripts may remove and move the game's entries";

// The view a script gets of menu.top.mode: the mode, read-only.
struct TopModeView {
    uint32_t mode;
};

// menu.top.mode is a filter for C++ (credits-skip changes the mode); for scripts it is read-only (the step's "read-only
// use"), so it is bound as an event whose subscriber sees the mode the chain has reached and passes it on unchanged.
// A user owner runs after every bundled one, so a script sees the mode the menu opens in.
bindings::Binding TopModeBinding() {
    bindings::Binding binding{topMode.Name(), HookKind::Event, {bindings::ReadOnly("mode", &TopModeView::mode)}};
    binding.subscribe = [](const bindings::SubscribeRequest& request, std::string*) {
        std::shared_ptr<bindings::Subscriber> sub = request.subscriber;
        topMode.Subscribe(request.owner, [sub](TopMenuCreate&, uint32_t mode) {
            TopModeView view{mode};
            sub->Event(&view);
            return mode;
        });
        return true;
    };
    return binding;
}

// menu.pause for scripts (phase 3 step 9): the battle mode (battle parameter block *(0x803F85A0) +4; nil without one),
// and an adder that takes { label = picture, on_select = callback } (the script API turns the table into this record).
constexpr const char* kPauseItemsOwner = "runtime:pause-items";
constexpr uint32_t kBattleParams = 0x803F85A0;

std::optional<uint32_t> AddPauseItem(const bindings::Value& value, std::string* why) {
    auto fail = [&](const std::string& text) -> std::optional<uint32_t> {
        if (why) *why = text;
        return std::nullopt;
    };
    const bindings::Record* record = std::get_if<bindings::Record>(&value);
    if (record == nullptr) {
        return fail("a pause item is { label = picture, on_select = function }, not " + bindings::Describe(value));
    }
    ScriptItem item;
    for (const auto& [name, field] : record->fields) {
        if (name == "label") item.picture = static_cast<uint32_t>(field);
        else if (name == "on_select") item.callback = field;
        else return fail("a pause item has no field '" + name + "' (it takes label and on_select)");
    }
    if (item.picture == 0) return fail("a pause item needs a label (a picture of opga.text.label, or a text)");
    std::vector<ScriptItem>& table = ScriptItemTable();
    for (size_t i = 0; i < table.size(); ++i) {
        if (table[i].picture == item.picture && table[i].callback == item.callback) {
            return kScriptItemTag | static_cast<uint32_t>(i);
        }
    }
    if (table.size() >= 0xFFFF) return fail("too many pause items");
    table.push_back(item);
    return kScriptItemTag | static_cast<uint32_t>(table.size() - 1);
}

// The runtime's side of the scripted items, once per hub: the two providers of the draw and the input subscriber.
void ArmPauseItems() {
    if (HookHub::FindOwner(kPauseItemsOwner).Valid()) return;
    const OwnerId owner = HookHub::RegisterOwner(kPauseItemsOwner, Tier::Runtime);
    texture.Provide(owner, TextureKey(kPauseGroup, kPauseTitleKey), &ProvidePauseTitle);
    texture.Provide(owner, TextureKey(kPauseGroup, kPauseRowsKey), &ProvidePauseRow);
    pauseInput.Subscribe(owner, &OnPauseInputForItems);
}

bindings::Binding PauseBinding() {
    bindings::Binding binding = bindings::List(pause, {
        bindings::Computed<Pause>("mode", bindings::ValueType::Integer, [](const Pause&) -> bindings::Value {
            const uint32_t params = Memory::Read32(kBattleParams);
            if (params == 0 || !Memory::Contains(params + 4, 4)) return std::monostate{};
            return static_cast<int64_t>(Memory::Read32(params + 4));
        }),
    }, std::function<std::optional<uint32_t>(const bindings::Value&, std::string*)>(&AddPauseItem));
    auto subscribe = std::move(binding.subscribe);
    binding.subscribe = [subscribe](const bindings::SubscribeRequest& request, std::string* why) {
        ArmPauseItems();
        return subscribe(request, why);
    };
    return binding;
}

void BindScripts() {
    bindings::Register(bindings::List(top, {}, {}, kAddRefusal));
    bindings::Register(bindings::List(grandBattle, {}, {}, kAddRefusal));
    bindings::Register(bindings::List(stages, {}, {},
                                      "extended stages come on runtime pages; scripts may remove and move the vanilla page's stages"));
    bindings::Register(bindings::List(characters, {}, {},
                                      "extended fighters come on runtime pages; scripts may remove and move the vanilla page's fighters"));
    bindings::Register(TopModeBinding());
    bindings::Register(PauseBinding());
}

}  // namespace

std::vector<int32_t> CharacterPage(const std::vector<uint32_t>& order, const std::vector<uint32_t>& shown,
                                   std::vector<std::string>* notes) {
    std::vector<uint32_t> kept;
    for (const uint32_t id : shown) {
        if (std::find(order.begin(), order.end(), id) == order.end()) {
            if (notes) notes->push_back("list select.characters: character " + std::to_string(id) + " is not on the vanilla page (ignored)");
            continue;
        }
        if (std::find(kept.begin(), kept.end(), id) != kept.end()) continue;
        kept.push_back(id);
    }
    std::vector<int32_t> page(order.size(), -1);
    size_t next = 0;
    for (size_t k = 0; k < order.size(); ++k) {
        const bool stays = std::find(kept.begin(), kept.end(), order[k]) != kept.end();
        if (stays && next < kept.size()) page[k] = static_cast<int32_t>(kept[next++]);
    }
    return page;
}

std::vector<int32_t> StagePage(const std::vector<uint32_t>& order, const std::vector<uint32_t>& shown,
                               std::vector<std::string>* notes) {
    std::vector<int32_t> page(kStageCells, -1);
    page[kRandomCell] = 0x14;
    page[kVariousCell] = 0x15;
    std::vector<uint32_t> kept;
    for (const uint32_t id : shown) {
        if (std::find(order.begin(), order.end(), id) == order.end()) {
            if (notes) notes->push_back("list select.stages: stage " + std::to_string(id) + " is not on the vanilla page (ignored)");
            continue;
        }
        if (std::find(kept.begin(), kept.end(), id) != kept.end()) continue;
        kept.push_back(id);
    }
    size_t next = 0;
    for (uint32_t p = 0; p < order.size() && p < kStagePlaces; ++p) {
        const bool stays = std::find(kept.begin(), kept.end(), order[p]) != kept.end();
        if (stays && next < kept.size()) page[CellOfPlace(p)] = static_cast<int32_t>(kept[next++]);
    }
    return page;
}

void SetWarningSink(std::function<void(const std::string&)> sink) {
    WarningSink() = std::move(sink);
    Warned().clear();
}

void SetPictureResolver(std::function<uint32_t(uint32_t picture)> resolver) { PictureResolver() = std::move(resolver); }

std::vector<ScriptItem> ScriptItems() { return ScriptItemTable(); }

ScriptRows CurrentScriptRows() { return PauseRows().rows; }

}  // namespace mods::points::menu

void mods::points::BindMenu() {
    HookHub::BindSite(site::game_KSTopMenu__SetupMainMenuItems, &menu::SetupMainMenuItemsAdapter, "menu.top@801CCD48",
                      {&menu::top});
    HookHub::BindSite(site::game_KSTopMenu__StateBuildMainMenu, &menu::StateBuildMainMenuAdapter, "menu.top@801D37B4",
                      {&menu::top});
    HookHub::BindSite(site::game_KSTopMenu__StateSlideInMainMenu, &menu::StateSlideInMainMenuAdapter, "menu.top@801D38F8",
                      {&menu::top});
    HookHub::BindSite(site::game_KSBattleMenu__Init, &menu::BattleMenuInitAdapter, "menu.grand_battle@801B04B4",
                      {&menu::grandBattle});
    HookHub::BindSite(site::game_KSBattleMenu__RefreshGameStates, &menu::BattleMenuRefreshAdapter,
                      "menu.grand_battle@801B0234", {&menu::grandBattle});
    HookHub::BindSite(site::game_KSBattleMenu__Resume, &menu::BattleMenuResumeAdapter, "menu.grand_battle@801B03BC",
                      {&menu::grandBattle});
    HookHub::BindSite(site::game_KSBattleMenu__ShowHelpText, &menu::BattleMenuHelpAdapter, "menu.grand_battle@801B171C",
                      {&menu::grandBattle});
    HookHub::BindSite(site::game_KSStageSelect__BuildStageList, &menu::BuildStageListAdapter, "select.stages@801C95CC",
                      {&menu::stages});
    HookHub::BindSite(site::game_KSCharSelect__BuildCellList, &menu::BuildCellListAdapter, "select.characters@801BD518",
                      {&menu::characters});
    HookHub::BindSite(site::game_KSCharSelect__StatePlaceCells, &menu::StatePlaceCellsAdapter, "select.characters@801BF874",
                      {&menu::characters});
    HookHub::BindSite(site::game_KSCharSelectCursor__UpdateRandomPick, &menu::UpdateRandomPickAdapter,
                      "select.characters@801B7850", {&menu::characters});
    HookHub::BindSite(site::game_KSCharSelect__StateRandomFillCpu, &menu::StateRandomFillCpuAdapter,
                      "select.characters@801BE6BC", {&menu::characters});
    HookHub::BindSite(site::game_KSTopMenu__Create, &menu::TopMenuCreateAdapter, "menu.top.mode@801CF608", {&menu::topMode});
    HookHub::BindSite(site::game_KSTopMenu__DispatchMode, &menu::DispatchModeAdapter, "menu.top.auto_save@801CEC28",
                      {&menu::topAutoSave});
    HookHub::BindSite(site::game_KSTopMenu__StateAutoSave, &menu::StateAutoSaveAdapter, "menu.top.auto_save_test@801CE744",
                      {&menu::topAutoSaveTest});
    HookHub::BindSite(site::game_TexMan__Get, &menu::TexManGetAdapter, "menu.texture@802CC200", {&menu::texture});
    HookHub::BindSite(site::game_PauseMenu__BuildItemList, &menu::BuildItemListAdapter, "menu.pause@8015F70C", {&menu::pause});
    HookHub::BindSite(site::game_PauseMenu__Update, &menu::PauseUpdateAdapter, "menu.pause.input@8015FBA8", {&menu::pauseInput});
    HookHub::BindSite(site::game_PauseMenuSelect__Update, &menu::PauseSelectorAdapter, "menu.pause.selector@8015EA5C",
                      {&menu::pauseSelector});
    HookHub::BindSite(site::game_KSMenuCursor__HandleInput, &menu::MenuCursorAdapter, "menu.update@801C19DC", {&menu::update});
    HookHub::BindSite(site::game_KSMenuCursor__ListHandleInput, &menu::SecondListAdapter, "menu.update@801C320C", {&menu::update});
    HookHub::BindSite(site::game_KSCharSelectCursor__Update, &menu::CharSelectAdapter, "menu.update@801B8FD4", {&menu::update});
    HookHub::BindSite(site::game_KSStageSelect__StateInput, &menu::StageSelectAdapter, "menu.update@801C9CCC", {&menu::update});
    HookHub::BindSite(site::game_KSAdvPartySel__StateSelectFighter, &menu::PartySelFighterAdapter, "menu.update@80180EC0",
                      {&menu::update});
    HookHub::BindSite(site::game_PauseMenu__UpdateItemLayout, &menu::PauseLayoutAdapter, "menu.update@8016046C", {&menu::update});
    HookHub::BindSite(site::game_KSAdvWorldMap__StateSelectPoint, &menu::WorldMapAdapter, "menu.update@80176F10", {&menu::update});
    HookHub::BindSite(site::game_KSNameInput__Update, &menu::NameInputAdapter, "menu.update@8016F96C", {&menu::update});
    HookHub::BindSite(site::game_Treasure__Update, &menu::TreasureMainAdapter, "menu.update@801DB1F8", {&menu::update});
    HookHub::BindSite(site::game_TreasureCharData__Update, &menu::TreasureEntriesAdapter, "menu.update@801ED520", {&menu::update});
    HookHub::BindSite(site::game_TreasureCharMenu__Update, &menu::TreasureWheelAdapter, "menu.update@801EF530", {&menu::update});
    HookHub::BindSite(site::game_TreasureScrollMenu__Update, &menu::TreasureScrollAdapter, "menu.update@801DD12C", {&menu::update});
    HookHub::BindSite(site::game_TreasureGallery__Update, &menu::TreasureGalleryAdapter, "menu.update@801DF088", {&menu::update});
    HookHub::BindSite(site::game_Card__Update, &menu::CardCollectionAdapter, "menu.update@801EB908", {&menu::update});
    HookHub::BindSite(site::game_ArenaWindow__Update, &menu::ArenaOpponentAdapter, "menu.update@801DA1EC", {&menu::update});
    HookHub::BindSite(site::game_ConfirmMessage__Update, &menu::ConfirmMessageAdapter, "menu.update@801D62C0", {&menu::update});
    menu::BindScripts();
}
