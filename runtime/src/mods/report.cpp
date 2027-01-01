// The user-mod side of the mod system's start-up (runtime/include/mods/report.h; docs/mod-system-phase1.md step 2):
// the boot plan, the load report Logs/mods-report.md and the set cache Cache/mods/<set-hash>/set.toml.
#include "mods/report.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

namespace mods {
namespace {

namespace fs = std::filesystem;

std::string ReportPathText(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

bool ReportContains(const std::vector<std::string>& items, const std::string& item) {
    return std::find(items.begin(), items.end(), item) != items.end();
}

// `text` as inline code (a backtick inside would end it early, so it becomes ').
std::string ReportCode(std::string text) {
    std::replace(text.begin(), text.end(), '`', '\'');
    return "`" + text + "`";
}

// One table cell: no line breaks, a | escaped.
std::string ReportCell(const std::string& text) {
    std::string cell;
    for (const char c : text) {
        if (c == '|') {
            cell += "\\|";
        } else if (c == '\n' || c == '\r') {
            cell += ' ';
        } else {
            cell += c;
        }
    }
    return cell;
}

// One list item: no line breaks.
std::string ReportLineText(const std::string& text) {
    std::string line = text;
    std::replace(line.begin(), line.end(), '\n', ' ');
    std::replace(line.begin(), line.end(), '\r', ' ');
    return line;
}

std::string ReportTomlString(const std::string& text) {
    std::string quoted = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') quoted += '\\';
        quoted += c;
    }
    return quoted + "\"";
}

std::string ReportVersionOf(const PlannedMod& mod) { return mod.manifest ? mod.manifest->versionText : ""; }

bool ReportIsSetHashName(const std::string& name) {
    return name.size() == 16 && name.find_first_not_of("0123456789abcdef") == std::string::npos;
}

std::string ReportIdList(const std::vector<std::string>& ids) {
    std::string text;
    for (const std::string& id : ids) text += (text.empty() ? "" : ", ") + ReportCode(id);
    return text;
}

size_t ReportEnabledOnCount(const Plan& plan) {
    size_t count = 0;
    for (const std::string& id : plan.requested) {
        const PlannedMod* mod = plan.Find(id);
        count += mod != nullptr && mod->state == ModState::On ? 1 : 0;
    }
    return count;
}

void ReportWriteLines(std::ostringstream& out, const Plan& plan, bool notes) {
    bool any = false;
    for (const ReportLine& line : plan.report) {
        if ((line.level == ReportLine::Level::Note) != notes) continue;
        any = true;
        out << "- ";
        if (!notes) out << "**" << ReportLevelName(line.level) << "**";
        if (!line.mod.empty()) out << (notes ? "" : " ") << ReportCode(line.mod);
        out << (notes && line.mod.empty() ? "" : ": ") << ReportLineText(line.text) << "\n";
    }
    if (!any) out << "None.\n";
}

}  // namespace

BootResult PlanUserMods(const fs::path& modsRoot, const std::vector<std::string>& enabled,
                        const std::vector<std::string>& disabled, const std::vector<std::string>& bundledIds) {
    BootResult result;
    result.modsRoot = modsRoot;
    result.plan = Resolve(Discover(modsRoot), enabled, bundledIds);
    std::set<std::string> warned;
    for (const std::string& id : disabled) {
        if (!ReportContains(bundledIds, id) && result.plan.Find(id) != nullptr) {
            if (warned.insert(id).second) {
                result.plan.report.push_back(
                    {ReportLine::Level::Warning, id,
                     "[mods] disabled / --disable-mod names the user mod '" + id +
                         "' (ignored): that list turns off bundled mods; a user mod is off when [mods] enabled does "
                         "not list it"});
            }
            continue;
        }
        result.bundledDisabled.push_back(id);
    }
    result.setHash = SetHash(result.plan);
    return result;
}

std::string SetFileText(const Plan& plan, const std::string& setHash) {
    std::ostringstream out;
    out << "# The user mod set of this cache folder, in load order. The runtime rewrites it at every start with this\n"
           "# set; the two most recently used sets besides the current one are kept, the others deleted.\n";
    out << "hash = " << ReportTomlString(setHash) << "\n";
    for (const PlannedMod* mod : plan.Ordered()) {
        out << "\n[[mods]]\nid = " << ReportTomlString(mod->id) << "\nversion = " << ReportTomlString(ReportVersionOf(*mod)) << "\n";
    }
    return out.str();
}

SetCacheResult UpdateSetCache(const fs::path& cacheRoot, const Plan& plan, const std::string& setHash) {
    SetCacheResult result;
    std::error_code ec;
    if (!setHash.empty()) {
        const fs::path directory = cacheRoot / setHash;
        fs::create_directories(directory, ec);
        if (ec) {
            result.errors.push_back("cannot create " + ReportPathText(directory) + ": " + ec.message());
        } else {
            const fs::path file = directory / kSetFileName;
            std::ofstream stream(file, std::ios::binary | std::ios::trunc);
            stream << SetFileText(plan, setHash);
            stream.close();
            if (!stream) {
                result.errors.push_back("cannot write " + ReportPathText(file));
            } else {
                // Written anew, but the time is what marks the most recently used set: set it explicitly.
                fs::last_write_time(file, fs::file_time_type::clock::now(), ec);
                result.directory = directory;
            }
        }
    }
    ec.clear();
    if (!fs::is_directory(cacheRoot, ec)) return result;

    struct SetFolder {
        fs::path path;
        std::string name;
        fs::file_time_type time;
    };
    std::vector<SetFolder> others;
    for (fs::directory_iterator it(cacheRoot, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::error_code entryError;
        if (!it->is_directory(entryError)) continue;
        const std::string name = ReportPathText(it->path().filename());
        if (!ReportIsSetHashName(name) || name == setHash) continue;
        fs::file_time_type time = fs::last_write_time(it->path() / kSetFileName, entryError);
        if (entryError) time = fs::file_time_type::min();
        others.push_back({it->path(), name, time});
    }
    if (ec) result.errors.push_back("cannot list " + ReportPathText(cacheRoot) + ": " + ec.message());
    std::sort(others.begin(), others.end(), [](const SetFolder& a, const SetFolder& b) {
        if (a.time != b.time) return a.time > b.time;
        return a.name < b.name;
    });
    for (size_t i = kKeptRecentSets; i < others.size(); ++i) {
        std::error_code removeError;
        fs::remove_all(others[i].path, removeError);
        if (removeError) {
            result.errors.push_back("cannot delete " + ReportPathText(others[i].path) + ": " + removeError.message());
        } else {
            result.removed.push_back(others[i].path);
        }
    }
    return result;
}

std::string RenderReport(const BootResult& result) {
    const Plan& plan = result.plan;
    std::ostringstream out;
    out << "# Mod report\n\n"
           "The runtime writes this file at every start (and with `--mods-check`) from the mods folder and the\n"
           "`[mods]` keys of Config.toml.\n\n";
    out << "- Mods root: " << ReportCode(ReportPathText(result.modsRoot)) << "\n";
    out << "- Mod API: " << kModApiMajor << "\n";
    out << "- Set hash: " << (result.setHash.empty() ? "none (no user mod is on)" : ReportCode(result.setHash)) << "\n";
    out << "- Set cache: " << (result.setDirectory.empty() ? "none" : ReportCode(ReportPathText(result.setDirectory)))
        << "\n";
    out << "- `[mods] enabled`: " << (plan.requested.empty() ? "empty" : ReportIdList(plan.requested)) << "\n";
    const size_t loaded = ReportEnabledOnCount(plan);
    out << "- Result: ";
    if (plan.requested.empty()) {
        out << "no user mod is enabled\n";
    } else if (plan.AllEnabledLoaded()) {
        out << "every enabled user mod loaded (" << loaded << " of " << plan.requested.size() << ")";
        if (result.ScriptsStopped() != 0) out << "; the scripts of " << result.ScriptsStopped() << " stopped";
        out << "\n";
    } else {
        out << (plan.requested.size() - loaded) << " of " << plan.requested.size()
            << " enabled user mods did not load\n";
    }

    out << "\n## Bundled mods\n\n";
    if (result.bundled.empty()) {
        out << "None.\n";
    } else {
        out << "| Mod | Name | State |\n| --- | --- | --- |\n";
        for (const BundledModState& mod : result.bundled) {
            out << "| " << ReportCode(mod.id) << " | " << ReportCell(mod.name) << " | " << (mod.on ? "on" : "off") << " |\n";
        }
    }

    out << "\n## User mods\n\n";
    if (plan.mods.empty()) {
        out << "No mod in the mods folder.\n";
    } else {
        out << "| Mod | Name | Version | State | Reason |\n| --- | --- | --- | --- | --- |\n";
        for (const PlannedMod& mod : plan.mods) {
            const std::string name = mod.kind == FoundMod::Kind::Archive ? mod.id + kModArchiveExtension
                                     : mod.manifest                       ? mod.manifest->name
                                                                          : "";
            out << "| " << ReportCode(mod.id) << " | " << ReportCell(name) << " | " << ReportCell(ReportVersionOf(mod)) << " | "
                << ModStateName(mod.state) << " | " << ReportCell(mod.reason) << " |\n";
        }
    }
    std::vector<std::string> missing;
    for (const std::string& id : plan.requested) {
        if (plan.Find(id) == nullptr) missing.push_back(id);
    }
    if (!missing.empty()) out << "\nEnabled, but not in the mods folder: " << ReportIdList(missing) << ".\n";

    out << "\n## Load order\n\n";
    if (plan.order.empty()) {
        out << "No user mod is on.\n";
    } else {
        size_t position = 0;
        for (const PlannedMod* mod : plan.Ordered()) {
            out << ++position << ". " << ReportCode(mod->id) << " " << ReportVersionOf(*mod) << " - "
                << ReportCode(ReportPathText(mod->path)) << "\n";
        }
    }

    out << "\n## File overrides\n\n";
    if (result.fileOverrides.empty()) {
        out << "None.\n";
    } else {
        out << "| Disc path | Mod | Replaces |\n| --- | --- | --- |\n";
        for (const FileOverride& file : result.fileOverrides) {
            const std::string over = file.over.empty()          ? "nothing (a new file)"
                                     : file.over == "vanilla"   ? "the disc's file"
                                                                : ReportCode(file.over);
            out << "| " << ReportCode(file.path) << " | " << ReportCode(file.mod) << " | " << over << " |\n";
        }
    }

    out << "\n## Archive entries\n\n";
    if (result.archiveEntries.empty()) {
        out << "None.\n";
    } else {
        const auto overText = [](const ArchiveEntry& entry) {
            return entry.over.empty()          ? std::string("nothing (a new entry)")
                   : entry.over == "vanilla"   ? std::string("the archive's entry")
                                               : ReportCode(entry.over);
        };
        bool paths = false, afsEntries = false, slots = false;
        for (const ArchiveEntry& entry : result.archiveEntries) {
            (entry.slot >= 0 ? slots : entry.index < 0 ? paths : afsEntries) = true;
        }
        if (paths) {
            out << "| Archive | Path | Mod | Replaces |\n| --- | --- | --- | --- |\n";
            for (const ArchiveEntry& entry : result.archiveEntries) {
                if (entry.index >= 0 || entry.slot >= 0) continue;
                out << "| " << ReportCode(entry.archive) << " | " << ReportCode(entry.path) << " | "
                    << ReportCode(entry.mod) << " | " << overText(entry) << " |\n";
            }
        }
        if (afsEntries) {
            // AFS entries (phase 2 step 2): the index, and the stream id the game plays it by.
            if (paths) out << "\n";
            out << "| Archive | Index | Stream id | Entry | Mod | Replaces |\n| --- | --- | --- | --- | --- | --- |\n";
            for (const ArchiveEntry& entry : result.archiveEntries) {
                if (entry.index < 0) continue;
                char id[16] = "-";
                if (entry.streamId != 0) std::snprintf(id, sizeof(id), "`0x%04X`", entry.streamId);
                out << "| " << ReportCode(entry.archive) << " | " << entry.index << " | " << id << " | "
                    << ReportCode(entry.path) << " | " << ReportCode(entry.mod) << " | " << overText(entry) << " |\n";
            }
        }
        if (slots) {
            // Bank slots (phase 2 step 4): the slot index, and the mod's file or "pack.toml" for a rebuilt slot.
            if (paths || afsEntries) out << "\n";
            out << "| Archive | Bank | Slot | File | Mod | Replaces |\n| --- | --- | --- | --- | --- | --- |\n";
            for (const ArchiveEntry& entry : result.archiveEntries) {
                if (entry.slot < 0) continue;
                out << "| " << ReportCode(entry.archive) << " | " << ReportCode(entry.path) << " | " << entry.slot
                    << " | " << ReportCode(entry.file) << " | " << ReportCode(entry.mod) << " | "
                    << (entry.over.empty()          ? std::string("nothing (an appended slot)")
                        : entry.over == "vanilla" ? std::string("the archive's slot")
                                                  : ReportCode(entry.over)) << " |\n";
            }
        }
    }

    out << "\n## Pack edits\n\n";
    if (result.packEdits.empty()) {
        out << "None.\n";
    } else {
        // Phase 2 step 3: the entry operations of each rebuilt pack, in load order per pack.
        out << "| Archive | Pack | Entry | Index | Op | Mod | Detail |\n| --- | --- | --- | --- | --- | --- | --- |\n";
        for (const PackEdit& edit : result.packEdits) {
            out << "| " << ReportCode(edit.archive) << " | " << ReportCode(edit.pack) << " | " << ReportCode(edit.entry)
                << " | " << (edit.index >= 0 ? std::to_string(edit.index) : std::string("-")) << " | " << edit.op
                << " | " << ReportCode(edit.mod) << " | " << (edit.detail.empty() ? std::string("-") : edit.detail)
                << " |\n";
        }
    }

    out << "\n## Sounds\n\n";
    if (result.sounds.empty()) {
        out << "None.\n";
    } else {
        // Phase 3 step 10 (mods/sound_service.h): the cues of the mods that are on. A file cue's index and stream id come
        // from the composition of its archive (a game run's DVD layer); --mods-check composes nothing.
        out << "| Cue | Kind | Source | Archive | Index | Id |\n| --- | --- | --- | --- | --- | --- |\n";
        for (const SoundRow& row : result.sounds) {
            char id[16] = "";
            if (row.id != 0) std::snprintf(id, sizeof id, "0x%04X", row.id);
            out << "| " << ReportCode(row.cue) << " | " << row.kind << " | " << ReportCell(row.source) << " | "
                << (row.archive.empty() ? "" : ReportCode(row.archive)) << " | "
                << (row.index >= 0 ? std::to_string(row.index) : row.archive.empty() ? std::string() : std::string("not composed")) << " | " << id << " |\n";
        }
    }

    if (!result.registries.empty()) {
        // Phase 4 step 3 (mods/registry.h): the registries, the mod entries with their extended ids, the flags they
        // set, and the installation id map.
        out << "\n## Registries\n\n| Registry | Vanilla | Added | Size | Extended ids |\n| --- | --- | --- | --- | --- |\n";
        for (const RegistryRow& row : result.registries) {
            char size[16];
            std::snprintf(size, sizeof(size), "0x%X", row.size);
            out << "| " << ReportCode(row.registry) << " | " << row.vanilla << " | " << row.added << " | " << size << " | "
                << row.extended << " |\n";
        }
        out << "\n### Entries\n\n";
        if (result.registryEntries.empty()) {
            out << "No mod entries.\n";
        } else {
            out << "| Entry | Registry | Id | Base | Save fallback | Visible | Mod | File |\n"
                   "| --- | --- | --- | --- | --- | --- | --- | --- |\n";
            for (const RegistryEntryRow& row : result.registryEntries) {
                char id[16];
                std::snprintf(id, sizeof(id), "0x%02X", row.id);
                out << "| " << ReportCode(row.stringId) << " | " << ReportCode(row.registry) << " | " << ReportCode(id)
                    << " | " << (row.base.empty() ? std::string("-") : ReportCode(row.base)) << " | "
                    << (row.fallback.empty() ? std::string("empty value") : ReportCode(row.fallback)) << " | "
                    << (row.visible ? "yes" : "no (hidden)") << " | " << ReportCode(row.mod) << " | " << ReportCode(row.file)
                    << " |\n";
            }
        }
        if (!result.registryFlags.empty()) {
            out << "\n### Flags\n\n| Entry | Flag | Value | Replaces | Mod |\n| --- | --- | --- | --- | --- |\n";
            for (const RegistryFlagRow& row : result.registryFlags) {
                const std::string over = row.over == "vanilla" ? "the vanilla value " + row.was
                                         : row.over == "base"  ? "the base's value " + row.was
                                                               : ReportCode(row.over) + "'s " + row.was;
                out << "| " << ReportCode(row.stringId) << " | " << ReportCode(row.field) << " | " << row.value << " | "
                    << over << " | " << ReportCode(row.mod) << " |\n";
            }
        }
        if (result.boundWordCount != 0) {
            // Phase 4 step 4 (G7): the bound and end words of the tables region that differ from the vanilla immediate.
            out << "\n### Bounds\n\n" << result.boundWordCount << " bound and end word(s); ";
            if (result.boundWords.empty()) {
                out << "every word is the vanilla immediate.\n";
            } else {
                out << result.boundWords.size() << " differ from the vanilla immediate:\n\n"
                       "| Instruction | Key | Row | Vanilla | Word |\n| --- | --- | --- | --- | --- |\n";
                for (const BoundWordRow& row : result.boundWords) {
                    char at[16], vanilla[16], value[16];
                    std::snprintf(at, sizeof(at), "0x%08X", row.at);
                    std::snprintf(vanilla, sizeof(vanilla), "0x%X", row.vanilla);
                    std::snprintf(value, sizeof(value), "0x%X", row.value);
                    out << "| " << ReportCode(at) << " | " << ReportCode(row.key) << " | " << row.what << " | " << vanilla
                        << " | " << value << " |\n";
                }
            }
        }
        out << "\n### Id map\n\n- File: "
            << (result.idMapFile.empty() ? std::string("none (no user data folder)") : ReportCode(result.idMapFile)) << " ("
            << result.idMapState << ")\n";
        if (!result.idMap.empty()) {
            out << "\n| Registry | Entry | Id | State |\n| --- | --- | --- | --- |\n";
            for (const IdMapRow& row : result.idMap) {
                char id[16];
                std::snprintf(id, sizeof(id), "0x%02X", row.id);
                out << "| " << ReportCode(row.registry) << " | " << ReportCode(row.stringId) << " | " << ReportCode(id)
                    << " | " << row.state << " |\n";
            }
        }
    }

    if (!result.stages.empty()) {
        // Phase 5 step 2 (mods/stage_content.h): each added stage's files under their canonical names (or its base's),
        // music, names, spawn points and the providers keyed by it.
        out << "\n## Stages\n\n| Stage | Id | Base | Main | Sound | Preview | Music | Names | Spawn points | Providers | Mod |\n"
               "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
        for (const StageRow& row : result.stages) {
            char id[16];
            std::snprintf(id, sizeof(id), "0x%02X", row.id);
            out << "| " << ReportCode(row.stringId) << " | " << ReportCode(id) << " | "
                << (row.base.empty() ? std::string("-") : ReportCode(row.base)) << " | " << ReportCell(row.files[0]) << " | "
                << ReportCell(row.files[1]) << " | " << ReportCell(row.files[2]) << " | "
                << (row.music.empty() ? std::string("the base's") : ReportCode(row.music)) << " | "
                << (row.names.empty() ? std::string("-") : ReportCell(row.names)) << " | "
                << (row.spawnSet ? std::to_string(row.spawnPoints) : std::string("the base's")) << " | "
                << (row.providers.empty() ? std::string("-") : ReportCell(row.providers)) << " | " << ReportCode(row.mod)
                << " |\n";
        }
    }

    if (!result.characters.empty()) {
        // Phase 6 step 2 (mods/chara_content.h): each added fighter's canonical code, files by role (or its base's),
        // stats, own supports and default state.
        out << "\n## Characters\n\n| Fighter | Id | Code | Base | Name | Files | Menu files | Stats | Supports | Unlock | Mod |\n"
               "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
        for (const CharacterRow& row : result.characters) {
            char id[16];
            std::snprintf(id, sizeof(id), "0x%02X", row.id);
            out << "| " << ReportCode(row.stringId) << " | " << ReportCode(id) << " | " << ReportCell(row.code) << " | "
                << ReportCell(row.base) << " | " << (row.name.empty() ? std::string("-") : ReportCode(row.name)) << " | "
                << ReportCell(row.files) << " | " << ReportCell(row.menu) << " | "
                << (row.stats.empty() ? std::string("the base's") : ReportCell(row.stats)) << " | "
                << (row.supports.empty() ? std::string("the base's") : ReportCell(row.supports)) << " | "
                << (row.unlock.empty() ? std::string("-") : ReportCode(row.unlock)) << " | " << ReportCode(row.mod) << " |\n";
        }
    }

    if (!result.costumes.empty()) {
        // Phase 6 step 3 (mods/costumes.h): each costume of a mod with its index and model number, base, save fallback,
        // file roles, label, unlock condition and the providers keyed by it; edited vanilla costumes.
        out << "\n## Costumes\n\n| Fighter | Costume | Index | Model | Base | Save fallback | Files | Label | Unlock | "
               "Providers | Mod | Note |\n| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
        for (const CostumeRow& row : result.costumes) {
            out << "| " << ReportCode(row.fighter) << " | " << ReportCode(row.stringId) << " | " << row.index << " | "
                << row.model << " | " << (row.base.empty() ? std::string("-") : ReportCode(row.base)) << " | "
                << (row.fallback.empty() ? std::string("-") : ReportCode(row.fallback)) << " | "
                << (row.files.empty() ? std::string("-") : ReportCell(row.files)) << " | "
                << (row.label.empty() ? std::string("the default") : ReportCode(row.label)) << " | " << row.unlock << " | "
                << (row.providers.empty() ? std::string("-") : ReportCell(row.providers)) << " | " << ReportCode(row.mod)
                << " | " << (row.note.empty() ? std::string("-") : ReportCell(row.note)) << " |\n";
        }
    }

    if (!result.statusItems.empty()) {
        // Phase 9 step 2 (mods/status_content.h, mods/item_content.h): each added or edited status, item effect, item
        // and hazard with its id, hit type, base and the keys its mods gave (with the step that reads each).
        out << "\n## Statuses and items\n\n| Entry | Registry | Id | Hit type | Base | Fields | State | Mod |\n"
               "| --- | --- | --- | --- | --- | --- | --- | --- |\n";
        for (const StatusItemRow& row : result.statusItems) {
            char id[16];
            std::snprintf(id, sizeof(id), "0x%02X", row.id);
            out << "| " << ReportCode(row.stringId) << " | " << ReportCode(row.registry) << " | " << ReportCode(id) << " | "
                << (row.hitType.empty() ? std::string("-") : ReportCode(row.hitType)) << " | "
                << (row.base.empty() ? std::string("-") : ReportCode(row.base)) << " | "
                << (row.fields.empty() ? std::string("-") : ReportCell(row.fields)) << " | " << ReportCell(row.state) << " | "
                << ReportCode(row.mod) << " |\n";
        }
    }

    if (!result.itemTypes.empty()) {
        // Phase 9 step 6 (mods/item_types.h): each added item and hazard with the type record and hit-type rows appended
        // to the relocated tables and the model key its stage-pack entry uses.
        out << "\n## Items\n\n| Entry | Registry | Id | Base | Category | Model | Hit rows | Mod |\n"
               "| --- | --- | --- | --- | --- | --- | --- | --- |\n";
        for (const ItemTypeRow& row : result.itemTypes) {
            char id[16];
            std::snprintf(id, sizeof(id), "0x%04X", row.id);
            out << "| " << ReportCode(row.stringId) << " | " << ReportCode(row.registry) << " | " << ReportCode(id) << " | "
                << ReportCode(row.base) << " | " << ReportCell(row.category) << " | " << ReportCell(row.model) << " | "
                << ReportCell(row.rows) << " | " << ReportCode(row.mod) << " |\n";
        }
    }

    if (!result.tableCopies.empty()) {
        // Phase 4 step 2 (mods/tables_layout.h): the relocated tables' copies in mod RAM, which the game reads and the
        // table patches below write; the DOL's tables stay vanilla. Absent in a --no-tables build.
        char region[160];
        std::snprintf(region, sizeof(region),
                      "%zu copies in the tables region at `0x%08X` +0x%X; %u instruction(s) point at them%s.\n\n",
                      result.tableCopies.size(), result.tablesBase, result.tablesSize, result.tablesSites,
                      result.tablesGuard ? " (table guard build)" : "");
        out << "\n## Tables\n\n" << region;
        out << "| Table | Key | Vanilla | Copy | Rows | Capacity | Size | Fill | Owner |\n"
               "| --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
        for (const TableCopyRow& row : result.tableCopies) {
            char vanilla[16], copy[16], size[16];
            std::snprintf(vanilla, sizeof(vanilla), "0x%08X", row.vanilla);
            std::snprintf(copy, sizeof(copy), "0x%08X", row.copy);
            std::snprintf(size, sizeof(size), "0x%X", row.size);
            out << "| " << ReportCode(row.name) << " | " << ReportCode(row.key) << " | " << ReportCode(vanilla) << " | "
                << ReportCode(copy) << " | " << row.rows << " | " << row.capacity << " | " << size << " | " << row.fill
                << (row.writable ? ", writable" : "") << " | " << ReportCode(row.owner) << " |\n";
        }
    }

    out << "\n## Table patches\n\n";
    if (result.tablePatches.empty()) {
        out << "None.\n";
    } else {
        // Phase 2 step 5: every value a mod's patches/*.patch.toml sets, in load order; the last row of a cell wins.
        out << "| Schema | Row | Column | Value | Mod | Replaces |\n| --- | --- | --- | --- | --- | --- |\n";
        for (const TablePatch& patch : result.tablePatches) {
            std::string over = patch.over == "vanilla" ? std::string("the game's value") : ReportCode(patch.over);
            if (patch.over == "vanilla" && !patch.was.empty()) over += " (" + patch.was + ")";
            out << "| " << ReportCode(patch.schema) << " | " << patch.row << " | " << ReportCode(patch.column) << " | "
                << patch.value << " | " << ReportCode(patch.mod) << " | " << over << " |\n";
        }
    }

    out << "\n## Hidden content\n\n";
    if (result.hiddenEntries.empty()) {
        out << "None.\n";
    } else {
        // Phase 2 step 6: the menu entries content/remove.toml hides (the union over the mods that are on).
        out << "| List | Entry | Hidden by |\n| --- | --- | --- |\n";
        for (const HiddenEntry& entry : result.hiddenEntries) {
            std::string mods;
            for (const std::string& mod : entry.mods) mods += (mods.empty() ? "" : ", ") + ReportCode(mod);
            out << "| " << ReportCode(entry.point) << " | " << ReportCode(entry.id) << " | " << mods << " |\n";
        }
    }

    out << "\n## Options\n\n";
    if (result.options.empty()) {
        out << "None.\n";
    } else {
        // Phase 3 step 6 (mods/options.h): each user mod's options with the value of the start. The Mods page changes
        // them live (Config.toml [mods.<id>]); the next start's report shows that.
        std::string mod;
        for (const OptionRow& row : result.options) {
            if (row.mod != mod) {
                out << (mod.empty() ? "" : "\n") << "### " << ReportCode(row.mod)
                    << "\n\n| Key | Type | Value | Source |\n| --- | --- | --- | --- |\n";
                mod = row.mod;
            }
            out << "| " << ReportCode(row.key) << " | " << row.type << " | " << ReportCell(ReportCode(row.value)) << " | "
                << row.source << " |\n";
        }
    }

    out << "\n## Scripts\n\n";
    if (result.scripts.empty()) {
        out << "No user mod that is on has scripts.\n";
    } else {
        // Phase 3 step 4 (mods/script_host.h): one Luau VM per mod with [scripts] entry. A stopped VM's mod stays on;
        // its handlers pass through (F5).
        out << "| Mod | Entry | Modules | VM memory | Subscriptions | State |\n| --- | --- | --- | --- | --- | --- |\n";
        for (const ScriptRow& row : result.scripts) {
            std::string modules = std::to_string(row.modules.size());
            for (size_t i = 0; i < row.modules.size(); ++i) {
                modules += (i == 0 ? " (" : ", ") + ReportCode(row.modules[i]) + (i + 1 == row.modules.size() ? ")" : "");
            }
            std::string subscriptions = row.subscriptions.empty() ? "none" : std::to_string(row.subscriptions.size());
            for (size_t i = 0; i < row.subscriptions.size(); ++i) {
                subscriptions += (i == 0 ? " (" : ", ") + ReportCode(row.subscriptions[i]) +
                                 (i + 1 == row.subscriptions.size() ? ")" : "");
            }
            out << "| " << ReportCode(row.mod) << " | " << ReportCode(row.entry) << " | " << ReportCell(modules) << " | "
                << (row.memoryBytes + 512) / 1024 << " KiB | " << ReportCell(subscriptions) << " | "
                << (row.stopped ? "stopped" : "running") << " |\n";
        }
        for (const ScriptRow& row : result.scripts) {
            if (!row.stopped) continue;
            out << "\n### " << ReportCode(row.mod) << ": scripts stopped\n\n- Error: " << ReportCode(ReportLineText(row.error))
                << "\n";
            if (!row.traceback.empty()) {
                out << "- Traceback:\n";
                for (const std::string& line : row.traceback) out << "  - " << ReportCode(ReportLineText(line)) << "\n";
            }
        }
        bool calls = false;
        for (const ScriptRow& row : result.scripts) calls |= !row.handlers.empty();
        if (calls) {
            out << "\n### Calls\n\nThe times differ from run to run.\n\n| Mod | Handler | Calls | Longest | Over the warning "
                   "limit |\n| --- | --- | --- | --- | --- |\n";
            for (const ScriptRow& row : result.scripts) {
                for (const ScriptHandlerRow& handler : row.handlers) {
                    char longest[32];
                    std::snprintf(longest, sizeof longest, "%.1f ms", handler.maxMs);
                    out << "| " << ReportCode(row.mod) << " | " << ReportCode(handler.name) << " | " << handler.calls
                        << " | " << longest << " | " << (handler.name == "load" ? "-" : std::to_string(handler.slowCalls))
                        << " |\n";
                }
            }
        }
    }

    out << "\n## Saves\n\n";
    if (result.saves.empty()) {
        out << "None.\n";
    } else {
        // Phase 4 step 6 (mods/sanitiser.h): the card copy holds only vanilla values; the mod save store keeps the real
        // ones and record.loaded puts them back where the card still holds the fallback.
        out << "| Action | Field | Value | Written | Mod | Times | Note |\n| --- | --- | --- | --- | --- | --- | --- |\n";
        for (const SaveRow& row : result.saves) {
            out << "| " << row.action << " | " << ReportCode(row.field) << " | " << ReportCell(row.value) << " | "
                << ReportCell(row.written) << " | " << (row.mod.empty() ? std::string("-") : ReportCode(row.mod)) << " | "
                << row.times << " | " << (row.note.empty() ? std::string("-") : ReportCell(row.note)) << " |\n";
        }
    }

    out << "\n## Mod RAM\n\n";
    auto hex = [](uint32_t value, bool padded) {
        char text[16];
        std::snprintf(text, sizeof(text), padded ? "0x%08X" : "0x%X", value);
        return std::string(text);
    };
    if (result.modRam.empty() && result.thunks.empty()) {
        out << "None.\n";
    } else if (!result.modRam.empty()) {
        // Phase 3 step 1 (mods/mod_ram.h): the blocks of the runtime arena (0x81800000-0x81FFBFFF) after the boot.
        out << "| Address | Size | Owner | What |\n| --- | --- | --- | --- |\n";
        std::vector<std::string> owners;
        uint64_t used = 0;
        for (const ModRamBlock& block : result.modRam) {
            out << "| " << ReportCode(hex(block.address, true)) << " | " << hex(block.size, false) << " | "
                << ReportCode(block.owner) << " | " << ReportCell(block.what) << " |\n";
            if (!ReportContains(owners, block.owner)) owners.push_back(block.owner);
            used += block.size;
        }
        std::sort(owners.begin(), owners.end());
        out << "\n| Owner | Blocks | Bytes |\n| --- | --- | --- |\n";
        for (const std::string& owner : owners) {
            uint32_t blocks = 0;
            uint64_t bytes = 0;
            for (const ModRamBlock& block : result.modRam) {
                if (block.owner != owner) continue;
                ++blocks;
                bytes += block.size;
            }
            out << "| " << ReportCode(owner) << " | " << blocks << " | " << hex(static_cast<uint32_t>(bytes), false)
                << " |\n";
        }
        out << "\n" << hex(static_cast<uint32_t>(used), false) << " of 0x7FC000 bytes of the arena used.\n";
    }
    if (!result.thunks.empty()) {
        // Phase 3 step 2 (mods/thunks.h): the thunks of the pool 0x81FFC000-0x81FFFFFF someone holds.
        out << (result.modRam.empty() ? "" : "\n") << "### Thunks\n\n| Thunk | Address | Owner | Name | Thread |\n| --- | --- | --- | --- | --- |\n";
        std::vector<std::string> owners;
        for (const ThunkRow& thunk : result.thunks) {
            out << "| " << thunk.index << " | " << ReportCode(hex(thunk.address, true)) << " | " << ReportCode(thunk.owner)
                << " | " << ReportCell(thunk.name) << " | " << thunk.thread << " |\n";
            if (!ReportContains(owners, thunk.owner)) owners.push_back(thunk.owner);
        }
        std::sort(owners.begin(), owners.end());
        out << "\n| Owner | Thunks |\n| --- | --- |\n";
        for (const std::string& owner : owners) {
            size_t count = 0;
            for (const ThunkRow& thunk : result.thunks) count += thunk.owner == owner ? 1 : 0;
            out << "| " << ReportCode(owner) << " | " << count << " |\n";
        }
        out << "\n" << result.thunks.size() << " of 4096 thunks taken.\n";
    }

    out << "\n## Texture layers\n\n";
    if (result.textureLayers.empty()) {
        out << "None.\n";
    } else {
        out << "| Mod | Folder | Priority | Textures |\n| --- | --- | --- | --- |\n";
        for (const TextureLayer& layer : result.textureLayers) {
            out << "| " << ReportCode(layer.mod) << " | " << ReportCode(ReportPathText(layer.directory)) << " | "
                << layer.priority << " | " << layer.count << " |\n";
        }
    }

    out << "\n## Errors and warnings\n\n";
    ReportWriteLines(out, plan, false);
    out << "\n## Notes\n\n";
    ReportWriteLines(out, plan, true);
    return out.str();
}

bool WriteReport(BootResult& result, const fs::path& logsDirectory) {
    result.reportPath.clear();
    std::error_code ec;
    fs::create_directories(logsDirectory, ec);
    if (ec) return false;
    const fs::path file = logsDirectory / kReportFileName;
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream << RenderReport(result);
    stream.close();
    if (!stream) return false;
    result.reportPath = file;
    return true;
}

std::vector<std::string> SummaryLines(const BootResult& result) {
    const Plan& plan = result.plan;
    size_t counts[4] = {0, 0, 0, 0};
    for (const PlannedMod& mod : plan.mods) ++counts[static_cast<int>(mod.state)];
    std::string onList;
    for (const std::string& id : plan.order) onList += (onList.empty() ? "" : ", ") + id;
    std::vector<std::string> lines;
    lines.push_back("[mods] user mods in " + ReportPathText(result.modsRoot) + ": " +
                    std::to_string(counts[static_cast<int>(ModState::On)]) + " on" +
                    (onList.empty() ? "" : " (" + onList + ")") + ", " +
                    std::to_string(counts[static_cast<int>(ModState::New)]) + " new, " +
                    std::to_string(counts[static_cast<int>(ModState::Off)]) + " off, " +
                    std::to_string(counts[static_cast<int>(ModState::Error)]) + " error; set " +
                    (result.setHash.empty() ? "none" : result.setHash));
    if (!result.hiddenEntries.empty()) {
        std::string hidden;
        for (const HiddenEntry& entry : result.hiddenEntries) hidden += (hidden.empty() ? "" : ", ") + entry.id;
        lines.push_back("[mods] hidden content: " + std::to_string(result.hiddenEntries.size()) + " menu entr" +
                        (result.hiddenEntries.size() == 1 ? "y" : "ies") + " (" + hidden + ")");
    }
    constexpr size_t kMaxLines = 10;
    size_t shown = 0, more = 0;
    for (const ReportLine& line : plan.report) {
        if (line.level == ReportLine::Level::Note) continue;
        if (shown == kMaxLines) {
            ++more;
            continue;
        }
        ++shown;
        lines.push_back(std::string("[mods] ") + ReportLevelName(line.level) +
                        (line.mod.empty() ? "" : " '" + line.mod + "'") + ": " + ReportLineText(line.text));
    }
    if (more != 0) lines.push_back("[mods] ... " + std::to_string(more) + " more in the report");
    lines.push_back(result.reportPath.empty() ? std::string("[mods] the report could not be written")
                                              : "[mods] report " + ReportPathText(result.reportPath));
    return lines;
}

}  // namespace mods
