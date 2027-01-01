// Pack entry edits (runtime/src/mods/pack_edit.cpp, archive_compose.cpp; docs/mod-system-phase2.md step 3).
// Synthetic packs always: pack.toml rows, add / replace / remove / patch, E3 merging and the overlap error, the
// developer's directory nodes kept, the method 7 decoder, the rebuilt pack as a replaced oga2.apf entry with its cache
// file. The disc's oga2.apf when the extracted disc is there (OPGA_TEST_DISC_APF, default the workspace's
// data/extract/files/oga2.apf): every entry of every pack unpacked (methods 0 / 3 / 7: 173 / 2,295 / 13,487, vault
// references/fsm "Chunk"), every pack rebuilt with no edit and read back entry for entry, a few packs (methods 0, 3,
// 7, both byte orders, align 0x20 and 0x800) compared unpacked, and the title-logo patch of buff/top_main.pac
// composed over the disc. Without the disc those checks are skipped with a line saying so.
#include "mods/archive_compose.h"
#include "mods/cache_file.h"
#include "mods/composed_file.h"
#include "mods/fsm_writer.h"
#include "mods/pack_edit.h"

#include "test_temp_dir.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace mods;

namespace {

int g_failures = 0;
fs::path g_base;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

std::vector<uint8_t> Bytes(const std::string& text) { return std::vector<uint8_t>(text.begin(), text.end()); }

void WriteFile(const fs::path& path, const std::vector<uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void WriteFile(const fs::path& path, const std::string& text) { WriteFile(path, Bytes(text)); }

std::vector<uint8_t> ReadFile(const fs::path& path, uint64_t offset = 0, uint64_t length = UINT64_MAX) {
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec || offset >= size) return {};
    const uint64_t take = std::min<uint64_t>(size - offset, length);
    std::vector<uint8_t> out(static_cast<size_t>(take));
    std::ifstream file(path, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(offset));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(take));
    return out;
}

fs::path NewRoot(const std::string& name) {
    const fs::path root = g_base / name;
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    return root;
}

bool HasLine(const std::vector<ReportLine>& lines, ReportLine::Level level, const std::string& part,
             const std::string& mod = "\x01") {
    for (const ReportLine& line : lines) {
        if (line.level == level && line.text.find(part) != std::string::npos && (mod == "\x01" || line.mod == mod)) {
            return true;
        }
    }
    return false;
}

void PrintLines(const std::vector<ReportLine>& lines) {
    for (const ReportLine& line : lines) {
        const char* level = line.level == ReportLine::Level::Error     ? "error"
                            : line.level == ReportLine::Level::Warning ? "warning"
                                                                       : "note";
        std::fprintf(stderr, "      %s %s: %s\n", level, line.mod.c_str(), line.text.c_str());
    }
}

// ---- synthetic chunks and packs ----

void Put32(std::vector<uint8_t>& out, size_t at, uint32_t value, bool bigEndian) {
    for (int i = 0; i < 4; ++i) out[at + i] = static_cast<uint8_t>(value >> (bigEndian ? 24 - 8 * i : 8 * i));
}

// A method 7 chunk: a zlib stream of stored deflate blocks (what a test can write without a deflater), and one with a
// fixed-Huffman block: "abcabcabc" as literals a, b, c and a match of length 6, distance 3.
std::vector<uint8_t> ZlibStored(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> z = {0x78, 0x01};
    size_t at = 0;
    do {
        const size_t n = std::min<size_t>(data.size() - at, 0xFFFF);
        const bool last = at + n == data.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<uint8_t>(n));
        z.push_back(static_cast<uint8_t>(n >> 8));
        z.push_back(static_cast<uint8_t>(~n));
        z.push_back(static_cast<uint8_t>(~n >> 8));
        z.insert(z.end(), data.begin() + static_cast<std::ptrdiff_t>(at), data.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
    } while (at < data.size());
    uint32_t a = 1, b = 0;
    for (const uint8_t byte : data) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    const uint32_t adler = (b << 16) | a;
    for (int i = 3; i >= 0; --i) z.push_back(static_cast<uint8_t>(adler >> (8 * i)));
    return z;
}

struct BitWriter {
    std::vector<uint8_t> out;
    int used = 8;
    void Bits(uint32_t value, int count) {  // LSB first
        for (int i = 0; i < count; ++i) {
            if (used == 8) {
                out.push_back(0);
                used = 0;
            }
            out.back() |= static_cast<uint8_t>(((value >> i) & 1) << used);
            ++used;
        }
    }
    void Code(uint32_t code, int length) {  // Huffman codes MSB first
        for (int i = length - 1; i >= 0; --i) Bits((code >> i) & 1, 1);
    }
};

std::vector<uint8_t> ZlibFixed() {
    BitWriter w;
    w.Bits(1, 1);  // last
    w.Bits(1, 2);  // fixed Huffman
    for (const char c : std::string("abc")) w.Code(0x30 + static_cast<uint8_t>(c), 8);  // literals 0-143: 0x30 + v
    w.Code(0b0000100, 7);  // length symbol 260 = length 6 (symbols 256-279: 7 bits from 0)
    w.Code(0b00010, 5);    // distance symbol 2 = distance 3
    w.Code(0, 7);          // end of block (256)
    std::vector<uint8_t> z = {0x78, 0x9C};
    z.insert(z.end(), w.out.begin(), w.out.end());
    const std::vector<uint8_t> data = Bytes("abcabcabc");
    uint32_t a = 1, b = 0;
    for (const uint8_t byte : data) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    const uint32_t adler = (b << 16) | a;
    for (int i = 3; i >= 0; --i) z.push_back(static_cast<uint8_t>(adler >> (8 * i)));
    return z;
}

std::vector<uint8_t> Chunk(uint8_t method, const std::vector<uint8_t>& packed, uint32_t unpacked, bool bigEndian) {
    std::vector<uint8_t> c(fsm::kChunkHeaderSize, 0xEE);  // the garbage of the packing tool after +0x0C
    c[0] = bigEndian ? 1 : 0;
    c[1] = method;
    c[2] = 0x00;
    c[3] = 0x42;
    Put32(c, 4, unpacked, bigEndian);
    Put32(c, 8, static_cast<uint32_t>(packed.size()), bigEndian);
    c.insert(c.end(), packed.begin(), packed.end());
    return c;
}

