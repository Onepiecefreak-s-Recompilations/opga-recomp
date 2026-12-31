#pragma once

#include "abi_bridge.h"

// hle/gx/gx_fatal_stubs.cpp includes nothing but this header and reaches
// std::fprintf / std::snprintf / std::abort through it.
#include <cstdio>
#include <cstdlib>

// VI Utils
void VI_HLE_ForceRetrace(CpuContext* ctx);
void VI_HLE_PollRetrace(CpuContext* ctx);
void VI_HLE_ProcessRetracesDeferred(int maxToProcess);
void VI_HLE_WaitForNextRetracePoll();
// Single owner of the Aurora frame presentation sequence (seal, stamp Aurora's
// present schedule on the VI grid, pre-warm the next frame; no host-side wait).
// paceToRetrace is true for the GXCopyDisp producer path and false for
// retrace-context presents, which clear the schedule.
void VI_HLE_PresentFrame(bool presentedXfb, bool paceToRetrace);
bool VI_HLE_IsAdvancingRetrace();
void VI_HLE_SetXfbReady(uint32_t xfbAddr); // Called by GXCopyDisp to signal EFB→XFB copy
void Audio_HLE_Tick(CpuContext* ctx, uint32_t deltaMicros);
void Audio_HLE_Poll(CpuContext* ctx);
// Deferred twin of Audio_HLE_Poll for the long host waits that already service
// retraces and alarms (the VI retrace pacing loop, the Aurora frame-worker wait
// callback). Runs the AI DMA tick on an isolated register file the way
// OS_HLE_ProcessAlarmsDeferred does, so it is safe to call from the middle of an
// arbitrary translated function.
void Audio_HLE_PollDeferred();
// Callbacks of finished CARD operations (hle/opga/card.cpp), delivered like the EXI interrupt.
extern "C" void Card_HLE_DeliverCallbacks();
// Finished DVD reads (hle/storage/dvd.cpp), delivered like the drive's interrupt.
extern "C" void DVD_HLE_DrainCompletions();
bool OS_HLE_InterruptsEnabled() noexcept;
extern "C" void OS_HLE_ProcessAlarmsDeferred(int maxToProcess);
extern "C" void OS_HLE_BeginDeferredGuestCallbacks();
extern "C" void OS_HLE_EndDeferredGuestCallbacks();


// A native reimplementation of a guest function is the provider of its sites.toml row: an OPGA_PLATFORM line
// (mods/site_adapter.h, through abi_bridge.h), one per address.

// OPUA port marker (see guest_abi/guest_region.h)
#ifndef OPGA_UNBOUND
#define OPGA_UNBOUND(...)
#endif
