#pragma once

// Start-up of the mod system (runtime/src/mods/boot.cpp; docs/mod-system-phase0.md steps 5, 7 and 8,
// docs/mod-system-phase1.md step 2). main.cpp calls mods::Boot once, after the configuration is loaded and before
// SystemBridge::Initialize and TranslatedFunctionRegistry::Finalize: the integrated fixes take their sites (the Hook
// Hub's runtime tier), the hook point groups bind theirs, the user mods are discovered and resolved (mods/loader.h),
// the bundled mods that are on subscribe, every user mod that is on gets a Tier::User owner (its id) in load order, the
// options.toml of the user mods that are on go into the live option store with their Config.toml values (mods/options.h,
// phase 3 step 6; before the scripts since step 5, so an entry chunk can read them), the script VMs load and the script
// API arms the frame point (mods/script_api.h), the hub freezes, then the site layer. Then the set cache and
// Logs/mods-report.md are written (mods/report.h) and a short summary goes to stderr.
//
// mods::BootReport() keeps the result for the Mods page and phase 1 steps 3 and 4: the user mods that are on in load
// order with their folders (Ordered()), every discovered mod with its state and reason (plan.mods), the set hash and
// its cache folder, the mods root, the bundled mods on and off, and the report's path. `--mods-check` (main.cpp) runs
// Boot, prints reportPath and exits with AllEnabledLoaded().

#include "mods/archive_compose.h"
#include "mods/report.h"

#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace mods {

struct BootOptions {
    // Bundled mods turned off (mods/bundled.h): Config.toml [mods] disabled, then every --disable-mod <id> of the
    // command line. A user mod's id here is a report warning and ignored.
    std::vector<std::string> disabledMods;
    // The user mods that are on, in the user's order: Config.toml [mods] enabled (phase 1 D1).
    std::vector<std::string> enabledMods;
    // The user mods folder: [paths] mods_root, default <executable dir>/mods.
    std::filesystem::path modsRoot;
    // The user data folder: Logs/mods-report.md and Cache/mods/<set-hash> go under it. Empty: neither is written.
    std::filesystem::path userDataDirectory;
    // Config.toml, read for the user mods' option values [mods.<id>] (phase 3 step 6, mods/options.h). Empty, or a
    // file that does not exist: every option has its default.
    std::filesystem::path configFile;
    // --mods-check (phase 4 step 3, G11): plan the extended ids from the id map, but write no map.
    bool planOnly = false;
};

void Boot(const BootOptions& options);

// The result of Boot (an empty result before it). Changed only by RecordFileOverrides, RecordArchiveEntries,
// RecordTextureLayers, RecordModRam, RecordScripts and RecordSounds.
const BootResult& BootReport();

// Phase 1 step 3, called once each by a game run: the files the mods' files/ folders serve (hle/storage/dvd.cpp
// DVDInit, mods/file_layers.h) and the mods' texture layers (mods/texture_layers.h, after aurora_initialize), each with
// the report lines of their walk. Each rewrites Logs/mods-report.md and prints the lines that are not notes to stderr
// as the boot summary does.
void RecordFileOverrides(std::vector<FileOverride> overrides, std::vector<ReportLine> lines = {});
// Phase 2: the entries the composed archives serve from mod files (hle/storage/dvd.cpp DVDInit,
// mods/archive_compose.h) and the entry operations of the rebuilt packs (step 3, mods/pack_edit.h), with the
// composer's report lines; rewrites Logs/mods-report.md like the two above.
void RecordArchiveEntries(std::vector<ArchiveEntry> entries, std::vector<ReportLine> lines = {},
                          std::vector<PackEdit> packEdits = {});
