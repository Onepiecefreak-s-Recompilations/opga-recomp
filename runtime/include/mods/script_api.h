#pragma once

// The script API core (docs/mod-system-design.md 10.3, 10.4, 15; docs/mod-system-phase3.md F5-F8, F10 and step 5): the
// `opga` modules every VM of the script host (mods/script_host.h) gets, registered with Host::RegisterApi by Install.
//
//   opga.log.info / warn / error / debug(...)   "[mod:<id>] ...", "[mod:<id>] warning: ...", "... error: ...";
//                                               debug lines only with OPGA_SCRIPTS_DEBUG=1. At most kLogLinesPerSecond
//                                               lines a second per mod; the rest of that second is dropped and counted
//                                               ("[mod:<id>] (N log lines dropped by the limit of 60 a second)").
//   opga.api.has(name)                          true for a point bound for scripts (mods/script_bindings.h) and for the
//                                               services "opga.log", "opga.api", "opga.hook", "opga.options",
//                                               "opga.actions", "opga.actions.ping", "opga.text", "opga.text.get",
//                                               "opga.text.label", "opga.sound", "opga.sound.play", "opga.sound.cue"
//                                               ("opga." may be left out);
//                                               "opga.mem" only with capabilities.memory_raw, "opga.save" only with
//                                               capabilities.save (phase 4 step 5); false otherwise (input_host,
//                                               settings_write, card_errors come later: F8)
//   opga.api.version, .major, .minor            "1.0", 1, 0
//   opga.hook.event(point, fn)                  the subscriptions (design 9.3; the kinds in script_bindings.h); only
//   opga.hook.filter(point, fn | {before, after}, {priority = n})   while the entry chunk runs (F7: the hub
//   opga.hook.veto(point, fn)                   freezes after the load); a point that is not bound, of another kind,
//   opga.hook.provide(point, key, fn, {override = true})   or a bad option is the script's error
//   opga.hook.list(point, fn)
//   opga.options.get(key)                       mods::options::Live().Get(<this mod>, key): bool -> boolean, int ->
//                                               number, choice and string -> string, an unknown key -> nil (F10; also
//                                               at top level: Boot loads the options before the scripts)
//   opga.mem.read8/16/32(address)               raw guest memory (unstable, design 15): needs capabilities.memory_raw,
//   opga.mem.write8/16/32(address, value)       not while loading (F7); an address range that is not mapped guest
//                                               memory (MEM1, mod RAM, their aliases, the locked cache) is an error;
//                                               reads are unsigned, writes take -2^(n-1) .. 2^n - 1
//   opga.save.get(key)                          phase 4 step 5 (Q5; mods/save_store.h): the calling mod's value of the
//   opga.save.set(key, value)                   save (boolean, number or string; nil when it has none); set stores it
//   opga.save.keys()                            (nil removes it) and the next successful card write keeps it in
//                                               USA/ModSaves/Card A/<file>/<mod>.toml [save]; a card load replaces the
//                                               values with the loaded save's. Needs capabilities.save. Keys: 1-64 of
//                                               A-Z a-z 0-9 _ . -; strings up to 4096 bytes; a finite number
//   opga.text.get(key)                          the mod's string of `key` (lang/<language>.toml, then lang/en.toml;
//                                               mods/text_service.h); nil when neither has it
//   opga.text.label(text_or_key)                a picture handle (userdata: .key = group << 16 | index, .group 0xB,
//                                               .index 0x110.., .text, .width once drawn; tostring "picture 0xB:0x110
//                                               \"Mod item\""; equal handles compare ==): a key of the mod's lang files
//                                               gives its string, anything else is the text. A letter the game's menu
//                                               font lacks is the caller's error naming it ("... has no 'T' (in ...)").
//                                               Also at top level: the picture is drawn when it is first needed
//   opga.text.language                          "en"
//   list:add(id, { label = ..., on_select = fn })  a table entry (phase 3 step 9): string keys; a function is kept
//                                               (scripts::bindings callback id), a picture or a text is a picture id,
//                                               integers and booleans are themselves; the binding's adder gets the
//                                               record (only menu.pause takes one)
//   opga.actions.ping(tag)                      the action queue's probe (design 10.4): queued, it runs at the next
//                                               frame point and logs "[mod:<id>] action ping '<tag>' queued in frame
//                                               M, ran in frame N"; returns true
//   opga.sound.play(cue)                        (phase 3 step 10, script_sound.cpp; mods/sound_service.h) plays a cue
//                                               ("<id>" the mod's own, "<mod>:<id>", "vanilla:<bgm name>"): queued
//                                               to the next frame point, where music goes to LsStream::Play(id, 2, -1)
//                                               80232FC0 and clips and game sounds to Sound::Play 80231A20. Returns a
//                                               handle (userdata: .cue, .state "queued" until the frame point, then
//                                               "playing", "busy" (no free slot: logged "[mods] sound <cue> ...: busy:
//                                               ...") or "failed" (no stream: the archive was not composed), .playing,
//                                               .slot (the LsStream slot 0-5, nil for a MusyX sound), .why; tostring
//                                               "sound <cue> (playing, slot 2)"). An unknown cue is the caller's error;
//                                               not while loading (F7). A play logs "[mods] sound <cue> (stream 0x...)
//                                               from <mod>: playing, slot n"
//   opga.sound.cue(cue)                         { id, kind, source, stream (once composed) | game_sound, archive,
//                                               index } or nil; also at top level (no stream yet: the DVD layer
//                                               composes the archives when the game starts)
//   stage.music and the other integer results that take a cue (Binding::fromString): a filter may return a cue id
//                                               string; stage.music takes a music cue with an oga_bgm.afs stream
//
// Calls into a VM (bindings, F5, design 9.7):
//   - the context is a proxy: a field of the binding reads its value; a write to a writable field is checked against
//     its type and stored in the C++ context; a write to a read-only or unknown field, or a use after the call, is the
//     script's error;
//   - every call is checked to be on the game fiber (SetFiberCheck; the runtime's check is the default guest thread on
//     the host thread that booted the mods). A call off it is a fatal report (SetFatalHandler): it is a runtime bug,
//     not the script's;
//   - every call first checks the host stack: Luau nests up to LUAI_MAXCCALLS (200) C calls per VM, and a handler can
//     run guest code (vanilla()) that calls another hook, so a call with less than kStackReserve bytes of host stack
//     left stops the mod's scripts instead of risking an overflow. Where the stack bounds are unknown (a libco fiber
//     off Windows) only Luau's own limit applies;
//   - a stopped VM (an error, a budget stop) passes through as script_bindings.h's Subscriber says.
//
// The frame point (points/scene.h `frame`): when any VM runs, Arm subscribes the runtime owner "runtime:scripts" to it.
// That subscriber (runtime tier, so before every script) calls Host::BeginFrame (the per-frame budget, F4) and runs the
// actions queued since the last frame point, in the order they were queued; a stopped mod's actions are dropped.

