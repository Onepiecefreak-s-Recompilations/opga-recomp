#pragma once

// Fighters with their own code and files (mod system phase 6 step 2, docs/mod-system-phase6.md I1-I3, I13; design
// 12.2, 12.2.1). A fighter of the character registry (mods/registry.h) that a mod adds with
// content/characters/<name>/character.toml plays as its base (phase 4 fills every character table row and the quirk
// flags from the base; step 1 the path-builder rows) and brings its own code, files, stats, own supports and default
// state:
//
//   [character]
//   base = "vanilla:luf"                # optional; without one the body rows come from the template vanilla:luf (I1)
//   name = "@lang:char.red"             # a text id (drawn by the runtime pages, step 7)
//   code = "red"                        # an authoring name, shown in the report; never written (I2)
//   supports = ["vanilla:kjg", "vanilla:jon"]   # its own supports (the character.own_supports record, at most 6)
//
//   [files]                             # the battle packs of costume 0 (n = 1); each a pack path in the mod, or
//   a = { from = "vanilla:luf", edits = "red.pack.toml" }   # a derived pack (a copy with pack entry edits), or
//   b = "red_b.pac"                     # a whole pack; left out: the base's pack under the canonical name
//   c = { from = "vanilla:luf" }
//   stage_flag = "red_flag.png"         # P194: its own pirate flag on stage 0x12 (a PNG or a GX TPL; mods/chara_stage_flag.h)
//
//   [files.menu]                        # select_portrait, menu_portrait, vs, command_chart, secret_model the same way;
//   face = "menu/face.png"              # the runtime pages' pictures (step 7): a PNG face (40 x 47) and name picture
//   command_chart = { from = "vanilla:luf" }   # new_skill, party_portrait and unlock_notice are kept for phase 7
//
//   [stats]                             # character.start_stats / start_exp (a table patch row, phase 4 step 7)
//   level = 7
//   hp = 3
//
//   [unlock]
//   default = "locked"                  # "open", "locked" or "hidden": the extended record's default state
//
// Canonical code (I2). The runtime writes "x<id>" (lower-case hex, "x20") into the fighter's rows of character.code and
// character.code_copy, so every file name the game forms from the code is canonical: chara/x20<set>_<n>p_<lod>.pac,
// battle/pause/cmd_x20.pac_eng, battle/vs/eng_x20_<n>p.pac, buff/char/char_sel_x20.pac, buff/char/x20/sp_x20.pac and
// buff/nskill/x20_nskill.pac. No vanilla code starts with 'x'.
//
// File roles, each always served (I3). The composed oga2.apf (mods/archive_compose.h) adds a role's file under its
// canonical name; every other code-formed file of the base (every costume, the _w / _e sets) is added under its
// canonical name as an alias of the base's bytes (ApfAliasRule: the same data, no copy). A role whose composition fails
// (a pack edit that names no entry) is served by the alias, with a report error. When oga2.apf is not composed at all,
// the code rows are written back to the base's code at DVDInit (ConfirmFiles), before any fighter loads.
//
// secret_model: the role names esoteric/x20_1p.pac; the nonzero words of the fighter's character.secret_attack_files
// row then point at a runtime string "esoteric/x20" (in mod RAM), and esoteric/x20.pac plus the other model numbers are
// aliases of the base's variant-0 files. Without the role the row keeps the base's pointers.
//
// A fighter without a base (I1) takes every row of the template vanilla:luf (FillEntries), then: no CharaSpecial words
// (character.special_hooks 0), attribute count 0 and the second attribute byte 0, no quirk flag (the registry gives it
// none) and no own support unless `supports` names some. It must give the roles a, b and c and at least one costume
// file (content/costumes/*.toml naming it, or content/characters/<name>/costumes/*.toml), else registry::Build refuses
// it. Roles it leaves out are the template's files (aliases). The report lists the template rows and files.

#include "mods/archive_compose.h"
#include "mods/registry.h"
#include "mods/report.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mods::characters {

inline constexpr uint32_t kTemplateId = 0;          // vanilla:luf, the body rows of a fighter without a base (I1)
inline constexpr uint32_t kVanillaFighters = 24;
inline constexpr uint32_t kCodeBytes = 4;           // character.code / code_copy: three letters and a zero
inline constexpr uint32_t kOwnSupportWords = 8;     // character.own_supports: id, up to 6 support ids, -1
inline constexpr uint32_t kMaxOwnSupports = kOwnSupportWords - 2;

