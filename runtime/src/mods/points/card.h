#pragma once

// Group card of Appendix A.5: the memory-card tasks (vault: entities/memory-card-dialogs, entities/boot-and-title).
// Shared by the bundled mods quick-start (the boot load and its new save) and adventure-autosave (its map and credits
// saves): each adopts the tasks it starts or the game starts for it, so their parts no longer call into each other.
//
//   card.task.start   event           MemoryCard::Create 8007C488(mode) returned the task (r3). Context: the mode
//                                     (2 boot load, 3 auto save ...), the task, and whether it is a card.follow_up.
//   card.task.update  filter (phased) MemoryCard::UpdateFlow 8007BB60(work), each frame of a task. A before half may
//                                     answer the flow's text the way the player does (flow block 0x803F7CC0: +8 text,
//                                     +0xC the text the step last saw, +0x10 answered, +0x14 answer, +0xCC ms shown);
//                                     an after half sees the text the step left and may hide the window (ConfirmMessage
//                                     task work +0x74 hidden, +0x44 input mode). The phase-0 form of card.task.text /
//                                     card.dialog: the claims of texts stay in the subscribers.
//   card.window       filter (phased) ConfirmMessage::Draw 801D5D10(window, or its work): a before half may hide the
//                                     window, an after half may draw over it (the "Saving" word of adventure-autosave).
//   card.follow_up    action          FollowUp(mode): when the boot load's card task has ended (from an after half of
//                                     card.task.update), the boot load scene, which keeps its task in work +8 and
//                                     waits in KSAutoLoad::StateWaitCardTask 8016E984 before its finish state
//                                     KSAutoLoad::StateFinish 8016E938, starts a task of `mode` in the place of the one
//                                     that ended once that one is gone (one frame later), waits for it too, then
//                                     finishes as usual. Mode 3 needs a valid current record (first word 0x2218).

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::card {

struct TaskStart {
    CpuContext* cpu;
    uint32_t mode;  // r3 of the call
    uint32_t task;  // the returned task, 0 when none was made
    bool followUp;  // started by card.follow_up
};

struct TaskUpdate {
    CpuContext* cpu;
    uint32_t work;  // r3: the card task's work (MemoryCard work: +4 mode, +0x10 window task, +0x14 slot pass)
};

struct Window {
    CpuContext* cpu;
    uint32_t window;  // r3: the ConfirmMessage task or its work
};

extern EventPoint<TaskStart> taskStart;          // "card.task.start"
extern PhasedFilterPoint<TaskUpdate> taskUpdate;  // "card.task.update"
extern PhasedFilterPoint<Window> window;          // "card.window"

// card.follow_up. `requester` names the mod in the log lines of a follow-up that could not start. One follow-up at a
// time; a second request replaces the first.
void FollowUp(uint32_t mode, const char* requester);
void CancelFollowUp();
bool FollowUpPending();

}  // namespace mods::points::card
