#pragma once

// The composed AFS files (mod system phase 2 step 2, docs/mod-system-phase2.md E1-E5; vault references/afs "Layout",
// "How the game reads it", "Writing an AFS"). CRI AFS is little-endian: "AFS\0", the entry count n, n pairs
// {u32 offset, u32 size}, then {offset, size} of the name table (n records of 0x30 bytes: a NUL-padded 32-byte name,
// six u16 of date and time, a u32). The game's ADXF (adxf_GetPtStat 802AA258) keeps only the sector of entry 0
// (offset0 >> 11, rounded down) and ceil(size / 0x800) of every entry as a u16; adxf_GetFnameRangeEx 802A883C finds entry
// i at the sector of entry 0 plus the sector counts of entries 0..i-1. So a written AFS has entry 0 on a sector and every
// later entry back to back at ceil(size / 0x800) sectors after the one before; the header (8 + 8 * (n + 1) bytes) grows
// past 0x2000 (1,022 entries) or 0x3000 (1,534) and then moves entry 0; the name table follows the last entry and the file
// ends on a sector.
//
// ComposeAfs takes the AFS the DVD layer would serve (oga_bgm.afs or eventeng.afs of the disc, or a mod's whole file) and
// the files/<name>.afs/ folders of the mods that are on, in load order, and returns a range map (mods/composed_file.h):
//
//   [0, entry 0)                  the written header, from Cache/mods/<set-hash>/<name>.head
//   each entry, back to back      the archive's bytes (runs of untouched entries are one range) or a mod's file
//   [name table, + n * 0x30)      the name table, from the same .head file after the header
//
// Mod paths (E2), one folder level: <index>.<ext> (a decimal index, "0189.adx" or "189.adx") or @<entry name> (the name
// in the name table, matched without case: "@bgm_title.adx") replaces that entry; any other file name is appended. A mod's
// replacements apply to the entries as the earlier mods left them (an earlier mod's appended entry can be replaced), then
// its appended files take the next indexes in file-name order; a replaced entry keeps its name record, an appended one
// gets its file name. Later mods win (E3): each mod file gets one ArchiveEntry row (over the archive's entry, an earlier
// mod's, or new) with its index and stream id (0x8000 + index for oga_bgm.afs, 0xA000 + index for eventeng.afs; 0 for
// another name). Skipped with a warning: a subfolder, an index or a name the archive does not have.
//
// Limits (E5) refuse the whole composition with an error, and the archive is served as it is: more than 0x2000 entries
// (the stream id decode 80232FC0 gives indexes 0..0x1FFF, and the ptinfo buffer of LsStream::Init 80234490 holds 0x2001
// sector counts), an entry of 0x10000 sectors or more (128 MiB, "E2122501 AFS file has 128MB or more"), a composed file of
// 2 GiB or more, an appended name over 31 characters or outside printable ASCII, two files of one mod naming one entry.
// Every written header is read back with the ports of adxf_GetPtStat and adxf_GetFnameRangeEx before it is served.
//
// The cache (E4): <cacheDirectory>/<name>.head (header, then name table) and <name>.stamp (writer version, base size and
// time, head size and FNV-1a 64), like the oga2.apf head of step 1: rebuilt in memory at every start, rewritten only when
// the stamp or the bytes differ, served from memory when the folder cannot be written.

#include "mods/composed_file.h"
#include "mods/report.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods {

namespace afs {

inline constexpr uint32_t kSector = 0x800;
inline constexpr uint32_t kNameRecord = 0x30;
inline constexpr uint32_t kNameBytes = 32;
// adxf_LoadPartitionNw / adxf_GetPtStat: the count against 0x10000 ("E0040702"), the sector counts as u16 ("E2122501").
inline constexpr uint32_t kCriMaxCount = 0x10000;
inline constexpr uint32_t kCriMaxSectors = 0xFFFF;

struct Entry {
    uint32_t offset = 0;
    uint32_t size = 0;
};

// The header and the name table of an AFS file.
struct Archive {
    uint32_t count = 0;
    std::vector<Entry> entries;
    Entry nameTable;                  // {0, 0} when the header has none
    uint64_t fileSize = 0;
    std::vector<uint8_t> nameRecords; // count * 0x30 bytes when the name table could be read; empty otherwise
    std::vector<std::string> names;   // the record names (empty strings without a name table)

