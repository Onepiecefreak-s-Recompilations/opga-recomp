// opga.item for scripts (runtime/include/mods/script_api.h; docs/mod-system-phase9.md step 12): one item object read from
// guest memory, the object a fighter holds, and a release. The hook points item.* are bound in mods/points/item.cpp
// (mods::points::BindItem).
//
//   opga.item.get(object)          { object, type, id, category, base, added, x, y, z } of a stage object of an item or
//                                  hazard type (obj +0x18 type, +0x1C category, +0xE0 / +0xE4 / +0xE8 position), or nil
//                                  for 0, an address that is no object of such a type, or a type without an entry (id is
//                                  the entry's string id, base the vanilla base's id)
//   opga.item.held(player)         the object the fighter holds (fighter +0x10D4 -> entry +0x60), or nil
//   opga.item.release(player, mode) CharaAction::ReleaseHeldItem 8002E2DC(fighter, mode 0-6) through its wrap (so
//                                  item.release sees it), at once on the caller's guest context; true when the game
//                                  returned 1. Needs capabilities.item
//
// player: 0 or 1 (fighter +8). None of the three works at top level (F7: no battle exists while loading).
#include "mods/script_api.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/item_behaviour.h"

#include "lua.h"
#include "lualib.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace mods::scripts::api {
namespace {

constexpr uint32_t kFighterTable = 0x803F7E18, kHeld = 0x10D4, kEntryObject = 0x60;
constexpr uint32_t kReleaseHeldItem = 0x8002E2DC;

uint32_t ItWord(uint32_t at) {
    uint32_t v = 0;
    return at != 0 && Memory::TryRead32(at, v) ? v : 0;
}

uint32_t ItFighter(lua_State* L, const char* api) {
    const lua_Integer player = luaL_checkinteger(L, 1);
    if (player < 0 || player > 1) luaL_error(L, "%s: player %d is not 0 or 1", api, static_cast<int>(player));
    return ItWord(kFighterTable + 4 * static_cast<uint32_t>(player));
}

// An object address as opga.mem takes one (script_api.cpp ApiAddress): Luau's luaL_checkinteger casts through int, which
// loses every address at or above 0x80000000.
uint32_t ItAddress(lua_State* L, int index, const char* api) {
    if (lua_type(L, index) != LUA_TNUMBER) luaL_error(L, "%s: the object must be an address (a number)", api);
    const double d = lua_tonumber(L, index);
    if (d != std::floor(d) || d < 0.0 || d > 4294967295.0) luaL_error(L, "%s: %g is not a 32-bit address", api, d);
    return static_cast<uint32_t>(d);
}

float ItFloat(uint32_t at) {
    const uint32_t bits = ItWord(at);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

int ItGet(lua_State* L) {
    Vm::RequireRunning(L, "opga.item.get");
    const uint32_t obj = ItAddress(L, 1, "opga.item.get");
    const uint32_t type = obj != 0 && Memory::Contains(obj + 0x18, 0xD4) ? ItWord(obj + 0x18) : 0;
    const item_behaviour::TypeInfo* info = type >= 0x1000u && type < 0x2000u ? item_behaviour::Live().Find(type) : nullptr;
    if (info == nullptr) {
        lua_pushnil(L);
        return 1;
    }
    lua_newtable(L);
    lua_pushnumber(L, obj);
    lua_setfield(L, -2, "object");
    lua_pushnumber(L, type);
    lua_setfield(L, -2, "type");
    lua_pushlstring(L, info->stringId.data(), info->stringId.size());
    lua_setfield(L, -2, "id");
    lua_pushnumber(L, ItWord(obj + 0x1C));
    lua_setfield(L, -2, "category");
    lua_pushnumber(L, info->base);
    lua_setfield(L, -2, "base");
    lua_pushboolean(L, info->added ? 1 : 0);
    lua_setfield(L, -2, "added");
    lua_pushnumber(L, ItFloat(obj + 0xE0));
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, ItFloat(obj + 0xE4));
    lua_setfield(L, -2, "y");
    lua_pushnumber(L, ItFloat(obj + 0xE8));
    lua_setfield(L, -2, "z");
    return 1;
}

int ItHeld(lua_State* L) {
    Vm::RequireRunning(L, "opga.item.held");
    const uint32_t fighter = ItFighter(L, "opga.item.held");
    const uint32_t entry = fighter ? ItWord(fighter + kHeld) : 0;
    const uint32_t obj = entry ? ItWord(entry + kEntryObject) : 0;
    if (obj == 0) lua_pushnil(L);
    else lua_pushnumber(L, obj);
    return 1;
}

int ItRelease(lua_State* L) {
    Vm& vm = Vm::Of(L);
    Vm::RequireCapability(L, Capability::Item);
    Vm::RequireRunning(L, "opga.item.release");
    const uint32_t fighter = ItFighter(L, "opga.item.release");
    const lua_Integer mode = luaL_checkinteger(L, 2);
    if (mode < 0 || mode > 6) luaL_error(L, "opga.item.release: mode %d is not 0-6", static_cast<int>(mode));
    CpuContext* cpu = TryGetCpuContext();
    if (fighter == 0 || cpu == nullptr) {
        std::fprintf(stderr, "[mods] item.release from %s: %s\n", vm.Mod().c_str(), fighter == 0 ? "no fighter" : "no guest context");
        lua_pushboolean(L, 0);
        return 1;
    }
    const uint32_t r = OpgaGuest::Call(*cpu, kReleaseHeldItem, {fighter, static_cast<uint32_t>(mode)});
    lua_pushboolean(L, r == 1 ? 1 : 0);
    return 1;
}

void ItInstall(lua_State* L, Vm&) {
    lua_newtable(L);
    lua_pushcfunction(L, ItGet, "opga.item.get");
    lua_setfield(L, -2, "get");
    lua_pushcfunction(L, ItHeld, "opga.item.held");
    lua_setfield(L, -2, "held");
    lua_pushcfunction(L, ItRelease, "opga.item.release");
    lua_setfield(L, -2, "release");
    lua_setfield(L, -2, "item");
}

}  // namespace

void InstallItemApi() { Host::RegisterApi("item", ItInstall); }

}  // namespace mods::scripts::api
