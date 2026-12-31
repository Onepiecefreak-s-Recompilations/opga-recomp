#pragma once

// Group menu of Appendix A.3: screens, lists, dialogs (vault: entities/menu-framework, entities/top-menu,
// entities/battle-pause-menu-and-cheats, references/menu-texture-groups).
//
//   menu.top.mode            filter (u32)    KSTopMenu::Create 801CF608(2, mode): the mode the top menu opens in (r4;
//                                            4 the credits, 6 the main menu ...).
//   menu.top.auto_save       filter (bool)   KSTopMenu::DispatchMode 801CEC28(work): whether the main menu (mode
//                                            +0x50E8 == 6) runs the game's auto-save test 801CE744 when it opens after
//                                            the credits (work +0x10 set by mode 4 at 801CEC98). The game skips it
//                                            there and opens at once (801CE634; vanilla false); true sets +0x1AB8
//                                            bit 0 and the state +0x5318 to the test, as for every other way in.
//   menu.top.auto_save_test  filter (phased) KSTopMenu::StateAutoSave 801CE744(work): the test (Auto Save on and the
//                                            record changed: card task 8007C488(3)); the task it starts reaches
//                                            card.task.start between the halves.
//   menu.texture             provider        TexMan::Get 802CC200(group, index): the texture record of a picture
//                            (key: group << 16 | index, s16 each)  (*(*(0x803E3248 + 4 * group)) + index * 0x18);
//                                            vanilla() runs the lookup.
//   menu.pause               list            PauseMenu::BuildItemList 8015F70C(work): the battle pause menu's item
//                                            types (work +0x310, count s16 +8, room for 8), ids "item.<type>". When the
//                                            list changed the adapter writes it back and lays the rows out again as the
//                                            base does (8015FA58-8015FAE8): f5 = 0.01 + *(0x80311874), row i of
//                                            0 .. count + 1 at +0xC + 8i = {x, f5 i - 0.5 f5 (count + 1)}, row 0's
//                                            y lifted by 0.05. A list of more than 8 is refused (reported).
//   menu.pause.input         event           PauseMenu::Update 8015FBA8(task), each frame before the item dispatch
//                                            (an entry's A, work = task +0x14).
//   menu.pause.selector      filter (phased) PauseMenuSelect::Update 8015EA5C(task): the pause menu's selectors
//                                            (work = task +0x14: +0 player, +0xC cursor, +0x18 / +0x1C state, entries
//                                            {action, message, enabled} of 0xC at +0x4F8). A before half may take this
//                                            frame's input away from the base (pad words 0x80392430 + 0x34 player:
//                                            +8 trigger, +0x10 repeat), an after half puts it back.
//   menu.update              event (key: screen)  the per-frame process of each screen, with the screen's r3 (`work`),
//                                            before the base, except KSMenuCursor::HandleInput (after it: the base
//                                            clears the list's change bits). On the sea map the action ReplaceFrame()
//                                            (menu.pick's cursor glide 801A3B88 has replaced the idle state) skips
//                                            the idle state's base for this frame. Bundled mod mouse-menus.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::menu {

struct TopMenuCreate {
    CpuContext* cpu;
};

struct TopMenu {
    CpuContext* cpu;
    uint32_t work;  // r3: KSTopMenu work
};

struct Texture {
    CpuContext* cpu;
    int32_t group;  // r3 (s16)
    int32_t index;  // r4 (s16)
};
using TexturePoint = ProviderPoint<uint32_t, Texture, uint32_t>;  // returns the record's guest address
inline uint32_t TextureKey(int32_t group, int32_t index) {
    return static_cast<uint32_t>(static_cast<uint16_t>(group)) << 16 | static_cast<uint16_t>(index);
}

struct Pause {
    CpuContext* cpu;
    uint32_t work;  // r3: the pause menu's work
};
using PauseList = ListPoint<Pause, uint32_t>;  // entries: pause item types

struct PauseTask {
    CpuContext* cpu;
    uint32_t task;  // r3: the task (work = task +0x14)
};

enum class Screen : uint8_t {
    MenuCursor,       // KSMenuCursor::HandleInput 801C19DC (list work): adventure menus, party select, status ...
    SecondList,       // KSMenuCursor::ListHandleInput 801C320C (list)
    CharSelect,       // KSCharSelectCursor::Update 801B8FD4 (task)
    StageSelect,      // KSStageSelect::StateInput 801C9CCC (work)
    PartySelFighter,  // KSAdvPartySel::StateSelectFighter 80180EC0 (work)
    Pause,            // PauseMenu::UpdateItemLayout 8016046C (task)
    SeaMap,           // KSAdventureMap::UpdateFreeSail 801A4AE4 (work; fired by group adventure after adventure.map.idle)
    WorldMap,         // KSAdvWorldMap::StateSelectPoint 80176F10 (work)
    NameInput,        // KSNameInput::Update 8016F96C (task)
    TreasureMain,     // Treasure::Update 801DB1F8 (task)
    TreasureEntries,  // TreasureCharData::Update 801ED520 (task)
    TreasureWheel,    // TreasureCharMenu::Update 801EF530 (task)
    TreasureScroll,   // TreasureScrollMenu::Update 801DD12C (task)
    TreasureGallery,  // TreasureGallery::Update 801DF088 (task)
    CardCollection,   // Card::Update 801EB908 (task)
    ArenaOpponent,    // ArenaWindow::Update 801DA1EC (task)
    ConfirmMessage,   // ConfirmMessage::Update 801D62C0 (task)
};

struct Update {
    CpuContext* cpu;
    Screen screen;
    uint32_t work;          // the screen function's r3
    bool replaced = false;  // set by ReplaceFrame()
    // Sea map only: menu.pick moved the cursor itself and pointed the map's state at the glide, so the idle state's
    // base does not run this frame.
    void ReplaceFrame() { replaced = true; }
};

extern FilterPoint<TopMenuCreate, uint32_t> topMode;     // "menu.top.mode"
extern FilterPoint<TopMenu, bool> topAutoSave;           // "menu.top.auto_save"
extern PhasedFilterPoint<TopMenu> topAutoSaveTest;       // "menu.top.auto_save_test"
extern TexturePoint texture;                             // "menu.texture"
extern PauseList pause;                                  // "menu.pause"
extern EventPoint<PauseTask> pauseInput;                 // "menu.pause.input"
extern PhasedFilterPoint<PauseTask> pauseSelector;       // "menu.pause.selector"
extern EventPoint<Update> update;                        // "menu.update"

}  // namespace mods::points::menu
