#include "settings_overlay.h"
#include "gx_worker.h"
#include "audio_backend.h"
#include "aurora_events.h"
#include "controller_mapping_wizard.h"
#include "button_prompts.h"
#include "input_bindings.h"
#include "input_mapping.h"
#include "pad_mapping.h"
#include "model_outline.h"
#include "mods_page.h"
#include "mouse_pointer.h"
#include "mods/chara_pages.h"
#include "mods/stage_pages.h"
#include "mods/points/hud.h"  // phase 9 step 14: the status and item-effect icons
#include "mods/support_pages.h"  // phase 9 step 16: the All Support list's runtime lists
#include "audio_categories.h"
#include "hle/audio/ax_dsp.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <aurora/imgui.h>
#include <imgui.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_timer.h>

#include <array>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <shellapi.h>
#endif

#include <dolphin/pad.h>

extern "C" void PAD_HLE_SetRumbleEnabled(bool enabled);
#include <dolphin/vi.h>
#include <aurora/aurora.h>
#include <aurora/gfx.h>


extern "C" int g_gxFrameCount;


namespace settings_overlay {
namespace {

const char* GraphicsApiDisplayName() {
    switch (aurora_get_backend()) {
    case BACKEND_D3D11: return "Direct3D 11";
    case BACKEND_D3D12: return "Direct3D 12";
    case BACKEND_METAL: return "Metal";
    case BACKEND_VULKAN: return "Vulkan";
    case BACKEND_OPENGL: return "OpenGL";
    case BACKEND_OPENGLES: return "OpenGL ES";
    case BACKEND_WEBGPU: return "WebGPU";
    case BACKEND_NULL: return "Null";
    case BACKEND_AUTO: return "Automatic";
    }
    return "Unknown";
}

bool g_topBarVisible = false;
bool g_exitPromptOpen = false;
bool g_rumbleEnabled = RuntimeConfigFile::RumbleEnabled(true);
float g_resolutionScale = RuntimeConfigFile::ResolutionMultiplier(1.0f);
int g_audioVolumePercent = static_cast<int>(std::lround(RuntimeConfigFile::AudioVolume(1.0f) * 100.0f));
int g_musicVolumePercent = static_cast<int>(std::lround(RuntimeConfigFile::MusicVolume(1.0f) * 100.0f));
int g_soundEffectsVolumePercent =
    static_cast<int>(std::lround(RuntimeConfigFile::SoundEffectsVolume(1.0f) * 100.0f));
bool g_audioMixWorker = RuntimeConfigFile::AudioMixWorkerEnabled(true);
int g_voicesVolumePercent = static_cast<int>(std::lround(RuntimeConfigFile::VoicesVolume(1.0f) * 100.0f));
bool g_audioMuted = RuntimeConfigFile::AudioMuted(false);
int32_t g_muteHotkey = RuntimeConfigFile::MuteHotkey(SDL_SCANCODE_BACKSLASH);
int g_frameInterpolationMode = [] {
    switch (RuntimeConfigFile::FrameInterpolationFps(0)) {
    case 120:
        return 1;
    case 180:
        return 2;
    default:
        return 0;
    }
}();
int g_displayMode = [] {
    const std::string mode = RuntimeConfigFile::DisplayMode("windowed");
    if (mode == "borderless") {
        return static_cast<int>(AURORA_DISPLAY_MODE_BORDERLESS);
    }
    if (mode == "exclusive") {
        return static_cast<int>(AURORA_DISPLAY_MODE_EXCLUSIVE);
    }
    return static_cast<int>(AURORA_DISPLAY_MODE_WINDOWED);
}();
bool g_skipUnreadyPipelines = RuntimeConfigFile::SkipUnreadyPipelines(true);
bool g_vsync = RuntimeConfigFile::Vsync();
bool g_disableCopyFilter = RuntimeConfigFile::DisableCopyFilter(true);
// [video] msaa as main.cpp gave it to aurora at startup; the setting changes the next start only.
const uint32_t g_msaaInUse = RuntimeConfigFile::Msaa();
bool g_showFps = RuntimeConfigFile::ShowFps(true);
bool g_forceAspect = RuntimeConfigFile::ForceAspectEnabled();
bool g_widescreen = RuntimeConfigFile::WidescreenEnabled(true);
#if defined(__APPLE__)
bool g_metalFxSpatialUpscaling = RuntimeConfigFile::MetalFxSpatialUpscaling(false);
#endif
struct ResolutionItem {
    const char* label;
    float scale;
};

using Clock = std::chrono::steady_clock;

constexpr auto kCursorAutoHideDelay = std::chrono::seconds(5);
Clock::time_point g_lastMouseActivity{Clock::now()};
bool g_cursorHidden = false;

constexpr std::array<std::string_view, 3> kDisplayModeConfigNames = {
    "windowed", "borderless", "exclusive",
};

uint64_t g_presentedFrame = 0;
bool g_headlessRun = false;  // --headless (SetHeadless): the startup screen does not hold the input
std::atomic_bool g_strapInputAccepted = false;
std::atomic_uint64_t g_startupDismissFrame = UINT64_MAX;
constexpr uint64_t kStrapTransitionCoverFrames = 60;
std::atomic_bool g_bootShadersReady = false;
bool g_bootShaderNotice = false;
Clock::time_point g_bootShaderWaitStart{};
constexpr uint32_t kBootShaderNoticeThreshold = 100;
constexpr auto kBootShaderWaitLimit = std::chrono::minutes(3);
// P245: the startup screen's end is logged once ("[runtime] startup screen gone ..."), so a windowed check can time
// its captures from the first frame the game shows (on a loaded machine the boot shaders compile past a scene change).
bool g_startupGoneLogged = false;

constexpr std::array<ResolutionItem, 8> kResolutions = {{
    {"Auto (window size)", 0.0f}, {"Native (1x)", 1.0f}, {"1.5x", 1.5f}, {"2x", 2.0f},
    {"3x", 3.0f}, {"4x", 4.0f}, {"6x", 6.0f}, {"8x", 8.0f},
}};

constexpr std::array<uint32_t, 3> kFrameInterpolationTargetFps{0, 120, 180};

bool IsHighResolutionScale(float scale) {
    return std::fabs(scale - 6.0f) < 0.001f || std::fabs(scale - 8.0f) < 0.001f;
}

bool IsHighFrameRateMode() {
    return kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)] > 60;
}

void SetResolutionScale(float scale) {
    GX_SYNC_INLINE();
    g_resolutionScale = scale;
    VISetFrameBufferScale(scale);
    RuntimeConfigFile::SetResolutionMultiplier(scale);
}

void LimitResolutionForFrameRate() {
    if (IsHighFrameRateMode() && IsHighResolutionScale(g_resolutionScale)) {
        SetResolutionScale(4.0f);
    }
}

void SetTopBarVisible(bool visible) {
    if (g_topBarVisible == visible) {
        return;
    }
    g_topBarVisible = visible;
}

// Named controls for scripted tests (settings_overlay.h). Kept only while a script runs.
const bool g_testItemsEnabled = std::getenv("OPGA_INPUT_SCRIPT") != nullptr;
std::unordered_map<std::string, ImVec2> g_testItems;
std::string g_revealItem;

}  // namespace

