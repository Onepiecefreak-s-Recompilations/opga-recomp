// The callback thunk pool (runtime/include/mods/thunks.h; docs/mod-system-phase3.md step 2): the holders of the 4,096
// thunks, their registered entries and the fatal report of a call to a thunk nobody holds.
#include "mods/thunks.h"

#include "mods/sites_backend.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mods::thunks {
namespace {

struct Holder {
    std::string owner;
    std::string name;
    SiteThread thread = SiteThread::Game;
    Handler handler;
    std::atomic<uint64_t> calls{0};
};

struct PoolState {
    std::mutex mutex;
    // The current holder of each thunk, read without the lock by the entries. A released holder is never freed (a call
    // on another thread may still be running it); it stays in `holders` until ResetForTests.
    std::array<std::atomic<Holder*>, kPoolCount> slots{};
    std::vector<std::unique_ptr<Holder>> holders;
    std::array<std::string, kPoolCount> lastHolder;  // "<owner> (<name>)" of the last release
    std::vector<std::string> failures;
    uint32_t taken = 0;
    std::atomic<bool> frozen{false};
};

PoolState& Pool() {
    static PoolState state;
    return state;
}

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

const char* ThreadName(SiteThread thread) {
    switch (thread) {
    case SiteThread::Game: return "game";
    case SiteThread::Job: return "job";
    case SiteThread::Interrupt: return "interrupt";
    }
    return "?";
}

[[noreturn]] void Unheld(uint32_t index, const CpuContext* cpu) {
    PoolState& pool = Pool();
    std::string last;
    {
        std::lock_guard<std::mutex> lock(pool.mutex);
        last = pool.lastHolder[index];
    }
    const std::string message = "[thunks] the game called thunk " + std::to_string(index) + " at " + Hex(AddressOf(index)) +
                                ", which nobody holds (" +
                                (last.empty() ? std::string("never taken") : "released by " + last) + "); LR " +
                                Hex(cpu != nullptr ? cpu->lr : 0u) +
                                ". A game word still names a thunk its owner gave back, or a stray call reached the "
                                "pool (docs/mod-system-phase3.md step 2).";
    mods::detail::DefaultRegistryBackend().fatal(message);
    std::abort();
}

void Dispatch(uint32_t index, CpuContext* cpu) {
    Holder* holder = Pool().slots[index].load(std::memory_order_acquire);
    if (holder == nullptr) Unheld(index, cpu);
    holder->calls.fetch_add(1, std::memory_order_relaxed);
    holder->handler(cpu);
}

template <uint32_t Index>
void Entry(CpuContext* cpu) {
    Dispatch(Index, cpu);
}

template <uint32_t... Index>
constexpr std::array<SiteEntry, sizeof...(Index)> MakeEntries(std::integer_sequence<uint32_t, Index...>) {
    return {&Entry<Index>...};
}

constexpr std::array<SiteEntry, kPoolCount> kEntries = MakeEntries(std::make_integer_sequence<uint32_t, kPoolCount>{});

uint32_t Take(const std::string& owner, const std::string& name, Handler handler, SiteThread thread, bool quiet) {
    PoolState& pool = Pool();
    if (!handler) throw std::invalid_argument("[thunks] Allocate(" + owner + ", " + name + ") without a handler");
    std::lock_guard<std::mutex> lock(pool.mutex);
    for (uint32_t index = 0; index < kPoolCount; ++index) {
        if (pool.slots[index].load(std::memory_order_relaxed) != nullptr) continue;
        auto holder = std::make_unique<Holder>();
        holder->owner = owner;
        holder->name = name;
        holder->thread = thread;
        holder->handler = std::move(handler);
        pool.slots[index].store(holder.get(), std::memory_order_release);
        pool.holders.push_back(std::move(holder));
        ++pool.taken;
        if (!quiet) {
            std::fprintf(stderr, "[mods] thunk %u %s for %s (%s, %s thread)\n", index, Hex(AddressOf(index)).c_str(),
                         owner.c_str(), name.c_str(), ThreadName(thread));
        }
        return AddressOf(index);
    }
    const std::string failure = "thunk pool: " + owner + " asked for a thunk (" + name + "); all " +
                                std::to_string(kPoolCount) + " are taken";
    std::fprintf(stderr, "[mods] %s\n", failure.c_str());
    pool.failures.push_back(failure);
    return 0;
}

}  // namespace

