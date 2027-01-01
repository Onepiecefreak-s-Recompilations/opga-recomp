#pragma once

// Stage probe (tests only; docs/test-entry.md, docs/mod-system-phase5.md H14, step 1):
//
//   OPGA_TEST_STAGE_PROBE=<frames>
//     From the start: every request of the stage file loader (StageMan +0x14, StageFileLoader::Request 800C0E3C)
//     is logged once, with the id and slot the loader asked for and the path it handed LibFile.
//     At the fight anchor + <frames> battle.tick calls with the round running (the anchor of OPGA_TEST_ENTER=versus:
//     parameter +0x180 bit 1), one block of lines: battle parameter +0x10, StageMan +4, the 19 words at StageMan +0x1C
//     (the hook record ChangeStage / Init copied), the vanilla records with the same 18 slots, the stage.files slots
//     of the id, the light colour (Battle::GetStageLightColor 8004BEA8 through guest_call.h), the side value
//     (StageObjType::GetSideValue 80124774(4)), the two HitStage words Stage::Update state 3 sets (SetSetupTable
//     80131BE0 -> 0x80347E58, SetFaceHitCallback 80131BD0 -> 0x80347E60) and the stage quirk flag bytes of the id that
//     are set.
//
// Each line starts with "[stage-probe] ". Without the switch nothing subscribes.

namespace mods::stage_probe {

// Reads the switch and subscribes (before the Hook Hub freezes, mods::Boot). Does nothing without it.
void Arm();

}  // namespace mods::stage_probe
