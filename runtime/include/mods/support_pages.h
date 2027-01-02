#pragma once

// The support lists of the character select and the Command Chart's support row for extended supports (mod system
// phase 9 step 16, docs/mod-system-phase9.md L11; design A.4 select.supports, support.icon; vault
// entities/character-select "Supports", entities/support-data).
//
// The vanilla lists stay as the game builds them. What the runtime adds (RQ16a, Ghidra opga, read-only, 2027-01-02):
//
//   - The own list (state 3; KSCharSelect::BuildOwnSupportItems 801BBAD0(work, side, fighter)). A fighter's own supports
//     (character.own_supports, phase 6 I13) may name an extended support; the game lists it when
//     KSRecordQuery::GetSupportOwnerState (the extended record's row) is open and writes, per row s of side p, the item
//     value (work +0x32C5C + 0x948 p + 0x2C s) and three flat sprites (sprite k = work +0x228 + 0xB4 k): the portrait
//     k = 0x52 + 0x36 p + s (group 7 index id, 801BBC34), the type label k = 0xBE + 0x36 p + s (group 5 index
//     GetSupportGroup(id) + 0x71) and the name k = 0x131 + 0x36 p + s (group 5 index id + 0x85, 801BBC38 / 801BBC40).
//     For an extended id the name index id + 0x85 is another picture: 0xC5-0xD4 the Tournament entrant faces, from id
//     0x50 the character pages' faces 0xD5-0xEE (P223), and group 7 holds the 51 vanilla portraits only. After the body
//     the runtime writes the base's picture indexes (portrait base, name 0x85 + base) into an extended row's sprites and
//     keys the name sprite: the module below answers that sprite's draw with the support's icon. No group 5 index is
//     taken, so the character pages' faces, the costume picker's labels and the Tournament faces are untouched.
//   - The All Support list (state 4; KSSupportList at work +0x33EEC + 0x22F4 p: +8 page 0-5 = the support type, +0x14 +
//     4 g the count of page g, cells +0x2C + 0x4D0 g + 0x2C i of 28 per page with +0 id (0x37 closed) and +8 state 1
//     open / 3 closed; name sprites k = 0x2ED + 0xA8 p + 0x1C g + i, index 0x85 + id or 0xBB "????"). KSSupportList::Init
//     801BBF20 (called by HandleDecide case 3 at 801B6540 every time the list opens) runs BuildTypePages 801BB834(list,
//     side, fighter), which lists ids 0-0x32 by GetSupportGroup, open ones first and closed ones as 0x37, and then sets up
//     the sprites of each page's cells. Runtime pages (the I10 pattern): Z (pad trigger bit 0x80000, read by no code of
//     the select) in state 4, while the list rests (the state function is UpdateAllSupportList 801B8208 and the cursor's
//     move flag d +0xC & 8 is clear), switches the side's list in a ring: the vanilla list, runtime list 1 .. n. A
//     runtime list is the game's own six typed pages filled with the visible extended supports (their base's type, open
//     first, then closed as "????", 28 a page; list k holds the supports k*28 .. of each type). The switch runs the
//     game's own open again: Init (its arguments as 801B6540 passes them), OpenPage 801BB404(work, side, -1, 0), cursor
//     +0x18 = 4 and its state function WaitListTransition 801B7C4C, sound 0x29; the wrap of BuildTypePages fills the
//     cells of a runtime list after the game's body, the wrap of Init fixes the name sprites after its body as in the own
//     list. A on a runtime cell is the game's: +8 == 1 writes the settings block side +0xC = the extended id and commits
//     the entrant (801B8728); a closed cell gives sound 6. Every open of the list from the own list starts on the
//     vanilla list (the game's Init call resets the side to it).
//   - Pictures: a module of the TexMan::Get runtime tier (mods/texman_runtime.h) keyed by the sprite: a lookup from
//     KSSprite::DrawPicture (return address 801C84C8; the sprite is in r29 at TexMan::Get's entry, its index read from
//     +0x10 just before) of a keyed name sprite whose index is still the one the runtime wrote is answered with the
//     support's icon ([support] icon, a PNG fitted to the base's name picture), else the base's name is drawn. The game
//     tints the selected line's name (colour +0x34 with flag 0x20), so the icon is tinted too.
//   - support.icon (provider, keyed by the support's string id; context player, id, stringId; the answer a PNG path,
//     empty for none; default the content's icon): CommandList::DrawRow 8016202C draws the support row's name with
//     TexMan::Get(0xB, id + 0x86) (80162A38), or for an id of 0x37 and above TexMan::Get(0xB, 0xBC) "Cannot be called."
//     (the call at 80162A4C, return 80162A50); the support is GetPlayerSupport(this +0x18) = *(*(0x803F85A0) + 0x6C + 4
//     player) and `this` is r30 at TexMan::Get's entry. The module answers that lookup for an extended support with a
//     record of the provider's PNG at the size of the "Cannot be called." picture. Logged once per answer:
//     "[mods] support.icon: P1 support-add:hotpearl (0x40): icon.png (chart row, group 0xB index 0xBC from 0x80162A50)".
//
// Logged: "[mods] support pages: <n> visible extended support(s) on <k> runtime list(s): ..." at boot; "[mods] support
// pages: P1 own list row 2: support-add:hotpearl (0x40) as vanilla:prl's pictures (name 0xA2, portrait 0x1D)"; "[mods]
// support pages: P1 list <k> of <n>: page 1 0x40/1 ..."; "[mods] support pages: P1 A on page 1 line 0 (0x40 ...)".

