#pragma once

// Per-character stage textures of extended fighters (P190; mods/chara_content.h StageCodeSwap). A runtime-tier wrap on
// StageUnpac::UnpackStageTextures 8012ACCC, the stage pack handler of entry type 0x23: while its body runs, every added
// fighter whose character.code row holds its canonical code ("x20") holds its base's code, so the strstr of a
// per-character chunk's name against GetCharaCode (8012AD5C-8012AD6C) finds the base's chunk (stg_sfxluf.tpl of
// stage/sfx_a_0.pac, the 1P / 2P pirate flag of stage 0x12) and stage texture group 9 slot 6 + player is loaded. The
// call loads no file and forms no path, so no file name sees the base's code. Without an added fighter with a
// canonical code the wrap runs the body alone.
//
// Log: "[mods] stage texture 9:<slot> loaded with character 0x20 as luf" when the call filled a slot of the two
// (TexMan::Get 802CC200 record word 0 from 0 to nonzero) while a row held a base's code.
//
// P194: when the call filled slot 6 + player and that player's fighter (BattleParam::GetPlayerCharacter 8005A460) has
// files.stage_flag, the slot's record word 0 then points at the fighter's own texture entry in mod RAM (owner
// runtime:characters; mods/chara_stage_flag.h), read once per fighter; +4 keeps the base's chunk, which TexMan::Close
// frees as before. Log: "[mods] stage flag 9:6 (P1) of <string id>: <file>, 256 x 256 format 6, entry 0x...". A file
// that cannot be read is logged once and the base's flag stays.

namespace mods::chara_stage {

void Attach();

}  // namespace mods::chara_stage
