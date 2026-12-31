// The mod loader core (runtime/include/mods/loader.h; docs/mod-system-design.md 5.4 and 5.5;
// docs/mod-system-phase1.md step 1 and decisions D1-D4): discovery, the load plan and the set hash.
#include "mods/loader.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>

namespace mods {
namespace {

std::string LoaderPathText(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

std::string LoaderLower(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

std::string LoaderJoin(const std::vector<std::string>& items, const char* separator) {
    std::string text;
    for (const auto& item : items) text += (text.empty() ? "" : separator) + item;
    return text;
}

bool LoaderContains(const std::vector<std::string>& items, std::string_view item) {
    return std::find(items.begin(), items.end(), item) != items.end();
}

bool LoaderReserved(std::string_view id) {
    for (const char* reserved : kReservedModIds) {
        if (id == reserved) return true;
    }
    return false;
}

class PlanBuilder {
public:
    PlanBuilder(Plan& plan, const std::vector<std::string>& bundledIds) : plan_(plan), bundledIds_(bundledIds) {}

    void Report(ReportLine::Level level, const std::string& mod, std::string text) {
        plan_.report.push_back({level, mod, std::move(text)});
    }

    PlannedMod* Find(std::string_view id) {
        for (PlannedMod& mod : plan_.mods) {
            if (mod.id == id) return &mod;
        }
        return nullptr;
    }

    // Position in the user order; mods not listed sort after every listed one.
    size_t UserIndex(const PlannedMod& mod) const {
        const auto it = std::find(plan_.requested.begin(), plan_.requested.end(), mod.id);
        return static_cast<size_t>(it - plan_.requested.begin());
    }

    void TurnOff(PlannedMod& mod, const std::string& reason) {
        mod.state = ModState::Off;
        mod.reason = reason;
        Report(ReportLine::Level::Error, mod.id, "turned off: " + reason);
    }

    // Why the dependency `dependency` of an on mod keeps it off; empty when it is satisfied and on.
    std::string DependencyProblem(const PlannedMod& mod, const ManifestDependency& dependency) {
        if (dependency.id == mod.id) return "";  // a self dependency is a cycle (Cycles)
        if (LoaderContains(bundledIds_, dependency.id)) {
            return "dependency '" + dependency.id + "' is a bundled mod; [dependencies] names user mods";
        }
        const PlannedMod* target = Find(dependency.id);
        if (target == nullptr) {
            return "missing dependency '" + dependency.id + "' (" + dependency.requirement.text + ")";
        }
        if (target->kind == FoundMod::Kind::Archive) {
            return "dependency '" + dependency.id + "' is an archive mod, which is not supported yet";
        }
        if (target->state == ModState::Error || !target->manifest) {
            return "dependency '" + dependency.id + "' has an error";
        }
        if (!dependency.requirement.Satisfies(target->manifest->version)) {
            return "needs '" + dependency.id + "' " + dependency.requirement.text + ", found " +
                   target->manifest->versionText;
        }
        if (target->state == ModState::New) return "dependency '" + dependency.id + "' is not enabled";
        if (target->state != ModState::On) return "dependency '" + dependency.id + "' is off";
        return "";
    }

    // Turns off every on mod whose dependencies are not all on, until nothing changes (transitive).
    void Dependencies() {
        bool changed = true;
        while (changed) {
            changed = false;
            for (PlannedMod& mod : plan_.mods) {
                if (mod.state != ModState::On) continue;
                for (const ManifestDependency& dependency : mod.manifest->dependencies) {
                    const std::string problem = DependencyProblem(mod, dependency);
                    if (problem.empty()) continue;
                    TurnOff(mod, problem);
                    changed = true;
                    break;
                }
            }
        }
    }

    // A declared [conflicts] pair that the user enabled both of: both stay off (design 5.5).
    void Conflicts() {
        std::map<std::string, std::vector<std::string>> reasons;
        for (const PlannedMod& mod : plan_.mods) {
            if (mod.state != ModState::On) continue;
            for (const ManifestConflict& conflict : mod.manifest->conflicts) {
                if (conflict.id == mod.id) continue;
                const PlannedMod* other = Find(conflict.id);
                if (other == nullptr || other->state != ModState::On) continue;
                const std::string why = conflict.reason.empty() ? "" : ": " + conflict.reason;
                reasons[mod.id].push_back("conflicts with '" + conflict.id + "'" + why);
                reasons[conflict.id].push_back("conflicts with '" + mod.id + "' (declared by '" + mod.id + "')" + why);
            }
        }
        for (const auto& [id, list] : reasons) TurnOff(*Find(id), LoaderJoin(list, "; "));
    }

    // The order edges among the on mods: edges[a] holds the mods that load after a.
    std::map<std::string, std::set<std::string>> Edges() {
        std::map<std::string, std::set<std::string>> edges;
        auto on = [&](const std::string& id) {
            const PlannedMod* mod = Find(id);
            return mod != nullptr && mod->state == ModState::On;
        };
        for (const PlannedMod& mod : plan_.mods) {
            if (mod.state != ModState::On) continue;
            edges[mod.id];
            for (const ManifestDependency& dependency : mod.manifest->dependencies) {
                if (on(dependency.id)) edges[dependency.id].insert(mod.id);
            }
            for (const std::string& after : mod.manifest->after) {
                if (after != mod.id && on(after)) edges[after].insert(mod.id);
            }
            for (const std::string& before : mod.manifest->before) {
                if (before != mod.id && on(before)) edges[mod.id].insert(before);
            }
        }
        return edges;
    }

    // Turns off every mod on a load-order cycle (dependencies and after / before alike), then the mods that depended
    // on them, until no cycle is left.
    void Cycles() {
        while (true) {
            const auto edges = Edges();
            // Tarjan's strongly connected components.
            std::map<std::string, int> index, low;
            std::set<std::string> onStack;
            std::vector<std::string> stack;
            std::vector<std::vector<std::string>> cycles;
            int counter = 0;
            std::function<void(const std::string&)> visit = [&](const std::string& v) {
                index[v] = low[v] = counter++;
                stack.push_back(v);
                onStack.insert(v);
                for (const std::string& w : edges.at(v)) {
                    if (!index.count(w)) {
                        visit(w);
                        low[v] = std::min(low[v], low[w]);
                    } else if (onStack.count(w)) {
                        low[v] = std::min(low[v], index[w]);
                    }
                }
                if (low[v] != index[v]) return;
                std::vector<std::string> component;
                while (true) {
                    const std::string w = stack.back();
                    stack.pop_back();
                    onStack.erase(w);
                    component.push_back(w);
                    if (w == v) break;
                }
                if (component.size() > 1 || edges.at(v).count(v)) cycles.push_back(component);
            };
            for (const auto& [v, targets] : edges) {
                if (!index.count(v)) visit(v);
            }
            if (cycles.empty()) return;
            for (auto& component : cycles) {
                std::sort(component.begin(), component.end(), [&](const std::string& a, const std::string& b) {
                    return UserIndex(*Find(a)) < UserIndex(*Find(b));
                });
                const std::string reason = "load-order cycle: " + LoaderJoin(component, ", ");
                for (const std::string& id : component) TurnOff(*Find(id), reason);
            }
            Dependencies();
        }
    }

    // Stable topological sort: among the mods whose predecessors are placed, the earliest in the user order next.
    void Order() {
        const auto edges = Edges();
        std::map<std::string, int> incoming;
        for (const auto& [from, targets] : edges) {
            incoming[from];
            for (const std::string& to : targets) ++incoming[to];
        }
        std::set<std::string> placed;
        while (placed.size() < edges.size()) {
            const PlannedMod* next = nullptr;
            for (const auto& [id, count] : incoming) {
                if (count != 0 || placed.count(id)) continue;
                const PlannedMod* mod = Find(id);
                if (next == nullptr || UserIndex(*mod) < UserIndex(*next)) next = mod;
            }
            if (next == nullptr) break;  // Cycles left none; defensive
            placed.insert(next->id);
            for (const std::string& to : edges.at(next->id)) --incoming[to];
            plan_.order.push_back(next->id);
        }
        for (size_t i = 0; i < plan_.order.size(); ++i) Find(plan_.order[i])->loadIndex = static_cast<int>(i);
    }

    // The per-mod rules of one discovered entry (design 5.4 step 1, phase 1 step 1 and D3).
    void Admit(const FoundMod& found, const std::map<std::string, std::vector<std::string>>& folderById) {
        PlannedMod mod;
        mod.id = found.folderName;
        mod.kind = found.kind;
        mod.path = found.path;
        mod.enabled = LoaderContains(plan_.requested, mod.id);
        if (found.kind == FoundMod::Kind::Archive) {
            mod.state = ModState::Error;
            mod.reason = "archive mods are not supported yet; unpack it into mods/" + mod.id + "/";
            Report(mod.enabled ? ReportLine::Level::Error : ReportLine::Level::Warning, mod.id,
                   found.folderName + kModArchiveExtension + ": " + mod.reason);
            plan_.mods.push_back(std::move(mod));
            return;
        }
        for (const ManifestDiagnostic& warning : found.manifest.warnings) {
            Report(ReportLine::Level::Warning, mod.id, warning.Text());
        }
        std::vector<std::string> errors;
        for (const ManifestDiagnostic& error : found.manifest.errors) errors.push_back(error.Text());
        if (found.manifest.manifest) {
            const Manifest& manifest = *found.manifest.manifest;
            mod.manifest = manifest;
            if (!IsValidModId(manifest.id)) {
                errors.push_back("mod.id '" + manifest.id + "' is not [a-z0-9-]");
            } else {
                const auto& folders = folderById.at(manifest.id);
                if (folders.size() > 1) {
                    errors.push_back("mod.id '" + manifest.id + "' is declared by more than one folder: " +
                                     LoaderJoin(folders, ", "));
                }
                if (LoaderReserved(manifest.id)) {
                    errors.push_back("mod.id '" + manifest.id + "' is a reserved word");
                }
                if (LoaderContains(bundledIds_, manifest.id)) {
                    errors.push_back("mod.id '" + manifest.id + "' is the id of a bundled mod");
                }
            }
            if (manifest.id != found.folderName) {
                errors.push_back("the folder '" + found.folderName + "' is not named after mod.id '" + manifest.id +
                                 "'");
            }
            if (manifest.apiMajor != kModApiMajor) {
                errors.push_back("mod.api '" + manifest.api + "' needs mod API " + std::to_string(manifest.apiMajor) +
                                 "; this runtime has mod API " + std::to_string(kModApiMajor));
            }
            if (manifest.game != kManifestDefaultGame) {
                errors.push_back("mod.game '" + manifest.game + "' is not " + kManifestDefaultGame);
            }
            // Phase 3 step 4 (F8): a mod runs code only when it says so, so the Mods page never runs code it did not
            // show; and its entry is a module of its own scripts/ folder (mods/script_host.h).
            if (!manifest.scriptEntry.empty()) {
                if (!manifest.capabilities.scripts) {
                    errors.push_back("scripts.entry needs capabilities.scripts = true");
                }
                if (!IsScriptEntryPath(manifest.scriptEntry)) {
                    errors.push_back("scripts.entry '" + manifest.scriptEntry +
                                     "' is not a .luau or .lua file inside scripts/ (a relative path with forward "
                                     "slashes, no . or ..)");
                }
            }
            if (errors.empty()) {
                if (LoaderContains(manifest.after, manifest.id)) {
                    Report(ReportLine::Level::Warning, mod.id, "order.after names the mod itself (ignored)");
                }
                if (LoaderContains(manifest.before, manifest.id)) {
                    Report(ReportLine::Level::Warning, mod.id, "order.before names the mod itself (ignored)");
                }
            }
        }
        if (!errors.empty()) {
            mod.state = ModState::Error;
            mod.reason = LoaderJoin(errors, "; ");
            for (const std::string& error : errors) Report(ReportLine::Level::Error, mod.id, error);
        } else if (mod.enabled) {
            mod.state = ModState::On;
        } else {
            mod.state = ModState::New;
            Report(ReportLine::Level::Note, mod.id, "new mod: off until it is enabled");
        }
        plan_.mods.push_back(std::move(mod));
    }

    void Build(const Discovery& found, const std::vector<std::string>& enabled) {
        plan_.root = found.root;
        for (const std::string& note : found.notes) Report(ReportLine::Level::Note, "", note);
        for (const std::string& id : enabled) {
            if (LoaderContains(plan_.requested, id)) {
                Report(ReportLine::Level::Warning, id, "[mods] enabled lists '" + id + "' more than once");
                continue;
            }
            plan_.requested.push_back(id);
        }
        // One entry per name: a folder wins over an archive of the same name (mods/<id>/ next to mods/<id>.opgamod,
        // say an archive left beside the folder it was unpacked into), and of two archives of one name (only
        // possible on a case-sensitive file system: x.opgamod, x.OPGAMOD) the first is kept. The ignored archive is a
        // warning; the plan never holds two entries with one id.
        std::set<std::string> folderNames;
        for (const FoundMod& mod : found.mods) {
            if (mod.kind == FoundMod::Kind::Folder) folderNames.insert(mod.folderName);
        }
        std::set<std::string> archiveNames;
        std::vector<const FoundMod*> entries;
        for (const FoundMod& mod : found.mods) {
            if (mod.kind == FoundMod::Kind::Archive) {
                const std::string file = LoaderPathText(mod.path.filename());
                if (folderNames.count(mod.folderName)) {
                    Report(ReportLine::Level::Warning, mod.folderName,
                           file + " is ignored: the folder " + mod.folderName + "/ has the same name (a folder wins "
                                  "over an archive)");
                    continue;
                }
                if (!archiveNames.insert(mod.folderName).second) {
                    Report(ReportLine::Level::Warning, mod.folderName,
                           file + " is ignored: another archive has the same name");
                    continue;
                }
            }
            entries.push_back(&mod);
        }
        std::stable_sort(entries.begin(), entries.end(), [](const FoundMod* a, const FoundMod* b) {
            return a->folderName < b->folderName;
        });
        std::map<std::string, std::vector<std::string>> folderById;
        for (const FoundMod* mod : entries) {
            if (mod->kind == FoundMod::Kind::Folder && mod->manifest.manifest) {
                folderById[mod->manifest.manifest->id].push_back(mod->folderName);
            }
        }
        for (const FoundMod* mod : entries) Admit(*mod, folderById);
        for (const std::string& id : plan_.requested) {
            if (Find(id) != nullptr) continue;
            if (LoaderContains(bundledIds_, id)) {
                Report(ReportLine::Level::Warning, id,
                       "[mods] enabled names the bundled mod '" + id +
                           "'; it lists user mods (a bundled mod is turned off with [mods] disabled)");
            } else {
                Report(ReportLine::Level::Error, id,
                       "[mods] enabled names '" + id + "', which is not in the mods folder");
            }
        }
        Conflicts();
        Dependencies();
        Cycles();
        Order();
    }

private:
    Plan& plan_;
    const std::vector<std::string>& bundledIds_;
};

// FNV-1a 64 (D4).
struct SetHasher {
    uint64_t value = 0xcbf29ce484222325ull;

    void Bytes(const void* data, size_t size) {
        const auto* bytes = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < size; ++i) {
            value ^= bytes[i];
            value *= 0x100000001b3ull;
        }
    }
    void Number(uint64_t number) {
        unsigned char bytes[8];
        for (int i = 0; i < 8; ++i) bytes[i] = static_cast<unsigned char>(number >> (8 * i));
        Bytes(bytes, sizeof(bytes));
    }
    void Text(std::string_view text) {
        Number(text.size());
        Bytes(text.data(), text.size());
    }
};

}  // namespace

bool IsValidModId(std::string_view id) {
    if (id.empty()) return false;
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

bool IsScriptEntryPath(std::string_view path) {
    const bool luau = path.size() > 5 && path.substr(path.size() - 5) == ".luau";
    const bool lua = path.size() > 4 && path.substr(path.size() - 4) == ".lua";
    if (path.rfind("scripts/", 0) != 0 || (!luau && !lua)) return false;
    if (path.find('\\') != std::string_view::npos || path.find(':') != std::string_view::npos) return false;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t slash = std::min(path.find('/', start), path.size());
        const std::string_view part = path.substr(start, slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        start = slash + 1;
    }
    return true;
}

const char* ModStateName(ModState state) {
    switch (state) {
    case ModState::On: return "on";
    case ModState::Off: return "off";
    case ModState::New: return "new";
    case ModState::Error: return "error";
    }
    return "?";
}

const char* ReportLevelName(ReportLine::Level level) {
    switch (level) {
    case ReportLine::Level::Note: return "note";
    case ReportLine::Level::Warning: return "warning";
    case ReportLine::Level::Error: return "error";
    }
    return "?";
}

Discovery Discover(const std::filesystem::path& root) {
    Discovery discovery;
    discovery.root = root;
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        discovery.notes.push_back("the mods folder " + LoaderPathText(root) + " does not exist");
        return discovery;
    }
    const auto options = std::filesystem::directory_options::skip_permission_denied;
    for (std::filesystem::directory_iterator it(root, options, ec), end; !ec && it != end; it.increment(ec)) {
        const std::filesystem::path& path = it->path();
        const std::string name = LoaderPathText(path.filename());
        if (name.empty() || name[0] == '.') continue;
        std::error_code entryError;
        if (it->is_directory(entryError)) {
            const std::filesystem::path manifest = path / kManifestFileName;
            if (!std::filesystem::is_regular_file(manifest, entryError)) {
                discovery.notes.push_back("the folder " + name + " has no " + kManifestFileName + " (ignored)");
                continue;
            }
            FoundMod mod;
            mod.kind = FoundMod::Kind::Folder;
            mod.folderName = name;
            mod.path = path;
            mod.manifest = LoadManifest(manifest);
            discovery.mods.push_back(std::move(mod));
        } else if (it->is_regular_file(entryError) &&
                   LoaderLower(LoaderPathText(path.extension())) == kModArchiveExtension) {
            FoundMod mod;
            mod.kind = FoundMod::Kind::Archive;
            mod.folderName = LoaderPathText(path.stem());
            mod.path = path;
            discovery.mods.push_back(std::move(mod));
        }
    }
    if (ec) {
        discovery.notes.push_back("the mods folder " + LoaderPathText(root) + " could not be listed: " + ec.message());
    }
    std::sort(discovery.mods.begin(), discovery.mods.end(), [](const FoundMod& a, const FoundMod& b) {
        if (a.folderName != b.folderName) return a.folderName < b.folderName;
        return a.kind < b.kind;
    });
    std::sort(discovery.notes.begin(), discovery.notes.end());
    return discovery;
}

const PlannedMod* Plan::Find(std::string_view id) const {
    for (const PlannedMod& mod : mods) {
        if (mod.id == id) return &mod;
    }
    return nullptr;
}

std::vector<const PlannedMod*> Plan::Ordered() const {
    std::vector<const PlannedMod*> ordered;
    for (const std::string& id : order) ordered.push_back(Find(id));
    return ordered;
}

bool Plan::AllEnabledLoaded() const {
    for (const std::string& id : requested) {
        const PlannedMod* mod = Find(id);
        if (mod == nullptr || mod->state != ModState::On) return false;
    }
    return true;
}

Plan Resolve(const Discovery& found, const std::vector<std::string>& enabled,
             const std::vector<std::string>& bundledIds) {
    Plan plan;
    PlanBuilder(plan, bundledIds).Build(found, enabled);
    return plan;
}

std::string SetHash(const Plan& plan) {
    if (plan.order.empty()) return "";
    SetHasher hash;
    for (const PlannedMod* mod : plan.Ordered()) {
        hash.Text(mod->id);
        hash.Text(mod->manifest ? mod->manifest->versionText : "");
        std::string manifestBytes;
        if (std::ifstream stream(mod->path / kManifestFileName, std::ios::binary); stream) {
            manifestBytes.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
        }
        hash.Text(manifestBytes);
        // A file whose size or time cannot be read still counts, by its path and a flag for the part that failed (bit 0
        // the size, bit 1 the time), with 0 for that part: its fingerprint then changes once it can be read again.
        struct FileEntry {
            std::string path;
            uint64_t size;
            int64_t time;
            uint8_t unreadable;
        };
        std::vector<FileEntry> files;
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator
                 it(mod->path, std::filesystem::directory_options::skip_permission_denied, ec),
             end;
             !ec && it != end; it.increment(ec)) {
            std::error_code entryError;
            if (!it->is_regular_file(entryError)) continue;
            const std::string relative = LoaderPathText(it->path().lexically_relative(mod->path));
            if (relative == kManifestFileName) continue;
            std::error_code sizeError, timeError;
            const uint64_t size = it->file_size(sizeError);
            const auto time = it->last_write_time(timeError);
            files.push_back({relative, sizeError ? 0 : size,
                             timeError ? 0 : static_cast<int64_t>(time.time_since_epoch().count()),
                             static_cast<uint8_t>((sizeError ? 1 : 0) | (timeError ? 2 : 0))});
        }
        std::sort(files.begin(), files.end(), [](const FileEntry& a, const FileEntry& b) { return a.path < b.path; });
        hash.Number(files.size());
        for (const FileEntry& file : files) {
            hash.Text(file.path);
            hash.Number(file.size);
            hash.Number(static_cast<uint64_t>(file.time));
            hash.Bytes(&file.unreadable, 1);
        }
    }
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash.value));
    return text;
}

}  // namespace mods
