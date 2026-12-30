// Boot/init hooks, OSFatal, and assorted hardware-init stubs.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

#include "abi_bridge.h"
#include "memory.h"
#include "hle_stubs.h"
#include "ppc_runtime.h"
#include "runtime_log.h"
#include "system_bridge.h"
#include "guest_function_imports.h"

namespace {
std::string ReadGuestCStringLimited(uint32_t address, size_t limit = 4096) {
    if (address == 0) {
        return "<null>";
    }

    std::string text;
    text.reserve(128);
    for (size_t i = 0; i < limit; ++i) {
        const uint8_t ch = Memory::Read8(address + static_cast<uint32_t>(i));
        if (ch == 0) {
            return text;
        }
        text.push_back(static_cast<char>(ch));
    }
    text += "<unterminated>";
    return text;
}
}

extern "C" void OSFatal_HLE_801a4ec4(CpuContext* ctx) {
    const uint32_t fg = ctx ? ctx->gpr[3] : 0;
    const uint32_t bg = ctx ? ctx->gpr[4] : 0;
    const uint32_t messagePtr = ctx ? ctx->gpr[5] : 0;
    RT_LOG(RT_TAG_OS) << "OS::Fatal called fg=0x" << std::hex << fg
              << " bg=0x" << bg
              << " message=0x" << messagePtr
              << std::dec << " '" << ReadGuestCStringLimited(messagePtr) << "'" << std::endl;
    if (ctx) {
        SystemBridge::DumpCpuState(ctx);
    }
    const std::string guestMessage = ReadGuestCStringLimited(messagePtr);
    const std::string details =
        guestMessage.empty() ? std::string("OS::Fatal was called without a message.") : guestMessage;
    // MarkFatalErrorReported below suppresses the atexit reporter, so this path
    // has to write its own artifacts or the run folder gets nothing.
    RuntimeCrash::WriteCrashArtifacts("osfatal", details);
    SetRuntimeExitCode(EXIT_FAILURE);
    ShowRuntimeFatalPopup("the guest operating system reported a fatal error", details);
    MarkFatalErrorReported();
    std::exit(EXIT_FAILURE);
}

OPGA_PLATFORM_BASE(0x801F8EF4 /*mkw:801A4EC4*/, OSFatal_HLE_801a4ec4);

// GKI_delay (RVL Bluetooth stack) is gone: GOQEAF is a GameCube game with no BTE/GKI code and no BTA/GKI strings.

// Serial Interface (SI) - GameCube controller ports; stubbed since we don't emulate the MMIO.

// SIInit (0x801b2de0): skips MMIO setup at 0xCC006434 and controller detection.
extern "C" void SIInit_801b2de0()
{
    RT_LOG(RT_TAG_OS) << "SIInit_801b2de0 called: skipping MMIO register setup and controller detection" << std::endl;
}

// SISetSamplingRate (0x801b3acc): ignored, we don't emulate SI polling timing.
extern "C" void HLE_SISetSamplingRate_801b3acc(uint32_t msec)
{
    RT_LOG(RT_TAG_OS) << "HLE_SISetSamplingRate_801b3acc called: msec=" << msec << ": Stubbed success." << std::endl;
}

// Video Interface (VI) - TV output.

// VIGetTvFormat (0x801bacd8): CRITICAL, must report the game's own TV format or it
// misbehaves/panics.
extern "C" uint32_t HLE_VIGetTvFormat_801bacd8()
{
    // VI_NTSC = 0, VI_PAL = 1, VI_MPAL = 2
    RT_LOG(RT_TAG_OS) << "HLE_VIGetTvFormat_801bacd8 called: returning " << ::GuestRegion::CurrentFacts().viTvFormat
                      << std::endl;
    return ::GuestRegion::CurrentFacts().viTvFormat;
}

OPGA_PLATFORM(0x80230304 /*mkw:801B2DE0*/, SIInit_801b2de0);
OPGA_PLATFORM(0x80231100 /*mkw:801B3ACC*/, HLE_SISetSamplingRate_801b3acc);