uint32_t Allocate(const std::string& owner, const std::string& name, Handler handler, SiteThread thread) {
    return Take(owner, name, std::move(handler), thread, false);
}

uint32_t AllocateQuiet(const std::string& owner, const std::string& name, Handler handler, SiteThread thread) {
    return Take(owner, name, std::move(handler), thread, true);
}

bool Release(uint32_t address) {
    if (!IsThunk(address)) return false;
    PoolState& pool = Pool();
    std::lock_guard<std::mutex> lock(pool.mutex);
    const uint32_t index = IndexOf(address);
    Holder* holder = pool.slots[index].exchange(nullptr, std::memory_order_acq_rel);
    if (holder == nullptr) return false;
    pool.lastHolder[index] = holder->owner + " (" + holder->name + ")";
    --pool.taken;
    return true;
}

std::vector<Thunk> Taken() {
    PoolState& pool = Pool();
    std::lock_guard<std::mutex> lock(pool.mutex);
    std::vector<Thunk> taken;
    taken.reserve(pool.taken);
    for (uint32_t index = 0; index < kPoolCount; ++index) {
        const Holder* holder = pool.slots[index].load(std::memory_order_relaxed);
        if (holder == nullptr) continue;
        taken.push_back({index, AddressOf(index), holder->owner, holder->name, holder->thread,
                         holder->calls.load(std::memory_order_relaxed)});
    }
    return taken;
}

uint32_t FreeCount() {
    PoolState& pool = Pool();
    std::lock_guard<std::mutex> lock(pool.mutex);
    return kPoolCount - pool.taken;
}

std::vector<std::string> Failures() {
    PoolState& pool = Pool();
    std::lock_guard<std::mutex> lock(pool.mutex);
    return pool.failures;
}

void Freeze() {
    PoolState& pool = Pool();
    std::lock_guard<std::mutex> lock(pool.mutex);
    if (pool.frozen.load()) return;
    const auto& registry = mods::detail::DefaultRegistryBackend();
    if (registry.registryFinalized()) throw std::runtime_error("[thunks] Freeze after TranslatedFunctionRegistry::Finalize");
    for (const uint32_t address : registry.nativeAddresses()) {
        if (InPool(address)) {
            throw std::runtime_error("[thunks] a native is already registered at " + Hex(address) +
                                     ", inside the thunk pool " + Hex(kPoolBase) + "-" +
                                     Hex(kPoolBase + kPoolCount * kStride - 1u));
        }
    }
    // The registry keeps the name pointer (TranslatedFunctionInfo::name), so the names live as long as the process.
    static std::array<std::string, kPoolCount> names;
    for (uint32_t index = 0; index < kPoolCount; ++index) {
        names[index] = "thunk#" + std::to_string(index);
        registry.registerNative(AddressOf(index), names[index].c_str(), reinterpret_cast<void*>(kEntries[index]),
                                kEntries[index], true);
    }
    pool.frozen.store(true, std::memory_order_release);
    std::fprintf(stderr, "[thunks] frozen: %u entries at %s-%s, %u taken\n", kPoolCount, Hex(kPoolBase).c_str(),
                 Hex(kPoolBase + kPoolCount * kStride - 1u).c_str(), pool.taken);
}

bool Frozen() {
    return Pool().frozen.load(std::memory_order_acquire);
}

void ResetForTests() {
    PoolState& pool = Pool();
    std::lock_guard<std::mutex> lock(pool.mutex);
    for (auto& slot : pool.slots) slot.store(nullptr);
    pool.holders.clear();
    for (std::string& last : pool.lastHolder) last.clear();
    pool.failures.clear();
    pool.taken = 0;
    pool.frozen.store(false);
}

}  // namespace mods::thunks
