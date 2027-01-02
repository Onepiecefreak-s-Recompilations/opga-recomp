#pragma once

// The Luau script host (docs/mod-system-design.md 10.1, 10.2, 16; docs/mod-system-phase3.md F3-F8 and step 4): one
// sandboxed Luau VM per user mod that declares [scripts] entry, created by mods::Boot before the Hook Hub freezes,
// destroyed at shutdown.
//
// A VM, as Load builds it:
//   - its own lua_State (lua_newstate with a counting allocator: the report shows each VM's bytes; there is no cap,
//     F4 and design 11);
//   - the libraries base, string, table, math, bit32, utf8 and coroutine; `os` with clock only, `debug` with traceback
//     only; no io, no loadstring / getfenv / setfenv, no bytecode loading (the host compiles every module from source
//     with luau_compile; nothing loads bytecode a mod ships). `print` writes "[mod:<id>] ..." to stderr;
//   - `require(name)` (F7): modules come only from the mod's scripts/ folder, read once when the VM is created (a
//     snapshot of every *.luau / *.lua file under it; a file whose real path is outside the folder is skipped with a
//     warning). A name with "./" or "../" is relative to the requiring module's folder, any other name to scripts/;
//     ".luau", ".lua", "/init.luau" and "/init.lua" are tried in that order. A name that leaves scripts/, an absolute
//     path, a backslash, a drive or an "@alias" is refused. Each module runs once, in its own sandboxed environment,
//     and its first result (true when it returns nothing) is cached; a require cycle is an error;
//   - the `opga` table: the API modules registered with RegisterApi (the host alone has a stub `opga.mem`, whose functions
//     check memory_raw and the load phase; mods::Boot registers the API core of step 5, mods/script_api.h);
//   - luaL_sandbox: every library table, `opga` and its sub-tables and the string metatable are read-only, and each
//     module (the entry included) gets its own global table over them (luaL_sandboxthread).
//
// Lifetime and load rules (F7): Load runs each mod's entry chunk in the order given (the load order) while
// Vm::Loading() is true; guest memory does not exist yet, so an API that reads the game raises "<api> is not available
// while loading" (RequireRunning). After the entry returns, the VM runs handlers through Call until Shutdown.
//
// Budget (F4), checked in the interrupt callback (calls and loop back-edges, no instruction count in Luau):
//   - the entry chunk at load: limits.loadStopMs (2 s);
//   - one call: limits.callStopMs (100 ms); a call over limits.callWarnMs (2 ms) is counted and the first one per
//     handler is logged (there is no developer mode yet);
//   - all calls of one frame: limits.frameStopMs (250 ms), once BeginFrame has run (step 5 calls it from the frame
//     event; until then there is no frame limit).
// Over a limit the interrupt raises "<file>:<line>: <what> ran longer than <n> ms (the ... limit)" and keeps raising
// at every later safepoint, so a pcall inside the script cannot swallow it.
//
// Errors (F5): every entry into a VM is a protected call with a traceback handler; no Luau error and no C++ exception
// leaves Call or Load. The first error or budget stop stops the VM's scripts: Call returns Skipped from then on and the
// caller passes through (a filter returns its input, a veto allows, a provider calls vanilla, a list makes no edit).
// The error goes to stderr with its traceback, to the report (a ReportLine error and the Scripts rows) and to the
// stop listener (mods::Boot rewrites the report). Other VMs are not affected.
//
// Capabilities (F8): RequireCapability raises "capability <name> not declared" when the mod's manifest does not
// declare it; the APIs check at call time, so an undeclared capability is refused when it is used.
//
// Threads: a VM is used by one thread at a time (the game fiber at run time, design 9.7); the script API checks the fiber
// before each call (mods/script_api.h). Rows() may be read from any thread.

#include "mods/loader.h"
#include "mods/manifest.h"
#include "mods/script_rows.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

namespace mods::scripts {

inline constexpr const char* kScriptsFolder = "scripts";

struct Limits {
    double callWarnMs = 2.0;
    double callStopMs = 100.0;
    double frameStopMs = 250.0;
    double loadStopMs = 2000.0;
};

double NowMs();  // the budget's clock (below)

enum class Capability { MemoryRaw, Save, InputHost, SettingsWrite, CardErrors, Status /* phase 9 step 7 */, Item /* phase 9 step 12 */ };
const char* CapabilityName(Capability capability);  // "memory_raw", "save", "input_host", ...

// What Load needs of one mod.
struct ModSpec {
    std::string id;
    std::filesystem::path folder;  // the mod's folder
    std::string entry;             // [scripts] entry, relative to the folder ("scripts/main.luau")
    ManifestCapabilities capabilities;
};

enum class CallResult {
    Ok,       // the handler ran and returned
    Skipped,  // the VM's scripts are stopped (or the handler is unknown): nothing ran, the caller passes through
    Failed,   // the handler raised or ran over its budget: the VM is stopped now, the caller passes through
};

// A kept Luau function (Vm::Keep), valid until Vm::Release or Shutdown.
struct Handler {
    int ref = 0;  // 0: none
    bool Valid() const { return ref != 0; }
};

class Host;

class Vm {
public:
    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;
    ~Vm();

    const std::string& Mod() const { return spec_.id; }
    const ModSpec& Spec() const { return spec_; }
    bool HasCapability(Capability capability) const;
    lua_State* State() const { return state_; }
    bool Loading() const { return loading_; }
    bool Stopped() const;
    std::string StopReason() const;  // the first error's message, "" while running