// OS____InitMemoryProtection (0x801A7DFC): real version touches MMU/MMIO we don't emulate;
// no-op and return success so boot doesn't stall.
extern "C" uint32_t OS____InitMemoryProtection_801a7dfc(uint32_t r3, uint32_t r4, uint32_t r5, uint32_t r6, uint32_t r7, uint32_t r8)
{
    RT_LOG(RT_TAG_OS) << "OS____InitMemoryProtection_801a7dfc called (stubbed): r3=0x" << std::hex << r3 << std::dec << std::endl;

    return 0;
}

OPGA_PLATFORM(0x801FAC88 /*mkw:801A7DFC*/, OS____InitMemoryProtection_801a7dfc);

// OSGetConsoleType: always a retail console. GOQEAF's own function (801F5674) returns BootInfo consoleType
// (0x8000002C, seeded by system_bridge.cpp) and 0x10000002 (a dev kit) when that is 0. A production GameCube is
// OS_CONSOLE_RETAIL3 (0x00000003, aurora include/dolphin/os.h); the Wii recompilations returned 0x21.
extern "C" uint32_t OS__GetConsoleType_8019f33c(uint32_t /*r4*/, uint32_t /*r5*/, uint32_t /*r6*/,
                                                uint32_t /*r7*/, uint32_t /*r8*/, uint32_t /*r31*/)
{
    constexpr uint32_t kRetailConsoleType = 0x00000003u;  // OS_CONSOLE_RETAIL3
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true)) {
        RT_LOG(RT_TAG_OS) << "OSGetConsoleType: returning 0x" << std::hex << kRetailConsoleType << std::dec
                          << " (retail)" << std::endl;
    }
    return kRetailConsoleType;
}

// Register the function
OPGA_PLATFORM(0x801F5674 /*mkw:8019F33C*/, OS__GetConsoleType_8019f33c);

// OSGetResetCode (0x801a8a50): real version reads MMIO 0xCC003024; we always report
// Cold Boot (0).
extern "C" uint32_t OSGetResetCode_801a8a50()
{
    // Log occasionally just to track boot flow
    static bool logged = false;
    if (!logged) {
        RT_LOG(RT_TAG_OS) << "OSGetResetCode_801a8a50 called: returning 0 (Cold Boot)" << std::endl;
        logged = true;
    }
    return 0; 
}

// Register the function
OPGA_PLATFORM(0x801FB2E0 /*mkw:801A8A50*/, OSGetResetCode_801a8a50);

// __OSInitSTM and its STM globals are gone: STM (/dev/stm/*) is an IOS device, and GOQEAF's 2004 GameCube OS has
// no IOS (main.dol has no "/dev/" string; its only "stm" strings are CRI ADX/Sofdec stream messages).


extern "C" void OS____PSInit_801a04a0()
{
    RT_LOG(RT_TAG_OS) << "OS____PSInit_801a04a0 called (stubbed)" << std::endl;
}

OPGA_PLATFORM(0x801F5F84 /*mkw:801A04A0*/, OS____PSInit_801a04a0);



// __init_hardware (GOQEAF 80003400, called by __start at 80003158) keeps running translated: it sets MSR.FP and calls
// __OSPSInit 801f5f84 and __OSCacheInit 801f707c (both stubbed above / in os_cache.cpp) and __OSFPRInit 801f554c,
// which the MKWii no-op stub would have skipped.


// PPC SPR (Special Purpose Register) access stubs; these registers don't exist on x86 so
// each one just logs and no-ops.

// Each PPC_NATIVE_OVERRIDE_VOID line stays written out per stub (not looped) because the
// translator text-scans them to decide which addresses to skip translating.
#define PPC_SPR_STUB_BODY(name, message) \
    extern "C" void name() { RT_LOG(RT_TAG_OS) << message << std::endl; }

// PPCMfhid0 801f5448 / PPCMthid0 801f5450 run translated (ctx->hid0): the MKWii stubs were void, so PPCMfhid0
// left r3 unset for its caller PPCDisableSpeculation (801f5528), and PPCMthid0 dropped the write.
// PPCMtdec 801f5468 runs translated (shadow DEC write). The MKWii stub pumped OS_HLE_ProcessAlarms from inside
// OSAlarm's SetTimer (callers 801f61d8..801f6618); GOQEAF's alarms are serviced by OS_HLE_ProcessAlarmsDeferred.

