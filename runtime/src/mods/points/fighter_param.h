#pragma once

// Group fighter, internal part (Appendix A.17, runtime only; docs/mod-system-phase9.md step 1, RQ9): the lifetime of a
// fighter's CHARAPARAM, for the side blocks of phase 9 steps 4 and 5 (extended statuses and item effects).
//
//   fighter.param_reset  event  after the game's code of
//                               - CharaParam::Create 800936B4(chara data = *(fighter +0x150), player = *(fighter +8)),
//                                 called only from Chara::UpdateLoad 80022EE8 (bl at 80023348): it allocates the
//                                 0x138-byte CHARAPARAM and returns it (r3); UpdateLoad stores it at fighter +0x1E8
//                                 only after the call (80023364), so the context's fighter comes from the fighter
//                                 table *(0x803F7E18 + 4 player), not from +0x1E8;
//                               - CharaParam::Reset 8009333C(cp), called from ResetForRound 800221FC (800222D4, each
//                                 round) and SetupFighter 80035F48 (80036018), both with r3 = fighter +0x1E8.
//                               Both clear the 0x138 bytes (the order bytes +0x104 too) and the 10 item-effect slots and
//                               the 0x13 status slots; Reset keeps +0 (the chara data) and +0x132 (the player, u16).
//                               Fired once per call, after the base; not fired when Create returned 0.
//
// Vault: entities/status-effects ("Status slots in code for mod status effects").

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::fighter {

struct ParamReset {
    CpuContext* cpu;
    uint32_t cp = 0;       // the CHARAPARAM (Create: its result)
    uint32_t fighter = 0;  // the Chara *(0x803F7E18 + 4 player), 0 when the table holds none
    uint32_t player = 0;   // Create: r4; Reset: cp +0x132 (u16)
    bool create = false;   // CharaParam::Create rather than Reset
};

extern EventPoint<ParamReset> paramReset;  // "fighter.param_reset"

}  // namespace mods::points::fighter
