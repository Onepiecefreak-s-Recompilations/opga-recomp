// virtual_pads.cpp - emulated controllers for tests (see virtual_pads.h).
#include "virtual_pads.h"

#include "runtime_log.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_joystick.h>

#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace VirtualPads {
namespace {

constexpr Uint32 Bit(int button) { return 1u << button; }

// The controls every pad has: face buttons, back / guide / start, sticks, shoulders, D-pad.
constexpr Uint32 kCommonButtons = (1u << (SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1)) - 1;

struct Model {
    const char* type;
    const char* name;
    Uint16 vendor;
    Uint16 product;
    Uint32 buttons;
    int axes = SDL_GAMEPAD_AXIS_COUNT;  // the first n
};
constexpr Uint32 kPaddles = Bit(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1) | Bit(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1) |
                            Bit(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2) | Bit(SDL_GAMEPAD_BUTTON_LEFT_PADDLE2);
// A Joy-Con held sideways.
constexpr Uint32 kJoyCon = Bit(SDL_GAMEPAD_BUTTON_SOUTH) | Bit(SDL_GAMEPAD_BUTTON_EAST) | Bit(SDL_GAMEPAD_BUTTON_WEST) |
                           Bit(SDL_GAMEPAD_BUTTON_NORTH) | Bit(SDL_GAMEPAD_BUTTON_GUIDE) | Bit(SDL_GAMEPAD_BUTTON_START) |
                           Bit(SDL_GAMEPAD_BUTTON_LEFT_STICK) | Bit(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) | Bit(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);

constexpr Model kModels[] = {
    {"xbox360", "Xbox 360 Controller", 0x045E, 0x028E, kCommonButtons},
    {"xboxone", "Xbox One Controller", 0x045E, 0x02EA, kCommonButtons},
    {"xboxseries", "Xbox Series X Controller", 0x045E, 0x0B12, kCommonButtons | Bit(SDL_GAMEPAD_BUTTON_MISC1)},
    {"ps3", "PS3 Controller", 0x054C, 0x0268, kCommonButtons},
    {"ps4", "PS4 Controller", 0x054C, 0x09CC, kCommonButtons | Bit(SDL_GAMEPAD_BUTTON_TOUCHPAD)},
    {"ps5", "DualSense Wireless Controller", 0x054C, 0x0CE6,
     kCommonButtons | Bit(SDL_GAMEPAD_BUTTON_TOUCHPAD) | Bit(SDL_GAMEPAD_BUTTON_MISC1)},
    // SDL's adapter driver: Z = right shoulder, the clicks at the end of L and R = MISC3 and MISC4.
    {"gamecube", "Nintendo GameCube Controller", 0x057E, 0x0337,
     Bit(SDL_GAMEPAD_BUTTON_SOUTH) | Bit(SDL_GAMEPAD_BUTTON_EAST) | Bit(SDL_GAMEPAD_BUTTON_WEST) |
         Bit(SDL_GAMEPAD_BUTTON_NORTH) | Bit(SDL_GAMEPAD_BUTTON_START) | Bit(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) |
         Bit(SDL_GAMEPAD_BUTTON_DPAD_UP) | Bit(SDL_GAMEPAD_BUTTON_DPAD_DOWN) | Bit(SDL_GAMEPAD_BUTTON_DPAD_LEFT) |
         Bit(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) | Bit(SDL_GAMEPAD_BUTTON_MISC3) | Bit(SDL_GAMEPAD_BUTTON_MISC4)},
    // The GameCube controller for the Switch 2; its Capture and C buttons and trigger clicks are left out.
    {"gamecube2", "Nintendo GameCube Controller (NSO)", 0x057E, 0x2073,
     Bit(SDL_GAMEPAD_BUTTON_SOUTH) | Bit(SDL_GAMEPAD_BUTTON_EAST) | Bit(SDL_GAMEPAD_BUTTON_WEST) | Bit(SDL_GAMEPAD_BUTTON_NORTH) |
         Bit(SDL_GAMEPAD_BUTTON_GUIDE) | Bit(SDL_GAMEPAD_BUTTON_START) | Bit(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) |
         Bit(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) | Bit(SDL_GAMEPAD_BUTTON_DPAD_UP) | Bit(SDL_GAMEPAD_BUTTON_DPAD_DOWN) |
         Bit(SDL_GAMEPAD_BUTTON_DPAD_LEFT) | Bit(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)},
    {"switchpro", "Nintendo Switch Pro Controller", 0x057E, 0x2009, kCommonButtons | Bit(SDL_GAMEPAD_BUTTON_MISC1)},
    {"switch2pro", "Nintendo Switch 2 Pro Controller", 0x057E, 0x2069,
     kCommonButtons | Bit(SDL_GAMEPAD_BUTTON_MISC1) | Bit(SDL_GAMEPAD_BUTTON_MISC2) | Bit(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1) |
         Bit(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1)},
    {"joyconpair", "Nintendo Switch Joy-Con (L/R)", 0x057E, 0x2008, kCommonButtons | Bit(SDL_GAMEPAD_BUTTON_MISC1) | kPaddles},
    {"joycon2pair", "Nintendo Switch 2 Joy-Con (L/R)", 0x057E, 0x2068,
     kCommonButtons | Bit(SDL_GAMEPAD_BUTTON_MISC1) | Bit(SDL_GAMEPAD_BUTTON_MISC2) | Bit(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1) |
         Bit(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1)},
    {"joyconleft", "Nintendo Switch Joy-Con (L)", 0x057E, 0x2006,
     kJoyCon | Bit(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1) | Bit(SDL_GAMEPAD_BUTTON_LEFT_PADDLE2), 2},
    {"joyconright", "Nintendo Switch Joy-Con (R)", 0x057E, 0x2007,
     kJoyCon | Bit(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1) | Bit(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2), 2},
    // The left trackpad is the D-pad, the right one the right stick.
    {"steam1", "Steam Controller", 0x28DE, 0x1102,
     kCommonButtons | Bit(SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1) | Bit(SDL_GAMEPAD_BUTTON_LEFT_PADDLE1)},
    // TOUCHPAD and MISC2 are the clicks of the left and right trackpad, MISC3 to MISC6 the touch sensors.
    {"steam2", "Steam Controller (2nd generation)", 0x28DE, 0x1302, (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1},
    {"steamdeck", "Steam Deck Controller", 0x28DE, 0x1205, (1u << (SDL_GAMEPAD_BUTTON_MISC4 + 1)) - 1},
};

struct Pad {
    const Model* model;
    SDL_Joystick* joystick;
};
std::vector<Pad> g_pads;

bool SetButton(const Pad& pad, SDL_GamepadButton button, bool down)
{
    if ((pad.model->buttons & Bit(button)) == 0) return false;
    // SDL numbers a virtual pad's buttons by their place among the bits set in button_mask.
    int number = 0;
    for (int i = 0; i < button; ++i) number += (pad.model->buttons & Bit(i)) != 0;
    return SDL_SetJoystickVirtualButton(pad.joystick, number, down);
}

} // namespace

void AttachFromEnvironment()
{
    const char* list = std::getenv("OPGA_VIRTUAL_PADS");
    if (list == nullptr || *list == '\0') return;
    // The game window does not hold the focus in a scripted run.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    std::istringstream types{list};
    for (std::string type; std::getline(types, type, ',');) {
        const auto model = std::find_if(std::begin(kModels), std::end(kModels),
                                        [&](const Model& m) { return type == m.type; });
        if (model == std::end(kModels)) {
            RT_LOGF(RT_TAG_HLE, "PAD: OPGA_VIRTUAL_PADS: unknown type \"%s\"\n", type.c_str());
            continue;
        }
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.vendor_id = model->vendor;
        desc.product_id = model->product;
        desc.name = model->name;
        desc.naxes = static_cast<Uint16>(model->axes);
        desc.axis_mask = (1u << model->axes) - 1;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.button_mask = model->buttons;
        const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
        SDL_Joystick* joystick = id != 0 ? SDL_OpenJoystick(id) : nullptr;
        if (joystick == nullptr) {
            RT_LOGF(RT_TAG_HLE, "PAD: virtual pad %s failed: %s\n", model->type, SDL_GetError());
            continue;
        }
        // A trigger at rest reads the axis minimum.
        for (int axis = SDL_GAMEPAD_AXIS_LEFT_TRIGGER; axis < model->axes; ++axis) {
            SDL_SetJoystickVirtualAxis(joystick, axis, SDL_JOYSTICK_AXIS_MIN);
        }
        g_pads.push_back({model, joystick});
        RT_LOGF(RT_TAG_HLE, "PAD: virtual pad %zu = %s (instance %u, %04x:%04x, SDL type %s)\n", g_pads.size(),
                model->type, id, model->vendor, model->product,
                SDL_GetGamepadStringForType(SDL_GetGamepadTypeForID(id)));
    }
}

bool Set(const std::string& name, bool down)
{
    // PAD<n>_<control>
    const size_t split = name.find('_');
    if (name.rfind("PAD", 0) != 0 || split == std::string::npos) return false;
    const size_t index = static_cast<size_t>(std::atoi(name.substr(3, split - 3).c_str())) - 1;
    if (index >= g_pads.size()) return false;
    const Pad& pad = g_pads[index];
    std::string control = name.substr(split + 1);
    if (control.empty()) return false;

    if (const SDL_GamepadButton button = SDL_GetGamepadButtonFromString(control.c_str());
        button != SDL_GAMEPAD_BUTTON_INVALID) {
        return SetButton(pad, button, down);
    }
    int sign = 0;
    if (control.back() == '+') sign = 1;
    if (control.back() == '-') sign = -1;
    if (sign != 0) control.pop_back();
    const SDL_GamepadAxis axis = SDL_GetGamepadAxisFromString(control.c_str());
    if (axis == SDL_GAMEPAD_AXIS_INVALID) return false;
    const bool trigger = axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    Sint16 value = trigger ? SDL_JOYSTICK_AXIS_MIN : 0;
    if (down) value = sign < 0 ? SDL_JOYSTICK_AXIS_MIN : SDL_JOYSTICK_AXIS_MAX;
    if (!SDL_SetJoystickVirtualAxis(pad.joystick, axis, value)) return false;
    // A GameCube controller's trigger clicks at the end of its travel.
    if (trigger && pad.model->product == 0x0337) {
        return SetButton(pad, axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? SDL_GAMEPAD_BUTTON_MISC3 : SDL_GAMEPAD_BUTTON_MISC4, down);
    }
    return true;
}

} // namespace VirtualPads
