// The composed oga2.apf (runtime/include/mods/archive_compose.h; docs/mod-system-phase2.md step 1).
#include "mods/archive_compose.h"

#include "mods/cache_file.h"
#include "mods/pack_edit.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>

namespace mods {
namespace {

namespace fs = std::filesystem;

// Deeper folders than this are not walked (a directory link loop).
constexpr int kApfMaxFolderDepth = 32;

std::string ApfUtf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string ApfHex(uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

std::string ApfUpper(std::string text) {
    for (char& c : text) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 0x20);
    }
    return text;
}

bool ApfPrintableAscii(std::string_view text) {
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u > 0x7E) return false;
    }
    return true;
}

bool ApfReadRange(std::ifstream& file, uint64_t offset, size_t length, std::vector<uint8_t>& out) {
    out.assign(length, 0);
    file.clear();
    file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!file) return false;
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(length));
    return file.gcount() == static_cast<std::streamsize>(length);
}

// One file of a mod's files/oga2.apf/.
struct ApfModFile {
    size_t layer = 0;
    std::string rel;  // the archive path as the mod's folders spell it, '/' separated
    fs::path host;
    uint64_t size = 0;
};

void ApfCollectFiles(const fs::path& directory, const std::string& relative, size_t layer, int depth,
                  std::vector<ApfModFile>& out, std::vector<ReportLine>& report, const std::string& id,
                  const std::string& shown) {
    std::vector<fs::directory_entry> entries;
    std::error_code ec;
    for (fs::directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        entries.push_back(*it);
    }
    if (ec) {
        report.push_back({ReportLine::Level::Warning, id, "cannot list " + shown + relative + "/: " + ec.message()});
    }
    std::sort(entries.begin(), entries.end(), [](const fs::directory_entry& a, const fs::directory_entry& b) {
        return a.path().filename().u8string() < b.path().filename().u8string();
    });
    for (const fs::directory_entry& entry : entries) {
        const std::string name = ApfUtf8(entry.path().filename());
        const std::string rel = relative.empty() ? name : relative + "/" + name;
        std::error_code entryEc;
        if (entry.is_directory(entryEc)) {
            if (depth + 1 >= kApfMaxFolderDepth) {
                report.push_back({ReportLine::Level::Warning, id, shown + rel + "/: folders nested too deep (skipped)"});
                continue;
            }
            ApfCollectFiles(entry.path(), rel, layer, depth + 1, out, report, id, shown);
            continue;
        }
        if (!entry.is_regular_file(entryEc)) continue;
        const std::uintmax_t size = fs::file_size(entry.path(), entryEc);
        if (entryEc) {
            report.push_back({ReportLine::Level::Warning, id,
                              shown + rel + ": cannot read its size: " + entryEc.message() + " (skipped)"});
            continue;
        }
        out.push_back({layer, rel, entry.path(), size});
    }
}

struct ApfFileRef {
    fsm::DirNode* dir = nullptr;
    size_t index = 0;
};

void ApfIndexTree(fsm::DirNode& dir, const std::string& prefix, std::map<std::string, ApfFileRef>& files,
               std::map<std::string, fsm::DirNode*>& dirs) {
    for (size_t i = 0; i < dir.files.size(); ++i) {
        files.emplace(prefix + fsm::GameLower(dir.files[i].name), ApfFileRef{&dir, i});
    }
    for (auto& child : dir.dirs) {
        const std::string key = prefix + fsm::GameLower(child->name);
        dirs.emplace(key, child.get());
        ApfIndexTree(*child, key + "/", files, dirs);
    }
}

}  // namespace

const char* ApfHeadName(ApfComposeResult::Head head) {
    switch (head) {
    case ApfComposeResult::Head::None: return "none";
    case ApfComposeResult::Head::Written: return "written to the set's cache";
    case ApfComposeResult::Head::Reused: return "reused from the set's cache";
    case ApfComposeResult::Head::Memory: return "kept in memory";
    }
    return "?";
}