enum class Role : uint8_t { A, B, C, D, SelectPortrait, MenuPortrait, Vs, CommandChart, SecretModel };
inline constexpr size_t kRoles = 9;
const char* RoleName(Role role);        // "a" ... "d", "select_portrait", "menu_portrait", "vs", "command_chart", "secret_model"
bool MenuRole(Role role);               // [files.menu] rather than [files]

// "x20".
std::string CanonicalCode(uint32_t id);
// The archive path a role names for fighter code `code` (costume 0, n = 1): "chara/x20_1p_a.pac",
// "buff/char/char_sel_x20.pac", "buff/char/x20/sp_x20.pac", "battle/vs/eng_x20_1p.pac", "battle/pause/cmd_x20.pac_eng",
// "esoteric/x20_1p.pac" (secret_model takes the secret name, see SecretName).
std::string RoleFile(const std::string& code, Role role);
// The variant-0 Secret Attack name of vanilla fighter `id` without "esoteric/": the code, "snjm" for Sanji
// (main.dol 0x80348020, tables: vanilla; checked by opga_chara_tests).
std::string SecretName(uint32_t id, const std::string& code);

struct FileSpec {
    enum class Kind : uint8_t { None, Whole, Derived };
    Kind kind = Kind::None;
    std::string written;
    std::filesystem::path host;       // Whole: the pack in the mod
    std::string from;                 // Derived: as written
    std::string fromArchive;          // Derived from vanilla: "chara/luf_1p_a.pac"
    std::filesystem::path fromHost;   // Derived from a mod file
    std::string edits;
    std::filesystem::path editsHost;
    int line = 0;
};

struct Content {
    std::string stringId;             // "chara-files:red"
    std::string mod;
    uint32_t id = 0;
    int64_t base = -1;
    std::string baseStringId;         // "vanilla:luf"; empty: none (the template)
    std::string baseCode;             // the code whose files the aliases name: the base's, or the template's "luf"
    std::string shown;
    std::filesystem::path folder;
    std::string name;                 // a text id as written
    std::string code;                 // the authoring code as written (report only)
    std::array<FileSpec, kRoles> roles;
    // [files.menu] face / name (phase 6 step 7, mods/chara_pages.h): PNG pictures of the character select's runtime pages.
    std::filesystem::path facePicture, namePicture;
    std::vector<std::string> later;   // phase 7 roles the content names ("new_skill", ...)
    std::map<std::string, int64_t> stats;  // "level", "hp", ... "exp"
    int statsLine = 0;
    bool supportsSet = false;
    std::vector<uint32_t> supports;   // support ids
    std::vector<std::string> supportNames;
    std::optional<uint32_t> unlockDefault;  // 0 open, 2 locked, 3 hidden
    std::string unlockWritten;
    // [files] stage_flag (P194, mods/chara_stage_flag.h): a PNG or a GX TPL in the mod, the fighter's pirate flag on
    // stage 0x12 (stage texture group 9 slot 6 / 7); empty: the base's flag.
    std::filesystem::path stageFlag;
    std::string stageFlagWritten;
    int stageFlagLine = 0;
};

// Parses the keys of `text` (the character.toml of an added fighter; registry::Build has taken the entry).
Content ParseContent(std::string_view text, const registry::Entry& entry, const registry::Set& set,
                     const std::filesystem::path& modFolder, std::vector<ReportLine>& report);

// The character.start_stats / start_exp patch rows of `content`'s [stats] (the text of a *.patch.toml), or "".
std::string PatchText(const Content& content);

struct FileState {
    bool set = false;                 // the content gives the role
    std::string path;                 // the canonical archive path
    std::string source;               // "`red_b.pac`", "`vanilla:luf` + `red.pack.toml`"
    std::string state;                // "planned", "composed (<n> bytes)", "not composed: ...; the base's bytes"
};
struct Fighter {
    Content content;
    std::array<FileState, kRoles> files;
    uint32_t aliases = 0;             // base files served under canonical names (after the composition)
    bool codeWritten = false;         // the canonical code is in the rows (false: the base's, oga2.apf not composed)
    bool confirmed = false;           // ConfirmFiles ran (DVDInit)
    std::vector<std::string> templateRows;  // the rows a fighter without a base took from vanilla:luf
};

