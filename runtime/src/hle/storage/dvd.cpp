#include "hle/opga/hitch_watch.h"
#include "hle/opga/milestones.h"
#include "guest_interrupt_context.h"
#include "hle_stubs.h"
#include "isa/big_endian.h"
#include "hle/dvd_contract.h"
#include "hle/runtime_parse_helpers.h"
#include "memory.h"
#include "mods/afs_writer.h"
#include "mods/archive_compose.h"
#include "mods/boot.h"
#include "mods/composed_file.h"
#include "mods/file_layers.h"
#include "mods/mod_ram.h"
#include "mods/pack_edit.h"
#include "mods/sound_service.h"
#include "mods/stage_content.h"
#include "mods/chara_content.h"
#include "mods/costumes.h"
#include "mods/item_types.h"
#include "mods/support_content.h"  // phase 9 step 9
#include "mods/status_look.h"

// Defined in hle/gx/gx_objects.cpp. DVD reads are DMA-class writes to guest
// RAM: the game brackets them with DCInvalidateRange (not a flush), so the GX
// layer's caches must be notified explicitly that these bytes changed.
extern "C" void GxNotifyGuestRamDmaWrite(uint32_t addr, uint32_t size);
#include "ppc_runtime.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <set>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <deque>
#include <mutex>
#include <vector>
#include <string>
#include <map>
#include <unordered_set>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <fstream>
#include <mutex>
#include <sstream>
#include <utility>

namespace fs = std::filesystem;

// ============================================================================
// Configuration
// ============================================================================

// The extracted ISO "DATA" folder. We map its "files" subfolder to the DVD
// root "/" and its "sys" subfolder to "/sys/". The root is user-owned input:
// it is never embedded into or copied by the public runtime.
static fs::path g_dvdRoot;
static std::once_flag g_dvdRootOnce;

static uint32_t CurrentDiscGameCode() {
    return RuntimeHle::CurrentGameCode(::GuestRegion::CurrentFacts().gameCode);
}

// ============================================================================
// DVD Constants & Structures
// ============================================================================

#define DVD_STATE_FATAL_ERROR  -1
#define DVD_STATE_END           0
#define DVD_STATE_BUSY          1
#define DVD_STATE_WAITING       2
#define DVD_STATE_COVER_CLOSED  3
#define DVD_STATE_NO_DISK       4
#define DVD_STATE_COVER_OPEN    5

// Offsets in DVD Command Block (OS standard)
#define DVD_CB_OFFSET_STATE       0x0C
#define DVD_CB_OFFSET_TRANSFERRED 0x20
#define DVD_FILEINFO_OFFSET_ADDR  0x30
#define DVD_FILEINFO_OFFSET_LEN   0x34

struct DVDFileEntry {
    fs::path hostPath;
    std::string dvdPath;  // Disc path (e.g. "/movie/oga2op.sfd")
    uint32_t size;
    uint32_t discOffset = 0;  // Byte offset on the disc (GameCube FST word 1)
    bool isDirectory = false;
    bool hasDiscOffset = false;  // Set while the FST is built; every published file has one
    int32_t modLayer = -1;       // the user mod (index into g_modLayerIds) whose files/ serves it; -1 the disc
    // A composed archive (mod system phase 2, mods/composed_file.h): the reads come from its range map, not hostPath
    // (which stays the archive it was composed from, for messages). Null for every plain file.
    std::shared_ptr<const mods::ComposedFile> composed;
};

// Global State
static std::vector<DVDFileEntry> g_fileEntries;
static std::map<std::string, int32_t> g_pathToEntry;
// Each published file's disc range, sorted by start (DvdDiscContract::Extent::entryIndex -> g_fileEntries).
static std::vector<DvdDiscContract::Extent> g_publishedExtents;
static uint64_t g_discEnd = 0;
// sys/boot.bin holds disc bytes 0x000-0x43F; without it the disc ID is synthesized (GameCube magic at 0x1C).
static bool g_bootBinOnDisc = false;
static bool g_dvdInitialized = false;
static std::vector<DvdFstContract::FstFile> g_fstFiles;
static bool g_fstLoaded = false;
static std::unordered_set<std::string> g_loggedReadErrors;
// User mod files/ layers (mod system phase 1 step 3, mods/file_layers.h): the ids of the enabled mods in load order,
// and per published entry its layer (-1: the disc) and whether its first read was logged. Both empty without a mod
// that serves a file, so the read path costs one empty() test then.
static std::vector<std::string> g_modLayerIds;
static std::vector<int32_t> g_entryModLayer;
static std::unique_ptr<std::atomic<bool>[]> g_entryModLogged;
static constexpr int32_t kDvdFatalError = -3;

extern "C" void DVDInit_8015EA1C();

// This guest region (top of MEM1) is reserved at startup for the published FST.
extern "C" uint32_t g_dvdFstReservedBase;
extern "C" uint32_t g_dvdFstReservedSize;

// Copy into guest RAM plus the DMA notification the GX caches need. A fully writable 1 MiB page
// takes its bytes in one memcpy, since Write8 is a plain store there; any other page keeps Write8.
static void CopyToGuestAsDma(uint32_t dest, const uint8_t* data, size_t size) {
    size_t done = 0;
    while (done < size) {
        const uint32_t address = dest + static_cast<uint32_t>(done);
        const size_t pageLeft = MemoryInline::kPageSize - (address & MemoryInline::kPageMask);
        const size_t chunk = std::min(size - done, pageLeft);
        if (const uintptr_t bias = MemoryInline::g_fullWritablePageBias[address >> MemoryInline::kPageShift];
            bias != 0) {
            std::memcpy(reinterpret_cast<uint8_t*>((bias - 1u) + address), data + done, chunk);
        } else {
            for (size_t i = 0; i < chunk; ++i) {
                Memory::Write8(address + static_cast<uint32_t>(i), data[done + i]);
            }
        }
        done += chunk;
    }
    GxNotifyGuestRamDmaWrite(dest, static_cast<uint32_t>(size));
}

// Host path strings only ever leave this module as UTF-8 display text.
static std::string HostPathText(const fs::path& path) {
    return RuntimeConfigFile::PathToUtf8(path);
}

static bool IsDvdDataRoot(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(path, ec) && !ec &&
           fs::is_directory(path / "files", ec) && !ec &&
           fs::is_regular_file(path / "sys" / "fst.bin", ec) && !ec;
}

// Single fatal idiom for this module: crash artifacts under `reason`, the same
// text in the popup, a non-zero exit code, and no second generic report from
// the atexit handler.
[[noreturn]] static void FailDvd(const char* reason, const char* category,
                                 const std::string& details) {
    RuntimeCrash::WriteCrashArtifacts(reason, details);
    SetRuntimeExitCode(EXIT_FAILURE);
    ShowRuntimeFatalPopup(category, details);
    MarkFatalErrorReported();
    std::exit(EXIT_FAILURE);
}

[[noreturn]] static void FailDvdRoot(const char* source, const fs::path& path = {}) {
    RT_LOGF(RT_TAG_DVD, "ERROR: %s", source);
    if (!path.empty()) {
        std::fprintf(stderr, ": %s", HostPathText(path).c_str());
    }
    std::fprintf(stderr,
                 "\n[dvd] Set [paths] dvd_root in Config.toml "
                 "to your extracted One Piece Grand Adventure DATA directory.\n");
    std::string details = source ? source : "The configured DVD root could not be opened.";
    if (!path.empty()) {
        details += "\n\nPath: ";
        details += HostPathText(path);
    }
    details += "\n\nSet [paths] dvd_root in Config.toml to the extracted "
               "One Piece Grand Adventure DATA directory.";
    FailDvd("dvd_root", "DVD data is unavailable", details);
}

static const fs::path& GetDvdRoot() {
    std::call_once(g_dvdRootOnce, []() {
        const fs::path path = RuntimeConfigFile::ResolvedDvdRoot();
        if (path.empty()) {
            FailDvdRoot("No DVD root is configured and there is no assets/DATA folder beside the game");
        }
        if (!IsDvdDataRoot(path)) {
            FailDvdRoot("Configured DVD root is not an extracted DATA directory", path);
        }
        std::error_code ec;
        const auto bootBin = path / "sys" / "boot.bin";
        if (fs::is_regular_file(bootBin, ec)) {
            std::ifstream file(bootBin, std::ios::binary);
            char id[7] = {};
            if (!file.read(id, 6)) {
                FailDvdRoot("Configured DVD root has an unreadable or truncated sys/boot.bin", bootBin);
            }
        }
        g_dvdRoot = path;
    });

    return g_dvdRoot;
}

