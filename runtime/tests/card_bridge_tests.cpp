// Memory card bridge (hle/storage/card_bridge.cpp) against aurora::card in a temporary folder: the game's CARD calls
// with guest addresses, from CARDInit to a file written, read back, re-statted and deleted.
#include "hle/card_bridge.h"
#include "memory.h"
#include "system_bridge.h"

#include "test_temp_dir.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>

// memory.cpp's MMIO hooks and fatal path; this test touches only MEM1.
void SystemBridge::DumpCpuState(const CpuContext*) {}
void ShowRuntimeFatalPopup(std::string_view, std::string_view) noexcept { std::abort(); }
extern "C" void GX_HLE_FIFO_WriteFloat(float) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write32(uint32_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write16(uint16_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write8(uint8_t) { std::abort(); }

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr uint32_t kFileName = 0x80100000u;
constexpr uint32_t kFileInfo = 0x80100040u;
constexpr uint32_t kStat = 0x80100080u;
constexpr uint32_t kWords = 0x80100100u;
constexpr uint32_t kWriteBuffer = 0x80102000u;
constexpr uint32_t kReadBuffer = 0x80106000u;
constexpr uint32_t kFileSize = 0x4000u;  // two 8 KiB blocks

void WriteGuestString(uint32_t addr, const char* text) {
    for (uint32_t i = 0;; ++i) {
        Memory::Write8(addr + i, static_cast<uint8_t>(text[i]));
        if (text[i] == '\0') break;
    }
}

int32_t S32(uint32_t addr) { return static_cast<int32_t>(Memory::Read32(addr)); }

std::size_t GciFiles(const std::filesystem::path& folder) {
    std::size_t count = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (entry.path().extension() == ".gci") ++count;
    }
    return count;
}

void Run() {
    using namespace CardBridge;
    // Disc ID for the SDK's game / maker codes.
    WriteGuestString(0x80000000u, "GOQEAF");

    Require(ResultCode(0) == kReady, "the result code before CARDInit is not 0 (GOQEAF's BSS word)");
    Require(Unmount(0) == kFatalError, "unmount before CARDInit did not answer FATAL_ERROR");
    Require(ProbeEx(0, 0, 0) == kNoCard, "a probe before CARDInit found a card");
    Require(Open(0, kFileName, kFileInfo) == kFatalError, "a call before CARDInit did not answer FATAL_ERROR");
    Init();
    Require(Initialized(), "CARDInit did not initialize the bridge");
    Require(ResultCode(0) == kNoCard && ResultCode(1) == kNoCard, "CARDInit did not set the result codes to NOCARD");

    // Slot A exists (aurora creates and formats it on CARDInit), slot B does not.
    Require(ProbeEx(0, kWords, kWords + 4) == kReady, "slot A probe is not READY");
    Require(S32(kWords + 4) == 8192, "slot A sector size is not 8 KiB");
    Require(ProbeEx(1, 0, 0) == kNoCard, "slot B probe found a card");
    Require(Open(0, kFileName, kFileInfo) == kNoCard, "open before mount did not answer NOCARD");

    Require(MountAsync(0) == kReady && ResultCode(0) == kReady, "mounting slot A failed");
    Require(MountAsync(1) == kNoCard && ResultCode(1) == kNoCard, "mounting slot B did not answer NOCARD");
    Require(CheckExAsync(0, kWords) == kReady && ResultCode(0) == kReady, "check of slot A failed");
    Require(FreeBlocks(0, kWords, kWords + 4) == kReady, "CARDFreeBlocks failed");
    const int32_t freeBytes = S32(kWords);
    Require(freeBytes > static_cast<int32_t>(kFileSize), "CARDFreeBlocks reported no room");

    WriteGuestString(kFileName, "opga_test_save");
    Memory::Write32(kFileInfo, 0);
    Require(Open(0, kFileName, kFileInfo) == -4, "opening a missing file did not answer NOFILE");
    Require(S32(kFileInfo) == -1, "a failed open did not mark CARDFileInfo.chan -1");
    Require(ResultCode(0) == -4, "a failed open did not set the result code (NOFILE)");
    Require(Close(kFileInfo) == kFatalError, "closing after a failed open did not answer FATAL_ERROR (chan -1)");
    for (uint32_t i = 0; i < kFileInfoSize; i += 4) Memory::Write32(kFileInfo + i, 0xA5A5A5A5u);
    Require(CreateAsync(0, kFileName, kFileSize, kFileInfo) == kReady && ResultCode(0) == kReady, "create failed");
    Require(S32(kFileInfo) == 0 && S32(kFileInfo + 8) == 0, "create did not fill CARDFileInfo (chan 0, offset 0)");
    Require(Memory::Read16(kFileInfo + 0x10) == 0u, "create did not write CARDFileInfo.iBlock (+0x10) as 0");
    Require(Memory::Read32(kFileInfo + 0xC) == 0xA5A5A5A5u, "create wrote CARDFileInfo.length (+0xC), the caller's field");
    const std::filesystem::path folder = std::filesystem::current_path() / "USA" / "Card A";
    Require(GciFiles(folder) == 1, "create did not write one GCI file");
    Require(CreateAsync(0, kFileName, kFileSize, kWords + 0x20) == -7 && ResultCode(0) == -7,
            "creating an existing file did not return EXIST directly");
    constexpr uint32_t kLongName = 0x80100200u;
    WriteGuestString(kLongName, "a_card_file_name_longer_than_32_c");  // 33 characters
    Require(CreateAsync(0, kLongName, kFileSize, kWords + 0x20) == -12 && ResultCode(0) == -7,
            "a 33-character name did not return NAMETOOLONG with the result code unchanged");
    WriteGuestString(kLongName, "opga_bad_size");
    Require(CreateAsync(0, kLongName, 0x100, kWords + 0x20) == kFatalError && ResultCode(0) == -1,
            "a bad create size did not return FATAL_ERROR leaving the result code BUSY");

    for (uint32_t i = 0; i < kFileSize; ++i) Memory::Write8(kWriteBuffer + i, static_cast<uint8_t>(i * 7u + 3u));
    Require(WriteAsync(kFileInfo, kWriteBuffer, static_cast<int32_t>(kFileSize), 0) == kReady &&
                ResultCode(0) == kReady,
            "write failed");
    Require(WriteAsync(kFileInfo, kWriteBuffer, 0x200, 0) == kFatalError && ResultCode(0) == kFatalError,
            "a write that is not a sector multiple did not answer FATAL_ERROR with the result code set");
    Require(CheckExAsync(0, kWords) == kReady && ResultCode(0) == kReady, "check after the bad write failed");
    Require(ReadAsync(kFileInfo, kReadBuffer, 0x100, 0) == kFatalError && ResultCode(0) == kReady,
            "a read that is not a 0x200 multiple did not answer FATAL_ERROR with the result code unchanged");
    for (uint32_t i = 0; i < kFileSize; ++i) Memory::Write8(kReadBuffer + i, 0);
    Require(ReadAsync(kFileInfo, kReadBuffer, static_cast<int32_t>(kFileSize), 0) == kReady && ResultCode(0) == kReady,
            "read failed");
    for (uint32_t i = 0; i < kFileSize; ++i) {
        Require(Memory::Read8(kReadBuffer + i) == static_cast<uint8_t>(i * 7u + 3u), "read back differs from write");
    }

    const int32_t fileNo = S32(kFileInfo + 4);
    // A freshly created file has no icon (iconAddr 0xFFFFFFFF): GOQEAF's 80210140 reports formats and speed as 0.
    for (uint32_t i = 0x2E; i < 0x38; ++i) Memory::Write8(kStat + i, 0xEE);
    Require(GetStatus(0, fileNo, kStat) == kReady, "CARDGetStatus failed");
    Require(Memory::Read32(kStat + 0x30) == 0xFFFFFFFFu, "a new file does not report iconAddr 0xFFFFFFFF");
    Require(Memory::Read8(kStat + 0x2E) == 0 && Memory::Read16(kStat + 0x34) == 0 && Memory::Read16(kStat + 0x36) == 0,
            "a file without an icon did not report bannerFormat / iconFormat / iconSpeed 0");
    Require(std::string(reinterpret_cast<const char*>(Memory::GetPointer(kStat, 32)), 14) == "opga_test_save",
            "CARDStat file name differs");
    Require(Memory::Read32(kStat + 0x20) == kFileSize, "CARDStat length differs");
    Require(std::string(reinterpret_cast<const char*>(Memory::GetPointer(kStat + 0x28, 4)), 4) == "GOQE",
            "CARDStat game code differs");
    Require(std::string(reinterpret_cast<const char*>(Memory::GetPointer(kStat + 0x2C, 2)), 2) == "AF",
            "CARDStat company differs");
    // The fields CARDSetStatus takes (banner format, icon address / format / speed, comment address) round-trip
    // through the card at their SDK offsets.
    Memory::Write8(kStat + 0x2E, 0x02u);         // bannerFormat
    Memory::Write32(kStat + 0x30, 0x40u);        // iconAddr (GOQEAF's state 6 expects 0x40)
    Memory::Write16(kStat + 0x34, 0x0005u);      // iconFormat
    Memory::Write16(kStat + 0x36, 0x000Au);      // iconSpeed
    Memory::Write32(kStat + 0x38, 0x1234u);      // commentAddr
    Require(SetStatusAsync(0, fileNo, kStat) == kReady && ResultCode(0) == kReady, "CARDSetStatus failed");
    Require(GetStatus(0, 0x7F, kStat + 0x100) == kFatalError, "CARDGetStatus accepted file number 0x7F");
    Memory::Write32(kStat + 0x30, 0x200u);
    Require(SetStatusAsync(0, fileNo, kStat) == kFatalError && ResultCode(0) == kReady,
            "CARDSetStatus accepted icon address 0x200");
    Memory::Write32(kStat + 0x30, 0xFFFFFFFFu);
    Memory::Write32(kStat + 0x38, 0xFFFFFFFFu);
    Require(SetStatusAsync(0, fileNo, kStat) == kReady, "CARDSetStatus rejected the 0xFFFFFFFF (none) addresses");
    Memory::Write32(kStat + 0x30, 0x40u);
    Memory::Write32(kStat + 0x38, 0x1234u);
    Require(SetStatusAsync(0, fileNo, kStat) == kReady && ResultCode(0) == kReady, "CARDSetStatus failed again");
    for (uint32_t i = 0x2E; i < kStatSize; ++i) Memory::Write8(kStat + i, 0);
    Require(GetStatus(0, fileNo, kStat) == kReady, "CARDGetStatus after CARDSetStatus failed");
    Require(Memory::Read8(kStat + 0x2E) == 0x02u, "bannerFormat (+0x2E) did not round-trip");
    Require(Memory::Read32(kStat + 0x30) == 0x40u, "iconAddr (+0x30) did not round-trip");
    Require(Memory::Read16(kStat + 0x34) == 0x0005u, "iconFormat (+0x34) did not round-trip");
    Require(Memory::Read16(kStat + 0x36) == 0x000Au, "iconSpeed (+0x36) did not round-trip");
    Require(Memory::Read32(kStat + 0x38) == 0x1234u, "commentAddr (+0x38) did not round-trip");
    Require(Memory::Read32(kStat + 0x20) == kFileSize, "CARDStat length changed after CARDSetStatus");

    Require(Close(kFileInfo) == kReady, "close failed");
    Require(S32(kFileInfo) == -1, "close did not mark CARDFileInfo.chan -1");
    Require(Open(0, kFileName, kFileInfo) == kReady && S32(kFileInfo + 4) == fileNo, "reopen failed");
    Require(Close(kFileInfo) == kReady, "second close failed");
    Require(DeleteAsync(0, kFileName) == kReady && ResultCode(0) == kReady, "delete failed");
    Require(GciFiles(folder) == 0, "delete left the GCI file");
    Require(Open(0, kFileName, kFileInfo) == -4, "a deleted file still opens");

    Require(Unmount(0) == kReady, "unmount failed");
    Require(Open(0, kFileName, kFileInfo) == kNoCard, "open after unmount did not answer NOCARD");
}

} // namespace

int main() {
    const auto work = test::RunTempDir("opga_card_bridge_tests");
    std::error_code ec;
    std::filesystem::remove_all(work, ec);
    std::filesystem::create_directories(work);
    std::filesystem::current_path(work);
    int status = 0;
    try {
        Memory::Init(Memory::Config::GameCubeDefaults());
        Run();
        std::puts("card bridge: ok");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "card bridge: %s\n", error.what());
        status = 1;
    }
    std::filesystem::current_path(std::filesystem::temp_directory_path());
    std::filesystem::remove_all(work, ec);
    return status;
}
