// The script API core (runtime/src/mods/script_api.cpp, mods/script_bindings.h; docs/mod-system-phase3.md step 5) on
// the test hub of opga_mod_points_tests (mod_points_harness.h) and temporary mods: every hook kind from Luau combined
// with a C++ subscriber of the bundled tier in tier, priority and load order; provider vanilla() and override
// reporting; list edits and their report lines; writable and read-only fields; the scene points' bindings through
// their adapters; opga.api.has / version; the pass-through after an error; the per-frame budget through the frame
// point; opga.mem bounds and capability; opga.options mapping and a live change; the action queue; the game fiber
// check; the host stack reserve and the measured cost of one nested Luau C call; the menu lists for scripts (phase 3
// step 7: menu.top / menu.grand_battle edits after content/remove.toml's runtime owner, the refused add, the read-only
// menu.top.mode, a list left empty kept as the game's with a warning); the battle, AI level and stage music bindings
// (phase 3 step 8: fields, the writable damage amount and clock, the ranges, the scope of stage.music, the once-per-event
// guards); opga.text and menu.pause's scripted items (phase 3 step 9: the label handle, lang keys, the refusal of a
// letter the font lacks, the table entry, the slots and the draw's table entry 9, the per-row label of the draw, A on an
// item running its on_select on the game fiber with the game's input hidden, removing and moving the game's items);
// opga.sound and stage.music's cue ids (phase 3 step 10: opga.sound.cue, play queued to the frame point through a fake
// player, the handles' states, the load-time refusal, an effect cue refused as stage music).
#include "mod_points_harness.h"

#include "mods/content_remove.h"
#include "mods/options.h"
#include "mods/script_api.h"
#include "mods/script_bindings.h"
#include "mods/script_host.h"
#include "mods/sound_service.h"
#include "mods/text_service.h"

#include "lua.h"
#include "lualib.h"

#include "test_temp_dir.h"

#include <filesystem>
#include <fstream>
#include <memory>

