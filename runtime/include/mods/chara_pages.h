#pragma once

// Runtime pages of the character select (docs/mod-system-phase6.md I10, step 7; design 12.1 item 5, A.4
// select.characters; vault entities/character-select).
//
// The vanilla page stays as the game (and select.characters, mods/points/menu.h) lays it out. The visible extended
// fighters of the character registry (visible = true in character.toml; registry order) fill runtime pages of the same
// grid, 24 fighters a page in cell order (the grid runs down each column; the Versus grid's DATA cells 0x18-0x1B keep
// their cells on every page). Z switches pages in a ring (vanilla page, page 1 .. page n); the select reads no Z (phase 6
// step 6 RQ5: in 801B2D98-801C1218 only A, B, X, Y, held 0x10 and the directions are tested). The switch is taken while no
// cursor is in a list (states 0 and 5 only) and every cursor on the grid rests (not busy, its list's curves at 0). With no
// visible extended fighter there is no runtime page: Z does nothing and every handler runs the layer under it.
//
// How a page is put on the game's screen (RQ8, Ghidra opga, read-only, 2027-01-01):
//   - the cells are work +0x31F88 + 0x2C i (+0 value, +4 picture id, +8 state; count +0x31F80, rows per column
//     +0x31F84), the faces flat sprites work +0x21CC + 0xB4 i of group 5 (TexMan::Open(5, 0xFF) in Create 801C13B4 at
//     801C1478, filled by BUFF/char_sel_main.pac). StatePlaceCells 801BF874 writes a face's index value + 0x38, cell +4 +
//     0x38 for value -1 and state 2, 0x55 ("?") for state 3, the colour 0x7F or 0x14; an extended id + 0x38 is another
//     picture (0x58 is a name). A page writes, per fighter cell, the three words, the face's index and colour, and the
//     no-draw flag 0x2000000 (KSSprite::Draw 801C5CE4 skips the sprite, 801C5D04) for an empty cell; after a Restart
//     (StatePlaceCells from the words still there) the page is laid out again;
//   - group 5's vanilla indexes end at 0xD4 (the Tournament faces id + 0xBD, 801BA548); 0xD5-0xF4 are asked for by no
//     vanilla code (0xF5-0xFE are the costume picker's labels). The runtime tier of TexMan::Get 802CC200
//     (mods/texman_runtime.h) serves kFaceBase + cell (0xD5-0xEC: the face of the fighter in that cell of the page shown)
//     and kNameIndex + side (0xED, 0xEE: the name plate of that side) from records of its own in mod RAM, or the base's
//     records of group 5; lookups from TexMan's own code (TexMan::LoadGroup 802CCE24, the unpack) are not answered;
//   - KSCharSelectCHGraph::SetCharacter 801B2D98(graph, id, state) writes the portrait group 6 index id (+0x44 / +0x4C;
//     group 6 is char_sel_cos_def.pac, one picture per vanilla fighter) and the name plate work +0x31E18 + 0xB4 side
//     index id + 0x56 (801B2E5C / 801B2FC8). A wrap moves both for an extended id: the portrait to its base's picture of
//     group 6, the name to kNameIndex + side (its own name picture) or the base's name (0x56 + base);
//   - the costume pictures: LoadCostumePac 801BA25C would open group 0xD + id and keep flags at work +0x18 + 4 id and
//     +0x78 + 4 attr, which for an id from 0x20 lie on other fields of the work (id 0x20's loaded flag is id 8's done
//     flag). For an extended id the runtime loads BUFF/char/char_sel_<code>.pac (the canonical x<id> name, step 2) into
//     its own group PackGroup(id) (0x48 + i, past the 72 vanilla slots of texman.slots): TexMan::Open(group, 0xFF), the
//     game's FsmArchive::SetExtTypeCallback(0x21, OnCostumePacLoaded 801BA120, work) and SnFileLoad::Load(path, 1) with
//     the side's pending flag +0x32718 + 4 side and handle +0x32720 + 4 side (KSCharSelect::Update clears both when the
//     load is done, 801C04D0-801C0510). A wrap of OnCostumePacLoaded sends the pack's entries to that group
//     (TexMan::LoadGroup(entry, &word): low half the group, high half 0) for a load the runtime started, and runs the
//     game's body otherwise. In the costume list (UpdateGrid state 2; the game's own write at 801B7460 needs
//     TexMan::IsOpened(id + 0xD)) the portrait graph gets the group and costume k's picture k with the game's cross fade
//     (when the costume picker took the list, the picture of the costume on the cursor's row: costume_picker::RowPicture,
//     P219; logged "[mods] chara pages: P1 portrait of <costume> (row r): group 0x48 picture 0x10");
//     ReleaseResources 801B9984 (which closes groups 0xD-0x24 only) closes the runtime's groups first.
//   - A on a runtime cell goes through the game's HandleDecide 801B59AC (value >= 0x20 is a fighter by the split quirk of
//     801B5A28): ChooseCharacter(cursor, value). A locked cell (value -1) gives sound 6, as a locked vanilla cell.
//   - Y (UpdateRandomPick 801B7850) draws a vanilla id and stores FindItemByValue's index unchecked, so on a runtime page
//     the runtime drops Y from the pad's trigger word for the frame (logged once).
// The switch refreshes the cell under each resting cursor the game's way (the list's arrival flag +0x10 = 1:
// KSMenuCursor::ListUpdate 801C3344 reports it and the cursor update calls ShowCellCharacter 801B419C), and plays the
// cursor sound (Sound::Play 80231A20(0, 2)).
//
// Pictures: the face from character.toml's [files.menu] face (a PNG, fitted to the game's 40 x 47 faces, GX RGBA8), else
// the base's face (group 5 index 0x38 + base; the template vanilla:luf's without a base); the name from [files.menu]
// name (a PNG at its own size, at most 512 x 128), else the text service's picture of `name` (only while the pause font
// is in guest RAM, which the character select does not load), else the base's name picture. The portrait in the grid is
// the base's (group 6); the costume list shows the fighter's char_sel pack. The page indicator ("Z  Fighters 2 / 2",
// above the grid) is drawn by the runtime over the game's picture (chara_pages_overlay.cpp); the bundled mouse-menus
// clicks it (Indicator()), which presses Z.
//
// Logged: "[mods] chara pages: <n> visible extended fighter(s) on <p> runtime page(s): ..." at boot; "[mods] chara
// pages: character select 0x..., <p> runtime page(s); 0x20 state 0, ..." when the select builds its cells; "[mods] chara
// pages: page <k> of <p>: cells 0:0x20/1 1:-1/2 ..." on each switch (value / state per fighter cell); "[mods] chara
// pages: P<n> loads the costume pack of 0x20 <string id>: BUFF/char/char_sel_x20.pac into group 0x48" when LoadCostumePac
// runs for an extended fighter.

