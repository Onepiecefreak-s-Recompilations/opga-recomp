// Interrupt masking/dispatch plus the EXI/IPC hardware stubs that hang off it.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>

#include "abi_bridge.h"
#include "fiber_manager.h"
#include "guest_abi/exec_guard.h"
#include "memory.h"
#include "hle_stubs.h"
#include "ppc_runtime.h"
#include "runtime_log.h"
#include "os_internal.h"

extern "C" uint32_t SetInterruptMask_801a66e0(uint32_t mask, uint32_t enable);

namespace OsHleInternal {
std::atomic<bool> g_interrupts_enabled{true};
std::atomic<uint32_t> g_interrupt_mask{0};
} // namespace OsHleInternal

namespace {
std::once_flag interrupt_init_log_once;
std::once_flag exception_init_log_once;

inline void UpdateCurrentContextInterruptFlag(bool enabled)
{
    // Both OSDisableInterrupts and OSRestoreInterrupts land here. A failed lookup means no
    // context exists yet (normal during early boot), so we just skip the write in that case.
    uint32_t currentContext = 0;
    if (!MemoryInline::TryReadGuestScalar(kOSCurrentContextAddr, currentContext) ||
        currentContext == 0) {
        return;
    }
    const uint32_t modeFlagsAddr = currentContext + 0x1A2u;
    uint16_t modeFlags = 0;
    if (!MemoryInline::TryReadGuestScalar(modeFlagsAddr, modeFlags)) {
        return;
    }
    const uint16_t updated = enabled ? static_cast<uint16_t>(modeFlags | 0x0002u)
                                     : static_cast<uint16_t>(modeFlags & static_cast<uint16_t>(~0x0002u));
    if (updated == modeFlags) {
        return;
    }
    MemoryInline::TryWriteGuestScalar(modeFlagsAddr, updated);
}
} // namespace

extern "C" int32_t OS__RestoreInterrupts_801a65d4(int32_t level);