void RecordTextureLayers(std::vector<TextureLayer> layers, std::vector<ReportLine> lines = {});
// Phase 5 step 2 (mods/stage_content.h): the DVD layer's composition of oga2.apf is done (DVDInit, before any stage
// loads). `composed` holds the canonical stage files it serves (lower case); the row of every other stage file is
// written back to its base's name (stages::ConfirmFiles). Logs each file, updates the report's "Stages" rows and
// rewrites Logs/mods-report.md.
void ConfirmStageFiles(const std::set<std::string>& composed, const std::vector<ApfStageResult>& results);
// Phase 6 step 2 (mods/chara_content.h): the same for the added fighters' files (characters::ConfirmFiles): a fighter
// none of whose files is served gets its base's code back. Updates the report's "Characters" rows.
void ConfirmCharacterFiles(const std::set<std::string>& composed, const std::vector<ApfStageResult>& results);
// Phase 6 step 4 (mods/costumes.h CostumeArchiveFiles): logs what became of each costume file and alias (one line per
// file, "[mods] costume <id>: /chara/luf_7p_a.pac composed ..."), a file that is not served as a report error.
void ConfirmCostumeFiles(const std::vector<ApfStageResult>& results);
// Phase 9 step 9 (mods/support_content.h): logs what became of each extended support's pack; one that is not served
// gets its base's code and type back (supports::ConfirmFiles).
void ConfirmSupportFiles(const std::vector<ApfStageResult>& results);
// Phase 3 step 2: reads the mod RAM arena's blocks and the thunks taken again (mods/mod_ram.h, mods/thunks.h), adds
// the allocations that failed since the last time as errors, and rewrites Logs/mods-report.md. Boot does the same once;
// an owner that allocates after the boot calls this when its allocations are done (one call for many quiet ones).
void RecordModRam();
// Phase 3 step 4: reads the script VMs' rows again (mods/script_host.h: memory, subscriptions, calls, stops) and
// rewrites Logs/mods-report.md. A VM that stops after the boot calls it with an error line of its own.
void RecordScripts();
// Phase 3 step 10: the sound cues' rows (mods/sound_service.h) once the DVD layer composed their archives (stream ids);
// rewrites Logs/mods-report.md with the next RecordArchiveEntries, or now when `write`.
void RecordSounds(std::vector<SoundRow> rows, bool write = false);
// Phase 3 step 7: a report line found while the game runs (a menu list whose subscribers left no entry to show:
// mods/points/menu.h SetWarningSink, which Boot points here). Added once (the same level, mod and text again is
// dropped), printed to stderr like the boot summary, and Logs/mods-report.md rewritten.
void RecordRuntimeLine(ReportLine line);
// Phase 4 step 6: a field the save sanitiser rewrote, restored or repaired (mods/sanitiser.h): the report's "Saves"
// (the same row again counts up) and Logs/mods-report.md rewritten.
void RecordSaveRow(SaveRow row);

// Phase 2 step 5 (mods/tables.h): Boot loads the embedded schemas, parses every patches/*.patch.toml of the mods that
// are on and merges them (the report's "Table patches"; key-column rows wait for guest RAM). SystemBridge::Initialize
// calls ApplyTablePatches once, right after InitializeDataSections copied the DOL into guest RAM and before any guest
// code runs (the static constructors run from the game's own __init_cpp): it merges again with guest RAM, writes the
// cells, logs "[mods] table <schema> row <r> <column> = <value> (<mod>)" for each, read back from guest RAM, and
// rewrites the report with the game's values. With no patches it writes nothing.
// Phase 4 step 7: Boot plans the patches after the registries (keys and id values name their entries, registry::PatchIds,
// through the embedded schemas relocated by tables::RelocateSchemas, whose relocated id tables have their copy's rows). A cell whose value is a
// file music cue waits: RecordArchiveEntries (the DVD layer composed oga_bgm.afs, the cue has its stream id) writes it,
// logs "[mods] table ... (<mod>) (music cue)" and probes "after the music cues".
void ApplyTablePatches();
// Phase 4 step 2 (mods/tables_layout.h, docs/mod-system-phase4.md G6): SystemBridge::Initialize calls FillTableCopies
// right after InitializeDataSections and before ApplyTablePatches. It fills the copies of the relocated tables from the
// vanilla tables in guest RAM (by their fill kind) and rewrites their data refs, logs "[tables] <n> of <n> copies filled
// at 0x81800000 +0x<size> ..." and puts the copies in the report's "Tables" section. The table patches then write into
// the copies (tables::RelocatedView); the vanilla tables stay as the DOL loaded them. Without a linked layout it logs
// "[tables] not relocated" and does nothing.
void FillTableCopies();
// Phase 4 step 3 (mods/registry.h): Boot builds the registries (the embedded vanilla entries, every mod's content/
// characters, stages and supports in load order) with the ids of <user data>/USA/ModSaves/ids.toml, writes the map
// when it assigned an id (not with planOnly), logs "[mods] registry <kind> 0x<id> = <mod>:<name> (...)" for each mod
// entry and "[mods] ids: ..." for the map, and puts them in the report's "Registries" section. FillTableCopies gives
// the extended entries their rows (tables::FillCopies).
// Tests only: OPGA_TEST_TABLE_PROBE=<item>[,...] logs "[mods] table probe (<moment>) <item> row <r> <column> = <value>"
// for every column of those rows. An item is <schema>[:<row>] or table:<schema>[:<row>] (the rows the game reads: a
// relocated table's copy; phase 4 step 7: an extended row of a relocated schema, such as character.start_stats:0x20),
// vanilla:<schema>[:<row>] (the table as the DOL loaded it), or "copies" (one line per copy
// whose vanilla rows differ from the table, then "copies: <n> of <n> equal to the vanilla rows"), or (phase 4 step 3)
// rows:<table>:<first>[-<last>] (a relocated table's copy rows as hex: "[mods] table probe (<moment>) rows <table> row
// 0x<r> copy <hex> dol <hex>", dol = the bytes at the vanilla row's address, past the table for rows from its end). ApplyTablePatches
// probes "after the DOL load" (mods on or off) and the first GXCopyDisp "first frame" (hle/opga/milestones.cpp).
void ProbeTables(const char* moment);

}  // namespace mods
