#pragma once

// Group input of Appendix A.2: controllers, mouse and keyboard.
//
//   input.pad_read   event (host, no guest site)  the PADRead HLE (hle/opga/pad.cpp) has the gamepads' states and is
//                    about to add the keyboard and mouse to the controller port they drive; once per PADRead, on the
//                    game's thread. Bundled mod mouse-menus counts its frames here and tells the menu pointer
//                    whether a fight runs (input.capture of the left mouse button).

#include "mods/hook_hub.h"

namespace mods::points::input {

struct PadRead {};

extern EventPoint<PadRead> padRead;  // "input.pad_read"

// For the PADRead HLE: fires input.pad_read (nothing before the hub's freeze).
void FirePadRead();

}  // namespace mods::points::input
