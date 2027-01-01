// The character select's costume picker, random pick and Tournament roll (mods/costume_picker.h; docs/mod-system-phase6.md
// step 5). Runtime tier, attached always; for a fighter whose offered list is the game's every handler runs the layer
// under it alone.
#include "mods/costume_picker.h"

#include "guest_abi/cpu_context.h"
#include "mods/chara_pages.h"
#include "memory.h"
#include "mods/costumes.h"
#include "mods/hook_hub.h"
#include "mods/points/costume.h"
#include "mods/points/guest.h"
#include "mods/sites.h"
#include "mods/stage_pages.h"
#include "mods/text_service.h"
#include "mods/texman_runtime.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

OPGA_SITE(game_KSRecordQuery__GetCostumeFlags)           // 80193574
OPGA_SITE(game_KSCharSelectCursor__OpenCostumeList)      // 801B3F68
OPGA_SITE(game_KSCharSelectCursor__UpdateGrid)           // 801B6E40
OPGA_SITE(game_KSCharSelectCursor__UpdateRandomPick)     // 801B7850
OPGA_SITE(game_KSCharSelect__LoadCostumePac)             // 801BA25C
OPGA_SITE(game_KSCharSelect__ShowCostumeList)            // 801BE158
OPGA_SITE(game_KSCharSelect__StateRandomFillCpu)         // 801BE6BC

