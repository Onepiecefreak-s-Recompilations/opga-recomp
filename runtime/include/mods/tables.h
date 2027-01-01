#pragma once

// Table schemas and table patches (mod system phase 2 step 5, docs/mod-system-phase2.md E6, design 7.2). Pure C++ on
// strings, files and a GuestMemory; mods::Boot plans the patches and mods::ApplyTablePatches writes them into guest RAM
// (mods/boot.h).
//
// A schema names a table the game reads: where it is, its row size and row count, its typed columns and how its rows
// are addressed. The schemas are TOML files in runtime/src/mods/schemas/, embedded in the executable at build time
// (runtime/cmake/EmbeddedSchemas.cmake writes embedded_schemas.cpp into the build tree). A file holds [[schema]] rows
// and [namespace.<name>] tables:
//
//   [[schema]]
//   name = "stage.music"
//   page = "entities/battle-flow-and-hud (Music)"     # the vault page the layout comes from
//   location = { address = 0x802EE1B0 }               # the DOL's address (tables: vanilla), a relocated table's rows
//                                                     # resolve to its copy; { pack, entry } parses but is refused
//   row_size = 2
//   rows = 34
//   key = { namespace = "stage" }                     # rows by id: the row index is the id; or { column = "<name>" }
//   columns = [
//     { name = "track", type = "u16", offset = 0, id = "bgm", range = [0x8000, 0x9FFF], hex = true },
//   ]
//
//   [namespace.stage]
//   page = "references/character-ids (Stages)"
//   [namespace.stage.names]
//   fsm_a = 0
//
// Column types: u8, u16, u32, s8, s16, s32, f32, big-endian in guest RAM. `shift` and `width` make a bit field of the
// value (`shift` = its lowest bit). `id` makes an id column: its values may be names of that namespace. `range` is an
// inclusive [min, max] on top of the type's or field's own range. `hex` shows the value in hex.
//
// A mod patches tables with <mod>/patches/*.patch.toml (files in name order):
//
//   [[table]]
//   schema = "stage.music"
//   key = "vanilla:arb_a"          # or row = 10; a key is "vanilla:<name>" of the schema's key namespace, or a number
//   set = { track = "vanilla:bgm_tours" }   # or a number
//
// Ids in phase 2 are the vanilla names, "vanilla:<name>", and numbers; registry ids of mod content come in phase 4.
// An unknown schema, row or key, or a schema in a pack entry, skips the row; an unknown column, a value of the wrong
// type or out of range skips that cell. Each is a report error; the rest applies.
//
// Merging is per cell (schema, row, column), in load order and then file and row order: the later value wins, and the
// report lists every value with what it replaces (the game's value or the earlier mod's).

#include "mods/report.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods {

inline constexpr const char* kModPatchesFolder = "patches";
inline constexpr const char* kPatchFileSuffix = ".patch.toml";
// The id prefix of the game's own names (design 8.1).
inline constexpr const char* kVanillaIdPrefix = "vanilla:";

namespace tables {

enum class Type { U8, U16, U32, S8, S16, S32, F32 };
const char* TypeName(Type type);
uint32_t TypeSize(Type type);

struct Column {
    std::string name;
    Type type = Type::U8;
    uint32_t offset = 0;              // from the start of the row
    uint32_t shift = 0;               // a bit field: its lowest bit in the big-endian value of `type`
    uint32_t width = 0;               // a bit field: its width in bits; 0: the whole value
    std::string ns;                   // an id column: the namespace of its names; empty: numbers only
    std::optional<double> min, max;   // `range`, inclusive
    bool hex = false;
    std::string description;

    bool Signed() const { return type == Type::S8 || type == Type::S16 || type == Type::S32; }
    // The number of bits of the value: the field's width, or the type's size.
    uint32_t Bits() const { return width != 0 ? width : 8 * TypeSize(type); }
};

struct Schema {
    std::string name;
    std::string file;                 // the schema file, "stage.toml"
    int line = 0;
    std::string page;                 // the vault page(s) the layout comes from
    std::string description;
    bool inGuestRam = false;          // location = { address }
    uint32_t address = 0;
    std::string pack, entry;          // location = { pack, entry }: parsed, refused by patches until pack tables exist
    uint32_t rowSize = 0;
    uint32_t rows = 0;
    std::vector<Column> columns;
    std::string keyNamespace;         // key = { namespace }: the row index is the id
    std::string keyColumn;            // key = { column }: the row whose column holds the key

    const Column* FindColumn(std::string_view column) const;
    uint32_t RowAddress(int64_t row) const { return address + static_cast<uint32_t>(row) * rowSize; }
};

struct Namespace {
    std::string name;
    std::string file;
    std::string page;
    std::map<std::string, int64_t> names;  // name -> id
    // The first name of an id (in name order), or "".
    std::string NameOf(int64_t id) const;
};

struct Catalog {
    std::map<std::string, Schema> schemas;
    std::map<std::string, Namespace> namespaces;

