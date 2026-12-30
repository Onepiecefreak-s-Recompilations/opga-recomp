// Group heap (mods/points/heap.h): heap.alloc_failed on the game's two heap allocators. The adapter runs the game's
// allocator once and fires the point when it returned 0; it is linked only while the point has a subscriber, so with
// none the sites keep the heap failure report alone (hle/opga/heap_watch.cpp).
#include "mods/points/heap.h"

#include "guest_abi/cpu_context.h"
#include "mods/points/points.h"
#include "mods/sites.h"

OPGA_SITE(game_Mem__AllocFromHeap)  // 802BC2C4
OPGA_SITE(game_Mem__AllocHandleFromHeap)  // 802BBEE4

namespace mods::points::heap {

EventPoint<AllocFailure> allocFailed("heap.alloc_failed");

namespace {

void Allocate(CpuContext* ctx, const Site& site, bool handle) {
    AllocFailure failure{ctx->gpr[3], static_cast<int32_t>(ctx->gpr[4]), ctx->gpr[5], ctx->lr, handle};
    Sites::Base(site)(ctx);
    if (ctx->gpr[3] == 0 && failure.size != 0) allocFailed.Fire(failure);
}

void AllocFromHeapAdapter(CpuContext* ctx) { Allocate(ctx, site::game_Mem__AllocFromHeap, false); }
void AllocHandleFromHeapAdapter(CpuContext* ctx) { Allocate(ctx, site::game_Mem__AllocHandleFromHeap, true); }

}  // namespace
}  // namespace mods::points::heap

void mods::points::BindHeap() {
    HookHub::BindSite(site::game_Mem__AllocFromHeap, &heap::AllocFromHeapAdapter, "heap.alloc_failed@802BC2C4",
                      {&heap::allocFailed});
    HookHub::BindSite(site::game_Mem__AllocHandleFromHeap, &heap::AllocHandleFromHeapAdapter,
                      "heap.alloc_failed@802BBEE4", {&heap::allocFailed});
}
