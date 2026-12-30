#include "hle/opga/milestones.h"
// gx_init.cpp - GX Initialization and FIFO Management
#include "gx_internal.h"
#include "runtime_log.h"

#include <cstdio>

// Forward declarations for HLE functions used by GXInit
extern "C" void __GX__FifoInit_8016d180();
extern "C" void __GX__PEInit_8016ee14();
extern "C" void __GX__SetTmemConfig_80171458(uint32_t mode);
extern "C" void GX__InitFifoBase_8016c7c8(uint32_t fa, uint32_t ba, uint32_t s);
// GX__SetCPUFifo_8016c94c is already declared in gx_internal.h.
extern "C" void GX__SetGPFifo_8016cb2c(uint32_t fa);
extern "C" GXFifoObj* GXInit(void* base, u32 size);

// ============================================================================
// GXInit
// ============================================================================


/**
 * GXInit HLE - Initialize the Graphics subsystem
 * This replaces the translated function that writes to MMIO addresses.
 */
extern "C" uint32_t GX__Init_8016b850(uint32_t fifoBase, uint32_t fifoSize)
{
    OPGA_MILESTONE("main");
    GX_SYNC_INLINE();
    const uint32_t kFifoObjAddr = MKW_GADDR(80365D60 /*mkw:80343740*/);
    const uint32_t kGXDataAddr = MKW_GADDR(80365DE0 /*mkw:803437C0*/);

    GXInit(GuestToHostPtr(fifoBase, fifoSize), fifoSize);
    InvalidateTexObjLoads();

    // Initialize GXData structure in guest memory
    try {
        for (uint32_t offset = 0; offset < kGXDataSize; offset += 4) {
            Memory::Write32(kGXDataAddr + offset, 0);
        }
        Memory::Write8(kGXDataAddr + GxDataOffset(0x5f8u), 0);
        Memory::Write8(kGXDataAddr + GxDataOffset(0x5f9u), 1);
        Memory::Write8(kGXDataAddr + GxDataOffset(0x5fau), 1);
        Memory::Write32(kGXDataAddr + GxDataOffset(0x5e4u), 0);
        Memory::Write32(kGXDataAddr + GxDataOffset(0x5e8u), 0);
        Memory::Write32(kGXDataAddr + GxDataOffset(0x5fcu), 0);
        Memory::Write32(kGXDataPtrAddr, kGXDataAddr);
        // cmode0 / cmode1 as the SDK's GXInit leaves them (blend none, SRCALPHA/INVSRCALPHA, dither, colour and
        // alpha update on; dst alpha off). The pixel HLEs keep both current (gx_pixel.cpp MirrorGxDataField).
        Memory::Write32(kGXDataAddr + GxDataOffset(0x220u), 0x410004BCu);
        Memory::Write32(kGXDataAddr + GxDataOffset(0x224u), 0x42000000u);
        // GXData+0x5F8 was just cleared; drop any stale recording shadow with it.
        BeginDisplayListRecording(0, 0);
    } catch (const ::Memory::AccessViolation& e) {
        RT_LOGF(RT_TAG_GX, "Memory access violation during GXData init: %s\n", e.what());
    }

    __GX__FifoInit_8016d180();
    GX__InitFifoBase_8016c7c8(kFifoObjAddr, fifoBase, fifoSize);
    GX__SetCPUFifo_8016c94c(kFifoObjAddr);
    GX__SetGPFifo_8016cb2c(kFifoObjAddr);
    __GX__PEInit_8016ee14();

    try {
        uint32_t gd = Memory::Read32(kGXDataPtrAddr);
        if (gd) {
            Memory::Write32(gd + GxDataOffset(0x254u), 0);
            Memory::Write32(gd + GxDataOffset(0x174u), 0x0f0000ff);
            Memory::Write32(gd + 0x7c, 0x22000000);
            Memory::Write32(gd + GxDataOffset(0x170u), 0x27000000);
            const uint32_t baseRegs[] = {0x30, 0x38};
            for (int i = 0; i < 2; ++i) {
                uint32_t r = baseRegs[i];
                Memory::Write32(gd + GxDataOffset(0x108u) + i * 0x10, r << 24);
                Memory::Write32(gd + GxDataOffset(0x128u) + i * 0x10, (r + 1) << 24);
                Memory::Write32(gd + GxDataOffset(0x10cu) + i * 0x10, (r + 2) << 24);
                Memory::Write32(gd + GxDataOffset(0x12cu) + i * 0x10, (r + 3) << 24);
                Memory::Write32(gd + GxDataOffset(0x110u) + i * 0x10, (r + 4) << 24);
                Memory::Write32(gd + GxDataOffset(0x130u) + i * 0x10, (r + 5) << 24);
                Memory::Write32(gd + GxDataOffset(0x114u) + i * 0x10, (r + 6) << 24);
                Memory::Write32(gd + GxDataOffset(0x134u) + i * 0x10, (r + 7) << 24);
            }
        }
    } catch (...) {}

    __GX__SetTmemConfig_80171458(2);
    RT_LOGF(RT_TAG_GX, "GX initialized, FIFO at 0x%08X (base=0x%08X size=0x%08X)\n",
            kFifoObjAddr, fifoBase, fifoSize);

    return kFifoObjAddr;
}
OPGA_PLATFORM(0x80210A14 /*mkw:8016B850*/, GX__Init_8016b850);

// ============================================================================
// FIFO Management
// ============================================================================

extern "C" void GX__InitFifoBase_8016c7c8(uint32_t fa, uint32_t ba, uint32_t s) { GXInitFifoBase((GXFifoObj*)GuestToHostPtr(fa, sizeof(GXFifoObj)), GuestToHostPtr(ba, s), s); }

