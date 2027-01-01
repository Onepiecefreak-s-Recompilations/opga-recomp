// The character select's runtime pages (mods/chara_pages.h; docs/mod-system-phase6.md I10, step 7): the runtime-tier
// handlers on BuildCellList, StatePlaceCells, KSCharSelectCursor::Update, KSCharSelectCHGraph::SetCharacter,
// OnCostumePacLoaded and ReleaseResources, the costume pack of an extended fighter, the pictures in mod RAM (a module of
// the TexMan::Get runtime tier) and the indicator state.
#include "mods/chara_pages.h"

#include "guest_abi/cpu_context.h"
#include "memory.h"
#include "mods/chara_content.h"
#include "mods/costume_picker.h"
#include "mods/hook_hub.h"
#include "mods/mod_ram.h"
#include "mods/points/guest.h"
#include "mods/registry.h"
#include "mods/sites.h"
#include "mods/stage_pages.h"
#include "mods/tables_layout.h"
#include "mods/texman_runtime.h"
#include "mods/text_service.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

OPGA_SITE(game_KSCharSelect__BuildCellList)           // 801BD518
OPGA_SITE(game_KSCharSelect__StatePlaceCells)         // 801BF874
OPGA_SITE(game_KSCharSelectCursor__Update)            // 801B8FD4
OPGA_SITE(game_KSCharSelectCHGraph__SetCharacter)     // 801B2D98
OPGA_SITE(game_KSCharSelect__OnCostumePacLoaded)      // 801BA120
OPGA_SITE(game_KSCharSelect__ReleaseResources)        // 801B9984