namespace mods::costume_picker {
namespace {

// KSCharSelect work (vault entities/character-select): the settings block pointer +0x39F6C (side s at +0x64 s: +4
// fighter, +8 costume, +0xC support; +0x7F4 the mode, 2 Tournament; the Tournament entrants +0x108 + 0x64 n), the picks
// so far +0xE8, the human pickers +0xE4, the portrait graphs *(*(+0xF8 + 4 s) + 0x14), the costume pack's pending flag
// +0x32718 + 4 s, its loaded flag per id +0x78 + 4 id (OnCostumePacLoaded 801BA120), the costume items +0x32730 + 0xDC s
// (0x2C each), the label sprites + (5 s + 0x457) x 0xB4 + 0x228 and the name plate + (s + 0x46C) x 0xB4 + 0x228 (0xB4
// each; +0xC group, +0x10 index: KSSprite::DrawPicture 801C8488 calls TexMan::Get with them every draw).
constexpr uint32_t kWorkSize = 0x39F78, kBlock = 0x39F6C, kPicks = 0xE8, kHumans = 0xE4, kGraphs = 0xF8;
constexpr uint32_t kPending = 0x32718, kLoaded = 0x78;
constexpr uint32_t kSide = 0x64, kFighter = 4, kCostume = 8, kMode = 0x7F4, kEntrants = 0x108, kTournament = 2;
constexpr uint32_t kSpriteSize = 0xB4, kSpriteIndex = 0x10;
constexpr uint32_t LabelSprite(uint32_t side, uint32_t row) { return (5 * side + 0x457) * kSpriteSize + 0x228 + row * kSpriteSize; }
constexpr uint32_t NamePlate(uint32_t side) { return (side + 0x46C) * kSpriteSize + 0x228; }
// KSCharSelectCursor (0x10C bytes): +0xC busy, +0x18 state (2 the costume list), +0x2C picker index, +0x40 the random
// pick's frame count, +0xB4 the selected item, +0xC0 the list's count, +0xFC the work.
constexpr uint32_t kCursorBusy = 0xC, kCursorState = 0x18, kCursorPicker = 0x2C, kCursorCounter = 0x40;
constexpr uint32_t kCursorSelected = 0xB4, kCursorCount = 0xC0, kCursorWork = 0xFC;
constexpr uint32_t kStateCostume = 2;
// KSCharSelectCHGraph: +0x3C id, +0x44 group, +0x4C index of the incoming picture, +4 / +0x1C the fade counters, +0x50
// the update function (UpdateCrossFade 801B2B20), as UpdateGrid writes them at 801B7450-801B7548.
constexpr uint32_t kGraphId = 0x3C, kGraphGroup = 0x44, kGraphIndex = 0x4C, kGraphFade = 4, kGraphFade2 = 0x1C, kGraphUpdate = 0x50;
constexpr uint32_t kCrossFade = 0x801B2B20u;
constexpr uint32_t kPortraitGroup = 0xD, kNameBase = 0x56, kLabelGroup = 5;
// Pads (0x80392430 + 0x34 port): +0x10 the repeat word UpdateGrid passes to ListHandleInput (801B6EFC); the Tournament ORs
// in port 1's (0x80392474, 801B6F5C). 0x80392460 = 1 stops the grid (801B6E5C).
constexpr uint32_t kPadRepeat = 0x80392440u, kPadStride = 0x34, kPadStop = 0x80392460u;
constexpr uint32_t kUp = 0x81, kDown = 0x102;
constexpr uint32_t kRandSeed = 0x803F8488u;          // rand 80226D54
constexpr uint32_t kRandomPickFrames = 0x803FC880u;  // the float UpdateRandomPick compares its count with (30.0)
constexpr uint32_t kSoundPlay = 0x80231A20u, kSoundMove = 2;  // Sound::Play(0, id)
// GetCostumeFlags' callers (the return addresses of their bl): ShowCostumeList 801BE1B0, HideCostumeList 801BDD94,
// UpdateRandomPick 801B7A20, StateRandomFillCpu 801BE730.
constexpr uint32_t kFromShow = 0x801BE1B4u, kFromHide = 0x801BDD98u, kFromRandom = 0x801B7A24u, kFromRoll = 0x801BE734u;
constexpr uint32_t kFirstExtendedId = 0x18;

uint32_t R32(uint32_t a) { return Memory::Read32(a); }
void W32(uint32_t a, uint32_t v) { Memory::Write32(a, v); }

void Once(const std::string& text) {
    static std::set<std::string> seen;
    if (!seen.insert(text).second) return;
    std::fprintf(stderr, "[mods] %s\n", text.c_str());
    std::fflush(stderr);
}
void Line(const std::string& text) {
    std::fprintf(stderr, "[mods] %s\n", text.c_str());
    std::fflush(stderr);
}
std::string Hex(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", v);
    return text;
}

bool Active() {
    return costumes::Live().Added() != 0 || points::costume::list.HasSubscribers() || points::costume::owned.HasSubscribers();
}

// The list a fighter offers (costume.list filtered by costume.owned) and whether it differs from the game's.
struct Offer {
    uint32_t fighter = 0;
    bool engaged = false;
    std::vector<const costumes::Costume*> list;
};

Offer OfferOf(uint32_t fighter) {
    Offer offer;
    offer.fighter = fighter;
    if (!Active()) return offer;
    const costumes::Fighter* f = costumes::Live().FighterOf(fighter);
    const costumes::Backend& backend = points::costume::CurrentBackend();
    if (f == nullptr || !backend.recordBits) return offer;
    const std::optional<uint8_t> bits = backend.recordBits(fighter);
    if (!bits) return offer;
    std::vector<uint32_t> vanilla, offered;
    const uint32_t count = std::min<uint32_t>(f->extended ? f->slots : f->vanillaCount, kRows);
    for (uint32_t k = 0; k < count; ++k) {
        if ((*bits >> k & 1u) != 0) vanilla.push_back(k);
    }
    for (const costumes::Costume* c : points::costume::List(fighter)) {
        if (c != nullptr && points::costume::Owned(*c)) {
            offer.list.push_back(c);
            offered.push_back(c->index);
        }
    }
    offer.engaged = !offer.list.empty() && Differs(offered, vanilla);
    return offer;
}

// A side's open list.
struct Side {
    uint32_t work = 0;
    uint32_t fighter = 0xFFFFFFFFu;
    bool engaged = false;
    bool labelsChanged = false;
    std::vector<const costumes::Costume*> list;
    Window window;
    std::string shown;  // the last rows line
};
std::array<Side, 2> g_sides;

// Pictures: the labels of rows (group 5, kLabelBase + 5 side + row) and the added costumes' select pictures (group 0xD +
// id, or an extended fighter's pack group 0x48 + i; PortraitIndex). Read by the module of the TexMan::Get runtime tier
// (mods/texman_runtime.h) on the game thread.
std::array<uint32_t, 10> g_labelRecords{};
std::map<std::pair<uint32_t, uint32_t>, uint32_t> g_portraits;  // (fighter, costume index) -> record (0: none)
std::map<int32_t, uint32_t> g_packFighters;                     // an extended fighter's pack group -> the fighter
std::atomic<bool> g_pictures{false};

// The group of a fighter's portraits: 0xD + id for a vanilla fighter, the runtime pages' pack group of an extended one
// (chara_pages::PackGroup: 0x48 + i); -1 for none.
int32_t PortraitGroup(uint32_t fighter) {
    if (fighter < kFirstExtendedId) return static_cast<int32_t>(kPortraitGroup + fighter);
    return chara_pages::PackGroup(fighter);
}

uint32_t PictureFallback(int32_t group, int32_t index, uint32_t /*caller*/) {
    if (!g_pictures.load(std::memory_order_acquire) || index < 0) return 0;
    if (group == static_cast<int32_t>(kLabelGroup)) {
        if (index < static_cast<int32_t>(kLabelBase) || index >= static_cast<int32_t>(kLabelBase + g_labelRecords.size())) return 0;
        return g_labelRecords[static_cast<size_t>(index) - kLabelBase];
    }
    if (index < static_cast<int32_t>(kPortraitBase)) return 0;
    uint32_t fighter = 0;
    if (group >= static_cast<int32_t>(kPortraitGroup) && group < static_cast<int32_t>(kPortraitGroup + kFirstExtendedId)) {
        fighter = static_cast<uint32_t>(group) - kPortraitGroup;
    } else if (const auto pack = g_packFighters.find(group); pack != g_packFighters.end()) {
        fighter = pack->second;
    } else {
        return 0;
    }
    const auto found = g_portraits.find({fighter, static_cast<uint32_t>(index) - kPortraitBase + kRows});
    return found == g_portraits.end() ? 0 : found->second;
}

// The vanilla costume index a costume's pictures default to: its own (a slot of the fighter), else its base's when that
// is a slot of the same fighter, else 0.
uint32_t BaseSlot(const costumes::Costume& c) {
    if (c.index < kRows) return c.index;
    if (!c.base.empty()) {
        if (const costumes::Costume* base = costumes::Live().Find(c.base)) {
            if (base->fighter == c.fighter && base->index < kRows) return base->index;
        }
    }
    return 0;
}

// The portrait index of a costume in its fighter's portrait group (PortraitGroup).
uint32_t PortraitOf(const costumes::Costume& c) {
    if (c.index < kRows) return c.index;
    const std::optional<uint32_t> index = PortraitIndex(c.index);
    const int32_t group = PortraitGroup(c.fighter);
    if (index && group >= 0) {
        const auto key = std::make_pair(c.fighter, c.index);
        auto found = g_portraits.find(key);
        if (found == g_portraits.end()) {
            uint32_t record = 0;
            for (const costumes::FileRole& role : c.files) {
                if (role.role != "select_picture" || role.host.empty()) continue;
                if (const auto image = stage_pages::ReadPng(role.host)) {
                    stage_pages::Image fitted = *image;
                    // The size of the pack's own pictures (record +0x10 / +0x12), when the game has one.
                    const uint32_t game = text::GameRecord(group, 0);
                    if (game != 0 && Memory::Contains(game + 0x10, 4)) {
                        const uint32_t w = Memory::Read16(game + 0x10), h = Memory::Read16(game + 0x12);
                        if (w >= 4 && h >= 4 && w <= 1024 && h <= 1024 && (w != fitted.width || h != fitted.height)) {
                            fitted = stage_pages::Fit(*image, w, h);
                        }
                    }
                    record = stage_pages::WritePictureRecord(fitted, "runtime:costume-picker", "select picture of " + c.stringId);
                    Once("select.costume_list: " + c.stringId + " select_picture " + std::to_string(fitted.width) + " x " +
                         std::to_string(fitted.height) + " at group " + Hex(static_cast<uint32_t>(group)) + " index " + Hex(*index) +
                         (record == 0 ? " (no record)" : ""));
                } else {
                    Once("select.costume_list: " + c.stringId + ": the select_picture could not be read; its base's portrait is shown");
                }
                break;
            }
            found = g_portraits.emplace(key, record).first;
            if (c.fighter >= kFirstExtendedId) g_packFighters[group] = c.fighter;
            g_pictures.store(true, std::memory_order_release);
        }
        if (found->second != 0) return *index;
    }
    return BaseSlot(c);
}

// A costume's label picture (files.label_picture, a PNG) as a record of its own, drawn the game's label height high
// (LabelSize); 0 without one or when it cannot be read (its label is then the text's or the base's).
std::map<std::string, uint32_t> g_labelPictures;  // costume id -> record (0: none)
uint32_t LabelPicture(const costumes::Costume& c) {
    const auto found = g_labelPictures.find(c.stringId);
    if (found != g_labelPictures.end()) return found->second;
    uint32_t record = 0;
    for (const costumes::FileRole& role : c.files) {
        if (role.role != "label_picture" || role.host.empty()) continue;
        if (const auto image = stage_pages::ReadPng(role.host)) {
            // The height of the game's label pictures (group 5 index 1, "1P": record +0x12), 29 in char_sel_main.pac.
            uint32_t height = kLabelHeight;
            const uint32_t game = text::GameRecord(static_cast<int32_t>(kLabelGroup), 1);
            if (game != 0 && Memory::Contains(game + 0x10, 4)) {
                const uint32_t h = Memory::Read16(game + 0x12);
                if (h >= 8 && h <= 64) height = h;
            }
            const Size size = LabelSize(image->width, image->height, height);
            const stage_pages::Image fitted =
                size.width == image->width && size.height == image->height ? *image : stage_pages::Fit(*image, size.width, size.height);
            record = stage_pages::WritePictureRecord(fitted, "runtime:costume-picker", "label picture of " + c.stringId);
            Once("select.costume_list: " + c.stringId + " label_picture " + std::to_string(image->width) + " x " +
                 std::to_string(image->height) + " drawn " + std::to_string(fitted.width) + " x " + std::to_string(fitted.height) +
                 (record == 0 ? " (no record)" : ""));
        } else {
            Once("select.costume_list: " + c.stringId + ": the label_picture could not be read; its label is the text's or its base's");
        }
        break;
    }
    g_labelPictures.emplace(c.stringId, record);
    return record;
}

// The label sprite index of a costume on row `row` of `side`.
std::map<std::string, uint32_t> g_labelText;  // costume id + text -> record (0: not drawable yet)
uint32_t LabelOf(const costumes::Costume& c, uint32_t side, uint32_t row) {
    const uint32_t slot = kLabelBase + 5 * side + row;
    if (const uint32_t picture = LabelPicture(c); picture != 0) {
        g_labelRecords[slot - kLabelBase] = picture;
        g_pictures.store(true, std::memory_order_release);
        return slot;
    }
    const std::string text = points::costume::Label(c);
    if (text.rfind("vanilla:", 0) == 0) {
        const std::string number = text.substr(8);
        if (!number.empty() && number.size() < 3 && std::all_of(number.begin(), number.end(), [](char ch) { return ch >= '0' && ch <= '9'; })) {
            const uint32_t k = static_cast<uint32_t>(std::stoul(number));
            if (k < kRows) return k + 1;
        }
    }
    const std::string key = c.stringId + "\n" + text;
    uint32_t record = 0;
    const auto found = g_labelText.find(key);
    if (found != g_labelText.end() && found->second != 0) {
        record = found->second;
    } else {
        const std::string lookup = text.rfind("@lang:", 0) == 0 ? text.substr(6) : text;
        std::string why;
        if (const auto picture = text::LabelFor(c.mod == "vanilla" ? std::string("runtime:costume-picker") : c.mod, lookup, &why)) {
            record = text::Record(*picture);
        }
        g_labelText[key] = record;
        if (record == 0) {
            Once("select.costume_list: the label '" + text + "' of " + c.stringId + " has no picture yet" +
                 (why.empty() ? std::string(" (the font is not read)") : " (" + why + ")") + "; its base's label is shown");
        }
    }
    if (record == 0) return BaseSlot(c) + 1;
    g_labelRecords[slot - kLabelBase] = record;
    g_pictures.store(true, std::memory_order_release);
    return slot;
}

uint32_t BlockOf(uint32_t work) { return Memory::Contains(work + kBlock, 4) ? R32(work + kBlock) : 0; }

void RestoreLabels(uint32_t work, uint32_t side) {
    for (uint32_t k = 0; k < kRows; ++k) W32(work + LabelSprite(side, k) + kSpriteIndex, k + 1);
}

void SetLabels(uint32_t work, uint32_t side, Side& s) {
    std::string line, labels;
    for (uint32_t r = 0; r < kRows; ++r) {
        const uint32_t sprite = work + LabelSprite(side, r) + kSpriteIndex;
        if (r >= s.window.rows) {
            W32(sprite, r + 1);
            continue;
        }
        const costumes::Costume& c = *s.list[s.window.top + r];
        const uint32_t label = LabelOf(c, side, r);
        W32(sprite, label);
        line += (line.empty() ? "" : " ") + c.stringId;
        labels += (labels.empty() ? "" : " ") + Hex(label);
    }
    s.labelsChanged = true;
    char head[128];
    std::snprintf(head, sizeof(head), "select.costume_list: P%u %s rows %u-%u of %u: ", side + 1,
                  costumes::Live().FighterOf(s.fighter) ? costumes::Live().FighterOf(s.fighter)->stringId.c_str() : "?",
                  s.window.top, s.window.top + s.window.rows - 1, s.window.size);
    const std::string text = head + line;
    if (text != s.shown) {
        s.shown = text;
        Line(text);
        // The label sprite indexes of the rows (group 5: 1-5 the game's "1P"-"5P", 0xF5 + 5 side + row a runtime picture).
        Line("select.costume_list: P" + std::to_string(side + 1) + " labels " + labels);
    }
}

size_t PositionOf(const Side& s, uint32_t costume) {
    for (size_t i = 0; i < s.list.size(); ++i) {
        if (s.list[i]->index == costume) return i;
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------------------- handlers

// ShowCostumeList 801BE158(work r3, side r4): the side's fighter is block +4.
void ShowCostumeListEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelect__ShowCostumeList);
    const uint32_t work = cpu->gpr[3], side = cpu->gpr[4];
    const uint32_t block = BlockOf(work);
    if (side > 1 || block == 0 || !Memory::Contains(work, kWorkSize) || !Memory::Contains(block + kSide * side, kSide)) {
        next(cpu);
        return;
    }
    Side& s = g_sides[side];
    const uint32_t fighter = R32(block + kSide * side + kFighter);
    Offer offer = OfferOf(fighter);
    if (!offer.engaged) {
        const bool restore = s.labelsChanged && s.work == work;
        s = Side{};
        s.work = work;
        next(cpu);
        if (restore) RestoreLabels(work, side);
        return;
    }
    const std::optional<Window> previous =
        s.engaged && s.work == work && s.fighter == fighter ? std::optional<Window>(s.window) : std::nullopt;
    s.work = work;
    s.fighter = fighter;
    s.engaged = true;
    s.list = std::move(offer.list);
    s.window = Place(static_cast<uint32_t>(s.list.size()), static_cast<uint32_t>(PositionOf(s, R32(block + kSide * side + kCostume))), previous);
    next(cpu);  // GetCostumeFlags answers rows 0 .. rows - 1
    SetLabels(work, side, s);
}

// OpenCostumeList 801B3F68(work r3, cursor r4, reopen r5): the selected item and its point from block +8.
void OpenCostumeListEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelectCursor__OpenCostumeList);
    const uint32_t work = cpu->gpr[3], cursor = cpu->gpr[4];
    const uint32_t block = BlockOf(work);
    if (block == 0 || !Memory::Contains(cursor, 0x10C)) {
        next(cpu);
        return;
    }
    const uint32_t side = R32(cursor + kCursorPicker);
    if (side > 1 || !g_sides[side].engaged || g_sides[side].work != work || R32(block + kSide * side + kFighter) != g_sides[side].fighter) {
        next(cpu);
        return;
    }
    Side& s = g_sides[side];
    const uint32_t slot = block + kSide * side + kCostume;
    const uint32_t costume = R32(slot);
    const uint32_t pos = static_cast<uint32_t>(PositionOf(s, costume));
    const Window placed = Place(s.window.size, pos, s.window);
    if (placed.top != s.window.top) {
        s.window = placed;
        SetLabels(work, side, s);
    }
    W32(slot, pos - s.window.top);
    next(cpu);
    W32(slot, costume);
    W32(cursor + kCursorCount, s.window.rows);
}

