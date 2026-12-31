#pragma once

// The callback thunk pool (docs/mod-system-design.md 9.5; docs/mod-system-phase3.md F2 and step 2).
//
// The game calls many things through function pointers it keeps as plain words (stage hook records, task processes,
// pack entry callbacks, CharaSpecial rows, the task-update hook 0x80399570 ...). A thunk is a guest address the runtime
// hands out so such a word can name host code: the game's indirect call (mtctr / bctrl, InvokeIndirectCpu) to a thunk
// runs the C++ handler its owner gave, with the guest CpuContext of the call.
//
//   pool      kPoolCount thunks, kStride bytes apart from kPoolBase: 0x81FFC000-0x81FFFFFF, the top 16 KiB of mod RAM
//             (mods/mod_ram.h). Its words hold the trap 0x7FE00008 (modram::InitializeGuest); the guest never runs them.
//   manifest  projects/opga/sites.toml has one [thunks] table (base, count). check-sites compares it with kPoolBase and
//             kPoolCount below (read as literals: keep them literal) and with mod RAM; there are no per-address rows.
//   dispatch  Freeze (from mods::Boot, after Sites::Freeze and before TranslatedFunctionRegistry::Finalize) registers one
//             native entry per thunk with the function registry, so the generated indirect dispatch reaches it through
//             FindRawByAddressPtr with no codegen change. Entry I is the template instance Entry<I> and knows its index
//             without reading CTR or LR. It calls the handler of the thunk's current holder; a thunk nobody holds is a
//             fatal error that names its index, address, the caller's LR and who held it last (the trap behaviour: a call
//             into the pool that nobody asked for never runs on).
//   holders   Allocate / AllocateQuiet take the lowest free thunk for an owner ("runtime:<part>", a bundled mod's id, a
//             service on behalf of a user mod) with a name saying what it is for; Release gives it back. Both work before
//             and after Freeze (the entries are registered once, for all 4,096), from any host thread. A released thunk
//             can be handed out again: whoever stored its address in a game word must clear that word first.
//   report    Logs/mods-report.md's "Mod RAM" section lists the thunks taken at boot (index, address, owner, name,
//             thread) and the count per owner; an allocation after the boot shows there once its owner calls
//             mods::RecordModRam() (mods/boot.h), which rewrites the report. AllocateQuiet logs no line per thunk, for
//             owners that take many; Allocate logs "[mods] thunk <i> 0x<address> for <owner> (<name>)".
//
// Threads (design 9.7). Thunks are C++ only: services and registries give a typed handler, scripts never see a thunk
// (F2). A handler runs on the guest thread that called it: the game fiber for the game's own callback words, the pack
// job thread (80253FEC) for pack-entry callbacks, the deferred interrupt context for DVD callbacks. The owner declares
// that thread (`thread`, reported); a C++ handler on a job or interrupt thread must not block and must not touch state
// the game fiber owns. A handler that ends in a script (phase 3 step 4 on) must be declared Game, and its service checks
// that it runs on the game fiber before entering the VM; the pool itself does not run scripts.

#include "guest_abi/cpu_context.h"
#include "mods/mod_ram.h"
#include "mods/sites.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace mods::thunks {

inline constexpr uint32_t kPoolBase = 0x81FFC000u;
inline constexpr uint32_t kPoolCount = 4096u;
inline constexpr uint32_t kStride = 4u;
static_assert(kPoolBase == modram::kThunkPoolBase && kPoolCount * kStride == modram::kThunkPoolSize &&
                  kPoolCount == modram::kThunkCount,
              "the thunk pool is the top of mod RAM (mods/mod_ram.h)");

constexpr bool InPool(uint32_t address) { return address - kPoolBase < kPoolCount * kStride; }
// A thunk's own address (in the pool and 4-aligned).
constexpr bool IsThunk(uint32_t address) { return InPool(address) && (address - kPoolBase) % kStride == 0; }
constexpr uint32_t AddressOf(uint32_t index) { return kPoolBase + kStride * index; }
constexpr uint32_t IndexOf(uint32_t address) { return (address - kPoolBase) / kStride; }

// What a thunk runs: the guest context of the call. It reads its arguments from r3.. / f1.. and leaves its result in
// r3 / f1 (Typed below does both); it must leave the non-volatile registers (r14-r31, f14-f31) as they were.
using Handler = std::function<void(CpuContext*)>;

// Takes the lowest free thunk for `owner` and returns its guest address, or 0 when all are taken (logged and kept for
// the report: "thunk pool: <owner> asked for a thunk (<name>); all 4096 are taken"). Allocate logs one line per thunk,
// AllocateQuiet none. A handler is required.
uint32_t Allocate(const std::string& owner, const std::string& name, Handler handler, SiteThread thread = SiteThread::Game);
uint32_t AllocateQuiet(const std::string& owner, const std::string& name, Handler handler,
                       SiteThread thread = SiteThread::Game);