namespace mods::chara_pages {
namespace {

// KSCharSelect work (vault entities/character-select): +0xE0 cursors, +0xE4 human pickers, the cursor tasks +0xF0 + 4 s
// and the portrait graph tasks +0xF8 + 4 s (work = task +0x14), the face sprites +0x21CC + 0xB4 i, the cells +0x31F88
// (0x2C each; count +0x31F80, rows per column +0x31F84), the name plates +0x31E18 + 0xB4 s, the costume pack's pending
// flag +0x32718 + 4 s and load handle +0x32720 + 4 s, the settings block pointer +0x39F6C (side s at +0x64 s: +4 the
// fighter; +0x7F4 the mode, 2 Tournament), the state function +0x39F74.
constexpr uint32_t kWorkSize = 0x39F78, kCursorCount = 0xE0, kHumans = 0xE4, kCursorTasks = 0xF0, kGraphTasks = 0xF8;
constexpr uint32_t kFaces = 0x21CC, kCellCount = 0x31F80, kRows = 0x31F84, kCells = 0x31F88, kNamePlates = 0x31E18;
constexpr uint32_t kPending = 0x32718, kHandle = 0x32720, kBlock = 0x39F6C, kStateFunction = 0x39F74;
// The settings block pointer the game reads the mode through (+0x39F68; SetSettingsBlock 801C0608 stores the same pointer
// at +0x39F68 and +0x39F6C).
constexpr uint32_t kModeBlock = 0x39F68;
constexpr uint32_t kSide = 0x64, kFighter = 4, kMode = 0x7F4, kTournament = 2;
constexpr uint32_t kItemSize = 0x2C, kSpriteSize = 0xB4, kSpriteIndex = 0x10, kSpriteColour = 0x34;
constexpr uint32_t kNoDraw = 0x2000000;  // KSSprite::Draw 801C5CE4 skips the sprite (801C5D04)
constexpr uint8_t kNormal = 0x7F, kDark = 0x14;  // the face colours StatePlaceCells 801BF874 writes
constexpr uint32_t kSelectCodeFirst = 0x801B2D98, kSelectCodeEnd = 0x801C1218;  // KSCharSelect(Cursor, CHGraph)'s code
// KSCharSelectCursor (0x10C bytes): +0xC busy, +0x18 state (0 grid, 2 costume list, 5 done), +0x2C side, +0x44 its list
// (0xB8: +0x10 the arrival flag ListUpdate 801C3344 returns, +0x30 / +0x50 the cursor's curves, +0x70 selected), +0xB4
// the list's selected item, +0xFC the work.
constexpr uint32_t kCursorBusy = 0xC, kCursorState = 0x18, kCursorSide = 0x2C, kCursorList = 0x44, kCursorSelected = 0xB4;
constexpr uint32_t kCursorWork = 0xFC, kListArrival = 0x10, kListCurveA = 0x30, kListCurveB = 0x50, kListSelected = 0x70;
constexpr uint32_t kStateGrid = 0, kStateCostume = 2, kStateDone = 5;
// KSCharSelectCHGraph (graph = task +0x14): +0x10 the name hidden, +0x18 the side, +0x24 the work, +0x3C id, +0x44 group
// and +0x4C index of the incoming picture, +4 / +0x1C the fade counters, +0x50 the update function.
constexpr uint32_t kGraphNameHidden = 0x10, kGraphSide = 0x18, kGraphWork = 0x24, kGraphId = 0x3C, kGraphGroup = 0x44;
constexpr uint32_t kGraphIndex = 0x4C, kGraphFade = 4, kGraphFade2 = 0x1C, kGraphUpdate = 0x50;
constexpr uint32_t kCrossFade = 0x801B2B20u;  // KSCharSelectCHGraph::UpdateCrossFade
constexpr uint32_t kDefaultPortraits = 6;     // group 6: char_sel_cos_def.pac, picture id of each vanilla fighter
// Pads (0x80392430 + 0x34 port; PadInput::Decode 802578D8): +8 the trigger word. 0x80392460 = 1 stops the grid.
constexpr uint32_t kPads = 0x80392430u, kPadStride = 0x34, kPadTrigger = 8, kPadStop = 0x80392460u;
constexpr uint32_t kMenuA = 0x8000, kMenuZ = 0x80000, kMenuY = 0x40000;
constexpr uint32_t kSoundPlay = 0x80231A20u, kSoundMove = 2;  // Sound::Play(0, id)
constexpr uint32_t kCharaState = 0x80193908u;  // KSRecordQuery::GetCharaState(id): the better of the two records
constexpr uint32_t kGetCharaCode = 0x80073784u;  // PrjRoot::GetCharaCode(id): the relocated character.code row
constexpr uint32_t kSetExtTypeCallback = 0x80252638u, kFileLoad = 0x801555D0u, kOnCostumePacLoaded = 0x801BA120u;
constexpr uint32_t kTexOpen = 0x802CC2B4u, kTexClose = 0x802CC228u, kTexLoadGroup = 0x802CCE24u;
constexpr uint32_t kPackType = 0x21;  // the FSM entry type of a costume pack (LoadCostumePac 801BA400)
constexpr uint32_t kTexManCodeFirst = 0x802CBF4Cu, kTexManCodeEnd = 0x802CD400u;  // TexMan (LoadGroup 802CCE24 inside)

uint32_t R32(uint32_t a) {
    uint32_t v = 0;
    return Memory::TryRead32(a, v) ? v : 0;
}
void W32(uint32_t a, uint32_t v) { Memory::Write32(a, v); }

std::string Hex(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", v);
    return text;
}

void Once(const std::string& text) {
    static std::set<std::string> seen;
    if (!seen.insert(text).second) return;
    std::fprintf(stderr, "[mods] chara pages: %s\n", text.c_str());
    std::fflush(stderr);
}

struct FighterInfo {
    uint32_t id = 0;
    int64_t base = -1;
    std::string stringId, mod, name;
    std::filesystem::path face, namePicture;
    uint32_t Base() const { return base >= 0 && base < 0x18 ? static_cast<uint32_t>(base) : 0; }  // the template's luf
};

struct Picture {
    uint32_t face = 0, name = 0;
    bool faceTried = false, nameTried = false;
};

// A costume pack load the runtime started (or the game's, for the callback's choice between them).
struct Load {
    uint32_t side = 0, id = 0, handle = 0;
    bool runtime = false;
};

struct State {
    std::vector<FighterInfo> fighters;  // the visible extended fighters, registry order
    uint32_t pages = 0;
    // The live character select (0: none), its group 5 record base when it was built, the page shown, the fighter
    // cells of its grid, the fighters' record states, the words of the vanilla page taken at the first switch away.
    uint32_t work = 0, groupBase = 0, page = 0;
    std::vector<uint32_t> cells;
    std::vector<Fighter> states;
    std::vector<int32_t> shown;  // the fighter in each fighter cell of the page shown (-1: none)
    bool saved = false;
    struct Saved { uint32_t value, picture, state, flags, index; uint8_t colour[3]; };
    Saved vanilla[kFighterCells] = {};
    std::map<uint32_t, Picture> pictures;
    uint32_t nameRecord[2] = {0, 0};  // the name plate records of the two sides
    // Costume packs: the groups the runtime opened in this select, the ids loaded, the loads in flight.
    std::set<int32_t> groups;
    std::set<uint32_t> loaded;
    std::vector<Load> loads;
    uint32_t word = 0, path = 0;  // mod RAM: LoadGroup's group word and the pack path
    // The costume list's portrait each side shows (group, index), so the cross fade starts once per change.
    int32_t portraitGroup[2] = {-1, -1};
    uint32_t portraitIndex[2] = {0, 0};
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

uint32_t GroupBase(int32_t group) { return R32(R32(tables::TexManSlot(static_cast<uint32_t>(group)))); }
bool GroupOpen(int32_t group) { return group >= 0 && R32(tables::TexManSlot(static_cast<uint32_t>(group))) != 0; }

// The live character select still is the one the pages were built for: its state function is KSCharSelect code and
// group 5's records are the ones it opened.
bool Alive(const State& s) {
    if (s.work == 0 || !Memory::Contains(s.work, kWorkSize)) return false;
    const uint32_t state = R32(s.work + kStateFunction);
    return state >= kSelectCodeFirst && state < kSelectCodeEnd && GroupBase(kGroup) == s.groupBase;
}

const FighterInfo* Find(const State& s, uint32_t id) {
    for (const FighterInfo& f : s.fighters) {
        if (f.id == id) return &f;
    }
    return nullptr;
}

uint32_t WriteRecord(const stage_pages::Image& image, const std::string& what) {
    return stage_pages::WritePictureRecord(image, "runtime:chara-pages", what);
}

uint32_t FaceRecord(State& s, const FighterInfo& f) {
    Picture& picture = s.pictures[f.id];
    if (!picture.faceTried) {
        picture.faceTried = true;
        if (!f.face.empty()) {
            if (const auto image = stage_pages::ReadPng(f.face)) {
                picture.face = WriteRecord(stage_pages::Fit(*image, kFaceWidth, kFaceHeight), "face of " + f.stringId);
            } else {
                Once(f.stringId + ": the face could not be read; the base's face is shown");
            }
        }
    }
    if (picture.face != 0) return picture.face;
    // No face of its own: the base's face of the sheet (not cached: group 5 is per select).
    return text::GameRecord(kGroup, kGameFaceBase + static_cast<int32_t>(f.Base()));
}

// The name plate's record of `f`, or 0 when the base's name picture (0x56 + base) is shown.
uint32_t NameRecord(State& s, const FighterInfo& f) {
    Picture& picture = s.pictures[f.id];
    if (!picture.nameTried) {
        picture.nameTried = true;
        if (!f.namePicture.empty()) {
            if (const auto image = stage_pages::ReadPng(f.namePicture)) {
                stage_pages::Image fitted = *image;
                if (fitted.width > 512 || fitted.height > 128) {
                    fitted = stage_pages::Fit(*image, std::min(512u, image->width), std::min(128u, image->height));
                }
                picture.name = WriteRecord(fitted, "name of " + f.stringId);
            } else {
                Once(f.stringId + ": the name picture could not be read; the base's name is shown");
            }
        } else if (!f.name.empty()) {
            const std::string key = f.name.rfind("@lang:", 0) == 0 ? f.name.substr(6) : f.name;
            if (const auto label = text::LabelFor(f.mod, key)) picture.name = text::Record(*label);
        }
    }
    return picture.name;
}

// ---------------------------------------------------------------------------------------------------- the page

void SaveVanilla(State& s, uint32_t work) {
    for (uint32_t k = 0; k < s.cells.size() && k < kFighterCells; ++k) {
        const uint32_t item = work + kCells + kItemSize * s.cells[k], sprite = work + kFaces + kSpriteSize * s.cells[k];
        State::Saved& v = s.vanilla[k];
        v = {R32(item), R32(item + 4), R32(item + 8), R32(sprite), R32(sprite + kSpriteIndex), {}};
        for (uint32_t c = 0; c < 3; ++c) v.colour[c] = Memory::Read8(sprite + kSpriteColour + c);
    }
    s.saved = true;
}

void LayOut(State& s, uint32_t work, uint32_t page, bool log) {
    const std::vector<Cell> cells = Page(s.states, page);
    s.shown.assign(kFighterCells, -1);
    std::string line;
    for (uint32_t k = 0; k < s.cells.size() && k < kFighterCells; ++k) {
        const uint32_t item = work + kCells + kItemSize * s.cells[k];
        const uint32_t sprite = work + kFaces + kSpriteSize * s.cells[k];
        if (page == 0) {
            const State::Saved& v = s.vanilla[k];
            W32(item, v.value);
            W32(item + 4, v.picture);
            W32(item + 8, v.state);
            W32(sprite, v.flags);
            W32(sprite + kSpriteIndex, v.index);
            for (uint32_t c = 0; c < 3; ++c) Memory::Write8(sprite + kSpriteColour + c, v.colour[c]);
        } else {
            const Cell& c = cells[k];
            s.shown[k] = c.fighter;
            W32(item, static_cast<uint32_t>(c.value));
            W32(item + 4, static_cast<uint32_t>(c.picture));
            W32(item + 8, c.state);
            const uint32_t flags = R32(sprite);
            if (c.fighter < 0) {
                W32(sprite, flags | kNoDraw);
            } else {
                W32(sprite, flags & ~kNoDraw);
                W32(sprite + kSpriteIndex, static_cast<uint32_t>(c.state == 3 ? kQuestionFace : kFaceBase + static_cast<int32_t>(k)));
                const uint8_t colour = c.state == 1 ? kNormal : kDark;
                for (uint32_t b = 0; b < 3; ++b) Memory::Write8(sprite + kSpriteColour + b, colour);
            }
        }
        if (log) {
            const int32_t value = static_cast<int32_t>(R32(item));
            line += (line.empty() ? "" : " ") + std::to_string(k) + ":" + (value < 0 ? std::string("-1") : Hex(static_cast<uint32_t>(value))) +
                    "/" + std::to_string(R32(item + 8));
        }
    }
    s.page = page;
    if (log) std::fprintf(stderr, "[mods] chara pages: page %u of %u: cells %s\n", page, s.pages, line.c_str());
}

// ---------------------------------------------------------------------------------------------------- the handlers

void BuildCellListEntry(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    HookHub::Next(site::game_KSCharSelect__BuildCellList)(cpu);
    State& s = Live();
    if (s.fighters.empty() || work == 0 || !Memory::Contains(work, kWorkSize)) return;
    s.cells = FighterCells(R32(work + kCellCount), R32(work + kRows));
    if (s.cells.empty()) {
        Once("the grid is not 24 or 28 cells (" + std::to_string(R32(work + kCellCount)) + "); no runtime page");
        return;
    }
    s.work = work;
    s.groupBase = GroupBase(kGroup);
    s.page = 0;
    s.saved = false;
    s.shown.assign(kFighterCells, -1);
    s.states.clear();
    s.nameRecord[0] = s.nameRecord[1] = 0;
    s.portraitGroup[0] = s.portraitGroup[1] = -1;
    std::string states;
    for (const FighterInfo& f : s.fighters) {
        const uint32_t state = points::detail::CallGuest(*cpu, kCharaState, {f.id});
        s.states.push_back({f.id, state});
        states += (states.empty() ? "" : ", ") + Hex(f.id) + " state " + std::to_string(state);
    }
    for (auto& [id, picture] : s.pictures) {
        picture.nameTried = picture.name != 0;  // the font may be in RAM now
        picture.faceTried = picture.face != 0;
    }
    g_active.store(true, std::memory_order_release);
    std::fprintf(stderr, "[mods] chara pages: character select %s, %u runtime page(s); %s\n", Hex(work).c_str(), s.pages,
                 states.c_str());
}

// StatePlaceCells 801BF874(work): after a Restart the game places the faces from the words still there; a runtime page
// puts its own faces back.
void StatePlaceCellsEntry(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    HookHub::Next(site::game_KSCharSelect__StatePlaceCells)(cpu);
    State& s = Live();
    if (g_active.load(std::memory_order_acquire) && work == s.work && s.page != 0 && Alive(s)) LayOut(s, work, s.page, false);
}

uint32_t CursorOf(uint32_t work, uint32_t side) {
    const uint32_t task = R32(work + kCursorTasks + 4 * side);
    const uint32_t cursor = task != 0 ? R32(task + 0x14) : 0;
    return cursor != 0 && Memory::Contains(cursor, 0x10C) ? cursor : 0;
}

uint32_t GraphOf(uint32_t work, uint32_t side) {
    const uint32_t task = R32(work + kGraphTasks + 4 * side);
    const uint32_t graph = task != 0 ? R32(task + 0x14) : 0;
    return graph != 0 && Memory::Contains(graph, 0x60) ? graph : 0;
}

uint32_t PadTrigger(uint32_t work) {
    const uint32_t humans = R32(work + kHumans);
    uint32_t trigger = R32(kPads + kPadTrigger);
    const uint32_t block = R32(work + kModeBlock);
    const bool tournament = block != 0 && Memory::Contains(block + kMode, 4) && R32(block + kMode) == kTournament;
    if (humans >= 2 || tournament) trigger |= R32(kPads + kPadStride + kPadTrigger);
    return trigger;
}

// No cursor is in a list and every cursor on the grid rests.
bool Switchable(uint32_t work) {
    const uint32_t count = std::min<uint32_t>(R32(work + kCursorCount), 4);
    for (uint32_t side = 0; side < count; ++side) {
        const uint32_t cursor = CursorOf(work, side);
        if (cursor == 0) continue;
        const uint32_t state = R32(cursor + kCursorState);
        if (state != kStateGrid && state != kStateDone) return false;
        if (state == kStateGrid) {
            const uint32_t list = cursor + kCursorList;
            if (R32(cursor + kCursorBusy) != 0 || R32(list + kListCurveA) != 0 || R32(list + kListCurveB) != 0) return false;
        }
    }
    return true;
}

// Loads whose side is no longer pending (KSCharSelect::Update cleared it) or holds another handle are over.
void DropFinishedLoads(State& s, uint32_t work) {
    std::erase_if(s.loads, [&](const Load& load) {
        return R32(work + kPending + 4 * load.side) == 0 || R32(work + kHandle + 4 * load.side) != load.handle;
    });
}

// KSCharSelectCursor::Update 801B8FD4(task): Z on the first cursor's update of the frame.
void CursorUpdateEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelectCursor__Update);
    State& s = Live();
    const uint32_t task = cpu->gpr[3];
    const uint32_t cursor = task != 0 ? R32(task + 0x14) : 0;
    if (!g_active.load(std::memory_order_acquire) || s.pages == 0 || cursor == 0 || R32(cursor + kCursorSide) != 0 ||
        R32(cursor + kCursorWork) != s.work || !Alive(s)) {
        next(cpu);
        return;
    }
    const uint32_t work = s.work;
    g_shownWork.store(work, std::memory_order_relaxed);
    g_shownPages.store(s.pages, std::memory_order_relaxed);
    g_shownAt.store(NowMs(), std::memory_order_relaxed);
    DropFinishedLoads(s, work);
    const uint32_t trigger = PadTrigger(work);
    if (s.page != 0 && (trigger & kMenuY) != 0) {
        // UpdateRandomPick stores FindItemByValue's index of a vanilla id unchecked: no Y on a runtime page.
        for (uint32_t port = 0; port < 2; ++port) W32(kPads + kPadStride * port + kPadTrigger, R32(kPads + kPadStride * port + kPadTrigger) & ~kMenuY);
        Once("Y (random) is not taken on a runtime page");
    }
    if ((trigger & kMenuZ) != 0 && R32(kPadStop) != 1 && Switchable(work)) {
        if (!s.saved) SaveVanilla(s, work);
        LayOut(s, work, NextPage(s.page, s.pages), true);
        // The game's own refresh of the cell under each resting cursor: the list's arrival flag (ListUpdate reports it
        // and the cursor update calls ShowCellCharacter 801B419C).
        const uint32_t count = std::min<uint32_t>(R32(work + kCursorCount), 4);
        for (uint32_t side = 0; side < count; ++side) {
            const uint32_t c = CursorOf(work, side);
            if (c != 0 && R32(c + kCursorState) == kStateGrid && static_cast<int32_t>(R32(c + kCursorList + kListSelected)) >= 0) {
                W32(c + kCursorList + kListArrival, 1);
            }
        }
        points::detail::CallGuest(*cpu, kSoundPlay, {0, kSoundMove});
    }
    g_shownPage.store(s.page, std::memory_order_relaxed);
    if (s.page != 0 && (trigger & kMenuA) != 0 && R32(cursor + kCursorState) == kStateGrid && R32(cursor + kCursorBusy) == 0) {
        const uint32_t cell = R32(cursor + kCursorList + kListSelected);
        if (cell < R32(work + kCellCount)) {
            const uint32_t item = work + kCells + kItemSize * cell;
            const int32_t value = static_cast<int32_t>(R32(item)), picture = static_cast<int32_t>(R32(item + 4));
            std::fprintf(stderr, "[mods] chara pages: A on cell %u (%s%s) of page %u\n", cell,
                         value < 0 ? "-1, refused" : Hex(static_cast<uint32_t>(value)).c_str(),
                         value < 0 && picture >= static_cast<int32_t>(kFirstExtended) ? (", locked " + Hex(static_cast<uint32_t>(picture))).c_str() : "",
                         s.page);
        }
    }
    next(cpu);
}

// The name plate of `side` for fighter `f`: its own picture at kNameIndex + side, else the base's name.
uint32_t NameIndexFor(State& s, const FighterInfo& f, uint32_t side) {
    const uint32_t record = NameRecord(s, f);
    if (record != 0 && side < 2) {
        s.nameRecord[side] = record;
        return static_cast<uint32_t>(kNameIndex + static_cast<int32_t>(side));
    }
    return static_cast<uint32_t>(kGameNameBase + static_cast<int32_t>(f.Base()));
}

// KSCharSelectCHGraph::SetCharacter 801B2D98(graph, id, state): the portrait (group 6, index id) and the name plate
// (index id + 0x56) of an extended id are moved to its base's portrait and its name picture.
void SetCharacterEntry(CpuContext* cpu) {
    const uint32_t graph = cpu->gpr[3], id = cpu->gpr[4];
    HookHub::Next(site::game_KSCharSelectCHGraph__SetCharacter)(cpu);
    State& s = Live();
    if (!g_active.load(std::memory_order_acquire) || graph == 0 || !Memory::Contains(graph, 0x60) || !Alive(s)) return;
    const FighterInfo* f = Find(s, id);
    if (f == nullptr || R32(graph + kGraphWork) != s.work) return;
    if (R32(graph + kGraphGroup) == kDefaultPortraits && R32(graph + kGraphIndex) == id) W32(graph + kGraphIndex, f->Base());
    const uint32_t side = R32(graph + kGraphSide);
    const uint32_t plate = s.work + kNamePlates + kSpriteSize * side + kSpriteIndex;
    const uint32_t before = side < 2 ? R32(plate) : 0;
    if (side < 2 && R32(graph + kGraphNameHidden) == 0 && before == id + static_cast<uint32_t>(kGameNameBase)) W32(plate, NameIndexFor(s, *f, side));
    Once("P" + std::to_string(side + 1) + " shows " + f->stringId + ": portrait group " + Hex(R32(graph + kGraphGroup)) + " picture " +
         Hex(R32(graph + kGraphIndex)) + ", name plate " + Hex(before) + " -> " + Hex(side < 2 ? R32(plate) : 0) + " (hidden " +
         std::to_string(R32(graph + kGraphNameHidden)) + ", plate flags " + Hex(side < 2 ? R32(plate - kSpriteIndex) : 0) + ")");
}

// OnCostumePacLoaded 801BA120(entry, work): an entry of a pack the runtime loads goes to the fighter's group.
void OnCostumePacLoadedEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelect__OnCostumePacLoaded);
    State& s = Live();
    const uint32_t entry = cpu->gpr[3], work = cpu->gpr[4];
    if (s.loads.empty() || work != s.work || !Memory::Contains(entry, 0x14)) {
        next(cpu);
        return;
    }
    DropFinishedLoads(s, work);
    const uint32_t attr = R32(entry + 0x10);
    const Load* pick = nullptr;
    for (const Load& load : s.loads) {
        if (!load.runtime && load.id == attr) {  // the game's own load of that fighter: its body
            next(cpu);
            return;
        }
        if (load.runtime && pick == nullptr) pick = &load;
    }
    if (pick == nullptr) {
        next(cpu);
        return;
    }
    const int32_t group = PackGroup(pick->id);
    if (group < 0 || !GroupOpen(group) || s.word == 0) return;
    W32(s.word, static_cast<uint32_t>(group));  // low half the group, high half the first index 0
    points::detail::CallGuest(*cpu, kTexLoadGroup, {entry, s.word});
    s.loaded.insert(pick->id);
    Once("the costume pack of " + Hex(pick->id) + " (entry attribute " + Hex(attr) + ") is loaded into group " + Hex(static_cast<uint32_t>(group)));
}

