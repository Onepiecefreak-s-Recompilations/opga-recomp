// model_outline.cpp - the dark line around characters and other models ([video] model_outline, off by default; opga-recomp
// issue 4). Game facts: vault entities/model-outline.
//
// The line is not a second mesh. GcOutline::Draw (802E13F8, MAP.txt g_GcOutline__Draw) copies the alpha channel of the
// frame into a 512x448 A8 texture and blends a flat colour wherever a pixel's alpha differs from its right or lower
// neighbour: RGB 40, 50, 30 in battles, menus and the Treasure viewer, grey 30, 30, 30 in the support and special-attack
// scenes. Every scene draws it through this one function, so returning at once removes it everywhere.
//
// Skipping is safe: Draw returns nothing, it only overwrites GX state that the next draws set again (DrawState::Apply,
// LMDisp::SetRenderState), and the buffer it allocates on its first call is freed by GcOutline::FreeBuffer, which
// handles a buffer that was never allocated. The models' own alpha writes stay; they are invisible without this pass.
//
// Switch: OPGA_HLE_MODEL_OUTLINE=0 always runs the game's pass, whatever the setting says.
#include "model_outline.h"

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "hle/opga/opga_hle_switch.h"
#include "runtime_config.h"
#include "widescreen.h"

#include <atomic>

namespace {
std::atomic_bool g_enabled{RuntimeConfigFile::ModelOutline()};
} // namespace

namespace ModelOutline {

bool Enabled() {
    return g_enabled.load(std::memory_order_relaxed);
}

void SetEnabled(bool enabled) {
    g_enabled.store(enabled, std::memory_order_relaxed);
}

} // namespace ModelOutline

// GcOutline::Draw(u8 r, u8 g, u8 b, u8 k): the whole outline pass of one frame.
extern "C" void OpgaModelOutline_Draw(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x802E13F8;  // MAP.txt g_GcOutline__Draw
    static const bool hle = OpgaHleEnabled("OPGA_HLE_MODEL_OUTLINE");
    if (hle && !ModelOutline::Enabled()) return;
    // The pass copies the whole screen and draws it back with a 0..512 x 0..448 ortho: under native widescreen both
    // must span the whole wide picture (widescreen.h).
    Widescreen::FullWidthScope wide;
    GuestFunctions::NextTranslation(kAddress)(ctx);
}
REGISTER_NATIVE_WRAPPER_AS(0x802E13F8, OpgaModelOutline_Draw, "OpgaModelOutline_Draw");
