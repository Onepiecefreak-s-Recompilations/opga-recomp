// The stage select's runtime pages (mods/stage_pages.h; docs/mod-system-phase5.md H11, step 9): the runtime-tier
// handlers on BuildStageList, StateInput, HelpSetText and TexMan::Get, the pictures in mod RAM and the indicator state.
#include "mods/stage_pages.h"

#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/mod_ram.h"
#include "mods/points/guest.h"
#include "mods/registry.h"
#include "mods/sites.h"
#include "mods/stage_content.h"
#include "mods/tables_layout.h"
#include "mods/text_service.h"

#include <../lib/gfx/png_io.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

OPGA_SITE(game_KSStageSelect__BuildStageList)  // 801C95CC
OPGA_SITE(game_KSStageSelect__StateInput)      // 801C9CCC
OPGA_SITE(game_KSMenuObj__HelpSetText)         // 801C4C90
OPGA_SITE(game_TexMan__Get)                    // 802CC200

namespace mods::stage_pages {
namespace {

// KSStageSelect work (vault entities/stage-select): the name sprite +0x6C8, icon sprites +0x77C + 0xB4 i, items +0x1864
// (0x2C each), the help object +0x1E7C, the list +0x2250 (+0xC disabled, +0x10 arrival flag, +0x30 / +0x50 the cursor's
// curves, +0x70 selected), the settings block pointer +0x2308 (the menu work: +0xE4 stage, +0xE8 mode, +0x804 humans),
// the state function +0x2310; +0xC the preview handoff flag.
constexpr uint32_t kWorkSize = 0x2314, kHandoff = 0xC, kIcons = 0x77C, kItems = 0x1864, kHelp = 0x1E7C;
constexpr uint32_t kList = 0x2250, kSettings = 0x2308, kState = 0x2310;
constexpr uint32_t kSpriteSize = 0xB4, kSpriteIndex = 0x10, kSpriteColour = 0x34, kItemSize = 0x2C;
constexpr uint32_t kNoDraw = 0x2000000;  // KSSprite::Draw 801C5CE4 skips the sprite
constexpr uint8_t kNormal = 0x7F, kDark = 0x19;  // the icon colours StatePlaceIcons 801CA2BC writes
constexpr uint32_t kStageCodeFirst = 0x801C8A00, kStageCodeEnd = 0x801CA8C8;  // KSStageSelect(Graph)'s code: the state word
constexpr uint32_t kBlankHelp = 0x16, kHelpEntries = 0x17;
// SnPad (vault menu-framework "SnPad"): work *(*(0x803F8780) + 0x14), trigger word +0x20 + 4 pad.
constexpr uint32_t kSnPad = 0x803F8780, kTriggerWords = 0x20;
constexpr uint32_t kMenuA = 0x8000, kMenuL = 0x100000, kMenuR = 0x200000;
constexpr uint32_t kSoundPlay = 0x80231A20, kSoundMove = 2;  // Sound::Play(0, id)
constexpr uint32_t kStageStateQuery = 0x801936BC;  // KSRecordQuery::GetStageState(id): the better of the two records
constexpr int32_t kQuestionIcon = 0x17, kBaseIcon = 0x1A;

struct Picture {
    uint32_t icon = 0, name = 0;
    bool nameTried = false;
};

struct StageInfo {
    uint32_t id = 0;
    int64_t base = -1;
    std::string stringId, mod, name;
    std::filesystem::path icon, namePicture;
};

struct State {
    std::vector<StageInfo> stages;  // the visible extended stages, registry order
    uint32_t pages = 0;
    // The live stage select (0: none), its group 8 record base when it was built, the page shown, the words of the
    // vanilla page taken at the first switch away from it.
    uint32_t work = 0, groupBase = 0, page = 0;
    std::vector<Stage> states;
    bool saved = false;
    struct Saved { uint32_t value, dark, state, flags, index; uint8_t colour[3]; };
    Saved vanilla[kCells] = {};
    std::map<uint32_t, Picture> pictures;
    uint32_t blank = 0;
    bool helpNoted = false;
};

State& Live() {
    static State state;
    return state;
}

std::atomic<bool> g_active{false};
std::atomic<uint32_t> g_shownWork{0}, g_shownPage{0}, g_shownPages{0};
std::atomic<int64_t> g_shownAt{0};

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

uint32_t R32(uint32_t a) {
    uint32_t v = 0;
    return Memory::TryRead32(a, v) ? v : 0;
}

std::string Hex(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", v);
    return text;
}

uint32_t GroupBase() { return R32(R32(tables::TexManSlot(kGroup))); }

// The live stage select still is the one the pages were built for: its state function is KSStageSelect code and group
// 8's records are the ones it opened.
bool Alive(const State& s) {
    if (s.work == 0 || !Memory::Contains(s.work, kWorkSize)) return false;
    const uint32_t state = R32(s.work + kState);
    return state >= kStageCodeFirst && state < kStageCodeEnd && GroupBase() == s.groupBase;
}

const StageInfo* Find(const State& s, uint32_t id) {
    for (const StageInfo& stage : s.stages) {
        if (stage.id == id) return &stage;
    }
    return nullptr;
}

// A texture record of `image` in mod RAM (the layout of mods/text_service.h's records, format 6 RGBA8, no palette).
uint32_t WriteRecordOf(const Image& image, const char* owner, const std::string& what) {
    const std::vector<uint8_t> texels = Rgba8Tiles(image);
    const uint32_t block = modram::AllocateQuiet(0x60 + static_cast<uint32_t>(texels.size()), owner, what);
    if (block == 0) return 0;
    const uint32_t record = block, entry = block + 0x18, header = block + 0x20, data = block + 0x60;
    for (uint32_t k = 0; k < 0x60; k += 4) Memory::Write32(block + k, 0);
    Memory::Write16(header, static_cast<uint16_t>(image.height));
    Memory::Write16(header + 2, static_cast<uint16_t>(image.width));
    Memory::Write32(header + 4, 6);  // GX_TF_RGBA8
    Memory::Write32(header + 8, data);
    Memory::Write32(header + 0x14, 1);
    Memory::Write32(header + 0x18, 1);
    Memory::Write32(header + 0x20, 1);
    Memory::Write32(entry, header);
    Memory::Write32(entry + 4, 0);  // no palette: DrawPrim::SetupState 802DDE70 takes the plain texture path
    Memory::Write32(record, entry);
    Memory::Write32(record + 0xC, 6);
    Memory::Write16(record + 0x10, static_cast<uint16_t>(image.width));
    Memory::Write16(record + 0x12, static_cast<uint16_t>(image.height));
    for (size_t i = 0; i < texels.size(); ++i) Memory::Write8(data + static_cast<uint32_t>(i), texels[i]);
    return record;
}

uint32_t WriteRecord(const Image& image, const std::string& what) { return WriteRecordOf(image, "runtime:stage-pages", what); }

std::optional<Image> LoadPng(const std::filesystem::path& file) {
    const auto png = aurora::gfx::png::load_png_file(file);
    if (!png || png->width == 0 || png->height == 0 || png->data.size() != static_cast<size_t>(png->width) * png->height * 4) {
        return std::nullopt;
    }
    Image image;
    image.width = png->width;
    image.height = png->height;
    image.rgba.assign(png->data.data(), png->data.data() + png->data.size());
    return image;
}

uint32_t Blank(State& s) {
    if (s.blank == 0) {
        Image empty;
        empty.width = empty.height = 4;
        empty.rgba.assign(4 * 4 * 4, 0);
        s.blank = WriteRecord(empty, "stage pages: blank");
    }
    return s.blank;
}

uint32_t IconRecord(State& s, const StageInfo& stage) {
    Picture& picture = s.pictures[stage.id];
    if (picture.icon != 0) return picture.icon;
    if (!stage.icon.empty()) {
        if (const auto image = LoadPng(stage.icon)) {
            picture.icon = WriteRecord(Fit(*image, kIconWidth, kIconHeight), "stage pages: icon of " + stage.stringId);
        } else {
            std::fprintf(stderr, "[mods] stage pages: %s: the icon could not be read; the base's icon is shown\n",
                         stage.stringId.c_str());
        }
    }
    if (picture.icon != 0) return picture.icon;
    // No icon of its own: the base's icon of the sheet (group 8 record 0x1A + base), not cached (the group is per select).
    if (stage.base >= 0 && stage.base < 0x14) return text::GameRecord(kGroup, kBaseIcon + static_cast<int32_t>(stage.base));
    return Blank(s);
}

uint32_t NameRecord(State& s, const StageInfo& stage) {
    Picture& picture = s.pictures[stage.id];
    if (picture.name != 0) return picture.name;
    if (!picture.nameTried) {
        picture.nameTried = true;
        if (!stage.namePicture.empty()) {
            if (const auto image = LoadPng(stage.namePicture)) {
                Image fitted = *image;
                if (fitted.width > 512 || fitted.height > 128) fitted = Fit(*image, std::min(512u, image->width), std::min(128u, image->height));
                picture.name = WriteRecord(fitted, "stage pages: name of " + stage.stringId);
            }
        } else if (!stage.name.empty()) {
            const std::string key = stage.name.rfind("@lang:", 0) == 0 ? stage.name.substr(6) : stage.name;
            if (const auto label = text::LabelFor(stage.mod, key)) picture.name = text::Record(*label);
        }
    }
    return picture.name != 0 ? picture.name : Blank(s);
}

// ---------------------------------------------------------------------------------------------------- the handlers

void LayOut(State& s, uint32_t work, uint32_t page) {
    const std::vector<Cell> cells = Page(s.states, page);
    std::string line;
    for (uint32_t cell = 0; cell < kCells; ++cell) {
        if (cell == kRandomCell || cell == kVariousCell) continue;
        const uint32_t item = work + kItems + kItemSize * cell;
        const uint32_t sprite = work + kIcons + kSpriteSize * cell;
        if (page == 0) {
            const State::Saved& v = s.vanilla[cell];
            Memory::Write32(item, v.value);
            Memory::Write32(item + 4, v.dark);
            Memory::Write32(item + 8, v.state);
            Memory::Write32(sprite, v.flags);
            Memory::Write32(sprite + kSpriteIndex, v.index);
            for (uint32_t k = 0; k < 3; ++k) Memory::Write8(sprite + kSpriteColour + k, v.colour[k]);
        } else {
            const Cell& c = cells[cell];
            Memory::Write32(item, static_cast<uint32_t>(c.value));
            Memory::Write32(item + 4, c.dark);
            Memory::Write32(item + 8, c.state);
            const uint32_t flags = R32(sprite);
            if (c.stage < 0) {
                Memory::Write32(sprite, flags | kNoDraw);
            } else {
                Memory::Write32(sprite, flags & ~kNoDraw);
                const int32_t index = c.state == 3 ? kQuestionIcon : IconIndex(static_cast<uint32_t>(c.stage));
                Memory::Write32(sprite + kSpriteIndex, static_cast<uint32_t>(index));
                const uint8_t colour = c.state == 1 ? kNormal : kDark;
                for (uint32_t k = 0; k < 3; ++k) Memory::Write8(sprite + kSpriteColour + k, colour);
            }
        }
        const int32_t value = static_cast<int32_t>(R32(item));
        line += (line.empty() ? "" : " ") + std::to_string(cell) + ":" + (value < 0 ? std::string("-1") : Hex(static_cast<uint32_t>(value))) +
                "/" + std::to_string(R32(item + 8));
    }
    s.page = page;
    std::fprintf(stderr, "[mods] stage pages: page %u of %u: cells %s\n", page, s.pages, line.c_str());
}

void BuildStageListEntry(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    HookHub::Next(site::game_KSStageSelect__BuildStageList)(cpu);
    State& s = Live();
    if (s.stages.empty() || work == 0 || !Memory::Contains(work, kWorkSize)) return;
    s.work = work;
    s.groupBase = GroupBase();
    s.page = 0;
    s.saved = false;
    s.states.clear();
    std::string states;
    for (const StageInfo& stage : s.stages) {
        const uint32_t state = points::detail::CallGuest(*cpu, kStageStateQuery, {stage.id});
        s.states.push_back({stage.id, state});
        states += (states.empty() ? "" : ", ") + Hex(stage.id) + " state " + std::to_string(state);
    }
    for (auto& [id, picture] : s.pictures) picture.nameTried = picture.name != 0;  // the font may be in RAM now
    g_active.store(true, std::memory_order_release);
    // A fixed extended stage (the last battle's) is on no page the cursor can start on: RANDOM instead.
    const uint32_t settings = R32(work + kSettings);
    if (settings != 0 && Memory::Contains(settings + 0xE4, 8) && R32(settings + 0xE8) == 0 && R32(settings + 0xE4) >= kFirstExtended) {
        std::fprintf(stderr, "[mods] stage pages: the fixed stage %s is not on the vanilla page; the cursor starts on RANDOM\n",
                     Hex(R32(settings + 0xE4)).c_str());
        Memory::Write32(settings + 0xE8, 2);
    }
    std::fprintf(stderr, "[mods] stage pages: stage select %s, %u runtime page(s); %s\n", Hex(work).c_str(), s.pages,
                 states.c_str());
}

uint32_t Trigger(uint32_t work) {
    const uint32_t pads = R32(R32(kSnPad) + 0x14);
    if (pads == 0) return 0;
    uint32_t trigger = R32(pads + kTriggerWords);
    const uint32_t settings = R32(work + kSettings);
    if (settings != 0 && static_cast<int32_t>(R32(settings + 0x804)) > 1) trigger |= R32(pads + kTriggerWords + 4);
    return trigger;
}

void StateInputEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSStageSelect__StateInput);
    State& s = Live();
    const uint32_t work = cpu->gpr[3];
    if (s.stages.empty() || work == 0 || work != s.work || !Alive(s)) {
        next(cpu);
        return;
    }
    g_shownWork.store(work, std::memory_order_relaxed);
    g_shownPages.store(s.pages, std::memory_order_relaxed);
    g_shownAt.store(NowMs(), std::memory_order_relaxed);
    const uint32_t list = work + kList;
    const uint32_t trigger = Trigger(work);
    const bool idle = R32(list + 0xC) == 0 && R32(list + 0x30) == 0 && R32(list + 0x50) == 0;
    if ((trigger & (kMenuL | kMenuR)) != 0 && (trigger & kMenuA) == 0 && idle) {
        if (!s.saved) {
            for (uint32_t cell = 0; cell < kCells; ++cell) {
                const uint32_t item = work + kItems + kItemSize * cell, sprite = work + kIcons + kSpriteSize * cell;
                State::Saved& v = s.vanilla[cell];
                v = {R32(item), R32(item + 4), R32(item + 8), R32(sprite), R32(sprite + kSpriteIndex), {}};
                for (uint32_t k = 0; k < 3; ++k) v.colour[k] = Memory::Read8(sprite + kSpriteColour + k);
            }
            s.saved = true;
        }
        LayOut(s, work, NextPage(s.page, s.pages, (trigger & kMenuR) != 0 ? 1 : -1));
        // The game's own refresh of the cell under the cursor: the preview handoff (HandleInput, gated by work +0xC) and
        // the name / help (StateInput after ListUpdate returns list +0x10).
        Memory::Write32(work + kHandoff, 1);
        Memory::Write32(list + 0x10, 1);
        points::detail::CallGuest(*cpu, kSoundPlay, {0, kSoundMove});
    }
    g_shownPage.store(s.page, std::memory_order_relaxed);
    if (s.page != 0 && (trigger & kMenuA) != 0) {
        const uint32_t cell = R32(list + 0x70);
        if (cell < kCells) {
            const int32_t value = static_cast<int32_t>(R32(work + kItems + kItemSize * cell));
            const uint32_t dark = R32(work + kItems + kItemSize * cell + 4);
            std::fprintf(stderr, "[mods] stage pages: A on cell %u (%s%s) of page %u\n", cell,
                         value < 0 ? "-1, refused" : Hex(static_cast<uint32_t>(value)).c_str(),
                         value < 0 && dark >= kFirstExtended ? (", locked " + Hex(dark)).c_str() : "", s.page);
        }
    }
    next(cpu);
}

