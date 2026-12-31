#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

class Memory {
public:
    using DeferredReadCallback = bool (*)(void* user);

    // GameCube guest memory map: 24 MiB of MEM1 seen through its physical, cached and uncached windows, the runtime's
    // 8 MiB of mod RAM above it in the same windows, plus the locked cache. There is no second RAM bank; the 16 MiB of
    // ARAM is a DMA-only device (hle/opga/ar.cpp).
    static constexpr size_t kMem1Size = 24u * 1024u * 1024u;
    static constexpr uint32_t kMem1PhysicalBase = 0x00000000u;
    static constexpr uint32_t kMem1CachedBase = 0x80000000u;
    static constexpr uint32_t kMem1UncachedBase = 0xC0000000u;
    static constexpr uint32_t kMem1PhysicalEnd = kMem1PhysicalBase + static_cast<uint32_t>(kMem1Size);
    static constexpr uint32_t kMem1CachedEnd = kMem1CachedBase + static_cast<uint32_t>(kMem1Size);
    static constexpr uint32_t kMem1UncachedEnd = kMem1UncachedBase + static_cast<uint32_t>(kMem1Size);
    // Mod RAM (docs/mod-system-design.md 11.3, mods/mod_ram.h): 8 MiB directly above MEM1, in the same three windows
    // and on the same backing store, so 0x01800000, 0x81800000 and 0xC1800000 reach one byte and MEM1's last byte
    // runs on into mod RAM's first. The boot block keeps saying 24 MiB (system_bridge.cpp), so neither OSInit nor
    // the game's heaps ever hand it out.
    static constexpr size_t kModRamSize = 8u * 1024u * 1024u;
    static constexpr uint32_t kModRamPhysicalBase = kMem1PhysicalEnd;  // 0x01800000
    static constexpr uint32_t kModRamCachedBase = kMem1CachedEnd;      // 0x81800000
    static constexpr uint32_t kModRamUncachedBase = kMem1UncachedEnd;  // 0xC1800000
    static constexpr uint32_t kModRamPhysicalEnd = kModRamPhysicalBase + static_cast<uint32_t>(kModRamSize);
    static constexpr uint32_t kModRamCachedEnd = kModRamCachedBase + static_cast<uint32_t>(kModRamSize);
    static constexpr uint32_t kModRamUncachedEnd = kModRamUncachedBase + static_cast<uint32_t>(kModRamSize);
    // MEM1 and mod RAM together: one 32 MiB run in each window (the helpers that take any guest RAM byte).
    static constexpr size_t kRamSize = kMem1Size + kModRamSize;
    static constexpr uint32_t kRamPhysicalEnd = kModRamPhysicalEnd;  // 0x02000000
    static constexpr uint32_t kRamCachedEnd = kModRamCachedEnd;      // 0x82000000
    static constexpr uint32_t kRamUncachedEnd = kModRamUncachedEnd;  // 0xC2000000
    // Locked (L1 data) cache: 16 KiB at 0xE0000000 once LCEnable has run (GOQEAF LCEnable 801F6BA4 zeroes
    // 0x200 blocks of 32 bytes from 0xE0000000 with dcbz_l).
    static constexpr uint32_t kLockedCacheBase = 0xE0000000u;
    static constexpr size_t kLockedCacheSize = 16u * 1024u;

    struct RegionConfig {
        std::string name;
        uint32_t baseAddress = 0;
        size_t sizeBytes = 0;
    };

    struct Config {
        std::vector<RegionConfig> regions;
        // MEM1 and mod RAM (physical / cached / uncached) and the locked cache.
        static Config GameCubeDefaults();
    };

    class AccessViolation : public std::runtime_error {
    public:
        AccessViolation(uint32_t address, size_t length, std::string_view reason);

        uint32_t address() const noexcept { return address_; }
        size_t length() const noexcept { return length_; }
        std::string_view reason() const noexcept { return reason_; }

    private:
        uint32_t address_ = 0;
        size_t length_ = 0;
        std::string reason_;
    };

    static void Init(const Config& config);
    // Single flat MEM1 region. Not used by the shipped runtime, but the
    // translator integration-test harnesses emit calls to it.
    static void Init(size_t mem1Size);
    static void Reset();

    static uint8_t Read8(uint32_t addr);
    static uint16_t Read16(uint32_t addr);
    static uint32_t Read32(uint32_t addr);
    static uint64_t Read64(uint32_t addr);
    static float ReadFloat32(uint32_t addr);
    static double ReadFloat64(uint32_t addr);
    static void Write8(uint32_t addr, uint8_t val);
    static void Write16(uint32_t addr, uint16_t val);
    static void Write32(uint32_t addr, uint32_t val);
    static void Write64(uint32_t addr, uint64_t val);
    static void WriteFloat32(uint32_t addr, double val);
    static void WriteFloat64(uint32_t addr, double val);

    // Exception-safe scalar access for HLE code. These keep Read32/Write32's
    // full mapping behavior and only convert an unmapped address into a failure
    // result; they are deliberately not MemoryInline::Try*GuestScalar, which is
    // the translated-code fast path over the page table.
    static bool TryRead32(uint32_t addr, uint32_t& value) noexcept {
        try {
            value = Read32(addr);
            return true;
        } catch (const AccessViolation&) {
            return false;
        }
    }

    static bool TryWrite32(uint32_t addr, uint32_t value) noexcept {
        try {
            Write32(addr, value);
            return true;
        } catch (const AccessViolation&) {
            return false;
        }
    }

    static uint8_t* GetPointer(uint32_t addr);
    static uint8_t* GetPointer(uint32_t addr, size_t length);
    static bool Contains(uint32_t addr, size_t length = 1);

    static uint64_t RegisterDeferredRead(uint32_t addr, size_t length,
                                         DeferredReadCallback callback, void* user);
    static void ClearDeferredReads();

    // sizeBytes reports the storage actually allocated, which is not always the
    // configured size (aliased MEM1 windows are clamped to what is behind
    // them). Used by the crash dump.
    static std::vector<RegionConfig> DescribeRegions();
};

#include "guest_abi/memory_access.h"
