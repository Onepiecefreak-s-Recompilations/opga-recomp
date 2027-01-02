#pragma once

// Content registries, namespaced string ids, extended ids and the installation id map (mod system phase 4 step 3,
// docs/mod-system-phase4.md G10 / G11; design 8.1, 8.2). Pure C++ on strings and files; mods::Boot builds the live set
// (mods/boot.h) before the game starts, and FillTableCopies gives the extended entries their rows (mods/tables_layout.h).
//
// Registries and their vanilla entries: runtime/src/mods/registries/<kind>.toml, embedded like the table schemas
// (runtime/cmake/EmbeddedRegistries.cmake), each checked against main.dol by opga_registry_tests:
//   character     24, the codes of character.code, main.dol 802EF490 ("vanilla:luf" = 0 ... "vanilla:zef" = 0x17)
//   stage         42, the codes of stage.code, main.dol 802EF790 ("vanilla:fsm_a" = 0 ... "vanilla:db7" = 0x29)
//   support       54, the codes of support.entry, main.dol 802EF508 ("vanilla:kjg" = 0 ... "vanilla:zmc" = 0x35)
//   special_game  8, the games of the special-game screen ("vanilla:duck_race" = 0 ... "vanilla:snow_shovel" = 7)
//   belonging     124, numeric names ("vanilla:0" ... "vanilla:123"; belonging.records, main.dol 80315174;
//                 record 124 is the end mark)
//   enemy_group   99, numeric names ("vanilla:0" ... "vanilla:98"; enemy_group.rows, main.dol 8032AB08)
//   status        18 (phase 9 step 2): the 16 status slots 0-0x12 of CharaStatus ("vanilla:burning" = 0 ...
//                 "vanilla:carried" = 0x12; 8, 0xA, 0xB are no entries) and the read-only states "vanilla:dizzy" 0x1E
//                 and "vanilla:invincible" 0x1F, which have no slot
//   item_effect   10, the item-effect slots 0-9 ("vanilla:sword" = 0 ... "vanilla:free_support" = 9)
//   item          23, the battle item types of categories 2-5 ("vanilla:barrel" = 0x1000 ... "vanilla:capsule" = 0x102A)
//   hazard        10, the objects items create ("vanilla:blast" = 0x1100 ... "vanilla:hazard_1109" = 0x1109)
// A vanilla entry keeps its game id, is visible, is its own save fallback, and has the flags tables.toml's quirks give
// its id (tables::LinkedFlags, design 8.1 "Quirk flags are registry fields"). The four phase 9 registries are sparse
// (`sparse = true`: their ids are not 0 .. n - 1) and their entries are inline tables whose other keys are the entry's
// vanilla values (Entry::values: hit_type, duration, category ...), checked against main.dol by opga_registry_tests.
//
// Mod content (G10). Mods add to character, stage and support and edit the flags of any entry of them:
//   content/characters/<name>/character.toml   [character] id (default <name>), base, save_fallback, visible; [flags]
//   content/characters/<name>.toml             [character] edit = "vanilla:<code>" (or "<mod>:<name>"); [flags]
//   (the same with stages/ + [stage] and supports/ + [support])
// The entry's string id is "<mod>:<name>", name [a-z0-9][a-z0-9_-]* (at most 48). `base` names a vanilla entry of the
// same registry: its rows and flags are the entry's defaults (design 8.3 "A base is only default data"). `save_fallback`
// names a vanilla entry the memory card gets instead (design 13); absent, a record field gets its empty value. An added
// entry is hidden (visible = false) until its system's phase: visible = true is noted and overridden (a stage's is honoured
// since phase 5 step 9: mods/stage_pages.h shows it on the stage select's runtime pages, a character's since phase 6
// step 7: mods/chara_pages.h shows it on the character select's runtime pages). Any other key is a
// warning naming the phase that reads it (stages: 5; characters and supports: 6). [flags] sets fields of tables.toml's
// quirks: a boolean, or a number for a value field (duck_race_mount); an unknown field is a warning, and so is a mask
// field of a vanilla entry, which cannot be edited (G8: its test is 1 << id in the game's code). Edits merge in load
// order; a later mod's value wins, and the report lists each value with what it replaces.
//
// Phase 9 step 2 (docs/mod-system-phase9.md L1): statuses, item effects, items and hazards are content/statuses/*.toml,
// content/item_effects/*.toml, content/items/*.toml and content/hazards/*.toml, flat files for adds and edits alike,
// read by their own modules (mods/status_content.h, mods/item_content.h: KindInfo::ownContent), which hand the
// registry plain declarations: an add (visible), or an edit that may hide a vanilla entry (`hidden = true`, visible =
// false). Their ids: status 0x20-0xFF, item_effect 0x10-0x3F, item and hazard one shared block 0x1300-0x1FFF
// (SharesIds: an id is free only when neither registry nor the map holds it). The registries do not size their bound and
// end words: step 6 widens `item` and `hit_type` through count spaces (CountSpace below), and FillCopies gives them no
// rows (ExtendedEntries; mods/item_types.h writes the appended type records and hit-type rows itself).
//
// Extended ids (design 8.2, G11): character 0x20-0x3F then 0x60-0x7F, stage and support 0x40-0x7F. They are fixed at
// boot, before the tables are filled, by the installation id map USA/ModSaves/ids.toml under the user data folder:
//
//   [format]
//   version = 1
//   [character]
//   "registry-probe:probe" = 0x20
//
// A string id the map holds keeps its id. A new one takes the lowest id of its range that no entry of the map holds, in
// load order, and is written to the map. An id stays in the map for good: a removed mod's (or entry's) ids are reserved,
// listed in the report, and never handed out again, so re-adding the mod gives its entries their ids back. A registry
// whose range is used up refuses the entry with an error (deleting a reserved line of ids.toml frees its id). A map that
// does not parse, or holds an id outside its range or twice, is refused with a report error: it is kept as ids.toml.bad
// and a new map is made. --mods-check plans the ids the same way and writes nothing.

