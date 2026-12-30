// CRI's sound port stop, 802B6F64(port, 0), and the BGM that never came back.
//
// Before it deactivates a port's MusyX streams, the stop waits until each stream's update callback 802B7204 has run
// once since the start (port +0x48 / +0x4C = 1). The wait is a bare loop over those words, bounded by the bus-clock
// count at 0x800000FC. On hardware the AI DMA interrupt runs the synth, which calls the callback, inside that loop.
// The translated loop has no point where the runtime delivers an interrupt, so a stop right after a start always ran
// the loop out (about 0.25 s), skipped sndStreamDeactivate (8023D5A4) with CRI's "E2011101 Illigal timing of STOP",
// and still marked the port stopped. The MusyX stream then stayed active without a voice: sndStreamActivate (8023D3A4)
// returns success for it and allocates nothing, so every later BGM on that LsStream slot was silent until a restart.
// The game does this when One Piece Heat (bgm_opheat, 0x80AF) replaces the stage BGM and 80042064 resumes all sound and
// pauses the stage BGM again in one call.
//
// This wrapper does the wait first, delivering due interrupts, then runs the original stop, whose loop ends at once. If
// the callback still does not come, it sets the flags itself so that the original deactivates the streams: a skipped
// deactivate is permanent, an early one only drops the few samples left in the ring.
//
// Both functions are wrap sites of projects/opga/sites.toml (provider = "hub"); AttachStreamStop binds the wrappers
// at boot as the Hook Hub's runtime tier (HookHub::AttachRuntime, mods/integrated.h) and they call the originals
// through HookHub::Next.
//
// Switch: OPGA_HLE_STREAM_STOP=0 runs the original alone.
// Test:   OPGA_TEST_BGM_BOUNCE=<s>[,<s>...] replays that resume / pause sequence on LsStream slot 0 at those seconds.
//         OPGA_TEST_STREAM_STOP_NO_WAIT=1 skips the wait, to exercise the forced deactivate.
#include "abi_bridge.h"
#include "hle/opga/guest_call.h"
#include "hle/opga/opga_hle_switch.h"
#include "hle_stubs.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/sites.h"
#include "ppc_runtime.h"
#include "runtime_log.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>

void OS_HLE_DeliverDueInterrupts();

OPGA_SITE(game_GCRNA_SetPlaySw)  // 802B6F64
OPGA_SITE(game_LsStream__Update)  // 80233C6C

namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kPortFlags = 0x08;       // bit 1: running
constexpr uint32_t kPortChannels = 0x10;    // 1 or 2
constexpr uint32_t kPortCallbackSeen = 0x48;  // one word per channel
constexpr auto kStopWaitLimit = std::chrono::milliseconds(100);  // a synth frame comes every few ms

bool CallbacksSeen(uint32_t port, uint32_t channels) {
    for (uint32_t i = 0; i < channels; ++i) {
        if (Memory::Read32(port + kPortCallbackSeen + 4 * i) != 1) return false;
    }
    return true;
}

} // namespace

extern "C" void OpgaStream_PortSwitch(CpuContext* ctx) {
    static const bool enabled = OpgaHleEnabled("OPGA_HLE_STREAM_STOP");
    static const bool noWait = [] { const char* v = std::getenv("OPGA_TEST_STREAM_STOP_NO_WAIT"); return v && v[0] == '1'; }();
    const uint32_t port = ctx->gpr[3];
    if (enabled && port != 0 && ctx->gpr[4] == 0 && (Memory::Read32(port + kPortFlags) & 2u) != 0) {
        const uint32_t channels = Memory::Read32(port + kPortChannels) == 1 ? 1u : 2u;  // as the original's test
        if (!CallbacksSeen(port, channels)) {
            const auto start = Clock::now();
            while (!noWait && !CallbacksSeen(port, channels) && Clock::now() - start < kStopWaitLimit) {
                OS_HLE_DeliverDueInterrupts();
                std::this_thread::yield();
            }
            const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
            const bool seen = CallbacksSeen(port, channels);
            RT_LOG(RT_TAG_AUDIO) << "stream port 0x" << std::hex << port << std::dec << " stopped right after its start: "
                                 << (seen ? "callback after " : "no callback, deactivated anyway after ") << us << " us"
                                 << std::endl;
            if (!seen) {
                for (uint32_t i = 0; i < channels; ++i) Memory::Write32(port + kPortCallbackSeen + 4 * i, 1);
            }
        }
    }
    mods::HookHub::Next(mods::site::game_GCRNA_SetPlaySw)(ctx);
}

// LsStream's per-frame update 80233C6C, only as a place on the game's main thread for the test sequence.
extern "C" void OpgaStream_Update(CpuContext* ctx) {
    static const std::vector<double> bounces = [] {
        std::vector<double> v;
        const char* p = std::getenv("OPGA_TEST_BGM_BOUNCE");
        while (p != nullptr && *p != '\0') {
            char* end = nullptr;
            const double s = std::strtod(p, &end);
            if (end == p) break;
            v.push_back(s);
            p = *end == ',' ? end + 1 : end;
        }
        return v;
    }();
    if (!bounces.empty()) {
        static const auto start = Clock::now();
        static size_t next = 0;
        static int step = 0;  // frames since the bounce; 0 = idle
        const uint32_t base = Memory::Read32(0x803F8BF0);
        const uint32_t slot = base != 0 ? Memory::Read32(base + 0xC0) : 0;
        if (step == 0 && next < bounces.size() && slot != 0 &&
            std::chrono::duration<double>(Clock::now() - start).count() >= bounces[next]) {
            ++next;
            step = 1;
            RT_LOG(RT_TAG_AUDIO) << "test: BGM bounce on slot 0, file 0x" << std::hex << Memory::Read16(slot + 0x1C)
                                 << std::dec << std::endl;
            OpgaGuest::Call(*ctx, 0x802342E4, {1});        // 80042064: pause all, silence, resume all,
            OpgaGuest::Call(*ctx, 0x80231254);
            OpgaGuest::Call(*ctx, 0x802342E4, {0});
            OpgaGuest::Call(*ctx, 0x8023395C, {slot, 1});  // pause the stage BGM again
        } else if (step > 0 && ++step == 30) {
            OpgaGuest::Call(*ctx, 0x80231254);             // the next scene's silence, then the BGM is resumed
            OpgaGuest::Call(*ctx, 0x8023395C, {slot, 0});
            step = 0;
        }
    }
    mods::HookHub::Next(mods::site::game_LsStream__Update)(ctx);
}

void mods::integrated::AttachStreamStop() {
    HookHub::AttachRuntime(site::game_GCRNA_SetPlaySw, &OpgaStream_PortSwitch, "OpgaStream_PortSwitch");
    HookHub::AttachRuntime(site::game_LsStream__Update, &OpgaStream_Update, "OpgaStream_Update");
}