    uint32_t HeaderSize() const { return 8 + 8 * (count + 1); }
};

inline uint64_t Sectors(uint64_t size) { return (size + kSector - 1) / kSector; }
inline uint64_t HeaderSizeFor(uint64_t count) { return 8 + 8 * (count + 1); }

// The header of an AFS from its first bytes (at least 8 + 8 * (n + 1)); the name table is not read.
std::optional<Archive> ParseHeader(const uint8_t* data, size_t size, std::string* error = nullptr);
// The header and the name table of an AFS file on disk.
std::optional<Archive> ReadArchive(const std::filesystem::path& path, std::string* error = nullptr);

// Where a writer puts entries of these sizes: entry 0 at max(minFirst, the header rounded up to a sector), each later
// entry ceil(size / 0x800) sectors after the one before, the name table after the last entry, the file end on a sector.
struct Layout {
    uint32_t first = 0;
    std::vector<uint64_t> offsets;
    uint64_t nameTableOffset = 0;
    uint32_t nameTableSize = 0;
    uint64_t size = 0;
};
Layout Place(const std::vector<uint32_t>& sizes, uint32_t minFirst, uint32_t nameTableSize);

// The header bytes [0, layout.first): magic, count, the offsets and sizes, the name table's, zeros after. Offsets of 4 GiB
// or more are cut to 32 bits; ComposeAfs refuses them before.
std::vector<uint8_t> WriteHeader(const Layout& layout, const std::vector<uint32_t>& sizes);

// A name record: the name NUL-padded to 32 bytes (cut at 31), then zeros (date, time, the u32).
std::vector<uint8_t> NameRecord(std::string_view name);

// The port of what ADXF keeps of a partition (adxf_GetPtStat 802AA258) and where it finds an entry
// (adxf_GetFnameRangeEx 802A883C).
struct CriPartition {
    uint32_t count = 0;
    uint32_t firstSector = 0;       // offset0 >> 11, rounded down (802AA488 / 802AA48C)
    std::vector<uint16_t> sectors;  // ceil(size / 0x800) per entry
};
std::optional<CriPartition> CriLoad(const uint8_t* header, size_t size, std::string* error = nullptr);
// The byte offset of entry `index` and its sector count; nullopt for an index outside 0..count-1 ("E9040828").
std::optional<std::pair<uint64_t, uint32_t>> CriFind(const CriPartition& partition, int64_t index);

// The game's stream id base of a disc AFS by its file name (80232FC0): 0x8000 for oga_bgm.afs, 0xA000 for eventeng.afs,
// 0 for any other name.
uint32_t StreamIdBase(std::string_view archiveName);

}  // namespace afs

inline constexpr uint32_t kAfsWriterVersion = 1;

struct AfsLimits {
    uint32_t maxEntries = 0x2000;
    uint64_t maxEntrySize = uint64_t{afs::kCriMaxSectors} * afs::kSector;  // 0x7FFF800: below 128 MiB
    uint64_t maxSize = 0x7FFFFFFFull;
    size_t maxNameLength = afs::kNameBytes - 1;
};

// A file the runtime appends for a mod (phase 3 step 10: the sound service's encoded cues,
// Cache/mods/<set-hash>/sounds/<mod>/<cue>.adx). Always appended, never a replacement whatever its name, after the mod's
// own appended files, in the order given; `shown` names it in the report ("content/sounds/menu.toml cue 'chime'").
struct AfsExtraFile {
    std::string name;            // the entry's name in the name table (printable ASCII, at most 31 characters)
    std::filesystem::path path;  // the host file
    std::string shown;
};

struct AfsSource {
    std::string id;                   // the mod's id
    std::filesystem::path directory;  // <mod>/files/<name>.afs (empty or missing when only `extra` has files)
    std::vector<AfsExtraFile> extra;  // appended after the folder's files
};

struct AfsComposeInput {
    std::string name;                       // "oga_bgm.afs": the log, the report, the cache file names, the stream ids
    std::filesystem::path base;             // the host file of the archive the DVD layer serves
    std::string baseOwner = "vanilla";      // "vanilla", or the id of the mod whose whole file `base` is
    std::vector<AfsSource> sources;         // load order
    std::filesystem::path cacheDirectory;   // Cache/mods/<set-hash>; empty: the head stays in memory
    AfsLimits limits;
};

struct AfsComposeResult {
    enum class Head { None, Written, Reused, Memory };
    std::shared_ptr<ComposedFile> file;  // null: no mod file to serve, or refused
    std::vector<ArchiveEntry> entries;   // one per mod file served, by index, then load order
    std::vector<ReportLine> report;
    bool refused = false;
    Head head = Head::None;
    uint32_t replaced = 0;     // entries whose final data comes from a mod and that the archive had
    uint32_t appended = 0;
    uint32_t baseCount = 0;
    uint32_t count = 0;        // in the composed header
    uint32_t baseFirst = 0;    // entry 0 of the archive
    uint32_t first = 0;        // entry 0 of the composed file
    uint64_t moved = 0;        // entries whose offset changed
};

AfsComposeResult ComposeAfs(const AfsComposeInput& input);

const char* AfsHeadName(AfsComposeResult::Head head);

}  // namespace mods
