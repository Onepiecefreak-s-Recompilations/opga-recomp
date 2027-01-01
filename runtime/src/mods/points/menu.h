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
//   menu.top                 list            KSTopMenu::SetupMainMenuItems 801CCD48(work), after the game copied the
//                                            record's five {id, state} pairs (+0x15D8) into the work items (+0x4940,
//                                            0x2C each: id +0, state +8); called by Create 801CF608 and
//                                            RefreshAfterCardLoad 801CEBD0. Entries "top.<name>" (mods/menu_entries.h);
//                                            an entry a subscriber removes is hidden. The adapter permutes only the
//                                            items' words +0 / +8 (shown entries first, hidden ones last with state 0,
//                                            which the cursor steps over), sets sprite flag 0x2000000 (not drawn) on
//                                            the label models of the hidden slots (+0x1C20 + 0xB4 k) and puts the
//                                            label textures on again (ListRefreshItemTextures 801C3178) when the scene
//                                            exists and a slot's id changed. Never the record. Two more sites keep the
//                                            menu consistent: after StateBuildMainMenu 801D37B4 the help table
//                                            (+0x4B98, 0x14 per slot) gets word 0 = id + 1 for each slot and the shown
//                                            line is set again (HelpSetText 801C4C90); before StateSlideInMainMenu
//                                            801D38F8 "cursor on Grand Battle" (+0x20, set by ReactivateMainMenu
//                                            801CD9BC) is cleared when slot 1 does not hold id 1, so slot 0 is selected.
//   menu.grand_battle        list            KSBattleMenu::Init 801B04B4() (work = *(task r3 + 0x14) after it) and
//                                            RefreshGameStates 801B0234(task): the record's six pairs (+0x1600) in the
//                                            items +0xEA4. Entries "grand_battle.<name>"; the same permutation, the
//                                            flag on the label models +0x28FC + 0xB4 k (again after Resume 801B03BC,
//                                            whose SetupSprites 801AD17C resets them: a slot of state 0 is hidden), the
//                                            label texture 0x58 + id again (KSSprite::SetNodeTexture 801C515C) when a
//                                            loaded slot's id changed, and after ShowHelpText 801B171C entries 0-5 of
//                                            the help table +0x87C get word 0 = id + 1 (ScrollTelop::SetText 8019A670
//                                            again). Saves are untouched (E7).
//   select.stages            list            KSStageSelect::BuildStageList 801C95CC(work) (A.4; phase 5 step 8, H11): the
//                                            vanilla page's 20 stage cells in place order (places 0-9 and 12-21 of the
//                                            11 x 2 grid; RANDOM and VARIOUS stay at places 10 / 11), ids "vanilla:<code>"
//                                            (the stage registry's string ids), entry = the stage id. After the base (22
//                                            items of 0x2C at work +0x1864: +0 value, -1 locked, +4 the dark icon's id, +8
//                                            state 1 open / 2 locked / 3 "?") the adapter lays the page out again: a
//                                            removed stage leaves its cell empty in place (value -1, state 4, icon sprite
//                                            +0x77C + 0xB4 i flagged 0x2000000, which KSSprite::Draw 801C5CE4 skips and
//                                            StatePlaceIcons / StateIconsAppear never clear); the stages left fill the
//                                            other cells in the list's order, each with its own item words (a locked one
//                                            stays locked). State 4 keeps the cell counted by CountActiveItems 801C4BBC,
//                                            so the grid's left / right wrap (ListMoveHorizontal 801C3B58 wraps by that
//                                            count) stays the game's; the D-pad cursor may rest on an empty cell, where A
//                                            is refused like on a locked stage (value -1, sound 6), and the pointer
//                                            adapter steps over it (states 0 and 4). Adds are refused (extended stages
//                                            come on runtime pages, step 9). When the settings block (work +0x2308) asks
//                                            for a fixed stage (+0xE8 = 0) that is no longer on the page, +0xE8 becomes 2
//                                            (the cursor starts on RANDOM: StateSetupCursor 801C9FE4 would store
//                                            FindItemByValue's -1 as the index). With no subscriber the base runs alone.
//   select.characters        list            KSCharSelect::BuildCellList 801BD518(work) (A.4; phase 6 step 6, I10): the
//                                            vanilla page's 24 fighter cells in cell order (the grid runs down each
//                                            column; the Versus grid's DATA row 0x18-0x1B is not an entry and stays),
//                                            ids "vanilla:<code>" (the character registry), entry = the character id.
//                                            After the base (cells of 0x2C at work +0x31F88: +0 value, -1 locked, +4
//                                            the picture's id, +8 state 1 open / 2 darkened / 3 "?"; count +0x31F80) the
//                                            adapter lays the page out as select.stages does: a removed fighter leaves
//                                            its cell empty in place (value -1, +4 -1 so a cursor resting there shows
//                                            the "?" portrait and no name, state 4, face sprite +0x21CC + 0xB4 i flagged
//                                            0x2000000), the fighters left fill the other fighter cells in the list's
//                                            order with their own words. Two more sites keep it: after
//                                            KSCharSelect::StatePlaceCells 801BF874 the flag is set again on the empty
//                                            cells (Restart 801C0E80 runs SetupSprites, which rewrites the face flags,
//                                            and places the cells again without BuildCellList); before
//                                            KSCharSelectCursor::UpdateRandomPick 801B7850 (Y) the rand seed
//                                            (0x803F8488) skips the draws that would pick a hidden open fighter, whose
//                                            cell FindItemByValue could not find; after
//                                            KSCharSelect::StateRandomFillCpu 801BE6BC (the Tournament's "Leave it to
//                                            CPU", phase 6 step 5) each entrant the roll committed as a hidden open
//                                            fighter (block +0x108 + 0x64 n) is drawn again among the open fighters
//                                            shown (the game's rand), with costume 0 and its face (+ (n + 0xD) x 0xB4
//                                            + 0x238 = id + 0xBD). When neither a side's start fighter
//                                            (block +4 / +0x68) nor its default (*(work +0x39F70) + 0 / 0xC, the menu
//                                            work +0x7AC) is on the page, the default becomes the first open fighter
//                                            shown (StateCreateCursors 801BF388 would store -1). A page with no open
//                                            fighter is refused (a warning; the game's page stays). Adds are refused
//                                            (extended fighters come on runtime pages, step 7). With no subscriber the
//                                            four sites run the base alone.
//   menu.texture             provider        TexMan::Get 802CC200(group, index): the texture record of a picture
//                            (key: group << 16 | index, s16 each)  (*(*TexManSlot(group)) + index * 0x18, texman.slots);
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
//
// Script bindings (docs/mod-system-phase3.md step 7, F6, F14; mods/script_bindings.h):
//   menu.top, menu.grand_battle   list, no context fields: a script gets list:ids() (the ids as the subscribers before it
//                                 left them), contains, remove and move. Adds are refused ("adding entries comes with mod
//                                 screens"): the refused call returns false and is logged, the script goes on. The
//                                 subscribers run in tier order: content/remove.toml's runtime:hidden-content first, the
//                                 bundled mods, then the scripts in load order; Arrange's rules (mods/menu_entries.h:
//                                 one entry shown at least, every id once) apply to what the last one left.
//   menu.top.mode                 bound as an event (read-only use): `mode`, the mode KSTopMenu::Create opens in after
//                                 the C++ subscribers' filters (credits-skip). Scripts read it; they cannot change it.
//   select.stages                 list, no context fields: ids(), contains, remove and move (adds refused).
//   select.characters             list, no context fields: ids(), contains, remove and move (adds refused).
//   menu.pause                   list (phase 3 step 9, F14: the one list scripts may add to), field `mode` (the
//                                 battle mode, battle parameter block +4). The ids are "item.<type>" for the game's items
//                                 (and cheats-menu's "cheats-menu.cheats"); a script may remove and move them and add
//                                 its own: list:add(id, { label = picture or text, on_select = function }, anchor). The
//                                 label is a text service picture (opga.text.label; a string goes through it). The item
//                                 is the game's type 9 in its slot; the draw's table entry 9 (0x803118CA, read only by
//                                 PauseMenu::Draw 801605B0 as part of the word at 0x803118C8) becomes key 0xB:0x10F, and
//                                 its provider resolves each call to the item of the row being drawn: the draw fetches
//                                 the title 0xB:0x22 first (the provider of 0x22 only marks that and calls the game),
//                                 then the highlighted row, then the others in slot order skipping it (Ghidra opga,
//                                 read-only). A on the item (the game's A conditions: +0xE8 == 0, +0xF0 != 0, +0xE4 == 0,
//                                 trigger 0x8000 without START, the cursor sprite pack loaded, 8016E890) plays the
//                                 confirm sound (800A6040(1), 800A75A8(0, 1)), hides this frame's input from the game
//                                 (TakeInput) and runs on_select on the game fiber (scripts::bindings::RunCallback),
//                                 logging "[mods] menu.pause: '<id>' selected". The list keeps at most 8 rows: scripted
//                                 items past the 8th are left out (a note); a list left empty keeps the game's list (a
//                                 warning: the cursor loop needs one row). The slots after the list's end get -1.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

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
    bool takeInput = false;  // menu.pause.input: set by TakeInput()
    // menu.pause.input only: the pause menu's base does not see this frame's pad words (the paused player's trigger +8
    // and repeat +0x10 read as 0 for the call and are put back after it), so a subscriber that acted on A keeps the
    // game from acting on it too (the game plays sound 6 for an A on a type without a case).
    void TakeInput() { takeInput = true; }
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

