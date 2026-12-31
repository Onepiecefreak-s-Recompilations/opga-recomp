#include "ax_internal.h"

#include "abi_bridge.h"
#include "ax_mix_kernels.h"
#include "memory.h"
#include "ppc_runtime.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace AxDspHle {

uint32_t g_axTaskPtr = kAxDspTaskAddr;

// The guest RAM base the accessors in ax_internal.h resolve against, and the bytes of one host run from it.
std::atomic<uint8_t*> g_mixMem1{nullptr};
std::atomic<uint32_t> g_mixRamSize{0};

void RefreshMixMemoryMap() {
    uint8_t* mem1 = nullptr;
    uint32_t size = 0;
    for (const size_t span : {Memory::kRamSize, Memory::kMem1Size}) {  // MEM1 and mod RAM, else MEM1 alone
        if (Memory::Contains(Memory::kMem1CachedBase, span)) {
            mem1 = Memory::GetPointer(Memory::kMem1CachedBase, span);
            size = static_cast<uint32_t>(span);
            break;
        }
    }
    g_mixRamSize.store(0, std::memory_order_relaxed);
    g_mixMem1.store(mem1, std::memory_order_relaxed);
    g_mixRamSize.store(size, std::memory_order_relaxed);
}

uint32_t ReadGuestU32OrZero(uint32_t addr) {
    uint32_t value = 0;
    Memory::TryRead32(addr, value);
    return value;
}

void MarkDspInitialized() {
    Memory::TryWrite32(kDspInitializedAddr, 1);
}

void ResetDspTaskGlobals() {
    Memory::TryWrite32(kDspAssertPendingAddr, 0);
    Memory::TryWrite32(kDspAssertTaskAddr, 0);
    Memory::TryWrite32(MKW_GADDR(803F8AC8 /*mkw:80386618*/), 0);
    Memory::TryWrite32(kDspCurrentTaskAddr, 0);
    Memory::TryWrite32(kDspFirstTaskAddr, 0);
    Memory::TryWrite32(kDspRunningTaskAddr, 0);
}

void LinkSingleDspTask(uint32_t taskPtr) {
    if (taskPtr == 0) {
        return;
    }
    g_axTaskPtr = taskPtr;
    Memory::TryWrite32(kDspCurrentTaskAddr, taskPtr);
    Memory::TryWrite32(kDspFirstTaskAddr, taskPtr);
    Memory::TryWrite32(kDspRunningTaskAddr, taskPtr);
    Memory::TryWrite32(taskPtr + 0x38u, 0);
    Memory::TryWrite32(taskPtr + 0x3cu, 0);
}

uint32_t HashEctorGuest(uint32_t addr, uint32_t length) {
    if (length == 0 || length > 0x10000u || !Memory::Contains(addr, length)) {
        return 0;
    }

    uint32_t crc = 0;
    for (uint32_t i = 0; i < length; ++i) {
        crc ^= Memory::Read8(addr + i);
        crc = (crc << 3) | (crc >> 29);
    }
    return crc;
}

void InvokeAxTaskCallback(uint32_t callbackOffset, bool passTask) {
    if (g_axTaskPtr == 0) {
        return;
    }
    const uint32_t callback = Memory::Read32(g_axTaskPtr + callbackOffset);
    if (callback == 0) {
        return;
    }

    CpuContext* cpu = TryGetCpuContext();
    if (!cpu) {
        cpu = &GetPersistentCpuContext();
    }
    CpuContextScope scope(cpu);
    if (passTask) {
        cpu->gpr[3] = g_axTaskPtr;
    }
    InvokeIndirectCpu(callback, cpu);
}

void WriteGuestS32Buffer(uint32_t addr, const int* src, size_t count) {
    if (!addr) {
        return;
    }
    // AX mix buffers are contiguous guest ranges; resolve the range once instead
    // of paying a per-word address translation.
    if (uint8_t* host = MixResolveRange(addr, count * sizeof(uint32_t))) {
        AxMixKernels::StoreBigEndian32(host, src, count);
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        Memory::Write32(addr + static_cast<uint32_t>(i * 4), static_cast<uint32_t>(src[i]));
    }
}

void ReadGuestS32Buffer(uint32_t addr, int* dst, size_t count) {
    if (const uint8_t* host = MixResolveRange(addr, count * sizeof(uint32_t))) {
        AxMixKernels::LoadBigEndian32(dst, host, count);
        return;
    }
    for (size_t i = 0; i < count; ++i) {
        dst[i] = static_cast<int32_t>(Memory::Read32(addr + static_cast<uint32_t>(i * 4)));
    }
}

} // namespace AxDspHle
