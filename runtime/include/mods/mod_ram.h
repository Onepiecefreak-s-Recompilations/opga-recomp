#pragma once

// Mod RAM (docs/mod-system-design.md 11.3; docs/mod-system-phase3.md F1 and step 1): 8 MiB of guest RAM directly above
// MEM1, at 0x81800000 (cached), 0x01800000 (physical) and 0xC1800000 (uncached), on MEM1's backing store
// (memory.cpp GameCubeDefaults, Memory::kModRam*). The boot block still says 24 MiB, so neither OSInit nor the game's
// heaps hand out a byte of it; only the runtime does.
//
//   0x81800000-0x81FFBFFF  the runtime arena: first fit, host bookkeeping only (no header in guest RAM), an owner and a
//                          purpose per block. Its first block is the tables region (phase 4 step 2,
//                          docs/mod-system-phase4.md G4: the copies of the relocated game tables, owner runtime:tables,
//                          from kTablesBase, reserved by ReserveTables before any other block). The bundled mods' blocks
//                          follow it (the cheats menu's flags, selector table and labels; the adventure auto save's
//                          "Saving" texture), then text textures and records (phase 3 step 9).
//   0x81FFC000-0x81FFFFFF  the thunk pool (phase 3 step 2, design 9.5): 4,096 words, filled with trap 0x7FE00008.
//
// Mod RAM exists because translated code reaches only guest addresses; it is one plain region, not a budget (a PC has
// no memory limit here, docs/mod-system-phase3.md F15). If it ever runs out, the window gets wider (up to 40 MiB,
// design 11.3). Logs/mods-report.md lists the blocks and the use per owner.

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mods::modram {

inline constexpr uint32_t kPhysicalBase = 0x01800000u;
inline constexpr uint32_t kBase = 0x81800000u;  // the cached window: the address the runtime hands out
inline constexpr uint32_t kUncachedBase = 0xC1800000u;
inline constexpr uint32_t kSize = 0x00800000u;  // 8 MiB
inline constexpr uint32_t kEnd = kBase + kSize;  // 0x82000000, unmapped

inline constexpr uint32_t kThunkPoolBase = 0x81FFC000u;
inline constexpr uint32_t kThunkPoolSize = 0x4000u;
inline constexpr uint32_t kArenaBase = kBase;
inline constexpr uint32_t kArenaEnd = kThunkPoolBase;
inline constexpr uint32_t kArenaSize = kArenaEnd - kArenaBase;  // 0x7FC000
inline constexpr uint32_t kThunkCount = kThunkPoolSize / 4u;  // 4,096
inline constexpr uint32_t kTrapWord = 0x7FE00008u;             // trap (tw 31, r0, r0)
inline constexpr uint32_t kDefaultAlign = 32u;                 // GX textures and TLUTs, DMA blocks
// The tables region's fixed base (phase 4 step 2, G4): the translator lays the copies out from here (TablesLayout.Base),
// and check-tables compares the two.
inline constexpr uint32_t kTablesBase = 0x81800000u;
static_assert(kTablesBase == kArenaBase, "the tables region is the arena's first block");

// The window an address lies in; offsets are from the window's base.
enum class Window { None, Physical, Cached, Uncached };
constexpr Window WindowOf(uint32_t address) {
    if (address - kPhysicalBase < kSize) return Window::Physical;
    if (address - kBase < kSize) return Window::Cached;
    if (address - kUncachedBase < kSize) return Window::Uncached;
    return Window::None;
}
constexpr bool Contains(uint32_t address) { return WindowOf(address) != Window::None; }
// The same byte in another window; 0 for an address outside mod RAM.
constexpr uint32_t Offset(uint32_t address) {
    switch (WindowOf(address)) {
    case Window::Physical: return address - kPhysicalBase;
    case Window::Cached: return address - kBase;
    case Window::Uncached: return address - kUncachedBase;
    default: return 0;
    }
}
constexpr uint32_t ToPhysical(uint32_t address) { return Contains(address) ? kPhysicalBase + Offset(address) : 0u; }
constexpr uint32_t ToCached(uint32_t address) { return Contains(address) ? kBase + Offset(address) : 0u; }
constexpr uint32_t ToUncached(uint32_t address) { return Contains(address) ? kUncachedBase + Offset(address) : 0u; }

struct Block {
    uint32_t address = 0;  // cached window
    uint32_t size = 0;     // rounded up to the alignment
    std::string owner;     // a mod id, or "runtime:<part>"
    std::string what;
};

struct OwnerUse {
    std::string owner;
    uint32_t blocks = 0;
    uint32_t bytes = 0;
};

// First-fit allocator over [base, base + size), with the books on the host: freeing a block leaves a gap, and gaps
// next to each other are one gap (the merge is the map's order). Not thread-safe; the runtime arena below locks.
class Arena {
public:
    Arena(uint32_t base, uint32_t size);  // base != 0 (0 is the failure value)

    // 0 when no gap holds `size` bytes at `align` (a power of two, at least 4; 32 by default) or size is 0. The size is
    // rounded up to the alignment.
    uint32_t Allocate(uint32_t size, std::string owner, std::string what, uint32_t align = kDefaultAlign);
    // False for an address that is not the start of a block.
    bool Free(uint32_t address);
    // The block that holds `address` (any byte of it), or nullptr.
    const Block* Find(uint32_t address) const;

    std::vector<Block> Blocks() const;        // by address
    std::vector<OwnerUse> UseByOwner() const;  // by owner name
    uint32_t Used() const;
    uint32_t LargestFree() const;
    uint32_t base() const { return base_; }
    uint32_t size() const { return size_; }

private:
    uint32_t base_ = 0;
    uint32_t size_ = 0;
    std::map<uint32_t, Block> blocks_;
};

// The runtime arena (0x81800000-0x81FFBFFF), shared by every part of the runtime; each call locks. Allocating needs no
// guest memory (the bundled mods take their blocks while they subscribe, before Memory::Init); writing the block does.
// A failed allocation is logged and kept for the report ("mod RAM arena: <owner> asked for ...").
uint32_t Allocate(uint32_t size, const std::string& owner, const std::string& what, uint32_t align = kDefaultAlign);
// The same without the "[mods] mod RAM: <address> +<size> for <owner>" line, for owners that take many small blocks
// (phase 3 step 2); a failure is still logged and kept. After the boot, mods::RecordModRam (mods/boot.h) puts the blocks
// in the report.
uint32_t AllocateQuiet(uint32_t size, const std::string& owner, const std::string& what, uint32_t align = kDefaultAlign);
// Phase 4 step 2 (G4): reserves [kTablesBase, kTablesBase + size) for the tables region before any other block (the
// generated tables layout's registration, at static initialisation). ResetForTests keeps the reservation. False (and a
// failure for the report) when the arena already holds a block.
bool ReserveTables(uint32_t size, const std::string& owner, const std::string& what);
bool Free(uint32_t address);
std::vector<Block> Blocks();
std::vector<OwnerUse> UseByOwner();
std::vector<std::string> Failures();
uint32_t Used();
// Tests only: an empty arena.
void ResetForTests();

// After Memory::Init (SystemBridge::Initialize): fills the thunk pool with trap words, logs the layout and the blocks,
// and (OPGA_TEST_MODRAM=1) takes the test's staging blocks. False when mod RAM is not mapped.
bool InitializeGuest();
// The thunk pool's words are all kTrapWord (the unit test and InitializeGuest's own check).
bool ThunkPoolFilled();

// OPGA_TEST_MODRAM=1 (tests only; design 11.3 task R6c redone): the runtime's DMA-style copies pass through mod RAM.
// Disc reads (hle/storage/dvd.cpp), ARQ / AR transfers (hle/opga/ar.cpp) and AI DMA blocks (hle/audio/audio.cpp) are
// written into a staging block, read back through the physical, cached and uncached guest views and compared with
// what was written; the bytes read back are what the copy delivers. CMPR, C4 and C8 textures (GXInitTexObj /
// GXInitTexObjCI, hle/gx/gx_texture.cpp) are copied into a texture block and their texobj gets the copy's physical
// address. "[modram] test: ..." lines count each kind and every mismatch.
namespace test {
bool Enabled();
// Passes `size` bytes through the staging block of `kind` ("dvd", "arq", "ai") in place.
void StageThrough(const char* kind, uint8_t* bytes, size_t size);
// The address a texture's data should be read from: a copy in mod RAM (physical window) for CMPR (14), C4 (8) and C8
// (9), else `address`.
uint32_t StageTexture(uint32_t address, uint32_t width, uint32_t height, uint32_t format, bool mipmap);
// The summary line, also logged every few seconds while the test runs.
std::string Summary();
}  // namespace test

}  // namespace mods::modram
