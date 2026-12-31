// Table schemas and table patches (runtime/src/mods/tables.cpp; docs/mod-system-phase2.md step 5). Synthetic always:
// the schema parser and its refusals, the embedded schemas, the patch parser (rows, keys, ids, type and range errors,
// unknown schema / column / row / key, a schema in a pack entry), the merge per cell and its overrides, key lookup by
// namespace and by key column, and the apply step on a buffer that stands for guest RAM (big-endian values, bit
// fields, the readback lines). With the workspace's main.dol (OPGA_TEST_DISC_DOL, default data/extract/sys/main.dol):
// every embedded schema lies in a DOL data section with the vanilla values the vault states, and the namespaces match
// the code tables of the DOL; with oga_bgm.afs (OPGA_TEST_DISC_FILES) the bgm names match its name table. Without
// them those checks are skipped with a line saying so.
#include "mods/tables.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace mods;
using namespace mods::tables;

namespace {

int g_failures = 0;
fs::path g_base;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

bool HasLine(const std::vector<ReportLine>& report, const std::string& part,
             ReportLine::Level level = ReportLine::Level::Error) {
    for (const ReportLine& line : report) {
        if (line.level == level && line.text.find(part) != std::string::npos) return true;
    }
    return false;
}

bool HasError(const std::vector<std::string>& errors, const std::string& part) {
    for (const std::string& error : errors) {
        if (error.find(part) != std::string::npos) return true;
    }
    return false;
}

std::string Dump(const std::vector<ReportLine>& report) {
    std::string text;
    for (const ReportLine& line : report) {
        text += std::string("\n  ") + (line.level == ReportLine::Level::Error ? "error" : "warning") + ": " + line.text;
    }
    return text;
}

void WriteFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
}

std::vector<uint8_t> ReadFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

// A synthetic catalog: a table by index with every type, a bit field and an f32, a table by key column, a table in a
// pack entry, and a namespace.
const char* kTestSchemas = R"(
[namespace.thing]
page = "test"
[namespace.thing.names]
alpha = 1
beta = 2
gamma = 7

[[schema]]
name = "test.mixed"
page = "test page"
location = { address = 0x80001000 }
row_size = 16
rows = 4
key = { namespace = "thing" }
columns = [
  { name = "a", type = "u8", offset = 0 },
  { name = "hi", type = "u8", offset = 1, shift = 4, width = 4, range = [0, 9] },
  { name = "lo", type = "u8", offset = 1, shift = 0, width = 4 },
  { name = "h", type = "u16", offset = 2, hex = true },
  { name = "w", type = "u32", offset = 4 },
  { name = "s", type = "s16", offset = 8 },
  { name = "f", type = "f32", offset = 12, range = [-2.0, 2.0] },
  { name = "who", type = "u8", offset = 10, id = "thing" },
]

[[schema]]
name = "test.keyed"
page = "test page"
location = { address = 0x80002000 }
row_size = 4
rows = 3
key = { column = "id" }
columns = [
  { name = "id", type = "u8", offset = 0, id = "thing" },
  { name = "value", type = "u16", offset = 2 },
]

[[schema]]
name = "test.packed"
page = "test page"
location = { pack = "oga2.apf:/buff/x.pac", entry = "rows.bin" }
row_size = 4
rows = 2
columns = [ { name = "v", type = "u32", offset = 0 } ]
)";

Catalog TestCatalog() {
    Catalog catalog;
    std::vector<std::string> errors;
    ParseSchemaFile(kTestSchemas, "test.toml", catalog, errors);
    CheckCatalog(catalog, errors);
    Check(errors.empty(), "the test schemas parse" + (errors.empty() ? std::string() : ": " + errors.front()));
    return catalog;
}

