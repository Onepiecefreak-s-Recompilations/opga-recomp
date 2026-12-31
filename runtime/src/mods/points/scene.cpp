// Group scene (mods/points/scene.h): scene.result and scene.change on the scene router 8006D934, frame on
// Main::UpdateSoundListener 8007F4BC, and their script bindings.
#include "mods/points/scene.h"

#include "memory.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"

#include <atomic>

OPGA_SITE(game_PrjRoot__UpdateSceneManager)  // 8006D934
OPGA_SITE(game_PrjRoot__StartNextScene)      // 80071DCC
OPGA_SITE(game_Main__UpdateSoundListener)    // 8007F4BC

namespace mods::points::scene {

PhasedFilterPoint<Result> result("scene.result");
EventPoint<Result> change("scene.change");
EventPoint<Frame> frame("frame");

namespace {

namespace bindings = ::mods::scripts::bindings;

std::atomic<uint64_t> g_frames{0};

// The `to` of the last scene.change: the next change's `from` (game fiber only).
bool g_hasLast = false;
Scene g_last;

// While the router runs: whether it started the next scene itself (the menu branch's cases call StartNextScene
// 80071DCC before they return, vault entities/boot-and-title), and the message that scene was started from.
bool g_inRouter = false;
bool g_startedInRouter = false;
Scene g_started;

// The message StartNextScene 80071DCC takes: the ring entry at the read index (type 0 is (3, 0, 0)).
Scene NextScene(uint32_t root) {
    Scene next;
    uint32_t read = 0;
    if (!Memory::TryRead32(root + 4, read)) return next;
    const uint32_t entry = root + 0xC + (read & 7u) * 12u;
    Memory::TryRead32(entry, next.type);
    Memory::TryRead32(entry + 4, next.sub);
    Memory::TryRead32(entry + 8, next.arg);
    if (next.type == 0) next = Scene{3, 0, 0};
    return next;
}

void UpdateSceneManagerAdapter(CpuContext* cpu) {
    Result ctx{cpu, cpu->gpr[3], cpu->gpr[4], 0, cpu->gpr[5], cpu->gpr[6]};
    if (ctx.child != 0) ctx.branch = Memory::Read8(ctx.child + 0xA);
    ctx.hasFrom = g_hasLast;
    ctx.from = g_last;
    result.Run(ctx, [cpu](Result& call) {
        cpu->gpr[5] = call.result;
        g_inRouter = true;
        g_startedInRouter = false;
        Sites::Base(site::game_PrjRoot__UpdateSceneManager)(cpu);
        g_inRouter = false;
    });
    // The scene the router started, or the message OnSceneEnd's StartNextScene will take after it.
    ctx.to = g_startedInRouter ? g_started : NextScene(ctx.root);
    g_hasLast = true;
    g_last = ctx.to;
    change.Fire(ctx);
}

// PrjRoot::StartNextScene(rootTask, rootWork): with no scene running (rootWork +0 is 0) it takes the message at the read
// index and clears it; inside the router that message is scene.change's `to`.
void StartNextSceneAdapter(CpuContext* cpu) {
    uint32_t current = 1;
    if (g_inRouter && Memory::TryRead32(cpu->gpr[4], current) && current == 0) {
        g_started = NextScene(cpu->gpr[4]);
        g_startedInRouter = true;
    }
    Sites::Base(site::game_PrjRoot__StartNextScene)(cpu);
}

void UpdateSoundListenerAdapter(CpuContext* cpu) {
    Frame ctx{g_frames.fetch_add(1, std::memory_order_relaxed) + 1};
    frame.Fire(ctx);
    Sites::Base(site::game_Main__UpdateSoundListener)(cpu);
}

bindings::Record SceneRecord(const Scene& scene) {
    return bindings::Record{{{"type", scene.type}, {"sub", scene.sub}, {"arg", scene.arg}}};
}

bindings::Field FromField() {
    return bindings::Computed<Result>("from", bindings::ValueType::Record, [](const Result& c) -> bindings::Value {
        if (!c.hasFrom) return {};
        return SceneRecord(c.from);
    });
}

void BindScripts() {
    namespace b = bindings;
    b::Register(b::Phased(result, {FromField(), b::ReadOnly("branch", &Result::branch),
                                   b::Writable("result", &Result::result), b::ReadOnly("data", &Result::data)}));
    b::Register(b::Event(change, {FromField(),
                                  b::Computed<Result>("to", b::ValueType::Record,
                                                      [](const Result& c) -> b::Value { return SceneRecord(c.to); }),
                                  b::ReadOnly("branch", &Result::branch), b::ReadOnly("result", &Result::result),
                                  b::ReadOnly("data", &Result::data)}));
    b::Register(b::Event(frame, {b::ReadOnly("number", &Frame::number)}));
}

}  // namespace

uint64_t FrameCount() { return g_frames.load(std::memory_order_relaxed); }

namespace detail {
void ResetSceneForTesting() {
    g_frames.store(0);
    g_hasLast = false;
    g_last = {};
    g_inRouter = g_startedInRouter = false;
}
}  // namespace detail

}  // namespace mods::points::scene

void mods::points::BindScene() {
    HookHub::BindSite(site::game_PrjRoot__UpdateSceneManager, &scene::UpdateSceneManagerAdapter,
                      "scene.result@8006D934", {&scene::result, &scene::change});
    HookHub::BindSite(site::game_PrjRoot__StartNextScene, &scene::StartNextSceneAdapter, "scene.change@80071DCC",
                      {&scene::change});
    HookHub::BindSite(site::game_Main__UpdateSoundListener, &scene::UpdateSoundListenerAdapter, "frame@8007F4BC",
                      {&scene::frame});
    scene::BindScripts();
}
