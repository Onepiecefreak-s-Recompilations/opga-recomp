#pragma once

// The tables relocation of the mod system (phase 4 step 2; docs/mod-system-phase4.md G3-G6, G17; design 8.3).
//
// The translator rewrites every instruction of projects/opga/tables.toml that forms the address of a relocated table
// (its `sites` and `end_sites`) to point at a copy of the table in mod RAM, and writes the layout of those copies into
// generated/tables/tables_layout.cpp, which registers it here (LayoutRegistrar, at static initialisation). The copies
// lie in one region at the start of mod RAM (mods/mod_ram.h kTablesBase), which the registration reserves in the runtime
// arena before any other block. Without the generated file (translate --no-tables, the unit tests) nothing is
// registered and every table stays in place: Resolve and Address return the vanilla addresses.
//
// SystemBridge::Initialize fills the copies (mods::FillTableCopies, mods/boot.h) right after InitializeDataSections and
// before the mods' table patches, which write into the copies (RelocatedView); the vanilla tables stay as the DOL
// loaded them. Runtime code that reads a game table a site points at reads it through Address(name, row).
//
// Fill kinds (G3, tables.toml `fill`):
//   Id        rows 0..rows-1 the vanilla rows; rows from `rows` up to the key's first extended id (FirstExtendedId) the
//             bytes past the vanilla table (what a vanilla read past the table saw); rows from the first extended id up
//             a copy of row 0 (a pointer column stays valid; design 8.3 R5m). The registries of step 3 give extended
//             entries their rows.
//   Searched  the vanilla rows (their terminator row included), the rest zero; step 3 puts extended rows before the
//             moved terminator.
//   Order     the vanilla rows, the rest zero (extended entries are appended by their system's hook).
//   Zero      all zero (a table the game clears and fills itself, texman.slots).
// Bytes of the copy past capacity x stride (texman.slots' whole copy steps) are zero.

#include "mods/tables.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mods::tables {

enum class Fill : uint8_t { Id, Searched, Order, Zero };
const char* FillName(Fill fill);

// One relocated table (a row of the generated layout).
struct TableCopy {
    const char* name;           // "character.start_stats"
    const char* key;            // the registry or id space of its rows
    uint32_t address;           // the vanilla table's row 0
    uint32_t stride;
    uint32_t rows;              // vanilla rows
    uint32_t capacity;          // rows of the copy
    uint32_t copy;              // the copy's row 0 (cached mod RAM)
    uint32_t size;              // bytes of the copy (>= capacity * stride)
    Fill fill;
    bool writable;              // the game writes the table
    const uint32_t* dataRefs;   // DOL data words that point into the table (rewritten to the copy by FillCopies)
    uint32_t dataRefCount;

    uint32_t VanillaBytes() const { return rows * stride; }
    bool Holds(uint32_t vanilla) const { return vanilla - address < VanillaBytes(); }
    uint32_t Relocate(uint32_t vanilla) const { return copy + (vanilla - address); }
};

struct Layout {
    uint32_t format;            // 1
    uint32_t base;              // the region's base (mods/mod_ram.h kTablesBase)
    uint32_t size;              // the region's size
    const TableCopy* tables;
    uint32_t count;
    uint32_t sites;             // the instructions the translator rewrote
    bool guard;                 // a --table-guard translation (build/guard)
    const char* digest;         // sha256 of tables.toml
};

// Registers the generated layout (one per product): reserves its region in the runtime arena and arms the guard.
struct LayoutRegistrar {
    explicit LayoutRegistrar(const Layout* layout);
};