// The side's portrait graph: the task at work +0xF8 + 4 side holds its work at +0x14.
uint32_t GraphOf(uint32_t work, uint32_t side) {
    const uint32_t task = R32(work + kGraphs + 4 * side);
    if (task == 0 || !Memory::Contains(task + 0x14, 4)) return 0;
    const uint32_t graph = R32(task + 0x14);
    return graph != 0 && Memory::Contains(graph, 0x60) ? graph : 0;
}

void SetPortrait(uint32_t work, uint32_t side, uint32_t fighter, uint32_t index) {
    if (R32(work + kPending + 4 * side) != 0 || fighter >= kFirstExtendedId || R32(work + kLoaded + 4 * fighter) == 0) return;
    const uint32_t graph = GraphOf(work, side);
    if (graph == 0) return;
    W32(graph + kGraphId, fighter);
    W32(graph + kGraphGroup, kPortraitGroup + fighter);
    W32(graph + kGraphIndex, index);
    W32(graph + kGraphFade, 0);
    W32(graph + kGraphFade2, 0);
    W32(work + NamePlate(side) + kSpriteIndex, fighter + kNameBase);
    W32(graph + kGraphUpdate, kCrossFade);
}

// UpdateGrid 801B6E40(cursor r3) in the costume state.
void UpdateGridPicker(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelectCursor__UpdateGrid);
    const uint32_t cursor = cpu->gpr[3];
    if (!Memory::Contains(cursor, 0x10C) || R32(cursor + kCursorState) != kStateCostume || R32(cursor + kCursorBusy) != 0 ||
        R32(kPadStop) == 1) {
        next(cpu);
        return;
    }
    const uint32_t work = R32(cursor + kCursorWork), side = R32(cursor + kCursorPicker);
    const uint32_t block = BlockOf(work);
    if (side > 1 || block == 0 || !g_sides[side].engaged || g_sides[side].work != work ||
        R32(block + kSide * side + kFighter) != g_sides[side].fighter) {
        next(cpu);
        return;
    }
    Side& s = g_sides[side];
    const uint32_t humans = R32(work + kHumans);
    const uint32_t port = humans > 0 && humans < 2 ? 0 : side;
    const bool tournament = R32(block + kMode) == kTournament && humans > 0;
    const uint32_t own = kPadRepeat + kPadStride * port, other = kPadRepeat + kPadStride;
    const uint32_t mask = R32(own) | (tournament ? R32(other) : 0);
    const int direction = (mask & kDown) != 0 ? 1 : (mask & kUp) != 0 ? -1 : 0;
    const uint32_t row = R32(cursor + kCursorSelected);
    const Step step = Move(s.window, row, direction);
    if (direction != 0 && step.scrolled && row < s.window.rows) {
        const uint32_t bits = direction > 0 ? kDown : kUp;
        const uint32_t ownWord = R32(own), otherWord = R32(other);
        W32(own, ownWord & ~bits);
        if (tournament) W32(other, otherWord & ~bits);
        next(cpu);
        W32(own, ownWord);
        if (tournament) W32(other, otherWord);
        if (R32(cursor + kCursorState) != kStateCostume) return;
        s.window.top = step.top;
        SetLabels(work, side, s);
        SetPortrait(work, side, s.fighter, PortraitOf(*s.list[s.window.top + row]));
        if (CpuContext* now = TryGetCpuContext()) points::detail::CallGuest(*now, kSoundPlay, {0, kSoundMove});
        return;
    }
    next(cpu);
    const uint32_t state = R32(cursor + kCursorState);
    const uint32_t after = R32(cursor + kCursorSelected);
    if (state == kStateCostume) {
        if (direction != 0 && after != row && after < s.window.rows) {
            if (step.top != s.window.top) {
                s.window.top = step.top;
                SetLabels(work, side, s);
            }
            // The base's portrait write (801B7464: +0x4C = the item index) becomes the costume's picture.
            if (const uint32_t graph = GraphOf(work, side)) {
                if (R32(graph + kGraphGroup) == kPortraitGroup + s.fighter && R32(graph + kGraphIndex) == after) {
                    W32(graph + kGraphIndex, PortraitOf(*s.list[s.window.top + after]));
                }
            }
        }
        return;
    }
    // A decided (HandleDecide case 2: block +8 = the item index, then state 3 or 5; the support list it opens resets the
    // cursor's selected item, so the row is the one before the base); B went back to the grid (state 0).
    const uint32_t slot = block + kSide * side + kCostume;
    if (state != 0 && row < s.window.rows && R32(slot) == row) {
        const costumes::Costume& c = *s.list[s.window.top + row];
        W32(slot, c.index);
        Line("select.costume_list: P" + std::to_string(side + 1) + " picks " + c.stringId + " (index " + std::to_string(c.index) +
             ", model number " + std::to_string(c.ModelNumber()) + ")");
    }
}

