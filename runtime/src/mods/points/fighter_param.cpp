// Group fighter, internal part (mods/points/fighter_param.h): fighter.param_reset on CharaParam::Create 800936B4 and
// CharaParam::Reset 8009333C. The adapters run the game's code once and fire the point after it; they are linked only
// while the point has a subscriber (phase 9 step 1: the status probe; steps 4 and 5: the side blocks).
#include "mods/points/fighter_param.h"

#include "memory.h"
#include "mods/points/points.h"
#include "mods/sites.h"

OPGA_SITE(game_CharaParam__Create)  // 800936B4
OPGA_SITE(game_CharaParam__Reset)   // 8009333C

namespace mods::points::fighter {

EventPoint<ParamReset> paramReset("fighter.param_reset");

namespace {

constexpr uint32_t kFighterTable = 0x803F7E18;  // Chara::GetByPlayer 80023B6C: *(0x803F7E18 + 4 player)
constexpr uint32_t kPlayerWord = 0x132;         // CHARAPARAM +0x132: the player (u16), kept by Reset

uint32_t FighterOf(uint32_t player) {
    uint32_t fighter = 0;
    if (player >= 4 || !Memory::TryRead32(kFighterTable + 4u * player, fighter)) return 0;
    return fighter;
}

void CreateAdapter(CpuContext* cpu) {
    const uint32_t player = cpu->gpr[4];
    Sites::Base(site::game_CharaParam__Create)(cpu);
    const uint32_t cp = cpu->gpr[3];
    if (cp == 0) return;
    ParamReset ctx{cpu, cp, FighterOf(player), player, true};
    paramReset.Fire(ctx);
}

void ResetAdapter(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3];
    Sites::Base(site::game_CharaParam__Reset)(cpu);
    if (cp == 0 || !Memory::Contains(cp + kPlayerWord, 2)) return;
    const uint32_t player = Memory::Read16(cp + kPlayerWord);
    ParamReset ctx{cpu, cp, FighterOf(player), player, false};
    paramReset.Fire(ctx);
}

}  // namespace
}  // namespace mods::points::fighter

void mods::points::BindFighterParam() {
    HookHub::BindSite(site::game_CharaParam__Create, &fighter::CreateAdapter, "fighter.param_reset@800936B4",
                      {&fighter::paramReset});
    HookHub::BindSite(site::game_CharaParam__Reset, &fighter::ResetAdapter, "fighter.param_reset@8009333C",
                      {&fighter::paramReset});
}