void MarkTestItem(const std::string& name) {
    if (!g_testItemsEnabled) return;
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    g_testItems[name] = ImVec2((low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f);
    if (g_revealItem == name) ImGui::SetScrollFromPosY(low.y - ImGui::GetWindowPos().y);
}

namespace {

const char* KeyBindingName(int scancode) {
    if (scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_SCANCODE_COUNT) return "Unmapped";
    return SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
}

// Waiting for the input that a control or the mute shortcut gets. Fed by HandleEvents.
enum class RebindKind { MuteHotkey, Keyboard, Gamepad };
struct RebindState {
    bool active = false;
    bool openPopup = false;
    RebindKind kind{};
    InputMapping::Control control{};
    size_t slot = 0;
    uint32_t port = 0;
    Clock::time_point deadline{};
    std::string label;
} g_rebind;

void BeginRebind(RebindKind kind, std::string label, InputMapping::Control control = {}, size_t slot = 0, uint32_t port = 0) {
    g_rebind = {.active = true, .openPopup = true, .kind = kind, .control = control, .slot = slot, .port = port,
                .deadline = Clock::now() + std::chrono::seconds(10), .label = std::move(label)};
}

void SetMuteHotkey(int32_t scancode) {
    g_muteHotkey = scancode;
    RuntimeConfigFile::SetMuteHotkey(scancode);
}

// Gives the event to the waiting control. True when it belongs to the capture and must do nothing else.
bool CaptureRebind(const SDL_Event& event) {
    if (!g_rebind.active) return false;
    const bool keyDown = event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat;
    if (keyDown && event.key.scancode == SDL_SCANCODE_F10) {
        g_rebind.active = false;
        return true;
    }
    switch (g_rebind.kind) {
    case RebindKind::MuteHotkey:
        if (!keyDown) return false;
        SetMuteHotkey(event.key.scancode == SDL_SCANCODE_BACKSPACE || event.key.scancode == SDL_SCANCODE_DELETE
                          ? PAD_KEY_INVALID : static_cast<int32_t>(event.key.scancode));
        break;
    case RebindKind::Keyboard: {
        const InputMapping::HostInput input = InputMapping::FromEvent(event);
        if (!input) return false;
        InputMapping::Set(g_rebind.control, g_rebind.slot, input);
        // The click or the wheel was meant for the mapping: it must not close or scroll the menu behind the prompt.
        if (input.kind != InputMapping::HostInput::Kind::Key) ImGui::GetIO().ClearEventsQueue();
        if (input.kind == InputMapping::HostInput::Kind::Key && input.code == g_muteHotkey) SetMuteHotkey(PAD_KEY_INVALID);
        break;
    }
    case RebindKind::Gamepad: {
        const PadMapping::PadInput input = PadMapping::FromEvent(g_rebind.port, event);
        if (!input) return false;
        PadMapping::Set(g_rebind.port, g_rebind.control, input);
        break;
    }
    }
    g_rebind.active = false;
    return true;
}

void DrawRebindPrompt() {
    if (g_rebind.openPopup) {
        ImGui::OpenPopup("Rebind input");
        g_rebind.openPopup = false;
    }
    if (!ImGui::BeginPopupModal("Rebind input", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        g_rebind.active = false;
        return;
    }
    if (g_rebind.active) {
        ImGui::Text("%s", g_rebind.label.c_str());
        switch (g_rebind.kind) {
        case RebindKind::MuteHotkey:
            ImGui::TextUnformatted("Press a key. Backspace or Delete clears the shortcut.");
            break;
        case RebindKind::Keyboard:
            ImGui::TextUnformatted("Press a key or a mouse button, or turn the mouse wheel.");
            break;
        case RebindKind::Gamepad:
            ImGui::TextUnformatted("Press a button or a trigger, or push a stick on the gamepad.");
            break;
        }
        const float remaining = std::chrono::duration<float>(g_rebind.deadline - Clock::now()).count();
        ImGui::TextDisabled("F10 cancels. Nothing changes in %d seconds.", std::max(0, static_cast<int>(std::ceil(remaining))));
        if (remaining <= 0.0f) g_rebind.active = false;
    }
    if (!g_rebind.active) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// The icon sheet as an ImGui texture, made on first use.
ImTextureID IconTexture() {
    static const ImTextureID texture = [] {
        uint32_t width = 0, height = 0;
        const auto sheet = ButtonPrompts::Sheet(width, height);
        return sheet.empty() ? ImTextureID{} : aurora_imgui_add_texture(width, height, sheet.data());
    }();
    return texture;
}

void DrawIconAt(ImVec2 position, float size, const std::string& name) {
    uint32_t width = 0, height = 0;
    ButtonPrompts::Sheet(width, height);
    const ButtonPrompts::Icon* icon = ButtonPrompts::Find(name);
    if (icon == nullptr || width == 0) return;
    const float cell = static_cast<float>(ButtonPrompts::kCell);
    const float x = static_cast<float>(icon->cell % ButtonPrompts::kColumns) * cell;
    const float y = static_cast<float>(icon->cell / ButtonPrompts::kColumns) * cell;
    ImGui::GetWindowDrawList()->AddImage(IconTexture(), position, ImVec2(position.x + size, position.y + size),
                                         ImVec2(x / width, y / height), ImVec2((x + cell) / width, (y + cell) / height));
}

constexpr float kIconSize = 26.0f;

// A button with an icon and a text. 1 = clicked, -1 = right-clicked, 0 = neither.
int BindingButton(const std::string& testName, const std::string& icon, const std::string& text, float width) {
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::Button(("##" + testName).c_str(), ImVec2(width, kIconSize + 2.0f));
    const bool cleared = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    MarkTestItem(testName);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to change, right-click to clear.");
    if (!icon.empty()) DrawIconAt(ImVec2(position.x + 3.0f, position.y + 1.0f), kIconSize, icon);
    ImGui::PushClipRect(position, ImVec2(position.x + width - 3.0f, position.y + kIconSize + 2.0f), true);
    ImGui::GetWindowDrawList()->AddText(ImVec2(position.x + kIconSize + 8.0f, position.y + (kIconSize + 2.0f - ImGui::GetFontSize()) * 0.5f),
                                        ImGui::GetColorU32(ImGuiCol_Text), text.c_str());
    ImGui::PopClipRect();
    return clicked ? 1 : cleared ? -1 : 0;
}

// The key's name on the active keyboard layout; empty where the overlay's font has no such letter (the icon has it).
std::string InputText(InputMapping::HostInput input) {
    if (!input) return "";
    if (input.kind != InputMapping::HostInput::Kind::Key) return InputMapping::InputName(input);
    const SDL_Keycode key = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(input.code), SDL_KMOD_NONE, false);
    const char* name = SDL_GetKeyName(key);
    std::string text = name != nullptr && *name != '\0' ? name : InputMapping::InputName(input);
    return std::all_of(text.begin(), text.end(), [](unsigned char c) { return c < 0x80; }) ? text : "";
}

std::string InputText(uint32_t port, PadMapping::PadInput input) {
    if (!input) return "";
    // Inputs whose name on the pad says more than their place.
    struct Named { std::string_view style; int code; const char* name; };
    static constexpr Named kNames[] = {
        {"switch", SDL_GAMEPAD_BUTTON_BACK, "Minus"}, {"switch", SDL_GAMEPAD_BUTTON_START, "Plus"},
        {"switch", SDL_GAMEPAD_BUTTON_GUIDE, "Home"}, {"switch", SDL_GAMEPAD_BUTTON_MISC1, "Capture"},
        {"switch", SDL_GAMEPAD_BUTTON_MISC2, "C"},
        {"switch2", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "GR"}, {"switch2", SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "GL"},
        {"switchpair", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "Right SR"}, {"switchpair", SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "Left SL"},
        {"switchpair", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, "Right SL"}, {"switchpair", SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, "Left SR"},
        {"switchleft", SDL_GAMEPAD_BUTTON_SOUTH, "Lower button"}, {"switchleft", SDL_GAMEPAD_BUTTON_EAST, "Right button"},
        {"switchleft", SDL_GAMEPAD_BUTTON_WEST, "Left button"}, {"switchleft", SDL_GAMEPAD_BUTTON_NORTH, "Upper button"},
        {"switchleft", SDL_GAMEPAD_BUTTON_START, "Minus"}, {"switchleft", SDL_GAMEPAD_BUTTON_GUIDE, "Capture"},
        {"switchleft", SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "L"}, {"switchleft", SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, "ZL"},
        {"switchright", SDL_GAMEPAD_BUTTON_SOUTH, "A"}, {"switchright", SDL_GAMEPAD_BUTTON_EAST, "X"},
        {"switchright", SDL_GAMEPAD_BUTTON_WEST, "B"}, {"switchright", SDL_GAMEPAD_BUTTON_NORTH, "Y"},
        {"switchright", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "R"}, {"switchright", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, "ZR"},
        {"switchleft", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "SL"}, {"switchleft", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "SR"},
        {"switchright", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "SL"}, {"switchright", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "SR"},
        {"switchleft", SDL_GAMEPAD_BUTTON_LEFT_STICK, "Stick press"}, {"switchright", SDL_GAMEPAD_BUTTON_LEFT_STICK, "Stick press"},
        {"steam", SDL_GAMEPAD_BUTTON_GUIDE, "Steam"},
        {"steam1", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "Right grip"}, {"steam1", SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "Left grip"},
        {"steam1", SDL_GAMEPAD_BUTTON_RIGHT_STICK, "Right trackpad press"},
        {"steam1", SDL_GAMEPAD_BUTTON_DPAD_UP, "Left trackpad up"}, {"steam1", SDL_GAMEPAD_BUTTON_DPAD_DOWN, "Left trackpad down"},
        {"steam1", SDL_GAMEPAD_BUTTON_DPAD_LEFT, "Left trackpad left"}, {"steam1", SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "Left trackpad right"},
        {"steam2", SDL_GAMEPAD_BUTTON_BACK, "View"}, {"steam2", SDL_GAMEPAD_BUTTON_START, "Menu"},
        {"steam2", SDL_GAMEPAD_BUTTON_MISC1, "Quick access"},
        {"steam2", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "R4"}, {"steam2", SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "L4"},
        {"steam2", SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, "R5"}, {"steam2", SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, "L5"},
        {"steam2", SDL_GAMEPAD_BUTTON_TOUCHPAD, "Left trackpad press"}, {"steam2", SDL_GAMEPAD_BUTTON_MISC2, "Right trackpad press"},
    };
    const std::string_view style = PadMapping::IconStyle(port);
    const std::string_view brand = style.substr(0, style.starts_with("switch") ? 6 : style.starts_with("steam") ? 5 : style.size());
    for (const std::string_view wanted : {style, brand}) {
        for (const Named& named : kNames) {
            if (named.style == wanted && input.kind == PadMapping::PadInput::Kind::Button && named.code == input.code) return named.name;
        }
    }
    const bool trackpad = style == "steam1";
    if (input.kind == PadMapping::PadInput::Kind::Axis) {
        switch (input.code) {
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return "Left trigger";
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return "Right trigger";
        case SDL_GAMEPAD_AXIS_LEFTX: return input.negative ? "Left stick left" : "Left stick right";
        case SDL_GAMEPAD_AXIS_LEFTY: return input.negative ? "Left stick up" : "Left stick down";
        case SDL_GAMEPAD_AXIS_RIGHTX: return std::string(trackpad ? "Right trackpad " : "Right stick ") + (input.negative ? "left" : "right");
        case SDL_GAMEPAD_AXIS_RIGHTY: return std::string(trackpad ? "Right trackpad " : "Right stick ") + (input.negative ? "up" : "down");
        default: return PadMapping::InputName(input);
        }
    }
    if (SDL_Gamepad* pad = PadMapping::PadOnPort(port)) {
        switch (SDL_GetGamepadButtonLabel(pad, static_cast<SDL_GamepadButton>(input.code))) {
        case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
        case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
        case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
        case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "Circle";
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "Square";
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "Triangle";
        default: break;
        }
    }
    switch (input.code) {
    case SDL_GAMEPAD_BUTTON_BACK: return "Back";
    case SDL_GAMEPAD_BUTTON_GUIDE: return "Guide";
    case SDL_GAMEPAD_BUTTON_START: return "Start";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "Left stick press";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "Right stick press";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "Left shoulder";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "Right shoulder";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "D-pad up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "D-pad down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "D-pad left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "D-pad right";
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return "Touchpad press";
    default: return PadMapping::InputName(input);
    }
}

void DrawRumbleSettings() {
    ImGui::Separator();
    if (ImGui::Checkbox("Controller vibration", &g_rumbleEnabled)) {
        PAD_HLE_SetRumbleEnabled(g_rumbleEnabled);
        RuntimeConfigFile::SetRumbleEnabled(g_rumbleEnabled);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("The GameCube controller rumble the game asks for, on gamepads that can vibrate.");
    }
}

// A combo over choices; returns the index picked, or -1.
int DrawChoice(const char* testName, const char* label, const std::vector<std::string>& choices, size_t current, float width) {
    int picked = -1;
    ImGui::SetNextItemWidth(width);
    const bool open = ImGui::BeginCombo(label, current < choices.size() ? choices[current].c_str() : "");
    if (!open) {
        MarkTestItem(testName);
        return picked;
    }
    for (size_t i = 0; i < choices.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(choices[i].c_str(), i == current)) picked = static_cast<int>(i);
        MarkTestItem("choice." + std::to_string(i));
        if (i == current) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    }
    ImGui::EndCombo();
    return picked;
}

// Which device drives which GameCube controller port. A gamepad and the keyboard can share one.
void DrawPortSettings(const std::vector<PadMapping::ConnectedPad>& pads) {
    ImGui::SeparatorText("Controller ports");
    std::vector<std::string> choices{"No gamepad"};
    for (size_t i = 0; i < pads.size(); ++i) {
        const auto same = [&](const auto& other) { return other.name == pads[i].name; };
        const auto place = std::count_if(pads.begin(), pads.begin() + static_cast<std::ptrdiff_t>(i) + 1, same);
        const bool several = std::count_if(pads.begin(), pads.end(), same) > 1;
        choices.push_back(several ? pads[i].name + " (" + std::to_string(place) + ")" : pads[i].name);
    }
    for (int port = 0; port < PAD_CHANMAX; ++port) {
        const auto here = std::find_if(pads.begin(), pads.end(), [&](const auto& pad) { return pad.port == port; });
        const size_t current = here == pads.end() ? 0 : static_cast<size_t>(here - pads.begin()) + 1;
        const std::string number = std::to_string(port + 1);
        const int picked = DrawChoice(("port." + number).c_str(), ("Port " + number).c_str(), choices, current, 300.0f);
        if (picked > 0) {
            PadMapping::MoveToPort(pads[static_cast<size_t>(picked) - 1].index, port);
        } else if (picked == 0 && here != pads.end()) {
            PadMapping::MoveToPort(here->index, -1);
        }
    }
    const int picked = DrawChoice("port.keyboard", "Keyboard and mouse", {"Off", "Port 1", "Port 2", "Port 3", "Port 4"},
                                  static_cast<size_t>(InputMapping::Port() + 1), 300.0f);
    if (picked >= 0) InputMapping::SetPort(picked - 1);
    if (pads.empty()) ImGui::TextDisabled("No gamepad detected. If yours is missing, set it up below.");
}

int g_mappedPort = -1;  // what the mapping table shows: -1 = keyboard and mouse, else the gamepad on this port

void DrawMappingRow(InputMapping::Control control) {
    const std::string name = std::string("bind.") + InputMapping::ControlConfigKey(control) + ".";
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    DrawIconAt(position, kIconSize, ButtonPrompts::GameCubeIconName(control));
    ImGui::Dummy(ImVec2(kIconSize, kIconSize + 2.0f));
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(InputMapping::ControlName(control));
    if (g_mappedPort < 0) {
        for (size_t slot = 0; slot < InputMapping::kSlots; ++slot) {
            ImGui::TableNextColumn();
            const auto input = InputMapping::Get()[static_cast<size_t>(control)][slot];
            const int action = BindingButton(name + std::to_string(slot), input ? ButtonPrompts::IconName(input) : "",
                                             InputText(input), 128.0f);
            if (action > 0) BeginRebind(RebindKind::Keyboard, InputMapping::ControlName(control), control, slot);
            if (action < 0) InputMapping::Set(control, slot, {});
        }
        return;
    }
    const uint32_t port = static_cast<uint32_t>(g_mappedPort);
    const auto input = PadMapping::Get(port, control);
    ImGui::TableNextColumn();
    const int action = BindingButton(name + "0", input ? ButtonPrompts::IconName(PadMapping::IconStyle(port), input) : "",
                                     InputText(port, input), 190.0f);
    if (action > 0) BeginRebind(RebindKind::Gamepad, InputMapping::ControlName(control), control, 0, port);
    if (action < 0) PadMapping::Set(port, control, {});
}

void DrawMappingSettings(const std::vector<PadMapping::ConnectedPad>& pads) {
    ImGui::SeparatorText("Button mapping");
    std::vector<std::string> devices{"Keyboard and mouse"};
    std::vector<int> ports{-1};
    for (int port = 0; port < PAD_CHANMAX; ++port) {
        for (const auto& pad : pads) {
            if (pad.port != port) continue;
            devices.push_back("Port " + std::to_string(port + 1) + ": " + pad.name);
            ports.push_back(port);
        }
    }
    auto current = std::find(ports.begin(), ports.end(), g_mappedPort);
    if (current == ports.end()) current = ports.begin();
    g_mappedPort = *current;
    const int picked = DrawChoice("device", "##device", devices, static_cast<size_t>(current - ports.begin()), 300.0f);
    if (picked >= 0) g_mappedPort = ports[static_cast<size_t>(picked)];
    ImGui::SameLine();
    if (ImGui::Button("Restore defaults")) {
        if (g_mappedPort < 0) InputMapping::RestoreDefaults();
        else PadMapping::RestoreDefaults(static_cast<uint32_t>(g_mappedPort));
    }
    MarkTestItem("defaults");
    ImGui::TextDisabled("Click an input and press the new one. An input already in use moves to the new place.");

    // Buttons beside sticks where the window has the room.
    const bool wide = ImGui::GetMainViewport()->Size.x >= 940.0f;
    constexpr size_t kButtons = static_cast<size_t>(InputMapping::Control::StickUp);
    const auto table = [](const char* id, size_t first, size_t last) {
        if (!ImGui::BeginTable(id, g_mappedPort < 0 ? 3 : 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX)) return;
        for (size_t c = first; c < last; ++c) DrawMappingRow(static_cast<InputMapping::Control>(c));
        ImGui::EndTable();
    };
    ImGui::BeginGroup();
    table("##buttons", 0, kButtons);
    ImGui::EndGroup();
    if (wide) ImGui::SameLine(0.0f, 24.0f);
    ImGui::BeginGroup();
    table("##sticks", kButtons, InputMapping::kControlCount);
    if (g_mappedPort < 0) {
        const int button = DrawChoice("camera", "+ mouse move: C-stick",
                                      {"Off", "Hold Mouse Left", "Hold Mouse Middle", "Hold Mouse Right", "Hold Mouse Side 1", "Hold Mouse Side 2"},
                                      static_cast<size_t>(InputMapping::CameraDragButton()), 190.0f);
        if (button >= 0) InputMapping::SetCameraDragButton(button);
    }
    ImGui::EndGroup();
}

void DrawButtonIconSetting() {
    ImGui::SeparatorText("Button icons in the game");
    static constexpr const char* kValues[] = {"auto", "keyboard", "xbox", "playstation", "switch", "steam", "gamecube"};
    const std::string setting = ButtonPrompts::Setting();
    const auto current = std::find(std::begin(kValues), std::end(kValues), setting);
    const int picked = DrawChoice("icons", "##icons",
                                  {"Automatic (device used last)", "Keyboard and mouse", "Xbox", "PlayStation", "Nintendo Switch", "Steam Controller", "GameCube (original art)"},
                                  current == std::end(kValues) ? 0 : static_cast<size_t>(current - std::begin(kValues)), 300.0f);
    if (picked >= 0) ButtonPrompts::SetSetting(kValues[picked]);
}

void DrawControllerSettings() {
    const auto pads = PadMapping::Pads();
    DrawPortSettings(pads);
    DrawButtonIconSetting();
    DrawMappingSettings(pads);
    ImGui::Spacing();
    controller_mapping_wizard::DrawSetupList();
    DrawRumbleSettings();
}

void DrawAudioSettings() {
    ImGui::SetNextItemWidth(220.0f);
    if (ImGui::SliderInt("Master", &g_audioVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_audioVolumePercent) / 100.0f;
        AudioBackend::Instance().SetMasterVolume(volume);
        RuntimeConfigFile::SetAudioVolume(volume);
    }
    // Category volumes (audio_categories.h): the AX mixer sorts each voice by where its sound comes from.
    if (ImGui::SliderInt("Music", &g_musicVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_musicVolumePercent) / 100.0f;
        AudioCategories::SetVolume(AudioCategories::Category::Music, volume);
        RuntimeConfigFile::SetMusicVolume(volume);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Background music and the movies' sound.");
    if (ImGui::SliderInt("Sound Effects", &g_soundEffectsVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_soundEffectsVolumePercent) / 100.0f;
        AudioCategories::SetVolume(AudioCategories::Category::Effects, volume);
        RuntimeConfigFile::SetSoundEffectsVolume(volume);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Menu, battle and field sounds.");
    if (ImGui::SliderInt("Voices", &g_voicesVolumePercent, 0, 100, "%d%%")) {
        const float volume = static_cast<float>(g_voicesVolumePercent) / 100.0f;
        AudioCategories::SetVolume(AudioCategories::Category::Voices, volume);
        RuntimeConfigFile::SetVoicesVolume(volume);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Spoken lines.");
    const float labelColumn = ImGui::GetCursorPosX() + ImGui::CalcItemWidth();
    if (ImGui::Checkbox("Mute", &g_audioMuted)) {
        AudioBackend::Instance().SetMuted(g_audioMuted);
        RuntimeConfigFile::SetAudioMuted(g_audioMuted);
    }
    ImGui::SameLine();
    const std::string mute = std::string(KeyBindingName(g_muteHotkey)) + "##mute";
    if (ImGui::Button(mute.c_str(), ImVec2(std::max(60.0f, labelColumn - ImGui::GetCursorPosX()), 0.0f))) {
        BeginRebind(RebindKind::MuteHotkey, "Mute shortcut");
    }
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextUnformatted("Mute shortcut");
    if (ImGui::Checkbox("Mix audio on a worker thread", &g_audioMixWorker)) {
        // Applies at once: SetMixWorkerEnabled waits for a mix in flight before switching.
        AxDspHle::SetMixWorkerEnabled(g_audioMixWorker);
        RuntimeConfigFile::SetAudioMixWorker(g_audioMixWorker);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Mixes the sound beside the game instead of on its thread. Turn this off if you suspect an audio problem.");
    }
}

// The [video] graphics_api values of this platform (RuntimeConfigFile::IsSupportedGraphicsApi) with their names.
struct GraphicsApiChoice {
    const char* configName;
    const char* label;
};
constexpr GraphicsApiChoice kGraphicsApiChoices[] = {
    {"auto", "Automatic"},
#if defined(_WIN32)
    {"d3d12", "Direct3D 12"},
    {"d3d11", "Direct3D 11"},
    {"vulkan", "Vulkan"},
#elif defined(__APPLE__)
    {"metal", "Metal"},
#else
    {"vulkan", "Vulkan"},
#endif
};

void DrawGraphicsApiSetting() {
    const std::string configured = RuntimeConfigFile::GraphicsApi("auto");
    const char* currentLabel = kGraphicsApiChoices[0].label;
    for (const auto& choice : kGraphicsApiChoices) {
        if (configured == choice.configName) {
            currentLabel = choice.label;
        }
    }
    if (ImGui::BeginCombo("Graphics API (restart required)", currentLabel)) {
        for (const auto& choice : kGraphicsApiChoices) {
            const bool selected = configured == choice.configName;
            if (ImGui::Selectable(choice.label, selected)) {
                RuntimeConfigFile::SetGraphicsApi(choice.configName);
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("In use: %s", GraphicsApiDisplayName());
}

const char* MsaaLabel(uint32_t samples) {
    return samples > 1 ? "4x" : "Off";
}

void DrawEdgeSmoothingSetting() {
    const uint32_t configured = RuntimeConfigFile::Msaa();
    if (ImGui::BeginCombo("Edge smoothing (restart required)", MsaaLabel(configured))) {
        for (const uint32_t samples : {1u, 4u}) {
            const bool selected = configured == samples;
            if (ImGui::Selectable(MsaaLabel(samples), selected)) {
                RuntimeConfigFile::SetMsaa(samples);
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Multisample anti-aliasing: smooths the edges of models and thin lines such as ropes.");
    }
    if (configured != g_msaaInUse) {
        ImGui::TextDisabled("In use until the restart: %s", MsaaLabel(g_msaaInUse));
    }
}

void DrawGraphicsSettings() {
    g_displayMode = static_cast<int>(aurora_get_display_mode());
    if (ImGui::BeginCombo("Aspect ratio (restart required)", g_widescreen ? "16:9" : "4:3")) {
        if (ImGui::Selectable("16:9", g_widescreen)) {
            g_widescreen = true;
            RuntimeConfigFile::SetWidescreen(true);
        }
        if (ImGui::Selectable("4:3", !g_widescreen)) {
            g_widescreen = false;
            RuntimeConfigFile::SetWidescreen(false);
        }
        ImGui::EndCombo();
    }
    if (ImGui::Checkbox("Force aspect ratio", &g_forceAspect)) {
        SetMkwForceAspect(g_forceAspect);
        RuntimeConfigFile::SetForceAspect(g_forceAspect);
    }
    ImGui::TextDisabled("Keep the current aspect ratio with black bars when the window has another shape.");
    ImGui::Separator();
    static constexpr const char* kDisplayModes[] = {
        "Windowed",
        "Borderless fullscreen",
        "Exclusive fullscreen",
    };
    if (ImGui::Combo("Display mode", &g_displayMode, kDisplayModes, static_cast<int>(std::size(kDisplayModes)))) {
        const auto mode = static_cast<AuroraDisplayMode>(g_displayMode);
        aurora_set_display_mode(mode);
        const AuroraDisplayMode activeMode = aurora_get_display_mode();
        if (activeMode == mode) {
            RuntimeConfigFile::SetDisplayMode(std::string(kDisplayModeConfigNames[static_cast<size_t>(g_displayMode)]));
        } else {
            g_displayMode = static_cast<int>(activeMode);
        }
    }
    if (g_displayMode == AURORA_DISPLAY_MODE_EXCLUSIVE) {
        ImGui::TextDisabled(
            "Requests the closest native-resolution display mode to the output frame "
            "rate (60 Hz, or the frame interpolation target).");
    }
    constexpr std::array<const char*, 3> kFrameInterpolationModes{
        "Off", "120 FPS", "180 FPS",
    };
    const char* currentFrameInterpolationMode =
        kFrameInterpolationModes[static_cast<size_t>(g_frameInterpolationMode)];
    bool frameInterpolationModeChanged = false;
    if (ImGui::BeginCombo("Frame interpolation (experimental)", currentFrameInterpolationMode)) {
        for (int mode = 0; mode < static_cast<int>(kFrameInterpolationModes.size()); ++mode) {
            const bool selected = g_frameInterpolationMode == mode;
            if (ImGui::Selectable(kFrameInterpolationModes[static_cast<size_t>(mode)], selected)) {
                g_frameInterpolationMode = mode;
                frameInterpolationModeChanged = true;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    if (frameInterpolationModeChanged) {
        GX_SYNC_INLINE();
        const uint32_t targetFps = kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)];
        aurora_set_frame_interpolation_fps(targetFps);
        RuntimeConfigFile::SetFrameInterpolationFps(targetFps);
        LimitResolutionForFrameRate();
        if (aurora_get_display_mode() == AURORA_DISPLAY_MODE_EXCLUSIVE) {
            // Re-apply exclusive mode so the display refresh tracks the new target.
            aurora_set_display_mode(AURORA_DISPLAY_MODE_EXCLUSIVE);
        }
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 380.0f);
    ImGui::TextDisabled("Frame interpolation is experimental, you might find visual artifacts");
    ImGui::PopTextWrapPos();
#if defined(__APPLE__)
    const bool metalFxSupported = aurora_is_metalfx_spatial_supported();
    ImGui::BeginDisabled(!metalFxSupported);
    if (ImGui::Checkbox("MetalFX spatial upscaling", &g_metalFxSpatialUpscaling)) {
        aurora_set_metalfx_spatial(g_metalFxSpatialUpscaling);
        RuntimeConfigFile::SetMetalFxSpatialUpscaling(g_metalFxSpatialUpscaling);
    }
    ImGui::EndDisabled();
    switch (aurora_get_metalfx_status()) {
    case AURORA_METALFX_ACTIVE:
        ImGui::TextDisabled("Active: upscaling the game image before the overlay.");
        break;
    case AURORA_METALFX_NOT_UPSCALING:
        ImGui::TextDisabled("Choose a lower internal resolution to use MetalFX.");
        break;
    case AURORA_METALFX_UNSUPPORTED:
        ImGui::TextDisabled("Requires macOS 13+, Metal, and a MetalFX-capable GPU.");
        break;
    case AURORA_METALFX_ERROR:
        ImGui::TextDisabled("Unavailable after a renderer error; toggle off and on to retry.");
        break;
    case AURORA_METALFX_DISABLED:
        if (metalFxSupported) {
            ImGui::TextDisabled("Render below output resolution for sharper lower-cost output.");
        } else {
            ImGui::TextDisabled("MetalFX spatial upscaling is unavailable on this device.");
        }
        break;
    }
#endif
    DrawEdgeSmoothingSetting();
    if (ImGui::Checkbox("Disable copy filter", &g_disableCopyFilter)) {
        GX_SYNC_INLINE();
        aurora_set_disable_copy_filter(g_disableCopyFilter);
        RuntimeConfigFile::SetDisableCopyFilter(g_disableCopyFilter);
    }
    if (ImGui::Checkbox("Skip draws while shaders compile", &g_skipUnreadyPipelines)) {
        GX_SYNC_INLINE();
        aurora_set_skip_unready_pipelines(g_skipUnreadyPipelines);
        RuntimeConfigFile::SetSkipUnreadyPipelines(g_skipUnreadyPipelines);
    }
    if (ImGui::Checkbox("VSync", &g_vsync)) {
        aurora_enable_vsync(g_vsync);
        RuntimeConfigFile::SetVsync(g_vsync);
    }
    if (ImGui::Checkbox("Show FPS", &g_showFps)) {
        RuntimeConfigFile::SetShowFps(g_showFps);
    }
    bool modelOutline = ModelOutline::Enabled();
    if (ImGui::Checkbox("Outline around models", &modelOutline)) {
        ModelOutline::SetEnabled(modelOutline);
        RuntimeConfigFile::SetModelOutline(modelOutline);
    }
    ImGui::TextDisabled("The game's thin dark line around characters. Off by default.");
    ImGui::Separator();
    DrawGraphicsApiSetting();
}

void DrawFpsOverlay() {
    AuroraPresentTiming presentTiming{};
    aurora_get_present_timing(&presentTiming);
    const uint32_t targetFps = kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)];
    const double refreshRate = aurora_get_display_refresh_rate();
    const bool interpolationInactive = targetFps > 60 && !aurora_display_shows_interpolation();
    const bool unevenPacing =
        !g_vsync && !interpolationInactive && refreshRate > 0.0 && targetFps > refreshRate + 1.0;
    if (!g_showFps && !unevenPacing && !interpolationInactive) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    constexpr float kMargin = 10.0f;
    const float top = g_topBarVisible ? ImGui::GetFrameHeight() + kMargin : kMargin;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - kMargin, top), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.55f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize |
                                         ImGuiWindowFlags_NoDecoration |
                                         ImGuiWindowFlags_NoFocusOnAppearing |
                                         ImGuiWindowFlags_NoInputs |
                                         ImGuiWindowFlags_NoMove |
                                         ImGuiWindowFlags_NoNav |
                                         ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("FPS Overlay", nullptr, kFlags)) {
        if (g_showFps && presentTiming.sampleCount == 0) {
            ImGui::TextUnformatted("FPS: --");
        } else if (g_showFps) {
            // Present timing includes the additional frames produced by
            // interpolation, so this remains the actual displayed FPS.
            ImGui::Text("FPS: %.1f", presentTiming.framesPerSecond);
            // Replay-unsafe frames hold the presented cadence with duplicated
            // slots, so the counter alone reads 180 while the motion on screen
            // is 60 Hz. Surface the divergence instead of hiding it.
            if (presentTiming.effectiveFramesPerSecond <
                presentTiming.framesPerSecond * 0.95) {
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f), "Motion: %.1f",
                                   presentTiming.effectiveFramesPerSecond);
            }
        }
        if (interpolationInactive) {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f),
                               "%u FPS interpolation has no effect on a %.0f Hz display.", targetFps,
                               refreshRate);
        }
        if (unevenPacing) {
            ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.25f, 1.0f),
                               "%u FPS interpolation on a %.0f Hz display without VSync is not smooth.\n"
                               "Enable VSync for smooth motion.",
                               targetFps, refreshRate);
        }
    }
    ImGui::End();
}

void DrawShaderCompilationStatus() {
    const uint32_t queuedPipelines = aurora_get_queued_pipeline_count();
    if (queuedPipelines == 0) {
        return;
    }

    constexpr float kMargin = 10.0f;
    const float top = g_topBarVisible ? ImGui::GetFrameHeight() + kMargin : kMargin;
    ImGui::SetNextWindowPos(ImVec2(kMargin, top), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.55f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(7.0f, 4.0f));
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Shader Compilation Status", nullptr, kFlags)) {
        ImGui::SetWindowFontScale(0.85f);
        ImGui::Text("%u shader%s compiling", queuedPipelines, queuedPipelines == 1 ? "" : "s");
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void DrawStartupScreen() {
    if (!StartupScreenVisible()) {
        return;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->Size, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 255));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoFocusOnAppearing |
                                        ImGuiWindowFlags_NoInputs |
                                        ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("One Piece: Grand Recompilation Startup", nullptr, kFlags)) {
        ImGui::SetWindowFontScale(1.25f);
        constexpr const char* kTitle = "One Piece: Grand Recompilation";
        const ImVec2 titleSize = ImGui::CalcTextSize(kTitle);
        const float titleX = std::max(0.0f, (viewport->Size.x - titleSize.x) * 0.5f);
        const float startY = std::max(0.0f, (viewport->Size.y - titleSize.y) * 0.5f);
        ImGui::SetCursorPos(ImVec2(titleX, startY));
        ImGui::TextUnformatted(kTitle);
        float nextY = startY + titleSize.y + 12.0f;
        if (g_bootShaderNotice && !g_bootShadersReady.load(std::memory_order_relaxed)) {
            ImGui::SetWindowFontScale(0.9f);
            char line[96];
            std::snprintf(line, sizeof(line), "Compiling shaders, please hold on: %u remaining",
                          aurora_get_queued_pipeline_count());
            const float lineX = std::max(0.0f, (viewport->Size.x - ImGui::CalcTextSize(line).x) * 0.5f);
            ImGui::SetCursorPos(ImVec2(lineX, startY + titleSize.y * 1.8f));
            ImGui::TextUnformatted(line);
            nextY = ImGui::GetCursorPosY() + 4.0f;
        }
        constexpr const char* kHint = "Press F10 to open settings";
        ImGui::SetWindowFontScale(0.8f);
        const ImVec2 hintSize = ImGui::CalcTextSize(kHint);
        ImGui::SetCursorPos(ImVec2(std::max(0.0f, (viewport->Size.x - hintSize.x) * 0.5f), nextY));
        ImGui::TextUnformatted(kHint);
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void UpdateBootShaderState() {
    if (g_bootShadersReady.load(std::memory_order_relaxed)) {
        return;
    }
    const auto now = Clock::now();
    if (g_bootShaderWaitStart == Clock::time_point{}) {
        g_bootShaderWaitStart = now;
    }
    const uint32_t queued = aurora_get_queued_pipeline_count();
    g_bootShaderNotice |= queued > kBootShaderNoticeThreshold;
    if (queued == 0 || now - g_bootShaderWaitStart > kBootShaderWaitLimit) {
        g_bootShadersReady.store(true, std::memory_order_release);
    }
}

void DrawExitPrompt() {
    constexpr const char* kTitle = "Exit";
    if (g_exitPromptOpen && !ImGui::IsPopupOpen(kTitle)) ImGui::OpenPopup(kTitle);
    if (!ImGui::BeginPopupModal(kTitle, &g_exitPromptOpen, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Quit the game?");
    if (ImGui::Button("Exit", ImVec2(120.0f, 0.0f))) ExitForAuroraWindowClose();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f))) g_exitPromptOpen = false;
    if (!g_exitPromptOpen) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void DrawTopBar() {
    if (!g_topBarVisible) {
        return;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::GetBackgroundDrawList()->AddRectFilled(viewport->Pos,
        ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y),
        IM_COL32(0, 0, 0, 70));
    constexpr float kHintMargin = 10.0f;
    ImGui::SetNextWindowPos(ImVec2(viewport->Pos.x + viewport->Size.x * 0.5f,
                                 viewport->Pos.y + ImGui::GetFrameHeight() + kHintMargin),
                            ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.55f);
    if (ImGui::Begin("Settings input hint", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoFocusOnAppearing)) {
        for (const char* line : {"Settings open - game controls disabled.",
                                 "Press F10 to return to the game."}) {
            ImGui::SetCursorPosX((ImGui::GetWindowWidth() - ImGui::CalcTextSize(line).x) * 0.5f);
            ImGui::TextUnformatted(line);
        }
    }
    ImGui::End();
    if (!ImGui::BeginMainMenuBar()) return;

    ImGui::TextUnformatted("One Piece: Grand Recompilation");
    ImGui::Separator();
    const auto resolutionIt = std::find_if(kResolutions.begin(), kResolutions.end(), [](const ResolutionItem& item) {
        return std::fabs(item.scale - g_resolutionScale) < 0.001f;
    });
    const char* resolutionLabel = resolutionIt != kResolutions.end() ? resolutionIt->label : "Custom";
    const std::string resolutionMenuLabel = std::string("Resolution: ") + resolutionLabel;
    if (ImGui::BeginMenu(resolutionMenuLabel.c_str())) {
        for (const auto& resolution : kResolutions) {
            const bool selected = std::fabs(resolution.scale - g_resolutionScale) < 0.001f;
            const bool disabled = IsHighFrameRateMode() && IsHighResolutionScale(resolution.scale);
            ImGui::BeginDisabled(disabled);
            const bool clicked = ImGui::MenuItem(resolution.label, nullptr, selected);
            ImGui::EndDisabled();
            if (clicked) {
                SetResolutionScale(resolution.scale);
            }
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Graphics")) {
        DrawGraphicsSettings();
        ImGui::EndMenu();
    }

    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, viewport->Size.y - ImGui::GetFrameHeight() - 8.0f));
    const ImVec2 controlsLabel = ImGui::GetCursorScreenPos();
    const bool controlsOpen = ImGui::BeginMenu("Controls");
    if (g_testItemsEnabled) {
        g_testItems["menu.controls"] = ImVec2(controlsLabel.x + 25.0f, viewport->Pos.y + ImGui::GetFrameHeight() * 0.5f);
    }
    if (controlsOpen) {
        DrawControllerSettings();
        // Nest capture under this menu so opening/closing the modal preserves
        // the settings popup and its current port and scroll position.
        DrawRebindPrompt();
        ImGui::EndMenu();
    }

    const std::string audioLabel = g_audioMuted
        ? "Audio: Muted"
        : "Audio: " + std::to_string(g_audioVolumePercent) + "%";
    // Keep the popup ID stable while the Master slider changes the visible
    // label. Without the ### suffix, ImGui treats every new percentage as a
    // different menu and closes the popup on the first drag update.
    const std::string audioMenuLabel = audioLabel + "###AudioSettingsMenu";
    if (ImGui::BeginMenu(audioMenuLabel.c_str())) {
        DrawAudioSettings();
        DrawRebindPrompt();
        ImGui::EndMenu();
    }

    // F10 > Mods (mods_page.h). The popup id stays the same while "*" marks changes that wait for a restart.
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, viewport->Size.y - ImGui::GetFrameHeight() - 8.0f));
    const ImVec2 modsLabel = ImGui::GetCursorScreenPos();
    const bool modsOpen = ImGui::BeginMenu(mods_page::Changed() ? "Mods*###ModsMenu" : "Mods###ModsMenu");
    if (g_testItemsEnabled) {
        g_testItems["menu.mods"] = ImVec2(modsLabel.x + 18.0f, viewport->Pos.y + ImGui::GetFrameHeight() * 0.5f);
    }
    if (modsOpen) {
        mods_page::Draw();
        ImGui::EndMenu();
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    const float hideWidth = ImGui::CalcTextSize("Hide (F10)").x + style.FramePadding.x * 2.0f;
    const float exitWidth = ImGui::CalcTextSize("X").x + style.FramePadding.x * 2.0f;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),
                                  ImGui::GetWindowWidth() - hideWidth - exitWidth - style.ItemSpacing.x - 8.0f));
    if (ImGui::MenuItem("Hide (F10)")) {
        SetTopBarVisible(false);
    }
    if (ImGui::MenuItem("X")) {
        g_exitPromptOpen = true;
    }
    ImGui::EndMainMenuBar();
}