#include "mods/report.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mods::registry {

enum class Kind : uint8_t { Character, Stage, Support, SpecialGame, Belonging, EnemyGroup, Status, ItemEffect, Item, Hazard };
inline constexpr size_t kKindCount = 10;
// Phase 9 step 2: item and hazard ids are one block (docs/mod-system-phase9.md L1).
bool SharesIds(Kind a, Kind b);
const char* KindName(Kind kind);                          // "character", "special_game"
std::optional<Kind> KindFromName(std::string_view name);

inline constexpr const char* kContentFolder = "content";
inline constexpr const char* kModSavesFolder = "USA/ModSaves";
inline constexpr const char* kIdMapFileName = "ids.toml";
inline constexpr uint32_t kIdMapFormat = 1;
inline constexpr size_t kMaxNameLength = 48;

// What mods may do with a kind (G10).
struct KindInfo {
    Kind kind;
    const char* name;      // "character"
    const char* folder;    // content/<folder>: "characters"; nullptr: no mod content in phase 4
    const char* phase;     // the phase that reads an added entry's other fields: "phase 6"
    // Phase 9 step 2: content/<folder>/*.toml is read by the kind's own module (status_content, item_content), which
    // gives Build its declarations; CollectContent skips the folder.
    bool ownContent = false;
};
const KindInfo& Info(Kind kind);

// An inclusive id range.
struct Range {
    uint32_t first = 0;
    uint32_t last = 0;
};

struct Entry {
    std::string stringId;      // "vanilla:luf", "registry-probe:probe"
    std::string mod;           // "vanilla" or the mod's id
    std::string name;          // "luf", "probe"
    uint32_t id = 0;
    int64_t base = -1;         // the vanilla id of `base`; -1: none
    int64_t saveFallback = -1; // the vanilla id the memory card gets; -1: the field's empty value
    bool visible = true;
    std::map<std::string, uint32_t> flags;  // field -> value; a field the entry does not set is 0
    // Phase 9 step 2: a sparse registry's vanilla values (the inline table's keys besides id; booleans are 0 / 1).
    std::map<std::string, int64_t> values;
    std::string file;          // "content/characters/probe/character.toml"; the registry file for vanilla entries
    int line = 0;

