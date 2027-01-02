// The support lists of the character select and the chart's support row for extended supports (mods/support_pages.h;
// docs/mod-system-phase9.md step 16): the runtime-tier handlers on BuildOwnSupportItems, UpdateAllSupportList,
// BuildTypePages and KSSupportList::Init, the pictures module of TexMan::Get (keyed by the sprite) and support.icon.
#include "mods/support_pages.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/extended_record.h"
#include "mods/points/guest.h"
#include "mods/registry.h"
#include "mods/sites.h"
#include "mods/stage_pages.h"
#include "mods/support_content.h"
#include "mods/texman_runtime.h"
#include "mods/text_service.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

OPGA_SITE(game_KSCharSelect__BuildOwnSupportItems)        // 801BBAD0
OPGA_SITE(game_KSCharSelectCursor__UpdateAllSupportList)  // 801B8208
OPGA_SITE(game_KSSupportList__BuildTypePages)             // 801BB834
OPGA_SITE(game_KSSupportList__Init)                       // 801BBF20

namespace mods::support_pages {

ProviderPoint<std::string, IconCtx, std::string> icon("support.icon");

namespace {

// KSCharSelect work (vault entities/character-select): the sprites +0x228 + 0xB4 k, +0xE4 the human pickers, the
// own-list items +0x32C5C + 0x948 p (0x2C each; +0 the value: a support id, 0x36 "All Support", -1 none), the
// KSSupportList of side p +0x33EEC + 0x22F4 p, the settings block pointer +0x39F6C (side p at +0x64 p: +4 fighter, +0xC
// support), the state function +0x39F74.
constexpr uint32_t kWorkSize = 0x39F78, kSprites = 0x228, kSpriteSize = 0xB4, kSpriteIndex = 0x10, kHumans = 0xE4;
constexpr uint32_t kOwnItems = 0x32C5C, kOwnItemsSide = 0x948, kItemSize = 0x2C, kOwnRows = 0x36, kAllSupport = 0x36;
constexpr uint32_t kList = 0x33EEC, kListSide = 0x22F4, kBlock = 0x39F6C, kSide = 0x64, kFighter = 4, kSupport = 0xC;
constexpr uint32_t kStateFunction = 0x39F74;
constexpr uint32_t kSelectCodeFirst = 0x801B2D98, kSelectCodeEnd = 0x801C1218;
// The own list's sprites of row s of side p: the portrait (group 7) and the name (group 5).
constexpr uint32_t kOwnPortrait = 0x52, kOwnName = 0x131, kOwnSpritesSide = 0x36;
// KSSupportList (L): +0 the KSMenuCursor (its data +0x14: +0xC & 8 the cursor moves), +8 the page, +0x14 + 4 g the
// counts, the cells +0x2C + 0x4D0 g + 0x2C i (+0 id, +8 state).
constexpr uint32_t kListCursor = 0, kListPage = 8, kListCounts = 0x14, kListCells = 0x2C, kPageStride = 0x4D0;
constexpr uint32_t kCursorData = 0x14, kCursorFlags = 0xC, kCursorMoving = 8;
// The sprite bases Init takes (HandleDecide case 3, 801B64E0-801B6540): tabs 0x449 + 6 p, second tabs 0x43D + 6 p, names
// 0x2ED + 0xA8 p, type icons 0x19D + 0xA8 p; r8 the group 5, r9 0x7E, r10 0x71; on the stack 0x85, 0x78, 0xBB, side,
// fighter.
constexpr uint32_t kTabs = 0x449, kTabs2 = 0x43D, kNames = 0x2ED, kIcons = 0x19D, kListSprites = 0xA8, kPageSprites = 0x1C;
constexpr uint32_t kInit = 0x801BBF20u, kOpenPage = 0x801BB404u, kWaitListTransition = 0x801B7C4Cu;
constexpr uint32_t kGetSupportGroup = 0x80073758u, kGetSelectedIndex = 0x801C2538u;
// KSCharSelectCursor: +0x18 state (4 All Support), +0x2C side, +0xFC the work, +0x108 the state function.
constexpr uint32_t kCursorState = 0x18, kCursorSide = 0x2C, kCursorWork = 0xFC, kCursorFunction = 0x108, kStateAll = 4;
// Pads (0x80392430 + 0x34 port; PadInput::Decode 802578D8): +8 the trigger word. 0x80392460 = 1 stops the select.
constexpr uint32_t kPads = 0x80392430u, kPadStride = 0x34, kPadTrigger = 8, kPadStop = 0x80392460u;
constexpr uint32_t kMenuA = 0x8000, kMenuZ = 0x80000;
constexpr uint32_t kSoundPlay = 0x80231A20u, kSoundPage = 0x29;
// The draws the module answers.
constexpr uint32_t kDrawPictureReturn = 0x801C84C8u;  // KSSprite::DrawPicture's TexMan::Get (801C84C4); sprite in r29
constexpr uint32_t kChartNoneReturn = 0x80162A50u;    // CommandList::DrawRow's TexMan::Get(0xB, 0xBC) (80162A4C); this in r30
constexpr int32_t kChartGroup = 0xB, kChartNone = 0xBC, kSelectGroup = 5;
constexpr uint32_t kBattleParams = 0x803F85A0u, kPlayerSupport = 0x6C;  // *(r13-0x7800) + 0x6C + 4 player

uint32_t R32(uint32_t a) {
    uint32_t v = 0;
    return Memory::TryRead32(a, v) ? v : 0;
}
uint16_t R16(uint32_t a) { return Memory::Read16(a); }
void W32(uint32_t a, uint32_t v) { Memory::Write32(a, v); }

std::string Hex(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", v);
    return text;
}

void Line(const std::string& text) {
    std::fprintf(stderr, "[mods] support pages: %s\n", text.c_str());
    std::fflush(stderr);
}
void Once(const std::string& text) {
    static std::set<std::string> seen;
    if (seen.insert(text).second) Line(text);
}

struct Info {
    uint32_t id = 0;
    uint32_t base = 0;
    std::string stringId, baseStringId;
    std::filesystem::path icon;
    std::string iconWritten;
    bool visible = false;
};

// A name sprite the runtime keyed: the support it shows and the index it wrote (the base's name).
struct Key {
    uint32_t id = 0, index = 0, work = 0, side = 0;
};

struct State {
    std::vector<Info> supports;  // every usable extended support of the plan, registry order
    size_t visible = 0;
    uint32_t mode[2] = {0, 0};   // the list each side shows (0 vanilla)
    uint32_t lists[2] = {0, 0};
    bool switching = false;      // the runtime's own Init call
    std::map<uint32_t, Key> keys;  // sprite -> key
    std::map<std::string, uint32_t> selectRecords, chartRecords;  // "<id> <path>" -> record (0: not drawable)
};

State& Live() {
    static State state;
    return state;
}

std::atomic<int64_t> g_shownAt{0};
std::atomic<uint32_t> g_shownSide{0}, g_shownList{0}, g_shownLists{0};

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

const Info* Find(const State& s, uint32_t id) {
    if (id < kFirstExtended) return nullptr;
    for (const Info& info : s.supports) {
        if (info.id == id) return &info;
    }
    return nullptr;
}

bool SelectAlive(uint32_t work) {
    if (work == 0 || !Memory::Contains(work, kWorkSize)) return false;
    const uint32_t state = R32(work + kStateFunction);
    return state >= kSelectCodeFirst && state < kSelectCodeEnd;
}

uint32_t Sprite(uint32_t work, uint32_t k) { return work + kSprites + kSpriteSize * k; }
uint32_t ListOf(uint32_t work, uint32_t side) { return work + kList + kListSide * side; }

std::string Utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// The support's picture through support.icon (default: the content's icon).
std::string IconPath(const Info& info, uint32_t player) {
    IconCtx ctx{player, info.id, info.stringId};
    const std::string planned = info.icon.empty() ? std::string() : Utf8(info.icon);
    return icon.Call(info.stringId, ctx, [&planned](IconCtx&) { return planned; });
}

// The path as the log shows it: the content's icon as written in support.toml, another answer as it is.
std::string Shown(const Info& info, const std::string& path) {
    return !info.icon.empty() && path == Utf8(info.icon) ? info.iconWritten : path;
}

// A record of the PNG at `path` drawn at the size of `model` (a game record), cached by the key; 0 when it cannot be
// read or the model is not there.
uint32_t PictureRecord(std::map<std::string, uint32_t>& cache, const Info& info, const std::string& path, uint32_t model,
                       const char* what) {
    if (path.empty() || model == 0) return 0;
    const std::string key = Hex(info.id) + " " + path;
    if (const auto known = cache.find(key); known != cache.end()) return known->second;
    const uint32_t width = R16(model + 0x10), height = R16(model + 0x12);
    uint32_t record = 0;
    if (width == 0 || height == 0 || width > 1024 || height > 1024) {
        Once(info.stringId + ": the " + what + " has no size; the icon is not drawn there");
    } else if (const auto image = stage_pages::ReadPng(std::filesystem::path(std::u8string(path.begin(), path.end())))) {
        record = stage_pages::WritePictureRecord(stage_pages::Fit(*image, width, height), "runtime:support-pages",
                                                 std::string(what) + " of " + info.stringId);
        Line(info.stringId + ": icon " + Shown(info, path) + " " + std::to_string(image->width) + " x " + std::to_string(image->height) +
             " drawn " + std::to_string(width) + " x " + std::to_string(height) + " as the " + what + " (record " + Hex(record) + ")");
    } else {
        Once(info.stringId + ": the icon " + Shown(info, path) + " could not be read as a PNG; the base's name is shown");
    }
    cache[key] = record;
    return record;
}

// ---------------------------------------------------------------------------------------------------- the own list

// BuildOwnSupportItems 801BBAD0(work, side, fighter): an extended row gets its base's pictures and a keyed name.
void BuildOwnSupportItemsEntry(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3], side = cpu->gpr[4];
    HookHub::Next(site::game_KSCharSelect__BuildOwnSupportItems)(cpu);
    State& s = Live();
    if (s.supports.empty() || side > 1 || !Memory::Contains(work, kWorkSize)) return;
    const uint32_t first = Sprite(work, kOwnName + kOwnSpritesSide * side), last = Sprite(work, kOwnName + kOwnSpritesSide * (side + 1));
    std::erase_if(s.keys, [&](const auto& k) { return k.first >= first && k.first < last; });
    for (uint32_t row = 0; row < kOwnRows; ++row) {
        const uint32_t value = R32(work + kOwnItems + kOwnItemsSide * side + kItemSize * row);
        if (value == kAllSupport || static_cast<int32_t>(value) < 0) break;
        const Info* info = Find(s, value);
        if (info == nullptr) continue;
        const uint32_t portrait = Sprite(work, kOwnPortrait + kOwnSpritesSide * side + row);
        const uint32_t name = Sprite(work, kOwnName + kOwnSpritesSide * side + row);
        const uint32_t before = R32(name + kSpriteIndex);
        W32(portrait + kSpriteIndex, info->base);
        W32(name + kSpriteIndex, kNameBase + info->base);
        s.keys[name] = {info->id, kNameBase + info->base, work, side};
        Once("P" + std::to_string(side + 1) + " own list row " + std::to_string(row) + ": " + info->stringId + " (" + Hex(info->id) +
             ") as " + info->baseStringId + "'s pictures (name " + Hex(before) + " -> " + Hex(kNameBase + info->base) +
             ", portrait " + Hex(info->id) + " -> " + Hex(info->base) + ")");
    }
}

// ---------------------------------------------------------------------------------------------------- the All Support list

// The visible extended supports with their type and All Support state (the guest's GetSupportGroup: the relocated
// support.entry row, which holds the base's group; the extended record's row word +8, as GetSupportListState reads
// record +0x11F0 + 0x10 id).
std::vector<Entry> Entries(const State& s, const CpuContext& cpu) {
    std::vector<Entry> out;
    const uint32_t record = R32(extended_record::kCurrentRecord);
    const auto block = record != 0 ? extended_record::BlockOf(record) : std::nullopt;
    for (const Info& info : s.supports) {
        if (!info.visible) continue;
        Entry e;
        e.id = info.id;
        e.group = std::min<uint32_t>(points::detail::CallGuest(cpu, kGetSupportGroup, {info.id}), kPages - 1);
        if (block) {
            const uint32_t state = R32(extended_record::RowAddress(block->live, extended_record::Array::Support, info.id) + 8);
            e.open = state <= 1;  // IsStateOpen 80076F0C: 0 or 1
        }
        out.push_back(e);
    }
    return out;
}

// BuildTypePages 801BB834(list, side, fighter): a runtime list replaces the six pages the game filled.
void BuildTypePagesEntry(CpuContext* cpu) {
    const uint32_t list = cpu->gpr[3], side = cpu->gpr[4];
    HookHub::Next(site::game_KSSupportList__BuildTypePages)(cpu);
    State& s = Live();
    if (s.visible == 0 || side > 1 || s.mode[side] == 0 || !Memory::Contains(list, kListSide)) return;
    const std::vector<Entry> entries = Entries(s, *cpu);
    const std::vector<std::vector<Cell>> pages = List(entries, s.mode[side]);
    std::string text;
    for (uint32_t g = 0; g < kPages; ++g) {
        for (uint32_t i = 0; i < kCellsPerPage; ++i) {
            const uint32_t cell = list + kListCells + kPageStride * g + kItemSize * i;
            const Cell c = i < pages[g].size() ? pages[g][i] : Cell{kClosed, 0};
            W32(cell, c.id);
            W32(cell + 8, c.state);
            if (i < pages[g].size()) text += " " + std::to_string(g) + ":" + Hex(c.id) + "/" + std::to_string(c.state);
        }
        W32(list + kListCounts + 4 * g, static_cast<uint32_t>(pages[g].size()));
    }
    const uint32_t page = R32(list + kListPage), filled = FirstFilledPage(pages, page < kPages ? page : 0);
    if (filled != page) W32(list + kListPage, filled);
    Line("P" + std::to_string(side + 1) + " list " + std::to_string(s.mode[side]) + " of " + std::to_string(s.lists[side]) +
         ": page " + std::to_string(filled) + ";" + (text.empty() ? " no cells" : text));
}

// KSSupportList::Init 801BBF20(list, ..., on the stack 0x85, 0x78, 0xBB, side, fighter): the game's open starts on the
// vanilla list; after the body the name sprites of extended cells get the base's name and a key.
void InitEntry(CpuContext* cpu) {
    const uint32_t list = cpu->gpr[3], side = R32(cpu->gpr[1] + 0x14);
    State& s = Live();
    if (side <= 1 && !s.switching) s.mode[side] = 0;
    HookHub::Next(site::game_KSSupportList__Init)(cpu);
    if (s.supports.empty() || side > 1 || !Memory::Contains(list, kListSide)) return;
    const uint32_t work = list - kList - kListSide * side;
    const uint32_t first = Sprite(work, kNames + kListSprites * side), last = Sprite(work, kNames + kListSprites * (side + 1));
    std::erase_if(s.keys, [&](const auto& k) { return k.first >= first && k.first < last; });
    for (uint32_t g = 0; g < kPages; ++g) {
        const uint32_t count = std::min<uint32_t>(R32(list + kListCounts + 4 * g), kCellsPerPage);
        for (uint32_t i = 0; i < count; ++i) {
            const Info* info = Find(s, R32(list + kListCells + kPageStride * g + kItemSize * i));
            if (info == nullptr) continue;
            const uint32_t name = Sprite(work, kNames + kListSprites * side + kPageSprites * g + i);
            W32(name + kSpriteIndex, kNameBase + info->base);
            s.keys[name] = {info->id, kNameBase + info->base, work, side};
        }
    }
}

// Runs KSSupportList::Init as HandleDecide case 3 does at 801B6540 (five words on the caller's stack).
void CallInit(const CpuContext& caller, uint32_t work, uint32_t side) {
    CpuContext c = OpgaGuest::MakeCallContext(caller);
    const uint32_t block = R32(work + kBlock);
    const uint32_t fighter = block != 0 ? R32(block + kSide * side + kFighter) : 0;
    const uint32_t stack[5] = {kNameBase, 0x78, 0xBB, side, fighter};
    for (uint32_t k = 0; k < 5; ++k) W32(c.gpr[1] + 8 + 4 * k, stack[k]);
    const uint32_t regs[8] = {ListOf(work, side),
                              Sprite(work, kTabs + 6 * side),
                              Sprite(work, kTabs2 + 6 * side),
                              Sprite(work, kNames + kListSprites * side),
                              Sprite(work, kIcons + kListSprites * side),
                              static_cast<uint32_t>(kSelectGroup),
                              0x7E,
                              0x71};
    for (uint32_t k = 0; k < 8; ++k) c.gpr[3 + k] = regs[k];
    CpuContextScope scope(&c);
    InvokeIndirectCpu(kInit, &c);
}

// UpdateAllSupportList 801B8208(cursor): Z at rest switches the side's list; A on a runtime list is logged.
void UpdateAllSupportListEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelectCursor__UpdateAllSupportList);
    State& s = Live();
    const uint32_t cursor = cpu->gpr[3];
    const uint32_t work = cursor != 0 ? R32(cursor + kCursorWork) : 0, side = cursor != 0 ? R32(cursor + kCursorSide) : 2;
    if (s.visible == 0 || side > 1 || !SelectAlive(work)) {
        next(cpu);
        return;
    }
    const uint32_t list = ListOf(work, side);
    if (s.lists[side] == 0) s.lists[side] = ListCount(Entries(s, *cpu));
    g_shownSide.store(side, std::memory_order_relaxed);
    g_shownList.store(s.mode[side], std::memory_order_relaxed);
    g_shownLists.store(s.lists[side], std::memory_order_relaxed);
    g_shownAt.store(NowMs(), std::memory_order_relaxed);
    const uint32_t port = R32(work + kHumans) == 1 ? 0 : side;
    const uint32_t trigger = R32(kPads + kPadStride * port + kPadTrigger);
    const uint32_t menuCursor = R32(list + kListCursor), data = menuCursor != 0 ? R32(menuCursor + kCursorData) : 0;
    const bool moving = data != 0 && (R32(data + kCursorFlags) & kCursorMoving) != 0;
    if ((trigger & kMenuZ) != 0 && R32(kPadStop) != 1 && !moving && s.lists[side] > 0) {
        s.mode[side] = NextList(s.mode[side], s.lists[side]);
        s.switching = true;
        CallInit(*cpu, work, side);
        s.switching = false;
        points::detail::CallGuest(*cpu, kOpenPage, {work, side, 0xFFFFFFFFu, 0});
        W32(cursor + kCursorState, kStateAll);
        W32(cursor + kCursorFunction, kWaitListTransition);
        points::detail::CallGuest(*cpu, kSoundPlay, {0, kSoundPage});
        g_shownList.store(s.mode[side], std::memory_order_relaxed);
        Line("P" + std::to_string(side + 1) + " Z: " + (s.mode[side] == 0 ? std::string("the vanilla list") : "runtime list " + std::to_string(s.mode[side])) +
             " (page " + std::to_string(R32(list + kListPage)) + ")");
        return;
    }
    const uint32_t block = R32(work + kBlock);
    const uint32_t before = block != 0 ? R32(block + kSide * side + kSupport) : 0;
    if ((trigger & kMenuA) != 0 && s.mode[side] != 0 && menuCursor != 0) {
        const uint32_t page = R32(list + kListPage);
        const uint32_t line = points::detail::CallGuest(*cpu, kGetSelectedIndex, {menuCursor});
        if (page < kPages && line < kCellsPerPage) {
            const uint32_t cell = list + kListCells + kPageStride * page + kItemSize * line;
            const Info* info = Find(s, R32(cell));
            Line("P" + std::to_string(side + 1) + " A on page " + std::to_string(page) + " line " + std::to_string(line) + " (" +
                 Hex(R32(cell)) + (info ? " " + info->stringId : std::string()) + ", state " + std::to_string(R32(cell + 8)) + ")");
        }
    }
    next(cpu);
    const uint32_t after = block != 0 ? R32(block + kSide * side + kSupport) : 0;
    if (after != before) {
        const Info* info = Find(s, after);
        if (info != nullptr) Line("P" + std::to_string(side + 1) + " picks " + info->stringId + " (" + Hex(after) + ") on runtime list " + std::to_string(s.mode[side]));
    }
}