// GetCostumeFlags 80193574(out r3, id r4).
void GetCostumeFlagsEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSRecordQuery__GetCostumeFlags);
    const uint32_t lr = cpu->lr, out = cpu->gpr[3], fighter = cpu->gpr[4];
    // The owned defaults (OfferOf) call GetCostumeFlags through the guest with the caller's context, lr included: that
    // nested call is the game's.
    static bool nested = false;
    if (nested || (lr != kFromShow && lr != kFromHide && lr != kFromRandom && lr != kFromRoll) || !Active() ||
        !Memory::Contains(out, 0x14)) {
        next(cpu);
        return;
    }
    struct Guard {
        Guard() { nested = true; }
        ~Guard() { nested = false; }
    } guard;
    uint32_t rows = 0;
    if (lr == kFromShow || lr == kFromHide) {
        for (const Side& s : g_sides) {
            if (s.engaged && s.fighter == fighter) rows = s.window.rows;
        }
        if (rows == 0) {
            next(cpu);
            return;
        }
    } else {
        if (!OfferOf(fighter).engaged) {
            next(cpu);
            return;
        }
        rows = 1;  // the game's draw ends at once; the handlers draw the costume
    }
    for (uint32_t k = 0; k < kRows; ++k) W32(out + 4 * k, k < rows ? 1 : 0);
}