namespace {
// Interrupt delivery at re-enable. The runtime raises VI retraces, OS alarms and AI DMA completions from host time,
// but it used to deliver them only when the guest scheduler went idle or at GX calls. A guest thread that busy-waits
// for another thread never reaches either: GOQEAF's CRI ADXF read wait (8029B38C) loops on a lock / unlock that only
// toggles interrupts, so CRI's VSync-driven ADX threads never ran and the read was never issued. Hardware takes a
// pending external interrupt the moment MSR[EE] is set again, so OSEnableInterrupts / OSRestoreInterrupts deliver
// whatever is due when they turn interrupts back on. The callbacks run on a private register file with thread
// switches deferred (the same path GX calls use); the woken thread runs at the next reschedule.
thread_local bool t_deliveringInterrupts = false;
std::atomic<uint64_t> g_enableDeliveries{0};
// Diagnostics under OPGA_TRACE_NATIVE=1: where interrupts last went off and on (active function, path, thread).
std::atomic<uint32_t> g_lastOffAddress{0};
std::atomic<uint32_t> g_lastOffPath{0};  // 1 disable, 2 restore(0), 3 mirror restore
std::atomic<uint32_t> g_lastOffThread{0};
std::atomic<uint32_t> g_lastOnThread{0};
std::atomic<uint32_t> g_lastOnAddress{0};
inline uint32_t CurrentGuestThreadForDiagnostics()
{
    return Fiber::GuestFiberManager::IsInitialized() ? Fiber::GuestFiberManager::GetCurrentGuestThread() : 0;
}
// Diagnostics under OPGA_TRACE_NATIVE=1 (printed with the stall backchain): the last 64 interrupt on/off changes,
// with the guest thread and the call site of the interrupt function (the LR the native-call hook saw).
extern "C" bool g_opgaTraceNative;
extern "C" thread_local uint32_t g_opgaLastNativeLr;
struct IrqEvent { uint32_t thread, address, path; bool on; };
IrqEvent g_irqRing[64];
std::atomic<uint32_t> g_irqRingNext{0};
inline void RecordInterruptChange(const char* what, uint32_t path)
{
    if (!g_opgaTraceNative) return;
    const uint32_t i = g_irqRingNext.fetch_add(1, std::memory_order_relaxed) & 63u;
    g_irqRing[i] = IrqEvent{CurrentGuestThreadForDiagnostics(), g_opgaLastNativeLr, path, what[1] == 'n'};
}
inline void NoteInterruptsOff(uint32_t path)
{
    RecordInterruptChange("off", path);
    if (!g_opgaTraceNative) return;
    g_lastOffAddress.store(TranslatedExecution::CurrentAddress(), std::memory_order_relaxed);
    g_lastOffPath.store(path, std::memory_order_relaxed);
    g_lastOffThread.store(CurrentGuestThreadForDiagnostics(), std::memory_order_relaxed);
}
inline void NoteInterruptsOn()
{
    RecordInterruptChange("on", 0);
    if (!g_opgaTraceNative) return;
    g_lastOnAddress.store(TranslatedExecution::CurrentAddress(), std::memory_order_relaxed);
    g_lastOnThread.store(CurrentGuestThreadForDiagnostics(), std::memory_order_relaxed);
}
std::atomic<int64_t> g_nextInterruptPollNs{0};
constexpr int64_t kInterruptPollIntervalNs = 250'000;  // 0.25 ms: finer than the 3 ms AI block and 16.7 ms retrace

void DeliverDueInterruptsOnEnable()
{
    if (t_deliveringInterrupts) {
        return;
    }
    const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
    int64_t next = g_nextInterruptPollNs.load(std::memory_order_relaxed);
    if (now < next ||
        !g_nextInterruptPollNs.compare_exchange_strong(next, now + kInterruptPollIntervalNs,
                                                       std::memory_order_relaxed)) {
        return;
    }
    t_deliveringInterrupts = true;
    g_enableDeliveries.fetch_add(1, std::memory_order_relaxed);
    try {
        VI_HLE_ProcessRetracesDeferred(1);
        OS_HLE_ProcessAlarmsDeferred(8);
        Audio_HLE_PollDeferred();
        Card_HLE_DeliverCallbacks();
        DVD_HLE_DrainCompletions();
    } catch (...) {
        t_deliveringInterrupts = false;
        OS__RestoreInterrupts_801a65d4(1);
        throw;
    }
    t_deliveringInterrupts = false;
    // Like the rfi that ends a hardware interrupt: the interrupted thread had just enabled interrupts, whatever
    // the handlers left behind (the flag and the current context's +0x1A2 bit 2).
    OS__RestoreInterrupts_801a65d4(1);
}
} // namespace

// Minimal, host-side replacements for early OS interrupt/exception helpers.
extern "C" int32_t OS__DisableInterrupts_801a65ac()
{
    const bool previous = g_interrupts_enabled.exchange(false);
    if (previous) NoteInterruptsOff(1);
    UpdateCurrentContextInterruptFlag(false);
    return previous ? 1 : 0;
}

extern "C" int32_t OS__RestoreInterrupts_801a65d4(int32_t level)
{
    const bool prev = g_interrupts_enabled.exchange(level != 0);
    if (prev && level == 0) NoteInterruptsOff(2);
    if (!prev && level != 0) NoteInterruptsOn();
    UpdateCurrentContextInterruptFlag(level != 0);
    return prev ? 1 : 0;
}

extern "C" int32_t OS__EnableInterrupts_801a65c0()
{
    const bool prev = g_interrupts_enabled.exchange(true);
    if (!prev) NoteInterruptsOn();
    UpdateCurrentContextInterruptFlag(true);
    return prev ? 1 : 0;
}

// Diagnostics (milestones.cpp status line under OPGA_TRACE_NATIVE=1): delivery rounds so far.
extern "C" uint64_t OpgaInterruptDeliveries() { return g_enableDeliveries.load(std::memory_order_relaxed); }
extern "C" void OpgaDumpInterruptRing()
{
    const uint32_t end = g_irqRingNext.load(std::memory_order_relaxed);
    for (uint32_t k = end > 64 ? end - 64 : 0; k < end; ++k) {
        const IrqEvent& e = g_irqRing[k & 63u];
        std::fprintf(stderr, "[irq] %s thread 0x%08X caller lr 0x%08X path %u\n", e.on ? "on " : "off", e.thread, e.address,
                     e.path);
    }
}

