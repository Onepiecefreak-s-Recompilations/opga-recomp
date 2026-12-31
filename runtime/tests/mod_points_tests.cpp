// The hook point groups of the bundled mods (runtime/src/mods/points/*.cpp, docs/mod-system-phase0.md step 9) on the
// Hook Hub and the site layer, against a fake function registry and guest call on real guest memory (MEM1): each
// group's adapter fires its points around the game's code as its header says, the actions (card.follow_up,
// gfx.clear_color, adventure.credits.skip, Hold, ReplaceFrame) do what they promise, and a ported bundled mod
// (model-outline) turned off by --disable-mod leaves its site to the game's code.
#include "model_outline.h"
#include "mods/bundled.h"
#include "mods/hook_hub.h"
#include "mods/points/adventure.h"
#include "mods/points/battle.h"
#include "mods/points/card.h"
#include "mods/points/fighter.h"
#include "mods/points/gfx.h"
#include "mods/points/guest.h"
#include "mods/points/input.h"
#include "mods/points/menu.h"
#include "mods/points/points.h"
#include "mods/points/scene.h"
#include "mods/site_adapter.h"
#include "mods/sites.h"
#include "mods/sites_backend.h"

#include "memory.h"
#include "system_bridge.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

extern "C" bool g_opgaTraceNative = false;
extern "C" void OpgaNativeHit(uint32_t, uint32_t) {}

// --- the site table: the bundled mods' 40 wrap rows and the heap watch's 2, in address order, then the 7 of the menu
// lists (phase 2 step 6) ----------------------

#define TEST_SITES(X)                                                                          \
    X(0, 0x8003EA30u, "game.CharaDamage::DamageMain", game_CharaDamage__DamageMain)                \
    X(1, 0x800543A0u, "game.HitContMan::ResolveHitResult", game_HitContMan__ResolveHitResult)      \
    X(2, 0x8006D934u, "game.PrjRoot::UpdateSceneManager", game_PrjRoot__UpdateSceneManager)        \
    X(3, 0x8007BB60u, "game.MemoryCard::UpdateFlow", game_MemoryCard__UpdateFlow)                  \
    X(4, 0x8007C488u, "game.MemoryCard::Create", game_MemoryCard__Create)                          \
    X(5, 0x80092F88u, "game.CharaParam::ChangeHp", game_CharaParam__ChangeHp)                      \
    X(6, 0x800A2C38u, "game.BattleMain::UpdateTimer", game_BattleMain__UpdateTimer)                \
    X(7, 0x800A2EBCu, "game.BattleMain::Update", game_BattleMain__Update)                          \
    X(8, 0x8015EA5Cu, "game.PauseMenuSelect::Update", game_PauseMenuSelect__Update)                \
    X(9, 0x8015F70Cu, "game.PauseMenu::BuildItemList", game_PauseMenu__BuildItemList)              \
    X(10, 0x8015FBA8u, "game.PauseMenu::Update", game_PauseMenu__Update)                           \
    X(11, 0x8016046Cu, "game.PauseMenu::UpdateItemLayout", game_PauseMenu__UpdateItemLayout)       \
    X(12, 0x8016E938u, "game.KSAutoLoad::StateFinish", game_KSAutoLoad__StateFinish)               \
    X(13, 0x8016F96Cu, "game.KSNameInput::Update", game_KSNameInput__Update)                       \
    X(14, 0x80176F10u, "game.KSAdvWorldMap::StateSelectPoint", game_KSAdvWorldMap__StateSelectPoint) \
    X(15, 0x80180EC0u, "game.KSAdvPartySel::StateSelectFighter", game_KSAdvPartySel__StateSelectFighter) \
    X(16, 0x8019D378u, "game.KSAdventureMap::Exit", game_KSAdventureMap__Exit)                     \
    X(17, 0x801A2240u, "game.KSAdventureMap::UpdateLoadNextArea", game_KSAdventureMap__UpdateLoadNextArea) \
    X(18, 0x801A4AE4u, "game.KSAdventureMap::UpdateFreeSail", game_KSAdventureMap__UpdateFreeSail) \
    X(19, 0x801A68F0u, "game.KSAdventureMap::SetBattleResult", game_KSAdventureMap__SetBattleResult) \
    X(20, 0x801B8FD4u, "game.KSCharSelectCursor::Update", game_KSCharSelectCursor__Update)         \
    X(21, 0x801C19DCu, "game.KSMenuCursor::HandleInput", game_KSMenuCursor__HandleInput)           \
    X(22, 0x801C320Cu, "game.KSMenuCursor::ListHandleInput", game_KSMenuCursor__ListHandleInput)   \
    X(23, 0x801C9CCCu, "game.KSStageSelect::StateInput", game_KSStageSelect__StateInput)           \
    X(24, 0x801CE2D4u, "game.KSTopMenu::StateCreditsScroll", game_KSTopMenu__StateCreditsScroll)   \
    X(25, 0x801CE634u, "game.KSTopMenu::StateOpenMainMenu", game_KSTopMenu__StateOpenMainMenu)     \
    X(26, 0x801CE744u, "game.KSTopMenu::StateAutoSave", game_KSTopMenu__StateAutoSave)             \
    X(27, 0x801CEC28u, "game.KSTopMenu::DispatchMode", game_KSTopMenu__DispatchMode)               \
    X(28, 0x801CF608u, "game.KSTopMenu::Create", game_KSTopMenu__Create)                           \
    X(29, 0x801D5D10u, "game.ConfirmMessage::Draw", game_ConfirmMessage__Draw)                     \
    X(30, 0x801D62C0u, "game.ConfirmMessage::Update", game_ConfirmMessage__Update)                 \
    X(31, 0x801DA1ECu, "game.ArenaWindow::Update", game_ArenaWindow__Update)                       \
    X(32, 0x801DB1F8u, "game.Treasure::Update", game_Treasure__Update)                             \
    X(33, 0x801DD12Cu, "game.TreasureScrollMenu::Update", game_TreasureScrollMenu__Update)         \
    X(34, 0x801DF088u, "game.TreasureGallery::Update", game_TreasureGallery__Update)               \
    X(35, 0x801EB908u, "game.Card::Update", game_Card__Update)                                     \
    X(36, 0x801ED520u, "game.TreasureCharData::Update", game_TreasureCharData__Update)             \
    X(37, 0x801EF530u, "game.TreasureCharMenu::Update", game_TreasureCharMenu__Update)             \
    X(38, 0x802BBEE4u, "game.Mem::AllocHandleFromHeap", game_Mem__AllocHandleFromHeap)             \
    X(39, 0x802BC2C4u, "game.Mem::AllocFromHeap", game_Mem__AllocFromHeap)                         \
    X(40, 0x802CC200u, "game.TexMan::Get", game_TexMan__Get)                                       \
    X(41, 0x802E13F8u, "game.GcOutline::Draw", game_GcOutline__Draw) \
    X(42, 0x801B0234u, "game.KSBattleMenu::RefreshGameStates", game_KSBattleMenu__RefreshGameStates) \
    X(43, 0x801B03BCu, "game.KSBattleMenu::Resume", game_KSBattleMenu__Resume) \
    X(44, 0x801B04B4u, "game.KSBattleMenu::Init", game_KSBattleMenu__Init) \
    X(45, 0x801B171Cu, "game.KSBattleMenu::ShowHelpText", game_KSBattleMenu__ShowHelpText) \
    X(46, 0x801CCD48u, "game.KSTopMenu::SetupMainMenuItems", game_KSTopMenu__SetupMainMenuItems) \
    X(47, 0x801D37B4u, "game.KSTopMenu::StateBuildMainMenu", game_KSTopMenu__StateBuildMainMenu) \
    X(48, 0x801D38F8u, "game.KSTopMenu::StateSlideInMainMenu", game_KSTopMenu__StateSlideInMainMenu)

