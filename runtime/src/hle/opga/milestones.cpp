// OPGA boot milestones and once-per-second status, read by tools/status.mjs.
// "[opga] milestone <name>" lines, one per name per run. Each marker sits in a game-agnostic SDK HLE whose first
// call proves it (the HLE addresses come from the rebind; none is confirmed for GOQEAF yet):
//   main        first GXInit
//   first-draw  first GXBegin
//   frame       first GXCopyDisp
//   disc-read   first DVDReadPrio / DVDReadAsyncPrio served from the disc root
// At "frame", OPGA_TEST_TABLE_PROBE (tests) logs the probed table rows of the mods' schemas (mods::ProbeTables), and
// OPGA_TEST_QUIRK_PROBE=flag_200 (tests, phase 4 step 4) calls CharaParam::IsChara12Flag200 80093A04 for the character
// ids 0-0x3F on a scratch parameter block (+0xC id, +0x28 0x200, +0x2C 0) and logs the ids it returns 1 for: the eq quirk
// flag_200 at 80093A14 (cmplwi r0, 0xC) reads the flag byte of the id, so a mod's [flags] flag_200 edit shows here.
// "[opga] status t=<s> copies=<n> (+<per second>)" every second after "main". The OPUA recomp also printed
// game objects (its Project, the fiber scheduler's task); OPGA's counterparts are not identified yet.
// "[opga] dvd read #<n> <path> off=<o> len=<n>" for the first read of each disc file, every read at offset 0, the first 64
// reads, then every 256th.
// OPGA_TRACE_BATTLE=1 (testing): "[opga] battle t=<s> retraces=<n> start=<f> remaining=<f> elapsed=<f>" every second.
// The battle parameter block is *(u32*)0x803F85A0 (r13-0x7800); its round timer is a float in hundredths of a displayed
// count: +0x190 the start (limit * 100 + 99, set at round start 8004E944), +0x194 the time left, +0x198 the elapsed time.
// 800A2C38 takes 10/9 off it every logic tick (one count per 90 frames, 1.5 s at 60 Hz). Ghidra opga, read-only.
// Switch: OPGA_HLE_STATUS=0 stops the status thread; the milestone lines stay (opga_hle_switch.h).
#include "hle/opga/milestones.h"
#include "hle/opga/guest_call.h"
#include "hle/opga/opga_hle_switch.h"
#include "memory.h"
#include "mods/boot.h"
#include "mods/tables_layout.h"
#include "system_bridge.h"

#include <aurora/aurora.h>
#include <aurora/gfx.h>
#include <dolphin/gx/GXAurora.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <set>
#include <string>
#include <thread>

extern "C" bool g_opgaTraceNative = false;
extern "C" uint64_t OpgaInterruptDeliveries();
bool OS_HLE_InterruptsEnabled() noexcept;
extern "C" void OpgaInterruptTransitions(uint32_t out[5]);
extern "C" void OpgaDumpInterruptRing();
extern "C" void OpgaPrintThreadSwitches();
extern "C" void OpgaPrintSelectDiag();
static void PrintDrawStats();

namespace {
std::atomic<uint64_t> g_copyDisp{0};
std::atomic<uint64_t> g_renderSize{0}; // width << 32 | height, read where the window is sure to exist
std::atomic<bool> g_backchainRequested{false};

// Native-call site histogram (racy by design: diagnostics only).
constexpr uint32_t kSites = 4096;
uint32_t g_siteLr[kSites];
uint32_t g_siteHits[kSites];

void PrintHotSites() {
    uint32_t lr[kSites], hits[kSites];
    for (uint32_t i = 0; i < kSites; ++i) { lr[i] = g_siteLr[i]; hits[i] = g_siteHits[i]; g_siteHits[i] = 0; }
    for (int k = 0; k < 5; ++k) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < kSites; ++i) if (hits[i] > hits[best]) best = i;
        if (hits[best] == 0) break;
        std::fprintf(stderr, "[opga]   native site lr=0x%08X calls=%u\n", lr[best], hits[best]);
        hits[best] = 0;
    }
}