extern "C" void OpgaInterruptTransitions(uint32_t out[5])
{
    out[0] = g_lastOffPath.load(std::memory_order_relaxed);
    out[1] = g_lastOffAddress.load(std::memory_order_relaxed);
    out[2] = g_lastOffThread.load(std::memory_order_relaxed);
    out[3] = g_lastOnAddress.load(std::memory_order_relaxed);
    out[4] = g_lastOnThread.load(std::memory_order_relaxed);
}

// The game's own OSEnableInterrupts / OSRestoreInterrupts (the registrations below). The runtime's internal callers
// (fiber switches, alarm and message HLEs) keep using the plain functions above, so interrupts are only delivered
// from a point in guest code, never in the middle of a host-side context switch.
extern "C" int32_t OSRestoreInterrupts_Guest_801a65d4(int32_t level)
{
    const int32_t prev = OS__RestoreInterrupts_801a65d4(level);
    if (level != 0 && prev == 0) {
        DeliverDueInterruptsOnEnable();
    }
    return prev;
}

extern "C" int32_t OSEnableInterrupts_Guest_801a65c0()
{
    const int32_t prev = OS__EnableInterrupts_801a65c0();
    if (prev == 0) {
        DeliverDueInterruptsOnEnable();
    }
    return prev;
}

// For a native that stands in for a guest loop polling memory an interrupt handler writes: takes what is due, if the
// guest has interrupts on. Call it from a guest thread at a point where the console could take the interrupt.
void OS_HLE_DeliverDueInterrupts()
{
    if (g_interrupts_enabled.load(std::memory_order_acquire)) {
        DeliverDueInterruptsOnEnable();
    }
}

bool OS_HLE_InterruptsEnabled() noexcept
{
    return g_interrupts_enabled.load(std::memory_order_acquire);
}

void OS_HLE_RestoreInterruptMirror(bool enabled) noexcept
{
    // An idle host frame must not update another guest thread's context flags.
    const bool previous = g_interrupts_enabled.exchange(enabled, std::memory_order_acq_rel);
    if (previous && !enabled) NoteInterruptsOff(3);
    if (!previous && enabled) NoteInterruptsOn();
}

extern "C" uint32_t OS____InterruptInit_801a661c(uint32_t r3, uint32_t r4, uint32_t r5, uint32_t r6, uint32_t r7, uint32_t r8)
{
    (void)r3;
    (void)r4;
    (void)r5;
    (void)r6;
    (void)r7;
    (void)r8;

    std::call_once(interrupt_init_log_once, [&]() {
        RT_LOG(RT_TAG_OS) << "OS____InterruptInit_801a661c called: r3=" << r3 << " r4=" << r4 << " r5=" << r5
                  << " r6=" << r6 << " r7=" << r7 << " r8=" << r8 << std::endl;
        RT_LOG(RT_TAG_OS) << "OSInterruptInit: skipped hardware MMIO setup; marking interrupts initialized" << std::endl;
    });

    // Keep interrupts disabled until RestoreInterrupts decides otherwise.
    g_interrupts_enabled.store(false);

    try {
        // Initialize interrupt vector table pointer and clear the table (0x20 entries).
        ::Memory::Write32(kInterruptHandlerTablePtrAddr, kInterruptHandlerTableAddr);
        if (auto* table = ::Memory::GetPointer(kInterruptHandlerTableAddr, kInterruptHandlerTableBytes)) {
            std::memset(table, 0, kInterruptHandlerTableBytes);
        } else {
            for (size_t offset = 0; offset < kInterruptHandlerTableBytes; offset += 4) {
                ::Memory::Write32(kInterruptHandlerTableAddr + static_cast<uint32_t>(offset), 0);
            }
        }

        // Reset interrupt mask state tracked in guest memory and our host mirror.
        ::Memory::Write32(kInterruptMaskLoAddr, 0);
        ::Memory::Write32(kInterruptMaskHiAddr, 0);
        g_interrupt_mask.store(0);
    } catch (const ::Memory::AccessViolation& e) {
        LogMemoryError(RT_TAG_OS, "OS____InterruptInit_801a661c", e);
    }

    return 0;
}

