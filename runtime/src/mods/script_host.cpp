// The Luau script host (runtime/include/mods/script_host.h; docs/mod-system-phase3.md step 4): one sandboxed VM per
// user mod with [scripts] entry, the scripts/ snapshot and require, the budget in the interrupt callback, protected
// calls that stop a mod's scripts on its first error, and the capability checks.
#include "mods/script_host.h"

#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <utility>

namespace mods::scripts {
namespace fs = std::filesystem;

namespace {

std::vector<std::pair<std::string, Host::ApiInstaller>>& ScriptApiRegistry();

std::string ScriptFormatMs(double ms) {
    char text[32];
    std::snprintf(text, sizeof text, ms < 10.0 ? "%.1f" : "%.0f", ms);
    return text;
}

std::string ScriptFormatKiB(size_t bytes) {
    char text[32];
    std::snprintf(text, sizeof text, "%.0f KiB", static_cast<double>(bytes) / 1024.0);
    return text;
}

std::vector<std::string> ScriptSplitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::string line;
    std::istringstream stream(text);
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) lines.push_back(line);
    }
    return lines;
}

bool ScriptEndsWith(std::string_view text, std::string_view tail) {
    return text.size() >= tail.size() && text.substr(text.size() - tail.size()) == tail;
}

bool ScriptIsSourceFile(const fs::path& file) {
    std::string extension = file.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".luau" || extension == ".lua";
}

// The folder of a module path ("scripts/lib/x.luau" -> "scripts/lib").
std::string ScriptFolderOf(const std::string& module) {
    const size_t slash = module.rfind('/');
    return slash == std::string::npos ? std::string(kScriptsFolder) : module.substr(0, slash);
}

// Resolves a require name against the snapshot (F7). Sets `error` when it cannot.
std::string ScriptResolveModule(const std::map<std::string, std::string>& sources, const std::string& fromFolder,
                          const std::string& name, std::string& error) {
    const std::string quoted = "'" + name + "'";
    if (name.empty()) {
        error = "require: the module name is empty";
        return {};
    }
    if (name.find('\\') != std::string::npos || name.find(':') != std::string::npos || name.front() == '/' ||
        name.find('\0') != std::string::npos) {
        error = "require: " + quoted + " is not a path inside the mod's scripts folder (use forward slashes, no drive)";
        return {};
    }
    if (name.front() == '@') {
        error = "require: " + quoted + ": aliases are not supported; use a path inside the mod's scripts folder";
        return {};
    }
    const bool relative = name.rfind("./", 0) == 0 || name.rfind("../", 0) == 0;
    std::vector<std::string> parts;
    const std::string base = relative ? fromFolder : std::string(kScriptsFolder);
    const std::string joined = base + "/" + name;
    size_t start = 0;
    while (start <= joined.size()) {
        const size_t slash = std::min(joined.find('/', start), joined.size());
        const std::string part = joined.substr(start, slash - start);
        start = slash + 1;
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            if (parts.size() <= 1) {
                error = "require: " + quoted + " is outside the mod's scripts folder";
                return {};
            }
            parts.pop_back();
            continue;
        }
        parts.push_back(part);
    }
    if (parts.size() < 2 || parts.front() != kScriptsFolder) {
        error = "require: " + quoted + " is outside the mod's scripts folder";
        return {};
    }
    std::string path;
    for (const std::string& part : parts) path += (path.empty() ? "" : "/") + part;
    std::vector<std::string> candidates;
    if (ScriptEndsWith(path, ".luau") || ScriptEndsWith(path, ".lua")) candidates.push_back(path);
    candidates.push_back(path + ".luau");
    candidates.push_back(path + ".lua");
    candidates.push_back(path + "/init.luau");
    candidates.push_back(path + "/init.lua");
    for (const std::string& candidate : candidates) {
        if (sources.count(candidate) != 0) return candidate;
    }
    error = "require: no module " + quoted + " in the mod's scripts folder (tried " + candidates.front();
    for (size_t i = 1; i < candidates.size(); ++i) error += ", " + candidates[i];
    error += ")";
    return {};
}

