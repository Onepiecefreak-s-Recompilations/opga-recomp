#pragma once

#include <cstdint>

// GameCube memory card (CARD) bridge: the game's CARD API, with guest addresses for every pointer, on aurora's CARD
// library (aurora::card; a GCI folder per slot under the aurora user path, "<user>/USA/Card A"). The guest
// structures are big-endian SDK layouts:
//   CARDFileInfo (0x14): chan s32 +0x0, fileNo s32 +0x4, offset s32 +0x8, length s32 +0xC, iBlock u16 +0x10
//   CARDStat     (0x6C): fileName char[32] +0x0, length u32 +0x20, time u32 +0x24, gameName[4] +0x28, company[2] +0x2C,
//                        bannerFormat u8 +0x2E, iconAddr u32 +0x30, iconFormat u16 +0x34, iconSpeed u16 +0x36,
//                        commentAddr u32 +0x38, offsetBanner u32 +0x3C, offsetBannerTlut u32 +0x40,
//                        offsetIcon u32[8] +0x44, offsetIconTlut u32 +0x64, offsetData u32 +0x68
// CARDOpen / CARDCreate write chan, fileNo, offset 0 and iBlock (always 0: aurora does not report the start block;
// no remaining GOQEAF code reads it). Every operation completes at once. The "Async" calls return READY and leave the
// final result in the slot's result code (CARDGetResultCode), which GOQEAF's card state machine 802E3288 polls.
// Every value GOQEAF's card code reads matches what GOQEAF's CARD library gives it on the paths that code takes: return
// values and result codes, the sector size from CARDProbeEx, free bytes / files from CARDFreeBlocks, CARDFileInfo
// fileNo, the CARDStat fields 802E3288 / 802E3F04 use (+0x2E bannerFormat, +0x30 iconAddr, +0x34 iconFormat,
// +0x36 iconSpeed, +0x38 commentAddr) and the read data. (Card code: 802E3288 with 802E3F04 and 802E4240, 802E4718,
// 802E47C8, 802E4884.) Of the errors
// GOQEAF's calls return before starting, these are returned directly, with GOQEAF's effect on the result code:
//   no CARDInit -> FATAL_ERROR; slot not attached -> NOCARD;
//   CARDCreateAsync: NAMETOOLONG (checked first, unchanged), EXIST / NOENT / INSSPACE (set), bad size -> FATAL_ERROR
//   (result code left BUSY, as GOQEAF's __CARDGetControlBlock leaves it);
//   CARDReadAsync: offset / length not multiples of 0x200 -> FATAL_ERROR (checked first, unchanged);
//   CARDWriteAsync: offset / length not sector multiples -> FATAL_ERROR (set);
//   CARDGetStatus: file number outside 0-0x7E -> FATAL_ERROR (unchanged);
//   CARDSetStatusAsync: file number outside 0-0x7E, icon address > 0x1FF, comment address sector offset > 0x1FC0
//   (0xFFFFFFFF exempt) -> FATAL_ERROR (unchanged).
// Known differences (none changes a value GOQEAF's card code reads):
//   - Start errors: CARDDeleteAsync's NOFILE and __CARDSeek's errors (read, write) come back as READY with the error
//     in the result code, which 802E3288 reads in those states (delete by name in state 13 then sees -4 as with
//     GOQEAF).
//   - Argument checks: read and write reject a negative offset or length as FATAL_ERROR (read: result code unchanged;
//     write: set). GOQEAF's __CARDSeek 8020F82C accepts a negative length with an in-range offset and returns BROKEN
//     (-6) for a negative offset. Write checks sector alignment before the range, so a misaligned write past the end
//     answers FATAL_ERROR where GOQEAF answers LIMIT (-11). GOQEAF passes offset 0 and its fixed save size.
//   - No permission check, like aurora (its GCI folder loads every game's files): CARDGetStatus /
//     CARDSetStatusAsync on another game's file number succeed where GOQEAF answers NOPERM (-10). Get status
//     (8020F120, game / company compare through 8020EF58) allows a public file or matching 0x20 / 0x40 permission
//     bits; set status (8020EFEC, game / company compare inline) allows only the 0x20 / 0x40 cases. GOQEAF's card code
//     only passes the file number CARDOpen or CARDCreate returned for its own save; read / write reach only files
//     opened by name.
//   - Guest fields GOQEAF's card code never reads: CARDGetStatus's offsetBanner, offsetBannerTlut, offsetIcon[0..1],
//     offsetIconTlut and offsetData come from aurora's arithmetic, not GOQEAF's 80210140 (a C8 banner counts 0xE00
//     instead of 0xC00, so later offsets are 0x200 higher; missing banner / icon slots get running addresses instead
//     of 0xFFFFFFFF); offsetIcon[2..7] always come back 0, because aurora's CopyKabuStatsToDolphin copies only 8
//     bytes of offsetIcon. CARDSetStatusAsync does not write the offsets back into the caller's CARDStat, does not
//     zero the caller's +0x2E / +0x34 / +0x36 when iconAddr is 0xFFFFFFFF (GOQEAF's 8021044C runs 80210140 on it;
//     802E3F04 always sets iconAddr 0x40 before set status), and does not force the entry's iconSpeed in that case; read / write leave CARDFileInfo offset / length / iBlock as they were
//     (GOQEAF's __CARDSeek 8020F82C and callbacks 8020F9E4 / 8020FC58 update them).
//   - Save time stamp (written by every save, read by nothing in the game): GOQEAF stamps the directory entry's time when a write completes
//     (8020FC58) and in CARDSetStatusAsync (8021044C); aurora's GCI folder keeps the file's creation time.
// The synchronous calls set the result code, as __CARDPutControlBlock 8020AF6C does. The result code is 0 until
// CARDInit (GOQEAF's BSS word), then NOCARD. Before CARDInit, CARDProbeEx and CARDMountAsync answer NOCARD (GOQEAF's
// probe would look at the hardware; aurora has no card yet); GOQEAF calls CARDInit before its main loop.
// aurora limit: CARDFormat on a GCI folder erases no files (it recreates the folder and resets the card state). GOQEAF formats only after a BROKEN / ENCODING check and the
// player's confirmation; aurora's GCI folder reports BROKEN only for more than 127 files.
namespace CardBridge {

// CARD_RESULT_* (dolphin/card.h).
inline constexpr int32_t kReady = 0;
inline constexpr int32_t kNoCard = -3;
inline constexpr int32_t kFatalError = -128;

inline constexpr uint32_t kFileInfoSize = 0x14u;
inline constexpr uint32_t kStatSize = 0x6Cu;

// CARDInit: game and maker codes come from the disc ID at 0x80000000 (as the SDK's __CARDDiskID does).
void Init();
bool Initialized();

int32_t ProbeEx(int32_t chan, uint32_t memSizeAddr, uint32_t sectorSizeAddr);
int32_t MountAsync(int32_t chan);
int32_t Unmount(int32_t chan);
int32_t ResultCode(int32_t chan);
int32_t CheckExAsync(int32_t chan, uint32_t xferBytesAddr);
int32_t FormatAsync(int32_t chan);
int32_t FreeBlocks(int32_t chan, uint32_t bytesNotUsedAddr, uint32_t filesNotUsedAddr);
int32_t Open(int32_t chan, uint32_t fileNameAddr, uint32_t fileInfoAddr);
int32_t Close(uint32_t fileInfoAddr);
int32_t CreateAsync(int32_t chan, uint32_t fileNameAddr, uint32_t size, uint32_t fileInfoAddr);
int32_t DeleteAsync(int32_t chan, uint32_t fileNameAddr);
int32_t ReadAsync(uint32_t fileInfoAddr, uint32_t bufferAddr, int32_t length, int32_t offset);
int32_t WriteAsync(uint32_t fileInfoAddr, uint32_t bufferAddr, int32_t length, int32_t offset);
int32_t GetStatus(int32_t chan, int32_t fileNo, uint32_t statAddr);
int32_t SetStatusAsync(int32_t chan, int32_t fileNo, uint32_t statAddr);

// The channel stored in a guest CARDFileInfo (for the callbacks of the file operations).
int32_t FileInfoChannel(uint32_t fileInfoAddr);

// A finished read or write of a file that CARDOpen / CARDCreate named (mod system phase 4 step 5: the mod save store,
// mods/save_store.h, commits its snapshot on a successful write of slot A and learns from a read which card copy the
// game loads). `gciStem` is the GCI's file name without ".gci" (aurora_card_gci_filename of the disc's game and maker
// codes and the CARD file name: "AF-GOQE-ONE PIECE_GRAND ADVENTURE"). `data` points at the guest buffer.
struct FileEvent {
    int32_t chan = 0;
    const char* fileName = "";
    const char* gciStem = "";
    const uint8_t* data = nullptr;
    int32_t length = 0;
    int32_t offset = 0;
    int32_t result = 0;  // the final result code
    bool write = false;
};
using FileObserver = void (*)(const FileEvent& event);
// One observer (nullptr removes it); called after the operation, on the caller's thread.
void SetFileObserver(FileObserver observer);
// Tests only (OPGA_TEST_CARD_WRITE_FAIL=1 reads it at CARDInit): every write of slot A fails with IOERROR (-5) and
// writes nothing, so a check can see what a failed save leaves behind.
void SetWriteFailureForTests(bool fail);

} // namespace CardBridge