// The vanilla set of a registry field that tables.toml's quirks name (phase 4 step 3; design 8.1 "Quirk flags are
// registry fields", docs/mod-system-phase4.md G8): the ids whose vanilla code takes the flag's exit and the value the
// field holds for them (1 for a boolean flag, the number of a value flag such as duck_race_mount:4). `mask`: a mask quirk
// names the field, so a vanilla entry's value cannot be edited. Written by the translator next to the layout
// (translator TablesFlags.cs), registered by its own FlagsRegistrar.
struct FlagSet {
    const char* key;            // "character"
    const char* field;          // "third_super", "duck_race_mount", "as:0x21"
    uint32_t value;
    bool mask;
    const uint32_t* ids;
    uint32_t count;
};
// A mask quirk row (G8 mask_bits): an extended id's OR word at `at` gets `mask` when its entry sets `field`.
struct MaskRow {
    uint32_t at;
    const char* key;
    const char* field;
    uint32_t mask;
};
struct Flags {
    const FlagSet* sets;
    uint32_t setCount;
    const MaskRow* masks;
    uint32_t maskCount;
};
struct FlagsRegistrar {
    explicit FlagsRegistrar(const Flags* flags);
};
// The registered flag sets, or nullptr (a --no-tables product, the unit tests); SetFlagsForTests replaces them.
const Flags* LinkedFlags();
void SetFlagsForTests(const Flags* flags);

// ---- phase 4 step 4: the words and flag tables of the region (docs/mod-system-phase4.md G7, G8) ----
//
// The translator rewrites every [[bound]] row of tables.toml (but the `fixed` and `split` ones) to compare with, count to
// or add a word of the region instead of its immediate, every end site to form copy + word * stride, and every quirk it
// can prove to read flag bytes inline: an `eq` / `arith` / `tree` test reads the byte tables of its registry fields
// (byte id = the field's value for id, ids below 0x100), a `split` / `range` compare a table of its own (byte id = 1:
// the forced outcome), a `mask` slw a table of 256 words (word id = the mask bits of id). mods::registry::WriteWords
// fills them from the live registries before the first guest instruction (FillTableCopies); with no mods every word is
// the vanilla immediate and every table holds the vanilla sets, so the game behaves as before.
enum class BoundOver : uint8_t { Ids, Entries };
enum class BoundBody : uint8_t { Order, Read, Write };
struct BoundWord {
    uint32_t at;          // the instruction (the li of an mtctr count)
    const char* key;      // the registry (or id space)
    uint32_t vanilla;
    int32_t delta;
    BoundOver over;
    BoundBody body;
    int32_t walk;         // an entries row: the Fill of the table it walks (-1: none found)
    uint32_t stepBytes;   // a count of copy steps (texman.slots): step and row bytes, 0 otherwise
    uint32_t rowBytes;
    uint32_t copySteps;   // the whole steps of the key's one copy (texman.slots: 11), 0 when the key has several tables
    uint32_t word;        // the word's address
};
struct EndWord {
    uint32_t at;          // the end site
    const char* table;
    const char* key;
    uint32_t rows;        // vanilla rows
    uint32_t word;
};
struct FlagTable {
    const char* key;
    const char* field;    // "third_super", "duck_race_mount", "as:0x21"
    uint32_t address;     // 256 bytes
};
struct SplitTable {
    uint32_t at;
    const char* key;
    uint32_t compare;         // the compare's immediate (the split's vanilla_id, the range's lo)
    const int64_t* ranges;    // the split's extended ranges as start, end pairs (end -1: the registry limit)
    uint32_t rangeCount;
    bool range;               // a range row at the instruction: ids at or above `hi` are forced
    uint32_t hi;
    uint32_t address;         // 256 bytes
};
struct MaskTable {
    uint32_t at;
    const char* key;
    uint32_t address;         // 256 words
};
// Phase 9 step 8 (docs/mod-system-phase9.md L8; tables.toml `test = "remap"`): the halfword table of one remap key. Every
// rewritten remap compare or subi reads base_of(id) = entry id when it is not 0, else the id itself (ids at or above
// `entries` are the id); mods::object_remap fills it (the identity, then each added item's and hazard's base).
struct RemapTable {
    const char* key;          // "object_type"
    uint32_t address;         // entries x 2 bytes, big-endian
    uint32_t entries;         // 0x10000
};
struct Words {
    uint32_t format;          // 1
    uint32_t start, end;      // the words' part of the region
    const BoundWord* bounds;
    uint32_t boundCount;
    const EndWord* ends;
    uint32_t endCount;
    const FlagTable* flagTables;
    uint32_t flagTableCount;
    const SplitTable* splits;
    uint32_t splitCount;
    const MaskTable* masks;
    uint32_t maskCount;
    uint32_t instructions;    // bound and quirk instructions the translator rewrote
    uint32_t quirks;          // quirk rows rewritten
    uint32_t keptQuirks;      // quirk rows checked only (encoding, paired tests, kept remap census lines)
    const RemapTable* remaps = nullptr;  // phase 9 step 8 (absent in a product translated before it: nullptr, 0)
    uint32_t remapCount = 0;
    // Phase 9 step 9 (docs/mod-system-phase9.md TQ2): the bit tables of the object_type fields, 0x2000 bytes each: bit
    // id & 7 of byte id >> 3 is the field of object type id (support_actor; mods/support_content.h fills it).
    const FlagTable* bitTables = nullptr;
    uint32_t bitTableCount = 0;
};
struct WordsRegistrar {
    explicit WordsRegistrar(const Words* words);
};
// The registered words, or nullptr (a --no-tables product, the unit tests); SetWordsForTests replaces them.
const Words* LinkedWords();
void SetWordsForTests(const Words* words);
const FlagTable* FindFlagTable(std::string_view key, std::string_view field);
// The remap table of `key` in the linked words, or nullptr (phase 9 step 8).
const RemapTable* FindRemapTable(std::string_view key);

