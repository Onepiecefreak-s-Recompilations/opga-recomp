// The game side of the stage slot thunks (mods/stage_slots.h): vanilla() runs the record's word through guest_call.h with
// the registers of the game's call, so the function builds its frame below the caller's stack as after the bctrl.
#include "mods/stage_slots.h"

#include "hle/opga/guest_call.h"

namespace mods::stage_slots::detail {

uint32_t CallGame(uint32_t address, const CpuContext& caller) {
    return OpgaGuest::Call(caller, address);
}

}  // namespace mods::stage_slots::detail