// ReleaseResources 801B9984(work) closes groups 0xD-0x24 only: the runtime's groups close first.
void ReleaseResourcesEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_KSCharSelect__ReleaseResources);
    State& s = Live();
    if (!s.groups.empty() && cpu->gpr[3] == s.work) {
        const uint32_t work = cpu->gpr[3];
        for (const int32_t group : s.groups) {
            if (GroupOpen(group)) points::detail::CallGuest(*cpu, kTexClose, {static_cast<uint32_t>(group)});
        }
        std::fprintf(stderr, "[mods] chara pages: %zu costume pack group(s) closed with the character select\n", s.groups.size());
        s.groups.clear();
        s.loaded.clear();
        s.loads.clear();
        cpu->gpr[3] = work;
    }
    if (cpu->gpr[3] == s.work) {
        s.work = 0;
        g_active.store(false, std::memory_order_release);
    }
    next(cpu);
}

// The runtime tier of TexMan::Get (mods/texman_runtime.h): the faces and name plates of the pages, or 0.
uint32_t TexManPicture(int32_t group, int32_t index, uint32_t caller) {
    if (group != kGroup || index < kFaceBase || index > kNameIndex + 1) return 0;
    if (!g_active.load(std::memory_order_acquire) || (caller >= kTexManCodeFirst && caller < kTexManCodeEnd)) return 0;
    State& s = Live();
    if (!Alive(s)) return 0;
    if (index >= kNameIndex) {
        Once("name plate lookup " + Hex(static_cast<uint32_t>(index)) + " from " + Hex(caller) + " -> " + Hex(s.nameRecord[index - kNameIndex]));
        return s.nameRecord[index - kNameIndex];
    }
    const uint32_t cell = static_cast<uint32_t>(index - kFaceBase);
    if (s.page == 0 || cell >= s.shown.size() || s.shown[cell] < 0) return 0;
    const FighterInfo* f = Find(s, static_cast<uint32_t>(s.shown[cell]));
    return f != nullptr ? FaceRecord(s, *f) : 0;
}

}  // namespace