// ---------------------------------------------------------------------------------------------------- pictures

uint32_t TexManPicture(int32_t group, int32_t index, uint32_t caller) {
    State& s = Live();
    if (caller == kDrawPictureReturn) {
        if (group != kSelectGroup || s.keys.empty()) return 0;
        const CpuContext* cpu = texman_runtime::CurrentCpu();
        if (cpu == nullptr) return 0;
        const auto key = s.keys.find(cpu->gpr[29]);
        if (key == s.keys.end() || static_cast<uint32_t>(index) != key->second.index || !SelectAlive(key->second.work)) return 0;
        const Info* info = Find(s, key->second.id);
        if (info == nullptr) return 0;
        const uint32_t side = key->second.side;
        const uint32_t record = PictureRecord(s.selectRecords, *info, IconPath(*info, side),
                                              text::GameRecord(kSelectGroup, static_cast<int32_t>(kNameBase + info->base)), "select name");
        if (record != 0) Once("the name sprite " + Hex(cpu->gpr[29]) + " of " + info->stringId + " draws its icon (record " + Hex(record) + ")");
        return record;
    }
    if (caller == kChartNoneReturn && group == kChartGroup && index == kChartNone) {
        const CpuContext* cpu = texman_runtime::CurrentCpu();
        if (cpu == nullptr || s.supports.empty()) return 0;
        const uint32_t row = cpu->gpr[30], params = R32(kBattleParams);
        if (!Memory::Contains(row, 0x1C) || params == 0) return 0;
        const uint32_t player = R32(row + 0x18);
        if (player > 1) return 0;
        const Info* info = Find(s, R32(params + kPlayerSupport + 4 * player));
        if (info == nullptr) return 0;
        const std::string path = IconPath(*info, player);
        const uint32_t record = PictureRecord(s.chartRecords, *info, path, text::GameRecord(kChartGroup, kChartNone), "chart name");
        static std::set<std::string> said;
        if (said.insert(Hex(info->id) + " " + path + " " + std::to_string(player)).second) {
            std::fprintf(stderr, "[mods] support.icon: P%u %s (%s): %s (chart row, group 0xB index 0xBC from %s; record %s)\n", player + 1,
                         info->stringId.c_str(), Hex(info->id).c_str(), path.empty() ? "none" : Shown(*info, path).c_str(), Hex(caller).c_str(),
                         Hex(record).c_str());
            std::fflush(stderr);
        }
        return record;
    }
    return 0;
}

}  // namespace