extern "C" uint32_t OS__ExceptionInit_801a00e0(uint32_t r3, uint32_t r4, uint32_t r5, uint32_t r6, uint32_t r7, uint32_t r8, uint32_t r20)
{
    (void)r3;
    (void)r4;
    (void)r5;
    (void)r6;
    (void)r7;
    (void)r8;
    (void)r20;

    std::call_once(exception_init_log_once, [&]() {
        RT_LOG(RT_TAG_OS) << "OS__ExceptionInit_801a00e0 called: r3=" << r3 << " r4=" << r4 << " r5=" << r5
                  << " r6=" << r6 << " r7=" << r7 << " r8=" << r8 << " r20=" << r20 << std::endl;
        RT_LOG(RT_TAG_OS) << "OSExceptionInit: skipped exception vector setup" << std::endl;
    });
    return 0;
}

extern "C" uint32_t __OSSetInterruptHandler_801a65f8_hle(uint32_t interrupt, uint32_t handler)
{
    constexpr uint32_t kMaxInterrupts = 32;

    uint32_t tableBase = 0;
    try {
        tableBase = ::Memory::Read32(kInterruptHandlerTablePtrAddr);
    } catch (const ::Memory::AccessViolation&) {
        tableBase = 0;
    }

    if (tableBase == 0) {
        tableBase = kInterruptHandlerTableAddr;
        try {
            ::Memory::Write32(kInterruptHandlerTablePtrAddr, tableBase);
        } catch (const ::Memory::AccessViolation&) {
            // If we cannot write the pointer, fail gracefully.
        }
    }

    if (interrupt >= kMaxInterrupts) {
        return 0;
    }

    const uint32_t entryAddr = tableBase + interrupt * 4u;
    uint32_t previous = 0;
    try {
        previous = ::Memory::Read32(entryAddr);
        ::Memory::Write32(entryAddr, handler);
    } catch (const ::Memory::AccessViolation& e) {
        LogMemoryError(RT_TAG_OS, "__OSSetInterruptHandler_801a65f8", e);
    }

    return previous;
}

extern "C" uint32_t __OSUnmaskInterrupts_801a69bc_hle(uint32_t mask)
{
    const int32_t level = OS__DisableInterrupts_801a65ac();

    uint32_t previous = 0;
    try {
        const uint32_t loMask = ::Memory::Read32(kInterruptMaskLoAddr);
        const uint32_t hiMask = ::Memory::Read32(kInterruptMaskHiAddr);
        previous = loMask;

        const uint32_t newLo = loMask & ~mask;
        ::Memory::Write32(kInterruptMaskLoAddr, newLo);
        g_interrupt_mask.store(newLo);

        const uint32_t combinedBefore = loMask | hiMask;
        const uint32_t combinedAfter = newLo | hiMask;
        for (uint32_t pending = mask & combinedBefore; pending != 0; pending = SetInterruptMask_801a66e0(pending, combinedAfter)) {
        }
    } catch (const ::Memory::AccessViolation& e) {
        LogMemoryError(RT_TAG_OS, "__OSUnmaskInterrupts_801a69bc", e);
    }

    OS__RestoreInterrupts_801a65d4(level);
    return previous;
}

// EXI: early hardware init touches the EXI registers (0xCC0068xx). Provide a no-op stub.
extern "C" uint32_t EXIInit_80168fa0()
{
    RT_LOG(RT_TAG_OS) << "EXIInit_80168fa0 called: skipping MMIO register setup" << std::endl;
    return 0;
}

// ----------------------------------------------------------------------------
// Interrupt Controller - Mask/Unmask Hardware Interrupts
// ----------------------------------------------------------------------------

