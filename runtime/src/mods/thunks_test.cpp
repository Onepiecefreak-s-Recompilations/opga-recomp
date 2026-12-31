// OPGA_TEST_THUNKS=1 (tests only; runtime/include/mods/thunks.h namespace test; docs/mod-system-phase3.md step 2): the
// game calls a thunk through its own function-pointer word. Thunk 0 goes into the task-update hook word 0x80399570,
// which Task::RunUpdates 80258F6C loads (lwz r12,0x7030(r31) at 80258FCC, r31 = 0x80392540), tests against 0 and calls
// (mtctr / bctrl at 80258FDC) before each update node that runs, with r3 = the task (node +8) and r4 = its flags
// halfword (task +8); the return value is not used. Vanilla code never sets the word: its one store is the zero of
// InitSystem 802590A0 at 80259694 (Ghidra opga, read-only, 2026-12-31). The word is set at the first scene.change
// (the first scene the router ends, mods/points/scene.h), when the task system runs: the first frame is too early (a
// store there was wiped). The handler only counts, so the game runs as without it.
#include "mods/thunks.h"

#include "memory.h"
#include "mods/boot.h"
#include "mods/hook_hub.h"
#include "mods/points/scene.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace mods::thunks::test {
namespace {

constexpr uint32_t kTaskUpdateHook = 0x80399570u;
constexpr const char* kOwner = "runtime:thunk-test";

std::atomic<uint32_t> g_hookThunk{0};
std::atomic<uint64_t> g_calls{0};

void OnTaskUpdate(CpuContext* cpu) {
    const uint64_t calls = g_calls.fetch_add(1, std::memory_order_relaxed) + 1;
    if (calls == 1 || calls % 1000 == 0) {
        std::fprintf(stderr, "[mods] thunk test: call %llu of thunk 0x%08X from the task-update hook: r3 0x%08X r4 0x%08X lr 0x%08X\n",
                     static_cast<unsigned long long>(calls), g_hookThunk.load(), cpu->gpr[3], cpu->gpr[4], cpu->lr);
        std::fflush(stderr);
    }
}

// The first scene.change, on the game fiber: store the thunk in the hook word, take a second thunk after the boot and
// rewrite the report.
void OnSceneChange(points::scene::Result& scene) {
    static std::atomic<bool> stored{false};
    const uint32_t thunk = g_hookThunk.load();
    if (thunk == 0 || stored.exchange(true)) return;
    const uint32_t before = Memory::Read32(kTaskUpdateHook);
    Memory::Write32(kTaskUpdateHook, thunk);
    const uint32_t late = AllocateQuiet(kOwner, "after the boot (report check)",
                                        Typed([](uint32_t value) -> uint32_t { return value + 1u; }), SiteThread::Game);
    RecordModRam();
    std::fprintf(stderr,
                 "[mods] thunk test: task-update hook 0x%08X = 0x%08X (was 0x%08X) at scene.change (result %u); thunk "
                 "0x%08X taken after the boot; %u of %u thunks free\n",
                 kTaskUpdateHook, Memory::Read32(kTaskUpdateHook), before, scene.result, late, FreeCount(), kPoolCount);
    std::fflush(stderr);
}

}  // namespace

bool Enabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("OPGA_TEST_THUNKS");
        return value != nullptr && value[0] == '1';
    }();
    return enabled;
}

void Arm() {
    if (!Enabled()) return;
    g_hookThunk.store(Allocate(kOwner, "task-update hook 0x80399570", &OnTaskUpdate, SiteThread::Game));
    points::scene::change.Subscribe(HookHub::RegisterOwner(kOwner, Tier::Runtime), &OnSceneChange);
}

}  // namespace mods::thunks::test
