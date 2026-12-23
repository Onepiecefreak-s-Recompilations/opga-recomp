// pad_mapping.cpp - gamepad bindings on aurora's PAD layer (see pad_mapping.h).
#include "pad_mapping.h"

#include "runtime_log.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_joystick.h>
#include <SDL3/SDL_mouse.h>
#include <dolphin/pad.h>

#include <algorithm>
#include <cstring>

namespace PadMapping {
namespace {

using Kind = PadInput::Kind;

constexpr int kAxisPressed = 16384;  // half way

bool IsTrigger(int axis) { return axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER; }

int PadAxis(Control control)
{
    switch (control) {
    case Control::StickUp: return PAD_AXIS_LEFT_Y_POS;
    case Control::StickDown: return PAD_AXIS_LEFT_Y_NEG;
    case Control::StickLeft: return PAD_AXIS_LEFT_X_NEG;
    case Control::StickRight: return PAD_AXIS_LEFT_X_POS;
    case Control::CStickUp: return PAD_AXIS_RIGHT_Y_POS;
    case Control::CStickDown: return PAD_AXIS_RIGHT_Y_NEG;
    case Control::CStickLeft: return PAD_AXIS_RIGHT_X_NEG;
    case Control::CStickRight: return PAD_AXIS_RIGHT_X_POS;
    case Control::L: return PAD_AXIS_TRIGGER_L;
    case Control::R: return PAD_AXIS_TRIGGER_R;
    default: return -1;
    }
}

// The click at the end of a trigger, on pads whose triggers have one beside the analog travel (GameCube controllers);
// SDL_GAMEPAD_BUTTON_INVALID on all others.
int TriggerClick(uint32_t port, int axis)
{
    const bool left = axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
    u32 vid = 0, pid = 0;
    PADGetVidPid(port, &vid, &pid);
    if (vid == 0x057E && pid == 0x0337) return left ? SDL_GAMEPAD_BUTTON_MISC3 : SDL_GAMEPAD_BUTTON_MISC4;
    if (vid == 0x057E && pid == 0x2073) return left ? SDL_GAMEPAD_BUTTON_LEFT_SHOULDER : SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    return SDL_GAMEPAD_BUTTON_INVALID;
}

// A trigger click counts as the trigger.
PadInput Normalized(uint32_t port, PadInput input)
{
    if (input.kind != Kind::Button) return input;
    for (const int axis : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}) {
        if (TriggerClick(port, axis) == input.code) return {Kind::Axis, axis, false};
    }
    return input;
}

constexpr u32 kNintendo = 0x057E, kValve = 0x28DE;

// The first Steam Controller (2015; wired, Bluetooth, wireless receiver): trackpads instead of a D-pad and a right stick.
bool IsFirstSteamController(u32 vid, u32 pid)
{
    return vid == kValve && (pid == 0x1101 || pid == 0x1102 || pid == 0x1105 || pid == 0x1106 || pid == 0x1142 || pid == 0x1201 || pid == 0x1202);
}

// The second Steam Controller (USB, Bluetooth, its receivers) and the Steam Deck, which share their buttons.
bool IsSecondSteamController(u32 vid, u32 pid) { return vid == kValve && (pid == 0x1205 || (pid >= 0x1302 && pid <= 0x1305)); }

// SDL reports a finger resting on a stick or a grip of these pads as a button. Nobody presses those on purpose, and
// touching a stick to bind it would bind the touch instead.
bool IsTouchSensor(uint32_t port, int button)
{
    u32 vid = 0, pid = 0;
    PADGetVidPid(port, &vid, &pid);
    return IsSecondSteamController(vid, pid) && button >= SDL_GAMEPAD_BUTTON_MISC3 && button <= SDL_GAMEPAD_BUTTON_MISC6;
}

// The default layouts name inputs that some pads lack (a single Joy-Con has no D-pad, right stick or triggers).
PadInput IfPresent(uint32_t port, PadInput input)
{
    SDL_Gamepad* pad = PadOnPort(port);
    if (pad == nullptr) return input;
    if (input.kind == Kind::Axis && !SDL_GamepadHasAxis(pad, static_cast<SDL_GamepadAxis>(input.code))) return {};
    if (input.kind == Kind::Button && !SDL_GamepadHasButton(pad, static_cast<SDL_GamepadButton>(input.code))) return {};
    return input;
}

PadInput FromAxisMapping(uint32_t port, int padAxis)
{
    u32 count = 0;
    const PADAxisMapping* axes = PADGetAxisMappings(port, &count);
    const auto* mapping = std::find_if(axes, axes + count, [&](const auto& m) { return m.padAxis == padAxis; });
    if (mapping == axes + count) return {};
    if (mapping->nativeAxis.nativeAxis >= 0) {
        return {Kind::Axis, mapping->nativeAxis.nativeAxis, mapping->nativeAxis.sign == AXIS_SIGN_NEGATIVE};
    }
    if (mapping->nativeButton >= 0) return {Kind::Button, mapping->nativeButton, false};
    return {};
}

void SetAxisMapping(uint32_t port, int padAxis, PadInput input)
{
    PADAxisMapping mapping{};
    mapping.padAxis = static_cast<PADAxis>(padAxis);
    mapping.nativeAxis = {input.kind == Kind::Axis ? input.code : -1,
                          input.negative ? AXIS_SIGN_NEGATIVE : AXIS_SIGN_POSITIVE};
    mapping.nativeButton = input.kind == Kind::Button ? input.code : -1;
    PADSetAxisMapping(port, mapping);
}

void Assign(uint32_t port, Control control, PadInput input)
{
    const uint16_t button = InputMapping::ControlButton(control);
    const int padAxis = PadAxis(control);
    if (button == 0) {
        SetAxisMapping(port, padAxis, input);
        return;
    }
    // A cleared button is disabled, not unset: unset L and R fall back to the triggers.
    u32 native = PAD_NATIVE_BUTTON_DISABLED;
    if (input.kind == Kind::Button) native = static_cast<u32>(input.code);
    if (input.kind == Kind::Axis) native = PADEncodeAxisButton(static_cast<u32>(input.code), input.negative);
    if (padAxis >= 0) {
        const int leftClick = TriggerClick(port, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
        if (input.kind == Kind::Axis && IsTrigger(input.code)) {
            // Trigger to trigger keeps the analog travel.
            SetAxisMapping(port, padAxis, input);
            const int click = TriggerClick(port, input.code);
            native = click != SDL_GAMEPAD_BUTTON_INVALID ? static_cast<u32>(click) : PAD_NATIVE_BUTTON_INVALID;
        } else if (leftClick != SDL_GAMEPAD_BUTTON_INVALID) {
            // aurora takes the analog value of these pads from the axis mapping alone.
            SetAxisMapping(port, padAxis, input);
        }
    }
    PADSetButtonMapping(port, {native, button});
}

// Ports whose pad uses the same mapping file as this port's pad (GameCube adapters keep one mapping per port).
std::vector<uint32_t> PortsSharingMapping(uint32_t port)
{
    u32 vid = 0, pid = 0;
    PADGetVidPid(port, &vid, &pid);
    const char* name = PADGetName(port);
    std::vector<uint32_t> ports{port};
    if (name == nullptr || (vid == 0x057E && pid == 0x0337)) return ports;
    for (uint32_t other = 0; other < PAD_CHANMAX; ++other) {
        const char* otherName = other != port ? PADGetName(other) : nullptr;
        if (otherName == nullptr || std::strcmp(name, otherName) != 0) continue;
        u32 otherVid = 0, otherPid = 0;
        PADGetVidPid(other, &otherVid, &otherPid);
        if (vid == otherVid && pid == otherPid) ports.push_back(other);
    }
    return ports;
}

} // namespace

std::vector<ConnectedPad> Pads()
{
    std::vector<ConnectedPad> pads;
    for (uint32_t index = 0; index < PADCount(); ++index) {
        const char* name = PADGetNameForControllerIndex(index);
        int port = -1;
        for (uint32_t p = 0; p < PAD_CHANMAX; ++p) {
            if (PADGetIndexForPort(p) == static_cast<s32>(index)) port = static_cast<int>(p);
        }
        pads.push_back({index, port, name != nullptr && *name != '\0' ? name : "Unknown controller"});
    }
    // aurora's index follows a hash map; the list goes by the order the pads were plugged in.
    std::sort(pads.begin(), pads.end(), [](const ConnectedPad& a, const ConnectedPad& b) {
        return SDL_GetGamepadID(PADGetSDLGamepadForIndex(a.index)) < SDL_GetGamepadID(PADGetSDLGamepadForIndex(b.index));
    });
    return pads;
}

SDL_Gamepad* PadOnPort(uint32_t port)
{
    const s32 index = PADGetIndexForPort(port);
    return index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
}

void MoveToPort(uint32_t index, int port)
{
    int from = -1;
    for (const ConnectedPad& pad : Pads()) {
        if (pad.index == index) from = pad.port;
    }
    if (from == port) return;
    const char* name = PADGetNameForControllerIndex(index);
    const auto log = [&] {
        RT_LOG(RT_TAG_HLE) << "PAD: " << (name != nullptr ? name : "controller") << " moved from port " << from << " to " << port
                           << " (-1 = none)" << std::endl;
    };
    if (port < 0) {
        PADClearPort(static_cast<u32>(from));
        log();
        return;
    }
    const s32 displaced = PADGetIndexForPort(static_cast<u32>(port));
    PADSetPortForIndex(index, static_cast<u32>(port));
    if (displaced >= 0 && from >= 0) PADSetPortForIndex(static_cast<u32>(displaced), static_cast<u32>(from));
    log();
}

namespace {

PadInput Mapped(uint32_t port, Control control)
{
    const uint16_t button = InputMapping::ControlButton(control);
    if (button == 0) return FromAxisMapping(port, PadAxis(control));
    u32 count = 0;
    const PADButtonMapping* buttons = PADGetButtonMappings(port, &count);
    const auto* mapping = std::find_if(buttons, buttons + count, [&](const auto& m) { return m.padButton == button; });
    if (mapping == buttons + count) return {};
    const u32 native = mapping->nativeButton;
    if (PADIsAxisButton(native)) return {Kind::Axis, static_cast<int>(PADAxisButtonAxis(native)), PADAxisButtonNegative(native)};
    if (native < SDL_GAMEPAD_BUTTON_COUNT) return Normalized(port, {Kind::Button, static_cast<int>(native), false});
    // L and R without a button of their own follow the analog triggers.
    if (native == PAD_NATIVE_BUTTON_INVALID && PadAxis(control) >= 0) return FromAxisMapping(port, PadAxis(control));
    return {};
}

} // namespace

PadInput Get(uint32_t port, Control control)
{
    return PADGetName(port) != nullptr ? IfPresent(port, Mapped(port, control)) : PadInput{};
}

void Set(uint32_t port, Control control, PadInput input)
{
    input = Normalized(port, input);
    for (const uint32_t p : PortsSharingMapping(port)) {
        for (size_t c = 0; input && c < InputMapping::kControlCount; ++c) {
            const Control other = static_cast<Control>(c);
            if (other != control && Get(p, other) == input) Assign(p, other, {});
        }
        Assign(p, control, input);
    }
    PADSerializeMappings();
    RT_LOG(RT_TAG_HLE) << "PAD: port " << port << " " << InputMapping::ControlName(control) << " = "
                       << (input ? InputName(input) : "nothing") << std::endl;
}

void RestoreDefaults(uint32_t port)
{
    for (const uint32_t p : PortsSharingMapping(port)) PADRestoreDefaultMapping(p);
    PADSerializeMappings();
}

std::string InputName(PadInput input)
{
    if (input.kind == Kind::Button) {
        const char* name = SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(input.code));
        return name != nullptr ? name : "button" + std::to_string(input.code);
    }
    if (input.kind == Kind::Axis) {
        const char* name = SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(input.code));
        std::string text = name != nullptr ? name : "axis" + std::to_string(input.code);
        return IsTrigger(input.code) ? text : text + (input.negative ? "-" : "+");
    }
    return {};
}

