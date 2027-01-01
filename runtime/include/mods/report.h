#pragma once

// The user-mod side of the mod system's start-up (mod system phase 1 step 2 in docs/mod-system-phase1.md): the boot
// plan of the user mods, the load report Logs/mods-report.md and the set cache Cache/mods/<set-hash>/set.toml. Pure
// C++ on the file system, like mods/loader.h; mods::Boot (mods/boot.h) runs it and keeps the result for the Mods page
// and phase 1 steps 3 and 4 (mods::BootReport()).
//
// PlanUserMods: Discover(modsRoot) and Resolve(found, enabled, bundledIds), then the set hash (D4). An id of the
// disabled list ([mods] disabled, --disable-mod) that names a discovered user mod gets a report warning and is
// ignored: user mods are turned on and off with [mods] enabled. The rest of the list goes to the bundled mods
// (BootResult::bundledDisabled).
//
// UpdateSetCache(cacheRoot, ...) with cacheRoot = <user data>/Cache/mods: with a set hash it writes
// <cacheRoot>/<hash>/set.toml (the ordered ids and versions), which also marks the set as the most recently used; then
// it deletes every other set folder but the two most recently used (by their set.toml's last-write time; a folder
// without one counts as the oldest). Only folders named like a set hash (16 lowercase hex digits) are sets; anything
// else in cacheRoot is left alone. With no hash (no user mod on) nothing is created.
//
// RenderReport is the Markdown of Logs/mods-report.md: the mods root and the set hash, the bundled mods on and off,
// the user mods with state, version and reason, the load order, the file overrides, the archive entries and pack edits
// (phase 2) and the texture layers (a game run fills them; --mods-check starts neither the DVD layer nor aurora), the
// table patches (phase 2 step 5: planned by every start, with the game's values once they apply), the hidden content
// (phase 2 step 6), the sound cues with their archive entries (phase 3 step 10), the registries with the mod entries,
// their flags and the installation id map (phase 4 step 3), the options of the user mods that are
// on with their values at the start (phase 3 step 6), the script VMs with their modules, memory, subscriptions, errors and calls (phase 3 step 4, mods/script_host.h), the mod
// RAM arena's blocks and their use per owner (phase 3 step 1) with the thunks taken and their count per owner (phase 3
// step 2), the errors and warnings, and the notes. It holds no time stamp, so the same mods and Config.toml give the
// same file, except for the call times of the Scripts section.

#include "mods/loader.h"
#include "mods/script_rows.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mods {

inline constexpr const char* kReportFileName = "mods-report.md";
inline constexpr const char* kSetFileName = "set.toml";
// Set folders kept besides the current one.
inline constexpr size_t kKeptRecentSets = 2;

// A file of a mod's files/ that the DVD layer serves (phase 1 step 3 fills these).
struct FileOverride {
    std::string path;  // the disc path, "/opening.bnr"
    std::string mod;   // the id of the mod that serves it
    std::string over;  // what it replaces: "vanilla", the id of an earlier mod, or "" for a file the disc lacks
};

// An entry of a composed disc archive that a mod's file serves (phase 2: files/oga2.apf/<path>, mods/archive_compose.h;
// files/<name>.afs/<file>, mods/afs_writer.h; a slot of a .nxd bank, files/oga2.apf/<bank>/<slot>.pac or a slot's
// pack.toml, mods/bank_compose.h).
struct ArchiveEntry {
    std::string archive;    // "oga2.apf", "oga_bgm.afs"
    std::string path;       // oga2.apf: the path inside it, lower case like the game's lookup: "/chara/luf_1p_a.pac";
                            // an AFS: the entry's name in the name table, "bgm_title.adx"
    std::string mod;        // the id of the mod whose file it is
    std::string over;       // "vanilla" (the archive's own entry), the id of an earlier mod, or "" for a new entry
    int64_t index = -1;     // an AFS entry's index; -1 for an oga2.apf path
    uint32_t streamId = 0;  // an AFS entry's stream id (0x8000 + index for oga_bgm.afs, 0xA000 + index for eventeng.afs); 0: none
    int64_t slot = -1;      // a bank slot (phase 2 step 4): its index, `path` the bank ("/treasure/gallery_n.nxd"); -1: none
    std::string file;       // a bank slot: the mod's file name ("0005.pac", "+my_card.pac") or "pack.toml" (a rebuilt slot)
};