// Gives a thunk back; false for an address that is not a thunk someone holds. A call to it after this is fatal until it
// is handed out again.
bool Release(uint32_t address);

struct Thunk {
    uint32_t index = 0;
    uint32_t address = 0;
    std::string owner;
    std::string name;
    SiteThread thread = SiteThread::Game;
    uint64_t calls = 0;  // since it was taken
};
// The thunks someone holds, by index.
std::vector<Thunk> Taken();
uint32_t FreeCount();
// The allocations that found no free thunk.
std::vector<std::string> Failures();

// Registers the kPoolCount entries with the function registry (mods::Boot, after Sites::Freeze, before
// TranslatedFunctionRegistry::Finalize). A boot error (std::runtime_error "[thunks] ...") after Finalize or when a
// native is already registered inside the pool. Once; later calls do nothing.
void Freeze();
bool Frozen();

// Tests only: every thunk free, no failures, not frozen.
void ResetForTests();

// ------------------------------------------------------------------------------------------------ typed handlers

namespace detail {

template <typename T>
inline constexpr bool kFloatArg = std::is_floating_point_v<T>;
template <typename T>
inline constexpr bool kIntArg = (std::is_integral_v<T> || std::is_enum_v<T>) && sizeof(T) <= 4;

template <typename T>
T ReadArg(const CpuContext* cpu, uint32_t& gpr, uint32_t& fpr) {
    static_assert(kFloatArg<T> || kIntArg<T>, "a typed thunk takes integers (32 bits at most; guest pointers are "
                                              "uint32_t), enums, float and double");
    if constexpr (kFloatArg<T>) {
        return static_cast<T>(cpu->fpr[fpr++].d);
    } else {
        return static_cast<T>(cpu->gpr[gpr++]);
    }
}

template <typename R>
void WriteResult(CpuContext* cpu, R value) {
    if constexpr (std::is_floating_point_v<R>) {
        cpu->fpr[1].d = static_cast<double>(value);
    } else {
        static_assert(kIntArg<R>, "a typed thunk returns void, an integer (32 bits at most), an enum, float or double");
        if constexpr (std::is_signed_v<R> || std::is_enum_v<R>) {
            cpu->gpr[3] = static_cast<uint32_t>(static_cast<int32_t>(value));
        } else {
            cpu->gpr[3] = static_cast<uint32_t>(value);
        }
    }
}

template <typename R, typename... A>
Handler MakeTyped(std::function<R(A...)> function) {
    static_assert(((kIntArg<A> ? 1 : 0) + ... + 0) <= 8, "at most 8 integer arguments (r3-r10)");
    static_assert(((kFloatArg<A> ? 1 : 0) + ... + 0) <= 8, "at most 8 floating-point arguments (f1-f8)");
    return [function = std::move(function)](CpuContext* cpu) {
        uint32_t gpr = 3, fpr = 1;
        // A braced list evaluates left to right: r3, r4 ... and f1, f2 ... in parameter order (the EABI).
        std::tuple<A...> args{ReadArg<A>(cpu, gpr, fpr)...};
        (void)gpr;
        (void)fpr;
        if constexpr (std::is_void_v<R>) {
            std::apply(function, std::move(args));
        } else {
            WriteResult<R>(cpu, std::apply(function, std::move(args)));
        }
    };
}

}  // namespace detail

// A handler from a typed C++ callable: arguments from r3.. (integers, enums, guest pointers as uint32_t) and f1..
// (float, double) in EABI order, the result to r3 or f1. Typed([](uint32_t task, uint32_t flags) -> int32_t {...}).
template <typename F>
Handler Typed(F function) {
    return detail::MakeTyped(std::function(std::move(function)));
}

// OPGA_TEST_THUNKS=1 (tests only; src/mods/thunks_test.cpp): mods::Boot takes thunk 0 for "runtime:thunk-test"
// before the freeze and subscribes to scene.change; at the first scene change it is stored in the task-update hook
// word 0x80399570, which Task::RunUpdates 80258F6C calls (lwz r12,0x7030(r31) at 80258FCC, bctrl at 80258FDC) before
// each update node that runs, with r3 = the task and r4 = its flags; vanilla code only zeroes the word (InitSystem
// 802590A0, 80259694). The handler counts the calls and logs the first and every 1000th ("[mods] thunk test: ..."). A
// second thunk is taken quietly at that scene change and mods::RecordModRam() rewrites the report with it.
namespace test {
bool Enabled();
void Arm();  // mods::Boot, before HookHub::Freeze and Freeze
}  // namespace test

}  // namespace mods::thunks
