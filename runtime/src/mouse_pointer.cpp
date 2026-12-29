// mouse_pointer.cpp - the menu pointer (see mouse_pointer.h).
//
// The arrow (assets/pointer/opga-cursor.png, 48 x 48, its tip at 17, 7) was drawn for this feature by the reporter
// of opga-recomp issue 4. It shows once the mouse moves over the game and hides again when a key or a gamepad is used,
// during fights, and while the F10 bar is open (the system cursor serves there). Away from menus that follow it, it
// also hides after a few seconds without movement, like the system cursor.
//
// Two threads: OnEvent and Draw run where SDL events are pumped and the overlay is drawn; Position, TakeClick and the
// rest run on the game thread inside the menu wrappers and PADRead. They share atomics only.
#include "mouse_pointer.h"

#include "input_mapping.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "widescreen.h"

#include <aurora/aurora.h>
#include <aurora/imgui.h>
#include <imgui.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_timer.h>
#include <../lib/gfx/png_io.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <optional>

namespace MousePointer {
namespace {

constexpr float kHotX = 17.5f;         // the arrow's tip in its picture
constexpr float kHotY = 7.5f;
constexpr float kReferenceHeight = 720.0f;  // the picture height at which the arrow is drawn at its own size
constexpr uint64_t kIdleHideMs = 5000;      // away from menus: hidden after this long without movement
constexpr uint64_t kClickLifeMs = 150;      // a click not taken by a menu within this long is dropped
constexpr uint32_t kMenuReads = 3;          // a menu that ran within this many PADReads still holds the left button
constexpr int16_t kStickWake = 16000;       // a gamepad stick past this hides the arrow

const bool g_enabled = [] {
    const char* v = std::getenv("OPGA_HLE_MOUSE_MENUS");
    return RuntimeConfigFile::MouseMenus() && !(v && v[0] == '0');
}();

// Host side.
std::atomic<float> g_windowX{0.0f}, g_windowY{0.0f};  // the mouse in window coordinates
std::atomic<bool> g_moved{false};                       // the mouse has moved over the window since the start
std::atomic<bool> g_otherInput{false};                  // a key or gamepad was used after the last movement
std::atomic<uint64_t> g_lastMotionMs{0};
// The game's picture in window coordinates, from the last presented frame (updated by Draw).
std::atomic<float> g_pictureLeft{0.0f}, g_pictureTop{0.0f}, g_pictureWidth{0.0f}, g_pictureHeight{0.0f};
std::atomic<uint32_t> g_motionCount{0};
std::atomic<uint32_t> g_clickCount{0};
std::atomic<float> g_clickX{0.0f}, g_clickY{0.0f};
std::atomic<uint64_t> g_clickMs{0};

// Game side.
std::atomic<bool> g_fighting{false};
std::atomic<uint32_t> g_padReads{0};
std::atomic<uint32_t> g_menuRead{0};  // g_padReads when a menu last followed the pointer (0 = never)
uint32_t g_takenClicks = 0;

struct Texture {
    ImTextureID id{};
    float width = 0, height = 0;
};

std::optional<std::filesystem::path> FindArrow() {
    std::error_code ec;
    if (const auto executableDirectory = RuntimeConfigFile::ExecutableDirectory()) {
        const auto adjacent = *executableDirectory / "pointer" / "opga-cursor.png";
        if (std::filesystem::is_regular_file(adjacent, ec)) return adjacent;
    }
    for (auto base = std::filesystem::current_path(ec); !base.empty();) {
        const auto sourceTree = base / "runtime" / "assets" / "pointer" / "opga-cursor.png";
        if (std::filesystem::is_regular_file(sourceTree, ec)) return sourceTree;
        const auto parent = base.parent_path();
        if (parent == base) break;
        base = parent;
    }
    return std::nullopt;
}

// Made on first use, on the drawing thread.
const Texture& Arrow() {
    static const Texture texture = [] {
        Texture t;
        const auto file = FindArrow();
        const auto image = file ? aurora::gfx::png::load_png_file(*file) : std::nullopt;
        if (!image || image->data.size() != static_cast<size_t>(image->width) * image->height * 4) {
            RT_LOG(RT_TAG_GX) << "mouse_pointer: no usable pointer/opga-cursor.png beside the game; no menu pointer"
                              << std::endl;
            return t;
        }
        t.id = aurora_imgui_add_texture(image->width, image->height, image->data.data());
        t.width = static_cast<float>(image->width);
        t.height = static_cast<float>(image->height);
        return t;
    }();
    return texture;
}

uint64_t Now() { return SDL_GetTicks(); }

// The window point as a fraction of the game's picture; false outside it.
bool ToPicture(float windowX, float windowY, float& x, float& y) {
    const float width = g_pictureWidth.load(std::memory_order_relaxed);
    const float height = g_pictureHeight.load(std::memory_order_relaxed);
    if (width <= 0.0f || height <= 0.0f) return false;
    x = (windowX - g_pictureLeft.load(std::memory_order_relaxed)) / width;
    y = (windowY - g_pictureTop.load(std::memory_order_relaxed)) / height;
    const bool inside = x >= 0.0f && x < 1.0f && y >= 0.0f && y < 1.0f;
    // Native widescreen draws the game's 0-1 layout in the middle of a wider picture (widescreen.h).
    x = Widescreen::PictureToLayoutX(x);
    return inside;
}

bool MenuRecent() {
    const uint32_t menu = g_menuRead.load(std::memory_order_relaxed);
    return menu != 0 && g_padReads.load(std::memory_order_relaxed) - menu <= kMenuReads;
}

// Shown, before the drawing thread's own conditions (the F10 bar, the texture).
bool Wanted() {
    if (!g_enabled || !g_moved.load(std::memory_order_relaxed) || g_otherInput.load(std::memory_order_relaxed)) {
        return false;
    }
    if (g_fighting.load(std::memory_order_relaxed) && !MenuRecent()) return false;
    float x = 0, y = 0;
    if (!ToPicture(g_windowX.load(std::memory_order_relaxed), g_windowY.load(std::memory_order_relaxed), x, y)) {
        return false;
    }
    return MenuRecent() || Now() - g_lastMotionMs.load(std::memory_order_relaxed) < kIdleHideMs;
}

std::atomic<bool> g_shown{false};

} // namespace

bool Enabled() { return g_enabled; }

void OnEvent(const SDL_Event& event) {
    if (!g_enabled) return;
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
        g_windowX.store(event.motion.x, std::memory_order_relaxed);
        g_windowY.store(event.motion.y, std::memory_order_relaxed);
        g_moved.store(true, std::memory_order_relaxed);
        g_otherInput.store(false, std::memory_order_relaxed);
        g_lastMotionMs.store(Now(), std::memory_order_relaxed);
        g_motionCount.fetch_add(1, std::memory_order_relaxed);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        g_windowX.store(event.button.x, std::memory_order_relaxed);
        g_windowY.store(event.button.y, std::memory_order_relaxed);
        // Only while the arrow is drawn: a click on the F10 bar or before the first movement is not for a menu.
        if (event.button.button == SDL_BUTTON_LEFT && g_shown.load(std::memory_order_relaxed)) {
            float x = 0, y = 0;
            if (ToPicture(event.button.x, event.button.y, x, y)) {
                g_clickX.store(x, std::memory_order_relaxed);
                g_clickY.store(y, std::memory_order_relaxed);
                g_clickMs.store(Now(), std::memory_order_relaxed);
                g_clickCount.fetch_add(1, std::memory_order_release);
            }
        }
        break;
    case SDL_EVENT_KEY_DOWN:
        if (!event.key.repeat) g_otherInput.store(true, std::memory_order_relaxed);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        g_otherInput.store(true, std::memory_order_relaxed);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (std::abs(event.gaxis.value) > kStickWake) g_otherInput.store(true, std::memory_order_relaxed);
        break;
    default: break;
    }
}