std::vector<std::string> ApfTableProblems(const fsm::WalkResult& walk, uint32_t headerFiles, const ApfLimits& limits) {
    std::vector<std::string> problems;
    if (!walk.ok) {
        problems.push_back("the walk 802520C0 cannot read the table: " + walk.error);
        return problems;
    }
    if (walk.list.size() != headerFiles) {
        problems.push_back("the walk lists " + std::to_string(walk.list.size()) + " files, the header says " +
                           std::to_string(headerFiles) + " (the list is sized from the header)");
    }
    if (walk.list.size() > limits.maxFiles) {
        problems.push_back(std::to_string(walk.list.size()) + " files, more than the " +
                           std::to_string(limits.maxFiles) + " heap 1 holds at boot (0x4C bytes each)");
    }
    if (walk.maxDepth > limits.maxWalkDepth) {
        problems.push_back("the walk goes " + std::to_string(walk.maxDepth) + " levels deep, more than the " +
                           std::to_string(limits.maxWalkDepth) + " the boot stack allows (0x90 bytes a level)");
    }
    std::set<std::string> seen;
    size_t reported = 0;
    for (const fsm::ListEntry& entry : walk.list) {
        if (reported >= 8) break;
        if (entry.path.size() > limits.maxPathLength) {
            problems.push_back("/" + entry.path + ": " + std::to_string(entry.path.size()) + " characters, more than " +
                               std::to_string(limits.maxPathLength));
            ++reported;
        } else if (!ApfPrintableAscii(entry.path)) {
            problems.push_back("/" + entry.path + ": a character outside printable ASCII");
            ++reported;
        }
        if (!seen.insert(entry.path).second) {
            problems.push_back("/" + entry.path + " is listed twice (the first match would shadow the second)");
            ++reported;
        }
    }
    return problems;
}

