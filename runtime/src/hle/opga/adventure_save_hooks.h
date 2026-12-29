// adventure_save_hooks.h - the calls other wrappers make into adventure_save.cpp. The runtime runs one native per
// guest address (GuestFunctions::NextTranslation goes to the translation, not to another native), so the card task's
// wrappers in quick_start.cpp and the sea map's wrapper in mouse_menus.cpp call these instead of a second wrapper.
#pragma once

#include "guest_abi/cpu_context.h"

#include <cstdint>

namespace AdventureSaveHooks {

// KSAdventureMap idle state 801A4AE4 (r3 = map work), before anything else of that frame. True: a save of this module
// is running, skip the frame (the map takes no input meanwhile).
bool SeaMapFrame(CpuContext* ctx, uint32_t work);

// MemoryCard::Create 8007C488(mode) has returned `task`.
void CardCreated(uint32_t mode, uint32_t task);

// MemoryCard::UpdateFlow 8007BB60(work): before and after the original.
void CardUpdateBefore(uint32_t work);
void CardUpdateAfter(uint32_t work);

} // namespace AdventureSaveHooks
