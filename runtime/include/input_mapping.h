#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

struct PADStatus;
union SDL_Event;

// The keyboard and mouse as a GameCube controller. Every control of the controller takes up to two inputs: a key, a
// mouse button or a wheel direction. Beside them, moving the mouse while one button is held tilts the C-stick (camera).
// All of it is set on the F10 Controls page and saved in Config.toml as readable names:
//
//   [keyboard]
//   port = 1                              # controller port the keyboard and mouse drive, 0 = none
//   camera_drag = "Mouse Middle"          # button to hold for the C-stick drag, "" = off
//   a = ["Mouse Left"]
//   start = ["Return", "Escape"]
//
// Gamepads are aurora's (PADSetButtonMapping and so on, one file per controller model beside Config.toml). Both can
// drive the same port. Everything here runs on the game thread: SDL events, PADRead and the overlay share it.
namespace InputMapping {

enum class Control : uint8_t {
    A, B, X, Y, Z, L, R, Start,
    DpadUp, DpadDown, DpadLeft, DpadRight,
    StickUp, StickDown, StickLeft, StickRight,
    CStickUp, CStickDown, CStickLeft, CStickRight,
    Count,
};
constexpr size_t kControlCount = static_cast<size_t>(Control::Count);
constexpr size_t kSlots = 2;

struct HostInput {
    enum class Kind : uint8_t { None, Key, MouseButton, Wheel };
    Kind kind = Kind::None;
    int code = 0;  // Key: SDL scancode; MouseButton: SDL button (1-5); Wheel: Direction
    bool operator==(const HostInput&) const = default;
    explicit operator bool() const { return kind != Kind::None; }
};
enum Direction { Up, Down, Left, Right };

using Bindings = std::array<std::array<HostInput, kSlots>, kControlCount>;

const char* ControlName(Control control);       // "Control stick up"
const char* ControlConfigKey(Control control);  // "stick_up"
uint16_t ControlButton(Control control);        // PAD_BUTTON_* bit, 0 for the stick directions

std::string InputName(HostInput input);         // "Mouse Left", "W", "Wheel Up"; "" for None
HostInput ParseInput(std::string_view name);    // None when unknown

void Load();                                    // from Config.toml, defaults for what is missing
const Bindings& Get();
Bindings Defaults();
// Binds input to one slot and takes it away from any other control, so one input never presses two buttons.
void Set(Control control, size_t slot, HostInput input);
void RestoreDefaults();

int Port();                 // 0-3, or -1 when the keyboard and mouse drive no port
void SetPort(int port);
int CameraDragButton();     // SDL button, or 0 when off
void SetCameraDragButton(int button);

// Grows with every change of a binding, so a reader can tell when to refresh.
uint32_t Generation();

// The input an SDL event stands for when it starts (a key or button going down, the wheel turning).
HostInput FromEvent(const SDL_Event& event);

void OnEvent(const SDL_Event& event);  // events the game may see
void Release();                        // drops everything held (the overlay took the input, or the focus went)
uint32_t LeftClicks();                 // left mouse button presses so far (the credits skip)

// Adds the keyboard and mouse to a port's status. Once per PADRead for Port(). Returns true while an input is used.
bool Apply(PADStatus& status);

// The menu pointer (mouse_pointer.h). While captured, the left mouse button presses nothing: the pointer handles the
// click itself. A press that is still held when the capture ends stays ignored until the button goes up.
void SetLeftButtonCaptured(bool captured);
// Presses GameCube buttons (PAD_BUTTON_* bits) for the next `reads` PADReads of Port(), beside whatever is held.
void InjectButtons(uint16_t buttons, int reads);

} // namespace InputMapping