#include "mods/hook_hub.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mods::support_pages {

inline constexpr uint32_t kPages = 6, kCellsPerPage = 28;
inline constexpr uint32_t kFirstExtended = 0x40;
inline constexpr uint32_t kClosed = 0x37;   // a closed cell's id ("????", index 0xBB)
inline constexpr uint32_t kNameBase = 0x85;  // group 5: the support names 0x85 + id

// A visible extended support for the pages: its id, the type page (its base's GetSupportGroup) and whether the All
// Support state is open.
struct Entry {
    uint32_t id = 0;
    uint32_t group = 0;
    bool open = false;
};
// One cell of a page: the words BuildTypePages writes.
struct Cell {
    uint32_t id = kClosed;
    uint32_t state = 0;  // 1 open, 3 closed
};
// Runtime lists for `entries`: the most supports of one type over 28, rounded up; 0 for none.
uint32_t ListCount(const std::vector<Entry>& entries);
// The six pages of runtime list `list` (1 .. ListCount): per type the open supports in `entries` order, then the closed
// ones as 0x37 (state 3), supports (list - 1) * 28 .. of that type's sequence.
std::vector<std::vector<Cell>> List(const std::vector<Entry>& entries, uint32_t list);
// The next list of the ring 0 (vanilla), 1 .. lists.
uint32_t NextList(uint32_t list, uint32_t lists);
// The first page with cells from `page` on (wrapping), or `page` when every page is empty.
uint32_t FirstFilledPage(const std::vector<std::vector<Cell>>& pages, uint32_t page);

// support.icon (see above).
struct IconCtx {
    uint32_t player = 0;
    uint32_t id = 0;
    std::string stringId;
};
extern ProviderPoint<std::string, IconCtx, std::string> icon;  // "support.icon"

// ---- the product's glue (support_pages.cpp) ----

// Before the Hook Hub freezes (mods::Boot): the runtime-tier handlers on BuildOwnSupportItems 801BBAD0,
// UpdateAllSupportList 801B8208, BuildTypePages 801BB834, KSSupportList::Init 801BBF20 and the pictures module of
// TexMan::Get. Each runs the layer under it alone while no extended support is planned.
void Attach();
// After the support plan (mods::Boot, PlanSupports): the visible extended supports and the icons. Returns the report
// note ("" with none).
std::string Configure();

// The indicator for the overlay (thread-safe): shown while a side's All Support list with runtime lists took input in
// the last 0.2 s. The box is a fraction of the game's picture (x0, y0, x1, y1).
struct Indicator {
    bool shown = false;
    uint32_t side = 0;
    uint32_t list = 0, lists = 0;
    float box[4] = {0, 0, 0, 0};
};
Indicator Current();
// The overlay thread (settings_overlay.cpp, in the ImGui frame; support_pages_overlay.cpp): draws the indicator while
// Current().shown, unless the F10 bar or a prompt is open.
void DrawIndicator(bool overlayOpen);

}  // namespace mods::support_pages
