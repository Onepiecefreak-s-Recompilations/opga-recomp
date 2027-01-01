#pragma once

// The base-keyed character switches of docs/mod-system-phase6.md I11 (step 11): character.support_class,
// character.flag_set and character.entrant_masks. Runtime-tier handlers ("runtime:chara-base", always attached; the
// registries are planned after the hub freezes) that answer the registry fields `support_class` and `pirate` (hook
// fields of the character registry, mods/registry.h HookFieldFlags: their vanilla sets are the jump tables below, an added
// fighter copies its base's, a content file may set them in [flags]). Without an extended fighter (or an edited field)
// every handler leaves the game's answer.
//
// Main.dol, Ghidra opga, read-only, 2027-01-01 (vault references/character-ids "Pirate set and entrant masks (R5x)",
// "Completion of the character audit"):
// - Support::Init 80123AC4 computes a support class into its work +0x458 only in the Duck Race (BattleParam::
//   GetBattleType 8005A6B4 == 0x10, 80123F34) for a support whose data byte +3 is 5 (80123F40): bl StageObj::GetOwner
//   800C7E20 (80123FA0), bl CharaParam::GetCharaId 80097360 (80123FA4; player -> Chara +0xC, -1 without a fighter),
//   cmplwi r3,0x17 / bgt (80123FA8) and a bctr through 0x8033FDA0: class 1 for 0, 1, 4, 0xA, 0xB, 0x11, 0x12, 0x15,
//   0x17; 0 for 2, 3, 5, 0x14, 0x16 and the default (0xC and every id above 0x17); 2 for 6-9, 0xE-0x10; 3 for 0xD, 0x13.
//   The class picks one of four rows of 0x14 bytes at 0x8033FA84 that scale the support's fields; r3 is used for
//   nothing else. So the handler sits on GetCharaId and answers only the call whose return address is 80123FA8: an id
//   whose class is another than the game would give gets a vanilla id of that class (kClassIds), so the switch takes
//   the class's case. In every other battle type the switch is not reached.
// - PrjRoot::IsCharaInFlagSet 800736E0 (r3 id): a leaf, cmplwi 0x17 / bctr through 0x8033BB8C, 1 (80073700) for every
//   id but 6, 0x10, 0x12, 0x14, 0x15, 0x16 and the default 0 (80073708). Callers PickIntroVoice 800991AC (Ace's case,
//   the opponent's id) and CollectEntrantMasks 80070A90. The handler answers the id's `pirate` field.
// - PrjRoot::CollectEntrantMasks 80070988 (r3 mask, r4 won, r5 other, r6 male, r7 pirate; returns the matched
//   entrants): Task::FindByPriority 802587C8(0x10) +0x14 is the work; count min(+0x74, 2); entrant e's id is
//   work +0x7C + 0x7C * order (order = s8 work +0x838 + e); matched when mask & (1 << id) (slw at 80070A50), then won
//   (work +0x870 == e) or other, and pirate through IsCharaInFlagSet; male (IsMaleChara 80073798) for every entrant.
//   slw reads the low 6 bits of the shift, so an extended id (0x20-0x3F, 0x60-0x7F) never matches in the game's body.
//   After the body the handler matches an extended entrant by its base's bit (a base-less fighter matches nothing) and
//   sets its result, won / other and pirate bits (the `pirate` field); male is the body's (IsMaleChara of the real id).

#include <cstdint>
#include <functional>
#include <string>

namespace mods::chara_switches {

// A vanilla id of each support class (the first id of the jump table with that class).
inline constexpr uint32_t kClassIds[4] = {0x2, 0x0, 0x6, 0xD};
inline constexpr uint32_t kClassCount = 4;

// The vanilla support class of an id as Support::Init's switch gives it (0x8033FDA0; ids above 0x17 the default 0).
constexpr uint32_t VanillaSupportClass(uint32_t id) {
    switch (id) {
    case 0x0: case 0x1: case 0x4: case 0xA: case 0xB: case 0x11: case 0x12: case 0x15: case 0x17: return 1;
    case 0x6: case 0x7: case 0x8: case 0x9: case 0xE: case 0xF: case 0x10: return 2;
    case 0xD: case 0x13: return 3;
    default: return 0;
    }
}

// IsCharaInFlagSet's vanilla answer (0x8033BB8C).
constexpr bool VanillaPirate(uint32_t id) {
    return id <= 0x17 && id != 0x6 && id != 0x10 && id != 0x12 && id != 0x14 && id != 0x15 && id != 0x16;
}

// What the live character registry says of an id (mods::Boot sets the router; unset, every handler leaves the game's
// answer).
struct Fighter {
    bool known = false;      // an entry of the registry
    bool extended = false;   // an added fighter
    int32_t base = -1;       // its base's id (-1: none)
    std::string stringId;
    uint32_t supportClass = 0;
    bool pirate = false;
};
using Router = std::function<Fighter(uint32_t id)>;
void SetRouter(Router router);

// GetCharaId's answer at 80123FA8 for the game's `id`: the id itself, or kClassIds[class] when the fighter's class
// differs from the game's (a class above 3 is taken as 0).
uint32_t SupportClassId(const Fighter& fighter, uint32_t id);

// CollectEntrantMasks after the game's body: the outputs for the entrants, with `matched` = the body's result.
struct Entrant {
    uint32_t id = 0;
    Fighter fighter;
};
struct Masks {
    uint32_t result = 0, won = 0, other = 0, pirate = 0;
};
// `winner` = work +0x870. Only extended entrants with a base change anything.
Masks AddExtendedEntrants(uint32_t mask, const Entrant* entrants, uint32_t count, uint32_t winner, Masks body);

// Attaches the three handlers (mods::Boot, before the freeze).
void Attach();

// Counts since the boot (the game cases read the log lines).
struct Counters {
    uint32_t supportAnswers = 0;
    uint32_t flagSetCalls = 0;
    uint32_t flagSetAnswers = 0;
    uint32_t maskCalls = 0;
    uint32_t maskAnswers = 0;
};
const Counters& CountersOf();

namespace detail {
const Router& CurrentRouter();
Counters& MutableCounters();
void ResetForTests();
}

}  // namespace mods::chara_switches