extern "C" void GX__SetCPUFifo_8016c94c(uint32_t fa) { GX_SYNC_INLINE(); GXSetCPUFifo((GXFifoObj*)GuestToHostPtr(fa, sizeof(GXFifoObj))); }
OPGA_PLATFORM(0x80211B68 /*mkw:8016C94C*/, GX__SetCPUFifo_8016c94c);

extern "C" void GX__SetGPFifo_8016cb2c(uint32_t fa) { GX_SYNC_INLINE(); GXSetGPFifo((GXFifoObj*)GuestToHostPtr(fa, sizeof(GXFifoObj))); }
OPGA_PLATFORM(0x80211C90 /*mkw:8016CB2C*/, GX__SetGPFifo_8016cb2c);

// No __GXSaveFifo / GXGetCPUFifo(fifo) HLE: GOQEAF has no __GXSaveFifo (GXSetGPFifo ends with blr at 80211E2C and
// GXSetBreakPtCallback starts at 80211E30), and its GXGetCPUFifo (8021209C) is the GameCube form that takes no
// argument and returns CPUFifo (lwz r3,-0x7298(r13) at 8021209C, blr at 802120A0), not the RVL copy-out.

extern "C" void __GX__FifoInit_8016d180()
{
    // GOQEAF __GXFifoInit (80211E74): __OSSetInterruptHandler(0x11, GXCPInterruptHandler 8021194C),
    // __OSUnmaskInterrupts(0x4000), __GXCurrentThread (r13-0x7290) = OSGetCurrentThread(), then three words cleared:
    // r13-0x7288, r13-0x7298 and r13-0x7294 (80211E9C-80211EAC). The RVL version this replaced zeroed two whole
    // FIFO objects and two flag bytes instead; on the GameCube those are pointers / one word.
    constexpr uint32_t kCpInterruptId = 0x11u;
    constexpr uint32_t kCpInterruptMask = 0x4000u;
    const uint32_t kCpInterruptHandlerAddr = MKW_GADDR(8021194C /*mkw:8016C668*/);
    const uint32_t kGxCurrentThreadPtrAddr = MKW_GADDR(803F8B10 /*mkw:803867C4*/);
    constexpr uint32_t kGxFifoInitClearedWords[] = {0x803F8B18u /* r13-0x7288 */, 0x803F8B08u /* r13-0x7298 */,
                                                     0x803F8B0Cu /* r13-0x7294 */};

    __OSSetInterruptHandler_801a65f8_hle(kCpInterruptId, kCpInterruptHandlerAddr);
    __OSUnmaskInterrupts_801a69bc_hle(kCpInterruptMask);

    try { Memory::Write32(kGxCurrentThreadPtrAddr, OS__GetCurrentThread_801a98b0_hle()); } catch (const ::Memory::AccessViolation&) {}
    for (uint32_t address : kGxFifoInitClearedWords) {
        try { Memory::Write32(address, 0); } catch (const ::Memory::AccessViolation&) {}
    }
}

extern "C" void __GX__PEInit_8016ee14()
{
    GX_SYNC_INLINE();
    constexpr uint32_t kPeTokenInterruptId = 0x12u;
    constexpr uint32_t kPeFinishInterruptId = 0x13u;
    constexpr uint32_t kPeTokenInterruptMask = 0x1000u;
    constexpr uint32_t kPeFinishInterruptMask = 0x2000u;
    const uint32_t kPeTokenHandlerAddr = MKW_GADDR(80213734 /*mkw:8016ECCC*/);
    const uint32_t kPeFinishHandlerAddr = MKW_GADDR(80213800 /*mkw:8016ED94*/);
    const uint32_t kPeThreadQueueAddr = MKW_GADDR(803F8B34 /*mkw:803867D0*/);

    __OSSetInterruptHandler_801a65f8_hle(kPeTokenInterruptId, kPeTokenHandlerAddr);
    __OSSetInterruptHandler_801a65f8_hle(kPeFinishInterruptId, kPeFinishHandlerAddr);
    __OSUnmaskInterrupts_801a69bc_hle(kPeTokenInterruptMask);
    __OSUnmaskInterrupts_801a69bc_hle(kPeFinishInterruptMask);

    // OSInitThreadQueue on the PE queue (GOQEAF __GXPEInit 802138AC: r13-0x726C): head and tail.
    try { Memory::Write32(kPeThreadQueueAddr, 0); Memory::Write32(kPeThreadQueueAddr + 4u, 0); } catch (const ::Memory::AccessViolation&) {}
    try {
        const uint32_t gd = Memory::Read32(kGXDataPtrAddr);
        if (gd) {
            // OPUA: the SDK ORs 0xF into the PE interrupt register (__peReg+0xA = 0xCC00100A), not into GXData+0xA
            // (that is cpEnable). No PE hardware is emulated, so nothing is written (GX worker 2026-11-22).
            (void)gd;
        }
    } catch (const ::Memory::AccessViolation&) {}
}
OPGA_PLATFORM(0x80213880 /*mkw:8016EE14*/, __GX__PEInit_8016ee14);

// ============================================================================
// Display List Recording
// ============================================================================

// No GXBeginDisplayList / GXEndDisplayList HLE: GOQEAF does not link them (GXSetFieldMode ends with blr at 80216BD8
// and GXCallDisplayList starts at 80216BDC), and the only access to __GXData+0x5A8 (inDispList) in main.dol is the
// clear in GXInit (stb r0,0x5a8(r5) at 80210A48). Display-list recording never starts on GOQEAF.

// ============================================================================
// Flush
// ============================================================================

extern "C" void GX__Flush_8016e654() {
    GX_DEFER_CALL0(GX__Flush_8016e654);
    GXFlush();
}
OPGA_PLATFORM(0x802130C0 /*mkw:8016E654*/, GX__Flush_8016e654);