bool IsToggleKey(const SDL_Event& event, SDL_Scancode code) {
    return event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == code;
}

bool IsMouseActivity(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        return true;
    default:
        return false;
    }
}

// Runs on the thread that pumps SDL events (the same one that calls Draw), so
// the SDL cursor calls are safe here.
void UpdateCursorAutoHide() {
    // The menu pointer (mouse_pointer.h) replaces the system cursor while it is drawn.
    const bool shouldHide = !g_topBarVisible && (Clock::now() - g_lastMouseActivity >= kCursorAutoHideDelay ||
                                                 MousePointer::Shown());
    if (shouldHide == g_cursorHidden) {
        return;
    }
    g_cursorHidden = shouldHide;
    // ImGui_ImplSDL3_NewFrame calls SDL_ShowCursor every frame unless this flag is set.
    if (shouldHide) {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        SDL_HideCursor();
    } else {
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
        SDL_ShowCursor();
    }
}

// Alt+Enter toggles the display mode inside aurora without going through the
// F10 combo, so the active mode is compared against the last persisted one
// every frame and written back on change.
void PersistDisplayModeIfChanged() {
    const int active = static_cast<int>(aurora_get_display_mode());
    if (active == g_displayMode) {
        return;
    }
    g_displayMode = active;
    RuntimeConfigFile::SetDisplayMode(std::string(kDisplayModeConfigNames[static_cast<size_t>(active)]));
}

