// Group fighter (mods/points/fighter.h): fighter.hit_reaction on CharaDamage::DamageMain 8003EA30.
#include "mods/points/fighter.h"

#include "mods/points/points.h"
#include "mods/sites.h"

OPGA_SITE(game_CharaDamage__DamageMain)  // 8003EA30

namespace mods::points::fighter {

PhasedFilterPoint<HitReaction> hitReaction("fighter.hit_reaction");

namespace {

void DamageMainAdapter(CpuContext* cpu) {
    HitReaction ctx{cpu, cpu->gpr[3]};
    hitReaction.Run(ctx, [cpu](HitReaction&) { Sites::Base(site::game_CharaDamage__DamageMain)(cpu); });
}

}  // namespace
}  // namespace mods::points::fighter

void mods::points::BindFighter() {
    HookHub::BindSite(site::game_CharaDamage__DamageMain, &fighter::DamageMainAdapter, "fighter.hit_reaction@8003EA30",
                      {&fighter::hitReaction});
}
