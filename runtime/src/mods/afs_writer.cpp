// The AFS reader and writer, the ports of ADXF's partition load and lookup, and the composed AFS files
// (runtime/include/mods/afs_writer.h; docs/mod-system-phase2.md step 2).
#include "mods/afs_writer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>

namespace mods {
namespace afs {
namespace {

uint32_t ReadLe32(const uint8_t* p) {
    return uint32_t{p[0]} | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24;
}

void WriteLe32(uint8_t* p, uint32_t value) {
    p[0] = static_cast<uint8_t>(value);
    p[1] = static_cast<uint8_t>(value >> 8);
    p[2] = static_cast<uint8_t>(value >> 16);
    p[3] = static_cast<uint8_t>(value >> 24);
}

bool ReadAt(std::ifstream& file, uint64_t offset, size_t length, std::vector<uint8_t>& out) {
    out.assign(length, 0);
    file.clear();
    file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!file) return false;
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(length));
    return file.gcount() == static_cast<std::streamsize>(length);
}

bool Fail(std::string* error, std::string text) {
    if (error) *error = std::move(text);
    return false;
}

std::string RecordName(const uint8_t* record) {
    size_t length = 0;
    while (length < kNameBytes && record[length] != 0) ++length;
    return std::string(reinterpret_cast<const char*>(record), length);
}

}  // namespace

std::optional<Archive> ParseHeader(const uint8_t* data, size_t size, std::string* error) {
    if (size < 8 || std::memcmp(data, "AFS", 3) != 0) {
        Fail(error, "no AFS magic (E0040701)");
        return std::nullopt;
    }
    Archive archive;
    archive.count = ReadLe32(data + 4);
    if (archive.count > kCriMaxCount) {
        Fail(error, std::to_string(archive.count) + " entries, more than ADXF's 0x10000 (E0040702)");
        return std::nullopt;
    }
    if (size < archive.HeaderSize()) {
        Fail(error, "the header of " + std::to_string(archive.count) + " entries needs " +
                        std::to_string(archive.HeaderSize()) + " bytes, " + std::to_string(size) + " given");
        return std::nullopt;
    }
    archive.entries.resize(archive.count);
    for (uint32_t i = 0; i < archive.count; ++i) {
        archive.entries[i] = {ReadLe32(data + 8 + 8 * i), ReadLe32(data + 12 + 8 * i)};
    }
    archive.nameTable = {ReadLe32(data + 8 + 8 * archive.count), ReadLe32(data + 12 + 8 * archive.count)};
    archive.names.assign(archive.count, std::string());
    return archive;
}

std::optional<Archive> ReadArchive(const std::filesystem::path& path, std::string* error) {
    std::error_code ec;
    const uint64_t fileSize = std::filesystem::file_size(path, ec);
    std::ifstream file(path, std::ios::binary);
    if (ec || !file) {
        Fail(error, "cannot open the file");
        return std::nullopt;
    }
    std::vector<uint8_t> bytes;
    if (fileSize < 8 || !ReadAt(file, 0, 8, bytes)) {
        Fail(error, "shorter than an AFS header");
        return std::nullopt;
    }
    const uint64_t headerSize = HeaderSizeFor(ReadLe32(bytes.data() + 4));
    if (std::memcmp(bytes.data(), "AFS", 3) == 0 && ReadLe32(bytes.data() + 4) <= kCriMaxCount) {
        if (headerSize > fileSize || !ReadAt(file, 0, static_cast<size_t>(headerSize), bytes)) {
            Fail(error, "the header runs past the file");
            return std::nullopt;
        }
    }
    std::optional<Archive> archive = ParseHeader(bytes.data(), bytes.size(), error);
    if (!archive) return std::nullopt;
    archive->fileSize = fileSize;
    for (uint32_t i = 0; i < archive->count; ++i) {
        const Entry& entry = archive->entries[i];
        if (uint64_t{entry.offset} + entry.size > fileSize) {
            Fail(error, "entry " + std::to_string(i) + " (offset " + std::to_string(entry.offset) + ", " +
                            std::to_string(entry.size) + " bytes) runs past the file");
            return std::nullopt;
        }
    }
    const uint64_t records = uint64_t{archive->count} * kNameRecord;
    const Entry& table = archive->nameTable;
    if (archive->count != 0 && table.offset != 0 && table.size >= records &&
        uint64_t{table.offset} + records <= fileSize && ReadAt(file, table.offset, static_cast<size_t>(records), bytes)) {
        archive->nameRecords = std::move(bytes);
        for (uint32_t i = 0; i < archive->count; ++i) {
            archive->names[i] = RecordName(archive->nameRecords.data() + size_t{i} * kNameRecord);
        }
    }
    return archive;
}

