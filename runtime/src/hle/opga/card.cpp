// GOQEAF's CARD API on the memory card bridge (hle/storage/card_bridge.cpp, aurora::card). This file sits in
// hle/opga/ because its addresses are GOQEAF's own (tools/rebind-runtime.mjs leaves that folder alone).
//
// The game calls CARD from its card state machine 802E3288 (one operation per frame; it polls CARDGetResultCode
// 8020AFD0 after each "Async" call and passes no callbacks), the per-frame probe 802E47C8 (CARDProbeEx on slots A and
// B), 802E4718 (from 802E65A0: waits while CARDGetResultCode is -1 on both slots) and CARDInit from 802E4884. Every
// operation here completes at once. A guest callback, if one is given, is queued and delivered like the EXI interrupt
// that ends a real CARD operation: at the next interrupt delivery point (the game re-enabling interrupts, or the
// scheduler's idle loop), on a private register file, with r3 = channel and r4 = result.
#include "hle/card_bridge.h"
#include "guest_interrupt_context.h"
#include "hle_stubs.h"
#include "memory.h"
#include "ppc_runtime.h"
#include "runtime_log.h"

#include <cstdint>
#include <mutex>
#include <vector>

namespace {

struct PendingCallback {
    uint32_t callback;
    int32_t chan;
    int32_t result;
};

std::mutex g_pendingMutex;
std::vector<PendingCallback> g_pending;

// An "Async" call that started: its callback gets the final result at the next interrupt delivery point.
int32_t CompleteAsync(int32_t chan, int32_t returned, uint32_t callback) {
    if (returned == CardBridge::kReady && callback != 0) {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        g_pending.push_back({callback, chan, CardBridge::ResultCode(chan)});
    }
    return returned;
}

} // namespace

// The EXI interrupt of finished CARD operations (hle_stubs.h): called where the runtime delivers interrupts.
extern "C" void Card_HLE_DeliverCallbacks() {
    std::vector<PendingCallback> due;
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        if (g_pending.empty()) return;
        due.swap(g_pending);
    }
    GuestInterruptCallbackContext interrupt;
    CpuContext* cpu = interrupt.get();
    OS_HLE_BeginDeferredGuestCallbacks();
    try {
        for (const PendingCallback& pending : due) {
            if (!TranslatedFunctionRegistry::FindByAddressPtr(pending.callback)) {
                RT_LOGF(RT_TAG_HLE, "CARD: callback 0x%08X is not a translated function; skipped\n", pending.callback);
                continue;
            }
            cpu->gpr[3] = static_cast<uint32_t>(pending.chan);
            cpu->gpr[4] = static_cast<uint32_t>(pending.result);
            InvokeIndirectCpu(pending.callback, cpu);
        }
    } catch (...) {
        OS_HLE_EndDeferredGuestCallbacks();
        throw;
    }
    OS_HLE_EndDeferredGuestCallbacks();
}

extern "C" void CARDInit_HLE_8020adc8() { CardBridge::Init(); }
OPGA_PLATFORM(0x8020ADC8, CARDInit_HLE_8020adc8);

extern "C" int32_t CARDGetResultCode_HLE_8020afd0(int32_t chan) { return CardBridge::ResultCode(chan); }
OPGA_PLATFORM(0x8020AFD0, CARDGetResultCode_HLE_8020afd0);

extern "C" int32_t CARDProbeEx_HLE_8020dd1c(int32_t chan, uint32_t memSize, uint32_t sectorSize) {
    return CardBridge::ProbeEx(chan, memSize, sectorSize);
}
OPGA_PLATFORM(0x8020DD1C, CARDProbeEx_HLE_8020dd1c);

// s32 CARDMountAsync(s32 chan, void* workArea, CARDCallback detachCallback, CARDCallback attachCallback)
extern "C" int32_t CARDMountAsync_HLE_8020e424(int32_t chan, uint32_t workArea, uint32_t detachCallback,
                                               uint32_t attachCallback) {
    (void)workArea;
    (void)detachCallback;  // the host card is never pulled out
    return CompleteAsync(chan, CardBridge::MountAsync(chan), attachCallback);
}
OPGA_PLATFORM(0x8020E424, CARDMountAsync_HLE_8020e424);

extern "C" int32_t CARDUnmount_HLE_8020e660(int32_t chan) { return CardBridge::Unmount(chan); }
OPGA_PLATFORM(0x8020E660, CARDUnmount_HLE_8020e660);

