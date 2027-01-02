#pragma once

// The phase 9 actions of OPGA_TEST_FORCE (tests only; docs/test-entry.md, docs/mod-system-phase9.md step 1, L12):
// statuses, hit types, item effects, item spawns, pick-ups and releases forced in a running round through the game's own
// calls. mods/test_entry.cpp parses OPGA_TEST_FORCE and hands each action it does not know here; its battle.tick handler
// runs Tick once per tick from the fight anchor, before the knock-outs of the same tick.
//
//   status:<id>:p<n>[:<frames>]        CharaStatus::Set 800921F0(cp, id, frames), frames default 300; ids above 0x12 are
//                                      refused with a line (Set takes 0x13, which writes over the order bytes +0x104),
//                                      except an added status (0x20-0xFF) of the side block (phase 9 step 4,
//                                      mods/status_side.h), which goes through the side block's Set wrap
//   hit:<hit type>:p<n>                CharaDamage::ApplyStatusEffect 8003B178(fighter, hit type): the path of an
//                                      attack's word 2, with the stat scaling (GetDamageStatFactor(player, 6))
//   item_effect:<slot>:p<n>[:<frames>] CharaParam::SetStatusForDuration 8009276C(cp, slot, frames); without frames
//                                      SetStatusDefaultDuration 80092824(cp, slot) (900 frames)
//   item:<type>[:p<n>[:<dx>]]          the StageItemDrop::SpawnItem 800BCD80 sequence (StageObjDesc::Clear 8010F318, SetType
//                                      8010F148(desc, type, -1, -1, -1), SetPosition 8010EE34(desc, &pos),
//                                      GetRotationForWrite 8010ED34 (yaw 0), StageObj::Create 800D1F70(desc)) at fighter
//                                      n's body position (Chara +0x200 -> Hit +0x178 / +0x17C / +0x180; player 1 by
//                                      default) plus dx along x (default 0); the object is kept for pickup / release.
//                                      A type whose record flags (+0x14) have 0x200000 is refused with a line:
//                                      StageObj::Create would keep the stack desc at obj +0x4D4 (800D29CC)
//   pickup:p<n>                        CharaAction::PickUpItem 8002EEA8(fighter, *(obj +0x194) +0x2E8, *(obj +0x194)
//                                      +0x10) with the last forced object (the arguments of OnEffectCommand's call at
//                                      80029148: the object's hit-container entry and its Hit)
//   release:p<n>:<mode>                CharaAction::ReleaseHeldItem 8002E2DC(fighter, mode), modes 0-6
//   support:p<n>                       phase 9 step 9: CharaScene::SpawnSupportActor 80041A3C(fighter, 0) and
//                                      UpdateSupportCameraMode 800419D8(fighter), as the Den Den Mushi calls them
//                                      (ApplyItemEffect case 0x1023, 8003C37C / 8003C384), the fighter's own support
//                                      (fighter +0x14); skipped while one is out (fighter +0x6450)
//   hp:p<n>:<amount>                   P211: CharaParam::ChangeHp 80092F88(cp, -amount, 0, 0, 0), amount 1-9999
//   seed:<n>                           P240: MSL srand 80226D4C(n) (no player): rand 80226D54's state word r13-0x7918
//   contact:p<n>                       P240: the next object a support spawns (StageObj::Create's result with an allocated
//                                      hit type carrying attack records, Support::SpawnActionObject 8011BDAC) is placed
//                                      on fighter n's body: its Hit (*(obj +0x194) +0x10) +0x178 and obj +0xE0 get the
//                                      body Hit's +0x178; its velocity stays, the game's hit test does the rest
//   handler:remove:<event>:<handler>   P211 (phase 9 step 12): StageObjEvent::RemoveHandler 80117EDC, SetHandler
//   handler:set:<event>:<handler>:<n> 80117F7C(obj, event, handler, nth) or Dispatch 801180E0(obj, event, -1, -1) on the
//   handler:dispatch:<event>           last forced object, through their wraps (the item.event thunks' kept
//                                      handlers); the line lists the event's nodes before and after ("*": one-shot)
//
// <id>, <hit type>, <slot> and <type> take a number or a string id of the registries status / item_effect / item and
// hazard (a hit type by its status's string id: the status's planned hit type, mods::statuses::Live(), or the
// vanilla entry's value hit_type), resolved when the action first acts; a string id that is no entry logs a line and
// the action never acts. Conditions as the knock-outs (frames=N, p1hits=N, p2hits=N; the value must be one whole
// number, test_entry.cpp refuses "60:120" or "60x"); each action acts once per round. Every action logs one
// "[test-entry] force: <action> ..." line.

#include "guest_abi/cpu_context.h"

#include <cstdint>
#include <string>

namespace mods::test_forces {

// One OPGA_TEST_FORCE item: true when `action` is one of the actions above (then kept, or refused with a line).
bool Parse(const std::string& action, const std::string& condition, int64_t value);
bool Any();

struct Clock {
    int64_t fightFrames = 0;
    int64_t hits[2] = {0, 0};  // damage calls with a negative amount, per player
    int32_t round = 0;          // battle parameter +0x17C
};
void Tick(const CpuContext& cpu, const Clock& clock);

}  // namespace mods::test_forces
