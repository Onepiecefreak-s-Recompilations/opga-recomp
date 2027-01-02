#pragma once

// Extended supports in battle (mod system phase 9 step 9, docs/mod-system-phase9.md L11, TQ2; design 12.2.7). A support
// of the support registry (mods/registry.h, ids 0x40-0x7F) that a mod adds with content/supports/<name>/support.toml
// plays as its base (phase 4 fills its rows of support.entry, support.enemy_health and support.object_type from the
// base) and brings its own code, object type and files:
//
//   [support]
//   base = "vanilla:prl"                # required: the rows, the group and the template pack come from it
//   code = "hotpearl"                   # an authoring name, shown in the report; never written
//   files = { from = "vanilla:prl", edits = "hotpearl.pack.toml" }   # a derived pack (a copy with pack entry edits:
//                                       # the .spd built by tools/spd.mjs replaced), or
//   files = "hotpearl.pac"              # a whole pack; left out: a plain copy of the base's pack
//
// There is no runtime compiler of a support's behaviour (L11): the mod ships the .spd that tools/spd.mjs wrote from its
// TOML ([spd] from = "vanilla:<code>"), inside the pack or as the file of a pack edit.
//
// Canonical code (the I2 pattern). The runtime writes "s<id>" (lower-case hex, "s40") into the support's row of
// support.entry (+0, four bytes), so CharaLoad::RequestSupportPac 8003FD00 reads support/s40.pac ("support/%s.pac"
// 0x802EDF70 with PrjRoot::GetSupportEntry's row). No vanilla code starts with 's' followed by a digit.
//
// Object type (R10e). An extended support's object type is 0x203F + (id - 0x40) (ObjectType): 0x203C-0x203E are the
// placeholder records, 0x2025 and the holes 0x2002, 0x2022, 0x2023, 0x2029 are never handed out. WriteRows puts it in
// the support's record of the relocated support.object_type (word 1; StageObjType::SetupSupportEntries 80125848 writes
// it into the side's placeholder record 0x203C / 0x203D), and the composed pack carries it as key word 3 of every entry
// whose key 3 is a vanilla support type 0x2000-0x203B (StageUnpac::UnpackPlayerCommonData 8012A51C finds the record by
// StageObjType::Find(key 3, 0, player)). The .spd's own header +0x02 (the support id its readers see) stays the base's:
// the support plays as its base in GetResourceId, GetModelIndex, GetMotionIndex and SpawnActionObject.
//
// support_actor (TQ2). The eight `cmpwi 0x2000` / `cmpwi 0x203B` blocks of Support::* are tree quirks of key
// object_type (tables.toml R10e) that the translator rewrites to read a bit table (TablesWords BitTables, 0x2000 bytes,
// bit id & 7 of byte id >> 3). FillActorFlags sets the bits of tables.toml's vanilla set (0x2000-0x203B) and the type of
// every extended support entry, before the first guest instruction, with or without mods.
//
// A support pack that was not composed (ConfirmFiles) gets its base's code and type back in its rows: it then plays as
// its base with the base's pack. A support with two bodies like kjg is refused as a base (its second body's type is the
// constant 0x2001, SetupSupportEntries 80125C20).

#include "mods/archive_compose.h"
#include "mods/registry.h"
#include "mods/report.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mods::supports {

inline constexpr uint32_t kFirstExtendedId = 0x40;
inline constexpr uint32_t kFirstType = 0x203F;
inline constexpr uint32_t kVanillaTypeFirst = 0x2000, kVanillaTypeLast = 0x203B;
inline constexpr uint32_t kCodeBytes = 4;          // support.entry +0: three letters and a zero
inline constexpr uint32_t kTwoBodies = 0;          // vanilla:kjg (kjg0 / kjg1): not a base

// The object type of extended support `id` (0x203F + id - 0x40); 0 for a vanilla id.
uint32_t ObjectType(uint32_t id);
// "s40".
std::string CanonicalCode(uint32_t id);
// "support/s40.pac".
std::string PackPath(const std::string& code);

struct FileSpec {
    enum class Kind : uint8_t { Copy, Whole, Derived };
    Kind kind = Kind::Copy;           // Copy: no `files`, a plain copy of the base's pack
    std::string written;
    std::filesystem::path host;       // Whole
    std::string from;                 // Derived: as written
    std::string fromArchive;          // Derived from vanilla (or Copy): "support/prl.pac"
    std::filesystem::path fromHost;   // Derived from a mod file
    std::string edits;
    std::filesystem::path editsHost;
    int line = 0;
};

struct Support {
    std::string stringId;             // "support-add:hotpearl"
    std::string mod;
    uint32_t id = 0;
    int64_t base = -1;
    std::string baseStringId;         // "vanilla:prl"
    std::string baseCode;             // "prl"
    std::string code;                 // the authoring code as written (report only)
    std::string shown;
    std::filesystem::path folder;
    uint32_t type = 0;
    FileSpec files;
    bool usable = false;              // a base that can serve (not kjg); false: no rows written, no file composed
    std::string path;                 // "support/s40.pac"
    std::string state = "planned";   // "composed (<n> bytes)", "not composed: ...; the base's code and type"
    bool codeWritten = false;
    // Phase 9 step 16 (mods/support_pages.h): [support] icon (a PNG: the support's name picture in the character select's
    // lists and the Command Chart's support row) and [unlock] default ("open" 0, "locked" 2, "hidden" 3: the support
    // rows of the extended record while the support is visible).
    std::filesystem::path icon;
    std::string iconWritten;
    std::optional<uint32_t> unlockDefault;
    std::string unlockWritten;
};

struct Plan {
    std::vector<Support> supports;    // the added supports of the live registry, in registry order
    const Support* Find(uint32_t id) const;
};
Plan& Live();

Plan BuildPlan(const registry::Set& set, const std::vector<std::pair<std::string, std::filesystem::path>>& modFolders,
               std::vector<ReportLine>& report);

// After FillCopies: the canonical code into support.entry, the type into the support's record of support.object_type.
std::vector<std::string> WriteRows(Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                   std::vector<ReportLine>& report);

// The support_actor bit table (tables::Words::bitTables): tables.toml's vanilla set and every extended support's type.
// Returns the log line; a table that cannot be written is a report error.
std::string FillActorFlags(const tables::Words& words, const tables::Flags* flags, const registry::Set& set,
                           tables::GuestMemory& memory, std::vector<ReportLine>& report);

// What the composed oga2.apf adds for each mod: the support packs under their canonical names (supportType set).
std::vector<std::pair<std::string, std::vector<ApfStageFile>>> ArchiveFiles(const Plan& plan);

// Phase 9 step 16: [unlock] default of an added support of the live plan (the extended record's support rows).
std::optional<uint32_t> DefaultState(uint32_t id);

// After the composition (DVDInit): the file states; a support whose pack was not served gets its base's code and type
// back. Returns the log lines.
std::vector<std::string> ConfirmFiles(Plan& plan, const std::vector<ApfStageResult>& results, const tables::Layout* layout,
                                      tables::GuestMemory* memory, std::vector<ReportLine>& report);

}  // namespace mods::supports