extern "C" void PPCSync_8012e59c()
{
    // PowerPC `sync`. Translated guest code runs on one host thread at a time
    // and the runtime's own cross-thread state uses C++ atomics, so there is no
    // guest-visible reordering for this barrier to prevent.
}
OPGA_PLATFORM(0x801F5470 /*mkw:8012E59C*/, PPCSync_8012e59c);

PPC_SPR_STUB_BODY(PPCMtmmcr0_8012e5b8, "PPCMtmmcr0 called (stubbed) - Move To MMCR0")
OPGA_PLATFORM(0x801F548C /*mkw:8012E5B8*/, PPCMtmmcr0_8012e5b8);

PPC_SPR_STUB_BODY(PPCMtmmcr1_8012e5c0, "PPCMtmmcr1 called (stubbed) - Move To MMCR1")
OPGA_PLATFORM(0x801F5494 /*mkw:8012E5C0*/, PPCMtmmcr1_8012e5c0);

PPC_SPR_STUB_BODY(PPCMtpmc1_8012e5c8, "PPCMtpmc1 called (stubbed) - Move To PMC1")
OPGA_PLATFORM(0x801F549C /*mkw:8012E5C8*/, PPCMtpmc1_8012e5c8);

PPC_SPR_STUB_BODY(PPCMtpmc2_8012e5d0, "PPCMtpmc2 called (stubbed) - Move To PMC2")
OPGA_PLATFORM(0x801F54A4 /*mkw:8012E5D0*/, PPCMtpmc2_8012e5d0);

PPC_SPR_STUB_BODY(PPCMtpmc3_8012e5d8, "PPCMtpmc3 called (stubbed) - Move To PMC3")
OPGA_PLATFORM(0x801F54AC /*mkw:8012E5D8*/, PPCMtpmc3_8012e5d8);

PPC_SPR_STUB_BODY(PPCMtpmc4_8012e5e0, "PPCMtpmc4 called (stubbed) - Move To PMC4")
OPGA_PLATFORM(0x801F54B4 /*mkw:8012E5E0*/, PPCMtpmc4_8012e5e0);

extern "C" uint32_t PPCMfhid2_8012e630_impl()
{
    if (CpuContext* cpu = TryGetCpuContext()) {
        if (cpu->hid2 == 0) {
            cpu->hid2 = 0x10000000u;
        }
        return cpu->hid2;
    }
    return 0x10000000u;
}
// HID2.LCE (0x10000000) is reported set: the locked cache is always usable here (LCEnable is a stub, the
// 16 KiB at 0xE0000000 is always mapped). THPVideoDecode checks it first and fails with error 0x1C without it.
OPGA_PLATFORM(0x801F5504 /*mkw:8012E630*/, PPCMfhid2_8012e630_impl);

extern "C" void PPCMthid2_8012e638(CpuContext* ctx)
{
    CpuContext* cpu = ctx ? ctx : &GetPersistentCpuContext();
    cpu->hid2 = cpu->gpr[3];

    static std::atomic<int> logCount{0};
    if (logCount.fetch_add(1) < 4) {
        RT_LOG(RT_TAG_OS) << "PPCMthid2 set HID2=0x" << std::hex << cpu->hid2 << std::dec << std::endl;
    }
}
OPGA_PLATFORM(0x801F550C /*mkw:8012E638*/, PPCMthid2_8012e638);

// PPCMfwpar is not in GOQEAF (dead-stripped): PPCMthid2 801f550c is followed directly by PPCMtwpar 801f5514.

PPC_SPR_STUB_BODY(PPCMtwpar_8012e64c,
                  "PPCMtwpar called (stubbed) - Move To Write Pipe Address Register")
OPGA_PLATFORM(0x801F5514 /*mkw:8012E64C*/, PPCMtwpar_8012e64c);

PPC_SPR_STUB_BODY(PPCDisableSpeculation_8012e654, "PPCDisableSpeculation called (stubbed)")
OPGA_PLATFORM(0x801F551C /*mkw:8012E654*/, PPCDisableSpeculation_8012e654);

// PPCMthid4 is gone: HID4 is a Broadway (Wii) register. GOQEAF's PPCArch.o (801f5438-801f5548) has no HID4 access.