// A pack like the disc's: files first, then two developer directories (next 0), little-endian, align 0x20, u16 name
// offsets, five key words with key word 0 the method letter.
struct SyntheticEntry {
    std::string name;
    uint8_t method;  // 0 or 7
    std::vector<uint8_t> data;
    uint32_t type;
};

std::vector<uint8_t> SyntheticPack(const std::vector<SyntheticEntry>& entries, bool bigEndian = false,
                                   uint16_t align = 0x20) {
    pack::Pack p;
    p.header.bigEndian = bigEndian;
    p.header.align = align;
    p.header.indexWidth = 0;
    p.header.keyWords = 5;
    uint64_t serial = 1;
    for (const SyntheticEntry& e : entries) {
        pack::Item item;
        item.node.name = e.name;
        item.node.keys = {e.method == 7 ? 0x78u : 0x6Eu, e.type, 0, static_cast<uint32_t>(serial), 0};
        item.chunk = e.method == 7 ? Chunk(7, ZlibStored(e.data), static_cast<uint32_t>(e.data.size()), bigEndian)
                                   : Chunk(0, e.data, static_cast<uint32_t>(e.data.size()), bigEndian);
        item.serial = serial++;
        p.items.push_back(std::move(item));
    }
    for (const char* dir : {"PROJECT", "DATA_LNG"}) {
        pack::Item item;
        item.directory = true;
        item.node.directory = true;
        item.node.flags = fsm::kDirectoryFlag;
        item.node.b = 3;
        item.node.name = dir;
        item.serial = serial++;
        p.items.push_back(std::move(item));
    }
    std::string error;
    auto bytes = pack::WritePack(p, &error);
    Check(bytes.has_value(), "synthetic pack: " + error);
    return bytes ? *bytes : std::vector<uint8_t>{};
}

struct Unpacked {
    std::string name;
    std::vector<uint32_t> keys;
    std::vector<uint8_t> data;
    uint8_t method = 0;
};

std::vector<Unpacked> Entries(const std::vector<uint8_t>& bytes, std::vector<pack::Item>* dirs = nullptr) {
    std::vector<Unpacked> out;
    std::string error;
    const auto p = pack::ReadPack(bytes.data(), bytes.size(), &error);
    if (!p) {
        Check(false, "read pack: " + error);
        return out;
    }
    for (const pack::Item& item : p->items) {
        if (item.directory) {
            if (dirs) dirs->push_back(item);
            continue;
        }
        Unpacked u;
        u.name = item.node.name;
        u.keys = item.node.keys;
        u.method = pack::ItemMethod(item);
        if (!pack::UnpackItem(item, u.data, &error)) Check(false, "unpack " + item.node.name + ": " + error);
        out.push_back(std::move(u));
    }
    return out;
}

void Decoders() {
    std::vector<uint8_t> big(70000);
    for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i * 7 + (i >> 9));
    std::vector<uint8_t> out;
    std::string error;
    const auto stored = ZlibStored(big);
    Check(fsm::DecodeMethod7(stored.data(), stored.size(), big.size(), out, &error) && out == big,
          "method 7: two stored deflate blocks: " + error);
    const auto fixed = ZlibFixed();
    Check(fsm::DecodeMethod7(fixed.data(), fixed.size(), 9, out, &error) && out == Bytes("abcabcabc"),
          "method 7: a fixed-Huffman block with a match: " + error);
    auto bad = stored;
    bad.back() ^= 1;
    Check(!fsm::DecodeMethod7(bad.data(), bad.size(), big.size(), out, &error) && error.find("adler") != std::string::npos,
          "method 7: a wrong adler-32 is an error");
    Check(!fsm::DecodeMethod7(stored.data(), stored.size(), big.size() - 1, out, &error),
          "method 7: a wrong unpacked size is an error");
    const auto chunk = Chunk(7, fixed, 9, true);
    Check(fsm::UnpackChunk(chunk.data(), chunk.size(), out, &error) && out == Bytes("abcabcabc"),
          "method 7 through UnpackChunk: " + error);
}

// ---- pack.toml ----