static std::string NormalizePath(const std::string& path);

static void InvokeDvdCallback(uint32_t callbackPtr, int32_t result, uint32_t fileInfoPtr, CpuContext* cpu) {
    if (callbackPtr == 0) {
        return;
    }
    if (!TranslatedFunctionRegistry::FindByAddressPtr(callbackPtr)) {
        return;
    }
    cpu->gpr[3] = static_cast<uint32_t>(result);
    cpu->gpr[4] = fileInfoPtr;
    InvokeIndirectCpu(callbackPtr, cpu);
}

// Asynchronous reads complete later, as the drive's interrupt does on hardware: the HLE copies the data at once but
// leaves the command block BUSY and queues the completion. A callback run inside the read call reaches a caller that
// has not stored its own state yet (Lost in Shadow's pack loader read every later chunk to a stale buffer pointer).
// DVD_HLE_DrainCompletions delivers them where the runtime delivers interrupts: the scheduler's idle loop (a thread that
// waits in DVDReadPrio sleeps, so that is at once), the game turning interrupts back on, and the status polls of
// hle/opga/dvd.cpp. A read issued from inside a callback is delivered on a later drain, as a chained read on hardware.
struct PendingDvdCompletion {
    uint32_t block;
    int32_t result;
    uint32_t callback;
};
static std::deque<PendingDvdCompletion> g_pendingDvd;
static std::mutex g_pendingDvdMutex;

static void QueueDvdCompletion(uint32_t block, int32_t result, uint32_t callback) {
    try {
        Memory::Write32(block + DVD_CB_OFFSET_STATE, result >= 0 ? DVD_STATE_BUSY : static_cast<uint32_t>(DVD_STATE_FATAL_ERROR));
        if (result >= 0) Memory::Write32(block + DVD_CB_OFFSET_TRANSFERRED, 0);
    } catch (const Memory::AccessViolation&) {
    }
    std::lock_guard<std::mutex> lock(g_pendingDvdMutex);
    g_pendingDvd.push_back({block, result, callback});
}

static bool TakePendingDvd(uint32_t block, PendingDvdCompletion& out) {
    std::lock_guard<std::mutex> lock(g_pendingDvdMutex);
    for (auto it = g_pendingDvd.begin(); it != g_pendingDvd.end(); ++it) {
        if (it->block == block) { out = *it; g_pendingDvd.erase(it); return true; }
    }
    return false;
}

namespace {
// The drive's interrupt: callbacks run on a private register file with thread switches put off.
struct DvdInterrupt {
    DvdInterrupt() { OS_HLE_BeginDeferredGuestCallbacks(); }
    ~DvdInterrupt() { OS_HLE_EndDeferredGuestCallbacks(); }
    GuestInterruptCallbackContext context;
};
} // namespace

extern "C" void DVD_HLE_DrainCompletions() {
    // Deliver the completions queued when the drain starts, one at a time from the live queue: a callback that cancels
    // another still-queued read finds it there. A drain reached from inside a callback returns at once, so delivery
    // stays in order.
    static bool s_draining = false;
    size_t remaining = 0;
    {
        std::lock_guard<std::mutex> lock(g_pendingDvdMutex);
        remaining = g_pendingDvd.size();
    }
    if (s_draining || remaining == 0) return;
    s_draining = true;
    const struct Reset { bool& flag; ~Reset() { flag = false; } } reset{s_draining};  // also when a callback throws
    DvdInterrupt interrupt;
    while (remaining-- > 0) {
        PendingDvdCompletion c{};
        {
            std::lock_guard<std::mutex> lock(g_pendingDvdMutex);
            if (g_pendingDvd.empty()) break;
            c = g_pendingDvd.front();
            g_pendingDvd.pop_front();
        }
        if (c.result >= 0) {
            try {
                Memory::Write32(c.block + DVD_CB_OFFSET_TRANSFERRED, static_cast<uint32_t>(c.result));
                Memory::Write32(c.block + DVD_CB_OFFSET_STATE, DVD_STATE_END);
            } catch (const Memory::AccessViolation&) {
            }
        }
        InvokeDvdCallback(c.callback, c.result, c.block, interrupt.context.get());
    }
}

// A read whose completion is still queued is cancelled as the drive would: state CANCELED (10), its callback gets -3
// (DVD_RESULT_CANCELED), then the cancel callback, if any, gets 0. False when nothing is queued for the block.
extern "C" bool DVD_HLE_CancelPending(uint32_t block, uint32_t cancelCallback) {
    PendingDvdCompletion c{};
    if (!TakePendingDvd(block, c)) return false;
    try { Memory::Write32(c.block + DVD_CB_OFFSET_STATE, 10u); } catch (const Memory::AccessViolation&) {}
    DvdInterrupt interrupt;
    InvokeDvdCallback(c.callback, -3, c.block, interrupt.context.get());
    InvokeDvdCallback(cancelCallback, 0, c.block, interrupt.context.get());
    return true;
}

// Same shape as InvokeDvdCallback minus the command block: the DVDLow callbacks
// take only a result, so r4 is deliberately left untouched here.
static void InvokeDvdLowCallback(uint32_t callbackPtr, int32_t result) {
    if (callbackPtr == 0) {
        return;
    }
    if (!TranslatedFunctionRegistry::FindByAddressPtr(callbackPtr)) {
        return;
    }
    auto& cpu = GetPersistentCpuContext();
    cpu.gpr[3] = static_cast<uint32_t>(result);
    InvokeIndirectCpu(callbackPtr, &cpu);
}

static void ReportDvdReadError(const std::string& hostPath,
                               int64_t offset,
                               uint32_t length,
                               const char* reason) {
    const std::string key = hostPath + "\n" + std::to_string(offset);
    if (!g_loggedReadErrors.insert(key).second) {
        return;
    }

    RT_LOGF(RT_TAG_DVD,
                 "ERROR: DVD read failed: host=\"%s\" offset=%lld (0x%llx) "
                 "length=%u: %s\n",
                 hostPath.c_str(),
                 static_cast<long long>(offset),
                 static_cast<unsigned long long>(offset),
                 length,
                 reason ? reason : "unknown read error");
}

static int32_t DvdReadFatal(uint32_t fileInfoPtr,
                            const std::string& hostPath,
                            int64_t offset,
                            uint32_t length,
                            const char* reason) {
    ReportDvdReadError(hostPath, offset, length, reason);
    try {
        Memory::Write32(fileInfoPtr + DVD_CB_OFFSET_STATE,
                        static_cast<uint32_t>(DVD_STATE_FATAL_ERROR));
        Memory::Write32(fileInfoPtr + DVD_CB_OFFSET_TRANSFERRED, 0);
    } catch (const Memory::AccessViolation&) {
    }
    return kDvdFatalError;
}

// The disc's own FST (sys/fst.bin): GameCube byte offsets for every file on the disc.
static void LoadFstIndex() {
    if (g_fstLoaded) {
        return;
    }
    g_fstLoaded = true;

    const fs::path fstPath = GetDvdRoot() / "sys" / "fst.bin";
    std::ifstream fstFile(fstPath, std::ios::binary);
    if (!fstFile.is_open()) {
        return;
    }
    const std::vector<uint8_t> data((std::istreambuf_iterator<char>(fstFile)),
                                    std::istreambuf_iterator<char>());
    g_fstFiles = DvdFstContract::ParseFst(data);
}

// The first read of a file a user mod's files/ serves: "[mods] /movie/oga2op.sfd from <id>", once per file.
static void NoteModFileRead(size_t entryIndex) {
    if (entryIndex >= g_entryModLayer.size()) return;
    const int32_t layer = g_entryModLayer[entryIndex];
    if (layer < 0 || g_entryModLogged[entryIndex].exchange(true, std::memory_order_relaxed)) return;
    std::fprintf(stderr, "[mods] %s from %s\n", g_fileEntries[entryIndex].dvdPath.c_str(),
                 g_modLayerIds[static_cast<size_t>(layer)].c_str());
}

struct DiscReadError {
    std::string hostPath = "<unmapped DVD offset>";
    uint64_t offset = 0;
    uint32_t length = 0;
    const char* reason = nullptr;
};

