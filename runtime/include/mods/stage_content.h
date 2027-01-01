#pragma once

// Reskinned stages (mod system phase 5 step 2, docs/mod-system-phase5.md H1-H4, H13; design 12.3 level 1). A stage of
// the stage registry (mods/registry.h) that a mod adds with content/stages/<name>/stage.toml plays as its base (phase 4
// fills every stage table row and the hook record of its extended id from the base; step 1 the stage quirk flags) and
// may bring its own files, music, names and spawn points:
//
//   [stage]
//   base = "vanilla:arb_a"                  # required: one of the 34 stages with a hook record (ids 0-0x21)
//   name = "@lang:stage.docks"              # text ids (the text service); drawn by the runtime pages (step 8)
//   help = "@lang:stage.docks_help"
//   icon = "icon.png"                       # a PNG next to stage.toml (the runtime pages draw it, step 9)
//   name_picture = "name.png"               # a PNG of the name for the runtime pages (step 9; else the text service)
//   music = "vanilla:bgm_tours"             # a stream id, "vanilla:<bgm>", or a music cue "<cue>" / "<mod>:<cue>"
//   files.main = "docks_0.pac"              # a whole pack in the stage's folder, or
//   files.sound = { from = "vanilla:arb_a" }                           # a copy of a vanilla (or mod) pack,
//   files.preview = { from = "vanilla:arb_a", edits = "prev.pack.toml" }  # with pack entry edits (phase 2, 7.1)
//
//   [stage.spawn_points]                    # at most 10, into the stage.enemy_spawn_points row (phase 8 reads it)
//   points = [ { pos = [0.0, 0.0, -3.0], yaw = 1.57, groups = [0, 1, 2, 3, 4, 5] } ]
//
// Canonical names (H2). The runtime writes the extended stage's rows itself, with names from its id: stage.files slot 0
// "stage/x<id>_0.pac" (files.main), slot 3 "stage/x<id>_9.pac" (files.sound), stage.code "x<id>" (files.preview:
// the stage select's preview "BUFF/stage/x<id>.pac"). No vanilla code starts with 'x'. The composed oga2.apf
// (mods/archive_compose.h, ApfStageFile) adds those names and serves the stage's files under them. A key the stage does
// not set keeps its base's name. When the composition of a file fails (a pack edit that names no entry, oga2.apf
// refused), the row is written back to the base's name at DVDInit, before any stage loads (ConfirmFiles).
//
// `vanilla:<code>` as `from` names the base pack of that stage: files.main its stage.files slot 0, files.sound its
// slot 3 (main.dol 0x8030E948, tables: vanilla; kVanillaFiles, checked against main.dol by opga_stage_tests), files.preview
// "buff/stage/<code>.pac" (ids 0-0x13: only the selectable stages have one). A path is relative to stage.toml's folder
// and stays inside the mod. `edits` names a file in pack.toml's format (mods/pack_edit.h) next to stage.toml.
//
// Refusals (report errors): a stage without a base or with a base that has no hook record (db0-db7) gets no entry
// (registry::Build). A key whose file is missing, whose `from` names no pack, whose edits file does not read or whose
// value has the wrong shape is dropped (the base's name stays). More than 10 spawn points, a point without three
// numbers for pos, or a group outside 0-5 drops spawn_points. Other keys of [stage] are warnings.
//
// Music (H4) goes through the table patch path of phase 4 step 7: a `stage.music` row keyed "<mod>:<name>" (PatchText,
// parsed by mods::Boot's PlanTablePatches before the mod's own patches/ files, so those win a cell).

#include "mods/archive_compose.h"
#include "mods/registry.h"
#include "mods/report.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mods::stages {

inline constexpr uint32_t kMaxSpawnPoints = 10;
inline constexpr uint32_t kSpawnPointBytes = 0x14;     // x, y, z, yaw (f32), group mask (u32)
inline constexpr uint32_t kFilesSlotBytes = 0x20;      // stage.files: five NUL-padded slots per id
inline constexpr uint32_t kCodeBytes = 9;              // stage.code: 9 bytes per id
inline constexpr uint32_t kHookedStages = 0x22;        // ids 0-0x21 have a hook record and files (H1)
inline constexpr uint32_t kPreviewStages = 0x14;       // ids 0-0x13 have buff/stage/<code>.pac

// The three files of a stage (H3) and the stage.files slot / stage.code each one names.
enum class FileKey : uint8_t { Main, Sound, Preview };
inline constexpr size_t kFileKeys = 3;
const char* FileKeyName(FileKey key);  // "main", "sound", "preview"

// The vanilla pack names of stage `id` (0-0x21): main.dol 0x8030E948 (tables: vanilla) slots 0 and 3, and
// "buff/stage/<code>.pac" for the preview (ids 0-0x13; nullopt for the others and ids without files).
std::optional<std::string> VanillaFile(uint32_t id, FileKey key, const registry::Registry& stages);
// The canonical archive path of an extended stage's file: "stage/x40_0.pac", "stage/x40_9.pac", "buff/stage/x40.pac".
std::string CanonicalFile(uint32_t id, FileKey key);
// "x40".
std::string CanonicalCode(uint32_t id);