// SetInterruptMask (0x801a66e0): stub for the EXI interrupt-mask MMIO (0xCC0068xx) we don't emulate.
// Callers loop on this until it returns 0, so always return 0 to break the loop.
extern "C" uint32_t SetInterruptMask_801a66e0(uint32_t mask, uint32_t enable)
{
    // Keep the state tracking (useful for debugging)
    static std::atomic<int> call_count{0};
    const int prev_count = call_count.fetch_add(1);

    uint32_t old_mask = g_interrupt_mask.load();
    uint32_t new_mask = old_mask;
    if (enable) {
        new_mask = old_mask | mask;
    } else {
        new_mask = old_mask & ~mask;
    }
    g_interrupt_mask.store(new_mask);

    // Log occasionally
    if (prev_count < 8 || (prev_count & 0x3FF) == 0) {
        RT_LOG(RT_TAG_OS) << "SetInterruptMask_801a66e0 called: mask=0x" << std::hex << mask << std::dec
                  << " enable=" << enable
                  << " (forcing return 0 to break loop)" << std::endl;
    }
    return 0;
}

PPC_NATIVE_OVERRIDE(801FA238 /*mkw:801A65AC*/, OS__DisableInterrupts_801a65ac, int32_t, (), ());
PPC_NATIVE_OVERRIDE(801FA24C /*mkw:801A65C0*/, OSEnableInterrupts_Guest_801a65c0, int32_t, (), ());
PPC_NATIVE_OVERRIDE(801FA260 /*mkw:801A65D4*/, OSRestoreInterrupts_Guest_801a65d4, int32_t, (int32_t level), (level));
PPC_NATIVE_OVERRIDE(801FA2B4 /*mkw:801A661C*/, OS____InterruptInit_801a661c, uint32_t, (uint32_t r3, uint32_t r4, uint32_t r5, uint32_t r6, uint32_t r7, uint32_t r8), (r3, r4, r5, r6, r7, r8));
PPC_NATIVE_OVERRIDE(801FA328 /*mkw:801A66E0*/, SetInterruptMask_801a66e0, uint32_t, (uint32_t mask, uint32_t enable), (mask, enable));
PPC_NATIVE_OVERRIDE(801F5BB8 /*mkw:801A00E0*/, OS__ExceptionInit_801a00e0, uint32_t, (uint32_t r3, uint32_t r4, uint32_t r5, uint32_t r6, uint32_t r7, uint32_t r8, uint32_t r20), (r3, r4, r5, r6, r7, r8, r20));
PPC_NATIVE_OVERRIDE(8022ECC4 /*mkw:80168FA0*/, EXIInit_80168fa0, uint32_t, (), ());
REGISTER_NATIVE_FUNCTION(0x801FA284 /*mkw:801A65F8*/, __OSSetInterruptHandler_801a65f8_hle);
REGISTER_NATIVE_FUNCTION(0x801FA688 /*mkw:801A69BC*/, __OSUnmaskInterrupts_801a69bc_hle);

// OS____MaskInterrupts (0x801a693c): stubbed out because its verification loop reads MMIO
// registers we don't emulate, which would spin forever.
extern "C" uint32_t OS____MaskInterrupts_801a693c(uint32_t mask, uint32_t unmask)
{
    static std::atomic<int> call_count{0};
    const int count = call_count.fetch_add(1);
    
    if (count < 5) {
        RT_LOG(RT_TAG_OS) << "OS____MaskInterrupts_801a693c called: mask=0x" << std::hex << mask
                  << " unmask=0x" << unmask << std::dec 
                  << " (stubbed to prevent MMIO verification loop)" << std::endl;
    }
    
    // Update our internal mask state
    uint32_t old_mask = g_interrupt_mask.load();
    uint32_t new_mask = old_mask;
    
    if (unmask) {
        new_mask = old_mask & ~mask;  // Clear bits
    } else {
        new_mask = old_mask | mask;   // Set bits
    }
    
    g_interrupt_mask.store(new_mask);
    
    // Return the previous mask state
    return old_mask;
}

PPC_NATIVE_OVERRIDE(801FA600 /*mkw:801A693C*/, OS____MaskInterrupts_801a693c, uint32_t, (uint32_t mask, uint32_t unmask), (mask, unmask));

// ----------------------------------------------------------------------------
// EXISelect / EXIDeselect - HLE Stubs (0x801689d0 / 0x80168b00)
// Real implementation touches the EXI registers at 0xCC0068xx; stub returns 1 (success).
// ----------------------------------------------------------------------------