// One entry operation of a pack edit (phase 2 step 3: packs/oga2.apf/<pack path>/pack.toml, mods/pack_edit.h) that was
// applied to the rebuilt pack.
struct PackEdit {
    std::string archive;  // "oga2.apf"
    std::string pack;     // the pack's path inside the archive, lower case: "/buff/top_main.pac"
    std::string entry;    // the entry's name, lower case: "logo.gmf"
    int64_t index = -1;   // the entry's index in the pack the operation applied to (the pack reader's file order)
    std::string op;       // "add", "replace", "remove", "patch"
    std::string mod;      // the id of the mod whose pack.toml it is
    std::string detail;   // what changed: byte ranges, type and key words, sizes; and the base when a mod replaced the pack
};

// A value a mod's patches/*.patch.toml sets in a table (phase 2 step 5, mods/tables.h). One row per value set, so a cell
// two mods set has two rows; the last one of a cell is the value the game reads.
struct TablePatch {
    std::string schema;   // "stage.music"
    std::string row;      // "10", "10 (`vanilla:arb_a`)", or "key `vanilla:x`" for a key-column row not resolved yet
    std::string column;   // "track"
    std::string value;    // "`vanilla:bgm_tours` (0x80BF)", "60"
    std::string mod;      // the id of the mod whose patch it is
    std::string over;     // "vanilla" (the game's value) or the id of the mod whose value it replaces
    std::string was;      // the cell's value before the patches, read from guest RAM when they apply; "" before
    bool applied = false; // written into guest RAM as the cell's final value
};

// A menu entry the mods that are on hide (phase 2 step 6: content/remove.toml, mods/content_remove.h).
struct HiddenEntry {
    std::string point;              // the list point, "menu.top"
    std::string id;                 // the entry, "top.card_collection"
    std::vector<std::string> mods;  // the mods that hide it, in load order
};

// A mod's textures/ folder registered with aurora (phase 1 step 3, D5).
struct TextureLayer {
    std::string mod;                  // the mod's id
    std::filesystem::path directory;  // <mod>/textures
    int32_t priority = 0;             // -1000 + load index
    size_t count = 0;                 // the replacement textures registered
};

// A block of the runtime arena in mod RAM (phase 3 step 1, mods/mod_ram.h): the bundled mods' blocks, later the
// services'. The address is the cached window's.
struct ModRamBlock {
    uint32_t address = 0;
    uint32_t size = 0;
    std::string owner;  // a mod id, or "runtime:<part>"
    std::string what;
};

// A copy of a relocated game table in the tables region (phase 4 step 2, mods/tables_layout.h).
struct TableCopyRow {
    std::string name;       // "character.start_stats"
    std::string key;        // the registry or id space of its rows
    uint32_t vanilla = 0;   // the DOL's table
    uint32_t copy = 0;      // its copy in mod RAM
    uint32_t rows = 0;      // vanilla rows
    uint32_t capacity = 0;  // rows of the copy
    uint32_t size = 0;      // bytes of the copy
    std::string fill;       // "id", "searched", "order", "zero"
    bool writable = false;
    std::string owner;      // who fills its rows: "runtime:tables" (vanilla rows) in phase 4 step 2
};

// A registry (phase 4 step 3, mods/registry.h): its vanilla and added entries.
struct RegistryRow {
    std::string registry;   // "character"
    uint32_t vanilla = 0;   // vanilla entries
    uint32_t added = 0;     // mod entries
    uint32_t size = 0;      // highest id + 1
    std::string extended;   // the ids mods may take: "0x20-0x3F, 0x60-0x7F", or "none"
};

