#pragma once

// AX/DSP HLE internals shared within this directory; ax_dsp.h is the public surface.
// Hot accessors stay header-inline because the shipped build links runtime shards without LTO.
//
// Layout: ax_mix.cpp is the DSP mailbox and task layer (mails, task list, callbacks, coefficient ROM); ax_gc.cpp is
// the GameCube AX microcode HLE it hands each command list to; ax_memory.cpp holds the guest-memory helpers and the
// DSP task globals below.

#include "isa/big_endian.h"
#include "guest_abi/guest_region.h"
#include "memory.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace AxDspHle {

constexpr uint32_t kMailCmdList = 0xBABE0000u;
constexpr uint32_t kMailCmdListMask = 0xFFFF0000u;
constexpr uint32_t kTaskMailToCpu = 0xDCD10000u;
constexpr uint32_t kTaskMailToDsp = 0xCDD10000u;
constexpr uint32_t kDspInit = kTaskMailToCpu | 0x0000u;
constexpr uint32_t kDspResume = kTaskMailToCpu | 0x0001u;
constexpr uint32_t kDspYield = kTaskMailToCpu | 0x0002u;
constexpr uint32_t kDspDone = kTaskMailToCpu | 0x0003u;
constexpr uint32_t kDspSync = kTaskMailToCpu | 0x0004u;
constexpr uint32_t kMailResume = kTaskMailToDsp | 0x0000u;
constexpr uint32_t kMailNewUCode = kTaskMailToDsp | 0x0001u;
constexpr uint32_t kMailReset = kTaskMailToDsp | 0x0002u;
constexpr uint32_t kMailContinue = kTaskMailToDsp | 0x0003u;
// The DSP coefficient ROM (dsp_coef.bin): four 0x200-halfword polyphase banks.
constexpr size_t kResamplingCoefficientCount = 0x800;
// g_axTaskPtr's value before the first DSPAddTask. GOQEAF has no AX library task (__AXDSPTask): its DSP tasks are the
// sal driver's 0x8038F1A0 (salInitDsp 8024f384) and __CARDUnlock's (8020b530), both passed in through DSPAddTask
// 80209420, so there is no task until then.
constexpr uint32_t kAxDspTaskAddr = 0u;
const uint32_t kDspInitializedAddr = MKW_GADDR(803F8AB8 /*mkw:80386608*/);
const uint32_t kDspAssertPendingAddr = MKW_GADDR(803F8AC0 /*mkw:80386610*/);
const uint32_t kDspAssertTaskAddr = MKW_GADDR(803F8AC4 /*mkw:80386614*/);
const uint32_t kDspCurrentTaskAddr = MKW_GADDR(803F8ACC /*mkw:8038661C*/);
const uint32_t kDspFirstTaskAddr = MKW_GADDR(803F8AD0 /*mkw:80386620*/);
const uint32_t kDspRunningTaskAddr = MKW_GADDR(803F8AD4 /*mkw:80386624*/);

extern uint32_t g_axTaskPtr;

// Host base of guest RAM (MEM1's cached alias) and how many bytes from it are one host run: MEM1 and the mod RAM above
// it (32 MiB), or MEM1 alone in a map without mod RAM. Refreshed by RefreshMixMemoryMap. The mix resolves guest ranges
// against it directly and falls back to Memory::Read* / Write* for anything else.
extern std::atomic<uint8_t*> g_mixMem1;
extern std::atomic<uint32_t> g_mixRamSize;

void RefreshMixMemoryMap();

// Host pointer for a guest range that lies entirely inside guest RAM (MEM1 and mod RAM: sound data a mod keeps there,
// docs/mod-system-design.md 11.3) through its physical, cached or uncached alias; nullptr otherwise.
inline uint8_t* MixResolveRange(uint32_t addr, size_t bytes) {
    const uint32_t ramSize = g_mixRamSize.load(std::memory_order_relaxed);
    if (bytes == 0 || bytes > ramSize) {
        return nullptr;
    }
    if (addr > UINT32_MAX - static_cast<uint32_t>(bytes - 1)) {
        return nullptr;
    }

    uint32_t offset = 0;
    if (addr < ramSize) {
        offset = addr;
    } else if (addr - Memory::kMem1CachedBase < ramSize) {
        offset = addr - Memory::kMem1CachedBase;
    } else if (addr - Memory::kMem1UncachedBase < ramSize) {
        offset = addr - Memory::kMem1UncachedBase;
    } else {
        return nullptr;
    }
    if (bytes > ramSize - offset) {
        return nullptr;
    }
    uint8_t* base = g_mixMem1.load(std::memory_order_relaxed);
    return base != nullptr ? base + offset : nullptr;
}

template <typename T>
inline T MixReadBE(uint32_t addr) {
    static_assert(std::is_same<T, uint16_t>::value || std::is_same<T, uint32_t>::value,
                  "the AX mix only reads 16- and 32-bit guest words");
    if (const uint8_t* host = MixResolveRange(addr, sizeof(T))) {
        T value = 0;
        std::memcpy(&value, host, sizeof(value));
        if constexpr (std::is_same<T, uint16_t>::value) {
            return MemoryInline::ByteSwap16(value);
        } else {
            return MemoryInline::ByteSwap32(value);
        }
    }
    if constexpr (std::is_same<T, uint16_t>::value) {
        return Memory::Read16(addr);
    } else {
        return Memory::Read32(addr);
    }
}

inline uint16_t MixRead16(uint32_t addr) { return MixReadBE<uint16_t>(addr); }

inline uint32_t MixRead32(uint32_t addr) { return MixReadBE<uint32_t>(addr); }

inline void MixWrite16(uint32_t addr, uint16_t value) {
    if (uint8_t* host = MixResolveRange(addr, sizeof(uint16_t))) {
        BigEndian::Write16(host, value);
        return;
    }
    Memory::Write16(addr, value);
}

uint32_t ReadGuestU32OrZero(uint32_t addr);

void MarkDspInitialized();

void ResetDspTaskGlobals();

void LinkSingleDspTask(uint32_t taskPtr);

uint32_t HashEctorGuest(uint32_t addr, uint32_t length);

void InvokeAxTaskCallback(uint32_t callbackOffset, bool passTask);

enum class MailState {
    WaitingForCmdListSize,
    WaitingForCmdListAddress,
    WaitingForNextTask,
};

inline uint32_t Hilo(uint16_t hi, uint16_t lo) {
    return (static_cast<uint32_t>(hi) << 16) | lo;
}

inline int16_t ClampS16(int64_t sample) {
    return static_cast<int16_t>(std::clamp<int64_t>(sample, -0x8000, 0x7fff));
}

inline int16_t ClampAdpcmS16(int64_t sample) {
    return static_cast<int16_t>(std::clamp<int64_t>(sample, -0x7fff, 0x7fff));
}

void WriteGuestS32Buffer(uint32_t addr, const int* src, size_t count);

void ReadGuestS32Buffer(uint32_t addr, int* dst, size_t count);

}