// Compiles a module and pushes its function onto L (loaded with L's globals), or raises the compile error.
void ScriptLoadModule(lua_State* L, const std::string& path, const std::string& source) {
    lua_CompileOptions options = {};
    options.optimizationLevel = 1;
    options.debugLevel = 1;  // line info and function names for errors and tracebacks
    size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &options, &size);
    if (bytecode == nullptr) luaL_error(L, "%s: the Luau compiler ran out of memory", path.c_str());
    const std::string chunkname = "@" + path;
    const int status = luau_load(L, chunkname.c_str(), bytecode, size, 0);
    std::free(bytecode);
    if (status != 0) lua_error(L);  // the message ("scripts/main.luau:3: ...") is on the top
}

// The traceback handler of every protected call: the message and the frames of the Luau functions.
int ScriptTraceback(lua_State* L) {
    const char* message = lua_isstring(L, 1) ? lua_tostring(L, 1) : nullptr;
    std::string text;
    if (message == nullptr) {
        text = std::string("(an error object of type ") + luaL_typename(L, 1) + ")";
        message = text.c_str();
    }
    luaL_traceback(L, L, message, 0);
    return 1;
}

// The body of a protected call (Vm::Protected).
int ScriptRunBody(lua_State* L) {
    const auto* body = static_cast<const std::function<void(lua_State*)>*>(lua_tolightuserdata(L, 1));
    lua_settop(L, 0);
    (*body)(L);
    return 0;
}

// opga.mem (F8): raw guest memory needs memory_raw and guest memory. The reads and writes themselves come with the
// script API core (phase 3 step 5).
template <int Which>
int ScriptMemStub(lua_State* L) {
    static const char* const kNames[] = {"read8", "read16", "read32", "write8", "write16", "write32"};
    const std::string api = std::string("opga.mem.") + kNames[Which];
    Vm::RequireCapability(L, Capability::MemoryRaw);
    Vm::RequireRunning(L, api.c_str());
    luaL_error(L, "%s comes with the script API core (phase 3 step 5)", api.c_str());
}

void ScriptInstallMem(lua_State* L, Vm&) {
    lua_newtable(L);
    lua_pushcfunction(L, ScriptMemStub<0>, "opga.mem.read8");
    lua_setfield(L, -2, "read8");
    lua_pushcfunction(L, ScriptMemStub<1>, "opga.mem.read16");
    lua_setfield(L, -2, "read16");
    lua_pushcfunction(L, ScriptMemStub<2>, "opga.mem.read32");
    lua_setfield(L, -2, "read32");
    lua_pushcfunction(L, ScriptMemStub<3>, "opga.mem.write8");
    lua_setfield(L, -2, "write8");
    lua_pushcfunction(L, ScriptMemStub<4>, "opga.mem.write16");
    lua_setfield(L, -2, "write16");
    lua_pushcfunction(L, ScriptMemStub<5>, "opga.mem.write32");
    lua_setfield(L, -2, "write32");
    lua_setfield(L, -2, "mem");
}

std::vector<std::pair<std::string, Host::ApiInstaller>>& ScriptApiRegistry() {
    static std::vector<std::pair<std::string, Host::ApiInstaller>> registry{{"mem", ScriptInstallMem}};
    return registry;
}

}  // namespace

double NowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

const char* CapabilityName(Capability capability) {
    switch (capability) {
    case Capability::MemoryRaw: return "memory_raw";
    case Capability::Save: return "save";
    case Capability::InputHost: return "input_host";
    case Capability::SettingsWrite: return "settings_write";
    case Capability::CardErrors: return "card_errors";
    case Capability::Status: return "status";  // phase 9 step 7: opga.status.set / clear
    case Capability::Item: return "item";  // phase 9 step 12: opga.item.release
    }
    return "?";
}

// ---------------------------------------------------------------------------------------------------------------- Vm

Vm::Vm(Host& host, ModSpec spec) : host_(host), spec_(std::move(spec)) {}

Vm::~Vm() {
    if (state_ != nullptr) lua_close(state_);
}