// A mod entry of a registry with its extended id.
struct RegistryEntryRow {
    std::string registry;
    std::string stringId;   // "registry-probe:probe"
    uint32_t id = 0;
    std::string base;       // "vanilla:luf", or ""
    std::string fallback;   // "vanilla:luf", or "" (the field's empty value)
    bool visible = false;
    std::string mod;
    std::string file;       // "content/characters/probe/character.toml"
};

// A flag an added entry or an edit sets, with what it replaces.
struct RegistryFlagRow {
    std::string registry;
    std::string stringId;
    std::string field;
    std::string value;      // "true", "0x23"
    std::string was;
    std::string mod;
    std::string over;       // "vanilla", "base" or the earlier mod's id
};

// A status, item effect, item or hazard a mod adds or edits (phase 9 step 2, mods/status_content.h,
// mods/item_content.h): the report's "Statuses and items" rows.
struct StatusItemRow {
    std::string registry;   // "status", "item_effect", "item", "hazard"
    std::string stringId;   // "status-add:soaked", "vanilla:burning"
    uint32_t id = 0;
    std::string hitType;    // a status's: "0x20", or ""
    std::string base;       // an item's or hazard's: "vanilla:box", or ""
    std::string fields;     // "duration 300 (step 4); tick 1% every 30 (step 4)"
    std::string state;      // "added", "edited by `a`", "hidden by `a`"
    std::string mod;        // the adding mod, or "vanilla"
};

// An appended item or hazard type (phase 9 step 6, mods/item_types.h): the report's "Items" rows.
struct ItemTypeRow {
    std::string registry;   // "item", "hazard"
    std::string stringId;
    uint32_t id = 0;
    std::string base;       // "vanilla:box"
    std::string category;   // "container"
    std::string model;      // "0x29 `models/firepot.gmf` as x1302.gmf", "the key of vanilla:box"
    std::string rows;       // "2 (the base's), attacks edited", "at the game's start"
    std::string mod;
};

// An extended stage with its own content (phase 5 step 2, mods/stage_content.h): the report's "Stages" rows.
struct StageRow {
    std::string stringId;   // "stage-reskin:docks"
    uint32_t id = 0;
    std::string base;       // "vanilla:arb_a"
    std::string files[3];   // main, sound, preview: "`stage/x40_0.pac` from ..., composed (n bytes)", or "the base's ..."
    std::string music;      // as written, or ""
    std::string names;      // "name `@lang:stage.docks`, help ..., icon `icon.png`", or ""
    uint32_t spawnPoints = 0;
    bool spawnSet = false;
    std::string providers;  // "stage.light_color (mod)", or ""
    std::string mod;
};

// A fighter with its own content (phase 6 step 2, mods/chara_content.h): the report's "Characters" rows.
struct CharacterRow {
    std::string stringId;   // "chara-files:red"
    uint32_t id = 0;
    std::string code;       // "x20 (written `red`)"
    std::string base;       // "`vanilla:luf`", or "template `vanilla:luf` (n rows: ...)"
    std::string name;       // a text id as written, or ""
    std::string files;      // "a `chara/x20_1p_a.pac` from ..., composed (n bytes); b ...; 41 file(s) of `luf` under `x20`"
    std::string menu;       // the [files.menu] roles, the same way
    std::string stats;      // "level 7, hp 3", or ""
    std::string supports;   // "vanilla:kjg, vanilla:jon", "none", or "" (the base's)
    std::string unlock;     // "locked", or "" (the registry's rule)
    std::string mod;
};

// A costume of a mod, or an edited vanilla costume (phase 6 step 3, mods/costumes.h): the report's "Costumes" rows.
struct CostumeRow {
    std::string fighter;    // "vanilla:luf"
    std::string stringId;   // "costume-add:sun-vest"
    uint32_t index = 0;
    uint32_t model = 0;     // the model number (index + 1)
    std::string base;       // "vanilla:luf/0", or ""
    std::string fallback;   // save_fallback, or ""
    std::string files;      // "pack_a `chara/sunvest_a.pac`, ...", or ""
    std::string label;      // as written, or "" (the default)
    std::string unlock;     // "owned", "locked"
    std::string providers;  // "costume.label (mod)", or ""
    std::string mod;
    std::string note;       // "slot 2", "edit", "the base's slot", ...
};

