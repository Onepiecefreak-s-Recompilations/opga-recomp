// Group menu (mods/points/menu.h): the top menu's mode and auto-save test, the texture lookup, the battle pause menu's
// item list, input and selectors, and menu.update on the per-frame process of each screen (the sea map's is in group
// adventure, which fires adventure.map.idle first).
#include "mods/points/menu.h"

#include "memory.h"
#include "mods/points/points.h"
#include "mods/sites.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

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

// Nothing after the item switch of 8015F70C calls out; the rest of the function only lays the rows out, and its one
// caller PAUSE_MENU_Init 80160CC0 reads them after the return.
void BuildItemListAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    Sites::Base(site::game_PauseMenu__BuildItemList)(cpu);
    if (work == 0) return;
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
    std::vector<uint32_t> types;
    for (const auto& item : items) types.push_back(item.entry);
    if (types == vanilla) return;
    if (types.size() > kPauseMaxItems) {
        HookHub::Note("list menu.pause: " + std::to_string(types.size()) + " items, the pause menu holds " +
                      std::to_string(kPauseMaxItems) + "; the game's list is kept");
        return;
    }
    for (size_t i = 0; i < types.size(); ++i) Memory::Write32(work + kPauseItems + 4 * static_cast<uint32_t>(i), types[i]);
    Memory::Write16(work + kPauseCount, static_cast<uint16_t>(types.size()));
    LayOutPauseRows(work, static_cast<int>(types.size()));
}

void PauseUpdateAdapter(CpuContext* cpu) {
    PauseTask ctx{cpu, cpu->gpr[3]};
    pauseInput.Fire(ctx);
    Sites::Base(site::game_PauseMenu__Update)(cpu);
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

}  // namespace
}  // namespace mods::points::menu

void mods::points::BindMenu() {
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
}
