// The game side of the stage slot thunks (mods/stage_slots.h): vanilla() runs the record's word (or a slot's null
// default) through guest_call.h with the registers of the game's call, so the function builds its frame below the
// caller's stack as after the bctrl; the thunks read and write the query blocks through memory.h.
#include "mods/stage_slots.h"

#include "hle/opga/guest_call.h"
#include "memory.h"

namespace mods::stage_slots::detail {

GameResult CallGame(uint32_t address, const CpuContext& caller) {
    CpuContext c = OpgaGuest::MakeCallContext(caller);
    {
        CpuContextScope scope(&c);
        InvokeIndirectCpu(address, &c);
    }
    return {c.gpr[3], c.fpr[1].d};
}

bool ReadWord(uint32_t address, uint32_t& value) {
    if (!Memory::Contains(address, 4)) return false;
    value = Memory::Read32(address);
    return true;
}

bool WriteWord(uint32_t address, uint32_t value) {
    if (!Memory::Contains(address, 4)) return false;
    Memory::Write32(address, value);
    return true;
}

bool ReadHalf(uint32_t address, uint16_t& value) {
    if (!Memory::Contains(address, 2)) return false;
    value = Memory::Read16(address);
    return true;
}

bool WriteHalf(uint32_t address, uint16_t value) {
    if (!Memory::Contains(address, 2)) return false;
    Memory::Write16(address, value);
    return true;
}

}  // namespace mods::stage_slots::detail
