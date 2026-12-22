// Freeze log. A present more than 100 ms after the one before prints
//   "[opga] hitch t=<s> ms=<n> gx-worker=<ms> frame-begin=<ms> disc=<ms>/<reads> pipelines=<built>/<queued> audio-lost=<ms>"
// with the time the game thread waited for the GX worker and for a new frame, the time spent in host disc reads (any
// thread, so it can overlap the others), the shader pipelines built since the last present and still queued, and the
// audio time dropped. What is left of ms is the game's own code or the machine. t counts from the first present.
//
// On Windows a watchdog adds the game thread's stack 200 ms into a freeze in which it is not waiting for the GX worker
// (the wait for shaders, already explained by the numbers above), at most 20 times and not in the first 5 seconds:
//   "[opga] hitch-stack ms=<since last present> thread=<id> <name>: <module>+0x<rva> ..."
// OPGA_TRACE_HITCH=1 (testing) writes the stacks of all threads 100, 250 and 600 ms into every freeze instead. A thread
// is suspended only while its registers and the top of its stack are copied.
// Switch: OPGA_HLE_HITCH=0 stops both.
#include "hle/opga/hitch_watch.h"
#include "hle/opga/opga_hle_switch.h"

#include <aurora/gfx.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <utility>

#if defined(_WIN32) && (defined(__x86_64__) || defined(_M_X64))
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#define OPGA_HITCH_STACKS 1
#endif

namespace OpgaHitch {
namespace {
using Clock = std::chrono::steady_clock;
constexpr auto kThreshold = std::chrono::milliseconds(100);

std::array<std::atomic<int64_t>, static_cast<size_t>(Cost::Count)> g_costNs{};
std::atomic<uint32_t> g_discReads{0};
std::atomic<int64_t> g_audioLostUs{0};
std::atomic<int64_t> g_lastPresentNs{0};
std::atomic<bool> g_waitingForGx{false};
int g_testHitchMs = 0; // game thread

int64_t NowNs() { return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); }

int64_t TakeMs(Cost cost) { return g_costNs[static_cast<size_t>(cost)].exchange(0, std::memory_order_relaxed) / 1'000'000; }

#if defined(OPGA_HITCH_STACKS)
constexpr int kMaxFrames = 24;
DWORD g_gameThreadId = 0; // set before the watchdog starts

// The unwinder takes ntdll locks that a suspended thread may hold, so the thread is only suspended while its registers and
// the top of its stack are copied; the copy is unwound after it runs again. Addresses into the stack are moved into the
// copy. The zeroed tail catches reads of a frame that reaches past the copied part (they end the walk).
constexpr size_t kStackCopy = 64 * 1024;
alignas(16) uint8_t g_stackCopy[kStackCopy + 1024 * 1024]; // watchdog thread

int CaptureThread(HANDLE thread, DWORD64* frames) {
    alignas(16) CONTEXT context{};
    context.ContextFlags = CONTEXT_FULL;
    SIZE_T copied = 0;
    if (SuspendThread(thread) == static_cast<DWORD>(-1)) return 0;
    if (GetThreadContext(thread, &context)) {
        MEMORY_BASIC_INFORMATION region{};
        const auto* top = reinterpret_cast<const uint8_t*>(context.Rsp);
        if (VirtualQuery(top, &region, sizeof(region)) != 0) {
            const auto* end = static_cast<const uint8_t*>(region.BaseAddress) + region.RegionSize;
            const SIZE_T size = std::min<SIZE_T>(static_cast<SIZE_T>(end - top), kStackCopy);
            if (!ReadProcessMemory(GetCurrentProcess(), top, g_stackCopy, size, &copied)) copied = 0;
        }
    }
    ResumeThread(thread);
    if (copied == 0) return 0;

    const DWORD64 stack = context.Rsp;
    const DWORD64 copy = reinterpret_cast<DWORD64>(g_stackCopy);
    const auto relocate = [&] {
        for (DWORD64* reg : {&context.Rbx, &context.Rbp, &context.Rsi, &context.Rdi, &context.R12, &context.R13, &context.R14,
                             &context.R15}) {
            if (*reg >= stack && *reg < stack + copied) *reg = *reg - stack + copy;
        }
    };
    context.Rsp = copy;
    int count = 0;
    while (count < kMaxFrames && context.Rip != 0 && context.Rsp + sizeof(DWORD64) <= copy + copied) {
        relocate();
        frames[count++] = context.Rip;
        DWORD64 base = 0;
        const auto entry = RtlLookupFunctionEntry(context.Rip, &base, nullptr);
        if (entry == nullptr) {
            // A leaf: the return address is on top of the stack. Only the first frame can be one.
            if (count > 1) break;
            std::memcpy(&context.Rip, reinterpret_cast<const void*>(context.Rsp), sizeof(DWORD64));
            context.Rsp += 8;
            continue;
        }
        void* handlerData = nullptr;
        DWORD64 establisher = 0;
        const DWORD64 previous = context.Rsp;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, entry, &context, &handlerData, &establisher, nullptr);
        if (context.Rsp <= previous) break;
    }
    return count;
}

