#pragma once

// Secret Attack scenes of extended fighters (P192; mods/chara_content.h StageCodeSwap). Three functions of
// EsotericScnplay, the scene player of a Secret Attack, match the fighters' codes (GetCharaCode 80073784 of the secret
// work's ids *(0x803F8778) +8 / +0xC) against names in the scene data:
//   - InitAnimScheduler 8014F5E0: each scene object (data +0x44, 0x124 bytes, name at +0) named "com" is the opponent's
//     fighter model, one named the attacker's code (GetCharaCode call at 8014F75C, strcmp at 8014F764) is the
//     attacker's; any other name is looked up in the scene's model list (work +0x1CC, 0x20 bytes each). A name found
//     nowhere keeps 0xFFFFFFFF, whose 0xF0000000 bits read as a fighter: the object then uses the word at
//     work +0xACC + 4 x 0x0FFFFFFF.
//   - UpdateEffectModels 8014DA34: each effect model (data +0x4C, 0x118 bytes) takes its model group and its motion group
//     from the attacker's code, else the opponent's, else "oug_", found in its model name (+0) and motion name (+0x24)
//     (GetCharaCode calls at 8014DC10 / 8014DC98 / 8014DD3C / 8014DDC4, strstr at 8014DC1C / 8014DCA4 / 8014DD48 /
//     8014DDD0); no match gives group 0.
//   - UpdateParticles 8014E340: each particle emitter (data +0x48, 0xD8 bytes) takes its particle set (+0x24, + 2 or + 4)
//     from the attacker's or the opponent's code in its name (GetCharaCode calls at 8014E508 / 8014E560,
//     strstr at 8014E514 / 8014E56C).
// An extended fighter's character.code row holds its canonical code ("x20"), which no name holds. A runtime-tier wrap on
// each of the three holds the base's code (the template's without a base) in the row of every added fighter for the
// length of the body, as P190 does for StageUnpac::UnpackStageTextures (mods/chara_stage.h), so the scene matches as its
// base's. None of the three forms a file name, and no path from them reaches SelectThread 801FC7C4 or OSSleepThread
// 801FD29C (Ghidra opga, 2027-01-01), so no other guest thread runs while a row holds the base's code.
//
// Without the wrap (seen in a run, 2027-01-01): versus:p1=chara-base:luf,p2=0 with a forced Secret Attack left the object
// 'luf' of every cut at 0xFFFFFFFF, and 29 unmapped guest touches followed from LibObjMan::PlayMotion (lr 802C8CC0 /
// 802C8D24) under InitAnimScheduler +0x8BC (8014FE9C, PlayMotionDefault on that object).
//
// Log: "[mods] secret attack scene: character 0x20 as luf" once per cut (each cut runs InitAnimScheduler; Luffy's scene
// has 13) while a row held a base's code. With OPGA_TEST_CHARA_PROBE set, "[chara-probe] esoteric ..." lines: the cut's
// players and codes, then one line per scene object (what InitAnimScheduler stored), per effect model and per particle
// emitter (the match the game makes with the rows of the call, read through GetCharaCode), each once per cut.

namespace mods::chara_esoteric {

void Attach();

}  // namespace mods::chara_esoteric
