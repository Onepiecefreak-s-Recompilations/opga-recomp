#pragma once

// Group item of Appendix A.11: what one item does once it exists (mod system phase 9 step 12, docs/mod-system-phase9.md
// L9, step 12). The points have no adapters: the always-attached runtime wraps of mods/item_behaviour_guest.cpp fire
// them (the item plan comes after the hub freezes, as the status group of step 7), and points::BindItem (from mods::Boot)
// registers their script bindings. Provider keys are item / hazard string ids ("vanilla:meat", "item-add:tonic"; scripts
// give the whole id). `player` is 0 or 1 (fighter +8).
//
//   item.callback.init     provider (key: type)  the type's init callback (record +0x50 -> obj +0x60), (obj, desc) -> 1
//                                                to live, 0 to be destroyed ("user not initialize"); vanilla(): the
//                                                record's word (1 for a 0 word, as StageObj::Setup 800D1330 skips it)
//   item.callback.exit     provider (key: type)  obj +0x64 (record +0x54, or what the init set), (obj) -> r3
//   item.callback.update   provider (key: type)  obj +0x68, (obj) -> r3
//   item.callback.draw     provider (key: type)  obj +0x6C, (obj) -> r3
//                                                exit / update / draw take over only a word that is not 0 after the init
//   item.event             provider (key: type)  the object events 7 released, 0xB contact, 0xF picked up or thrown,
//                                                0x12 hit, 0x19 break (StageObjEvent::Dispatch 801180E0(obj, event, a, b));
//                                                vanilla(): the type's own handlers of that event, in their order
//   item.touch             provider (key: type)  touching a pick-up: CharaDamage::ApplyItemEffect 8003BD20(fighter, obj, type)
//                                                (the caller destroys the object). vanilla(): the entry's `touch` data
//                                                when it has some, else the game's case (an added type: its base's,
//                                                through the object_type remap). Writable `gauge` / `coins` are added
//                                                after the provider (AddSkillGauge 80092A2C, fighter +0x64B8)
//   item.use               provider (key: type)  the held use, action 9: phase "check" (HeldItemUseCheck 8002B3F4(fighter)
//                                                -> enter) and "main" (HeldItemUseMain 8002AFC8(fighter) every frame ->
//                                                go on); vanilla() the game's function
//   item.pickup            veto                  CharaAction::PickUpItem 8002EEA8(fighter, entry, hit): a denial returns 0
//                                                without the grab (the fighter holds nothing)
//   item.picked_up         event                 after a pick-up that succeeded
//   item.release           filter (phased)       CharaAction::ReleaseHeldItem 8002E2DC(fighter, mode): before may change
//                                                `mode` (0-6) and `speed` (a factor of every velocity vector the release
//                                                gives the objects: HitMove::SetHeldVelocity 80069F98 / SetVelocity
//                                                8006A164 inside it); the result is the function's (0 without a grab link)
//   item.damage            filter (phased)       CharaDamage::OnHitReceived 8003C3C0(fighter, hit record) for a hit of an
//                                                item attack type (3-6, 8, 0xE, 0x1C) or an item / hazard owner: before may
//                                                set `coins_max` (the coins the hit knocks out, StageObjCoin::
//                                                SpawnBurstDefault 80105174 inside it; -1 the game's); the result is the
//                                                damage the hit added to fighter +0x2028 (DamageMain 8003EA30 takes it
//                                                later), which after may change
//   item.break             filter (phased)       StageObj::Break 800CE658(obj, dir, r5, mode, kind, sub, flags): before may
//                                                set `no_contents` (flags bit 0) and `contents` (the flags of
//                                                StageObj::SpawnContents 800C5EF4 inside it: 3 object and coins, 1 object,
//                                                0; -1 the game's choice); event 0x19 is item.event's
//   item.ai                filter                AiItem::Register 8001A378(obj, entry, ai): the kind (entry +0x10) the
//                                                object's AI entry got, after the entry's `ai` data; writable `flags`
//                                                (entry +0xC)

