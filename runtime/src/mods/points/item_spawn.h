#pragma once

// Group item, spawning rows of Appendix A.11 (mod system phase 9 step 15, docs/mod-system-phase9.md L10 and step 15).
// No adapters (as the item group of step 12): the always-attached runtime wraps of mods/item_appear_guest.cpp fire them,
// and points::BindItemSpawn (from mods::Boot) registers their script bindings. `type` is a battle battle-item type id,
// `id` its string id ("vanilla:box", "item-add:crate"; empty for a type without an entry).
//
//   item.appear      list            the pairs of one appear list of one entry of the loaded stage table, after the
//                                    content's rows (L10, applied at StageTable::SetData 80129AA8 on the loader thread),
//                                    once per stage load at the first round start (SetDropLevel 800BC40C, the game fiber,
//                                    before RollContents and the first drops), entries 0-2, lists A / B / C. Entries: ids = the item's string id (a type without an entry:
//                                    "0x<type>"), entry = the weight (0-1). Adds take a string id of an item entry.
//   item.drop_level  filter          the appear entry StageItemDrop::SetDropLevel 800BC40C(work, item setting) chose
//                                    (0, or 2 in battle types 0, 10, 12, 0x12), at each round start; writable `limit`
//                                    (work +0x10: items at once) and `interval` (+0x84, seconds). The default of
//                                    content/items/appear.toml `[training] items = "entry0"` applies before it
//   item.odds_blend  filter          the blend length (work +0x90, seconds; 0 = no blend) UpdateItemOdds 800BC150 runs
//                                    with, once per round on its first call; writable `wait` (+0x88, seconds before the
//                                    blend). The game blends only in battle types 1-4 (45 s, 90 s without a time limit)
//   item.spawning    veto            a drop of the spawner: StageItemDrop::SpawnItem 800BCD80 at its StageObj::Create
//                                    800D1F70 (type and position rolled); a denial creates nothing and SpawnItem returns 0
//   item.spawned     event           after the spawner created the object
//   item.contents    filter          the contents type StageObj::SpawnContents 800C5EF4(container, ...) spawns (the queued
//                                    roll of the container's history ring; 0xFFFF none): the value written back into the
//                                    ring slot before the base (it is then also the type the next roll excludes)
//   item.can_spawn   veto            a pair of a contents roll: StageObj::PickWeightedDrop 800C6728(getPair, count,
//                                    previous, flags) (the CanSpawn switch 800C67BC and the whitelist 800C683C); a denied
//                                    pair is not rolled (its type reads as `previous` for the call, which the game
//                                    disables), and a result of a denied type becomes 0xFFFF. The spawner's own roll of
//                                    list A has no CanSpawn step (SpawnItem does not call PickWeightedDrop): item.spawning
//
// Actions (C++, and Luau opga.item.spawn / opga.item.spawn_hazard, mods/script_item.cpp):
//   item.spawn       Spawn(cpu, type, x, y, z, yaw): RQ7's sequence (StageObjDesc::Clear 8010F318, SetType 8010F148,
//                    SetPosition 8010EE34, GetRotationForWrite 8010ED34, StageObj::Create 800D1F70) -> the object or 0
//   hazard.spawn     SpawnHazard(cpu, type, x, y, z): the same path for a hazard type; the vanilla fire patch 0x1107
//                    through StageObjFirePatch::Spawn 80103724(pos) (Y = the surface height under x, z)

#include "mods/hook_hub.h"

#include <cstdint>
#include <string>

struct CpuContext;

namespace mods::points::item_spawn {

struct AppearList {
    int32_t stage = -1;          // battle parameter +0x10
    std::string stageId;         // its string id
    int32_t entry = 0;           // 0-2
    std::string list;            // "A", "B", "C"
};
extern ListPoint<AppearList, double> appear;  // "item.appear"

struct DropLevel {
    int32_t battleType = -1;     // battle parameter +4
    int32_t setting = 0;         // the Item Drop setting (r4; 0 Normal, 1 Lots, 2 Few)
    int32_t vanilla = 0;         // the entry the game chose
    int32_t limit = 0;           // writable: work +0x10
    double interval = 0.0;       // writable: work +0x84 (seconds)
};
extern FilterPoint<DropLevel, int32_t> drop_level;  // "item.drop_level", the entry 0-2

struct OddsBlend {
    int32_t battleType = -1;
    double wait = 0.0;           // writable: work +0x88 (seconds)
};
extern FilterPoint<OddsBlend, double> odds_blend;  // "item.odds_blend", the blend length (seconds)

struct Spawning {
    uint32_t type = 0;
    std::string id;
    double x = 0.0, y = 0.0, z = 0.0;
    int32_t point = -1;          // the spawn point (-1: not one of the stage's)
    int32_t pair = -1;           // SpawnItem's r5: -1 rolled, else the pair of list A
    uint32_t object = 0;         // item.spawned: the object
};
extern VetoPoint<Spawning> spawning;   // "item.spawning"
extern EventPoint<Spawning> spawned;   // "item.spawned"

struct Contents {
    uint32_t container = 0;      // the container's type (r3)
    std::string id;
    uint32_t flags = 0;          // r7: 1 object, 2 coins
};
extern FilterPoint<Contents, uint32_t> contents;  // "item.contents", the contents type (0xFFFF none)

struct CanSpawn {
    uint32_t type = 0;
    std::string id;
    uint32_t previous = 0;       // the type the roll excludes
    uint32_t flags = 0;          // 0x20: the whitelist (RollContentsForType)
    std::string list;            // "A", "B", "C" (from the getter passed), "" for another getter
};
extern VetoPoint<CanSpawn> can_spawn;  // "item.can_spawn"

// The actions. `cpu` a guest context of the game fiber (a hook's or a script's); on a stack with room below r1.
uint32_t Spawn(const CpuContext& cpu, uint32_t type, float x, float y, float z, float yaw = 0.0f, std::string* why = nullptr);
uint32_t SpawnHazard(const CpuContext& cpu, uint32_t type, float x, float y, float z, std::string* why = nullptr);

bool AnySubscribed();

}  // namespace mods::points::item_spawn

namespace mods::points {
// The script bindings of the spawning rows (mods::Boot, phase 9 step 15).
void BindItemSpawn();
}  // namespace mods::points
