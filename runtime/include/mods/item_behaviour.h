#pragma once

// Item behaviour (mod system phase 9 step 12, docs/mod-system-phase9.md L9, step 12; design A.11): what one item does
// once it exists. The hook points are mods/points/item.h; this module holds the plan the wraps read (pure, unit-tested
// in opga_registry_tests) and the guest side (mods/item_behaviour_guest.cpp: the always-attached runtime wraps, the
// callback and event thunks, the data defaults).
//
// Data first (L9): an item or hazard entry (vanilla, edited or added) with content
//   touch = { heal, gauge, item_effect, status, support, coins }   replaces its (base's) case of ApplyItemEffect 8003BD20
//   ai = { kind, flags }                                            sets the AI entry AiItem::Register 8001A378 made
// and the points serve what data cannot say. A type without data and without a subscriber runs the game's code as it
// is (each wrap is the base body then), so no vanilla behaviour changes while no mod names it.
//
// Keys. Every provider key is an entry's string id ("vanilla:meat", "item-add:tonic"); types without an entry (0x1025,
// 0x1027, 0x1028, 0x102B, the stage types) have no key and always run the game's code.
//
// Callbacks and events (L9, RQ3, RQ12a). An object copies its type record (+8 .. +0xD0) to obj +0x18, so record +0x50 /
// +0x54 / +0x58 / +0x5C become obj +0x60 init / +0x64 exit / +0x68 update / +0x6C draw. StageObj::Setup 800D1330 calls
// init(obj, desc) only when the word is not 0 and destroys the object on a 0 return; an init may set the other three
// words itself (SetExitCallback / SetUpdateCallback) and registers its event handlers with StageObjEvent::AddHandler
// 80117E20 (obj, event, handler): a node of the shared 128-node pool linked at the tail of obj +0x33C (node +8 event, +0xC
// one-shot, +0x10 handler); StageObjEvent::Dispatch 801180E0 (obj, event, a, b) calls every matching node in order with
// (obj, a, b) and ignores the result. So for a type with an item.callback.* or item.event provider the runtime writes an
// init thunk into its row of the relocated item.type_records copy (vanilla rows 0-116 and the appended rows alike; a
// stage file's own record of the type, which LoadStageTable puts first, is not changed). The thunk runs
// item.callback.init (vanilla(): the record's init word, or 1 when it was 0, as Setup skips a 0 word), and when the
// object lived:
//   - for item.callback.exit / update / draw: the object's word (+0x64 / +0x68 / +0x6C, as the record or the init left
//     it) is kept per object and replaced by that callback's thunk, whose vanilla() calls the kept word (a 0 word is not
//     taken: nothing would call it);
//   - for item.event: the non-one-shot handlers of the events 7, 0xB, 0xF, 0x12 and 0x19 are removed
//     (StageObjEvent::RemoveHandler 80117EDC) and kept per object, and one event thunk per event is added in their place
//     (a thunk for an event the type has no handler of is added too); the provider's vanilla() calls the kept handlers
//     in their order with (obj, a, b).
// UpdateMain 80118654 walks the list itself for some events (0x16, 0x17 ...); none of the five item events is among
// them (inferred from the event numbers it tests). The game's own edits of a taken event follow the logical list "kept
// handlers (where the thunk stands), then the nodes behind it": StageObjEvent::RemoveHandler 80117EDC of a kept handler
// drops it from the kept list (UpdateTurretCannon 80110648 removes a spawned bomb's OnContact 801009AC), SetHandler
// 80117F7C(obj, event, handler, nth) with nth inside the kept list edits it and past it goes to the game as nth - kept
// + 1 (ThrowVictim 800B5050 sets the thrown object's 0xF handler 0 to 800B5084; UpdateTornado 800B3988 / 800B39A0 also
// calls it);
// both are runtime wraps (P211 fix).

#include "mods/item_content.h"
#include "mods/status_content.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

struct CpuContext;

