#pragma once

// Character probe (tests only; docs/test-entry.md, docs/mod-system-phase6.md I16, step 1):
//
//   OPGA_TEST_CHARA_PROBE=<frames>
//     From the start: every pack request of the two fighters (Chara *(0x803F7E18 + 4i), its slot handles at +0x94 +
//     4 slot that CharaLoad::RequestCharaPac 80040000 fills, Chara::UpdateLoad asking c, a, then b or d) is logged once,
//     with the player, slot, letter (from the path: letter d shares slot 1), the fighter's +0xC / +0x10 and the path the request handed LibFile (request +0xC).
//     At the fight anchor + <frames> battle.tick calls with the round running (the anchor of OPGA_TEST_ENTER=versus), per
//     fighter: +0xC (character), +0x10 (costume), +0x1C (variant), the code GetCharaCode 80073784 answers,
//     GetModelVariant 80098678(id, costume), GetCharaSoundIdOffset 800AD41C(id, variant), GetCharaTableEntry
//     800AD438(id, variant), the rows of the relocated character tables (code, model number, special hooks, table entry, sound
//     offset, head offset, attributes) and, for every relocated character table filled by id, the vanilla ids whose DOL
//     row equals the id's row of the copy, then the character quirk flag bytes of the id that are set.
//
// Each voice pick (phase 6 step 9, mods/points/fighter.h fighter.voice): "[chara-probe] voice: P<n> id <id> <kind>
// [<slot> <name> via <caller>] opponent <id>: <source> <id as played> (...)", source set / script / game / game (as its
// base); a line picker's answer is what PlayVoiceStream 800A7154 plays, a slot pick's is PickVoiceId's answer plus the
// caller's GetCharaSoundIdOffset.
//
// Phase 6 step 10 (the AI): "ai pick: P<n> select_attack|select_chase_attack fighter <id> attack <AI_MAN +0x20> step
// <+0x34> at update <n> call <k>" (k: the picker call's number as it entered, every call counted; P189) for each pick of CpuAI::SelectAttack 80010390 / SelectChaseAttack 80010F4C that returns 1 (runtime-tier
// handlers over the ai.choose_command adapter), and at battle.ko per player "ai P<n>: updates <CpuAI::Update 800177A0
// calls> picks <n> command answers <n> target calls <n> target swaps <n> target handled <n> mode answers <n> mode <AI_MAN +0x192>
// picker calls <n>" (the counters of mods/points/ai.h); "ai mode: P<n> <old> -> <new> at update <n>" for each change of
// AI_MAN +0x192 across an update; "ai target: P<n> call <k> plan <0|1> returned 1" for each ChooseTarget /
// ChooseTargetAndAttack call that returned 1 (mods::points::ai::SetTargetTrace; P189).
//
// Each line starts with "[chara-probe] ". Without the switch nothing subscribes.

namespace mods::chara_probe {

// Reads the switch and subscribes (before the Hook Hub freezes, mods::Boot). Does nothing without it.
void Arm();

}  // namespace mods::chara_probe
