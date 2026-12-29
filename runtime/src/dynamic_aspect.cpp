// Window viewport policy and the aspect of the game's picture ([video] widescreen / force_aspect, F10 bar).
//
//   widescreen  force_aspect  picture
//   true        false         wide, the window's shape (aurora "stretch"; the game renders natively wide, widescreen.h)
//   true        true          wide, 16:9 with bars when the window has another shape
//   false       true          4:3 with bars (the game's own picture)
//   false       false         the 4:3 picture stretched to the window (as before native widescreen)
//
// The base project (Mario Kart Wii) widened its camera by patching EGG::Screen records; OPGA does it at the GX layer
// instead (hle/opga/widescreen.cpp), so every scene gets it without per-camera patches.
#include "aurora_events.h"
#include "widescreen.h"

#include <atomic>

#include <dolphin/gx/GXAurora.h>
#include <dolphin/vi.h>

namespace {

std::atomic_bool g_requestedWidescreen{true};
bool g_widescreen = true;
bool g_forceAspect = false;
std::atomic_bool g_requestedForceAspect{false};
bool g_policyDirty = false;
uint32_t g_surfaceWidth = 0;
uint32_t g_surfaceHeight = 0;

void UpdatePictureAspect() {
    float aspect = 0.0f;  // a 4:3 picture
    if (g_widescreen) {
        if (g_forceAspect) {
            aspect = 16.0f / 9.0f;
        } else if (g_surfaceWidth != 0 && g_surfaceHeight != 0) {
            aspect = static_cast<float>(g_surfaceWidth) / static_cast<float>(g_surfaceHeight);
        }
    }
    Widescreen::SetPictureAspect(aspect);
}

} // namespace

void UpdateMkwDynamicAspectSurface(uint32_t surfaceWidth, uint32_t surfaceHeight) {
    const bool requestedForceAspect = g_requestedForceAspect.load(std::memory_order_acquire);
    if (g_forceAspect != requestedForceAspect) {
        g_forceAspect = requestedForceAspect;
        g_policyDirty = true;
    }
    const bool requestedWidescreen = g_requestedWidescreen.load(std::memory_order_acquire);
    if (g_widescreen != requestedWidescreen) {
        g_widescreen = requestedWidescreen;
        g_policyDirty = true;
    }
    if (surfaceWidth == 0 || surfaceHeight == 0) {
        return;
    }
    g_surfaceWidth = surfaceWidth;
    g_surfaceHeight = surfaceHeight;
    UpdatePictureAspect();
    if (!g_policyDirty) {
        return;
    }
    if (g_forceAspect && !g_widescreen) {
        AuroraSetViewportPolicy(AURORA_VIEWPORT_FIT);
        VILockAspectRatio(4, 3);
    } else {
        AuroraSetViewportPolicy(g_forceAspect ? AURORA_VIEWPORT_16_9 : AURORA_VIEWPORT_STRETCH);
        VIUnlockAspectRatio();
    }
    g_policyDirty = false;
}

void SetMkwForceAspect(bool enabled) {
    g_requestedForceAspect.store(enabled, std::memory_order_release);
}

void SetMkwWidescreen(bool enabled) {
    Widescreen::SetEnabled(enabled);
    g_requestedWidescreen.store(enabled, std::memory_order_release);
}

void ConfigureMkwDynamicAspect(bool widescreen, bool forceAspect, uint32_t surfaceWidth, uint32_t surfaceHeight) {
    (void)surfaceWidth;
    (void)surfaceHeight;
    g_widescreen = widescreen;
    g_requestedWidescreen.store(widescreen, std::memory_order_relaxed);
    Widescreen::SetEnabled(widescreen);
    g_forceAspect = forceAspect;
    g_requestedForceAspect.store(forceAspect, std::memory_order_relaxed);
    g_policyDirty = true;
}
