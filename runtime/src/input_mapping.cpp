// input_mapping.cpp - keyboard and mouse bindings (see input_mapping.h).
#include "input_mapping.h"

#include "runtime_config.h"
#include "runtime_log.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_stdinc.h>
#include <dolphin/pad.h>

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdlib>

namespace InputMapping {
namespace {

struct ControlInfo {
    const char* name;
    const char* key;
    uint16_t button;
};
constexpr std::array<ControlInfo, kControlCount> kControls{{
    {"A", "a", PAD_BUTTON_A},
    {"B", "b", PAD_BUTTON_B},
    {"X", "x", PAD_BUTTON_X},
    {"Y", "y", PAD_BUTTON_Y},
    {"Z", "z", PAD_TRIGGER_Z},
    {"L", "l", PAD_TRIGGER_L},
    {"R", "r", PAD_TRIGGER_R},
    {"START", "start", PAD_BUTTON_START},
    {"D-pad up", "dpad_up", PAD_BUTTON_UP},
    {"D-pad down", "dpad_down", PAD_BUTTON_DOWN},
    {"D-pad left", "dpad_left", PAD_BUTTON_LEFT},
    {"D-pad right", "dpad_right", PAD_BUTTON_RIGHT},
    {"Control stick up", "stick_up", 0},
    {"Control stick down", "stick_down", 0},
    {"Control stick left", "stick_left", 0},
    {"Control stick right", "stick_right", 0},
    {"C-stick up", "cstick_up", 0},
    {"C-stick down", "cstick_down", 0},
    {"C-stick left", "cstick_left", 0},
    {"C-stick right", "cstick_right", 0},
}};

constexpr const char* kMouseButtons[] = {"", "Mouse Left", "Mouse Middle", "Mouse Right", "Mouse Side 1", "Mouse Side 2"};
constexpr const char* kDirections[] = {"Up", "Down", "Left", "Right"};

constexpr HostInput Key(SDL_Scancode code) { return {HostInput::Kind::Key, code}; }
constexpr HostInput Mouse(int button) { return {HostInput::Kind::MouseButton, button}; }
constexpr HostInput Wheel(Direction d) { return {HostInput::Kind::Wheel, d}; }

Bindings g_bindings = Defaults();
int g_port = 0;
int g_cameraButton = SDL_BUTTON_MIDDLE;
uint32_t g_generation = 1;

constexpr int kWheelReads = 3;           // one notch = the control held for 3 PADReads (one per frame), then 3 released
constexpr float kDragFullTilt = 100.0f;  // pixels from where the drag began = full tilt

// What is held right now. `tapped` keeps an input that went down and up between two PADReads for one read.
struct HeldState {
    std::bitset<SDL_SCANCODE_COUNT> keys, tappedKeys;
    std::bitset<8> buttons, tappedButtons;
    std::array<int, 4> wheelQueue{};
    int wheelDirection = 0;
    int wheelPulse = 0;  // > 0: held for this many more reads; < 0: gap before the next notch
    float dragX = 0, dragY = 0;
    uint32_t leftClicks = 0;
} g_held;

// The menu pointer's hold on the left button (SetLeftButtonCaptured) and the buttons it presses (InjectButtons). Set and
// read on the game thread, around PADRead.
bool g_leftCaptured = false;
bool g_leftIgnored = false;  // captured now, or a press that began while captured and is still held
uint16_t g_injected = 0;
int g_injectedReads = 0;

bool Pressed(HostInput input)
{
    switch (input.kind) {
    case HostInput::Kind::Key: return g_held.keys[input.code] || g_held.tappedKeys[input.code];
    case HostInput::Kind::MouseButton:
        if (input.code == SDL_BUTTON_LEFT && g_leftIgnored) return false;
        return g_held.buttons[input.code] || g_held.tappedButtons[input.code];
    case HostInput::Kind::Wheel: return g_held.wheelPulse > 0 && g_held.wheelDirection == input.code;
    case HostInput::Kind::None: break;
    }
    return false;
}

bool Pressed(Control control)
{
    const auto& inputs = g_bindings[static_cast<size_t>(control)];
    return std::any_of(inputs.begin(), inputs.end(), [](HostInput input) { return Pressed(input); });
}

void AdvanceWheel()
{
    if (g_held.wheelPulse == 0) {
        for (int d = 0; d < 4; ++d) {
            if (g_held.wheelQueue[d] == 0) continue;
            --g_held.wheelQueue[d];
            g_held.wheelDirection = d;
            g_held.wheelPulse = kWheelReads;
            break;
        }
    }
}

void FinishRead()
{
    g_held.tappedKeys.reset();
    g_held.tappedButtons.reset();
    if (g_held.wheelPulse > 0 && --g_held.wheelPulse == 0) g_held.wheelPulse = -kWheelReads;
    else if (g_held.wheelPulse < 0) ++g_held.wheelPulse;
}

void SaveControl(Control control)
{
    std::string value = "[";
    for (const HostInput input : g_bindings[static_cast<size_t>(control)]) {
        if (!input) continue;
        if (value.size() > 1) value += ", ";
        value += RuntimeConfigFile::FormatString(InputName(input));
    }
    RuntimeConfigFile::WriteSetting("keyboard", ControlConfigKey(control), value + "]");
    ++g_generation;
}

} // namespace

const char* ControlName(Control control) { return kControls[static_cast<size_t>(control)].name; }
const char* ControlConfigKey(Control control) { return kControls[static_cast<size_t>(control)].key; }
uint16_t ControlButton(Control control) { return kControls[static_cast<size_t>(control)].button; }

std::string InputName(HostInput input)
{
    switch (input.kind) {
    case HostInput::Kind::Key: {
        const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(input.code));
        return name != nullptr && *name != '\0' ? name : "Key " + std::to_string(input.code);
    }
    case HostInput::Kind::MouseButton: return kMouseButtons[input.code];
    case HostInput::Kind::Wheel: return std::string("Wheel ") + kDirections[input.code];
    case HostInput::Kind::None: break;
    }
    return {};
}

