// mouse_menus.cpp - menus that follow the mouse (opga-recomp issue 4; the arrow itself is mouse_pointer.cpp).
//
// Pointing at a menu item selects it, the way the stick would (same sound, same cursor motion); a left click on an item
// accepts it (A); a click beside the items does nothing. The game's own cursors stay as they are. [game] mouse_menus =
// false or OPGA_HLE_MOUSE_MENUS=0 turns it off.
//
// How: a native wrapper on a per-frame function of each kind of menu reads the menu's items from guest memory, tests the
// pointer against them and then
//   - presses a direction on the keyboard-and-mouse controller port for three PADReads (InputMapping::InjectButtons), one
//     step at a time along the shorter way round, until the menu's own selection is the item under the pointer, or
//   - for menus whose step is a few plain stores, makes those stores and the game's calls itself (the vault names them),
// and presses A (three PADReads) once the clicked item is selected and the menu takes input. Pressing at the PAD level
// means the game's own decoder (802578D8) makes the trigger and repeat words, so menus that read A from either word work.
//
// The menus read controller 1 (some also 2): a menu follows the pointer only while the keyboard and mouse drive a port
// it reads (F10 > Controls; port 1 by default).
//
// Game facts (all from Ghidra, project opga) are on the vault pages named at each menu: entities/menu-framework
// (coordinates: the 0-1 sprite plane is the 512 x 448 EFB, the same as the presented picture; both list types),
// battle-pause-menu-and-cheats, references/command-charts, adventure-map, adventure-menus, name-and-password,
// treasure-menu, card-collection, character-select, stage-select, arena-mode.
#include "hle/opga/mouse_menus.h"

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "hle/opga/adventure_save_hooks.h"
#include "hle/opga/guest_call.h"
#include "input_mapping.h"
#include "memory.h"
#include "mouse_pointer.h"
#include "runtime_log.h"

#include <dolphin/pad.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <functional>
#include <vector>

