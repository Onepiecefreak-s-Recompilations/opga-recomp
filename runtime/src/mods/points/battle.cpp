// Group battle (mods/points/battle.h): battle.tick, battle.damage, battle.hit_result and battle.clock.
#include "mods/points/battle.h"

#include "mods/points/points.h"
#include "mods/sites.h"

OPGA_SITE(game_BattleMain__Update)            // 800A2EBC
OPGA_SITE(game_CharaParam__ChangeHp)          // 80092F88
OPGA_SITE(game_HitContMan__ResolveHitResult)  // 800543A0
OPGA_SITE(game_BattleMain__UpdateTimer)       // 800A2C38

namespace mods::points::battle {

EventPoint<Tick> tick("battle.tick");
PhasedFilterPoint<Damage> damage("battle.damage");
PhasedFilterPoint<HitResult> hitResult("battle.hit_result");
PhasedFilterPoint<Clock> clock("battle.clock");

namespace {

void UpdateAdapter(CpuContext* cpu) {
    Tick ctx{cpu, cpu->gpr[3]};
    tick.Fire(ctx);
    Sites::Base(site::game_BattleMain__Update)(cpu);
}

void ChangeHpAdapter(CpuContext* cpu) {
    const int32_t amount = static_cast<int16_t>(cpu->gpr[4]);
    Damage ctx{cpu, cpu->gpr[3], amount};
    damage.Run(ctx, [cpu, amount](Damage& call) {
        if (call.amount != amount) cpu->gpr[4] = static_cast<uint32_t>(call.amount);
        Sites::Base(site::game_CharaParam__ChangeHp)(cpu);
    });
}

void ResolveHitResultAdapter(CpuContext* cpu) {
    HitResult ctx{cpu, cpu->gpr[3], cpu->gpr[4]};
    hitResult.Run(ctx, [cpu](HitResult&) { Sites::Base(site::game_HitContMan__ResolveHitResult)(cpu); });
}

void UpdateTimerAdapter(CpuContext* cpu) {
    Clock ctx{cpu, cpu->gpr[3]};
    clock.Run(ctx, [cpu](Clock&) { Sites::Base(site::game_BattleMain__UpdateTimer)(cpu); });
}

}  // namespace
}  // namespace mods::points::battle

void mods::points::BindBattle() {
    HookHub::BindSite(site::game_BattleMain__Update, &battle::UpdateAdapter, "battle.tick@800A2EBC", {&battle::tick});
    HookHub::BindSite(site::game_CharaParam__ChangeHp, &battle::ChangeHpAdapter, "battle.damage@80092F88", {&battle::damage});
    HookHub::BindSite(site::game_HitContMan__ResolveHitResult, &battle::ResolveHitResultAdapter,
                      "battle.hit_result@800543A0", {&battle::hitResult});
    HookHub::BindSite(site::game_BattleMain__UpdateTimer, &battle::UpdateTimerAdapter, "battle.clock@800A2C38", {&battle::clock});
}
