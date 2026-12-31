// The files/ layers of the user mods (runtime/include/mods/file_layers.h; docs/mod-system-phase1.md step 3, D6).
#include "mods/file_layers.h"

#include "hle/dvd_contract.h"

#include <algorithm>
#include <map>

namespace mods {
namespace {

namespace fs = std::filesystem;

// Deeper folders than this are not walked (a directory link loop).
constexpr int kMaxLayerDepth = 32;

std::string LayerUtf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string LayerLower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// A disc archive by its name: oga2.apf, eventeng.afs, oga_bgm.afs.
bool LayerIsArchiveName(const std::string& name) {
    const std::string lower = LayerLower(name);
    const auto endsWith = [&](const char* suffix) {
        const std::string_view s(suffix);
        return lower.size() > s.size() && lower.compare(lower.size() - s.size(), s.size(), s) == 0;
    };
    return endsWith(".afs") || endsWith(".apf");
}

struct LayerWalk {
    const std::vector<FileLayerSource>& sources;
    FileLayerPlan& plan;
    std::map<std::string, std::string> fileOwner;  // lookup key -> "vanilla" or the mod's id
    std::set<std::string> directories;             // lookup keys of the folders, without "/"

    void AddDirectoriesOf(const std::string& key) {
        for (size_t slash = key.find('/', 1); slash != std::string::npos; slash = key.find('/', slash + 1)) {
            directories.insert(key.substr(0, slash));
        }
    }

    std::string OwnerText(const std::string& owner) const {
        return owner == "vanilla" ? std::string("the disc") : "mod '" + owner + "'";
    }

    void Line(ReportLine::Level level, size_t layer, std::string text) {
        plan.report.push_back({level, sources[layer].id, std::move(text)});
    }

    void Walk(const fs::path& directory, const std::string& dvdDirectory, const std::string& relative, size_t layer,
              int depth) {
        const std::string& id = sources[layer].id;
        std::vector<fs::directory_entry> entries;
        std::error_code ec;
        for (fs::directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            entries.push_back(*it);
        }
        if (ec) {
            Line(ReportLine::Level::Warning, layer,
                 "cannot list " + (relative.empty() ? std::string(kModFilesFolder) : relative) + "/: " + ec.message());
        }
        std::sort(entries.begin(), entries.end(), [](const fs::directory_entry& a, const fs::directory_entry& b) {
            return a.path().filename().u8string() < b.path().filename().u8string();
        });
        for (const fs::directory_entry& entry : entries) {
            const std::string name = LayerUtf8(entry.path().filename());
            const std::string rel = (relative.empty() ? std::string(kModFilesFolder) : relative) + "/" + name;
            const std::string dvdPath = dvdDirectory + "/" + name;
            const std::string key = FileLayerKey(dvdPath);
            std::error_code entryEc;
            const bool isDirectory = entry.is_directory(entryEc);
            if (depth == 0 && LayerLower(name) == "sys") {
                Line(ReportLine::Level::Error, layer,
                     rel + (isDirectory ? "/" : "") +
                         ": /sys/ holds the disc's system files (boot.bin, bi2.bin, apploader.img, fst.bin, main.dol), "
                         "which a mod cannot replace or add to (skipped)");
                continue;
            }
            if (isDirectory) {
                if (const auto owner = fileOwner.find(key); owner != fileOwner.end()) {
                    const std::string lower = LayerLower(name);
                    const bool apf = lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".apf") == 0;
                    if (apf) {
                        plan.archiveFolders.push_back({DvdFstContract::CanonicalizePath(dvdPath), entry.path(), layer});
                    } else if (owner->second == "vanilla" && LayerIsArchiveName(name)) {
                        Line(ReportLine::Level::Note, layer,
                             rel + "/: AFS entry edits come in phase 2 step 2 (skipped); a whole " + name +
                                 " as a plain file replaces the archive");
                    } else {
                        Line(ReportLine::Level::Warning, layer,
                             rel + "/ is a folder, but " + OwnerText(owner->second) + " has a file at " + dvdPath +
                                 " (skipped)");
                    }
                    continue;
                }
                if (depth + 1 >= kMaxLayerDepth) {
                    Line(ReportLine::Level::Warning, layer, rel + "/: folders nested too deep (skipped)");
                    continue;
                }
                Walk(entry.path(), dvdPath, rel, layer, depth + 1);
                continue;
            }
            if (!entry.is_regular_file(entryEc)) continue;
            const std::uintmax_t size = fs::file_size(entry.path(), entryEc);
            if (entryEc) {
                Line(ReportLine::Level::Warning, layer, rel + ": cannot read its size: " + entryEc.message() + " (skipped)");
                continue;
            }
            if (size > 0xFFFFFFFFu) {
                Line(ReportLine::Level::Warning, layer, rel + ": larger than a 32-bit DVD file length (skipped)");
                continue;
            }
            if (directories.count(key) != 0) {
                Line(ReportLine::Level::Warning, layer, rel + " is a file, but " + dvdPath + " is a folder on the disc or of an earlier mod (skipped)");
                continue;
            }
            std::string over;
            if (const auto owner = fileOwner.find(key); owner != fileOwner.end()) over = owner->second;
            fileOwner[key] = id;
            AddDirectoriesOf(key);
            plan.files.push_back({DvdFstContract::CanonicalizePath(dvdPath), entry.path(), static_cast<uint32_t>(size), layer});
            plan.overrides.push_back({plan.files.back().dvdPath, id, over});
        }
    }
};

}  // namespace

std::string FileLayerKey(std::string_view dvdPath) { return DvdFstContract::NormalizeLookupPath(std::string(dvdPath)); }

FileLayerPlan PlanFileLayers(const std::vector<FileLayerSource>& sources, const std::set<std::string>& vanilla) {
    FileLayerPlan plan;
    LayerWalk walk{sources, plan, {}, {}};
    for (const std::string& key : vanilla) {
        walk.fileOwner[key] = "vanilla";
        walk.AddDirectoriesOf(key);
    }
    for (size_t layer = 0; layer < sources.size(); ++layer) {
        std::error_code ec;
        if (!fs::is_directory(sources[layer].filesDirectory, ec)) continue;
        walk.Walk(sources[layer].filesDirectory, "", "", layer, 0);
    }
    // By disc path, then load order (the walk is in load order, so a stable sort keeps it).
    std::vector<std::pair<std::string, FileOverride>> keyed;
    keyed.reserve(plan.overrides.size());
    for (FileOverride& file : plan.overrides) keyed.emplace_back(FileLayerKey(file.path), std::move(file));
    std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    plan.overrides.clear();
    for (auto& [key, file] : keyed) plan.overrides.push_back(std::move(file));
    return plan;
}

}  // namespace mods