// UpdateRandomPick 801B7850(cursor r3): on a frame that drew, the side's costume from the offered list.
void UpdateRandomPickEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelectCursor__UpdateRandomPick);
    const uint32_t cursor = cpu->gpr[3];
    if (!Active() || !Memory::Contains(cursor, 0x10C)) {
        next(cpu);
        return;
    }
    const int32_t frame = static_cast<int32_t>(R32(cursor + kCursorCounter)) + 1;
    next(cpu);
    float limit = 0.0f;
    const uint32_t bits = R32(kRandomPickFrames);
    std::memcpy(&limit, &bits, sizeof(limit));
    if (!(static_cast<float>(frame) < limit && frame % 5 == 0)) return;
    const uint32_t work = R32(cursor + kCursorWork), side = R32(cursor + kCursorPicker);
    const uint32_t block = BlockOf(work);
    if (side > 1 || block == 0 || !Memory::Contains(block + kSide * side, kSide)) return;
    const uint32_t fighter = R32(block + kSide * side + kFighter);
    const Offer offer = OfferOf(fighter);
    if (!offer.engaged) return;
    uint32_t seed = R32(kRandSeed);
    const costumes::Costume& c = *offer.list[Draw(seed, static_cast<uint32_t>(offer.list.size()))];
    W32(kRandSeed, seed);
    W32(block + kSide * side + kCostume, c.index);
    Line("select.costume_list: random pick P" + std::to_string(side + 1) + " " + Hex(fighter) + " costume " + c.stringId + " (index " +
         std::to_string(c.index) + " of " + std::to_string(offer.list.size()) + " offered)");
}