void Attach() {
    // Always attached (the plan comes after the freeze); with no extended support every handler runs the layer under it.
    HookHub::AttachRuntime(site::game_KSCharSelect__BuildOwnSupportItems, &BuildOwnSupportItemsEntry, "runtime:support-pages own list");
    HookHub::AttachRuntime(site::game_KSCharSelectCursor__UpdateAllSupportList, &UpdateAllSupportListEntry, "runtime:support-pages input");
    HookHub::AttachRuntime(site::game_KSSupportList__BuildTypePages, &BuildTypePagesEntry, "runtime:support-pages pages");
    HookHub::AttachRuntime(site::game_KSSupportList__Init, &InitEntry, "runtime:support-pages names");
    texman_runtime::Add(&TexManPicture, "runtime:support-pages pictures");  // TexMan::Get 802CC200 (mods/texman_runtime.h)
}

std::string Configure() {
    State& s = Live();
    s = State{};
    const registry::Registry& supportsRegistry = registry::Live().Of(registry::Kind::Support);
    std::string list;
    for (const supports::Support& support : supports::Live().supports) {
        if (!support.usable || support.base < 0) continue;
        Info info;
        info.id = support.id;
        info.base = static_cast<uint32_t>(support.base);
        info.stringId = support.stringId;
        info.baseStringId = support.baseStringId;
        info.icon = support.icon;
        info.iconWritten = support.iconWritten;
        const registry::Entry* entry = supportsRegistry.FindId(support.id);
        info.visible = entry != nullptr && entry->visible;
        if (info.visible) {
            ++s.visible;
            list += (list.empty() ? "" : ", ") + info.stringId + " " + Hex(info.id) + (info.icon.empty() ? "" : " (icon " + support.iconWritten + ")");
        }
        s.supports.push_back(std::move(info));
    }
    if (s.visible == 0) return {};
    const std::string note = "support pages: " + std::to_string(s.visible) +
                             " visible extended support(s) on the All Support list's runtime lists (Z): " + list;
    std::fprintf(stderr, "[mods] %s\n", note.c_str());
    return note;
}

Indicator Current() {
    Indicator out;
    const int64_t at = g_shownAt.load(std::memory_order_relaxed);
    out.lists = g_shownLists.load(std::memory_order_relaxed);
    out.shown = out.lists > 0 && at != 0 && NowMs() - at <= 200;
    out.side = g_shownSide.load(std::memory_order_relaxed);
    out.list = g_shownList.load(std::memory_order_relaxed);
    // Above the side's list and its type header (the header spans about y 0.22-0.32; the names start at y 0.35, x 0.025
    // or 0.705 of the 512 x 448 picture).
    const float x0 = out.side == 0 ? 0.02f : 0.70f;
    const float box[4] = {x0, 0.150f, x0 + 0.28f, 0.190f};
    for (int k = 0; k < 4; ++k) out.box[k] = box[k];
    return out;
}

}  // namespace mods::support_pages