    bool Vanilla() const { return mod == "vanilla"; }
    uint32_t Flag(std::string_view field) const;
    std::optional<int64_t> Value(std::string_view key) const;
};

struct Registry {
    Kind kind = Kind::Character;
    std::string page;              // the vault page of the vanilla entries
    std::string source;            // where in main.dol they come from
    std::vector<Range> extended;   // the ids mods may take; empty: none
    std::vector<Entry> entries;    // vanilla entries by id, then the added ones in load order

    const Entry* Find(std::string_view stringId) const;
    const Entry* FindId(uint32_t id) const;
    Entry* FindMutable(std::string_view stringId);
    uint32_t VanillaCount() const;
    uint32_t AddedCount() const { return static_cast<uint32_t>(entries.size()) - VanillaCount(); }
    // The highest id + 1 (design: Size(key)); every entry, hidden ones included.
    uint32_t Size() const;
    // Every entry (hidden ones included: a searched table holds a record for each).
    uint32_t Count() const { return static_cast<uint32_t>(entries.size()); }
    bool InExtendedRange(uint32_t id) const;
    uint32_t ExtendedCapacity() const;
};

// G7: the word a [[bound]] row's instruction compares with (step 4 writes it, WriteWords). ids / read: Size() + delta
// (the highest id + 1); entries / order and entries / read: the vanilla immediate + AddedCount() (each added entry, hidden
// ones too, gets a row or a searched record; the vanilla immediate already counts a terminator), except a row that walks
// an order table (walk = Fill::Order), which keeps the vanilla immediate: phase 4 appends no entry to an order table,
// its system's hook appends the visible ones (phases 5-9). A write or fixed body, and split rows, keep the vanilla
// immediate (a write row's word is flipped by its phase's side-block hook).
enum class Over : uint8_t { Ids, Entries, Split };
enum class Body : uint8_t { Order, Read, Write, Fixed };
uint32_t Limit(const Registry& registry, Over over, Body body, uint32_t vanilla, int32_t delta, int walk = -1);

// ---- the id map ----

struct MapEntry {
    Kind kind = Kind::Character;
    std::string stringId;
    uint32_t id = 0;
};

struct IdMap {
    std::vector<MapEntry> entries;  // by kind, then id
    std::optional<uint32_t> Find(Kind kind, std::string_view stringId) const;
    bool Holds(Kind kind, uint32_t id) const;
};

struct MapParse {
    IdMap map;
    std::vector<std::string> errors;  // "<file>:<line>: <text>"; any error refuses the whole map
    bool Ok() const { return errors.empty(); }
};
// `ranges(kind)` gives the ids the kind may hold (the registries' extended ranges).
MapParse ParseIdMap(std::string_view text, const std::string& shown,
                    const std::array<std::vector<Range>, kKindCount>& ranges);
std::string RenderIdMap(const IdMap& map);

// ---- mod content ----

struct Declaration {
    Kind kind = Kind::Character;
    std::string mod;
    std::string name;              // an added entry's name
    std::string edit;              // an edit's target string id ("vanilla:zor"); empty: an added entry
    std::string base;              // as written; empty: none
    std::string saveFallback;      // as written; empty: none
    std::optional<bool> visible;
    std::map<std::string, std::pair<uint32_t, bool>> flags;  // field -> (value, written as a boolean)
    std::map<std::string, int> flagLines;
    std::string file;              // shown path, "content/characters/probe/character.toml"
    int line = 0;
    // Phase 6 step 2 (mods/chara_content.h I1): a character's [files] roles a / b / c that are given, and the costume
    // files that name it (content/costumes/*.toml, content/characters/<name>/costumes/*.toml): a fighter without a base
    // needs all three and one costume.
    std::set<std::string> roles;
    uint32_t costumes = 0;
};

// One mod's content/characters, content/stages and content/supports, in kind then file-name order. Problems of a file's
// shape (TOML, a flat file without `edit`, a folder file with one, a bad name, keys of later phases) are report lines of
// `mod`; a file that cannot be read adds nothing.
std::vector<Declaration> CollectContent(const std::filesystem::path& modFolder, const std::string& mod,
                                        std::vector<ReportLine>& report);
