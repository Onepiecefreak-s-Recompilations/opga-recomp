#pragma once

// The mod manifest `mods/<id>/mod.toml` (docs/mod-system-design.md 5.3; mod system phase 1 step 1 in
// docs/mod-system-phase1.md):
//
//   [mod]           id, name, version, api (required); authors, game (default "GOQEAF"), description
//   [dependencies]  "<id>" = "<requirement>"   (mods/version.h)
//   [order]         after = ["<id>", ...], before = [...]   (soft: used only when both mods are on)
//   [conflicts]     "<id>" = "<reason>"
//   [scripts]       entry = "scripts/main.luau"
//   [capabilities]  scripts, memory_raw, save, input_host, settings_write, card_errors, status, item (bools, default false)
//
// A key of the wrong type, a missing required key, a version or requirement that does not parse, or a file that is
// not TOML is an error naming the file and the key. An unknown section, key or capability is a warning. The parse
// checks only the file's own shape: the id format, the api major, the game and the folder name are rules of the
// load plan (mods/loader.h), so a mod that breaks them still shows its manifest on the Mods page.

#include "mods/version.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods {

inline constexpr const char* kManifestFileName = "mod.toml";
inline constexpr const char* kManifestDefaultGame = "GOQEAF";

struct ManifestDependency {
    std::string id;
    Requirement requirement;
};

struct ManifestConflict {
    std::string id;
    std::string reason;
};

struct ManifestCapabilities {
    bool scripts = false;
    bool memoryRaw = false;      // memory_raw
    bool save = false;
    bool inputHost = false;      // input_host
    bool settingsWrite = false;  // settings_write
    bool cardErrors = false;     // card_errors
    bool status = false;         // status (phase 9 step 7: opga.status.set / clear change a fighter's statuses)
    bool item = false;           // item (phase 9 step 12: opga.item.release makes a fighter let go of its item)
};

struct Manifest {
    std::string id;
    std::string name;
    std::string versionText;  // as written; also what the set hash and the report use
    Version version;
    std::vector<std::string> authors;
    std::string api;          // as written: "1", "1.2" or an integer 1
    uint64_t apiMajor = 0;
    std::string game = kManifestDefaultGame;
    std::string description;
    std::vector<ManifestDependency> dependencies;  // in file order
    std::vector<std::string> after;
    std::vector<std::string> before;
    std::vector<ManifestConflict> conflicts;       // in file order
    std::string scriptEntry;                       // [scripts] entry, empty when absent
    ManifestCapabilities capabilities;
};

struct ManifestDiagnostic {
    std::string file;  // the path given to the parse
    int line = 0;      // 1-based; 0 when unknown
    std::string key;   // "mod.id", "dependencies.core-ui-kit", "capabilities"; empty for the whole file
    std::string message;

    // "<file>:<line>: <key>: <message>" (line and key left out when unknown)
    std::string Text() const;
};

struct ManifestResult {
    std::optional<Manifest> manifest;  // set when there is no error
    std::vector<ManifestDiagnostic> errors;
    std::vector<ManifestDiagnostic> warnings;

    bool Ok() const { return errors.empty(); }
};

// Parses mod.toml text. `file` names it in the diagnostics.
ManifestResult ParseManifest(std::string_view text, const std::string& file);

// Reads and parses a mod.toml file; a file that cannot be read is an error.
ManifestResult LoadManifest(const std::filesystem::path& file);

}  // namespace mods
