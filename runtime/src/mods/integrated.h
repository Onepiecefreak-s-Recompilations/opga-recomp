#pragma once

// The integrated runtime changes that sit on hook sites (docs/mod-system-design.md 9.6.1): part of the runtime, not
// mods, not on the Mods page. Each binds its provider = "hub" rows of sites.toml as the Hook Hub's runtime tier
// (HookHub::AttachRuntime, mods/hook_hub.h): the outermost layer of the site, which reaches the rest through
// HookHub::Next. mods::Boot calls them before HookHub::Freeze. Their OPGA_HLE_<X> switches stay inside the handlers, as before the site layer.

namespace mods::integrated {

void AttachMenuPictures();  // hle/opga/menu_pictures.cpp: Battle menu pictures reload (OPGA_HLE_MENU_PICTURES)
void AttachStreamStop();    // hle/opga/stream_stop.cpp: CRI stream stop (OPGA_HLE_STREAM_STOP)
void AttachSoundMode();     // hle/opga/sound_mode.cpp: sound mode on load (OPGA_HLE_SOUND_MODE), wrap sites (B1)
void AttachHeapWatch();     // hle/opga/heap_watch.cpp: heap failure report (OPGA_HLE_HEAP_WATCH)
void AttachSoundPop();    // hle/opga/sound_pop.cpp: MusyX deferred group pop (OPGA_HLE_SOUND_POP), phase 3 step 10
void AttachAiLog();         // hle/opga/ai_log.cpp: the AI log DebugStub::CpuAILog, printed with OPGA_TRACE_AI=1 (tests)

}  // namespace mods::integrated