// StateRandomFillCpu 801BE6BC(work r3): the entrants the roll committed.
void StateRandomFillCpuEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelect__StateRandomFillCpu);
    const uint32_t work = cpu->gpr[3];
    if (!Active() || !Memory::Contains(work, kWorkSize)) {
        next(cpu);
        return;
    }
    const uint32_t first = R32(work + kPicks);
    next(cpu);
    const uint32_t end = R32(work + kPicks), block = BlockOf(work);
    if (block == 0 || R32(block + kMode) != kTournament || end <= first || end - first > 16) return;
    uint32_t seed = R32(kRandSeed);
    bool drew = false;
    for (uint32_t n = first; n < end; ++n) {
        const uint32_t entrant = block + kEntrants + kSide * n;
        if (!Memory::Contains(entrant, 8)) break;
        const uint32_t fighter = R32(entrant);
        const Offer offer = OfferOf(fighter);
        if (!offer.engaged) continue;
        const costumes::Costume& c = *offer.list[Draw(seed, static_cast<uint32_t>(offer.list.size()))];
        drew = true;
        W32(entrant + 4, c.index);
        if (n + 1 == end && R32(block + kFighter) == fighter) W32(block + kCostume, c.index);
        Line("select.costume_list: Tournament roll entrant " + std::to_string(n) + " " + Hex(fighter) + " costume " + c.stringId +
             " (index " + std::to_string(c.index) + " of " + std::to_string(offer.list.size()) + " offered)");
    }
    if (drew) W32(kRandSeed, seed);
}