void ApplyInputBlockState() {
    const bool startup = StartupScreenVisible();
    // Headless, the startup screen does not hold the input: nobody sees it, and it stays up until the boot pipeline list
    // has compiled (kBootShaderWaitLimit), which on a loaded machine outlasts a direct test entry's fight, so a keyboard
    // script (OPGA_INPUT_SCRIPT) reached the game in one run and not in the next (P247). OPGA_PAD_SCRIPT is OR'd in after
    // the block and never saw it.
    const bool blocked = controller_mapping_wizard::IsActive() || g_rebind.active ||
                         g_exitPromptOpen || g_topBarVisible || (startup && !g_headlessRun);
    // Logged on change: the keyboard, mouse and gamepads reach the game only while nothing holds the input (P247).
    static int logged = -1;
    if (static_cast<int>(blocked) != logged) {
        logged = blocked;
        RT_LOGF(RT_TAG_HLE, "PAD: input %s (startup screen %d, shaders ready %d, top bar %d, exit prompt %d, wizard %d, "
                "rebind %d, presented frame %llu)\n", blocked ? "blocked" : "free", startup ? 1 : 0,
                g_bootShadersReady.load(std::memory_order_relaxed) ? 1 : 0, g_topBarVisible ? 1 : 0,
                g_exitPromptOpen ? 1 : 0, controller_mapping_wizard::IsActive() ? 1 : 0, g_rebind.active ? 1 : 0,
                static_cast<unsigned long long>(g_presentedFrame));
    }
    InputBindings::SetInputBlocked(blocked);
}
} // namespace