void SchemaParse() {
    const Catalog catalog = TestCatalog();
    Check(catalog.schemas.size() == 3, "three test schemas");
    const Schema* mixed = catalog.FindSchema("test.mixed");
    Check(mixed != nullptr && mixed->inGuestRam && mixed->address == 0x80001000u && mixed->rowSize == 16 &&
              mixed->rows == 4 && mixed->columns.size() == 8 && mixed->keyNamespace == "thing",
          "test.mixed parsed");
    if (mixed) {
        const Column* hi = mixed->FindColumn("hi");
        Check(hi && hi->shift == 4 && hi->width == 4 && hi->Bits() == 4 && hi->min == 0.0 && hi->max == 9.0,
              "bit field hi");
        Check(mixed->FindColumn("h")->hex && mixed->FindColumn("s")->Signed(), "hex and signed columns");
    }
    const Schema* packed = catalog.FindSchema("test.packed");
    Check(packed && !packed->inGuestRam && packed->pack == "oga2.apf:/buff/x.pac" && packed->entry == "rows.bin",
          "a pack-entry location parses");
    const Schema* keyed = catalog.FindSchema("test.keyed");
    Check(keyed && keyed->keyColumn == "id", "a key column");

    struct Bad {
        const char* text;
        const char* error;
    };
    const Bad bad[] = {
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u24\", offset = 0 } ]\n",
         "type 'u24' is not one of"},
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u16\", offset = 1 } ]\n",
         "does not fit in a row of 2 bytes"},
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u8\", offset = 0, shift = 2 } ]\n",
         "shift needs a width"},
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u8\", offset = 0, shift = 6, width = 4 } ]\n",
         "are past its u8"},
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u8\", offset = 0, range = [0, 300] } ]\n",
         "range is outside what the field holds"},
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x80000000, pack = \"a\", entry = \"b\" }\n"
         "row_size = 2\nrows = 1\ncolumns = [ { name = \"a\", type = \"u8\", offset = 0 } ]\n",
         "location must be"},
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x817FFFFF }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u8\", offset = 0 } ]\n",
         "lies outside MEM1"},
        {"[[schema]]\nname = \"x\"\nlocation = { address = 0x80000000 }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u8\", offset = 0 } ]\n",
         "a schema needs name, page"},
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u8\", offset = 0 }, { name = \"a\", type = \"u8\", offset = 1 } ]\n",
         "column 'a' is there twice"},
        {"[[schema]]\nname = \"x\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 2\nrows = 1\n"
         "columns = [ { name = \"a\", type = \"u8\", offset = 0, colour = 1 } ]\n",
         "unknown column key 'colour'"},
        {"[[schema]\n", "not valid TOML"},
        {"[other]\nx = 1\n", "unknown key 'other'"},
    };
    for (const Bad& item : bad) {
        Catalog one;
        std::vector<std::string> errors;
        ParseSchemaFile(item.text, "bad.toml", one, errors);
        Check(one.schemas.empty() && HasError(errors, item.error),
              std::string("bad schema refused with '") + item.error + "'" + (errors.empty() ? "" : ": " + errors.front()));
        Check(errors.empty() || errors.front().rfind("bad.toml:", 0) == 0, "schema errors name the file");
    }

    // Cross references: a namespace no file defines, a key column the schema lacks; a schema defined twice.
    Catalog cross;
    std::vector<std::string> errors;
    ParseSchemaFile("[[schema]]\nname = \"y\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 1\n"
                    "rows = 1\nkey = { namespace = \"nothing\" }\ncolumns = [ { name = \"a\", type = \"u8\", offset = 0 } ]\n"
                    "[[schema]]\nname = \"z\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 1\n"
                    "rows = 1\nkey = { column = \"b\" }\ncolumns = [ { name = \"a\", type = \"u8\", offset = 0 } ]\n",
                    "cross.toml", cross, errors);
    ParseSchemaFile("[[schema]]\nname = \"y\"\npage = \"p\"\nlocation = { address = 0x80000000 }\nrow_size = 1\n"
                    "rows = 1\ncolumns = [ { name = \"a\", type = \"u8\", offset = 0 } ]\n",
                    "again.toml", cross, errors);
    Check(HasError(errors, "schema 'y' is defined twice (first in cross.toml)"), "a schema defined twice");
    CheckCatalog(cross, errors);
    Check(cross.schemas.empty() && HasError(errors, "key namespace 'nothing'") && HasError(errors, "key column 'b'"),
          "cross references are checked");
}

void Embedded() {
    const std::vector<EmbeddedFile> files = EmbeddedSchemaFiles();
    std::vector<std::string> names;
    for (const EmbeddedFile& file : files) names.emplace_back(file.name);
    Check(names == std::vector<std::string>({"arena.toml", "character.toml", "ids.toml", "stage.toml"}),
          "the embedded schema files are arena, character, ids, stage");
    std::vector<std::string> errors;
    const Catalog& catalog = EmbeddedCatalog(&errors);
    for (const std::string& error : errors) Check(false, "embedded schema error: " + error);
    struct Expect {
        const char* name;
        uint32_t address, rowSize, rows;
        size_t columns;
        const char* key;
    };
    const Expect expect[] = {{"stage.music", 0x802EE1B0u, 2, 34, 1, "stage"},
                             {"arena.ladder", 0x802EFCC0u, 10, 100, 12, ""},
                             {"character.start_stats", 0x802F0214u, 7, 24, 7, "character"},
                             {"character.start_exp", 0x802F02BCu, 4, 24, 1, "character"}};
    Check(catalog.schemas.size() == 4, "four embedded schemas");
    for (const Expect& e : expect) {
        const Schema* schema = catalog.FindSchema(e.name);
        Check(schema && schema->inGuestRam && schema->address == e.address && schema->rowSize == e.rowSize &&
                  schema->rows == e.rows && schema->columns.size() == e.columns && schema->keyNamespace == e.key &&
                  !schema->page.empty(),
              std::string("embedded schema ") + e.name);
    }
    Check(catalog.FindNamespace("stage") && catalog.FindNamespace("stage")->names.size() == 42, "42 stage names");
    Check(catalog.FindNamespace("character") && catalog.FindNamespace("character")->names.size() == 24,
          "24 character names");
    Check(catalog.FindNamespace("bgm") && catalog.FindNamespace("bgm")->names.size() == 85, "85 bgm names");
    if (const Namespace* bgm = catalog.FindNamespace("bgm")) {
        Check(bgm->names.at("bgm_tours") == 0x80BF && bgm->names.at("bgm_fsm_1") == 0x80A1 &&
                  bgm->NameOf(0x80B7) == "bgm_sp_rce",
              "bgm names");
    }
    if (const Namespace* stage = catalog.FindNamespace("stage")) {
        Check(stage->names.at("arb_a") == 0x0A && stage->names.at("sp_rac") == 0x21 && stage->names.at("db7") == 0x29 &&
                  stage->names.count("arb_0") == 0,
              "stage names are the codes of the DOL table (arb_a, not arb_0)");
    }
}

