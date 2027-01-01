// The Luau script host (runtime/src/mods/script_host.cpp; docs/mod-system-phase3.md step 4): the fixtures of
// runtime/tests/mods/scripts-* (good, syntax error, error at load, endless loop, undeclared capability, io / os /
// loadstring / require outside scripts/), the sandbox's globals, require, the load / per-call / per-frame budget, the
// pass-through after an error, two VMs isolated, the capability and load-phase checks, the report rows and shutdown.
#include "mods/manifest.h"
#include "mods/script_host.h"

#include "lua.h"
#include "lualib.h"

#include "test_temp_dir.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#ifndef OPGA_TEST_MOD_FIXTURES
#error "OPGA_TEST_MOD_FIXTURES must name runtime/tests/mods"
#endif

namespace {

namespace fs = std::filesystem;
namespace scripts = mods::scripts;

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

bool Contains(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

// opga.test (registered for every VM of this test): keep(name, fn) keeps a handler; count() counts calls.
std::map<std::string, std::map<std::string, scripts::Handler>> g_kept;  // mod -> name -> handler
int g_counted = 0;

// The budget test's clock (P199): the host reads it at every interrupt and call edge. Each read moves it by 0.01 ms, so a
// loop that never ends still reaches a limit (3,000 safepoints for 30 ms); opga.test.advance(ms) moves it by ms, the
// time a handler "spends". The limits are then checked against the test's time, not the machine's.
double g_fakeMs = 1000.0;
double FakeClock() {
    g_fakeMs += 0.01;
    return g_fakeMs;
}

void InstallTestApi() {
    scripts::Host::RegisterApi("test", [](lua_State* L, scripts::Vm&) {
        lua_newtable(L);
        lua_pushcfunction(L, [](lua_State* S) {
            scripts::Vm& vm = scripts::Vm::Of(S);
            const std::string name = luaL_checkstring(S, 1);
            g_kept[vm.Mod()][name] = vm.Keep(S, 2);
            vm.AddSubscription("test." + name);
            return 0;
        }, "opga.test.keep");
        lua_setfield(L, -2, "keep");
        lua_pushcfunction(L, [](lua_State*) {
            ++g_counted;
            return 0;
        }, "opga.test.count");
        lua_setfield(L, -2, "count");
        lua_pushcfunction(L, [](lua_State* S) {
            g_fakeMs += luaL_checknumber(S, 1);
            return 0;
        }, "opga.test.advance");
        lua_setfield(L, -2, "advance");
        lua_setfield(L, -2, "test");
    });
}

fs::path TempRoot() {
    static const fs::path root = [] {
        const fs::path path = test::RunTempDir("opga_script_host_tests");
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
        return path;
    }();
    return root;
}

void WriteFile(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

// A mod folder under the temp root with scripts/main.luau and more files (relative path -> text).
scripts::ModSpec TempMod(const std::string& id, const std::string& main,
                         const std::map<std::string, std::string>& more = {}, bool memoryRaw = false) {
    const fs::path folder = TempRoot() / id;
    std::error_code ec;
    fs::remove_all(folder, ec);
    WriteFile(folder / "scripts" / "main.luau", main);
    for (const auto& [path, text] : more) WriteFile(folder / path, text);
    scripts::ModSpec spec{id, folder, "scripts/main.luau", {}};
    spec.capabilities.scripts = true;
    spec.capabilities.memoryRaw = memoryRaw;
    return spec;
}

// A fixture mod (runtime/tests/mods/<case>/<id>) with the capabilities its mod.toml declares.
scripts::ModSpec FixtureMod(const std::string& fixture, const std::string& id) {
    const fs::path folder = fs::path(OPGA_TEST_MOD_FIXTURES) / fixture / id;
    const mods::ManifestResult manifest = mods::LoadManifest(folder / mods::kManifestFileName);
    Check(manifest.Ok(), fixture + "/" + id + ": mod.toml parses");
    scripts::ModSpec spec{id, folder, "scripts/main.luau", {}};
    if (manifest.manifest) {
        spec.entry = manifest.manifest->scriptEntry;
        spec.capabilities = manifest.manifest->capabilities;
    }
    return spec;
}

struct Loaded {
    std::vector<mods::ReportLine> report;
    std::vector<mods::ScriptRow> rows;
};

Loaded LoadAll(scripts::Host& host, const std::vector<scripts::ModSpec>& specs) {
    Loaded loaded;
    host.Load(specs, loaded.report);
    loaded.rows = host.Rows();
    return loaded;
}

const mods::ScriptRow* RowOf(const Loaded& loaded, const std::string& mod) {
    for (const mods::ScriptRow& row : loaded.rows) {
        if (row.mod == mod) return &row;
    }
    return nullptr;
}

// Checks that `mod` stopped at load with an error that contains `needle`.
void ExpectStopped(const Loaded& loaded, const std::string& mod, const std::string& needle) {
    const mods::ScriptRow* row = RowOf(loaded, mod);
    Check(row != nullptr, mod + ": has a row");
    if (row == nullptr) return;
    Check(row->stopped, mod + ": stopped");
    Check(Contains(row->error, needle), mod + ": error has '" + needle + "' (got '" + row->error + "')");
    bool reported = false;
    for (const mods::ReportLine& line : loaded.report) {
        reported |= line.level == mods::ReportLine::Level::Error && line.mod == mod &&
                    Contains(line.text, "scripts stopped: ") && Contains(line.text, needle);
    }
    Check(reported, mod + ": a report error 'scripts stopped: ...'");
}

void TestFixtures() {
    scripts::Host host;
    const Loaded loaded = LoadAll(host, {
        FixtureMod("scripts-good", "script-good"),
        FixtureMod("scripts-syntax", "script-syntax"),
        FixtureMod("scripts-error", "script-error"),
        FixtureMod("scripts-capability", "script-capability"),
        FixtureMod("scripts-sandbox", "script-io"),
        FixtureMod("scripts-sandbox", "script-os"),
        FixtureMod("scripts-sandbox", "script-loadstring"),
        FixtureMod("scripts-sandbox", "script-require-out"),
    });
    const mods::ScriptRow* good = RowOf(loaded, "script-good");
    Check(good != nullptr && !good->stopped, "script-good runs (" + (good ? good->error : std::string("no row")) + ")");
    if (good != nullptr) {
        Check(good->modules == std::vector<std::string>{"scripts/main.luau", "scripts/util.luau",
                                                         "scripts/lib/helper.luau"},
              "script-good: the entry, then util, then lib/helper (util once)");
        Check(good->snapshotFiles == 3, "script-good: three files in the snapshot");
        Check(good->memoryBytes > 0 && good->peakBytes >= good->memoryBytes, "script-good: VM memory is counted");
        Check(good->handlers.size() == 1 && good->handlers[0].name == "load" && good->handlers[0].calls == 1,
              "script-good: one 'load' call");
    }
    ExpectStopped(loaded, "script-syntax", "scripts/main.luau:3:");
    ExpectStopped(loaded, "script-error", "scripts/main.luau:3: attempt to index nil with 'missing'");
    const mods::ScriptRow* error = RowOf(loaded, "script-error");
    if (error != nullptr) {
        bool line5 = false;
        for (const std::string& frame : error->traceback) line5 |= Contains(frame, "scripts/main.luau:5");
        Check(line5, "script-error: the traceback has the caller on line 5");
    }
    ExpectStopped(loaded, "script-capability", "scripts/main.luau:2: capability memory_raw not declared");
    ExpectStopped(loaded, "script-io", "scripts/main.luau:2: attempt to index nil with 'open'");
    ExpectStopped(loaded, "script-os", "scripts/main.luau:2: attempt to call a nil value");
    ExpectStopped(loaded, "script-loadstring", "scripts/main.luau:2: attempt to call a nil value");
    ExpectStopped(loaded, "script-require-out", "require: '../mod' is outside the mod's scripts folder");
    Check(host.StoppedCount() == 7, "seven of the eight fixture VMs stopped");
}

void TestLoopFixture() {
    scripts::Limits limits;
    limits.loadStopMs = 100.0;  // the fixture's 2 s limit, shortened for the test
    scripts::Host host(limits);
    const double start = scripts::NowMs();
    const Loaded loaded = LoadAll(host, {FixtureMod("scripts-loop", "script-loop")});
    const double ms = scripts::NowMs() - start;
    ExpectStopped(loaded, "script-loop", "scripts/main.luau:3: the entry chunk ran longer than 100 ms (the load limit)");
    Check(ms < 2000.0, "script-loop: stopped soon after the limit, pcall inside the loop did not keep it going");
}

void TestSandboxGlobals() {
    scripts::Host host;
    const Loaded loaded = LoadAll(host, {TempMod("sandbox-globals", R"(
        local function refused(f)
            return not pcall(f)
        end
        assert(refused(function() string.upper = nil end), "string is read-only")
        assert(refused(function() opga.mem = nil end), "opga is read-only")
        assert(refused(function() opga.mem.read8 = nil end), "opga.mem is read-only")
        assert(refused(function() getmetatable("").__index = {} end), "the string metatable is read-only")
        assert(type(require) == "function" and type(print) == "function")
        assert(next(os, "clock") == nil and next(debug, "traceback") == nil, "os and debug have one function")
        assert(_G.io == nil and rawget(_G, "loadstring") == nil)
        local ok, message = pcall(require, "C:/Windows/win.ini")
        assert(not ok and string.find(message, "not a path inside", 1, true), message)
        ok, message = pcall(require, "@game/x")
        assert(not ok and string.find(message, "aliases are not supported", 1, true), message)
        ok, message = pcall(require, "nothing")
        assert(not ok and string.find(message, "no module 'nothing'", 1, true), message)
        ok, message = pcall(require, "cycle_a")
        assert(not ok and string.find(message, "require: cycle", 1, true), message)
        ok, message = pcall(require, "counted")
        assert(ok and message == true, "a module without a result gives true")
        require("counted")
        require("./counted")
        mine = 1  -- a global of this module's own environment
        print("sandbox-globals ok")
    )", {{"scripts/cycle_a.luau", "return require('cycle_b')\n"},
         {"scripts/cycle_b.luau", "return require('cycle_a')\n"},
         {"scripts/counted.luau", "opga.test.count()\n"},
         {"scripts/notes.txt", "not a script\n"}})});
    const mods::ScriptRow* row = RowOf(loaded, "sandbox-globals");
    Check(row != nullptr && !row->stopped, "sandbox-globals runs (" + (row ? row->error : std::string("no row")) + ")");
    Check(g_counted == 1, "a module runs once, by name and by ./ name");
    if (row != nullptr) Check(row->snapshotFiles == 4, "the snapshot holds the .luau files only");
}

void TestLoadPhaseAndCapability() {
    scripts::Host host;
    const Loaded loaded = LoadAll(host, {
        TempMod("mem-loading", "local v = opga.mem.read32(0x80000000)\n", {}, true),
        TempMod("mem-later", "opga.test.keep('read', function() return opga.mem.read8(0x80000000) end)\n", {}, true),
        TempMod("mem-refused", "opga.test.keep('read', function() return opga.mem.read8(0x80000000) end)\n"),
    });
    ExpectStopped(loaded, "mem-loading", "scripts/main.luau:1: opga.mem.read32 is not available while loading");
    scripts::Vm* later = host.Find("mem-later");
    scripts::Vm* refused = host.Find("mem-refused");
    Check(later && !later->Stopped() && refused && !refused->Stopped(), "keeping a handler at load is fine");
    if (later == nullptr || refused == nullptr) return;
    Check(refused->Call(g_kept["mem-refused"]["read"], "read") == scripts::CallResult::Failed,
          "an undeclared capability is refused at call time");
    Check(Contains(refused->StopReason(), "capability memory_raw not declared"), "with 'capability memory_raw not declared'");
    Check(later->Call(g_kept["mem-later"]["read"], "read") == scripts::CallResult::Failed &&
              Contains(later->StopReason(), "comes with the script API core"),
          "with memory_raw the check passes (the reads come with step 5)");
}

void TestCallsBudgetAndPassThrough() {
    scripts::Limits limits;
    limits.callStopMs = 30.0;
    limits.callWarnMs = 1.0;
    limits.frameStopMs = 50.0;
    scripts::Host host(limits);
    host.SetClockForTesting(&FakeClock);  // the fake clock (P199); TestLoopFixture keeps a real-clock check
    std::vector<std::string> stops;
    host.SetStopListener([&](scripts::Vm& vm) { stops.push_back(vm.Mod()); });
    // spin(ms): ms of the fake clock pass, then a loop gives the interrupt its safepoints.
    const char* busy = R"(
        local function spin(ms)
            opga.test.advance(ms)
            for i = 1, 20 do end
        end
        opga.test.keep('add', function(a, b) return a + b end)
        opga.test.keep('spin', spin)
        opga.test.keep('fail', function() error("handler failed") end)
        opga.test.keep('swallow', function() while true do pcall(function() while true do end end) end end)
        opga.test.keep('shared', function() return shared end)
    )";
    const Loaded loaded = LoadAll(host, {TempMod("calls-a", std::string("shared = 'a'\n") + busy),
                                         TempMod("calls-b", busy), TempMod("calls-c", busy), TempMod("calls-d", busy)});
    for (const char* id : {"calls-a", "calls-b", "calls-c", "calls-d"}) {
        Check(host.Find(id) && !host.Find(id)->Stopped(), std::string(id) + " loads");
    }
    scripts::Vm& a = *host.Find("calls-a");
    scripts::Vm& b = *host.Find("calls-b");
    scripts::Vm& c = *host.Find("calls-c");
    scripts::Vm& d = *host.Find("calls-d");