HostInput ParseInput(std::string_view text)
{
    const std::string name{text};
    if (name.empty()) return {};
    for (int b = 1; b < static_cast<int>(std::size(kMouseButtons)); ++b) {
        if (SDL_strcasecmp(name.c_str(), kMouseButtons[b]) == 0) return Mouse(b);
    }
    for (int d = 0; d < 4; ++d) {
        if (SDL_strcasecmp(name.c_str(), InputName(Wheel(static_cast<Direction>(d))).c_str()) == 0) return Wheel(static_cast<Direction>(d));
    }
    if (const SDL_Scancode code = SDL_GetScancodeFromName(name.c_str()); code != SDL_SCANCODE_UNKNOWN) return Key(code);
    if (name.rfind("Key ", 0) == 0) {
        const int code = std::atoi(name.c_str() + 4);
        if (code > 0 && code < SDL_SCANCODE_COUNT) return Key(static_cast<SDL_Scancode>(code));
    }
    return {};
}

// A (accept, first attack chain), B (back, throw), X (second attack chain), Y (jump), L (super / support attacks),
// R (range attacks); the wheel moves through lists, dragging with the middle button held turns the camera.
Bindings Defaults()
{
    Bindings b{};
    const auto set = [&](Control c, HostInput first, HostInput second = {}) { b[static_cast<size_t>(c)] = {first, second}; };
    set(Control::A, Mouse(SDL_BUTTON_LEFT));
    set(Control::B, Mouse(SDL_BUTTON_RIGHT));
    set(Control::X, Key(SDL_SCANCODE_F));
    set(Control::Y, Key(SDL_SCANCODE_SPACE));
    set(Control::Z, Key(SDL_SCANCODE_TAB));
    set(Control::L, Key(SDL_SCANCODE_Q));
    set(Control::R, Key(SDL_SCANCODE_E));
    set(Control::Start, Key(SDL_SCANCODE_RETURN), Key(SDL_SCANCODE_ESCAPE));
    set(Control::DpadUp, Key(SDL_SCANCODE_UP), Wheel(Up));
    set(Control::DpadDown, Key(SDL_SCANCODE_DOWN), Wheel(Down));
    set(Control::DpadLeft, Key(SDL_SCANCODE_LEFT));
    set(Control::DpadRight, Key(SDL_SCANCODE_RIGHT));
    set(Control::StickUp, Key(SDL_SCANCODE_W));
    set(Control::StickDown, Key(SDL_SCANCODE_S));
    set(Control::StickLeft, Key(SDL_SCANCODE_A));
    set(Control::StickRight, Key(SDL_SCANCODE_D));
    set(Control::CStickUp, Key(SDL_SCANCODE_I));
    set(Control::CStickDown, Key(SDL_SCANCODE_K));
    set(Control::CStickLeft, Key(SDL_SCANCODE_J));
    set(Control::CStickRight, Key(SDL_SCANCODE_L));
    return b;
}