// Drive read of disc bytes [offset, offset + length) into `out`. Bytes past a file's end are whatever follows it on
// the disc (padding reads as zero, then the next file), as a GameCube drive returns them; the SDK lets a read run up
// to 0x1F bytes past EOF (cmplw against fileLength + 0x20 at 801FF8C0 / DVDReadPrio's copy at 801FF950). A read must
// start inside the disc. Nothing is written to `out` unless the whole range was read.
static bool ReadDisc(uint64_t offset, uint32_t length, std::vector<uint8_t>& out, DiscReadError& error) {
    DVDInit_8015EA1C();
    if (length == 0) {
        out.clear();
        return true;
    }
    const bool synthesizedId = !g_bootBinOnDisc && offset < DvdDiscContract::kDiskIdSize;
    if (offset >= g_discEnd && !synthesizedId) {
        error = {"<unmapped DVD offset>", offset, length, "absolute DVD read offset is past the end of the disc"};
        return false;
    }
    if (!DvdDiscContract::FindExtent(g_publishedExtents, offset) && !synthesizedId) {
        // Legal on a drive (gaps read as zero) but no OPGA caller should start a read between files; say so once.
        ReportDvdReadError("<disc gap>", static_cast<int64_t>(offset), length,
                           "absolute DVD read starts between disc files; reading zeros there");
    }

    std::vector<uint8_t> staged(length, 0);
    size_t cursor = 0;
    for (const DvdDiscContract::Segment& segment : DvdDiscContract::PlanRead(g_publishedExtents, offset, length)) {
        if (segment.entryIndex >= 0) {
            const DVDFileEntry& entry = g_fileEntries[static_cast<size_t>(segment.entryIndex)];
            // The file the read starts in is the one the game reads; a tail rounded past its end is not a read of the next.
            if (!g_entryModLayer.empty() && cursor == 0) NoteModFileRead(static_cast<size_t>(segment.entryIndex));
            const OpgaHitch::Scope hitch{OpgaHitch::Cost::DiscRead};
            if (entry.composed) {
                if (cursor == 0) {
                    if (const mods::ComposedRange* range = entry.composed->TakeFirstModRead(segment.fileOffset)) {
                        std::fprintf(stderr, "[mods] %s:%s from %s\n", entry.composed->name.c_str(), range->label.c_str(),
                                     entry.composed->mods[static_cast<size_t>(range->mod)].c_str());
                    }
                }
                mods::ComposedReadError composedError;
                if (!entry.composed->Read(segment.fileOffset, segment.length, staged.data() + cursor, composedError)) {
                    error = {composedError.source + " (a range of the composed " + entry.composed->name + ": " +
                                 composedError.reason + ")",
                             composedError.offset, static_cast<uint32_t>(composedError.length),
                             "a composed range could not be read"};
                    return false;
                }
                OpgaTraceDvdRead(entry.dvdPath.c_str(), segment.fileOffset, segment.length);
                cursor += segment.length;
                continue;
            }
            std::vector<uint8_t> piece;
            DvdReadContract::HostReadFailure failure;
            if (!DvdReadContract::ReadExact(entry.hostPath, segment.fileOffset, segment.length, piece, failure)) {
                error = {HostPathText(entry.hostPath), segment.fileOffset, segment.length,
                         DvdReadContract::Describe(failure)};
                return false;
            }
            std::copy(piece.begin(), piece.end(), staged.begin() + static_cast<std::ptrdiff_t>(cursor));
            OpgaTraceDvdRead(entry.dvdPath.c_str(), segment.fileOffset, segment.length);
        }
        cursor += segment.length;
    }

    if (synthesizedId) {
        const auto id = DvdDiscContract::SynthesizeDiskId(CurrentDiscGameCode(), 0x4146);  // maker "AF" (GOQEAF)
        for (uint64_t at = offset; at < DvdDiscContract::kDiskIdSize && at < offset + length; ++at) {
            staged[static_cast<size_t>(at - offset)] = id[static_cast<size_t>(at)];
        }
    }

    out = std::move(staged);
    return true;
}

// Helper: Normalize paths (Windows backslash -> forward slash, lowercase for lookup)
static std::string NormalizePath(const std::string& path) {
    return DvdFstContract::NormalizeLookupPath(path);
}

static void RegisterFileEntry(std::string dvdPath, const fs::path& hostPath, uint32_t size, int32_t modLayer = -1) {
    dvdPath = DvdFstContract::CanonicalizePath(dvdPath);

    DVDFileEntry fileEntry;
    fileEntry.hostPath = hostPath;
    fileEntry.dvdPath = dvdPath;
    fileEntry.size = size;
    fileEntry.modLayer = modLayer;

    const int32_t entryNum = static_cast<int32_t>(g_fileEntries.size());
    g_fileEntries.push_back(std::move(fileEntry));
    g_pathToEntry[NormalizePath(dvdPath)] = entryNum;
}

// Walk `root` and hand every entry to `visit`. Uses the error_code iterator forms so an
// unreadable entry doesn't abort the rest of the scan.
template <typename Visit>
static void WalkDirectory(const fs::path& root, Visit&& visit) {
    std::error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
    if (ec) {
        RT_LOG(RT_TAG_DVD) << "WARNING: cannot enumerate " << HostPathText(root) << ": "
                  << ec.message() << std::endl;
        return;
    }

    const fs::recursive_directory_iterator end;
    while (it != end) {
        const fs::directory_entry entry = *it;

        it.increment(ec);
        if (ec) {
            RT_LOG(RT_TAG_DVD) << "WARNING: stopped enumerating " << HostPathText(root) << ": "
                      << ec.message() << std::endl;
            return;
        }

        visit(entry);
    }
}

// Helper: Scan directory and build file index. A later registration of the same disc path replaces the earlier one.
static void ScanDirectory(const fs::path& root, const std::string& virtualPrefix) {
    std::error_code ec;
    if (!fs::exists(root, ec)) {
        return;
    }

    const auto registerEntry = [&](const fs::directory_entry& entry) {
        std::error_code entryEc;
        if (!entry.is_regular_file(entryEc) || entryEc) {
            return;
        }

        const std::uintmax_t size = fs::file_size(entry.path(), entryEc);
        if (entryEc) {
            RT_LOG(RT_TAG_DVD) << "WARNING: skipping " << HostPathText(entry.path()) << ": "
                      << entryEc.message() << std::endl;
            return;
        }
        if (size > 0xFFFFFFFFu) {
            RT_LOG(RT_TAG_DVD) << "WARNING: skipping " << HostPathText(entry.path())
                      << ": larger than a 32-bit DVD file length" << std::endl;
            return;
        }

        const fs::path relative = fs::relative(entry.path(), root, entryEc);
        if (entryEc) {
            return;
        }

        std::string prefix = virtualPrefix.empty() ? "/" : virtualPrefix;
        if (prefix.back() != '/' && prefix.back() != '\\') {
            prefix += "/";
        }
        RegisterFileEntry(prefix + HostPathText(relative), entry.path(), static_cast<uint32_t>(size));
    };

    WalkDirectory(root, registerEntry);
}