void PrintStacks(int64_t sinceMs, DWORD onlyThread) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Thread32First(snapshot, &entry); more; more = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != GetCurrentProcessId() || entry.th32ThreadID == GetCurrentThreadId()) continue;
        if (onlyThread != 0 && entry.th32ThreadID != onlyThread) continue;
        const HANDLE thread =
            OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
        if (thread == nullptr) continue;
        DWORD64 frames[kMaxFrames]{};
        const int count = CaptureThread(thread, frames);
        PWSTR name = nullptr;
        GetThreadDescription(thread, &name);
        // One write per line, so other threads' output cannot land inside it.
        char part[MAX_PATH + 64];
        std::snprintf(part, sizeof(part), "[opga] hitch-stack ms=%lld thread=%lu %.60ls:", static_cast<long long>(sinceMs),
                      entry.th32ThreadID, name != nullptr ? name : L"");
        std::string line = part;
        for (int i = 0; i < count; ++i) {
            HMODULE module = nullptr;
            char path[MAX_PATH] = "?";
            const char* file = path;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCSTR>(frames[i]), &module) && module != nullptr) {
                GetModuleFileNameA(module, path, MAX_PATH);
                for (const char* p = path; *p; ++p) if (*p == '\\') file = p + 1;
            }
            std::snprintf(part, sizeof(part), " %s+0x%llX", file,
                          static_cast<unsigned long long>(frames[i] - reinterpret_cast<DWORD64>(module)));
            line += part;
        }
        line += '\n';
        std::fputs(line.c_str(), stderr);
        if (name != nullptr) LocalFree(name);
        CloseHandle(thread);
    }
    CloseHandle(snapshot);
    std::fflush(stderr);
}

void WatchGameThread() {
    constexpr int64_t kSampleMs = 200;
    const int64_t startNs = NowNs();
    int64_t reported = 0;
    for (int left = 20; left > 0;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const int64_t last = g_lastPresentNs.load(std::memory_order_relaxed);
        const int64_t now = NowNs();
        const int64_t sinceMs = (now - last) / 1'000'000;
        if (last == reported || sinceMs < kSampleMs || now - startNs < 5'000'000'000 ||
            g_waitingForGx.load(std::memory_order_relaxed)) continue;
        reported = last;
        --left;
        PrintStacks(sinceMs, g_gameThreadId);
    }
}

void WatchAllThreads() {
    constexpr int64_t kSampleMs[] = {100, 250, 600};
    int64_t seen = 0;
    size_t next = 0;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const int64_t last = g_lastPresentNs.load(std::memory_order_relaxed);
        if (last == 0) continue;
        if (last != seen) { seen = last; next = 0; }
        const int64_t sinceMs = (NowNs() - last) / 1'000'000;
        if (next < std::size(kSampleMs) && sinceMs >= kSampleMs[next]) {
            ++next;
            PrintStacks(sinceMs, 0);
        }
    }
}
#endif

bool Enabled() {
    static const bool enabled = OpgaHleEnabled("OPGA_HLE_HITCH");
    return enabled;
}
} // namespace

void Add(Cost cost, Clock::duration time) noexcept {
    g_costNs[static_cast<size_t>(cost)].fetch_add(std::chrono::duration_cast<std::chrono::nanoseconds>(time).count(),
                                                  std::memory_order_relaxed);
    if (cost == Cost::DiscRead) g_discReads.fetch_add(1, std::memory_order_relaxed);
}

void SetWaitingForGx(bool waiting) noexcept { g_waitingForGx.store(waiting, std::memory_order_relaxed); }

void AddAudioLost(int64_t micros) noexcept { g_audioLostUs.fetch_add(micros, std::memory_order_relaxed); }

void OnFramePresented() noexcept {
    if (!Enabled()) return;
    static int64_t firstNs = 0;
    static uint32_t lastCreated = 0;
    const int64_t now = NowNs();
    const int64_t last = g_lastPresentNs.exchange(now, std::memory_order_relaxed);
    const int64_t gxMs = TakeMs(Cost::GxWorker), beginMs = TakeMs(Cost::FrameBegin), discMs = TakeMs(Cost::DiscRead);
    const uint32_t reads = g_discReads.exchange(0, std::memory_order_relaxed);
    const int64_t lostMs = g_audioLostUs.exchange(0, std::memory_order_relaxed) / 1000;
    const AuroraStats* stats = aurora_get_stats();
    const uint32_t created = stats != nullptr ? stats->createdPipelines : 0;
    const uint32_t queued = stats != nullptr ? stats->queuedPipelines : 0;
    const uint32_t built = created - lastCreated;
    lastCreated = created;
    if (last == 0) {
        firstNs = now;
#if defined(OPGA_HITCH_STACKS)
        const char* trace = std::getenv("OPGA_TRACE_HITCH");
        g_gameThreadId = GetCurrentThreadId();
        std::thread(trace != nullptr && trace[0] == '1' ? WatchAllThreads : WatchGameThread).detach();
        // Testing: a freeze outside the renderer, OPGA_TEST_HITCH=<ms> once, 10 seconds in.
        if (const char* test = std::getenv("OPGA_TEST_HITCH")) g_testHitchMs = std::atoi(test);
#endif
        return;
    }
    if (g_testHitchMs > 0 && now - firstNs > 10'000'000'000) {
        std::this_thread::sleep_for(std::chrono::milliseconds(std::exchange(g_testHitchMs, 0)));
    }
    if (now - last < std::chrono::nanoseconds(kThreshold).count()) return;
    std::fprintf(stderr,
                 "[opga] hitch t=%.2f ms=%lld gx-worker=%lld frame-begin=%lld disc=%lld/%u pipelines=%u/%u audio-lost=%lld\n",
                 static_cast<double>(now - firstNs) / 1e9, static_cast<long long>((now - last) / 1'000'000),
                 static_cast<long long>(gxMs), static_cast<long long>(beginMs), static_cast<long long>(discMs), reads, built,
                 queued, static_cast<long long>(lostMs));
    std::fflush(stderr);
}

} // namespace OpgaHitch
