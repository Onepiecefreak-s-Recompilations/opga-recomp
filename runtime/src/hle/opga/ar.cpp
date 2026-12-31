// GameCube ARAM (AR / ARQ) for GOQEAF, on aurora's ARAM buffer.
//
// The GameCube's 16 MiB of ARAM is not CPU-addressable: the game moves data between MEM1 and ARAM through the AR DMA
// registers (0xCC005000-0xCC00503F). aurora (aurora::os, lib/dolphin/AR.cpp) owns the host buffer (sized by
// AuroraConfig.mem2Size = ARAM_DEFAULT_SIZE in main.cpp); this file replaces the game's register-level AR functions
// so that buffer is the ARAM.
//
//   ARInit         80207514  sets the SDK globals the way the game's own ARInit does, minus the hardware (no
//                            interrupt handler, no __ARChecksize probe): 16 MiB of ARAM, allocation starts at 0x4000;
//                            like __ARChecksize (80208E64), it also stores the size to the OS global 0x800000D0.
//   ARStartDMA     80207424  copies between MEM1 and ARAM at once, then calls the DMA callback (ARRegisterDMACallback,
//                            r13-0x7338) as the DMA-complete interrupt (__ARHandler 802075E8) would.
//   ARGetDMAStatus 802073E8  0: no DMA is ever in flight.
//   ARQPostRequest 802090C4  fills the request as GOQEAF does (no priority store; a null callback becomes
//                            __ARQCallbackHack 80208F84) and copies the whole transfer at once, then calls the
//                            request's callback. The SDK moves low-priority requests in ARQ-chunk steps, one per DMA
//                            interrupt; completing each step synchronously would recurse once per chunk.
// ARQInit, ARAlloc, ARFree, ARGetSize and ARGetBaseAddress run translated: they only touch the globals below.
//
// GOQEAF globals (r13 = 0x803FFDA0; vault entities/main-dol-layout, "ARAM"):
//   r13-0x731C 0x803F8A84 __AR_init_flag      r13-0x7338 0x803F8A68 __AR_Callback
//   r13-0x7328 0x803F8A78 __AR_StackPointer   r13-0x7324 0x803F8A7C __AR_FreeBlocks
//   r13-0x7320 0x803F8A80 __AR_BlockLength    r13-0x7334 0x803F8A6C __AR_Size (ARGetSize 802075E0)
//   r13-0x7330 0x803F8A70 internal size       r13-0x732C 0x803F8A74 expansion size (both written by __ARChecksize)
#include "hle_stubs.h"
#include "memory.h"
#include "mods/mod_ram.h"
#include "ppc_runtime.h"
#include "runtime_log.h"

#include <dolphin/ar.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

constexpr uint32_t kArInitFlag = 0x803F8A84u;
constexpr uint32_t kArCallback = 0x803F8A68u;
constexpr uint32_t kArStackPointer = 0x803F8A78u;
constexpr uint32_t kArFreeBlocks = 0x803F8A7Cu;
constexpr uint32_t kArBlockLength = 0x803F8A80u;
constexpr uint32_t kArSize = 0x803F8A6Cu;
constexpr uint32_t kArInternalSize = 0x803F8A70u;
constexpr uint32_t kArExpansionSize = 0x803F8A74u;
constexpr uint32_t kOsAramSize = 0x800000D0u;       // __ARChecksize stores to 0xC00000D0 (80208E64 / 80208E68)
constexpr uint32_t kArqCallbackHack = 0x80208F84u;  // __ARQCallbackHack: blr

constexpr uint32_t kArStackStart = 0x4000u;  // ARInit's return value and ARGetBaseAddress (802075D8)
constexpr uint32_t kDirMramToAram = 0u;       // ARAM_DIR_MRAM_TO_ARAM / ARQ_TYPE_MRAM_TO_ARAM

uint8_t* g_aram = nullptr;
uint32_t g_aramSize = 0;

// The aurora allocator's block table: the game keeps its own (r13-0x7320), aurora only needs somewhere to write.
std::array<u32, 1> g_auroraBlockTable{};

