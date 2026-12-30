#pragma once

// The hook points of the runtime (docs/mod-system-design.md 9.2 and Appendix A), one file per catalogue group:
// runtime/src/mods/points/<group>.cpp defines the group's points (mods/hook_hub.h) and the adapters of the wrap sites
// they are built on, and <group>.h declares the points and their contexts for subscribers (bundled mods, later the
// script host). A group's Bind function names each of its sites with HookHub::BindSite(site::<identifier>, ...);
// mods::Boot calls BindAll before the bundled mods subscribe.
//
// Groups so far:
//   heap     A.17 heap.alloc_failed (802BC2C4, 802BBEE4)

namespace mods::points {

void BindHeap();

// Every group's Bind, in catalogue order.
inline void BindAll() {
    BindHeap();
}

}  // namespace mods::points
