// The item.find_hit_type provider on StageObjType::FindInfo 801248EC (mods/item_types.h; docs/mod-system-phase9.md L7,
// RQ1, step 6): internal, runtime tier ("runtime:item-types"), attached at boot; it answers the appended types of
// item_types::Live() from their rows in the relocated item.hit_types copy and runs the base body for every other type
// (and for every type when no mod adds one).
//
// Game facts (Ghidra opga, read-only, 2027-01-01): FindInfo(r3 = type, r4 = n) returns the row in r3; its callers are
// StageObj::CreateHit 800CAF7C (800CB18C) and StageObj::SetHitType 800CAA98, which store it at obj +0x198.
#include "mods/item_types.h"

#include "mods/hook_hub.h"
#include "mods/sites.h"

OPGA_SITE(game_StageObjType__FindInfo)  // 801248EC

namespace mods::item_types {

namespace {

void FindInfoEntry(CpuContext* cpu) {
    const uint32_t type = cpu->gpr[3];
    if (type >= 0x1300u && type <= 0x1FFFu) {
        if (const std::optional<uint32_t> row = FindRow(Live(), type, cpu->gpr[4])) {
            cpu->gpr[3] = *row;
            return;
        }
    }
    HookHub::Next(site::game_StageObjType__FindInfo)(cpu);
}

}  // namespace

void Attach() {
    HookHub::AttachRuntime(site::game_StageObjType__FindInfo, &FindInfoEntry, "runtime:item-types item.find_hit_type");
}

}  // namespace mods::item_types