void Toml() {
    std::vector<std::string> errors;
    const auto rows = ParsePackToml(R"(
[[entry]]
name = "a.bin"
op = "patch"
patch = [ { offset = 0x10, u16 = 0x1234 }, { offset = 0x20, bytes = "AB cd" }, { offset = 0x30, bytes = [1, 2], repeat = 3 },
          { offset = 0x40, u32 = 0xDEADBEEF }, { offset = 0x50, u8 = 7 } ]

[[entry]]
index = 2
op = "remove"

[[entry]]
name = "new.tpl"
op = "add"
type = 7
keys = [7, 0x30, 0, 12]
file = "new.tpl"
)",
                                    "t/pack.toml", errors);
    Check(errors.empty() && rows.size() == 3, "toml: three good rows");
    if (rows.size() == 3) {
        const auto& p = rows[0].patch;
        Check(rows[0].op == PackOp::Patch && p.size() == 5 && p[0].offset == 0x10 &&
                  p[0].bytes == std::vector<uint8_t>{0x12, 0x34} && p[1].bytes == std::vector<uint8_t>{0xAB, 0xCD} &&
                  p[2].bytes == std::vector<uint8_t>{1, 2, 1, 2, 1, 2} &&
                  p[3].bytes == std::vector<uint8_t>{0xDE, 0xAD, 0xBE, 0xEF} && p[4].bytes == std::vector<uint8_t>{7},
              "toml: patch values big-endian, bytes as hex and array, repeat");
        Check(rows[1].op == PackOp::Remove && rows[1].index == 2 && rows[1].name.empty(), "toml: remove by index");
        Check(rows[2].op == PackOp::Add && rows[2].type == 7u && rows[2].keys &&
                  *rows[2].keys == std::vector<uint32_t>{7, 0x30, 0, 12} && rows[2].file == "new.tpl",
              "toml: add with type, keys and file");
    }
    const auto bad = [&](const std::string& text, const std::string& part) {
        std::vector<std::string> e;
        const auto r = ParsePackToml(text, "b/pack.toml", e);
        bool found = false;
        for (const std::string& line : e) found = found || line.find(part) != std::string::npos;
        Check(r.empty() && found, "toml: refused (" + part + ")" + (e.empty() ? std::string(" - no error") : ": " + e.front()));
    };
    bad("[[entry]]\nname = \"a\"\nop = \"move\"\n", "op must be");
    bad("[[entry]]\nname = \"a\"\nindex = 1\nop = \"remove\"\n", "a name or an index");
    bad("[[entry]]\nop = \"remove\"\n", "a name or an index");
    bad("[[entry]]\nname = \"a\"\nop = \"replace\"\n", "needs a file");
    bad("[[entry]]\nname = \"a\"\nop = \"add\"\nfile = \"a\"\n", "needs a type or keys");
    bad("[[entry]]\nname = \"a\"\nop = \"patch\"\n", "needs patch");
    bad("[[entry]]\nname = \"a\"\nop = \"patch\"\npatch = [{ offset = 1 }]\n", "exactly one of");
    bad("[[entry]]\nname = \"a\"\nop = \"patch\"\npatch = [{ offset = 1, u8 = 256 }]\n", "u8 must be");
    bad("[[entry]]\nname = \"a\"\nop = \"patch\"\npatch = [{ offset = 1, bytes = \"ABC\" }]\n", "even");
    bad("[[entry]]\nname = \"a\"\nop = \"add\"\ntype = 7\nkeys = [8, 0, 0, 0]\nfile = \"a\"\n", "differs from key word 1");
    bad("[[entry]]\nname = \"a\"\nop = \"remove\"\ncolour = 1\n", "unknown key 'colour'");
    bad("[[entry]\nname = 1", "not valid TOML");
}

// ---- edits on a synthetic pack ----

PackLayer Layer(size_t layer, const std::string& id, const fs::path& folder, const std::string& toml) {
    WriteFile(folder / kPackTomlFile, toml);
    std::vector<ReportLine> report;
    auto files = CollectPackEdits(folder.parent_path(), id, report);
    Check(report.empty(), "collect " + id + ": no report lines");
    PrintLines(report);
    PackLayer out;
    out.layer = layer;
    out.id = id;
    for (PackEditFile& file : files) {
        if (file.toml == folder / kPackTomlFile) out.file = std::move(file);
    }
    return out;
}

