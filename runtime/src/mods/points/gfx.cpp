// Group gfx (mods/points/gfx.h): gfx.outline on GcOutline::Draw 802E13F8 and the action gfx.clear_color.
#include "mods/points/gfx.h"

#include "memory.h"
#include "mods/points/guest.h"
#include "mods/points/points.h"
#include "mods/sites.h"

OPGA_SITE(game_GcOutline__Draw)  // 802E13F8

namespace mods::points::gfx {

VetoPoint<Outline> outline("gfx.outline");

namespace {

constexpr uint32_t kSetClearColor = 0x8025A0E8;  // VideoSys::SetClearColor(GXColor*)

void DrawAdapter(CpuContext* cpu) {
    Outline ctx{cpu, static_cast<uint8_t>(cpu->gpr[3]), static_cast<uint8_t>(cpu->gpr[4]),
                static_cast<uint8_t>(cpu->gpr[5]), static_cast<uint8_t>(cpu->gpr[6])};
    if (!outline.Allowed(ctx)) return;
    Sites::Base(site::game_GcOutline__Draw)(cpu);
}

}  // namespace

void SetClearColor(const CpuContext& caller, uint32_t rgba) {
    const uint32_t color = detail::ScratchBelow(caller, 4);
    Memory::Write32(color, rgba);
    detail::CallGuest(caller, kSetClearColor, {color});
}

}  // namespace mods::points::gfx

void mods::points::BindGfx() {
    HookHub::BindSite(site::game_GcOutline__Draw, &gfx::DrawAdapter, "gfx.outline@802E13F8", {&gfx::outline});
}
