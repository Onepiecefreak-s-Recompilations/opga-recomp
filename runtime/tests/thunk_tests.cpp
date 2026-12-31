// The callback thunk pool (runtime/src/mods/thunks.cpp; docs/mod-system-phase3.md step 2, design 9.5) against a fake
// function registry: the index / address mapping, the 4,096 registered entries, allocation, release and exhaustion,
// a guest indirect call into a host handler with arguments and a result, and the fatal report of a thunk nobody holds.
#include "mods/sites_backend.h"
#include "mods/thunks.h"

#include <cstdio>
#include <cstring>
#include <functional>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

struct Native {
    std::string name;
    void* entryPoint = nullptr;
    mods::SiteEntry invoker = nullptr;
    bool fullFprMask = false;
};

std::unordered_map<uint32_t, Native> g_natives;
std::vector<uint32_t> g_otherNatives;  // natives registered before the pool's
bool g_finalized = false;

}  // namespace

const mods::detail::SiteRegistryBackend& mods::detail::DefaultRegistryBackend() {
    static const SiteRegistryBackend backend{
        [](uint32_t address, const char* name, void* entryPoint, SiteEntry invoker, bool fullFprMask) {
            g_natives[address] = {name, entryPoint, invoker, fullFprMask};
        },
        [] {
            std::vector<uint32_t> addresses = g_otherNatives;
            for (const auto& [address, native] : g_natives) addresses.push_back(address);
            return addresses;
        },
        [](uint32_t) -> SiteEntry { return nullptr; },
        [] { return g_finalized; },
        [](const std::string& message) { throw std::runtime_error(message); },
    };
    return backend;
}

