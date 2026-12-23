#pragma once

#include "input_mapping.h"

#include <SDL3/SDL_gamepad.h>

#include <string>
#include <vector>

// Gamepad bindings for the F10 Controls page and the button icons, on top of aurora's PAD layer. aurora keeps one
// mapping file per controller model (<name>_<vid>_<pid>.controller) and the port of each pad (controller_ports.dat)
// beside Config.toml. One control holds one input of the pad: a button, a trigger or a stick direction.
namespace PadMapping {

using InputMapping::Control;

struct PadInput {
    enum class Kind : uint8_t { None, Button, Axis };
    Kind kind = Kind::None;
    int code = 0;           // SDL_GamepadButton or SDL_GamepadAxis
    bool negative = false;  // Axis: the direction towards the minimum (left, up)
    bool operator==(const PadInput&) const = default;
    explicit operator bool() const { return kind != Kind::None; }
};

struct ConnectedPad {
    uint32_t index;  // aurora's controller index
    int port;        // 0-3, -1 = none
    std::string name;
};

std::vector<ConnectedPad> Pads();
SDL_Gamepad* PadOnPort(uint32_t port);
// Moves a pad to a port (-1 = none). A pad that was there takes the port this one leaves.
void MoveToPort(uint32_t index, int port);

PadInput Get(uint32_t port, Control control);
// Binds input to the control and takes it away from any other control of the pad.
void Set(uint32_t port, Control control, PadInput input);
void RestoreDefaults(uint32_t port);

std::string InputName(PadInput input);  // SDL's name: "a", "leftshoulder", "lefttrigger", "leftx-"

// The input an SDL event of this port's pad stands for: a button going down, a stick or trigger past half way.
PadInput FromEvent(uint32_t port, const SDL_Event& event);

// The icon family of the pad on a port: "xbox360", "xbox", "ps3", "ps4", "ps5", "gc", "switch" (Pro Controller),
// "switch2" (Switch 2 Pro, a pair of Joy-Con 2), "switchpair", "switchleft", "switchright" (Joy-Cons, one alone held sideways), "steam1" (the
// 2015 Steam Controller), "steam2" (the second Steam Controller and the Steam Deck). Unknown pads: "xbox".
const char* IconStyle(uint32_t port);

// The gamepad button that does what the left mouse button does: the one mapped to the same GameCube control (A by
// default, and when the left mouse button is not mapped).
Control LeftClickControl();
// Once per PADRead with what the gamepads alone gave: counts the presses of that button on any port. `counts` = false
// while the overlay has the input.
void NoteLeftClickButton(const PADStatus* status, bool counts);
uint32_t LeftClickPresses();  // so far (the credits skip)

} // namespace PadMapping