void PatchParse() {
    const Catalog catalog = TestCatalog();
    std::vector<ReportLine> report;
    const std::vector<PatchRow> rows = ParsePatchFile(R"(
[[table]]
schema = "test.mixed"
row = 2
set = { a = 200, hi = 9, lo = 15, h = 0xBEEF, w = 0xFFFFFFFF, s = -3, f = 1.5, who = "vanilla:gamma" }

[[table]]
schema = "test.mixed"
key = "vanilla:beta"
set = { a = 1 }

[[table]]
schema = "test.mixed"
key = 3
set = { f = -2 }
)",
                                                      "patches/a.patch.toml", "mod-a", catalog, report);
    Check(report.empty(), "good patch rows give no report line" + Dump(report));
    Check(rows.size() == 3, "three rows");
    if (rows.size() == 3) {
        Check(rows[0].row == 2 && rows[0].keyText.empty() && rows[0].cells.size() == 8 && rows[0].mod == "mod-a" &&
                  rows[0].file == "patches/a.patch.toml" && rows[0].line > 0,
              "row 2");
        const auto bits = [&](const char* column) {
            for (const PatchCell& cell : rows[0].cells) {
                if (cell.column->name == column) return cell.bits;
            }
            return 0xDEADu;
        };
        float f = 1.5f;
        uint32_t fBits = 0;
        std::memcpy(&fBits, &f, 4);
        Check(bits("a") == 200 && bits("hi") == 9 && bits("lo") == 15 && bits("h") == 0xBEEF &&
                  bits("w") == 0xFFFFFFFFu && bits("s") == 0xFFFDu && bits("f") == fBits && bits("who") == 7,
              "cell values as field bits");
        Check(rows[1].row == 2 && rows[1].keyText == "vanilla:beta", "key by vanilla name: beta = row 2");
        Check(rows[2].row == 3 && rows[2].keyText == "3", "key by number");
        Check(RowText(rows[1]) == "2 (`vanilla:beta`)" && RowText(rows[0]) == "2", "row texts");
    }

    struct Bad {
        const char* text;
        const char* error;
        size_t rows;   // rows that still parse
        size_t cells;  // cells of the first row that parse
    };
    const Bad bad[] = {
        {"[[table]]\nschema = \"no.such\"\nrow = 0\nset = { a = 1 }\n", "no schema 'no.such' (this runtime has", 0, 0},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 4\nset = { a = 1 }\n", "row must be an integer from 0 to 3", 0, 0},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 1\nkey = 1\nset = { a = 1 }\n", "exactly one of row and key", 0, 0},
        {"[[table]]\nschema = \"test.mixed\"\nkey = \"vanilla:gamma\"\nset = { a = 1 }\n",
         "key vanilla:gamma is 7, past the 4 rows of test.mixed", 0, 0},
        {"[[table]]\nschema = \"test.mixed\"\nkey = \"vanilla:delta\"\nset = { a = 1 }\n",
         "'vanilla:delta' is not a name of thing", 0, 0},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\n", "needs set =", 0, 0},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\ncolour = 1\nset = { a = 1 }\n", "unknown key 'colour'", 0, 0},
        {"[[table]]\nschema = \"test.packed\"\nrow = 0\nset = { v = 1 }\n",
         "tables in pack entries are not supported yet", 0, 0},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { a = 1, nope = 2 }\n", "has no column 'nope'", 1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { a = 256, lo = 1 }\n", "a = 256 is out of range 0 to 255",
         1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { hi = 10, lo = 1 }\n", "hi = 10 is out of range 0 to 9", 1,
         1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { s = 40000, lo = 1 }\n",
         "s = 40000 is out of range -32768 to 32767", 1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { f = 2.5, lo = 1 }\n", "f = 2.5 is out of range", 1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { a = \"x\", lo = 1 }\n", "must be an integer", 1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { a = 1.5, lo = 1 }\n", "must be an integer", 1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { who = \"gear-luffy:boss\", lo = 1 }\n",
         "ids of mod content ('gear-luffy:') come with the registries in phase 4", 1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { who = \"gamma\", lo = 1 }\n",
         "must be \"vanilla:<name>\" or a number", 1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { h = 0x10000, lo = 1 }\n",
         "h = 0x10000 is out of range 0x0 to 0xFFFF", 1, 1},
        {"[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { a = 1 }\n[[table]]\nschema = \"test.mixed\"\nrow = 9\n"
         "set = { a = 1 }\n[[table]]\nschema = \"test.mixed\"\nrow = 1\nset = { a = 2 }\n",
         "row must be an integer", 2, 1},
        {"[[table]\n", "not valid TOML", 0, 0},
        {"[stuff]\n", "unknown key 'stuff'", 0, 0},
    };
    for (const Bad& item : bad) {
        std::vector<ReportLine> lines;
        const std::vector<PatchRow> parsed = ParsePatchFile(item.text, "patches/b.patch.toml", "mod-b", catalog, lines);
        Check(HasLine(lines, item.error), std::string("patch error '") + item.error + "'" + Dump(lines));
        Check(parsed.size() == item.rows && (parsed.empty() || parsed.front().cells.size() == item.cells),
              std::string("after '") + item.error + "': " + std::to_string(item.rows) + " row(s), " +
                  std::to_string(item.cells) + " cell(s) left");
        for (const ReportLine& line : lines) {
            Check(line.mod == "mod-b" && line.text.rfind("patches/b.patch.toml", 0) == 0,
                  "patch errors name the mod and file: " + line.text);
        }
    }

    // On the embedded schemas: the design's own examples.
    const Catalog& embedded = EmbeddedCatalog();
    std::vector<ReportLine> lines;
    const std::vector<PatchRow> examples = ParsePatchFile(R"(
[[table]]
schema = "arena.ladder"
row = 37
set = { character = "vanilla:krk", level = 60 }

[[table]]
schema = "stage.music"
key = "vanilla:arb_a"
set = { track = "vanilla:bgm_tours" }

[[table]]
schema = "stage.music"
key = "vanilla:arb_0"
set = { track = 0x80BD }

[[table]]
schema = "stage.music"
key = "vanilla:db0"
set = { track = 0x80BD }

[[table]]
schema = "stage.music"
row = 0
set = { track = 0x7000 }

[[table]]
schema = "arena.ladder"
row = 0
set = { special = 7, card_class = 6, costume = 5, character = 24, hp = 21 }
)",
                                                          "patches/x.patch.toml", "mod-x", embedded, lines);
    Check(examples.size() == 2, "two of the example rows apply" + Dump(lines));
    if (examples.size() == 2) {
        Check(examples[0].row == 37 && examples[0].cells.size() == 2 && examples[0].cells[0].bits == 13,
              "arena.ladder row 37: character krk = 13");
        Check(examples[1].row == 10 && examples[1].cells[0].bits == 0x80BF, "stage.music arb_a = row 10: 0x80BF");
    }
    Check(HasLine(lines, "'vanilla:arb_0' is not a name of stage"), "arb_0 is no stage code");
    Check(HasLine(lines, "key vanilla:db0 is 34, past the 34 rows of stage.music"), "db0 has no music row");
    Check(HasLine(lines, "stage.music track = 0x7000 is out of range 0x8000 to 0x9FFF"), "track range");
    for (const char* part : {"special = 7 is out of range 0 to 6", "card_class = 6 is out of range 0 to 5",
                             "costume = 5 is out of range 0 to 4", "character = 24 is out of range 0 to 23",
                             "hp = 21 is out of range 0 to 20"}) {
        Check(HasLine(lines, part), std::string("arena.ladder: ") + part);
    }
}

