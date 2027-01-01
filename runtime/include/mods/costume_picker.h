#pragma once

// The character select's costume picker, random pick and Tournament roll (mod system phase 6 step 5,
// docs/mod-system-phase6.md I6 and step 5; design 12.2.8 "Pickers"; vault entities/character-select "Costumes" and "The
// fighter select's costume list"). The game's list is built for five: five 0x2C-byte items per side at work +0x32730 +
// 0xDC x side (+8 selectable, +0x1C / +0x20 the cursor point), five flat label sprites at work + (5 x side + 0x457) x
// 0xB4 + 0x228 (texture group 5, index k + 1: "1P"-"5P"), item k is costume k, and the chosen costume is the item index
// (menu block +8 + 0x64 x side; HandleDecide 801B59AC case 2 at 801B5D74). Runtime-tier wraps (select.costume_list,
// select.costume_pac, A.17) take a fighter whose offered list differs from the game's (costume.list filtered by
// costume.owned, in list order, against the owned vanilla costumes in index order): an added costume, a reordered or
// removed one, a different owned answer. For any other fighter every handler runs the layer under it alone.
//
//   ShowCostumeList 801BE158(work, side)        the rows of the window: the list is placed (Place) so the side's costume
//                                               (block +8) is shown; the base lays out min(5, n) rows (its
//                                               GetCostumeFlags call, lr 801BE1B4, answers rows 0 .. min(5, n) - 1), then
//                                               each label sprite gets its row's label: a costume's files.label_picture
//                                               (a PNG drawn the game's label height high, LabelSize) at group 5 index
//                                               0xF5 + 5 x side + row; else a vanilla costume c of the fighter its own
//                                               picture 5 / c + 1; else costume.label's text as a text service picture at
//                                               that index; else (no picture: the select loads no font) its base's label.
//   HideCostumeList 801BDD34                    the same rows vanish (its GetCostumeFlags call, lr 801BDD98).
//   OpenCostumeList 801B3F68(work, cursor, r5)  the base runs with block +8 = the costume's row (it sets the cursor's
//                                               selected item, cursor +0xB4, and its point from it), then block +8 is the
//                                               costume again and the list's count (cursor +0xC0) the rows.
//   UpdateGrid 801B6E40(cursor), state 2        up / down (pad repeat word +0x10 of the cursor's port, 0x81 / 0x102; port
//                                               1's too in the Tournament) past the window's edge scrolls it: the press
//                                               is taken from the base for the frame, the labels move, the portrait takes
//                                               the new row's picture the way the base does (graph +0x3C / +0x44 / +0x4C,
//                                               the cross-fade), sound 2. A wrap (the base's move from the last row to
//                                               the first, or back) moves the window to the list's start or end. After
//                                               the base moved the cursor, the portrait index it wrote (the row) becomes
//                                               the costume's picture: a vanilla costume c its index c in group 0xD + id,
//                                               a costume with a select_picture 0x10 + index - 5 (served by TexMan::Get),
//                                               else its base's. When A decided (the state left 2 for 3 or 5), block +8
//                                               is the row's costume index.
//   GetCostumeFlags 80193574(out, c)            the answers above; for the random pick (lr 801B7A24) and the Tournament
//                                               roll (lr 801BE734) of such a fighter the five words are 1 0 0 0 0, so the
//                                               game's draw (rand() % 5 until owned) ends on its first try; the handlers
//                                               below draw the costume.
//   UpdateRandomPick 801B7850(cursor)           after the base (select.characters' seed skip is the layer under it) on a
//                                               frame that drew: block +8 of the side = a costume of the offered list,
//                                               drawn with the game's rand (seed 0x803F8488). HandleDecide's
//                                               ChooseCharacter 801B58E4 sets block +8 = 0 again when the player presses
//                                               A, as in the game: only the Tournament roll's costume reaches a battle.
//   StateRandomFillCpu 801BE6BC(work)           after the base (select.characters' hidden-fighter redraw is the layer
//                                               under it): each entrant the roll committed (block +0x108 + 0x64 x n, +0
//                                               id, +4 costume) of such a fighter gets a drawn costume.
//   LoadCostumePac 801BA25C(work, id, side)     select.costume_pac: an id from 0x18 goes to the runtime pages (step 7,
//                                               mods/chara_pages.h: an extended fighter's pack in its own group 0x48 + i,
//                                               another id loads nothing); UpdateGrid's handler ends with the pages'
//                                               portrait of an extended fighter's costume list (chara_pages::AfterUpdateGrid),
//                                               which asks RowPicture for the picture of the costume on the cursor's row
//                                               when the picker took that list (P219).

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mods::costume_picker {

inline constexpr uint32_t kRows = 5;

// The rows shown: list positions top .. top + rows - 1 of `size`.
struct Window {
    uint32_t top = 0, rows = 0, size = 0;
};
// The window over `size` rows that shows position `pos`: `previous` when it has the same size and shows pos, else the
// first window that does (pos at the bottom row when it is past the first five).
Window Place(uint32_t size, uint32_t pos, const std::optional<Window>& previous = std::nullopt);

// One up (-1) or down (+1) press with the cursor on `row`: scrolled = the runtime moves the window and the base must
// not move the cursor; otherwise the base moves (or wraps) the cursor and the window's top becomes `top`.
struct Step {
    uint32_t top = 0;
    bool scrolled = false;
};
Step Move(const Window& window, uint32_t row, int direction);

// rand 80226D54: seed = seed x 0x41C64E6D + 0x3039, the result (seed >> 16) & 0x7FFF; Draw returns it % count.
uint32_t Draw(uint32_t& seed, uint32_t count);

// The portrait index of an added costume's own select picture in group 0xD + id (past the five pictures of the pack;
// TexMan::Get has no bound, KSSprite::Draw takes an index below 0xFF); nullopt past the range.
std::optional<uint32_t> PortraitIndex(uint32_t costumeIndex);
inline constexpr uint32_t kPortraitBase = 0x10;
inline constexpr uint32_t kLabelBase = 0xF5;  // group 5 indexes 0xF5 .. 0xFE: the labels of rows past the vanilla pictures

// The size a label picture (files.label_picture, width x height) is drawn at: the game's label height (char_sel_main.pac's
// "1P"-"5P" are 32 x 29), its width scaled with it and at most kLabelMaxWidth (the labels start at x 0.2 of the 512-pixel
// picture, the grid at 0.41). A picture without a size gives 0 x 0.
struct Size {
    uint32_t width = 0, height = 0;
};
inline constexpr uint32_t kLabelWidth = 32, kLabelHeight = 29, kLabelMaxWidth = 104;
Size LabelSize(uint32_t width, uint32_t height, uint32_t gameHeight = kLabelHeight);

// Whether the offered list (costume indexes in list order) differs from the game's (the owned vanilla indexes in order).
bool Differs(const std::vector<uint32_t>& offered, const std::vector<uint32_t>& vanilla);

// Before the Hook Hub freezes (mods::Boot): the runtime-tier handlers above and the pictures module of the
// TexMan::Get runtime tier (mods/texman_runtime.h).
void Attach();

// The portrait of the costume on row `row` of `side`'s open list when the picker took that list (the character select
// `work`, `fighter` the side's block +4), for the runtime pages' portrait of an extended fighter (mods/chara_pages.h
// AfterUpdateGrid, P219): the row is then a row of the window, not the costume. `picture` is the index in the fighter's
// portrait group (0xD + id, or an extended fighter's pack group 0x48 + i): costume k < 5 picture k, an added costume with
// files.select_picture 0x10 + index - 5 (a record served by TexMan::Get), else its base's slot. nullopt when the picker
// has not taken the list (the row is the costume) or the row is past the window.
struct RowPick {
    uint32_t picture = 0;
    std::string costume;  // its string id
};
std::optional<RowPick> RowPicture(uint32_t work, uint32_t side, uint32_t fighter, uint32_t row);

}  // namespace mods::costume_picker