#include <cstdint>
#include <string>
#include <vector>

struct CpuContext;

namespace mods::chara_pages {

inline constexpr uint32_t kFighterCells = 24;
inline constexpr uint32_t kFirstExtended = 0x20;
inline constexpr int32_t kGroup = 5;
inline constexpr int32_t kFaceBase = 0xD5;   // group 5: the face of page cell c at 0xD5 + c (0xD5-0xEC)
inline constexpr int32_t kNameIndex = 0xED;  // group 5: the name plate of side s at 0xED + s (0xED, 0xEE)
inline constexpr int32_t kGameFaceBase = 0x38, kGameNameBase = 0x56, kQuestionFace = 0x55;
inline constexpr uint32_t kFaceWidth = 40, kFaceHeight = 47;  // char_sel_main.pac's faces
inline constexpr uint32_t kStateEmpty = 4;  // an empty cell (as select.characters' hidden cell: counted, no target)

// The extended ids the registry gives (0x20-0x3F, then 0x60-0x7F) and the TexMan group of a fighter's costume pack:
// 0x48 + i for the i-th extended id (0x48-0x87; the party select's 0x88 + i, design 8.3, comes after). -1 otherwise.
int32_t PackGroup(uint32_t id);

// A visible extended fighter and its state in the save record (KSRecordQuery::GetCharaState 80193908: 0 / 1 open, 2
// locked, 3 / 4 "?").
struct Fighter {
    uint32_t id = 0;
    uint32_t state = 0;
};

// One fighter cell of a runtime page: the words the game reads and the fighter it shows (-1: none).
struct Cell {
    int32_t value = -1;    // +0: the id when open, -1 otherwise (A refused)
    int32_t picture = -1;  // +4: the id when open or locked, -1 for "?" and empty
    uint32_t state = kStateEmpty;  // +8: 1 open, 2 locked, 3 "?", 4 empty
    int32_t fighter = -1;  // the id shown (open, locked or "?"), -1 for an empty cell
};

// Runtime pages for `count` fighters: ceil(count / 24); 0 for none.
uint32_t PageCount(size_t count);
// The 24 fighter cells of runtime page `page` (1 .. PageCount): fighters (page - 1) * 24 .. in cell order.
std::vector<Cell> Page(const std::vector<Fighter>& fighters, uint32_t page);
// The next page of the ring 0 (vanilla), 1 .. pages.
uint32_t NextPage(uint32_t page, uint32_t pages);
// The cells of a grid of `count` cells with `rows` per column that hold fighters (the Versus grid's seventh row holds
// the DATA cells 0x18-0x1B): 0-23 without it, the 24 cells with c % 7 != 6 with it. Empty for another shape.
std::vector<uint32_t> FighterCells(uint32_t count, uint32_t rows);

// ---- the product's glue (chara_pages.cpp) ----

// Before the Hook Hub freezes (mods::Boot): the runtime-tier handlers on BuildCellList 801BD518, StatePlaceCells
// 801BF874, KSCharSelectCursor::Update 801B8FD4, KSCharSelectCHGraph::SetCharacter 801B2D98, OnCostumePacLoaded
// 801BA120, ReleaseResources 801B9984 and the pictures module of TexMan::Get. Each runs the layer under it alone while
// there is no page.
void Attach();
// After the character plan (mods::Boot, PlanCharacters): the visible extended fighters of the live registry and their
// pictures. Returns the report note ("" with none).
std::string Configure();

// From the costume picker's handlers (mods/costume_picker.cpp owns the runtime tier of both sites):
//   LoadCostumePac 801BA25C(work, id, side): true when the runtime took the call (an id from 0x18; an extended fighter's
//   pack goes to its own group, any other such id loads nothing), false for the game's body;
//   UpdateGrid 801B6E40(cursor) after the layers under it: the costume list's portrait and name of an extended fighter.
bool LoadCostumePac(CpuContext* cpu, uint32_t work, uint32_t id, uint32_t side);
//   after the game's body of LoadCostumePac for a vanilla id: that load, so OnCostumePacLoaded tells the two apart;
void AfterGameLoad(uint32_t work, uint32_t id, uint32_t side);
void AfterUpdateGrid(uint32_t cursor);

// The page indicator for the overlay and the pointer adapter (thread-safe): shown while a character select with
// runtime pages took input in the last 0.2 s. The rectangle is a fraction of the game's picture (x0, y0, x1, y1).
struct Indicator {
    bool shown = false;
    uint32_t work = 0;    // the character select's work
    uint32_t page = 0, pages = 0;
    float box[4] = {0, 0, 0, 0};
};
Indicator Current();
// The overlay thread (settings_overlay.cpp, in the ImGui frame; chara_pages_overlay.cpp): draws the indicator while
// Current().shown, unless the F10 bar or a prompt is open.
void DrawIndicator(bool overlayOpen);

}  // namespace mods::chara_pages