Declaration ParseDeclaration(std::string_view text, const std::string& shown, const std::string& mod, Kind kind,
                             bool folderFile, const std::string& defaultName, std::vector<ReportLine>& report,
                             bool* ok);
bool IsValidName(std::string_view name);

// ---- the set ----

// An id of a mod entry and where it stands in this start.
struct IdState {
    Kind kind = Kind::Character;
    std::string stringId;
    uint32_t id = 0;
    std::string state;   // "assigned" (new in this start), "kept" (from the map), "reserved" (in the map, not loaded)
};

// A flag an edit or an added entry sets, with what it replaces (the report's rows).
struct FlagChange {
    Kind kind = Kind::Character;
    std::string stringId;
    std::string field;
    uint32_t value = 0;
    uint32_t was = 0;      // the vanilla value (the base's for an added entry), or the earlier mod's
    std::string mod;
    std::string over;      // "vanilla", "base", or the earlier mod's id
};

// What tables.toml's quirk flags say about one field of a registry.
struct Field {
    bool value = false;  // a value field (a set with a value other than 1: duck_race_mount)
    bool mask = false;   // named by a mask quirk: a vanilla entry's value cannot be edited (G8)
};

struct Set {
    std::array<Registry, kKindCount> registries;
    std::array<std::map<std::string, Field>, kKindCount> fields;  // the quirk fields of each registry
    IdMap map;
    std::vector<IdState> ids;            // every mod entry's id in the map or assigned now, by kind then id
    std::vector<FlagChange> flagChanges;
    bool flagsKnown = false;             // tables.toml's flag sets were linked (the fields are checked)

    const Registry& Of(Kind kind) const { return registries[static_cast<size_t>(kind)]; }
    // A flag value for the report: true / false, or 0x.. for a value field.
    std::string FlagText(Kind kind, const std::string& field, uint32_t value) const;
    Registry& Of(Kind kind) { return registries[static_cast<size_t>(kind)]; }
};

// Phase 6 step 11 (docs/mod-system-phase6.md I11, mods/chara_switches.h): character fields that no quirk row of
// tables.toml names, because the game tests them in a jump table the runtime's switches answer: support_class (a value
// field; Support::Init 80123AC4's table 0x8033FDA0: 1, 2 or 3, 0 for the rest) and pirate (PrjRoot::IsCharaInFlagSet
// 800736E0's table 0x8033BB8C). Build adds them to the known fields and the vanilla entries when it has tables.toml's
// flags (options.flags); an added fighter copies its base's values like any flag.
const tables::Flags& HookFieldFlags();

struct BuildOptions {
    const tables::Flags* flags = nullptr;      // tables::LinkedFlags(); nullptr: no quirk fields (not checked)
    std::optional<std::string> mapText;        // the id map file's text; nothing: no map yet
    std::string mapShown = std::string(kModSavesFolder) + "/" + kIdMapFileName;
};

struct BuildResult {
    Set set;
    std::vector<ReportLine> report;
    std::vector<std::string> log;      // "[mods] registry character 0x20 = registry-probe:probe (assigned)"
    bool mapRefused = false;           // the map did not parse or held a bad id: refused, a new one made
    bool mapChanged = false;           // ids were assigned (or the map was refused): the map needs writing
    std::string mapText;               // RenderIdMap of the new map
    size_t assigned = 0, kept = 0, reserved = 0, refused = 0;
};

// The vanilla registries from the embedded files (runtime/src/mods/registries), then the declarations in load order:
// adds (ids from the map, then new ones), then edits.
BuildResult Build(const std::vector<tables::EmbeddedFile>& files, const std::vector<Declaration>& declarations,
                  const BuildOptions& options);

// The embedded registry files (the generated embedded_registries.cpp).
std::vector<tables::EmbeddedFile> EmbeddedRegistryFiles();

// G8 mask_bits: 1 << id for an id below 0x20; for an extended id the OR of the mask rows at `at` whose field the entry
// sets (0 for an id no entry has).
uint32_t MaskBits(const Set& set, const tables::Flags* flags, Kind kind, uint32_t at, uint32_t id);

