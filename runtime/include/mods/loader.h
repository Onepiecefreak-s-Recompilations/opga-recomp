#pragma once

// The mod loader core (docs/mod-system-design.md 5.4 and 5.5; mod system phase 1 step 1 in docs/mod-system-phase1.md):
// discovery of the mods folder, the load plan and the set hash. Pure C++ on the file system; it runs no mod code and
// touches neither the game nor aurora. Boot, the report file and the Mods page (phase 1 steps 2-4) use the plan.
//
// Discover(root) lists the folders of `root` that hold a mod.toml (parsed, mods/manifest.h) and the `*.opgamod` files,
// which are recorded but not loaded (phase 1 D2). A folder without mod.toml is ignored with a note.
//
// Resolve(found, enabled, bundledIds) makes the plan. `enabled` is Config.toml `[mods] enabled`: the user mods that
// are on, in the user's order (D1). The rules:
//   - error: the manifest does not parse; the id is not [a-z0-9-]; two folders declare one id; the folder name is not
//     the id (D3); the id is a bundled mod's id or a reserved word (runtime, platform, bundled, vanilla, opga); the api
//     major is not 1; the game is not GOQEAF; an archive (.opgamod); [scripts] entry without capabilities.scripts =
//     true, or an entry that is not a .luau / .lua file inside scripts/ (phase 3 step 4, F8).
//   - ignored (a warning, no plan entry): an archive named like a folder of the root (the folder is the mod), or a
//     second archive of one name. The plan holds at most one entry per id.
//   - new: a good mod that `enabled` does not list (off).
//   - off: an enabled mod that a rule turns off: a missing dependency, a dependency whose version does not satisfy
//     the requirement, a dependency that is not on (transitively); a declared [conflicts] pair that are both enabled
//     (both stay off); a load-order cycle (every mod on it).
//   - on: the rest of the enabled mods, in load order.
// The load order is a stable topological sort: a dependency loads before its dependent, then [order] after / before
// (soft: only between two mods that are on), then the user order (`enabled`) breaks ties. Later in the order wins
// where something is exclusive (design 5.4 step 4).
//
// SetHash(plan) is the set-hash cache key (D4): FNV-1a 64 over the mods that are on, in load order: id, version, the
// bytes of mod.toml, and every other file's relative path (forward slashes), size and last-write time. 16 lowercase hex
// digits; an empty string when no mod is on.

#include "mods/manifest.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods {

inline constexpr uint64_t kModApiMajor = 1;
inline constexpr const char* kModArchiveExtension = ".opgamod";

// Ids no mod may take: owner and namespace words of the runtime (phase 1 step 1).
inline constexpr const char* kReservedModIds[] = {"runtime", "platform", "bundled", "vanilla", "opga"};

struct FoundMod {
    enum class Kind { Folder, Archive };
    Kind kind = Kind::Folder;
    std::string folderName;      // the folder name, or the archive's file name without ".opgamod"
    std::filesystem::path path;  // the folder, or the archive file
    ManifestResult manifest;     // folders only
};

struct Discovery {
    std::filesystem::path root;
    std::vector<FoundMod> mods;      // by folder name
    std::vector<std::string> notes;  // a missing root, folders without mod.toml
};

// Lists `root`. A missing root is an empty discovery with a note.
Discovery Discover(const std::filesystem::path& root);

enum class ModState { On, Off, New, Error };
const char* ModStateName(ModState state);  // "on", "off", "new", "error"

struct PlannedMod {
    std::string id;  // the folder name (D3), which is the manifest id unless the mod has an error
    FoundMod::Kind kind = FoundMod::Kind::Folder;
    std::filesystem::path path;
    std::optional<Manifest> manifest;  // when it parsed
    ModState state = ModState::New;
    std::string reason;                // for off and error
    bool enabled = false;              // listed in `enabled`
    int loadIndex = -1;                // position in Plan::order when on
};

struct ReportLine {
    enum class Level { Note, Warning, Error };
    Level level = Level::Note;
    std::string mod;  // the mod's id (folder name), empty for the whole set
    std::string text;
};
const char* ReportLevelName(ReportLine::Level level);  // "note", "warning", "error"

struct Plan {
    std::filesystem::path root;
    std::vector<PlannedMod> mods;    // every discovered mod, by folder name
    std::vector<std::string> order;  // the ids of the mods that are on, in load order
    std::vector<ReportLine> report;
    std::vector<std::string> requested;  // `enabled` as given to Resolve, without repeats

    const PlannedMod* Find(std::string_view id) const;
    // The mods that are on, in load order.
    std::vector<const PlannedMod*> Ordered() const;
    // Whether every mod of `enabled` is on (what `--mods-check` exits with, phase 1 step 2). An enabled id that names
    // no discovered mod counts as not loaded.
    bool AllEnabledLoaded() const;
};

Plan Resolve(const Discovery& found, const std::vector<std::string>& enabled,
             const std::vector<std::string>& bundledIds);

// The set hash of the plan's mods that are on (D4); "" when none is.
std::string SetHash(const Plan& plan);

// Whether `id` is [a-z0-9-] and not empty.
bool IsValidModId(std::string_view id);

// Whether a [scripts] entry is a .luau or .lua file inside scripts/: "scripts/<path>" with forward slashes and no
// empty, "." or ".." part (phase 3 step 4, mods/script_host.h).
bool IsScriptEntryPath(std::string_view path);

}  // namespace mods
