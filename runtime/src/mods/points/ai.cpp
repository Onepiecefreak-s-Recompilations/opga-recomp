// Group ai (mods/points/ai.h): ai.level on BattleParam::GetPlayerCpuLevel 8005A3F4, and its script binding.
#include "mods/points/ai.h"

#include "guest_abi/cpu_context.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"

OPGA_SITE(game_BattleParam__GetPlayerCpuLevel)  // 8005A3F4

namespace mods::points::ai {

FilterPoint<Level, int32_t> level("ai.level");

namespace {

void GetPlayerCpuLevelAdapter(CpuContext* cpu) {
    const uint32_t player = cpu->gpr[3];
    Sites::Base(site::game_BattleParam__GetPlayerCpuLevel)(cpu);
    const int32_t word = static_cast<int32_t>(cpu->gpr[3]);
    if (word < 1 || word > 4) return;  // a human (0) or no parameter block (-1)
    Level ctx{player, word};
    int32_t filtered = level.Apply(ctx, word - 1);
    if (filtered < 0) filtered = 0;
    if (filtered > 3) filtered = 3;
    cpu->gpr[3] = static_cast<uint32_t>(filtered + 1);
}

void BindScripts() {
    namespace b = ::mods::scripts::bindings;
    b::Binding binding = b::Filter(level, {b::ReadOnly("player", &Level::player)});
    binding.check = b::IntegerRange(0, 3);
    b::Register(std::move(binding));
}

}  // namespace
}  // namespace mods::points::ai

void mods::points::BindAi() {
    HookHub::BindSite(site::game_BattleParam__GetPlayerCpuLevel, &ai::GetPlayerCpuLevelAdapter, "ai.level@8005A3F4",
                      {&ai::level});
    ai::BindScripts();
}
