// Failed allocations of the game's heaps, which the game itself does not report.
//
// 802BC2C4(size, heap, tag) and 802BBEE4(size, heap, tag) return 0 when no free block is large enough. Callers such as
// the texture unpacker 802CCE24 ("Unpac Tex") then leave an empty record that is drawn anyway (a null texture entry in
// 802DDE70). These wrappers only log: each failure (the first 32, then every 256th) with size, tag, caller and what the
// heap has left, and the heap's free space every 30 s. Heap table 0x803E2F08, current heap r13-0x6EE0; blocks form a
// ring (+0 next) with the size at +8, positive when free.
// Both allocators are wrap sites of projects/opga/sites.toml (provider = "hub"); AttachHeapWatch binds the wrappers at
// boot as the Hook Hub's runtime tier (HookHub::AttachRuntime, mods/integrated.h); they run the allocator (and the
// heap.alloc_failed point of mods/points/heap.cpp, when it has a subscriber) through HookHub::Next.
// Switch: OPGA_HLE_HEAP_WATCH=0.
#include "abi_bridge.h"
#include "hle/opga/opga_hle_switch.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/sites.h"
#include "ppc_runtime.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

OPGA_SITE(game_Mem__AllocFromHeap)  // 802BC2C4
OPGA_SITE(game_Mem__AllocHandleFromHeap)  // 802BBEE4

namespace {

constexpr uint32_t kHeapTable = 0x803E2F08, kCurrentHeap = 0x803FFDA0 - 0x6EE0;

struct HeapState { uint32_t free = 0, largest = 0, freeBlocks = 0, blocks = 0; bool ok = false; };

// MEM1 and mod RAM (cached): a heap walk may meet pointers into mod RAM (docs/mod-system-phase3.md step 1).
bool InRam(uint32_t a) { return a >= Memory::kMem1CachedBase && a < Memory::kRamCachedEnd; }

HeapState Walk(uint32_t heap) {
    HeapState s;
    uint32_t desc = 0, tail = 0, first = 0;
    if (!InRam(heap) || !Memory::TryRead32(heap, desc) || !InRam(desc) || !Memory::TryRead32(desc, first)) return s;
    tail = first;
    for (uint32_t b = first; s.blocks < 100000;) {
        uint32_t size = 0, next = 0;
        if (!InRam(b) || !Memory::TryRead32(b + 8, size) || !Memory::TryRead32(b, next)) return s;  // damaged ring
        ++s.blocks;
        if (static_cast<int32_t>(size) > 0) {
            ++s.freeBlocks;
            s.free += size;
            if (size > s.largest) s.largest = size;
        }
        b = next;
        if (b == tail) { s.ok = true; break; }
    }
    return s;
}

std::string Tag(uint32_t address) {
    std::string t;
    for (uint32_t i = 0; InRam(address + i) && i < 32; ++i) {
        const uint8_t c = Memory::Read8(address + i);
        if (c == 0) break;
        t.push_back(c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '?');
    }
    return t;
}

void Allocate(CpuContext* ctx, const mods::Site& site) {
    const uint32_t size = ctx->gpr[3], tag = ctx->gpr[5], lr = ctx->lr;
    int32_t index = static_cast<int32_t>(ctx->gpr[4]);
    mods::HookHub::Next(site)(ctx);
    static const bool enabled = OpgaHleEnabled("OPGA_HLE_HEAP_WATCH");
    if (!enabled) return;
    if (index < 0) index = static_cast<int32_t>(Memory::Read32(kCurrentHeap));
    if (index < 0 || index > 15) return;
    const bool failed = ctx->gpr[3] == 0 && size != 0;
    static uint64_t failures = 0;
    static auto nextReport = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const bool report = now >= nextReport;
    if (failed) ++failures;
    if (!report && !(failed && (failures <= 32 || failures % 256 == 0))) return;
    const HeapState s = Walk(Memory::Read32(kHeapTable + 4 * static_cast<uint32_t>(index)));
    if (failed) {
        std::fprintf(stderr, "[opga] heap %d: allocation #%llu FAILED size=0x%X tag=\"%s\" lr=0x%08X\n", index,
                     static_cast<unsigned long long>(failures), size, Tag(tag).c_str(), lr);
    }
    std::fprintf(stderr, "[opga] heap %d: free=0x%X largest=0x%X free blocks=%u of %u%s\n", index, s.free, s.largest,
                 s.freeBlocks, s.blocks, s.ok ? "" : " (block ring DAMAGED)");
    if (report) nextReport = now + std::chrono::seconds(30);
}

} // namespace

extern "C" void OpgaHeap_AllocTop(CpuContext* ctx) { Allocate(ctx, mods::site::game_Mem__AllocFromHeap); }
extern "C" void OpgaHeap_AllocHandle(CpuContext* ctx) { Allocate(ctx, mods::site::game_Mem__AllocHandleFromHeap); }

void mods::integrated::AttachHeapWatch() {
    HookHub::AttachRuntime(site::game_Mem__AllocFromHeap, &OpgaHeap_AllocTop, "OpgaHeap_AllocTop");
    HookHub::AttachRuntime(site::game_Mem__AllocHandleFromHeap, &OpgaHeap_AllocHandle, "OpgaHeap_AllocHandle");
}
