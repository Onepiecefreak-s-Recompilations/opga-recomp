#pragma once

// Group scene of Appendix A.1: scene flow (vault: entities/boot-and-title).
//
//   scene.result   filter (phased)  PrjRoot::UpdateSceneManager 8006D934(root, child, result, data): the result a scene
//                                   ends with, before the router turns it into the next {type, sub, arg}. A before
//                                   half may change `result`. In the menu branch (child +0xA == 0x40) result 0 (sent
//                                   by KSAutoLoad::Destroy 8016EAA4) queues the logos, 1 (KSLogo::Destroy 8017AE60)
//                                   the opening movie, 3 (the movie's destroy) the title.
//   scene.change   event            the same call after the router ran: the next scene is queued.
//
// One adapter serves both points on 8006D934 (bundled mod quick-start: scene.result).

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::scene {

struct Result {
    CpuContext* cpu;  // the router's call (actions that call the game take it)
    uint32_t root;    // r3: PrjRoot work
    uint32_t child;   // r4: the scene task that ended, 0 for none
    uint32_t branch;  // child +0xA (0x40: the menu scenes: autoload, logos, opening movie, title ...); 0 without a child
    uint32_t result;  // r5: writable in a before half of scene.result
    uint32_t data;    // r6: the result's data
};

extern PhasedFilterPoint<Result> result;  // "scene.result"
extern EventPoint<Result> change;         // "scene.change"

}  // namespace mods::points::scene