struct BattleMenu {
    CpuContext* cpu;
    uint32_t work;  // KSBattleMenu work (task +0x14)
};

using TopList = ListPoint<TopMenu, uint32_t>;          // entries: the game's entry ids (mods/menu_entries.h)
using GrandBattleList = ListPoint<BattleMenu, uint32_t>;

struct StageSelect {
    CpuContext* cpu;
    uint32_t work;  // r3: KSStageSelect work (task +0x14)
};
using StageList = ListPoint<StageSelect, uint32_t>;   // entries: stage ids of the vanilla page's cells

// The vanilla page's layout (select.stages): the 22 cells in item order, each the stage id it shows, -1 for an empty
// cell, 0x14 / 0x15 for RANDOM / VARIOUS. "order" is the game's place order (the table stage.select_order as the game reads it, 20 ids);
// "shown" the stage ids the list's subscribers left, in their order. Stages of "order" not in "shown" leave their cell
// empty; the others fill the remaining cells in the order of "shown". Ids in "shown" that are not in "order", and repeats,
// are dropped (with a note each in notes).
std::vector<int32_t> StagePage(const std::vector<uint32_t>& order, const std::vector<uint32_t>& shown,
                               std::vector<std::string>* notes = nullptr);

struct CharSelect {
    CpuContext* cpu;
    uint32_t work;  // r3: KSCharSelect work (task +0x14)
};
using CharacterList = ListPoint<CharSelect, uint32_t>;  // entries: character ids of the vanilla page's fighter cells