namespace {

// ---------------------------------------------------------------------------------------------------------- guest memory

bool Ok(uint32_t address, size_t size = 4) { return address >= 0x80000000u && Memory::Contains(address, size); }
uint32_t R32(uint32_t a) { return Ok(a) ? Memory::Read32(a) : 0; }
int32_t S32(uint32_t a) { return static_cast<int32_t>(R32(a)); }
uint16_t R16(uint32_t a) { return Ok(a, 2) ? Memory::Read16(a) : 0; }
uint8_t R8(uint32_t a) { return Ok(a, 1) ? Memory::Read8(a) : 0; }
float RF(uint32_t a) {
    const uint32_t bits = R32(a);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
void W32(uint32_t a, uint32_t v) {
    if (Ok(a)) Memory::Write32(a, v);
}
void W8(uint32_t a, uint8_t v) {
    if (Ok(a, 1)) Memory::Write8(a, v);
}

constexpr uint32_t kSoundPlay = 0x80231A20;  // MAP.txt g_Sound__Play(bank, id); id 2 = cursor step

// Pixels of the 512 x 448 frame in 0-1 units (0x803A95E0 / 0x803A95E4 hold 512 / 448, vault menu-framework).
float PxX(float px) { return px / 512.0f; }
float PxY(float px) { return px / 448.0f; }

// A texture's size in 0-1 units: TexMan group g, picture i (vault menu-framework "Texture size").
bool TextureSize(int32_t group, int32_t index, float& w, float& h) {
    if (group < 0 || group > 255 || index < 0 || index > 4095) return false;
    const uint32_t table = R32(0x803E3248 + 4 * static_cast<uint32_t>(group));
    const uint32_t base = R32(table);
    if (!Ok(base)) return false;
    const uint32_t record = base + 0x18 * static_cast<uint32_t>(index);
    const uint16_t pw = R16(record + 0x10), ph = R16(record + 0x12);
    if (pw == 0 || ph == 0 || pw > 1024 || ph > 1024) return false;
    w = PxX(pw);
    h = PxY(ph);
    return true;
}

// -------------------------------------------------------------------------------------------------------------- views

struct Rect {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool Usable() const { return x1 > x0 && y1 > y0; }
    bool Contains(float x, float y) const { return Usable() && x >= x0 && x < x1 && y >= y0 && y < y1; }
};
Rect Centered(float cx, float cy, float w, float h) { return {cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2}; }
Rect TopLeft(float x, float y, float w, float h) { return {x, y, x + w, y + h}; }

// One menu as the pointer sees it in this frame.
struct View {
    const char* name = "";        // for the log
    uint32_t key = 0;             // the menu's work: a new key starts afresh
    unsigned ports = 1;           // bit p: the menu reads controller p + 1
    std::vector<Rect> items;      // an unusable rect is no target
    int selected = -1;
    bool idle = true;             // A counts now
    std::function<uint16_t(int from, int to)> step;  // PAD buttons for one step towards `to` (0: none)
    std::function<void(int)> select;                 // moves the selection directly (instead of step)
    std::vector<uint16_t> presses;                   // per item: a click presses these and selects nothing
    bool moved = false;                              // set by select in this frame
    bool modal = false;                              // a window over other menus (they wait while it is open)
    bool hoverSelects = true;                        // false: only a click selects (lists that scroll under a still pointer)
};

// What the pointer is after in one menu.
struct Chase {
    uint32_t key = 0;
    uint32_t frame = 0;   // last PADRead count this menu was driven in
    uint32_t motion = 0;  // pointer motion count seen
    int target = -1;      // item to select
    int click = -1;       // item to accept once selected
    int life = 0;         // frames left for the click
    int tries = 0;        // steps left before giving up the target
    int cool = 0;         // frames before the next press (a press must be released for one read)
    uint32_t signature = 0;  // of the item rectangles, for the log
    uint32_t logged = 0;     // frame of the last log line (sliding items change the signature every frame)
};

std::array<Chase, 8> g_chases{};
uint32_t g_frame = 1;      // PADReads so far
uint32_t g_modalFrame = 0;  // last frame a modal window (ConfirmMessage) took input

Chase& ChaseFor(uint32_t key) {
    Chase* oldest = &g_chases[0];
    for (Chase& c : g_chases) {
        if (c.key == key && g_frame - c.frame <= 30) return c;
        if (c.frame < oldest->frame) oldest = &c;
    }
    *oldest = Chase{};
    oldest->key = key;
    oldest->motion = MousePointer::MotionCount();  // a pointer that stood still before the menu opened selects nothing
    return *oldest;
}

// A press lasts three PADReads (some pages, Treasure among them, miss a press of one read) and is then released for
// one read, so the next press is a new one.
constexpr int kPressReads = 3;
constexpr int kPressCool = kPressReads + 1;
void Press(uint16_t buttons) { InputMapping::InjectButtons(buttons, kPressReads); }

int HitTest(const View& v, float x, float y) {
    for (size_t i = 0; i < v.items.size(); ++i) {
        if (v.items[i].Contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

void Drive(View& v) {
    if (!MousePointer::Enabled()) return;
    const int port = InputMapping::Port();
    if (port < 0 || !(v.ports & (1u << port))) return;
    // The menu under an open window (a list under "Continue adventure?") keeps running; it must not follow the pointer.
    if (v.modal) g_modalFrame = g_frame;
    else if (g_modalFrame != 0 && g_frame - g_modalFrame <= 2) return;
    MousePointer::NoteMenuFrame();
    Chase& c = ChaseFor(v.key);
    if (c.frame == g_frame) return;  // already driven in this frame
    // A menu met for the first time, or whose items changed (a list reused for another page): its items, for the log
    // and the tests that point at them.
    uint32_t signature = static_cast<uint32_t>(v.items.size());
    for (const Rect& r : v.items) {
        uint32_t bits;
        std::memcpy(&bits, &r.y0, 4);
        signature = signature * 31 + (r.Usable() ? bits >> 12 : 1);
    }
    if (c.frame == 0 || (signature != c.signature && g_frame - c.logged >= 30)) {
        c.signature = signature;
        c.logged = g_frame;
        std::string line;
        for (size_t i = 0; i < v.items.size() && i < 64; ++i) {
            const Rect& r = v.items[i];
            if (!r.Usable()) continue;
            char item[64];
            std::snprintf(item, sizeof(item), " %zu:%.3f,%.3f,%.3f,%.3f", i, r.x0, r.y0, r.x1, r.y1);
            line += item;
        }
        RT_LOGF(RT_TAG_HLE, "mouse: menu %s %08X selected %d items%s\n", v.name, v.key, v.selected, line.c_str());
    }
    c.frame = g_frame;
    if (c.cool > 0) --c.cool;
    const int count = static_cast<int>(v.items.size());
    const auto pressesOnly = [&](int i) { return i < static_cast<int>(v.presses.size()) && v.presses[i] != 0; };

    float x = 0, y = 0;
    if (const uint32_t motion = MousePointer::MotionCount(); motion != c.motion && v.hoverSelects) {
        c.motion = motion;
        if (MousePointer::Position(x, y)) {
            const int hit = HitTest(v, x, y);
            if (hit >= 0 && !pressesOnly(hit) && hit != c.target && hit != v.selected) {
                RT_LOGF(RT_TAG_HLE, "mouse: %s %08X pointed at item %d (selected %d)\n", v.name, v.key, hit, v.selected);
                c.target = hit;
                c.tries = 4 * count + 8;
            }
        }
    }
    if (MousePointer::PeekClick(x, y)) {
        if (const int hit = HitTest(v, x, y); hit >= 0) {
            MousePointer::TakeClick();
            RT_LOGF(RT_TAG_HLE, "mouse: %s %08X click on item %d (selected %d)\n", v.name, v.key, hit, v.selected);
            if (pressesOnly(hit)) {
                if (c.cool == 0) {
                    Press(v.presses[hit]);
                    c.cool = kPressCool;
                }
            } else {
                c.target = c.click = hit;
                c.life = 90;
                c.tries = 4 * count + 8;
            }
        }
    }

    if (c.target >= 0) {
        if (v.selected == c.target) {
            c.target = -1;
        } else if (--c.tries < 0) {
            c.target = c.click = -1;
        } else if (c.cool == 0) {
            if (v.select) {
                v.select(c.target);
                v.moved = true;
                c.cool = kPressCool;
            } else if (v.step) {
                if (const uint16_t buttons = v.step(v.selected, c.target)) {
                    Press(buttons);
                    c.cool = kPressCool;
                }
            }
        }
    }
    if (c.click >= 0) {
        if (--c.life < 0) {
            c.click = -1;
        } else if (v.selected == c.click && v.idle && c.cool == 0 && !v.moved) {
            RT_LOGF(RT_TAG_HLE, "mouse: %s %08X accepts item %d\n", v.name, v.key, c.click);
            Press(PAD_BUTTON_A);
            c.click = -1;
            c.cool = kPressCool;
        }
    }
}

// The shorter way round a ring of n places from `from` to `to`: `forward` (+1) or `back` (-1).
uint16_t RingStep(int from, int to, int n, uint16_t back, uint16_t forward) {
    if (n <= 1 || from == to) return 0;
    if (from < 0 || from >= n) return forward;
    const int ahead = ((to - from) % n + n) % n;
    return ahead <= n - ahead ? forward : back;
}

// Lists whose items stand in columns of `group` items: up / down step inside a column (wrapping), left / right go to the
// next column. group <= 0, or a list without sideways moves: one ring of `count` items, up / down.
uint16_t GroupStep(int from, int to, int count, int group, bool sideways) {
    if (from < 0) return PAD_BUTTON_DOWN;
    if (!sideways || group <= 0) return RingStep(from, to, count, PAD_BUTTON_UP, PAD_BUTTON_DOWN);
    const int columns = (count + group - 1) / group;
    if (from / group != to / group) return RingStep(from / group, to / group, columns, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT);
    const int inColumn = std::min(group, count - (from / group) * group);
    return RingStep(from % group, to % group, inColumn, PAD_BUTTON_UP, PAD_BUTTON_DOWN);
}

// The ring of the usable items only (menus that step over the others).
uint16_t UsableRingStep(const View& v, int from, int to, uint16_t back, uint16_t forward) {
    std::vector<int> ring;
    for (size_t i = 0; i < v.items.size(); ++i) {
        if (v.items[i].Usable()) ring.push_back(static_cast<int>(i));
    }
    const auto at = [&](int i) { return static_cast<int>(std::find(ring.begin(), ring.end(), i) - ring.begin()); };
    return RingStep(at(from), at(to), static_cast<int>(ring.size()), back, forward);
}

// Lists that a screen's own code drives (character and stage select): the generic list wrapper leaves them alone.
std::array<std::pair<uint32_t, uint32_t>, 8> g_claimed{};  // list, frame
void Claim(uint32_t list) {
    auto* slot = &g_claimed[0];
    for (auto& c : g_claimed) {
        if (c.first == list) { slot = &c; break; }
        if (c.second < slot->second) slot = &c;
    }
    *slot = {list, g_frame};
}
bool Claimed(uint32_t list) {
    return std::any_of(g_claimed.begin(), g_claimed.end(),
                       [&](const auto& c) { return c.first == list && g_frame - c.second <= 2; });
}

// The 0x2C-byte menu item (vault menu-framework "Menu item"): state +8 (0 and 4 are stepped over), label texture
// +0xC / +0x10, label top left +0x14 / +0x18, cursor position +0x1C / +0x20.
Rect ItemLabel(uint32_t item, int32_t fallbackGroup = -1, int32_t fallbackIndex = -1) {
    const int32_t state = S32(item + 8);
    if (state == 0 || state == 4) return {};
    float w = 0, h = 0;
    const float x = RF(item + 0x14), y = RF(item + 0x18);
    if ((x != 0.0f || y != 0.0f) &&
        (TextureSize(S32(item + 0xC), S32(item + 0x10), w, h) || TextureSize(fallbackGroup, fallbackIndex, w, h))) {
        return TopLeft(x, y, w, h);
    }
    return Centered(RF(item + 0x1C), RF(item + 0x20), 0.1f, 0.08f);
}

// A flat label sprite (0xB4 bytes, vault menu-framework "Sprites"): +0 flags, +8 kind (1 flat picture, 2 model), +0xC /
// +0x10 texture group / picture, +0x48 / +0x4C top left, +0x60 / +0x64 size when flag 0x10 is set, +0x68 scale (flag
// 0x800, around the centre). Unusable for model sprites and pictures without a size.
Rect SpriteRect(uint32_t sprite) {
    if (!Ok(sprite, 0xB4) || S32(sprite + 8) != 1) return {};
    const uint32_t flags = R32(sprite);
    float w = 0, h = 0;
    if ((flags & 0x10) != 0) {
        w = RF(sprite + 0x60);
        h = RF(sprite + 0x64);
    } else if (!TextureSize(S32(sprite + 0xC), S32(sprite + 0x10), w, h)) {
        return {};
    }
    const float s = (flags & 0x800) != 0 ? RF(sprite + 0x68) : 1.0f;
    const float x = RF(sprite + 0x48), y = RF(sprite + 0x4C);
    return {x + w / 2 - w * s / 2, y + h / 2 - h * s / 2, x + w / 2 + w * s / 2, y + h / 2 + h * s / 2};
}

// ------------------------------------------------------------------------------------------- KSMenuCursor (first list)

// KSMenuCursor::HandleInput (801C19DC, MAP.txt g_KSMenuCursor__HandleInput, r3 = list work): adventure menus, party
// select, status, special games, level-up stats. Work +8 bit 0 input locked, bit 1 the screen feeds the input word;
// +0xC bit 3 moving; items +0x8D74 (0x2C each), count +0xAFD4, items per column +0xAFD8, selected +0xAFE0.
void MenuCursorView(uint32_t work) {
    if ((R32(work + 8) & 1) != 0 || Claimed(work)) return;
    View v;
    v.name = "MenuCursorView";
    v.key = work;
    v.ports = (R32(work + 8) & 2) != 0 ? 3u : 1u;
    const int count = std::clamp(S32(work + 0xAFD4), 0, 200);
    const int group = S32(work + 0xAFD8);
    // Label sprites: work +0xD0 + 0xB4 i, or the screen's own sprites (pointers at *(work + 0x8D70)) with +0x10 bit 2.
    const bool own = (R32(work + 0x10) & 4) != 0;
    for (int i = 0; i < count; ++i) {
        const uint32_t item = work + 0x8D74 + 0x2C * static_cast<uint32_t>(i);
        const int32_t state = S32(item + 8);
        const uint32_t sprite = own ? R32(R32(work + 0x8D70) + 4 * static_cast<uint32_t>(i)) : work + 0xD0 + 0xB4 * static_cast<uint32_t>(i);
        const Rect label = SpriteRect(sprite);
        v.items.push_back(state == 0 || state == 4 ? Rect{} : label.Usable() ? label : ItemLabel(item));
    }
    v.selected = S32(work + 0xAFE0);
    v.idle = (R32(work + 0xC) & 8) == 0;
    v.step = [count, group](int from, int to) { return GroupStep(from, to, count, group, group > 0 && count > group); };
    Drive(v);
}

// ------------------------------------------------------------------------------------------ the 0xB8 list (second one)

// ListHandleInput (801C320C, r3 = the list): main menu, Options, Grand Battle, battle settings, captain select (and
// character / stage select, which claim their lists below). +4 = 1 sideways moves, +0x2C items, +0x30 / +0x50 moving
// curves, +0x70 selected, +0x78 items per column, +0x7C count, +0x84 / +0x88 label group / base for model items,
// +0xB4 input ignored.
// OPGA_TEST_MOUSE_DUMP=1 (testing): logs the words of each new list, its first items and their sprites once.
void DumpWords(const char* what, uint32_t address, uint32_t bytes) {
    std::string line;
    for (uint32_t o = 0; o < bytes; o += 4) {
        char word[24];
        std::snprintf(word, sizeof(word), " %X:%08X", o, R32(address + o));
        line += word;
    }
    RT_LOGF(RT_TAG_HLE, "mouse: dump %s %08X%s\n", what, address, line.c_str());
}
void DumpList(uint32_t list, uint32_t items, uint32_t sprites, int count) {
    static const bool enabled = [] { const char* v = std::getenv("OPGA_TEST_MOUSE_DUMP"); return v && v[0] == '1'; }();
    static std::array<uint32_t, 32> seen{};
    if (!enabled || std::find(seen.begin(), seen.end(), list) != seen.end()) return;
    static size_t next = 0;
    seen[next++ % seen.size()] = list;
    DumpWords("list", list, 0xB8);
    for (int i = 0; i < std::min(count, 3); ++i) {
        DumpWords("item", items + 0x2C * static_cast<uint32_t>(i), 0x2C);
        if (Ok(sprites)) DumpWords("sprite", sprites + 0xB4 * static_cast<uint32_t>(i), 0xB4);
    }
}

void SecondListView(uint32_t list) {
    if (Claimed(list) || R32(list + 0xB4) != 0) return;
    const uint32_t items = R32(list + 0x2C);
    if (!Ok(items)) return;
    DumpList(list, items, R32(list + 0x28), S32(list + 0x7C));
    View v;
    v.name = "SecondListView";
    v.key = list;
    v.ports = 3;
    const int count = std::clamp(S32(list + 0x7C), 0, 200);
    const int group = S32(list + 0x78);
    const bool sideways = S32(list + 4) == 1;
    // Flat labels: the sprites at *(list + 0x28), 0xB4 apart. Model labels (styles 0 and 1: the main menu on the ship,
    // the Grand Battle list) have no flat rectangle; there each item's cursor y (+0x20) starts a row band that reaches
    // the next item, over the left half (main menu labels) or the whole width (Grand Battle bars).
    const uint32_t sprites = R32(list + 0x28);
    const int style = S32(list);
    const auto rowY = [&](int i) { return RF(items + 0x2C * static_cast<uint32_t>(i) + 0x20); };
    for (int i = 0; i < count; ++i) {
        const uint32_t item = items + 0x2C * static_cast<uint32_t>(i);
        const int32_t state = S32(item + 8);
        const uint32_t sprite = sprites + 0xB4 * static_cast<uint32_t>(i);
        if (state == 0 || state == 4) {
            v.items.push_back({});
        } else if (const Rect label = SpriteRect(sprite); label.Usable()) {
            v.items.push_back(label);
        } else if (Ok(sprite, 0xB4) && S32(sprite + 8) == 2 && count > 1) {
            const float pitch = std::fabs(i + 1 < count ? rowY(i + 1) - rowY(i) : rowY(i) - rowY(i - 1));
            v.items.push_back({0.0f, rowY(i), style == 0 ? 0.5f : 1.0f, rowY(i) + pitch});
        } else {
            v.items.push_back(ItemLabel(item, S32(list + 0x84), S32(list + 0x88) + S32(item)));
        }
    }
    v.selected = S32(list + 0x70);
    v.idle = R32(list + 0x30) == 0 && R32(list + 0x50) == 0;
    // A single column of value labels (Options, the battle rules) has its captions to the left of the values: the
    // row reaches over them.
    float firstX = -1.0f;
    bool oneColumn = count > 1;
    for (const Rect& r : v.items) {
        if (!r.Usable()) continue;
        if (firstX < 0.0f) firstX = r.x0;
        else if (std::fabs(r.x0 - firstX) > 0.02f) oneColumn = false;
    }
    if (oneColumn && firstX > 0.3f) {
        for (Rect& r : v.items) {
            if (r.Usable()) r.x0 = std::max(0.0f, firstX - 0.42f);
        }
    }
    // Items standing in one row (the captain select, whose screen turns left / right into the list's steps): left /
    // right.
    float firstY = -1.0f;
    bool oneRow = count > 1;
    for (const Rect& r : v.items) {
        if (!r.Usable()) continue;
        if (firstY < 0.0f) firstY = r.y0;
        else if (std::fabs(r.y0 - firstY) > 0.03f) oneRow = false;
    }
    v.step = [count, group, sideways, oneRow](int from, int to) {
        if (oneRow || (sideways && group <= 1)) return RingStep(from, to, count, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT);
        return GroupStep(from, to, count, group, sideways);
    };
    Drive(v);
}

// The items of a 0xB8 list as boxes of a fixed size around their cursor positions (+0x1C / +0x20 = cell centres).
void CellListView(uint32_t list, unsigned ports, float w, float h) {
    const uint32_t items = R32(list + 0x2C);
    if (!Ok(items)) return;
    View v;
    v.name = "CellListView";
    v.key = list;
    v.ports = ports;
    const int count = std::clamp(S32(list + 0x7C), 0, 200);
    const int group = S32(list + 0x78);
    for (int i = 0; i < count; ++i) {
        const uint32_t item = items + 0x2C * static_cast<uint32_t>(i);
        const int32_t state = S32(item + 8);
        v.items.push_back(state == 0 || state == 4 ? Rect{} : Centered(RF(item + 0x1C), RF(item + 0x20), w, h));
    }
    v.selected = S32(list + 0x70);
    v.idle = R32(list + 0x30) == 0 && R32(list + 0x50) == 0;
    v.step = [count, group](int from, int to) { return GroupStep(from, to, count, group, true); };
    Drive(v);
}

// ---------------------------------------------------------------------------------------------- character select

// KSCharSelect cursor update (801B8FD4, r3 = cursor task; vault character-select "Cursors, input and hit areas").
// Cursor work: +8 done, +0xC busy, +0x2C picker, +0x44 its list, +0x70 items, +0xFC the select work (+0xE4 human
// pickers, +0xE8 picks done, +0x31F88 the grid cells). Faces are 40 x 47 pixels around the cell centres.
void CharSelectCursor(uint32_t task) {
    const uint32_t cursor = R32(task + 0x14);
    const uint32_t work = R32(cursor + 0xFC);
    if (!Ok(cursor) || !Ok(work)) return;
    const uint32_t list = cursor + 0x44;
    Claim(list);
    const int picker = S32(cursor + 0x2C);
    const int pickers = S32(work + 0xE4);
    const bool active = pickers == 2 ? R32(cursor + 8) == 0 : pickers == 1 ? picker == S32(work + 0xE8) : picker == 0;
    if (!active || R32(cursor + 0xC) != 0 || S32(list + 0x70) < 0) return;
    const unsigned ports = 1u << (pickers == 1 ? 0 : std::clamp(picker, 0, 3));
    if (R32(list + 0x2C) == work + 0x31F88) {
        CellListView(list, ports, PxX(40), PxY(47));
    } else {
        // Costume, support and DATA lists (labels near the cursor positions).
        CellListView(list, ports, 0.16f, 0.07f);
    }
}

// KSStageSelect selecting state (801C9CCC, r3 = work; vault stage-select): list at +0x2250, two rows, icons 48 x 56
// pixels around the cell centres.
void StageSelect(uint32_t work) {
    const uint32_t list = work + 0x2250;
    Claim(list);
    CellListView(list, 3, PxX(48), PxY(56));
}

// ------------------------------------------------------------------------------------------- adventure fighter select

// KSAdvPartySel (vault adventure-menus "Fighter select"; r3 = work). The fighter step (80180EC0) reads A from the
// trigger word and runs only while work +0x10 != 0. Its KSMenuCursor task is *(work + 0x10C), the list work at task
// +0x14. The screen draws the portraits itself, so the list's own label sprites stay at (0, 0): the hit areas are the
// portrait circles, about 0.09 x 0.125 of the frame around the items' cursor positions (+0x1C / +0x20; 2 columns of 4,
// 0.105 / 0.15 apart in the crew pick; never wider than the spacing, for the 24-fighter RESET list of the same state).
// The costume and support steps keep their labels on their lists (MenuCursorView).
void PartySelFighter(uint32_t work) {
    if (R32(work + 0x10) == 0) return;
    const uint32_t list = R32(R32(work + 0x10C) + 0x14);
    if (!Ok(list, 0xB000)) return;
    Claim(list);
    if ((R32(list + 8) & 1) != 0) return;
    const int count = std::clamp(S32(list + 0xAFD4), 0, 48);
    const int group = S32(list + 0xAFD8);
    View v;
    v.name = "PartySelFighter";
    v.key = list;
    v.ports = 1;
    float w = 0.1f, h = 0.13f;
    const auto at = [&](int i) { return list + 0x8D74 + 0x2C * static_cast<uint32_t>(i); };
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            const float dx = std::fabs(RF(at(i) + 0x1C) - RF(at(j) + 0x1C)), dy = std::fabs(RF(at(i) + 0x20) - RF(at(j) + 0x20));
            if (dy < 0.01f && dx > 0.01f) w = std::min(w, dx);
            if (dx < 0.01f && dy > 0.01f) h = std::min(h, dy);
        }
    }
    for (int i = 0; i < count; ++i) {
        const int32_t state = S32(at(i) + 8);
        v.items.push_back(state == 0 || state == 4 ? Rect{} : Centered(RF(at(i) + 0x1C), RF(at(i) + 0x20), w, h));
    }
    v.selected = S32(list + 0xAFE0);
    v.idle = (R32(list + 0xC) & 8) == 0;
    v.step = [count, group](int from, int to) { return GroupStep(from, to, count, group, group > 0 && count > group); };
    Drive(v);
}

// ------------------------------------------------------------------------------------------------ battle pause menu

// Pause menu (vault battle-pause-menu-and-cheats "Where the pause menu is"). PauseMenu::UpdateItemLayout (8016046C,
// r3 = task) runs every frame while the pause task lives, also under its child screens.
void PauseList(uint32_t work) {
    View v;
    v.name = "PauseList";
    v.key = work;
    v.ports = 1u << (S32(work + 4) & 3);
    const float pitch = RF(0x803FBD48) + RF(0x80311874);  // 0.01 + 1/14
    const float width = RF(0x80311868 + 8);                // item box width 0.35
    const int count = std::clamp(S32(work + 8), 0, 8);
    for (int i = 0; i < count; ++i) {
        if (S32(work + 0x310 + 4 * static_cast<uint32_t>(i)) == -1) {
            v.items.push_back({});
            continue;
        }
        const uint32_t at = work + 0x68 + 0xC * static_cast<uint32_t>(i);  // x left edge, y centre
        v.items.push_back({RF(at), RF(at + 4) - pitch / 2, RF(at) + width, RF(at + 4) + pitch / 2});
    }
    v.selected = static_cast<int16_t>(R16(work + 2));
    v.idle = R32(work + 0xE4) == 0 && R32(work + 0xE8) == 0 && R32(R32(R32(work + 0x354) + 0x14) + 4) != 0;
    v.step = [&v](int from, int to) { return UsableRingStep(v, from, to, PAD_BUTTON_UP, PAD_BUTTON_DOWN); };
    Drive(v);
}

// The two-entry selectors, Set CPU and the runtime's Cheats selector (update 8015EA5C; one or two columns).
void PauseSelector(uint32_t work) {
    View v;
    v.name = "PauseSelector";
    v.key = work;
    v.ports = 1u << (S32(work) & 3);
    const int count = std::clamp(S32(work + 8), 0, 16);
    const int columns = S32(work + 0x14);
    const float w = RF(work + 0x30), h = RF(work + 0x34);
    for (int i = 0; i < count; ++i) {
        const uint32_t at = work + 0x38 + 8 * static_cast<uint32_t>(i);  // x left edge, y centre
        v.items.push_back({RF(at), RF(at + 4) - h / 2, RF(at) + w, RF(at + 4) + h / 2});
    }
    v.selected = S32(work + 0xC);
    v.idle = R32(work + 0x18) != 0 && R32(work + 0x1C) == 0;
    v.step = [count, columns](int from, int to) -> uint16_t {
        if (columns == 2) {
            if (((from ^ to) & 1) != 0) return PAD_BUTTON_RIGHT;  // left / right flip the column
            return RingStep(from / 2, to / 2, (count + 1) / 2, PAD_BUTTON_UP, PAD_BUTTON_DOWN);
        }
        return RingStep(from, to, count, PAD_BUTTON_UP, PAD_BUTTON_DOWN);
    };
    Drive(v);
}

// The Command Chart (80162B7C; references/command-charts): only its page arrows, which a click presses.
void CommandChart(uint32_t work) {
    View v;
    v.name = "CommandChart";
    v.key = work;
    v.ports = 1u << (S32(work + 0x18) & 3);
    const float s = RF(work + 0x28);
    float lw = 0.06f, lh = 0.08f, rw = 0.06f, rh = 0.08f;
    TextureSize(0xB, 0xE, lw, lh);
    TextureSize(0xB, 0xF, rw, rh);
    v.items = {Centered(0.1f - 0.0125f * s, 0.07f, lw, lh), Centered(0.9f + 0.025f * s, 0.07f, rw, rh)};
    v.presses = {PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT};
    Drive(v);
}

void PauseMenu(uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    if (!Ok(work)) return;
    if (R32(work + 0xF0) != 0) {
        PauseList(work);
        return;
    }
    const uint32_t child = R32(work + 0x30C);
    const uint32_t childWork = R32(child + 0x14);
    if (!Ok(childWork)) return;
    const int slot = static_cast<int16_t>(R16(work + 2));
    switch (S32(work + 0x310 + 4 * static_cast<uint32_t>(std::clamp(slot, 0, 7)))) {
    case 3: CommandChart(childWork); break;
    case 4: break;  // Records: nothing to choose
    default: PauseSelector(childWork); break;
    }
}

// ------------------------------------------------------------------------------------------------------- sea map

// KSAdventureMap free sailing (801A4AE4, r3 = work; vault adventure-map "Per-frame input, cursor and camera"). Ports
// are nodes on the 3D chart: projected with render camera 0 (*(*(0x803E2F50) + 8): view 3x4 at +0x5C, projection 4x4
// at +0x8C), the camera of the frame on screen.
bool SeaMap(CpuContext* ctx, uint32_t work) {
    const uint32_t camera = R32(R32(0x803E2F50) + 8);
    if (!Ok(camera + 0x8C, 0x40)) return false;
    float view[12], projection[16];
    for (int i = 0; i < 12; ++i) view[i] = RF(camera + 0x5C + 4 * i);
    for (int i = 0; i < 16; ++i) projection[i] = RF(camera + 0x8C + 4 * i);
    View v;
    v.name = "SeaMap";
    v.key = work;
    v.ports = 1;
    const int count = std::clamp(S32(work + 0x316C), 0, 64);
    for (int i = 0; i < count; ++i) {
        const uint32_t at = work + 0x1FC78 + 0xC * static_cast<uint32_t>(i);
        const float p[3] = {RF(at), RF(at + 4), RF(at + 8)};
        float e[3];
        for (int r = 0; r < 3; ++r) e[r] = view[4 * r] * p[0] + view[4 * r + 1] * p[1] + view[4 * r + 2] * p[2] + view[4 * r + 3];
        const float cx = projection[0] * e[0] + projection[1] * e[1] + projection[2] * e[2] + projection[3];
        const float cy = projection[4] * e[0] + projection[5] * e[1] + projection[6] * e[2] + projection[7];
        const float cw = projection[12] * e[0] + projection[13] * e[1] + projection[14] * e[2] + projection[15];
        if (cw <= 0.0001f) {
            v.items.push_back({});
            continue;
        }
        v.items.push_back(Centered(0.5f + 0.5f * cx / cw, 0.5f - 0.5f * cy / cw, 0.08f, 0.1f));
    }
    const bool onPort = R32(work + 0x3A838) != 0;
    v.selected = onPort ? S32(work + 0x3A84C) : -1;
    v.idle = onPort;
    // What L / R do in 801A19C0: the cursor glides to the node in 10 frames.
    v.select = [ctx, work](int node) {
        W32(work + 0x3A84C, static_cast<uint32_t>(node));
        const uint32_t line = R32(work + 0x88);
        if (OpgaGuest::Call(*ctx, 0x801C64E8, {line}) == 1) {        // KSObjMove::IsLineFinished
            OpgaGuest::Call(*ctx, 0x801C6588, {R32(work + 0x8C)});    // KSObjMove::ClearLineValues
            W32(work + 0x88, OpgaGuest::Call(*ctx, 0x801C66B8, {R32(work + 0x88)}));  // KSObjMove::StartLineAnime
        }
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t value = work + 0x614 + 4 * k;
            const float from = RF(value), to = RF(work + 0x1FC78 + 0xC * static_cast<uint32_t>(node) + 4 * k);
            OpgaGuest::Call(*ctx, 0x801C6518, {R32(work + 0x88), k, value, 10}, {from, to});  // KSObjMove::AddLineValue
        }
        W32(work + 0xD0, 0x801A3B88);  // KSAdventureMap::UpdateCursorMove
        if (R32(work + 0xC) == 0) OpgaGuest::Call(*ctx, 0x8018F87C, {R32(work + 0x48)});  // HidePortPanel
    };
    Drive(v);
    return v.moved;
}

// World Map (KSAdvWorldMap::StateSelectPoint 80176F10, r3 = work): a 5 x 6 grid of areas, three columns visible.
void WorldMap(CpuContext* ctx, uint32_t work) {
    View v;
    v.name = "WorldMap";
    v.key = work;
    v.ports = 1;
    const int first = S32(work + 0x3C);
    const float originX = RF(work + 0x15C) + RF(work + 0x44), originY = RF(work + 0x160) + RF(work + 0x48);
    for (int i = 0; i < 30; ++i) {
        const int c = i % 6, r = i / 6;
        if (R8(work + 0x4C + i) == 0x11 || c < first || c > first + 2) {
            v.items.push_back({});
            continue;
        }
        v.items.push_back(Centered(originX + 0.19f * static_cast<float>(c), originY + 0.13f * static_cast<float>(r), 0.19f, 0.13f));
    }
    v.selected = R8(work + 0x33) * 6 + R8(work + 0x32);
    v.select = [ctx, work](int i) {
        W8(work + 0x32, static_cast<uint8_t>(i % 6));
        W8(work + 0x33, static_cast<uint8_t>(i / 6));
        W32(work + 0x38, R8(work + 0x4C + static_cast<uint32_t>(i)));
        OpgaGuest::Call(*ctx, kSoundPlay, {0, 2});
    };
    Drive(v);
}

// ------------------------------------------------------------------------------------------- name and password input

// KSNameInput::Update (8016F96C, r3 = task; vault name-and-password): items 0 PROCEED, 1 CANCEL, 2 + 26 row + column
// the letters (rows of 26, 26 and 10). State +0x90: 8016F26C letters, 8016F03C buttons; row +0x28, column +0x2C; the
// KSMenuCursor task at +0x7C only draws.
void NameInput(CpuContext* ctx, uint32_t task) {
    constexpr uint32_t kLetters = 0x8016F26C, kButtons = 0x8016F03C;
    const uint32_t work = R32(task + 0x14);
    const uint32_t state = R32(work + 0x90);
    if (state != kLetters && state != kButtons) return;
    const uint32_t list = R32(work + 0x7C);
    View v;
    v.name = "NameInput";
    v.key = work;
    v.ports = R32(work + 0x10) == 0 ? 3u : 1u;
    v.items.push_back(TopLeft(0.4f, 0.67f, PxX(120), PxY(32)));
    v.items.push_back(TopLeft(0.7f, 0.67f, PxX(104), PxY(32)));
    for (int n = 0; n < 62; ++n) {
        const int row = n / 26, column = n % 26;
        const float x = 0.05f + 0.036f * static_cast<float>(column), y = 0.3f + 0.1f * static_cast<float>(row);
        v.items.push_back({x - 0.018f, y, x + 0.018f, y + 0.07f});
    }
    v.selected = state == kLetters ? 2 + 26 * S32(work + 0x28) + S32(work + 0x2C)
                                   : static_cast<int>(OpgaGuest::Call(*ctx, 0x801C2538, {list}));  // GetSelectedIndex
    const int old = v.selected;
    v.select = [ctx, work, list, old](int item) {
        if (item >= 2) {
            W32(work + 0x28, static_cast<uint32_t>((item - 2) / 26));
            W32(work + 0x2C, static_cast<uint32_t>((item - 2) % 26));
        }
        W32(work + 0x90, item >= 2 ? kLetters : kButtons);
        OpgaGuest::Call(*ctx, 0x801C23A0, {list, static_cast<uint32_t>(item)});  // KSMenuCursor::SetSelectedIndex
        OpgaGuest::Call(*ctx, 0x801C218C, {list, static_cast<uint32_t>(item)});  // HighlightItem
        OpgaGuest::Call(*ctx, 0x801C20EC, {list, static_cast<uint32_t>(old)});   // UnhighlightItem
        OpgaGuest::Call(*ctx, kSoundPlay, {0, 2});
    };
    Drive(v);
}

// ------------------------------------------------------------------------------------------------------- Treasure

// Treasure (vault treasure-menu "Pointer hit areas"). All pages read controllers 1 and 2. Boxes of the lists: 208 x 32
// pixels; help line TreasureHelp::SetPage (801F289C).
constexpr uint32_t kTreasureShare = 0x803F87C8;
constexpr uint32_t kHelpPage = 0x801F289C;
Rect TreasureBox(float cy) { return Centered(PxX(146), cy, PxX(208), PxY(32)); }

// Treasure::Update (801DB1F8): the main list, entries whose state (share +0xD44 + 8i) is 4 are not shown.
void TreasureMain(CpuContext* ctx, uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    const uint32_t share = R32(kTreasureShare);
    if (!Ok(work) || !Ok(share) || S32(work + 0xC) != 2 || S32(share + 4) != 0) return;
    // OPGA_TEST_TREASURE_OPEN=1 (testing, tools/mouse-menus-check.mjs): Music and Gallery, locked (state 2) on a card
    // without all 266 cards or Arena rank 30, take the state of Character, so their lists can be pointed at. Memory
    // only; the save is not touched.
    static const bool openAll = [] { const char* e = std::getenv("OPGA_TEST_TREASURE_OPEN"); return e && e[0] == '1'; }();
    if (openAll) {
        for (uint32_t i = 1; i < 3; ++i) {
            if (S32(share + 0xD44 + 8 * i) == 2) W32(share + 0xD44 + 8 * i, R32(share + 0xD44));
        }
    }
    View v;
    v.name = "TreasureMain";
    v.key = work;
    v.ports = 3;
    std::vector<uint32_t> ids;
    for (uint32_t i = 0; i < 3; ++i) {
        if (S32(share + 0xD44 + 8 * i) == 4) continue;
        v.items.push_back(TreasureBox(PxY(125.0f + 36.0f * static_cast<float>(ids.size()))));
        ids.push_back(R32(share + 0xD40 + 8 * i));
    }
    v.selected = S32(work + 0x10);
    v.select = [ctx, work, ids](int k) {
        W32(work + 0x10, static_cast<uint32_t>(k));
        OpgaGuest::Call(*ctx, kSoundPlay, {0, 2});
        OpgaGuest::Call(*ctx, kHelpPage, {ids[static_cast<size_t>(k)]});
    };
    Drive(v);
}

// TreasureCharData::Update (801ED520): the five Character entries, only the open ones (+0x18 + 4i) shown.
void TreasureCharEntries(CpuContext* ctx, uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    if (!Ok(work) || S32(work + 8) != 1) return;
    View v;
    v.name = "TreasureCharEntries";
    v.key = work;
    v.ports = 3;
    int shown = 0;
    for (uint32_t i = 0; i < 5; ++i) {
        if (R32(work + 0x18 + 4 * i) == 0) {
            v.items.push_back({});
            continue;
        }
        v.items.push_back(TreasureBox(RF(0x803FD254) + PxY(36.0f * static_cast<float>(shown++))));
    }
    v.selected = S32(work + 0xC);
    v.select = [ctx, work](int i) {
        W32(work + 0xC, static_cast<uint32_t>(i));
        OpgaGuest::Call(*ctx, kSoundPlay, {0, 2});
        OpgaGuest::Call(*ctx, kHelpPage, {static_cast<uint32_t>(i + 3)});
    };
    Drive(v);
}

// TreasureCharMenu::Update (801EF530): the face wheel at (0.68, 0.76). Its arrows and the faces beside the middle one
// turn it one step (left / right); the turn itself skips locked faces and reloads the model.
void TreasureWheel(uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    if (!Ok(work) || R32(work + 4) != 0) return;  // turning
    View v;
    v.name = "TreasureWheel";
    v.key = work;
    v.ports = 3;
    const float cx = 0.68f * 512.0f, face = 0.9f * 56.0f, pitch = face + 2.0f;
    const float cy = 0.76f;
    v.items = {
        Centered(PxX(cx - 1.5f * face - 4.0f - 16.0f), cy, PxX(32), PxY(32)),  // left arrow
        Centered(PxX(cx + 1.5f * face + 4.0f + 16.0f), cy, PxX(32), PxY(32)),  // right arrow
        Centered(PxX(cx - pitch), cy, PxX(face), PxY(0.9f * 63.0f)),
        Centered(PxX(cx + pitch), cy, PxX(face), PxY(0.9f * 63.0f)),
    };
    v.presses = {PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT};
    Drive(v);
}

// TreasureScrollMenu::Update (801DD12C): Music, Voice, Gallery characters, costume art. +0x10 x, +0x18 / +0x1C / +0x20
// row width / height / gap, +0x2C rows, +0x48 / +0x50 inner clip y, +0x54 row 0 centre, +0x58 cursor row, +0x5C
// scroll, +0x6C shown, +0x70 input on. Up / down wrap and are taken every frame.
void TreasureScroll(uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    if (!Ok(work) || R32(work + 0x6C) == 0 || R32(work + 0x70) == 0) return;
    View v;
    v.name = "TreasureScroll";
    v.key = work;
    v.ports = 3;
    const int rows = std::clamp(S32(work + 0x2C), 0, 256);
    const float x = RF(work + 0x10), w = RF(work + 0x18), h = RF(work + 0x1C), gap = RF(work + 0x20);
    const float top = RF(work + 0x48), bottom = RF(work + 0x50), first = RF(work + 0x54), scroll = RF(work + 0x5C);
    for (int r = 0; r < rows; ++r) {
        const float cy = first + static_cast<float>(r) * (h + gap) - scroll;
        v.items.push_back(cy >= top && cy <= bottom ? Centered(x, cy, w, h) : Rect{});
    }
    v.selected = S32(work + 0x58);
    // The selected row stays in the middle and the rows scroll past it, so pointing would keep moving the list under a
    // still pointer: here only a click selects (and accepts) a row; the wheel scrolls as before.
    v.hoverSelects = false;
    v.step = [rows](int from, int to) { return RingStep(from, to, rows, PAD_BUTTON_UP, PAD_BUTTON_DOWN); };
    Drive(v);
}

// TreasureGallery::Update (801DF088), state 1: Character / Slide Show.
void TreasureGallery(CpuContext* ctx, uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    if (!Ok(work) || S32(work + 4) != 1) return;
    View v;
    v.name = "TreasureGallery";
    v.key = work;
    v.ports = 3;
    v.items = {TreasureBox(PxY(125)), TreasureBox(PxY(161))};
    v.selected = S32(work + 8);
    v.select = [ctx, work](int i) {
        W32(work + 8, static_cast<uint32_t>(i));
        OpgaGuest::Call(*ctx, kSoundPlay, {0, 2});
        OpgaGuest::Call(*ctx, kHelpPage, {i == 0 ? 0x11u : 0x13u});
    };
    Drive(v);
}

// ------------------------------------------------------------------------------------------------- Card Collection

// Card::Update (801EB908, r3 = task; vault card-collection "Pointer hit areas"): step +0x32C 0 set choice, 2 album,
// 6 large card. Both controllers.
void CardCollection(CpuContext* ctx, uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    if (!Ok(work)) return;
    const Rect leftCorner = Centered(PxX(40), 0.49f - PxY(7), PxX(64), PxY(43));
    const Rect rightCorner = Centered(PxX(472), 0.49f - PxY(7), PxX(64), PxY(43));
    View v;
    v.name = "CardCollection";
    v.key = work;
    v.ports = 3;
    switch (S32(work + 0x32C)) {
    case 0:
        v.items = {Centered(0.27f, 0.375f, PxX(272 * 0.9f), PxY(76 * 0.9f)),
                   Centered(0.27f, 0.6f, PxX(240 * 0.9f), PxY(53 * 0.9f))};
        v.selected = S32(work + 0x33C);
        v.step = [](int from, int to) { return RingStep(from, to, 2, PAD_BUTTON_UP, PAD_BUTTON_DOWN); };
        break;
    case 2: {
        constexpr float kX[6] = {40, 112, 184, 264, 336, 408};
        const int set = std::clamp(S32(work + 0x33C), 0, 1);
        const int size = S32(0x803FD1F8 + 4 * static_cast<uint32_t>(set));
        const int last = S32(work + 0x348) * 6 + 6 < size ? 11 : std::max(0, (size - 1) % 12);
        for (int slot = 0; slot < 12; ++slot) {
            const int page = slot / 6, column = (slot % 6) / 2 + 3 * page, row = slot % 2;
            v.items.push_back(slot > last ? Rect{} : TopLeft(PxX(kX[column]), PxY(row != 0 ? 226 : 106), PxX(64), PxY(96)));
        }
        // The page corners turn the page with a click: L / R do what A on the left / right corner does.
        v.items.push_back(leftCorner);
        v.items.push_back(rightCorner);
        v.presses.assign(12, 0);
        v.presses.push_back(PAD_TRIGGER_L);
        v.presses.push_back(PAD_TRIGGER_R);
        v.selected = S32(work + 0x358) != 0 ? -1 : S32(work + 0x354);
        v.idle = S32(work + 0x358) == 0 && RF(work + 0x34C) == 0.0f && RF(work + 0x350) == 0.0f;
        v.select = [ctx, work](int i) {
            W32(work + 0x354, static_cast<uint32_t>(i));
            W32(work + 0x358, 0);
            OpgaGuest::Call(*ctx, kSoundPlay, {0, 2});
        };
        break;
    }
    case 6:
        // The large card: the corner pictures stand for left / right, the previous / next owned card.
        v.items = {leftCorner, rightCorner};
        v.presses = {PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT};
        break;
    default: return;
    }
    Drive(v);
}

// ---------------------------------------------------------------------------------------------- ConfirmMessage

// ConfirmMessage::Update (801D62C0, r3 = task; vault tutorial-and-messages "ConfirmMessage"): YES / NO and the list
// windows. Work +0 id, +8 / +0xC pads 1 / 2 allowed, +0x14 texture group, +0x2C state (2 = input), +0x38 input
// stopped, +0x3C cursor, +0x44 mode (0 buttons). Table 0x80318520 + 0x1C id: +0 bodies, +8 buttons, +0xC first
// button picture. With a body: YES / NO side by side, centred at x 0.35 / 0.65, y 0.65 (0.75 for id 0x1A), left /
// right; without: a list at x 0.1 (left edge), y 0.38 / 0.5 / 0.61 or 0.4196 / 0.5726, up / down. Buttons are drawn
// with the vertical centre at y.
void ConfirmMessage(uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    if (!Ok(work) || S32(work + 0x2C) != 2 || R32(work + 0x38) != 0 || S32(work + 0x44) != 0) return;
    const uint32_t id = R32(work);
    if (id > 0x1A) return;
    const uint32_t entry = 0x80318520 + 0x1C * id;
    const int buttons = std::clamp(S32(entry + 8), 0, 3);
    const bool sideBySide = S32(entry) > 0;
    const int group = R16(work + 0x14);
    View v;
    v.name = "ConfirmMessage";
    v.key = work;
    v.modal = true;
    v.ports = (R32(work + 8) != 0 ? 1u : 0u) | (R32(work + 0xC) != 0 ? 2u : 0u);
    for (int n = 0; n < buttons; ++n) {
        float w = 0.15f, h = 0.07f;
        TextureSize(group, S32(entry + 0xC) + n, w, h);
        if (sideBySide) {
            v.items.push_back(Centered(n == 0 ? 0.35f : 0.65f, id == 0x1A ? 0.75f : 0.65f, w, h));
        } else {
            static constexpr float kThree[3] = {0.38f, 0.5f, 0.61f}, kTwo[2] = {0.4196f, 0.5726f};
            const float y = buttons == 3 ? kThree[n] : kTwo[std::min(n, 1)];
            v.items.push_back({0.1f, y - h / 2, 0.1f + w, y + h / 2});
        }
    }
    v.selected = S32(work + 0x3C);
    v.step = [buttons, sideBySide](int from, int to) {
        return sideBySide ? RingStep(from, to, buttons, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT)
                          : RingStep(from, to, buttons, PAD_BUTTON_UP, PAD_BUTTON_DOWN);
    };
    Drive(v);
}

// ------------------------------------------------------------------------------------------------ Arena opponent

// The Arena's opponent choice (801DA1EC, r3 = task; vault arena-mode): in state 2 (+0x34) left / right choose between
// the two panels at x 0.28 and 0.72 (+0x48 = 0 / 1); controller 1. It runs on top of the battle scene.
void ArenaOpponent(uint32_t task) {
    const uint32_t work = R32(task + 0x14);
    if (!Ok(work) || S32(work + 0x34) != 2) return;
    View v;
    v.name = "ArenaOpponent";
    v.key = work;
    v.ports = 1;
    v.items = {{0.06f, 0.15f, 0.5f, 0.75f}, {0.5f, 0.15f, 0.94f, 0.75f}};
    v.selected = S32(work + 0x48);
    v.step = [](int, int to) -> uint16_t { return to == 0 ? PAD_BUTTON_LEFT : PAD_BUTTON_RIGHT; };
    Drive(v);
}

} // namespace

namespace MouseMenus {

void BeforePadRead() {
    ++g_frame;
    if (MousePointer::Enabled()) {
        // A fight runs when the battle scene exists (battle work *(0x803F8590)) and the pause menu is closed (battle
        // parameter flag 2 at *(0x803F85A0) + 0x180); vault battle-pause-menu-and-cheats "Telling the battle states apart".
        const uint32_t battle = R32(0x803F8590);
        const bool paused = (R32(R32(0x803F85A0) + 0x180) & 2) != 0;
        MousePointer::SetFighting(battle != 0 && !paused);
    }
    // OPGA_TEST_RESET_OPEN=1 (testing, tools/mouse-menus-check.mjs reset): marks all 24 fighters of save record 0
    // (*(0x803F85F0)) as having joined a crew (+0xD3A + 0x34 c; vault save-record), so the captain select's RESET list
    // opens on a card where nobody has joined yet. Memory only; the save is not touched.
    static const bool resetOpen = [] { const char* e = std::getenv("OPGA_TEST_RESET_OPEN"); return e && e[0] == '1'; }();
    if (resetOpen) {
        const uint32_t record = R32(0x803F85F0);
        if (Ok(record, 0x2300)) {
            for (uint32_t c = 0; c < 24; ++c) W8(record + 0xD3A + 0x34 * c, 1);
        }
    }
    MousePointer::BeforePadRead();
}

} // namespace MouseMenus

// ------------------------------------------------------------------------------------------------------- wrappers
// Each runs the pointer for its menu, then the game's own function (the sea map skips its frame after a direct move:
// the move changed its state, as L / R would).

// KSMenuCursor::HandleInput clears the list's change bits, so the game runs first there.
extern "C" void OpgaMouse_MenuCursor(CpuContext* ctx) {
    const uint32_t work = ctx->gpr[3];
    GuestFunctions::NextTranslation(0x801C19DC)(ctx);
    if (MousePointer::Enabled()) MenuCursorView(work);
}
REGISTER_NATIVE_WRAPPER_AS(0x801C19DC, OpgaMouse_MenuCursor, "OpgaMouse_MenuCursor");

extern "C" void OpgaMouse_SeaMap(CpuContext* ctx) {
    if (AdventureSaveHooks::SeaMapFrame(ctx, ctx->gpr[3])) return;  // an adventure auto save is running
    if (MousePointer::Enabled() && SeaMap(ctx, ctx->gpr[3])) return;
    GuestFunctions::NextTranslation(0x801A4AE4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801A4AE4, OpgaMouse_SeaMap, "OpgaMouse_SeaMap");

extern "C" void OpgaMouse_SecondList(CpuContext* ctx) {
    if (MousePointer::Enabled()) SecondListView(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801C320C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801C320C, OpgaMouse_SecondList, "OpgaMouse_SecondList");

extern "C" void OpgaMouse_CharSelect(CpuContext* ctx) {
    if (MousePointer::Enabled()) CharSelectCursor(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801B8FD4)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801B8FD4, OpgaMouse_CharSelect, "OpgaMouse_CharSelect");

extern "C" void OpgaMouse_StageSelect(CpuContext* ctx) {
    if (MousePointer::Enabled()) StageSelect(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801C9CCC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801C9CCC, OpgaMouse_StageSelect, "OpgaMouse_StageSelect");

extern "C" void OpgaMouse_PartySelFighter(CpuContext* ctx) {
    if (MousePointer::Enabled()) PartySelFighter(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x80180EC0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80180EC0, OpgaMouse_PartySelFighter, "OpgaMouse_PartySelFighter");

extern "C" void OpgaMouse_Pause(CpuContext* ctx) {
    if (MousePointer::Enabled()) PauseMenu(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x8016046C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8016046C, OpgaMouse_Pause, "OpgaMouse_Pause");

extern "C" void OpgaMouse_WorldMap(CpuContext* ctx) {
    if (MousePointer::Enabled()) WorldMap(ctx, ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x80176F10)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x80176F10, OpgaMouse_WorldMap, "OpgaMouse_WorldMap");

extern "C" void OpgaMouse_NameInput(CpuContext* ctx) {
    if (MousePointer::Enabled()) NameInput(ctx, ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x8016F96C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x8016F96C, OpgaMouse_NameInput, "OpgaMouse_NameInput");

extern "C" void OpgaMouse_TreasureMain(CpuContext* ctx) {
    if (MousePointer::Enabled()) TreasureMain(ctx, ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801DB1F8)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801DB1F8, OpgaMouse_TreasureMain, "OpgaMouse_TreasureMain");

extern "C" void OpgaMouse_TreasureEntries(CpuContext* ctx) {
    if (MousePointer::Enabled()) TreasureCharEntries(ctx, ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801ED520)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801ED520, OpgaMouse_TreasureEntries, "OpgaMouse_TreasureEntries");

extern "C" void OpgaMouse_TreasureWheel(CpuContext* ctx) {
    if (MousePointer::Enabled()) TreasureWheel(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801EF530)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801EF530, OpgaMouse_TreasureWheel, "OpgaMouse_TreasureWheel");

extern "C" void OpgaMouse_TreasureScroll(CpuContext* ctx) {
    if (MousePointer::Enabled()) TreasureScroll(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801DD12C)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801DD12C, OpgaMouse_TreasureScroll, "OpgaMouse_TreasureScroll");

extern "C" void OpgaMouse_TreasureGallery(CpuContext* ctx) {
    if (MousePointer::Enabled()) TreasureGallery(ctx, ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801DF088)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801DF088, OpgaMouse_TreasureGallery, "OpgaMouse_TreasureGallery");

extern "C" void OpgaMouse_CardCollection(CpuContext* ctx) {
    if (MousePointer::Enabled()) CardCollection(ctx, ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801EB908)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801EB908, OpgaMouse_CardCollection, "OpgaMouse_CardCollection");

extern "C" void OpgaMouse_ArenaOpponent(CpuContext* ctx) {
    if (MousePointer::Enabled()) ArenaOpponent(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801DA1EC)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801DA1EC, OpgaMouse_ArenaOpponent, "OpgaMouse_ArenaOpponent");



extern "C" void OpgaMouse_ConfirmMessage(CpuContext* ctx) {
    if (MousePointer::Enabled()) ConfirmMessage(ctx->gpr[3]);
    GuestFunctions::NextTranslation(0x801D62C0)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x801D62C0, OpgaMouse_ConfirmMessage, "OpgaMouse_ConfirmMessage");