void MergeAndConflicts() {
    const Catalog catalog = TestCatalog();
    std::vector<ReportLine> report;
    std::vector<PatchRow> rows = ParsePatchFile(
        "[[table]]\nschema = \"test.mixed\"\nrow = 1\nset = { a = 10, h = 0x1111 }\n", "patches/a.patch.toml", "mod-a",
        catalog, report);
    std::vector<PatchRow> later = ParsePatchFile(
        "[[table]]\nschema = \"test.mixed\"\nkey = \"vanilla:alpha\"\nset = { a = 20 }\n"
        "[[table]]\nschema = \"test.mixed\"\nrow = 3\nset = { a = 30 }\n",
        "patches/b.patch.toml", "mod-b", catalog, report);
    rows.insert(rows.end(), later.begin(), later.end());
    Check(report.empty(), "merge input parses" + Dump(report));
    const MergeResult merged = Merge(rows, nullptr);
    Check(merged.report.empty(), "no merge report lines");
    Check(merged.patches.size() == 4, "four values set");
    if (merged.patches.size() == 4) {
        const TablePatch& first = merged.patches[0];
        const TablePatch& over = merged.patches[2];
        Check(first.schema == "test.mixed" && first.row == "1" && first.column == "a" && first.value == "10" &&
                  first.mod == "mod-a" && first.over == "vanilla",
              "mod-a's value replaces the game's");
        Check(merged.patches[1].value == "0x1111" && merged.patches[1].over == "vanilla", "a hex value");
        Check(over.row == "1 (`vanilla:alpha`)" && over.mod == "mod-b" && over.over == "mod-a" && over.value == "20",
              "mod-b's value over mod-a's (row 1 by key and by index is one cell)");
        Check(merged.patches[3].over == "vanilla", "another row is another cell");
    }
    Check(merged.cells.size() == 3, "three cells");
    if (merged.cells.size() == 3) {
        Check(merged.cells[0].row == 1 && merged.cells[0].column->name == "a" && merged.cells[0].bits == 20 &&
                  merged.cells[0].mod == "mod-b" && merged.cells[0].patches == std::vector<size_t>({0, 2}),
              "the later mod wins the cell");
        Check(merged.cells[1].column->name == "h" && merged.cells[1].mod == "mod-a", "mod-a keeps h");
    }

    // The same mod twice on one cell: the later row wins, and it names the mod itself as what it replaces.
    std::vector<PatchRow> twice = ParsePatchFile(
        "[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { a = 1 }\n[[table]]\nschema = \"test.mixed\"\nrow = 0\n"
        "set = { a = 2 }\n",
        "patches/t.patch.toml", "mod-t", catalog, report);
    const MergeResult again = Merge(twice, nullptr);
    Check(again.cells.size() == 1 && again.cells[0].bits == 2 && again.patches.size() == 2 &&
              again.patches[1].over == "mod-t",
          "one mod setting a cell twice");
}