void InitializeRuntimeSettings() noexcept {
    PAD_HLE_SetRumbleEnabled(g_rumbleEnabled);
    controller_mapping_wizard::LoadPersistedMappings();
    AudioBackend::Instance().SetMasterVolume(static_cast<float>(g_audioVolumePercent) / 100.0f);
    AudioBackend::Instance().SetMuted(g_audioMuted);
    AudioCategories::SetVolume(AudioCategories::Category::Music, static_cast<float>(g_musicVolumePercent) / 100.0f);
    AudioCategories::SetVolume(AudioCategories::Category::Effects,
                               static_cast<float>(g_soundEffectsVolumePercent) / 100.0f);
    AudioCategories::SetVolume(AudioCategories::Category::Voices, static_cast<float>(g_voicesVolumePercent) / 100.0f);
#if defined(__APPLE__)
    aurora_set_metalfx_spatial(g_metalFxSpatialUpscaling);
#endif
    const uint32_t targetFps = kFrameInterpolationTargetFps[static_cast<size_t>(g_frameInterpolationMode)];
    LimitResolutionForFrameRate();
    aurora_set_frame_interpolation_fps(targetFps);
    aurora_set_display_mode(static_cast<AuroraDisplayMode>(g_displayMode));
    g_displayMode = static_cast<int>(aurora_get_display_mode());
    aurora_set_disable_copy_filter(g_disableCopyFilter);
    aurora_set_skip_unready_pipelines(g_skipUnreadyPipelines);
    g_strapInputAccepted.store(false, std::memory_order_relaxed);
    g_startupDismissFrame.store(UINT64_MAX, std::memory_order_relaxed);
    g_bootShadersReady.store(false, std::memory_order_relaxed);
    g_bootShaderNotice = false;
    g_bootShaderWaitStart = {};
    g_startupGoneLogged = false;
    InputBindings::SetInputBlocked(false);
}