// The composed archives (mod system phase 2 steps 1 to 3, mods/archive_compose.h, mods/afs_writer.h and
// mods/pack_edit.h): every files/oga2.apf/ and files/<name>.afs/ folder, and every packs/oga2.apf/ folder (pack edits),
// of the mods that are on is composed over the archive the disc layer serves now (the disc's, or a mod's whole file),
// and that entry becomes a range map with the composed size. A folder of a mod earlier in the load order than a mod that
// replaces the whole archive is not applied (warning). The entries, the pack edits and the composers' lines go to the
// report (mods::RecordArchiveEntries). Nothing runs without such a folder.
static void ComposeModArchives(const std::vector<mods::ArchiveFolder>& folders,
                               const std::vector<mods::FileLayerSource>& sources,
                               const std::vector<fs::path>& packRoots) {
    std::vector<mods::ReportLine> lines;
    // packs/<archive>/ folders: only packs/oga2.apf/ holds pack edits (step 3).
    std::map<size_t, fs::path> packFolders;
    for (size_t layer = 0; layer < packRoots.size() && layer < sources.size(); ++layer) {
        std::error_code ec;
        if (!fs::is_directory(packRoots[layer], ec)) {
            continue;
        }
        for (fs::directory_iterator it(packRoots[layer], fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            const std::string folderName = HostPathText(it->path().filename());
            std::error_code kindEc;
            if (mods::FileLayerKey("/" + folderName) == mods::FileLayerKey(std::string("/") + mods::kApfName) && it->is_directory(kindEc)) {
                packFolders[layer] = it->path();
            } else {
                lines.push_back({mods::ReportLine::Level::Warning, sources[layer].id,
                                 std::string(mods::kModPacksFolder) + "/" + folderName +
                                     ": only packs/oga2.apf/<pack path>/pack.toml holds pack edits (skipped)"});
            }
        }
    }
    // Phase 3 step 10 (mods/sound_service.h): the archives the encoded sound cues are appended to.
    const std::vector<std::string> soundArchives = mods::sound::Live().Archives();
    // Phase 5 step 2 (mods/stage_content.h): the canonical files of the extended stages, composed into oga2.apf.
    const auto stageFiles = mods::stages::ArchiveFiles(mods::stages::Live());
    // Phase 6 step 2 (mods/chara_content.h): the role files and canonical aliases of the added fighters.
    const auto charaFiles = mods::characters::ArchiveFiles(mods::characters::Live());
    // Phase 6 step 4 (mods/costumes.h CostumeArchiveFiles): the costumes' files under their model numbers.
    const auto costumeFiles = mods::costumes::CostumeArchiveFiles(mods::costumes::Live(), mods::registry::Live());
    // Phase 9 step 6 (mods/item_types.h): the model and motion entries of the added items, in every stage pack.
    const auto itemModels = mods::item_types::ArchiveModels(mods::item_types::Live());
    // Phase 9 step 9 (mods/support_content.h): the extended supports' packs under their canonical codes.
    const auto supportFiles = mods::supports::ArchiveFiles(mods::supports::Live());
    // Phase 9 step 13 (mods/status_look.h): the look models' battle/battle.pac rows, per mod.
    const auto lookEdits = mods::status_look::PackEdits(mods::status_look::LiveModels());
    std::set<std::string> stageComposed;
    std::vector<mods::ApfStageResult> stageResults;
    if (folders.empty() && packFolders.empty() && soundArchives.empty() && stageFiles.empty() && charaFiles.empty() &&
        costumeFiles.empty() && itemModels.empty() && supportFiles.empty() && lookEdits.empty()) {
        if (!lines.empty()) {
            mods::RecordArchiveEntries({}, std::move(lines));
        }
        return;
    }
    std::map<std::string, std::vector<const mods::ArchiveFolder*>> byArchive;
    for (const mods::ArchiveFolder& folder : folders) byArchive[NormalizePath(folder.dvdPath)].push_back(&folder);
    const std::string apfKey = NormalizePath(std::string("/") + mods::kApfName);
    if (!packFolders.empty() || !stageFiles.empty() || !charaFiles.empty() || !costumeFiles.empty() || !itemModels.empty() ||
        !supportFiles.empty() || !lookEdits.empty()) {
        byArchive[apfKey];
    }
    for (const std::string& archive : soundArchives) byArchive[NormalizePath("/" + archive)];
    std::vector<mods::ArchiveEntry> entries;
    std::vector<mods::PackEdit> packEdits;
    for (const auto& [key, list] : byArchive) {
        const auto mapped = g_pathToEntry.find(key);
        if (mapped == g_pathToEntry.end() || mapped->second < 0 ||
            mapped->second >= static_cast<int32_t>(g_fileEntries.size())) {
            continue;
        }
        DVDFileEntry& entry = g_fileEntries[static_cast<size_t>(mapped->second)];
        mods::ApfComposeInput input;
        input.name = fs::path(entry.dvdPath).filename().string();
        input.base = entry.hostPath;
        input.baseOwner = entry.modLayer < 0 ? std::string("vanilla") : sources[static_cast<size_t>(entry.modLayer)].id;
        input.cacheDirectory = mods::BootReport().setDirectory;
        // Per mod in load order: its files/<archive>/ folder and (oga2.apf) its packs/oga2.apf/ folder.
        std::map<size_t, mods::ApfSource> byLayer;
        for (const mods::ArchiveFolder* folder : list) {
            byLayer[folder->layer].id = sources[folder->layer].id;
            byLayer[folder->layer].directory = folder->directory;
        }
        if (key == apfKey) {
            for (const auto& [layer, directory] : packFolders) {
                byLayer[layer].id = sources[layer].id;
                byLayer[layer].packsDirectory = directory;
            }
            for (const auto& [mod, files] : stageFiles) {
                for (size_t layer = 0; layer < sources.size(); ++layer) {
                    if (sources[layer].id != mod) continue;
                    byLayer[layer].id = mod;
                    byLayer[layer].stageFiles = files;
                }
            }
            for (const auto& [mod, files] : charaFiles) {
                for (size_t layer = 0; layer < sources.size(); ++layer) {
                    if (sources[layer].id != mod) continue;
                    byLayer[layer].id = mod;
                    byLayer[layer].charaFiles = files.files;
                    byLayer[layer].aliases = files.aliases;
                }
            }
            // A costume's files after its mod's fighter files; its alias rules before the fighter rules of that layer (an
            // extended fighter's slot rule wins the name over the base's file of the same slot).
            for (const auto& [mod, files] : costumeFiles) {
                for (size_t layer = 0; layer < sources.size(); ++layer) {
                    if (sources[layer].id != mod) continue;
                    mods::ApfSource& source = byLayer[layer];
                    source.id = mod;
                    source.charaFiles.insert(source.charaFiles.end(), files.files.begin(), files.files.end());
                    source.aliases.insert(source.aliases.begin(), files.aliases.begin(), files.aliases.end());
                }
            }
            for (const auto& [mod, models] : itemModels) {
                for (size_t layer = 0; layer < sources.size(); ++layer) {
                    if (sources[layer].id != mod) continue;
                    byLayer[layer].id = mod;
                    byLayer[layer].itemModels = models;
                }
            }
            // Phase 9 step 9: a support's pack after its mod's fighter and costume files.
            for (const auto& [mod, files] : supportFiles) {
                for (size_t layer = 0; layer < sources.size(); ++layer) {
                    if (sources[layer].id != mod) continue;
                    mods::ApfSource& source = byLayer[layer];
                    source.id = mod;
                    source.charaFiles.insert(source.charaFiles.end(), files.begin(), files.end());
                }
            }
            for (const auto& [mod, edits] : lookEdits) {
                for (size_t layer = 0; layer < sources.size(); ++layer) {
                    if (sources[layer].id != mod) continue;
                    byLayer[layer].id = mod;
                    byLayer[layer].packEdits.push_back(edits);
                }
            }
        }
        std::string archiveKey = input.name;  // the sound service's archive names: "oga_bgm.afs", "eventeng.afs"
        std::transform(archiveKey.begin(), archiveKey.end(), archiveKey.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        for (size_t layer = 0; layer < sources.size(); ++layer) {
            if (!mods::sound::Live().AfsFiles(archiveKey, sources[layer].id).empty()) byLayer[layer].id = sources[layer].id;
        }
        for (const auto& [layer, source] : byLayer) {
            if (static_cast<int32_t>(layer) < entry.modLayer) {
                const std::string what = !source.directory.empty()       ? "files/" + input.name + "/ is"
                                         : !source.packsDirectory.empty() ? "packs/" + input.name + "/ is"
                                         : !source.stageFiles.empty()     ? "the stage files of content/stages/ are"
                                         : !source.charaFiles.empty() || !source.aliases.empty() ? "the fighter files of content/characters/ are"
                                         : !source.itemModels.empty()     ? "the item models of content/items/ are"
                                                                          : "the sound cues of " + std::string(mods::sound::kSoundsFolder) + "/ are";
                lines.push_back({mods::ReportLine::Level::Warning, source.id,
                                 what + " not applied: mod '" + input.baseOwner +
                                     "', later in the load order, replaces the whole " + input.name});
                continue;
            }
            input.sources.push_back(source);
        }
        if (input.sources.empty()) {
            continue;
        }
        std::shared_ptr<mods::ComposedFile> file;
        bool refused = false;
        std::ostringstream summary;
        const std::string lower = mods::FileLayerKey(input.name);
        if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".afs") == 0) {
            // An AFS (phase 2 step 2, mods/afs_writer.h): oga_bgm.afs, eventeng.afs.
            mods::AfsComposeInput afsInput;
            afsInput.name = input.name;
            afsInput.base = input.base;
            afsInput.baseOwner = input.baseOwner;
            afsInput.cacheDirectory = input.cacheDirectory;
            for (const mods::ApfSource& source : input.sources) {
                afsInput.sources.push_back({source.id, source.directory, mods::sound::Live().AfsFiles(archiveKey, source.id)});
            }
            mods::AfsComposeResult result = mods::ComposeAfs(afsInput);
            mods::sound::Live().Resolve(result.entries);
            for (mods::ReportLine& line : result.report) lines.push_back(std::move(line));
            for (mods::ArchiveEntry& archiveEntry : result.entries) entries.push_back(std::move(archiveEntry));
            file = result.file;
            refused = result.refused;
            if (file) {
                summary << result.replaced << " replaced, " << result.appended << " appended, " << result.count
                        << " entries (" << result.baseCount << " before), entry 0 at 0x" << std::hex << std::uppercase
                        << result.first << " (was 0x" << result.baseFirst << ")" << std::dec << std::nouppercase << ", "
                        << result.moved << " moved, " << file->size << " bytes, head " << mods::AfsHeadName(result.head);
            }
        } else {
            mods::ApfComposeResult result = mods::ComposeApf(input);
            for (const mods::ApfStageResult& stage : result.stageFiles) {
                if (stage.ok && result.file) stageComposed.insert(stage.path);  // canonical names are lower case
                stageResults.push_back(stage);
            }
            for (mods::ReportLine& line : result.report) lines.push_back(std::move(line));
            for (mods::ArchiveEntry& archiveEntry : result.entries) entries.push_back(std::move(archiveEntry));
            if (result.file && !lookEdits.empty()) mods::status_look::ConfirmComposed(result.packEdits);
            for (mods::PackEdit& edit : result.packEdits) packEdits.push_back(std::move(edit));
            if (result.file) {
                for (const mods::ApfRebuiltPack& rebuilt : result.packs) {
                    std::string ids;
                    for (const std::string& id : rebuilt.mods) ids += (ids.empty() ? "" : ", ") + id;
                    RT_LOG(RT_TAG_DVD) << input.name << ": pack " << rebuilt.path << " rebuilt from the pack.toml of "
                                       << ids << ": " << rebuilt.operations << " entry operation(s), " << rebuilt.size
                                       << " bytes (was " << rebuilt.baseSize << "), " << rebuilt.stored << std::endl;
                }
                for (const mods::ApfComposedBank& bank : result.banks) {
                    std::string ids;
                    for (const std::string& id : bank.mods) ids += (ids.empty() ? "" : ", ") + id;
                    RT_LOG(RT_TAG_DVD) << input.name << ": bank " << bank.path << " slots from " << ids << ": "
                                       << bank.replaced << " replaced, " << bank.appended << " appended, " << bank.rebuilt
                                       << " rebuilt; " << bank.slots << " slots of 0x" << std::hex << std::uppercase
                                       << bank.slotSize << std::dec << std::nouppercase << " (was " << bank.baseSlots
                                       << "), " << bank.size << " bytes" << std::endl;
                }
            }
            file = result.file;
            refused = result.refused;
            if (file) {
                summary << result.replaced << " replaced, " << result.added << " added, " << result.files << " files, "
                        << result.directories << " directories, data area 0x" << std::hex << std::uppercase
                        << result.dataStart << " (was 0x" << result.baseDataStart << ")" << std::dec
                        << std::nouppercase << ", " << file->size << " bytes, walk depth " << result.walkDepth
                        << ", head " << mods::ApfHeadName(result.head);
            }
        }
        if (!file) {
            RT_LOG(RT_TAG_DVD) << input.name << ": " << (refused ? "not composed (see the mods report)"
                                                                 : "no mod file to compose")
                               << "; served as it is" << std::endl;
            continue;
        }
        entry.size = static_cast<uint32_t>(file->size);
        entry.composed = file;
        RT_LOG(RT_TAG_DVD) << input.name << " composed from the files/" << input.name << "/ of " << input.sources.size()
                           << " mod(s): " << summary.str() << std::endl;
    }
    mods::RecordSounds(mods::sound::Live().Rows());
    mods::RecordArchiveEntries(std::move(entries), std::move(lines), std::move(packEdits));
    if (!stageFiles.empty()) mods::ConfirmStageFiles(stageComposed, stageResults);
    if (!charaFiles.empty()) mods::ConfirmCharacterFiles(stageComposed, stageResults);
    if (!costumeFiles.empty()) mods::ConfirmCostumeFiles(stageResults);  // phase 6 step 4
    if (!supportFiles.empty()) mods::ConfirmSupportFiles(stageResults);  // phase 9 step 9
}

