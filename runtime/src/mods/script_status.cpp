// opga.status for scripts (runtime/include/mods/script_api.h; docs/mod-system-phase9.md step 7): the statuses of a
// fighter through the query and actions of mods/points/status.h. The hook points status.from_hit / applying / applied /
// ended / tick are bound there (mods::points::BindStatus).
//
//   opga.status.get(player, status)          { id, name, active, duration, elapsed, order } or nil (no fighter: not
//                                            in a battle; a status without a slot: vanilla:dizzy, vanilla:invincible)
//   opga.status.set(player, status[, frames]) CharaStatus::Set 800921F0 through the status wraps (refusals, the
//                                            status.applying veto, groups, the one order, ends_on, status.applied), at
//                                            once; frames default: the entry's duration (0 = no time limit). true when
//                                            the status went on; false (and a log line) when it was refused, there is
//                                            no fighter or no guest context. Needs capabilities.status
//   opga.status.clear(player, status)        CharaStatus::Clear 800921D4 through the wraps (status.ended "clear"); true
//                                            when it was on and is off. Needs capabilities.status
//
// player: 0 or 1 (player 1 or 2, as the points' `player` and CHARAPARAM +0x132). status: an id (0-0x12 vanilla, 0x20-0xFF
// added) or a string id ("vanilla:poison", "<mod>:<name>"; a bare name is of the script's mod); an unknown status is the
// caller's error. None of the three works at top level (F7: no fighter exists while loading).
#include "mods/script_api.h"

#include "mods/points/status.h"
#include "mods/registry.h"
#include "mods/status_content.h"

#include "lua.h"
#include "lualib.h"

#include <cstdio>
#include <string>

namespace mods::scripts::api {
namespace {

uint32_t StPlayer(lua_State* L, const char* api) {
    const lua_Integer player = luaL_checkinteger(L, 1);
    if (player < 0 || player > 1) luaL_error(L, "%s: player %d is not 0 or 1", api, static_cast<int>(player));
    return static_cast<uint32_t>(player);
}

const statuses::Entry& StStatus(lua_State* L, Vm& vm, int index, const char* api) {
    const statuses::Entry* entry = nullptr;
    if (lua_type(L, index) == LUA_TNUMBER) {
        const lua_Integer id = luaL_checkinteger(L, index);
        if (id >= 0 && id <= 0xFF) entry = statuses::Live().Find(registry::Kind::Status, static_cast<uint32_t>(id));
        if (entry == nullptr) luaL_error(L, "%s: %d is no status", api, static_cast<int>(id));
        return *entry;
    }
    std::string id = luaL_checkstring(L, index);
    if (id.find(':') == std::string::npos) id = vm.Mod() + ":" + id;
    entry = statuses::Live().Find(registry::Kind::Status, id);
    if (entry == nullptr) luaL_error(L, "%s: '%s' is no status", api, id.c_str());
    return *entry;
}

int StGet(lua_State* L) {
    Vm& vm = Vm::Of(L);
    Vm::RequireRunning(L, "opga.status.get");
    const uint32_t player = StPlayer(L, "opga.status.get");
    const statuses::Entry& entry = StStatus(L, vm, 2, "opga.status.get");
    const std::optional<points::status::View> view = entry.readOnly ? std::nullopt : points::status::Get(player, entry.id);
    if (!view) {
        lua_pushnil(L);
        return 1;
    }
    lua_newtable(L);
    lua_pushnumber(L, view->id);
    lua_setfield(L, -2, "id");
    lua_pushlstring(L, view->stringId.data(), view->stringId.size());
    lua_setfield(L, -2, "name");
    lua_pushboolean(L, view->active ? 1 : 0);
    lua_setfield(L, -2, "active");
    lua_pushnumber(L, view->duration);
    lua_setfield(L, -2, "duration");
    lua_pushnumber(L, view->elapsed);
    lua_setfield(L, -2, "elapsed");
    lua_pushnumber(L, view->order);
    lua_setfield(L, -2, "order");
    return 1;
}

int StSet(lua_State* L) {
    Vm& vm = Vm::Of(L);
    Vm::RequireCapability(L, Capability::Status);
    Vm::RequireRunning(L, "opga.status.set");
    const uint32_t player = StPlayer(L, "opga.status.set");
    const statuses::Entry& entry = StStatus(L, vm, 2, "opga.status.set");
    lua_Integer frames = entry.duration.value_or(0);
    if (!lua_isnoneornil(L, 3)) frames = luaL_checkinteger(L, 3);
    if (frames < -32768 || frames > 32767) luaL_error(L, "opga.status.set: frames %d is out of range", static_cast<int>(frames));
    std::string why;
    const bool done = !entry.readOnly && points::status::Set(player, entry.id, static_cast<int32_t>(frames), &why);
    if (!done) {
        std::fprintf(stderr, "[mods] status.set P%u %s from %s: %s\n", player + 1, entry.stringId.c_str(), vm.Mod().c_str(),
                     entry.readOnly ? "the state has no slot" : why.c_str());
    }
    lua_pushboolean(L, done ? 1 : 0);
    return 1;
}

int StClear(lua_State* L) {
    Vm& vm = Vm::Of(L);
    Vm::RequireCapability(L, Capability::Status);
    Vm::RequireRunning(L, "opga.status.clear");
    const uint32_t player = StPlayer(L, "opga.status.clear");
    const statuses::Entry& entry = StStatus(L, vm, 2, "opga.status.clear");
    std::string why;
    const bool done = !entry.readOnly && points::status::Clear(player, entry.id, &why);
    lua_pushboolean(L, done ? 1 : 0);
    return 1;
}

void StInstall(lua_State* L, Vm&) {
    lua_newtable(L);
    lua_pushcfunction(L, StGet, "opga.status.get");
    lua_setfield(L, -2, "get");
    lua_pushcfunction(L, StSet, "opga.status.set");
    lua_setfield(L, -2, "set");
    lua_pushcfunction(L, StClear, "opga.status.clear");
    lua_setfield(L, -2, "clear");
    lua_setfield(L, -2, "status");
}

}  // namespace

void InstallStatusApi() { Host::RegisterApi("status", StInstall); }

}  // namespace mods::scripts::api