void Load()
{
    const auto& config = RuntimeConfigFile::Get();
    g_bindings = Defaults();
    for (size_t c = 0; c < kControlCount; ++c) {
        const auto saved = config.keyboardBindings.find(kControls[c].key);
        if (saved == config.keyboardBindings.end()) continue;
        g_bindings[c] = {};
        size_t slot = 0;
        for (const std::string& name : saved->second) {
            const HostInput input = ParseInput(name);
            if (!input) {
                RT_LOG(RT_TAG_CONFIG) << "keyboard." << kControls[c].key << ": unknown input \"" << name << "\"" << std::endl;
            } else if (slot < kSlots) {
                g_bindings[c][slot++] = input;
            }
        }
    }
    g_port = std::clamp(config.keyboardPort.value_or(1), 0, PAD_CHANMAX) - 1;
    if (config.keyboardCameraDrag) {
        const HostInput input = ParseInput(*config.keyboardCameraDrag);
        g_cameraButton = input.kind == HostInput::Kind::MouseButton ? input.code : 0;
    }
    ++g_generation;
}

const Bindings& Get() { return g_bindings; }

void Set(Control control, size_t slot, HostInput input)
{
    if (input) {
        for (size_t c = 0; c < kControlCount; ++c) {
            bool changed = false;
            for (size_t s = 0; s < kSlots; ++s) {
                if (g_bindings[c][s] != input || (c == static_cast<size_t>(control) && s == slot)) continue;
                g_bindings[c][s] = {};
                changed = true;
            }
            if (changed && c != static_cast<size_t>(control)) SaveControl(static_cast<Control>(c));
        }
        if (input == Mouse(g_cameraButton)) SetCameraDragButton(0);
    }
    g_bindings[static_cast<size_t>(control)][slot] = input;
    SaveControl(control);
}

void RestoreDefaults()
{
    g_bindings = Defaults();
    for (size_t c = 0; c < kControlCount; ++c) SaveControl(static_cast<Control>(c));
    SetCameraDragButton(SDL_BUTTON_MIDDLE);
    Release();
}

int Port() { return g_port; }

void SetPort(int port)
{
    g_port = std::clamp(port, -1, PAD_CHANMAX - 1);
    RuntimeConfigFile::WriteSetting("keyboard", "port", std::to_string(g_port + 1));
    ++g_generation;
}

int CameraDragButton() { return g_cameraButton; }

void SetCameraDragButton(int button)
{
    g_cameraButton = button >= 1 && button <= 5 ? button : 0;
    g_held.dragX = g_held.dragY = 0;
    RuntimeConfigFile::WriteSetting("keyboard", "camera_drag",
                                    RuntimeConfigFile::FormatString(kMouseButtons[g_cameraButton]));
    ++g_generation;
}

uint32_t Generation() { return g_generation; }

HostInput FromEvent(const SDL_Event& event)
{
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
        if (!event.key.repeat && event.key.scancode > SDL_SCANCODE_UNKNOWN && event.key.scancode < SDL_SCANCODE_COUNT) {
            return Key(event.key.scancode);
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.button >= 1 && event.button.button <= 5) return Mouse(event.button.button);
        break;
    case SDL_EVENT_MOUSE_WHEEL: {
        const float flip = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
        if (event.wheel.y != 0) return Wheel(event.wheel.y * flip > 0 ? Up : Down);
        if (event.wheel.x != 0) return Wheel(event.wheel.x * flip > 0 ? Right : Left);
        break;
    }
    default: break;
    }
    return {};
}