Layout Place(const std::vector<uint32_t>& sizes, uint32_t minFirst, uint32_t nameTableSize) {
    Layout layout;
    const uint64_t header = HeaderSizeFor(sizes.size());
    const uint64_t first = Sectors(std::max<uint64_t>(minFirst, header)) * kSector;
    layout.first = static_cast<uint32_t>(std::min<uint64_t>(first, 0xFFFFFFFFull));
    uint64_t at = first;
    layout.offsets.reserve(sizes.size());
    for (const uint32_t size : sizes) {
        layout.offsets.push_back(at);
        at += Sectors(size) * kSector;
    }
    layout.nameTableOffset = at;
    layout.nameTableSize = nameTableSize;
    layout.size = Sectors(at + nameTableSize) * kSector;
    return layout;
}

std::vector<uint8_t> WriteHeader(const Layout& layout, const std::vector<uint32_t>& sizes) {
    const size_t count = sizes.size();
    std::vector<uint8_t> out(std::max<uint64_t>(layout.first, HeaderSizeFor(count)), 0);
    std::memcpy(out.data(), "AFS\0", 4);
    WriteLe32(out.data() + 4, static_cast<uint32_t>(count));
    for (size_t i = 0; i < count; ++i) {
        WriteLe32(out.data() + 8 + 8 * i, static_cast<uint32_t>(layout.offsets[i]));
        WriteLe32(out.data() + 12 + 8 * i, sizes[i]);
    }
    WriteLe32(out.data() + 8 + 8 * count, static_cast<uint32_t>(layout.nameTableOffset));
    WriteLe32(out.data() + 12 + 8 * count, layout.nameTableSize);
    return out;
}

std::vector<uint8_t> NameRecord(std::string_view name) {
    std::vector<uint8_t> record(kNameRecord, 0);
    std::memcpy(record.data(), name.data(), std::min<size_t>(name.size(), kNameBytes - 1));
    return record;
}

std::optional<CriPartition> CriLoad(const uint8_t* header, size_t size, std::string* error) {
    if (size < 8 || std::memcmp(header, "AFS", 3) != 0) {
        Fail(error, "E0040701 Illigal format not AFS");
        return std::nullopt;
    }
    CriPartition partition;
    partition.count = ReadLe32(header + 4);
    if (partition.count > kCriMaxCount) {
        Fail(error, "E0040702 Illigal number of file");
        return std::nullopt;
    }
    if (size < 8 + 8 * uint64_t{partition.count} + 8) {
        Fail(error, "the header is cut short");
        return std::nullopt;
    }
    partition.firstSector = ReadLe32(header + 8) >> 11;
    partition.sectors.resize(partition.count);
    for (uint32_t i = 0; i < partition.count; ++i) {
        const uint64_t sectors = Sectors(ReadLe32(header + 12 + 8 * i));
        if (sectors > kCriMaxSectors) {
            Fail(error, "E2122501 AFS file has 128MB or more (entry " + std::to_string(i) + ")");
            return std::nullopt;
        }
        partition.sectors[i] = static_cast<uint16_t>(sectors);
    }
    return partition;
}

std::optional<std::pair<uint64_t, uint32_t>> CriFind(const CriPartition& partition, int64_t index) {
    if (index < 0 || index >= static_cast<int64_t>(partition.count)) return std::nullopt;
    uint64_t sector = partition.firstSector;
    for (int64_t i = 0; i < index; ++i) sector += partition.sectors[static_cast<size_t>(i)];
    return std::make_pair(sector * kSector, uint32_t{partition.sectors[static_cast<size_t>(index)]});
}