// LoadCostumePac 801BA25C(work r3, id r4, side r5): the loaded flag (work +0x18 + 4 id) and the group (0xD + id) exist for
// the vanilla ids only.
// The picker, then the character select's runtime pages (phase 6 step 7, mods/chara_pages.h): an extended fighter's
// costume list shows its own pack.
void UpdateGridEntry(CpuContext* cpu) {
    const uint32_t cursor = cpu->gpr[3];
    UpdateGridPicker(cpu);
    chara_pages::AfterUpdateGrid(cursor);
}

// LoadCostumePac 801BA25C(work, id, side): an id from 0x18 is the runtime pages' (phase 6 step 7: an extended fighter's
// pack in its own group, mods/chara_pages.h); a vanilla id the game's, noted for the pages' callback.
void LoadCostumePacEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelect__LoadCostumePac);
    const uint32_t work = cpu->gpr[3], id = cpu->gpr[4], side = cpu->gpr[5];
    if (chara_pages::LoadCostumePac(cpu, work, id, side)) return;
    next(cpu);
    chara_pages::AfterGameLoad(work, id, side);
}

}  // namespace

std::optional<RowPick> RowPicture(uint32_t work, uint32_t side, uint32_t fighter, uint32_t row) {
    if (side > 1) return std::nullopt;
    const Side& s = g_sides[side];
    if (!s.engaged || s.work != work || s.fighter != fighter || row >= s.window.rows || s.window.top + row >= s.list.size()) {
        return std::nullopt;
    }
    const costumes::Costume& c = *s.list[s.window.top + row];
    return RowPick{PortraitOf(c), c.stringId};
}