// ---- phase 4 step 4: the words and flag tables of the tables region (mods/tables_layout.h Words) ----

// One word or table entry WriteWords writes, when it differs from the vanilla value.
struct WordValue {
    uint32_t at = 0;        // the instruction
    std::string key;
    std::string what;       // "ids/read", "entries/order", "end of item.hit_types"
    uint32_t vanilla = 0;
    uint32_t value = 0;
};
struct WordsResult {
    size_t bounds = 0, ends = 0, flagTables = 0, splitTables = 0, maskTables = 0;
    std::vector<WordValue> widened;  // bound and end words that differ from the vanilla immediate
    size_t flagBytes = 0;            // flag bytes, split bytes and mask words that differ from the vanilla code's
    std::vector<std::string> problems;
};
// Phase 9 step 6 (docs/mod-system-phase9.md TQ1): a count space is the number of rows a system appends to the relocated
// tables of a key that no registry sizes (`item`: the type records of added items and hazards behind the 117 of
// item.type_records; `hit_type`: their hit-type rows behind the 225 of item.hit_types; mods/item_types.h). An entries
// row of such a key (order or read, not a write row, a step_bytes row or one that walks an order table) counts vanilla +
// added, and an end word of it vanilla rows + added; ids rows stay vanilla. A key without a space keeps its words.
struct CountSpace {
    std::string key;
    uint32_t added = 0;
};
using CountSpaces = std::vector<CountSpace>;

// The value of every bound and end word (no memory): a registry key's from Limit (Size() for an end word; an ids row
// whose immediate is not the vanilla entry count + delta covers fewer ids than the registry and stays vanilla), a key
// without a registry keeps the vanilla value (or its count space's, above), except a step_bytes row of a key with one
// copy (texman.slots: the copy's whole steps, 11).
WordsResult PlanWords(const tables::Words& words, const Set& set, const CountSpaces& spaces = {});
// Writes every word and table of `words` into guest memory (big-endian), from the live set: a registry field's byte of
// id = the entry's value of the field (0 for an id no entry has; without registries the vanilla sets of `flags`); a
// split byte = 1 for an id in an extended range of the split ([start, end), end -1 = the registry's Size()) or, with a
// range row, at or above hi; a mask word = 1 << id below 0x20, MaskBits for an entry's id, else the vanilla slw
// (1 << (id & 31), 0 when id & 0x20).
WordsResult WriteWords(const tables::Words& words, const Set& set, const tables::Flags* flags, tables::GuestMemory& memory,
                       const CountSpaces& spaces = {});

// The entries FillCopies gives rows (every added entry of character, stage and support).
std::vector<tables::ExtendedEntry> ExtendedEntries(const Set& set);

// ---- phase 4 step 7: table patches on registry ids (mods/tables.h "Ids") ----

// The registry ids a table patch names, from `set`: "vanilla:<code>" and "<mod>:<name>" of an entry give its id (an
// added entry's extended id, hidden or not); a name that is no entry is refused, saying whether its mod is off (and its id
// reserved in the id map) or has no such entry. A number that is a vanilla entry's id is taken with a warning that names
// the entry; any other number is refused (an extended id differs between installations). Namespaces that are no registry
// are not its (an answer that is not Known()). `modsOn`: the ids of the mods that are on.
class PatchIds : public tables::IdResolver {
public:
    PatchIds(const Set& set, std::vector<std::string> modsOn) : set_(set), modsOn_(std::move(modsOn)) {}
    tables::IdAnswer Name(std::string_view ns, const std::string& text, const std::string& mod) const override;
    tables::IdAnswer Number(std::string_view ns, int64_t number) const override;

private:
    const Set& set_;
    std::vector<std::string> modsOn_;
};

// The set of this start (mods::Boot), read by FillTableCopies and the Mods page.
const Set& Live();
void SetLive(Set set);

// Writes the map to `file` atomically (<file>.tmp, then a rename); a refused old map is first renamed to <file>.bad.
// False with `error` when it cannot.
bool WriteIdMap(const std::filesystem::path& file, const std::string& text, bool keepBad, std::string& error);

}  // namespace mods::registry