    // Arguments and results.
    double sum = 0;
    const auto push = [](lua_State* L) {
        lua_pushnumber(L, 2);
        lua_pushnumber(L, 40);
        return 2;
    };
    Check(a.Call(g_kept["calls-a"]["add"], "add", push, 1, [&](lua_State* L) { sum = luaL_checknumber(L, -1); }) ==
              scripts::CallResult::Ok && sum == 42,
          "a call passes arguments and reads its result");
    // Isolation: calls-a's global is not calls-b's.
    std::string shared;
    a.Call(g_kept["calls-a"]["shared"], "shared", {}, 1, [&](lua_State* L) { shared = lua_isstring(L, -1) ? lua_tostring(L, -1) : "nil"; });
    Check(shared == "a", "calls-a sees its own global");
    b.Call(g_kept["calls-b"]["shared"], "shared", {}, 1, [&](lua_State* L) { shared = lua_isstring(L, -1) ? lua_tostring(L, -1) : "nil"; });
    Check(shared == "nil", "calls-b does not see calls-a's global");

    // A result of the wrong type is the script's error.
    Check(c.Call(g_kept["calls-c"]["add"], "add", push, 1, [](lua_State* L) { luaL_checktype(L, -1, LUA_TBOOLEAN); }) ==
              scripts::CallResult::Failed,
          "a result the caller refuses fails the call");
    Check(c.Stopped(), "and stops calls-c");
    Check(c.Call(g_kept["calls-c"]["add"], "add", push, 1, {}) == scripts::CallResult::Skipped,
          "a stopped VM passes through");

