#pragma once

// The runtime tier of TexMan::Get 802CC200 (group, index) for several runtime modules (docs/mod-system-phase6.md
// step 8). The hub gives a wrap site one runtime-tier handler (HookHub::AttachRuntime); this file is that handler for
// TexMan::Get and asks each module's answer in the order they were added: the first nonzero record wins, otherwise the
// layers under the runtime tier run (the menu.texture adapter when it is linked, then the game's lookup).
//
//   mods::stage_pages    the stage select's runtime pages (group 8, phase 5 step 9)
//   mods::command_chart  the Command Chart names of extended fighters (the chart's own group, phase 6 step 8)
//   mods::costume_picker the labels of rows past the vanilla pictures (group 5) and added costumes' select pictures
//                        (group 0xD + id, or an extended fighter's pack group 0x48 + i; phase 6 step 5, P198, P219)
//   mods::chara_pages    the character select's runtime pages: the faces 0xD5 + cell and the name plates 0xED + side
//                        of extended fighters (group 5, phase 6 step 7)
//   mods::support_pages  the names of extended supports in the character select's support lists (group 5, keyed by
//                        the sprite DrawPicture draws) and the Command Chart's support row (group 0xB 0xBC; phase 9
//                        step 16)
//
// A handler runs on the game thread for every TexMan::Get call, so it returns 0 at once for a group it does not serve.

#include <cstdint>

struct CpuContext;

namespace mods::texman_runtime {

// The record's guest address for (group, index), or 0 when this handler does not answer the lookup. `caller` is the
// guest return address (the link register at the call), for a handler that answers one caller only.
using Handler = uint32_t (*)(int32_t group, int32_t index, uint32_t caller);

// Before HookHub::Freeze (mods::Boot's Attach calls). The first call attaches the runtime-tier handler.
void Add(Handler handler, const char* name);

// The register file of the TexMan::Get call a handler is answering (the caller's callee-saved registers, for a handler
// keyed by the caller's state, e.g. the sprite KSSprite::DrawPicture draws in r29); null outside a handler (phase 9
// step 16).
const CpuContext* CurrentCpu();

}  // namespace mods::texman_runtime
