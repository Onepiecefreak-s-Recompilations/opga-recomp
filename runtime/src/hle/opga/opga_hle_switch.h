// Switches for the OPGA HLE modules in hle/opga/.
//
// Every module is on by default. The environment variable OPGA_HLE_<MODULE>=0 turns one off for a run:
//   OPGA_HLE_STATUS=0       no once-per-second "[opga] status" line (milestone lines stay)
// The integrated fixes (docs/mod-system-design.md 9.6.1) keep theirs: OPGA_HLE_MENU_PICTURES, OPGA_HLE_STREAM_STOP,
// OPGA_HLE_SOUND_MODE, OPGA_HLE_HEAP_WATCH, OPGA_HLE_SOUND_POP. A fix sits on the wrap sites of the functions it fixes (the Hook Hub's
// runtime tier); switched off it only passes each call on to the game's own code (HookHub::Next). The bundled mods
// have no switch here: [mods] disabled and --disable-mod <id> turn one off.
#pragma once

#include <cstdlib>

inline bool OpgaHleEnabled(const char* envName) {
    const char* v = std::getenv(envName);
    return !(v && v[0] == '0');
}