void Edits() {
    const std::vector<uint8_t> big = Bytes(std::string(0x300, 'B'));
    const std::vector<uint8_t> base = SyntheticPack({{"A.BIN", 0, Bytes(std::string(0x40, 'a')), 0x24},
                                                     {"LOGO.GMF", 7, big, 1},
                                                     {"C.TPL", 7, Bytes("cccccccc"), 7}});
    std::vector<pack::Item> dirs;
    const auto vanilla = Entries(base, &dirs);
    Check(vanilla.size() == 3 && dirs.size() == 2 && vanilla[1].data == big && vanilla[1].method == 7,
          "edits: the synthetic pack reads (3 files, 2 directories)");

    // No edit: written back unchanged (directories kept, chunks byte for byte).
    {
        std::string error;
        const auto p = pack::ReadPack(base.data(), base.size(), &error);
        const auto again = p ? pack::WritePack(*p, &error) : std::nullopt;
        Check(again && *again == base, "edits: a pack rebuilt with no edit is the same bytes");
    }

    const fs::path root = NewRoot("edits");
    // Mod a: patch logo.gmf (method 7), replace a.bin, add new.tpl; mod b: patch logo.gmf elsewhere (merges), remove
    // c.tpl by index 2, and a patch that overlaps mod a's (refused, naming both).
    WriteFile(root / "a" / "p.pac" / "a.bin", std::string("replaced"));
    WriteFile(root / "a" / "p.pac" / "new.tpl", std::string("NEWTPL"));
    PackLayer a = Layer(0, "a", root / "a" / "p.pac", R"(
[[entry]]
name = "logo.gmf"
op = "patch"
patch = [ { offset = 0x10, bytes = "FFFF", repeat = 8 } ]

[[entry]]
name = "A.bin"
op = "replace"
file = "a.bin"

[[entry]]
name = "new.tpl"
op = "add"
keys = [7, 0x30, 0, 12]
file = "new.tpl"
)");
    PackLayer b = Layer(1, "b", root / "b" / "p.pac", R"(
[[entry]]
name = "logo.gmf"
op = "patch"
patch = [ { offset = 0x100, u32 = 0x01020304 } ]

[[entry]]
index = 2
op = "remove"

[[entry]]
index = 1
op = "patch"
patch = [ { offset = 0x1E, u16 = 0x4242 } ]
)");
    PackBuildInput input;
    input.pack = "/buff/p.pac";
    input.base = base;
    input.layers = {a, b};
    const PackBuildResult r = BuildPack(input);
    Check(r.bytes.has_value(), "edits: the pack is rebuilt");
    PrintLines(r.report);
    Check(HasLine(r.report, ReportLine::Level::Error, "mods 'a' and 'b' conflict", "b") &&
              HasLine(r.report, ReportLine::Level::Error, "overlaps 0x10-0x1F patched by mod 'a'"),
          "edits: an overlapping patch of a second mod is an error naming both mods");
    Check(r.edits.size() == 5 && r.mods == std::vector<std::string>{"a", "b"} && r.lastLayer == 1,
          "edits: five operations applied, by a and b");
    if (!r.bytes) return;
    dirs.clear();
    const auto edited = Entries(*r.bytes, &dirs);
    Check(dirs.size() == 2 && dirs[0].node.name == "PROJECT" && dirs[1].node.name == "DATA_LNG" && dirs[0].node.b == 3,
          "edits: the developer's directory nodes are kept, after the files");
    Check(edited.size() == 3, "edits: 3 + 1 - 1 entries");
    if (edited.size() == 3) {
        Check(edited[0].name == "A.BIN" && edited[0].data == Bytes("replaced") && edited[0].method == 0 &&
                  edited[0].keys[0] == 0x6E && edited[0].keys[1] == 0x24 && edited[0].keys[3] == 1,
              "edits: a.bin replaced, stored, its key words carried over, key word 0 'n'");
        std::vector<uint8_t> logo = big;
        for (size_t i = 0x10; i < 0x20; ++i) logo[i] = 0xFF;
        logo[0x100] = 1, logo[0x101] = 2, logo[0x102] = 3, logo[0x103] = 4;
        Check(edited[1].name == "LOGO.GMF" && edited[1].data == logo && edited[1].method == 0 &&
                  edited[1].keys[0] == 0x6E && edited[1].keys[1] == 1,
              "edits: logo.gmf patched by both mods (ranges merged), stored with method 0");
        Check(edited[2].name == "NEW.TPL" && edited[2].data == Bytes("NEWTPL") && edited[2].keys ==
                  std::vector<uint32_t>{0x6E, 7, 0x30, 0, 12},
              "edits: new.tpl added after the last file with key words 1-4 from the row");
    }
    bool removedRow = false, addRow = false;
    for (const PackEdit& e : r.edits) {
        removedRow = removedRow || (e.op == "remove" && e.entry == "c.tpl" && e.index == 2 && e.mod == "b");
        addRow = addRow || (e.op == "add" && e.entry == "new.tpl" && e.index == 3 && e.mod == "a");
    }
    Check(removedRow && addRow, "edits: the report rows of the remove (index 2, mod b) and the add (index 3, mod a)");

    // Indexes name the pack as the earlier mods left it; a mod's own remove does not shift its indexes.
    PackLayer c = Layer(0, "c", root / "c" / "p.pac", R"(
[[entry]]
index = 0
op = "remove"

[[entry]]
index = 1
op = "patch"
patch = [ { offset = 0, u8 = 0x5A } ]
)");
    PackLayer d = Layer(1, "d", root / "d" / "p.pac", R"(
[[entry]]
index = 0
op = "patch"
patch = [ { offset = 1, u8 = 0x5B } ]

[[entry]]
name = "c.tpl"
op = "replace"
file = "missing.bin"

[[entry]]
name = "nope.bin"
op = "remove"

[[entry]]
name = "C.TPL"
op = "patch"
patch = [ { offset = 8, u8 = 1 } ]

[[entry]]
name = "c.tpl"
op = "add"
type = 7
file = "x"
)");
    input.layers = {c, d};
    const PackBuildResult r2 = BuildPack(input);
    PrintLines(r2.report);
    const auto e2 = r2.bytes ? Entries(*r2.bytes) : std::vector<Unpacked>{};
    Check(e2.size() == 2 && e2[0].name == "LOGO.GMF" && e2[0].data[0] == 0x5A && e2[0].data[1] == 0x5B,
          "indexes: c removes entry 0 and patches entry 1 (logo.gmf); d's index 0 is logo.gmf");
    Check(HasLine(r2.report, ReportLine::Level::Error, "missing.bin cannot be read", "d") &&
              HasLine(r2.report, ReportLine::Level::Error, "has no entry nope.bin", "d") &&
              HasLine(r2.report, ReportLine::Level::Error, "runs past the 0x8 bytes of c.tpl", "d") &&
              HasLine(r2.report, ReportLine::Level::Error, "already has an entry c.tpl", "d"),
          "rows that cannot apply are errors and skipped");

    // A replace drops another mod's patch (warning); a big-endian pack with align 0x800 keeps its layout rules.
    PackLayer e = Layer(1, "e", root / "e" / "p.pac", "[[entry]]\nname = \"logo.gmf\"\nop = \"replace\"\nfile = \"r.bin\"\n");
    WriteFile(root / "e" / "p.pac" / "r.bin", std::string("R"));
    PackLayer f = Layer(0, "f", root / "f" / "p.pac",
                        "[[entry]]\nname = \"logo.gmf\"\nop = \"patch\"\npatch = [{ offset = 0, u8 = 1 }]\n");
    input.layers = {f, e};
    const PackBuildResult r3 = BuildPack(input);
    Check(HasLine(r3.report, ReportLine::Level::Warning, "which mod 'f' patched; its patch is dropped", "e"),
          "a replace of a patched entry drops the other mod's patch with a warning");

    const std::vector<uint8_t> bigPack =
        SyntheticPack({{"X.BIN", 7, Bytes(std::string(0x900, 'x')), 0x21}, {"Y.BIN", 0, Bytes("yy"), 0x22}}, true, 0x800);
    PackBuildInput bigInput;
    bigInput.pack = "/chara/x.pac";
    bigInput.base = bigPack;
    bigInput.baseOwner = "whole";
    bigInput.layers = {Layer(2, "g", root / "g" / "x.pac",
                             "[[entry]]\nname = \"x.bin\"\nop = \"patch\"\npatch = [{ offset = 0x8FF, u8 = 0 }]\n")};
    const PackBuildResult r4 = BuildPack(bigInput);
    Check(r4.bytes.has_value() && r4.edits.size() == 1 &&
              r4.edits[0].detail.find("over the whole pack of mod 'whole'") != std::string::npos,
          "a pack edit over a mod's whole pack says so");
    if (r4.bytes) {
        std::string error;
        const auto header = fsm::ParseHeader(r4.bytes->data(), r4.bytes->size(), &error);
        const auto entries = Entries(*r4.bytes);
        Check(header && header->bigEndian && header->align == 0x800 && header->DataStart() % 0x800 == 0 &&
                  entries.size() == 2 && entries[0].data.size() == 0x900 && entries[0].data[0x8FF] == 0 &&
                  (*r4.bytes)[header->DataStart()] == 1,
              "a big-endian pack with align 0x800: the header, the data area and the chunk byte order kept");
    }
}

// ---- the rebuilt pack inside a composed archive ----

