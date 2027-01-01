#pragma once

// The test hub of the hook point groups (runtime/src/mods/points/*.cpp), shared by opga_mod_points_tests and
// opga_script_api_tests (docs/mod-system-phase3.md step 5): the site table of every hub row (a test copy of the generated
// one), the game's code as logging bodies, a fake function registry, MEM1 as guest memory, guest calls, and Boot, which
// binds every group, lets the test subscribe and freezes the hub and the site layer. Include it in one file per
// executable.
#include "model_outline.h"
#include "mods/bundled.h"
#include "mods/hook_hub.h"
#include "mods/points/adventure.h"
#include "mods/points/ai.h"
#include "mods/points/battle.h"
#include "mods/points/card.h"
#include "mods/points/fighter.h"
#include "mods/points/gfx.h"
#include "mods/points/guest.h"
#include "mods/points/input.h"
#include "mods/points/menu.h"
#include "mods/points/points.h"
#include "mods/points/scene.h"
#include "mods/points/stage.h"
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
// lists (phase 2 step 6), the frame point and StartNextScene (phase 3 step 5), the battle, AI level and stage music sites
// (phase 3 step 8), the two base-keyed stage switches (phase 5 step 2), select.stages (phase 5 step 8) ----------------------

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
    X(48, 0x801D38F8u, "game.KSTopMenu::StateSlideInMainMenu", game_KSTopMenu__StateSlideInMainMenu) \
    X(49, 0x8007F4BCu, "game.Main::UpdateSoundListener", game_Main__UpdateSoundListener) \
    X(50, 0x80071DCCu, "game.PrjRoot::StartNextScene", game_PrjRoot__StartNextScene) \
    X(51, 0x8004E428u, "game.Battle::StartStageBgm", game_Battle__StartStageBgm) \
    X(52, 0x800501D4u, "game.Battle::SetBattleOver", game_Battle__SetBattleOver) \
    X(53, 0x800522C0u, "game.Battle::Create", game_Battle__Create) \
    X(54, 0x8005A3F4u, "game.BattleParam::GetPlayerCpuLevel", game_BattleParam__GetPlayerCpuLevel) \
    X(55, 0x800A2958u, "game.BattleMain::CheckKnockout", game_BattleMain__CheckKnockout) \
    X(56, 0x800A3D00u, "game.BattleMain::Create", game_BattleMain__Create) \
    X(57, 0x800A7364u, "game.BattleSound::PlayStream", game_BattleSound__PlayStream) \
    X(58, 0x8004BEA8u, "game.Battle::GetStageLightColor", game_Battle__GetStageLightColor) \
    X(59, 0x800F8280u, "game.StageObjHit::IsDamageIgnoredByStage", game_StageObjHit__IsDamageIgnoredByStage) \
    X(60, 0x801C95CCu, "game.KSStageSelect::BuildStageList", game_KSStageSelect__BuildStageList) \
    X(61, 0x80071848u, "game.PrjRoot::PickStage", game_PrjRoot__PickStage) \
    X(62, 0x800524B0u, "game.Battle::PickNextStage", game_Battle__PickNextStage) \
    X(63, 0x801ADA80u, "game.KSBattleMenu::ApplyExitSettings", game_KSBattleMenu__ApplyExitSettings) \
    X(64, 0x801BD518u, "game.KSCharSelect::BuildCellList", game_KSCharSelect__BuildCellList) \
    X(65, 0x801BF874u, "game.KSCharSelect::StatePlaceCells", game_KSCharSelect__StatePlaceCells) \
    X(66, 0x801B7850u, "game.KSCharSelectCursor::UpdateRandomPick", game_KSCharSelectCursor__UpdateRandomPick) \
    /* phase 6 step 10: the AI points */ \
    X(67, 0x80010390u, "game.CpuAI::SelectAttack", game_CpuAI__SelectAttack) \
    X(68, 0x80010F4Cu, "game.CpuAI::SelectChaseAttack", game_CpuAI__SelectChaseAttack) \
    X(69, 0x800177A0u, "game.CpuAI::Update", game_CpuAI__Update) \
    X(70, 0x8001E4C4u, "game.AiPlan::ChooseTarget", game_AiPlan__ChooseTarget) \
    X(71, 0x8001EC98u, "game.AiPlan::ChooseTargetAndAttack", game_AiPlan__ChooseTargetAndAttack) \
    X(72, 0x80020564u, "game.AISystem::UpdateAiMan", game_AISystem__UpdateAiMan) \
    /* phase 6 step 9: fighter.voice */ \
    X(73, 0x80091F68u, "game.CharaParam::PickVoiceId", game_CharaParam__PickVoiceId) \
    X(74, 0x80098764u, "game.CharaParam::PickIntroVoiceAdvSpecial", game_CharaParam__PickIntroVoiceAdvSpecial) \
    X(75, 0x8009891Cu, "game.CharaParam::PickIntroVoiceAdv", game_CharaParam__PickIntroVoiceAdv) \
    X(76, 0x80098B44u, "game.CharaParam::PickWinVoiceAdvSpecial", game_CharaParam__PickWinVoiceAdvSpecial) \
    X(77, 0x80098CE0u, "game.CharaParam::PickWinVoiceAdv", game_CharaParam__PickWinVoiceAdv) \
    X(78, 0x80098F8Cu, "game.CharaParam::PickIntroVoice", game_CharaParam__PickIntroVoice) \
    X(79, 0x80099468u, "game.CharaParam::PickWinVoice", game_CharaParam__PickWinVoice) \
    /* phase 9 step 1: fighter.param_reset */ \
    X(80, 0x800936B4u, "game.CharaParam::Create", game_CharaParam__Create) \
    X(81, 0x8009333Cu, "game.CharaParam::Reset", game_CharaParam__Reset) \
    /* phase 6 step 5: select.costume_list on the Tournament roll */ \
    X(82, 0x801BE6BCu, "game.KSCharSelect::StateRandomFillCpu", game_KSCharSelect__StateRandomFillCpu)

constexpr size_t kSiteCount = 83;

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
// of this executable (model-outline) unless `disabled`, `beforeFreeze` (the script tests load their VMs there), then
// both freezes.
void Boot(const std::function<void(OwnerId)>& subscribe, const std::vector<std::string>& disabled = {"model-outline"},
          const std::function<void()>& beforeFreeze = {}) {
    mods::detail::ResetSitesForTesting();
    mods::detail::ResetHookHubForTesting();
    mods::detail::ResetBundledModsForTesting();
    mods::points::scene::detail::ResetSceneForTesting();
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
    if (beforeFreeze) beforeFreeze();
    HookHub::Freeze();
    mods::Sites::Freeze();
}
}  // namespace
