// Group scene (mods/points/scene.h): scene.result and scene.change on the scene router 8006D934.
#include "mods/points/scene.h"

#include "memory.h"
#include "mods/points/points.h"
#include "mods/sites.h"

OPGA_SITE(game_PrjRoot__UpdateSceneManager)  // 8006D934

namespace mods::points::scene {

PhasedFilterPoint<Result> result("scene.result");
EventPoint<Result> change("scene.change");

namespace {

void UpdateSceneManagerAdapter(CpuContext* cpu) {
    Result ctx{cpu, cpu->gpr[3], cpu->gpr[4], 0, cpu->gpr[5], cpu->gpr[6]};
    if (ctx.child != 0) ctx.branch = Memory::Read8(ctx.child + 0xA);
    result.Run(ctx, [cpu](Result& call) {
        cpu->gpr[5] = call.result;
        Sites::Base(site::game_PrjRoot__UpdateSceneManager)(cpu);
    });
    change.Fire(ctx);
}

}  // namespace
}  // namespace mods::points::scene

void mods::points::BindScene() {
    HookHub::BindSite(site::game_PrjRoot__UpdateSceneManager, &scene::UpdateSceneManagerAdapter,
                      "scene.result@8006D934", {&scene::result, &scene::change});
}