// s32 CARDCheckExAsync(s32 chan, s32* xferBytes, CARDCallback callback); CARDCheckAsync 8020DC28 calls it.
extern "C" int32_t CARDCheckExAsync_HLE_8020d698(int32_t chan, uint32_t xferBytes, uint32_t callback) {
    return CompleteAsync(chan, CardBridge::CheckExAsync(chan, xferBytes), callback);
}
OPGA_PLATFORM(0x8020D698, CARDCheckExAsync_HLE_8020d698);

extern "C" int32_t CARDFormatAsync_HLE_8020eea8(int32_t chan, uint32_t callback) {
    return CompleteAsync(chan, CardBridge::FormatAsync(chan), callback);
}
OPGA_PLATFORM(0x8020EEA8, CARDFormatAsync_HLE_8020eea8);

extern "C" int32_t CARDFreeBlocks_HLE_8020b000(int32_t chan, uint32_t bytesNotUsed, uint32_t filesNotUsed) {
    return CardBridge::FreeBlocks(chan, bytesNotUsed, filesNotUsed);
}
OPGA_PLATFORM(0x8020B000, CARDFreeBlocks_HLE_8020b000);

extern "C" int32_t CARDOpen_HLE_8020f364(int32_t chan, uint32_t fileName, uint32_t fileInfo) {
    return CardBridge::Open(chan, fileName, fileInfo);
}
OPGA_PLATFORM(0x8020F364, CARDOpen_HLE_8020f364);

extern "C" int32_t CARDClose_HLE_8020f480(uint32_t fileInfo) { return CardBridge::Close(fileInfo); }
OPGA_PLATFORM(0x8020F480, CARDClose_HLE_8020f480);

// s32 CARDCreateAsync(s32 chan, const char* fileName, u32 size, CARDFileInfo* fileInfo, CARDCallback callback)
extern "C" int32_t CARDCreateAsync_HLE_8020f60c(int32_t chan, uint32_t fileName, uint32_t size, uint32_t fileInfo,
                                                uint32_t callback) {
    return CompleteAsync(chan, CardBridge::CreateAsync(chan, fileName, size, fileInfo), callback);
}
OPGA_PLATFORM(0x8020F60C, CARDCreateAsync_HLE_8020f60c);

extern "C" int32_t CARDDeleteAsync_HLE_80210030(int32_t chan, uint32_t fileName, uint32_t callback) {
    return CompleteAsync(chan, CardBridge::DeleteAsync(chan, fileName), callback);
}
OPGA_PLATFORM(0x80210030, CARDDeleteAsync_HLE_80210030);

// s32 CARDReadAsync(CARDFileInfo* fileInfo, void* buf, s32 length, s32 offset, CARDCallback callback)
extern "C" int32_t CARDReadAsync_HLE_8020fb14(uint32_t fileInfo, uint32_t buffer, int32_t length, int32_t offset,
                                              uint32_t callback) {
    const int32_t chan = CardBridge::FileInfoChannel(fileInfo);
    const int32_t returned = CardBridge::ReadAsync(fileInfo, buffer, length, offset);
    return chan == 0 || chan == 1 ? CompleteAsync(chan, returned, callback) : returned;
}
OPGA_PLATFORM(0x8020FB14, CARDReadAsync_HLE_8020fb14);

extern "C" int32_t CARDWriteAsync_HLE_8020fe78(uint32_t fileInfo, uint32_t buffer, int32_t length, int32_t offset,
                                               uint32_t callback) {
    const int32_t chan = CardBridge::FileInfoChannel(fileInfo);
    const int32_t returned = CardBridge::WriteAsync(fileInfo, buffer, length, offset);
    return chan == 0 || chan == 1 ? CompleteAsync(chan, returned, callback) : returned;
}
OPGA_PLATFORM(0x8020FE78, CARDWriteAsync_HLE_8020fe78);

extern "C" int32_t CARDGetStatus_HLE_80210338(int32_t chan, int32_t fileNo, uint32_t stat) {
    return CardBridge::GetStatus(chan, fileNo, stat);
}
OPGA_PLATFORM(0x80210338, CARDGetStatus_HLE_80210338);

extern "C" int32_t CARDSetStatusAsync_HLE_8021044c(int32_t chan, int32_t fileNo, uint32_t stat, uint32_t callback) {
    return CompleteAsync(chan, CardBridge::SetStatusAsync(chan, fileNo, stat), callback);
}
OPGA_PLATFORM(0x8021044C, CARDSetStatusAsync_HLE_8021044c);