extern "C" uint32_t EXISelect_801689d0(uint32_t channel, uint32_t device, uint32_t frequency)
{
    // Log occasionally to avoid spam if polled frequently
    static int log_counter = 0;
    if (log_counter++ < 10) {
        RT_LOG(RT_TAG_OS) << "EXISelect_801689d0 called: channel=" << channel
                  << " device=" << device << " freq=" << frequency 
                  << " (stubbed success)" << std::endl;
    }
    return 1; // Return 1 (true) to indicate successful selection
}

// Body for the EXI stubs that take only a channel and report success: the real
// ops drive EXI MMIO (0xCC0068xx) we do not emulate, and the callers loop until they
// see success. Each keeps its own log budget and wording; the registrations
// stay spelled out below because the translator scans them by text.
#define EXI_CHANNEL_STUB(name, logLimit, channelLabel)                    \
    extern "C" uint32_t name(uint32_t channel)                            \
    {                                                                     \
        static int log_count = 0;                                         \
        if (log_count++ < (logLimit)) {                                   \
            RT_LOG(RT_TAG_OS) << #name " called: " channelLabel           \
                      << channel << " (stubbed success)" << std::endl;    \
        }                                                                 \
        return 1;                                                         \
    }

EXI_CHANNEL_STUB(EXIDeselect_80168b00, 10, "channel=")

// Register the functions
PPC_NATIVE_OVERRIDE(8022E6D8 /*mkw:801689D0*/, EXISelect_801689d0, uint32_t, (uint32_t channel, uint32_t device, uint32_t frequency), (channel, device, frequency));
PPC_NATIVE_OVERRIDE(8022E804 /*mkw:80168B00*/, EXIDeselect_80168b00, uint32_t, (uint32_t channel), (channel));

// ----------------------------------------------------------------------------
// SetExiInterruptMask (0x80167e78): stubbed no-op, our fake EXI devices need no interrupt masking.
// ----------------------------------------------------------------------------
extern "C" void SetExiInterruptMask_80167e78(uint32_t channel, uint32_t exi_struct_ptr)
{
    // channel: r3 (0, 1, 2)
    // exi_struct_ptr: r4
    // This function is void and typically just modifies internal OS masks.
    // We treat it as a successful no-op.
}

// Register the function
PPC_NATIVE_OVERRIDE_VOID(8022DA7C /*mkw:80167E78*/, SetExiInterruptMask_80167e78, (uint32_t channel, uint32_t exi_struct_ptr), (channel, exi_struct_ptr));

// ----------------------------------------------------------------------------
// EXI Transaction Stubs (Imm, Dma, Sync, Unlock)
// ----------------------------------------------------------------------------

// The console's battery-backed SRAM (EXI channel 0, device 1), as __OSInitSram reads it once at boot: a 4-byte command
// 0x20000100 and a 64-byte DMA read. Only the stereo flag (+0x13 bit 2, OSGetSoundMode) and its checksum pair (+0x00 /
// +0x02, as UnlockSram computes them) are set, everything else is 0. All zeros would mean a console set to mono, which
// games take as the player's choice; a console leaves the factory set to stereo. Nothing is kept between runs.
// Switch: OPGA_HLE_SRAM=0 leaves the read empty.
constexpr uint32_t kExiCommandReadSram = 0x20000100, kSramSize = 0x40;
uint32_t g_exiChannel0Command = 0;

void FillDefaultSram(uint32_t buffer)
{
    for (uint32_t i = 0; i < kSramSize; i += 4) Memory::Write32(buffer + i, 0);
    Memory::Write8(buffer + 0x13, 0x04);
    uint16_t sum = 0, inverse = 0;
    for (uint32_t i = 0x0C; i < 0x14; i += 2) {
        const uint16_t v = Memory::Read16(buffer + i);
        sum = static_cast<uint16_t>(sum + v);
        inverse = static_cast<uint16_t>(inverse + static_cast<uint16_t>(~v));
    }
    Memory::Write16(buffer + 0x00, sum);
    Memory::Write16(buffer + 0x02, inverse);
}