bool EnsureAram() {
    if (g_aram) return true;
    ::ARInit(g_auroraBlockTable.data(), static_cast<u32>(g_auroraBlockTable.size()));
    g_aram = static_cast<uint8_t*>(::ARGetStorageAddress());
    g_aramSize = ::ARGetSize();
    if (!g_aram || g_aramSize == 0) {
        RT_LOG(RT_TAG_HLE) << "ARAM: aurora has no ARAM buffer (its configured ARAM size is 0, main.cpp); AR transfers fail"
                           << std::endl;
        return false;
    }
    RT_LOG(RT_TAG_HLE) << "ARAM: " << (g_aramSize >> 20) << " MiB at host " << static_cast<void*>(g_aram)
                       << std::endl;
    return true;
}

// Main-memory side of a transfer: the SDK passes cached or physical MEM1 addresses; the DMA uses the low 26 bits.
uint8_t* MainMemory(uint32_t address, uint32_t length) {
    const uint32_t cached = 0x80000000u | (address & 0x01FFFFFFu);
    if (!Memory::Contains(cached, length)) return nullptr;
    return static_cast<uint8_t*>(Memory::GetPointer(cached, length));
}

uint8_t* AramMemory(uint32_t aramAddress, uint32_t length) {
    if (!EnsureAram() || aramAddress > g_aramSize || length > g_aramSize - aramAddress) return nullptr;
    return g_aram + aramAddress;
}

// Transfer log: the first eight transfers, then every 256th, with running totals per direction.
std::atomic<uint64_t> g_transfers{0};
std::atomic<uint64_t> g_bytesToAram{0};
std::atomic<uint64_t> g_bytesFromAram{0};

void LogTransfer(const char* via, uint32_t type, uint32_t mainAddress, uint32_t aramAddress, uint32_t length) {
    const uint64_t n = ++g_transfers;
    if (type == kDirMramToAram) g_bytesToAram += length; else g_bytesFromAram += length;
    if (n <= 8 || (n % 256) == 0) {
        RT_LOGF(RT_TAG_HLE,
                "ARAM: %s #%llu %s main 0x%08X aram 0x%08X length 0x%X (total MEM1->ARAM 0x%llX, ARAM->MEM1 0x%llX)\n",
                via, static_cast<unsigned long long>(n), type == kDirMramToAram ? "MEM1->ARAM" : "ARAM->MEM1",
                mainAddress, aramAddress, length, static_cast<unsigned long long>(g_bytesToAram.load()),
                static_cast<unsigned long long>(g_bytesFromAram.load()));
    }
}

bool Transfer(uint32_t type, uint32_t mainAddress, uint32_t aramAddress, uint32_t length) {
    if (length == 0) return true;
    uint8_t* main = MainMemory(mainAddress, length);
    uint8_t* aram = AramMemory(aramAddress, length);
    if (!main || !aram) {
        RT_LOGF(RT_TAG_HLE, "ARAM: transfer out of range (type %u, main 0x%08X, aram 0x%08X, length 0x%X)\n", type,
                mainAddress, aramAddress, length);
        return false;
    }
    if (mods::modram::test::Enabled()) {
        // OPGA_TEST_MODRAM=1: the transfer is staged in mod RAM on its way (mods/mod_ram.h).
        const uint8_t* from = type == kDirMramToAram ? main : aram;
        std::vector<uint8_t> staged(from, from + length);
        mods::modram::test::StageThrough("arq", staged.data(), staged.size());
        std::memcpy(type == kDirMramToAram ? aram : main, staged.data(), length);
        return true;
    }
    if (type == kDirMramToAram) {
        std::memcpy(aram, main, length);
    } else {
        std::memcpy(main, aram, length);
    }
    return true;
}

void InvokeGuestCallback(uint32_t callback, bool passArgument, uint32_t argument) {
    if (callback == 0 || !TranslatedFunctionRegistry::FindByAddressPtr(callback)) return;
    auto& cpu = GetPersistentCpuContext();
    if (passArgument) cpu.gpr[3] = argument;
    InvokeIndirectCpu(callback, &cpu);
}

} // namespace

