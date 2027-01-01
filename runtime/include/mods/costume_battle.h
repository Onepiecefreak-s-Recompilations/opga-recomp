#pragma once

// The five-slot row readers in battle (mod system phase 6 step 4, docs/mod-system-phase6.md I5 and step 4; design
// 12.2.8 "Five-slot rows"). A costume past a fighter's five slots (index 5 up, model number index + 1) has no room in
// the model-number, part-record and head-offset rows: the code fixes the strides (mulli 5, 0x2D0, 0x14), so slot 5 of
// one fighter is slot 0 of the next. Its rows live in mod RAM (mods/costumes.h WriteBattleRows, LiveBattle), and
// runtime-tier wraps answer for it; with an index of 0-4 each handler runs the layer under it unchanged.
//
//   fighter.model        GetModelVariant 80098678(id, costume): the costume's model number - 1 (its index). While
//                        fighter.costume_branch runs the base body for a fighter, the answer for that fighter is the
//                        costume.logic variant instead. A costume word past the slots that no costume of the plan has
//                        (a stale or foreign value) reads costume 0's row (one note), never another fighter's.
//   fighter.head_offset  BattleData::GetCharaHeadOffsetY 800AD3F0(id, index): the costume's head_offset_y; negative:
//                        the base body with index 0 (the game's own fallback, bgelr 800AD410).
//   fighter.part_records the five inline readers run their base body on the costume's record: ResetModelState 80095AE0
//                        (player; the fighter GetByPlayer(+8) gives), SetAllPartsVisible 800982F8 and
//                        ApplyPartVisibility 800983D0 (player; GetByPlayer 80023B6C = *(r13 - 0x7F88 + 4 x player)),
//                        SetPartsVisibleByChara 800984EC and ApplyDefaultPartVisibility 800985B8 (id, costume): for the
//                        length of the body the fighter's costume word (or the costume argument) is 0 and slot 0 of the
//                        fighter's relocated rows holds model number 1 and the costume's record; both are restored
//                        after it (the game thread runs one body at a time). SetupFighter is not wrapped:
//                        CharaAction::InitShapeTable 80036B48 (fighter, model, names), its only caller's call at
//                        8003640C, takes the names of the costume's record and arms a one-shot that gives the fighter's
//                        next CharaAction::SetShapeVisibility 80036894 call the record's +0 / +4 masks: SetupFighter's
//                        own call at 8003643C (no call lies between the two).
//   fighter.costume_branch  CharaAction::CmdBranch 80023E50(ctx, command): for condition 0x21 (command +1) of a
//                        fighter (*(ctx + 0x2C)) whose costume has rows, the base body runs with fighter.model answering
//                        the variant of costume.logic's costume (default: the costume's base); 80024844 is the only
//                        GetModelVariant call of CmdBranch.
//
// Without a costume that has rows every handler is a pass-through.

#include <cstdint>
#include <optional>
#include <string>

struct CpuContext;

namespace mods::costume_battle {

// Attaches the runtime-tier handlers (mods::Boot, before the freeze).
void Attach();

// For the chara probe (mods/chara_probe.cpp): the part record the readers use for (id, costume), its four mask words
// and name count as text ("record 0x81234000: +0 0x0 +4 0x18 +8 0x0 +C 0x0, 5 part(s)"), and the head offset
// GetCharaHeadOffsetY answers for (id, index) through the guest (the wrap included).
std::string DescribeRecord(uint32_t id, uint32_t costume);
std::optional<float> HeadOffset(CpuContext& caller, uint32_t id, uint32_t index);

}  // namespace mods::costume_battle
