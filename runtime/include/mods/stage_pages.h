#pragma once

// Runtime pages of the stage select (docs/mod-system-phase5.md H11, step 9; design 12.1 item 5, A.4 select.stages; vault
// entities/stage-select "The stage select task in detail").
//
// The vanilla page stays as the game (and select.stages, mods/points/menu.h) lays it out. The visible extended stages of
// the stage registry (visible = true in stage.toml; registry order) fill runtime pages of the same 11 x 2 grid, 20 stages
// a page in place order (places 0-9 and 12-21; RANDOM and VARIOUS stay at cells 10 / 11 on every page). L and R switch
// pages in a ring (vanilla page, page 1 .. page n); the stage select reads neither (RQ9: KSStageSelect::HandleInput
// 801C96C0 reads B, A and the directions only; the menu bit table 0x80356820 maps PAD L / R to 0x100000 / 0x200000).
// With no visible extended stage there is no runtime page: L and R do nothing and every handler runs the layer under it.
//
// How a page is put on the game's screen (RQ10, Ghidra opga, read-only, 2027-01-01):
//   - the icon cells are flat sprites (work +0x77C + 0xB4 i): StatePlaceIcons 801CA2BC writes only the picture index
//     (KSSprite::SetTextureIndex 801C5320: sprite +0x10; the group +0xC is 8 from Create 801CA8C8) and the colour bytes
//     +0x34..+0x36 (0x7F normal, 0x19 locked); KSSprite::Draw 801C5CE4 / DrawPicture 801C8488 call TexMan::Get(group,
//     index) every frame and refuse an index outside 0..0xFE. So a page writes, per cell, the item words (+0 value, +4
//     dark id, +8 state), the sprite's index and colour, and the no-draw flag 0x2000000 for an empty cell;
//   - group 8 is opened with 0xFF zeroed records (TexMan::Open(8, 0xFF) in Create; stage_sel_main.pac fills 0..0x42). A
//     runtime-tier handler on TexMan::Get 802CC200 serves the indexes the pages use from records of its own in mod RAM
//     while a stage select with runtime pages lives: the icon of extended id x at kIconBase + (x - 0x40) (0xAF-0xEE),
//     and the name at 0x2F + x (0x6F-0xAE), the index the game's own arrival code writes into the name sprite
//     (work +0x6C8: +0x10 = value + 0x2F at 801C9DE4 / 801C9DF0, no range check). The two ranges do not overlap, and no
//     game code asks group 8 for an index from 0x43 (RQ10 question 9);
//   - the name, help line and preview of the cell under the cursor follow a page switch because the handler sets the
//     two flags the game itself uses: work +0xC = 1 (HandleInput's preview handoff, gated by it alone, 801C9960; the
//     preview loads "BUFF/stage/%s.pac" with PrjRoot::GetStageCode 80073710 of the relocated stage.code copy, which
//     holds the canonical x<id> of H2 or the base's code) and list +0x10 = 1 (work +0x2260: KSMenuCursor::ListUpdate
//     801C3344 returns it and StateInput 801C9CCC then sets the name and help);
//   - the help line: on arrival the game calls KSMenuObj::HelpSetText 801C4C90(work +0x1E7C, n) with n = the value of
//     an open stage; the help table (work +0x1E80, 0x17 entries of 0x14, built by HelpCreate in StateLoad 801CA6CC)
//     has no room for an extended id (n = 0x40 reads past the 0x2314-byte work). A runtime-tier wrap of HelpSetText
//     sends n >= 0x17 of the live stage select to 0x16 (the game's blank line, used for a closed stage);
//   - A on a runtime cell goes through the game's own HandleInput: +0xE4 = the cell value (an extended id), +0xE8 = 0;
//     a locked cell (value -1) gives sound 6 and no battle, as a locked vanilla cell does;
//   - the switch plays the cursor sound (Sound::Play 80231A20(0, 2)).
// The cursor keeps its cell on a switch. A stage select that opens with a fixed extended stage in the settings block
// (+0xE8 = 0, +0xE4 from 0x40; the last battle's) starts its cursor on RANDOM (+0xE8 = 2): StateSetupCursor 801C9FE4
// would store FindItemByValue's -1 as the index.
//
// Pictures: the icon from stage.toml's `icon` (a PNG, fitted to the game's 48 x 56 icons, GX RGBA8), else the base's icon
// (group 8 record 0x1A + base); the name from `name_picture` (a PNG at its own size), else the text service's picture of
// `name` (mods/text_service.h; only while the game's pause font is in guest RAM), else nothing (a transparent record).
// The help line of an extended stage is the blank line. The page indicator ("L <  page 1 / 2  > R", bottom right of the
// picture) is drawn by the runtime over the game's picture (stage_pages_overlay.cpp, the ImGui foreground list); the
// bundled mouse-menus clicks its two arrows (Indicator()), which press L / R.
//
// Logged: "[mods] stage pages: <n> visible extended stage(s) on <p> runtime page(s): ..." at boot; "[mods] stage pages:
// page <k> of <p>: cells 0:0x40/1 1:-1/2 ..." on each switch (value / state per cell); "[mods] stage pages: A on cell
// <i> (<value>)" for an A on a runtime page.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mods::stage_pages {

