// The script API core (runtime/src/mods/script_api.cpp, mods/script_bindings.h; docs/mod-system-phase3.md step 5) on
// the test hub of opga_mod_points_tests (mod_points_harness.h) and temporary mods: every hook kind from Luau combined
// with a C++ subscriber of the bundled tier in tier, priority and load order; provider vanilla() and override
// reporting; list edits and their report lines; writable and read-only fields; the scene points' bindings through
// their adapters; opga.api.has / version; the pass-through after an error; the per-frame budget through the frame
// point; opga.mem bounds and capability; opga.options mapping and a live change; the action queue; the game fiber
// check; the host stack reserve and the measured cost of one nested Luau C call; the menu lists for scripts (phase 3
// step 7: menu.top / menu.grand_battle edits after content/remove.toml's runtime owner, the refused add, the read-only
// menu.top.mode, a list left empty kept as the game's with a warning).
#include "mod_points_harness.h"

#include "mods/content_remove.h"
#include "mods/options.h"
#include "mods/script_api.h"
#include "mods/script_bindings.h"
#include "mods/script_host.h"

#include "lua.h"
#include "lualib.h"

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

std::vector<b::Field> TestFields() {
    return {b::ReadOnly("value", &TestCtx::value), b::Writable("bonus", &TestCtx::bonus)};
}

void BindTestPoints() {
    b::Register(b::Filter(g_filter, TestFields()));
    b::Register(b::Phased(g_phased, TestFields()));
    b::Register(b::Veto(g_veto, TestFields()));
    b::Register(b::Provider(g_provider, TestFields()));
    b::Register(b::List(g_list, TestFields(), {}, "adding entries comes with mod screens"));
}

// --- opga.test: notes the scripts leave, and the host stack ----------------------------------------------------

std::vector<std::string> g_notes;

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
        const fs::path path = fs::temp_directory_path() / "opga_script_api_tests";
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
        g_report.clear();
        g_notes.clear();
        api::Install();
        InstallTestApi();
        g_host->Load(specs, g_report);
        api::Arm(*g_host);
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

void ApiHasAndVersion() {
    BootScripts({Mod("has", R"(
        opga.test.note(opga.api.version, opga.api.major, opga.api.minor)
        for _, name in { "scene.change", "scene.result", "frame", "test.filter", "test.unbound", "battle.damage",
                         "opga.log", "log", "opga.hook", "opga.options", "opga.actions.ping", "opga.mem", "save",
                         "opga.save", "input_host", "nope" } do
            opga.test.note(name, opga.api.has(name))
        end
    )"),
                 Mod("has-mem", R"(opga.test.note("mem", opga.api.has("opga.mem")))", true)});
    CheckS(Notes() ==
               "has: 1.0 1 0 | has: scene.change true | has: scene.result true | has: frame true | has: test.filter true | "
               "has: test.unbound false | has: battle.damage false | has: opga.log true | has: log true | "
               "has: opga.hook true | has: opga.options true | has: opga.actions.ping true | has: opga.mem false | "
               "has: save false | has: opga.save false | has: input_host false | has: nope false | has-mem: mem true",
           "opga.api.has: " + Notes());
}

void FrameBudget() {
    scripts::Limits limits;
    limits.callStopMs = 1000.0;
    limits.frameStopMs = 100.0;
    BootScripts({Mod("busy", R"(
        local function spin(ms) local t = os.clock() while (os.clock() - t) * 1000 < ms do end end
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
        local function spin(ms) local t = os.clock() while (os.clock() - t) * 1000 < ms do end end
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

}  // namespace

int main() {
    try {
        Memory::Init(Memory::Config::GameCubeDefaults());
        SceneBindings();
        Kinds();
        PassThrough();
        MenuLists();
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