// The user mods' files/ layers (mod system phase 1 step 3, mods/file_layers.h), registered after the disc's files/
// and sys/ scans in load order, so a later mod's file replaces an earlier one's and the disc's. The overrides and the
// walk's report lines go to Logs/mods-report.md (mods::RecordFileOverrides). Nothing runs without an enabled user mod.
// Then the composed archives (ComposeModArchives).
static void ScanModFileLayers() {
    const std::vector<const mods::PlannedMod*> ordered = mods::BootReport().Ordered();
    if (ordered.empty()) {
        return;
    }
    std::vector<mods::FileLayerSource> sources;
    std::vector<fs::path> packRoots;
    sources.reserve(ordered.size());
    for (const mods::PlannedMod* mod : ordered) {
        sources.push_back({mod->id, mod->path / mods::kModFilesFolder});
        packRoots.push_back(mod->path / mods::kModPacksFolder);
    }
    std::set<std::string> vanilla;
    for (const auto& [key, index] : g_pathToEntry) {
        (void)index;
        vanilla.insert(key);
    }
    mods::FileLayerPlan plan = mods::PlanFileLayers(sources, vanilla);
    for (const mods::LayerFile& file : plan.files) {
        RegisterFileEntry(file.dvdPath, file.hostPath, file.size, static_cast<int32_t>(file.layer));
    }
    if (!plan.files.empty()) {
        for (const mods::FileLayerSource& source : sources) g_modLayerIds.push_back(source.id);
    }
    RT_LOG(RT_TAG_DVD) << "user mods: " << plan.files.size() << " file(s) from the files/ of " << sources.size()
                       << " enabled mod(s)" << std::endl;
    mods::RecordFileOverrides(std::move(plan.overrides), std::move(plan.report));
    ComposeModArchives(plan.archiveFolders, sources, packRoots);
}

[[noreturn]] static void FailRuntimeFst(const std::string& reason) {
    RT_LOGF(RT_TAG_DVD, "ERROR: cannot publish the runtime FST: %s\n", reason.c_str());
    FailDvd("dvd_fst", "DVD file table is unavailable", reason);
}

// Read the first bytes of sys/boot.bin (the disc header); empty when the root has none.
static std::vector<uint8_t> ReadBootBinHeader() {
    std::ifstream file(GetDvdRoot() / "sys" / "boot.bin", std::ios::binary);
    std::vector<uint8_t> header(DvdDiscContract::kBootBinSize, 0);
    if (!file.is_open() ||
        !file.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()))) {
        return {};
    }
    return header;
}

