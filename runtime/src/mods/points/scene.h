#pragma once

// Group scene of Appendix A.1: scene flow and the frame (vault: entities/boot-and-title, entities/menu-framework).
//
//   scene.result   filter (phased)  PrjRoot::UpdateSceneManager 8006D934(root, child, result, data): the result a scene
//                                   ends with, before the router turns it into the next {type, sub, arg}. A before
//                                   half may change `result`. In the menu branch (child +0xA == 0x40) result 0 (sent
//                                   by KSAutoLoad::Destroy 8016EAA4) queues the logos, 1 (KSLogo::Destroy 8017AE60)
//                                   the opening movie, 3 (the movie's destroy) the title.
//   scene.change   event            the same call after the router ran: the next scene is queued.
//   frame          event            Main::UpdateSoundListener 8007F4BC, called once per pass of Main::RunGameLoop
//                                   8007F1C0 (at 8007F368, after the draws, before the update pass), also on passes
//                                   that skip drawing, never in the disc-error loop 80081188 (phase 3 step 5). The
//                                   point fires before the game's code. The script API runs the queued actions and
//                                   starts the scripts' frame budget there (design 10.4, docs/mod-system-phase3.md F4).
//
// One adapter serves both scene points on 8006D934 (bundled mod quick-start: scene.result); one on
// PrjRoot::StartNextScene 80071DCC serves scene.change's `to`; one serves frame.
//
// The scenes (vault entities/menu-index): PrjRoot work (r3 of the router) keeps a ring of eight {type, sub, arg}
// messages (+0xC, 12 bytes each; read index +4, write index +8). PrjRoot::OnSceneEnd 80072730 calls the router and then
// PrjRoot::StartNextScene 80071DCC(rootTask, rootWork), which, when no scene runs (rootWork +0 is 0), takes the message
// at the read index and clears it (type 0 means (3, 0, 0)). The menu branch's cases call StartNextScene themselves
// before they return (Ghidra opga, phase 3 step 5: the router's in-place start). So `to` of scene.change is the message
// the StartNextScene adapter saw taken inside the router, or else the message at the read index after the router: the
// scene that starts next, whoever queued it. `from` is the `to` of the scene.change before (the scene that has just
// ended); unknown (hasFrom false) for the first change of a run.
//
// Script bindings (mods/script_bindings.h, phase 3 step 5):
//   scene.result   phased filter   from (record or nil), branch, result (writable), data
//   scene.change   event           from (record or nil), to (record), branch, result, data
//   frame          event           number (the frame points since the start, from 1)

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::scene {

// One message of the root's ring.
struct Scene {
    uint32_t type = 0;
    uint32_t sub = 0;
    uint32_t arg = 0;
};

struct Result {
    CpuContext* cpu;  // the router's call (actions that call the game take it)
    uint32_t root;    // r3: PrjRoot work
    uint32_t child;   // r4: the scene task that ended, 0 for none
    uint32_t branch;  // child +0xA (0x40: the menu scenes: autoload, logos, opening movie, title ...); 0 without a child
    uint32_t result;  // r5: writable in a before half of scene.result
    uint32_t data;    // r6: the result's data
    bool hasFrom = false;
    Scene from;       // the scene that ended (the `to` of the scene.change before)
    Scene to;         // scene.change: the scene that starts next
};

struct Frame {
    uint64_t number;  // 1 for the first frame point
};

extern PhasedFilterPoint<Result> result;  // "scene.result"
extern EventPoint<Result> change;         // "scene.change"
extern EventPoint<Frame> frame;           // "frame"

// The frame points so far (0 before the first; counted only while the frame site is linked, that is, while `frame`
// has a subscriber).
uint64_t FrameCount();

namespace detail {
// Tests only: forget the frame count and the last scene.
void ResetSceneForTesting();
}  // namespace detail

}  // namespace mods::points::scene
