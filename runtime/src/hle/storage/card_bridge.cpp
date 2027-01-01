// GameCube memory card bridge on aurora::card. See include/hle/card_bridge.h for the guest layouts and the model.
#include "hle/card_bridge.h"

#include "memory.h"
#include "runtime_log.h"

#include <aurora/card.h>
#include <dolphin/card.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>

namespace CardBridge {
namespace {

constexpr uint32_t kDiskIdAddr = 0x80000000u;  // DVDDiskID: gameName[4], company[2]

constexpr int32_t kBusy = -1;
constexpr int32_t kIoError = -5;
constexpr int32_t kExist = -7;
constexpr int32_t kNoEnt = -8;
constexpr int32_t kInsSpace = -9;
constexpr int32_t kNameTooLong = -12;
constexpr int32_t kSectorAlign = 0x200;   // CARDReadAsync's offset / length granularity (8020FB14)
constexpr int32_t kCardSector = 0x2000;   // the card's sector size (aurora's GCI folder reports 8 KiB)
constexpr int32_t kMaxFileNo = 0x7F;      // CARD_MAX_FILE

bool g_initialized = false;
// Attached as GOQEAF's __CARDMountCallback 8020E2EC leaves a slot: a mount detaches it again only on NOCARD (-3) or
// IOERROR (-5); after BROKEN (-6) or ENCODING (-13) it stays attached so CARDCheck / CARDFormat can repair it.
std::array<bool, 2> g_mounted{};
// __CARDBlock[chan].result: 0 (BSS) until CARDInit 8020ADC8 stores CARD_RESULT_NOCARD.
std::array<int32_t, 2> g_result{kReady, kReady};
// The CARD file name of each open file number (CARDOpen / CARDCreate), for the file observer.
std::map<std::pair<int32_t, int32_t>, std::string> g_names;
std::array<char, 5> g_game{};
std::array<char, 3> g_maker{};
FileObserver g_observer = nullptr;
bool g_failWrites = false;

bool ValidChannel(int32_t chan) { return chan == 0 || chan == 1; }

bool GuestRange(uint32_t addr, uint32_t length) { return addr != 0 && Memory::Contains(addr, length == 0 ? 1 : length); }

// A guest C string (CARD file names are at most 32 bytes).
std::string GuestString(uint32_t addr, uint32_t maxLength = 32) {
    std::string out;
    if (addr == 0) return out;
    for (uint32_t i = 0; i < maxLength && Memory::Contains(addr + i, 1); ++i) {
        const char c = static_cast<char>(Memory::Read8(addr + i));
        if (c == '\0') break;
        out.push_back(c);
    }
    return out;
}

CARDFileInfo ReadFileInfo(uint32_t addr) {
    CARDFileInfo info{};
    info.chan = static_cast<s32>(Memory::Read32(addr + 0x0u));
    info.fileNo = static_cast<s32>(Memory::Read32(addr + 0x4u));
    info.offset = static_cast<s32>(Memory::Read32(addr + 0x8u));
    info.length = static_cast<s32>(Memory::Read32(addr + 0xCu));
    info.iBlock = Memory::Read16(addr + 0x10u);
    return info;
}

// The SDK's CARDOpen / CARDCreate set chan, fileNo, offset (0) and iBlock; length is the caller's.
void WriteOpenedFileInfo(uint32_t addr, const CARDFileInfo& info) {
    Memory::Write32(addr + 0x0u, static_cast<uint32_t>(info.chan));
    Memory::Write32(addr + 0x4u, static_cast<uint32_t>(info.fileNo));
    Memory::Write32(addr + 0x8u, static_cast<uint32_t>(info.offset));
    Memory::Write16(addr + 0x10u, info.iBlock);
}

void ReadStat(uint32_t addr, CARDStat& stat) {
    std::memset(&stat, 0, sizeof(stat));
    for (uint32_t i = 0; i < CARD_FILENAME_MAX; ++i) stat.fileName[i] = static_cast<char>(Memory::Read8(addr + i));
    stat.length = Memory::Read32(addr + 0x20u);
    stat.time = Memory::Read32(addr + 0x24u);
    for (uint32_t i = 0; i < 4; ++i) stat.gameName[i] = Memory::Read8(addr + 0x28u + i);
    for (uint32_t i = 0; i < 2; ++i) stat.company[i] = Memory::Read8(addr + 0x2Cu + i);
    stat.bannerFormat = Memory::Read8(addr + 0x2Eu);
    stat.iconAddr = Memory::Read32(addr + 0x30u);
    stat.iconFormat = Memory::Read16(addr + 0x34u);
    stat.iconSpeed = Memory::Read16(addr + 0x36u);
    stat.commentAddr = Memory::Read32(addr + 0x38u);
    stat.offsetBanner = Memory::Read32(addr + 0x3Cu);
    stat.offsetBannerTlut = Memory::Read32(addr + 0x40u);
    for (uint32_t i = 0; i < CARD_ICON_MAX; ++i) stat.offsetIcon[i] = Memory::Read32(addr + 0x44u + i * 4u);
    stat.offsetIconTlut = Memory::Read32(addr + 0x64u);
    stat.offsetData = Memory::Read32(addr + 0x68u);
}

void WriteStat(uint32_t addr, const CARDStat& stat) {
    for (uint32_t i = 0; i < CARD_FILENAME_MAX; ++i) Memory::Write8(addr + i, static_cast<uint8_t>(stat.fileName[i]));
    Memory::Write32(addr + 0x20u, stat.length);
    Memory::Write32(addr + 0x24u, stat.time);
    for (uint32_t i = 0; i < 4; ++i) Memory::Write8(addr + 0x28u + i, stat.gameName[i]);
    for (uint32_t i = 0; i < 2; ++i) Memory::Write8(addr + 0x2Cu + i, stat.company[i]);
    Memory::Write8(addr + 0x2Eu, stat.bannerFormat);
    Memory::Write32(addr + 0x30u, stat.iconAddr);
    Memory::Write16(addr + 0x34u, stat.iconFormat);
    Memory::Write16(addr + 0x36u, stat.iconSpeed);
    Memory::Write32(addr + 0x38u, stat.commentAddr);
    Memory::Write32(addr + 0x3Cu, stat.offsetBanner);
    Memory::Write32(addr + 0x40u, stat.offsetBannerTlut);
    for (uint32_t i = 0; i < CARD_ICON_MAX; ++i) Memory::Write32(addr + 0x44u + i * 4u, stat.offsetIcon[i]);
    Memory::Write32(addr + 0x64u, stat.offsetIconTlut);
    Memory::Write32(addr + 0x68u, stat.offsetData);
}

// What a slot answers before an operation starts, as GOQEAF's __CARDGetControlBlock 8020AEB4 does: a bad channel
// or no CARDInit yet (disk ID unset, 8020AEF0-8020AEFC) -> FATAL_ERROR, an unattached slot -> NOCARD.
int32_t SlotError(int32_t chan) {
    if (!ValidChannel(chan) || !g_initialized) return kFatalError;
    if (!g_mounted[chan]) return kNoCard;
    return kReady;
}

// A synchronous call's result also becomes the slot's result code (__CARDPutControlBlock 8020AF6C).
int32_t Settle(int32_t chan, int32_t result) {
    g_result[chan] = result;
    return result;
}

// An "Async" call: the final result goes to the slot's result code; the return value is READY once started.
int32_t Finish(int32_t chan, int32_t result) {
    g_result[chan] = result;
    return kReady;
}

// Tells the observer about a finished read or write of a named file.
void Observe(const CARDFileInfo& info, uint32_t bufferAddr, int32_t length, int32_t offset, int32_t result, bool write) {
    if (g_observer == nullptr) return;
    const auto found = g_names.find({info.chan, info.fileNo});
    if (found == g_names.end()) return;
    char stem[64]{};
    const size_t size = aurora_card_gci_filename(g_game.data(), g_maker.data(), found->second.c_str(), stem, sizeof(stem));
    std::string gciStem = size > 0 ? std::string(stem) : found->second;
    if (gciStem.size() > 4 && gciStem.compare(gciStem.size() - 4, 4, ".gci") == 0) gciStem.resize(gciStem.size() - 4);
    FileEvent event;
    event.chan = info.chan;
    event.fileName = found->second.c_str();
    event.gciStem = gciStem.c_str();
    event.data = length > 0 && GuestRange(bufferAddr, static_cast<uint32_t>(length))
                     ? Memory::GetPointer(bufferAddr, static_cast<size_t>(length))
                     : nullptr;
    event.length = length;
    event.offset = offset;
    event.result = result;
    event.write = write;
    g_observer(event);
}

void LogResult(const char* what, int32_t chan, int32_t result, const std::string& detail = {}) {
    RT_LOGF(RT_TAG_HLE, "CARD: %s slot %c%s%s -> %d\n", what, chan == 0 ? 'A' : 'B', detail.empty() ? "" : " ",
            detail.c_str(), result);
}

} // namespace

void Init() {
    if (g_initialized) return;
    char game[5]{};
    char maker[3]{};
    for (uint32_t i = 0; i < 4; ++i) game[i] = static_cast<char>(Memory::Read8(kDiskIdAddr + i));
    for (uint32_t i = 0; i < 2; ++i) maker[i] = static_cast<char>(Memory::Read8(kDiskIdAddr + 4u + i));
    ::CARDInit(game, maker);
    for (uint32_t i = 0; i < 4; ++i) g_game[i] = game[i];
    for (uint32_t i = 0; i < 2; ++i) g_maker[i] = maker[i];
    g_names.clear();
    if (const char* fail = std::getenv("OPGA_TEST_CARD_WRITE_FAIL"); fail != nullptr && fail[0] == '1') g_failWrites = true;
    g_initialized = true;
    g_mounted = {};
    g_result = {kNoCard, kNoCard};
    RT_LOGF(RT_TAG_HLE, "CARD: initialized for %s%s (aurora GCI folders)\n", game, maker);
}

bool Initialized() { return g_initialized; }

int32_t ProbeEx(int32_t chan, uint32_t memSizeAddr, uint32_t sectorSizeAddr) {
    if (!ValidChannel(chan)) return kFatalError;
    // GOQEAF's CARDProbeEx works without CARDInit; aurora has no card object before CARDInit, so this answers NOCARD.
    // GOQEAF calls CARDInit (802E4884, from 8007F018 via 802E6654) before the main loop's first probe.
    if (!g_initialized) return kNoCard;
    s32 memSize = 0;
    s32 sectorSize = 0;
    const int32_t result = ::CARDProbeEx(chan, &memSize, &sectorSize);
    if (result == kReady) {
        if (GuestRange(memSizeAddr, 4)) Memory::Write32(memSizeAddr, static_cast<uint32_t>(memSize));
        if (GuestRange(sectorSizeAddr, 4)) Memory::Write32(sectorSizeAddr, static_cast<uint32_t>(sectorSize));
    }
    return result;
}

int32_t MountAsync(int32_t chan) {
    if (!ValidChannel(chan)) return kFatalError;
    if (!g_initialized) return kNoCard;
    const int32_t probe = ::CARDProbeEx(chan, nullptr, nullptr);
    if (probe != kReady) {
        g_result[chan] = probe;
        LogResult("mount", chan, probe);
        return probe;
    }
    const int32_t result = ::CARDCheck(chan);
    g_mounted[chan] = result != kNoCard && result != kIoError;
    LogResult("mount", chan, result);
    return Finish(chan, result);
}

int32_t Unmount(int32_t chan) {
    if (!ValidChannel(chan) || !g_initialized) return kFatalError;  // __CARDGetControlBlock's disk-ID check
    if (!g_mounted[chan]) return kNoCard;
    g_mounted[chan] = false;
    g_result[chan] = kNoCard;
    return kReady;
}

int32_t ResultCode(int32_t chan) {
    if (!ValidChannel(chan)) return kFatalError;
    return g_result[chan];
}

int32_t CheckExAsync(int32_t chan, uint32_t xferBytesAddr) {
    if (const int32_t error = SlotError(chan); error != kReady) return error;
    if (GuestRange(xferBytesAddr, 4)) Memory::Write32(xferBytesAddr, 0);
    return Finish(chan, ::CARDCheck(chan));
}

int32_t FormatAsync(int32_t chan) {
    if (const int32_t error = SlotError(chan); error != kReady) return error;
    const int32_t result = ::CARDFormat(chan);
    LogResult("format", chan, result);
    return Finish(chan, result);
}

int32_t FreeBlocks(int32_t chan, uint32_t bytesNotUsedAddr, uint32_t filesNotUsedAddr) {
    if (const int32_t error = SlotError(chan); error != kReady) return error;
    s32 bytes = 0;
    s32 files = 0;
    const int32_t result = ::CARDFreeBlocks(chan, &bytes, &files);
    if (result == kReady) {
        if (GuestRange(bytesNotUsedAddr, 4)) Memory::Write32(bytesNotUsedAddr, static_cast<uint32_t>(bytes));
        if (GuestRange(filesNotUsedAddr, 4)) Memory::Write32(filesNotUsedAddr, static_cast<uint32_t>(files));
    }
    return Settle(chan, result);
}

int32_t Open(int32_t chan, uint32_t fileNameAddr, uint32_t fileInfoAddr) {
    if (!GuestRange(fileInfoAddr, kFileInfoSize)) return kFatalError;
    // GOQEAF's CARDOpen marks the file info closed before any check (li r0,-1 / stw r0,0(r5) at 8020F36C / 8020F388).
    Memory::Write32(fileInfoAddr + 0x0u, static_cast<uint32_t>(-1));
    if (const int32_t error = SlotError(chan); error != kReady) return error;
    const std::string name = GuestString(fileNameAddr);
    CARDFileInfo info{};
    const int32_t result = ::CARDOpen(chan, name.c_str(), &info);
    if (result == kReady) {
        info.offset = 0;
        WriteOpenedFileInfo(fileInfoAddr, info);
        g_names[{info.chan, info.fileNo}] = name;
    }
    LogResult("open", chan, result, '"' + name + '"');
    return Settle(chan, result);
}

int32_t Close(uint32_t fileInfoAddr) {
    if (!GuestRange(fileInfoAddr, kFileInfoSize)) return kFatalError;
    CARDFileInfo info = ReadFileInfo(fileInfoAddr);
    if (const int32_t error = SlotError(info.chan); error != kReady) return error;
    // GOQEAF's CARDClose marks the file info closed and returns READY for any valid, attached channel
    // (8020F4AC-8020F4BC); aurora's own close result (NOFILE for a handle it does not know) is only logged.
    Memory::Write32(fileInfoAddr + 0x0u, static_cast<uint32_t>(-1));
    if (const int32_t result = ::CARDClose(&info); result != kReady) {
        LogResult("close (aurora)", info.chan, result, "file " + std::to_string(info.fileNo));
    }
    return Settle(info.chan, kReady);
}

int32_t CreateAsync(int32_t chan, uint32_t fileNameAddr, uint32_t size, uint32_t fileInfoAddr) {
    // GOQEAF checks the name length before anything else (strlen > 32 -> NAMETOOLONG, 8020F634-8020F640).
    const std::string name = GuestString(fileNameAddr, CARD_FILENAME_MAX + 1);
    if (name.size() > CARD_FILENAME_MAX) return kNameTooLong;
    if (const int32_t error = SlotError(chan); error != kReady) return error;
    if (!GuestRange(fileInfoAddr, kFileInfoSize)) return kFatalError;
    CARDFileInfo info{};
    const int32_t result = ::CARDCreate(chan, name.c_str(), size, &info);
    if (result == kReady) {
        info.offset = 0;
        WriteOpenedFileInfo(fileInfoAddr, info);
        g_names[{info.chan, info.fileNo}] = name;
    }
    LogResult("create", chan, result, '"' + name + "\" size " + std::to_string(size));
    // GOQEAF's CARDCreateAsync 8020F60C finds these before it starts and returns them without calling the callback:
    // EXIST / NOENT / INSSPACE through __CARDPutControlBlock (result code set); FATAL_ERROR for a bad size after
    // __CARDGetControlBlock stored BUSY (8020AF30-8020AF34) and without a Put, so the result code stays BUSY.
    if (result == kExist || result == kNoEnt || result == kInsSpace) return Settle(chan, result);
    if (result == kFatalError) {
        g_result[chan] = kBusy;
        return kFatalError;
    }
    return Finish(chan, result);
}

int32_t DeleteAsync(int32_t chan, uint32_t fileNameAddr) {
    if (const int32_t error = SlotError(chan); error != kReady) return error;
    const std::string name = GuestString(fileNameAddr);
    const int32_t result = ::CARDDelete(chan, name.c_str());
    LogResult("delete", chan, result, '"' + name + '"');
    return Finish(chan, result);
}

int32_t ReadAsync(uint32_t fileInfoAddr, uint32_t bufferAddr, int32_t length, int32_t offset) {
    // CARDReadAsync 8020FB14 tests offset and length first (multiples of 0x200, else FATAL_ERROR, result code
    // unchanged; 8020FB1C-8020FB50), before __CARDSeek takes the control block.
    if (length < 0 || offset < 0 || (length % kSectorAlign) != 0 || (offset % kSectorAlign) != 0) return kFatalError;
    if (!GuestRange(fileInfoAddr, kFileInfoSize)) return kFatalError;
    CARDFileInfo info = ReadFileInfo(fileInfoAddr);
    if (const int32_t error = SlotError(info.chan); error != kReady) return error;
    if (!GuestRange(bufferAddr, static_cast<uint32_t>(length))) return Finish(info.chan, kFatalError);
    const int32_t result = ::CARDRead(&info, Memory::GetPointer(bufferAddr, static_cast<size_t>(length)), length, offset);
    LogResult("read", info.chan, result, "file " + std::to_string(info.fileNo) + " length " + std::to_string(length));
    Observe(info, bufferAddr, length, offset, result, false);
    return Finish(info.chan, result);
}

int32_t WriteAsync(uint32_t fileInfoAddr, uint32_t bufferAddr, int32_t length, int32_t offset) {
    if (!GuestRange(fileInfoAddr, kFileInfoSize)) return kFatalError;
    CARDFileInfo info = ReadFileInfo(fileInfoAddr);
    if (const int32_t error = SlotError(info.chan); error != kReady) return error;
    // CARDWriteAsync 8020FE78: offset and length must be sector multiples, else FATAL_ERROR through
    // __CARDPutControlBlock (result code set), no callback.
    if (length < 0 || offset < 0 || (length % kCardSector) != 0 || (offset % kCardSector) != 0) {
        return Settle(info.chan, kFatalError);
    }
    if (!GuestRange(bufferAddr, static_cast<uint32_t>(length))) return Finish(info.chan, kFatalError);
    // Tests only (SetWriteFailureForTests, OPGA_TEST_CARD_WRITE_FAIL=1): slot A's writes fail and write nothing.
    const int32_t result = g_failWrites && info.chan == 0
                               ? kIoError
                               : ::CARDWrite(&info, Memory::GetPointer(bufferAddr, static_cast<size_t>(length)), length, offset);
    LogResult("write", info.chan, result,
              "file " + std::to_string(info.fileNo) + " length " + std::to_string(length) +
                  (g_failWrites && info.chan == 0 ? " (failed on purpose: OPGA_TEST_CARD_WRITE_FAIL)" : ""));
    Observe(info, bufferAddr, length, offset, result, true);
    return Finish(info.chan, result);
}

int32_t GetStatus(int32_t chan, int32_t fileNo, uint32_t statAddr) {
    if (fileNo < 0 || fileNo >= kMaxFileNo) return kFatalError;  // CARDGetStatus 80210338, before the control block
    if (const int32_t error = SlotError(chan); error != kReady) return error;
    if (!GuestRange(statAddr, kStatSize)) return kFatalError;
    CARDStat stat{};
    const int32_t result = ::CARDGetStatus(chan, fileNo, &stat);
    if (result == kReady) {
        // GOQEAF's 80210140: a file without an icon (iconAddr 0xFFFFFFFF, as a freshly created one is) reports no
        // banner format, icon format or icon speed. GOQEAF's save code 802E3F04 reads these fields.
        if (stat.iconAddr == 0xFFFFFFFFu) {
            stat.bannerFormat = 0;
            stat.iconFormat = 0;
            stat.iconSpeed = 0;
        }
        WriteStat(statAddr, stat);
    }
    return Settle(chan, result);
}

int32_t SetStatusAsync(int32_t chan, int32_t fileNo, uint32_t statAddr) {
    if (!GuestRange(statAddr, kStatSize)) return kFatalError;
    CARDStat stat{};
    ReadStat(statAddr, stat);
    // CARDSetStatusAsync 8021044C: FATAL_ERROR before the control block for a bad file number, an icon address above
    // 0x1FF or a comment address whose sector offset is above 0x1FC0; 0xFFFFFFFF ("none") skips the address checks
    // (80210484-802104A8).
    const bool badIcon = stat.iconAddr != 0xFFFFFFFFu && stat.iconAddr > 0x1FFu;
    const bool badComment = stat.commentAddr != 0xFFFFFFFFu && (stat.commentAddr & 0x1FFFu) > 0x1FC0u;
    if (fileNo < 0 || fileNo >= kMaxFileNo || badIcon || badComment) return kFatalError;
    if (const int32_t error = SlotError(chan); error != kReady) return error;
    const int32_t result = ::CARDSetStatus(chan, fileNo, &stat);
    LogResult("set status", chan, result, "file " + std::to_string(fileNo));
    return Finish(chan, result);
}

void SetFileObserver(FileObserver observer) { g_observer = observer; }

void SetWriteFailureForTests(bool fail) { g_failWrites = fail; }

int32_t FileInfoChannel(uint32_t fileInfoAddr) {
    if (!GuestRange(fileInfoAddr, kFileInfoSize)) return -1;
    return static_cast<int32_t>(Memory::Read32(fileInfoAddr));
}

} // namespace CardBridge