bool LoadCostumePac(CpuContext* cpu, uint32_t work, uint32_t id, uint32_t side) {
    State& s = Live();
    if (id < 0x18 || id == 0xFFFFFFFFu) return false;
    const FighterInfo* f = Find(s, id);
    const int32_t group = PackGroup(id);
    if (f == nullptr || group < 0 || work != s.work || side > 1 || !Alive(s)) {
        Once("LoadCostumePac for id " + Hex(id) + " loads nothing (no runtime page fighter)");
        return true;
    }
    if (R32(work + kPending + 4 * side) != 0) return true;  // the side's load in flight (801BA284)
    if (s.loaded.contains(id) && GroupOpen(group)) return true;
    if (s.word == 0) {
        s.word = modram::AllocateQuiet(4, "runtime:chara-pages", "costume pack group word");
        s.path = modram::AllocateQuiet(64, "runtime:chara-pages", "costume pack path");
        if (s.word == 0 || s.path == 0) return true;
    }
    if (!GroupOpen(group)) points::detail::CallGuest(*cpu, kTexOpen, {static_cast<uint32_t>(group), 0xFF});
    s.groups.insert(group);
    // BUFF/char/char_sel_<code>.pac with the code row the game reads (the canonical x<id>, phase 6 step 2).
    const uint32_t code = points::detail::CallGuest(*cpu, kGetCharaCode, {id});
    std::string codeText;
    for (uint32_t k = 0; k < 8 && code != 0; ++k) {
        const uint8_t c = Memory::Read8(code + k);
        if (c == 0) break;
        codeText.push_back(static_cast<char>(c));
    }
    const std::string path = "BUFF/char/char_sel_" + codeText + ".pac";
    for (uint32_t k = 0; k <= path.size() && k < 64; ++k) Memory::Write8(s.path + k, k < path.size() ? static_cast<uint8_t>(path[k]) : 0);
    points::detail::CallGuest(*cpu, kSetExtTypeCallback, {kPackType, kOnCostumePacLoaded, work});
    const uint32_t handle = points::detail::CallGuest(*cpu, kFileLoad, {s.path, 1});
    W32(work + kHandle + 4 * side, handle);
    W32(work + kPending + 4 * side, 1);
    s.loads.push_back({side, id, handle, true});
    std::fprintf(stderr, "[mods] chara pages: P%u loads the costume pack of %s %s: %s into group %s (handle %s)\n", side + 1,
                 Hex(id).c_str(), f->stringId.c_str(), path.c_str(), Hex(static_cast<uint32_t>(group)).c_str(), Hex(handle).c_str());
    return true;
}

