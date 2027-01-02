// The script API core (runtime/include/mods/script_api.h; docs/mod-system-phase3.md step 5): opga.log, opga.api,
// opga.hook over the script bindings (mods/script_bindings.h), opga.options, opga.mem and the action queue of the frame
// point. File-local names carry an Api prefix (the runtime builds in unity groups).
#include "mods/script_api.h"

#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/options.h"
#include "mods/save_store.h"
#include "mods/points/scene.h"
#include "mods/script_bindings.h"
#include "mods/text_service.h"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread.h>
#else
#include <pthread.h>
#endif

namespace mods::scripts::api {
namespace {

namespace b = ::mods::scripts::bindings;
namespace txt = ::mods::text;

constexpr const char* kApiOwner = "runtime:scripts";
constexpr const char* kApiContextMeta = "opga.context";
constexpr const char* kApiListMeta = "opga.list";
constexpr const char* kApiPictureMeta = "opga.picture";

FiberCheck& ApiFiberCheck() {
    static FiberCheck check;
    return check;
}
FatalHandler& ApiFatalHandler() {
    static FatalHandler handler;
    return handler;
}
size_t& ApiStackReserve() {
    static size_t reserve = kStackReserve;
    return reserve;
}

[[noreturn]] void ApiFatal(const std::string& message) {
    if (ApiFatalHandler()) ApiFatalHandler()(message);
    std::fprintf(stderr, "%s\n", message.c_str());
    std::fflush(stderr);
    std::abort();
}

std::string ApiKiB(size_t bytes) { return std::to_string(bytes / 1024) + " KiB"; }

// ------------------------------------------------------------------------------------------------- values in Luau

void ApiPushValue(lua_State* L, const b::Value& value) {
    switch (value.index()) {
    case 1: lua_pushboolean(L, std::get<bool>(value)); break;
    case 2: lua_pushnumber(L, static_cast<double>(std::get<int64_t>(value))); break;
    case 3: lua_pushnumber(L, std::get<double>(value)); break;
    case 4: {
        const std::string& text = std::get<std::string>(value);
        lua_pushlstring(L, text.data(), text.size());
        break;
    }
    case 5: {
        const b::Record& record = std::get<b::Record>(value);
        lua_createtable(L, 0, static_cast<int>(record.fields.size()));
        for (const auto& [name, field] : record.fields) {
            lua_pushnumber(L, static_cast<double>(field));
            lua_setfield(L, -2, name.c_str());
        }
        lua_setreadonly(L, -1, true);
        break;
    }
    default: lua_pushnil(L); break;
    }
}

const char* ApiLuaTypeName(lua_State* L, int index) { return luaL_typename(L, index); }

std::string ApiArticle(b::ValueType type) {
    return std::string(type == b::ValueType::Integer ? "an " : "a ") + b::ValueTypeName(type);
}

// The value at `index` as `type`; false (and `why`) when it is not one.
bool ApiReadValue(lua_State* L, int index, b::ValueType type, b::Value& out, std::string& why) {
    const int t = lua_type(L, index);
    switch (type) {
    case b::ValueType::Boolean:
        if (t != LUA_TBOOLEAN) break;
        out = lua_toboolean(L, index) != 0;
        return true;
    case b::ValueType::Integer: {
        if (t != LUA_TNUMBER) break;
        const double d = lua_tonumber(L, index);
        if (d != std::floor(d) || std::fabs(d) > 9007199254740992.0) {
            why = "an integer was expected, got " + std::to_string(d);
            return false;
        }
        out = static_cast<int64_t>(d);
        return true;
    }
    case b::ValueType::Number:
        if (t != LUA_TNUMBER) break;
        out = static_cast<double>(lua_tonumber(L, index));
        return true;
    case b::ValueType::String: {
        if (t != LUA_TSTRING) break;
        size_t length = 0;
        const char* text = lua_tolstring(L, index, &length);
        out = std::string(text, length);
        return true;
    }
    case b::ValueType::Record: {
        // A table of named integers (booleans count as 0 / 1), in name order (phase 6 step 10: ai.choose_command's
        // { attack, step }; also stage.light_color's { r, g, b, a }).
        if (t != LUA_TTABLE) break;
        const int absolute = index < 0 ? lua_gettop(L) + index + 1 : index;
        b::Record record;
        lua_pushnil(L);
        while (lua_next(L, absolute) != 0) {
            if (lua_type(L, -2) != LUA_TSTRING) {
                lua_pop(L, 2);
                why = "a record has string keys only";
                return false;
            }
            const std::string name = lua_tostring(L, -2);
            int64_t field = 0;
            if (lua_type(L, -1) == LUA_TBOOLEAN) {
                field = lua_toboolean(L, -1) != 0 ? 1 : 0;
            } else {
                const double d = lua_type(L, -1) == LUA_TNUMBER ? lua_tonumber(L, -1) : 0.5;
                if (d != std::floor(d) || std::fabs(d) > 9007199254740992.0) {
                    why = "the record field '" + name + "' is a " + ApiLuaTypeName(L, -1) + " (a record holds integers)";
                    lua_pop(L, 2);
                    return false;
                }
                field = static_cast<int64_t>(d);
            }
            record.fields.emplace_back(name, field);
            lua_pop(L, 1);
        }
        std::sort(record.fields.begin(), record.fields.end());
        out = std::move(record);
        return true;
    }
    default:
        why = ApiArticle(type) + " cannot be given by a script";
        return false;
    }
    why = ApiArticle(type) + " was expected, got a " + ApiLuaTypeName(L, index);
    return false;
}

// ---------------------------------------------------------------------------------------------- the call's boxes

// A userdata a script gets for the length of one call (the context, the list, vanilla): it points at the C++ state
// while the call runs and at nothing after it, so a kept reference fails instead of reading a dead frame.
struct ApiBox {
    void* state;
};

struct ApiContextState {
    const b::Binding* binding;
    void* ctx;
    const char* what;
};

struct ApiListState {
    b::ListAccess* list;
    const char* what;
    Vm* vm;
};

struct ApiVanillaState {
    const std::function<b::Value()>* vanilla;
    const char* what;
    bool called = false;
    b::Value result;
};

// The boxes of one call: anchored in the registry while it runs, emptied and released after it.
class ApiCallBoxes {
public:
    explicit ApiCallBoxes(Vm& vm) : vm_(vm) {}
    ~ApiCallBoxes() {
        lua_State* L = vm_.State();
        for (const auto& [box, ref] : boxes_) {
            box->state = nullptr;
            if (L != nullptr) lua_unref(L, ref);
        }
    }
    // Pushes a new box with the metatable `meta` (made on first use) and keeps it.
    ApiBox* Push(lua_State* L, void* state, const char* meta, void (*makeMeta)(lua_State*)) {
        auto* box = static_cast<ApiBox*>(lua_newuserdata(L, sizeof(ApiBox)));
        box->state = state;
        if (luaL_newmetatable(L, meta)) makeMeta(L);
        lua_setmetatable(L, -2);
        boxes_.push_back({box, lua_ref(L, -1)});
        return box;
    }

private:
    Vm& vm_;
    std::vector<std::pair<ApiBox*, int>> boxes_;
};

ApiBox* ApiCheckBox(lua_State* L, int index, const char* meta) {
    return static_cast<ApiBox*>(luaL_checkudata(L, index, meta));
}

int ApiContextIndex(lua_State* L) {
    const ApiBox* box = ApiCheckBox(L, 1, kApiContextMeta);
    const char* key = luaL_checkstring(L, 2);
    const auto* state = static_cast<const ApiContextState*>(box->state);
    if (state == nullptr) luaL_error(L, "a hook context was used after its call (field '%s')", key);
    const b::Field* field = state->binding->FindField(key);
    if (field == nullptr) luaL_error(L, "%s: the context has no field '%s'", state->what, key);
    ApiPushValue(L, field->get(state->ctx));
    return 1;
}

int ApiContextNewIndex(lua_State* L) {
    const ApiBox* box = ApiCheckBox(L, 1, kApiContextMeta);
    const char* key = luaL_checkstring(L, 2);
    const auto* state = static_cast<const ApiContextState*>(box->state);
    if (state == nullptr) luaL_error(L, "a hook context was used after its call (field '%s')", key);
    const b::Field* field = state->binding->FindField(key);
    if (field == nullptr) luaL_error(L, "%s: the context has no field '%s'", state->what, key);
    if (!field->writable) luaL_error(L, "%s: the field '%s' is read-only", state->what, key);
    b::Value value;
    std::string why;
    if (!ApiReadValue(L, 3, field->type, value, why) || !field->set(state->ctx, value, &why)) {
        luaL_error(L, "%s: field '%s': %s", state->what, key, why.c_str());
    }
    return 0;
}

void ApiMakeContextMeta(lua_State* L) {
    lua_pushcfunction(L, ApiContextIndex, "context.__index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, ApiContextNewIndex, "context.__newindex");
    lua_setfield(L, -2, "__newindex");
    lua_pushstring(L, "the context of a hook");
    lua_setfield(L, -2, "__metatable");
}

ApiListState* ApiListOf(lua_State* L) {
    ApiBox* box = ApiCheckBox(L, 1, kApiListMeta);
    auto* state = static_cast<ApiListState*>(box->state);
    if (state == nullptr) luaL_error(L, "a hook list was used after its call");
    return state;
}

Anchor ApiAnchor(lua_State* L, int index) {
    if (lua_isnoneornil(L, index)) return Anchor::End();
    if (lua_type(L, index) == LUA_TSTRING) {
        const std::string where = lua_tostring(L, index);
        if (where == "start") return Anchor::Start();
        if (where == "end") return Anchor::End();
        luaL_error(L, "an anchor is \"start\", \"end\", { before = id } or { after = id }, not \"%s\"", where.c_str());
    }
    luaL_checktype(L, index, LUA_TTABLE);
    lua_getfield(L, index, "before");
    if (lua_type(L, -1) == LUA_TSTRING) {
        std::string id = lua_tostring(L, -1);
        lua_pop(L, 1);
        return Anchor::Before(std::move(id));
    }
    lua_pop(L, 1);
    lua_getfield(L, index, "after");
    if (lua_type(L, -1) == LUA_TSTRING) {
        std::string id = lua_tostring(L, -1);
        lua_pop(L, 1);
        return Anchor::After(std::move(id));
    }
    luaL_error(L, "an anchor table needs before = id or after = id");
}

int ApiListIds(lua_State* L) {
    ApiListState* state = ApiListOf(L);
    const std::vector<std::string> ids = state->list->Ids();
    lua_createtable(L, static_cast<int>(ids.size()), 0);
    for (size_t i = 0; i < ids.size(); ++i) {
        lua_pushlstring(L, ids[i].data(), ids[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}
int ApiListContains(lua_State* L) {
    lua_pushboolean(L, ApiListOf(L)->list->Contains(luaL_checkstring(L, 2)));
    return 1;
}
int ApiListRemove(lua_State* L) {
    lua_pushboolean(L, ApiListOf(L)->list->Remove(luaL_checkstring(L, 2)));
    return 1;
}
int ApiListMove(lua_State* L) {
    ApiListState* state = ApiListOf(L);
    const std::string id = luaL_checkstring(L, 2);
    lua_pushboolean(L, state->list->Move(id, ApiAnchor(L, 3)));
    return 1;
}
// --------------------------------------------------------------------------------- pictures and kept callbacks

// A text service picture (opga.text.label): a userdata holding its id, with key, index, group and text.
uint32_t* ApiTestPicture(lua_State* L, int index) {
    const int absolute = index < 0 ? lua_gettop(L) + index + 1 : index;
    void* data = lua_touserdata(L, absolute);
    if (data == nullptr || lua_getmetatable(L, absolute) == 0) return nullptr;
    luaL_getmetatable(L, kApiPictureMeta);
    const bool same = lua_rawequal(L, -1, -2) != 0;
    lua_pop(L, 2);
    return same ? static_cast<uint32_t*>(data) : nullptr;
}

int ApiPictureIndex(lua_State* L) {
    const uint32_t id = *static_cast<uint32_t*>(luaL_checkudata(L, 1, kApiPictureMeta));
    const std::string key = luaL_checkstring(L, 2);
    const std::optional<txt::Picture> picture = txt::Find(id);
    if (key == "index") lua_pushnumber(L, id);
    else if (key == "group") lua_pushnumber(L, txt::kGroup);
    else if (key == "key") lua_pushnumber(L, static_cast<double>((static_cast<uint32_t>(txt::kGroup) << 16) | id));
    else if (key == "text" && picture) lua_pushlstring(L, picture->text.data(), picture->text.size());
    else if (key == "width") {
        if (picture && picture->width > 0) lua_pushnumber(L, picture->width);
        else lua_pushnil(L);
    } else luaL_error(L, "a picture has no field '%s' (key, group, index, text, width)", key.c_str());
    return 1;
}

int ApiPictureToString(lua_State* L) {
    const uint32_t id = *static_cast<uint32_t*>(luaL_checkudata(L, 1, kApiPictureMeta));
    const std::optional<txt::Picture> picture = txt::Find(id);
    char head[48];
    std::snprintf(head, sizeof head, "picture 0x%X:0x%X ", static_cast<unsigned>(txt::kGroup), id);
    const std::string shown = head + std::string("\"") + (picture ? picture->text : std::string("?")) + "\"";
    lua_pushlstring(L, shown.data(), shown.size());
    return 1;
}

int ApiPictureEq(lua_State* L) {
    const uint32_t* a = ApiTestPicture(L, 1);
    const uint32_t* b = ApiTestPicture(L, 2);
    lua_pushboolean(L, a != nullptr && b != nullptr && *a == *b);
    return 1;
}

void ApiPushPicture(lua_State* L, uint32_t id) {
    auto* box = static_cast<uint32_t*>(lua_newuserdata(L, sizeof(uint32_t)));
    *box = id;
    if (luaL_newmetatable(L, kApiPictureMeta)) {
        lua_pushcfunction(L, ApiPictureIndex, "picture.__index");
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, ApiPictureToString, "picture.__tostring");
        lua_setfield(L, -2, "__tostring");
        lua_pushcfunction(L, ApiPictureEq, "picture.__eq");
        lua_setfield(L, -2, "__eq");
        lua_pushstring(L, "a picture of the text service");
        lua_setfield(L, -2, "__metatable");
    }
    lua_setmetatable(L, -2);
}

// The picture at `index`: a picture, or a string through opga.text.label's rules (a lang key, else the text). Raises
// the script's error when a string cannot be a label.
uint32_t ApiPictureArg(lua_State* L, int index, const char* api) {
    if (const uint32_t* picture = ApiTestPicture(L, index)) return *picture;
    if (lua_type(L, index) != LUA_TSTRING) {
        luaL_error(L, "%s: a picture (opga.text.label) or a text was expected, got a %s", api, luaL_typename(L, index));
    }
    std::string why;
    const std::optional<uint32_t> picture = txt::LabelFor(Vm::Of(L).Mod(), lua_tostring(L, index), &why);
    if (!picture) luaL_error(L, "%s: %s", api, why.c_str());
    return *picture;
}

struct ApiCallback {
    Vm* vm;
    Handler handler;
};
std::vector<ApiCallback>& ApiCallbacks() {
    static std::vector<ApiCallback> callbacks;
    return callbacks;
}

// Keeps the function at `index` for a later RunCallback; the same function of the same VM keeps its id.
int64_t ApiKeepCallback(lua_State* L, int index, Vm& vm) {
    std::vector<ApiCallback>& callbacks = ApiCallbacks();
    const int absolute = index < 0 ? lua_gettop(L) + index + 1 : index;
    for (size_t i = 0; i < callbacks.size(); ++i) {
        if (callbacks[i].vm != &vm) continue;
        lua_getref(L, callbacks[i].handler.ref);
        const bool same = lua_rawequal(L, -1, absolute) != 0;
        lua_pop(L, 1);
        if (same) return static_cast<int64_t>(i + 1);
    }
    callbacks.push_back({&vm, vm.Keep(L, absolute)});
    return static_cast<int64_t>(callbacks.size());
}

// A list entry given as a table: a record of its string keys. A function is kept (its callback id), a picture or a
// string is a picture id (opga.text.label's rules), an integer or a boolean is itself; anything else is the script's
// error.
b::Value ApiTableEntry(lua_State* L, int index, Vm& vm, const char* what) {
    const std::string api = std::string(what) + ": list:add";
    b::Record record;
    lua_pushnil(L);
    while (lua_next(L, index) != 0) {
        if (lua_type(L, -2) != LUA_TSTRING) luaL_error(L, "%s: an entry table has string keys only", api.c_str());
        const std::string key = lua_tostring(L, -2);
        int64_t value = 0;
        switch (lua_type(L, -1)) {
        case LUA_TFUNCTION: value = ApiKeepCallback(L, -1, vm); break;
        case LUA_TBOOLEAN: value = lua_toboolean(L, -1) != 0 ? 1 : 0; break;
        case LUA_TNUMBER: {
            const double d = lua_tonumber(L, -1);
            if (d != std::floor(d) || std::fabs(d) > 9007199254740992.0) {
                luaL_error(L, "%s: field '%s' must be an integer", api.c_str(), key.c_str());
            }
            value = static_cast<int64_t>(d);
            break;
        }
        case LUA_TSTRING:
        case LUA_TUSERDATA: value = ApiPictureArg(L, -1, (api + " field '" + key + "'").c_str()); break;
        default:
            luaL_error(L, "%s: field '%s' is a %s (an entry holds functions, pictures, texts, integers, booleans)",
                       api.c_str(), key.c_str(), luaL_typename(L, -1));
        }
        record.fields.emplace_back(key, value);
        lua_pop(L, 1);
    }
    std::sort(record.fields.begin(), record.fields.end());
    return record;
}

int ApiListAdd(lua_State* L) {
    ApiListState* state = ApiListOf(L);
    std::string id = luaL_checkstring(L, 2);
    const Anchor anchor = ApiAnchor(L, 4);
    b::Value entry;
    switch (lua_type(L, 3)) {
    case LUA_TBOOLEAN: entry = lua_toboolean(L, 3) != 0; break;
    case LUA_TNUMBER: entry = static_cast<double>(lua_tonumber(L, 3)); break;
    case LUA_TSTRING: entry = std::string(lua_tostring(L, 3)); break;
    case LUA_TTABLE: entry = ApiTableEntry(L, 3, *state->vm, state->what); break;
    default: break;
    }
    std::string why;
    const bool added = state->list->Add(id, entry, anchor, &why);
    if (!added) {
        std::fprintf(stderr, "[scripts] %s: %s: adding '%s' refused: %s\n", state->vm->Mod().c_str(), state->what,
                     id.c_str(), why.c_str());
    }
    lua_pushboolean(L, added);
    return 1;
}

void ApiMakeListMeta(lua_State* L) {
    lua_newtable(L);
    static const luaL_Reg kMethods[] = {{"ids", ApiListIds},   {"contains", ApiListContains}, {"remove", ApiListRemove},
                                        {"move", ApiListMove}, {"add", ApiListAdd}};
    for (const luaL_Reg& method : kMethods) {
        lua_pushcfunction(L, method.func, method.name);
        lua_setfield(L, -2, method.name);
    }
    lua_setreadonly(L, -1, true);
    lua_setfield(L, -2, "__index");
    lua_pushstring(L, "the list of a hook");
    lua_setfield(L, -2, "__metatable");
}

void ApiMakeVanillaMeta(lua_State* L) {
    lua_pushstring(L, "vanilla");
    lua_setfield(L, -2, "__metatable");
}

int ApiVanilla(lua_State* L) {
    ApiBox* box = static_cast<ApiBox*>(lua_touserdata(L, lua_upvalueindex(1)));
    auto* state = box != nullptr ? static_cast<ApiVanillaState*>(box->state) : nullptr;
    if (state == nullptr) luaL_error(L, "vanilla() was called after its provider's call returned");
    // The game's code (or the provider below) runs outside the script's budget (phase 5 step 3).
    Vm::Of(L).OutsideBudget([&] { state->result = (*state->vanilla)(); });
    state->called = true;
    ApiPushValue(L, state->result);
    return 1;
}

// --------------------------------------------------------------------------------------------- the subscriptions

// The checks before a call into the VM: stopped scripts pass through, a call off the game fiber is fatal, too little
// host stack stops the mod's scripts. `firstCall` logs the host stack of the first call.
bool ApiEnter(Vm& vm, const std::string& what, bool& firstCall) {
    if (vm.Stopped() || vm.State() == nullptr) return false;
    std::string where;
    if (ApiFiberCheck() && !ApiFiberCheck()(&where)) {
        ApiFatal("[scripts] " + vm.Mod() + ": " + what + " was called off the game fiber (" + where +
                 "); scripts run only on the game fiber (design 9.7). This is a runtime bug: a point bound for "
                 "scripts fired on another thread.");
    }
    const std::optional<size_t> headroom = StackHeadroom();
    if (!firstCall) {
        firstCall = true;
        std::fprintf(stderr, "[scripts] %s: first %s call: %s of host stack left\n", vm.Mod().c_str(), what.c_str(),
                     headroom ? ApiKiB(*headroom).c_str() : "unknown");
    }
    if (headroom && ApiStackReserve() != 0 && *headroom < ApiStackReserve()) {
        vm.Stop(what + " was called with " + ApiKiB(*headroom) + " of host stack left, under the " +
                ApiKiB(ApiStackReserve()) + " a call into Luau keeps in reserve");
        return false;
    }
    return true;
}

// scripts::bindings::RunCallback (api::Install sets it): a kept function, called without arguments.
bool ApiRunCallback(int64_t id, const std::string& what) {
    std::vector<ApiCallback>& callbacks = ApiCallbacks();
    if (id < 1 || static_cast<size_t>(id) > callbacks.size()) return false;
    ApiCallback& callback = callbacks[static_cast<size_t>(id - 1)];
    static bool firstCall = false;
    if (!ApiEnter(*callback.vm, what, firstCall)) return false;
    return callback.vm->Call(callback.handler, what) == CallResult::Ok;
}

struct ApiHandlers {
    Handler main, before, after;
};

class ApiSubscriber final : public b::Subscriber {
public:
    ApiSubscriber(Vm& vm, const b::Binding& binding, ApiHandlers handlers)
        : vm_(vm), binding_(binding), handlers_(handlers), name_(binding.name),
          beforeName_(binding.name + " (before)"), afterName_(binding.name + " (after)") {}

    void Event(void* ctx) override {
        if (!Enter(name_)) return;
        ApiCallBoxes boxes(vm_);
        ApiContextState state{&binding_, ctx, name_.c_str()};
        vm_.Call(handlers_.main, name_, [&](lua_State* L) {
            boxes.Push(L, &state, kApiContextMeta, ApiMakeContextMeta);
            return 1;
        });
    }

    b::Value Filter(void* ctx, b::Value value) override {
        if (!Enter(name_)) return value;
        ApiCallBoxes boxes(vm_);
        ApiContextState state{&binding_, ctx, name_.c_str()};
        b::Value out = value;
        vm_.Call(handlers_.main, name_, [&](lua_State* L) {
            boxes.Push(L, &state, kApiContextMeta, ApiMakeContextMeta);
            ApiPushValue(L, value);
            return 2;
        }, 1, [&](lua_State* L) { ReadResult(L, out); });
        return out;
    }

    void Before(void* ctx) override {
        if (!handlers_.before.Valid() || !Enter(beforeName_)) return;
        ApiCallBoxes boxes(vm_);
        ApiContextState state{&binding_, ctx, beforeName_.c_str()};
        vm_.Call(handlers_.before, beforeName_, [&](lua_State* L) {
            boxes.Push(L, &state, kApiContextMeta, ApiMakeContextMeta);
            return 1;
        });
    }

    void After(void* ctx, b::Value* result) override {
        if (!handlers_.after.Valid() || !Enter(afterName_)) return;
        ApiCallBoxes boxes(vm_);
        ApiContextState state{&binding_, ctx, afterName_.c_str()};
        b::Value out = result != nullptr ? *result : b::Value{};
        vm_.Call(handlers_.after, afterName_, [&](lua_State* L) {
            boxes.Push(L, &state, kApiContextMeta, ApiMakeContextMeta);
            if (result == nullptr) return 1;
            ApiPushValue(L, *result);
            return 2;
        }, result != nullptr ? 1 : 0, [&](lua_State* L) {
            if (result != nullptr) ReadResult(L, out);
        });
        if (result != nullptr && vm_.Stopped() == false) *result = out;
    }

    bool Veto(void* ctx) override {
        if (!Enter(name_)) return true;
        ApiCallBoxes boxes(vm_);
        ApiContextState state{&binding_, ctx, name_.c_str()};
        bool allowed = true;
        vm_.Call(handlers_.main, name_, [&](lua_State* L) {
            boxes.Push(L, &state, kApiContextMeta, ApiMakeContextMeta);
            return 1;
        }, 1, [&](lua_State* L) {
            if (lua_isnil(L, -1)) return;
            if (!lua_isboolean(L, -1)) {
                luaL_error(L, "%s: a veto returns true, false or nil, not a %s", name_.c_str(), luaL_typename(L, -1));
            }
            allowed = lua_toboolean(L, -1) != 0;
        });
        return allowed;
    }

    b::Value Provide(void* ctx, const std::function<b::Value()>& vanilla) override {
        if (!Enter(name_)) return vanilla();
        ApiVanillaState below{&vanilla, name_.c_str()};
        b::Value out;
        bool returned = false;
        CallResult status = CallResult::Skipped;
        {
            ApiCallBoxes boxes(vm_);
            ApiContextState state{&binding_, ctx, name_.c_str()};
            status = vm_.Call(handlers_.main, name_, [&](lua_State* L) {
                boxes.Push(L, &state, kApiContextMeta, ApiMakeContextMeta);
                boxes.Push(L, &below, "opga.vanilla", ApiMakeVanillaMeta);
                lua_pushcclosure(L, ApiVanilla, "vanilla", 1);
                return 2;
            }, 1, [&](lua_State* L) {
                if (binding_.value == b::ValueType::Nil) {
                    if (binding_.vanillaRequired && !below.called) {
                        luaL_error(L, "%s: the provider returned without calling vanilla() (the stage's own function "
                                      "must run)", name_.c_str());
                    }
                    returned = true;
                    return;
                }
                if (lua_isnil(L, -1)) {
                    if (!below.called) {
                        luaL_error(L, "%s: the provider returned nothing and did not call vanilla()", name_.c_str());
                    }
                    out = below.result;
                } else {
                    ReadResult(L, out);
                }
                returned = true;
            });
        }
        if (status == CallResult::Ok && returned) return out;
        // Pass-through (F5): the game's code (or the provider below) decides, once.
        return below.called ? below.result : vanilla();
    }

    void List(void* ctx, b::ListAccess& list) override {
        if (!Enter(name_)) return;
        ApiCallBoxes boxes(vm_);
        ApiContextState state{&binding_, ctx, name_.c_str()};
        ApiListState edit{&list, name_.c_str(), &vm_};
        vm_.Call(handlers_.main, name_, [&](lua_State* L) {
            boxes.Push(L, &state, kApiContextMeta, ApiMakeContextMeta);
            boxes.Push(L, &edit, kApiListMeta, ApiMakeListMeta);
            return 2;
        });
    }

private:
    // The checks before a call into the VM: stopped scripts pass through, a call off the game fiber is fatal, too little
    // host stack stops the mod's scripts.
    bool Enter(const std::string& what) { return ApiEnter(vm_, what, firstCall_); }

    // A filter's or a half's result: nil keeps the value; another type than the binding's is the script's error.
    void ReadResult(lua_State* L, b::Value& out) {
        if (lua_isnil(L, -1)) return;
        b::Value value;
        std::string why;
        if (binding_.fromString && lua_type(L, -1) == LUA_TSTRING && binding_.value != b::ValueType::String) {
            // A name in place of the value (stage.music: a sound cue id; phase 3 step 10).
            if (!binding_.fromString(vm_.Mod(), lua_tostring(L, -1), value, &why)) {
                luaL_error(L, "%s returned \"%s\": %s", name_.c_str(), lua_tostring(L, -1), why.c_str());
            }
        } else if (!ApiReadValue(L, -1, binding_.value, value, why)) {
            luaL_error(L, "%s returned: %s", name_.c_str(), why.c_str());
        }
        if (binding_.check && !binding_.check(value, &why)) luaL_error(L, "%s returned %s", name_.c_str(), why.c_str());
        out = std::move(value);
    }

    Vm& vm_;
    const b::Binding& binding_;
    ApiHandlers handlers_;
    std::string name_, beforeName_, afterName_;
    bool firstCall_ = false;
};

const char* ApiKindLabel(HookKind kind) {
    return kind == HookKind::PhasedFilter ? "phased filter" : HookKindName(kind);
}

const char* ApiKindApi(HookKind kind) {
    switch (kind) {
    case HookKind::Event: return "event";
    case HookKind::Filter:
    case HookKind::PhasedFilter: return "filter";
    case HookKind::Veto: return "veto";
    case HookKind::Provider: return "provide";
    case HookKind::List: return "list";
    }
    return "?";
}

// The integer option `name` of the options table at `index` (absent: `fallback`).
int32_t ApiOptionInt(lua_State* L, int index, const char* api, const char* name, int32_t fallback) {
    if (lua_isnoneornil(L, index)) return fallback;
    luaL_checktype(L, index, LUA_TTABLE);
    lua_getfield(L, index, name);
    int32_t value = fallback;
    if (!lua_isnil(L, -1)) {
        const double d = lua_tonumber(L, -1);
        if (lua_type(L, -1) != LUA_TNUMBER || d != std::floor(d) || std::fabs(d) > 2147483647.0) {
            luaL_error(L, "%s: %s must be an integer", api, name);
        }
        value = static_cast<int32_t>(d);
    }
    lua_pop(L, 1);
    return value;
}

bool ApiOptionBool(lua_State* L, int index, const char* api, const char* name) {
    if (lua_isnoneornil(L, index)) return false;
    luaL_checktype(L, index, LUA_TTABLE);
    lua_getfield(L, index, name);
    bool value = false;
    if (!lua_isnil(L, -1)) {
        if (!lua_isboolean(L, -1)) luaL_error(L, "%s: %s must be a boolean", api, name);
        value = lua_toboolean(L, -1) != 0;
    }
    lua_pop(L, 1);
    return value;
}

Handler ApiKeepFunction(lua_State* L, int index, const std::string& api, const char* what) {
    if (lua_type(L, index) != LUA_TFUNCTION) {
        luaL_error(L, "%s: the %s must be a function, not a %s", api.c_str(), what, luaL_typename(L, index));
    }
    return Vm::Of(L).Keep(L, index);
}

int ApiSubscribe(lua_State* L, HookKind kind) {
    Vm& vm = Vm::Of(L);
    const std::string api = std::string("opga.hook.") + ApiKindApi(kind);
    const std::string name = luaL_checkstring(L, 1);
    const b::Binding* binding = b::Find(name);
    if (binding == nullptr) luaL_error(L, "%s: there is no hook point '%s' for scripts", api.c_str(), name.c_str());
    const bool fits = binding->kind == kind || (kind == HookKind::Filter && binding->kind == HookKind::PhasedFilter);
    if (!fits) {
        luaL_error(L, "%s: '%s' is %s %s point; use opga.hook.%s", api.c_str(), name.c_str(),
                   binding->kind == HookKind::Event ? "an" : "a", ApiKindLabel(binding->kind), ApiKindApi(binding->kind));
    }
    if (!vm.Loading() || HookHub::Frozen()) {
        luaL_error(L, "%s: hooks are subscribed while the mod's entry chunk runs (the hub freezes after the load)",
                   api.c_str());
    }
    const OwnerId owner = HookHub::FindOwner(vm.Mod());
    if (!owner.Valid()) luaL_error(L, "%s: the mod '%s' has no hook owner", api.c_str(), vm.Mod().c_str());

    b::SubscribeRequest request;
    request.owner = owner;
    ApiHandlers handlers;
    switch (binding->kind) {
    case HookKind::Event:
    case HookKind::Veto:
    case HookKind::List: handlers.main = ApiKeepFunction(L, 2, api, "handler"); break;
    case HookKind::Filter:
        handlers.main = ApiKeepFunction(L, 2, api, "handler");
        request.priority = ApiOptionInt(L, 3, api.c_str(), "priority", 0);
        break;
    case HookKind::PhasedFilter:
        if (lua_type(L, 2) == LUA_TFUNCTION) {
            handlers.before = vm.Keep(L, 2);
        } else {
            if (lua_type(L, 2) != LUA_TTABLE) {
                luaL_error(L, "%s: '%s' is phased: give a function (its before half) or { before = f, after = g }",
                           api.c_str(), name.c_str());
            }
            lua_getfield(L, 2, "before");
            if (!lua_isnil(L, -1)) handlers.before = ApiKeepFunction(L, -1, api, "before half");
            lua_pop(L, 1);
            lua_getfield(L, 2, "after");
            if (!lua_isnil(L, -1)) handlers.after = ApiKeepFunction(L, -1, api, "after half");
            lua_pop(L, 1);
            if (!handlers.before.Valid() && !handlers.after.Valid()) {
                luaL_error(L, "%s: '%s' needs a before or an after half", api.c_str(), name.c_str());
            }
        }
        request.before = handlers.before.Valid();
        request.after = handlers.after.Valid();
        request.priority = ApiOptionInt(L, 3, api.c_str(), "priority", 0);
        break;
    case HookKind::Provider: {
        std::string why;
        if (lua_isnoneornil(L, 2) || !ApiReadValue(L, 2, binding->key, request.key, why)) {
            luaL_error(L, "%s: '%s' needs a key (%s): %s", api.c_str(), name.c_str(), b::ValueTypeName(binding->key),
                       why.empty() ? "none given" : why.c_str());
        }
        handlers.main = ApiKeepFunction(L, 3, api, "provider");
        request.override = ApiOptionBool(L, 4, api.c_str(), "override");
        break;
    }
    }
    request.subscriber = std::make_shared<ApiSubscriber>(vm, *binding, handlers);
    std::string why;
    bool subscribed = false;
    try {
        subscribed = binding->subscribe(request, &why);
    } catch (const HookError& error) {
        why = error.what();
    }
    if (!subscribed) luaL_error(L, "%s('%s'): %s", api.c_str(), name.c_str(), why.c_str());
    std::string row = name + " (" + ApiKindLabel(binding->kind);
    if (binding->kind == HookKind::Provider) row += ", key " + b::Describe(request.key) + (request.override ? ", override" : "");
    if (request.priority != 0) row += ", priority " + std::to_string(request.priority);
    vm.AddSubscription(row + ")");
    return 0;
}

int ApiHookEvent(lua_State* L) { return ApiSubscribe(L, HookKind::Event); }
int ApiHookFilter(lua_State* L) { return ApiSubscribe(L, HookKind::Filter); }
int ApiHookVeto(lua_State* L) { return ApiSubscribe(L, HookKind::Veto); }
int ApiHookProvide(lua_State* L) { return ApiSubscribe(L, HookKind::Provider); }
int ApiHookList(lua_State* L) { return ApiSubscribe(L, HookKind::List); }

// -------------------------------------------------------------------------------------------------------- opga.log

struct ApiLogWindow {
    double start = -1.0;
    int lines = 0;
    uint64_t dropped = 0;
};

std::mutex& ApiLogMutex() {
    static std::mutex mutex;
    return mutex;
}
std::map<std::string, ApiLogWindow>& ApiLogWindows() {
    static std::map<std::string, ApiLogWindow> windows;
    return windows;
}

bool ApiDebugOn() {
    static const bool on = [] {
        const char* value = std::getenv("OPGA_SCRIPTS_DEBUG");
        return value != nullptr && value[0] == '1';
    }();
    return on;
}

template <int Level>  // 0 debug, 1 info, 2 warning, 3 error
int ApiLog(lua_State* L) {
    if (Level == 0 && !ApiDebugOn()) return 0;
    Vm& vm = Vm::Of(L);
    std::string line;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        size_t length = 0;
        const char* text = luaL_tolstring(L, i, &length);
        if (i > 1) line += ' ';
        line.append(text, length);
        lua_pop(L, 1);
    }
    static const char* const kPrefix[] = {"debug: ", "", "warning: ", "error: "};
    std::lock_guard<std::mutex> lock(ApiLogMutex());
    ApiLogWindow& window = ApiLogWindows()[vm.Mod()];
    const double now = NowMs();
    if (window.start < 0.0 || now - window.start >= 1000.0) {
        if (window.dropped != 0) {
            std::fprintf(stderr, "[mod:%s] (%llu log lines dropped by the limit of %d a second)\n", vm.Mod().c_str(),
                         static_cast<unsigned long long>(window.dropped), kLogLinesPerSecond);
        }
        window = ApiLogWindow{now, 0, 0};
    }
    if (window.lines >= kLogLinesPerSecond) {
        ++window.dropped;
        return 0;
    }
    ++window.lines;
    std::fprintf(stderr, "[mod:%s] %s%s\n", vm.Mod().c_str(), kPrefix[Level], line.c_str());
    return 0;
}

// -------------------------------------------------------------------------------------------------------- opga.api

const char* const kApiServices[] = {"log", "api", "hook", "options", "actions", "actions.ping", "text", "text.get",
                                    "text.label", "sound", "sound.play", "sound.cue",
                                    "costume",   // phase 6 step 3: script_costume.cpp
                                    "status", "status.get",  // phase 9 step 7: script_status.cpp
                                    "status.effect_get",  // phase 9 step 11
                                    "item", "item.get", "item.held"};  // phase 9 step 12: script_item.cpp

int ApiHas(lua_State* L) {
    Vm& vm = Vm::Of(L);
    std::string name = luaL_checkstring(L, 1);
    if (b::Find(name) != nullptr) {
        lua_pushboolean(L, 1);
        return 1;
    }
    if (name.rfind("opga.", 0) == 0) name.erase(0, 5);
    bool has = (name == "mem" && vm.HasCapability(Capability::MemoryRaw)) ||
               (name == "save" && vm.HasCapability(Capability::Save)) ||
               ((name == "status.set" || name == "status.clear" || name == "status.effect_set" || name == "status.effect_clear") &&
                vm.HasCapability(Capability::Status)) ||
               (name == "item.release" && vm.HasCapability(Capability::Item));
    for (const char* service : kApiServices) has = has || name == service;
    lua_pushboolean(L, has);
    return 1;
}

// ---------------------------------------------------------------------------------------------------- opga.options

int ApiOptionsGet(lua_State* L) {
    Vm& vm = Vm::Of(L);
    const char* key = luaL_checkstring(L, 1);
    const std::optional<options::Value> value = options::Live().Get(vm.Mod(), key);
    if (!value) {
        lua_pushnil(L);
    } else if (const bool* flag = std::get_if<bool>(&*value)) {
        lua_pushboolean(L, *flag);
    } else if (const int64_t* number = std::get_if<int64_t>(&*value)) {
        lua_pushnumber(L, static_cast<double>(*number));
    } else {
        const std::string& text = std::get<std::string>(*value);
        lua_pushlstring(L, text.data(), text.size());
    }
    return 1;
}

// ------------------------------------------------------------------------------------------------------- opga.save

// Phase 4 step 5 (Q5, mods/save_store.h): the calling mod's values of the save, kept in the mod save store with the
// next card write. Keys: 1-64 of A-Z a-z 0-9 _ . -; values: booleans, finite numbers, strings of at most 4096 bytes.
constexpr size_t kSaveKeyLength = 64;
constexpr size_t kSaveStringLength = 4096;

std::string ApiSaveKey(lua_State* L, const char* api) {
    if (lua_type(L, 1) != LUA_TSTRING) luaL_error(L, "%s: the key must be a string", api);
    size_t length = 0;
    const char* text = lua_tolstring(L, 1, &length);
    std::string key(text, length);
    bool valid = !key.empty() && key.size() <= kSaveKeyLength;
    for (const char c : key) {
        valid = valid && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                          c == '.' || c == '-');
    }
    if (!valid) luaL_error(L, "%s: '%s' is not a save key (1-64 of A-Z a-z 0-9 _ . -)", api, key.c_str());
    return key;
}

int ApiSaveGet(lua_State* L) {
    Vm::RequireCapability(L, Capability::Save);
    const std::string key = ApiSaveKey(L, "opga.save.get");
    const std::optional<save_store::Value> value = save_store::Live().Get(Vm::Of(L).Mod(), key);
    if (!value) lua_pushnil(L);
    else if (const bool* flag = std::get_if<bool>(&*value)) lua_pushboolean(L, *flag);
    else if (const double* number = std::get_if<double>(&*value)) lua_pushnumber(L, *number);
    else {
        const std::string& text = std::get<std::string>(*value);
        lua_pushlstring(L, text.data(), text.size());
    }
    return 1;
}

int ApiSaveSet(lua_State* L) {
    Vm::RequireCapability(L, Capability::Save);
    const std::string key = ApiSaveKey(L, "opga.save.set");
    std::optional<save_store::Value> value;
    switch (lua_type(L, 2)) {
    case LUA_TNIL: case LUA_TNONE: break;
    case LUA_TBOOLEAN: value = lua_toboolean(L, 2) != 0; break;
    case LUA_TNUMBER: {
        const double number = lua_tonumber(L, 2);
        if (!std::isfinite(number)) luaL_error(L, "opga.save.set: %s is not a finite number", key.c_str());
        value = number;
        break;
    }
    case LUA_TSTRING: {
        size_t length = 0;
        const char* text = lua_tolstring(L, 2, &length);
        if (length > kSaveStringLength) luaL_error(L, "opga.save.set: the string of %s is longer than 4096 bytes", key.c_str());
        value = std::string(text, length);
        break;
    }
    default: luaL_error(L, "opga.save.set: %s must be a boolean, number, string or nil", key.c_str());
    }
    save_store::Live().Set(Vm::Of(L).Mod(), key, std::move(value));
    return 0;
}

int ApiSaveKeys(lua_State* L) {
    Vm::RequireCapability(L, Capability::Save);
    const std::vector<std::string> keys = save_store::Live().Keys(Vm::Of(L).Mod());
    lua_createtable(L, static_cast<int>(keys.size()), 0);
    for (size_t i = 0; i < keys.size(); ++i) {
        lua_pushlstring(L, keys[i].data(), keys[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

// -------------------------------------------------------------------------------------------------------- opga.mem

uint32_t ApiAddress(lua_State* L, const char* api) {
    if (lua_type(L, 1) != LUA_TNUMBER) luaL_error(L, "%s: the address must be a number", api);
    const double d = lua_tonumber(L, 1);
    if (d != std::floor(d) || d < 0.0 || d > 4294967295.0) luaL_error(L, "%s: %g is not a 32-bit address", api, d);
    return static_cast<uint32_t>(d);
}

template <int Bytes, bool Write>
int ApiMem(lua_State* L) {
    static const std::string api = std::string("opga.mem.") + (Write ? "write" : "read") + std::to_string(Bytes * 8);
    Vm::RequireCapability(L, Capability::MemoryRaw);
    Vm::RequireRunning(L, api.c_str());
    const uint32_t address = ApiAddress(L, api.c_str());
    if (!Memory::Contains(address, Bytes)) {
        luaL_error(L, "%s: 0x%08X+%d is not mapped guest memory", api.c_str(), address, Bytes);
    }
    if constexpr (Write) {
        if (lua_type(L, 2) != LUA_TNUMBER) luaL_error(L, "%s: the value must be a number", api.c_str());
        const double d = lua_tonumber(L, 2);
        const double low = -std::ldexp(1.0, Bytes * 8 - 1), high = std::ldexp(1.0, Bytes * 8) - 1.0;
        if (d != std::floor(d) || d < low || d > high) {
            luaL_error(L, "%s: %g does not fit %d bits", api.c_str(), d, Bytes * 8);
        }
        const uint64_t bits = static_cast<uint64_t>(static_cast<int64_t>(d));
        if constexpr (Bytes == 1) Memory::Write8(address, static_cast<uint8_t>(bits));
        else if constexpr (Bytes == 2) Memory::Write16(address, static_cast<uint16_t>(bits));
        else Memory::Write32(address, static_cast<uint32_t>(bits));
        return 0;
    } else {
        uint32_t value = 0;
        if constexpr (Bytes == 1) value = Memory::Read8(address);
        else if constexpr (Bytes == 2) value = Memory::Read16(address);
        else value = Memory::Read32(address);
        lua_pushnumber(L, static_cast<double>(value));
        return 1;
    }
}

// ------------------------------------------------------------------------------------------------- the action queue

struct ApiAction {
    Vm* vm;
    std::string name;
    std::function<bool(std::string*)> run;
    uint64_t queuedFrame;
};

std::mutex& ApiActionMutex() {
    static std::mutex mutex;
    return mutex;
}
std::vector<ApiAction>& ApiActions() {
    static std::vector<ApiAction> actions;
    return actions;
}
bool& ApiArmed() {
    static bool armed = false;
    return armed;
}

int ApiActionsPing(lua_State* L) {
    Vm& vm = Vm::Of(L);
    std::string tag = luaL_optstring(L, 1, "");
    const uint64_t queued = points::scene::FrameCount();
    QueueAction(vm, "ping", [&vm, tag, queued](std::string*) {
        std::fprintf(stderr, "[mod:%s] action ping '%s' queued in frame %llu, ran in frame %llu\n", vm.Mod().c_str(),
                     tag.c_str(), static_cast<unsigned long long>(queued),
                     static_cast<unsigned long long>(points::scene::FrameCount()));
        return true;
    });
    lua_pushboolean(L, 1);
    return 1;
}

// -------------------------------------------------------------------------------------------------------- opga.text

int ApiTextGet(lua_State* L) {
    Vm& vm = Vm::Of(L);
    const std::optional<std::string> value = txt::Get(vm.Mod(), luaL_checkstring(L, 1));
    if (value) lua_pushlstring(L, value->data(), value->size());
    else lua_pushnil(L);
    return 1;
}

int ApiTextLabel(lua_State* L) {
    if (ApiTestPicture(L, 1) != nullptr) {
        lua_pushvalue(L, 1);
        return 1;
    }
    luaL_checkstring(L, 1);
    ApiPushPicture(L, ApiPictureArg(L, 1, "opga.text.label"));
    return 1;
}

// ------------------------------------------------------------------------------------------------------ installers

void ApiSetFunctions(lua_State* L, const char* table, std::initializer_list<luaL_Reg> functions) {
    lua_newtable(L);
    for (const luaL_Reg& function : functions) {
        const std::string debugName = std::string("opga.") + table + "." + function.name;
        lua_pushcfunction(L, function.func, debugName.c_str());
        lua_setfield(L, -2, function.name);
    }
}

void ApiInstallLog(lua_State* L, Vm&) {
    ApiSetFunctions(L, "log", {{"debug", ApiLog<0>}, {"info", ApiLog<1>}, {"warn", ApiLog<2>}, {"error", ApiLog<3>}});
    lua_setfield(L, -2, "log");
}

void ApiInstallApi(lua_State* L, Vm&) {
    ApiSetFunctions(L, "api", {{"has", ApiHas}});
    const std::string version = std::to_string(kApiMajor) + "." + std::to_string(b::kApiMinor);
    lua_pushstring(L, version.c_str());
    lua_setfield(L, -2, "version");
    lua_pushnumber(L, kApiMajor);
    lua_setfield(L, -2, "major");
    lua_pushnumber(L, b::kApiMinor);
    lua_setfield(L, -2, "minor");
    lua_setfield(L, -2, "api");
}

void ApiInstallHook(lua_State* L, Vm&) {
    ApiSetFunctions(L, "hook", {{"event", ApiHookEvent}, {"filter", ApiHookFilter}, {"veto", ApiHookVeto},
                                {"provide", ApiHookProvide}, {"list", ApiHookList}});
    lua_setfield(L, -2, "hook");
}

void ApiInstallOptions(lua_State* L, Vm&) {
    ApiSetFunctions(L, "options", {{"get", ApiOptionsGet}});
    lua_setfield(L, -2, "options");
}

void ApiInstallMem(lua_State* L, Vm&) {
    ApiSetFunctions(L, "mem", {{"read8", ApiMem<1, false>}, {"read16", ApiMem<2, false>}, {"read32", ApiMem<4, false>},
                               {"write8", ApiMem<1, true>}, {"write16", ApiMem<2, true>}, {"write32", ApiMem<4, true>}});
    lua_setfield(L, -2, "mem");
}

void ApiInstallSave(lua_State* L, Vm&) {
    ApiSetFunctions(L, "save", {{"get", ApiSaveGet}, {"set", ApiSaveSet}, {"keys", ApiSaveKeys}});
    lua_setfield(L, -2, "save");
}

void ApiInstallText(lua_State* L, Vm&) {
    ApiSetFunctions(L, "text", {{"get", ApiTextGet}, {"label", ApiTextLabel}});
    lua_pushstring(L, txt::Language());
    lua_setfield(L, -2, "language");
    lua_setfield(L, -2, "text");
}

void ApiInstallActions(lua_State* L, Vm&) {
    ApiSetFunctions(L, "actions", {{"ping", ApiActionsPing}});
    lua_setfield(L, -2, "actions");
}

}  // namespace

// ------------------------------------------------------------------------------------------------------ the header

void Install() {
    Host::RegisterApi("log", ApiInstallLog);
    Host::RegisterApi("api", ApiInstallApi);
    Host::RegisterApi("hook", ApiInstallHook);
    Host::RegisterApi("options", ApiInstallOptions);
    Host::RegisterApi("mem", ApiInstallMem);
    Host::RegisterApi("save", ApiInstallSave);
    Host::RegisterApi("actions", ApiInstallActions);
    Host::RegisterApi("text", ApiInstallText);
    InstallSoundApi();
    b::SetCallbackRunner(&ApiRunCallback);
}

void SetFiberCheck(FiberCheck check) { ApiFiberCheck() = std::move(check); }
void SetFatalHandler(FatalHandler handler) { ApiFatalHandler() = std::move(handler); }

std::optional<size_t> StackHeadroom() {
    volatile char here = 0;
    const uintptr_t sp = reinterpret_cast<uintptr_t>(&here);
#if defined(_WIN32)
    // The reservation the stack pointer lies in starts at the stack's lowest address (the thread's stack, or a fiber's:
    // each CreateFiber stack is its own reservation).
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(const_cast<char*>(&here), &info, sizeof info) == 0 || info.AllocationBase == nullptr) {
        return std::nullopt;
    }
    const uintptr_t low = reinterpret_cast<uintptr_t>(info.AllocationBase);
    if (sp > low) return static_cast<size_t>(sp - low);
    return std::nullopt;
#elif defined(__APPLE__)
    const uintptr_t top = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(pthread_self()));
    const uintptr_t low = top - pthread_get_stacksize_np(pthread_self());
    if (sp > low && sp <= top) return static_cast<size_t>(sp - low);
    return std::nullopt;
#else
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) != 0) return std::nullopt;
    void* address = nullptr;
    size_t size = 0;
    const int ok = pthread_attr_getstack(&attr, &address, &size);
    pthread_attr_destroy(&attr);
    if (ok != 0) return std::nullopt;
    const uintptr_t low = reinterpret_cast<uintptr_t>(address);
    if (sp > low && sp <= low + size) return static_cast<size_t>(sp - low);
    return std::nullopt;
#endif
}

void QueueAction(Vm& vm, std::string name, std::function<bool(std::string* why)> run) {
    std::lock_guard<std::mutex> lock(ApiActionMutex());
    ApiActions().push_back({&vm, std::move(name), std::move(run), points::scene::FrameCount()});
}

size_t QueuedActions() {
    std::lock_guard<std::mutex> lock(ApiActionMutex());
    return ApiActions().size();
}

void RunActions() {
    std::vector<ApiAction> due;
    {
        std::lock_guard<std::mutex> lock(ApiActionMutex());
        due.swap(ApiActions());
    }
    for (ApiAction& action : due) {
        if (action.vm->Stopped()) continue;  // a stopped mod's actions are dropped (F5)
        std::string why;
        bool ran = false;
        try {
            ran = action.run(&why);
        } catch (const std::exception& error) {
            why = error.what();
        }
        if (!ran) {
            std::fprintf(stderr, "[scripts] %s: action %s refused: %s\n", action.vm->Mod().c_str(), action.name.c_str(),
                         why.empty() ? "the game's state refused it" : why.c_str());
        }
    }
}

void Arm(Host& host) {
    bool running = false;
    for (Vm* vm : host.All()) running = running || !vm->Stopped();
    if (!running || ApiArmed()) return;
    ApiArmed() = true;
    OwnerId owner = HookHub::FindOwner(kApiOwner);
    if (!owner.Valid()) owner = HookHub::RegisterOwner(kApiOwner, Tier::Runtime);
    points::scene::frame.Subscribe(owner, [&host](points::scene::Frame& frame) {
        host.BeginFrame();
        if (frame.number == 1) {
            const std::optional<size_t> headroom = StackHeadroom();
            std::string where = "game fiber";
            const bool onFiber = !ApiFiberCheck() || ApiFiberCheck()(&where);
            std::fprintf(stderr, "[scripts] first frame point: %s, %s of host stack left (a call keeps %s in reserve)\n",
                         onFiber ? "on the game fiber" : where.c_str(),
                         headroom ? ApiKiB(*headroom).c_str() : "unknown", ApiKiB(ApiStackReserve()).c_str());
        }
        RunActions();
    });
}

void detail::ResetApiForTesting() {
    {
        std::lock_guard<std::mutex> lock(ApiActionMutex());
        ApiActions().clear();
    }
    {
        std::lock_guard<std::mutex> lock(ApiLogMutex());
        ApiLogWindows().clear();
    }
    ApiCallbacks().clear();
    ApiFiberCheck() = nullptr;
    ApiFatalHandler() = nullptr;
    ApiArmed() = false;
    ApiStackReserve() = kStackReserve;
}

void detail::SetStackReserveForTesting(size_t bytes) { ApiStackReserve() = bytes; }

}  // namespace mods::scripts::api