    // An error stops the mod's scripts; the others go on.
    Check(b.Call(g_kept["calls-b"]["fail"], "fail") == scripts::CallResult::Failed, "an error fails the call");
    Check(Contains(b.StopReason(), "handler failed"), "the stop reason is the error");
    Check(b.Call(g_kept["calls-b"]["add"], "add", push, 1, {}) == scripts::CallResult::Skipped,
          "after the error every call of calls-b passes through");
    Check(a.Call(g_kept["calls-a"]["add"], "add", push, 1, {}) == scripts::CallResult::Ok, "calls-a is not affected");

    // The per-call limit, also through pcall.
    const auto spin = [](double ms) {
        return [ms](lua_State* L) {
            lua_pushnumber(L, ms);
            return 1;
        };
    };
    Check(d.Call(g_kept["calls-d"]["spin"], "spin", spin(5)) == scripts::CallResult::Ok, "a 5 ms call is fine");
    Check(d.Call(g_kept["calls-d"]["swallow"], "swallow") == scripts::CallResult::Failed &&
              Contains(d.StopReason(), "scripts/main.luau:9: swallow ran longer than 30 ms (the per-call limit)"),
          "an endless handler is stopped at the per-call limit, pcall or not");
    const mods::ScriptRow dRow = d.Row();
    bool slowCounted = false;
    for (const mods::ScriptHandlerRow& handler : dRow.handlers) slowCounted |= handler.name == "spin" && handler.slowCalls == 1;
    Check(slowCounted, "a call over the warning limit is counted");