void Attach() {
    HookHub::AttachRuntime(site::game_KSCharSelect__ShowCostumeList, &ShowCostumeListEntry, "runtime:costume-picker rows");
    HookHub::AttachRuntime(site::game_KSCharSelectCursor__OpenCostumeList, &OpenCostumeListEntry, "runtime:costume-picker open");
    HookHub::AttachRuntime(site::game_KSCharSelectCursor__UpdateGrid, &UpdateGridEntry, "runtime:costume-picker input");
    HookHub::AttachRuntime(site::game_KSRecordQuery__GetCostumeFlags, &GetCostumeFlagsEntry, "runtime:costume-picker flags");
    HookHub::AttachRuntime(site::game_KSCharSelectCursor__UpdateRandomPick, &UpdateRandomPickEntry, "runtime:costume-picker random");
    HookHub::AttachRuntime(site::game_KSCharSelect__StateRandomFillCpu, &StateRandomFillCpuEntry, "runtime:costume-picker roll");
    HookHub::AttachRuntime(site::game_KSCharSelect__LoadCostumePac, &LoadCostumePacEntry, "runtime:costume-picker pac");
    texman_runtime::Add(&PictureFallback, "runtime:costume-picker pictures");  // TexMan::Get 802CC200 (mods/texman_runtime.h)
}

}  // namespace mods::costume_picker