#include "mods/script_host.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace mods::scripts::api {

inline constexpr int kApiMajor = 1;
inline constexpr int kLogLinesPerSecond = 60;
// The host stack a call into a VM must have left (see above; measured by opga_script_api_tests).
inline constexpr size_t kStackReserve = 256 * 1024;

// Registers the API modules with Host::RegisterApi (replacing the step-4 stub of opga.mem). Before Host::Load; again
// is harmless.
void Install();
// opga.sound (script_sound.cpp), registered by Install.
void InstallSoundApi();
// opga.costume (script_costume.cpp; phase 6 step 3), registered by mods::Boot after Install (it reads the costume
// registry, mods/costumes.h, which the script API's own tests do not link).
void InstallCostumeApi();
// opga.status (script_status.cpp; phase 9 step 7), registered by mods::Boot after Install (it reads the status plan,
// mods/status_content.h, and the status points, mods/points/status.h): get(player, status), set(player, status[,
// frames]) and clear(player, status); set and clear need capabilities.status. opga.api.has: "status", "status.get";
// "status.set" / "status.clear" only with the capability.
void InstallStatusApi();
// opga.item (script_item.cpp; phase 9 step 12), registered by mods::Boot after Install (it reads the item plan,
// mods/item_behaviour.h): get(object), held(player), release(player, mode); release needs capabilities.item.
// opga.api.has: "item", "item.get", "item.held"; "item.release" only with the capability.
void InstallItemApi();

// After Host::Load, before HookHub::Freeze: subscribes "runtime:scripts" to `frame` when a VM of `host` runs.
void Arm(Host& host);

// True on the game fiber; `where` describes the caller otherwise. Unset: every call passes.
using FiberCheck = std::function<bool(std::string* where)>;
void SetFiberCheck(FiberCheck check);
// A broken runtime rule (a call off the game fiber). Unset: stderr and std::abort.
using FatalHandler = std::function<void(const std::string& message)>;
void SetFatalHandler(FatalHandler handler);

// The host stack left below the caller, when the platform tells the current stack's bounds.
std::optional<size_t> StackHeadroom();

// Queues an action of `vm` to the next frame point; `run` returns false with `why` when the game's state refuses it.
void QueueAction(Vm& vm, std::string name, std::function<bool(std::string* why)> run);
// Runs the queued actions (the frame subscriber; tests).
void RunActions();
size_t QueuedActions();

namespace detail {
// Tests only: forget the queue, the log limits, the fiber check and the fatal handler, the armed state.
void ResetApiForTesting();
// Tests only: the stack check's reserve (0: off).
void SetStackReserveForTesting(size_t bytes);
}  // namespace detail

}  // namespace mods::scripts::api