bool Vm::HasCapability(Capability capability) const {
    const ManifestCapabilities& c = spec_.capabilities;
    switch (capability) {
    case Capability::MemoryRaw: return c.memoryRaw;
    case Capability::Save: return c.save;
    case Capability::InputHost: return c.inputHost;
    case Capability::SettingsWrite: return c.settingsWrite;
    case Capability::CardErrors: return c.cardErrors;
    case Capability::Status: return c.status;
    case Capability::Item: return c.item;
    }
    return false;
}

bool Vm::Stopped() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stopped_;
}

std::string Vm::StopReason() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stopReason_;
}

Vm& Vm::Of(lua_State* L) { return *static_cast<Vm*>(lua_callbacks(L)->userdata); }

void Vm::RequireCapability(lua_State* L, Capability capability) {
    if (!Of(L).HasCapability(capability)) luaL_error(L, "capability %s not declared", CapabilityName(capability));
}

void Vm::RequireRunning(lua_State* L, const char* api) {
    if (Of(L).Loading()) luaL_error(L, "%s is not available while loading", api);
}

void* Vm::Allocate(void* ud, void* ptr, size_t osize, size_t nsize) {
    Vm& vm = *static_cast<Vm*>(ud);
    const size_t old = ptr != nullptr ? osize : 0;
    if (nsize == 0) {
        std::free(ptr);
        vm.bytes_.fetch_sub(old, std::memory_order_relaxed);
        return nullptr;
    }
    void* block = std::realloc(ptr, nsize);
    if (block == nullptr) return nullptr;
    const size_t now = vm.bytes_.fetch_add(nsize, std::memory_order_relaxed) + nsize - old;
    vm.bytes_.fetch_sub(old, std::memory_order_relaxed);
    if (now > vm.peakBytes_.load(std::memory_order_relaxed)) vm.peakBytes_.store(now, std::memory_order_relaxed);
    return block;
}

// Raises `message` at the Luau function running in L (an interrupt has no C frame, so the position is level 0's).
[[noreturn]] static void ScriptRaiseHere(lua_State* L, const std::string& message) {
    lua_Debug ar = {};
    std::string where;
    if (lua_getinfo(L, 0, "sl", &ar) && ar.currentline > 0) {
        where = std::string(ar.short_src) + ":" + std::to_string(ar.currentline) + ": ";
    }
    lua_pushlstring(L, (where + message).data(), where.size() + message.size());
    lua_error(L);
}

// The budget (F4). Raises at a safepoint of the running call; once over, at every later one.
void Vm::Interrupt(lua_State* L, int gc) {
    if (gc >= 0) return;  // a GC step: no error may be raised there
    Vm* vm = static_cast<Vm*>(lua_callbacks(L)->userdata);
    if (vm == nullptr || vm->depth_ == 0) return;
    if (vm->overBudget_) ScriptRaiseHere(L, vm->budgetMessage_);
    const double elapsed = vm->host_.Now() - vm->callStartMs_;
    const Limits& limits = vm->host_.limits_;
    if (elapsed > vm->callLimitMs_) {
        vm->overBudget_ = true;
        vm->budgetMessage_ =
            vm->loading_ ? "the entry chunk ran longer than " + ScriptFormatMs(limits.loadStopMs) +
                               " ms (the load limit)"
                         : vm->callWhat_ + " ran longer than " + ScriptFormatMs(limits.callStopMs) +
                               " ms (the per-call limit)";
        ScriptRaiseHere(L, vm->budgetMessage_);
    }
    if (!vm->loading_ && vm->host_.frameLimitOn_ && vm->frameUsedMs_ + elapsed > limits.frameStopMs) {
        vm->overBudget_ = true;
        vm->budgetMessage_ = "the mod's scripts ran longer than " + ScriptFormatMs(limits.frameStopMs) +
                             " ms in one frame (the per-frame limit; " + vm->callWhat_ + " was running)";
        ScriptRaiseHere(L, vm->budgetMessage_);
    }
}

