// The composed oga2.apf (runtime/include/mods/archive_compose.h; docs/mod-system-phase2.md step 1).
#include "mods/archive_compose.h"

#include "mods/bank_compose.h"
#include "mods/cache_file.h"
#include "mods/pack_edit.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>

namespace mods {
namespace {

// Phase 9 step 9 (mods/support_content.h): key word 3 (the object type) of every file node of a support pack that holds
// a vanilla support type becomes `type`. Returns the number of entries retyped, or nullopt with `why`.
std::optional<size_t> RetypeSupportPack(std::vector<uint8_t>& bytes, uint32_t type, std::string& why) {
    std::string error;
    std::optional<pack::Pack> parsed = pack::ReadPack(bytes.data(), bytes.size(), &error);
    if (!parsed) {
        why = "not a pack (" + error + ")";
        return std::nullopt;
    }
    size_t retyped = 0;
    for (pack::Item& item : parsed->items) {
        if (item.directory || item.node.keys.size() < 4) continue;
        if (item.node.keys[3] >= 0x2000u && item.node.keys[3] <= 0x203Bu) {
            item.node.keys[3] = type;
            ++retyped;
        }
    }
    if (retyped == 0) {
        why = "no entry carries a support object type 0x2000-0x203B as key word 3";
        return std::nullopt;
    }
    std::optional<std::vector<uint8_t>> written = pack::WritePack(*parsed, &error);
    if (!written) {
        why = "cannot write the pack (" + error + ")";
        return std::nullopt;
    }
    bytes = std::move(*written);
    return retyped;
}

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
        result.banks.clear();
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
        if (input.sources[layer].packsDirectory.empty() && input.sources[layer].packEdits.empty()) continue;
        for (PackEditFile& file :
             CollectPackEdits(input.sources[layer].packsDirectory, input.sources[layer].id, result.report)) {
            packLayers.push_back({layer, input.sources[layer].id, std::move(file)});
        }
        // Phase 9 step 13: the runtime's rows for the mod (mods/status_look.h), after its own.
        for (const PackEditFile& file : input.sources[layer].packEdits) packLayers.push_back({layer, input.sources[layer].id, file});
    }
    bool stageFiles = false;  // phase 5 step 2: the canonical files of extended stages
    for (const ApfSource& source : input.sources) {
        stageFiles = stageFiles || !source.stageFiles.empty() || !source.charaFiles.empty() || !source.aliases.empty() ||
                     !source.itemModels.empty();
    }
    if (modFiles.empty() && packLayers.empty() && !stageFiles) return result;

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
        // A bank with slot edits (step 4): its parts; Base parts come from `baseHost` at `baseOffset` (the archive's
        // own entry when `baseVanilla`, else the whole .nxd of the source `baseLayer`).
        std::vector<BankPart> parts;
        bool baseVanilla = true;
        fs::path baseHost;
        uint64_t baseOffset = 0;
        size_t baseLayer = 0;
        int64_t aliasOffset = -1;  // phase 6 step 2: an alias of the archive's own data at this offset in its data area
    };
    std::map<std::string, std::string> owner;  // key -> "vanilla" (the base) or the mod id; only for touched keys
    std::map<std::string, Change> changes;
    std::vector<std::string> changeOrder;
    std::set<std::string> warnedFolders;
    std::vector<std::pair<std::string, ArchiveEntry>> keyedEntries;
    std::map<std::string, std::vector<BankSlotFile>> bankFiles;  // bank key -> its slot files, load order (step 4)
    // A new entry: its directories, then the file node (names upper case, as on the disc).
    const auto addEntry = [&](const std::string& rel, const std::string& key) {
        fsm::DirNode* parent = &tree->root;
        size_t start = 0;
        for (size_t slash = rel.find('/'); slash != std::string::npos; slash = rel.find('/', start)) {
            const std::string dirKey = key.substr(0, slash);
            const auto known = dirs.find(dirKey);
            if (known != dirs.end()) {
                parent = known->second;
            } else {
                auto child = std::make_unique<fsm::DirNode>();
                child->name = ApfUpper(rel.substr(start, slash - start));
                fsm::DirNode* made = child.get();
                parent->dirs.push_back(std::move(child));
                dirs.emplace(dirKey, made);
                parent = made;
            }
            start = slash + 1;
        }
        parent->files.push_back({ApfUpper(rel.substr(start)), 0, 0, 0, {}});
        files.emplace(key, ApfFileRef{parent, parent->files.size() - 1});
    };
    for (const ApfModFile& mod : modFiles) {
        const std::string& id = input.sources[mod.layer].id;
        const std::string key = fsm::GameLower(mod.rel);
        // A file under a file of the archive: a slot of a .nxd bank (step 4), or a structural conflict (skipped).
        bool underFile = false;
        for (size_t slash = key.find('/'); slash != std::string::npos; slash = key.find('/', slash + 1)) {
            const std::string prefix = key.substr(0, slash);
            if (files.count(prefix) == 0) continue;
            underFile = true;
            const BankSpec* bank = FindBank(prefix);
            const bool nested = key.find('/', slash + 1) != std::string::npos;
            if (bank && !nested) {
                bankFiles[prefix].push_back({mod.layer, mod.rel.substr(slash + 1), mod.host, mod.size});
                break;
            }
            if (warnedFolders.insert(std::to_string(mod.layer) + ":" + prefix).second) {
                const bool nxd = prefix.size() > 4 && prefix.compare(prefix.size() - 4, 4, ".nxd") == 0;
                result.report.push_back(
                    {ReportLine::Level::Warning, id,
                     shown + mod.rel.substr(0, slash) + "/" +
                         (bank ? ": slot files go straight into the bank's folder, no subfolders (skipped)"
                          : nxd ? ": /" + prefix + " is not one of the five banks of " + name + " (skipped)"
                                : " is a folder, but " + name + " has a file /" + prefix + " (skipped)")});
            }
            break;
        }
        if (underFile) continue;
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
            addEntry(mod.rel, key);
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
    std::map<std::string, std::vector<BankSlotEdit>> bankEdits;  // bank key -> the pack edits of its slots (step 4)
    for (const auto& [key, layers] : byPack) {
        const PackLayer& first = *layers.front();
        // A bank's own folder, or a slot folder of a bank (step 4): packs/oga2.apf/<bank>/<slot>/pack.toml.
        if (FindBank(key)) {
            for (const PackLayer* layer : layers) {
                result.report.push_back({ReportLine::Level::Warning, layer->id,
                                         layer->file.shown + ": /" + key +
                                             " is a bank of packs, not a pack; edit a slot with packs/" + name + "/" +
                                             layer->file.pack + "/<slot>/pack.toml (skipped)"});
            }
            continue;
        }
        const size_t lastSlash = key.rfind('/');
        if (const BankSpec* bank = lastSlash == std::string::npos ? nullptr : FindBank(key.substr(0, lastSlash))) {
            const std::optional<uint32_t> slot = ParseBankSlotFolder(key.substr(lastSlash + 1));
            for (const PackLayer* layer : layers) {
                if (slot) {
                    bankEdits[bank->path].push_back({*slot, *layer});
                } else {
                    result.report.push_back({ReportLine::Level::Warning, layer->id,
                                             layer->file.shown + ": the folder of a slot of /" + bank->path +
                                                 " is its decimal index (skipped)"});
                }
            }
            continue;
        }
        bool inBank = false;
        for (size_t slash = key.find('/'); slash != std::string::npos && !inBank; slash = key.find('/', slash + 1)) {
            inBank = FindBank(key.substr(0, slash)) != nullptr;
        }
        if (inBank) {
            for (const PackLayer* layer : layers) {
                result.report.push_back({ReportLine::Level::Warning, layer->id,
                                         layer->file.shown + ": a slot's pack.toml goes into packs/" + name +
                                             "/<bank>/<slot>/, no deeper (skipped)"});
            }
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

    // 3c. Bank slots (step 4, mods/bank_compose.h): each bank with slot files or slot pack edits is composed over the
    // bank as the files/ layers left it (the archive's entry, or the whole .nxd of the last mod that replaced it).
    std::set<std::string> bankKeys;
    for (const auto& [key, list] : bankFiles) bankKeys.insert(key);
    for (const auto& [key, list] : bankEdits) bankKeys.insert(key);
    std::vector<std::string> sourceIds;
    for (const ApfSource& source : input.sources) sourceIds.push_back(source.id);
    for (const std::string& key : bankKeys) {
        const BankSpec* bank = FindBank(key);
        const auto file = files.find(key);
        if (!bank || file == files.end()) {
            for (const BankSlotEdit& edit : bankEdits[key]) {
                result.report.push_back({ReportLine::Level::Warning, edit.layer.id,
                                         edit.layer.file.shown + ": " + name + " has no bank /" + key + " (skipped)"});
            }
            continue;
        }
        BankComposeInput bankInput;
        bankInput.archive = name;
        bankInput.bank = bank;
        bankInput.ids = sourceIds;
        bankInput.cacheDirectory = input.cacheDirectory;
        bankInput.stampBase = input.base;
        bankInput.stampBaseSize = baseSize;
        Change bankChange;
        const auto change = changes.find(key);
        if (change != changes.end()) {
            bankInput.baseHost = change->second.host;
            bankInput.baseOffset = 0;
            bankInput.baseSize = change->second.size;
            bankInput.baseOwner = owner[key];
            bankInput.minLayer = change->second.layer;
            bankChange.baseVanilla = false;
            bankChange.baseHost = change->second.host;
            bankChange.baseLayer = change->second.layer;
            bankChange.added = change->second.added;
        } else {
            const fsm::FileNode& node = file->second.dir->files[file->second.index];
            bankInput.baseHost = input.base;
            bankInput.baseOffset = header->DataStart() + uint64_t{node.block} * header->align;
            bankInput.baseSize = node.size;
            bankInput.baseOwner = input.baseOwner;
            bankChange.baseVanilla = true;
            bankChange.baseHost = input.base;
            bankChange.baseOffset = bankInput.baseOffset;
        }
        if (const auto list = bankFiles.find(key); list != bankFiles.end()) bankInput.files = list->second;
        if (const auto list = bankEdits.find(key); list != bankEdits.end()) bankInput.edits = list->second;
        BankComposeResult composedBank = ComposeBank(bankInput);
        for (ReportLine& line : composedBank.report) result.report.push_back(std::move(line));
        if (!composedBank.composed) continue;
        bankChange.layer = static_cast<size_t>(composedBank.lastLayer);
        bankChange.size = static_cast<uint32_t>(composedBank.size);
        bankChange.parts = std::move(composedBank.parts);
        ApfComposedBank info;
        info.path = "/" + key;
        info.baseOwner = bankInput.baseOwner;
        info.slots = composedBank.slots;
        info.baseSlots = composedBank.baseSlots;
        info.slotSize = bank->slotSize;
        info.replaced = composedBank.replaced;
        info.appended = composedBank.appended;
        info.rebuilt = composedBank.rebuilt;
        info.size = composedBank.size;
        for (ArchiveEntry& entry : composedBank.entries) {
            if (std::find(info.mods.begin(), info.mods.end(), entry.mod) == info.mods.end()) info.mods.push_back(entry.mod);
            keyedEntries.push_back({key, std::move(entry)});
        }
        for (PackEdit& edit : composedBank.packEdits) result.packEdits.push_back(std::move(edit));
        owner[key] = sourceIds[bankChange.layer];
        if (changes.count(key) == 0) changeOrder.push_back(key);
        changes[key] = std::move(bankChange);
        result.banks.push_back(std::move(info));
    }

    // 3d. The files of extended stages (phase 5 step 2, mods/stage_content.h): a whole pack of the mod, or a copy of a
    // pack (as the layers above left it, or a mod file) with its entry edits, added under the canonical name.
    std::set<std::string> stageKeys;
    for (size_t layer = 0; layer < input.sources.size(); ++layer) {
        const ApfSource& source = input.sources[layer];
        // Phase 6 step 2: the role files of its fighters after its stage files (mods/chara_content.h).
        std::vector<const ApfStageFile*> contentFiles;
        for (const ApfStageFile& stage : source.stageFiles) contentFiles.push_back(&stage);
        for (const ApfStageFile& stage : source.charaFiles) contentFiles.push_back(&stage);
        for (const ApfStageFile* stagePointer : contentFiles) {
            const ApfStageFile& stage = *stagePointer;
            ApfStageResult done{stage.path, stage.stage, stage.key, source.id};
            const std::string key = fsm::GameLower(stage.path);
            const auto fail = [&](const std::string& why) {
                done.why = why;
                result.report.push_back({ReportLine::Level::Error, source.id,
                                         stage.shown + ": /" + key + " of " + stage.stage + " is not composed: " + why});
                result.stageFiles.push_back(done);
            };
            if (!stageKeys.insert(key).second) {
                fail("another stage file has that name");
                continue;
            }
            if (dirs.count(key) != 0) {
                fail(name + " has a folder /" + key);
                continue;
            }
            Change change;
            change.layer = layer;
            if (!stage.host.empty() && stage.supportType == 0) {
                std::error_code ec;
                const uint64_t size = fs::file_size(stage.host, ec);
                if (ec || size > 0xFFFFFFFFull) {
                    fail(ec ? "cannot read " + ApfUtf8(stage.host) : std::string("4 GiB or larger"));
                    continue;
                }
                const auto bytes = cache::ReadWhole(stage.host);
                if (!bytes) {
                    fail("cannot read " + ApfUtf8(stage.host));
                    continue;
                }
                done.fnv = cache::Fnv1a64(*bytes);
                change.host = stage.host;
                change.size = static_cast<uint32_t>(size);
            } else {
                // The source pack: a mod file, or an archive path as the layers above left it.
                std::vector<uint8_t> source_;
                std::string sourceOwner = "vanilla";
                if (!stage.host.empty()) {
                    // Phase 9 step 9: a whole support pack, rebuilt for its key words.
                    const auto bytes = cache::ReadWhole(stage.host);
                    if (!bytes) {
                        fail("cannot read " + ApfUtf8(stage.host));
                        continue;
                    }
                    source_ = *bytes;
                    sourceOwner = source.id;
                } else if (!stage.fromHost.empty()) {
                    const auto bytes = cache::ReadWhole(stage.fromHost);
                    if (!bytes) {
                        fail("cannot read " + ApfUtf8(stage.fromHost));
                        continue;
                    }
                    source_ = *bytes;
                    sourceOwner = source.id;
                } else {
                    const std::string fromKey = fsm::GameLower(stage.from);
                    const auto file = files.find(fromKey);
                    if (file == files.end()) {
                        fail(name + " has no pack /" + fromKey);
                        continue;
                    }
                    const auto earlier = changes.find(fromKey);
                    if (earlier != changes.end() && earlier->second.rebuilt) {
                        source_ = *earlier->second.rebuilt;
                        sourceOwner = owner[fromKey];
                    } else if (earlier != changes.end() && earlier->second.parts.empty()) {
                        const auto bytes = cache::ReadWhole(earlier->second.host);
                        if (!bytes) {
                            fail("cannot read " + ApfUtf8(earlier->second.host));
                            continue;
                        }
                        source_ = *bytes;
                        sourceOwner = owner[fromKey];
                    } else if (earlier != changes.end()) {
                        fail("/" + fromKey + " is a bank of packs, not a pack");
                        continue;
                    } else {
                        const fsm::FileNode& node = file->second.dir->files[file->second.index];
                        if (!ApfReadRange(base, header->DataStart() + uint64_t{node.block} * header->align, node.size,
                                          source_)) {
                            fail("cannot read /" + fromKey + " from " + ApfUtf8(input.base));
                            continue;
                        }
                        sourceOwner = input.baseOwner;
                    }
                }
                std::vector<uint8_t> bytes = std::move(source_);
                if (!stage.edits.empty()) {
                    const auto text = cache::ReadWhole(stage.edits);
                    if (!text) {
                        fail("cannot read " + ApfUtf8(stage.edits));
                        continue;
                    }
                    PackEditFile edits;
                    edits.pack = key;
                    edits.toml = stage.edits;
                    edits.shown = stage.shown + " edits";
                    std::vector<std::string> errors;
                    edits.rows = ParsePackToml(std::string_view(reinterpret_cast<const char*>(text->data()), text->size()),
                                               edits.shown, errors);
                    for (const std::string& error : errors) {
                        result.report.push_back({ReportLine::Level::Error, source.id, error + " (row skipped)"});
                    }
                    const size_t rows = edits.rows.size();
                    PackBuildInput build;
                    build.archive = name;
                    build.pack = "/" + key;
                    build.base = bytes;
                    build.baseOwner = sourceOwner;
                    build.layers.push_back({layer, source.id, std::move(edits)});
                    PackBuildResult built = BuildPack(build);
                    bool failed = false;
                    for (ReportLine& line : built.report) {
                        failed = failed || line.level == ReportLine::Level::Error;
                        result.report.push_back(std::move(line));
                    }
                    if (!errors.empty() || failed || !built.bytes || built.edits.size() != rows) {
                        fail(std::to_string(built.edits.size()) + " of the " + std::to_string(rows + errors.size()) +
                             " entry edit(s) of " + ApfUtf8(stage.edits.filename()) + " applied (the errors above)");
                        continue;
                    }
                    bytes = std::move(*built.bytes);
                    done.operations = built.edits.size();
                    for (PackEdit& edit : built.edits) result.packEdits.push_back(std::move(edit));
                }
                if (stage.supportType != 0) {
                    std::string why;
                    const std::optional<size_t> retyped = RetypeSupportPack(bytes, stage.supportType, why);
                    if (!retyped) {
                        fail(why);
                        continue;
                    }
                    done.operations += *retyped;
                }
                if (bytes.size() > 0xFFFFFFFFull) {
                    fail("4 GiB or larger");
                    continue;
                }
                done.fnv = cache::Fnv1a64(bytes);
                change.size = static_cast<uint32_t>(bytes.size());
                change.rebuilt = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
                if (!input.cacheDirectory.empty()) {
                    const fs::path packPath = input.cacheDirectory / kModPacksFolder / fs::path(key);
                    const fs::path stampPath = fs::path(packPath).concat(".stamp");
                    const std::string stamp = cache::StampText(
                        "The pack /" + key + " of " + name + " derived for the stage " + stage.stage +
                            " (runtime/src/mods/archive_compose.cpp).",
                        "A start that builds other bytes (writer, disc, mod files or edits changed) writes both files again.",
                        kPackWriterVersion, input.base, baseSize, *change.rebuilt, "pack");
                    if (cache::StoreStamped(packPath, stampPath, *change.rebuilt, stamp) != cache::Stored::Failed) {
                        change.host = packPath;
                        change.cached = true;
                    } else {
                        result.report.push_back({ReportLine::Level::Warning, "",
                                                 "cannot write " + ApfUtf8(packPath) + "; the stage pack is served from memory"});
                    }
                }
            }
            std::string over = "new";
            if (files.find(key) == files.end()) {
                addEntry(stage.path, key);
                change.added = true;
            } else {
                const auto known = owner.find(key);
                over = known == owner.end() ? input.baseOwner : known->second;
                change.added = changes.count(key) != 0 && changes[key].added;
                result.report.push_back({ReportLine::Level::Warning, source.id,
                                         stage.shown + ": /" + key + " is the canonical file of " + stage.stage +
                                             "; it replaces the entry of " + over});
            }
            owner[key] = source.id;
            if (changes.count(key) == 0) changeOrder.push_back(key);
            done.ok = true;
            done.size = change.size;
            changes[key] = std::move(change);
            keyedEntries.push_back({key, {name, "/" + key, source.id, over == "new" ? std::string() : over}});
            result.stageFiles.push_back(done);
        }
    }
    // 3e. Phase 6 step 2 (mods/chara_content.h I3): the alias rules. Every archive path a rule matches is served under
    // its replacement too, over the same data; a path a file above already added is left to it.
    for (size_t layer = 0; layer < input.sources.size(); ++layer) {
        const ApfSource& source = input.sources[layer];
        for (const ApfAliasRule& rule : source.aliases) {
            std::regex pattern;
            try {
                pattern = std::regex(rule.pattern, std::regex::ECMAScript);
            } catch (const std::regex_error&) {
                result.report.push_back({ReportLine::Level::Error, source.id, rule.owner + ": alias rule " + rule.pattern + " is no regex"});
                continue;
            }
            std::vector<std::pair<std::string, std::string>> matched;  // (source key, target key)
            for (const auto& [fromKey, ref] : files) {
                std::smatch match;
                if (!std::regex_match(fromKey, match, pattern)) continue;
                matched.emplace_back(fromKey, fsm::GameLower(match.format(rule.replace)));
            }
            for (const auto& [fromKey, key] : matched) {
                if (changes.count(key) != 0) continue;  // a role (or another alias) is served there
                ApfStageResult done{key, rule.owner, rule.key, source.id};
                done.alias = true;
                done.aliasOf = fromKey;
                const auto fail = [&](const std::string& why) {
                    done.why = why;
                    result.report.push_back({ReportLine::Level::Error, source.id,
                                             rule.owner + ": /" + key + " (the base's /" + fromKey + ") is not served: " + why});
                    result.stageFiles.push_back(done);
                };
                if (key.size() > input.limits.maxPathLength) {
                    fail("the path has more than " + std::to_string(input.limits.maxPathLength) + " characters");
                    continue;
                }
                if (dirs.count(key) != 0) {
                    fail(name + " has a folder /" + key);
                    continue;
                }
                Change change;
                const auto earlier = changes.find(fromKey);
                if (earlier != changes.end()) {
                    if (!earlier->second.parts.empty()) {
                        fail("/" + fromKey + " is a bank of packs, not a pack");
                        continue;
                    }
                    change = earlier->second;  // the same host file or rebuilt bytes
                    change.added = false;
                } else {
                    const ApfFileRef ref = files[fromKey];
                    const fsm::FileNode& node = ref.dir->files[ref.index];
                    change.aliasOffset = static_cast<int64_t>(uint64_t{node.block} * header->align);
                    change.size = node.size;
                }
                change.layer = layer;
                stageKeys.insert(key);
                std::string over = "new";
                if (files.find(key) == files.end()) {
                    addEntry(key, key);
                    change.added = true;
                } else {
                    const auto known = owner.find(key);
                    over = known == owner.end() ? input.baseOwner : known->second;
                    change.added = changes.count(key) != 0 && changes[key].added;
                }
                owner[key] = source.id;
                if (changes.count(key) == 0) changeOrder.push_back(key);
                done.ok = true;
                done.size = change.size;
                changes[key] = std::move(change);
                keyedEntries.push_back({key, {name, "/" + key, source.id, over == "new" ? std::string() : over}});
                result.stageFiles.push_back(done);
            }
        }
    }
    // 3f. Phase 9 step 6 (mods/item_types.h): the model and motion entries of the added items in every stage pack that
    // carries the vanilla item set (a 0x21 entry of the barrel 0x1000), over the pack as the layers above left it.
    std::vector<std::pair<size_t, const ApfItemModel*>> itemModels;
    for (size_t layer = 0; layer < input.sources.size(); ++layer) {
        for (const ApfItemModel& model : input.sources[layer].itemModels) itemModels.emplace_back(layer, &model);
    }
    if (!itemModels.empty()) {
        static const std::regex stagePack(R"(stage/[^/]+_0\.pac)", std::regex::ECMAScript);
        std::vector<std::string> packKeys;
        for (const auto& [key, ref] : files) {
            if (std::regex_match(key, stagePack)) packKeys.push_back(key);
        }
        std::set<std::string> owners;
        for (const auto& [layer, model] : itemModels) owners.insert(model->owner);
        uint32_t skipped = 0;
        for (const std::string& key : packKeys) {
            std::vector<uint8_t> bytes;
            std::string baseOwner = input.baseOwner;
            size_t minLayer = 0;
            const auto change = changes.find(key);
            if (change != changes.end()) {
                const Change& c = change->second;
                baseOwner = owner[key];
                minLayer = c.layer;
                if (!c.parts.empty()) continue;
                if (c.rebuilt) {
                    bytes = *c.rebuilt;
                } else if (c.aliasOffset >= 0) {
                    if (!ApfReadRange(base, header->DataStart() + static_cast<uint64_t>(c.aliasOffset), c.size, bytes)) continue;
                } else if (const auto read = cache::ReadWhole(c.host)) {
                    bytes = *read;
                } else {
                    result.report.push_back({ReportLine::Level::Error, baseOwner,
                                             "cannot read " + ApfUtf8(c.host) + " for the item models of /" + key});
                    continue;
                }
            } else {
                const ApfFileRef ref = files[key];
                const fsm::FileNode& node = ref.dir->files[ref.index];
                if (!ApfReadRange(base, header->DataStart() + uint64_t{node.block} * header->align, node.size, bytes)) {
                    result.report.push_back({ReportLine::Level::Error, "", "cannot read /" + key + " for the item models"});
                    continue;
                }
            }
            const std::optional<pack::Pack> read = pack::ReadPack(bytes.data(), bytes.size());
            const bool items = read && std::any_of(read->items.begin(), read->items.end(), [](const pack::Item& item) {
                return !item.directory && item.node.keys.size() > 3 && (item.node.keys[1] & 0xFFFF) == 0x21 &&
                       item.node.keys[3] == 0x1000;
            });
            if (!items) {
                ++skipped;
                continue;
            }
            PackBuildInput build;
            build.archive = name;
            build.pack = "/" + key;
            build.base = std::move(bytes);
            build.baseOwner = baseOwner;
            for (const auto& [layer, model] : itemModels) {
                PackEditFile file;
                file.pack = key;
                file.toml = model->host.parent_path() / kPackTomlFile;
                file.shown = model->owner + " (" + ApfUtf8(model->host.filename()) + ")";
                PackEditRow row;
                row.name = model->name;
                row.op = PackOp::Add;
                row.type = model->type;
                row.keys = std::vector<uint32_t>{model->type, model->key, model->typeId, 0};
                row.file = ApfUtf8(model->host.filename());
                file.rows.push_back(std::move(row));
                build.layers.push_back({std::max(layer, minLayer), input.sources[layer].id, std::move(file)});
            }
            PackBuildResult built = BuildPack(build);
            bool failed = false;
            for (ReportLine& line : built.report) {
                failed = failed || line.level == ReportLine::Level::Error;
                result.report.push_back(std::move(line));
            }
            if (failed || !built.bytes || built.edits.size() != itemModels.size() || built.bytes->size() > 0xFFFFFFFFull) {
                result.report.push_back({ReportLine::Level::Error, "",
                                         "/" + key + ": the item model entries are not added (the errors above)"});
                continue;
            }
            Change rebuilt;
            rebuilt.layer = static_cast<size_t>(std::max<int64_t>(built.lastLayer, static_cast<int64_t>(minLayer)));
            rebuilt.size = static_cast<uint32_t>(built.bytes->size());
            rebuilt.added = change != changes.end() && change->second.added;
            rebuilt.rebuilt = std::make_shared<const std::vector<uint8_t>>(std::move(*built.bytes));
            if (!input.cacheDirectory.empty()) {
                const fs::path packPath = input.cacheDirectory / kModPacksFolder / "items" / fs::path(key);
                const fs::path stampPath = fs::path(packPath).concat(".stamp");
                const std::string stamp = cache::StampText(
                    "The stage pack /" + key + " of " + name + " with the item models of this set (runtime/src/mods/archive_compose.cpp).",
                    "A start that builds other bytes (writer, disc, mod files or items changed) writes both files again.",
                    kPackWriterVersion, input.base, baseSize, *rebuilt.rebuilt, "pack");
                if (cache::StoreStamped(packPath, stampPath, *rebuilt.rebuilt, stamp) != cache::Stored::Failed) {
                    rebuilt.host = packPath;
                    rebuilt.cached = true;
                }
            }
            if (changes.count(key) == 0) changeOrder.push_back(key);
            changes[key] = std::move(rebuilt);
            ++result.itemPacks;
        }
        result.itemEntries = static_cast<uint32_t>(itemModels.size());
        std::string names;
        for (const std::string& o : owners) names += (names.empty() ? "" : ", ") + o;
        result.report.push_back({ReportLine::Level::Note, "",
                                 name + ": " + std::to_string(itemModels.size()) + " item model entr" +
                                     (itemModels.size() == 1 ? "y" : "ies") + " (" + names + ") added to " +
                                     std::to_string(result.itemPacks) + " stage pack(s); " + std::to_string(skipped) +
                                     " without the vanilla item set left as they are"});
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
        if (!change.parts.empty()) {
            // A bank with slot edits (step 4): runs of base slots, then each slot of a mod (gaps read as zeros).
            const uint64_t at = dataStart + uint64_t{node.block} * align;
            int64_t baseFile = -1;
            for (const BankPart& part : change.parts) {
                ComposedRange range;
                range.offset = at + part.offset;
                range.length = part.length;
                switch (part.from) {
                case BankPart::From::Base:
                    if (change.baseVanilla) {
                        range.source = RangeSource::Vanilla;
                        range.file = 0;
                        range.sourceOffset = change.baseOffset + part.sourceOffset;
                        range.label = "/" + key;
                    } else {
                        if (baseFile < 0) {
                            composed->files.push_back(change.baseHost);
                            baseFile = static_cast<int64_t>(composed->files.size() - 1);
                        }
                        range.source = RangeSource::Mod;
                        range.file = static_cast<uint32_t>(baseFile);
                        range.sourceOffset = part.sourceOffset;
                        range.mod = static_cast<int32_t>(change.baseLayer);
                        range.label = "/" + key;
                    }
                    break;
                case BankPart::From::Mod:
                case BankPart::From::Cache:
                    composed->files.push_back(part.host);
                    range.source = part.from == BankPart::From::Mod ? RangeSource::Mod : RangeSource::Cache;
                    range.file = static_cast<uint32_t>(composed->files.size() - 1);
                    range.mod = static_cast<int32_t>(part.layer);
                    range.label = part.label;
                    break;
                case BankPart::From::Memory:
                    composed->blobs.push_back(part.blob);
                    range.source = RangeSource::Memory;
                    range.file = static_cast<uint32_t>(composed->blobs.size() - 1);
                    range.mod = static_cast<int32_t>(part.layer);
                    range.label = part.label;
                    break;
                }
                composed->ranges.push_back(std::move(range));
            }
            continue;
        }
        if (change.aliasOffset >= 0) {
            // Phase 6 step 2: an alias of the archive's own data (no copy); the owning mod is logged at the first read.
            composed->ranges.push_back({dataStart + uint64_t{node.block} * align, change.size, RangeSource::Vanilla, 0,
                                        baseDataStart + static_cast<uint64_t>(change.aliasOffset),
                                        static_cast<int32_t>(change.layer), "/" + key});
            continue;
        }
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