// HelpSetText(help, n): an extended id has no entry in the stage select's 0x17-entry help table; its line is the blank
// one (0x16).
void HelpSetTextEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSMenuObj__HelpSetText);
    State& s = Live();
    if (g_active.load(std::memory_order_acquire) && s.work != 0 && cpu->gpr[3] == s.work + kHelp &&
        static_cast<int32_t>(cpu->gpr[4]) >= static_cast<int32_t>(kHelpEntries) && Alive(s)) {
        if (!s.helpNoted) {
            s.helpNoted = true;
            std::fprintf(stderr, "[mods] stage pages: help line %s -> 0x%X (no entry for an extended stage)\n",
                         Hex(cpu->gpr[4]).c_str(), kBlankHelp);
        }
        cpu->gpr[4] = kBlankHelp;
    }
    next(cpu);
}

// The costume picker's pictures (phase 6 step 5): asked before the stage pages' own.
std::atomic<uint32_t (*)(int32_t, int32_t)> g_pictureFallback{nullptr};

void TexManGetEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_TexMan__Get);
    if (const auto fallback = g_pictureFallback.load(std::memory_order_acquire)) {
        const uint32_t record = fallback(static_cast<int16_t>(cpu->gpr[3]), static_cast<int16_t>(cpu->gpr[4]));
        if (record != 0) {
            cpu->gpr[3] = record;
            return;
        }
    }
    if (!g_active.load(std::memory_order_acquire)) {
        next(cpu);
        return;
    }
    const int32_t group = static_cast<int16_t>(cpu->gpr[3]), index = static_cast<int16_t>(cpu->gpr[4]);
    if (group != kGroup || index < NameIndex(kFirstExtended) || index > IconIndex(kLastExtended)) {
        next(cpu);
        return;
    }
    State& s = Live();
    const bool icon = index >= kIconBase;
    const uint32_t id = icon ? kFirstExtended + static_cast<uint32_t>(index - kIconBase) : static_cast<uint32_t>(index - kNameBase);
    const StageInfo* stage = Find(s, id);
    if (stage == nullptr || !Alive(s)) {
        next(cpu);
        return;
    }
    const uint32_t record = icon ? IconRecord(s, *stage) : NameRecord(s, *stage);
    if (record == 0) {
        next(cpu);
        return;
    }
    cpu->gpr[3] = record;
}

}  // namespace