namespace {

namespace thunks = mods::thunks;

int g_failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

bool Throws(const std::function<void()>& action, const std::vector<std::string>& needles) {
    try {
        action();
    } catch (const std::exception& error) {
        for (const std::string& needle : needles) {
            if (std::string(error.what()).find(needle) == std::string::npos) {
                std::fprintf(stderr, "  message without '%s': %s\n", needle.c_str(), error.what());
                return false;
            }
        }
        return true;
    }
    return false;
}

void Reset() {
    thunks::ResetForTests();
    g_natives.clear();
    g_otherNatives.clear();
    g_finalized = false;
}

// What generated code does for mtctr / bctrl (guest_abi/dispatch.h InvokeIndirectCpu): LR is the return address, the
// registry's entry for the target runs on the caller's context. An address without an entry is the dispatcher's
// "missing target" (thrown here).
void GuestIndirectCall(uint32_t target, CpuContext* cpu, uint32_t returnAddress = 0x80258FE0u) {
    const auto it = g_natives.find(target);
    if (it == g_natives.end()) throw std::runtime_error("no registered function at the indirect call target");
    cpu->lr = returnAddress;
    it->second.invoker(cpu);
}

void Mapping() {
    Check(thunks::AddressOf(0) == 0x81FFC000u && thunks::AddressOf(4095) == 0x81FFFFFCu, "AddressOf: both ends");
    Check(thunks::IndexOf(0x81FFC000u) == 0 && thunks::IndexOf(0x81FFFFFCu) == 4095 && thunks::IndexOf(0x81FFC010u) == 4,
          "IndexOf");
    Check(thunks::IsThunk(0x81FFC000u) && thunks::IsThunk(0x81FFFFFCu), "IsThunk: first and last");
    Check(!thunks::IsThunk(0x81FFBFFCu) && !thunks::IsThunk(0x82000000u) && !thunks::IsThunk(0x01FFC000u) &&
              !thunks::IsThunk(0xC1FFC000u),
          "IsThunk: the arena below, unmapped above, the physical and uncached aliases");
    Check(thunks::InPool(0x81FFC002u) && !thunks::IsThunk(0x81FFC002u), "a misaligned pool address is no thunk");
    Check(thunks::kPoolBase == mods::modram::kThunkPoolBase && thunks::kPoolCount == mods::modram::kThunkCount,
          "the pool is mod RAM's thunk pool");
}

void FreezeRegistersEveryEntry() {
    Reset();
    g_otherNatives = {0x801FF860u};
    thunks::Freeze();
    Check(thunks::Frozen(), "frozen");
    Check(g_natives.size() == thunks::kPoolCount, "4096 natives registered");
    std::set<mods::SiteEntry> entries;
    bool allFpr = true, named = true;
    for (uint32_t index = 0; index < thunks::kPoolCount; ++index) {
        const auto it = g_natives.find(thunks::AddressOf(index));
        if (it == g_natives.end()) continue;
        entries.insert(it->second.invoker);
        allFpr = allFpr && it->second.fullFprMask;
        named = named && it->second.name == "thunk#" + std::to_string(index) &&
                it->second.entryPoint == reinterpret_cast<void*>(it->second.invoker);
    }
    Check(entries.size() == thunks::kPoolCount, "one distinct entry per thunk (Entry<I>)");
    Check(allFpr, "the entries guard f14-f31 (fullFprMask)");
    Check(named, "entries are named thunk#<index>");
    const size_t before = g_natives.size();
    thunks::Freeze();
    Check(g_natives.size() == before, "a second Freeze registers nothing");

    Reset();
    g_finalized = true;
    Check(Throws([] { thunks::Freeze(); }, {"Freeze after TranslatedFunctionRegistry::Finalize"}), "Freeze after Finalize");
    Reset();
    g_otherNatives = {0x81FFC010u};
    Check(Throws([] { thunks::Freeze(); }, {"already registered at 0x81FFC010", "inside the thunk pool"}),
          "a native already in the pool is a boot error");
}

void AllocateRelease() {
    Reset();
    // Before the freeze (a bundled mod while it subscribes).
    const uint32_t a = thunks::Allocate("bundled-a", "first", [](CpuContext*) {});
    const uint32_t b = thunks::AllocateQuiet("bundled-a", "second", [](CpuContext*) {}, mods::SiteThread::Job);
    Check(a == 0x81FFC000u && b == 0x81FFC004u, "the lowest free thunks, in order");
    thunks::Freeze();
    const uint32_t c = thunks::Allocate("user-mod", "after the freeze", [](CpuContext*) {});
    Check(c == 0x81FFC008u, "allocation after the freeze");
    Check(thunks::FreeCount() == thunks::kPoolCount - 3, "FreeCount");

    auto taken = thunks::Taken();
    Check(taken.size() == 3 && taken[0].owner == "bundled-a" && taken[0].name == "first" &&
              taken[1].thread == mods::SiteThread::Job && taken[2].index == 2 && taken[2].address == c,
          "Taken lists holder, name, thread and index");

    Check(thunks::Release(b), "release");
    Check(!thunks::Release(b), "a second release is refused");
    Check(!thunks::Release(0x81FFC00Cu), "a free thunk is not released");
    Check(!thunks::Release(0x81FFC002u) && !thunks::Release(0x80001000u), "a non-thunk address is not released");
    Check(thunks::FreeCount() == thunks::kPoolCount - 2, "FreeCount after the release");
    const uint32_t again = thunks::AllocateQuiet("user-mod", "reuse", [](CpuContext*) {});
    Check(again == b, "a released thunk is handed out again (lowest first)");
    Check(Throws([] { thunks::Allocate("x", "no handler", thunks::Handler{}); }, {"without a handler"}),
          "a handler is required");
}

void Exhaustion() {
    Reset();
    thunks::Freeze();
    std::set<uint32_t> addresses;
    for (uint32_t i = 0; i < thunks::kPoolCount; ++i) {
        addresses.insert(thunks::AllocateQuiet("many", "thunk " + std::to_string(i), [](CpuContext*) {}));
    }
    Check(addresses.size() == thunks::kPoolCount && !addresses.count(0u) && *addresses.begin() == thunks::kPoolBase &&
              *addresses.rbegin() == 0x81FFFFFCu,
          "4096 distinct thunks");
    Check(thunks::FreeCount() == 0, "no thunk free");
    Check(thunks::Allocate("late", "one too many", [](CpuContext*) {}) == 0, "the 4097th allocation fails");
    const auto failures = thunks::Failures();
    Check(failures.size() == 1 && failures[0] == "thunk pool: late asked for a thunk (one too many); all 4096 are taken",
          "the failure is kept for the report");
    Check(thunks::Release(0x81FFD000u) && thunks::Allocate("late", "after a release", [](CpuContext*) {}) == 0x81FFD000u,
          "a release makes room again");
}

void DispatchIntoHandlers() {
    Reset();
    // A typed handler: integers from r3.., floating point from f1.., the result to r3.
    uint32_t seenTask = 0;
    int32_t seenDelta = 0;
    double seenScale = 0;
    enum class Kind : int32_t { A = 1, B = 2 };
    Kind seenKind = Kind::A;
    const uint32_t typed = thunks::Allocate(
        "runtime:test", "typed", thunks::Typed([&](uint32_t task, int32_t delta, double scale, Kind kind) -> int32_t {
            seenTask = task;
            seenDelta = delta;
            seenScale = scale;
            seenKind = kind;
            return delta * 2;
        }));
    const uint32_t floating = thunks::Allocate("runtime:test", "float result",
                                               thunks::Typed([](float a, uint32_t b, float c) { return a * c + static_cast<float>(b); }));
    uint32_t lr = 0;
    const uint32_t raw = thunks::Allocate("runtime:test", "raw", [&](CpuContext* cpu) {
        lr = cpu->lr;
        cpu->gpr[3] = cpu->gpr[3] ^ 0xFFFFu;
    });
    thunks::Freeze();

    CpuContext cpu{};
    cpu.gpr[1] = 0x80400000u;
    cpu.gpr[3] = 0x80500000u;
    cpu.gpr[4] = static_cast<uint32_t>(-21);
    cpu.gpr[5] = 2;
    cpu.gpr[31] = 0x80392540u;
    cpu.fpr[1].d = 1.5;
    cpu.fpr[14].d = 7.25;
    GuestIndirectCall(typed, &cpu);
    Check(seenTask == 0x80500000u && seenDelta == -21 && seenScale == 1.5 && seenKind == Kind::B,
          "typed: arguments from r3, r4, f1, r5 in parameter order");
    Check(cpu.gpr[3] == static_cast<uint32_t>(-42), "typed: a signed result in r3");
    Check(cpu.gpr[1] == 0x80400000u && cpu.gpr[31] == 0x80392540u && cpu.fpr[14].d == 7.25,
          "typed: r1, r31 and f14 untouched");

    CpuContext fcpu{};
    fcpu.fpr[1].d = 2.0;
    fcpu.fpr[2].d = 0.5;
    fcpu.gpr[3] = 3;
    GuestIndirectCall(floating, &fcpu);
    Check(fcpu.fpr[1].d == 4.0 && fcpu.gpr[3] == 3, "typed: a float result in f1 (f1 * f2 + r3)");

    CpuContext rcpu{};
    rcpu.gpr[3] = 0x1234u;
    GuestIndirectCall(raw, &rcpu, 0x80258FE0u);
    Check(lr == 0x80258FE0u && rcpu.gpr[3] == (0x1234u ^ 0xFFFFu), "raw: the guest context of the call, LR included");
    GuestIndirectCall(raw, &rcpu);
    GuestIndirectCall(raw, &rcpu);
    const auto taken = thunks::Taken();
    Check(taken.size() == 3 && taken[0].calls == 1 && taken[1].calls == 1 && taken[2].calls == 3, "calls are counted");

    // A holder changed after the freeze: the same entry runs the new handler.
    Check(thunks::Release(raw), "release raw");
    int newCalls = 0;
    Check(thunks::Allocate("other", "new holder", [&](CpuContext*) { ++newCalls; }) == raw, "raw's thunk again");
    GuestIndirectCall(raw, &rcpu);
    Check(newCalls == 1, "the entry calls the current holder");
}

void UnheldThunkIsFatal() {
    Reset();
    thunks::Freeze();
    CpuContext cpu{};
    Check(Throws([&] { GuestIndirectCall(thunks::AddressOf(5), &cpu, 0x80258FE0u); },
                 {"thunk 5 at 0x81FFC014", "nobody holds (never taken)", "LR 0x80258FE0"}),
          "a call to a thunk never taken is fatal and names it");
    const uint32_t address = thunks::Allocate("stage-mod", "stage hook 3", [](CpuContext*) {});
    Check(thunks::Release(address), "release");
    Check(Throws([&] { GuestIndirectCall(address, &cpu); },
                 {"thunk 0 at 0x81FFC000", "released by stage-mod (stage hook 3)"}),
          "a call to a released thunk is fatal and names its last holder");
    // A call into the pool between two thunks is no entry: the dispatcher's missing target, as before the pool.
    Check(Throws([&] { GuestIndirectCall(0x81FFC002u, &cpu); }, {"no registered function"}),
          "a misaligned pool address has no entry");
}

}  // namespace

int main() {
    Mapping();
    FreezeRegistersEveryEntry();
    AllocateRelease();
    Exhaustion();
    DispatchIntoHandlers();
    UnheldThunkIsFatal();
    thunks::ResetForTests();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d thunk check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("thunk pool: all checks passed\n");
    return 0;
}