void KeyColumn() {
    const Catalog catalog = TestCatalog();
    std::vector<ReportLine> report;
    std::vector<PatchRow> rows = ParsePatchFile(
        "[[table]]\nschema = \"test.keyed\"\nkey = \"vanilla:gamma\"\nset = { value = 500 }\n"
        "[[table]]\nschema = \"test.keyed\"\nkey = 2\nset = { value = 600 }\n"
        "[[table]]\nschema = \"test.keyed\"\nkey = \"vanilla:alpha\"\nset = { value = 700 }\n"
        "[[table]]\nschema = \"test.keyed\"\nkey = \"vanilla:beta\"\nset = { value = 800 }\n",
        "patches/k.patch.toml", "mod-k", catalog, report);
    Check(report.empty() && rows.size() == 4 && rows[0].row == -1 && rows[0].key == 7, "key-column rows parse");
    // Without guest RAM the rows wait: listed by key, no cells.
    const MergeResult waiting = Merge(rows, nullptr);
    Check(waiting.cells.empty() && waiting.patches.size() == 4 && waiting.patches[0].row == "key `vanilla:gamma`" &&
              waiting.patches[3].over == "mod-k",
          "key-column rows wait for guest RAM (vanilla:beta and 2 are one key)");
    // Rows of test.keyed: ids 1, 7, 2 at 0x80002000.
    BufferMemory memory(0x80002000u, 12);
    memory.Bytes()[0] = 1;
    memory.Bytes()[4] = 7;
    memory.Bytes()[8] = 2;
    const MergeResult merged = Merge(rows, &memory);
    Check(merged.report.empty(), "every key found" + Dump(merged.report));
    Check(merged.cells.size() == 3, "three cells");
    if (merged.cells.size() == 3) {
        Check(merged.cells[0].row == 1 && merged.cells[0].bits == 500, "gamma (7) is row 1");
        Check(merged.cells[1].row == 2 && merged.cells[1].bits == 800, "2 is row 2; beta (2) wins it");
        Check(merged.cells[2].row == 0 && merged.cells[2].bits == 700, "alpha (1) is row 0");
    }
    Check(merged.patches.size() == 4 && merged.patches[0].row == "1 (`vanilla:gamma`)", "resolved row text");
    memory.Bytes()[4] = 9;
    const MergeResult missing = Merge(rows, &memory);
    Check(missing.cells.size() == 2 && HasLine(missing.report, "no row of test.keyed has id = vanilla:gamma"),
          "a key no row holds is an error" + Dump(missing.report));
}