static void BuildAndPublishRuntimeFst() {
    // 1. Real disc positions (bytes): the disc FST for files/, boot.bin's system area for sys/.
    const auto placeAt = [](const std::string& dvdPath, uint32_t discOffset) {
        const auto mapped = g_pathToEntry.find(NormalizePath(dvdPath));
        if (mapped == g_pathToEntry.end() || mapped->second < 0 ||
            mapped->second >= static_cast<int32_t>(g_fileEntries.size())) {
            return;
        }
        DVDFileEntry& entry = g_fileEntries[static_cast<size_t>(mapped->second)];
        entry.discOffset = discOffset;
        entry.hasDiscOffset = true;
    };
    for (const DvdFstContract::FstFile& fstFile : g_fstFiles) {
        placeAt(fstFile.dvdPath, fstFile.discOffset);
    }
    if (const auto systemArea = DvdDiscContract::SystemAreaOffsets(ReadBootBinHeader())) {
        for (const auto& [dvdPath, discOffset] : *systemArea) {
            placeAt(dvdPath, discOffset);
        }
    }

    // 2. A host file that no longer fits its disc slot (a file of the extracted disc replaced by a larger one) would run
    //    into the next file; move it to a synthetic range like a file the disc does not have.
    {
        std::vector<DvdDiscContract::Extent> placed;
        for (size_t i = 0; i < g_fileEntries.size(); ++i) {
            const DVDFileEntry& entry = g_fileEntries[i];
            if (!entry.isDirectory && entry.hasDiscOffset) {
                placed.push_back({entry.discOffset, entry.size, static_cast<int32_t>(i)});
            }
        }
        DvdDiscContract::SortExtents(placed);
        for (size_t i = 0; i + 1 < placed.size(); ++i) {
            if (placed[i].ResolveEnd() > placed[i + 1].start) {
                DVDFileEntry& entry = g_fileEntries[static_cast<size_t>(placed[i].entryIndex)];
                RT_LOG(RT_TAG_DVD) << entry.dvdPath << " (" << entry.size
                          << " bytes) no longer fits its disc slot; giving it a range past the disc end"
                          << std::endl;
                entry.hasDiscOffset = false;
            }
        }
    }

    // 3. Files the disc does not have (files added to the extracted disc, moved replacements) get unique ranges past the disc end,
    //    32-byte aligned like the SDK's transfers.
    uint64_t nextFreeBytes = DvdDiscContract::kBootBinSize;
    for (const DvdFstContract::FstFile& fstFile : g_fstFiles) {
        nextFreeBytes = std::max(nextFreeBytes, static_cast<uint64_t>(fstFile.discOffset) + fstFile.size);
    }
    for (const DVDFileEntry& entry : g_fileEntries) {
        if (entry.hasDiscOffset) {
            nextFreeBytes = std::max(nextFreeBytes, static_cast<uint64_t>(entry.discOffset) + entry.size);
        }
    }
    for (size_t i = 0; i < g_fileEntries.size(); ++i) {
        DVDFileEntry& entry = g_fileEntries[i];
        if (entry.isDirectory || entry.hasDiscOffset) {
            continue;
        }
        // A registration a later one shadowed is dropped by BuildImage; it needs no disc range.
        const auto current = g_pathToEntry.find(NormalizePath(entry.dvdPath));
        if (current != g_pathToEntry.end() && current->second != static_cast<int32_t>(i)) {
            continue;
        }
        nextFreeBytes = (nextFreeBytes + 31ull) & ~31ull;
        if (nextFreeBytes + std::max<uint32_t>(entry.size, 1u) > 0x100000000ull) {
            FailRuntimeFst("files added past the disc end exceed the 32-bit GameCube disc offset range");
        }
        entry.discOffset = static_cast<uint32_t>(nextFreeBytes);
        entry.hasDiscOffset = true;
        nextFreeBytes += std::max<uint32_t>(entry.size, 1u);
    }

    std::vector<DvdFstContract::RegisteredFile> registrations;
    registrations.reserve(g_fileEntries.size());
    for (const DVDFileEntry& entry : g_fileEntries) {
        registrations.push_back({entry.hostPath, entry.dvdPath, entry.size, entry.discOffset});
    }

    // The composed archives (phase 2), carried over to the published entries by path.
    std::map<std::string, std::shared_ptr<const mods::ComposedFile>> composedByPath;
    for (const auto& [key, index] : g_pathToEntry) {
        if (index >= 0 && index < static_cast<int32_t>(g_fileEntries.size()) &&
            g_fileEntries[static_cast<size_t>(index)].composed) {
            composedByPath[key] = g_fileEntries[static_cast<size_t>(index)].composed;
        }
    }

    // The user mod layer of each disc path's last registration, carried over to the published entries.
    std::map<std::string, int32_t> modLayerByPath;
    if (!g_modLayerIds.empty()) {
        for (const auto& [key, index] : g_pathToEntry) {
            if (index >= 0 && index < static_cast<int32_t>(g_fileEntries.size()) &&
                g_fileEntries[static_cast<size_t>(index)].modLayer >= 0) {
                modLayerByPath[key] = g_fileEntries[static_cast<size_t>(index)].modLayer;
            }
        }
    }

    DvdFstContract::Image image;
    try {
        image = DvdFstContract::BuildImage(registrations);
    } catch (const std::exception& error) {
        FailRuntimeFst(error.what());
    }

    std::vector<DVDFileEntry> indexedEntries;
    indexedEntries.reserve(image.entries.size());
    for (const DvdFstContract::IndexedEntry& entry : image.entries) {
        indexedEntries.push_back({entry.hostPath, entry.dvdPath, entry.size, entry.discOffset,
                                  entry.isDirectory, !entry.isDirectory});
    }
    g_fileEntries = std::move(indexedEntries);
    g_pathToEntry = std::move(image.pathToEntry);
    for (const auto& [key, composed] : composedByPath) {
        const auto published = g_pathToEntry.find(key);
        if (published != g_pathToEntry.end() && published->second >= 0 &&
            published->second < static_cast<int32_t>(g_fileEntries.size())) {
            g_fileEntries[static_cast<size_t>(published->second)].composed = composed;
        }
    }
    if (!modLayerByPath.empty()) {
        g_entryModLogged = std::make_unique<std::atomic<bool>[]>(g_fileEntries.size());
        std::vector<int32_t> entryLayers(g_fileEntries.size(), -1);
        for (const auto& [key, layer] : modLayerByPath) {
            const auto published = g_pathToEntry.find(key);
            if (published == g_pathToEntry.end() || published->second < 0 ||
                published->second >= static_cast<int32_t>(g_fileEntries.size())) {
                continue;
            }
            entryLayers[static_cast<size_t>(published->second)] = layer;
            g_fileEntries[static_cast<size_t>(published->second)].modLayer = layer;
        }
        g_entryModLayer = std::move(entryLayers);
    }

    g_publishedExtents.clear();
    g_publishedExtents.reserve(g_fileEntries.size());
    g_bootBinOnDisc = false;
    for (size_t i = 0; i < g_fileEntries.size(); ++i) {
        const DVDFileEntry& entry = g_fileEntries[i];
        if (entry.isDirectory) {
            continue;
        }
        g_publishedExtents.push_back({entry.discOffset, entry.size, static_cast<int32_t>(i)});
        if (entry.discOffset == 0 && NormalizePath(entry.dvdPath) == "/sys/boot.bin" &&
            entry.size >= DvdDiscContract::kDiskIdSize) {
            g_bootBinOnDisc = true;
        }
    }
    DvdDiscContract::SortExtents(g_publishedExtents);
    if (const auto overlap = DvdDiscContract::FindOverlap(g_publishedExtents)) {
        FailRuntimeFst("disc files overlap at byte offset " +
                       std::to_string(g_publishedExtents[*overlap].start));
    }
    g_discEnd = DvdDiscContract::DiscEnd(g_publishedExtents);

    // Use the FST memory reserved before guest code can allocate over it.
    if (g_dvdFstReservedBase == 0 || image.bytes.size() > g_dvdFstReservedSize ||
        !Memory::Contains(g_dvdFstReservedBase, g_dvdFstReservedSize)) {
        std::ostringstream reason;
        reason << "The " << image.bytes.size() << "-byte runtime FST does not fit the "
               << g_dvdFstReservedSize << "-byte guest reservation at 0x" << std::hex
               << g_dvdFstReservedBase << ".";
        FailRuntimeFst(reason.str());
    }

    const uint32_t fstAddress = g_dvdFstReservedBase;
    for (size_t i = 0; i < image.bytes.size(); ++i) {
        Memory::Write8(fstAddress + static_cast<uint32_t>(i), image.bytes[i]);
    }

    Memory::Write32(0x80000038u, fstAddress);
    Memory::Write32(0x8000003Cu, static_cast<uint32_t>(image.bytes.size()));

    RT_LOG(RT_TAG_DVD) << "published " << image.entries.size() << " FST entries ("
              << image.bytes.size() << " bytes) at 0x" << std::hex << fstAddress
              << " inside the boot-time FST reservation; disc ends at 0x" << g_discEnd
              << (g_bootBinOnDisc ? "" : ", no sys/boot.bin (synthesized disc ID)") << std::dec << std::endl;

    if (const char* dumpPath = std::getenv("MKW_DUMP_FST")) {
        std::ofstream dump(dumpPath, std::ios::binary);
        dump.write(reinterpret_cast<const char*>(image.bytes.data()),
                   static_cast<std::streamsize>(image.bytes.size()));
        RT_LOG(RT_TAG_DVD) << "dumped published FST to " << dumpPath << std::endl;
    }
}