// A bound or end word of the tables region that differs from the vanilla immediate (phase 4 step 4, G7): the row's
// instruction, its key and kind ("ids/read", "end of item.hit_types"), the vanilla value and the word.
struct BoundWordRow {
    uint32_t at = 0;
    std::string key;
    std::string what;
    uint32_t vanilla = 0;
    uint32_t value = 0;
};

// An id of the installation id map and its state in this start: "assigned", "kept", "reserved" (its entry is not
// loaded; the id is not handed out).
struct IdMapRow {
    std::string registry;
    std::string stringId;
    uint32_t id = 0;
    std::string state;
};

// A thunk of the callback pool someone holds (phase 3 step 2, mods/thunks.h).
struct ThunkRow {
    uint32_t index = 0;
    uint32_t address = 0;  // 0x81FFC000 + 4 * index
    std::string owner;     // a mod id, or "runtime:<part>"
    std::string name;      // what it is for
    std::string thread;    // "game", "job", "interrupt" (design 9.7)
};

// An option of a user mod that is on, with its value at the start (phase 3 step 6, mods/options.h).
struct OptionRow {
    std::string mod;
    std::string key;
    std::string type;    // "bool", "int", "choice", "string"
    std::string value;   // the TOML literal: true, 3, "hard"
    std::string source;  // "config" (Config.toml [mods.<id>]) or "default"
};

// A sound cue of a user mod that is on (phase 3 step 10, mods/sound_service.h), with its archive entry once the DVD layer
// composed the archive.
struct SoundRow {
    std::string cue;      // "<mod>:<id>"
    std::string kind;     // "music", "effect", "voice"
    std::string source;   // "content/sounds/menu.toml: chime.wav (1.00 s, 37,910 bytes of ADX, encoded)", "...: stream 0x80BF"
    std::string archive;  // "eventeng.afs"; "" for a game sound
    int64_t index = -1;   // the archive entry; -1: none (yet)
    uint32_t id = 0;      // the stream id or the game sound id; 0: none (yet)
};

// What the save sanitiser did to one record field (phase 4 step 6, mods/sanitiser.h), for the report's "Saves".
struct SaveRow {
    std::string action;    // "sanitised", "restored", "not restored", "repaired", "repaired on save"
    std::string field;     // "adventure.crew row 0 [1]"
    std::string value;     // the entry or the foreign value: "`registry-probe:probe` (0x20)", "0x25"
    std::string written;   // the value written: the fallback, the id, the repair value; "-" for "not restored"
    std::string mod;       // the entry's mod; "" for a repair
    std::string note;      // "not restored": why
    uint32_t times = 1;    // the same row again (every save sanitises again)
};

struct BundledModState {
    std::string id;
    std::string name;
    bool on = false;
};