void AfterGameLoad(uint32_t work, uint32_t id, uint32_t side) {
    State& s = Live();
    if (!g_active.load(std::memory_order_acquire) || work != s.work || side > 1 || R32(work + kPending + 4 * side) == 0) return;
    // The game's load, for the callback's choice while a runtime load is in flight.
    s.loads.push_back({side, id, R32(work + kHandle + 4 * side), false});
}

void AfterUpdateGrid(uint32_t cursor) {
    State& s = Live();
    if (!g_active.load(std::memory_order_acquire) || cursor == 0 || !Memory::Contains(cursor, 0x10C)) return;
    const uint32_t work = R32(cursor + kCursorWork), side = R32(cursor + kCursorSide);
    if (work != s.work || side > 1 || !Alive(s)) return;
    if (R32(cursor + kCursorState) != kStateCostume || R32(cursor + kCursorBusy) != 0) {
        s.portraitGroup[side] = -1;
        return;
    }
    const uint32_t block = R32(work + kBlock);
    if (block == 0 || !Memory::Contains(block + kSide * side + kFighter, 4)) return;
    const uint32_t id = R32(block + kSide * side + kFighter);
    const FighterInfo* f = Find(s, id);
    const int32_t group = PackGroup(id);
    const uint32_t graph = GraphOf(work, side);
    if (f == nullptr || group < 0 || graph == 0) return;
    // The name plate (the game writes id + 0x56 at 801B74E8 when its own portrait write ran).
    const uint32_t plate = work + kNamePlates + kSpriteSize * side + kSpriteIndex;
    if (R32(graph + kGraphNameHidden) == 0 && R32(plate) == id + static_cast<uint32_t>(kGameNameBase)) W32(plate, NameIndexFor(s, *f, side));
    if (R32(work + kPending + 4 * side) != 0 || !s.loaded.contains(id) || !GroupOpen(group)) return;
    uint32_t index = R32(cursor + kCursorSelected);
    if (index > 0xFE) return;
    // The cursor's item is costume k's row; when the costume picker took the list (more or other costumes than the
    // game's, mods/costume_picker.h) it is a row of the picker's window, and the picture is that row's costume's (P219).
    const std::optional<costume_picker::RowPick> pick = costume_picker::RowPicture(work, side, id, index);
    if (pick) index = pick->picture;
    if (index > 0xFE) return;
    if (s.portraitGroup[side] == group && s.portraitIndex[side] == index && R32(graph + kGraphGroup) == static_cast<uint32_t>(group)) return;
    // The costume's picture in the pack (costume k's picture k), with the game's cross fade (as UpdateGrid
    // 801B7450-801B7548 writes it).
    W32(graph + kGraphId, id);
    W32(graph + kGraphGroup, static_cast<uint32_t>(group));
    W32(graph + kGraphIndex, index);
    W32(graph + kGraphFade, 0);
    W32(graph + kGraphFade2, 0);
    W32(graph + kGraphUpdate, kCrossFade);
    if (s.portraitGroup[side] != group) Once("the costume list of " + f->stringId + " shows group " + Hex(static_cast<uint32_t>(group)));
    if (pick) {
        std::fprintf(stderr, "[mods] chara pages: P%u portrait of %s (row %u): group %s picture %s\n", side + 1, pick->costume.c_str(),
                     R32(cursor + kCursorSelected), Hex(static_cast<uint32_t>(group)).c_str(), Hex(index).c_str());
    }
    s.portraitGroup[side] = group;
    s.portraitIndex[side] = index;
}