namespace mods::item_behaviour {

inline constexpr uint32_t kCallbackInit = 0, kCallbackExit = 1, kCallbackUpdate = 2, kCallbackDraw = 3;
inline constexpr uint32_t kCallbacks = 4;
inline constexpr uint32_t kRecordCallbacks = 0x50;   // record +0x50 init, +0x54 exit, +0x58 update, +0x5C draw
inline constexpr uint32_t kObjectCallbacks = 0x60;   // obj +0x60 .. +0x6C
inline constexpr std::array<uint32_t, 5> kEvents = {0x7, 0xB, 0xF, 0x12, 0x19};
const char* CallbackName(uint32_t callback);   // "init", "exit", "update", "draw"

// What touching an item of the type does instead of its (base's) case, from `touch` (mods/item_content.h).
struct TouchData {
    std::optional<double> heal;             // a fraction of max HP: AddHp 80093318(cp, (int)(heal x max HP), 0, 0)
    int32_t gauge = 0;                      // AddSkillGauge 80092A2C(cp, gauge)
    int32_t coins = 0;                      // fighter +0x64B8 += coins
    std::optional<uint32_t> itemEffect;     // SetStatusDefaultDuration 80092824 (vanilla slots) / SetStatusForDuration 8009276C
    int32_t itemEffectFrames = 0;           //   (extended slots: their duration, through step 5's wraps when merged)
    std::optional<uint32_t> status;         // CharaStatus::Set 800921F0(cp, status, frames)
    int32_t statusFrames = 0;               //   the status's duration (0: none given, 300)
    bool support = false;                   // the Den Den Mushi case: ApplyItemEffect's base body with type 0x1023
};

struct AiData {
    std::optional<uint32_t> kind;           // AI entry +0x10
    uint32_t flags = 0;                     // AI entry +0xC |= flags
};

struct TypeInfo {
    uint32_t id = 0;
    std::string stringId;
    bool added = false;
    uint32_t base = 0;                      // the vanilla base of an added type; the id for a vanilla one
    std::optional<TouchData> touch;
    std::optional<AiData> ai;
};

struct Plan {
    std::map<uint32_t, TypeInfo> types;     // every item and hazard entry (vanilla and added) by id
    const TypeInfo* Find(uint32_t id) const;
    const TypeInfo* Find(const std::string& stringId) const;
    bool HasData() const;                   // any touch or ai data
};

// The plan of the live item and hazard plans (statuses: the durations touch.status / item_effect take).
Plan BuildPlan(const items::Plan& items, const statuses::Plan& statuses);
Plan& Live();

// (int)(fraction x maxHp), as ApplyItemEffect's meat case (fctiwz of 0.05 x max HP).
int32_t HealAmount(int32_t maxHp, double fraction);
// "heal 0.2 (520), status 0x20 300 frames" (logs).
std::string Describe(const TouchData& touch, int32_t maxHp);

// One type row of the copy a provider takes, as Install writes it (mods/item_behaviour_guest.cpp; the report line).
struct Installed {
    uint32_t type = 0;
    std::string stringId;
    uint32_t record = 0;                    // the row in item.type_records
    uint32_t words[kCallbacks] = {};        // the record's words before
    bool callbacks[kCallbacks] = {};        // item.callback.<name> provided
    bool events = false;                    // item.event provided
};

// ---- guest (mods/item_behaviour_guest.cpp) ----

// Attaches the runtime wraps (before the Hook Hub freezes, mods::Boot): ApplyItemEffect, AiItem::Register,
// HeldItemUseCheck / Main, PickUpItem, ReleaseHeldItem (with HitMove::SetHeldVelocity / SetVelocity inside it),
// OnHitReceived (with StageObjCoin::SpawnBurstDefault inside it), StageObj::Break (with StageObj::SpawnContents inside
// it). Each is the base body while nothing asks for more.
void Attach();
// Writes the init thunk into the copy row of every type a callback or event provider holds (mods::FillTableCopies, after
// the appended records); returns the rows taken and logs "[mods] item behaviour: ...".
std::vector<Installed> Install();

// The item probe's observer of ApplyItemEffect (mods/item_probe.cpp; the wrap is this module's): called with the call's
// context before anything runs.
using TouchObserver = void (*)(const CpuContext& cpu);
void SetTouchObserver(TouchObserver observer);

// Phase 9 step 15 (mods/item_appear.h, item.contents): called at the start of this module's StageObj::SpawnContents
// 800C5EF4 wrap, before the base reads the queued contents; it may rewrite the ring slot.
using ContentsHook = void (*)(CpuContext* cpu);
void SetContentsHook(ContentsHook hook);

}  // namespace mods::item_behaviour
