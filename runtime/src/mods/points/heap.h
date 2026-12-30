#pragma once

// Group heap of Appendix A.17 (internal, runtime only): the game's heap allocators.
//
//   heap.alloc_failed   event   Mem::AllocFromHeap 802BC2C4(size, heap, tag) or Mem::AllocHandleFromHeap
//                               802BBEE4(size, heap, tag) returned 0 for a size above 0 (vault: entities/main-dol-layout).
//                               Phase 3 retries the slot-15 call in the mod heap (design 11.3); until then the point only
//                               reports. The heap failure report of hle/opga/heap_watch.cpp is the runtime tier's handler
//                               of the same two sites and runs around this point.

#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::heap {

struct AllocFailure {
    uint32_t size;     // r3: bytes asked for
    int32_t heap;      // r4: heap slot, -1 = the current heap (r13-0x6EE0)
    uint32_t tag;      // r5: guest address of the allocation's tag string
    uint32_t caller;   // LR of the call
    bool handle;       // AllocHandleFromHeap (802BBEE4) rather than AllocFromHeap (802BC2C4)
};

extern EventPoint<AllocFailure> allocFailed;  // "heap.alloc_failed"

}  // namespace mods::points::heap