// A second with fewer than 55 game frames says what they waited for, and what interpolation was doing.
void PrintSlowSecond(long long t, uint64_t frames) {
    AuroraFrameWaits waits{};
    aurora_take_frame_waits(&waits);
    AuroraFrameInterpolationDiagnostics interpolation{};
    aurora_get_frame_interpolation_diagnostics(&interpolation);
    static uint64_t lastDrops = 0;
    const uint64_t drops = interpolation.lateSealDrops >= lastDrops ? interpolation.lateSealDrops - lastDrops : 0;
    lastDrops = interpolation.lateSealDrops;
    if (frames == 0 || frames >= 55 || t < 3) return;
    const uint64_t size = g_renderSize.load(std::memory_order_relaxed);
    const uint32_t width = static_cast<uint32_t>(size >> 32), height = static_cast<uint32_t>(size);
    std::fprintf(stderr,
                 "[opga] slow t=%llds fps=%llu wait-gpu=%llums wait-render=%llums wait-display=%llums render=%ux%u "
                 "refresh=%.0f interpolation=%u extra=%u late=%llu\n",
                 t, static_cast<unsigned long long>(frames), static_cast<unsigned long long>(waits.gpuNanos / 1'000'000),
                 static_cast<unsigned long long>(waits.renderWorkerNanos / 1'000'000),
                 static_cast<unsigned long long>(waits.surfaceNanos / 1'000'000), width, height,
                 aurora_get_display_refresh_rate(), interpolation.targetFps, interpolation.targetSamples,
                 static_cast<unsigned long long>(drops));
    std::fflush(stderr);
}

void StatusThread() {
    const auto start = std::chrono::steady_clock::now();
    uint64_t lastCopies = 0;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const auto t = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start);
        const uint64_t copies = g_copyDisp.load(std::memory_order_relaxed);
        std::fprintf(stderr, "[opga] status t=%llds copies=%llu (+%llu)\n",
                     static_cast<long long>(t.count()), static_cast<unsigned long long>(copies),
                     static_cast<unsigned long long>(copies - lastCopies));
        std::fflush(stderr);
        PrintSlowSecond(static_cast<long long>(t.count()), copies - lastCopies);
        static const bool traceBattle = [] { const char* v = std::getenv("OPGA_TRACE_BATTLE"); return v && v[0] == '1'; }();
        if (traceBattle) {
            uint32_t params = 0, retraces = 0, start = 0, remaining = 0, elapsed = 0;
            Memory::TryRead32(0x803F8994u, retraces);
            if (Memory::TryRead32(0x803F85A0u, params) && params >= Memory::kMem1CachedBase &&
                params < Memory::kRamCachedEnd - 0x200u) {  // MEM1 or mod RAM
                Memory::TryRead32(params + 0x190u, start);
                Memory::TryRead32(params + 0x194u, remaining);
                Memory::TryRead32(params + 0x198u, elapsed);
            }
            auto asFloat = [](uint32_t bits) { float f; std::memcpy(&f, &bits, sizeof(f)); return f; };
            std::fprintf(stderr, "[opga] battle t=%llds retraces=%u start=%.2f remaining=%.2f elapsed=%.2f\n",
                         static_cast<long long>(t.count()), retraces, asFloat(start), asFloat(remaining), asFloat(elapsed));
        }
        static int stalledSeconds = 0;
        stalledSeconds = copies == lastCopies ? stalledSeconds + 1 : 0;
        lastCopies = copies;
        if (g_opgaTraceNative) {
            uint32_t retraces = 0;
            Memory::TryRead32(0x803F8994u, retraces);  // VI retrace count (rebind_overrides: __VIRetraceCount)
            uint32_t t[5] = {};
            OpgaInterruptTransitions(t);
            std::fprintf(stderr,
                         "[opga]   irq deliveries=%llu vi retraces=%u interrupts=%s (last off: path %u in 0x%08X thread "
                         "0x%08X; last on: 0x%08X thread 0x%08X)\n",
                         static_cast<unsigned long long>(OpgaInterruptDeliveries()), retraces,
                         OS_HLE_InterruptsEnabled() ? "on" : "off", t[0], t[1], t[2], t[3], t[4]);
            PrintHotSites();
            OpgaPrintThreadSwitches();
            OpgaPrintSelectDiag();
            PrintDrawStats();
            // OPGA_TRACE_SAMPLE=1: a backchain every second, from whichever thread makes the next native call.
            static const bool sample = [] { const char* v = std::getenv("OPGA_TRACE_SAMPLE"); return v && v[0] == '1'; }();
            if (stalledSeconds == 3 || sample) g_backchainRequested.store(true, std::memory_order_relaxed);
        }
    }
}
} // namespace