uint32_t StreamIdBase(std::string_view archiveName) {
    std::string lower(archiveName);
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 0x20);
    }
    if (lower == "oga_bgm.afs") return 0x8000;
    if (lower == "eventeng.afs") return 0xA000;
    return 0;
}

}  // namespace afs

namespace {

namespace fs = std::filesystem;

std::string AfsUtf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string AfsHex(uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

std::string AfsLower(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 0x20);
    }
    return text;
}

bool AfsPrintableAscii(std::string_view text) {
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u > 0x7E) return false;
    }
    return true;
}

uint64_t AfsFnv(const std::vector<uint8_t>& bytes) {
    uint64_t value = 0xcbf29ce484222325ull;
    for (const uint8_t b : bytes) {
        value ^= b;
        value *= 0x100000001b3ull;
    }
    return value;
}

std::optional<std::vector<uint8_t>> AfsReadWhole(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

bool AfsWriteAtomically(const fs::path& path, const void* data, size_t size) {
    const fs::path temp = fs::path(path).concat(".tmp");
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        if (!file) return false;
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    if (ec) {
        fs::remove(temp, ec);
        return false;
    }
    return true;
}

// One file of a mod's files/<name>.afs/.
struct AfsModFile {
    std::string name;  // the file name, UTF-8
    fs::path host;
    uint64_t size = 0;
};

// The entry a file name replaces: "0189.adx" / "189" by index, "@bgm_title.adx" by name; nullopt: appended.
struct AfsTarget {
    enum class Kind { Append, Index, Name } kind = Kind::Append;
    uint64_t index = 0;
    std::string name;  // Kind::Name, without the '@'
};

AfsTarget AfsTargetOf(const std::string& file) {
    AfsTarget target;
    if (!file.empty() && file[0] == '@') {
        target.kind = AfsTarget::Kind::Name;
        target.name = file.substr(1);
        return target;
    }
    const std::string stem = file.substr(0, file.find('.'));
    if (stem.empty() || stem.size() > 9 ||
        !std::all_of(stem.begin(), stem.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return target;
    }
    target.kind = AfsTarget::Kind::Index;
    target.index = std::stoull(stem);
    return target;
}

// One entry of the composed file, where its bytes come from.
struct AfsSlot {
    bool fromMod = false;
    uint32_t baseOffset = 0;  // !fromMod: in the base archive
    int32_t layer = -1;       // fromMod
    fs::path host;            // fromMod
    uint32_t size = 0;
    std::vector<uint8_t> record;
    std::string name;
    std::string owner;        // "vanilla" / the base owner, or the id of the mod that served it last
};

std::string AfsLabel(int64_t index, const std::string& name, uint32_t streamBase) {
    std::string label = "#" + std::to_string(index);
    if (!name.empty()) label += " " + name;
    if (streamBase != 0) label += " (stream " + AfsHex(streamBase + static_cast<uint64_t>(index)) + ")";
    return label;
}

}  // namespace

const char* AfsHeadName(AfsComposeResult::Head head) {
    switch (head) {
    case AfsComposeResult::Head::None: return "none";
    case AfsComposeResult::Head::Written: return "written to the set's cache";
    case AfsComposeResult::Head::Reused: return "reused from the set's cache";
    case AfsComposeResult::Head::Memory: return "kept in memory";
    }
    return "?";
}

AfsComposeResult ComposeAfs(const AfsComposeInput& input) {
    AfsComposeResult result;
    const std::string& name = input.name;
    const std::string shown = "files/" + name + "/";
    const uint32_t streamBase = afs::StreamIdBase(name);
    const auto refuse = [&](const std::string& mod, const std::string& text) {
        const std::string served = input.baseOwner == "vanilla" ? "the disc's " + name
                                                                : "the " + name + " of mod '" + input.baseOwner + "'";
        result.report.push_back({ReportLine::Level::Error, mod,
                                 name + " is not composed: " + text + "; " + served + " is served as it is"});
        result.refused = true;
        result.file.reset();
        result.entries.clear();
        return result;
    };

    // 1. The mod files, one folder level, in load order, each folder sorted by name.
    std::vector<std::vector<AfsModFile>> modFiles(input.sources.size());
    bool any = false;
    for (size_t layer = 0; layer < input.sources.size(); ++layer) {
        const AfsSource& source = input.sources[layer];
        std::error_code ec;
        if (!fs::is_directory(source.directory, ec)) continue;
        std::vector<fs::directory_entry> listed;
        for (fs::directory_iterator it(source.directory, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            listed.push_back(*it);
        }
        if (ec) result.report.push_back({ReportLine::Level::Warning, source.id, "cannot list " + shown + ": " + ec.message()});
        std::sort(listed.begin(), listed.end(), [](const fs::directory_entry& a, const fs::directory_entry& b) {
            return a.path().filename().u8string() < b.path().filename().u8string();
        });
        for (const fs::directory_entry& entry : listed) {
            const std::string file = AfsUtf8(entry.path().filename());
            std::error_code entryEc;
            if (entry.is_directory(entryEc)) {
                result.report.push_back({ReportLine::Level::Warning, source.id,
                                         shown + file + "/: an AFS has no folders (skipped)"});
                continue;
            }
            if (!entry.is_regular_file(entryEc)) continue;
            const std::uintmax_t size = fs::file_size(entry.path(), entryEc);
            if (entryEc) {
                result.report.push_back({ReportLine::Level::Warning, source.id,
                                         shown + file + ": cannot read its size: " + entryEc.message() + " (skipped)"});
                continue;
            }
            modFiles[layer].push_back({file, entry.path(), size});
            any = true;
        }
    }
    if (!any) return result;

    // 2. The archive's header and name table.
    std::string error;
    const std::optional<afs::Archive> base = afs::ReadArchive(input.base, &error);
    if (!base) return refuse("", AfsUtf8(input.base) + ": " + error);
    result.baseCount = base->count;
    result.baseFirst = base->count != 0 ? base->entries[0].offset : 0;
    std::vector<AfsSlot> slots(base->count);
    for (uint32_t i = 0; i < base->count; ++i) {
        AfsSlot& slot = slots[i];
        slot.baseOffset = base->entries[i].offset;
        slot.size = base->entries[i].size;
        slot.name = base->names[i];
        slot.record = base->nameRecords.empty()
                          ? afs::NameRecord("")
                          : std::vector<uint8_t>(base->nameRecords.begin() + size_t{i} * afs::kNameRecord,
                                                 base->nameRecords.begin() + size_t{i + 1} * afs::kNameRecord);
        slot.owner = input.baseOwner;
    }
    if (base->count != 0 && base->nameRecords.empty()) {
        result.report.push_back({ReportLine::Level::Warning, "",
                                 name + ": no name table could be read; @<name> files find nothing, and the composed "
                                        "name table has empty names for the archive's entries"});
    }
    // The CRI rule over the base: ADXF reads entry i where the rule puts it, whatever the stored offset says.
    if (base->count != 0) {
        uint64_t at = (uint64_t{base->entries[0].offset} >> 11) * afs::kSector;
        for (uint32_t i = 0; i < base->count; ++i) {
            if (base->entries[i].offset != at) {
                result.report.push_back(
                    {ReportLine::Level::Warning, "",
                     name + ": entry " + std::to_string(i) + " is stored at " + AfsHex(base->entries[i].offset) +
                         ", but ADXF reads it at " + AfsHex(at) +
                         " (802A883C); the composed file takes every entry from its stored offset"});
                break;
            }
            at += afs::Sectors(base->entries[i].size) * afs::kSector;
        }
    }

    // 3. Each mod in load order: its replacements over the entries as the earlier mods left them, then its appended files.
    std::vector<std::pair<int64_t, ArchiveEntry>> rows;
    for (size_t layer = 0; layer < modFiles.size(); ++layer) {
        const std::string& id = input.sources[layer].id;
        std::map<std::string, size_t> byName;  // case-folded name -> first index
        for (size_t i = 0; i < slots.size(); ++i) byName.emplace(AfsLower(slots[i].name), i);
        std::map<size_t, std::string> touched;  // index -> the file of this mod that names it
        std::vector<const AfsModFile*> appends;
        for (const AfsModFile& file : modFiles[layer]) {
            if (file.size > input.limits.maxEntrySize) {
                return refuse(id, shown + file.name + ": " + std::to_string(file.size) + " bytes, " +
                                      (input.limits.maxEntrySize == AfsLimits{}.maxEntrySize
                                           ? std::string("128 MiB or more (ADXF keeps 0xFFFF sectors at most)")
                                           : "more than " + std::to_string(input.limits.maxEntrySize)));
            }
            const AfsTarget target = AfsTargetOf(file.name);
            size_t index = 0;
            if (target.kind == AfsTarget::Kind::Append) {
                appends.push_back(&file);
                continue;
            }
            if (target.kind == AfsTarget::Kind::Index) {
                if (target.index >= slots.size()) {
                    result.report.push_back({ReportLine::Level::Warning, id,
                                             shown + file.name + ": " + name + " has no entry " +
                                                 std::to_string(target.index) + " (" + std::to_string(slots.size()) +
                                                 " entries; skipped)"});
                    continue;
                }
                index = static_cast<size_t>(target.index);
            } else {
                const auto found = byName.find(AfsLower(target.name));
                if (target.name.empty() || found == byName.end()) {
                    result.report.push_back({ReportLine::Level::Warning, id,
                                             shown + file.name + ": " + name + " has no entry named '" + target.name +
                                                 "' (skipped)"});
                    continue;
                }
                index = found->second;
            }
            if (const auto earlier = touched.find(index); earlier != touched.end()) {
                return refuse(id, shown + file.name + " and " + shown + earlier->second + " name the same entry " +
                                      std::to_string(index));
            }
            touched.emplace(index, file.name);
            AfsSlot& slot = slots[index];
            ArchiveEntry row{name, slot.name.empty() ? "#" + std::to_string(index) : slot.name, id, slot.owner};
            row.index = static_cast<int64_t>(index);
            row.streamId = streamBase != 0 ? streamBase + static_cast<uint32_t>(index) : 0;
            rows.push_back({row.index, std::move(row)});
            slot.fromMod = true;
            slot.layer = static_cast<int32_t>(layer);
            slot.host = file.host;
            slot.size = static_cast<uint32_t>(file.size);
            slot.owner = id;
        }
        for (const AfsModFile* file : appends) {
            if (!AfsPrintableAscii(file->name)) {
                return refuse(id, shown + file->name + ": an appended name with a character outside printable ASCII");
            }
            if (file->name.size() > input.limits.maxNameLength) {
                return refuse(id, shown + file->name + ": an appended name of " + std::to_string(file->name.size()) +
                                      " characters, more than the " + std::to_string(input.limits.maxNameLength) +
                                      " a name record holds");
            }
            if (const auto same = byName.find(AfsLower(file->name)); same != byName.end()) {
                result.report.push_back(
                    {ReportLine::Level::Warning, id,
                     shown + file->name + ": appended as a new entry, though entry " + std::to_string(same->second) +
                         " has that name (to replace it, name the file @" + file->name + " or " +
                         std::to_string(same->second) + file->name.substr(std::min(file->name.find('.'), file->name.size())) +
                         ")"});
            }
            AfsSlot slot;
            slot.fromMod = true;
            slot.layer = static_cast<int32_t>(layer);
            slot.host = file->host;
            slot.size = static_cast<uint32_t>(file->size);
            slot.name = file->name;
            slot.record = afs::NameRecord(file->name);
            slot.owner = id;
            const int64_t index = static_cast<int64_t>(slots.size());
            slots.push_back(std::move(slot));
            byName.emplace(AfsLower(file->name), static_cast<size_t>(index));
            ArchiveEntry row{name, file->name, id, ""};
            row.index = index;
            row.streamId = streamBase != 0 ? streamBase + static_cast<uint32_t>(std::min<int64_t>(index, 0xFFFF)) : 0;
            rows.push_back({index, std::move(row)});
            ++result.appended;
        }
    }
    if (rows.empty()) return result;
    if (slots.size() > input.limits.maxEntries) {
        return refuse("", std::to_string(slots.size()) + " entries, more than " + AfsHex(input.limits.maxEntries) +
                              " (stream ids give indexes 0..0x1FFF, and ADXF's partition buffer holds 0x2001 sector counts)");
    }

    // 4. The layout: entry 0 where the archive has it (later when the header grows), the rest back to back.
    std::vector<uint32_t> sizes;
    sizes.reserve(slots.size());
    for (const AfsSlot& slot : slots) sizes.push_back(slot.size);
    const uint32_t nameTableSize = static_cast<uint32_t>(slots.size() * afs::kNameRecord);
    const afs::Layout layout = afs::Place(sizes, result.baseFirst, nameTableSize);
    if (layout.size > input.limits.maxSize) {
        return refuse("", "the composed file has " + std::to_string(layout.size) + " bytes, " +
                              (input.limits.maxSize == AfsLimits{}.maxSize ? std::string("2 GiB or more")
                                                                           : "more than " + std::to_string(input.limits.maxSize)));
    }
    std::vector<uint8_t> head = afs::WriteHeader(layout, sizes);
    const uint64_t first = head.size();

    // 5. Read back: the written header parses, and ADXF's rule finds every entry where it was written.
    const std::optional<afs::CriPartition> partition = afs::CriLoad(head.data(), head.size(), &error);
    if (!partition) return refuse("", "the written header: " + error);
    {
        uint64_t sector = partition->firstSector;
        for (size_t i = 0; i < slots.size(); ++i) {
            if (sector * afs::kSector != layout.offsets[i] || partition->sectors[i] != afs::Sectors(sizes[i])) {
                return refuse("", "adxf_GetFnameRangeEx 802A883C does not find entry " + std::to_string(i) +
                                      " where it was written");
            }
            sector += partition->sectors[i];
        }
        const auto last = afs::CriFind(*partition, static_cast<int64_t>(slots.size()) - 1);
        if (!slots.empty() && (!last || last->first != layout.offsets.back())) {
            return refuse("", "adxf_GetFnameRangeEx 802A883C does not find the last entry where it was written");
        }
    }
    for (const AfsSlot& slot : slots) head.insert(head.end(), slot.record.begin(), slot.record.end());

    // 6. The cache: Cache/mods/<set-hash>/<name>.head (header, then name table) and its stamp.
    std::shared_ptr<ComposedFile> composed = std::make_shared<ComposedFile>();
    composed->name = name;
    composed->size = layout.size;
    composed->files.push_back(input.base);
    RangeSource headSource = RangeSource::Memory;
    uint32_t headFile = 0;
    if (!input.cacheDirectory.empty()) {
        std::error_code timeEc;
        const auto baseTime = fs::last_write_time(input.base, timeEc);
        std::ostringstream stamp;
        char fnv[20];
        std::snprintf(fnv, sizeof(fnv), "%016llx", static_cast<unsigned long long>(AfsFnv(head)));
        stamp << "# The composed " << name << " header and name table of this set (runtime/src/mods/afs_writer.cpp).\n"
              << "# A start that builds other bytes (writer, disc or mod files changed) writes both files again.\n"
              << "writer = " << kAfsWriterVersion << "\n"
              << "base_size = " << base->fileSize << "\n"
              << "base_time = " << (timeEc ? 0 : static_cast<long long>(baseTime.time_since_epoch().count())) << "\n"
              << "head_size = " << head.size() << "\n"
              << "head_fnv = \"" << fnv << "\"\n";
        const fs::path headPath = input.cacheDirectory / (name + ".head");
        const fs::path stampPath = input.cacheDirectory / (name + ".stamp");
        const std::optional<std::vector<uint8_t>> oldStamp = AfsReadWhole(stampPath);
        const std::string stampText = stamp.str();
        bool reuse = false;
        if (oldStamp && std::string(oldStamp->begin(), oldStamp->end()) == stampText) {
            const auto cached = AfsReadWhole(headPath);
            reuse = cached && *cached == head;
        }
        if (reuse) {
            result.head = AfsComposeResult::Head::Reused;
        } else {
            std::error_code dirEc;
            fs::create_directories(input.cacheDirectory, dirEc);
            std::error_code removeEc;
            fs::remove(stampPath, removeEc);  // a head without its stamp is stale
            if (!dirEc && AfsWriteAtomically(headPath, head.data(), head.size()) &&
                AfsWriteAtomically(stampPath, stampText.data(), stampText.size())) {
                result.head = AfsComposeResult::Head::Written;
            } else {
                result.report.push_back({ReportLine::Level::Warning, "",
                                         "cannot write " + AfsUtf8(headPath) + "; the " + name +
                                             " header and name table are served from memory"});
            }
        }
        if (result.head != AfsComposeResult::Head::None) {
            composed->files.push_back(headPath);
            headSource = RangeSource::Cache;
            headFile = 1;
        }
    }
    if (headSource == RangeSource::Memory) {
        composed->blobs.push_back(std::make_shared<const std::vector<uint8_t>>(head));
        result.head = AfsComposeResult::Head::Memory;
    }

    // 7. The range map: the header, runs of the archive's entries, the mod files, the name table.
    for (const AfsSource& source : input.sources) composed->mods.push_back(source.id);
    composed->ranges.push_back({0, first, headSource, headFile, 0, -1, "/(header)"});
    std::map<fs::path, uint32_t> hostIndex;
    for (size_t i = 0; i < slots.size();) {
        const AfsSlot& slot = slots[i];
        if (slot.fromMod) {
            auto [it, inserted] = hostIndex.emplace(slot.host, static_cast<uint32_t>(composed->files.size()));
            if (inserted) composed->files.push_back(slot.host);
            composed->ranges.push_back({layout.offsets[i], slot.size, RangeSource::Mod, it->second, 0, slot.layer,
                                        AfsLabel(static_cast<int64_t>(i), slot.name, streamBase)});
            ++i;
            continue;
        }
        size_t last = i;
        while (last + 1 < slots.size() && !slots[last + 1].fromMod &&
               uint64_t{slots[last + 1].baseOffset} ==
                   uint64_t{slots[last].baseOffset} + afs::Sectors(slots[last].size) * afs::kSector) {
            ++last;
        }
        const uint64_t length = uint64_t{slots[last].baseOffset} - slots[i].baseOffset + slots[last].size;
        composed->ranges.push_back({layout.offsets[i], length, RangeSource::Vanilla, 0, slots[i].baseOffset, -1,
                                    "/(entries " + std::to_string(i) + "-" + std::to_string(last) + ")"});
        for (size_t k = i; k <= last; ++k) {
            if (layout.offsets[k] != slots[k].baseOffset) ++result.moved;
        }
        i = last + 1;
    }
    composed->ranges.push_back({layout.nameTableOffset, nameTableSize, headSource, headFile, first, -1, "/(name table)"});
    if (!composed->Finalize(&error)) return refuse("", error);

    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [index, row] : rows) result.entries.push_back(std::move(row));
    for (const AfsSlot& slot : slots) {
        if (slot.fromMod) ++result.replaced;
    }
    result.replaced -= result.appended;
    result.count = static_cast<uint32_t>(slots.size());
    result.first = layout.first;
    result.file = std::move(composed);
    std::set<int32_t> layers;
    for (const AfsSlot& slot : slots) {
        if (slot.fromMod) layers.insert(slot.layer);
    }
    result.report.push_back(
        {ReportLine::Level::Note, "",
         name + ": composed from " + std::to_string(layers.size()) + " mod(s): " + std::to_string(result.replaced) +
             " replaced, " + std::to_string(result.appended) + " appended; " + std::to_string(result.count) +
             " entries (" + std::to_string(result.baseCount) + " before), entry 0 at " + AfsHex(result.first) + " (was " +
             AfsHex(result.baseFirst) + "), " + std::to_string(result.moved) + " archive entries moved, " +
             std::to_string(layout.size) + " bytes; head " + AfsHeadName(result.head)});
    return result;
}

}  // namespace mods
