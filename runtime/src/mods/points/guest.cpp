// mods/points/guest.h on the runtime's guest call (hle/opga/guest_call.h).
#include "mods/points/guest.h"

#include "hle/opga/guest_call.h"

uint32_t mods::points::detail::CallGuest(const CpuContext& caller, uint32_t address, std::initializer_list<uint32_t> args) {
    return OpgaGuest::Call(caller, address, args);
}
