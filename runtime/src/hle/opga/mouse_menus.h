// mouse_menus.h - the game side of the menu pointer (mouse_pointer.h): the menus that follow the mouse.
#pragma once

namespace MouseMenus {

// Once per PADRead, before the keyboard and mouse are added: tells the pointer whether a fight is running and whether
// the left button is the pointer's this read.
void BeforePadRead();

} // namespace MouseMenus