#include "mods/hook_hub.h"

#include <cstdint>
#include <string>

namespace mods::points::item {

struct Callback {
    uint32_t callback = 0;      // item_behaviour::kCallbackInit ...
    uint32_t object = 0;
    uint32_t type = 0;
    std::string id;             // the type's string id
    uint32_t arg = 0;           // r4 (init: the desc)
};
extern ProviderPoint<std::string, Callback, uint32_t> callback_init;    // "item.callback.init"
extern ProviderPoint<std::string, Callback, uint32_t> callback_exit;    // "item.callback.exit"
extern ProviderPoint<std::string, Callback, uint32_t> callback_update;  // "item.callback.update"
extern ProviderPoint<std::string, Callback, uint32_t> callback_draw;    // "item.callback.draw"
ProviderPoint<std::string, Callback, uint32_t>& CallbackPoint(uint32_t callback);

struct Event {
    uint32_t object = 0;
    uint32_t type = 0;
    std::string id;
    uint32_t event = 0;         // 7, 0xB, 0xF, 0x12, 0x19
    uint32_t a = 0, b = 0;      // Dispatch's r5 / r6 (the handler's r4 / r5)
};
extern ProviderPoint<std::string, Event> event;  // "item.event"

struct Touch {
    int32_t player = 0;
    uint32_t fighter = 0;
    uint32_t object = 0;        // 0 for a content absorbed from a chest (TryAbsorbObject)
    uint32_t type = 0;
    std::string id;
    int32_t gauge = 0;          // writable: added after the provider
    int32_t coins = 0;          // writable: added after the provider
};
extern ProviderPoint<std::string, Touch> touch;  // "item.touch"

struct Use {
    int32_t player = 0;
    uint32_t fighter = 0;
    uint32_t object = 0;        // the held object (0 when it is gone)
    uint32_t type = 0;
    std::string id;
    std::string phase;          // "check" or "main"
};
extern ProviderPoint<std::string, Use, bool> use;  // "item.use"

struct Pickup {
    int32_t player = 0;
    uint32_t fighter = 0;
    uint32_t object = 0;
    uint32_t type = 0;
    std::string id;
};
extern VetoPoint<Pickup> pickup;        // "item.pickup"
extern EventPoint<Pickup> picked_up;    // "item.picked_up"

struct Release {
    int32_t player = 0;
    uint32_t fighter = 0;
    uint32_t object = 0;        // the held object
    uint32_t type = 0;
    std::string id;
    int32_t mode = 0;           // writable (before): 0-6
    double speed = 1.0;         // writable (before): 0-16
};
extern PhasedFilterPoint<Release, uint32_t> release;  // "item.release"

struct Damage {
    int32_t player = 0;         // the fighter hit
    uint32_t fighter = 0;
    uint32_t attackType = 0;    // attack data +0
    uint32_t owner = 0;         // the hit's owner object (0: a fighter's hit)
    uint32_t type = 0;          // its type (0: none)
    std::string id;
    int32_t coinsMax = -1;      // writable (before)
};
extern PhasedFilterPoint<Damage, int32_t> damage;  // "item.damage"

struct Break {
    uint32_t object = 0;
    uint32_t type = 0;
    std::string id;
    int32_t mode = 0, kind = 0, sub = 0;   // r6, r7, r8
    bool noContents = false;    // writable (before): flags bit 0
    int32_t contents = -1;      // writable (before): SpawnContents' flags, -1 the game's
};
extern PhasedFilterPoint<Break> breaking;  // "item.break"

struct Ai {
    uint32_t object = 0;
    uint32_t type = 0;
    std::string id;
    uint32_t flags = 0;         // writable
};
extern FilterPoint<Ai, uint32_t> ai;  // "item.ai", the kind

// Whether a point of the group has a subscriber (the wraps skip their work otherwise).
bool AnySubscribed();

}  // namespace mods::points::item

namespace mods::points {
// The script bindings of the group (mods::Boot, phase 9 step 12).
void BindItem();
}  // namespace mods::points
