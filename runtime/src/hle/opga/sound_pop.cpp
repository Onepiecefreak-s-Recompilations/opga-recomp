// Fix: MusyX deferred group pop (docs/mod-system-design.md 9.6.1 "Integrated runtime changes", 11.2 "Stack order and the
// table"; docs/mod-system-phase3.md step 10). The logic and the game's behaviour are in hle/opga/sound_pop.h.
//
// SoundBank::PopGroup 80231520 is a wrap row of projects/opga/sites.toml (provider = "hub"); AttachSoundPop binds it at
// boot as the Hook Hub's runtime tier (mods/integrated.h), the outermost layer, which reaches the game's function
// through HookHub::Next. Ganbarion library code, not SDK HLE.
//
// Switch: OPGA_HLE_SOUND_POP=0 runs the game's PopGroup alone. Trace: OPGA_TRACE_SOUND_GROUPS=1 logs each call
// ("[sound] pop 0x<word>: popped | deferred, stack top <i>, deferred <n>, drained [...] cleared [...]").
#include "hle/opga/sound_pop.h"

#include "abi_bridge.h"
#include "hle/opga/opga_hle_switch.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/sites.h"

#include <cstdio>
#include <cstdlib>
#include <string>

OPGA_SITE(game_SoundBank__PopGroup)  // 80231520

namespace {

uint32_t Read32(uint32_t address) {
    uint32_t value = 0;
    return Memory::TryRead32(address, value) ? value : 0xFFFFFFFFu;
}
uint16_t Read16(uint32_t address) { return Memory::Contains(address, 2) ? Memory::Read16(address) : 0; }
void Write16(uint32_t address, uint16_t value) {
    if (Memory::Contains(address, 2)) Memory::Write16(address, value);
}

std::string Words(const std::vector<uint32_t>& words) {
    std::string text = "[";
    for (uint32_t word : words) {
        char item[16];
        std::snprintf(item, sizeof item, "%s0x%08X", text.size() > 1 ? ", " : "", word);
        text += item;
    }
    return text + "]";
}

void OpgaSoundPopGroup(CpuContext* cpu) {
    static const bool enabled = OpgaHleEnabled("OPGA_HLE_SOUND_POP");
    static const bool trace = [] {
        const char* v = std::getenv("OPGA_TRACE_SOUND_GROUPS");
        return v != nullptr && v[0] == '1';
    }();
    const uint32_t word = cpu->gpr[3];
    const int32_t topBefore = static_cast<int32_t>(Read32(opga_sound_pop::kStackTop));
    const opga_sound_pop::Snapshot before = opga_sound_pop::Take(Read32, Read16, word);
    mods::HookHub::Next(mods::site::game_SoundBank__PopGroup)(cpu);
    opga_sound_pop::Outcome outcome;
    if (enabled) {
        outcome = opga_sound_pop::Apply(before, Read32, Read16, Write16);
    } else if (trace) {
        outcome = opga_sound_pop::Apply(before, Read32, Read16, [](uint32_t, uint16_t) {});
        outcome.cleared.clear();
        outcome.restored = false;
    }
    if (trace) {
        std::fprintf(stderr,
                     "[sound] pop 0x%08X: %s, stack top %d -> %d, deferred %zu -> %d, drained %s cleared %s%s%s\n", word,
                     outcome.deferred ? "deferred" : "popped", topBefore,
                     static_cast<int32_t>(Read32(opga_sound_pop::kStackTop)), before.deferred.size(),
                     static_cast<int32_t>(Read32(opga_sound_pop::kDeferredLast)) + 1, Words(outcome.drained).c_str(),
                     Words(outcome.cleared).c_str(), outcome.restored ? ", the caller's FX base given back" : "",
                     enabled ? "" : " (OPGA_HLE_SOUND_POP=0: nothing written)");
    }
}

}  // namespace

void mods::integrated::AttachSoundPop() {
    HookHub::AttachRuntime(site::game_SoundBank__PopGroup, &OpgaSoundPopGroup, "OpgaSoundPopGroup");
}