extern "C" const char* DVDResolveHostPathForTest(const char* dvdPath)
{
    static std::string resolved;
    resolved.clear();

    if (!dvdPath || dvdPath[0] == '\0') {
        return nullptr;
    }

    DVDInit_8015EA1C();
    const std::string normalized = NormalizePath(dvdPath);
    const auto it = g_pathToEntry.find(normalized);
    if (it == g_pathToEntry.end() ||
        it->second < 0 ||
        it->second >= static_cast<int32_t>(g_fileEntries.size()) ||
        g_fileEntries[it->second].isDirectory) {
        return nullptr;
    }

    resolved = HostPathText(g_fileEntries[it->second].hostPath);
    return resolved.c_str();
}

// ============================================================================
// High-Level DVD API
// ============================================================================

static void InitDvdWaitingQueues()
{
    const uint32_t kQueueBase = MKW_GADDR(803658F8 /*mkw:80343230*/);
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t queue = kQueueBase + (i * 8);
        Memory::Write32(queue + 0, queue);
        Memory::Write32(queue + 4, queue);
    }
}

static void CompleteDvdCancelState()
{
    InitDvdWaitingQueues();

    // These are the SDK DVD globals used by DVDCancelAll/__DVDPrepareReset.
    // The actual drive work is HLE'd, so complete pending cancel/reset waits.
    Memory::Write32(MKW_GADDR(803F8940 /*mkw:80386664*/), 0); // Canceling
    Memory::Write32(MKW_GADDR(803F8950 /*mkw:80386668*/), 0); // ResumeFromHere
    Memory::Write32(MKW_GADDR(803F8938 /*mkw:80386670*/), 0); // PausingFlag
    // The Wii SDK's PrepareReset-complete flag (MKWii 0x803866A8) and CancelAllSyncComplete (0x8038667C) have no
    // GameCube counterpart in GOQEAF; nothing to complete there.
    Memory::Write32(MKW_GADDR(803F8928 /*mkw:803866F0*/), 0); // executing command block
}

// 0x8015EA1C -> DVDInit
extern "C" void DVDInit_8015EA1C()
{
    if (g_dvdInitialized) return;
    // The scan below builds g_fileEntries incrementally, so a re-entrant call
    // must not start a second scan on top of a half-built index and duplicate
    // every entry.
    static bool initializing = false;
    if (initializing) return;
    initializing = true;


    // 1. The SDK state GOQEAF's own DVDInit (801FFC68) sets up, minus the drive: DVDInitialized (r13-0x7430,
    //    stw at 801ffc94), bootInfo / IDShouldBe = 0x80000000 (r13-0x7470 / r13-0x7474, 801ffcac / 801ffcc0),
    //    r13-0x7434 = 0 (801ffcb8) and the empty __DVDThreadQueue at r13-0x7480 (OSInitThreadQueue, 801ffcd4).
    //    The DI interrupt handler and the DI status / cover registers (801ffcc4-801ffce4) belong to the drive,
    //    which the host files replace. The Wii SDK's DVDLow command contexts (MKWii 0x80386720-0x80386725,
    //    0x803434E0; MKWii addresses, tables: vanilla) do not exist on a GameCube.
    Memory::Write32(MKW_GADDR(803F8970 /*mkw:803866A0*/), 1);   // DVDInitialized
    Memory::Write32(0x803F8930u, 0x80000000u);  // bootInfo   (r13-0x7470)
    Memory::Write32(0x803F892Cu, 0x80000000u);  // IDShouldBe (r13-0x7474)
    Memory::Write32(0x803F896Cu, 0);            // r13-0x7434
    Memory::Write32(0x803F8920u, 0);            // __DVDThreadQueue.head (r13-0x7480)
    Memory::Write32(0x803F8924u, 0);            // __DVDThreadQueue.tail
    CompleteDvdCancelState();

    // 2. The disc header at 0x80000000 is the boot block system_bridge.cpp seeds (GameCube: disc 0); DVDInit does
    //    not write it.
    // 4. Scan Files
    const fs::path& rootPath = GetDvdRoot();
    
    // Map "<dvd_root>/files" -> "/"
    ScanDirectory(rootPath / "files", "/");

    // Map "<dvd_root>/sys" -> "/sys/" (boot.bin, bi2.bin, apploader.img, main.dol, fst.bin). They are not in the
    // disc FST; BuildAndPublishRuntimeFst puts them at their system-area offsets from boot.bin.
    ScanDirectory(rootPath / "sys", "/sys/");

    RT_LOG(RT_TAG_DVD) << "disc index: " << g_fileEntries.size() << " disc file(s)" << std::endl;

    // The enabled user mods' files/ over the disc, in load order (mods/file_layers.h).
    ScanModFileLayers();

    // Load FST mapping so real files keep their physical disc extents.
    LoadFstIndex();
    BuildAndPublishRuntimeFst();

    // Initialize the translated DVD filesystem so it can use the published FST.
    const uint32_t kDvdFsInitAddress = MKW_GADDR(801FF0D0 /*mkw:8015DF1C*/);
    if (TranslatedFunctionRegistry::FindByAddressPtr(kDvdFsInitAddress)) {
        InvokeIndirectCpu(kDvdFsInitAddress, &GetPersistentCpuContext());
    }

    g_dvdInitialized = true;
    initializing = false;
}
OPGA_PLATFORM(0x801FFC68 /*mkw:8015EA1C*/, DVDInit_8015EA1C);

// FST-only DVD functions run translated so mods can override them safely.

// Read [discOffset, discOffset + length) into guest memory at bufferPtr. On failure the destination is untouched and
// the error is reported once.
static bool ReadDiscToGuest(uint64_t discOffset, uint32_t length, uint32_t bufferPtr) {
    if (length != 0 && !Memory::Contains(bufferPtr, length)) {
        ReportDvdReadError("<DVD read destination>", static_cast<int64_t>(discOffset), length,
                           "DVD read destination is outside guest memory");
        return false;
    }
    std::vector<uint8_t> data;
    DiscReadError error;
    if (!ReadDisc(discOffset, length, data, error)) {
        ReportDvdReadError(error.hostPath, static_cast<int64_t>(error.offset), error.length, error.reason);
        return false;
    }
    if (!data.empty()) {
        // OPGA_TEST_MODRAM=1: the read is staged in mod RAM on its way (mods/mod_ram.h).
        if (mods::modram::test::Enabled()) mods::modram::test::StageThrough("dvd", data.data(), data.size());
        CopyToGuestAsDma(bufferPtr, data.data(), data.size());
    }
    return true;
}

// Completes a DVDCommandBlock the way the drive interrupt would: state END and the transferred count.
static void CompleteCommandBlock(uint32_t commandBlockPtr, uint32_t transferred) {
    try {
        Memory::Write32(commandBlockPtr + DVD_CB_OFFSET_TRANSFERRED, transferred);
        Memory::Write32(commandBlockPtr + DVD_CB_OFFSET_STATE, DVD_STATE_END);
    } catch (const Memory::AccessViolation&) {
    }
}