void Attach() {
    // Always attached (the registries are planned after the freeze); without a visible extended fighter every handler
    // runs the layer under it.
    HookHub::AttachRuntime(site::game_KSCharSelect__BuildCellList, &BuildCellListEntry, "runtime:chara-pages build");
    HookHub::AttachRuntime(site::game_KSCharSelect__StatePlaceCells, &StatePlaceCellsEntry, "runtime:chara-pages place");
    HookHub::AttachRuntime(site::game_KSCharSelectCursor__Update, &CursorUpdateEntry, "runtime:chara-pages input");
    HookHub::AttachRuntime(site::game_KSCharSelectCHGraph__SetCharacter, &SetCharacterEntry, "runtime:chara-pages portrait");
    HookHub::AttachRuntime(site::game_KSCharSelect__OnCostumePacLoaded, &OnCostumePacLoadedEntry, "runtime:chara-pages pack");
    HookHub::AttachRuntime(site::game_KSCharSelect__ReleaseResources, &ReleaseResourcesEntry, "runtime:chara-pages release");
    texman_runtime::Add(&TexManPicture, "runtime:chara-pages pictures");  // TexMan::Get 802CC200 (mods/texman_runtime.h)
}

std::string Configure() {
    State& s = Live();
    s = State{};
    g_active.store(false);
    const registry::Registry& registryCharacters = registry::Live().Of(registry::Kind::Character);
    std::string list;
    for (const registry::Entry& entry : registryCharacters.entries) {
        if (entry.Vanilla() || !entry.visible || PackGroup(entry.id) < 0) continue;
        FighterInfo info;
        info.id = entry.id;
        info.base = entry.base;
        info.stringId = entry.stringId;
        info.mod = entry.mod;
        if (const characters::Fighter* planned = characters::Live().Find(entry.id)) {
            info.name = planned->content.name;
            info.face = planned->content.facePicture;
            info.namePicture = planned->content.namePicture;
        }
        list += (list.empty() ? "" : ", ") + entry.stringId + " " + Hex(entry.id);
        s.fighters.push_back(std::move(info));
    }
    s.pages = PageCount(s.fighters.size());
    if (s.fighters.empty()) return {};
    const std::string note = "chara pages: " + std::to_string(s.fighters.size()) + " visible extended fighter(s) on " +
                             std::to_string(s.pages) + " runtime page(s) of the character select (Z): " + list;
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
    // Above the grid, right of the "Grand Battle" title (fractions of the 512 x 448 picture; the top row's faces start
    // at y 0.12).
    const float box[4] = {0.42f, 0.075f, 0.68f, 0.115f};
    for (int k = 0; k < 4; ++k) out.box[k] = box[k];
    return out;
}

}  // namespace mods::chara_pages