constexpr size_t kSiteCount = 49;

namespace mods::detail {
SiteEntry opga_site_slots[kSiteCount] = {};
}

namespace mods::site {
#define TEST_SITE_OBJECT(index, address, name, identifier)                                                         \
    extern const ::mods::Site identifier{address, index, name, #identifier, ::mods::SiteKind::Wrap,                 \
                                         ::mods::SiteThread::Game, false, true, "hub", "mods/points/test.cpp", "raw", \
                                         nullptr, &::mods::detail::WrapEntry<index>};
TEST_SITES(TEST_SITE_OBJECT)
#undef TEST_SITE_OBJECT
}  // namespace mods::site

namespace {

#define TEST_SITE_POINTER(index, address, name, identifier) &::mods::site::identifier,
const mods::Site* const kSites[kSiteCount] = {TEST_SITES(TEST_SITE_POINTER)};
#undef TEST_SITE_POINTER
const mods::SiteTable kTable{1, kSites, kSiteCount, mods::detail::opga_site_slots, "0123456789abcdef"};

int g_failures = 0;
void Check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

std::vector<std::string> g_log;
std::string Joined() {
    std::string text;
    for (const auto& line : g_log) text += (text.empty() ? "" : " | ") + line;
    return text;
}
bool Logged(const std::string& line) {
    for (const auto& entry : g_log) {
        if (entry == line) return true;
    }
    return false;
}
std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "%08X", value);
    return text;
}

// --- the game's code: each body logs its address and runs the hook the test set for it ----------------------------

std::map<uint32_t, std::function<void(CpuContext*)>> g_bodyHooks;

void OnBody(uint32_t address, CpuContext* cpu) {
    g_log.push_back("body " + Hex(address));
    const auto hook = g_bodyHooks.find(address);
    if (hook != g_bodyHooks.end()) hook->second(cpu);
}
template <size_t I>
void BodyAt(CpuContext* cpu) {
    OnBody(kSites[I]->address, cpu);
}
template <size_t... I>
constexpr std::array<mods::SiteEntry, sizeof...(I)> MakeBodies(std::index_sequence<I...>) {
    return {&BodyAt<I>...};
}
const std::array<mods::SiteEntry, kSiteCount> kBodies = MakeBodies(std::make_index_sequence<kSiteCount>{});

// --- the function registry -----------------------------------------------------------------------------------------

struct Registration {
    uint32_t address;
    mods::SiteEntry invoker;
};
std::vector<Registration> g_registered;

// Runs the entry the site layer registered for an address, as the function registry would.
bool Call(uint32_t address, CpuContext& cpu) {
    for (const auto& registration : g_registered) {
        if (registration.address == address) {
            registration.invoker(&cpu);
            return true;
        }
    }
    return false;
}

// --- guest memory (big-endian bytes) and guest calls -----------------------------------------------------------------

// Guest memory: MEM1 (cached), 24 MiB, zeroed by every Boot.
constexpr uint32_t kMem1 = 0x80000000u, kMem1Size = 0x01800000u;
void InitMemory() {
    Memory::Config config;
    config.regions.push_back({"mem1", kMem1, kMem1Size});
    Memory::Init(config);
}
void ClearMemory() {
    for (uint32_t a = kMem1; a < kMem1 + kMem1Size; a += 4) Memory::Write32(a, 0);
}
std::map<uint32_t, uint32_t> g_guestResults;  // what a guest call to an address without a site returns

void SetFloat(uint32_t address, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    Memory::Write32(address, bits);
}
float GetFloat(uint32_t address) {
    const uint32_t bits = Memory::Read32(address);
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}

CpuContext NewCpu() {
    CpuContext cpu{};
    cpu.gpr[1] = 0x80F00000u;
    return cpu;
}

}  // namespace

