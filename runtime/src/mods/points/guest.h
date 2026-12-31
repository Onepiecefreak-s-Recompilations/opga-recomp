#pragma once

// The guest calls the hook points' adapters and actions make (the card task of card.follow_up, the clear colour of
// gfx.clear_color). guest.cpp defines CallGuest with OpgaGuest::Call (hle/opga/guest_call.h): the callee runs through
// the dispatcher, so a call to a hooked address passes that site's layers like a `bl` of the game. The host tests
// (runtime/tests/mod_points_tests.cpp) define their own.

#include "guest_abi/cpu_context.h"

#include <cstdint>
#include <initializer_list>

namespace mods::points::detail {

// Calls the guest function at `address` with r3.. = `args` below the caller's stack; returns its r3.
uint32_t CallGuest(const CpuContext& caller, uint32_t address, std::initializer_list<uint32_t> args = {});

// Scratch guest memory in the gap between the caller's r1 and the frame CallGuest builds (OpgaGuest::ScratchBelow);
// valid for one CallGuest made with the same caller.
inline uint32_t ScratchBelow(const CpuContext& caller, uint32_t size) {
    return ((caller.gpr[1] - 0x40u) - size) & ~0x7u;
}

}  // namespace mods::points::detail
