// Mod RAM and the runtime arena (runtime/include/mods/mod_ram.h; docs/mod-system-design.md 11.3, docs/mod-system-phase3.md
// F1 and step 1). The test switch OPGA_TEST_MODRAM lives in mod_ram_test.cpp.
#include "mods/mod_ram.h"

#include "memory.h"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <utility>

namespace mods::modram {

static_assert(kBase == Memory::kModRamCachedBase && kPhysicalBase == Memory::kModRamPhysicalBase &&
                  kUncachedBase == Memory::kModRamUncachedBase && kSize == Memory::kModRamSize,
              "mods/mod_ram.h and memory.h name the same mod RAM");
static_assert(kThunkPoolBase + kThunkPoolSize == kEnd && kArenaBase + kArenaSize == kThunkPoolBase,
              "the arena and the thunk pool fill mod RAM in that order");

namespace {

uint32_t AlignUp(uint32_t value, uint32_t align) {
    return static_cast<uint32_t>((uint64_t{value} + align - 1u) & ~uint64_t{align - 1u});
}

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

std::string SizeText(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", value);
    return text;
}

}  // namespace

Arena::Arena(uint32_t base, uint32_t size) : base_(base), size_(size) {}

uint32_t Arena::Allocate(uint32_t size, std::string owner, std::string what, uint32_t align) {
    if (size == 0 || align < 4u || (align & (align - 1u)) != 0) return 0;
    if (size > size_) return 0;
    const uint32_t rounded = AlignUp(size, align);
    const uint64_t end = uint64_t{base_} + size_;
    uint64_t cursor = base_;
    // First fit: the gap before each block in address order, then the gap after the last.
    auto fits = [&](uint64_t gapEnd) {
        const uint64_t start = (cursor + align - 1u) & ~uint64_t{align - 1u};
        return start + rounded <= gapEnd ? start : 0;
    };
    for (const auto& [address, block] : blocks_) {
        if (const uint64_t start = fits(address)) {
            blocks_[static_cast<uint32_t>(start)] = {static_cast<uint32_t>(start), rounded, std::move(owner), std::move(what)};
            return static_cast<uint32_t>(start);
        }
        cursor = uint64_t{address} + block.size;
    }
    if (const uint64_t start = fits(end)) {
        blocks_[static_cast<uint32_t>(start)] = {static_cast<uint32_t>(start), rounded, std::move(owner), std::move(what)};
        return static_cast<uint32_t>(start);
    }
    return 0;
}

bool Arena::Free(uint32_t address) {
    return blocks_.erase(address) != 0;
}

const Block* Arena::Find(uint32_t address) const {
    auto it = blocks_.upper_bound(address);
    if (it == blocks_.begin()) return nullptr;
    --it;
    return address - it->second.address < it->second.size ? &it->second : nullptr;
}

std::vector<Block> Arena::Blocks() const {
    std::vector<Block> blocks;
    blocks.reserve(blocks_.size());
    for (const auto& [address, block] : blocks_) blocks.push_back(block);
    return blocks;
}

std::vector<OwnerUse> Arena::UseByOwner() const {
    std::map<std::string, OwnerUse> byOwner;
    for (const auto& [address, block] : blocks_) {
        OwnerUse& use = byOwner[block.owner];
        use.owner = block.owner;
        ++use.blocks;
        use.bytes += block.size;
    }
    std::vector<OwnerUse> uses;
    for (auto& [owner, use] : byOwner) uses.push_back(std::move(use));
    return uses;
}

uint32_t Arena::Used() const {
    uint32_t used = 0;
    for (const auto& [address, block] : blocks_) used += block.size;
    return used;
}

uint32_t Arena::LargestFree() const {
    uint64_t cursor = base_, largest = 0;
    for (const auto& [address, block] : blocks_) {
        largest = std::max<uint64_t>(largest, address - cursor);
        cursor = uint64_t{address} + block.size;
    }
    largest = std::max<uint64_t>(largest, uint64_t{base_} + size_ - cursor);
    return static_cast<uint32_t>(largest);
}

// ---------------------------------------------------------------------------------------------- the runtime arena

namespace {

struct RuntimeArenaState {
    std::mutex mutex;
    Arena arena{kArenaBase, kArenaSize};
    std::vector<std::string> failures;
    // The tables region (ReserveTables): kept across ResetForTests.
    uint32_t tablesSize = 0;
    std::string tablesOwner, tablesWhat;
};

RuntimeArenaState& State() {
    static RuntimeArenaState state;
    return state;
}

}  // namespace

namespace {

uint32_t ArenaTake(uint32_t size, const std::string& owner, const std::string& what, uint32_t align, bool quiet) {
    RuntimeArenaState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    const uint32_t address = state.arena.Allocate(size, owner, what, align);
    if (address == 0) {
        const std::string failure = "mod RAM arena: " + owner + " asked for " + SizeText(size) + " bytes (" + what +
                                    "); " + SizeText(state.arena.Used()) + " of " + SizeText(kArenaSize) +
                                    " used, largest gap " + SizeText(state.arena.LargestFree());
        std::fprintf(stderr, "[mods] %s\n", failure.c_str());
        state.failures.push_back(failure);
        return 0;
    }
    if (!quiet) {
        std::fprintf(stderr, "[mods] mod RAM: %s +%s for %s (%s)\n", Hex(address).c_str(),
                     SizeText(AlignUp(size, align)).c_str(), owner.c_str(), what.c_str());
    }
    return address;
}

}  // namespace

uint32_t Allocate(uint32_t size, const std::string& owner, const std::string& what, uint32_t align) {
    return ArenaTake(size, owner, what, align, false);
}

bool ReserveTables(uint32_t size, const std::string& owner, const std::string& what) {
    RuntimeArenaState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (size == 0) return true;
    if (state.tablesSize != 0 || !state.arena.Blocks().empty() ||
        state.arena.Allocate(size, owner, what, kDefaultAlign) != kTablesBase) {
        const std::string failure = "mod RAM arena: the tables region (" + SizeText(size) + " bytes for " + owner +
                                    ") could not be reserved at " + Hex(kTablesBase);
        std::fprintf(stderr, "[mods] %s\n", failure.c_str());
        state.failures.push_back(failure);
        return false;
    }
    state.tablesSize = size;
    state.tablesOwner = owner;
    state.tablesWhat = what;
    return true;
}

uint32_t AllocateQuiet(uint32_t size, const std::string& owner, const std::string& what, uint32_t align) {
    return ArenaTake(size, owner, what, align, true);
}

bool Free(uint32_t address) {
    RuntimeArenaState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.arena.Free(address);
}

std::vector<Block> Blocks() {
    RuntimeArenaState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.arena.Blocks();
}

std::vector<OwnerUse> UseByOwner() {
    RuntimeArenaState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.arena.UseByOwner();
}

std::vector<std::string> Failures() {
    RuntimeArenaState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.failures;
}

uint32_t Used() {
    RuntimeArenaState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.arena.Used();
}

void ResetForTests() {
    RuntimeArenaState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.arena = Arena(kArenaBase, kArenaSize);
    state.failures.clear();
    if (state.tablesSize != 0) state.arena.Allocate(state.tablesSize, state.tablesOwner, state.tablesWhat, kDefaultAlign);
}

// ------------------------------------------------------------------------------------------------- guest memory

bool ThunkPoolFilled() {
    if (!Memory::Contains(kThunkPoolBase, kThunkPoolSize)) return false;
    for (uint32_t i = 0; i < kThunkCount; ++i) {
        if (Memory::Read32(kThunkPoolBase + 4u * i) != kTrapWord) return false;
    }
    return true;
}

namespace test {
void TakeStagingBlocks();  // mod_ram_test.cpp
}

bool InitializeGuest() {
    if (!Memory::Contains(kPhysicalBase, kSize) || !Memory::Contains(kBase, kSize) ||
        !Memory::Contains(kUncachedBase, kSize)) {
        std::fprintf(stderr, "[mods] mod RAM: not mapped (no MODRAM regions in the memory map)\n");
        return false;
    }
    // A stray call into the pool, or a callback pointer read as code, meets a trap word (design 9.5, task R6a).
    for (uint32_t i = 0; i < kThunkCount; ++i) Memory::Write32(kThunkPoolBase + 4u * i, kTrapWord);
    std::fprintf(stderr,
                 "[mods] mod RAM: 8 MiB at 0x%08X (physical 0x%08X, uncached 0x%08X): arena 0x%08X-0x%08X, thunk pool "
                 "0x%08X-0x%08X (%u trap words%s)\n",
                 kBase, kPhysicalBase, kUncachedBase, kArenaBase, kArenaEnd - 1u, kThunkPoolBase, kEnd - 1u, kThunkCount, ThunkPoolFilled() ? "" : ", NOT READ BACK");
    for (const Block& block : Blocks()) {
        // The tables region was reserved at static initialisation, before the logs ran (phase 4 step 2).
        if (block.address == kTablesBase && block.owner == "runtime:tables") {
            std::fprintf(stderr, "[mods] mod RAM: %s +%s for %s (%s)\n", Hex(block.address).c_str(),
                         SizeText(block.size).c_str(), block.owner.c_str(), block.what.c_str());
        }
    }
    if (test::Enabled()) test::TakeStagingBlocks();
    const std::vector<Block> blocks = Blocks();
    std::fprintf(stderr, "[mods] mod RAM arena: %zu block(s), 0x%X of 0x%X bytes used\n", blocks.size(), Used(),
                 kArenaSize);
    return true;
}

}  // namespace mods::modram