uint32_t WritePictureRecord(const Image& image, const char* owner, const std::string& what) {
    return WriteRecordOf(image, owner, what);
}
std::optional<Image> ReadPng(const std::filesystem::path& file) { return LoadPng(file); }
void SetPictureFallback(uint32_t (*fallback)(int32_t group, int32_t index)) {
    g_pictureFallback.store(fallback, std::memory_order_release);
}

void Attach() {
    // Always attached (the registries are planned after the freeze); without a visible extended stage every handler
    // runs the layer under it.
    HookHub::AttachRuntime(site::game_KSStageSelect__BuildStageList, &BuildStageListEntry, "runtime:stage-pages build");
    HookHub::AttachRuntime(site::game_KSStageSelect__StateInput, &StateInputEntry, "runtime:stage-pages input");
    HookHub::AttachRuntime(site::game_KSMenuObj__HelpSetText, &HelpSetTextEntry, "runtime:stage-pages help");
    HookHub::AttachRuntime(site::game_TexMan__Get, &TexManGetEntry, "runtime:stage-pages pictures");
}

std::string Configure() {
    State& s = Live();
    s = State{};
    g_active.store(false);
    const registry::Registry& registryStages = registry::Live().Of(registry::Kind::Stage);
    std::string list;
    for (const registry::Entry& entry : registryStages.entries) {
        if (entry.Vanilla() || !entry.visible || entry.id < kFirstExtended || entry.id > kLastExtended) continue;
        StageInfo info;
        info.id = entry.id;
        info.base = entry.base;
        info.stringId = entry.stringId;
        info.mod = entry.mod;
        if (const mods::stages::Stage* planned = mods::stages::Live().Find(entry.id)) {
            info.name = planned->content.name;
            info.icon = planned->content.icon;
            info.namePicture = planned->content.namePicture;
        }
        list += (list.empty() ? "" : ", ") + entry.stringId + " " + Hex(entry.id);
        s.stages.push_back(std::move(info));
    }
    s.pages = PageCount(s.stages.size());
    if (s.stages.empty()) return {};
    const std::string note = "stage pages: " + std::to_string(s.stages.size()) + " visible extended stage(s) on " +
                             std::to_string(s.pages) + " runtime page(s) of the stage select (L / R): " + list;
    std::fprintf(stderr, "[mods] %s\n", note.c_str());
    return note;
}

Indicator Current() {
    Indicator out;
    const int64_t at = g_shownAt.load(std::memory_order_relaxed);
    out.pages = g_shownPages.load(std::memory_order_relaxed);
    out.shown = out.pages > 0 && at != 0 && NowMs() - at <= 200;
    out.work = g_shownWork.load(std::memory_order_relaxed);
    out.page = g_shownPage.load(std::memory_order_relaxed);
    // Bottom right of the picture, right of the grid's last row (fractions of the 512 x 448 picture).
    const float y0 = 0.885f, y1 = 0.935f;
    const float box[4] = {0.70f, y0, 0.98f, y1}, prev[4] = {0.70f, y0, 0.76f, y1}, next[4] = {0.92f, y0, 0.98f, y1};
    for (int k = 0; k < 4; ++k) {
        out.box[k] = box[k];
        out.prev[k] = prev[k];
        out.next[k] = next[k];
    }
    return out;
}

}  // namespace mods::stage_pages
