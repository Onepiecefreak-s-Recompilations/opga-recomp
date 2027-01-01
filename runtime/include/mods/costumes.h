#pragma once

// The costume registry (mod system phase 6 step 3, docs/mod-system-phase6.md I5 and step 3; design 12.2.8). A costume is
// its own content, like a fighter or a stage: any mod may add costumes to any fighter of the character registry,
// vanilla or extended. This module plans them (pure C++ on files and the live registries); the hook points
// costume.list, costume.owned, costume.label and the action costume.unlock are runtime/src/mods/points/costume.h, the
// script API opga.costume runtime/src/mods/script_costume.cpp. Step 4 gives the costumes their rows and files in battle
// (WriteBattleRows, CostumeArchiveFiles below; the wraps of the row readers are mods/costume_battle.h); the pickers come
// with step 5.
//
// Vanilla costumes: runtime/src/mods/registries/costume.toml ([counts]: byte 0 of the attribute rows 0x802EF460, tables: vanilla
// (GetCostumeCount 800737B8): 5 for luf zor nam uso snj cho nic, 2 for the others), "vanilla:<code>/<index>".
//
// Content: content/costumes/<name>.toml, or content/characters/<name>/costumes/<name>.toml (the fighter defaults to
// that folder's "<mod>:<name>"):
// (a <name>.pack.toml beside them is the pack entry edits of a derived file role, not a costume)
//
//   [costume]
//   id = "sun-vest"                    # optional: the file's stem; the string id is "<mod>:<id>"
//   character = "vanilla:luf"          # the fighter: "vanilla:<code>", "<mod>:<name>", or a bare name of this mod
//   base = "vanilla:luf/0"             # optional: a vanilla costume whose model, part record, head offset, pictures
//                                      #   and logic are this costume's defaults (steps 4-5 read them); default: costume
//                                      #   0 of the fighter (of its base for an extended fighter; none without a base)
//   save_fallback = "vanilla:luf/0"    # optional: a vanilla costume of the fighter (of its base for an extended
//                                      #   fighter) that vanilla data gets in place of this one; default: the base when
//                                      #   it qualifies, else costume 0 of that fighter; none for a base-less fighter
//   label = "@lang:costume.sun_vest"   # optional: "@lang:<key>" or a text (a picture: files.label_picture)
//   order = "after:vanilla:luf/4"      # optional: "first", "last" (default), "after:<costume>", "before:<costume>"
//   [files]                            # by role, paths in the mod (checked here, served by step 4): pack_a pack_b
//   pack_a = "chara/sunvest_a.pac"     #   pack_d select_picture vs_picture secret_model arena_portrait costume_art
//                                      #   label_picture (a PNG: the character select's list label, phase 6 P198);
//   pack_b = { from = "vanilla:luf/0", edits = "vest.pack.toml" }   # or a derived pack (step 4)
//   [model]                            # optional: the part record and head offset (step 4)
//   default_hide = 0x18                # default_hide / hide / show: u32 masks; parts: at most 32 node names
//   head_offset_y = 0.0
//   [unlock]
//   condition = "owned"                # "owned" (default) or "locked"; any other condition is phase 7's (kept
//                                      #   locked, a warning)
//
// or, to change a vanilla costume: [costume] edit = "vanilla:luf/1" with label, [model] and [files] only.
//
// Indexes (I5). A vanilla costume keeps its index. The list of a fighter is its costumes in order: the vanilla ones
// 0 .. count - 1, then each mod costume at its `order` anchor, in load order (content is one tier). After the order is
// fixed each added costume of a vanilla fighter takes the next index from 5 up, in list order, so its model number
// (index + 1) is 6 .. 255; an extended fighter's costumes fill its slots 0-4 first, in list order (its attribute count
// byte, the character.attributes row, becomes the number of slots filled), then take 5 up. An extended fighter without
// costumes of its own has its base's slots ("<fighter>/<index>", the base's count); one without a base and without
// costumes has none (a warning; step 2 refuses such a fighter). An index past 254 (model number past 255) is refused.
// Indexes and model numbers are never stored on the card (principle 6): owned state is kept by string id.
//
// Owned (costume.owned's default). A costume in a slot (index 0-4) is a bit of the fighter's progress row byte +4
// (record +0xD0C + 0x34 x id, both records: KSRecordQuery::GetCostumeFlags 80193574); an extended fighter's row is its
// extended record row (mods/extended_record.h), which the mod save store keeps, so the card keeps vanilla values. An
// extended fighter with costumes of its own gets, as the default of that byte, the bits of the slots whose condition is
// "owned" (DefaultOwnedByte). A costume at index 5 up is a store field by string id (save_store::Store::CostumeOwned of
// its mod); without a stored value its condition decides. costume.unlock: SetCostumeOwned 80075B5C(c, index, 1) for a
// slot (OnUnlock kind 1 queues no notice), the store for the rest.
//
// Refusals (report errors of the costume's mod): an unknown fighter, a second costume with an id already taken (the
// later in load order), an edit of a costume that is no vanilla costume, a base or save_fallback that is no vanilla
// costume (or, for save_fallback, not one of the fighter or its base), an index past 254. A file role whose path is
// missing or leaves the mod is dropped (error); an unknown key or role is a warning. Two mods that change the same part
// (the model or the files) of one vanilla costume conflict: reported, the later in load order wins (design 12.2.8
// "Combination"); adding costumes to one fighter never conflicts.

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
#include <string>
#include <string_view>
#include <vector>