std::vector<uint8_t> Outer(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files) {
    fsm::Tree tree;
    std::vector<std::vector<uint8_t>> data;
    uint32_t block = 0;
    for (const auto& [path, bytes] : files) {
        const size_t slash = path.find('/');
        fsm::DirNode* dir = &tree.root;
        if (slash != std::string::npos) {
            const std::string name = path.substr(0, slash);
            fsm::DirNode* found = nullptr;
            for (auto& child : tree.root.dirs) {
                if (child->name == name) found = child.get();
            }
            if (!found) {
                tree.root.dirs.push_back(std::make_unique<fsm::DirNode>());
                found = tree.root.dirs.back().get();
                found->name = name;
            }
            dir = found;
        }
        dir->files.push_back({path.substr(slash + 1), 0, block, static_cast<uint32_t>(bytes.size()), {}});
        block += static_cast<uint32_t>((bytes.size() + 0x7FF) / 0x800);
    }
    const auto table = fsm::WriteNodeTable(tree, true, 1);
    fsm::Header like;
    std::vector<uint8_t> out = fsm::WriteHead(*table, like);
    const size_t dataStart = out.size();
    // Each file at its block (files in order: the blocks above follow the argument order).
    uint32_t at = 0;
    for (const auto& [path, bytes] : files) {
        out.resize(dataStart + size_t{at} * 0x800, 0);
        out.insert(out.end(), bytes.begin(), bytes.end());
        at += static_cast<uint32_t>((bytes.size() + 0x7FF) / 0x800);
    }
    return out;
}

std::vector<uint8_t> ComposedEntry(const ComposedFile& file, const std::string& path) {
    std::vector<uint8_t> head(0x800);
    ComposedReadError error;
    if (!file.Read(0, 0x800, head.data(), error)) return {};
    const auto header = fsm::ParseHeader(head.data(), head.size());
    if (!header) return {};
    std::vector<uint8_t> chunk(header->tableSize);
    if (!file.Read(header->TableStart(), header->tableSize, chunk.data(), error)) return {};
    std::vector<uint8_t> table;
    if (!fsm::UnpackChunk(chunk.data(), chunk.size(), table)) return {};
    const fsm::WalkResult walk = fsm::GameWalk(table, *header);
    const fsm::ListEntry* entry = fsm::GameFind(walk.list, path);
    if (!entry) return {};
    std::vector<uint8_t> out(entry->size);
    if (!file.Read(header->DataStart() + uint64_t{entry->block} * header->align, entry->size, out.data(), error)) return {};
    return out;
}

void Compose() {
    const fs::path root = NewRoot("compose");
    const std::vector<uint8_t> pac = SyntheticPack({{"A.BIN", 0, Bytes(std::string(0x40, 'a')), 0x24},
                                                    {"LOGO.GMF", 7, Bytes(std::string(0x300, 'B')), 1}});
    const fs::path apf = root / "oga2.apf";
    WriteFile(apf, Outer({{"BUFF/TOP_MAIN.PAC", pac}, {"MAIN/BASE.PAC", Bytes(std::string(0x900, 'm'))}}));
    WriteFile(root / "m1" / "packs" / "oga2.apf" / "buff" / "top_main.pac" / kPackTomlFile,
              std::string("[[entry]]\nname = \"logo.gmf\"\nop = \"patch\"\npatch = [{ offset = 0, bytes = \"FFFF\", repeat = 4 }]\n"));
    ApfComposeInput input;
    input.base = apf;
    input.sources = {{"m1", {}, root / "m1" / "packs" / "oga2.apf"}};
    input.cacheDirectory = root / "cache";
    const ApfComposeResult r = ComposeApf(input);
    PrintLines(r.report);
    Check(r.file && r.replaced == 1 && r.added == 0 && r.packs.size() == 1 && r.packEdits.size() == 1,
          "compose: a pack.toml alone composes oga2.apf with one rebuilt pack");
    if (!r.file) return;
    Check(r.packEdits[0].pack == "/buff/top_main.pac" && r.packEdits[0].entry == "logo.gmf" &&
              r.packEdits[0].op == "patch" && r.packEdits[0].mod == "m1" && r.packEdits[0].index == 1,
          "compose: the pack edit row");
    bool row = false;
    for (const ArchiveEntry& e : r.entries) row = row || (e.path == "/buff/top_main.pac" && e.mod == "m1" && e.over == "vanilla");
    Check(row, "compose: the rebuilt pack is an archive entry over the archive's");
    const fs::path cached = root / "cache" / "packs" / "buff" / "top_main.pac";
    Check(fs::exists(cached) && fs::exists(fs::path(cached).concat(".stamp")) &&
              std::string(r.packs[0].stored) == "written to the set's cache",
          "compose: the rebuilt pack and its stamp in the set's cache");
    const std::vector<uint8_t> served = ComposedEntry(*r.file, "buff/top_main.pac");
    Check(!served.empty() && served == ReadFile(cached), "compose: the composed entry reads the cached pack");
    const auto entries = Entries(served);
    Check(entries.size() == 2 && entries[1].data[0] == 0xFF && entries[1].data[7] == 0xFF && entries[1].data[8] == 'B' &&
              entries[0].data == Bytes(std::string(0x40, 'a')),
          "compose: logo.gmf patched in the served pack, a.bin unchanged");
    const auto* range = r.file->RangeAt(r.dataStart + 0x800 * 3);
    Check(range && range->source == RangeSource::Cache && range->mod == 0 && range->label == "/buff/top_main.pac",
          "compose: the pack's range is a cache range owned by m1");
    const ApfComposeResult again = ComposeApf(input);
    Check(again.file && again.packs.size() == 1 && std::string(again.packs[0].stored) == "reused from the set's cache",
          "compose: a second start reuses the cached pack");

    // A later mod's whole pack, then a pack.toml of the same mod on top of it; an earlier mod's pack.toml is not applied.
    const std::vector<uint8_t> whole = SyntheticPack({{"LOGO.GMF", 0, Bytes(std::string(0x20, 'W')), 1}});
    WriteFile(root / "m2" / "files" / "oga2.apf" / "BUFF" / "top_main.pac", whole);
    WriteFile(root / "m3" / "packs" / "oga2.apf" / "buff" / "TOP_MAIN.PAC" / kPackTomlFile,
              std::string("[[entry]]\nname = \"logo.gmf\"\nop = \"patch\"\npatch = [{ offset = 0x1F, u8 = 0x33 }]\n"));
    input.sources = {{"m1", {}, root / "m1" / "packs" / "oga2.apf"},
                     {"m2", root / "m2" / "files" / "oga2.apf", {}},
                     {"m3", {}, root / "m3" / "packs" / "oga2.apf"}};
    input.cacheDirectory.clear();
    const ApfComposeResult layered = ComposeApf(input);
    PrintLines(layered.report);
    Check(layered.file && HasLine(layered.report, ReportLine::Level::Warning,
                                  "is not applied: mod 'm2', later in the load order, replaces the whole pack", "m1"),
          "layers: m1's pack.toml is not applied under m2's whole pack");
    Check(layered.packEdits.size() == 1 && layered.packEdits[0].mod == "m3" &&
              layered.packEdits[0].detail.find("over the whole pack of mod 'm2'") != std::string::npos,
          "layers: m3 edits m2's whole pack, and the row says so");
    if (layered.file) {
        const auto e = Entries(ComposedEntry(*layered.file, "buff/top_main.pac"));
        Check(e.size() == 1 && e[0].data.size() == 0x20 && e[0].data[0x1F] == 0x33 && e[0].data[0] == 'W',
              "layers: the served pack is m2's with m3's patch (from memory without a cache)");
        bool m2 = false, m3 = false;
        for (const ArchiveEntry& a : layered.entries) {
            m2 = m2 || (a.path == "/buff/top_main.pac" && a.mod == "m2" && a.over == "vanilla");
            m3 = m3 || (a.path == "/buff/top_main.pac" && a.mod == "m3" && a.over == "m2");
        }
        Check(m2 && m3, "layers: archive entries m2 over the archive, m3 over m2");
    }

    // A pack.toml for a pack the archive does not have, and one at the top of packs/oga2.apf/.
    WriteFile(root / "m4" / "packs" / "oga2.apf" / "buff" / "nope.pac" / kPackTomlFile,
              std::string("[[entry]]\nname = \"x\"\nop = \"remove\"\n"));
    WriteFile(root / "m4" / "packs" / "oga2.apf" / kPackTomlFile, std::string(""));
    input.sources = {{"m4", {}, root / "m4" / "packs" / "oga2.apf"}};
    const ApfComposeResult none = ComposeApf(input);
    Check(!none.file && HasLine(none.report, ReportLine::Level::Warning, "has no pack /buff/nope.pac", "m4") &&
              HasLine(none.report, ReportLine::Level::Warning, "belongs in the folder of its pack", "m4"),
          "compose: a pack.toml for a missing pack and one outside a pack folder are warnings");
}

