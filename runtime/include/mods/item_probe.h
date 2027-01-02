#pragma once

// Item probe (tests only; docs/test-entry.md, docs/mod-system-phase9.md step 1):
//
//   OPGA_TEST_ITEM_PROBE=<frames>[,<frames>...]
//     At the fight anchor (the first battle.tick with the round running, as OPGA_TEST_ENTER=versus):
//       "type table <addr> count <n> (stage <n - 0x75 words>)"  the heap type table r13-0x7678 / count r13-0x7674
//                                                              that StageObjType::LoadStageTable 80126014 built;
//       "words: 80126040 <w> 80124800 <w> 801260A0 <w>"       the region words of the bound rows (LoadStageTable's
//                                                              addi count, GetTypeCount) and of the end site (the
//                                                              hit-type rows), vanilla 0x75, 0xE1, 0xE1;
//       "copy: <name> <addr> rows <n> capacity <n>"           the relocated item.type_records / item.hit_types;
//       "item type: <id> <string id> record <copy addr> in the type table <addr|missing> category <c> hit rows <n>
//        from (row <k> of item.hit_types) model key <k|the base's> slot <s> registered (model <p>)|queued for
//        release|empty"                                         phase 9 step 6: each appended type (mods/item_types.h),
//                                                              its record in the heap table, and the DataBank model slot
//                                                              its rebased +0x1C names (0x803E2F48 -> bank 0, 0x14 each).
//     At each tick, per fighter (Chara *(0x803F7E18 + 4i)):
//       "held: P1 object <obj> type <t> (entry <e>) at <n>" / "held: P1 none at <n>"  fighter +0x10D4 is the held
//                                                              object's hit-container entry (PickUpItem 8002EEA8 stores
//                                                              it at 8002EF14); the object is entry +0x60;
//       "coins: P1 <old> -> <new> at <n>"                       fighter +0x64B8 (s32).
//     At the fight anchor, after the item types (phase 9 step 15, mods/item_appear.h): "appear: table <addr> stage <id>
//       entries <n> index <i>" and "appear: entry <e> <A|B|C> <type> <weight> ..." (or "none") for entries 0-3.
//     Events of the runtime-tier wraps ("runtime:item-probe"; ApplyItemEffect through the observer of item behaviour's
//     always-attached wrap, mods/item_behaviour.h, since phase 9 step 12; StageObj::Create through the observer of item
//     spawning's always-attached wrap, mods/item_appear.h, since phase 9 step 15):
//       StageObj::Create 800D1F70(desc): "create: type <obj +0x18> category <obj +0x1C> at (x, y, z) object <obj> hit
//         row <obj +0x198>[ (row <k> of item.hit_types)] desc type <desc +0> at <n|setup>", position desc +0xA0;
//         "create: desc type <t> failed at <n>" when Create returned 0;
//       CharaDamage::ApplyItemEffect 8003BD20(fighter, object, type): "touch: P<n> type <t> object <obj> via <caller> at
//         <n>", the caller from the return address: OnHitReceived (8003C4D4), OnAttackContact (8003E14C),
//         TryAbsorbObject (8003D9C0), else the address;
//       StageObj::Destroy 800CE3B4(object) (phase 9 step 8): "destroy: type <obj +0x18> object <obj> at <n>" for an item
//         or hazard type (0x1000-0x1FFF), for example at the end of a pick-up timer.
//     Phase 9 step 12 (mods/item_behaviour_guest.cpp, with the switch): "behaviour: touch P<n> <id> <type> by <the
//     game's case|data: heal 0.2 (520), status 0x20 300 frames ...>[ (item.touch)]; extra gauge <g> coins <c>", "behaviour:
//     pickup P<n> <id> object <obj> denied (item.pickup)", "behaviour: release P<n> <id> mode <m> -> <m'> speed <s> (<k>
//     velocity vector(s) scaled) = <r>", "behaviour: damage P<n> attack type <t> owner <id> <d> -> <d'> coins_max <c>",
//     "behaviour: break <id> object <obj> mode <m> kind <k> no_contents <b> contents <c>", "behaviour: ai <id> <type>
//     object <obj> kind <a> -> <b> flags <f> -> <f'>", "behaviour: coins: a burst of <min>-<max> not made (coins_max 0)";
//     each only when its point has a subscriber or the entry has data.
//     At each listed fight frame: "snapshot at <n>: P1 held <obj|none> coins <c>; P2 ...".
//     A fight frame N is the number of battle.ticks with the round running so far; the create and touch lines of the
//     game's update after tick N say "at N".
//
// Each line starts with "[item-probe] ". Without the switch nothing subscribes and its own sites stay unattached.

namespace mods::item_probe {

// Reads the switch and subscribes (before the Hook Hub freezes, mods::Boot). Does nothing without it.
void Arm();

}  // namespace mods::item_probe