void ApplyToMemory() {
    const Catalog& catalog = EmbeddedCatalog();
    std::vector<ReportLine> report;
    std::vector<PatchRow> rows = ParsePatchFile(
        "[[table]]\nschema = \"stage.music\"\nkey = \"vanilla:fsm_a\"\nset = { track = \"vanilla:bgm_tours\" }\n"
        "[[table]]\nschema = \"arena.ladder\"\nrow = 0\nset = { costume = 3, special = 1 }\n",
        "patches/a.patch.toml", "mod-a", catalog, report);
    std::vector<PatchRow> later = ParsePatchFile(
        "[[table]]\nschema = \"stage.music\"\nrow = 11\nset = { track = 0x80BD }\n"
        "[[table]]\nschema = \"stage.music\"\nrow = 0\nset = { track = \"vanilla:bgm_onlytitle\" }\n",
        "patches/b.patch.toml", "mod-b", catalog, report);
    rows.insert(rows.end(), later.begin(), later.end());
    Check(report.empty(), "apply input parses" + Dump(report));

    // Guest RAM from 0x802EE000 to 0x802F0400 with the vanilla bytes of rows 0, 11 and ladder row 0.
    BufferMemory memory(0x802EE000u, 0x2400);
    auto at = [&](uint32_t address) -> uint8_t& { return memory.Bytes()[address - memory.Base()]; };
    at(0x802EE1B0) = 0x80, at(0x802EE1B1) = 0xA1;                    // fsm_a 0x80A1
    at(0x802EE1B0 + 22) = 0x80, at(0x802EE1B0 + 23) = 0x90;          // arb_b 0x8090
    const uint8_t ladder0[10] = {0x88, 0x23, 0x3C, 10, 10, 10, 10, 10, 10, 0x26};
    std::memcpy(&at(0x802EFCC0), ladder0, 10);

    MergeResult merged = Merge(rows, &memory);
    const ApplyResult applied = Apply(merged.cells, memory, merged.patches);
    Check(applied.report.empty(), "applied without errors" + Dump(applied.report));
    Check(applied.written == 4, "four cells written");
    const std::vector<std::string> expectLog = {
        "[mods] table stage.music row 0 track = 0x80AE (mod-b)",
        "[mods] table arena.ladder row 0 costume = 3 (mod-a)",
        "[mods] table arena.ladder row 0 special = 1 (mod-a)",
        "[mods] table stage.music row 11 track = 0x80BD (mod-b)",
    };
    Check(applied.log == expectLog, "the readback lines" + [&] {
        std::string text;
        for (const std::string& line : applied.log) text += "\n  " + line;
        return text;
    }());
    Check(at(0x802EE1B0) == 0x80 && at(0x802EE1B1) == 0xAE, "stage.music row 0 is 80 AE in guest RAM (big-endian)");
    Check(at(0x802EE1B0 + 22) == 0x80 && at(0x802EE1B0 + 23) == 0xBD, "row 11 is 80 BD");
    Check(at(0x802EFCC0) == 0x8B && at(0x802EFCC9) == 0x21 && at(0x802EFCC1) == 0x23,
          "ladder row 0: character 17 kept with costume 3 (0x8B), card class 1 kept with special 1 (0x21)");
    Check(merged.patches.size() == 5, "five values set");
    if (merged.patches.size() == 5) {
        Check(merged.patches[0].was == "0x80A1" && !merged.patches[0].applied && merged.patches[0].over == "vanilla",
              "fsm_a: the game's value 0x80A1, replaced by mod-b");
        Check(merged.patches[4].was == "0x80A1" && merged.patches[4].applied && merged.patches[4].over == "mod-a" &&
                  merged.patches[4].value == "`vanilla:bgm_onlytitle` (0x80AE)",
              "mod-b's fsm_a value is the one applied");
        Check(merged.patches[1].was == "0" && merged.patches[2].was == "6", "the ladder's game values");
        Check(merged.patches[3].was == "0x8090" && merged.patches[3].row == "11", "arb_b's game value");
    }

    // A cell outside guest RAM is an error and the others still apply.
    BufferMemory small(0x802EE1B0u, 4);
    MergeResult part = Merge(rows, &small);
    const ApplyResult partly = Apply(part.cells, small, part.patches);
    Check(partly.written == 1 && HasLine(partly.report, "is not in guest RAM; not written"),
          "cells outside guest RAM are refused" + Dump(partly.report));

    // Values of the other types read back as written.
    const Catalog test = TestCatalog();
    std::vector<PatchRow> mixed = ParsePatchFile(
        "[[table]]\nschema = \"test.mixed\"\nrow = 1\nset = { w = 0x12345678, s = -2, f = -1.25, hi = 5, lo = 6 }\n",
        "patches/m.patch.toml", "mod-m", test, report);
    BufferMemory ram(0x80001000u, 64);
    MergeResult m = Merge(mixed, &ram);
    const ApplyResult done = Apply(m.cells, ram, m.patches);
    const uint8_t* row1 = ram.Bytes().data() + 16;
    Check(done.report.empty() && row1[4] == 0x12 && row1[7] == 0x78 && row1[8] == 0xFF && row1[9] == 0xFE &&
              row1[12] == 0xBF && row1[13] == 0xA0 && row1[1] == 0x56,
          "u32, s16, f32 and two bit fields of one byte, big-endian");
    Check(done.log.size() == 5 && done.log[1] == "[mods] table test.mixed row 1 s = -2 (mod-m)" &&
              done.log[2] == "[mods] table test.mixed row 1 f = -1.25 (mod-m)",
          "signed and float readback lines");
}

void Collect() {
    const Catalog catalog = TestCatalog();
    const fs::path dir = g_base / "mod-c" / "patches";
    WriteFile(dir / "b.patch.toml", "[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { a = 2 }\n");
    WriteFile(dir / "a.patch.toml", "[[table]]\nschema = \"test.mixed\"\nrow = 0\nset = { a = 1 }\n");
    WriteFile(dir / "notes.txt", "x");
    WriteFile(dir / "sub" / "c.patch.toml", "x");
    std::vector<ReportLine> report;
    const std::vector<PatchRow> rows = CollectPatches(dir, "mod-c", catalog, report);
    Check(rows.size() == 2 && rows[0].file == "patches/a.patch.toml" && rows[1].file == "patches/b.patch.toml",
          "patch files in name order");
    Check(HasLine(report, "patches/notes.txt is not a *.patch.toml file", ReportLine::Level::Warning) &&
              HasLine(report, "patches/sub/: patches/ holds *.patch.toml files only", ReportLine::Level::Warning),
          "other files and folders are warnings" + Dump(report));
    std::vector<ReportLine> none;
    Check(CollectPatches(g_base / "absent", "mod-c", catalog, none).empty() && none.empty(), "no patches/ folder");
}

