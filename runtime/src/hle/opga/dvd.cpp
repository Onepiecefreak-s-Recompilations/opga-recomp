// GOQEAF registrations for the delayed DVD read completions of hle/storage/dvd.cpp. The SDK's own functions stay
// translated; the wrappers deliver or cancel queued completions first. The addresses are GOQEAF's own (projects/opga/
// MAP.txt), so they live here, where tools/rebind-runtime.mjs does not rewrite them. Each is the OPGA_PLATFORM_BASE
// provider of its sites.toml row (base = true): the SDK body stays translated and the wrapper reaches it through
// Sites::Base.
//
// CRI's disc reader (802B5A0C) passes an empty callback and learns that a read finished only from
// DVDGetCommandBlockStatus; __OSBootDol's helpers (801F8288, 801F8340, 801F8404) poll it in a loop.
#include "guest_abi/cpu_context.h"
#include "hle_stubs.h"
#include "mods/sites.h"
#include "ppc_runtime.h"

bool OS_HLE_InterruptsEnabled() noexcept;
extern "C" bool DVD_HLE_CancelPending(uint32_t block, uint32_t cancelCallback);

namespace {
// The drive's interrupt only comes through while the game has interrupts on.
void DeliverIfEnabled() {
    if (OS_HLE_InterruptsEnabled()) DVD_HLE_DrainCompletions();
}
} // namespace

OPGA_SITE(sdk_DVDGetCommandBlockStatus)  // 80201CF4
OPGA_SITE(sdk_DVDGetDriveStatus)  // 80201D40
OPGA_SITE(sdk_DVDCancelAsync)  // 80201E4C
OPGA_SITE(sdk_DVDCancel)  // 802020C8

extern "C" void OpgaDvd_GetCommandBlockStatus(CpuContext* ctx) {
    DeliverIfEnabled();
    mods::Sites::Base(mods::site::sdk_DVDGetCommandBlockStatus)(ctx);
}
OPGA_PLATFORM_BASE(0x80201CF4, OpgaDvd_GetCommandBlockStatus);

extern "C" void OpgaDvd_GetDriveStatus(CpuContext* ctx) {
    DeliverIfEnabled();
    mods::Sites::Base(mods::site::sdk_DVDGetDriveStatus)(ctx);
}
OPGA_PLATFORM_BASE(0x80201D40, OpgaDvd_GetDriveStatus);

// s32 DVDCancel(DVDCommandBlock* block)
extern "C" void OpgaDvd_Cancel(CpuContext* ctx) {
    if (DVD_HLE_CancelPending(ctx->gpr[3], 0)) { ctx->gpr[3] = 0; return; }
    mods::Sites::Base(mods::site::sdk_DVDCancel)(ctx);
}
OPGA_PLATFORM_BASE(0x802020C8, OpgaDvd_Cancel);

// BOOL DVDCancelAsync(DVDCommandBlock* block, DVDCBCallback callback)
extern "C" void OpgaDvd_CancelAsync(CpuContext* ctx) {
    if (DVD_HLE_CancelPending(ctx->gpr[3], ctx->gpr[4])) { ctx->gpr[3] = 1; return; }
    mods::Sites::Base(mods::site::sdk_DVDCancelAsync)(ctx);
}
OPGA_PLATFORM_BASE(0x80201E4C, OpgaDvd_CancelAsync);