PadInput FromEvent(uint32_t port, const SDL_Event& event)
{
    SDL_Gamepad* pad = PadOnPort(port);
    if (pad == nullptr) return {};
    const SDL_JoystickID id = SDL_GetGamepadID(pad);
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.gbutton.which == id) {
        if (IsTouchSensor(port, event.gbutton.button)) return {};
        return Normalized(port, {Kind::Button, event.gbutton.button, false});
    }
    if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && event.gaxis.which == id &&
        std::abs(static_cast<int>(event.gaxis.value)) >= kAxisPressed) {
        return {Kind::Axis, event.gaxis.axis, event.gaxis.value < 0};
    }
    return {};
}

Control LeftClickControl()
{
    const InputMapping::HostInput left{InputMapping::HostInput::Kind::MouseButton, SDL_BUTTON_LEFT};
    const auto& bindings = InputMapping::Get();
    for (size_t c = 0; c < bindings.size(); ++c) {
        if (std::find(bindings[c].begin(), bindings[c].end(), left) != bindings[c].end()) return static_cast<Control>(c);
    }
    return Control::A;
}

namespace {

uint32_t g_leftClickPresses = 0;

bool Held(const PADStatus& status, Control control)
{
    constexpr int kStick = 50, kTrigger = 100;
    if (status.err != PAD_ERR_NONE) return false;
    switch (control) {
    case Control::StickUp: return status.stickY > kStick;
    case Control::StickDown: return status.stickY < -kStick;
    case Control::StickLeft: return status.stickX < -kStick;
    case Control::StickRight: return status.stickX > kStick;
    case Control::CStickUp: return status.substickY > kStick;
    case Control::CStickDown: return status.substickY < -kStick;
    case Control::CStickLeft: return status.substickX < -kStick;
    case Control::CStickRight: return status.substickX > kStick;
    case Control::L: return (status.button & PAD_TRIGGER_L) != 0 || status.triggerL > kTrigger;
    case Control::R: return (status.button & PAD_TRIGGER_R) != 0 || status.triggerR > kTrigger;
    default: return (status.button & InputMapping::ControlButton(control)) != 0;
    }
}

} // namespace