struct BootResult {
    std::filesystem::path modsRoot;
    std::filesystem::path reportPath;    // <user data>/Logs/mods-report.md once written; empty when not written
    std::filesystem::path setDirectory;  // <user data>/Cache/mods/<setHash>; empty when there is no set
    std::string setHash;                 // SetHash(plan); "" when no user mod is on
    Plan plan;                           // every discovered user mod, the load order, the report lines
    std::vector<BundledModState> bundled;        // by id
    std::vector<std::string> bundledDisabled;    // the disabled list without the user mods' ids
    std::vector<FileOverride> fileOverrides;     // phase 1 step 3: the files/ layers (DVDInit of a game run)
    std::vector<TextureLayer> textureLayers;     // phase 1 step 3: the textures/ layers (after aurora_initialize)
    std::vector<ArchiveEntry> archiveEntries;    // phase 2: entries of composed archives (DVDInit of a game run)
    std::vector<PackEdit> packEdits;             // phase 2 step 3: entry operations of the rebuilt packs (same run)
    std::vector<TablePatch> tablePatches;        // phase 2 step 5: planned by Boot, applied after the DOL load
    std::vector<HiddenEntry> hiddenEntries;      // phase 2 step 6: content/remove.toml of the mods that are on
    std::vector<ModRamBlock> modRam;             // phase 3 step 1: the runtime arena's blocks after the boot
    std::vector<ThunkRow> thunks;                // phase 3 step 2: the thunks taken (boot, then RecordModRam)
    std::vector<OptionRow> options;              // phase 3 step 6: the options of the user mods that are on (Boot)
    std::vector<ScriptRow> scripts;              // phase 3 step 4: the script VMs (Boot, then RecordScripts)
    std::vector<SoundRow> sounds;                // phase 3 step 10: the cues (Boot, then the AFS composition)
    std::vector<TableCopyRow> tableCopies;       // phase 4 step 2: the relocated tables' copies (FillTableCopies)
    uint32_t tablesBase = 0, tablesSize = 0;     // the tables region
    uint32_t tablesSites = 0;                    // the instructions the translator rewrote
    bool tablesGuard = false;                    // a --table-guard build
    std::vector<RegistryRow> registries;         // phase 4 step 3: the registries (Boot)
    std::vector<RegistryEntryRow> registryEntries;
    std::vector<RegistryFlagRow> registryFlags;
    std::vector<IdMapRow> idMap;
    std::string idMapFile;                       // "USA/ModSaves/ids.toml" under the user data folder, or ""
    std::string idMapState;                      // "written", "unchanged", "planned (--mods-check writes no map)", ...
    std::vector<BoundWordRow> boundWords;        // phase 4 step 4: the words that differ from vanilla (Boot)
    uint32_t boundWordCount = 0;                 // every bound and end word (0: no words linked)
    std::vector<StageRow> stages;                // phase 5 step 2: the extended stages' content (Boot, then DVDInit)
    std::vector<CharacterRow> characters;        // phase 6 step 2: the added fighters' content (Boot, then DVDInit)
    std::vector<CostumeRow> costumes;            // phase 6 step 3: the mods' costumes (Boot)
    std::vector<StatusItemRow> statusItems;      // phase 9 step 2: added and edited statuses, item effects, items, hazards
    std::vector<ItemTypeRow> itemTypes;          // phase 9 step 6: the appended types (Boot, then FillTableCopies)
    std::vector<SaveRow> saves;                  // phase 4 step 6: the sanitiser's fields (card writes and loads)

    // The user mods that are on, in load order.
    std::vector<const PlannedMod*> Ordered() const { return plan.Ordered(); }
    // Every mod of [mods] enabled is on (with ScriptsStopped() == 0, the exit code of --mods-check).
    bool AllEnabledLoaded() const { return plan.AllEnabledLoaded(); }
    // The VMs whose scripts stopped (phase 3 step 4, F5: the mod stays on).
    size_t ScriptsStopped() const {
        size_t count = 0;
        for (const ScriptRow& row : scripts) count += row.stopped ? 1 : 0;
        return count;
    }
};

BootResult PlanUserMods(const std::filesystem::path& modsRoot, const std::vector<std::string>& enabled,
                        const std::vector<std::string>& disabled, const std::vector<std::string>& bundledIds);

struct SetCacheResult {
    std::filesystem::path directory;              // the current set's folder; empty without a set
    std::vector<std::filesystem::path> removed;   // the set folders deleted
    std::vector<std::string> errors;              // what could not be written or deleted
};

SetCacheResult UpdateSetCache(const std::filesystem::path& cacheRoot, const Plan& plan, const std::string& setHash);

// The text of set.toml for the plan's mods that are on.
std::string SetFileText(const Plan& plan, const std::string& setHash);

std::string RenderReport(const BootResult& result);

// Writes RenderReport to <logsDirectory>/mods-report.md (creating the folder) and sets result.reportPath; false (and
// reportPath empty) when it cannot.
bool WriteReport(BootResult& result, const std::filesystem::path& logsDirectory);

// The short stderr summary, one "[mods] ..." line each.
std::vector<std::string> SummaryLines(const BootResult& result);

}  // namespace mods