// u32 ARInit(u32* stack_index_addr, u32 num_entries)
extern "C" uint32_t ARInit_HLE_80207514(uint32_t stackIndexAddr, uint32_t numEntries) {
    if (Memory::Read32(kArInitFlag) == 1u) return kArStackStart;
    EnsureAram();
    Memory::Write32(kArCallback, 0);
    Memory::Write32(kArFreeBlocks, numEntries);
    Memory::Write32(kArStackPointer, kArStackStart);
    Memory::Write32(kArBlockLength, stackIndexAddr);
    Memory::Write32(kArSize, g_aramSize);
    Memory::Write32(kArInternalSize, g_aramSize);
    Memory::Write32(kArExpansionSize, 0);
    Memory::Write32(kOsAramSize, g_aramSize);
    Memory::Write32(kArInitFlag, 1);
    return kArStackStart;
}
OPGA_PLATFORM(0x80207514, ARInit_HLE_80207514);

// void ARStartDMA(u32 type, u32 mainmem_addr, u32 aram_addr, u32 length)
extern "C" void ARStartDMA_HLE_80207424(uint32_t type, uint32_t mainAddress, uint32_t aramAddress, uint32_t length) {
    if (Transfer(type, mainAddress, aramAddress, length)) LogTransfer("ARStartDMA", type, mainAddress, aramAddress, length);
    InvokeGuestCallback(Memory::Read32(kArCallback), false, 0);
}
OPGA_PLATFORM(0x80207424, ARStartDMA_HLE_80207424);

// u32 ARGetDMAStatus(void)
extern "C" uint32_t ARGetDMAStatus_HLE_802073e8() { return 0; }
OPGA_PLATFORM(0x802073E8, ARGetDMAStatus_HLE_802073e8);

// void ARQPostRequest(ARQRequest* request, u32 owner, u32 type, u32 priority, u32 source, u32 dest, u32 length,
//                     ARQCallback callback)
// ARQRequest: next +0x0, owner +0x4, type +0x8, priority +0xC, source +0x10, dest +0x14, length +0x18,
// callback +0x1C. GOQEAF stores every field but priority, and a null callback as __ARQCallbackHack. MRAM -> ARAM: source = main memory, dest = ARAM; ARAM -> MRAM the other way round.
extern "C" void ARQPostRequest_HLE_802090c4(uint32_t request, uint32_t owner, uint32_t type, uint32_t priority,
                                            uint32_t source, uint32_t dest, uint32_t length, uint32_t callback) {
    (void)priority;  // decides only the queue (hi / lo) in the SDK; every transfer here completes at once
    if (callback == 0) callback = kArqCallbackHack;
    if (request != 0 && Memory::Contains(request, 0x20)) {
        Memory::Write32(request + 0x00u, 0);
        Memory::Write32(request + 0x04u, owner);
        Memory::Write32(request + 0x08u, type);
        Memory::Write32(request + 0x10u, source);
        Memory::Write32(request + 0x14u, dest);
        Memory::Write32(request + 0x18u, length);
        Memory::Write32(request + 0x1Cu, callback);
    }
    const uint32_t mainAddress = type == kDirMramToAram ? source : dest;
    const uint32_t aramAddress = type == kDirMramToAram ? dest : source;
    if (Transfer(type, mainAddress, aramAddress, length)) LogTransfer("ARQPostRequest", type, mainAddress, aramAddress, length);
    InvokeGuestCallback(callback, true, request);
}
OPGA_PLATFORM(0x802090C4, ARQPostRequest_HLE_802090c4);

// Host view of ARAM for the GameCube AX mixer (hle/audio/ax_gc.cpp): the DSP accelerator reads voice samples from it.
extern "C" uint8_t* OPGA_AramHost(uint32_t* size)
{
    if (!EnsureAram()) {
        if (size) *size = 0;
        return nullptr;
    }
    if (size) *size = g_aramSize;
    return g_aram;
}