void OnEvent(const SDL_Event& event)
{
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (event.key.scancode <= SDL_SCANCODE_UNKNOWN || event.key.scancode >= SDL_SCANCODE_COUNT) break;
        if (event.key.down && !event.key.repeat) g_held.tappedKeys.set(event.key.scancode);
        // A repeat of a key that was already down when the overlay closed must not press it.
        if (!event.key.repeat) g_held.keys.set(event.key.scancode, event.key.down);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.button < 1 || event.button.button > 5) break;
        g_held.buttons.set(event.button.button, event.button.down);
        if (event.button.down) g_held.tappedButtons.set(event.button.button);
        if (event.button.button == g_cameraButton) g_held.dragX = g_held.dragY = 0;
        if (event.button.button == SDL_BUTTON_LEFT && event.button.down) ++g_held.leftClicks;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (g_cameraButton != 0 && g_held.buttons[g_cameraButton]) {
            g_held.dragX = std::clamp(g_held.dragX + event.motion.xrel, -kDragFullTilt, kDragFullTilt);
            g_held.dragY = std::clamp(g_held.dragY + event.motion.yrel, -kDragFullTilt, kDragFullTilt);
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL: {
        const HostInput input = FromEvent(event);
        if (!input) break;
        const float turned = input.code == Up || input.code == Down ? event.wheel.y : event.wheel.x;
        const int notches = std::max(1, static_cast<int>(std::lround(std::fabs(turned))));
        auto& queue = g_held.wheelQueue;
        // Turning back drops what is still queued the other way.
        queue[input.code ^ 1] = 0;
        queue[input.code] = std::min(queue[input.code] + notches, 8);
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        Release();
        break;
    default: break;
    }
}

void Release()
{
    const uint32_t clicks = g_held.leftClicks;
    g_held = {};
    g_held.leftClicks = clicks;
}

uint32_t LeftClicks() { return g_held.leftClicks; }

void SetLeftButtonCaptured(bool captured) { g_leftCaptured = captured; }

void InjectButtons(uint16_t buttons, int reads)
{
    g_injected = buttons;
    g_injectedReads = reads;
}

bool Apply(PADStatus& status)
{
    AdvanceWheel();
    const bool leftDown = g_held.buttons[SDL_BUTTON_LEFT] || g_held.tappedButtons[SDL_BUTTON_LEFT];
    g_leftIgnored = g_leftCaptured || (g_leftIgnored && leftDown);
    bool used = false;
    if (g_injectedReads > 0) {
        status.button |= g_injected;
        // L and R all the way down, as a key does: the game reads the analog travel beside the click.
        if ((g_injected & PAD_TRIGGER_L) != 0) status.triggerL = 255;
        if ((g_injected & PAD_TRIGGER_R) != 0) status.triggerR = 255;
        used = true;
        if (--g_injectedReads == 0) g_injected = 0;
    }
    for (size_t c = 0; c < static_cast<size_t>(Control::StickUp); ++c) {
        if (!Pressed(static_cast<Control>(c))) continue;
        status.button |= kControls[c].button;
        used = true;
    }
    // A key holds L and R all the way down: the game reads the analog travel beside the click.
    if (Pressed(Control::L)) status.triggerL = 255;
    if (Pressed(Control::R)) status.triggerR = 255;
    const auto tilt = [&](Control positive, Control negative, float drag, s8& axis) {
        const int keys = (Pressed(positive) ? 127 : 0) - (Pressed(negative) ? 127 : 0);
        const int dragged = static_cast<int>(std::lround(std::clamp(drag / kDragFullTilt, -1.0f, 1.0f) * 127.0f));
        const int mine = std::abs(keys) > std::abs(dragged) ? keys : dragged;
        if (mine != 0) used = true;
        if (std::abs(mine) > std::abs(axis)) axis = static_cast<s8>(mine);
    };
    tilt(Control::StickRight, Control::StickLeft, 0, status.stickX);
    tilt(Control::StickUp, Control::StickDown, 0, status.stickY);
    tilt(Control::CStickRight, Control::CStickLeft, g_held.dragX, status.substickX);
    tilt(Control::CStickUp, Control::CStickDown, -g_held.dragY, status.substickY);  // screen y grows downward
    FinishRead();
    return used;
}

} // namespace InputMapping