    const Schema* FindSchema(std::string_view name) const;
    const Namespace* FindNamespace(std::string_view name) const;
};

// One schema file: its [[schema]] rows and [namespace.<name>] tables go into `catalog`. Problems go to `errors`
// ("<file>:<line>: <text>"), and a schema or namespace with a problem is left out.
void ParseSchemaFile(std::string_view text, const std::string& file, Catalog& catalog, std::vector<std::string>& errors);
// After every file: the namespaces that columns and keys name exist, and a key column exists. A schema that fails is
// removed.
void CheckCatalog(Catalog& catalog, std::vector<std::string>& errors);

struct EmbeddedFile {
    const char* name;                 // "stage.toml"
    const unsigned char* data;
    size_t size;
};
// The files of runtime/src/mods/schemas/, by name (the generated embedded_schemas.cpp).
std::vector<EmbeddedFile> EmbeddedSchemaFiles();
Catalog LoadCatalog(const std::vector<EmbeddedFile>& files, std::vector<std::string>& errors);
// The catalog of the embedded files, parsed once; `errors` (when given) receives its problems.
const Catalog& EmbeddedCatalog(std::vector<std::string>* errors = nullptr);

// ---- patches ----

struct PatchCell {
    const Column* column = nullptr;
    uint32_t bits = 0;                // the field's value: its low Bits() bits (two's complement; f32: the float's bits)
    std::string text;                 // as written: "vanilla:bgm_tours", "60"
    int line = 0;
};

struct PatchRow {
    const Schema* schema = nullptr;
    int64_t row = -1;                 // the row; -1 for a key-column row until it is resolved
    std::string keyText;              // the key as written ("vanilla:arb_a", "11"); empty for row = n
    int64_t key = -1;                 // a key-column row: the key's number
    std::vector<PatchCell> cells;
    std::string mod;
    std::string file;                 // "patches/music.patch.toml"
    int line = 0;
};

// One patch file's rows, in file order; problems are report errors of `mod`.
std::vector<PatchRow> ParsePatchFile(std::string_view text, const std::string& shown, const std::string& mod,
                                     const Catalog& catalog, std::vector<ReportLine>& report);
// Every *.patch.toml of <mod>/patches in file-name order. Other files and folders there are warnings.
std::vector<PatchRow> CollectPatches(const std::filesystem::path& patchesDirectory, const std::string& mod,
                                     const Catalog& catalog, std::vector<ReportLine>& report);

// Guest RAM as the apply step sees it.
class GuestMemory {
public:
    virtual ~GuestMemory() = default;
    virtual bool Read(uint32_t address, uint8_t* out, size_t size) const = 0;
    virtual bool Write(uint32_t address, const uint8_t* in, size_t size) = 0;
};

// A buffer that stands for guest RAM from `base` (the unit tests).
class BufferMemory final : public GuestMemory {
public:
    BufferMemory(uint32_t base, size_t size) : base_(base), bytes_(size, 0) {}
    bool Read(uint32_t address, uint8_t* out, size_t size) const override;
    bool Write(uint32_t address, const uint8_t* in, size_t size) override;
    std::vector<uint8_t>& Bytes() { return bytes_; }
    uint32_t Base() const { return base_; }

private:
    uint32_t base_;
    std::vector<uint8_t> bytes_;
};

// The field's value in guest RAM (its low Bits() bits), or nothing when the row is outside the table or memory.
std::optional<uint32_t> ReadField(const Schema& schema, int64_t row, const Column& column, const GuestMemory& memory);
bool WriteField(const Schema& schema, int64_t row, const Column& column, uint32_t bits, GuestMemory& memory);
// A value for logs: decimal, or 0x... for a hex column; f32 as a float; signed values with their sign.
std::string FormatValue(const Column& column, uint32_t bits);
// The row as the report shows it: "10", or "10 (`vanilla:arb_a`)" for a row given by key.
std::string RowText(const PatchRow& row);

// A cell's final value.
struct Cell {
    const Schema* schema = nullptr;
    int64_t row = -1;
    const Column* column = nullptr;
    uint32_t bits = 0;
    std::string mod;
    std::vector<size_t> patches;      // the MergeResult::patches rows of this cell, in order; the last one is its value
};

struct MergeResult {
    std::vector<Cell> cells;                 // the final value of every cell, in first-set order
    std::vector<TablePatch> patches;         // every value set, in order, with what it replaces
    std::vector<ReportLine> report;          // key-column rows whose key is not found (only with memory)
};

// Merges the rows (load order, then file and row order). Key-column rows are resolved in `memory`; without memory
// (mods::Boot, before the DOL is loaded) they stay by key, and their cells are not in `cells`.
MergeResult Merge(const std::vector<PatchRow>& rows, const GuestMemory* memory);

struct ApplyResult {
    std::vector<std::string> log;            // "[mods] table stage.music row 0 track = 0x80BF (table-music)"
    std::vector<ReportLine> report;          // cells outside guest RAM, readbacks that differ
    size_t written = 0;
};

// Writes the cells, then reads every one back from `memory` for its log line. Sets `was` of the cell's patches to the
// value the cell held before (the game's, as the DOL was loaded) and `applied` on its last one.
ApplyResult Apply(const std::vector<Cell>& cells, GuestMemory& memory, std::vector<TablePatch>& patches);

}  // namespace tables
}  // namespace mods