namespace mods::save_store {
class Store;
}

namespace mods::costumes {

inline constexpr uint32_t kSlots = 5;          // the five-slot rows (model numbers, part records, head offsets)
inline constexpr uint32_t kMaxIndex = 254;     // the model number index + 1 is a byte
inline constexpr uint32_t kVanillaFighters = 24;
inline constexpr uint32_t kMaxParts = 32;
inline constexpr const char* kFolder = "costumes";

// registries/costume.toml: the vanilla count of each character id 0-0x17.
struct VanillaTable {
    std::array<uint8_t, kVanillaFighters> counts{};
    std::vector<std::string> problems;  // a missing or malformed file, a code that is no character
};
VanillaTable LoadVanilla(const std::vector<tables::EmbeddedFile>& files, const registry::Registry& characters);

enum class Condition : uint8_t { Owned, Locked, Later };
const char* ConditionName(Condition condition);  // "owned", "locked", "later"

// A file role of [files]: a file in the mod, or (step 4, the pack roles and vs_picture / secret_model) a derived pack
// `{ from = "vanilla:luf/0" | "<path in the mod>", edits = "<file>.pack.toml" }` (phase 2 pack entry edits; `from`
// defaults to the costume's base, `edits` may be left out for a plain copy).
struct FileRole {
    std::string role;              // "pack_a"
    std::string written;           // as written ("chara/sunvest_a.pac", "vanilla:luf/0 + sunvest.pack.toml")
    std::filesystem::path host;    // the file in the mod; empty: derived
    std::string from;              // derived: a vanilla costume ("vanilla:luf/0"), or "" (the base, or fromHost)
    std::filesystem::path fromHost;   // derived from a file in the mod
    std::filesystem::path edits;   // derived: the edits file; empty: a plain copy
    int line = 0;
    bool Derived() const { return host.empty(); }
};
inline constexpr const char* kRoles[] = {"pack_a", "pack_b", "pack_d", "select_picture", "vs_picture",
                                         "secret_model", "arena_portrait", "costume_art", "label_picture"};

// [model].
struct Model {
    std::optional<uint32_t> defaultHide, hide, show;
    std::optional<std::vector<std::string>> parts;
    std::optional<float> headOffsetY;
    bool Set() const { return defaultHide || hide || show || parts || headOffsetY; }
    std::string Describe() const;  // "default_hide 0x18, head_offset_y 0.5", or ""
};

// One costume file as read.
struct Declaration {
    std::string mod;
    std::string name;              // an added costume's id within its mod ("sun-vest")
    std::string edit;              // an edit's target ("vanilla:luf/1"); empty: an added costume
    std::string character;         // as written (a bare name is of `mod`); empty for an edit
    std::string base, saveFallback, label, order;
    int characterLine = 0, baseLine = 0, fallbackLine = 0, orderLine = 0;
    Condition condition = Condition::Owned;
    std::string conditionText = "owned";
    bool labelSet = false;
    std::vector<FileRole> files;
    Model model;
    std::string file;              // shown: "content/costumes/sun-vest.toml"
    int line = 0;
};

// Every costume file of one mod, content/costumes first, then each content/characters/<name>/costumes in folder
// order, each in file-name order. Shape problems are report lines of `mod`.
std::vector<Declaration> CollectContent(const std::filesystem::path& modFolder, const std::string& mod,
                                        std::vector<ReportLine>& report);
// `defaultCharacter`: "<mod>:<folder>" for a file under content/characters/<folder>/costumes, else "".
Declaration ParseDeclaration(std::string_view text, const std::string& shown, const std::string& mod,
                             const std::filesystem::path& folder, const std::filesystem::path& modFolder,
                             const std::string& defaultName, const std::string& defaultCharacter,
                             std::vector<ReportLine>& report, bool* ok);

struct Costume {
    std::string stringId;          // "vanilla:luf/1", "costume-add:sun-vest", "chara-base:luf/0" (a base's slot)
    std::string mod;               // "vanilla", or the mod that added it (the fighter's mod for a base's slot)
    uint32_t fighter = 0;          // the character id
    std::string fighterId;         // "vanilla:luf"
    uint32_t index = 0;
    bool vanilla = false;          // a vanilla costume of a vanilla fighter
    bool implicit = false;         // an extended fighter's slot of its base (no content file)
    std::string base;              // a vanilla costume; "" none
    std::string saveFallback;      // a vanilla costume; "" none
    std::string label;             // as written; "" the default
    Condition condition = Condition::Owned;
    std::string conditionText = "owned";
    std::string order;             // as written
    std::vector<FileRole> files;
    Model model;
    std::vector<std::string> editedBy;  // a vanilla costume: the mods whose edits changed it, in load order
    std::string file;              // the content file; "registries/costume.toml" for vanilla and base's slots
    int line = 0;