struct Plan {
    std::vector<Fighter> fighters;    // the added fighters of the live registry, in registry order
    const Fighter* Find(uint32_t id) const;
    Fighter* FindMutable(uint32_t id);
};

Plan BuildPlan(const registry::Set& set, const std::vector<std::pair<std::string, std::filesystem::path>>& modFolders,
               std::vector<ReportLine>& report);

// The character entries without a base get the template's id as the fill source (FillCopies copies vanilla:luf's
// rows); WriteRows then clears the rows a template does not give.
void FillEntries(std::vector<tables::ExtendedEntry>& entries, const registry::Set& set);

// The rows each fighter writes after FillCopies: the canonical code into character.code / code_copy; for a fighter
// without a base character.attributes 0 0 and character.special_hooks 0 0 0 (and its own_supports record cleared);
// `supports` into its character.own_supports record; with secret_model the secret name pointers. `allocate(size, what)`
// gives a guest address for a string (mod RAM). Returns the log lines; problems are report errors.
std::vector<std::string> WriteRows(Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                   const std::function<uint32_t(uint32_t, const std::string&)>& allocate,
                                   std::vector<ReportLine>& report);

// What the composed oga2.apf adds for each mod: the role files (ApfStageFile) and the alias rules of the base's files.
struct ModFiles {
    std::vector<ApfStageFile> files;
    std::vector<ApfAliasRule> aliases;
};
std::vector<std::pair<std::string, ModFiles>> ArchiveFiles(const Plan& plan);

// After the composition (DVDInit): the file states; a fighter none of whose files was served (oga2.apf not composed)
// gets its base's code back in character.code / code_copy. Returns the log lines.
std::vector<std::string> ConfirmFiles(Plan& plan, const std::set<std::string>& composed,
                                      const std::vector<ApfStageResult>& results, const tables::Layout* layout,
                                      tables::GuestMemory* memory, std::vector<ReportLine>& report);

std::vector<CharacterRow> Rows(const Plan& plan);

// The extended record's default state of `id` from [unlock] default; nullopt: the registry's rule.
std::optional<uint32_t> DefaultState(uint32_t id);

// Per-character stage textures (P190). StageUnpac::UnpackStageTextures 8012ACCC (the handler of stage pack entries of
// type 0x23) loads a per-character chunk (entry key 2 = 1; only stage/sfx_a_0.pac has them: stg_sfx<code>.tpl, 24,
// the pirate flags) into stage texture group 9 slot 6 + player when strstr(chunk name, GetCharaCode(player's id)) finds
// the code (8012AD58-8012AD6C). No chunk names a canonical code, so slot 6 / 7 of an extended fighter stayed a zeroed
// TexMan record, StageObjSfx::InitFlags 80110B7C put it on sfx_flag1pShape / sfx_flag2pShape, and LMDisp::LoadTexture
// 802D1A98 read a texture header at guest address 0. For the length of one call of that handler, every fighter whose
// character.code row holds its canonical code holds its base's code (the template's for a fighter without a base): the
// flag is the base's. The destructor writes the canonical codes back. P192 holds the same swap for the length of the three
// name matchers of a Secret Attack scene (EsotericScnplay 8014F5E0 / 8014DA34 / 8014E340, mods/chara_esoteric.h).
class StageCodeSwap {
public:
    StageCodeSwap(const Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory);
    ~StageCodeSwap();
    StageCodeSwap(const StageCodeSwap&) = delete;
    StageCodeSwap& operator=(const StageCodeSwap&) = delete;
    // The rows that hold a base's code now: (id, code).
    const std::vector<std::pair<uint32_t, std::string>>& Swapped() const { return swapped_; }

private:
    tables::GuestMemory& memory_;
    std::vector<std::pair<uint32_t, std::array<uint8_t, 4>>> saved_;  // (row address, canonical bytes)
    std::vector<std::pair<uint32_t, std::string>> swapped_;
};

Plan& Live();

}  // namespace mods::characters
