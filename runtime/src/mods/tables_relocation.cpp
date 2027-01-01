// The tables relocation (runtime/include/mods/tables_layout.h; docs/mod-system-phase4.md step 2): the registered layout,
// the fill of the copies, the relocated view the table patches write through, and the table guard's hits.
#include "mods/tables_layout.h"

#include "guest_abi/table_guard.h"
#include "mods/mod_ram.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

extern "C" {
uint32_t g_mkwTableGuardLo = 0;
uint32_t g_mkwTableGuardSpan = 0;
}

namespace mods::tables {
namespace {

const Layout*& Registered() {
    static const Layout* layout = nullptr;
    return layout;
}

const Flags*& RegisteredFlags() {
    static const Flags* flags = nullptr;
    return flags;
}

const Words*& RegisteredWords() {
    static const Words* words = nullptr;
    return words;
}

uint32_t Word(const uint8_t* bytes) {
    return (uint32_t{bytes[0]} << 24) | (uint32_t{bytes[1]} << 16) | (uint32_t{bytes[2]} << 8) | bytes[3];
}

void PutWord(uint8_t* bytes, uint32_t value) {
    bytes[0] = static_cast<uint8_t>(value >> 24);
    bytes[1] = static_cast<uint8_t>(value >> 16);
    bytes[2] = static_cast<uint8_t>(value >> 8);
    bytes[3] = static_cast<uint8_t>(value);
}

// A searched table's terminator: its last vanilla row, when that row's word 0 is negative (character.own_supports,
// support.enemy_health: word 0 = -1).
bool HasTerminator(const TableCopy& table, const std::vector<uint8_t>& bytes) {
    if (table.rows == 0 || table.stride < 4) return false;
    const size_t offset = size_t{table.rows - 1} * table.stride;
    return offset + 4 <= bytes.size() && (Word(bytes.data() + offset) & 0x80000000u) != 0;
}

// The row an extended entry without a base gets: zero, with row 0's word at every pointer column.
std::vector<uint8_t> DefaultRow(const TableCopy& table, const std::vector<uint8_t>& bytes, const std::vector<uint32_t>& pointers) {
    std::vector<uint8_t> row(table.stride, 0);
    for (const uint32_t offset : pointers) std::memcpy(row.data() + offset, bytes.data() + offset, 4);
    return row;
}

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

struct GuardState {
    std::mutex mutex;
    std::vector<GuardMiss> misses;
    std::vector<std::string> startup;  // tables the start-up's .bss clear reached
    bool mainReached = false;
};

// memset 8000540C, __fill_mem 8000543C and memcpy 800054F4 (MAP.txt), up to the next function 80005544.
constexpr uint32_t kSdkMemoryLo = 0x8000540Cu, kSdkMemoryHi = 0x80005544u;

GuardState& Guard() {
    static GuardState state;
    return state;
}

void ArmGuard(const Layout* layout) {
    g_mkwTableGuardLo = 0;
    g_mkwTableGuardSpan = 0;
    if (layout == nullptr || !layout->guard || layout->count == 0) return;
    uint32_t lo = UINT32_MAX;
    uint64_t hi = 0;
    for (uint32_t i = 0; i < layout->count; ++i) {
        const TableCopy& table = layout->tables[i];
        lo = std::min(lo, table.address);
        hi = std::max<uint64_t>(hi, uint64_t{table.address} + table.VanillaBytes());
    }
    g_mkwTableGuardLo = lo;
    g_mkwTableGuardSpan = static_cast<uint32_t>(hi - lo);
}

}  // namespace

const char* FillName(Fill fill) {
    switch (fill) {
    case Fill::Id: return "id";
    case Fill::Searched: return "searched";
    case Fill::Order: return "order";
    case Fill::Zero: return "zero";
    }
    return "?";
}

LayoutRegistrar::LayoutRegistrar(const Layout* layout) {
    if (layout == nullptr || Registered() != nullptr) return;
    Registered() = layout;
    // G4: the region is the first block of the runtime arena, so the bundled mods' blocks (taken in mods::Boot) move
    // up behind it. Logged by modram::InitializeGuest once the logs run.
    char what[64];
    std::snprintf(what, sizeof(what), "%u table copies", layout->count);
    modram::ReserveTables(layout->size, "runtime:tables", what);
    ArmGuard(layout);
}

FlagsRegistrar::FlagsRegistrar(const Flags* flags) {
    if (flags != nullptr && RegisteredFlags() == nullptr) RegisteredFlags() = flags;
}

const Flags* LinkedFlags() { return RegisteredFlags(); }

void SetFlagsForTests(const Flags* flags) { RegisteredFlags() = flags; }

WordsRegistrar::WordsRegistrar(const Words* words) {
    if (words != nullptr && RegisteredWords() == nullptr) RegisteredWords() = words;
}

const Words* LinkedWords() { return RegisteredWords(); }

void SetWordsForTests(const Words* words) { RegisteredWords() = words; }

const FlagTable* FindFlagTable(std::string_view key, std::string_view field) {
    const Words* words = RegisteredWords();
    if (words == nullptr) return nullptr;
    for (uint32_t i = 0; i < words->flagTableCount; ++i) {
        const FlagTable& table = words->flagTables[i];
        if (table.key != nullptr && table.field != nullptr && key == table.key && field == table.field) return &table;
    }
    return nullptr;
}

const RemapTable* FindRemapTable(std::string_view key) {
    const Words* words = RegisteredWords();
    if (words == nullptr || words->remaps == nullptr) return nullptr;
    for (uint32_t i = 0; i < words->remapCount; ++i) {
        if (words->remaps[i].key != nullptr && key == words->remaps[i].key) return &words->remaps[i];
    }
    return nullptr;
}

const Layout* LinkedLayout() { return Registered(); }

bool Relocated() { return Registered() != nullptr && Registered()->count != 0; }

void SetLayoutForTests(const Layout* layout) {
    Registered() = layout;
    ArmGuard(layout);
}

const TableCopy* FindCopy(std::string_view name) {
    const Layout* layout = Registered();
    if (layout == nullptr) return nullptr;
    for (uint32_t i = 0; i < layout->count; ++i) {
        if (name == layout->tables[i].name) return &layout->tables[i];
    }
    return nullptr;
}

const TableCopy* CopyHolding(uint32_t vanilla) {
    const Layout* layout = Registered();
    if (layout == nullptr) return nullptr;
    for (uint32_t i = 0; i < layout->count; ++i) {
        if (layout->tables[i].Holds(vanilla)) return &layout->tables[i];
    }
    return nullptr;
}

uint32_t Resolve(uint32_t vanilla) {
    const TableCopy* table = CopyHolding(vanilla);
    return table != nullptr ? table->Relocate(vanilla) : vanilla;
}

uint32_t Address(std::string_view name, uint32_t row) {
    const TableCopy* table = FindCopy(name);
    if (table == nullptr || row >= table->capacity) return 0;
    return table->copy + row * table->stride;
}

uint32_t TexManSlot(uint32_t group) {
    if (const uint32_t copy = Address("texman.slots", group)) return copy;
    return kTexManSlots + 4u * group;
}

size_t RelocateSchemas(Catalog& catalog, const Layout* layout) {
    size_t extended = 0;
    if (layout == nullptr) return extended;
    for (auto& [name, schema] : catalog.schemas) {
        if (!schema.inGuestRam || schema.keyNamespace.empty()) continue;
        for (uint32_t i = 0; i < layout->count; ++i) {
            const TableCopy& table = layout->tables[i];
            if (table.address != schema.address || table.stride != schema.rowSize || table.rows != schema.rows ||
                table.fill != Fill::Id || schema.keyNamespace != table.key || table.capacity <= table.rows) {
                continue;
            }
            schema.capacity = table.capacity;
            schema.extendedFrom = std::max(FirstExtendedId(table.key, table.capacity), table.rows);
            schema.copy = table.copy;
            ++extended;
            break;
        }
    }
    return extended;
}

uint32_t FirstExtendedId(std::string_view key, uint32_t capacity) {
    if (key == "character") return std::min<uint32_t>(0x20u, capacity);
    if (key == "stage" || key == "support") return std::min<uint32_t>(0x40u, capacity);
    return capacity;
}

std::vector<uint32_t> PointerColumns(const TableCopy& table, const std::vector<uint8_t>& bytes) {
    std::vector<uint32_t> columns;
    const uint32_t rows = table.fill == Fill::Searched && HasTerminator(table, bytes) ? table.rows - 1 : table.rows;
    if (rows == 0 || size_t{table.rows} * table.stride > bytes.size()) return columns;
    for (uint32_t offset = 0; offset + 4 <= table.stride; offset += 4) {
        bool pointer = true;
        for (uint32_t row = 0; row < rows && pointer; ++row) {
            const uint32_t value = Word(bytes.data() + size_t{row} * table.stride + offset);
            pointer = value >= 0x80003100u && value < 0x81800000u;
        }
        if (pointer) columns.push_back(offset);
    }
    return columns;
}

FillResult FillCopies(const Layout& layout, GuestMemory& memory, const std::vector<ExtendedEntry>& extended) {
    FillResult result;
    std::vector<uint8_t> bytes;
    for (uint32_t i = 0; i < layout.count; ++i) {
        const TableCopy& table = layout.tables[i];
        bytes.assign(table.size, 0);
        const uint32_t vanillaBytes = table.VanillaBytes();
        const uint32_t rowBytes = static_cast<uint32_t>(std::min<uint64_t>(uint64_t{table.capacity} * table.stride, table.size));
        bool ok = true;
        if (table.fill != Fill::Zero && !memory.Read(table.address, bytes.data(), std::min(vanillaBytes, table.size))) {
            result.problems.push_back(std::string("tables: the vanilla rows of ") + table.name + " at " + Hex(table.address) +
                                      " are not readable");
            ok = false;
        }
        if (ok && table.fill == Fill::Id) {
            // Rows past the vanilla ones, below the first extended id: the bytes past the table (design 8.3 R5m).
            const uint32_t firstExtended = std::max(FirstExtendedId(table.key, table.capacity), table.rows);
            const uint32_t pastEnd = static_cast<uint32_t>(std::min<uint64_t>(uint64_t{firstExtended} * table.stride, rowBytes));
            for (uint32_t offset = vanillaBytes; offset < pastEnd; offset += table.stride) {
                const uint32_t length = std::min(table.stride, pastEnd - offset);
                if (!memory.Read(table.address + offset, bytes.data() + offset, length)) {
                    std::fill(bytes.begin() + offset, bytes.begin() + offset + length, uint8_t{0});
                }
            }
            // Rows from the first extended id: row 0 (a pointer column stays valid).
            for (uint32_t offset = pastEnd; offset + table.stride <= rowBytes; offset += table.stride) {
                std::memcpy(bytes.data() + offset, bytes.data(), table.stride);
            }
            // Phase 4 step 3: an extended entry's row is its base's row, or the default row.
            const std::vector<uint32_t> pointers = PointerColumns(table, bytes);
            for (const ExtendedEntry& entry : extended) {
                if (entry.key != table.key || entry.id < firstExtended || entry.id >= table.capacity) continue;
                uint8_t* row = bytes.data() + size_t{entry.id} * table.stride;
                if (entry.base >= 0 && static_cast<uint64_t>(entry.base) < firstExtended) {
                    std::memcpy(row, bytes.data() + static_cast<size_t>(entry.base) * table.stride, table.stride);
                } else {
                    const std::vector<uint8_t> fallback = DefaultRow(table, bytes, pointers);
                    std::memcpy(row, fallback.data(), table.stride);
                }
                ++result.extendedRows;
            }
        }
        if (ok && table.fill == Fill::Searched && table.stride >= 4) {
            // Phase 4 step 3: a record per extended entry behind the vanilla records, word 0 = its id, then the
            // terminator (if the table has one).
            const bool terminator = HasTerminator(table, bytes);
            uint32_t next = terminator ? table.rows - 1 : table.rows;
            std::vector<uint8_t> end;
            if (terminator) end.assign(bytes.begin() + size_t{next} * table.stride, bytes.begin() + size_t{next + 1} * table.stride);
            const std::vector<uint32_t> pointers = PointerColumns(table, bytes);
            const std::vector<uint8_t> vanilla(bytes.begin(), bytes.begin() + std::min<size_t>(bytes.size(), vanillaBytes));
            for (const ExtendedEntry& entry : extended) {
                if (entry.key != table.key) continue;
                if (size_t{next + (terminator ? 2u : 1u)} * table.stride > rowBytes) {
                    result.problems.push_back(std::string("tables: ") + table.name + " has no room for the record of " +
                                              table.key + " id " + Hex(entry.id) + " (capacity " +
                                              std::to_string(table.capacity) + ")");
                    break;
                }
                std::vector<uint8_t> record;
                for (uint32_t row = 0; entry.base >= 0 && row < (terminator ? table.rows - 1 : table.rows); ++row) {
                    if (Word(vanilla.data() + size_t{row} * table.stride) == static_cast<uint32_t>(entry.base)) {
                        record.assign(vanilla.begin() + size_t{row} * table.stride, vanilla.begin() + size_t{row + 1} * table.stride);
                        break;
                    }
                }
                if (record.empty()) record = DefaultRow(table, vanilla, pointers);
                PutWord(record.data(), entry.id);
                std::memcpy(bytes.data() + size_t{next} * table.stride, record.data(), table.stride);
                ++next;
                ++result.extendedRows;
            }
            if (terminator) std::memcpy(bytes.data() + size_t{next} * table.stride, end.data(), table.stride);
        }
        if (!memory.Write(table.copy, bytes.data(), bytes.size())) {
            result.problems.push_back(std::string("tables: the copy of ") + table.name + " at " + Hex(table.copy) +
                                      " is not writable");
            continue;
        }
        ++result.copies;
        result.bytes += bytes.size();
    }
    // Data refs (none in tables.toml today): a DOL data word that points into a relocated table points into its copy.
    for (uint32_t i = 0; i < layout.count; ++i) {
        const TableCopy& table = layout.tables[i];
        for (uint32_t r = 0; r < table.dataRefCount; ++r) {
            const uint32_t word = table.dataRefs[r];
            uint8_t raw[4];
            if (!memory.Read(word, raw, 4)) {
                result.problems.push_back("tables: data ref " + Hex(word) + " of " + table.name + " is not readable");
                continue;
            }
            const uint32_t value = (uint32_t{raw[0]} << 24) | (uint32_t{raw[1]} << 16) | (uint32_t{raw[2]} << 8) | raw[3];
            if (!table.Holds(value)) {
                result.problems.push_back("tables: data ref " + Hex(word) + " of " + table.name + " holds " + Hex(value) +
                                          ", outside the table");
                continue;
            }
            const uint32_t moved = table.Relocate(value);
            const uint8_t out[4] = {static_cast<uint8_t>(moved >> 24), static_cast<uint8_t>(moved >> 16),
                                    static_cast<uint8_t>(moved >> 8), static_cast<uint8_t>(moved)};
            if (memory.Write(word, out, 4)) ++result.dataRefs;
            else result.problems.push_back("tables: data ref " + Hex(word) + " of " + table.name + " is not writable");
        }
    }
    return result;
}

bool RelocatedView::Map(uint32_t address, size_t size, uint32_t& mapped) const {
    mapped = address;
    if (layout_ == nullptr) return true;
    for (uint32_t i = 0; i < layout_->count; ++i) {
        const TableCopy& table = layout_->tables[i];
        if (!table.Holds(address)) continue;
        if (size != 0 && !table.Holds(address + static_cast<uint32_t>(size) - 1u)) return false;
        mapped = table.Relocate(address);
        return true;
    }
    return true;
}

bool RelocatedView::Read(uint32_t address, uint8_t* out, size_t size) const {
    uint32_t mapped = 0;
    return Map(address, size, mapped) && memory_.Read(mapped, out, size);
}

bool RelocatedView::Write(uint32_t address, const uint8_t* in, size_t size) {
    uint32_t mapped = 0;
    return Map(address, size, mapped) && memory_.Write(mapped, in, size);
}

std::vector<int64_t> RowsDifferingFromVanilla(const TableCopy& table, const GuestMemory& memory) {
    std::vector<int64_t> rows;
    std::vector<uint8_t> vanilla(table.stride), copy(table.stride);
    for (uint32_t row = 0; row < table.rows; ++row) {
        const uint32_t offset = row * table.stride;
        if (!memory.Read(table.address + offset, vanilla.data(), table.stride) ||
            !memory.Read(table.copy + offset, copy.data(), table.stride)) {
            rows.push_back(-1);
            continue;
        }
        if (vanilla != copy) rows.push_back(row);
    }
    return rows;
}

void GuardHit(uint32_t ea, uint32_t pc) {
    const TableCopy* table = CopyHolding(ea);
    if (table == nullptr) return;  // between two tables: the guard's span is one range
    GuardState& state = Guard();
    bool first = false, fatal = false;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (!state.mainReached && pc >= kSdkMemoryLo && pc < kSdkMemoryHi) {
            if (std::find(state.startup.begin(), state.startup.end(), table->name) != state.startup.end()) return;
            state.startup.push_back(table->name);
            std::fprintf(stderr,
                         "[tables] guard: 0x%08X clears 0x%08X in %s before main (the start-up's .bss clear: memset / "
                         "__fill_mem); the copy holds the same zeros, not a miss\n",
                         pc, ea, table->name);
            return;
        }
        auto it = std::find_if(state.misses.begin(), state.misses.end(),
                               [&](const GuardMiss& miss) { return miss.pc == pc && miss.table == table->name; });
        if (it == state.misses.end()) {
            state.misses.push_back({pc, ea, table->name, 1});
            first = true;
        } else {
            ++it->hits;
        }
    }
    if (!first) return;
    const char* fatalSetting = std::getenv("OPGA_TABLE_GUARD_FATAL");
    fatal = table->writable && !(fatalSetting != nullptr && std::strcmp(fatalSetting, "0") == 0);
    const uint32_t offset = ea - table->address;
    std::fprintf(stderr, "[tables] guard: 0x%08X reaches 0x%08X in %s (row %u +0x%X) of the vanilla table%s\n", pc, ea,
                 table->name, offset / table->stride, offset % table->stride,
                 table->writable ? (fatal ? ", a writable table: FATAL" : ", a writable table: FATAL (not stopped, OPGA_TABLE_GUARD_FATAL=0)") : "");
    std::fflush(stderr);
    if (fatal) std::abort();
}

void GuardMainReached() {
    GuardState& state = Guard();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.mainReached = true;
}

std::vector<GuardMiss> GuardMisses() {
    GuardState& state = Guard();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.misses;
}

}  // namespace mods::tables

extern "C" void MkwTableGuardHit(uint32_t ea, uint32_t pc) { mods::tables::GuardHit(ea, pc); }
