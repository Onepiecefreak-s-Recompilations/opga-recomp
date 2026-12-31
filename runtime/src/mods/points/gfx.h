#pragma once

// Group gfx of Appendix A.16: drawing.
//
//   gfx.outline      veto    GcOutline::Draw 802E13F8(r, g, b, k): the whole outline pass of one frame (the dark line
//                            around models; vault: entities/model-outline). Denied: the pass is skipped this frame;
//                            skipping is safe, Draw returns nothing and only overwrites GX state the next draws set
//                            again. Bundled mod model-outline.
//   gfx.clear_color  action  VideoSys::SetClearColor 8025A0E8(GXColor*), the clear colour of the next frames
//                            (vault: entities/boot-and-title). Bundled mod quick-start.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::gfx {

struct Outline {
    CpuContext* cpu;
    uint8_t r, g, b, k;  // r3-r6: the line colour and the alpha test value
};

extern VetoPoint<Outline> outline;  // "gfx.outline"

// gfx.clear_color: sets the clear colour (0xRRGGBBAA) as the game does, from a hook point's call `caller`.
void SetClearColor(const CpuContext& caller, uint32_t rgba);

}  // namespace mods::points::gfx
