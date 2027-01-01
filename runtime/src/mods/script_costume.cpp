// opga.costume for scripts (runtime/include/mods/script_api.h; docs/mod-system-phase6.md step 3): the costume registry
// (mods/costumes.h) read through its hook points (mods/points/costume.h), and costume.unlock queued to the frame point.
//
//   opga.costume.list(fighter)   the fighter's costume ids after costume.list; fighter: a character id, a string id
//                                ("vanilla:luf", "<mod>:<name>") or a bare name of the script's mod. An unknown fighter is
//                                the script's error.
//   opga.costume.get(costume)    { id, character, fighter, index, model, base, save_fallback, mod, condition } or nil;
//                                a bare name is of the script's mod
//   opga.costume.owned(costume)  costume.owned (a slot's bit through GetCostumeFlags 80193574 needs the game's record:
//                                false while none is there)
//   opga.costume.label(costume)  costume.label
//   opga.costume.unlock(costume) costume.unlock at the next frame point (logged: "[mods] costume.unlock ...")
#include "mods/script_api.h"

#include "mods/costumes.h"
#include "mods/points/costume.h"
#include "mods/registry.h"

#include "lua.h"
#include "lualib.h"

#include <string>

namespace mods::scripts::api {
namespace {

const costumes::Costume& CosCheck(lua_State* L, Vm& vm, int index, const char* api) {
    std::string id = luaL_checkstring(L, index);
    if (id.find(':') == std::string::npos) id = vm.Mod() + ":" + id;
    const costumes::Costume* costume = costumes::Live().Find(id);
    if (costume == nullptr) luaL_error(L, "%s: '%s' is no costume", api, id.c_str());
    return *costume;
}

const costumes::Costume* CosFind(lua_State* L, Vm& vm, int index) {
    std::string id = luaL_checkstring(L, index);
    if (id.find(':') == std::string::npos) id = vm.Mod() + ":" + id;
    return costumes::Live().Find(id);
}

void CosSetString(lua_State* L, const char* key, const std::string& value) {
    lua_pushlstring(L, value.data(), value.size());
    lua_setfield(L, -2, key);
}

int CosList(lua_State* L) {
    Vm& vm = Vm::Of(L);
    const costumes::Fighter* fighter = nullptr;
    if (lua_type(L, 1) == LUA_TNUMBER) {
        fighter = costumes::Live().FighterOf(static_cast<uint32_t>(luaL_checkinteger(L, 1)));
    } else {
        std::string id = luaL_checkstring(L, 1);
        if (id.find(':') == std::string::npos) id = vm.Mod() + ":" + id;
        fighter = costumes::Live().FighterOf(id);
    }
    if (fighter == nullptr) luaL_error(L, "opga.costume.list: no such fighter in the character registry");
    const std::vector<const costumes::Costume*> list = points::costume::List(fighter->id);
    lua_createtable(L, static_cast<int>(list.size()), 0);
    for (size_t i = 0; i < list.size(); ++i) {
        lua_pushlstring(L, list[i]->stringId.data(), list[i]->stringId.size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int CosGet(lua_State* L) {
    Vm& vm = Vm::Of(L);
    const costumes::Costume* c = CosFind(L, vm, 1);
    if (c == nullptr) {
        lua_pushnil(L);
        return 1;
    }
    lua_newtable(L);
    CosSetString(L, "id", c->stringId);
    CosSetString(L, "character", c->fighterId);
    lua_pushnumber(L, c->fighter);
    lua_setfield(L, -2, "fighter");
    lua_pushnumber(L, c->index);
    lua_setfield(L, -2, "index");
    lua_pushnumber(L, c->ModelNumber());
    lua_setfield(L, -2, "model");
    if (!c->base.empty()) CosSetString(L, "base", c->base);
    if (!c->saveFallback.empty()) CosSetString(L, "save_fallback", c->saveFallback);
    CosSetString(L, "mod", c->mod);
    CosSetString(L, "condition", c->vanilla || c->implicit ? std::string("record") : c->conditionText);
    return 1;
}

int CosOwned(lua_State* L) {
    Vm& vm = Vm::Of(L);
    lua_pushboolean(L, points::costume::Owned(CosCheck(L, vm, 1, "opga.costume.owned")) ? 1 : 0);
    return 1;
}

int CosLabel(lua_State* L) {
    Vm& vm = Vm::Of(L);
    const std::string label = points::costume::Label(CosCheck(L, vm, 1, "opga.costume.label"));
    lua_pushlstring(L, label.data(), label.size());
    return 1;
}

int CosUnlock(lua_State* L) {
    Vm& vm = Vm::Of(L);
    Vm::RequireRunning(L, "opga.costume.unlock");
    const costumes::Costume* costume = &CosCheck(L, vm, 1, "opga.costume.unlock");
    QueueAction(vm, "costume.unlock " + costume->stringId, [costume](std::string* why) {
        const costumes::UnlockResult result = points::costume::Unlock(*costume);
        if (!result.done && why) *why = result.why;
        return result.done;
    });
    return 0;
}

void CosInstall(lua_State* L, Vm&) {
    lua_newtable(L);
    lua_pushcfunction(L, CosList, "opga.costume.list");
    lua_setfield(L, -2, "list");
    lua_pushcfunction(L, CosGet, "opga.costume.get");
    lua_setfield(L, -2, "get");
    lua_pushcfunction(L, CosOwned, "opga.costume.owned");
    lua_setfield(L, -2, "owned");
    lua_pushcfunction(L, CosLabel, "opga.costume.label");
    lua_setfield(L, -2, "label");
    lua_pushcfunction(L, CosUnlock, "opga.costume.unlock");
    lua_setfield(L, -2, "unlock");
    lua_setfield(L, -2, "costume");
}

}  // namespace

void InstallCostumeApi() { Host::RegisterApi("costume", CosInstall); }

}  // namespace mods::scripts::api