void HandleEvents(const AuroraEvent* events) noexcept {
    if (!events) {
        return;
    }
    for (const AuroraEvent* ev = events; ev->type != AURORA_NONE; ++ev) {
        if (ev->type != AURORA_SDL_EVENT) {
            continue;
        }
        // The keyboard and mouse bindings (input_mapping.h) see the event only while
        // the overlay does not hold the input; checked before this event can open or close the overlay.
        if (!InputBindings::InputBlocked()) {
            InputMapping::OnEvent(ev->sdl);
        } else {
            InputMapping::Release();
        }
        controller_mapping_wizard::HandleSdlEvent(ev->sdl);
        MousePointer::OnEvent(ev->sdl);
        if (IsMouseActivity(ev->sdl)) {
            g_lastMouseActivity = Clock::now();
        }
        if (CaptureRebind(ev->sdl)) {
            continue;
        }
        if (!g_rebind.active && IsToggleKey(ev->sdl, SDL_SCANCODE_F10)) {
            SetTopBarVisible(!g_topBarVisible);
            ApplyInputBlockState();
        }
        if (!g_rebind.active && g_muteHotkey != PAD_KEY_INVALID &&
            IsToggleKey(ev->sdl, static_cast<SDL_Scancode>(g_muteHotkey))) {
            g_audioMuted = !g_audioMuted;
            AudioBackend::Instance().SetMuted(g_audioMuted);
            RuntimeConfigFile::SetAudioMuted(g_audioMuted);
        }
        if (!g_rebind.active && IsToggleKey(ev->sdl, SDL_SCANCODE_ESCAPE)) {
            if (g_exitPromptOpen) {
                g_exitPromptOpen = false;
            } else if (g_topBarVisible) {
                SetTopBarVisible(false);
            }
            // With nothing open, Esc belongs to the game (START by default, input_mapping.cpp); the exit prompt stays on
            // the F10 top bar and the window close button.
            ApplyInputBlockState();
        }
    }
}

