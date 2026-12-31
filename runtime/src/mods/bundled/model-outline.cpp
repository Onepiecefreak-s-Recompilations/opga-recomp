// Bundled mod model-outline: the dark line around characters and other models ([mods.model-outline] model_outline,
// off by default; F10 > Graphics; opga-recomp issue 4). Game facts: vault entities/model-outline.
//
// The line is not a second mesh. GcOutline::Draw (802E13F8, MAP.txt g_GcOutline__Draw) copies the alpha channel of the
// frame into a 512x448 A8 texture and blends a flat colour wherever a pixel's alpha differs from its right or lower
// neighbour: RGB 40, 50, 30 in battles, menus and the Treasure viewer, grey 30, 30, 30 in the support and special-attack
// scenes. Every scene draws it through this one function, so denying the gfx.outline veto removes it everywhere.
//
// Skipping is safe: Draw returns nothing, it only overwrites GX state that the next draws set again (DrawState::Apply,
// LMDisp::SetRenderState), and the buffer it allocates on its first call is freed by GcOutline::FreeBuffer, which
// handles a buffer that was never allocated. The models' own alpha writes stay; they are invisible without this pass.
//
// Hook points: gfx.outline (veto). With the mod turned off ([mods] disabled, --disable-mod model-outline) the game
// always draws its line, whatever the setting says.
#include "model_outline.h"

#include "mods/bundled.h"
#include "mods/points/gfx.h"
#include "runtime_config.h"

#include <atomic>

// Its own namespace: the runtime's unity build may put two bundled mods into one translation unit.
namespace bundled_model_outline {
namespace {

// -1 until the setting is read (on the first use, after the start-up), then 0 / 1.
std::atomic_int g_enabled{-1};

bool AllowOutline(mods::points::gfx::Outline&) {
    return ModelOutline::Enabled();
}

void Subscribe(mods::OwnerId owner) {
    mods::points::gfx::outline.Subscribe(owner, &AllowOutline);
}

}  // namespace
}  // namespace bundled_model_outline

namespace ModelOutline {

bool Enabled() {
    int enabled = bundled_model_outline::g_enabled.load(std::memory_order_relaxed);
    if (enabled < 0) {
        int expected = -1;
        bundled_model_outline::g_enabled.compare_exchange_strong(expected, RuntimeConfigFile::ModelOutline() ? 1 : 0, std::memory_order_relaxed);
        enabled = bundled_model_outline::g_enabled.load(std::memory_order_relaxed);
    }
    return enabled > 0;
}

void SetEnabled(bool enabled) {
    bundled_model_outline::g_enabled.store(enabled ? 1 : 0, std::memory_order_relaxed);
}

}  // namespace ModelOutline

namespace bundled_model_outline {
namespace {

// The option of F10 > Mods; the same switch as F10 > Graphics "Outline around models", and it takes effect at once.
const mods::BundledModOption kOptions[] = {
    {"model_outline", "Outline around models", mods::BundledOptionType::Bool, false,
     "The game's thin dark line around characters and other models. Off by default.", &ModelOutline::Enabled,
     &ModelOutline::SetEnabled},
};

}  // namespace
}  // namespace bundled_model_outline

OPGA_BUNDLED_MOD_WITH_OPTIONS("model-outline", "Model outline", bundled_model_outline::Subscribe,
                              bundled_model_outline::kOptions);