// ---- the files of an extended stage (phase 5 step 2, ApfStageFile) ----

void StageFiles() {
    const fs::path root = NewRoot("stage");
    const std::vector<uint8_t> pac = SyntheticPack({{"ARB_A.OBJ_REG", 0, Bytes(std::string(0x40, 'r')), 0x2E},
                                                    {"ARB_FIELD.GMF", 7, Bytes(std::string(0x300, 'F')), 0x21}});
    const std::vector<uint8_t> sound = SyntheticPack({{"OGA2_ARB_A.HD", 0, Bytes(std::string(0x20, 'h')), 0x25}});
    const fs::path apf = root / "oga2.apf";
    WriteFile(apf, Outer({{"STAGE/ARB_A_0.PAC", pac}, {"STAGE/ARB_A_9.PAC", sound}}));
    const fs::path folder = root / "m" / "content" / "stages" / "docks";
    WriteFile(folder / "floor.pack.toml",
              std::string("[[entry]]\nname = \"arb_field.gmf\"\nop = \"patch\"\npatch = [{ offset = 0, bytes = \"F81FF81F00000000\", repeat = 2 }]\n"));
    WriteFile(folder / "missing.pack.toml", std::string("[[entry]]\nname = \"nothere.gmf\"\nop = \"patch\"\npatch = [{ offset = 0, u8 = 1 }]\n"));
    const std::vector<uint8_t> whole = SyntheticPack({{"OGA2_DOCKS.HD", 0, Bytes(std::string(0x30, 'w')), 0x25}});
    WriteFile(folder / "docks_9.pac", whole);
    // A mod's files/ layer names a canonical path too: the stage file replaces it (warning).
    WriteFile(root / "m" / "files" / "oga2.apf" / "stage" / "x41_0.pac", std::string("a loose file"));
    ApfSource source{"m", root / "m" / "files" / "oga2.apf", {}, {}};
    source.stageFiles = {
        {"stage/x40_0.pac", "m:docks", "files.main", {}, "stage/arb_a_0.pac", {}, folder / "floor.pack.toml", "docks files.main"},
        {"stage/x40_9.pac", "m:docks", "files.sound", folder / "docks_9.pac", {}, {}, {}, "docks files.sound"},
        {"stage/x41_0.pac", "m:copy", "files.main", {}, "stage/arb_a_0.pac", {}, {}, "copy files.main"},
        {"stage/x42_0.pac", "m:bad", "files.main", {}, "stage/arb_a_0.pac", {}, folder / "missing.pack.toml", "bad files.main"},
        {"stage/x43_0.pac", "m:nope", "files.main", {}, "stage/nope_0.pac", {}, {}, "nope files.main"},
    };
    ApfComposeInput input;
    input.base = apf;
    input.sources = {source};
    input.cacheDirectory = root / "cache";
    const ApfComposeResult r = ComposeApf(input);
    PrintLines(r.report);
    Check(r.file && r.stageFiles.size() == 5, "stage: oga2.apf composed with five stage file results");
    if (!r.file || r.stageFiles.size() != 5) return;
    Check(r.stageFiles[0].ok && r.stageFiles[0].operations == 1 && r.stageFiles[1].ok && r.stageFiles[1].size == whole.size() &&
              r.stageFiles[2].ok && r.stageFiles[2].size == pac.size() && !r.stageFiles[3].ok && !r.stageFiles[4].ok,
          "stage: a derived pack, a whole pack and a copy are served; a bad edit and a missing source are not");
    Check(r.stageFiles[3].why.find("0 of the 1 entry edit(s) of missing.pack.toml applied") != std::string::npos &&
              r.stageFiles[4].why == "oga2.apf has no pack /stage/nope_0.pac",
          "stage: the reasons (" + r.stageFiles[3].why + "; " + r.stageFiles[4].why + ")");
    Check(HasLine(r.report, ReportLine::Level::Error, "/stage/x42_0.pac of m:bad is not composed", "m") &&
              HasLine(r.report, ReportLine::Level::Warning, "is the canonical file of m:copy; it replaces the entry of m", "m"),
          "stage: the error of the bad edit and the warning over the loose file");
    const auto derived = Entries(ComposedEntry(*r.file, "stage/x40_0.pac"));
    Check(derived.size() == 2 && derived[0].data == Bytes(std::string(0x40, 'r')) && derived[1].data.size() == 0x300 &&
              derived[1].data[0] == 0xF8 && derived[1].data[1] == 0x1F && derived[1].data[7] == 0 && derived[1].data[15] == 0 &&
              derived[1].data[16] == 'F',
          "stage: the derived pack holds arb_a's entries with the field texture patched");
    Check(ComposedEntry(*r.file, "stage/x40_9.pac") == whole && ComposedEntry(*r.file, "stage/x41_0.pac") == pac &&
              ComposedEntry(*r.file, "stage/arb_a_0.pac") == pac && ComposedEntry(*r.file, "stage/x42_0.pac").empty(),
          "stage: the whole pack and the copy served under their names, arb_a_0 unchanged, x42 absent");
    Check(r.stageFiles[0].fnv == cache::Fnv1a64(ComposedEntry(*r.file, "stage/x40_0.pac")), "stage: the FNV of the served bytes");
    Check(fs::exists(root / "cache" / "packs" / "stage" / "x40_0.pac") && fs::exists(root / "cache" / "packs" / "stage" / "x40_0.pac.stamp"),
          "stage: the derived pack in the set's cache");
    bool added = false;
    for (const ArchiveEntry& e : r.entries) added = added || (e.path == "/stage/x40_0.pac" && e.mod == "m" && e.over.empty());
    Check(added && r.added == 3, "stage: the canonical files are new archive entries");
}