int Vm::Print(lua_State* L) {
    Vm& vm = Of(L);
    std::string line;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        size_t length = 0;
        const char* text = luaL_tolstring(L, i, &length);
        if (i > 1) line += '\t';
        line.append(text, length);
        lua_pop(L, 1);
    }
    std::fprintf(stderr, "[mod:%s] %s\n", vm.Mod().c_str(), line.c_str());
    return 0;
}

int Vm::Require(lua_State* L) {
    Vm& vm = Of(L);
    const std::string name = luaL_checkstring(L, 1);
    std::string from = kScriptsFolder;
    lua_Debug ar = {};
    if (lua_getinfo(L, 1, "s", &ar) && ar.source != nullptr && ar.source[0] == '@') from = ScriptFolderOf(ar.source + 1);
    std::string error;
    const std::string path = ScriptResolveModule(vm.sources_, from, name, error);
    if (path.empty()) luaL_error(L, "%s", error.c_str());

    lua_getfield(L, LUA_REGISTRYINDEX, "opga.modules");
    lua_getfield(L, -1, path.c_str());
    if (!lua_isnil(L, -1)) return 1;
    lua_pop(L, 1);  // the modules table stays at -1
    if (std::find(vm.loadingModules_.begin(), vm.loadingModules_.end(), path) != vm.loadingModules_.end()) {
        std::string chain;
        for (const std::string& module : vm.loadingModules_) chain += module + " -> ";
        luaL_error(L, "require: cycle %s%s", chain.c_str(), path.c_str());
    }
    // A module runs in its own sandboxed environment: a thread whose globals proxy the sealed ones; the function
    // keeps that table as its environment, so it can be called on L.
    lua_State* main = lua_mainthread(L);
    lua_State* thread = lua_newthread(main);
    lua_xmove(main, L, 1);  // anchors the thread while the module loads
    luaL_sandboxthread(thread);
    ScriptLoadModule(thread, path, vm.sources_.at(path));
    lua_xmove(thread, L, 1);
    struct Chain {
        std::vector<std::string>& list;
        ~Chain() { list.pop_back(); }
    };
    vm.loadingModules_.push_back(path);
    vm.modules_.push_back(path);
    {
        Chain chain{vm.loadingModules_};
        lua_call(L, 0, 1);
    }
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, -4, path.c_str());  // modules[path] = result (stack: modules, thread, result, result)
    return 1;
}

