// The game side of the fighter special thunks (mods/chara_special.h): vanilla() runs the row's word through guest_call.h
// with the registers of the game's call (r3 the fighter, r4 the row or table), and the battle.ko count line
// (tests only: with OPGA_TEST_CHARA_PROBE).
#include "mods/chara_special.h"

#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/points/battle.h"

#include <cstdio>
#include <cstdlib>

namespace mods::chara_special {

namespace detail {

void CallGame(uint32_t address, const CpuContext& caller) {
    CpuContext c = OpgaGuest::MakeCallContext(caller);
    CpuContextScope scope(&c);
    InvokeIndirectCpu(address, &c);
}

bool ReadWord(uint32_t address, uint32_t& value) {
    if (!Memory::Contains(address, 4)) return false;
    value = Memory::Read32(address);
    return true;
}

}  // namespace detail

void ArmKoLine() {
    // Tests only (with the chara probe): before the hub freezes, so it cannot ask for the providers yet.
    const char* probe = std::getenv("OPGA_TEST_CHARA_PROBE");
    if (probe == nullptr || *probe == '\0') return;
    const OwnerId owner = HookHub::RegisterOwner("runtime:chara-special", Tier::Runtime);
    ::mods::points::battle::ko.Subscribe(owner, [](::mods::points::battle::Ko&) {
        for (const std::string& line : CountLines()) std::fprintf(stderr, "[chara-special] ko: %s\n", line.c_str());
        std::fflush(stderr);
    });
}

}  // namespace mods::chara_special