    // The per-frame limit: off until BeginFrame, then the calls of one frame add up.
    host.BeginFrame();
    Check(a.Call(g_kept["calls-a"]["spin"], "spin", spin(20)) == scripts::CallResult::Ok, "20 ms in the frame");
    Check(a.Call(g_kept["calls-a"]["spin"], "spin", spin(20)) == scripts::CallResult::Ok, "40 ms in the frame");
    Check(a.Call(g_kept["calls-a"]["spin"], "spin", spin(20)) == scripts::CallResult::Failed &&
              Contains(a.StopReason(), "ms in one frame (the per-frame limit"),
          "the third 20 ms call goes over the 50 ms frame limit");

    Check(stops == std::vector<std::string>{"calls-c", "calls-b", "calls-d", "calls-a"},
          "the stop listener hears each stop after the load, once");
    const std::vector<mods::ScriptRow> rows = host.Rows();
    Check(rows.size() == 4 && rows[0].subscriptions.size() == 5, "the report rows list the kept handlers");

    host.Shutdown();
    Check(a.State() == nullptr, "Shutdown closes the VMs");
    Check(a.Call(g_kept["calls-a"]["add"], "add") == scripts::CallResult::Skipped, "a call after Shutdown passes through");
}

void TestMissingEntry() {
    scripts::Host host;
    scripts::ModSpec spec = TempMod("missing-entry", "return 1\n");
    spec.entry = "scripts/absent.luau";
    const Loaded loaded = LoadAll(host, {spec});
    ExpectStopped(loaded, "missing-entry", "scripts.entry 'scripts/absent.luau' is not a .luau or .lua file");
}

}  // namespace

int main() {
    InstallTestApi();
    TestFixtures();
    TestLoopFixture();
    TestSandboxGlobals();
    TestLoadPhaseAndCapability();
    TestCallsBudgetAndPassThrough();
    TestMissingEntry();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("opga_script_host_tests: all checks passed\n");
    return 0;
}