static void StartStatusOnce() {
    static std::atomic<bool> started{false};
    if (started.exchange(true)) return;
    const char* trace = std::getenv("OPGA_TRACE_NATIVE");
    g_opgaTraceNative = trace && trace[0] == '1';
    if (OpgaHleEnabled("OPGA_HLE_STATUS")) std::thread(StatusThread).detach();
}

namespace {
// Tests only (OPGA_TEST_QUIRK_PROBE, phase 4 step 4): see the header comment. Runs inside the first GXCopyDisp, on the
// game thread, whose context makes the guest call.
void ProbeQuirks() {
    const char* probe = std::getenv("OPGA_TEST_QUIRK_PROBE");
    if (probe == nullptr || probe[0] == '\0') return;
    if (std::string(probe) != "flag_200") {
        std::fprintf(stderr, "[mods] quirk probe: unknown probe '%s' (flag_200)\n", probe);
        return;
    }
    CpuContext* ctx = TryGetCpuContext();
    if (ctx == nullptr) {
        std::fprintf(stderr, "[mods] quirk probe flag_200: no guest context at the first frame\n");
        return;
    }
    constexpr uint32_t kIsChara12Flag200 = 0x80093A04u;  // CharaParam::IsChara12Flag200 (MAP.txt)
    const uint32_t param = OpgaGuest::ScratchBelow(*ctx, 0x30);
    std::string ids;
    uint32_t count = 0;
    for (uint32_t id = 0; id < 0x40; ++id) {
        Memory::Write32(param + 0xC, id);
        Memory::Write32(param + 0x28, 0x200);
        Memory::Write32(param + 0x2C, 0);
        if (OpgaGuest::Call(*ctx, kIsChara12Flag200, {param}) != 0) {
            char text[16];
            std::snprintf(text, sizeof(text), "%s0x%X", ids.empty() ? "" : ", ", id);
            ids += text;
            ++count;
        }
    }
    std::fprintf(stderr, "[mods] quirk probe flag_200 (IsChara12Flag200 80093A04, ids 0x0-0x3F): %u id(s) return 1: {%s}\n",
                 count, ids.c_str());
    std::fflush(stderr);
}
}  // namespace

extern "C" void OpgaMilestone(const char* name) {
    static std::mutex mutex;
    static std::set<std::string> seen;
    std::lock_guard<std::mutex> lock(mutex);
    if (!seen.insert(name).second) return;
    std::fprintf(stderr, "[opga] milestone %s\n", name);
    std::fflush(stderr);
    if (std::string(name) == "main") {
        StartStatusOnce();
        mods::tables::GuardMainReached();  // the table guard (phase 4 step 2): the start-up's .bss clear is over
    }
    // Tests only (OPGA_TEST_TABLE_PROBE, mods/boot.h): the mods' table cells as the game holds them once it draws.
    if (std::string(name) == "frame") {
        mods::ProbeTables("first frame");
        ProbeQuirks();
    }
}

namespace {
// OPGA_TRACE_NATIVE=1 arms the native-hit table and the status line at process start, so a hang before the first
// GXInit (the "main" milestone) still prints the hottest native call sites once a second.
const bool g_traceFromBoot = [] {
    const char* trace = std::getenv("OPGA_TRACE_NATIVE");
    if (trace && trace[0] == '1') StartStatusOnce();
    return true;
}();
} // namespace

