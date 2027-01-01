// Bundled mod adventure-autosave: Auto Save during Grand Adventure ([mods.adventure-autosave] adventure_auto_save, off
// by default; opga-recomp issue 5). Not in the game.
//
// The game writes an adventure only from the map menu's Save/Quit, and its own Auto Save (Options > Auto Save, record
// +0x728 bit 2) runs only on entering the main menu and the Grand Battle menu, never on the sea map, and not after the
// credits. With this option on and the game's Auto Save on, the runtime also saves:
//   - after each battle, once the sea map is back and idle (KSAdventureMap::Init for scenes 0xF / 0x10, 801A68F0);
//   - after moving to another area (YES on 'Go to the next map?' or an area picked on the World Map: 801A2240 loads it
//     inside the same map task), once the new area's map is idle;
//   - after a cleared adventure: the credits' return to the main menu runs the game's own auto-save test.
// Vault: entities/adventure-map ("Main states", "Idle test"), entities/adventure-menus ("Save/Quit"), entities/top-menu.
//
// Map saves do what the map menu's Save does (801A138C, 801A12A8), with the auto-save card mode instead of the asked
// one: the 0x210-byte adventure state (map work +0x3AE15) goes into the captain's slot of record 0 (+0x165C +
// 0x214 * captain, used word at +0x1658 + 0x214 * captain; captain = map work +0x3B02C), then, when the record differs
// from its compare copy (800760D8), the card task 8007C488(3) writes it. On success map work +0x10 / +0x14 are set and
// record 0 is copied to record 1 (8007607C), so leaving the map later does not roll the slot back (8019D378). The map
// takes no input while the task runs (adventure.map.idle's Hold(): its idle state is skipped).
//
// The card window stays hidden, the way quick-start hides the boot save (auto_load_save): 2 "Checking" and
// 0x10 "Saving" need nothing, 0x14 "OK to save?" and 0x15 "Overwrite?" are answered YES, 0x11 "Saved game data." A.
// Any other text (no card, no space, an error, a changed card) shows the window, and the player answers as usual.
//
// While the hidden window lives, the word "Saving" is drawn in the bottom right corner by the game's own sprite
// draw SnDraw::DrawTiledSprite 80154A1C, from the window's draw ConfirmMessage::Draw 801D5D10 (draw priority of the
// card window). The word is cut out of the game's own picture "Saving "One Piece Grand Adventure" data on the
// Memory Card in Slot A. ..." (message.tpl picture 45 of the window's texture group: C4, 336 x 80, RGB5A3 palette,
// white letters with a black outline): columns 0-55, rows 4-21, as it sits in guest RAM. Nothing of the game is
// shipped.
//
// Hook points: adventure.map.idle (with its reason battle / area, and Hold()), adventure.map.exit, card.task.start,
// card.task.update, card.window, menu.top.auto_save, menu.top.auto_save_test. The card points are shared with
// quick-start; each mod handles only the tasks it adopted. The sea map's idle frame reaches mouse-menus (menu.update)
// only when this mod does not hold the map.
//
// Option: [mods.adventure-autosave] adventure_auto_save (read once); the mod turned off ([mods] disabled,
// --disable-mod adventure-autosave) saves nothing and keeps no guest block.
// Test:   OPGA_TEST_ADVENTURE_SAVE=1 also saves at the first idle frame of the map (a new adventure); 1 and 2 write the
//         record to adventure_record.bin after each save of this module; 3 also opens every area of the adventure in
//         memory (state +0x1B, 16 bits), so the World Map can change the area; 4 is 1 with the game's Auto Save turned off
//         first (record +0x728 bit 2, the byte at +0x728: defaults 0x802F01D0 start with 0x04). OPGA_TRACE_ADVENTURE_SAVE=1 logs the card texts
//         and the window draws.
#include "adventure_save.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/bundled.h"
#include "mods/mod_ram.h"
#include "mods/points/adventure.h"
#include "mods/points/card.h"
#include "mods/points/menu.h"
#include "mods/tables_layout.h"
#include "runtime_log.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Its own namespace: the runtime's unity build may put two bundled mods into one translation unit.
namespace bundled_adventure_autosave {
namespace {

namespace adventure = mods::points::adventure;
namespace card = mods::points::card;
namespace menu = mods::points::menu;

uint32_t R32(uint32_t a) { return Memory::Read32(a); }
void W32(uint32_t a, uint32_t v) { Memory::Write32(a, v); }

// Save record
constexpr uint32_t kCurrentRecord = 0x803F85F0;  // r13-0x77B0
constexpr uint32_t kRecordSize = 0x2218;         // first word of a valid record
constexpr uint32_t kSlotUsed = 0x1658, kSlotState = 0x165C, kSlotStride = 0x214, kStateSize = 0x210;
constexpr uint32_t kCaptains = 5;
// Guest functions
constexpr uint32_t kCardCreate = 0x8007C488;     // (mode) -> task
constexpr uint32_t kCardDone = 0x8007C278;       // (task): card work +0xC0 once +8 == 2 (window closed)
constexpr uint32_t kAutoSaveOption = 0x80073CE0; // record +0x728 bit 2
constexpr uint32_t kRecordChanged = 0x800760D8;  // record 0 differs from its compare copy
constexpr uint32_t kSnapshot = 0x8007607C;       // record 0 -> record 1
constexpr uint32_t kDrawTiledSprite = 0x80154A1C;
constexpr uint32_t kCardMode = 3;                // auto save (StepAutoSave 802E48CC, flow kind 6)
// KSAdventureMap work
constexpr uint32_t kMapSavedThisVisit = 0x10, kMapSaveSucceeded = 0x14;
constexpr uint32_t kMapAreaChange = 0x24, kMapMenuOpen = 0x30;
constexpr uint32_t kMapTasks[] = {0x4C, 0x50, 0x54, 0x70, 0x74};  // dialog, card, World Map, tutorial, secret message
constexpr uint32_t kMapState = 0xD0, kStateIdle = 0x801A4AE4;
constexpr uint32_t kMapStateBlock = 0x3AE15, kMapCaptain = 0x3B02C;
constexpr uint32_t kIdleFramesBeforeSave = 20;
// MemoryCard work / flow block / window (quick-start.cpp, vault entities/memory-card-dialogs)
constexpr uint32_t kCardWorkMode = 0x04, kCardWindow = 0x10, kCardFinished = 0xC0;
constexpr uint32_t kTaskWork = 0x14;
constexpr uint32_t kWindowGroup = 0x14, kWindowInputMode = 0x44, kWindowHidden = 0x74;
constexpr uint32_t kFlow = 0x803F7CC0;
constexpr uint32_t kFlowKind = kFlow + 0x00, kFlowStep = kFlow + 0x04, kFlowText = kFlow + 0x08;
constexpr uint32_t kFlowLastText = kFlow + 0x0C, kFlowAnswered = kFlow + 0x10, kFlowAnswer = kFlow + 0x14;
constexpr uint32_t kFlowTextMs = kFlow + 0xCC;  // ms a success text has been up; StepAutoSave ends 0x11 past 0x5DC
constexpr uint32_t kSaveKind = 6;
constexpr uint32_t kSlotABusy = 0x803EDA40, kSlotAResult = 0x803EDA50;
constexpr int32_t kCardNoFile = -4;
constexpr uint32_t kHiddenFrameLimit = 600;
constexpr uint32_t kMinHintFrames = 60;  // "Saved game data." is held until "Saving" was up this long (1 s)
// Texture groups (TexMan::Get 802CC200): *(*TexManSlot(group)) + index * 0x18 = record (texman.slots, read through its
// copy: mods/tables_layout.h)
constexpr uint32_t kSavingPicture = 45;  // message.tpl: Saving "One Piece Grand Adventure" data on the Memory Card ...
constexpr int kSourceW = 336, kSourceH = 80, kSourceFormat = 8;
constexpr int kCropX = 0, kCropY = 4, kCropW = 56, kCropH = 18;  // "Saving"; columns 54-55 and row 22 are empty
// The hint on screen (0-1 units of the game picture, size = texels / (512, 448))
constexpr double kHintRight = 0.955, kHintBottom = 0.835, kHintScale = 1.0;  // above the help line's band
constexpr uint32_t kDrawRightBottom = 0x3000 | 0xC000;  // x is the right edge, y the bottom
// Block layout (AdventureSave::BlockBase())
constexpr uint32_t kOffRecord = 0x000, kOffEntry = 0x020, kOffImage = 0x040, kOffPaletteHeader = 0x080;
constexpr uint32_t kOffColour = 0x0A0, kOffPalette = 0x0C0, kOffTexels = 0x100;
constexpr uint32_t kTexelBytes = ((kCropW + 7) / 8) * ((kCropH + 7) / 8) * 32;
static_assert(kOffTexels + kTexelBytes <= AdventureSave::kBlockSize, "the block holds the hint");

uint32_t Block(uint32_t offset) { return AdventureSave::BlockBase() + offset; }

bool Trace() {
    static const bool on = [] { const char* v = std::getenv("OPGA_TRACE_ADVENTURE_SAVE"); return v && v[0] == '1'; }();
    return on;
}

int TestMode() {
    static const int mode = [] { const char* v = std::getenv("OPGA_TEST_ADVENTURE_SAVE"); return v ? std::atoi(v) : 0; }();
    return mode;
}

enum class Why { Battle, Area, Test };
const char* WhyName(Why w) { return w == Why::Battle ? "after a battle" : w == Why::Area ? "after an area change" : "test"; }

// A map save that is waiting for the idle map, or running.
struct MapSave {
    bool pending = false;
    Why why = Why::Battle;
    uint32_t idleFrames = 0;
    uint32_t task = 0;      // the card task we created
    uint32_t work = 0;      // the map work it belongs to
} g_map;
bool g_testDone = false;

// The card task of a save of ours, from its creation to its end.
struct CardRun {
    bool active = false;   // ours (hidden window, hint)
    bool shown = false;    // a text needed the player: the window is visible, no hint
    bool finished = false;
    bool succeeded = false;
    uint32_t task = 0;
    uint32_t window = 0;   // ConfirmMessage task
    uint32_t hiddenFrames = 0;
    uint32_t hintFrames = 0;
} g_card;
bool g_creating = false;  // the next 8007C488(3) is ours
bool g_creditsSave = false;

// The "Saving" texture in the block: 0 not made yet, 1 ready, -1 the picture did not match (no hint, saves still run).
int g_hint = 0;

bool CardReady(bool noFileOk) {
    if (R32(kSlotABusy) != 0) return false;
    const int32_t result = static_cast<int32_t>(R32(kSlotAResult));
    return result == 0 || (noFileOk && result == kCardNoFile);
}

void LatchShown(const char* why, uint32_t text) {
    if (!g_card.active || g_card.shown) return;
    g_card.shown = true;
    RT_LOGF(RT_TAG_HLE, "adventure save: memory-card window shown (%s, text 0x%X)\n", why, text);
}

void HideWindow(uint32_t window) {
    const uint32_t work = window != 0 ? R32(window + kTaskWork) : 0;
    if (work == 0) return;
    W32(work + kWindowHidden, 1);
    W32(work + kWindowInputMode, 2);
}

bool MapIdle(uint32_t work) {
    if (R32(work + kMapState) != kStateIdle || R32(work + kMapMenuOpen) != 0 || R32(work + kMapAreaChange) != 0) return false;
    for (uint32_t offset : kMapTasks) if (R32(work + offset) != 0) return false;
    return true;
}

void DumpRecord() {
    if (TestMode() == 0) return;
    if (std::FILE* f = std::fopen("adventure_record.bin", "wb")) {
        const uint32_t record = R32(kCurrentRecord);
        for (uint32_t i = 0; i < 2 * kRecordSize; ++i) std::fputc(Memory::Read8(record + i), f);
        std::fclose(f);
    }
}

void StartMapSave(CpuContext* ctx, uint32_t work) {
    const Why why = g_map.why;
    g_map.pending = false;
    g_map.idleFrames = 0;
    const uint32_t record = R32(kCurrentRecord);
    if (record == 0 || R32(record) != kRecordSize) {
        RT_LOGF(RT_TAG_HLE, "adventure save: no save (%s): the current record 0x%08X is not valid\n", WhyName(why), record);
        return;
    }
    if (OpgaGuest::Call(*ctx, kAutoSaveOption) == 0) {
        RT_LOGF(RT_TAG_HLE, "adventure save: no save (%s): the game's Auto Save is off\n", WhyName(why));
        return;
    }
    const uint32_t captain = R32(work + kMapCaptain);
    if (captain >= kCaptains) {
        RT_LOGF(RT_TAG_HLE, "adventure save: no save (%s): captain %u\n", WhyName(why), captain);
        return;
    }
    // 801A138C: the captain's slot of record 0 takes the map state.
    W32(record + kSlotUsed + kSlotStride * captain, 1);
    for (uint32_t i = 0; i < kStateSize; ++i) {
        Memory::Write8(record + kSlotState + kSlotStride * captain + i, Memory::Read8(work + kMapStateBlock + i));
    }
    if (OpgaGuest::Call(*ctx, kRecordChanged) == 0) {
        RT_LOGF(RT_TAG_HLE, "adventure save: nothing new to save (%s)\n", WhyName(why));
        return;
    }
    g_creating = true;
    const uint32_t task = OpgaGuest::Call(*ctx, kCardCreate, {kCardMode});
    g_creating = false;
    if (task == 0) {
        RT_LOGF(RT_TAG_HLE, "adventure save: the card task could not be created (%s)\n", WhyName(why));
        return;
    }
    g_map.task = task;
    g_map.work = work;
    RT_LOGF(RT_TAG_HLE, "adventure save: saving %s (captain %u, area %u)\n", WhyName(why), captain,
            Memory::Read8(work + kMapStateBlock));
}

// The card task of a map save has ended (801A12A8 after 8007C278).
void FinishMapSave(CpuContext* ctx) {
    const uint32_t task = g_map.task, work = g_map.work;
    const bool ok = g_card.task == task && g_card.succeeded;
    if (ok) {
        W32(work + kMapSavedThisVisit, 1);
        W32(work + kMapSaveSucceeded, 1);
        OpgaGuest::Call(*ctx, kSnapshot);
        RT_LOG(RT_TAG_HLE) << "adventure save: saved" << std::endl;
        DumpRecord();
    } else {
        RT_LOG(RT_TAG_HLE) << "adventure save: not saved (the card task ended without success)" << std::endl;
    }
    Memory::Write16(task + 8, static_cast<uint16_t>(Memory::Read16(task + 8) | 0x8000));  // delete the task
    g_map.task = 0;
    g_map.work = 0;
    if (g_card.task == task) g_card.active = false;
}

// Cuts "Saving" out of picture 45 of the window's texture group into the block. Returns false while the window's pac
// is not loaded yet.
bool MakeHint(uint32_t windowWork) {
    if (g_hint != 0) return g_hint > 0;
    const int32_t group = static_cast<int16_t>(Memory::Read16(windowWork + kWindowGroup));
    if (group < 0 || group > 0xFF) return false;
    const uint32_t table = R32(mods::tables::TexManSlot(static_cast<uint32_t>(group)));
    const uint32_t records = table != 0 ? R32(table) : 0;
    if (records == 0) return false;
    const uint32_t source = records + kSavingPicture * 0x18;
    const uint32_t entry = R32(source);
    if (entry == 0) return false;
    const uint32_t image = R32(entry), palette = R32(entry + 4);
    if (image == 0 || palette == 0) return false;
    const int h = Memory::Read16(image), w = Memory::Read16(image + 2);
    const uint32_t format = R32(image + 4), data = R32(image + 8);
    const uint32_t entries = Memory::Read16(palette), paletteData = R32(palette + 8);
    auto refuse = [&](const char* why) {
        RT_LOGF(RT_TAG_HLE, "adventure save: no \"Saving\" hint: %s (picture %u: %d x %d, format %u, %u colours)\n", why,
                kSavingPicture, w, h, format, entries);
        g_hint = -1;
        return false;
    };
    if (w != kSourceW || h != kSourceH || format != kSourceFormat || data == 0) return refuse("not the expected picture");
    if (entries < 16 || paletteData == 0) return refuse("no 16-colour palette");
    auto index = [&](int x, int y) {
        const uint32_t tile = static_cast<uint32_t>((y / 8) * (kSourceW / 8) + x / 8);
        const uint8_t b = Memory::Read8(data + tile * 32 + static_cast<uint32_t>((y % 8) * 4 + (x % 8) / 2));
        return (x & 1) ? (b & 15) : (b >> 4);
    };
    auto transparent = [&](int i) {
        const uint16_t c = Memory::Read16(paletteData + 2 * static_cast<uint32_t>(i));
        return (c & 0x8000) == 0 && (c & 0x7000) == 0;
    };
    // The cut must hold the whole word and nothing of the next one or the next line.
    for (int y = 0; y < kCropY + kCropH + 1; ++y) {
        for (int x = 0; x < kCropW; ++x) {
            const bool inside = y >= kCropY && y < kCropY + kCropH && x < kCropW - 2;
            if (!inside && !transparent(index(x, y))) return refuse("the word is not where it was");
        }
    }
    const int fill = index(0, 0);
    // texels: C4, 8 x 8 tiles of 32 bytes
    const int tilesX = (kCropW + 7) / 8, tilesY = (kCropH + 7) / 8;
    uint32_t p = Block(kOffTexels);
    for (int ty = 0; ty < tilesY; ++ty)
        for (int tx = 0; tx < tilesX; ++tx)
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; x += 2) {
                    const int X = tx * 8 + x, Y = ty * 8 + y;
                    const int a = (Y < kCropH && X < kCropW) ? index(kCropX + X, kCropY + Y) : fill;
                    const int b = (Y < kCropH && X + 1 < kCropW) ? index(kCropX + X + 1, kCropY + Y) : fill;
                    Memory::Write8(p++, static_cast<uint8_t>(a << 4 | b));
                }
    // palette and headers copied from the game's own, with our data pointers and size
    for (uint32_t k = 0; k < 16; ++k) Memory::Write16(Block(kOffPalette + 2 * k), Memory::Read16(paletteData + 2 * k));
    for (uint32_t k = 0; k < 0xC; k += 4) W32(Block(kOffPaletteHeader + k), R32(palette + k));
    Memory::Write16(Block(kOffPaletteHeader), 16);
    W32(Block(kOffPaletteHeader + 8), Block(kOffPalette));
    for (uint32_t k = 0; k < 0x24; k += 4) W32(Block(kOffImage + k), R32(image + k));
    Memory::Write16(Block(kOffImage), kCropH);
    Memory::Write16(Block(kOffImage + 2), kCropW);
    W32(Block(kOffImage + 8), Block(kOffTexels));
    W32(Block(kOffEntry), Block(kOffImage));
    W32(Block(kOffEntry + 4), Block(kOffPaletteHeader));
    // record {entry, 0, 0, format, u16 W, u16 H, u16 tag 0 (not the 4-stage path), 0}
    for (uint32_t k = 0; k < 0x18; k += 4) W32(Block(kOffRecord + k), 0);
    W32(Block(kOffRecord), Block(kOffEntry));
    W32(Block(kOffRecord + 0xC), kSourceFormat);
    Memory::Write16(Block(kOffRecord + 0x10), kCropW);
    Memory::Write16(Block(kOffRecord + 0x12), kCropH);
    g_hint = 1;
    RT_LOGF(RT_TAG_HLE, "adventure save: \"Saving\" hint cut from message picture %u of group %d (%d x %d)\n",
            kSavingPicture, group, kCropW, kCropH);
    return true;
}

void DrawHint(CpuContext* ctx) {
    ++g_card.hintFrames;
    const uint32_t alpha = g_card.hintFrames >= 8 ? 255u : g_card.hintFrames * 32u;
    W32(Block(kOffColour), 0xFFFFFF00u | alpha);
    OpgaGuest::Call(*ctx, kDrawTiledSprite, {0, Block(kOffColour), 0, Block(kOffRecord), kDrawRightBottom, 0},
                    {kHintRight, kHintBottom, kHintScale, kHintScale});
}


// ---------------------------------------------------------------------------------------------------- the sea map

// adventure.map.idle: KSAdventureMap::UpdateFreeSail 801A4AE4(work), before anything else of that frame. Holds the
// map while a save of this module runs (the map takes no input meanwhile).
void OnMapIdle(adventure::MapIdle& idle) {
    if (!AdventureSave::Enabled()) return;
    // What brought the map here: the map is back from a battle (KSAdventureMap::SetBattleResult 801A68F0 for scenes
    // 0xF / 0x10), or the next area was loaded (801A2240: YES on 'Go to the next map?', or the World Map).
    if (idle.reason == adventure::Reason::Battle) {
        g_map.pending = true;
        g_map.why = Why::Battle;
        g_map.idleFrames = 0;
    } else if (idle.reason == adventure::Reason::Area) {
        if (!g_map.pending || g_map.why != Why::Battle) g_map.why = Why::Area;
        g_map.pending = true;
        g_map.idleFrames = 0;
    }
    CpuContext* ctx = idle.cpu;
    const uint32_t work = idle.work;
    if (work == 0) return;
    if (g_map.task != 0) {
        if (g_map.work == work && OpgaGuest::Call(*ctx, kCardDone, {g_map.task}) != 0) FinishMapSave(ctx);
        return idle.Hold();
    }
    if ((TestMode() == 1 || TestMode() == 4) && !g_testDone) {
        g_testDone = true;
        if (TestMode() == 4) {
            const uint32_t record = R32(kCurrentRecord);
            Memory::Write8(record + 0x728, static_cast<uint8_t>(Memory::Read8(record + 0x728) & ~4u));
            RT_LOGF(RT_TAG_HLE, "adventure save: test: the game's Auto Save turned off (option %u)\n",
                    OpgaGuest::Call(*ctx, kAutoSaveOption));
        }
        g_map.pending = true;
        g_map.why = Why::Test;
    }
    if (TestMode() == 3 && !g_testDone) {
        g_testDone = true;
        Memory::Write8(work + kMapStateBlock + 0x1B, 0xFF);
        Memory::Write8(work + kMapStateBlock + 0x1C, 0xFF);
        RT_LOG(RT_TAG_HLE) << "adventure save: test: every area opened" << std::endl;
    }
    if (!g_map.pending) return;
    if (!MapIdle(work)) {
        g_map.idleFrames = 0;
        return;
    }
    if (++g_map.idleFrames < kIdleFramesBeforeSave) return;
    StartMapSave(ctx, work);
    if (g_map.task != 0) idle.Hold();
}

// adventure.map.exit: KSAdventureMap::Exit 8019D378(work, exit): the adventure is left; nothing is pending any more.
void OnMapExit(adventure::Map&) {
    g_map.pending = false;
    g_map.idleFrames = 0;
}

// ------------------------------------------------------------------------------------------------- the card task

// card.task.start: MemoryCard::Create 8007C488(mode) returned `task`.
void OnTaskStart(card::TaskStart& start) {
    if (g_creating && start.mode == kCardMode && start.task != 0) {
        g_card = CardRun{};
        g_card.active = true;
        g_card.task = start.task;
    } else if (g_card.active && g_card.task != start.task) {
        // another card task: ours has ended
        g_card.active = false;
    }
}

// card.task.update, before MemoryCard::UpdateFlow 8007BB60(work): the answers.
void BeforeTaskUpdate(card::TaskUpdate& update) {
    const uint32_t work = update.work;
    if (!g_card.active || g_card.shown || g_card.finished || work == 0 || R32(g_card.task + kTaskWork) != work) return;
    if (R32(work + kCardWorkMode) != kCardMode || R32(kFlowKind) != kSaveKind) return;
    const uint32_t text = R32(kFlowText), step = R32(kFlowStep);
    const bool holdSaved = text == 0x11 && step == 0xB && g_hint > 0 && g_card.hintFrames < kMinHintFrames;
    if (holdSaved) W32(kFlowTextMs, 0);  // the text's own timeout (802e4c60) waits for the hint too
    if (Trace() && text == 0x11) {
        RT_LOGF(RT_TAG_HLE, "adventure save: 0x11 before: answered %u answer %u ms %u last 0x%X hint %d frames %u\n",
                R32(kFlowAnswered), R32(kFlowAnswer), R32(kFlowTextMs), R32(kFlowLastText), g_hint, g_card.hintFrames);
    }
    if (R32(kFlowLastText) != text) return;  // the step resets the answer on the first frame of a text
    bool answer = false;
    switch (text) {
    case 0x14: answer = step == 5 && CardReady(true); break;   // OK to save? (no file yet)
    case 0x15: answer = step == 5 && CardReady(false); break;  // Overwrite the existing file?
    case 0x11:                                                 // Saved game data.
        answer = step == 0xB && !holdSaved && CardReady(false);
        break;
    default: break;
    }
    if (answer) {
        W32(kFlowAnswer, 1);
        W32(kFlowAnswered, 1);
    }
}

// card.task.update, after the step: the window stays hidden, or shows for good.
void AfterTaskUpdate(card::TaskUpdate& update) {
    const uint32_t work = update.work;
    if (Trace() && g_card.active) {
        static uint32_t last = ~0u;
        const uint32_t now = R32(kFlowText) | R32(kFlowStep) << 8 | (R32(g_card.task + kTaskWork) == work ? 1u : 0u) << 16;
        if (now != last) {
            last = now;
            RT_LOGF(RT_TAG_HLE, "adventure save: card work=0x%08X task work=0x%08X text 0x%X step 0x%X window 0x%08X\n", work,
                    R32(g_card.task + kTaskWork), R32(kFlowText), R32(kFlowStep), R32(work + kCardWindow));
        }
    }
    if (!g_card.active || work == 0 || R32(g_card.task + kTaskWork) != work) return;
    g_card.window = R32(work + kCardWindow);
    if (R32(work + kCardFinished) != 0) {
        if (g_map.task != g_card.task) g_card.active = false;  // a credits save: the top menu deletes the task
        return;
    }
    if (g_card.shown) return;
    const uint32_t text = R32(kFlowText);
    if (text <= 1) {  // 0 ended without saving, 1 saved
        if (!g_card.finished) {
            g_card.finished = true;
            g_card.succeeded = text == 1;
            if (g_creditsSave) {
                RT_LOG(RT_TAG_HLE) << "adventure save: " << (text == 1 ? "saved" : "not saved") << " after the credits" << std::endl;
                g_creditsSave = false;
            }
        }
    } else if (text != 2 && text != 0x10 && text != 0x11 && text != 0x14 && text != 0x15) {
        return LatchShown("the card needs an answer", text);
    } else if (++g_card.hiddenFrames > kHiddenFrameLimit) {
        return LatchShown("the card takes too long", text);
    }
    HideWindow(g_card.window);
}

// card.window: ConfirmMessage::Draw 801D5D10. The card window of a save of ours stays hidden and draws "Saving" instead.
bool g_drawOurs = false;  // before half -> after half

void BeforeWindowDraw(card::Window& draw) {
    const uint32_t arg = draw.window;
    g_drawOurs = AdventureSave::Enabled() && g_card.active && !g_card.shown && g_card.window != 0 &&
                 (arg == g_card.window || arg == R32(g_card.window + kTaskWork));
    if (Trace() && g_card.active) {
        static uint32_t logged = 0;
        if (logged++ < 40) {
            RT_LOGF(RT_TAG_HLE, "adventure save: window draw r3=0x%08X window=0x%08X work=0x%08X shown=%d ours=%d hint=%d frames=%u\n",
                    arg, g_card.window, g_card.window ? R32(g_card.window + kTaskWork) : 0, g_card.shown, g_drawOurs, g_hint,
                    g_card.hintFrames);
        }
    }
    if (g_drawOurs) HideWindow(g_card.window);
}

void AfterWindowDraw(card::Window& draw) {
    const bool ours = g_drawOurs;
    g_drawOurs = false;
    if (ours && MakeHint(R32(g_card.window + kTaskWork))) DrawHint(draw.cpu);
}

// ------------------------------------------------------------------------------------------------ the top menu

// menu.top.auto_save: KSTopMenu::DispatchMode 801CEC28. After a cleared adventure the main menu runs the game's
// auto-save test as for every other way into the menu, including its +0x1AB8 bit 0.
bool AutoSaveAfterCredits(menu::TopMenu&, bool run) {
    if (!AdventureSave::Enabled()) return run;
    g_creditsSave = true;
    RT_LOG(RT_TAG_HLE) << "adventure save: the credits are over; the main menu runs the game's auto-save test" << std::endl;
    return true;
}

// menu.top.auto_save_test: KSTopMenu::StateAutoSave 801CE744(work): Auto Save on and the record changed ->
// 8007C488(3). After the credits that save is ours (hidden window, hint).
bool g_testOurs = false;  // before half -> after half

void BeforeAutoSaveTest(menu::TopMenu&) {
    g_testOurs = g_creditsSave;
    g_creating = g_testOurs;
}

void AfterAutoSaveTest(menu::TopMenu&) {
    const bool ours = g_testOurs;
    g_testOurs = false;
    g_creating = false;
    if (ours && !g_card.active) {
        g_creditsSave = false;
        RT_LOG(RT_TAG_HLE) << "adventure save: nothing saved after the credits (Auto Save off or nothing new)" << std::endl;
    }
}

void Subscribe(mods::OwnerId owner) {
    // The "Saving" texture's block in the runtime arena, taken at boot whether or not the option is on.
    const uint32_t block = mods::modram::Allocate(AdventureSave::kBlockSize, "adventure-autosave", "\"Saving\" texture");
    if (block == 0) return;
    AdventureSave::BlockAddress().store(block, std::memory_order_relaxed);
    AdventureSave::ModOn().store(true, std::memory_order_relaxed);
    adventure::mapIdle.Subscribe(owner, &OnMapIdle);
    adventure::mapExit.Subscribe(owner, &OnMapExit);
    card::taskStart.Subscribe(owner, &OnTaskStart);
    card::taskUpdate.Subscribe(owner, &BeforeTaskUpdate, &AfterTaskUpdate);
    card::window.Subscribe(owner, &BeforeWindowDraw, &AfterWindowDraw);
    menu::topAutoSave.Subscribe(owner, &AutoSaveAfterCredits);
    menu::topAutoSaveTest.Subscribe(owner, &BeforeAutoSaveTest, &AfterAutoSaveTest);
}

// The option of F10 > Mods (read once, at the start).
const mods::BundledModOption kOptions[] = {
    {"adventure_auto_save", "Auto Save during Grand Adventure", mods::BundledOptionType::Bool, false,
     "With the game's own Options > Auto Save on, the adventure is also saved after each battle, after moving to a new "
     "area and after an adventure is cleared."},
};

}  // namespace
}  // namespace bundled_adventure_autosave

OPGA_BUNDLED_MOD_WITH_OPTIONS("adventure-autosave", "Adventure auto save", bundled_adventure_autosave::Subscribe,
                              bundled_adventure_autosave::kOptions);