// ---- the disc ----

fs::path DiscApf() {
    if (const char* env = std::getenv("OPGA_TEST_DISC_APF")) return fs::path(env);
#ifdef OPGA_TEST_DISC_APF
    return fs::path(OPGA_TEST_DISC_APF);
#else
    return {};
#endif
}

void Disc() {
    const fs::path apf = DiscApf();
    std::error_code ec;
    if (apf.empty() || !fs::is_regular_file(apf, ec)) {
        std::printf("pack edit: no extracted disc at %s; the disc checks are skipped\n", apf.string().c_str());
        return;
    }
    const std::vector<uint8_t> head = ReadFile(apf, 0, 0x5800);
    std::string error;
    const auto header = fsm::ParseHeader(head.data(), head.size(), &error);
    std::vector<uint8_t> table;
    if (!header || !fsm::UnpackChunk(head.data() + header->TableStart(), head.size() - header->TableStart(), table)) {
        Check(false, "disc: the oga2.apf table");
        return;
    }
    const fsm::WalkResult walk = fsm::GameWalk(table, *header);
    Check(walk.ok && walk.list.size() == 1362, "disc: 1,362 files");

    // Every entry of every file (a .nxd as its first slot, like the vault's counts): unpacked with its method, and
    // every .pac rebuilt with no edit and read back entry for entry (names, key words, chunk bytes, directories).
    std::map<int, size_t> methods;
    size_t packs = 0, rebuilt = 0, entries = 0, unpackFailures = 0, roundFailures = 0, dirNodes = 0;
    std::ifstream file(apf, std::ios::binary);
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> out;
    for (const fsm::ListEntry& listed : walk.list) {
        bytes.resize(listed.size);
        file.seekg(static_cast<std::streamoff>(header->DataStart() + uint64_t{listed.block} * header->align));
        file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        const auto p = pack::ReadPack(bytes.data(), bytes.size(), &error);
        if (!p) {
            Check(false, "disc: " + listed.path + " reads as a pack: " + error);
            continue;
        }
        ++packs;
        for (const pack::Item& item : p->items) {
            if (item.directory) {
                ++dirNodes;
                continue;
            }
            ++entries;
            ++methods[pack::ItemMethod(item)];
            if (!pack::UnpackItem(item, out, &error)) {
                if (++unpackFailures <= 5) Check(false, "disc: " + listed.path + ":" + item.node.name + ": " + error);
            }
        }
        if (listed.path.size() > 4 && listed.path.compare(listed.path.size() - 4, 4, ".nxd") == 0) continue;
        const auto written = pack::WritePack(*p, &error);
        const auto back = written ? pack::ReadPack(written->data(), written->size(), &error) : std::nullopt;
        bool same = back && back->items.size() == p->items.size() && back->header.bigEndian == p->header.bigEndian &&
                    back->header.align == p->header.align && back->header.keyWords == p->header.keyWords &&
                    back->header.byte1 == p->header.byte1;
        for (size_t i = 0; same && i < p->items.size(); ++i) {
            const pack::Item& x = p->items[i];
            const pack::Item& y = back->items[i];
            same = x.directory == y.directory && x.node.name == y.node.name && x.node.flags == y.node.flags &&
                   x.node.keys == y.node.keys && x.chunk == y.chunk && (!x.directory || (x.node.a == y.node.a && x.node.b == y.node.b));
        }
        if (same) {
            ++rebuilt;
        } else if (++roundFailures <= 5) {
            Check(false, "disc: " + listed.path + " rebuilt with no edit does not read back the same: " + error);
        }
    }
    std::printf("pack edit: disc: %zu packs, %zu entries (method 0: %zu, 3: %zu, 7: %zu), %zu directory nodes; %zu packs "
                "rebuilt and read back\n",
                packs, entries, methods[0], methods[3], methods[7], dirNodes, rebuilt);
    Check(packs == 1362 && entries == 15955 && methods[0] == 173 && methods[3] == 2295 && methods[7] == 13487 &&
              unpackFailures == 0,
          "disc: 15,955 entries unpack (method 0: 173, 3: 2,295, 7: 13,487)");
    Check(rebuilt == 1357 && roundFailures == 0, "disc: the 1,357 .pac files rebuild and read back entry for entry");

    // A few packs compared unpacked after the rebuild: methods 7 (little-endian, align 0x20), 3 + 7 (big-endian,
    // align 0x800), 0, 0 + 3, 0 + 7, and a pack of directories only.
    for (const char* path : {"buff/top_main.pac", "chara/zor_4p_a.pac", "battle/1p.pac", "stage/arb_9.pac",
                             "chara/ace_1p_c.pac", "buff/char/char.pac"}) {
        const fsm::ListEntry* listed = fsm::GameFind(walk.list, path);
        if (!listed) {
            Check(false, std::string("disc: no ") + path);
            continue;
        }
        const std::vector<uint8_t> vanilla =
            ReadFile(apf, header->DataStart() + uint64_t{listed->block} * header->align, listed->size);
        std::vector<pack::Item> dirsBefore, dirsAfter;
        const auto before = Entries(vanilla, &dirsBefore);
        const auto p = pack::ReadPack(vanilla.data(), vanilla.size(), &error);
        const auto written = p ? pack::WritePack(*p, &error) : std::nullopt;
        const auto after = written ? Entries(*written, &dirsAfter) : std::vector<Unpacked>{};
        bool same = written.has_value() && before.size() == after.size() && dirsBefore.size() == dirsAfter.size();
        for (size_t i = 0; same && i < before.size(); ++i) {
            same = before[i].name == after[i].name && before[i].keys == after[i].keys && before[i].data == after[i].data &&
                   before[i].method == after[i].method;
        }
        for (size_t i = 0; same && i < dirsBefore.size(); ++i) same = dirsBefore[i].node.name == dirsAfter[i].node.name;
        Check(same, std::string("disc: ") + path + " rebuilt reads back entry for entry (names, key words, unpacked bytes)");
    }

    // The title-logo patch over the disc: buff/top_main.pac entry 19 logo.gmf, texture 4 of its .tpl at 0x1D00, the
    // 256x128 RGB5A3 logo, image data at 0x1D00 + 0x21320; four tile rows (16 texel rows) of 0xFFFF.
    const fsm::ListEntry* title = fsm::GameFind(walk.list, "buff/top_main.pac");
    if (!title) return;
    const std::vector<uint8_t> vanilla = ReadFile(apf, header->DataStart() + uint64_t{title->block} * header->align, title->size);
    const auto before = Entries(vanilla);
    if (before.size() != 37 || before[19].name != "LOGO.GMF") {
        Check(false, "disc: buff/top_main.pac has 37 entries, entry 19 logo.gmf");
        return;
    }
    const std::vector<uint8_t>& gmf = before[19].data;
    const auto u32 = [&](size_t at) {
        return (uint32_t{gmf[at]} << 24) | (uint32_t{gmf[at + 1]} << 16) | (uint32_t{gmf[at + 2]} << 8) | gmf[at + 3];
    };
    const size_t tpl = 0x1D00;
    const size_t image = tpl + u32(tpl + u32(tpl + 8) + 8 * 4);
    Check(before[19].method == 7 && before[19].keys[1] == 1 && u32(tpl) == 0x0020AF30 && u32(tpl + 4) == 15 &&
              image - tpl == 0x114 && u32(tpl + 0x114) == ((128u << 16) | 256u) && u32(tpl + 0x118) == 5 &&
              u32(tpl + 0x11C) == 0x21320,
          "disc: logo.gmf (method 7, type 1) holds a .tpl of 15 textures at 0x1D00; texture 4: 256x128 RGB5A3, data at "
          "+0x21320");
    const fs::path root = NewRoot("disc");
    WriteFile(root / "logo" / "packs" / "oga2.apf" / "BUFF" / "TOP_MAIN.PAC" / kPackTomlFile,
              std::string("[[entry]]\nname = \"logo.gmf\"\nop = \"patch\"\npatch = [{ offset = 0x23020, bytes = \"FFFF\", repeat = 4096 }]\n"));
    ApfComposeInput input;
    input.base = apf;
    input.sources = {{"logo", {}, root / "logo" / "packs" / "oga2.apf"}};
    input.cacheDirectory = root / "cache";
    const ApfComposeResult r = ComposeApf(input);
    PrintLines(r.report);
    Check(r.file && r.replaced == 1 && r.files == 1362 && r.packEdits.size() == 1 && r.packEdits[0].index == 19,
          "disc: oga2.apf composed with the rebuilt title pack");
    if (!r.file) return;
    const auto after = Entries(ComposedEntry(*r.file, "buff/top_main.pac"));
    bool same = after.size() == before.size();
    for (size_t i = 0; same && i < before.size(); ++i) {
        if (i == 19) continue;
        same = before[i].name == after[i].name && before[i].keys == after[i].keys && before[i].data == after[i].data;
    }
    Check(same, "disc: the other 36 entries of the title pack read back unchanged");
    if (after.size() == before.size()) {
        std::vector<uint8_t> want = gmf;
        std::fill(want.begin() + 0x23020, want.begin() + 0x23020 + 0x2000, 0xFF);
        Check(after[19].data == want && after[19].method == 0 && after[19].keys[0] == 0x6E && after[19].keys[1] == 1 &&
                  after[19].keys[2] == 0xC,
              "disc: logo.gmf is stored with the logo's first 0x2000 image bytes set to 0xFF");
    }
}

}  // namespace

int main() {
    std::error_code ec;
    g_base = test::RunTempDir("opga_pack_edit_tests");
    fs::remove_all(g_base, ec);
    fs::create_directories(g_base, ec);
    Decoders();
    Toml();
    Edits();
    Compose();
    StageFiles();
    Disc();
    fs::remove_all(g_base, ec);
    if (g_failures != 0) {
        std::fprintf(stderr, "%d pack edit check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("pack edit: all checks passed\n");
    return 0;
}