    // Keeps the function at `index` of `L` (a thread of this VM) for later calls.
    Handler Keep(lua_State* L, int index);
    void Release(Handler handler);

    // Calls a kept handler on the VM's main thread, protected and within the budget. `args` pushes the arguments and
    // returns their count; `results` reads the `nresults` values on the top of the stack (it may raise: a result of
    // the wrong type is the script's error). `what` names the handler in the report and in budget errors
    // ("scene.change"). Either function may be empty.
    CallResult Call(Handler handler, std::string_view what, const std::function<int(lua_State*)>& args = {},
                    int nresults = 0, const std::function<void(lua_State*)>& results = {});

    // Runs `body` outside the running call's budget (phase 5 step 3: a provider's vanilla(), the game's code, which may
    // run for long or call other scripts): its time counts neither for the per-call nor the per-frame limit nor in the
    // Calls rows, and a script called inside it is an outer call with a budget of its own.
    void OutsideBudget(const std::function<void()>& body);

    // The subscriptions the API made for this VM (step 5), shown in the report.
    void AddSubscription(std::string point);

    // Stops the VM's scripts (the first reason is kept). Called on an error; also for an API that finds the script
    // broke a rule outside a call.
    void Stop(const std::string& reason, const std::string& traceback = {});

    // The VM of a state (any thread of it).
    static Vm& Of(lua_State* L);
    // Raise a Luau error in L unless the mod declared `capability` / unless the VM has finished loading.
    static void RequireCapability(lua_State* L, Capability capability);
    static void RequireRunning(lua_State* L, const char* api);

    ScriptRow Row() const;

private:
    friend class Host;
    Vm(Host& host, ModSpec spec);

    bool Create(std::vector<ReportLine>& report);
    void RunEntry(std::vector<ReportLine>& report);
    CallResult Protected(lua_State* L, std::string_view what, const std::function<void(lua_State*)>& body);
    void Record(std::string_view what, double ms);

    static void* Allocate(void* ud, void* ptr, size_t osize, size_t nsize);
    static void Interrupt(lua_State* L, int gc);
    static int Require(lua_State* L);
    static int Print(lua_State* L);
    static int Setup(lua_State* L);

    Host& host_;
    ModSpec spec_;
    lua_State* state_ = nullptr;
    std::map<std::string, std::string> sources_;  // the scripts/ snapshot: relative path -> source
    std::vector<std::string> modules_;           // the modules loaded, in order (the entry first)
    std::vector<std::string> loadingModules_;    // the require chain being loaded
    std::atomic<size_t> bytes_{0};
    std::atomic<size_t> peakBytes_{0};
    bool loading_ = false;
    double loadMs_ = 0.0;

    // The budget of the running call (interrupt state).
    int depth_ = 0;
    double callStartMs_ = 0.0;
    double callLimitMs_ = 0.0;
    std::string callWhat_;
    bool overBudget_ = false;
    std::string budgetMessage_;
    double frameUsedMs_ = 0.0;
    double excludedMs_ = 0.0;  // OutsideBudget time inside the running outer call

    mutable std::mutex mutex_;  // what Row() and StopReason() read
    bool stopped_ = false;
    std::string stopReason_;
    std::vector<std::string> traceback_;
    std::vector<std::string> subscriptions_;
    std::vector<ScriptHandlerRow> handlers_;
};

class Host {
public:
    explicit Host(Limits limits = {});
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    const Limits& GetLimits() const { return limits_; }

    // Creates the VM of each mod and runs its entry chunk, in the order given. Report lines (errors of stopped
    // scripts, warnings of skipped files, a note per loaded VM) are appended to `report`.
    void Load(const std::vector<ModSpec>& mods, std::vector<ReportLine>& report);

    Vm* Find(std::string_view mod);
    std::vector<Vm*> All();

    // The start of a frame (step 5's frame event): resets each VM's per-frame time and turns the frame limit on.
    void BeginFrame();
    bool FrameLimitOn() const { return frameLimitOn_; }

    // The clock the budget reads (NowMs). Tests set one of their own so the limits are checked against the time the
    // test says passed, not the machine's (P199: a spin against the wall clock went over under CPU load).
    void SetClockForTesting(double (*clock)()) { clock_ = clock != nullptr ? clock : &NowMs; }
    double Now() const { return clock_(); }

    // Closes every VM.
    void Shutdown();

    // The report's Scripts rows, in load order.
    std::vector<ScriptRow> Rows() const;
    // How many VMs have stopped scripts.
    size_t StoppedCount() const;

    // Called (on the stopping thread) when a VM stops after Load returned.
    void SetStopListener(std::function<void(Vm&)> listener) { stopListener_ = std::move(listener); }

    // An API module: `install` runs for every VM with the `opga` table on the top of the stack, before the sandbox
    // seals it (step 5 registers opga.log, opga.hook, opga.api, opga.options ...). Register before Load.
    using ApiInstaller = std::function<void(lua_State* L, Vm& vm)>;
    static void RegisterApi(std::string name, ApiInstaller install);

private:
    friend class Vm;
    Limits limits_;
    std::vector<std::unique_ptr<Vm>> vms_;
    bool frameLimitOn_ = false;
    bool loaded_ = false;
    std::function<void(Vm&)> stopListener_;
    double (*clock_)() = &NowMs;
};

// The runtime's host (mods::Boot loads it, main.cpp shuts it down).
Host& Live();

// Milliseconds of a steady clock (the budget's clock).
double NowMs();

}  // namespace mods::scripts
