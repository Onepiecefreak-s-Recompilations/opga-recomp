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
// The voice lines (PlayVoice / PlayVoiceStream) and the AI picks (SelectAttack) come with the steps that wrap them
// (phase 6 steps 9 and 10). Each line starts with "[chara-probe] ". Without the switch nothing subscribes.

namespace mods::chara_probe {

// Reads the switch and subscribes (before the Hook Hub freezes, mods::Boot). Does nothing without it.
void Arm();

}  // namespace mods::chara_probe