// Builds the sandboxed globals of a new state (run protected through lua_cpcall).
int Vm::Setup(lua_State* L) {
    Vm& vm = *static_cast<Vm*>(lua_touserdata(L, 1));
    lua_settop(L, 0);
    static const luaL_Reg kLibraries[] = {
        {"", luaopen_base},
        {LUA_COLIBNAME, luaopen_coroutine},
        {LUA_TABLIBNAME, luaopen_table},
        {LUA_STRLIBNAME, luaopen_string},
        {LUA_MATHLIBNAME, luaopen_math},
        {LUA_UTF8LIBNAME, luaopen_utf8},
        {LUA_BITLIBNAME, luaopen_bit32},
        {LUA_OSLIBNAME, luaopen_os},
        {LUA_DBLIBNAME, luaopen_debug},
    };
    for (const luaL_Reg& library : kLibraries) {
        lua_pushcfunction(L, library.func, nullptr);
        lua_pushstring(L, library.name);
        lua_call(L, 1, 0);
    }
    // os: clock only; debug: traceback only (design 16, phase 3 step 4).
    for (const auto& [library, keep] : {std::pair{"os", "clock"}, std::pair{"debug", "traceback"}}) {
        lua_getglobal(L, library);
        lua_newtable(L);
        lua_getfield(L, -2, keep);
        lua_setfield(L, -2, keep);
        lua_setglobal(L, library);
        lua_pop(L, 1);
    }
    for (const char* name : {"loadstring", "getfenv", "setfenv"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
    // print and require are the host's (they need the VM).
    lua_pushcfunction(L, &Vm::Print, "print");
    lua_setglobal(L, "print");
    lua_pushcfunction(L, &Vm::Require, "require");
    lua_setglobal(L, "require");
    lua_newtable(L);
    for (const auto& [name, install] : ScriptApiRegistry()) install(L, vm);
    // The API tables are read-only like the libraries (luaL_sandbox seals `opga` itself).
    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        if (lua_istable(L, -1)) lua_setreadonly(L, -1, true);
        lua_pop(L, 1);
    }
    lua_setglobal(L, "opga");
    luaL_sandbox(L);
    return 0;
}

bool Vm::Create(std::vector<ReportLine>& report) {
    // The scripts/ snapshot (F7: read once at load).
    const fs::path scripts = spec_.folder / kScriptsFolder;
    std::error_code ec;
    const fs::path realScripts = fs::weakly_canonical(scripts, ec);
    if (fs::is_directory(scripts, ec)) {
        for (fs::recursive_directory_iterator it(scripts, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            std::error_code fileError;
            if (!it->is_regular_file(fileError) || !ScriptIsSourceFile(it->path())) continue;
            const std::string relative =
                std::string(kScriptsFolder) + "/" + it->path().lexically_relative(scripts).generic_string();
            const fs::path real = fs::weakly_canonical(it->path(), fileError);
            const fs::path inside = real.lexically_relative(realScripts);
            if (fileError || inside.empty() || inside.begin()->string() == "..") {
                report.push_back({ReportLine::Level::Warning, spec_.id,
                                  "scripts: " + relative + " is a link outside the mod's scripts folder (skipped)"});
                continue;
            }
            std::ifstream file(it->path(), std::ios::binary);
            std::ostringstream text;
            text << file.rdbuf();
            std::string source = text.str();
            if (source.rfind("\xEF\xBB\xBF", 0) == 0) source.erase(0, 3);
            if (!file) {
                report.push_back({ReportLine::Level::Warning, spec_.id, "scripts: " + relative + " could not be read"});
                continue;
            }
            sources_[relative] = std::move(source);
        }
    }
    if (sources_.count(spec_.entry) == 0) {
        Stop("scripts.entry '" + spec_.entry + "' is not a .luau or .lua file of the mod's scripts folder");
        return false;
    }

    state_ = lua_newstate(&Vm::Allocate, this);
    if (state_ == nullptr) {
        Stop("the Luau VM could not be created");
        return false;
    }
    lua_Callbacks* callbacks = lua_callbacks(state_);
    callbacks->userdata = this;
    callbacks->interrupt = &Vm::Interrupt;
    lua_newtable(state_);
    lua_setfield(state_, LUA_REGISTRYINDEX, "opga.modules");
    if (lua_cpcall(state_, &Vm::Setup, this) != 0) {
        Stop(std::string("the Luau VM could not be set up: ") + (lua_isstring(state_, -1) ? lua_tostring(state_, -1) : "?"));
        lua_settop(state_, 0);
        return false;
    }
    lua_settop(state_, 0);
    return true;
}

void Vm::RunEntry(std::vector<ReportLine>&) {
    lua_State* thread = lua_newthread(state_);
    const int threadRef = lua_ref(state_, -1);
    lua_pop(state_, 1);
    luaL_sandboxthread(thread);
    loading_ = true;
    Protected(thread, "load", [this](lua_State* L) {
        modules_.push_back(spec_.entry);
        ScriptLoadModule(L, spec_.entry, sources_.at(spec_.entry));
        lua_call(L, 0, 0);
    });
    loading_ = false;
    lua_unref(state_, threadRef);
}

CallResult Vm::Protected(lua_State* L, std::string_view what, const std::function<void(lua_State*)>& body) {
    const int top = lua_gettop(L);
    const bool outer = depth_ == 0;
    if (outer) {
        callStartMs_ = host_.Now();
        callLimitMs_ = loading_ ? host_.limits_.loadStopMs : host_.limits_.callStopMs;
        callWhat_ = std::string(what);
        overBudget_ = false;
        budgetMessage_.clear();
        excludedMs_ = 0.0;
    }
    const double start = host_.Now();
    int status = 0;
    std::string failure;
    try {
        lua_pushcfunction(L, ScriptTraceback, "traceback");
        lua_pushcfunction(L, ScriptRunBody, "call");
        lua_pushlightuserdata(L, const_cast<std::function<void(lua_State*)>*>(&body));
        ++depth_;
        status = lua_pcall(L, 1, 0, top + 1);
        --depth_;
        if (status != 0) failure = lua_isstring(L, -1) ? lua_tostring(L, -1) : "(an error without a message)";
    } catch (const std::exception& error) {  // nothing may leave the host (F5)
        depth_ = std::max(0, depth_ - 1);
        status = LUA_ERRRUN;
        failure = std::string("the script host failed: ") + error.what();
    } catch (...) {
        depth_ = std::max(0, depth_ - 1);
        status = LUA_ERRRUN;
        failure = "the script host failed";
    }
    lua_settop(L, top);
    const double elapsed = host_.Now() - start - (outer ? excludedMs_ : 0.0);
    if (outer) {
        if (!loading_) frameUsedMs_ += elapsed;
        overBudget_ = false;
        Record(what, elapsed);
        if (loading_) loadMs_ = elapsed;
    }
    if (status == 0) return CallResult::Ok;
    std::vector<std::string> lines = ScriptSplitLines(failure);
    const std::string message = lines.empty() ? failure : lines.front();
    if (!lines.empty()) lines.erase(lines.begin());
    Stop(message, [&] {
        std::string text;
        for (const std::string& line : lines) text += line + "\n";
        return text;
    }());
    return CallResult::Failed;
}

void Vm::Record(std::string_view what, double ms) {
    bool firstSlow = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto row = std::find_if(handlers_.begin(), handlers_.end(),
                                [&](const ScriptHandlerRow& handler) { return handler.name == what; });
        if (row == handlers_.end()) {
            handlers_.push_back({std::string(what)});
            row = handlers_.end() - 1;
        }
        ++row->calls;
        row->maxMs = std::max(row->maxMs, ms);
        if (!loading_ && ms > host_.limits_.callWarnMs) {
            firstSlow = row->slowCalls == 0;
            ++row->slowCalls;
        }
    }
    if (firstSlow) {
        std::fprintf(stderr, "[scripts] %s: %.*s took %s ms (over the %s ms warning limit; later ones are counted)\n",
                     spec_.id.c_str(), static_cast<int>(what.size()), what.data(), ScriptFormatMs(ms).c_str(),
                     ScriptFormatMs(host_.limits_.callWarnMs).c_str());
    }
}

Handler Vm::Keep(lua_State* L, int index) {
    luaL_checktype(L, index, LUA_TFUNCTION);
    return Handler{lua_ref(L, index)};
}

void Vm::Release(Handler handler) {
    if (handler.Valid() && state_ != nullptr) lua_unref(state_, handler.ref);
}

CallResult Vm::Call(Handler handler, std::string_view what, const std::function<int(lua_State*)>& args, int nresults,
                    const std::function<void(lua_State*)>& results) {
    if (state_ == nullptr || !handler.Valid() || Stopped()) return CallResult::Skipped;
    return Protected(state_, what, [&](lua_State* L) {
        lua_getref(L, handler.ref);
        const int count = args ? args(L) : 0;
        lua_call(L, count, nresults);
        if (results) results(L);
    });
}

void Vm::OutsideBudget(const std::function<void()>& body) {
    // The running call's budget state, restored afterwards with its start moved by the time the body took.
    struct Saved {
        Vm* vm;
        int depth;
        double callStart, callLimit, excluded, start;
        std::string what;
        bool over;
        std::string message;
        ~Saved() {
            const double spent = vm->host_.Now() - start;
            vm->depth_ = depth;
            vm->callStartMs_ = callStart + spent;
            vm->callLimitMs_ = callLimit;
            vm->excludedMs_ = excluded + spent;
            vm->callWhat_ = std::move(what);
            vm->overBudget_ = over;
            vm->budgetMessage_ = std::move(message);
        }
    } saved{this, depth_, callStartMs_, callLimitMs_, excludedMs_, host_.Now(), callWhat_, overBudget_, budgetMessage_};
    depth_ = 0;
    body();
}

void Vm::AddSubscription(std::string point) {
    std::lock_guard<std::mutex> lock(mutex_);
    subscriptions_.push_back(std::move(point));
}

void Vm::Stop(const std::string& reason, const std::string& traceback) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopped_) return;
        stopped_ = true;
        stopReason_ = reason;
        traceback_ = ScriptSplitLines(traceback);
    }
    std::fprintf(stderr, "[scripts] %s: scripts stopped: %s\n", spec_.id.c_str(), reason.c_str());
    for (const std::string& line : ScriptSplitLines(traceback)) std::fprintf(stderr, "[scripts]     %s\n", line.c_str());
    std::fflush(stderr);
    if (host_.loaded_ && host_.stopListener_) host_.stopListener_(*this);
}

