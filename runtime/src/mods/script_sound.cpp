// opga.sound for scripts (runtime/include/mods/script_api.h; docs/mod-system-phase3.md step 10): the sound service's
// cues (mods/sound_service.h) played through the action queue at the frame point.
#include "mods/script_api.h"

#include "mods/points/scene.h"
#include "mods/sound_service.h"

#include "lua.h"
#include "lualib.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace mods::scripts::api {
namespace {

constexpr const char* kSoundHandleMeta = "opga.sound.handle";

struct SoundHandle {
    std::string cue;
    sound::PlayResult::State state = sound::PlayResult::State::Failed;
    bool done = false;  // false while queued
    int32_t slot = -1;
    std::string why;
};

std::vector<std::shared_ptr<SoundHandle>>& Handles() {
    static std::vector<std::shared_ptr<SoundHandle>> handles;
    return handles;
}

const char* StateName(const SoundHandle& handle) {
    if (!handle.done) return "queued";
    switch (handle.state) {
    case sound::PlayResult::State::Playing: return "playing";
    case sound::PlayResult::State::Busy: return "busy";
    case sound::PlayResult::State::Failed: return "failed";
    }
    return "?";
}

SoundHandle& CheckHandle(lua_State* L, int index) {
    const uint32_t id = *static_cast<uint32_t*>(luaL_checkudata(L, index, kSoundHandleMeta));
    return *Handles().at(id);
}

int HandleIndex(lua_State* L) {
    const SoundHandle& handle = CheckHandle(L, 1);
    const std::string key = luaL_checkstring(L, 2);
    if (key == "cue") lua_pushlstring(L, handle.cue.data(), handle.cue.size());
    else if (key == "state") lua_pushstring(L, StateName(handle));
    else if (key == "playing") lua_pushboolean(L, handle.done && handle.state == sound::PlayResult::State::Playing);
    else if (key == "slot") {
        if (handle.slot >= 0) lua_pushnumber(L, handle.slot);
        else lua_pushnil(L);
    } else if (key == "why") {
        if (handle.why.empty()) lua_pushnil(L);
        else lua_pushlstring(L, handle.why.data(), handle.why.size());
    } else {
        luaL_error(L, "a sound handle has no field '%s' (cue, state, playing, slot, why)", key.c_str());
    }
    return 1;
}

int HandleToString(lua_State* L) {
    const SoundHandle& handle = CheckHandle(L, 1);
    std::string shown = "sound " + handle.cue + " (" + StateName(handle);
    if (handle.slot >= 0) shown += ", slot " + std::to_string(handle.slot);
    shown += ")";
    lua_pushlstring(L, shown.data(), shown.size());
    return 1;
}

void PushHandle(lua_State* L, uint32_t id) {
    auto* box = static_cast<uint32_t*>(lua_newuserdata(L, sizeof(uint32_t)));
    *box = id;
    if (luaL_newmetatable(L, kSoundHandleMeta)) {
        lua_pushcfunction(L, HandleIndex, "sound.handle.__index");
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, HandleToString, "sound.handle.__tostring");
        lua_setfield(L, -2, "__tostring");
        lua_pushstring(L, "a sound handle");
        lua_setfield(L, -2, "__metatable");
    }
    lua_setmetatable(L, -2);
}

const sound::Cue& CheckCue(lua_State* L, Vm& vm, int index, const char* api) {
    const char* text = luaL_checkstring(L, index);
    std::string why;
    const sound::Cue* cue = sound::Live().Find(vm.Mod(), text, &why);
    if (cue == nullptr) luaL_error(L, "%s: %s", api, why.c_str());
    return *cue;
}

// opga.sound.play(cue): queued to the next frame point; the handle tells what happened there.
int SoundPlay(lua_State* L) {
    Vm& vm = Vm::Of(L);
    Vm::RequireRunning(L, "opga.sound.play");
    const sound::Cue& cue = CheckCue(L, vm, 1, "opga.sound.play");
    auto handle = std::make_shared<SoundHandle>();
    handle->cue = cue.Id();
    const uint32_t id = static_cast<uint32_t>(Handles().size());
    Handles().push_back(handle);
    const sound::Cue* target = &cue;
    QueueAction(vm, "sound.play " + cue.Id(), [&vm, handle, target](std::string* why) {
        const sound::PlayResult result = sound::Live().Play(*target);
        handle->done = true;
        handle->state = result.state;
        handle->slot = result.slotIndex;
        handle->why = result.why;
        const uint32_t id = target->source == sound::Source::GameSound ? target->gameSound : target->stream;
        if (result.state == sound::PlayResult::State::Playing) {
            std::fprintf(stderr, "[mods] sound %s (%s 0x%04X) from %s: playing%s\n", target->Id().c_str(),
                         target->source == sound::Source::GameSound ? "game sound" : "stream", id, vm.Mod().c_str(),
                         result.slotIndex >= 0 ? (", slot " + std::to_string(result.slotIndex)).c_str() : "");
            return true;
        }
        if (result.state == sound::PlayResult::State::Busy) {
            std::fprintf(stderr, "[mods] sound %s (0x%04X) from %s: busy: %s\n", target->Id().c_str(), id,
                         vm.Mod().c_str(), result.why.c_str());
            return true;  // logged here; not a refusal of the action
        }
        if (why) *why = result.why;
        return false;
    });
    PushHandle(L, id);
    return 1;
}

// opga.sound.cue(cue): what the registry knows of a cue (nil when there is none).
int SoundCue(lua_State* L) {
    Vm& vm = Vm::Of(L);
    std::string why;
    const sound::Cue* cue = sound::Live().Find(vm.Mod(), luaL_checkstring(L, 1), &why);
    if (cue == nullptr) {
        lua_pushnil(L);
        return 1;
    }
    lua_newtable(L);
    const std::string id = cue->Id();
    lua_pushlstring(L, id.data(), id.size());
    lua_setfield(L, -2, "id");
    lua_pushstring(L, sound::KindName(cue->kind));
    lua_setfield(L, -2, "kind");
    lua_pushstring(L, sound::SourceName(cue->source));
    lua_setfield(L, -2, "source");
    if (cue->source == sound::Source::GameSound) {
        lua_pushnumber(L, cue->gameSound);
        lua_setfield(L, -2, "game_sound");
    } else if (cue->stream != 0) {
        lua_pushnumber(L, cue->stream);
        lua_setfield(L, -2, "stream");
    }
    if (!cue->archive.empty()) {
        lua_pushlstring(L, cue->archive.data(), cue->archive.size());
        lua_setfield(L, -2, "archive");
    }
    if (cue->index >= 0) {
        lua_pushnumber(L, static_cast<double>(cue->index));
        lua_setfield(L, -2, "index");
    }
    return 1;
}

void InstallSound(lua_State* L, Vm&) {
    lua_newtable(L);
    lua_pushcfunction(L, SoundPlay, "opga.sound.play");
    lua_setfield(L, -2, "play");
    lua_pushcfunction(L, SoundCue, "opga.sound.cue");
    lua_setfield(L, -2, "cue");
    lua_setfield(L, -2, "sound");
}

}  // namespace

void InstallSoundApi() { Host::RegisterApi("sound", InstallSound); }

}  // namespace mods::scripts::api