void Draw(bool overlayOpen) {
    if (!g_enabled) return;
    // Where the last frame's picture sits, in window coordinates (aurora gives surface pixels).
    AuroraPresentViewport viewport{};
    const AuroraWindowSize window = aurora_get_window_size();
    if (aurora_get_present_viewport(&viewport) && window.width > 0 && window.height > 0) {
        const float toWindowX = static_cast<float>(window.width) / static_cast<float>(viewport.surface_width);
        const float toWindowY = static_cast<float>(window.height) / static_cast<float>(viewport.surface_height);
        g_pictureLeft.store(viewport.left * toWindowX, std::memory_order_relaxed);
        g_pictureTop.store(viewport.top * toWindowY, std::memory_order_relaxed);
        g_pictureWidth.store(viewport.width * toWindowX, std::memory_order_relaxed);
        g_pictureHeight.store(viewport.height * toWindowY, std::memory_order_relaxed);
    }
    const Texture& arrow = Arrow();
    const bool shown = !overlayOpen && arrow.id && Wanted();
    g_shown.store(shown, std::memory_order_relaxed);
    if (!shown) return;
    const float scale = std::clamp(g_pictureHeight.load(std::memory_order_relaxed) / kReferenceHeight, 0.5f, 3.0f);
    const float x = g_windowX.load(std::memory_order_relaxed) - kHotX * scale;
    const float y = g_windowY.load(std::memory_order_relaxed) - kHotY * scale;
    ImGui::GetForegroundDrawList()->AddImage(arrow.id, ImVec2(x, y),
                                             ImVec2(x + arrow.width * scale, y + arrow.height * scale));
}

bool Shown() { return g_shown.load(std::memory_order_relaxed); }

bool Position(float& x, float& y) {
    if (!Shown()) return false;
    return ToPicture(g_windowX.load(std::memory_order_relaxed), g_windowY.load(std::memory_order_relaxed), x, y);
}

uint32_t MotionCount() { return g_motionCount.load(std::memory_order_relaxed); }

bool PeekClick(float& x, float& y) {
    const uint32_t count = g_clickCount.load(std::memory_order_acquire);
    if (count == g_takenClicks) return false;
    if (Now() - g_clickMs.load(std::memory_order_relaxed) > kClickLifeMs) {
        g_takenClicks = count;
        return false;
    }
    x = g_clickX.load(std::memory_order_relaxed);
    y = g_clickY.load(std::memory_order_relaxed);
    return true;
}

void TakeClick() { g_takenClicks = g_clickCount.load(std::memory_order_acquire); }

void NoteMenuFrame() {
    g_menuRead.store(std::max<uint32_t>(1, g_padReads.load(std::memory_order_relaxed)), std::memory_order_relaxed);
}

void SetFighting(bool fighting) { g_fighting.store(fighting, std::memory_order_relaxed); }

void BeforePadRead() {
    g_padReads.fetch_add(1, std::memory_order_relaxed);
    InputMapping::SetLeftButtonCaptured(g_enabled && Shown() && MenuRecent());
}

} // namespace MousePointer