ScriptRow Vm::Row() const {
    ScriptRow row;
    row.mod = spec_.id;
    row.entry = spec_.entry;
    row.snapshotFiles = sources_.size();
    row.memoryBytes = bytes_.load(std::memory_order_relaxed);
    row.peakBytes = peakBytes_.load(std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(mutex_);
    row.modules = modules_;
    row.subscriptions = subscriptions_;
    row.stopped = stopped_;
    row.error = stopReason_;
    row.traceback = traceback_;
    row.handlers = handlers_;
    return row;
}

// -------------------------------------------------------------------------------------------------------------- Host

Host::Host(Limits limits) : limits_(limits) {}

Host::~Host() { Shutdown(); }

void Host::RegisterApi(std::string name, ApiInstaller install) {
    auto& registry = ScriptApiRegistry();
    for (auto& [existing, installer] : registry) {
        if (existing == name) {
            installer = std::move(install);
            return;
        }
    }
    registry.emplace_back(std::move(name), std::move(install));
}

void Host::Load(const std::vector<ModSpec>& mods, std::vector<ReportLine>& report) {
    loaded_ = false;
    for (const ModSpec& spec : mods) {
        vms_.push_back(std::unique_ptr<Vm>(new Vm(*this, spec)));
        Vm& vm = *vms_.back();
        const double start = Now();
        if (vm.Create(report)) vm.RunEntry(report);
        const double ms = Now() - start;
        if (vm.Stopped()) {
            report.push_back({ReportLine::Level::Error, spec.id, "scripts stopped: " + vm.StopReason()});
            continue;
        }
        const size_t modules = vm.modules_.size();
        const std::string loaded = spec.entry + " loaded (" + std::to_string(modules) + " module" +
                                   (modules == 1 ? "" : "s") + ", " + ScriptFormatKiB(vm.bytes_.load()) + ")";
        report.push_back({ReportLine::Level::Note, spec.id, "scripts: " + loaded});
        std::fprintf(stderr, "[scripts] %s: %s in %s ms\n", spec.id.c_str(), loaded.c_str(), ScriptFormatMs(ms).c_str());
    }
    loaded_ = true;
}

Vm* Host::Find(std::string_view mod) {
    for (const auto& vm : vms_) {
        if (vm->Mod() == mod) return vm.get();
    }
    return nullptr;
}

std::vector<Vm*> Host::All() {
    std::vector<Vm*> all;
    for (const auto& vm : vms_) all.push_back(vm.get());
    return all;
}

void Host::BeginFrame() {
    frameLimitOn_ = true;
    for (const auto& vm : vms_) vm->frameUsedMs_ = 0.0;
}

void Host::Shutdown() {
    for (const auto& vm : vms_) {
        if (vm->state_ != nullptr) {
            lua_close(vm->state_);
            vm->state_ = nullptr;
        }
    }
}

std::vector<ScriptRow> Host::Rows() const {
    std::vector<ScriptRow> rows;
    for (const auto& vm : vms_) rows.push_back(vm->Row());
    return rows;
}

size_t Host::StoppedCount() const {
    size_t count = 0;
    for (const auto& vm : vms_) count += vm->Stopped() ? 1 : 0;
    return count;
}

Host& Live() {
    // Never destroyed: a static destructor at exit could close a VM another thread is still calling.
    static Host* host = new Host();
    return *host;
}

}  // namespace mods::scripts
