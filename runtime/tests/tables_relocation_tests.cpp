// The tables relocation (runtime/include/mods/tables_layout.h; docs/mod-system-phase4.md step 2): FillCopies per fill
// kind with the gap rules, a data_refs rewrite on a fake DOL word, the relocated view the table patches write through,
// Resolve / Address / TexManSlot with and without a layout, the rows that differ from the vanilla table, the guard's
// hits, and the reservation of the tables region in the runtime arena. The layouts here are hand-made; the product's
// comes from the translator (generated/tables/tables_layout.cpp).
#include "guest_abi/table_guard.h"
#include "gx_guest_write.h"
#include "hle/audio/ax_internal.h"
#include "memory.h"
#include "mods/mod_ram.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"
#include "system_bridge.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

void SystemBridge::DumpCpuState(const CpuContext*) {}
void ShowRuntimeFatalPopup(std::string_view, std::string_view) noexcept { std::abort(); }
extern "C" void GX_HLE_FIFO_WriteFloat(float) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write32(uint32_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write16(uint16_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write8(uint8_t) { std::abort(); }

namespace AxDspHle {
std::atomic<uint8_t*> g_mixMem1{nullptr};
std::atomic<uint32_t> g_mixRamSize{0};
}  // namespace AxDspHle

namespace {

using namespace mods::tables;
namespace modram = mods::modram;

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

// A fake guest: 0x80000000-0x8003FFFF. Vanilla tables from 0x80010000, copies from 0x80020000, DOL data words at
// 0x80030000.
constexpr uint32_t kGuestBase = 0x80000000u;
constexpr uint32_t kGuestSize = 0x40000u;
constexpr uint32_t kCharacterTable = 0x80010000u;  // 24 rows of 2 (character.attributes-like)
constexpr uint32_t kSearchedTable = 0x80010100u;   // 4 rows of 8: 3 records and a terminator
constexpr uint32_t kOrderTable = 0x80010200u;      // 5 rows of 1
constexpr uint32_t kZeroTable = 0x80010300u;       // 8 rows of 4, a BSS table the game fills itself
constexpr uint32_t kDataWord = 0x80030000u;
constexpr uint32_t kDataWordOut = 0x80030004u;

const uint32_t kRefs[] = {kDataWord};
const uint32_t kBadRefs[] = {kDataWordOut};

// capacity 0x40 of character rows: 0-23 vanilla, 24-31 the bytes past the table, 32-63 row 0.
const TableCopy kCopies[] = {
    {"character.attributes", "character", kCharacterTable, 2, 24, 0x40, 0x80020000u, 0x80, Fill::Id, false, kRefs, 1},
    {"stage.hooks", "stage", kSearchedTable, 8, 4, 8, 0x80020100u, 0x40, Fill::Searched, false, nullptr, 0},
    {"character.roster_order", "character", kOrderTable, 1, 5, 16, 0x80020200u, 0x10, Fill::Order, false, nullptr, 0},
    // 16 rows of 4 = 0x40, the copy 0x60 (whole copy steps): the tail is zero.
    {"texman.slots", "texman_slot", kZeroTable, 4, 8, 16, 0x80020300u, 0x60, Fill::Zero, true, kBadRefs, 1},
};
const Layout kLayout{1u, 0x80020000u, 0x400u, kCopies, 4u, 12u, false, "test"};
const Layout kGuardLayout{1u, 0x80020000u, 0x400u, kCopies, 4u, 12u, true, "test"};

BufferMemory Guest() {
    BufferMemory memory(kGuestBase, kGuestSize);
    std::vector<uint8_t>& bytes = memory.Bytes();
    for (uint32_t i = 0; i < 0x100; ++i) bytes[kCharacterTable - kGuestBase + i] = static_cast<uint8_t>(i + 1);
    for (uint32_t i = 0; i < 0x20; ++i) bytes[kSearchedTable - kGuestBase + i] = static_cast<uint8_t>(0xA0 + i);
    for (uint32_t i = 0; i < 0x20; ++i) bytes[kOrderTable - kGuestBase + i] = static_cast<uint8_t>(0xC0 + i);
    for (uint32_t i = 0; i < 0x20; ++i) bytes[kZeroTable - kGuestBase + i] = 0xEE;
    // The copies start as garbage, so the fill must write every byte.
    for (uint32_t i = 0; i < 0x400; ++i) bytes[0x20000 + i] = 0x5A;
    // A data word that points at row 3 of the character table, and one that points nowhere in its table.
    const uint32_t inside = kCharacterTable + 6, outside = 0x80011000u;
    const uint8_t a[4] = {static_cast<uint8_t>(inside >> 24), static_cast<uint8_t>(inside >> 16),
                          static_cast<uint8_t>(inside >> 8), static_cast<uint8_t>(inside)};
    const uint8_t b[4] = {static_cast<uint8_t>(outside >> 24), static_cast<uint8_t>(outside >> 16),
                          static_cast<uint8_t>(outside >> 8), static_cast<uint8_t>(outside)};
    std::memcpy(bytes.data() + (kDataWord - kGuestBase), a, 4);
    std::memcpy(bytes.data() + (kDataWordOut - kGuestBase), b, 4);
    return memory;
}

uint8_t At(const BufferMemory& memory, uint32_t address) {
    uint8_t value = 0;
    memory.Read(address, &value, 1);
    return value;
}

uint32_t Word(const BufferMemory& memory, uint32_t address) {
    uint8_t raw[4] = {};
    memory.Read(address, raw, 4);
    return (uint32_t{raw[0]} << 24) | (uint32_t{raw[1]} << 16) | (uint32_t{raw[2]} << 8) | raw[3];
}

void TestFill() {
    BufferMemory memory = Guest();
    const FillResult result = FillCopies(kLayout, memory);
    Check(result.copies == 4 && result.bytes == 0x80 + 0x40 + 0x10 + 0x60, "fill: four copies, every byte written");
    Check(result.dataRefs == 1 && result.problems.size() == 1 &&
              result.problems[0].find("0x80030004") != std::string::npos &&
              result.problems[0].find("outside the table") != std::string::npos,
          "fill: one data ref rewritten, one outside its table refused");

    // id: rows 0-23 vanilla, 24-31 the bytes past the table, 32-63 row 0.
    bool vanilla = true, pastEnd = true, rowZero = true;
    for (uint32_t i = 0; i < 48; ++i) vanilla &= At(memory, 0x80020000u + i) == static_cast<uint8_t>(i + 1);
    for (uint32_t i = 48; i < 64; ++i) pastEnd &= At(memory, 0x80020000u + i) == static_cast<uint8_t>(i + 1);
    for (uint32_t row = 32; row < 64; ++row) {
        rowZero &= At(memory, 0x80020000u + 2 * row) == 1 && At(memory, 0x80020000u + 2 * row + 1) == 2;
    }
    Check(vanilla, "fill id: rows 0-0x17 are the vanilla rows");
    Check(pastEnd, "fill id: rows 0x18-0x1F are the vanilla bytes past the table");
    Check(rowZero, "fill id: rows from the first extended id (0x20) are row 0");
    Check(Word(memory, kDataWord) == 0x80020006u, "fill: the data word now points at row 3 of the copy");
    Check(Word(memory, kDataWordOut) == 0x80011000u, "fill: the refused data word is unchanged");

    // searched: the rows (terminator included), then zero; order: the rows, then zero; zero: all zero.
    bool searched = true, order = true, zero = true;
    for (uint32_t i = 0; i < 0x40; ++i) searched &= At(memory, 0x80020100u + i) == (i < 0x20 ? 0xA0 + i : 0);
    for (uint32_t i = 0; i < 0x10; ++i) order &= At(memory, 0x80020200u + i) == (i < 5 ? 0xC0 + i : 0);
    for (uint32_t i = 0; i < 0x60; ++i) zero &= At(memory, 0x80020300u + i) == 0;
    Check(searched, "fill searched: the vanilla rows and their terminator, the rest zero");
    Check(order, "fill order: the vanilla rows only");
    Check(zero, "fill zero: the whole copy (the copy steps past capacity too) is zero");
    Check(At(memory, kZeroTable) == 0xEE, "fill: the vanilla tables stay as they were");

    // The copies equal the vanilla rows; a write to a copy row shows as a difference.
    SetLayoutForTests(&kLayout);
    Check(RowsDifferingFromVanilla(kCopies[0], memory).empty() && RowsDifferingFromVanilla(kCopies[1], memory).empty(),
          "fill: the copies' rows equal the vanilla rows");
    const std::vector<int64_t> zeroRows = RowsDifferingFromVanilla(kCopies[3], memory);
    Check(zeroRows.size() == 8, "fill zero: a zeroed copy of a non-zero BSS table differs in every row");
    const uint8_t seven = 7;
    memory.Write(0x80020000u + 2 * 5, &seven, 1);
    const std::vector<int64_t> differ = RowsDifferingFromVanilla(kCopies[0], memory);
    Check(differ.size() == 1 && differ[0] == 5, "a changed copy row is listed");
    SetLayoutForTests(nullptr);
}

void TestResolve() {
    SetLayoutForTests(nullptr);
    Check(!Relocated() && Resolve(kCharacterTable + 4) == kCharacterTable + 4 && Address("character.attributes", 2) == 0,
          "no layout: every table stays in place");
    Check(TexManSlot(3) == kTexManSlots + 12, "no layout: the texman slots are the vanilla table");
    SetLayoutForTests(&kLayout);
    Check(Relocated() && FindCopy("stage.hooks") == &kCopies[1] && CopyHolding(kSearchedTable + 0x1F) == &kCopies[1] &&
              CopyHolding(kSearchedTable + 0x20) == nullptr,
          "layout: tables by name and by vanilla address (vanilla rows only)");
    Check(Resolve(kCharacterTable + 4) == 0x80020004u && Resolve(kCharacterTable + 0x30) == kCharacterTable + 0x30,
          "layout: Resolve moves a vanilla row's byte to the copy and leaves the bytes past the table");
    Check(Address("character.attributes", 0x3F) == 0x8002007Eu && Address("character.attributes", 0x40) == 0 &&
              Address("nope", 0) == 0,
          "layout: Address gives copy rows up to the capacity");
    Check(TexManSlot(3) == 0x8002030Cu && TexManSlot(12) == 0x80020330u,
          "layout: TexManSlot reads the copy, also past the vanilla rows");
    SetLayoutForTests(nullptr);
}

constexpr const char* kSchema = R"(
[[schema]]
name = "test.attributes"
page = "test page"
location = { address = 0x80010000 }
row_size = 2
rows = 24
columns = [ { name = "costumes", type = "u8", offset = 0 }, { name = "flag", type = "u8", offset = 1 } ]
)";

void TestSchemaOnCopy() {
    Catalog catalog;
    std::vector<std::string> errors;
    ParseSchemaFile(kSchema, "test.toml", catalog, errors);
    CheckCatalog(catalog, errors);
    Check(errors.empty(), "the test schema parses");
    std::vector<mods::ReportLine> report;
    std::vector<PatchRow> rows = ParsePatchFile("[[table]]\nschema = \"test.attributes\"\nrow = 4\nset = { costumes = 42 }\n",
                                                "patches/a.patch.toml", "mod-a", catalog, report);
    Check(report.empty() && rows.size() == 1, "the patch parses");
    BufferMemory memory = Guest();
    FillCopies(kLayout, memory);
    RelocatedView view(memory, &kLayout);
    MergeResult merged = Merge(rows, &view);
    ApplyResult applied = Apply(merged.cells, view, merged.patches);
    Check(applied.written == 1 && applied.report.empty(), "the patch writes one cell through the view");
    Check(At(memory, 0x80020008u) == 42, "the schema's row 4 resolves to the copy: the copy holds the patch");
    Check(At(memory, kCharacterTable + 8) == 9, "the vanilla table stays unpatched");
    Check(merged.patches.size() == 1 && merged.patches[0].was == "9" && merged.patches[0].applied,
          "the patch's old value is the copy's (the vanilla value)");
    uint8_t seen = 0;
    Check(view.Read(kCharacterTable + 8, &seen, 1) && seen == 42, "reads through the view see the copy");
    uint8_t two[2] = {};
    Check(!view.Read(kCharacterTable + 0x2F, two, 2), "an access across the vanilla table's end is refused");
    RelocatedView plain(memory, nullptr);
    Check(plain.Read(kCharacterTable + 8, &seen, 1) && seen == 9, "without a layout the view is guest memory");
}

void TestGuard() {
    SetLayoutForTests(nullptr);
    Check(g_mkwTableGuardSpan == 0, "guard: off without a guard layout");
    SetLayoutForTests(&kLayout);
    Check(g_mkwTableGuardSpan == 0, "guard: off for a release layout");
    SetLayoutForTests(&kGuardLayout);
    Check(g_mkwTableGuardLo == kCharacterTable && g_mkwTableGuardSpan == kZeroTable + 0x20 - kCharacterTable,
          "guard: the span runs from the lowest vanilla table to the highest end");
    MKW_TABLE_GUARD(kCharacterTable + 0x40, 0x80001000u);  // between two tables: no miss
    MKW_TABLE_GUARD(kCharacterTable + 6, 0x80001004u);
    MKW_TABLE_GUARD(kCharacterTable + 8, 0x80001004u);
    MKW_TABLE_GUARD(0x80000000u, 0x80001008u);  // below the span
#if defined(_WIN32)
    _putenv("OPGA_TABLE_GUARD_FATAL=0");
#else
    setenv("OPGA_TABLE_GUARD_FATAL", "0", 1);
#endif
    MKW_TABLE_GUARD(kZeroTable + 4, 0x8000100Cu);  // a writable table: fatal in a game run, logged here
    // Before main, the SDK's memset / __fill_mem (8000540C-80005543) is the start-up's .bss clear: not a miss; after, it is.
    MKW_TABLE_GUARD(kZeroTable + 8, 0x80005498u);
    GuardMainReached();
    MKW_TABLE_GUARD(kZeroTable + 12, 0x8000549Cu);
    const std::vector<GuardMiss> misses = GuardMisses();
    Check(misses.size() == 3 && misses[2].pc == 0x8000549Cu && misses[0].pc == 0x80001004u && misses[0].ea == kCharacterTable + 6 &&
              misses[0].hits == 2 && misses[0].table == "character.attributes" && misses[1].table == "texman.slots",
          "guard: one miss per instruction and table, with its hits; the start-up's .bss clear before main is none");
    SetLayoutForTests(nullptr);
    Check(g_mkwTableGuardSpan == 0, "guard: off again");
}

void TestReservation() {
    modram::ResetForTests();
    Check(modram::ReserveTables(0x1234, "runtime:tables", "4 table copies"), "arena: the tables region is reserved");
    const uint32_t next = modram::Allocate(0x1000, "adventure-autosave", "\"Saving\" texture");
    Check(next == modram::kTablesBase + 0x1240, "arena: the bundled blocks move up behind the region (32-byte aligned)");
    Check(!modram::ReserveTables(0x100, "runtime:tables", "again") && modram::Failures().size() == 1,
          "arena: a second reservation is a failure");
    modram::ResetForTests();
    const std::vector<modram::Block> blocks = modram::Blocks();
    Check(blocks.size() == 1 && blocks[0].address == modram::kTablesBase && blocks[0].owner == "runtime:tables" &&
              blocks[0].size == 0x1240,
          "arena: a reset keeps the region");
    Check(modram::Allocate(0x20, "mod-a", "x") == modram::kTablesBase + 0x1240, "arena: after a reset, blocks still follow it");
}

}  // namespace

int main() {
    try {
        TestFill();
        TestResolve();
        TestSchemaOnCopy();
        TestGuard();
        TestReservation();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: threw " << error.what() << "\n";
        return 1;
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "opga_tables_relocation_tests: pass\n";
    return 0;
}