// EXIImm
// Address: 0x80167f68
// Behavior: Performs an Immediate transfer (1-4 bytes) over EXI.
//           Stub: Return 1 (success). If it's a read, we clear the buffer.
extern "C" uint32_t EXIImm_80167f68(uint32_t channel, uint32_t buffer, uint32_t length, uint32_t type, uint32_t callback)
{
    // type: 0=Read, 1=Write, 2=RW
    if (channel == 0 && type == 1 && length == 4) g_exiChannel0Command = Memory::Read32(buffer);
    // If reading, clear the destination buffer to 0 to be safe.
    if (type == 0 || type == 2) {
        try {
            for (uint32_t i = 0; i < length; ++i) {
                ::Memory::Write8(buffer + i, 0);
            }
        } catch (...) {
            RT_LOG(RT_TAG_OS) << "EXIImm: Failed to write to guest buffer 0x" << std::hex << buffer << std::dec << std::endl;
        }
    }
    
    // Log only occasionally
    static int log_count = 0;
    if (log_count++ < 5) {
        RT_LOG(RT_TAG_OS) << "EXIImm_80167f68 called: chan=" << channel << " len=" << length << " type=" << type << " (stubbed success)" << std::endl;
    }
    return 1; // Success
}

// EXIDma
// Address: 0x80168288
// Behavior: Performs a DMA transfer over EXI.
//           Stub: Return 1 (success). The SRAM read returns a console's defaults.
extern "C" uint32_t EXIDma_80168288(uint32_t channel, uint32_t buffer, uint32_t length, uint32_t type, uint32_t callback)
{
    if (channel == 0 && type == 0 && length == kSramSize && g_exiChannel0Command == kExiCommandReadSram) {
        const char* v = std::getenv("OPGA_HLE_SRAM");
        if (!(v && v[0] == '0')) FillDefaultSram(buffer);
    }
    static int log_count = 0;
    if (log_count++ < 5) {
        RT_LOG(RT_TAG_OS) << "EXIDma_80168288 called: chan=" << channel << " len=" << length << " (stubbed success)" << std::endl;
    }
    return 1; // Success
}

// EXISync
// Address: 0x80168380
// Behavior: Waits for the current EXI transfer to complete.
//           Stub: Return 1 (success) immediately.
EXI_CHANNEL_STUB(EXISync_80168380, 5, "chan=")

// EXIUnlock
// Address: 0x80169260
// Behavior: Unlocks the EXI channel and triggers any pending callbacks.
//           Stub: Return 1 (success) to bypass internal callback logic that causes the 0x0 crash.
EXI_CHANNEL_STUB(EXIUnlock_80169260, 5, "chan=")

// OSSetPowerCallback HLE removed: the power-button / STM API is RVL-only. GOQEAF has no PowerCallback function and no
// Hollywood register access at all (no lis 0xCD00 anywhere in main.dol), so __OSDefaultPowerCallback and its SDA globals do not exist.

PPC_NATIVE_OVERRIDE(8022DB70 /*mkw:80167F68*/, EXIImm_80167f68, uint32_t, (uint32_t channel, uint32_t buffer, uint32_t length, uint32_t type, uint32_t callback), (channel, buffer, length, type, callback));
PPC_NATIVE_OVERRIDE(8022DE6C /*mkw:80168288*/, EXIDma_80168288, uint32_t, (uint32_t channel, uint32_t buffer, uint32_t length, uint32_t type, uint32_t callback), (channel, buffer, length, type, callback));
PPC_NATIVE_OVERRIDE(8022DF58 /*mkw:80168380*/, EXISync_80168380, uint32_t, (uint32_t channel), (channel));
PPC_NATIVE_OVERRIDE(8022EF8C /*mkw:80169260*/, EXIUnlock_80169260, uint32_t, (uint32_t channel), (channel));

// IPCWriteReg / IPCReadReg / IPCCltInit HLEs removed: IPC (Broadway <-> IOS) is Wii-only. GOQEAF has no IPC library and
// never addresses the Hollywood IPC registers (no lis 0xCD00 in main.dol; the SDK MMIO it uses is 0xCC00xxxx, e.g.
// __OSInterruptInit 801fa2e8), so IPCInit, IPCCltInit, iosCreateHeap and the IPC buffer globals do not exist.