ApfComposeResult ComposeApf(const ApfComposeInput& input) {
    ApfComposeResult result;
    const std::string& name = input.name;
    const std::string shown = "files/" + name + "/";
    const auto refuse = [&](const std::string& mod, const std::string& text) {
        const std::string served = input.baseOwner == "vanilla" ? "the disc's " + name
                                                                : "the " + name + " of mod '" + input.baseOwner + "'";
        result.report.push_back({ReportLine::Level::Error, mod,
                                 name + " is not composed: " + text + "; " + served + " is served as it is"});
        result.refused = true;
        result.file.reset();
        result.entries.clear();
        result.packEdits.clear();
        result.packs.clear();
        return result;
    };

    // 1. The mod files, in load order, each folder sorted by name.
    std::vector<ApfModFile> modFiles;
    for (size_t layer = 0; layer < input.sources.size(); ++layer) {
        std::error_code ec;
        if (!fs::is_directory(input.sources[layer].directory, ec)) continue;
        ApfCollectFiles(input.sources[layer].directory, "", layer, 0, modFiles, result.report, input.sources[layer].id,
                     shown);
    }
    // Pack edits (step 3): every pack.toml of the sources' packs/oga2.apf/.
    std::vector<PackLayer> packLayers;
    for (size_t layer = 0; layer < input.sources.size(); ++layer) {
        if (input.sources[layer].packsDirectory.empty()) continue;
        for (PackEditFile& file :
             CollectPackEdits(input.sources[layer].packsDirectory, input.sources[layer].id, result.report)) {
            packLayers.push_back({layer, input.sources[layer].id, std::move(file)});
        }
    }
    if (modFiles.empty() && packLayers.empty()) return result;

    // 2. The archive's header and node table.
    std::error_code sizeEc;
    const uint64_t baseSize = fs::file_size(input.base, sizeEc);
    std::ifstream base(input.base, std::ios::binary);
    if (sizeEc || !base) return refuse("", "cannot open " + ApfUtf8(input.base));
    std::vector<uint8_t> bytes;
    std::string error;
    if (!ApfReadRange(base, 0, static_cast<size_t>(std::min<uint64_t>(baseSize, 0x800)), bytes)) {
        return refuse("", "cannot read the header of " + ApfUtf8(input.base));
    }
    const std::optional<fsm::Header> header = fsm::ParseHeader(bytes.data(), bytes.size(), &error);
    if (!header) return refuse("", "its header: " + error);
    if (header->TableStart() + header->tableSize > baseSize) return refuse("", "its node table runs past the file");
    if (!ApfReadRange(base, header->TableStart(), header->tableSize, bytes)) return refuse("", "cannot read its node table");
    std::vector<uint8_t> table;
    if (!fsm::UnpackChunk(bytes.data(), bytes.size(), table, &error)) return refuse("", "its node table: " + error);
    const auto nodes = fsm::ParseNodes(table, *header, &error);
    if (!nodes) return refuse("", "its node table: " + error);
    std::optional<fsm::Tree> tree = fsm::BuildTree(*nodes, header->keyWords, &error);
    if (!tree) return refuse("", "its node table: " + error);
    if (header->keyWords != 0) return refuse("", "its file nodes have key words (an inner pack, not the outer archive)");

    std::map<std::string, ApfFileRef> files;
    std::map<std::string, fsm::DirNode*> dirs;
    ApfIndexTree(tree->root, "", files, dirs);

    // 3. Apply the mod files: replace or add.
    struct Change {
        size_t layer = 0;
        fs::path host;
        uint32_t size = 0;
        bool added = false;
        std::shared_ptr<const std::vector<uint8_t>> rebuilt;  // a rebuilt pack (step 3): the bytes
        bool cached = false;                                  // ... and `host` is its file in the set's cache
    };
    std::map<std::string, std::string> owner;  // key -> "vanilla" (the base) or the mod id; only for touched keys
    std::map<std::string, Change> changes;
    std::vector<std::string> changeOrder;
    std::set<std::string> warnedFolders;
    std::vector<std::pair<std::string, ArchiveEntry>> keyedEntries;
    for (const ApfModFile& mod : modFiles) {
        const std::string& id = input.sources[mod.layer].id;
        const std::string key = fsm::GameLower(mod.rel);
        if (!ApfPrintableAscii(mod.rel)) return refuse(id, shown + mod.rel + ": a character outside printable ASCII");
        if (key.size() > input.limits.maxPathLength) {
            return refuse(id, shown + mod.rel + ": the archive path has " + std::to_string(key.size()) +
                                  " characters, more than " + std::to_string(input.limits.maxPathLength));
        }
        if (mod.size > 0xFFFFFFFFull) return refuse(id, shown + mod.rel + ": 4 GiB or larger");
        if (dirs.count(key) != 0) {
            result.report.push_back({ReportLine::Level::Warning, id,
                                     shown + mod.rel + " is a file, but " + name + " has a folder /" + key +
                                         " (skipped)"});
            continue;
        }
        bool underFile = false;
        for (size_t slash = key.find('/'); slash != std::string::npos; slash = key.find('/', slash + 1)) {
            const std::string prefix = key.substr(0, slash);
            if (files.count(prefix) == 0) continue;
            underFile = true;
            if (warnedFolders.insert(std::to_string(mod.layer) + ":" + prefix).second) {
                const bool bank = prefix.size() > 4 && prefix.compare(prefix.size() - 4, 4, ".nxd") == 0;
                result.report.push_back(
                    {bank ? ReportLine::Level::Note : ReportLine::Level::Warning, id,
                     shown + mod.rel.substr(0, slash) + "/" +
                         (bank ? ": .nxd slot edits come in phase 2 step 4 (skipped)"
                               : " is a folder, but " + name + " has a file /" + prefix + " (skipped)")});
            }
            break;
        }
        if (underFile) continue;
        if (const auto earlier = changes.find(key); earlier != changes.end() && earlier->second.layer == mod.layer) {
            return refuse(id, shown + mod.rel + " and another file of the mod name the same entry /" + key +
                                  " (paths are matched without case)");
        }
        std::string over;
        const auto file = files.find(key);
        if (file != files.end()) {
            const auto known = owner.find(key);
            over = known == owner.end() ? input.baseOwner : known->second;
        } else {
            // A new entry: its directories, then the file node (names upper case, as on the disc).
            fsm::DirNode* parent = &tree->root;
            size_t start = 0;
            for (size_t slash = mod.rel.find('/'); slash != std::string::npos; slash = mod.rel.find('/', start)) {
                const std::string dirKey = key.substr(0, slash);
                const auto known = dirs.find(dirKey);
                if (known != dirs.end()) {
                    parent = known->second;
                } else {
                    auto child = std::make_unique<fsm::DirNode>();
                    child->name = ApfUpper(mod.rel.substr(start, slash - start));
                    fsm::DirNode* made = child.get();
                    parent->dirs.push_back(std::move(child));
                    dirs.emplace(dirKey, made);
                    parent = made;
                }
                start = slash + 1;
            }
            parent->files.push_back({ApfUpper(mod.rel.substr(start)), 0, 0, 0, {}});
            files.emplace(key, ApfFileRef{parent, parent->files.size() - 1});
        }
        owner[key] = id;
        if (changes.count(key) == 0) changeOrder.push_back(key);
        const bool added = file == files.end() || (changes.count(key) != 0 && changes[key].added);
        changes[key] = {mod.layer, mod.host, static_cast<uint32_t>(mod.size), added};
        keyedEntries.push_back({key, {name, "/" + key, id, over}});
    }

    // 3b. Pack edits (step 3): each edited pack is rebuilt over the pack as the files/ layers left it.
    std::map<std::string, std::vector<const PackLayer*>> byPack;
    for (const PackLayer& layer : packLayers) byPack[fsm::GameLower(layer.file.pack)].push_back(&layer);
    for (const auto& [key, layers] : byPack) {
        const PackLayer& first = *layers.front();
        const std::string folder = "packs/" + name + "/" + first.file.pack + "/";
        if (key.size() > 4 && key.compare(key.size() - 4, 4, ".nxd") == 0) {
            result.report.push_back({ReportLine::Level::Note, first.id,
                                     folder + ": edits of .nxd bank slots come in phase 2 step 4 (skipped)"});
            continue;
        }
        const auto file = files.find(key);
        if (file == files.end()) {
            for (const PackLayer* layer : layers) {
                result.report.push_back({ReportLine::Level::Warning, layer->id,
                                         "packs/" + name + "/" + layer->file.pack + "/: " + name +
                                             " has no pack /" + key + (dirs.count(key) ? " (it is a folder)" : "") +
                                             " (skipped)"});
            }
            continue;
        }
        PackBuildInput build;
        build.archive = name;
        build.pack = "/" + key;
        size_t minLayer = 0;
        const auto change = changes.find(key);
        if (change != changes.end()) {
            const auto bytes = cache::ReadWhole(change->second.host);
            if (!bytes) {
                result.report.push_back({ReportLine::Level::Error, owner[key],
                                         "cannot read " + ApfUtf8(change->second.host) + " for the pack edits of /" + key +
                                             " (not applied)"});
                continue;
            }
            build.base = *bytes;
            build.baseOwner = owner[key];
            minLayer = change->second.layer;
        } else {
            const fsm::FileNode& node = file->second.dir->files[file->second.index];
            if (!ApfReadRange(base, header->DataStart() + uint64_t{node.block} * header->align, node.size,
                              build.base)) {
                result.report.push_back({ReportLine::Level::Error, first.id,
                                         "cannot read /" + key + " from " + ApfUtf8(input.base) +
                                             " for its pack edits (not applied)"});
                continue;
            }
            build.baseOwner = input.baseOwner;
        }
        for (const PackLayer* layer : layers) {
            if (layer->layer < minLayer) {
                result.report.push_back({ReportLine::Level::Warning, layer->id,
                                         "packs/" + name + "/" + layer->file.pack + "/pack.toml is not applied: mod '" +
                                             owner[key] + "', later in the load order, replaces the whole pack /" +
                                             key});
                continue;
            }
            build.layers.push_back(*layer);
        }
        if (build.layers.empty()) continue;
        PackBuildResult built = BuildPack(build);
        for (ReportLine& line : built.report) result.report.push_back(std::move(line));
        if (!built.bytes) continue;
        if (built.bytes->size() > 0xFFFFFFFFull) {
            result.report.push_back({ReportLine::Level::Error, built.mods.back(),
                                     "the rebuilt pack /" + key + " is 4 GiB or larger (not applied)"});
            continue;
        }
        const std::string lastId = input.sources[static_cast<size_t>(built.lastLayer)].id;
        Change rebuilt;
        rebuilt.layer = static_cast<size_t>(built.lastLayer);
        rebuilt.size = static_cast<uint32_t>(built.bytes->size());
        rebuilt.added = change != changes.end() && change->second.added;
        rebuilt.rebuilt = std::make_shared<const std::vector<uint8_t>>(std::move(*built.bytes));
        ApfRebuiltPack info{"/" + key, built.mods, built.edits.size(), rebuilt.size, build.base.size(),
                            build.baseOwner, "kept in memory"};
        if (!input.cacheDirectory.empty()) {
            const fs::path packPath = input.cacheDirectory / kModPacksFolder / fs::path(key);
            const fs::path stampPath = fs::path(packPath).concat(".stamp");
            const std::string stamp = cache::StampText(
                "The pack /" + key + " of " + name + " rebuilt from the pack edits of this set (runtime/src/mods/pack_edit.cpp).",
                "A start that builds other bytes (writer, disc, mod files or pack.toml changed) writes both files again.",
                kPackWriterVersion, input.base, baseSize, *rebuilt.rebuilt, "pack");
            switch (cache::StoreStamped(packPath, stampPath, *rebuilt.rebuilt, stamp)) {
            case cache::Stored::Reused:
                info.stored = "reused from the set's cache";
                break;
            case cache::Stored::Written:
                info.stored = "written to the set's cache";
                break;
            case cache::Stored::Failed:
                result.report.push_back({ReportLine::Level::Warning, "",
                                         "cannot write " + ApfUtf8(packPath) + "; the rebuilt pack is served from memory"});
                break;
            }
            if (std::string_view(info.stored) != "kept in memory") {
                rebuilt.host = packPath;
                rebuilt.cached = true;
            }
        }
        const std::string over = change != changes.end() ? owner[key] : input.baseOwner;
        owner[key] = lastId;
        if (changes.count(key) == 0) changeOrder.push_back(key);
        changes[key] = std::move(rebuilt);
        keyedEntries.push_back({key, {name, "/" + key, lastId, over}});
        for (PackEdit& edit : built.edits) result.packEdits.push_back(std::move(edit));
        std::string ids;
        for (const std::string& id : info.mods) ids += (ids.empty() ? "" : ", ") + id;
        result.report.push_back({ReportLine::Level::Note, "",
                                 name + ": /" + key + " rebuilt from the pack.toml of " + ids + ": " +
                                     std::to_string(info.operations) + " entry operation(s), " +
                                     std::to_string(info.size) + " bytes (was " + std::to_string(info.baseSize) +
                                     "); " + info.stored});
        result.packs.push_back(std::move(info));
    }
    if (changes.empty()) return result;

    // 4. Blocks: the vanilla data keeps its blocks; new and changed data follows it, each entry on a block.
    const uint64_t align = header->align;
    const uint64_t baseDataStart = header->DataStart();
    const uint64_t vanillaData = baseSize > baseDataStart ? baseSize - baseDataStart : 0;
    uint64_t nextBlock = (vanillaData + align - 1) / align;
    uint64_t dataEnd = vanillaData;  // relative to the data area
    for (const std::string& key : changeOrder) {
        const Change& change = changes[key];
        const ApfFileRef ref = files[key];
        fsm::FileNode& node = ref.dir->files[ref.index];
        if (nextBlock > 0xFFFFFFFFull) return refuse("", "the data passes the 32-bit block numbers");
        node.block = static_cast<uint32_t>(nextBlock);
        node.size = change.size;
        dataEnd = std::max(dataEnd, nextBlock * align + change.size);
        nextBlock += (uint64_t{change.size} + align - 1) / align;
        if (change.added) {
            ++result.added;
        } else {
            ++result.replaced;
        }
    }

    // 5. The stored table and the head, read back with the game's walk and lookup.
    const std::optional<fsm::WrittenTable> written =
        fsm::WriteNodeTable(*tree, header->bigEndian, header->indexWidth, &error);
    if (!written) return refuse("", error);
    const std::vector<uint8_t> head = fsm::WriteHead(*written, *header);
    const uint64_t dataStart = head.size();
    const uint64_t composedSize = dataStart + dataEnd;
    if (composedSize > input.limits.maxSize) {
        return refuse("", "the composed archive has " + std::to_string(composedSize) + " bytes, " +
                              (input.limits.maxSize == ApfLimits{}.maxSize ? std::string("2 GiB or more")
                                                                           : "more than " +
                                                                                 std::to_string(input.limits.maxSize)) +
                              " (the lookup returns offsets as an int)");
    }
    const std::optional<fsm::Header> composedHeader = fsm::ParseHeader(head.data(), head.size(), &error);
    if (!composedHeader) return refuse("", "the written header: " + error);
    const fsm::WalkResult walk = fsm::GameWalk(written->bytes, *composedHeader);
    const std::vector<std::string> problems = ApfTableProblems(walk, composedHeader->files, input.limits);
    if (!problems.empty()) {
        std::string text = problems.front();
        for (size_t i = 1; i < problems.size(); ++i) text += "; " + problems[i];
        return refuse("", text);
    }
    for (const std::string& key : changeOrder) {
        const fsm::ListEntry* found = fsm::GameFind(walk.list, key);
        const ApfFileRef ref = files[key];
        const fsm::FileNode& node = ref.dir->files[ref.index];
        if (!found || found->block != node.block || found->size != node.size) {
            return refuse("", "the lookup 80252DD4 does not find /" + key + " where it was written");
        }
    }

    // 6. The cache: Cache/mods/<set-hash>/oga2.apf.head and its stamp.
    std::shared_ptr<ComposedFile> composed = std::make_shared<ComposedFile>();
    composed->name = name;
    composed->size = composedSize;
    composed->files.push_back(input.base);
    ComposedRange headRange{0, dataStart, RangeSource::Memory, 0, 0, -1, "/(header and node table)"};
    if (!input.cacheDirectory.empty()) {
        const std::string stamp = cache::StampText(
            "The composed " + name + " head of this set (runtime/src/mods/archive_compose.cpp).",
            "A start that builds another head (writer, disc or mod files changed) writes both files again.",
            kApfWriterVersion, input.base, baseSize, head);
        const fs::path headPath = input.cacheDirectory / kApfHeadFile;
        const fs::path stampPath = input.cacheDirectory / kApfStampFile;
        switch (cache::StoreStamped(headPath, stampPath, head, stamp)) {
        case cache::Stored::Reused: result.head = ApfComposeResult::Head::Reused; break;
        case cache::Stored::Written: result.head = ApfComposeResult::Head::Written; break;
        case cache::Stored::Failed:
            result.report.push_back({ReportLine::Level::Warning, "",
                                     "cannot write " + ApfUtf8(headPath) + "; the " + name +
                                         " head is served from memory"});
            break;
        }
        if (result.head != ApfComposeResult::Head::None) {
            composed->files.push_back(headPath);
            headRange.source = RangeSource::Cache;
            headRange.file = 1;
        }
    }
    if (headRange.source == RangeSource::Memory) {
        composed->blobs.push_back(std::make_shared<const std::vector<uint8_t>>(head));
        result.head = ApfComposeResult::Head::Memory;
    }

    // 7. The range map.
    for (const ApfSource& source : input.sources) composed->mods.push_back(source.id);
    composed->ranges.push_back(headRange);
    composed->ranges.push_back({dataStart, vanillaData, RangeSource::Vanilla, 0, baseDataStart, -1, "/(archive data)"});
    for (const std::string& key : changeOrder) {
        const Change& change = changes[key];
        const ApfFileRef ref = files[key];
        const fsm::FileNode& node = ref.dir->files[ref.index];
        RangeSource source = RangeSource::Mod;
        uint32_t index = 0;
        if (change.rebuilt && !change.cached) {
            composed->blobs.push_back(change.rebuilt);
            source = RangeSource::Memory;
            index = static_cast<uint32_t>(composed->blobs.size() - 1);
        } else {
            composed->files.push_back(change.host);
            source = change.rebuilt ? RangeSource::Cache : RangeSource::Mod;
            index = static_cast<uint32_t>(composed->files.size() - 1);
        }
        composed->ranges.push_back({dataStart + uint64_t{node.block} * align, change.size, source, index, 0,
                                    static_cast<int32_t>(change.layer), "/" + key});
    }
    if (!composed->Finalize(&error)) return refuse("", error);

    std::stable_sort(keyedEntries.begin(), keyedEntries.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [key, entry] : keyedEntries) result.entries.push_back(std::move(entry));
    result.file = std::move(composed);
    result.files = written->files;
    result.directories = written->directories;
    result.baseDataStart = baseDataStart;
    result.dataStart = dataStart;
    result.walkDepth = walk.maxDepth;
    std::set<size_t> layers;
    for (const auto& [key, change] : changes) layers.insert(change.layer);
    result.report.push_back(
        {ReportLine::Level::Note, "",
         name + ": composed from " + std::to_string(layers.size()) + " mod(s): " + std::to_string(result.replaced) +
             " replaced, " + std::to_string(result.added) + " added; " + std::to_string(result.files) + " files, " +
             std::to_string(result.directories) + " directories (" + std::to_string(header->files) + " and " +
             std::to_string(header->directories) + " before), walk depth " + std::to_string(walk.maxDepth) +
             "; data area " + ApfHex(dataStart) + " (was " + ApfHex(baseDataStart) + "), " + std::to_string(composedSize) +
             " bytes; the file list costs " + ApfHex(uint64_t{result.files} * 0x4C) + " bytes of heap 1; head " +
             ApfHeadName(result.head)});
    return result;
}

}  // namespace mods
