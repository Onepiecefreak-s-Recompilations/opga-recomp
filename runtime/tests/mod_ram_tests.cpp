// Mod RAM and the runtime arena (runtime/include/mods/mod_ram.h; docs/mod-system-phase3.md step 1, design 11.3): the
// arena's first fit, free, merge, alignment, owner rows and exhaustion; on the shipped memory map, the three windows
// aliasing at both ends, one host range across 0x81800000, 0x82000000 unmapped, the widened helpers and the thunk
// pool's trap fill. Linked with memory.cpp, the DI register device and the platform's guest_flat_memory.
#include "guest_flat_memory.h"
#include "gx_guest_write.h"
#include "hle/audio/ax_internal.h"
#include "memory.h"
#include "mods/mod_ram.h"
#include "system_bridge.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>

void SystemBridge::DumpCpuState(const CpuContext*) {}
void ShowRuntimeFatalPopup(std::string_view, std::string_view) noexcept { std::abort(); }
extern "C" void GX_HLE_FIFO_WriteFloat(float) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write32(uint32_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write16(uint16_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write8(uint8_t) { std::abort(); }

namespace AxDspHle {
std::atomic<uint8_t*> g_mixMem1{nullptr};
std::atomic<uint32_t> g_mixRamSize{0};
}  // namespace AxDspHle

namespace {

namespace modram = mods::modram;

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

bool Throws(uint32_t address) {
    try {
        (void)Memory::Read32(address);
    } catch (const Memory::AccessViolation&) {
        return true;
    }
    return false;
}

// ------------------------------------------------------------------------------------------------- the arena

void TestArena() {
    constexpr uint32_t kBase = 0x81800000u, kSize = 0x1000u;
    modram::Arena arena(kBase, kSize);
    Check(arena.Used() == 0 && arena.LargestFree() == kSize && arena.Blocks().empty(), "arena: starts empty");

    const uint32_t a = arena.Allocate(0x100, "mod-a", "first");
    const uint32_t b = arena.Allocate(0x41, "mod-b", "rounded to 32");
    const uint32_t c = arena.Allocate(0x20, "mod-a", "third");
    Check(a == kBase && b == kBase + 0x100 && c == kBase + 0x160, "arena: first fit lays blocks out one after another");
    Check(arena.Find(b) && arena.Find(b)->size == 0x60 && arena.Find(b)->owner == "mod-b",
          "arena: a size is rounded up to the alignment");
    Check(arena.Find(b + 0x5F) == arena.Find(b) && arena.Find(c + 0x20) == nullptr && arena.Find(kBase - 1) == nullptr,
          "arena: Find takes any byte of a block and nothing else");

    const uint32_t aligned = arena.Allocate(1, "mod-c", "page", 0x200);
    Check(aligned == kBase + 0x200, "arena: a 0x200 alignment skips to the next 0x200 boundary");
    Check(arena.Allocate(0x20, "mod-c", "in the gap") == kBase + 0x180, "arena: the gap before an aligned block is used");

    // Owner rows: blocks and bytes per owner, by name.
    const auto uses = arena.UseByOwner();
    Check(uses.size() == 3 && uses[0].owner == "mod-a" && uses[0].blocks == 2 && uses[0].bytes == 0x120 &&
              uses[1].owner == "mod-b" && uses[1].bytes == 0x60 && uses[2].owner == "mod-c" && uses[2].blocks == 2,
          "arena: use per owner");

    // Free and merge: a and b free side by side are one gap of 0x160.
    Check(arena.Free(a) && arena.Free(b), "arena: free");
    Check(!arena.Free(a) && !arena.Free(kBase + 0x10), "arena: a second free and a free inside a block are refused");
    Check(arena.LargestFree() >= 0x160, "arena: two freed neighbours are one gap");
    Check(arena.Allocate(0x160, "mod-d", "merged") == kBase, "arena: the merged gap holds a block of both sizes");

    // Exhaustion: the gaps left are 0x818001A0-0x818001FF (0x60) and the tail from 0x81800400 (0xC00); past them, 0.
    Check(arena.LargestFree() == 0xC00, "arena: the largest gap is the tail");
    Check(arena.Allocate(0xC20, "mod-e", "too big") == 0, "arena: a block larger than every gap is refused");
    Check(arena.Allocate(0xC00, "mod-e", "the tail") == kBase + 0x400, "arena: the tail fills up");
    Check(arena.LargestFree() == 0x60 && arena.Allocate(0x60, "mod-e", "the last gap") == kBase + 0x1A0,
          "arena: the last gap fills up");
    Check(arena.LargestFree() == 0 && arena.Used() == kSize, "arena: full");
    Check(arena.Allocate(0x20, "mod-e", "full") == 0, "arena: a full arena refuses");
    Check(arena.Allocate(0, "mod-e", "empty") == 0 && arena.Allocate(4, "mod-e", "bad", 3) == 0 &&
              arena.Allocate(4, "mod-e", "bad", 2) == 0,
          "arena: size 0 and an alignment that is not a power of two of at least 4 are refused");
    Check(arena.Used() + arena.LargestFree() <= kSize, "arena: used + free stay in the arena");

    modram::Arena whole(kBase, kSize);
    Check(whole.Allocate(kSize, "mod-f", "all") == kBase && whole.LargestFree() == 0, "arena: one block can take it all");
    Check(whole.Allocate(kSize + 1, "mod-f", "more") == 0, "arena: nothing larger than the arena");

    // The runtime arena: 0x81800000-0x81FFBFFF, failures kept for the report.
    modram::ResetForTests();
    const uint32_t first = modram::Allocate(0x10000, "cheats-menu", "flags, selector table, labels");
    const uint32_t second = modram::Allocate(0x1000, "adventure-autosave", "\"Saving\" texture");
    Check(first == modram::kArenaBase && second == modram::kArenaBase + 0x10000, "runtime arena: blocks from 0x81800000");
    Check(modram::Allocate(modram::kArenaSize, "mod-g", "too big") == 0 && modram::Failures().size() == 1 &&
              modram::Failures()[0].find("mod-g asked for 0x7FC000 bytes") != std::string::npos,
          "runtime arena: an exhausted request is a failure row naming the owner");
    Check(modram::Blocks().size() == 2 && modram::Used() == 0x11000, "runtime arena: blocks and use");
    Check(modram::Free(second) && modram::Blocks().size() == 1, "runtime arena: free");
    const uint32_t quiet = modram::AllocateQuiet(0x40, "text-service", "label", 32);
    Check(quiet == second && modram::Blocks().size() == 2 && modram::Blocks()[1].owner == "text-service",
          "runtime arena: a quiet allocation is a block like any other");
    modram::ResetForTests();
    Check(modram::Blocks().empty() && modram::Failures().empty(), "runtime arena: reset");
}

void TestWindows() {
    static_assert(modram::ToPhysical(0x81800000u) == 0x01800000u && modram::ToUncached(0x01FFFFFFu) == 0xC1FFFFFFu &&
                  modram::ToCached(0xC1800004u) == 0x81800004u);
    static_assert(!modram::Contains(0x817FFFFFu) && !modram::Contains(0x82000000u) && !modram::Contains(0x02000000u) &&
                  !modram::Contains(0xC2000000u) && !modram::Contains(0x017FFFFFu) && modram::Contains(0xC1FFFFFFu));
    static_assert(modram::ToPhysical(0x80001000u) == 0u, "an address outside mod RAM has no mod RAM alias");
    static_assert(modram::kThunkPoolBase == 0x81FFC000u && modram::kThunkCount == 4096 &&
                  modram::kArenaEnd == 0x81FFC000u && modram::kArenaSize == 0x7FC000u);
}

// --------------------------------------------------------------------------------------- the shipped memory map

void TestAliasing() {
    // Both ends of mod RAM in all three windows, written through each window in turn.
    const uint32_t offsets[] = {0u, 4u, modram::kSize - 8u, modram::kSize - 4u};
    const uint32_t windows[] = {modram::kPhysicalBase, modram::kBase, modram::kUncachedBase};
    uint32_t value = 0x11223344u;
    for (const uint32_t writer : windows) {
        for (const uint32_t offset : offsets) {
            Memory::Write32(writer + offset, ++value);
            for (const uint32_t reader : windows) {
                char what[96];
                std::snprintf(what, sizeof(what), "aliasing: 0x%08X written, 0x%08X read", writer + offset, reader + offset);
                Check(Memory::Read32(reader + offset) == value, what);
                if (GuestFlat::IsActive() && !GuestFlat::RequiresCheckedAccess()) {
                    uint32_t raw = 0;
                    std::memcpy(&raw, MKW_FLAT_GUEST_BASE + reader + offset, 4);
                    Check(__builtin_bswap32(raw) == value, std::string("aliasing through the flat guest view: ") + what);
                }
            }
        }
    }
    // MEM1 is untouched by a mod RAM write: its last word stays what it was.
    Memory::Write32(0x817FFFFCu, 0xA5A5A5A5u);
    Memory::Write32(0x81800000u, 0x5A5A5A5Au);
    Check(Memory::Read32(0x817FFFFCu) == 0xA5A5A5A5u && Memory::Read32(0x017FFFFCu) == 0xA5A5A5A5u,
          "aliasing: MEM1's last word is its own");
}

void TestOneHostRange() {
    for (const uint32_t base : {0x00000000u, 0x80000000u, 0xC0000000u}) {
        const uint32_t edge = base + 0x01800000u;
        Check(Memory::Contains(edge - 0x10u, 0x20u), "one range: 0x20 bytes across the MEM1 / mod RAM edge are mapped");
        Check(Memory::Contains(base, Memory::kRamSize), "one range: MEM1 and mod RAM are one 32 MiB range");
        uint8_t* across = Memory::GetPointer(edge - 0x10u, 0x20u);
        Check(across != nullptr && across + 0x10 == Memory::GetPointer(edge, 1) &&
                  across == Memory::GetPointer(edge - 0x10u, 1),
              "one range: the host bytes run on across the edge");
        // A word straddling the edge, through the checked path.
        Memory::Write8(edge - 2u, 0x12);
        Memory::Write8(edge - 1u, 0x34);
        Memory::Write8(edge, 0x56);
        Memory::Write8(edge + 1u, 0x78);
        Check(Memory::Read32(edge - 2u) == 0x12345678u, "one range: a word across the edge reads as one");
    }
    Check(Memory::GetPointer(0x80000000u, 1) == Memory::GetPointer(0x00000000u, 1) &&
              Memory::GetPointer(0x81FFFFFFu, 1) == Memory::GetPointer(0xC1FFFFFFu, 1),
          "one range: every window hands out the same host bytes");
}

void TestUnmapped() {
    for (const uint32_t end : {0x02000000u, 0x82000000u, 0xC2000000u}) {
        Check(!Memory::Contains(end, 1) && !Memory::Contains(end - 4u, 8u), "unmapped: nothing past the end of mod RAM");
        Check(Memory::Contains(end - 4u, 4u), "unmapped: the last word of mod RAM is mapped");
        Check(Throws(end), "unmapped: a read past mod RAM faults");
    }
    Check(GuestFlat::HostPointer(0x82000000u) == nullptr && GuestFlat::HostPointer(0x81FFFFFFu) != nullptr,
          "unmapped: the flat mapping ends at 0x82000000");
}

void TestHelpers() {
    Check(CanonicalizeGxMainRamAddress(0x81800000u) == 0x01800000u &&
              CanonicalizeGxMainRamAddress(0xC1FFFFE0u) == 0x01FFFFE0u &&
              CanonicalizeGxMainRamAddress(0x01C00000u) == 0x01C00000u &&
              CanonicalizeGxMainRamAddress(0x817FFFE0u) == 0x017FFFE0u &&
              CanonicalizeGxMainRamAddress(0x82000000u) == 0x82000000u,
          "GX: mod RAM addresses canonicalize to their physical address");
    Check(GxGuestWrite::GenerationForRange(0x81C00000u, 0x100u) != GxGuestWrite::kUntracked &&
              GxGuestWrite::GenerationForRange(0x82000000u, 0x100u) == GxGuestWrite::kUntracked,
          "GX: mod RAM is tracked by the write-generation map, past it is not");
    const uint64_t before = GxGuestWrite::GenerationForRange(0xC1E00000u, 0x20u);
    GxGuestWrite::NotifyWrite(0x81E00000u, 0x20u);
    Check(GxGuestWrite::GenerationForRange(0x01E00000u, 0x20u) != before, "GX: a write notice in mod RAM reaches every alias");
    // The AX mix resolves mod RAM like MEM1 (ax_internal.h; RefreshMixMemoryMap's span).
    AxDspHle::g_mixMem1.store(Memory::GetPointer(Memory::kMem1CachedBase, Memory::kRamSize));
    AxDspHle::g_mixRamSize.store(static_cast<uint32_t>(Memory::kRamSize));
    Check(AxDspHle::MixResolveRange(0x81800000u, 0x40u) == Memory::GetPointer(0x81800000u, 1) &&
              AxDspHle::MixResolveRange(0x01FFFFC0u, 0x40u) == Memory::GetPointer(0x81FFFFC0u, 1) &&
              AxDspHle::MixResolveRange(0xC17FFFF0u, 0x20u) == Memory::GetPointer(0x817FFFF0u, 1),
          "AX: mod RAM and a range across the edge resolve in every window");
    Check(AxDspHle::MixResolveRange(0x81FFFFF0u, 0x20u) == nullptr && AxDspHle::MixResolveRange(0x82000000u, 4u) == nullptr,
          "AX: nothing past mod RAM");
    AxDspHle::g_mixRamSize.store(static_cast<uint32_t>(Memory::kMem1Size));
    Check(AxDspHle::MixResolveRange(0x81800000u, 4u) == nullptr, "AX: a map of MEM1 alone does not reach mod RAM");
}

void TestThunkPool() {
    Check(modram::InitializeGuest(), "thunk pool: InitializeGuest finds mod RAM mapped");
    Check(modram::ThunkPoolFilled(), "thunk pool: every word is the trap");
    Check(Memory::Read32(0x81FFC000u) == modram::kTrapWord && Memory::Read32(0x01FFFFFCu) == modram::kTrapWord &&
              Memory::Read32(0xC1FFE000u) == 0x7FE00008u,
          "thunk pool: the trap at both ends and in the middle, in every window");
    Check(Memory::Read32(0x81FFBFFCu) != modram::kTrapWord, "thunk pool: the arena below it is not filled");
    Memory::Write32(0x81FFD000u, 0);
    Check(!modram::ThunkPoolFilled(), "thunk pool: a changed word is seen");
    Memory::Write32(0x81FFD000u, modram::kTrapWord);
}

}  // namespace

int main() {
    try {
        TestArena();
        TestWindows();
        Memory::Init(Memory::Config::GameCubeDefaults());
        TestAliasing();
        TestOneHostRange();
        TestUnmapped();
        TestHelpers();
        TestThunkPool();
        Memory::Reset();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: threw " << error.what() << "\n";
        return 1;
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "opga_mod_ram_tests: pass\n";
    return 0;
}
