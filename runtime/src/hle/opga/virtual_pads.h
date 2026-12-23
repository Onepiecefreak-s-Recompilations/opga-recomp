#pragma once

#include <string>

// Emulated controllers for tests (OPGA_VIRTUAL_PADS). Each one is an SDL virtual joystick with the USB vendor and
// product ID of the real device, so SDL, aurora's PAD layer, the F10 page and the button icons treat it like that
// controller: same type, same default mapping, same mapping file. What is not covered is the device's own Windows
// driver (XInput, HID reports).
//
// OPGA_VIRTUAL_PADS=<type>[,<type>...] plugs them in with the first PADInit; types: xbox360, xboxone, xboxseries, ps3,
// ps4, ps5, gamecube, gamecube2, switchpro, switch2pro, joycon2pair, joyconpair, joyconleft, joyconright (one Joy-Con held sideways), steam1 (the
// 2015 Steam Controller), steam2 (the second one), steamdeck. OPGA_INPUT_SCRIPT drives them (pad.cpp): PAD<n>_<control>, n = 1 for the first type
// in the list, control = an SDL gamepad button name (a, b, x, y, back, guide, start, leftstick, rightstick,
// leftshoulder, rightshoulder, dpup, dpdown, dpleft, dpright, misc1 ... misc6, paddle1 ... paddle4, touchpad), a stick direction (leftx+, leftx-,
// lefty+ ... righty-) or a trigger (lefttrigger, righttrigger).
namespace VirtualPads {

void AttachFromEnvironment();

// Presses or releases one control. False when the pad or the control does not exist.
bool Set(const std::string& name, bool down);

} // namespace VirtualPads
