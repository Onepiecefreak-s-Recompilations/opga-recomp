// mouse_pointer.h - the menu pointer (opga-recomp issue 4): an arrow drawn over the game that follows the mouse, so menu
// items can be pointed at and clicked. The game's own menu cursors stay; the bundled mod mouse-menus
// (mods/bundled/mouse-menus.cpp) moves them to the item under the pointer.
//
// Host side (the thread that pumps SDL events and draws the overlay): OnEvent sees every SDL event, Draw paints the arrow.
// Game side (the game thread, inside the menu wrappers): where the pointer is in the game's picture, clicks, and the
// state that decides whether the arrow shows and whether the left button belongs to it.
//
// Positions on the game side are fractions of the game's picture (the display copy aurora presents): 0, 0 top left,
// 1, 1 bottom right. [game] mouse_menus = false, or the bundled mod turned off, turns the whole feature off.
#pragma once

#include <SDL3/SDL_events.h>

#include <cstdint>

namespace MousePointer {

// [game] mouse_menus (read at startup) and the bundled mod mouse-menus on (SetMenusActive at boot).
bool Enabled();
// The bundled mod mouse-menus is on (its subscribe, before the window opens): without it the arrow stays off and the
// mouse buttons are the game's.
void SetMenusActive(bool active);

// ---- host side
void OnEvent(const SDL_Event& event);
// Paints the arrow into the current ImGui frame. overlayOpen: the F10 bar is open (the system cursor is used then).
void Draw(bool overlayOpen);
// Whether the arrow is on screen; the system cursor is hidden while it is.
bool Shown();

// ---- game side
// The pointer's position in the game's picture, if the arrow is shown and the mouse is over the picture.
bool Position(float& x, float& y);
// Grows with every mouse movement over the picture; a menu follows the pointer only after it moved.
uint32_t MotionCount();
// A left click that has not been taken yet and is at most a few frames old, with where it was made. A menu that has an
// item there takes it with TakeClick; a click nobody takes runs out.
bool PeekClick(float& x, float& y);
void TakeClick();
// Called once per frame by a menu that follows the pointer: the arrow shows and the left button is the pointer's.
void NoteMenuFrame();
// A fight is running (pause menu closed): the arrow is hidden and the mouse buttons are the game's, unless a menu that
// follows the pointer runs on top of the fight.
void SetFighting(bool fighting);
// Once per PADRead, before the keyboard and mouse are read: decides whether the left button is captured this read.
void BeforePadRead();

} // namespace MousePointer
