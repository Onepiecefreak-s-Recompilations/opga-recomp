// The game's sound mode (Options > Sound: Stereo / Mono), and the saves that turned stereo into mono.
//
// The option is the word at +0x730 of a save record: 0 = stereo, 1 = mono. There are two records, and the boot load
// fills both from the memory card: the first with 8007621C, the second with 800763B8. 8007621C replaces the loaded
// option with the console's own setting (80231208, OSGetSoundMode, from SRAM); 800763B8 keeps the save's. On a console
// the two agree, because the setter 80231274 stores every change in SRAM. The runtime has no SRAM that lasts between
// runs, so the first record, the one Options shows and saves, could say Mono while the game played in stereo. The next
// save then wrote Mono, and the next boot was mono.
//
// OpgaSound_GetMode answers 8007621C with the option just loaded, so both records match the save. Every other caller
// gets the console's setting, which starts as stereo (EXIDma's SRAM read in hle/os/os_interrupt.cpp).
// OpgaSound_SetMode only logs who sets the mode.
//
// 80231208 and 80231274 are wrap sites of projects/opga/sites.toml (provider = "hub", correction B1 of
// docs/mod-system-phase0.md: the wrapper runs the game's function, so it wraps it rather than replacing it);
// AttachSoundMode binds them at boot as the Hook Hub's runtime tier (HookHub::AttachRuntime, mods/integrated.h); the
// wrappers reach the game's functions through HookHub::Next.
//
// Switch: OPGA_HLE_SOUND_MODE=0 runs the original 80231208 alone (with OPGA_HLE_SRAM=0: the old behaviour).
#include "abi_bridge.h"
#include "hle/opga/opga_hle_switch.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/sites.h"
#include "ppc_runtime.h"
#include "runtime_log.h"

#include <cstdint>

OPGA_SITE(game_SoundMode__IsStereo)  // 80231208
OPGA_SITE(game_Sound__SetOutputMode)  // 80231274

namespace {
constexpr uint32_t kRecordPointer = 0x803FFDA0 - 0x77B0;  // the current save record
constexpr uint32_t kRecordSound = 0x730;                  // 0 = stereo, 1 = mono
constexpr uint32_t kBootLoadReturn = 0x8007625C;          // after the call of 80231208 in 8007621C
} // namespace

extern "C" void OpgaSound_GetMode(CpuContext* ctx) {
    static const bool enabled = OpgaHleEnabled("OPGA_HLE_SOUND_MODE");
    if (enabled && ctx->lr == kBootLoadReturn) {
        const uint32_t record = Memory::Read32(kRecordPointer);
        ctx->gpr[3] = Memory::Read32(record + kRecordSound) == 1 ? 0u : 1u;  // as 800763B8 reads it
        return;
    }
    mods::HookHub::Next(mods::site::game_SoundMode__IsStereo)(ctx);
}

extern "C" void OpgaSound_SetMode(CpuContext* ctx) {
    static uint32_t last = 0xFFFFFFFFu;
    const uint32_t mode = ctx->gpr[3], lr = ctx->lr;
    mods::HookHub::Next(mods::site::game_Sound__SetOutputMode)(ctx);
    RT_LOG(RT_TAG_AUDIO) << "sound mode " << (mode == 0 ? "MONO" : "STEREO") << (mode == last ? " (unchanged)" : "")
                         << " from lr=0x" << std::hex << lr << " record=0x" << Memory::Read32(kRecordPointer) << std::dec
                         << std::endl;
    last = mode;
}

void mods::integrated::AttachSoundMode() {
    HookHub::AttachRuntime(site::game_SoundMode__IsStereo, &OpgaSound_GetMode, "OpgaSound_GetMode");
    HookHub::AttachRuntime(site::game_Sound__SetOutputMode, &OpgaSound_SetMode, "OpgaSound_SetMode");
}