namespace {

namespace fs = std::filesystem;
namespace scripts = mods::scripts;
namespace api = mods::scripts::api;
namespace b = mods::scripts::bindings;

bool Has(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }
void CheckS(bool condition, const std::string& what) { Check(condition, what.c_str()); }

// --- test points of the kinds the scene group has not (one context for all) -------------------------------------

struct TestCtx {
    uint32_t value = 0;
    int32_t bonus = 0;
};

mods::FilterPoint<TestCtx, int32_t> g_filter("test.filter");
mods::PhasedFilterPoint<TestCtx, int32_t> g_phased("test.phased");
mods::VetoPoint<TestCtx> g_veto("test.veto");
mods::ProviderPoint<uint32_t, TestCtx, int32_t> g_provider("test.provider");
mods::ListPoint<TestCtx, int> g_list("test.list");
mods::EventPoint<TestCtx> g_unbound("test.unbound");
// Phase 5 step 3: a provider without a result whose scripts must call vanilla() (as stage.load / init / exit).
mods::ProviderPoint<uint32_t, TestCtx, void> g_required("test.required");

std::vector<b::Field> TestFields() {
    return {b::ReadOnly("value", &TestCtx::value), b::Writable("bonus", &TestCtx::bonus)};
}

void BindTestPoints() {
    b::Register(b::Filter(g_filter, TestFields()));
    b::Register(b::Phased(g_phased, TestFields()));
    b::Register(b::Veto(g_veto, TestFields()));
    b::Register(b::Provider(g_provider, TestFields()));
    b::Register(b::List(g_list, TestFields(), {}, "adding entries comes with mod screens"));
    b::Binding required = b::Provider(g_required, TestFields());
    required.vanillaRequired = true;
    b::Register(std::move(required));
}

// --- opga.test: notes the scripts leave, and the host stack ----------------------------------------------------

std::vector<std::string> g_notes;

// The budget's clock in these tests (P233, as P199 did for opga_script_host_tests): every host BootScripts makes reads
// it at each interrupt and call edge. Each read moves it by 0.001 ms, so a loop that never ends still reaches a limit;
// opga.test.advance(ms) and a vanilla() that "takes" ms move it by ms. The per-call and per-frame limits are then checked
// against the test's time, not the machine's: a preempted spin or sleep under CPU load no longer goes over a limit.
double g_fakeMs = 1000.0;
double FakeClock() {
    g_fakeMs += 0.001;
    return g_fakeMs;
}

void InstallTestApi() {
    scripts::Host::RegisterApi("test", [](lua_State* L, scripts::Vm&) {
        lua_newtable(L);
        lua_pushcfunction(L, [](lua_State* S) {
            std::string line;
            for (int i = 1; i <= lua_gettop(S); ++i) {
                size_t length = 0;
                const char* text = luaL_tolstring(S, i, &length);
                line += (i > 1 ? " " : "") + std::string(text, length);
                lua_pop(S, 1);
            }
            g_notes.push_back(scripts::Vm::Of(S).Mod() + ": " + line);
            return 0;
        }, "opga.test.note");
        lua_setfield(L, -2, "note");
        lua_pushcfunction(L, [](lua_State* S) {
            const std::optional<size_t> headroom = api::StackHeadroom();
            lua_pushnumber(S, headroom ? static_cast<double>(*headroom) : -1.0);
            return 1;
        }, "opga.test.headroom");
        lua_setfield(L, -2, "headroom");
        lua_pushcfunction(L, [](lua_State* S) {
            g_fakeMs += luaL_checknumber(S, 1);
            return 0;
        }, "opga.test.advance");
        lua_setfield(L, -2, "advance");
        lua_setfield(L, -2, "test");
    });
}

std::string Notes() {
    std::string text;
    for (const std::string& note : g_notes) text += (text.empty() ? "" : " | ") + note;
    return text;
}

// --- temporary mods and the boot -------------------------------------------------------------------------------

fs::path TempRoot() {
    static const fs::path root = [] {
        const fs::path path = test::RunTempDir("opga_script_api_tests");
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
        return path;
    }();
    return root;
}

scripts::ModSpec Mod(const std::string& id, const std::string& main, bool memoryRaw = false) {
    const fs::path folder = TempRoot() / id;
    fs::create_directories(folder / "scripts");
    std::ofstream(folder / "scripts" / "main.luau", std::ios::binary) << main;
    scripts::ModSpec spec{id, folder, "scripts/main.luau", {}};
    spec.capabilities.scripts = true;
    spec.capabilities.memoryRaw = memoryRaw;
    return spec;
}

std::vector<mods::ReportLine> g_report;
std::unique_ptr<scripts::Host> g_host;

// The harness's Boot with the scripts: the test points bound, a user owner per mod (load order), the VMs loaded and the
// frame subscriber armed before the freeze; `cpp` subscribes as the bundled owner "test".
void BootScripts(const std::vector<scripts::ModSpec>& specs, const std::function<void(OwnerId)>& cpp = {},
                 scripts::Limits limits = {}) {
    Boot(cpp, {"model-outline"}, [&] {
        api::detail::ResetApiForTesting();
        api::SetFatalHandler([](const std::string& message) { throw std::runtime_error(message); });
        BindTestPoints();
        for (const scripts::ModSpec& spec : specs) HookHub::RegisterOwner(spec.id, mods::Tier::User);
        g_host = std::make_unique<scripts::Host>(limits);
        g_host->SetClockForTesting(&FakeClock);  // the test's clock (P233)
        g_report.clear();
        g_notes.clear();
        mods::text::detail::ResetForTesting();
        for (const scripts::ModSpec& spec : specs) mods::text::LoadLanguages(spec.id, spec.folder, g_report);
        api::Install();
        InstallTestApi();
        g_host->Load(specs, g_report);
        api::Arm(*g_host);
        mods::text::Arm(true);
    });
}

scripts::Vm& VmOf(const std::string& id) { return *g_host->Find(id); }
std::string StopOf(const std::string& id) { return VmOf(id).StopReason(); }

constexpr uint32_t kRoot = 0x80400000u, kChild = 0x81000000u;

void FireScene(uint32_t result) {
    Memory::Write8(kChild + 0xA, 0x40);
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = kRoot;
    cpu.gpr[4] = kChild;
    cpu.gpr[5] = result;
    Call(0x8006D934u, cpu);
}

void FireFrame() {
    CpuContext cpu = NewCpu();
    Call(0x8007F4BCu, cpu);
}

// ------------------------------------------------------------------------------------------------------------ tests

void SceneBindings() {
    BootScripts({Mod("scenes", R"(
        opga.hook.filter("scene.result", function(ctx)
            opga.test.note("result", ctx.branch, ctx.result, ctx.from == nil)
            if ctx.result == 0 then ctx.result = 3 end
        end)
        opga.hook.event("scene.change", function(ctx)
            local from = ctx.from and (ctx.from.type .. ":" .. ctx.from.sub) or "?"
            opga.test.note("change", from, ctx.to.type .. ":" .. ctx.to.sub .. ":" .. ctx.to.arg, ctx.branch, ctx.result)
        end)
        local frames = 0
        opga.hook.event("frame", function(ctx) frames += 1; opga.test.note("frame", ctx.number, frames) end)
    )")});
    g_bodyHooks[0x8006D934u] = [](CpuContext* cpu) {
        g_log.push_back("router r5=" + std::to_string(cpu->gpr[5]));
        Memory::Write32(kRoot + 4, 1);
        Memory::Write32(kRoot + 0xC + 12, 3);
        Memory::Write32(kRoot + 0xC + 16, 4);
        Memory::Write32(kRoot + 0xC + 20, 0);
    };
    FireScene(0);
    Check(Logged("router r5=3"), "scene.result: a script's before half writes result");
    FireScene(1);
    FireFrame();
    FireFrame();
    CheckS(Notes() == "scenes: result 64 0 true | scenes: change ? 3:4:0 64 3 | scenes: result 64 1 false | "
                      "scenes: change 3:4 3:4:0 64 1 | scenes: frame 1 1 | scenes: frame 2 2",
           "scene bindings and frame: " + Notes());
    CheckS(!VmOf("scenes").Stopped(), "scenes runs: " + StopOf("scenes"));
    const mods::ScriptRow row = VmOf("scenes").Row();
    CheckS(row.subscriptions.size() == 3 && row.subscriptions[0] == "scene.result (phased filter)" &&
               row.subscriptions[1] == "scene.change (event)" && row.subscriptions[2] == "frame (event)",
           "the report's subscriptions");

    // A read-only field, an unknown field and the context after its call.
    BootScripts({Mod("ro", R"(opga.hook.event("scene.change", function(ctx) ctx.branch = 1 end))"),
                 Mod("unknown", R"(opga.hook.event("scene.change", function(ctx) local x = ctx.nope end))"),
                 Mod("kept", R"(
                     local saved
                     opga.hook.event("scene.change", function(ctx) if saved then local x = saved.branch end saved = ctx end)
                 )"),
                 Mod("typed", R"(opga.hook.filter("scene.result", function(ctx) ctx.result = "three" end))")});
    FireScene(0);
    FireScene(0);
    CheckS(Has(StopOf("ro"), "scene.change: the field 'branch' is read-only"), "read-only: " + StopOf("ro"));
    CheckS(Has(StopOf("unknown"), "scene.change: the context has no field 'nope'"), "unknown: " + StopOf("unknown"));
    CheckS(Has(StopOf("kept"), "a hook context was used after its call"), "kept: " + StopOf("kept"));
    CheckS(Has(StopOf("typed"), "field 'result': an integer was expected, got a string"), "typed: " + StopOf("typed"));
}

void Kinds() {
    std::vector<std::string> order;
    BootScripts({Mod("mod-a", R"(
                     opga.hook.filter("test.filter", function(ctx, v) opga.test.note("filter a", v) return v * 2 end)
                     opga.hook.filter("test.filter", function(ctx, v) opga.test.note("filter a-1", v) return v + 100 end, { priority = -1 })
                     opga.hook.veto("test.veto", function(ctx) return ctx.value < 5 end)
                     opga.hook.provide("test.provider", 1, function(ctx, vanilla) return vanilla() + 10 end)
                     opga.hook.filter("test.phased", {
                         before = function(ctx) ctx.bonus = ctx.bonus + 1; opga.test.note("before a") end,
                         after = function(ctx, r) opga.test.note("after a", r) return r + 1 end,
                     })
                     opga.hook.list("test.list", function(ctx, list)
                         opga.test.note("list", table.concat(list:ids(), ","))
                         list:remove("b")
                         list:move("d", "start")
                         list:move("c", { after = "a" })
                         opga.test.note("add", list:add("z", 1))
                         list:remove("nope")
                     end)
                 )"),
                 Mod("mod-b", R"(
                     opga.hook.filter("test.filter", function(ctx, v) opga.test.note("filter b", v) return nil end)
                     opga.hook.veto("test.veto", function(ctx) return nil end)
                     opga.hook.provide("test.provider", 1, function(ctx, vanilla) opga.test.note("override") return 7 end, { override = true })
                     opga.hook.provide("test.provider", 2, function(ctx, vanilla) return ctx.value * 3 end)
                     opga.hook.filter("test.phased", function(ctx) opga.test.note("before b", ctx.bonus) end)
                 )")},
                [&](OwnerId owner) {
                    g_filter.Subscribe(owner, [&](TestCtx&, int32_t v) { order.push_back("cpp " + std::to_string(v)); return v + 1; });
                    g_veto.Subscribe(owner, [&](TestCtx&) { return true; });
                    g_phased.Subscribe(owner, [&](TestCtx&) { order.push_back("cpp before"); },
                                       [&](TestCtx&, int32_t& r) { order.push_back("cpp after " + std::to_string(r)); });
                    g_list.Subscribe(owner, [&](TestCtx&, mods::ListPoint<TestCtx, int>::Edit& edit) { edit.Remove("e"); });
                });
    CheckS(!VmOf("mod-a").Stopped() && !VmOf("mod-b").Stopped(), "both load: " + StopOf("mod-a") + StopOf("mod-b"));
    TestCtx ctx{3, 0};
    // Tier first (the bundled C++ subscriber), then priority (-1 before 0), then load order (a before b).
    const int32_t filtered = g_filter.Apply(ctx, 1);
    CheckS(filtered == 204 && order.size() == 1 && order[0] == "cpp 1", "filter chain: " + std::to_string(filtered));
    CheckS(Notes() == "mod-a: filter a-1 2 | mod-a: filter a 102 | mod-b: filter b 204", "filter order: " + Notes());
    g_notes.clear();

    CheckS(g_veto.Allowed(ctx), "veto: value 3 is allowed");
    ctx.value = 9;
    CheckS(!g_veto.Allowed(ctx), "veto: mod-a denies 9");
    bool denialReported = false;
    for (const std::string& line : HookHub::Report()) denialReported = denialReported || line == "veto test.veto: denied by mod-a";
    Check(denialReported, "veto: the denying mod is reported");

    ctx.value = 5;
    const auto base = [](TestCtx& c) { return static_cast<int32_t>(c.value) + 1000; };
    CheckS(g_provider.Call(1, ctx, base) == 7, "provider: mod-b's override of key 1 wins");
    CheckS(g_provider.Call(2, ctx, base) == 15, "provider: mod-b's own key 2");
    CheckS(g_provider.Call(3, ctx, base) == 1005, "provider: no provider for key 3, the game's code");
    bool overrideReported = false;
    for (const std::string& line : HookHub::Report()) overrideReported = overrideReported || line == "provider test.provider key 1: mod-b overrides mod-a";
    Check(overrideReported, "provider: the override is reported");

    g_notes.clear();
    order.clear();
    ctx.bonus = 0;
    const int32_t phased = g_phased.Run(ctx, [](TestCtx& c) { return c.bonus * 10; });
    CheckS(phased == 11, "phased: mod-a's before half raises bonus to 1, the base gives 10, its after adds 1: " + std::to_string(phased));
    CheckS(Notes() == "mod-a: before a | mod-b: before b 1 | mod-a: after a 10", "phased script order: " + Notes());
    CheckS(order.size() == 2 && order[0] == "cpp before" && order[1] == "cpp after 11", "phased: the C++ halves around them");

    g_notes.clear();
    std::vector<mods::ListPoint<TestCtx, int>::Item> items{{"a", 1}, {"b", 2}, {"c", 3}, {"d", 4}, {"e", 5}};
    g_list.Apply(ctx, items);
    std::string ids;
    for (const auto& item : items) ids += item.id;
    CheckS(ids == "dac", "list: removed e (C++), b; moved d to the start and c after a: " + ids);
    CheckS(Notes() == "mod-a: list a,b,c,d | mod-a: add false", "list notes: " + Notes());
    bool missing = false;
    for (const std::string& line : HookHub::Report()) missing = missing || line == "list test.list: mod-a removes 'nope', which is not in the list";
    Check(missing, "list: a missing id is reported");

    // Provider without override on a held key, the wrong kind, an unbound point, a subscription after the load.
    BootScripts({Mod("p1", R"(opga.hook.provide("test.provider", 1, function(ctx, v) return 1 end))"),
                 Mod("p2", R"(opga.hook.provide("test.provider", 1, function(ctx, v) return 2 end))"),
                 Mod("kind", R"(opga.hook.event("test.filter", function() end))"),
                 Mod("unbound", R"(opga.hook.event("test.unbound", function() end))"),
                 Mod("late", R"(opga.hook.event("scene.change", function() opga.hook.event("frame", function() end) end))"),
                 Mod("key", R"(opga.hook.provide("test.provider", "one", function() end))")});
    CheckS(Has(StopOf("p2"), "without override = true, but p1 already provides it"), "second provider: " + StopOf("p2"));
    CheckS(Has(StopOf("kind"), "'test.filter' is a filter point; use opga.hook.filter"), "kind: " + StopOf("kind"));
    CheckS(Has(StopOf("unbound"), "there is no hook point 'test.unbound' for scripts"), "unbound: " + StopOf("unbound"));
    CheckS(Has(StopOf("key"), "needs a key (integer)"), "key: " + StopOf("key"));
    CheckS(!VmOf("late").Stopped(), "late loads");
    FireScene(0);
    CheckS(Has(StopOf("late"), "hooks are subscribed while the mod's entry chunk runs"), "late: " + StopOf("late"));
}

void PassThrough() {
    BootScripts({Mod("broken", R"(
        local calls = 0
        opga.hook.filter("test.filter", function(ctx, v) calls += 1; if calls == 2 then error("broken on call 2") end return v + 1 end)
        opga.hook.veto("test.veto", function() return false end)
        opga.hook.provide("test.provider", 1, function(ctx, vanilla) local x = vanilla() error("after vanilla") end)
        opga.hook.list("test.list", function(ctx, list) list:remove("a") end)
    )"),
                 Mod("wrong", R"(opga.hook.filter("test.filter", function(ctx, v) return "text" end, { priority = 5 }))")});
    TestCtx ctx{};
    // wrong (priority 5) runs after broken (0): its bad result stops it and the value passes through.
    CheckS(g_filter.Apply(ctx, 1) == 2, "filter: broken's first call adds 1, wrong passes through");
    CheckS(Has(StopOf("wrong"), "test.filter returned: an integer was expected, got a string"), "wrong: " + StopOf("wrong"));
    CheckS(g_filter.Apply(ctx, 1) == 1, "filter: broken fails on call 2 and passes its input on");
    CheckS(Has(StopOf("broken"), "broken on call 2"), "broken: " + StopOf("broken"));
    CheckS(g_filter.Apply(ctx, 1) == 1, "filter: a stopped VM is skipped");
    CheckS(g_veto.Allowed(ctx), "veto: a stopped VM allows");
    int vanillaCalls = 0;
    CheckS(g_provider.Call(1, ctx, [&](TestCtx&) { ++vanillaCalls; return 42; }) == 42 && vanillaCalls == 1,
           "provider: a stopped VM runs the game's code once");
    std::vector<mods::ListPoint<TestCtx, int>::Item> items{{"a", 1}};
    g_list.Apply(ctx, items);
    Check(items.size() == 1, "list: a stopped VM makes no edit");

    // A provider that fails after it called vanilla(): its result stands, vanilla is not run again.
    BootScripts({Mod("late-error", R"(
        opga.hook.provide("test.provider", 1, function(ctx, vanilla) local x = vanilla() error("after vanilla") end)
    )")});
    vanillaCalls = 0;
    CheckS(g_provider.Call(1, ctx, [&](TestCtx&) { ++vanillaCalls; return 42; }) == 42 && vanillaCalls == 1,
           "provider: an error after vanilla() keeps its result, the game's code ran once");
}

// Phase 5 step 3: a script that returns from a vanillaRequired provider without vanilla() stops and the game's code runs
// once; vanilla()'s own time (the game's code) is outside the script's per-call limit.
void RequiredVanilla() {
    BootScripts({Mod("skips", R"(opga.hook.provide("test.required", 1, function(ctx, vanilla) end))"),
                 Mod("calls", R"(opga.hook.provide("test.required", 2, function(ctx, vanilla)
                     vanilla()
                     local n = 0
                     for i = 1, 10000 do n += i end
                 end))")});
    TestCtx ctx{};
    int runs = 0;
    g_required.Call(1, ctx, [&](TestCtx&) { ++runs; });
    CheckS(runs == 1 && Has(StopOf("skips"), "test.required: the provider returned without calling vanilla()"),
           "required: no vanilla() stops the script, the game's code runs once: " + StopOf("skips"));
    runs = 0;
    g_required.Call(2, ctx, [&](TestCtx&) {
        ++runs;
        g_fakeMs += 150.0;  // the game's code "takes" 150 ms of the test's clock (P233: no real sleep)
    });
    CheckS(runs == 1 && !VmOf("calls").Stopped(),
           "required: a vanilla() of 150 ms is outside the 100 ms per-call limit: " + StopOf("calls"));
    g_required.Call(2, ctx, [&](TestCtx&) { ++runs; });
    CheckS(runs == 2 && !VmOf("calls").Stopped(), "required: the next call runs with a fresh budget");
}

// --- menu lists for scripts (phase 3 step 7) --------------------------------------------------------------------

// The game's fill of a menu's work items: id k with its state in slot k, plain label models.
void FillMenu(uint32_t items, uint32_t labels, const std::vector<uint32_t>& states) {
    for (uint32_t k = 0; k < states.size(); ++k) {
        Memory::Write32(items + 0x2C * k, k);
        Memory::Write32(items + 0x2C * k + 8, states[k]);
        Memory::Write32(labels + 0xB4 * k, 9);
    }
}
std::vector<uint32_t> MenuWords(uint32_t base, uint32_t stride, uint32_t count) {
    std::vector<uint32_t> words;
    for (uint32_t k = 0; k < count; ++k) words.push_back(Memory::Read32(base + stride * k));
    return words;
}
bool HubSaid(const std::string& line) {
    for (const std::string& note : HookHub::Report()) {
        if (note == line) return true;
    }
    return false;
}

void MenuLists() {
    constexpr uint32_t kTop = 0x80900000u, kItems = kTop + 0x4940, kLabels = kTop + 0x1C20;
    constexpr uint32_t kTask = 0x80B00000u, kWork = 0x80B10000u, kBItems = kWork + 0xEA4, kBLabels = kWork + 0x28FC;
    std::vector<std::string> warnings;
    std::vector<std::string> cppSaw;
    const auto boot = [&](const std::vector<scripts::ModSpec>& specs, bool hidden) {
        BootScripts(specs, [&](OwnerId owner) {
            // content/remove.toml's runtime-tier owner (a merged remove.toml that hides Card Collection and Training).
            if (hidden) {
                mods::content::SubscribeHiddenEntries({{"menu.top", "top.card_collection", {"hide-mod"}},
                                                       {"menu.grand_battle", "grand_battle.training", {"hide-mod"}}});
            }
            // A bundled C++ subscriber: sees the list after the runtime tier, before every script.
            points::menu::top.Subscribe(owner, [&](points::menu::TopMenu&, points::menu::TopList::Edit& edit) {
                std::string ids;
                for (const auto& item : edit.Items()) ids += (ids.empty() ? "" : ",") + item.id;
                cppSaw.push_back(ids);
            });
            // credits-skip's way: the credits' mode 4 becomes the main menu's 6.
            points::menu::topMode.Subscribe(owner, [](points::menu::TopMenuCreate&, uint32_t mode) { return mode == 4 ? 6u : mode; });
        });
        points::menu::SetWarningSink([&](const std::string& text) { warnings.push_back(text); });
        g_bodyHooks[0x801CCD48u] = [&](CpuContext*) { FillMenu(kItems, kLabels, {1, 1, 1, 2, 1}); };
        g_bodyHooks[0x801B04B4u] = [&](CpuContext* c) {
            Memory::Write32(kTask + 0x14, kWork);
            FillMenu(kBItems, kBLabels, {1, 1, 1, 1, 1, 2});
            c->gpr[3] = kTask;
        };
    };
    const auto openTop = [&] {
        CpuContext cpu = NewCpu();
        cpu.gpr[3] = kTop;
        Call(0x801CCD48u, cpu);
    };
    const auto openBattle = [&] {
        CpuContext cpu = NewCpu();
        Call(0x801B04B4u, cpu);
    };
    const std::string order = R"(
        opga.hook.list("menu.top", function(ctx, list)
            opga.test.note("order sees", table.concat(list:ids(), ","))
            local moved = list:move("top.options", { before = "top.treasure" })
            local removed = list:remove("top.card_collection")
            opga.test.note("order", moved, removed, table.concat(list:ids(), ","))
        end)
        opga.hook.list("menu.grand_battle", function(ctx, list) list:move("grand_battle.records", "start") end)
    )";
    const std::string adder = R"(
        opga.hook.list("menu.top", function(ctx, list)
            opga.test.note("add", list:add("adder:gallery", "gallery", { after = "top.treasure" }), table.concat(list:ids(), ","))
        end)
        opga.hook.event("menu.top.mode", function(ctx) opga.test.note("mode", ctx.mode) end)
        opga.hook.list("menu.grand_battle", function(ctx, list) opga.test.note("adder runs", #list:ids()) end)
    )";
    const std::string hider = R"(
        opga.hook.list("menu.grand_battle", function(ctx, list)
            for _, id in ipairs(list:ids()) do list:remove(id) end
            opga.test.note("hider left", #list:ids())
        end)
    )";

    // Scripts alone: the move and the removal arrive in the slots; the refused add changes nothing and the mod runs on.
    boot({Mod("order", order), Mod("adder", adder)}, false);
    CheckS(!VmOf("order").Stopped() && !VmOf("adder").Stopped(), "menu scripts load: " + StopOf("order") + StopOf("adder"));
    const b::Binding* topBinding = b::Find("menu.top");
    CheckS(topBinding != nullptr && topBinding->kind == mods::HookKind::List && !topBinding->listAdds &&
               Has(topBinding->addRefusal, "adding entries comes with mod screens"),
           "menu.top is bound as a list without adds");
    Check(b::Find("menu.grand_battle") != nullptr && b::Find("menu.top.mode") != nullptr &&
              b::Find("menu.top.mode")->kind == mods::HookKind::Event,
          "menu.grand_battle (list) and menu.top.mode (event) are bound");
    openTop();
    CheckS(Notes() == "order: order sees top.grand_adventure,top.grand_battle,top.treasure,top.card_collection,top.options | "
                      "order: order true true top.grand_adventure,top.grand_battle,top.options,top.treasure | "
                      "adder: add false top.grand_adventure,top.grand_battle,top.options,top.treasure",
           "menu.top script order: " + Notes());
    CheckS(MenuWords(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 4, 2, 3} &&
               MenuWords(kItems + 8, 0x2C, 5) == std::vector<uint32_t>{1, 1, 1, 1, 0},
           "menu.top: slots grand_adventure, grand_battle, options, treasure, then Card Collection hidden (state 0)");
    Check((Memory::Read32(kLabels + 0xB4 * 4) & 0x2000000u) != 0 && (Memory::Read32(kLabels + 0xB4 * 3) & 0x2000000u) == 0,
          "menu.top: only the hidden slot's label is not drawn");
    g_notes.clear();
    CpuContext mode = NewCpu();
    mode.gpr[4] = 4;
    Call(0x801CF608u, mode);
    CheckS(mode.gpr[4] == 6 && Notes() == "adder: mode 6", "menu.top.mode: the script reads the mode the C++ filter made: " + Notes());
    g_notes.clear();
    openBattle();
    CheckS(Notes() == "adder: adder runs 6", "the adder goes on running after its refused add: " + Notes());
    CheckS(MenuWords(kBItems, 0x2C, 6) == std::vector<uint32_t>{4, 0, 1, 2, 3, 5}, "menu.grand_battle: Records moved to the start");
    Check(warnings.empty(), "no warning while an entry is shown");
    // The mode is read-only: a filter subscription and a write are the script's errors.
    BootScripts({Mod("writer", R"(opga.hook.filter("menu.top.mode", function(ctx, v) return 4 end))"),
                 Mod("setter", R"(opga.hook.event("menu.top.mode", function(ctx) ctx.mode = 4 end))")});
    CheckS(Has(StopOf("writer"), "'menu.top.mode' is an event point; use opga.hook.event"),
           "menu.top.mode refuses a filter: " + StopOf("writer"));
    CpuContext setMode = NewCpu();
    setMode.gpr[4] = 6;
    Call(0x801CF608u, setMode);
    CheckS(setMode.gpr[4] == 6 && VmOf("setter").Stopped(), "menu.top.mode: a write stops the script, the mode stays: " + StopOf("setter"));

    // With content/remove.toml: its runtime owner first, then the bundled C++ subscriber, then the scripts in load
    // order. The script's removal of the entry remove.toml hid already is reported by the hub and changes nothing.
    cppSaw.clear();
    boot({Mod("order", order), Mod("adder", adder), Mod("hider", hider)}, true);
    openTop();
    CheckS(cppSaw.size() == 1 && cppSaw[0] == "top.grand_adventure,top.grand_battle,top.treasure,top.options",
           "the bundled subscriber sees the list after remove.toml: " + (cppSaw.empty() ? std::string("none") : cppSaw[0]));
    CheckS(Has(Notes(), "order: order sees top.grand_adventure,top.grand_battle,top.treasure,top.options | "
                        "order: order true false top.grand_adventure,top.grand_battle,top.options,top.treasure"),
           "the script sees remove.toml's edit: " + Notes());
    Check(HubSaid("list menu.top: order removes 'top.card_collection', which is not in the list"),
          "the hub reports the script's removal of an entry remove.toml hid");
    CheckS(MenuWords(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 4, 2, 3} &&
               MenuWords(kItems + 8, 0x2C, 5) == std::vector<uint32_t>{1, 1, 1, 1, 0},
           "menu.top with remove.toml: the same slots");

    // A script that removes every entry: after all subscribers nothing is shown, so the game's list stays (Training,
    // which remove.toml hides, too: the rule keeps the game's list, not the runtime tier's) and the report gets a warning.
    g_notes.clear();
    openBattle();
    CheckS(Notes() == "adder: adder runs 5 | hider: hider left 0", "Grand Battle subscribers in load order: " + Notes());
    CheckS(MenuWords(kBItems, 0x2C, 6) == std::vector<uint32_t>{0, 1, 2, 3, 4, 5} &&
               MenuWords(kBItems + 8, 0x2C, 6) == std::vector<uint32_t>{1, 1, 1, 1, 1, 2},
           "menu.grand_battle: every entry removed keeps the game's list");
    CheckS(warnings.size() == 1 &&
               warnings[0] == "menu.grand_battle: its subscribers (runtime:hidden-content, order, adder, hider) left no "
                              "entry to show; the list needs one, so the game's list is kept",
           "the warning names the subscribers: " + (warnings.empty() ? std::string("none") : warnings[0]));
    openBattle();
    Check(warnings.size() == 1, "the warning is given once");
    Check(!VmOf("hider").Stopped(), "hiding every entry is not the script's error");
    points::menu::SetWarningSink({});
}

// --- menu.pause and opga.text (phase 3 step 9) ---

constexpr uint32_t kPauseTask = 0x80A00000u, kPauseWork = 0x80A10000u, kPad0 = 0x80392430u;

void FillPause(const std::vector<uint32_t>& types) {
    Memory::Write16(kPauseWork + 8, static_cast<uint16_t>(types.size()));
    for (uint32_t i = 0; i < 8; ++i) Memory::Write32(kPauseWork + 0x310 + 4 * i, i < types.size() ? types[i] : 0xFFFFFFFFu);
}
std::vector<uint32_t> PauseTypes() { return MenuWords(kPauseWork + 0x310, 4, 8); }
uint32_t Lookup(int32_t index) {
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 0xB;
    cpu.gpr[4] = static_cast<uint32_t>(index);
    Call(0x802CC200u, cpu);
    return cpu.gpr[3];
}
// A press of A in the pause list with the cursor on `slot`: the game's A conditions hold. Returns the trigger word the
// game's update saw.
uint32_t PressA(int16_t slot) {
    Memory::Write32(kPauseTask + 0x14, kPauseWork);
    Memory::Write32(kPauseWork + 4, 0);
    Memory::Write32(kPauseWork + 0xE8, 0);
    Memory::Write32(kPauseWork + 0xF0, 1);
    Memory::Write32(kPauseWork + 0xE4, 0);
    Memory::Write32(kPauseWork + 0x354, 0x80A20000u);
    Memory::Write16(kPauseWork + 2, static_cast<uint16_t>(slot));
    Memory::Write32(kPad0 + 8, 0x8000);
    Memory::Write32(kPad0 + 0x10, 0x8000);
    uint32_t seen = 0xFFFFFFFFu;
    g_bodyHooks[0x8015FBA8u] = [&](CpuContext*) { seen = Memory::Read32(kPad0 + 8); };
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = kPauseTask;
    Call(0x8015FBA8u, cpu);
    g_bodyHooks.erase(0x8015FBA8u);
    return seen;
}

void PauseItems() {
    const auto pauseMod = [](const std::string& id, const std::string& main) {
        scripts::ModSpec spec = Mod(id, main);
        fs::create_directories(spec.folder / "lang");
        std::ofstream(spec.folder / "lang" / "en.toml", std::ios::binary) << "mod_item = \"Mod item\"\n";
        return spec;
    };
    const std::string items = R"(
        local pic = opga.text.label("mod_item")
        opga.test.note("label", tostring(pic), string.format("0x%X", pic.index), string.format("0x%X", pic.key), pic.text,
            opga.text.get("mod_item"), tostring(opga.text.get("nope")), opga.text.language, pic == opga.text.label("Mod item"))
        local ok, err = pcall(opga.text.label, "MOD TEST")
        opga.test.note("refused", ok, err)
        opga.test.note("has", opga.api.has("text"), opga.api.has("text.label"), opga.api.has("menu.pause"))
        local selected = 0
        local function on_records() opga.test.note("records") end
        local function on_select()
            selected += 1
            opga.test.note("selected", selected)
        end
        opga.hook.list("menu.pause", function(ctx, list)
            opga.test.note("pause sees", table.concat(list:ids(), ","), tostring(ctx.mode))
            opga.test.note("adds", list:add("items.mod_item", { label = pic, on_select = on_select }),
                list:add("items.records", { label = "Records", on_select = on_records },
                    { after = "item.3" }),
                list:add("items.bad", { label = pic, colour = 3 }), list:add("items.number", 42))
            list:move("item.0", "start")
        end)
    )";
    BootScripts({pauseMod("items", items)});
    CheckS(!VmOf("items").Stopped(), "the pause script loads: " + StopOf("items"));
    const b::Binding* binding = b::Find("menu.pause");
    Check(binding != nullptr && binding->kind == mods::HookKind::List && binding->listAdds && binding->FindField("mode"),
          "menu.pause is bound as a list with adds and the field mode");
    CheckS(Has(Notes(), "items: label picture 0xB:0x110 \"Mod item\" 0x110 0xB0110 Mod item Mod item nil en true"),
           "opga.text.label of a lang key, opga.text.get: " + Notes());
    CheckS(Has(Notes(), "items: refused false ") &&
               Has(Notes(), "opga.text.label: the game's menu font has no 'T' (in \"MOD TEST\")"),
           "a label with a letter the font lacks is the caller's error, naming it: " + Notes());
    CheckS(Has(Notes(), "items: has true true true"), "opga.api.has: " + Notes());
    // Pictures resolve to fake records here (the text service's own records are opga_text_service_tests').
    points::menu::SetPictureResolver([](uint32_t picture) { return 0x81900000u + picture * 0x20; });
    const uint32_t params = 0x80A30000u;
    Memory::Write32(0x803F85A0u, params);
    Memory::Write32(params + 4, 1);
    g_bodyHooks[0x8015F70Cu] = [](CpuContext*) { FillPause({3, 1, 0}); };
    g_notes.clear();
    CpuContext build = NewCpu();
    build.gpr[3] = kPauseWork;
    Call(0x8015F70Cu, build);
    CheckS(Has(Notes(), "items: pause sees item.3,item.1,item.0 1"), "the script sees the game's items and the mode: " + Notes());
    CheckS(Has(Notes(), "items: adds true true false false"), "two items added, a bad field and a number refused: " + Notes());
    CheckS(PauseTypes() == std::vector<uint32_t>{0, 3, 9, 1, 9, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu} &&
               Memory::Read16(kPauseWork + 8) == 5,
           "slots: Main Menu moved first, the Records item after Command Chart, Mod item last, -1 after the list");
    Check(Memory::Read16(0x803118CAu) == 0x10F, "the draw's table entry 9 is key 0xB:0x10F");
    const points::menu::ScriptRows rows = points::menu::CurrentScriptRows();
    Check(rows.work == kPauseWork && rows.item[2] >= 0 && rows.item[4] >= 0 && rows.item[0] < 0 && rows.id[2] == "items.records" &&
              rows.id[4] == "items.mod_item",
          "the scripted rows are slots 2 and 4");
    const std::vector<points::menu::ScriptItem> table = points::menu::ScriptItems();
    const uint32_t modPicture = table[static_cast<size_t>(rows.item[4])].picture;
    const uint32_t recordsPicture = table[static_cast<size_t>(rows.item[2])].picture;
    Check(modPicture == 0x110 && recordsPicture == 0x111, "the items' pictures: the label handle and the text \"Records\"");
    // The draw: the title, then the highlighted row, then the others in slot order.
    Memory::Write16(kPauseWork + 2, 4);
    Lookup(0x22);
    const uint32_t first = Lookup(0x10F), second = Lookup(0x10F);
    CheckS(first == 0x81900000u + modPicture * 0x20 && second == 0x81900000u + recordsPicture * 0x20,
           "cursor on Mod item: its label first, then the Records row's (" + Hex(first) + ", " + Hex(second) + ")");
    Memory::Write16(kPauseWork + 2, 0);
    Lookup(0x22);
    const uint32_t a = Lookup(0x10F), c = Lookup(0x10F);
    CheckS(a == 0x81900000u + recordsPicture * 0x20 && c == 0x81900000u + modPicture * 0x20,
           "cursor on a game row: the scripted rows in slot order");
    // A on Mod item: the confirm sound, on_select once, the game's update sees no A, the pad word comes back.
    g_notes.clear();
    g_log.clear();
    g_guestResults[0x8016E890u] = 1;
    const uint32_t seen = PressA(4);
    CheckS(Notes() == "items: selected 1", "A on Mod item runs its on_select: " + Notes());
    Check(seen == 0 && Memory::Read32(kPad0 + 8) == 0x8000 && Memory::Read32(kPad0 + 0x10) == 0x8000,
          "the game's update did not see the A; the pad words are back after it");
    CheckS(Logged("guest 800A6040(00000001)") && Logged("guest 800A75A8(00000000,00000001)"),
           "the confirm sound is played: " + Joined());
    g_notes.clear();
    Check(PressA(2) == 0 && Notes() == "items: records", "A on the Records item runs its own function");
    g_notes.clear();
    Check(PressA(1) == 0x8000 && Notes().empty(), "A on Command Chart is the game's");
    g_guestResults[0x8016E890u] = 0;
    g_notes.clear();
    Check(PressA(4) == 0x8000 && Notes().empty(), "no A before the cursor sprite pack is loaded (8016E890)");
    g_guestResults[0x8016E890u] = 1;
    // A second pause menu (the same function keeps its callback; the table does not grow).
    const size_t tableSize = points::menu::ScriptItems().size();
    Call(0x8015F70Cu, build);
    Check(points::menu::ScriptItems().size() == tableSize, "the same items again: the item table does not grow");
    g_notes.clear();
    PressA(4);
    CheckS(Notes() == "items: selected 2", "the second menu's item runs the same function: " + Notes());

    // A script that removes every item: the game's list stays, with a warning.
    std::vector<std::string> warnings;
    BootScripts({Mod("empty", R"(
        opga.hook.list("menu.pause", function(ctx, list)
            for _, id in ipairs(list:ids()) do list:remove(id) end
        end)
    )"), Mod("broken", R"(
        opga.hook.list("menu.pause", function(ctx, list)
            list:add("broken.item", { label = "Records", on_select = function() error("boom") end })
        end)
    )")});
    points::menu::SetWarningSink([&](const std::string& text) { warnings.push_back(text); });
    points::menu::SetPictureResolver([](uint32_t picture) { return 0x81900000u + picture * 0x20; });
    g_bodyHooks[0x8015F70Cu] = [](CpuContext*) { FillPause({3, 1, 0}); };
    g_guestResults[0x8016E890u] = 1;
    Call(0x8015F70Cu, build);
    CheckS(PauseTypes() == std::vector<uint32_t>{9, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu,
                                                 0xFFFFFFFFu, 0xFFFFFFFFu},
           "the game's items removed, the broken mod's item alone");
    g_notes.clear();
    PressA(0);
    CheckS(VmOf("broken").Stopped() && Has(StopOf("broken"), "boom"), "an on_select that raises stops the mod's scripts: " +
                                                                        StopOf("broken"));
    Check(PressA(0) == 0, "a stopped mod's item takes A and runs nothing");
    BootScripts({Mod("empty", R"(
        opga.hook.list("menu.pause", function(ctx, list)
            for _, id in ipairs(list:ids()) do list:remove(id) end
        end)
    )")});
    points::menu::SetWarningSink([&](const std::string& text) { warnings.push_back(text); });
    g_bodyHooks[0x8015F70Cu] = [](CpuContext*) { FillPause({3, 1, 0}); };
    Call(0x8015F70Cu, build);
    CheckS(PauseTypes() == std::vector<uint32_t>{3, 1, 0, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu},
           "every item removed: the game's list is kept");
    CheckS(warnings.size() == 1 && Has(warnings[0], "menu.pause: its subscribers (empty) left no item"),
           "with a warning: " + (warnings.empty() ? std::string("none") : warnings[0]));
    points::menu::SetWarningSink({});
}

void ApiHasAndVersion() {
    BootScripts({Mod("has", R"(
        opga.test.note(opga.api.version, opga.api.major, opga.api.minor)
        for _, name in { "scene.change", "scene.result", "frame", "test.filter", "test.unbound", "battle.hit_result",
                         "opga.log", "log", "opga.hook", "opga.options", "opga.actions.ping", "opga.mem", "save",
                         "opga.save", "input_host", "nope" } do
            opga.test.note(name, opga.api.has(name))
        end
    )"),
                 Mod("has-mem", R"(opga.test.note("mem", opga.api.has("opga.mem")))", true)});
    CheckS(Notes() ==
               "has: 1.0 1 0 | has: scene.change true | has: scene.result true | has: frame true | has: test.filter true | "
               "has: test.unbound false | has: battle.hit_result false | has: opga.log true | has: log true | "
               "has: opga.hook true | has: opga.options true | has: opga.actions.ping true | has: opga.mem false | "
               "has: save false | has: opga.save false | has: input_host false | has: nope false | has-mem: mem true",
           "opga.api.has: " + Notes());
}

void FrameBudget() {
    scripts::Limits limits;
    limits.callStopMs = 1000.0;
    limits.frameStopMs = 100.0;
    BootScripts({Mod("busy", R"(
        local function spin(ms) opga.test.advance(ms) for i = 1, 20 do end end  -- ms of the test's clock, then safepoints
        opga.hook.event("frame", function() spin(60) end)
        opga.hook.event("scene.change", function() spin(60) end)
    )")}, {}, limits);
    FireFrame();
    FireFrame();
    CheckS(!VmOf("busy").Stopped(), "BeginFrame at each frame point resets the frame's time: " + StopOf("busy"));
    CheckS(g_host->FrameLimitOn(), "the frame point turned the frame limit on");
    FireScene(0);
    CheckS(Has(StopOf("busy"), "in one frame (the per-frame limit; scene.change was running)"),
           "a second 60 ms call in one frame trips the 100 ms frame limit: " + StopOf("busy"));

    // The per-call limit.
    limits = {};
    limits.callStopMs = 50.0;
    BootScripts({Mod("slow", R"(
        local function spin(ms) opga.test.advance(ms) for i = 1, 20 do end end  -- ms of the test's clock, then safepoints
        opga.hook.event("frame", function(ctx) if ctx.number == 2 then spin(200) end end)
    )")}, {}, limits);
    FireFrame();
    CheckS(!VmOf("slow").Stopped(), "slow: frame 1 is quick");
    FireFrame();
    CheckS(Has(StopOf("slow"), "frame ran longer than 50 ms (the per-call limit)"), "slow: " + StopOf("slow"));
}

void Mem() {
    BootScripts({Mod("mem", R"(
        local ok, err = pcall(opga.mem.read32, 0x80001000)
        opga.test.note("load", ok, err)
        opga.hook.event("frame", function()
            opga.mem.write32(0x80001000, 0x12345678)
            opga.test.note(string.format("%08X %04X %02X", opga.mem.read32(0x80001000), opga.mem.read16(0x80001002),
                                         opga.mem.read8(0x80001003)))
            opga.mem.write8(0x80001000, -1)
            opga.mem.write16(0x81800010, 0xBEEF)
            opga.test.note(string.format("%08X %04X %04X", opga.mem.read32(0x80001000), opga.mem.read16(0x81800010),
                                         opga.mem.read16(0x01800010)))
            for _, call in { function() return opga.mem.read32(0x82000000) end,
                             function() return opga.mem.read32(0x817FFFFE + 0x800000) end,
                             function() return opga.mem.write8(0x80001000, 256) end,
                             function() return opga.mem.read8(-1) end,
                             function() return opga.mem.read8(0.5) end } do
                local ok2, e = pcall(call)
                opga.test.note(ok2, e)
            end
        end)
    )", true),
                 Mod("nomem", R"(opga.hook.event("frame", function() opga.mem.read8(0x80000000) end))")});
    FireFrame();
    CheckS(Notes() ==
               "mem: load false opga.mem.read32 is not available while loading | mem: 12345678 5678 78 | "
               "mem: FF345678 BEEF BEEF | mem: false scripts/main.luau:12: opga.mem.read32: 0x82000000+4 is not mapped guest memory | "
               "mem: false scripts/main.luau:13: opga.mem.read32: 0x81FFFFFE+4 is not mapped guest memory | "
               "mem: false scripts/main.luau:14: opga.mem.write8: 256 does not fit 8 bits | "
               "mem: false scripts/main.luau:15: opga.mem.read8: -1 is not a 32-bit address | "
               "mem: false scripts/main.luau:16: opga.mem.read8: 0.5 is not a 32-bit address",
           "opga.mem: " + Notes());
    CheckS(!VmOf("mem").Stopped(), "mem runs: " + StopOf("mem"));
    CheckS(Has(StopOf("nomem"), "capability memory_raw not declared"), "nomem: " + StopOf("nomem"));
}

void Options() {
    std::vector<mods::ReportLine> report;
    mods::options::ModOptions opts = mods::options::ParseOptions(
        "[[option]]\nkey = \"fast\"\ntype = \"bool\"\n"
        "[[option]]\nkey = \"level\"\ntype = \"int\"\nmin = 1\nmax = 9\ndefault = 3\n"
        "[[option]]\nkey = \"mode\"\ntype = \"choice\"\nchoices = [\"easy\", \"hard\"]\n"
        "[[option]]\nkey = \"title\"\ntype = \"string\"\ndefault = \"Straw Hat\"\n",
        "options.toml", "opts", report);
    mods::options::Live().Load({std::move(opts)}, "[mods.opts]\nlevel = 5\n", report);
    BootScripts({Mod("opts", R"(
        local function show(when)
            local g = opga.options.get
            opga.test.note(when, g("fast"), type(g("fast")), g("level"), type(g("level")), g("mode"), g("title"), g("nope"))
        end
        show("load")
        opga.hook.event("scene.change", function() show("change") end)
    )"),
                 Mod("other", R"(opga.test.note("other", opga.options.get("fast")))")});
    mods::options::Live().Set("opts", "fast", true, false);
    mods::options::Live().Set("opts", "mode", std::string("hard"), false);
    FireScene(0);
    CheckS(Notes() == "opts: load false boolean 5 number easy Straw Hat nil | other: other nil | "
                      "opts: change true boolean 5 number hard Straw Hat nil",
           "opga.options.get: " + Notes());
    mods::options::Live().Load({}, "", report);
}

void Actions() {
    BootScripts({Mod("act", R"(
        opga.test.note("ping", opga.actions.ping("load"))
        opga.hook.event("frame", function(ctx) if ctx.number == 1 then opga.actions.ping("frame 1") end end)
    )"),
                 Mod("gone", R"(
        opga.actions.ping("never")
        opga.hook.event("scene.change", function() error("stop") end)
    )")});
    CheckS(api::QueuedActions() == 2, "two pings queued at load");
    int ran = 0;
    api::QueueAction(VmOf("act"), "count", [&](std::string*) { ++ran; return true; });
    api::QueueAction(VmOf("act"), "refused", [&](std::string* why) { *why = "not now"; return false; });
    FireScene(0);  // gone stops: its ping is dropped
    FireFrame();   // runs act's ping, count, refused; act queues "frame 1" from its handler (after the actions)
    CheckS(ran == 1 && api::QueuedActions() == 1, "frame 1 ran the queue; the handler's ping waits for frame 2");
    FireFrame();
    CheckS(api::QueuedActions() == 0, "frame 2 ran it");
}

void FiberAndStack() {
    BootScripts({Mod("fiber", R"(opga.hook.event("scene.change", function() opga.test.note("ran") end))")});
    api::SetFiberCheck([](std::string* where) {
        *where = "guest thread 0x80123456";
        return false;
    });
    bool fatal = false;
    try {
        FireScene(0);
    } catch (const std::runtime_error& error) {
        fatal = Has(error.what(), "[scripts] fiber: scene.change was called off the game fiber (guest thread 0x80123456)");
    }
    Check(fatal, "a call off the game fiber is a fatal report");
    Check(g_notes.empty(), "the handler did not run off the fiber");
    api::SetFiberCheck(nullptr);

    // The stack reserve: with a reserve larger than any stack the call stops the mod's scripts.
    api::detail::SetStackReserveForTesting(size_t{1} << 40);
    FireScene(0);
    CheckS(Has(StopOf("fiber"), "of host stack left, under the"), "stack reserve: " + StopOf("fiber"));
    api::detail::SetStackReserveForTesting(api::kStackReserve);

    // The cost of one nested C call (pcall -> luaD_call -> luau_execute): LUAI_MAXCCALLS (200, hard limit 225) of them
    // must fit the reserve with room for the C++ frames of the API around them.
    BootScripts({Mod("depth", R"(
        local function down(n) if n == 0 then return opga.test.headroom() end local ok, v = pcall(down, n - 1) return v end
        opga.hook.event("frame", function()
            local h0, h150 = down(0), down(150)
            opga.test.note(h0, h150)
            local ok, err = pcall(down, 400)
            opga.test.note(ok, err)
        end)
    )")});
    FireFrame();
    CheckS(g_notes.size() == 2, "depth notes: " + Notes());
    if (g_notes.size() == 2) {
        double h0 = 0, h150 = 0;
        std::sscanf(g_notes[0].c_str(), "depth: %lf %lf", &h0, &h150);
        const double perLevel = (h0 - h150) / 150.0;
        std::printf("host stack: %.0f bytes per nested Luau C call; 225 of them: %.0f KiB; reserve %zu KiB; "
                    "headroom here %.0f KiB\n", perLevel, perLevel * 225.0 / 1024.0, api::kStackReserve / 1024, h0 / 1024.0);
        CheckS(h0 > 0 && perLevel > 0, "the headroom is known on this platform's main thread");
        CheckS(perLevel * 225.0 + 64.0 * 1024.0 < static_cast<double>(api::kStackReserve),
               "225 nested C calls and 64 KiB for the API fit the reserve");
        CheckS(Has(g_notes[1], "C stack overflow"),
               "Luau's own limit stops a deeper nesting: " + g_notes[1]);
    }
}

// --- phase 3 step 8: the battle, AI level and stage music bindings ----------------------------------------------

constexpr uint32_t kParams = 0x80500000u, kBattleWork = 0x80510000u, kCp1 = 0x80520000u, kCp2 = 0x80521000u;
constexpr uint32_t kRoundWork = 0x80522000u, kController = 0x80523000u;

// The battle parameter block and work of a Versus battle: type 1, stage 0xE, wins 1, P1 Luffy (0) human, P2 Zoro (1) CPU
// word 2; P1's CHARAPARAM 400 max HP, 30 taken.
void SetupBattleMemory() {
    Memory::Write32(mods::points::battle::kBattleParamPtr, kParams);
    Memory::Write32(mods::points::battle::kBattleWorkPtr, kBattleWork);
    Memory::Write32(kParams + 0x4, 1);
    Memory::Write32(kParams + 0x8, 0);
    Memory::Write32(kParams + 0x10, 0xE);
    Memory::Write32(kParams + 0x18, 1);
    Memory::Write32(kParams + 0x64, 0);
    Memory::Write32(kParams + 0x68, 1);
    Memory::Write32(kParams + 0x6C, 0x20);
    Memory::Write32(kParams + 0x70, 0x21);
    Memory::Write32(kParams + 0x74, 0);
    Memory::Write32(kParams + 0x78, 1);
    Memory::Write32(kParams + 0x7C, 0);
    Memory::Write32(kParams + 0x80, 2);
    Memory::Write32(kParams + 0x17C, 0);
    Memory::Write32(kParams + 0x19C, 0);
    Memory::Write32(kParams + 0x1A0, 0);
    SetFloat(kParams + 0x194, 59.5f);
    SetFloat(kParams + 0x198, 0.5f);
    Memory::Write16(kCp1 + 0x132, 0);
    Memory::Write16(kCp1 + 0x120, 400);
    Memory::Write16(kCp1 + 0x122, 30);
    Memory::Write16(kCp2 + 0x132, 1);
    Memory::Write16(kCp2 + 0x120, 380);
    Memory::Write16(kCp2 + 0x122, 0);
}

// One call of a battle site with r3 / r4 and the return address `lr`; returns r3 after it.
uint32_t CallSite(uint32_t address, uint32_t r3, uint32_t r4 = 0, uint32_t lr = 0) {
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = r3;
    cpu.gpr[4] = r4;
    cpu.lr = lr;
    Call(address, cpu);
    return cpu.gpr[3];
}

void BattleBindings() {
    BootScripts({Mod("battle", R"(
        opga.hook.filter("battle.damage", function(ctx)
            opga.test.note("damage", ctx.player, ctx.max_hp, ctx.hp_taken, ctx.amount)
            if ctx.player == 0 and ctx.amount < 0 then ctx.amount = -((-ctx.amount) // 2) end
        end)
        opga.hook.filter("battle.clock", { before = function(ctx) ctx.clock = 30.5 end,
            after = function(ctx) opga.test.note("clock after", ctx.clock) end })
        opga.hook.event("battle.tick", function(ctx) opga.test.note("tick", ctx.remaining, ctx.elapsed) end)
        opga.hook.filter("ai.level", function(ctx, level) opga.test.note("ai", ctx.player, level); return 3 end)
        opga.hook.filter("stage.music", function(ctx, track)
            opga.test.note("music", ctx.type, ctx.stage, string.format("0x%X", track)); return 0x80BF
        end)
        opga.hook.event("battle.start", function(ctx)
            opga.test.note("start", ctx.type, ctx.stage, ctx.adventure, ctx.wins_needed, ctx.p1.character, ctx.p1.cpu,
                ctx.p2.character, ctx.p2.support, ctx.p2.costume, ctx.p2.cpu)
        end)
        opga.hook.event("battle.round_start", function(ctx) opga.test.note("round", ctx.round, ctx.p1_wins, ctx.p2_wins) end)
        opga.hook.event("battle.ko", function(ctx) opga.test.note("ko", ctx.round, ctx.winner) end)
        opga.hook.event("battle.end", function(ctx) opga.test.note("end", ctx.reason, ctx.round, ctx.p1_wins, ctx.p2_wins) end)
    )")});
    SetupBattleMemory();
    uint32_t seenR4 = 0;
    g_bodyHooks[0x80092F88u] = [&](CpuContext* cpu) { seenR4 = cpu->gpr[4]; };

    // battle.damage: P1's damage halved through the writable amount; P2's and P1's healing kept.
    CallSite(0x80092F88u, kCp1, static_cast<uint32_t>(-21));
    Check(seenR4 == static_cast<uint32_t>(-10), "battle.damage: P1's -21 becomes -10");
    CallSite(0x80092F88u, kCp2, static_cast<uint32_t>(-21));
    Check(seenR4 == static_cast<uint32_t>(-21), "battle.damage: P2's damage is kept");
    CallSite(0x80092F88u, kCp1, 12);
    Check(seenR4 == 12, "battle.damage: P1's healing is kept");

    // battle.clock: the before half's clock is written to controller +0xC before the game's step.
    float clockSeen = 0.0f;
    SetFloat(kController + 0xC, 45.0f);
    g_bodyHooks[0x800A2C38u] = [&](CpuContext*) {
        clockSeen = GetFloat(kController + 0xC);
        SetFloat(kController + 0xC, clockSeen - 1.0f);  // the game's step
    };
    CallSite(0x800A2C38u, kController);
    Check(clockSeen == 30.5f, "battle.clock: the script's clock reaches the game");
    CheckS(Has(Notes(), "battle: clock after 29.5"), "battle.clock: the after half sees the clock after the game's step: " + Notes());
    CallSite(0x800A2EBCu, kBattleWork);

    // ai.level: a CPU's word 2 (level 1) becomes 3 (word 4); a human and no block are not filtered.
    g_bodyHooks[0x8005A3F4u] = [](CpuContext* cpu) {
        const uint32_t params = Memory::Read32(mods::points::battle::kBattleParamPtr);
        cpu->gpr[3] = params == 0 ? static_cast<uint32_t>(-1) : Memory::Read32(params + 0x7C + 4 * cpu->gpr[3]);
    };
    Check(CallSite(0x8005A3F4u, 1) == 4, "ai.level: P2's level 1 becomes 3 (word 4)");
    Check(CallSite(0x8005A3F4u, 0) == 0, "ai.level: the human P1 stays 0");

    // stage.music: only PlayStream calls inside StartStageBgm are filtered.
    std::vector<uint32_t> played;
    g_bodyHooks[0x800A7364u] = [&](CpuContext* cpu) {
        played.push_back(cpu->gpr[4]);
        Check(cpu->gpr[3] == kBattleWork + 0x41C, "stage.music: PlayStream keeps its entry");
    };
    g_bodyHooks[0x8004E428u] = [](CpuContext* cpu) {
        Check(mods::points::stage::detail::InStageBgmForTesting(), "stage.music: the scope flag is set in StartStageBgm");
        CpuContext call = *cpu;
        call.gpr[3] = kBattleWork + 0x41C;
        call.gpr[4] = 0x80B5;
        Call(0x800A7364u, call);
        Memory::Write16(kBattleWork + 0x490, 0x80B5);  // the game's "already playing" copy
    };
    CallSite(0x8004E428u, 0);
    Check(!mods::points::stage::detail::InStageBgmForTesting(), "stage.music: the scope flag is cleared after it");
    CallSite(0x800A7364u, kBattleWork + 0x41C, 0x80AF);
    CheckS(played.size() == 2 && played[0] == 0x80BF && played[1] == 0x80AF,
           "stage.music: the stage's track is filtered, the call outside StartStageBgm is not");
    Check(Memory::Read16(kBattleWork + 0x490) == 0x80B5, "stage.music: +0x490 keeps the game's track");

    // The once-per-event points, each after the game's code.
    g_bodyHooks[0x800522C0u] = [](CpuContext* cpu) { cpu->gpr[3] = 0x80530000u; };
    CallSite(0x800522C0u, 0);
    g_bodyHooks[0x800A3D00u] = [](CpuContext* cpu) { cpu->gpr[3] = cpu->gpr[3] == 7 ? 0 : 0x80531000u; };
    CallSite(0x800A3D00u, 0);
    CallSite(0x800A3D00u, 7);  // the allocation failed: no event
    uint32_t knockout = 0;
    g_bodyHooks[0x800A2958u] = [&](CpuContext* cpu) {
        Memory::Write32(cpu->gpr[3] + 8, knockout ? 2 : 0);
        cpu->gpr[3] = knockout;
    };
    CallSite(0x800A2958u, kRoundWork);
    knockout = 2;
    CallSite(0x800A2958u, kRoundWork);
    g_bodyHooks[0x800501D4u] = [](CpuContext*) {
        const uint32_t flags = Memory::Read32(kBattleWork);
        if ((flags & 0x70000000u) == 0) Memory::Write32(kBattleWork, flags | 0x10000000u);
    };
    Memory::Write32(kParams + 0x1A0, 1);
    CallSite(0x800501D4u, 0, 0, 0x800A40F0u);
    CallSite(0x800501D4u, 0, 0, 0x800A26F0u);  // the guard: the battle is already over, no second event

    const std::string want =
        "battle: damage 0 400 30 -21 | battle: damage 1 380 0 -21 | battle: damage 0 400 30 12 | "
        "battle: clock after 29.5 | battle: tick 59.5 0.5 | "
        "battle: ai 1 1 | battle: music 1 14 0x80B5 | battle: start 1 14 false 1 0 0 1 33 1 2 | battle: round 0 0 0 | "
        "battle: ko 0 2 | battle: end forfeit 0 0 1";
    CheckS(Notes() == want, "battle bindings: " + Notes());
    CheckS(!VmOf("battle").Stopped(), "battle runs: " + StopOf("battle"));

    // Ranges: an amount out of s16, a level out of 0-3 and a track out of 0x8000-0x9FFF stop the script; the game's
    // values stand.
    BootScripts({Mod("big-amount", R"(opga.hook.filter("battle.damage", function(ctx) ctx.amount = 40000 end))"),
                 Mod("big-level", R"(opga.hook.filter("ai.level", function(ctx, level) return 4 end))"),
                 Mod("bad-track", R"(opga.hook.filter("stage.music", function(ctx, track) return 0xA001 end))"),
                 Mod("void-ko", R"(opga.hook.event("battle.ko", function(ctx) ctx.winner = 1 end))")});
    SetupBattleMemory();
    g_bodyHooks[0x80092F88u] = [&](CpuContext* cpu) { seenR4 = cpu->gpr[4]; };
    g_bodyHooks[0x8005A3F4u] = [](CpuContext* cpu) { cpu->gpr[3] = Memory::Read32(kParams + 0x7C + 4 * cpu->gpr[3]); };
    played.clear();
    g_bodyHooks[0x800A7364u] = [&](CpuContext* cpu) { played.push_back(cpu->gpr[4]); };
    g_bodyHooks[0x8004E428u] = [](CpuContext* cpu) {
        CpuContext call = *cpu;
        call.gpr[4] = 0x80B5;
        Call(0x800A7364u, call);
    };
    g_bodyHooks[0x800A2958u] = [](CpuContext* cpu) {
        Memory::Write32(cpu->gpr[3] + 8, 1);
        cpu->gpr[3] = 2;
    };
    CallSite(0x80092F88u, kCp1, static_cast<uint32_t>(-21));
    Check(seenR4 == static_cast<uint32_t>(-21), "an amount out of range keeps the game's");
    Check(CallSite(0x8005A3F4u, 1) == 2, "a level out of range keeps the game's word 2");
    CallSite(0x8004E428u, 0);
    Check(played.size() == 1 && played[0] == 0x80B5, "a track out of range keeps the game's");
    CallSite(0x800A2958u, kRoundWork);
    CheckS(Has(StopOf("big-amount"), "field 'amount': 40000 is out of range (-32768 to 32767)"), "big-amount: " + StopOf("big-amount"));
    CheckS(Has(StopOf("big-level"), "ai.level returned 4, which is out of range (0 to 3)"), "big-level: " + StopOf("big-level"));
    CheckS(Has(StopOf("bad-track"), "stage.music returned 40961, which is not a stream id of oga_bgm.afs (0x8000-0x9FFF)"),
           "bad-track: " + StopOf("bad-track"));
    CheckS(Has(StopOf("void-ko"), "battle.ko: the field 'winner' is read-only"), "void-ko: " + StopOf("void-ko"));

    // A C++ ai.level filter of the bundled tier runs before the script; its result is kept within 0-3 too.
    BootScripts({Mod("level-plus", R"(opga.hook.filter("ai.level", function(ctx, level) opga.test.note("level", level) end))")},
                [](OwnerId owner) {
                    mods::points::ai::level.Subscribe(owner, [](mods::points::ai::Level&, int32_t level) { return level + 7; });
                });
    SetupBattleMemory();
    g_bodyHooks[0x8005A3F4u] = [](CpuContext* cpu) { cpu->gpr[3] = Memory::Read32(kParams + 0x7C + 4 * cpu->gpr[3]); };
    Check(CallSite(0x8005A3F4u, 1) == 4, "a C++ level of 8 is kept at 3 (word 4)");
    CheckS(Notes() == "level-plus: level 8", "the script sees the bundled filter's value: " + Notes());
    CheckS(!VmOf("level-plus").Stopped(), "level-plus runs (nil keeps the value): " + StopOf("level-plus"));

    // With nothing subscribed the sites stay on the game's code.
    BootScripts({});
    SetupBattleMemory();
    g_bodyHooks[0x8005A3F4u] = [](CpuContext* cpu) { cpu->gpr[3] = Memory::Read32(kParams + 0x7C + 4 * cpu->gpr[3]); };
    Check(CallSite(0x8005A3F4u, 1) == 2, "without subscribers ai.level is the game's");
    for (const char* name : {"battle.damage", "battle.tick", "battle.clock", "battle.start", "battle.round_start",
                             "battle.ko", "battle.end", "ai.level", "stage.music"}) {
        CheckS(b::Find(name) != nullptr, std::string("bound for scripts: ") + name);
    }
    Check(b::Find("battle.hit_result") == nullptr, "battle.hit_result is not bound");
    const b::Binding* damageBinding = b::Find("battle.damage");
    Check(damageBinding && damageBinding->kind == mods::HookKind::PhasedFilter, "battle.damage is a phased filter");
    const b::Binding* levelBinding = b::Find("ai.level");
    Check(levelBinding && levelBinding->kind == mods::HookKind::Filter && levelBinding->value == b::ValueType::Integer,
          "ai.level is an integer filter");
}

// --- phase 3 step 10: opga.sound and stage.music's cue ids ------------------------------------------------------

// The registry with three cues of mod "snd" (a resolved music file cue, an effect stream, a game sound) and a fake
// player; stage.music's cue ids through the registry, as mods::Boot sets them.
std::vector<std::string> g_plays;
void SetupSounds() {
    namespace s = mods::sound;
    s::Registry& registry = s::Live();
    registry.Clear();
    s::Cue theme;
    theme.mod = "snd";
    theme.name = "theme";
    theme.kind = s::Kind::Music;
    theme.source = s::Source::File;
    theme.stream = 0x836E;  // as Resolve leaves it for oga_bgm.afs entry 878
    theme.archive = "oga_bgm.afs";
    theme.index = 878;
    s::Cue chime = theme;
    chime.name = "chime";
    chime.kind = s::Kind::Effect;
    chime.source = s::Source::Stream;
    chime.stream = 0xA581;
    s::Cue hit = theme;
    hit.name = "hit";
    hit.kind = s::Kind::Effect;
    hit.source = s::Source::GameSound;
    hit.stream = 0;
    hit.gameSound = 0x3D;
    std::vector<mods::ReportLine> lines;
    registry.Load({theme, chime, hit}, lines);
    registry.SetVanillaNames([](std::string_view name) -> std::optional<uint32_t> {
        if (name == "bgm_tours") return 0x80BF;
        return std::nullopt;
    });
    s::Player player;
    player.lsStreamPlay = [](uint32_t id, uint32_t channels, int32_t rate) {
        g_plays.push_back("ls " + Hex(id) + " " + std::to_string(channels) + " " + std::to_string(rate));
        return 0x81230000u;
    };
    player.soundPlay = [](uint32_t id, uint32_t handle[3]) -> uint32_t {
        g_plays.push_back("sound " + Hex(id));
        handle[0] = id;
        handle[1] = id >= 0x4000 ? 0x81231000u : 0;
        handle[2] = 5;
        return id == 0x3D ? 0 : 1;  // the game sound's group is not loaded
    };
    player.slotIndex = [](uint32_t slot) { return slot == 0x81230000u ? 0 : slot == 0x81231000u ? 2 : -1; };
    registry.SetPlayer(player);
    mods::points::stage::SetCueResolver([](const std::string& mod, std::string_view text, std::string* why) {
        return mods::sound::Live().MusicStream(mod, text, why);
    });
    g_plays.clear();
}

void Sounds() {
    SetupSounds();  // before the boot: snd reads its cues at top level
    BootScripts({Mod("snd", R"(
        local theme, other = opga.sound.cue("theme"), opga.sound.cue("snd:chime")
        opga.test.note("cues", theme.id, theme.kind, theme.source, string.format("0x%X", theme.stream), theme.archive,
            theme.index, other.kind, tostring(opga.sound.cue("nothing")), opga.api.has("opga.sound.play"))
        opga.hook.filter("stage.music", function(ctx, track) return "theme" end)
        local handles = {}
        opga.hook.event("frame", function(ctx)
            if ctx.number == 1 then
                handles = { opga.sound.play("theme"), opga.sound.play("chime"), opga.sound.play("hit"),
                            opga.sound.play("vanilla:bgm_tours") }
                opga.test.note("queued", tostring(handles[1]), handles[1].state, tostring(handles[1].playing))
            elseif ctx.number == 2 then
                for _, h in ipairs(handles) do opga.test.note("then", tostring(h), tostring(h.slot), tostring(h.why)) end
            end
        end)
    )"),
                 Mod("early", R"(opga.sound.play("theme"))"),
                 Mod("not-music", R"(opga.hook.filter("stage.music", function(ctx, track) return "snd:chime" end))"),
                 Mod("no-cue", R"(opga.hook.event("frame", function() opga.sound.play("nothing") end))")});
    SetupBattleMemory();
    CheckS(Has(Notes(), "snd: cues snd:theme music file 0x836E oga_bgm.afs 878 effect nil true"), "opga.sound.cue: " + Notes());
    CheckS(Has(StopOf("early"), "opga.sound.play is not available while loading"), "early: " + StopOf("early"));
    g_notes.clear();

    // stage.music: "theme" is the cue's stream; "snd:chime" (an effect) stops not-music, which runs after snd.
    std::vector<uint32_t> played;
    g_bodyHooks[0x800A7364u] = [&](CpuContext* cpu) { played.push_back(cpu->gpr[4]); };
    g_bodyHooks[0x8004E428u] = [](CpuContext* cpu) {
        CpuContext call = *cpu;
        call.gpr[3] = kBattleWork + 0x41C;
        call.gpr[4] = 0x80B5;
        Call(0x800A7364u, call);
    };
    CallSite(0x8004E428u, 0);
    CheckS(played.size() == 1 && played[0] == 0x836E, "stage.music: the cue 'theme' plays stream 0x836E");
    CheckS(Has(StopOf("not-music"), "stage.music returned \"snd:chime\": cue 'snd:chime' is not music (effect)"),
           "not-music: " + StopOf("not-music"));

    // opga.sound.play: queued at frame 1, played at frame 2's point, before the frame-2 handlers.
    FireFrame();
    CheckS(Has(Notes(), "snd: queued sound snd:theme (queued) queued false") && g_plays.empty(), "play is queued: " + Notes());
    CheckS(Has(StopOf("no-cue"), "opga.sound.play: mod 'no-cue' has no cue 'nothing'"), "no-cue: " + StopOf("no-cue"));
    FireFrame();
    const std::string plays = [] {
        std::string text;
        for (const std::string& p : g_plays) text += (text.empty() ? "" : " | ") + p;
        return text;
    }();
    CheckS(plays == "ls 0000836E 2 -1 | sound 0000A581 | sound 0000003D | ls 000080BF 2 -1", "the guest calls: " + plays);
    CheckS(Has(Notes(), "snd: then sound snd:theme (playing, slot 0) 0 nil") &&
               Has(Notes(), "snd: then sound snd:chime (playing, slot 2) 2 nil") &&
               Has(Notes(), "snd: then sound snd:hit (busy) nil Sound::Play 80231A20 returned 0") &&
               Has(Notes(), "snd: then sound vanilla:bgm_tours (playing, slot 0) 0 nil"),
           "the handles after the frame point: " + Notes());
    CheckS(!VmOf("snd").Stopped(), "snd runs: " + StopOf("snd"));
    mods::sound::Live().Clear();
    mods::points::stage::SetCueResolver({});
}

}  // namespace

int main() {
    try {
        Memory::Init(Memory::Config::GameCubeDefaults());
        SceneBindings();
        Kinds();
        PassThrough();
        RequiredVanilla();
        MenuLists();
        BattleBindings();
        PauseItems();
        Sounds();
        ApiHasAndVersion();
        FrameBudget();
        Mem();
        Options();
        Actions();
        FiberAndStack();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: exception: %s (log: %s; notes: %s)\n", error.what(), Joined().c_str(), Notes().c_str());
        return 1;
    }
    mods::detail::ResetHookHubForTesting();
    g_host.reset();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("script API tests passed\n");
    return 0;
}