extern "C" thread_local uint32_t g_opgaLastNativeLr = 0;
extern "C" void OpgaNativeHit(uint32_t lr, uint32_t sp) {
    g_opgaLastNativeLr = lr;
    // OPGA_TRACE_SAMPLE: skip a varying number of native calls first so the samples spread over the frame.
    static thread_local uint32_t sampleSkip = 0;
    static uint32_t sampleSeed = 12345u;
    if (g_backchainRequested.load(std::memory_order_relaxed) && sampleSkip == 0) {
        sampleSeed = sampleSeed * 1103515245u + 12345u;
        sampleSkip = 1u + ((sampleSeed >> 16) % 400u);
    }
    if (sampleSkip > 0 && --sampleSkip == 0 && g_backchainRequested.exchange(false)) {
        // Stall diagnostics: the guest stack backchain of whichever thread makes the next native call.
        std::fprintf(stderr, "[opga] stall backchain: lr=0x%08X sp=0x%08X\n", lr, sp);  // also OPGA_TRACE_SAMPLE
        uint32_t frame = sp;
        for (int depth = 0; depth < 24; ++depth) {
            uint32_t prev = 0, savedLr = 0;
            if (!Memory::TryRead32(frame, prev) || prev == 0 || prev == 0xFFFFFFFFu ||
                !Memory::TryRead32(prev + 4u, savedLr)) {
                break;
            }
            std::fprintf(stderr, "[opga]   #%d sp=0x%08X lr=0x%08X\n", depth, prev, savedLr);
            frame = prev;
        }
        OpgaDumpInterruptRing();
        // OPGA_STALL_MEM1=<file> also writes MEM1 there, from the stalled guest thread.
        if (const char* mem1 = std::getenv("OPGA_STALL_MEM1"); mem1 && mem1[0] != '\0') {
            SystemBridge::WriteGuestMemorySnapshot(std::cerr, mem1);
        }
        std::fflush(stderr);
    }
    const uint32_t i = (lr >> 2) & (kSites - 1);
    g_siteLr[i] = lr;
    ++g_siteHits[i];
}

namespace {
std::atomic<uint64_t> g_draws{0}, g_drawVertices{0}, g_displayLists{0}, g_displayListBytes{0};
std::atomic<uint32_t> g_lastDraw{0};
} // namespace

extern "C" void OpgaCountDraw(uint32_t primitive, uint32_t vertexFormat, uint32_t vertices) {
    g_draws.fetch_add(1, std::memory_order_relaxed);
    g_drawVertices.fetch_add(vertices, std::memory_order_relaxed);
    g_lastDraw.store((primitive & 0xFFu) << 24 | (vertexFormat & 0xFFu) << 16 | (vertices & 0xFFFFu),
                     std::memory_order_relaxed);
}

extern "C" void OpgaCountDisplayList(uint32_t bytes) {
    g_displayLists.fetch_add(1, std::memory_order_relaxed);
    g_displayListBytes.fetch_add(bytes, std::memory_order_relaxed);
}

static void PrintDrawStats() {
    const uint32_t last = g_lastDraw.load(std::memory_order_relaxed);
    std::fprintf(stderr, "[opga]   draws=%llu vertices=%llu display lists=%llu (%llu bytes) last GXBegin prim 0x%02X fmt %u n %u\n",
                 static_cast<unsigned long long>(g_draws.exchange(0)),
                 static_cast<unsigned long long>(g_drawVertices.exchange(0)),
                 static_cast<unsigned long long>(g_displayLists.exchange(0)),
                 static_cast<unsigned long long>(g_displayListBytes.exchange(0)), last >> 24, (last >> 16) & 0xFFu,
                 last & 0xFFFFu);
}

extern "C" void OpgaCountCopyDisp() {
    if (g_copyDisp.fetch_add(1, std::memory_order_relaxed) % 30 == 0) {
        uint32_t width = 0, height = 0;
        AuroraGetRenderSize(&width, &height);
        g_renderSize.store(static_cast<uint64_t>(width) << 32 | height, std::memory_order_relaxed);
    }
}

extern "C" void OpgaTraceDvdRead(const char* path, uint32_t offset, uint32_t length) {
    static std::mutex mutex;
    static std::set<std::string> seen;
    static uint64_t reads = 0;
    std::lock_guard<std::mutex> lock(mutex);
    ++reads;
    const bool firstForPath = seen.insert(path ? path : "?").second;
    // A read at offset 0 starts a file again (a movie replayed, an archive's header): always logged.
    if (!firstForPath && offset != 0 && reads > 64 && (reads % 256) != 0) return;
    std::fprintf(stderr, "[opga] dvd read #%llu %s off=0x%X len=0x%X\n", static_cast<unsigned long long>(reads),
                 path ? path : "?", offset, length);
    std::fflush(stderr);
}
