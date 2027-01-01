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

struct FillResult {
    size_t copies = 0;
    size_t bytes = 0;            // bytes written into copies
    size_t dataRefs = 0;         // data words rewritten
    std::vector<std::string> problems;  // a copy or a data word that could not be written
};
// Fills every copy of `layout` from `memory` (the vanilla tables as the DOL loaded them) by its fill kind, then
// rewrites the data refs (a word inside a relocated table becomes the copy's address).
FillResult FillCopies(const Layout& layout, GuestMemory& memory);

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
