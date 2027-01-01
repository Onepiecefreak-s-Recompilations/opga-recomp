// The AFS writer, the ports of ADXF's partition load (adxf_GetPtStat 802AA258) and lookup (adxf_GetFnameRangeEx
// 802A883C), and the composed AFS files (runtime/src/mods/afs_writer.cpp; docs/mod-system-phase2.md step 2). Synthetic
// archives always; the disc's oga_bgm.afs and eventeng.afs when the extracted disc is there (OPGA_TEST_DISC_FILES, default
// the workspace's data/extract/files): each header rebuilt byte for byte, and compositions over them read back with the
// CRI ports. Without the disc those checks are skipped with a line saying so.
#include "mods/afs_writer.h"
#include "mods/composed_file.h"

#include "test_temp_dir.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace mods;

namespace {

int g_failures = 0;
fs::path g_base;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

std::string Hex(uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

std::vector<uint8_t> Fill(size_t size, uint8_t seed) {
    std::vector<uint8_t> out(size);
    for (size_t i = 0; i < size; ++i) out[i] = static_cast<uint8_t>(seed + i * 7);
    return out;
}

void WriteFile(const fs::path& path, const std::vector<uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

std::vector<uint8_t> ReadFile(const fs::path& path, uint64_t offset = 0, uint64_t length = UINT64_MAX) {
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec || offset >= size) return {};
    const uint64_t take = std::min<uint64_t>(size - offset, length);
    std::vector<uint8_t> out(static_cast<size_t>(take));
    std::ifstream file(path, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(offset));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(take));
    return out;
}

std::vector<uint8_t> ReadComposed(const ComposedFile& file, uint64_t offset, uint64_t length) {
    std::vector<uint8_t> out(static_cast<size_t>(length));
    ComposedReadError error;
    if (length != 0 && !file.Read(offset, static_cast<uint32_t>(length), out.data(), error)) {
        Check(false, "composed read at " + Hex(offset) + ": " + error.reason + " " + error.source);
        return {};
    }
    return out;
}

fs::path NewRoot(const std::string& name) {
    const fs::path root = g_base / name;
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    return root;
}

// A synthetic AFS laid out like the disc's: the writer's header, the entries back to back, the name table, a sector end.
void MakeAfs(const fs::path& path, const std::vector<std::vector<uint8_t>>& entries, const std::vector<std::string>& names,
             uint32_t minFirst = 0x800) {
    std::vector<uint32_t> sizes;
    for (const auto& e : entries) sizes.push_back(static_cast<uint32_t>(e.size()));
    const afs::Layout layout = afs::Place(sizes, minFirst, static_cast<uint32_t>(entries.size() * afs::kNameRecord));
    std::vector<uint8_t> bytes = afs::WriteHeader(layout, sizes);
    bytes.resize(static_cast<size_t>(layout.size), 0);
    for (size_t i = 0; i < entries.size(); ++i) {
        std::memcpy(bytes.data() + layout.offsets[i], entries[i].data(), entries[i].size());
        const std::vector<uint8_t> record = afs::NameRecord(names[i]);
        std::memcpy(bytes.data() + layout.nameTableOffset + i * afs::kNameRecord, record.data(), record.size());
    }
    WriteFile(path, bytes);
}

std::optional<afs::CriPartition> CriPartitionOf(const ComposedFile& file) {
    const std::vector<uint8_t> head = ReadComposed(file, 0, std::min<uint64_t>(file.size, 0x20000));
    return afs::CriLoad(head.data(), head.size());
}

// Entry `index` of a composed AFS where ADXF finds it, `size` bytes.
std::vector<uint8_t> CriEntry(const ComposedFile& file, const std::optional<afs::CriPartition>& partition, int64_t index,
                              uint32_t size) {
    if (!partition) return {};
    const auto found = afs::CriFind(*partition, index);
    if (!found || found->second != afs::Sectors(size)) return {};
    return ReadComposed(file, found->first, size);
}

std::vector<uint8_t> CriEntry(const ComposedFile& file, int64_t index, uint32_t size) {
    return CriEntry(file, CriPartitionOf(file), index, size);
}

std::optional<afs::Archive> ComposedHeader(const ComposedFile& file) {
    const std::vector<uint8_t> head = ReadComposed(file, 0, std::min<uint64_t>(file.size, 0x20000));
    return afs::ParseHeader(head.data(), head.size());
}

bool HasLine(const AfsComposeResult& r, ReportLine::Level level, const std::string& text) {
    for (const ReportLine& line : r.report) {
        if (line.level == level && line.text.find(text) != std::string::npos) return true;
    }
    return false;
}

const ArchiveEntry* Row(const AfsComposeResult& r, int64_t index, const std::string& mod) {
    for (const ArchiveEntry& e : r.entries) {
        if (e.index == index && e.mod == mod) return &e;
    }
    return nullptr;
}

// ---- the writer and the CRI ports ----

void WriterAndCri() {
    const fs::path root = NewRoot("writer");
    const std::vector<std::vector<uint8_t>> entries = {Fill(0x900, 1), Fill(0x10, 2), Fill(0x1800, 3), Fill(0, 4),
                                                       Fill(5, 5)};
    MakeAfs(root / "a.afs", entries, {"a.adx", "b.adx", "c.adx", "d.adx", "e.adx"});
    std::string error;
    const auto archive = afs::ReadArchive(root / "a.afs", &error);
    Check(archive && archive->count == 5 && archive->names[2] == "c.adx" && archive->nameTable.size == 5 * 0x30,
          "writer: read back the synthetic header and name table: " + error);
    if (!archive) return;
    Check(archive->entries[0].offset == 0x800 && archive->entries[1].offset == 0x1800 &&
              archive->entries[2].offset == 0x2000 && archive->entries[3].offset == 0x3800 &&
              archive->entries[4].offset == 0x3800 && archive->nameTable.offset == 0x4000 && archive->fileSize == 0x4800,
          "writer: back to back at ceil(size / 0x800) sectors, a 0-byte entry takes none, the name table last");
    const std::vector<uint8_t> header = ReadFile(root / "a.afs", 0, 0x800);
    const auto partition = afs::CriLoad(header.data(), header.size(), &error);
    Check(partition && partition->count == 5 && partition->firstSector == 1, "cri: the partition load: " + error);
    if (partition) {
        for (int64_t i = 0; i < 5; ++i) {
            const auto found = afs::CriFind(*partition, i);
            Check(found && found->first == archive->entries[static_cast<size_t>(i)].offset,
                  "cri: entry " + std::to_string(i) + " where the header stores it");
        }
        Check(!afs::CriFind(*partition, 5) && !afs::CriFind(*partition, -1), "cri: E9040828 for an index out of range");
    }
    // ADXF rounds entry 0 down to its sector and ignores the stored offsets after it.
    std::vector<uint8_t> odd = header;
    odd[8] = 0x10;  // entry 0 at 0x810
    odd[16] = 0x00; odd[17] = 0x70;  // entry 1 stored at 0x7000
    const auto oddPartition = afs::CriLoad(odd.data(), odd.size());
    Check(oddPartition && oddPartition->firstSector == 1 && afs::CriFind(*oddPartition, 1)->first == 0x1800,
          "cri: entry 0 rounded down, entry 1 by the rule, not the stored offset");
    std::vector<uint8_t> big = header;
    big[12 + 8 * 2 + 3] = 0x08;  // entry 2: 0x08001800 bytes, 0x10003 sectors
    Check(!afs::CriLoad(big.data(), big.size(), &error) && error.find("E2122501") != std::string::npos,
          "cri: E2122501 for an entry of 128 MiB or more");
    std::vector<uint8_t> many = header;
    many[6] = 0x01;  // 0x10005 entries
    Check(!afs::CriLoad(many.data(), many.size(), &error) && error.find("E0040702") != std::string::npos,
          "cri: E0040702 for more than 0x10000 entries");
    Check(!afs::CriLoad(reinterpret_cast<const uint8_t*>("FSM_v1.2"), 8, &error), "cri: E0040701 without the magic");

    // Rebuilding the header with no change gives the bytes it was read from.
    std::vector<uint32_t> sizes;
    for (const afs::Entry& e : archive->entries) sizes.push_back(e.size);
    const afs::Layout layout = afs::Place(sizes, archive->entries[0].offset, archive->nameTable.size);
    Check(afs::WriteHeader(layout, sizes) == header && layout.size == archive->fileSize,
          "writer: the unchanged header byte for byte");

    // The header grows: 1,022 entries fit 0x2000, 1,023 need 0x2800; 1,534 fit 0x3000.
    Check(afs::Place(std::vector<uint32_t>(1022, 0), 0x2000, 0).first == 0x2000 &&
              afs::Place(std::vector<uint32_t>(1023, 0), 0x2000, 0).first == 0x2800 &&
              afs::Place(std::vector<uint32_t>(1534, 0), 0x3000, 0).first == 0x3000 &&
              afs::Place(std::vector<uint32_t>(1535, 0), 0x3000, 0).first == 0x3800,
          "writer: the header past 0x2000 (1,022 entries) and 0x3000 (1,534)");
    Check(afs::StreamIdBase("oga_bgm.afs") == 0x8000 && afs::StreamIdBase("EVENTENG.AFS") == 0xA000 &&
              afs::StreamIdBase("other.afs") == 0,
          "stream ids: 0x8000 + n for oga_bgm.afs, 0xA000 + n for eventeng.afs");
}

// ---- composition ----

void Compose() {
    const fs::path root = NewRoot("compose");
    const std::vector<std::vector<uint8_t>> vanilla = {Fill(0x900, 1), Fill(0x10, 2), Fill(0x1800, 3), Fill(5, 4)};
    MakeAfs(root / "oga_bgm.afs", vanilla, {"a.adx", "b.adx", "c.adx", "d.adx"});
    const std::vector<uint8_t> m1b = Fill(0x1000, 0x11), m1c = Fill(0x801, 0x12), m1new = Fill(0x30, 0x13),
                               m1zz = Fill(0x800, 0x14), m2b = Fill(0x22, 0x21), m2new = Fill(0x1801, 0x22),
                               m2late = Fill(7, 0x23);
    WriteFile(root / "m1" / "0001.bin", m1b);       // b by index
    WriteFile(root / "m1" / "@C.ADX", m1c);         // c by name, other case
    WriteFile(root / "m1" / "new.adx", m1new);      // appended: 4
    WriteFile(root / "m1" / "zz.adx", m1zz);        // appended: 5
    WriteFile(root / "m1" / "0099.adx", Fill(3, 0));  // no such entry
    WriteFile(root / "m1" / "@nope.adx", Fill(3, 0)); // no such name
    WriteFile(root / "m1" / "sub" / "x.adx", Fill(3, 0));  // a folder
    WriteFile(root / "m2" / "1.adx", m2b);          // b again: over m1
    WriteFile(root / "m2" / "0004.adx", m2new);     // m1's appended new.adx
    WriteFile(root / "m2" / "a.adx", Fill(9, 0x24));  // appended though entry 0 has that name: 6
    WriteFile(root / "m2" / "late.adx", m2late);    // appended: 7

    AfsComposeInput input;
    input.name = "oga_bgm.afs";
    input.base = root / "oga_bgm.afs";
    input.sources = {{"m1", root / "m1"}, {"m2", root / "m2"}};
    input.cacheDirectory = root / "cache";
    const AfsComposeResult r = ComposeAfs(input);
    Check(r.file && !r.refused, "compose: composed");
    if (!r.file) return;
    Check(r.count == 8 && r.baseCount == 4 && r.appended == 4 && r.replaced == 2 && r.first == 0x800,
          "compose: 8 entries, 4 appended, b and c replaced, entry 0 where it was");
    Check(HasLine(r, ReportLine::Level::Warning, "files/oga_bgm.afs/0099.adx: oga_bgm.afs has no entry 99") &&
              HasLine(r, ReportLine::Level::Warning, "has no entry named 'nope.adx'") &&
              HasLine(r, ReportLine::Level::Warning, "files/oga_bgm.afs/sub/: an AFS has no folders") &&
              HasLine(r, ReportLine::Level::Warning, "a.adx: appended as a new entry, though entry 0 has that name"),
          "compose: the skipped files and the appended twin are reported");
    const ArchiveEntry* b1 = Row(r, 1, "m1");
    const ArchiveEntry* b2 = Row(r, 1, "m2");
    const ArchiveEntry* c1 = Row(r, 2, "m1");
    const ArchiveEntry* n1 = Row(r, 4, "m1");
    const ArchiveEntry* n2 = Row(r, 4, "m2");
    const ArchiveEntry* late = Row(r, 7, "m2");
    Check(b1 && b1->over == "vanilla" && b1->path == "b.adx" && b1->streamId == 0x8001 && b2 && b2->over == "m1",
          "compose: b replaced by m1 over the archive, then by m2 over m1 (E3)");
    Check(c1 && c1->over == "vanilla" && c1->path == "c.adx", "compose: @C.ADX replaces c.adx");
    Check(n1 && n1->over.empty() && n1->path == "new.adx" && n1->streamId == 0x8004 && n2 && n2->over == "m1",
          "compose: m1 appends new.adx at 4, m2 replaces it");
    Check(late && late->over.empty() && late->streamId == 0x8007 && Row(r, 5, "m1") && Row(r, 6, "m2") &&
              Row(r, 6, "m2")->path == "a.adx",
          "compose: appended indexes in load order, then by file name");
    Check(r.entries.size() == 8 && r.entries.front().index == 1 && r.entries.back().index == 7,
          "compose: one row per mod file served, by index");

    // ADXF's rule over the written header finds every entry, with the bytes of its source.
    const std::vector<std::vector<uint8_t>> expect = {vanilla[0], m2b, m1c, vanilla[3], m2new, m1zz, Fill(9, 0x24),
                                                      m2late};
    for (size_t i = 0; i < expect.size(); ++i) {
        Check(CriEntry(*r.file, static_cast<int64_t>(i), static_cast<uint32_t>(expect[i].size())) == expect[i],
              "compose: entry " + std::to_string(i) + " where ADXF finds it");
    }
    const auto header = ComposedHeader(*r.file);
    Check(header && header->count == 8 && header->entries[4].size == m2new.size() &&
              header->nameTable.size == 8 * 0x30 && r.file->size == afs::Sectors(header->nameTable.offset + 8 * 0x30) * 0x800,
          "compose: the stored sizes, the name table after the last entry, a sector end");
    if (header) {
        const std::vector<uint8_t> names = ReadComposed(*r.file, header->nameTable.offset, 8 * 0x30);
        Check(names.size() == 8 * 0x30 && std::string(reinterpret_cast<const char*>(names.data()) + 1 * 0x30) == "b.adx" &&
                  std::string(reinterpret_cast<const char*>(names.data()) + 4 * 0x30) == "new.adx" &&
                  std::string(reinterpret_cast<const char*>(names.data()) + 7 * 0x30) == "late.adx",
              "compose: replaced entries keep their name record, appended ones get their file name");
        const std::vector<uint8_t> gap = ReadComposed(*r.file, header->entries[1].offset + m2b.size(),
                                                      0x800 - m2b.size());
        Check(std::all_of(gap.begin(), gap.end(), [](uint8_t v) { return v == 0; }), "compose: zeros up to the next sector");
    }
    Check(r.head == AfsComposeResult::Head::Written && fs::exists(root / "cache" / "oga_bgm.afs.head") &&
              fs::exists(root / "cache" / "oga_bgm.afs.stamp") &&
              fs::file_size(root / "cache" / "oga_bgm.afs.head") == 0x800 + 8 * 0x30,
          "compose: the header and name table written to the cache (E4)");
    const AfsComposeResult again = ComposeAfs(input);
    Check(again.file && again.head == AfsComposeResult::Head::Reused, "compose: the cached head reused");
    WriteFile(root / "m2" / "late.adx", Fill(8, 0x23));
    const AfsComposeResult changed = ComposeAfs(input);
    Check(changed.file && changed.head == AfsComposeResult::Head::Written, "compose: another mod file size rewrites it");
    AfsComposeInput memory = input;
    memory.cacheDirectory.clear();
    const AfsComposeResult inMemory = ComposeAfs(memory);
    Check(inMemory.file && inMemory.head == AfsComposeResult::Head::Memory &&
              CriEntry(*inMemory.file, 2, static_cast<uint32_t>(m1c.size())) == m1c,
          "compose: without a cache the head is served from memory");

    // The first read of a mod range names the mod.
    if (header) {
        const ComposedRange* range = r.file->TakeFirstModRead(header->entries[2].offset);
        Check(range && r.file->mods[static_cast<size_t>(range->mod)] == "m1" &&
                  range->label == "#2 c.adx (stream 0x8002)" && !r.file->TakeFirstModRead(header->entries[2].offset),
              "compose: the first read of entry 2 is logged once as m1's");
        Check(!r.file->TakeFirstModRead(header->entries[0].offset), "compose: the archive's entries are not logged");
    }

    // No mod file: nothing composed.
    AfsComposeInput none = input;
    none.sources = {{"empty", root / "empty"}};
    const AfsComposeResult nothing = ComposeAfs(none);
    Check(!nothing.file && !nothing.refused && nothing.entries.empty(), "compose: no mod file, nothing");
}

void Limits() {
    const fs::path root = NewRoot("limits");
    MakeAfs(root / "base.afs", {Fill(0x10, 1), Fill(0x10, 2)}, {"a.adx", "b.adx"});
    const auto compose = [&](const std::string& mod, const std::vector<std::pair<std::string, size_t>>& files,
                             AfsLimits limits = {}) {
        const fs::path folder = root / mod;
        for (const auto& [name, size] : files) WriteFile(folder / name, Fill(size, 9));
        AfsComposeInput input;
        input.name = "eventeng.afs";
        input.base = root / "base.afs";
        input.sources = {{mod, folder}};
        input.limits = limits;
        return ComposeAfs(input);
    };
    const AfsComposeResult twice = compose("twice", {{"1.adx", 4}, {"@B.adx", 4}});
    Check(twice.refused && !twice.file && HasLine(twice, ReportLine::Level::Error, "name the same entry 1") &&
              HasLine(twice, ReportLine::Level::Error, "the disc's eventeng.afs is served as it is"),
          "limits: two files of one mod naming one entry refuse the composition");
    const AfsComposeResult longName = compose("long", {{std::string(32, 'n') + ".adx", 4}});
    Check(longName.refused && HasLine(longName, ReportLine::Level::Error, "more than the 31 a name record holds"),
          "limits: an appended name longer than 31 characters");
    AfsLimits small;
    small.maxEntrySize = 0x100;
    const AfsComposeResult large = compose("large", {{"0.adx", 0x101}}, small);
    Check(large.refused && HasLine(large, ReportLine::Level::Error, "more than 256"), "limits: an entry past the size limit");
    Check(AfsLimits{}.maxEntrySize == 0x7FFF800, "limits: 0xFFFF sectors per entry, below 128 MiB");
    AfsLimits tiny;
    tiny.maxSize = 0x2000;
    const AfsComposeResult whole = compose("whole", {{"big.adx", 0x2000}}, tiny);
    Check(whole.refused && HasLine(whole, ReportLine::Level::Error, "the composed file has"), "limits: the composed size");
    Check(AfsLimits{}.maxSize == 0x7FFFFFFF, "limits: below 2 GiB");

    // 0x2000 entries at most: 0x1FFE in the archive, 2 appended fit; 3 do not.
    const fs::path full = root / "full.afs";
    MakeAfs(full, std::vector<std::vector<uint8_t>>(0x1FFE), std::vector<std::string>(0x1FFE, "z.adx"), 0x2000);
    const auto fill = [&](const std::string& mod, int count) {
        for (int i = 0; i < count; ++i) WriteFile(root / mod / ("add" + std::to_string(i) + ".adx"), Fill(0x10, 1));
        AfsComposeInput input;
        input.name = "oga_bgm.afs";
        input.base = full;
        input.sources = {{mod, root / mod}};
        return ComposeAfs(input);
    };
    const AfsComposeResult fits = fill("fits", 2);
    Check(fits.file && fits.count == 0x2000 && fits.first == 0x10800 && fits.entries.back().streamId == 0x9FFF,
          "limits: 0x2000 entries fit (the header grows to 0x10010 bytes, entry 0 at 0x10800, the last id 0x9FFF)");
    if (fits.file) {
        Check(CriEntry(*fits.file, 0x1FFF, 0x10) == Fill(0x10, 1), "limits: ADXF finds entry 0x1FFF");
    }
    const AfsComposeResult over = fill("over", 3);
    Check(over.refused && !over.file && HasLine(over, ReportLine::Level::Error, "8193 entries, more than 0x2000"),
          "limits: 0x2001 entries refuse the composition");
}

void HeaderGrowth() {
    const fs::path root = NewRoot("growth");
    std::vector<std::vector<uint8_t>> entries(1022);
    for (size_t i = 0; i < entries.size(); ++i) entries[i] = Fill(1 + i % 5, static_cast<uint8_t>(i));
    MakeAfs(root / "oga_bgm.afs", entries, std::vector<std::string>(entries.size(), "v.adx"), 0x2000);
    WriteFile(root / "m" / "grow.adx", Fill(0x40, 0x77));
    AfsComposeInput input;
    input.name = "oga_bgm.afs";
    input.base = root / "oga_bgm.afs";
    input.sources = {{"m", root / "m"}};
    const AfsComposeResult r = ComposeAfs(input);
    Check(r.file && r.count == 1023 && r.baseFirst == 0x2000 && r.first == 0x2800 && r.moved == 1022,
          "growth: the 1,023rd entry moves entry 0 to 0x2800 and every entry with it");
    if (!r.file) return;
    const auto partition = CriPartitionOf(*r.file);
    bool same = true;
    for (size_t i = 0; i < entries.size(); ++i) {
        same = same && CriEntry(*r.file, partition, static_cast<int64_t>(i), static_cast<uint32_t>(entries[i].size())) ==
                           entries[i];
    }
    Check(same, "growth: ADXF finds every moved entry with its bytes");
    Check(CriEntry(*r.file, 1022, 0x40) == Fill(0x40, 0x77) && r.entries.size() == 1 && r.entries[0].streamId == 0x83FE,
          "growth: the appended entry 1022 (stream 0x83FE)");
}

// ---- the disc ----

fs::path DiscFiles() {
    if (const char* env = std::getenv("OPGA_TEST_DISC_FILES")) return fs::path(env);
#ifdef OPGA_TEST_DISC_FILES
    return fs::path(OPGA_TEST_DISC_FILES);
#else
    return {};
#endif
}

// Rebuilding the disc's header with no change gives its bytes; ADXF's rule finds every stored offset.
void DiscRebuild(const fs::path& path, uint32_t count, uint32_t first) {
    const std::string name = path.filename().string();
    std::string error;
    const auto archive = afs::ReadArchive(path, &error);
    Check(archive && archive->count == count && archive->entries[0].offset == first &&
              archive->nameTable.size == count * 0x30 && archive->nameRecords.size() == count * 0x30,
          "disc: " + name + " has " + std::to_string(count) + " entries from " + Hex(first) + ": " + error);
    if (!archive) return;
    std::vector<uint32_t> sizes;
    for (const afs::Entry& e : archive->entries) sizes.push_back(e.size);
    const afs::Layout layout = afs::Place(sizes, archive->entries[0].offset, archive->nameTable.size);
    const std::vector<uint8_t> header = afs::WriteHeader(layout, sizes);
    Check(header.size() == first && header == ReadFile(path, 0, first),
          "disc: " + name + " rebuilt with no change gives the vanilla header byte for byte");
    bool offsets = true;
    for (uint32_t i = 0; i < count; ++i) offsets = offsets && layout.offsets[i] == archive->entries[i].offset;
    Check(offsets && layout.nameTableOffset == archive->nameTable.offset && layout.size == archive->fileSize,
          "disc: " + name + " every offset, the name table and the file size as the writer places them");
    const auto partition = afs::CriLoad(header.data(), header.size(), &error);
    bool cri = partition.has_value();
    for (uint32_t i = 0; cri && i < count; ++i) cri = afs::CriFind(*partition, i)->first == archive->entries[i].offset;
    Check(cri, "disc: " + name + " ADXF's rule finds every stored offset");
}

void Disc() {
    const fs::path files = DiscFiles();
    const fs::path bgm = files / "oga_bgm.afs";
    const fs::path event = files / "eventeng.afs";
    std::error_code ec;
    if (files.empty() || !fs::is_regular_file(bgm, ec) || !fs::is_regular_file(event, ec)) {
        std::printf("afs writer: no extracted disc at %s; the disc checks are skipped\n", files.string().c_str());
        return;
    }
    DiscRebuild(bgm, 878, 0x2000);
    DiscRebuild(event, 1409, 0x3000);
    const auto archive = afs::ReadArchive(bgm);
    if (!archive) return;
    Check(archive->names[189] == "bgm_title.adx" && archive->names[190] == "bgm_titlefx.adx" &&
              archive->names[191] == "bgm_tours.adx" && archive->entries[189].offset == 0x11479800,
          "disc: entry 189 is bgm_title.adx at 0x11479800 (stream 0x80BD, the title music)");

    // The title music replaced with bgm_tours (191, 0x3EC000 bytes for 0x3D3000), two entries appended.
    const fs::path root = NewRoot("disc");
    const afs::Entry tours = archive->entries[191];
    const std::vector<uint8_t> toursBytes = ReadFile(bgm, tours.offset, tours.size);
    WriteFile(root / "title" / "0189.adx", toursBytes);
    WriteFile(root / "title" / "mod_new_a.adx", Fill(0x1234, 1));
    WriteFile(root / "title" / "mod_new_b.adx", Fill(0x20000, 2));
    AfsComposeInput input;
    input.name = "oga_bgm.afs";
    input.base = bgm;
    input.sources = {{"title", root / "title"}};
    input.cacheDirectory = root / "cache";
    const AfsComposeResult r = ComposeAfs(input);
    Check(r.file && r.count == 880 && r.replaced == 1 && r.appended == 2 && r.first == 0x2000 &&
              r.moved == 878 - 190,
          "disc: oga_bgm.afs composed: 189 replaced, 878 and 879 appended, entries 190.. moved");
    if (!r.file) return;
    const auto header = ComposedHeader(*r.file);
    const uint64_t shift = (afs::Sectors(tours.size) - afs::Sectors(archive->entries[189].size)) * 0x800;
    Check(shift == 0x19000 && header && header->entries[189].offset == 0x11479800 &&
              header->entries[190].offset == archive->entries[190].offset + shift &&
              header->entries[877].offset == archive->entries[877].offset + shift,
          "disc: entry 189 stays at 0x11479800, the later entries move by 0x19000");
    Check(CriEntry(*r.file, 189, tours.size) == toursBytes, "disc: ADXF finds the mod's bytes at entry 189");
    const afs::Entry titlefx = archive->entries[190];
    Check(CriEntry(*r.file, 190, titlefx.size) == ReadFile(bgm, titlefx.offset, titlefx.size),
          "disc: ADXF finds bgm_titlefx (190) with its vanilla bytes at the moved offset");
    for (const uint32_t i : {0u, 100u, 188u, 500u, 877u}) {
        const afs::Entry e = archive->entries[i];
        Check(CriEntry(*r.file, i, e.size) == ReadFile(bgm, e.offset, e.size),
              "disc: entry " + std::to_string(i) + " reads its vanilla bytes");
    }
    Check(CriEntry(*r.file, 878, 0x1234) == Fill(0x1234, 1) && CriEntry(*r.file, 879, 0x20000) == Fill(0x20000, 2),
          "disc: the appended entries 878 and 879");
    const ArchiveEntry* title = Row(r, 189, "title");
    Check(title && title->path == "bgm_title.adx" && title->streamId == 0x80BD && title->over == "vanilla" &&
              Row(r, 878, "title") && Row(r, 878, "title")->streamId == 0x836E && Row(r, 879, "title")->streamId == 0x836F,
          "disc: the rows: 189 bgm_title.adx (0x80BD), 878 (0x836E), 879 (0x836F)");
    const ComposedRange* first = r.file->TakeFirstModRead(0x11479800);
    Check(first && first->label == "#189 bgm_title.adx (stream 0x80BD)", "disc: the log label of the title music");
    Check(r.file->ranges.size() == 7, "disc: seven ranges: header, vanilla 0-188, 189, vanilla 190-877, 878, 879, names");

    // eventeng.afs: two entries appended keep every vanilla offset.
    WriteFile(root / "event" / "mod_voice_a.adx", Fill(0x900, 3));
    WriteFile(root / "event" / "mod_voice_b.adx", Fill(0x10, 4));
    AfsComposeInput eventInput;
    eventInput.name = "eventeng.afs";
    eventInput.base = event;
    eventInput.sources = {{"event", root / "event"}};
    const AfsComposeResult e = ComposeAfs(eventInput);
    Check(e.file && e.count == 1411 && e.moved == 0 && e.first == 0x3000 && Row(e, 1409, "event") &&
              Row(e, 1409, "event")->streamId == 0xA581 && Row(e, 1410, "event")->streamId == 0xA582,
          "disc: eventeng.afs + 2: indexes 1409 and 1410 (0xA581, 0xA582), no vanilla entry moved");

    // The header grows past 0x2000: 145 appended entries make 1,023.
    for (int i = 0; i < 145; ++i) {
        char file[32];
        std::snprintf(file, sizeof(file), "grow_%03d.adx", i);
        WriteFile(root / "grow" / file, Fill(16, static_cast<uint8_t>(i)));
    }
    AfsComposeInput growInput = input;
    growInput.sources = {{"grow", root / "grow"}};
    growInput.cacheDirectory.clear();
    const AfsComposeResult g = ComposeAfs(growInput);
    Check(g.file && g.count == 1023 && g.first == 0x2800 && g.moved == 878,
          "disc: 1,023 entries move entry 0 to 0x2800 and every vanilla entry by 0x800");
    if (g.file) {
        for (const uint32_t i : {0u, 189u, 877u}) {
            const afs::Entry entry = archive->entries[i];
            Check(CriEntry(*g.file, i, entry.size) == ReadFile(bgm, entry.offset, entry.size),
                  "disc: grown header, entry " + std::to_string(i) + " found with its vanilla bytes");
        }
        Check(CriEntry(*g.file, 1022, 16) == Fill(16, 144), "disc: grown header, the last appended entry");
    }
}

}  // namespace

int main() {
    std::error_code ec;
    g_base = test::RunTempDir("opga_afs_writer_tests");
    fs::remove_all(g_base, ec);
    fs::create_directories(g_base, ec);
    WriterAndCri();
    Compose();
    Limits();
    HeaderGrowth();
    Disc();
    fs::remove_all(g_base, ec);
    if (g_failures != 0) {
        std::fprintf(stderr, "%d afs writer check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("afs writer: all checks passed\n");
    return 0;
}