// DVDReadAsyncPrio's read body, done synchronously. GOQEAF's DVDReadAsyncPrio (801FF860) checks
// 0 <= offset <= fileLength (801FF888-801FF894) and offset + length < fileLength + 0x20 (801FF8B0-801FF8C4), panics
// otherwise, and reads the absolute byte range startAddr (+0x30) + offset (add at 801FF900). The same checks fail the
// command block here instead of panicking.
extern "C" int32_t DVDReadPrio_8015E834(uint32_t fileInfoPtr, uint32_t bufferPtr, int32_t length, int32_t offset, int32_t prio)
{
    OPGA_MILESTONE("disc-read");
    (void)prio;
    DVDInit_8015EA1C();  // the extent table exists once DVDInit has published the FST

    uint32_t startAddr = 0;
    uint32_t fileLength = 0;
    try {
        startAddr = Memory::Read32(fileInfoPtr + DVD_FILEINFO_OFFSET_ADDR);
        fileLength = Memory::Read32(fileInfoPtr + DVD_FILEINFO_OFFSET_LEN);
    } catch (const Memory::AccessViolation&) {
        return DvdReadFatal(fileInfoPtr, "<invalid DVD file info>", offset,
                            length > 0 ? static_cast<uint32_t>(length) : 0,
                            "DVD file info is outside guest memory");
    }

    // startAddr is the FST entry's byte offset (DVDOpen 801FF3FC copies it); it names the file.
    const DvdDiscContract::Extent* extent = DvdDiscContract::FindExtent(g_publishedExtents, startAddr);
    if (!extent) {
        return DvdReadFatal(fileInfoPtr, "<unresolved DVD file handle>", offset,
                            length > 0 ? static_cast<uint32_t>(length) : 0,
                            "DVD file info does not reference a published FST extent");
    }
    const DVDFileEntry& entry = g_fileEntries[static_cast<size_t>(extent->entryIndex)];

    if (offset < 0 || length < 0 || static_cast<uint32_t>(offset) > fileLength ||
        static_cast<uint64_t>(static_cast<uint32_t>(offset)) + static_cast<uint32_t>(length) >=
            static_cast<uint64_t>(fileLength) + 0x20u) {
        return DvdReadFatal(fileInfoPtr, HostPathText(entry.hostPath), offset,
                            length > 0 ? static_cast<uint32_t>(length) : 0,
                            "DVDReadAsync(): specified area is out of the file");
    }
    const uint32_t uLength = static_cast<uint32_t>(length);

    // The tail of a read rounded up past EOF is what follows the file on the disc (ReadDisc).
    if (!ReadDiscToGuest(static_cast<uint64_t>(startAddr) + static_cast<uint32_t>(offset), uLength, bufferPtr)) {
        return DvdReadFatal(fileInfoPtr, HostPathText(entry.hostPath), offset, uLength,
                            "DVD read failed");
    }

    CompleteCommandBlock(fileInfoPtr, uLength);
    CompleteDvdCancelState();
    return static_cast<int32_t>(uLength);
}
// Not registered: GOQEAF's DVDReadPrio (801FF950) runs translated. It calls the DVDReadAbsAsyncPrio
// HLE below with startAddr (+0x30) + offset and returns -1 on a fatal state, -3 on cancel; this
// helper returns kDvdFatalError (-3) for every failure. It stays as DVDReadAsyncPrio's read body.

// 0x8015E74C -> DVDReadAsyncPrio (internal)
// HLE: read the data now, complete the command later (QueueDvdCompletion).
extern "C" int32_t DVD__ReadAsyncPrio_HLE_8015e74c(uint32_t fileInfoPtr,
                                                   uint32_t bufferPtr,
                                                   int32_t length,
                                                   int32_t offset,
                                                   uint32_t callbackPtr,
                                                   int32_t prio)
{
    OPGA_MILESTONE("disc-read");
    const int32_t bytesRead = DVDReadPrio_8015E834(fileInfoPtr, bufferPtr, length, offset, prio);

    CompleteDvdCancelState();
    QueueDvdCompletion(fileInfoPtr, bytesRead, callbackPtr);
    return bytesRead >= 0 ? 1 : 0;
}
OPGA_PLATFORM(0x801FF860 /*mkw:8015E74C*/, DVD__ReadAsyncPrio_HLE_8015e74c);

// 0x801628CC -> DVDReadAbsAsyncPrio (internal)
// HLE: read the absolute disc byte range now, complete the command later (QueueDvdCompletion). Callers: DVDReadAsyncPrio (801FF860), DVDReadPrio
// (801FF950) with startAddr + offset, and __OSBootDol's helpers (801F8280, 801F8338, 801F83FC), which read the
// apploader at disc byte 0x2440 and pass 32-byte-rounded lengths. A range that runs past a file's end reads the disc
// data that follows it, as the drive would.
extern "C" int32_t DVD__ReadAbsAsyncPrio_HLE_801628cc(uint32_t cmdBlockPtr,
                                                      uint32_t bufferPtr,
                                                      int32_t length,
                                                      int32_t offset,
                                                      uint32_t callbackPtr,
                                                      int32_t prio)
{
    (void)prio;
    const uint32_t absoluteOffset = static_cast<uint32_t>(offset);
    int32_t bytesRead = -1;
    if (length < 0) {
        bytesRead = DvdReadFatal(cmdBlockPtr, "<absolute DVD read>", absoluteOffset, 0,
                                 "negative absolute DVD read length");
    } else if (!ReadDiscToGuest(absoluteOffset, static_cast<uint32_t>(length), bufferPtr)) {
        bytesRead = DvdReadFatal(cmdBlockPtr, "<absolute DVD read>", absoluteOffset,
                                 static_cast<uint32_t>(length), "absolute DVD read failed");
    } else {
        bytesRead = length;
    }

    CompleteDvdCancelState();
    QueueDvdCompletion(cmdBlockPtr, bytesRead, callbackPtr);
    return bytesRead >= 0 ? 1 : 0;
}
OPGA_PLATFORM(0x802018A4 /*mkw:801628CC*/, DVD__ReadAbsAsyncPrio_HLE_801628cc);


// ============================================================================
// Low-Level / Core DVD (The "Magic" Handlers)
// ============================================================================

// DVDLowInit is RVL-only (IOS /dev/di); the GameCube DVD library initialises the DI registers
// inside DVDInit (801FFC68), so GOQEAF has no counterpart.

// DVDLowInquiry(DVDDriveInfo* info, DVDLowCallback cb); reports a retail drive.
extern "C" int32_t DVDLowInquiry_80165A30(uint32_t driveInfoPtr, uint32_t callback)
{
    if (driveInfoPtr && Memory::Contains(driveInfoPtr, 0x20)) {
        Memory::Write32(driveInfoPtr + 0x0, 0x00000002); // revision level, device code
        Memory::Write32(driveInfoPtr + 0x4, 0x20060526); // release date
        Memory::Write32(driveInfoPtr + 0x8, 0x41000000);
    }
    InvokeDvdLowCallback(callback, DvdReadContract::kInterruptTransferComplete);
    CompleteDvdCancelState();
    return 1;
}
OPGA_PLATFORM(0x801FED0C /*mkw:80165A30*/, DVDLowInquiry_80165A30);

// 0x80164AAC -> DVDLowReadDiskID
// GOQEAF's DVDLowReadDiskID (801FEB50) issues DI command 0xA8000040 for 0x20 bytes at disc offset 0 (DICMDBUF0-2,
// DIMAR, DILENGTH), so the ID is the first 0x20 bytes of boot.bin: game code, maker, disc number, version, and the
// GameCube magic 0xC2339F3D at 0x1C; 0x18 is 0 on this disc.
extern "C" int32_t DVDLowReadDiskID_80164AAC(uint32_t diskIdPtr, uint32_t callback) {
    const bool succeeded = diskIdPtr != 0 && ReadDiscToGuest(0, DvdDiscContract::kDiskIdSize, diskIdPtr);
    const auto completion = DvdReadContract::CompletionFor(succeeded);
    InvokeDvdLowCallback(callback, completion.callbackResult);
    CompleteDvdCancelState();
    return 1;
}
OPGA_PLATFORM(0x801FEB50 /*mkw:80164AAC*/, DVDLowReadDiskID_80164AAC);

// Host files need no head positioning.
extern "C" int32_t DVDLowSeek_801664E0(uint32_t offset, uint32_t callback) {
    (void)offset;
    InvokeDvdLowCallback(callback, DvdReadContract::kInterruptTransferComplete);
    CompleteDvdCancelState();
    return 1;
}
OPGA_PLATFORM(0x801FEA90 /*mkw:801664E0*/, DVDLowSeek_801664E0);

// 0x80166330 -> DVDLowRead(addr, length, offset, cb)
// The offset is a disc byte offset: GOQEAF's command issue (801FE668) writes offset >> 2 into DICMDBUF1. The DVD
// state machine (801FFD40, 80200668, 8020079C, 80200F0C) reads the boot block, bi2 and the FST through it.
extern "C" int32_t DVDLowRead_80166330(uint32_t buffer, uint32_t length, uint32_t offset, uint32_t callback)
{
    const auto completion = DvdReadContract::CompletionFor(ReadDiscToGuest(offset, length, buffer));
    InvokeDvdLowCallback(callback, completion.callbackResult);
    CompleteDvdCancelState();
    return completion.returnValue;
}
OPGA_PLATFORM(0x801FE7F8 /*mkw:80166330*/, DVDLowRead_80166330);

// DVDLowUnencryptedRead, __DVDCheckDevice and DVDLowClearCoverInterrupt are RVL-only (IOS DI
// ioctls). GOQEAF's low layer (801FE668..801FF098) has DVDLowRead / Seek / WaitCoverClose 801FEB24
// / ReadDiskID / StopMotor 801FEBF4 / RequestError 801FEC80 / Inquiry / Audio* / Reset / Break
// 801FF024 / ClearCallback 801FF038 / __DVDLowSetWAType and none of the three.