void NoteLeftClickButton(const PADStatus* status, bool counts)
{
    static bool held[PAD_CHANMAX] = {};
    const Control control = LeftClickControl();
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
        const bool now = Held(status[port], control);
        if (now && !held[port] && counts) ++g_leftClickPresses;
        held[port] = now;
    }
}

uint32_t LeftClickPresses() { return g_leftClickPresses; }

const char* IconStyle(uint32_t port)
{
    SDL_Gamepad* pad = PadOnPort(port);
    if (pad == nullptr) return "xbox";
    u32 vid = 0, pid = 0;
    PADGetVidPid(port, &vid, &pid);
    if (vid == kNintendo && (pid == 0x0337 || pid == 0x2073)) return "gc";
    // The Switch 2 Pro and a pair of Joy-Con 2: SDL's driver reports the grip's GR and GL for the pair, never SL and SR.
    if (vid == kNintendo && (pid == 0x2069 || pid == 0x2068)) return "switch2";
    if (IsFirstSteamController(vid, pid)) return "steam1";
    if (IsSecondSteamController(vid, pid)) return "steam2";
    switch (SDL_GetGamepadType(pad)) {
    case SDL_GAMEPAD_TYPE_XBOX360: return "xbox360";
    case SDL_GAMEPAD_TYPE_PS3: return "ps3";
    case SDL_GAMEPAD_TYPE_PS4: return "ps4";
    case SDL_GAMEPAD_TYPE_PS5: return "ps5";
    case SDL_GAMEPAD_TYPE_GAMECUBE: return "gc";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: return "switch";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT: return "switchleft";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT: return "switchright";
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return "switchpair";
    default: return "xbox";
    }
}

} // namespace PadMapping
