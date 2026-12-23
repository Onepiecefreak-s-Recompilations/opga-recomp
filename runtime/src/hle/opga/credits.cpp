// The staff roll, and skipping it with the left mouse button or the gamepad button that does the same.
//
// The credits are mode 4 of the top menu (KSTopMenu, scene starter 801CF608(2, mode), BUFF/staff_roll.pac). They run as
// a chain of state functions in menu +0x5318: 801CE5CC load, 801CE520 set up (music 0x18), 801CE460 fade in, 801CE2D4
// scroll, 801CE204 fade out, 801CE1DC pause, 801CDFA8 unlock notices, then mode 6, the main menu (801CE634). The scroll
// counts frames in +0x30, starts the music fade past 0x2A30 (three minutes) and moves on. The game has no way to skip it.
//
// A left click, or a press of the gamepad button mapped to the same GameCube control as the left mouse button (A unless
// remapped, on any port), during the scroll sets that counter to its last frame and runs the game's own scroll function, so the
// music fade, the unlock notices and the way back to the menu are the ones of a full run. Presses before the scroll
// starts do not count, nor do presses while the F10 menu holds the input.
//
// Switch: OPGA_HLE_CREDITS_SKIP=0 leaves the credits as they are.
// Test:   OPGA_TEST_CREDITS=1 opens the credits instead of the first top menu; =2 also leaves an unlock notice for them.
//         With either, the save record is written to credits_record.bin when the main menu is back.
#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "hle/opga/opga_hle_switch.h"
#include "input_mapping.h"
#include "memory.h"
#include "pad_mapping.h"
#include "ppc_runtime.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

constexpr uint32_t kState = 0x5318;
constexpr uint32_t kFrame = 0x30;
constexpr uint32_t kLastScrollFrame = 0x2A30;
constexpr uint32_t kCreditsMode = 4;
constexpr uint32_t kRecordPointer = 0x803FFDA0 - 0x77B0;  // the current save record and its copy, 0x2218 bytes each
constexpr uint32_t kRecordSize = 0x2218;
constexpr uint32_t kNoticeId = 0x1638, kNoticeSet = 0x163C;  // second of five {id, set} unlock notices

uint32_t g_clicksBefore = 0;
bool g_creditsRan = false;

int TestMode() {
    static const int mode = [] { const char* v = std::getenv("OPGA_TEST_CREDITS"); return v ? std::atoi(v) : 0; }();
    return mode;
}

} // namespace

// 801CE2D4(menu): one frame of the scroll.
extern "C" void OpgaCredits_Scroll(CpuContext* ctx) {
    static const bool enabled = OpgaHleEnabled("OPGA_HLE_CREDITS_SKIP");
    const uint32_t menu = ctx->gpr[3];
    const uint32_t frame = Memory::Read32(menu + kFrame);
    const uint32_t clicks = InputMapping::LeftClicks() + PadMapping::LeftClickPresses();
    if (frame == 0) {
        g_clicksBefore = clicks;
        g_creditsRan = true;
        std::fprintf(stderr, "[opga] credits: started\n");
    } else if (enabled && clicks != g_clicksBefore && frame < kLastScrollFrame) {
        Memory::Write32(menu + kFrame, kLastScrollFrame);
        std::fprintf(stderr, "[opga] credits: skipped at frame %u of %u\n", frame, kLastScrollFrame);
    }
    const uint32_t state = Memory::Read32(menu + kState);
    GuestFunctions::NextTranslation(0x801CE2D4)(ctx);
    if (Memory::Read32(menu + kState) != state) std::fprintf(stderr, "[opga] credits: ended\n");
}

// 801CE634(menu): the main menu opens after the credits (a few frames, until it sets the next state).
extern "C" void OpgaCredits_MenuBack(CpuContext* ctx) {
    const uint32_t menu = ctx->gpr[3];
    const uint32_t state = Memory::Read32(menu + kState);
    GuestFunctions::NextTranslation(0x801CE634)(ctx);
    if (!g_creditsRan || Memory::Read32(menu + kState) == state) return;
    g_creditsRan = false;
    std::fprintf(stderr, "[opga] credits: main menu\n");
    if (TestMode() == 0) return;
    if (std::FILE* f = std::fopen("credits_record.bin", "wb")) {
        const uint32_t record = Memory::Read32(kRecordPointer);
        for (uint32_t i = 0; i < 2 * kRecordSize; ++i) std::fputc(Memory::Read8(record + i), f);
        std::fclose(f);
    }
}

// 801CF608(2, mode): create the top menu. Hooked for the test only.
extern "C" void OpgaCredits_TopMenu(CpuContext* ctx) {
    static bool first = true;
    if (TestMode() != 0 && first) {
        ctx->gpr[4] = kCreditsMode;
        if (TestMode() == 2) {
            const uint32_t record = Memory::Read32(kRecordPointer);
            Memory::Write32(record + kNoticeId, 0);
            Memory::Write32(record + kNoticeSet, 1);
        }
    }
    first = false;
    GuestFunctions::NextTranslation(0x801CF608)(ctx);
}

REGISTER_NATIVE_WRAPPER_AS(0x801CE2D4, OpgaCredits_Scroll, "OpgaCredits_Scroll");
REGISTER_NATIVE_WRAPPER_AS(0x801CE634, OpgaCredits_MenuBack, "OpgaCredits_MenuBack");
REGISTER_NATIVE_WRAPPER_AS(0x801CF608, OpgaCredits_TopMenu, "OpgaCredits_TopMenu");