// The vanilla page's fighter cells (select.characters): "order" the character id of each fighter cell in cell order (24,
// the DATA cells left out), "shown" the ids the subscribers left in their order. The answer has one word per fighter
// cell: the id it shows, -1 for an empty cell. Fighters of "order" not in "shown" leave their cell empty; the others
// fill the remaining cells in the order of "shown". Ids not in "order", and repeats, are dropped (a note each).
std::vector<int32_t> CharacterPage(const std::vector<uint32_t>& order, const std::vector<uint32_t>& shown,
                                   std::vector<std::string>* notes = nullptr);

extern TopList top;                                      // "menu.top"
extern GrandBattleList grandBattle;                      // "menu.grand_battle"
extern StageList stages;                                 // "select.stages"
extern CharacterList characters;                         // "select.characters"
extern FilterPoint<TopMenuCreate, uint32_t> topMode;     // "menu.top.mode"
extern FilterPoint<TopMenu, bool> topAutoSave;           // "menu.top.auto_save"
extern PhasedFilterPoint<TopMenu> topAutoSaveTest;       // "menu.top.auto_save_test"
extern TexturePoint texture;                             // "menu.texture"
extern PauseList pause;                                  // "menu.pause"
extern EventPoint<PauseTask> pauseInput;                 // "menu.pause.input"
extern PhasedFilterPoint<PauseTask> pauseSelector;       // "menu.pause.selector"
extern EventPoint<Update> update;                        // "menu.update"

// A warning a list adapter finds while the game runs (the subscribers of menu.top or menu.grand_battle left no entry to
// show, so the game's list is kept): it goes to the hub's notes and to this sink. mods::Boot points the sink at the
// report (mods::RecordRuntimeLine); a test at its own capture; empty, the notes only (phase 3 step 7).
void SetWarningSink(std::function<void(const std::string&)> sink);

// The record of a text service picture (mods/text_service.h Record; 0 when it cannot be drawn), for menu.pause's
// scripted rows. text::Arm sets it; unset, a scripted item is left out of the list.
void SetPictureResolver(std::function<uint32_t(uint32_t picture)> resolver);

// menu.pause's scripted items (phase 3 step 9): the entry value of a script's item is kScriptItemTag | its index in the
// item table; the game's slot holds type kScriptItemType (no case in the dispatch 8015FBA8, table entry 9 of the draw).
inline constexpr uint32_t kScriptItemTag = 0x80000000u;
inline constexpr uint32_t kScriptItemType = 9;
struct ScriptItem {
    uint32_t picture = 0;   // text service picture id
    int64_t callback = 0;   // scripts::bindings callback id (0: none)
};
std::vector<ScriptItem> ScriptItems();  // tests and the report
// The scripted item in each slot of the pause menu built last (-1: none or a game item), and that menu's work.
struct ScriptRows {
    uint32_t work = 0;
    int32_t item[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    std::string id[8];
};
ScriptRows CurrentScriptRows();

}  // namespace mods::points::menu