// The registered layout, or nullptr (no relocation).
const Layout* LinkedLayout();
bool Relocated();
// Tests: replace the registered layout (nullptr: none). Does not touch the arena.
void SetLayoutForTests(const Layout* layout);

// The relocated table named `name`, or the one whose vanilla rows hold `vanilla`; nullptr when there is none.
const TableCopy* FindCopy(std::string_view name);
const TableCopy* CopyHolding(uint32_t vanilla);
// Where the game reads the byte at `vanilla` of a game table now: its copy's byte when the table is relocated, else
// `vanilla` itself. Runtime code that reads a table the game reaches through a site (the texman slot table, the stage
// music) passes the vanilla address through here (check-tables counts a literal on a Resolve / Address line as moved).
uint32_t Resolve(uint32_t vanilla);
// The address of row `row` of the relocated table `name` in its copy; 0 when the layout has no such table (or no
// layout is linked) or the row is past the copy's capacity.
uint32_t Address(std::string_view name, uint32_t row = 0);

// texman.slots (tables.toml; TexMan 802CBF4C-802CC4FC): the 72 texture group pointers of TexMan::Get 802CC200, which
// the game reads and writes through its copy. TexManSlot(group) is the address of group's pointer as the game reads it
// (the copy's row, for every group below the copy's capacity; the vanilla row without relocation).
inline constexpr uint32_t kTexManSlots = 0x803E3248u;  // tables: vanilla (the DOL's table; read through TexManSlot)
uint32_t TexManSlot(uint32_t group);

// The first id of the key's extended range (design 8.2): character 0x20, stage and support 0x40; for other keys the
// table's capacity (no extended range yet: every row past the vanilla ones holds the bytes past the table).
uint32_t FirstExtendedId(std::string_view key, uint32_t capacity);

// An entry of a registry with an extended id (phase 4 step 3, mods/registry.h): the rows FillCopies gives it.
struct ExtendedEntry {
    std::string key;             // the registry: "character", "stage", "support"
    uint32_t id = 0;             // its extended id (at or above the key's first extended id)
    int64_t base = -1;           // the vanilla id of its `base`; -1: none
};

