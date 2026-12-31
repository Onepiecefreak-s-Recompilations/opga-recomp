#pragma once

// Group fighter of Appendix A.9: fighters and movesets (vault: entities/battle-pause-menu-and-cheats).
//
//   fighter.hit_reaction  filter (phased)  CharaDamage::DamageMain 8003EA30(fighter): the hit-reaction state. When a
//                                          hit is pending (the byte at *(0x803F857C) without bit 0x40) it picks the
//                                          reaction +0x68F4 inline from +0x1FD8 (the attack's reaction), the flags
//                                          +0x22C, the three-hit counter s8 +0x2076[s8 +0x2075] and, in the air
//                                          (+0x2A8 & 0x40 clear), the knockback source +0x1FE8..+0x1FF0. A before half
//                                          may set those inputs, an after half put them back. Bundled mod cheats-menu.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::fighter {

struct HitReaction {
    CpuContext* cpu;
    uint32_t fighter;  // r3: the fighter (+8 player index, +0x1E8 CHARAPARAM)
};

extern PhasedFilterPoint<HitReaction> hitReaction;  // "fighter.hit_reaction"

}  // namespace mods::points::fighter