void RevealTestItem(const char* name) {
    g_revealItem = name;
    g_testItems.erase(name);
}

bool TestItemPosition(const char* name, float& x, float& y) {
    g_revealItem.clear();
    const auto item = g_testItems.find(name);
    if (item == g_testItems.end()) return false;
    x = item->second.x;
    y = item->second.y;
    return true;
}

// Stops any rumble the game left running on the GameCube controller ports before the process ends.
void ReleaseControllers() noexcept {
    for (u32 port = 0; port < PAD_CHANMAX; ++port) {
        PADControlMotor(port, PAD_MOTOR_STOP_HARD);
    }
}

void Draw() noexcept {
    // ImGui is only touched on this thread; the render worker replays a frozen copy.
    PersistDisplayModeIfChanged();
    mods::stage_pages::DrawIndicator(g_topBarVisible || g_exitPromptOpen || controller_mapping_wizard::IsActive() ||
                                     StartupScreenVisible());
    mods::chara_pages::DrawIndicator(g_topBarVisible || g_exitPromptOpen || controller_mapping_wizard::IsActive() ||
                                     StartupScreenVisible());  // phase 6 step 7 (mods/chara_pages.h)
    mods::points::hud::DrawOverlay(g_topBarVisible || g_exitPromptOpen || controller_mapping_wizard::IsActive() ||
                                   StartupScreenVisible());
    mods::support_pages::DrawIndicator(g_topBarVisible || g_exitPromptOpen || controller_mapping_wizard::IsActive() ||
                                       StartupScreenVisible());  // phase 9 step 16 (mods/support_pages.h)
    MousePointer::Draw(g_topBarVisible || g_exitPromptOpen || controller_mapping_wizard::IsActive() ||
                       StartupScreenVisible());
    UpdateCursorAutoHide();
    UpdateBootShaderState();
    if (!StartupScreenVisible()) {
        if (!g_startupGoneLogged) {
            g_startupGoneLogged = true;
            std::fprintf(stderr, "[runtime] startup screen gone (presented frame %llu)\n",
                         static_cast<unsigned long long>(g_presentedFrame));
        }
        DrawShaderCompilationStatus();
    }
    DrawFpsOverlay();
    DrawTopBar();
    DrawExitPrompt();
    controller_mapping_wizard::Draw();
    ApplyInputBlockState();
    DrawStartupScreen();
}

bool StartupScreenVisible() noexcept {
    return !g_strapInputAccepted.load(std::memory_order_acquire) ||
           !g_bootShadersReady.load(std::memory_order_acquire) ||
           g_presentedFrame < g_startupDismissFrame.load(std::memory_order_relaxed);
}

void SetHeadless(bool headless) noexcept { g_headlessRun = headless; }

void NotifyStrapInputAccepted() noexcept {
    bool expected = false;
    if (g_strapInputAccepted.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        g_startupDismissFrame.store(g_presentedFrame + kStrapTransitionCoverFrames,
                                    std::memory_order_release);
    }
}

void AdvancePresentedFrame() noexcept { ++g_presentedFrame; }
} // namespace settings_overlay
