// Group adventure (mods/points/adventure.h): the sea map's idle state, area load and exit, the way back from a battle,
// and the credits' scroll and end. The sea map's idle state also carries menu.update (screen SeaMap, group menu).
#include "mods/points/adventure.h"

#include "memory.h"
#include "mods/points/menu.h"
#include "mods/points/points.h"
#include "mods/sites.h"

OPGA_SITE(game_KSAdventureMap__UpdateFreeSail)      // 801A4AE4
OPGA_SITE(game_KSAdventureMap__SetBattleResult)     // 801A68F0
OPGA_SITE(game_KSAdventureMap__UpdateLoadNextArea)  // 801A2240
OPGA_SITE(game_KSAdventureMap__Exit)                // 8019D378
OPGA_SITE(game_KSTopMenu__StateCreditsScroll)       // 801CE2D4
OPGA_SITE(game_KSTopMenu__StateOpenMainMenu)        // 801CE634

namespace mods::points::adventure {

EventPoint<MapIdle> mapIdle("adventure.map.idle");
EventPoint<Map> mapAreaEntered("adventure.map.area_entered");
EventPoint<Map> mapExit("adventure.map.exit");
EventPoint<CreditsScroll> creditsScroll("adventure.credits.scroll");
EventPoint<Credits> creditsScrollEnd("adventure.credits.scroll_end");
EventPoint<Credits> creditsEnd("adventure.credits.end");

namespace {

constexpr uint32_t kTopState = 0x5318;  // KSTopMenu work: the state function
constexpr uint32_t kCreditsFrame = 0x30;

Reason g_reason = Reason::None;  // since the last idle frame
bool g_creditsRan = false;       // a staff roll ran since the last credits.end

// ------------------------------------------------------------------------------------------------------------ map

void UpdateFreeSailAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    MapIdle idle{cpu, work, g_reason};
    g_reason = Reason::None;
    mapIdle.Fire(idle);
    if (idle.held) return;
    menu::Update update{cpu, menu::Screen::SeaMap, work};
    menu::update.Fire(update);
    if (update.replaced) return;
    Sites::Base(site::game_KSAdventureMap__UpdateFreeSail)(cpu);
}

void SetBattleResultAdapter(CpuContext* cpu) {
    Sites::Base(site::game_KSAdventureMap__SetBattleResult)(cpu);
    g_reason = Reason::Battle;
}

void UpdateLoadNextAreaAdapter(CpuContext* cpu) {
    Map ctx{cpu, cpu->gpr[3]};
    Sites::Base(site::game_KSAdventureMap__UpdateLoadNextArea)(cpu);
    if (g_reason != Reason::Battle) g_reason = Reason::Area;
    mapAreaEntered.Fire(ctx);
}

void ExitAdapter(CpuContext* cpu) {
    Map ctx{cpu, cpu->gpr[3]};
    g_reason = Reason::None;
    mapExit.Fire(ctx);
    Sites::Base(site::game_KSAdventureMap__Exit)(cpu);
}

// -------------------------------------------------------------------------------------------------------- credits

void StateCreditsScrollAdapter(CpuContext* cpu) {
    const uint32_t menu = cpu->gpr[3];
    g_creditsRan = true;
    CreditsScroll scroll{cpu, menu, Memory::Read32(menu + kCreditsFrame)};
    creditsScroll.Fire(scroll);
    const uint32_t state = Memory::Read32(menu + kTopState);
    Sites::Base(site::game_KSTopMenu__StateCreditsScroll)(cpu);
    if (Memory::Read32(menu + kTopState) == state) return;
    Credits ctx{cpu, menu};
    creditsScrollEnd.Fire(ctx);
}

void StateOpenMainMenuAdapter(CpuContext* cpu) {
    const uint32_t menu = cpu->gpr[3];
    const uint32_t state = Memory::Read32(menu + kTopState);
    Sites::Base(site::game_KSTopMenu__StateOpenMainMenu)(cpu);
    if (!g_creditsRan || Memory::Read32(menu + kTopState) == state) return;
    g_creditsRan = false;
    Credits ctx{cpu, menu};
    creditsEnd.Fire(ctx);
}

}  // namespace

void CreditsScroll::Skip() {
    Memory::Write32(menu + kCreditsFrame, kLastFrame);
    frame = kLastFrame;
}

}  // namespace mods::points::adventure

void mods::points::BindAdventure() {
    HookHub::BindSite(site::game_KSAdventureMap__UpdateFreeSail, &adventure::UpdateFreeSailAdapter, "adventure.map.idle@801A4AE4", {&adventure::mapIdle, &menu::update});
    HookHub::BindSite(site::game_KSAdventureMap__SetBattleResult, &adventure::SetBattleResultAdapter,
                      "adventure.map.idle@801A68F0", {&adventure::mapIdle});
    HookHub::BindSite(site::game_KSAdventureMap__UpdateLoadNextArea, &adventure::UpdateLoadNextAreaAdapter,
                      "adventure.map.area_entered@801A2240", {&adventure::mapIdle, &adventure::mapAreaEntered});
    HookHub::BindSite(site::game_KSAdventureMap__Exit, &adventure::ExitAdapter, "adventure.map.exit@8019D378",
                      {&adventure::mapIdle, &adventure::mapExit});
    HookHub::BindSite(site::game_KSTopMenu__StateCreditsScroll, &adventure::StateCreditsScrollAdapter,
                      "adventure.credits.scroll@801CE2D4", {&adventure::creditsScroll, &adventure::creditsScrollEnd, &adventure::creditsEnd});
    HookHub::BindSite(site::game_KSTopMenu__StateOpenMainMenu, &adventure::StateOpenMainMenuAdapter,
                      "adventure.credits.end@801CE634", {&adventure::creditsEnd});
}