// ---- the DOL and the disc ----

struct Dol {
    std::vector<uint8_t> file;
    struct Section {
        uint32_t offset, address, size;
        bool text;
    };
    std::vector<Section> sections;
};

uint32_t Be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }

void DiscChecks() {
    Dol dol;
    dol.file = ReadFile(OPGA_TEST_DISC_DOL);
    if (dol.file.size() < 0x100) {
        std::printf("tables: no main.dol at %s; the DOL checks are skipped\n", OPGA_TEST_DISC_DOL);
        return;
    }
    for (uint32_t i = 0; i < 18; ++i) {
        const uint32_t offset = Be32(&dol.file[4 * i]), address = Be32(&dol.file[0x48 + 4 * i]),
                       size = Be32(&dol.file[0x90 + 4 * i]);
        if (size != 0) dol.sections.push_back({offset, address, size, i < 7});
    }
    // Guest RAM as the DOL loads it (MEM1 from 0x80000000).
    BufferMemory memory(0x80000000u, 24u << 20);
    for (const Dol::Section& section : dol.sections) {
        std::memcpy(memory.Bytes().data() + (section.address - 0x80000000u), dol.file.data() + section.offset,
                    section.size);
    }
    const Catalog& catalog = EmbeddedCatalog();
    for (const auto& [name, schema] : catalog.schemas) {
        bool inData = false;
        for (const Dol::Section& section : dol.sections) {
            if (!section.text && schema.address >= section.address &&
                uint64_t{schema.address} + uint64_t{schema.rowSize} * schema.rows <= uint64_t{section.address} + section.size) {
                inData = true;
            }
        }
        Check(inData, name + " lies inside one data section of main.dol");
    }
    const auto field = [&](const char* schemaName, int64_t row, const char* column) -> int64_t {
        const Schema* schema = catalog.FindSchema(schemaName);
        const Column* c = schema ? schema->FindColumn(column) : nullptr;
        const auto value = c ? ReadField(*schema, row, *c, memory) : std::nullopt;
        return value ? static_cast<int64_t>(*value) : -1;
    };
    uint8_t after[4] = {};
    // stage.music: 34 halfwords (vault entities/battle-flow-and-hud), then 0.
    Check(field("stage.music", 0, "track") == 0x80A1 && field("stage.music", 0x0E, "track") == 0x80B5 &&
              field("stage.music", 0x14, "track") == 0x8097 && field("stage.music", 0x17, "track") == 0x80B9 &&
              field("stage.music", 0x20, "track") == 0x80B9 && field("stage.music", 0x21, "track") == 0x80B7,
          "stage.music holds the vault's tracks");
    memory.Read(0x802EE1B0u + 2 * 34, after, 2);
    Check(after[0] == 0 && after[1] == 0, "stage.music ends after 34 rows");
    const Namespace* bgm = catalog.FindNamespace("bgm");
    for (int64_t row = 0; row < 34; ++row) {
        Check(bgm && !bgm->NameOf(field("stage.music", row, "track")).empty(),
              "the track of stage row " + std::to_string(row) + " has a bgm name");
    }
    // arena.ladder: row 0 = rank 1 (Trace), row 99 = rank 100 (vault entities/arena-mode).
    Check(field("arena.ladder", 0, "character") == 17 && field("arena.ladder", 0, "costume") == 0 &&
              field("arena.ladder", 0, "support") == 35 && field("arena.ladder", 0, "level") == 60 &&
              field("arena.ladder", 0, "itm") == 10 && field("arena.ladder", 0, "card_class") == 1 &&
              field("arena.ladder", 0, "special") == 6,
          "arena.ladder row 0 is rank 1: Trace, support 35, level 60, class 1, The Villainous");
    Check(field("arena.ladder", 1, "character") == 0 && field("arena.ladder", 1, "costume") == 2 &&
              field("arena.ladder", 1, "special") == 3,
          "arena.ladder row 1 is rank 2: Luffy costume 2, The Mercurial");
    Check(field("arena.ladder", 99, "character") == 3 && field("arena.ladder", 99, "level") == 10 &&
              field("arena.ladder", 99, "card_class") == 5,
          "arena.ladder row 99 is rank 100: Usopp, level 10, class 5");
    for (int64_t row = 0; row < 100; ++row) {
        for (const char* column : {"character", "costume", "level", "hp", "atk", "def", "spr", "spt", "itm",
                                   "card_class", "special"}) {
            const Schema* schema = catalog.FindSchema("arena.ladder");
            const Column* c = schema->FindColumn(column);
            const int64_t value = field("arena.ladder", row, column);
            Check(value >= static_cast<int64_t>(c->min.value_or(0)) && value <= static_cast<int64_t>(c->max.value_or(255)),
                  "arena.ladder row " + std::to_string(row) + " " + column + " lies in the schema's range");
        }
    }
    // character.start_stats / start_exp (vault references/character-ids).
    Check(field("character.start_stats", 0, "level") == 1 && field("character.start_stats", 0, "hp") == 1 &&
              field("character.start_stats", 16, "level") == 30 && field("character.start_stats", 16, "spr") == 9,
          "start stats: Luffy 1 / 1 0 0 0 0 0, Eneru 30 / 3 5 9 9 2 2");
    Check(field("character.start_exp", 0, "exp") == 300 && field("character.start_exp", 16, "exp") == 90000 &&
              field("character.start_exp", 23, "exp") == 14400,
          "start exp: Luffy 300, Eneru 90000, Zeff 14400");
    // The namespaces are the DOL's code tables.
    if (const Namespace* stage = catalog.FindNamespace("stage")) {
        for (const auto& [name, id] : stage->names) {
            char code[10] = {};
            memory.Read(0x802EF790u + 9 * static_cast<uint32_t>(id), reinterpret_cast<uint8_t*>(code), 9);
            Check(name == code, "stage " + std::to_string(id) + " is '" + code + "' in main.dol, not '" + name + "'");
        }
    }
    if (const Namespace* character = catalog.FindNamespace("character")) {
        for (const auto& [name, id] : character->names) {
            char code[5] = {};
            memory.Read(0x802EF490u + 4 * static_cast<uint32_t>(id), reinterpret_cast<uint8_t*>(code), 4);
            Check(name == code, "character " + std::to_string(id) + " is '" + code + "' in main.dol, not '" + name + "'");
        }
    }
    if (bgm) {
        // The 85 halfwords of the Music menu table 0x8031A9B8 are the bgm namespace's ids.
        std::vector<int64_t> menu, names;
        for (uint32_t i = 0; i < 85; ++i) {
            uint8_t id[2] = {};
            memory.Read(0x8031A9B8u + 2 * i, id, 2);
            menu.push_back(int64_t{id[0]} << 8 | id[1]);
        }
        for (const auto& [name, id] : bgm->names) names.push_back(id);
        std::sort(menu.begin(), menu.end());
        std::sort(names.begin(), names.end());
        Check(menu == names, "the bgm ids are the 85 tracks of the Music menu table 0x8031A9B8");
    }
    // Apply on the DOL image: the readback is the patched value, the neighbours are untouched.
    std::vector<ReportLine> report;
    std::vector<PatchRow> rows = ParsePatchFile(
        "[[table]]\nschema = \"stage.music\"\nkey = \"vanilla:fsm_a\"\nset = { track = \"vanilla:bgm_tours\" }\n",
        "patches/d.patch.toml", "mod-d", catalog, report);
    MergeResult merged = Merge(rows, &memory);
    const ApplyResult applied = Apply(merged.cells, memory, merged.patches);
    Check(applied.log == std::vector<std::string>({"[mods] table stage.music row 0 track = 0x80BF (mod-d)"}) &&
              merged.patches.size() == 1 && merged.patches[0].was == "0x80A1" &&
              field("stage.music", 1, "track") == 0x80A2,
          "stage.music fsm_a patched on the DOL image");

    // oga_bgm.afs: each bgm name is its entry's name in the name table (vault references/afs "Layout").
    const fs::path afs = fs::path(OPGA_TEST_DISC_FILES) / "oga_bgm.afs";
    std::ifstream stream(afs, std::ios::binary);
    if (!stream || !bgm) {
        std::printf("tables: no oga_bgm.afs at %s; the bgm name check is skipped\n", afs.string().c_str());
        return;
    }
    uint8_t head[8] = {};
    stream.read(reinterpret_cast<char*>(head), 8);
    const uint32_t count = uint32_t{head[4]} | uint32_t{head[5]} << 8 | uint32_t{head[6]} << 16 | uint32_t{head[7]} << 24;
    std::vector<uint8_t> table(8 * (count + 1));
    stream.read(reinterpret_cast<char*>(table.data()), static_cast<std::streamsize>(table.size()));
    const uint8_t* last = &table[8 * count];
    const uint32_t names = uint32_t{last[0]} | uint32_t{last[1]} << 8 | uint32_t{last[2]} << 16 | uint32_t{last[3]} << 24;
    for (const auto& [name, id] : bgm->names) {
        char record[0x30] = {};
        stream.seekg(names + 0x30 * static_cast<uint32_t>(id - 0x8000));
        stream.read(record, 0x30);
        size_t length = 0;
        while (length < 0x20 && record[length] != '\0') ++length;
        Check(name + ".adx" == std::string(record, length),
              "bgm " + name + " is entry " + std::to_string(id - 0x8000) + " of oga_bgm.afs");
    }
}

}  // namespace

int main() {
    std::error_code ec;
    g_base = fs::temp_directory_path(ec) / "opga_tables_tests";
    fs::remove_all(g_base, ec);
    fs::create_directories(g_base, ec);
    SchemaParse();
    Embedded();
    PatchParse();
    MergeAndConflicts();
    KeyColumn();
    ApplyToMemory();
    Collect();
    DiscChecks();
    fs::remove_all(g_base, ec);
    if (g_failures != 0) {
        std::fprintf(stderr, "%d table check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("tables: all checks passed\n");
    return 0;
}