// What memory.cpp needs besides guest memory (as runtime/tests/memory_access_tests.cpp).
void SystemBridge::DumpCpuState(const CpuContext*) {}
void ShowRuntimeFatalPopup(std::string_view, std::string_view) noexcept { std::abort(); }
extern "C" void GX_HLE_FIFO_WriteFloat(float) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write32(uint32_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write16(uint16_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write8(uint8_t) { std::abort(); }

uint32_t mods::points::detail::CallGuest(const CpuContext& caller, uint32_t address, std::initializer_list<uint32_t> args) {
    std::string line = "guest " + Hex(address) + "(";
    for (const uint32_t arg : args) line += (line.back() == '(' ? "" : ",") + Hex(arg);
    g_log.push_back(line + ")");
    CpuContext cpu = caller;
    cpu.gpr[1] = caller.gpr[1] - 0x400u;
    uint32_t r = 3;
    for (const uint32_t arg : args) cpu.gpr[r++] = arg;
    if (Call(address, cpu)) return cpu.gpr[3];
    const auto result = g_guestResults.find(address);
    return result == g_guestResults.end() ? 0 : result->second;
}

const mods::detail::SiteRegistryBackend& mods::detail::DefaultRegistryBackend() {
    static const SiteRegistryBackend backend{
        [](uint32_t address, const char*, void*, SiteEntry invoker, bool) { g_registered.push_back({address, invoker}); },
        [] {
            std::vector<uint32_t> addresses;
            for (const auto& registration : g_registered) addresses.push_back(registration.address);
            return addresses;
        },
        [](uint32_t address) -> SiteEntry {
            for (size_t i = 0; i < kSiteCount; ++i) {
                if (kSites[i]->address == address) return kBodies[i];
            }
            return nullptr;
        },
        [] { return false; },
        [](const std::string& message) { throw std::runtime_error(message); },
    };
    return backend;
}

namespace {

namespace points = mods::points;
namespace HookHub = mods::HookHub;
using mods::OwnerId;

// A fresh hub and site layer, every group bound, `subscribe` as the owner "test" of the bundled tier, the bundled mods
// of this executable (model-outline) unless `disabled`, then both freezes.
void Boot(const std::function<void(OwnerId)>& subscribe, const std::vector<std::string>& disabled = {"model-outline"}) {
    mods::detail::ResetSitesForTesting();
    mods::detail::ResetHookHubForTesting();
    mods::detail::ResetBundledModsForTesting();
    for (auto& slot : mods::detail::opga_site_slots) slot = nullptr;
    g_registered.clear();
    g_log.clear();
    ClearMemory();
    g_bodyHooks.clear();
    g_guestResults.clear();
    mods::Sites::RegisterTable(&kTable);
    points::BindAll();
    const OwnerId owner = HookHub::RegisterOwner("test", mods::Tier::Bundled);
    if (subscribe) subscribe(owner);
    mods::bundled::Subscribe(disabled);
    HookHub::Freeze();
    mods::Sites::Freeze();
}

// ------------------------------------------------------------------------------------------------------------ scene

void Scene() {
    std::vector<uint32_t> seen;
    Boot([&](OwnerId owner) {
        points::scene::result.Subscribe(owner, [&](points::scene::Result& end) {
            seen.push_back(end.branch);
            if (end.branch == 0x40 && end.result == 0) end.result = 3;
        }, nullptr);
        points::scene::change.Subscribe(owner, [&](points::scene::Result& end) { seen.push_back(100 + end.result); });
    });
    g_bodyHooks[0x8006D934u] = [](CpuContext* cpu) { g_log.push_back("router r5=" + std::to_string(cpu->gpr[5])); };
    Memory::Write8(0x81000000u + 0xA, 0x40);
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 0x80400000u;
    cpu.gpr[4] = 0x81000000u;
    cpu.gpr[5] = 0;
    Check(Call(0x8006D934u, cpu), "scene: 8006D934 registered");
    Check(Logged("router r5=3"), "scene.result: a before half changes the result the router sees");
    Check(seen.size() == 2 && seen[0] == 0x40 && seen[1] == 103, "scene.result then scene.change, with the branch byte");
    cpu.gpr[4] = 0;  // no child: branch 0
    cpu.gpr[5] = 0;
    g_log.clear();
    Call(0x8006D934u, cpu);
    Check(Logged("router r5=0"), "scene.result: no child, no branch, the result stays");
}

// ------------------------------------------------------------------------------------------------------------- card

void Card() {
    std::vector<std::string> order;
    std::vector<std::pair<uint32_t, bool>> starts;
    Boot([&](OwnerId owner) {
        points::card::taskStart.Subscribe(owner, [&](points::card::TaskStart& start) {
            starts.push_back({start.mode, start.followUp});
            order.push_back("start task " + Hex(start.task));
        });
        points::card::taskUpdate.Subscribe(owner, [&](points::card::TaskUpdate&) { order.push_back("before 1"); },
                                           [&](points::card::TaskUpdate&) { order.push_back("after 1"); }, 1);
        points::card::taskUpdate.Subscribe(owner, [&](points::card::TaskUpdate& update) {
            order.push_back("before 0 work " + Hex(update.work));
        }, [&](points::card::TaskUpdate&) { order.push_back("after 0"); }, 0);
        points::card::window.Subscribe(owner, [&](points::card::Window& w) { order.push_back("hide " + Hex(w.window)); },
                                       [&](points::card::Window&) { order.push_back("draw over"); });
    });
    const uint32_t kTask = 0x81230000u;
    g_bodyHooks[0x8007C488u] = [&](CpuContext* cpu) { cpu->gpr[3] = kTask; };
    g_bodyHooks[0x8007BB60u] = [&](CpuContext*) { order.push_back("flow"); };
    g_bodyHooks[0x801D5D10u] = [&](CpuContext*) { order.push_back("window"); };

    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 2;
    Call(0x8007C488u, cpu);
    Check(starts.size() == 1 && starts[0].first == 2 && !starts[0].second, "card.task.start: mode 2, not a follow-up");
    Check(!order.empty() && order.back() == "start task " + Hex(kTask), "card.task.start: after Create, with its task");

    order.clear();
    cpu.gpr[3] = 0x81300000u;
    Call(0x8007BB60u, cpu);
    Check(order == std::vector<std::string>{"before 0 work 81300000", "before 1", "flow", "after 1", "after 0"},
          "card.task.update: before halves by priority, the flow once, after halves in reverse");

    order.clear();
    cpu.gpr[3] = 0x81400000u;
    Call(0x801D5D10u, cpu);
    Check(order == std::vector<std::string>{"hide 81400000", "window", "draw over"}, "card.window: around the draw");

    // card.follow_up: the boot load's finish state 8016E938 starts the task one frame after the first one is gone.
    const uint32_t kWork = 0x81500000u, kRecord = 0x81600000u;
    Memory::Write32(0x803F85F0u, kRecord);
    Memory::Write32(kRecord, 0x2218);
    Memory::Write32(kWork + 8, 0);
    Memory::Write32(kWork + 4, 7);
    Memory::Write32(kWork + 0xC, 0x8016E938u);
    points::card::FollowUp(3, "test");
    Check(points::card::FollowUpPending(), "card.follow_up: pending");
    g_log.clear();
    starts.clear();
    cpu.gpr[3] = kWork;
    Call(0x8016E938u, cpu);
    Check(Logged("body 8016E938") && !Logged("guest 8007C488(00000003)"), "card.follow_up: the first frame runs as usual");
    g_log.clear();
    Call(0x8016E938u, cpu);
    Check(Logged("guest 8007C488(00000003)") && !Logged("body 8016E938"),
          "card.follow_up: the second frame starts the task instead of the finish state");
    Check(starts.size() == 1 && starts[0].first == 3 && starts[0].second, "card.follow_up: card.task.start says follow-up");
    Check(Memory::Read32(kWork + 8) == kTask && Memory::Read32(kWork + 4) == 0 &&
          Memory::Read32(kWork + 0xC) == 0x8016E984u, "card.follow_up: the scene waits for the new task");
    Check(!points::card::FollowUpPending(), "card.follow_up: done");
    g_log.clear();
    Call(0x8016E938u, cpu);
    Check(Logged("body 8016E938"), "card.follow_up: nothing pending, the finish state runs");

    // An invalid record: no task, the finish state runs.
    Memory::Write32(kRecord, 0);
    Memory::Write32(kWork + 8, 0);
    points::card::FollowUp(3, "test");
    Call(0x8016E938u, cpu);
    g_log.clear();
    Call(0x8016E938u, cpu);
    Check(Logged("body 8016E938") && !Logged("guest 8007C488(00000003)"), "card.follow_up: no save on an invalid record");
    points::card::FollowUp(3, "test");
    points::card::CancelFollowUp();
    Check(!points::card::FollowUpPending(), "card.follow_up: cancelled");
}

// ------------------------------------------------------------------------------------------------------------- menu

void Menu() {
    std::vector<std::string> seen;
    Boot([&](OwnerId owner) {
        points::menu::topMode.Subscribe(owner, [](points::menu::TopMenuCreate&, uint32_t mode) { return mode == 6 ? 4u : mode; });
        points::menu::topAutoSave.Subscribe(owner, [](points::menu::TopMenu&, bool) { return true; });
        points::menu::topAutoSaveTest.Subscribe(owner, [&](points::menu::TopMenu&) { seen.push_back("test before"); },
                                                [&](points::menu::TopMenu&) { seen.push_back("test after"); });
        points::menu::texture.Provide(owner, points::menu::TextureKey(0xB, 0x100),
                                      [](points::menu::Texture&, const points::menu::TexturePoint::Vanilla&) { return 0x81700000u; });
        points::menu::texture.Provide(owner, points::menu::TextureKey(0xB, 0x101),
                                      [](points::menu::Texture& lookup, const points::menu::TexturePoint::Vanilla& vanilla) {
                                          return vanilla(lookup) + 1;
                                      });
        points::menu::pause.Subscribe(owner, [](points::menu::Pause&, points::menu::PauseList::Edit& edit) {
            if (edit.Items().size() < 8) edit.Add("test.item", 8);
        });
        points::menu::pauseInput.Subscribe(owner, [&](points::menu::PauseTask& task) { seen.push_back("input " + Hex(task.task)); });
        points::menu::pauseSelector.Subscribe(owner, [&](points::menu::PauseTask&) { seen.push_back("selector before"); },
                                              [&](points::menu::PauseTask&) { seen.push_back("selector after"); });
        points::menu::update.Subscribe(owner, [&](points::menu::Update& update) {
            seen.push_back("update " + std::to_string(static_cast<int>(update.screen)) + " " + Hex(update.work));
        });
    });
    g_bodyHooks[0x801CF608u] = [&](CpuContext* cpu) { seen.push_back("create mode " + std::to_string(cpu->gpr[4])); };
    g_bodyHooks[0x802CC200u] = [](CpuContext* cpu) { cpu->gpr[3] = 0x81800000u; };
    g_bodyHooks[0x801CE744u] = [&](CpuContext*) { seen.push_back("test"); };
    g_bodyHooks[0x801C19DCu] = [&](CpuContext*) { seen.push_back("menu cursor"); };
    g_bodyHooks[0x801C320Cu] = [&](CpuContext*) { seen.push_back("second list"); };
    g_bodyHooks[0x8015EA5Cu] = [&](CpuContext*) { seen.push_back("selector"); };

    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 2;
    cpu.gpr[4] = 6;
    Call(0x801CF608u, cpu);
    Check(!seen.empty() && seen.back() == "create mode 4", "menu.top.mode: the filtered mode reaches KSTopMenu::Create");

    // menu.top.auto_save: only when the main menu opens after the credits.
    const uint32_t kTop = 0x80900000u;
    Memory::Write32(kTop + 0x50E8, 6);
    Memory::Write32(kTop + 0x10, 1);
    Memory::Write32(kTop + 0x5318, 0x801CE634u);
    cpu.gpr[3] = kTop;
    Call(0x801CEC28u, cpu);
    Check(Memory::Read32(kTop + 0x5318) == 0x801CE744u && (Memory::Read32(kTop + 0x1AB8) & 1) == 1,
          "menu.top.auto_save: true runs the game's auto-save test after the credits");
    Memory::Write32(kTop + 0x10, 0);
    Memory::Write32(kTop + 0x5318, 0x801CE634u);
    Memory::Write32(kTop + 0x1AB8, 0);
    Call(0x801CEC28u, cpu);
    Check(Memory::Read32(kTop + 0x5318) == 0x801CE634u && Memory::Read32(kTop + 0x1AB8) == 0,
          "menu.top.auto_save: not asked outside the way back from the credits");
    seen.clear();
    Call(0x801CE744u, cpu);
    Check(seen == std::vector<std::string>{"test before", "test", "test after"}, "menu.top.auto_save_test: around the test");

    // menu.texture
    cpu.gpr[3] = 0xB;
    cpu.gpr[4] = 0x100;
    g_log.clear();
    Call(0x802CC200u, cpu);
    Check(cpu.gpr[3] == 0x81700000u && !Logged("body 802CC200"), "menu.texture: a provided key answers without the lookup");
    cpu.gpr[3] = 0xB;
    cpu.gpr[4] = 0x101;
    Call(0x802CC200u, cpu);
    Check(cpu.gpr[3] == 0x81800001u, "menu.texture: vanilla() runs the lookup");
    cpu.gpr[3] = 0xB;
    cpu.gpr[4] = 0x200;
    g_log.clear();
    Call(0x802CC200u, cpu);
    Check(cpu.gpr[3] == 0x81800000u && Logged("body 802CC200"), "menu.texture: another key is the game's lookup");

    // menu.pause: three items; the test adds type 8, the adapter writes four and lays five rows out.
    const uint32_t kPause = 0x80A00000u, kR2 = 0x80400FC0u;
    Memory::Write16(kPause + 8, 3);
    for (uint32_t i = 0; i < 3; ++i) Memory::Write32(kPause + 0x310 + 4 * i, i);
    SetFloat(kR2 - 0x5278, 0.01f);
    SetFloat(0x80311874u, 0.07f);
    SetFloat(kR2 - 0x527C, 0.5f);
    SetFloat(kR2 - 0x5268, 0.3f);
    SetFloat(kR2 - 0x5264, 0.05f);
    cpu.gpr[3] = kPause;
    Call(0x8015F70Cu, cpu);
    Check(Memory::Read16(kPause + 8) == 4 && Memory::Read32(kPause + 0x310 + 12) == 8, "menu.pause: the added item");
    const float step = 0.01f + 0.07f, span = 0.5f * (step * 5.0f);
    Check(GetFloat(kPause + 0xC) == 0.3f && GetFloat(kPause + 0x10) == -span - 0.05f, "menu.pause: row 0 laid out, lifted");
    Check(GetFloat(kPause + 0xC + 8 * 5 + 4) == static_cast<float>(std::fma(static_cast<double>(step), 5.0, -static_cast<double>(span))),
          "menu.pause: row count + 1 laid out");
    Memory::Write16(kPause + 8, 8);
    for (uint32_t i = 0; i < 8; ++i) Memory::Write32(kPause + 0x310 + 4 * i, i);
    SetFloat(kPause + 0x10, 9.0f);
    Call(0x8015F70Cu, cpu);
    Check(Memory::Read16(kPause + 8) == 8 && GetFloat(kPause + 0x10) == 9.0f, "menu.pause: a full list is left alone");

    seen.clear();
    cpu.gpr[3] = 0x81B00000u;
    Call(0x8015FBA8u, cpu);
    Check(!seen.empty() && seen[0] == "input 81B00000", "menu.pause.input: before the update");
    seen.clear();
    Call(0x8015EA5Cu, cpu);
    Check(seen == std::vector<std::string>{"selector before", "selector", "selector after"}, "menu.pause.selector: around");

    // menu.update: after KSMenuCursor::HandleInput, before the other screens.
    seen.clear();
    cpu.gpr[3] = 0x81C00000u;
    Call(0x801C19DCu, cpu);
    Check(seen == std::vector<std::string>{"menu cursor", "update 0 81C00000"}, "menu.update: after HandleInput");
    seen.clear();
    Call(0x801C320Cu, cpu);
    Check(seen == std::vector<std::string>{"update 1 81C00000", "second list"}, "menu.update: before the second list");
    const uint32_t screens[] = {0x801B8FD4u, 0x801C9CCCu, 0x80180EC0u, 0x8016046Cu, 0x80176F10u, 0x8016F96Cu,
                                0x801DB1F8u, 0x801ED520u, 0x801EF530u, 0x801DD12Cu, 0x801DF088u, 0x801EB908u,
                                0x801DA1ECu, 0x801D62C0u};
    seen.clear();
    for (const uint32_t address : screens) Call(address, cpu);
    Check(seen.size() == std::size(screens), "menu.update: one event per screen function");
}

// ------------------------------------------------------------------------------- menu.top, menu.grand_battle (step 6)

constexpr uint32_t kNoDraw = 0x2000000u;

// The game's copy of the record: ids 0 .. count - 1 in order, the given states (+8), each label sprite's flags 9.
void FillSlots(uint32_t items, uint32_t labels, const std::vector<uint32_t>& states) {
    for (uint32_t k = 0; k < states.size(); ++k) {
        Memory::Write32(items + 0x2C * k, k);
        Memory::Write32(items + 0x2C * k + 8, states[k]);
        Memory::Write32(labels + 0xB4 * k, 9);
    }
}
std::vector<uint32_t> Words(uint32_t base, uint32_t stride, uint32_t count) {
    std::vector<uint32_t> words;
    for (uint32_t k = 0; k < count; ++k) words.push_back(Memory::Read32(base + stride * k));
    return words;
}
std::vector<bool> Hidden(uint32_t labels, uint32_t count) {
    std::vector<bool> hidden;
    for (uint32_t k = 0; k < count; ++k) hidden.push_back((Memory::Read32(labels + 0xB4 * k) & kNoDraw) != 0);
    return hidden;
}
void LoadLabels(uint32_t labels, uint32_t count) {
    for (uint32_t k = 0; k < count; ++k) {
        Memory::Write32(labels + 0xB4 * k + 8, 2);
        Memory::Write32(labels + 0xB4 * k + 0x24, 0x81F00000u + k);
    }
}

void MenuLists() {
    bool hideAll = false;
    Boot([&](OwnerId owner) {
        points::menu::top.Subscribe(owner, [&](points::menu::TopMenu&, points::menu::TopList::Edit& edit) {
            if (hideAll) {
                for (const char* id : {"top.grand_adventure", "top.grand_battle", "top.treasure", "top.card_collection",
                                       "top.options"}) {
                    edit.Remove(id);
                }
                return;
            }
            edit.Remove("top.card_collection");
        });
        points::menu::grandBattle.Subscribe(owner, [](points::menu::BattleMenu&, points::menu::GrandBattleList::Edit& edit) {
            edit.Remove("grand_battle.training");
        });
    });
    const uint32_t kTop = 0x80900000u, kItems = kTop + 0x4940, kLabels = kTop + 0x1C20;
    // The game's SetupMainMenuItems: the record's pairs into the items (Card Collection locked), the label models.
    g_bodyHooks[0x801CCD48u] = [&](CpuContext*) { FillSlots(kItems, kLabels, {1, 1, 1, 2, 1}); };
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = kTop;
    g_log.clear();
    Call(0x801CCD48u, cpu);
    Check(Words(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 2, 4, 3}, "menu.top: Card Collection moves to the last slot");
    Check(Words(kItems + 8, 0x2C, 5) == std::vector<uint32_t>{1, 1, 1, 1, 0},
          "menu.top: shown entries keep their state, the hidden one gets 0");
    Check(Hidden(kLabels, 5) == std::vector<bool>{false, false, false, false, true}, "menu.top: the last label is not drawn");
    Check(!Logged("guest 801C3178(80904F68)"), "menu.top: no texture refresh before the pac is loaded");

    // RefreshAfterCardLoad with the scene up: the same arrangement again, no texture refresh.
    Memory::Write32(kTop + 4, 1);
    LoadLabels(kLabels, 5);
    g_log.clear();
    Call(0x801CCD48u, cpu);
    Check(Words(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 2, 4, 3} && !Logged("guest 801C3178(80904F68)"),
          "menu.top: the same slots after a card load, the labels kept");
    // A scene whose slots held the game's order: the labels follow the new ids.
    for (uint32_t k = 0; k < 5; ++k) Memory::Write32(kItems + 0x2C * k, k);
    g_log.clear();
    Call(0x801CCD48u, cpu);
    Check(Logged("guest 801C3178(80904F68)"), "menu.top: ListRefreshItemTextures when a loaded slot changed its id");

    // StateBuildMainMenu: the help line exists; the table's word 0 = id + 1 per slot, the shown line set again.
    for (uint32_t k = 0; k < 5; ++k) Memory::Write32(kTop + 0x4B98 + 0x14 * k, k + 1);
    Memory::Write32(kTop + 0x4B94, 3);
    Memory::Write32(kTop + 0x4EB8, 0x81E00000u);
    g_log.clear();
    Call(0x801D37B4u, cpu);
    Check(Words(kTop + 0x4B98, 0x14, 5) == std::vector<uint32_t>{1, 2, 3, 5, 4}, "menu.top: help table words id + 1");
    Check(Logged("guest 801C4C90(80904B94,00000003)"), "menu.top: HelpSetText of the shown entry");
    g_log.clear();
    Call(0x801D37B4u, cpu);
    Check(!Logged("guest 801C4C90(80904B94,00000003)"), "menu.top: the table is right, no second HelpSetText");
    Memory::Write32(kTop + 0x4EB8, 0);
    for (uint32_t k = 0; k < 5; ++k) Memory::Write32(kTop + 0x4B98 + 0x14 * k, k + 1);
    Call(0x801D37B4u, cpu);
    Check(Memory::Read32(kTop + 0x4B98 + 0x14 * 3) == 4, "menu.top: no help line yet, the table is left alone");

    // StateSlideInMainMenu: "cursor on Grand Battle" stays while slot 1 holds id 1.
    Memory::Write32(kTop + 0x20, 1);
    Call(0x801D38F8u, cpu);
    Check(Memory::Read32(kTop + 0x20) == 1, "menu.top: +0x20 kept, Grand Battle is in slot 1");
    Memory::Write32(kItems + 0x2C, 2);
    Call(0x801D38F8u, cpu);
    Check(Memory::Read32(kTop + 0x20) == 0, "menu.top: +0x20 cleared, slot 1 holds another entry");

    // A subscriber that hides every entry: the game's list stays.
    hideAll = true;
    Memory::Write32(kTop + 4, 0);
    Call(0x801CCD48u, cpu);
    Check(Words(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 2, 3, 4} &&
              Words(kItems + 8, 0x2C, 5) == std::vector<uint32_t>{1, 1, 1, 2, 1} &&
              Hidden(kLabels, 5) == std::vector<bool>(5, false),
          "menu.top: hiding every entry keeps the game's list");
    bool noted = false;
    for (const std::string& line : HookHub::Report()) noted = noted || line.find("every entry would be hidden") != std::string::npos;
    Check(noted, "menu.top: hiding every entry is reported");
    // Slots that are not each entry once (a save edited by hand): left alone.
    hideAll = false;
    g_bodyHooks[0x801CCD48u] = [&](CpuContext*) {
        FillSlots(kItems, kLabels, {1, 1, 1, 1, 1});
        Memory::Write32(kItems + 0x2C * 4, 7);
    };
    Call(0x801CCD48u, cpu);
    Check(Words(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 2, 3, 7}, "menu.top: a list with an unknown id is left alone");

    // KSBattleMenu::Init returns the task; work = task +0x14.
    const uint32_t kTask = 0x80B00000u, kWork = 0x80B10000u, kBItems = kWork + 0xEA4, kBLabels = kWork + 0x28FC;
    g_bodyHooks[0x801B04B4u] = [&](CpuContext* c) {
        Memory::Write32(kTask + 0x14, kWork);
        FillSlots(kBItems, kBLabels, {1, 1, 1, 1, 1, 2});
        c->gpr[3] = kTask;
    };
    cpu.gpr[3] = 0;
    Call(0x801B04B4u, cpu);
    Check(cpu.gpr[3] == kTask, "menu.grand_battle: Init still returns its task");
    Check(Words(kBItems, 0x2C, 6) == std::vector<uint32_t>{0, 1, 2, 4, 5, 3} &&
              Words(kBItems + 8, 0x2C, 6) == std::vector<uint32_t>{1, 1, 1, 1, 2, 0},
          "menu.grand_battle: Training last with state 0, Special Game keeps its lock");
    Check(Hidden(kBLabels, 6) == std::vector<bool>{false, false, false, false, false, true},
          "menu.grand_battle: the last label is not drawn");

    // Resume: SetupSprites resets the label flags; the hidden slot's flag comes back.
    g_bodyHooks[0x801B03BCu] = [&](CpuContext*) {
        for (uint32_t k = 0; k < 6; ++k) Memory::Write32(kBLabels + 0xB4 * k, 1);
    };
    cpu.gpr[3] = kTask;
    Call(0x801B03BCu, cpu);
    Check(Hidden(kBLabels, 6) == std::vector<bool>{false, false, false, false, false, true} &&
              Memory::Read32(kBLabels) == 1,
          "menu.grand_battle: Resume, the flag again on the hidden slot only");

    // ShowHelpText: entries 0-5 of the table get id + 1, the line set again.
    for (uint32_t k = 0; k < 14; ++k) Memory::Write32(kWork + 0x87C + 0x14 * k, k + 1);
    Memory::Write32(kWork + 0xB9C, 0x81D00000u);
    cpu.gpr[3] = kWork;
    g_log.clear();
    Call(0x801B171Cu, cpu);
    Check(Words(kWork + 0x87C, 0x14, 7) == std::vector<uint32_t>{1, 2, 3, 5, 6, 4, 7},
          "menu.grand_battle: help words id + 1 for the six rows, the special games untouched");
    Check(Logged("guest 8019A670(81D00000," + Hex(kWork + 0x87C) + ")"), "menu.grand_battle: ScrollTelop::SetText again");

    // RefreshGameStates: the same arrangement, no texture; from the game's order, the changed loaded labels.
    g_bodyHooks[0x801B0234u] = [&](CpuContext*) {
        for (uint32_t k = 0; k < 6; ++k) Memory::Write32(kBItems + 0x2C * k, k);
    };
    LoadLabels(kBLabels, 6);
    cpu.gpr[3] = kTask;
    g_log.clear();
    Call(0x801B0234u, cpu);
    Check(Words(kBItems, 0x2C, 6) == std::vector<uint32_t>{0, 1, 2, 4, 5, 3} &&
              !Logged("guest 801C515C(" + Hex(kBLabels + 0xB4 * 3) + ",00000002,0000005C,00000001)"),
          "menu.grand_battle: RefreshGameStates, the same slots, no texture");
    for (uint32_t k = 0; k < 6; ++k) Memory::Write32(kBItems + 0x2C * k, k);
    g_log.clear();
    Call(0x801B0234u, cpu);
    Check(Logged("guest 801C515C(" + Hex(kBLabels + 0xB4 * 3) + ",00000002,0000005C,00000001)") &&
              Logged("guest 801C515C(" + Hex(kBLabels + 0xB4 * 5) + ",00000002,0000005B,00000001)") &&
              !Logged("guest 801C515C(" + Hex(kBLabels) + ",00000002,00000058,00000001)"),
          "menu.grand_battle: label textures 0x58 + id on the slots whose id changed");
}

// -------------------------------------------------------------------------------------------------------- adventure

void Adventure() {
    std::vector<std::string> seen;
    bool hold = false, replace = false, skip = false;
    Boot([&](OwnerId owner) {
        points::adventure::mapIdle.Subscribe(owner, [&](points::adventure::MapIdle& idle) {
            seen.push_back("idle " + std::to_string(static_cast<int>(idle.reason)));
            if (hold) idle.Hold();
        });
        points::menu::update.Subscribe(owner, [&](points::menu::Update& update) {
            seen.push_back("update " + std::to_string(static_cast<int>(update.screen)));
            if (replace && update.screen == points::menu::Screen::SeaMap) update.ReplaceFrame();
        });
        points::adventure::mapAreaEntered.Subscribe(owner, [&](points::adventure::Map&) { seen.push_back("area"); });
        points::adventure::mapExit.Subscribe(owner, [&](points::adventure::Map&) { seen.push_back("exit"); });
        points::adventure::creditsScroll.Subscribe(owner, [&](points::adventure::CreditsScroll& scroll) {
            seen.push_back("scroll " + std::to_string(scroll.frame));
            if (skip) scroll.Skip();
        });
        points::adventure::creditsScrollEnd.Subscribe(owner, [&](points::adventure::Credits&) { seen.push_back("scroll end"); });
        points::adventure::creditsEnd.Subscribe(owner, [&](points::adventure::Credits&) { seen.push_back("credits end"); });
    });
    g_bodyHooks[0x801A4AE4u] = [&](CpuContext*) { seen.push_back("free sail"); };
    const uint32_t kMap = 0x81D00000u;
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = kMap;

    Call(0x801A4AE4u, cpu);
    Check(seen == std::vector<std::string>{"idle 0", "update 6", "free sail"}, "adventure.map.idle, then menu.update, then the map");
    seen.clear();
    Call(0x801A68F0u, cpu);  // back from a battle
    Call(0x801A2240u, cpu);  // an area load in the same frame keeps the battle
    Call(0x801A4AE4u, cpu);
    Call(0x801A4AE4u, cpu);
    Check(seen == std::vector<std::string>{"area", "idle 1", "update 6", "free sail", "idle 0", "update 6", "free sail"},
          "adventure.map.idle: reason battle once, then none");
    seen.clear();
    Call(0x801A2240u, cpu);
    Call(0x801A4AE4u, cpu);
    Check(!seen.empty() && seen[1] == "idle 2", "adventure.map.idle: reason area");
    Call(0x801A68F0u, cpu);
    seen.clear();
    Call(0x8019D378u, cpu);
    Call(0x801A4AE4u, cpu);
    Check(seen.size() >= 2 && seen[0] == "exit" && seen[1] == "idle 0", "adventure.map.exit clears the reason");
    hold = true;
    seen.clear();
    Call(0x801A4AE4u, cpu);
    Check(seen == std::vector<std::string>{"idle 0"}, "adventure.map.idle: Hold() skips menu.update and the map");
    hold = false;
    replace = true;
    seen.clear();
    Call(0x801A4AE4u, cpu);
    Check(seen == std::vector<std::string>{"idle 0", "update 6"}, "menu.update: ReplaceFrame() skips the sea map's idle state");
    replace = false;

    // credits
    const uint32_t kTop = 0x80E00000u;
    cpu.gpr[3] = kTop;
    Memory::Write32(kTop + 0x5318, 0x801CE2D4u);
    g_bodyHooks[0x801CE634u] = [](CpuContext* c) { Memory::Write32(c->gpr[3] + 0x5318, 0x801CE744u); };
    seen.clear();
    Call(0x801CE634u, cpu);
    Check(seen.empty(), "adventure.credits.end: not without a staff roll");
    g_bodyHooks[0x801CE2D4u] = [](CpuContext* c) {
        const uint32_t frame = Memory::Read32(c->gpr[3] + 0x30);
        if (frame >= 0x2A30u) Memory::Write32(c->gpr[3] + 0x5318, 0x801CE204u);
        Memory::Write32(c->gpr[3] + 0x30, frame + 1);
    };
    Memory::Write32(kTop + 0x30, 0);
    seen.clear();
    Call(0x801CE2D4u, cpu);
    skip = true;
    Call(0x801CE2D4u, cpu);
    skip = false;
    Check(seen == std::vector<std::string>{"scroll 0", "scroll 1", "scroll end"},
          "adventure.credits.scroll: Skip() makes the step the last; scroll_end after it");
    Check(Memory::Read32(kTop + 0x30) == 0x2A31u, "adventure.credits.skip: the frame was the last one");
    seen.clear();
    Call(0x801CE634u, cpu);
    Check(seen == std::vector<std::string>{"credits end"}, "adventure.credits.end: after a staff roll");
    seen.clear();
    Memory::Write32(kTop + 0x5318, 0x801CE634u);
    Call(0x801CE634u, cpu);
    Check(seen.empty(), "adventure.credits.end: once");
}

// ----------------------------------------------------------------------------------------------- battle, fighter

void Battle() {
    std::vector<std::string> seen;
    Boot([&](OwnerId owner) {
        points::battle::tick.Subscribe(owner, [&](points::battle::Tick& tick) { seen.push_back("tick " + Hex(tick.battle)); });
        points::battle::damage.Subscribe(owner, [](points::battle::Damage& damage) {
            if (damage.amount < 0) damage.amount = 0;
        }, nullptr);
        points::battle::hitResult.Subscribe(owner, [&](points::battle::HitResult& hit) { seen.push_back("hit before " + Hex(hit.info)); },
                                            [&](points::battle::HitResult&) { seen.push_back("hit after"); });
        points::battle::clock.Subscribe(owner, [&](points::battle::Clock&) { seen.push_back("clock before"); },
                                        [&](points::battle::Clock&) { seen.push_back("clock after"); });
        points::fighter::hitReaction.Subscribe(owner, [&](points::fighter::HitReaction& hit) {
            seen.push_back("reaction before " + Hex(hit.fighter));
        }, [&](points::fighter::HitReaction&) { seen.push_back("reaction after"); });
    });
    g_bodyHooks[0x80092F88u] = [&](CpuContext* cpu) { seen.push_back("hp " + std::to_string(static_cast<int32_t>(cpu->gpr[4]))); };
    g_bodyHooks[0x800A2EBCu] = [&](CpuContext*) { seen.push_back("round"); };
    g_bodyHooks[0x800543A0u] = [&](CpuContext*) { seen.push_back("resolve"); };
    g_bodyHooks[0x800A2C38u] = [&](CpuContext*) { seen.push_back("timer"); };
    g_bodyHooks[0x8003EA30u] = [&](CpuContext*) { seen.push_back("damage main"); };
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 0x82000000u;
    cpu.gpr[4] = 0xFFFFFFF6u;  // -10
    Call(0x80092F88u, cpu);
    cpu.gpr[4] = 25;
    Call(0x80092F88u, cpu);
    Check(seen == std::vector<std::string>{"hp 0", "hp 25"}, "battle.damage: the before half's amount reaches ChangeHp");
    seen.clear();
    Call(0x800A2EBCu, cpu);
    Check(seen == std::vector<std::string>{"tick 82000000", "round"}, "battle.tick: before the round task's tick");
    seen.clear();
    cpu.gpr[4] = 0x82100000u;
    Call(0x800543A0u, cpu);
    Call(0x800A2C38u, cpu);
    Call(0x8003EA30u, cpu);
    Check(seen == std::vector<std::string>{"hit before 82100000", "resolve", "hit after", "clock before", "timer",
                                           "clock after", "reaction before 82000000", "damage main", "reaction after"},
          "battle.hit_result, battle.clock, fighter.hit_reaction: phased around the base");
}

// ------------------------------------------------------------------------------------------------------ gfx, input

void GfxAndInput() {
    bool allow = false;
    int reads = 0;
    Boot([&](OwnerId owner) {
        points::gfx::outline.Subscribe(owner, [&](points::gfx::Outline& outline) { return allow || outline.r != 40; });
        points::input::padRead.Subscribe(owner, [&](points::input::PadRead&) { ++reads; });
    });
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 40;
    g_log.clear();
    Call(0x802E13F8u, cpu);
    Check(!Logged("body 802E13F8"), "gfx.outline: denied, the pass is skipped");
    allow = true;
    Call(0x802E13F8u, cpu);
    Check(Logged("body 802E13F8"), "gfx.outline: allowed, the game's pass runs");
    g_log.clear();
    points::gfx::SetClearColor(cpu, 0x11223344u);
    const uint32_t color = points::detail::ScratchBelow(cpu, 4);
    Check(Logged("guest 8025A0E8(" + Hex(color) + ")") && Memory::Read32(color) == 0x11223344u,
          "gfx.clear_color: VideoSys::SetClearColor with the colour below the caller's stack");
    points::input::FirePadRead();
    points::input::FirePadRead();
    Check(reads == 2, "input.pad_read: once per FirePadRead");
}

// ------------------------------------------------------------------------------------------- bundled model-outline

void ModelOutlineMod() {
    Check(mods::bundled::Find("model-outline") != nullptr, "model-outline is a bundled mod");
    ModelOutline::SetEnabled(false);  // [video] model_outline = false, without reading Config.toml
    Boot(nullptr, {});
    Check(mods::bundled::Enabled("model-outline"), "model-outline: on by default");
    CpuContext cpu = NewCpu();
    g_log.clear();
    Call(0x802E13F8u, cpu);
    Check(!Logged("body 802E13F8"), "model-outline on, outline off: the game's pass is skipped");
    ModelOutline::SetEnabled(true);
    Call(0x802E13F8u, cpu);
    Check(Logged("body 802E13F8"), "model-outline on, outline on: the game's pass runs");

    ModelOutline::SetEnabled(false);
    Boot(nullptr, {"model-outline"});  // --disable-mod model-outline
    Check(!mods::bundled::Enabled("model-outline"), "--disable-mod model-outline: off");
    Check(!points::gfx::outline.HasSubscribers(), "--disable-mod model-outline: gfx.outline has no subscriber");
    g_log.clear();
    Check(Call(0x802E13F8u, cpu), "--disable-mod model-outline: 802E13F8 still has its entry");
    Check(Logged("body 802E13F8"), "--disable-mod model-outline: the site runs the game's code, whatever the setting");
}

}  // namespace

int main() {
    try {
        InitMemory();
        Scene();
        Card();
        Menu();
        MenuLists();
        Adventure();
        Battle();
        GfxAndInput();
        ModelOutlineMod();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: exception: %s (log: %s)\n", error.what(), Joined().c_str());
        return 1;
    }
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("mod points tests passed\n");
    return 0;
}