struct FileSpec {
    enum class Kind : uint8_t { None, Whole, Derived };
    Kind kind = Kind::None;
    std::string written;              // as written: "docks_0.pac", or { from = "vanilla:arb_a", edits = "x.pack.toml" }
    std::filesystem::path host;       // Whole: the pack in the mod
    std::string from;                 // Derived: as written ("vanilla:arb_a" or a path)
    std::string fromArchive;          // Derived from vanilla: the archive path ("stage/arb_a_0.pac")
    std::filesystem::path fromHost;   // Derived from a mod file
    std::string edits;                // Derived: the edits file as written; empty: a plain copy
    std::filesystem::path editsHost;
    int line = 0;
};

struct SpawnPoint {
    float pos[3] = {0, 0, 0};
    float yaw = 0;
    uint32_t groups = 0;              // bit g: support group g (GetSupportGroup 80073758, 0-5) may appear here
};

// The stage keys of one added stage's stage.toml.
struct Content {
    std::string stringId;             // "stage-reskin:docks"
    std::string mod;
    uint32_t id = 0;
    int64_t base = -1;
    std::string baseStringId;         // "vanilla:arb_a"
    std::string shown;                // "content/stages/docks/stage.toml"
    std::filesystem::path folder;     // the stage.toml's folder
    std::string name, help;           // text ids as written; empty: none
    std::filesystem::path icon;       // empty: none
    std::string iconWritten;
    std::filesystem::path namePicture;  // name_picture: a PNG of the name for the runtime pages (step 9); empty: none
    std::string namePictureWritten;
    std::optional<std::string> music; // the value as a TOML literal for the patch row: 0x80BF or "vanilla:bgm_tours"
    std::string musicWritten;
    int musicLine = 0;
    std::array<FileSpec, kFileKeys> files;
    bool spawnSet = false;
    std::vector<SpawnPoint> spawn;
};

// Parses the stage keys of `text` (the whole stage.toml of an added stage; registry::Build has taken the entry, so
// `entry` carries its id and base). Problems are report lines of the entry's mod.
Content ParseContent(std::string_view text, const registry::Entry& entry, const registry::Registry& stages,
                     const std::filesystem::path& modFolder, std::vector<ReportLine>& report);

// The stage.music patch row of a stage with `music` (the text of a *.patch.toml with one [[table]] row, its set line
// on the music's line of stage.toml), or "".
std::string PatchText(const Content& content);

// One stage of this start: its content and where each file stands.
struct FileState {
    bool set = false;                 // the stage gives this file (the row names the canonical file)
    std::string path;                 // the name in the row: canonical, or the base's
    std::string source;               // for the report: "`docks_0.pac`", "`vanilla:arb_a` + `floor.pack.toml`"
    std::string state;                // "planned", "composed (<n> bytes)", "not composed: <why>; the base's <name>"
};
struct Stage {
    Content content;
    std::array<FileState, kFileKeys> files;
};

struct Plan {
    std::vector<Stage> stages;        // the added stages of the live registry, in registry order
    const Stage* Find(uint32_t id) const;
    Stage* FindMutable(uint32_t id);
};

// Every added stage of `set`: the stage.toml of each entry read again from its mod's folder (`modFolders`: mod id ->
// folder) and parsed.
Plan BuildPlan(const registry::Set& set, const std::vector<std::pair<std::string, std::filesystem::path>>& modFolders,
               std::vector<ReportLine>& report);

// The rows a stage writes into the relocated tables of `layout` (after FillCopies): the canonical names of the files it
// gives into stage.files / stage.code, its spawn points into stage.enemy_spawn_points. Returns the log lines
// ("[mods] stage 0x40 stage-reskin:docks: stage.files slot 0 = stage/x40_0.pac"); problems as report errors.
std::vector<std::string> WriteRows(const Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                   std::vector<ReportLine>& report);

// The files the composed oga2.apf adds for each mod (mod id -> its stage files, registry order).
std::vector<std::pair<std::string, std::vector<ApfStageFile>>> ArchiveFiles(const Plan& plan);

// After the composition (DVDInit): the rows of every file that is not in `composed` (archive paths, lower case) are
// written back to the base's name. Updates the plan's file states; returns the log lines.
std::vector<std::string> ConfirmFiles(Plan& plan, const std::set<std::string>& composed,
                                      const std::vector<ApfStageResult>& results, const tables::Layout* layout,
                                      tables::GuestMemory* memory, std::vector<ReportLine>& report);

// The report's "Stages" rows; `providers(stringId)` names the providers keyed by a stage ("stage.light_color (mod)").
std::vector<StageRow> Rows(const Plan& plan, const std::function<std::string(const std::string&)>& providers = {});

// ---- H6: stage.light_color / stage.damage_ignore ----

// How a call of a base-keyed stage switch runs for a stage id: the provider key whose chain runs (the stage's own
// string id, else its base's for an extended stage; empty: none) and the id the base body sees (the base's id for an
// extended stage with a base; -1: the id as it is).
struct SwitchRoute {
    std::string key;
    int32_t baseId = -1;
    std::string stringId;  // the entry's string id; empty: no entry has the id
    bool Active() const { return !key.empty() || baseId >= 0; }
};
// `provided(key)`: whether the point has a provider for the string id.
SwitchRoute RouteFor(const registry::Set& set, uint32_t id, const std::function<bool(const std::string&)>& provided);

// The live plan (mods::Boot builds it after the registries; FillTableCopies, the DVD layer and the report read it).
Plan& Live();

}  // namespace mods::stages