struct FillResult {
    size_t copies = 0;
    size_t bytes = 0;            // bytes written into copies
    size_t dataRefs = 0;         // data words rewritten
    size_t extendedRows = 0;     // id rows and searched records of extended entries
    std::vector<std::string> problems;  // a copy or a data word that could not be written
};
// Fills every copy of `layout` from `memory` (the vanilla tables as the DOL loaded them) by its fill kind, then
// rewrites the data refs (a word inside a relocated table becomes the copy's address).
//
// Phase 4 step 3 (design 8.3 "A base is only default data"): each extended entry of a table's key gets its rows. In an
// `id` table its row is a copy of its base's row; without a base it is zero, except a pointer column, which holds row
// 0's word (PointerColumns). In a `searched` table (the game finds a row by its word 0, the id) it gets a record after
// the vanilla records: its base's record (the vanilla row whose word 0 is the base id), else the zero / pointer record
// of row 0, with word 0 = its id; a terminator (a last vanilla row whose word 0 is negative) moves behind them. `order`
// and `zero` tables get nothing (their system's hook appends). Ids without an entry keep the gap rules above.
FillResult FillCopies(const Layout& layout, GuestMemory& memory, const std::vector<ExtendedEntry>& extended = {});

// The pointer columns of a table, from its vanilla rows `bytes` (rows x stride, big-endian): the 4-aligned word offsets
// at which every vanilla row (a searched table's terminator row left out) holds an address of the DOL or MEM1,
// 0x80003100-0x817FFFFF (^inferred: a code, data or string pointer; no vanilla id, count, flag word or float lies there).
std::vector<uint32_t> PointerColumns(const TableCopy& table, const std::vector<uint8_t>& bytes);

// Phase 4 step 7: every schema of `catalog` that is a whole relocated id table (its address, row size and rows are the
// table's, it is keyed by the table's registry, and the table's fill is `id`) gets the copy's rows: from the key's
// first extended id (FirstExtendedId) up to the copy's capacity, so a patch can name an extended entry's row. Without a
// layout nothing changes. Returns the schemas extended. (mods::Boot's table patches and probe use the embedded catalog
// relocated by the linked layout.)
size_t RelocateSchemas(Catalog& catalog, const Layout* layout);

// A view of guest memory in which the vanilla rows of every relocated table are their copy's rows: the phase 2
// schemas (mods/tables.h) read and write the copies through it, so a patch reaches the game and the vanilla table
// stays unpatched. An access that starts inside a relocated table and ends outside it is refused.
class RelocatedView final : public GuestMemory {
public:
    RelocatedView(GuestMemory& memory, const Layout* layout) : memory_(memory), layout_(layout) {}
    bool Read(uint32_t address, uint8_t* out, size_t size) const override;
    bool Write(uint32_t address, const uint8_t* in, size_t size) override;

private:
    bool Map(uint32_t address, size_t size, uint32_t& mapped) const;
    GuestMemory& memory_;
    const Layout* layout_;
};

// The rows of `table` that differ between its copy and the vanilla table (rows 0..rows-1); -1 entries: unreadable.
std::vector<int64_t> RowsDifferingFromVanilla(const TableCopy& table, const GuestMemory& memory);

// The table guard (G17, guard builds only; runtime/include/guest_abi/table_guard.h): a translated load or store whose
// address did not fold reached `ea`, an original table's byte. Logged once per instruction with the table and row; a
// hit in a writable table is fatal (the game would read stale data), unless OPGA_TABLE_GUARD_FATAL=0.
void GuardHit(uint32_t ea, uint32_t pc);
// The game reached main (the "main" milestone, hle/opga/milestones.cpp). Before it, a hit from the SDK's memset /
// __fill_mem / memcpy (MAP.txt 8000540C-80005543) is the start-up's .bss clear of __start 80003154 / __init_data
// 80003340, which zeroes the DOL's own table after FillCopies filled the copy with the same zeros: it is logged as
// "[tables] guard: ... before main (the start-up's .bss clear) ..." and is not a miss.
void GuardMainReached();
// The guard's hits so far (instruction, address, table) in first-hit order; the count of all hits.
struct GuardMiss {
    uint32_t pc = 0;
    uint32_t ea = 0;
    std::string table;
    uint32_t hits = 0;
};
std::vector<GuardMiss> GuardMisses();

}  // namespace mods::tables