    uint32_t ModelNumber() const { return index + 1; }
    bool Slot() const { return index < kSlots; }
};

struct Fighter {
    uint32_t id = 0;
    std::string stringId;          // "vanilla:luf", "chara-base:luf"
    bool extended = false;
    int64_t base = -1;             // the vanilla base's id
    uint32_t vanillaCount = 0;     // a vanilla fighter's count; the base's for an extended one (0 without a base)
    uint32_t slots = 0;            // the slots its list fills (the attribute count byte)
    bool own = false;              // an extended fighter with costumes of its own
    std::vector<size_t> list;      // indexes into Plan::costumes, in list order
};

struct Plan {
    std::vector<Costume> costumes;  // by fighter in registry order, each fighter's costumes in list order
    std::vector<Fighter> fighters;  // every character entry, registry order
    std::vector<std::string> conflicts;  // "vanilla:luf/1 model: a, then b (b wins)"

    const Costume* Find(std::string_view stringId) const;
    const Costume* FindIndex(uint32_t fighter, uint32_t index) const;
    const Fighter* FighterOf(uint32_t id) const;
    const Fighter* FighterOf(std::string_view stringId) const;
    std::vector<const Costume*> List(uint32_t fighter) const;
    // The slot count of an extended fighter with costumes of its own (the character.attributes byte); nullopt: the
    // row stays as FillCopies wrote it (a vanilla fighter, or an extended one with its base's slots).
    std::optional<uint8_t> SlotCount(uint32_t fighter) const;
    // The default of the owned byte (progress row +4) of an extended fighter with costumes of its own: bit k for each
    // slot k whose condition is "owned"; nullopt otherwise.
    std::optional<uint8_t> DefaultOwnedByte(uint32_t fighter) const;
    size_t Added() const;          // costumes of content files (not vanilla, not a base's slot)
};

// The costumes of every character entry of `set`, then the declarations in load order (adds, then edits).
Plan Build(const registry::Set& set, const VanillaTable& vanilla, const std::vector<Declaration>& declarations,
           std::vector<ReportLine>& report);

// A vanilla costume string id "vanilla:<code>/<index>" -> (id, index) within the vanilla counts; nullopt otherwise.
std::optional<std::pair<uint32_t, uint32_t>> ParseVanillaCostume(std::string_view text, const registry::Registry& characters,
                                                                 const VanillaTable& vanilla);

// ---- owned, label, unlock (the defaults of the hook points) ----

// What the defaults read and write besides the plan: the game's record (through the guest, mods/points/costume.cpp)
// and the mod save store. An unset function answers nothing.
struct Backend {
    // The owned bits 0-4 of a fighter's progress row, both records ORed (GetCostumeFlags 80193574); nullopt: unknown
    // (no game running).
    std::function<std::optional<uint8_t>(uint32_t fighter)> recordBits;
    // SetCostumeOwned 80075B5C(fighter, index, 1); its answer: whether the bit was set before; nullopt: not run.
    std::function<std::optional<bool>(uint32_t fighter, uint32_t index)> setRecordOwned;
    save_store::Store* store = nullptr;
};

// costume.owned's default: the record bit for a slot (false when the record is unknown), else the store, else the
// condition.
bool DefaultOwned(const Costume& costume, const Backend& backend);
// costume.label's default: `label` as written; else "vanilla:<index>" (the picture eng_str.tpl <index>, "1P"-"5P") for
// a slot; else "<n>P" (n the model number).
std::string DefaultLabel(const Costume& costume);

struct UnlockResult {
    bool done = false;             // the costume is owned now
    bool newly = false;            // it was not owned before
    std::string where;             // "SetCostumeOwned(0x0, 1)", "store of costume-add"
    std::string why;               // !done: why
};
UnlockResult Unlock(const Costume& costume, const Backend& backend);

// ---- the report and the tables ----

// The report's "Costumes" rows: every costume of a mod (added, or an extended fighter's base slots) and every edited
// vanilla costume; `providers(stringId)` names the providers keyed by a costume ("costume.label (mod)").
std::vector<CostumeRow> Rows(const Plan& plan, const std::function<std::string(const std::string&)>& providers = {});

// The attribute count byte of each extended fighter with costumes of its own into the character.attributes copy of
// `layout` (after FillCopies). Returns the log lines; problems as report errors.
std::vector<std::string> WriteRows(const Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                   std::vector<ReportLine>& report);

// ---- step 4: the five-slot rows and the costume files in battle (docs/mod-system-phase6.md step 4) ----
//
// Three per-fighter tables hold five slots: the model numbers (character.model_number, 5 bytes,
// main.dol 0x80300DF0, tables: vanilla), the part records (character.part_visibility, 5 x 0x90,
// 0x802E97F4, tables: vanilla; picked by model number - 1) and the head offsets (character.head_offset_y, 5 floats,
// 0x803025F8, tables: vanilla). A part record:
// +0 the show mask SetupFighter passes to SetShapeVisibility, +4 the default hide mask (SetupFighter's hide mask and
// ApplyDefaultPartVisibility's), +8 the hide mask and +0xC the show mask of ResetModelState / ApplyPartVisibility,
// +0x10 up to 32 pointers to node names (0-terminated). The content's [model] keys: default_hide -> +4, hide -> +8,
// show -> +0xC, parts -> +0x10 (strings in mod RAM), head_offset_y -> the head offset.
//
// WriteBattleRows (FillTableCopies, after WriteRows) gives each costume the rows it reads:
//   - an extended fighter's own slot k: the fighter's relocated rows, model number k + 1 (so its files are
//     chara/x20_<k+1>p_<lod>.pac), the base costume's part record and head offset with the [model] keys;
//   - a costume past the slots (index 5 up, model number index + 1): a part record in mod RAM (the base's with the
//     [model] keys) and a head offset, answered by the wraps of mods/costume_battle.h;
//   - an edited vanilla costume with [model]: its own relocated rows.
// The base costume is `base` (a vanilla costume); a base-less fighter's costumes start from its own slot (the template's
// row, or slot 0 past the slots). The logic variant is the model variant of the base (costume.logic's default), which
// the motion-script branch 0x21 sees (fighter.costume_branch).
inline constexpr uint32_t kRecordSize = 0x90;
inline constexpr uint32_t kRecordNames = 0x10;

struct BattleCostume {
    std::string stringId;
    std::string mod;
    uint32_t fighter = 0;
    uint32_t index = 0;
    uint32_t modelNumber = 0;      // the model number the game forms file names with (index + 1)
    uint32_t record = 0;           // the guest address of its part record (mod RAM past the slots, else the relocated row)
    float headOffsetY = 0.0f;      // what GetCharaHeadOffsetY reads for it (negative: the fighter's slot 0)
    uint32_t logicVariant = 0;     // the model variant of its base (the branch 0x21 default)
    bool extendedIndex = false;    // index 5 up: the wraps answer for it
    std::string from;              // the costume whose rows were the defaults ("vanilla:luf/0")
};

struct BattleRows {
    std::vector<BattleCostume> costumes;   // every costume whose rows the runtime wrote
    const BattleCostume* Find(uint32_t fighter, uint32_t index) const;
    bool AnyExtendedIndex() const;
};

// Writes the rows above into the relocated copies of `layout` and records in memory `allocate(size, what)` gives (mod
// RAM). Returns the log lines; problems are report errors of the costume's mod.
std::vector<std::string> WriteBattleRows(const Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                         const std::function<uint32_t(uint32_t, const std::string&)>& allocate,
                                         BattleRows& out, std::vector<ReportLine>& report);

// The readers' answers for the wraps (mods/costume_battle.h) and the tests.
// GetModelVariant 80098678(fighter, costume): a costume past the slots with rows: its model number - 1; nullopt: the
// base body (a slot, or a costume the plan has no rows for).
std::optional<uint32_t> ModelVariant(const BattleRows& rows, uint32_t fighter, uint32_t costume);
// GetCharaHeadOffsetY 800AD3F0(fighter, index): a costume past the slots: its head offset; nullopt: the base body
// (for a negative offset too, which the adapter runs with index 0, as the game does).
std::optional<float> HeadOffset(const BattleRows& rows, uint32_t fighter, uint32_t index);
// The part record the readers use for (fighter, costume): the costume's record past the slots, else the relocated row
// picked by the model number; 0 when the layout has no copy.
uint32_t PartRecord(const BattleRows& rows, const tables::Layout& layout, const tables::GuestMemory& memory, uint32_t fighter,
                    uint32_t costume);
// The model variant of a costume as the rows give it (a slot: its relocated model number - 1; past the slots: index).
uint32_t VariantOf(const Costume& costume, const tables::Layout& layout, const tables::GuestMemory& memory);

// The costume files served under the costume's model number in the composed oga2.apf (mods/archive_compose.h), by
// the mod whose layer adds them: each given role as a file, and the base costume's other files (the _w / s / _e sets,
// the pack d, the pack b where it follows the costume, the versus picture, a vanilla fighter's Secret Attack models)
// as alias rules. A rule of an extended fighter's slot is put in the fighter's mod, before that fighter's own rules,
// so it wins the name (chara/x20_<k+1>p_<lod>.pac) over the base's file of the same slot.
struct ArchiveFiles {
    std::vector<ApfStageFile> files;
    std::vector<ApfAliasRule> aliases;
};
std::vector<std::pair<std::string, ArchiveFiles>> CostumeArchiveFiles(const Plan& plan, const registry::Set& set);
// "x20" for an extended id (mods/chara_content.h CanonicalCode), the vanilla code for 0-0x17.
std::string FighterCode(const registry::Set& set, uint32_t fighter);
// The archive path of a costume file role (pack_a / pack_b / pack_d / vs_picture / secret_model) of fighter `code`
// with model number n: "chara/luf_7p_a.pac", "battle/vs/eng_luf_7p.pac", "esoteric/luf_7p.pac"; "" for the roles of
// step 5 and phase 8 (select_picture, label_picture, arena_portrait, costume_art).
std::string RoleArchivePath(const std::string& role, const std::string& code, uint32_t n);

BattleRows& LiveBattle();

// The live plan (mods::Boot builds it after the registries; the points, the script API and the report read it).
Plan& Live();

}  // namespace mods::costumes