inline constexpr uint32_t kCells = 22, kPlaces = 20, kRandomCell = 10, kVariousCell = 11;
inline constexpr uint32_t kFirstExtended = 0x40, kLastExtended = 0x7F;
inline constexpr int32_t kGroup = 8;
inline constexpr int32_t kNameBase = 0x2F;   // the game's name index: 0x2F + value
inline constexpr int32_t kIconBase = 0xAF;   // the pages' icon index of extended id x: 0xAF + (x - 0x40)
inline constexpr uint32_t kIconWidth = 48, kIconHeight = 56;  // stage_sel_main.pac's icons
inline constexpr uint32_t kStateEmpty = 4;   // an empty cell (as select.stages' hidden cell: counted, no target)

inline int32_t IconIndex(uint32_t id) { return kIconBase + static_cast<int32_t>(id - kFirstExtended); }
inline int32_t NameIndex(uint32_t id) { return kNameBase + static_cast<int32_t>(id); }
// Item index of place p (0-19): places 10 and 11 are RANDOM and VARIOUS.
inline uint32_t CellOfPlace(uint32_t p) { return p < kRandomCell ? p : p + 2; }

// A visible extended stage and its state in the save record (PrjRecord state word: 0 / 1 open, 2 locked, 3 / 4 "?").
struct Stage {
    uint32_t id = 0;
    uint32_t state = 0;
};

// One cell of a runtime page: the item words the game reads and the stage it shows (-1: none).
struct Cell {
    int32_t value = -1;   // +0: the extended id when open, -1 otherwise (A refused), 0x14 / 0x15 RANDOM / VARIOUS
    uint32_t dark = 0;    // +4
    uint32_t state = kStateEmpty;  // +8: 1 open, 2 locked, 3 "?", 4 empty
    int32_t stage = -1;
};

// Runtime pages for `count` stages: ceil(count / 20); 0 for none.
uint32_t PageCount(size_t count);
// The 22 cells of runtime page `page` (1 .. PageCount): stages (page - 1) * 20 .. in place order.
std::vector<Cell> Page(const std::vector<Stage>& stages, uint32_t page);
// The next page of the ring 0 (vanilla), 1 .. pages for L (-1) or R (+1).
uint32_t NextPage(uint32_t page, uint32_t pages, int direction);

// Pixels: an RGBA image, box-filtered to w x h (straight alpha), and its GX RGBA8 texels (4 x 4 tiles of 64 bytes: the
// AR pairs, then the GB pairs; width and height padded to multiples of 4 with transparent pixels).
struct Image {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;
};
Image Fit(const Image& source, uint32_t width, uint32_t height);
std::vector<uint8_t> Rgba8Tiles(const Image& image);

// Shared with the costume picker (phase 6 step 5, mods/costume_picker.h), the other runtime owner of pictures in the
// select screens: a texture record of `image` in mod RAM for `owner` (the layout of the stage pages' records: format 6
// RGBA8, no palette), a PNG read (nullopt when it cannot be read), and the fallback the TexMan::Get handler asks first:
// a record for (group, index), or 0 for the layer under it. One fallback; null clears it.
uint32_t WritePictureRecord(const Image& image, const char* owner, const std::string& what);
std::optional<Image> ReadPng(const std::filesystem::path& file);
void SetPictureFallback(uint32_t (*fallback)(int32_t group, int32_t index));

// ---- the product's glue (stage_pages.cpp) ----

// Before the Hook Hub freezes (mods::Boot): the runtime-tier handlers on BuildStageList 801C95CC, StateInput 801C9CCC,
// HelpSetText 801C4C90 and TexMan::Get 802CC200. Each runs the layer under it alone while there is no page.
void Attach();
// After the stage plan (mods::Boot, PlanStages): the visible extended stages of the live registry and their pictures.
// Returns the report note ("" with none).
std::string Configure();

// The page indicator for the overlay and the pointer adapter (thread-safe): shown while a stage select with runtime
// pages took input in the last 0.2 s. Rectangles are fractions of the game's picture (x0, y0, x1, y1).
struct Indicator {
    bool shown = false;
    uint32_t work = 0;    // the stage select's work
    uint32_t page = 0, pages = 0;
    float prev[4] = {0, 0, 0, 0};
    float next[4] = {0, 0, 0, 0};
    float box[4] = {0, 0, 0, 0};
};
Indicator Current();
// The overlay thread (settings_overlay.cpp, in the ImGui frame; stage_pages_overlay.cpp): draws the indicator while
// Current().shown, unless the F10 bar or a prompt is open.
void DrawIndicator(bool overlayOpen);

}  // namespace mods::stage_pages
