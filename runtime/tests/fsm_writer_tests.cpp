// The FSM node table writer, the range map and the composed oga2.apf (runtime/src/mods/{fsm_writer,composed_file,
// archive_compose}.cpp; docs/mod-system-phase2.md step 1). Synthetic archives always; the disc's oga2.apf when the
// extracted disc is there (OPGA_TEST_DISC_APF, default the workspace's data/extract/files/oga2.apf): its table rebuilt
// byte for byte (0xAC64 bytes, 1,418 nodes), and a composition over it read back with the ports of the walk 802520C0
// and the lookup 80252DD4. Without the disc those checks are skipped with a line saying so.
#include "mods/archive_compose.h"
#include "mods/composed_file.h"
#include "mods/fsm_writer.h"

#include "test_temp_dir.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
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

std::vector<uint8_t> ReadComposed(const ComposedFile& file, uint64_t offset, uint32_t length) {
    std::vector<uint8_t> out(length);
    ComposedReadError error;
    if (!file.Read(offset, length, out.data(), error)) {
        Check(false, "composed read at " + std::to_string(offset) + ": " + error.reason + " " + error.source);
        return {};
    }
    return out;
}

fs::path NewRoot(const std::string& name) {
    const fs::path root = g_base / name;
    test::RemoveTree(root);
    fs::create_directories(root);
    return root;
}

// ---- method 3: a test encoder for the commands of references/fsm "Method 3" ----

struct Lz3Writer {
    bool bigEndian = true;
    std::vector<uint8_t> out;
    size_t flagAt = 0;
    uint32_t flags = 0;
    int used = 0;

    Lz3Writer(bool be) : bigEndian(be) { Reserve(); }
    void Reserve() {
        flagAt = out.size();
        out.push_back(0);
        out.push_back(0);
        flags = 0;
        used = 0;
    }
    void Flush() {
        out[flagAt] = static_cast<uint8_t>(bigEndian ? flags >> 8 : flags);
        out[flagAt + 1] = static_cast<uint8_t>(bigEndian ? flags : flags >> 8);
    }
    // The decoder reads the next flag word as soon as the 16th bit is taken, before the command's data bytes.
    void Bit(uint32_t b) {
        flags |= (b & 1u) << used;
        if (++used == 16) {
            Flush();
            Reserve();
        }
    }
    void Literal(uint8_t value) {
        Bit(1);
        out.push_back(value);
    }
    void Short(uint8_t distance, int length) {  // 2-5
        Bit(0);
        Bit(0);
        Bit(static_cast<uint32_t>((length - 2) >> 1));
        Bit(static_cast<uint32_t>((length - 2) & 1));
        out.push_back(distance);
    }
    void Long(uint32_t distance, int length) {  // 3-9 in two bytes, else up to 256 with a third
        Bit(0);
        Bit(1);
        const uint8_t a = static_cast<uint8_t>(distance & 0xFF);
        const uint8_t b = static_cast<uint8_t>((distance >> 5) & 0xF8);
        if (length >= 3 && length <= 9) {
            out.push_back(a);
            out.push_back(static_cast<uint8_t>(b | (length - 2)));
        } else {
            out.push_back(a);
            out.push_back(b);
            out.push_back(static_cast<uint8_t>(length - 1));
        }
    }
    void Nop() {
        Bit(0);
        Bit(1);
        out.push_back(0);
        out.push_back(0);
        out.push_back(1);
    }
    std::vector<uint8_t> End() {
        Bit(0);
        Bit(1);
        out.push_back(0);
        out.push_back(0);
        out.push_back(0);
        Flush();
        return out;
    }
};

void Method3() {
    for (const bool be : {true, false}) {
        const std::string order = be ? "big-endian" : "little-endian";
        Lz3Writer w(be);
        std::vector<uint8_t> expect;
        const auto lit = [&](uint8_t v) {
            w.Literal(v);
            expect.push_back(v);
        };
        const auto copy = [&](uint32_t distance, int length) {
            for (int i = 0; i < length; ++i) expect.push_back(expect[expect.size() - distance]);
        };
        for (int i = 0; i < 20; ++i) lit(static_cast<uint8_t>('a' + i));  // crosses a flag word
        w.Short(3, 5);
        copy(3, 5);
        w.Long(20, 9);
        copy(20, 9);
        w.Nop();
        w.Long(1, 200);  // overlap repeats the last byte
        copy(1, 200);
        for (int i = 0; i < 300; ++i) lit(static_cast<uint8_t>(i * 7));
        w.Long(0x1FFF - 600, 256);
        // a distance past the output start reads the zeros of the 8 KiB window
        for (int i = 0; i < 256; ++i) {
            const int64_t at = static_cast<int64_t>(expect.size()) - (0x1FFF - 600);
            expect.push_back(at < 0 ? 0 : expect[static_cast<size_t>(at)]);
        }
        const std::vector<uint8_t> packed = w.End();
        std::vector<uint8_t> out;
        std::string error;
        Check(fsm::DecodeMethod3(packed.data(), packed.size(), expect.size(), be, out, &error) && out == expect,
              "method 3 (" + order + "): literals, short and long copies, x = 1, the window's zeros: " + error);
        Check(!fsm::DecodeMethod3(packed.data(), packed.size(), expect.size() + 1, be, out, &error),
              "method 3 (" + order + "): a wrong unpacked size is an error");
        Check(!fsm::DecodeMethod3(packed.data(), packed.size() / 2, expect.size(), be, out, &error),
              "method 3 (" + order + "): a truncated stream is an error");
        // As a chunk.
        std::vector<uint8_t> chunk = fsm::StoredChunk({}, be);
        chunk[1] = 3;
        const auto put32 = [&](size_t at, uint32_t v) {
            for (int i = 0; i < 4; ++i) chunk[at + i] = static_cast<uint8_t>(be ? v >> (24 - 8 * i) : v >> (8 * i));
        };
        put32(4, static_cast<uint32_t>(expect.size()));
        put32(8, static_cast<uint32_t>(packed.size()));
        chunk.insert(chunk.end(), packed.begin(), packed.end());
        Check(fsm::UnpackChunk(chunk.data(), chunk.size(), out, &error) && out == expect,
              "method 3 (" + order + ") through UnpackChunk: " + error);
    }
    std::vector<uint8_t> out;
    const std::vector<uint8_t> stored = fsm::StoredChunk(Bytes("stored bytes"));
    Check(fsm::UnpackChunk(stored.data(), stored.size(), out) && out == Bytes("stored bytes"), "method 0 chunk");
    std::vector<uint8_t> seven = stored;
    seven[1] = 7;
    std::string error;
    Check(!fsm::UnpackChunk(seven.data(), seven.size(), out, &error) && error.find("method 7") != std::string::npos,
          "a method 7 table is refused");
}

// ---- synthetic archives ----

fsm::DirNode* DirFor(fsm::Tree& tree, const std::string& path) {
    fsm::DirNode* dir = &tree.root;
    size_t start = 0;
    for (size_t slash = path.find('/'); slash != std::string::npos; slash = path.find('/', start)) {
        const std::string name = path.substr(start, slash - start);
        fsm::DirNode* next = nullptr;
        for (auto& child : dir->dirs) {
            if (child->name == name) next = child.get();
        }
        if (!next) {
            dir->dirs.push_back(std::make_unique<fsm::DirNode>());
            dir->dirs.back()->name = name;
            next = dir->dirs.back().get();
        }
        dir = next;
        start = slash + 1;
    }
    return dir;
}

// An outer archive (align 0x800, big-endian, u32 name offsets) with these files, data back to back in blocks.
fs::path WriteArchive(const fs::path& path, const std::vector<std::pair<std::string, std::string>>& entries) {
    fsm::Tree tree;
    uint32_t block = 0;
    std::vector<std::pair<uint32_t, std::string>> data;
    for (const auto& [name, content] : entries) {
        const size_t slash = name.rfind('/');
        fsm::DirNode* dir = DirFor(tree, slash == std::string::npos ? std::string() : name.substr(0, slash + 1));
        dir->files.push_back({name.substr(slash == std::string::npos ? 0 : slash + 1), 0, block,
                              static_cast<uint32_t>(content.size()), {}});
        data.push_back({block, content});
        block += static_cast<uint32_t>((content.size() + 0x7FF) / 0x800);
    }
    fsm::Header like;
    const auto table = fsm::WriteNodeTable(tree, true, 1);
    std::vector<uint8_t> bytes = fsm::WriteHead(*table, like);
    const size_t dataStart = bytes.size();
    for (const auto& [at, content] : data) {
        bytes.resize(std::max(bytes.size(), dataStart + at * 0x800), 0);
        bytes.insert(bytes.end(), content.begin(), content.end());
    }
    WriteFile(path, bytes);
    return path;
}

struct Loaded {
    fsm::Header header;
    std::vector<uint8_t> table;
    fsm::WalkResult walk;
};

// The game's view of a (composed) archive: header, the table chunk unpacked, the walk.
Loaded Load(const std::vector<uint8_t>& head) {
    Loaded loaded;
    std::string error;
    const auto header = fsm::ParseHeader(head.data(), head.size(), &error);
    Check(header.has_value(), "the header parses: " + error);
    if (!header) return loaded;
    loaded.header = *header;
    Check(head.size() >= header->TableStart() + header->tableSize, "the head holds the table chunk");
    Check(fsm::UnpackChunk(head.data() + header->TableStart(), head.size() - header->TableStart(), loaded.table, &error),
          "the table unpacks: " + error);
    loaded.walk = fsm::GameWalk(loaded.table, *header);
    Check(loaded.walk.ok, "the walk reads the table: " + loaded.walk.error);
    return loaded;
}

void Synthetic() {
    const fs::path root = NewRoot("synthetic");
    const fs::path apf = WriteArchive(root / "base.apf", {{"a.pac", "file a"},
                                                          {"B.PAC", "file b"},
                                                          {"X/c.pac", "file c"},
                                                          {"X/Y/d.pac", "file d"},
                                                          {"Z/e.pac", "file e"}});
    const std::vector<uint8_t> bytes = ReadFile(apf);
    Loaded loaded = Load(bytes);
    Check(loaded.header.files == 5 && loaded.header.directories == 4, "synthetic: 5 files, 4 directories");
    Check(loaded.header.DataStart() == 0x1000, "synthetic: the data area after one block of table");
    std::string error;
    const auto nodes = fsm::ParseNodes(loaded.table, loaded.header, &error);
    Check(nodes && nodes->size() == 9, "synthetic: nine nodes: " + error);
    if (nodes) {
        // root, a, B, X (next Z = 7), c, Y (next 0), d, Z (next 0), e
        Check((*nodes)[0].directory && (*nodes)[0].b == 4 && (*nodes)[3].directory && (*nodes)[3].a == 7 &&
                  (*nodes)[3].b == 2 && (*nodes)[5].a == 0 && (*nodes)[7].a == 0 && (*nodes)[8].name == "e.pac",
              "synthetic: files first, then subdirectories in pre-order, next-sibling indexes and counts");
        const auto tree = fsm::BuildTree(*nodes, 0, &error);
        Check(tree.has_value(), "synthetic: the tree builds: " + error);
        if (tree) {
            const auto again = fsm::WriteNodeTable(*tree, true, 1);
            Check(again && again->bytes == loaded.table, "synthetic: the table round-trips byte for byte");
        }
    }
    std::vector<std::string> paths;
    for (const fsm::ListEntry& e : loaded.walk.list) paths.push_back(e.path);
    // The walk recurses into the next sibling first: Z's files come before X's, X/Y's before X's.
    Check(paths == std::vector<std::string>{"a.pac", "b.pac", "z/e.pac", "x/c.pac", "x/y/d.pac"},
          "synthetic: the walk's list order (a later sibling's files before the directory's own)");
    Check(loaded.walk.maxDepth == 1, "synthetic: walk depth 1 (X -> Z)");
    const fsm::ListEntry* found = fsm::GameFind(loaded.walk.list, "X/Y/D.PAC");
    Check(found && found->size == 6, "synthetic: the lookup ignores case");
    if (found) {
        Check(ReadFile(apf, loaded.header.DataStart() + uint64_t{found->block} * 0x800, found->size) == Bytes("file d"),
              "synthetic: the entry's bytes at data + block * align");
    }
    Check(fsm::GameFind(loaded.walk.list, "x/d.pac") == nullptr, "synthetic: a missing path");

    // Sibling chains: each sibling before the current one costs one level.
    fsm::Tree chain;
    for (int i = 0; i < 40; ++i) {
        DirFor(chain, "d" + std::to_string(i) + "/")->files.push_back({"f", 0, 0, 1, {}});
    }
    const auto chainTable = fsm::WriteNodeTable(chain, true, 1);
    fsm::Header chainHeader;
    chainHeader.files = chainTable->files;
    chainHeader.directories = chainTable->directories;
    const fsm::WalkResult chainWalk = fsm::GameWalk(chainTable->bytes, chainHeader);
    Check(chainWalk.ok && chainWalk.maxDepth == 39 && chainWalk.list.size() == 40,
          "a chain of 40 sibling directories walks 39 levels deep");
    ApfLimits tight;
    tight.maxWalkDepth = 38;
    Check(!ApfTableProblems(chainWalk, 40, tight).empty(), "a walk deeper than the limit is a problem");
    Check(ApfTableProblems(chainWalk, 40, ApfLimits{}).empty(), "a 39-level walk is fine");
    Check(!ApfTableProblems(chainWalk, 41, ApfLimits{}).empty(), "a header count other than the walk's is a problem");

    // Duplicates (two names that differ in case) and long paths.
    fsm::Tree dup;
    dup.root.files.push_back({"SAME.PAC", 0, 0, 1, {}});
    dup.root.files.push_back({"same.pac", 0, 1, 1, {}});
    dup.root.files.push_back({std::string(64, 'x'), 0, 2, 1, {}});
    const auto dupTable = fsm::WriteNodeTable(dup, true, 1);
    fsm::Header dupHeader;
    dupHeader.files = dupTable->files;
    dupHeader.directories = dupTable->directories;
    const auto problems = ApfTableProblems(fsm::GameWalk(dupTable->bytes, dupHeader), 3, ApfLimits{});
    bool twice = false, longPath = false;
    for (const std::string& p : problems) {
        twice = twice || p.find("listed twice") != std::string::npos;
        longPath = longPath || p.find("64 characters") != std::string::npos;
    }
    Check(twice, "a path listed twice is a problem");
    Check(longPath, "a 64-character path is a problem");
    ApfLimits few;
    few.maxFiles = 2;
    Check(!ApfTableProblems(fsm::GameWalk(dupTable->bytes, dupHeader), 3, few).empty(), "more files than the limit");

    const ApfLimits defaults;
    Check(defaults.maxPathLength == 63 && defaults.maxFiles == 3762 && defaults.maxWalkDepth == 300 &&
              defaults.maxSize == 0x7FFFFFFF,
          "the default limits: 63 characters, 1,362 + 2,400 files, 300 levels, below 2 GiB");
}

void RangeMap() {
    const fs::path root = NewRoot("ranges");
    WriteFile(root / "a.bin", "AAAAAAAAAA");
    WriteFile(root / "b.bin", "0123456789");
    ComposedFile file;
    file.name = "test.bin";
    file.size = 40;
    file.files = {root / "a.bin", root / "b.bin"};
    file.blobs.push_back(std::make_shared<const std::vector<uint8_t>>(Bytes("mem")));
    file.mods = {"m"};
    file.ranges.push_back({20, 5, RangeSource::Mod, 1, 3, 0, "/b"});
    file.ranges.push_back({0, 4, RangeSource::Vanilla, 0, 0, -1, "/a"});
    file.ranges.push_back({4, 3, RangeSource::Memory, 0, 0, -1, "/head"});
    std::string error;
    Check(file.Finalize(&error), "range map: finalize: " + error);
    const std::vector<uint8_t> all = ReadComposed(file, 0, 48);
    std::vector<uint8_t> expect(48, 0);
    std::memcpy(expect.data(), "AAAAmem", 7);
    std::memcpy(expect.data() + 20, "34567", 5);
    Check(all == expect, "range map: ranges stitched, gaps and the part past the end zero");
    Check(ReadComposed(file, 22, 2) == Bytes("56"), "range map: a read inside one range");
    Check(file.RangeAt(10) == nullptr && file.RangeAt(21) && file.RangeAt(21)->label == "/b", "range map: RangeAt");
    Check(file.TakeFirstModRead(20) != nullptr && file.TakeFirstModRead(22) == nullptr,
          "range map: the first read of a mod range is reported once");
    Check(file.TakeFirstModRead(0) == nullptr, "range map: a vanilla range is never reported");
    Check(file.ModBytes() == 5, "range map: mod bytes");

    ComposedFile overlap;
    overlap.size = 10;
    overlap.files = {root / "a.bin"};
    overlap.ranges = {{0, 6, RangeSource::Vanilla, 0, 0, -1, ""}, {5, 2, RangeSource::Vanilla, 0, 0, -1, ""}};
    Check(!overlap.Finalize(&error), "range map: overlapping ranges are refused");
    ComposedFile past;
    past.size = 4;
    past.files = {root / "a.bin"};
    past.ranges = {{0, 6, RangeSource::Vanilla, 0, 0, -1, ""}};
    Check(!past.Finalize(&error), "range map: a range past the size is refused");
    ComposedFile missing;
    missing.size = 30;
    missing.files = {root / "gone.bin"};
    missing.ranges = {{0, 6, RangeSource::Mod, 0, 0, -1, ""}};
    Check(missing.Finalize(&error), "range map: a missing file is only found by a read");
    std::vector<uint8_t> out(6);
    ComposedReadError readError;
    Check(!missing.Read(0, 6, out.data(), readError) && !readError.reason.empty(), "range map: a failed read");
}

bool HasEntry(const ApfComposeResult& r, const std::string& path, const std::string& mod, const std::string& over) {
    for (const ArchiveEntry& e : r.entries) {
        if (e.path == path && e.mod == mod && e.over == over) return true;
    }
    return false;
}

bool HasLine(const ApfComposeResult& r, ReportLine::Level level, const std::string& part) {
    for (const ReportLine& line : r.report) {
        if (line.level == level && line.text.find(part) != std::string::npos) return true;
    }
    return false;
}

// The game's view of a composed file: the head read through the range map, then each listed path's bytes.
Loaded LoadComposed(const ComposedFile& file) {
    const std::vector<uint8_t> first = ReadComposed(file, 0, 0x20);
    std::string error;
    const auto header = fsm::ParseHeader(first.data(), first.size(), &error);
    if (!header) {
        Check(false, "composed: no header: " + error);
        return {};
    }
    return Load(ReadComposed(file, 0, static_cast<uint32_t>(header->DataStart())));
}

std::vector<uint8_t> EntryBytes(const ComposedFile& file, const Loaded& loaded, const std::string& path) {
    const fsm::ListEntry* entry = fsm::GameFind(loaded.walk.list, path);
    if (!entry) return Bytes("<not found>");
    return ReadComposed(file, loaded.header.DataStart() + uint64_t{entry->block} * loaded.header.align, entry->size);
}

void ComposeSynthetic() {
    const fs::path root = NewRoot("compose");
    const fs::path apf = WriteArchive(root / "base.apf", {{"main/base.pac", "vanilla base"},
                                                          {"chara/ace.pac", std::string(3000, 'c')},
                                                          {"buff/top.pac", "vanilla top"},
                                                          {"buff/bank.nxd", "slots"}});
    const fs::path a = root / "mods" / "a" / "files" / "oga2.apf";
    const fs::path b = root / "mods" / "b" / "files" / "oga2.apf";
    WriteFile(a / "MAIN" / "Base.pac", "base from a");
    WriteFile(a / "chara" / "zz_new_1p.pac", "new from a");
    WriteFile(a / "mods" / "demo" / "new_screen.pac", "screen from a");
    WriteFile(a / "buff" / "bank.nxd" / "3.pac", "slot");
    WriteFile(b / "main" / "base.pac", "base from b, longer than a's");
    WriteFile(b / "chara" / "ZZ_NEW_1P.PAC", "new from b");
    WriteFile(b / "MODS", "a file where an earlier mod made a folder");
    WriteFile(b / "buff" / "top.pac" / "x.bin", "x");

    ApfComposeInput input;
    input.base = apf;
    input.sources = {{"a", a}, {"b", b}};
    input.cacheDirectory = root / "cache";
    const ApfComposeResult r = ComposeApf(input);
    Check(r.file != nullptr && !r.refused, "compose: a composed file");
    if (!r.file) return;
    Check(HasEntry(r, "/main/base.pac", "a", "vanilla") && HasEntry(r, "/main/base.pac", "b", "a"),
          "compose: a replaces the archive's entry, b replaces a's");
    Check(HasEntry(r, "/chara/zz_new_1p.pac", "a", "") && HasEntry(r, "/chara/zz_new_1p.pac", "b", "a"),
          "compose: a new entry, and b over it");
    Check(HasEntry(r, "/mods/demo/new_screen.pac", "a", ""), "compose: a new entry in new directories");
    Check(r.entries.size() == 5, "compose: one row per mod file served");
    Check(r.replaced == 1 && r.added == 2 && r.files == 6 && r.directories == 6,
          "compose: 1 replaced, 2 added, 6 files, 6 directories");
    Check(HasLine(r, ReportLine::Level::Warning, "files/oga2.apf/buff/bank.nxd/: /buff/bank.nxd is not one of the five banks"),
          "compose: a folder over a .nxd that is not a bank (step 4 slot edits: opga_bank_compose_tests)");
    Check(HasLine(r, ReportLine::Level::Warning, "files/oga2.apf/MODS is a file, but oga2.apf has a folder /mods"),
          "compose: a file over a folder");
    Check(HasLine(r, ReportLine::Level::Warning, "files/oga2.apf/buff/top.pac/ is a folder"), "compose: a folder over a file");
    Check(r.head == ApfComposeResult::Head::Written && fs::exists(root / "cache" / kApfHeadFile) &&
              fs::exists(root / "cache" / kApfStampFile),
          "compose: the head and its stamp are written to the cache");

    const Loaded loaded = LoadComposed(*r.file);
    Check(loaded.header.files == 6 && loaded.walk.list.size() == 6, "compose: the walk lists the six files");
    Check(loaded.header.DataStart() == r.dataStart, "compose: the data area of the written header");
    Check(EntryBytes(*r.file, loaded, "main/base.pac") == Bytes("base from b, longer than a's"),
          "compose: the replaced entry reads the last mod's file");
    Check(EntryBytes(*r.file, loaded, "CHARA/zz_new_1p.pac") == Bytes("new from b"), "compose: the added entry");
    Check(EntryBytes(*r.file, loaded, "mods/demo/new_screen.pac") == Bytes("screen from a"), "compose: the new folder");
    Check(EntryBytes(*r.file, loaded, "chara/ace.pac") == Bytes(std::string(3000, 'c')) &&
              EntryBytes(*r.file, loaded, "buff/top.pac") == Bytes("vanilla top"),
          "compose: the unchanged entries keep their blocks");
    const fsm::ListEntry* added = fsm::GameFind(loaded.walk.list, "main/base.pac");
    Check(added && added->block == 5, "compose: the first changed entry gets the block after the vanilla data");
    const ComposedRange* range = r.file->RangeAt(r.dataStart + 5 * 0x800);
    Check(range && range->label == "/main/base.pac" && range->mod == 1 && r.file->mods[1] == "b",
          "compose: the range names the entry and its mod");

    // The cache: reused when it matches, written again when stale.
    const ApfComposeResult again = ComposeApf(input);
    Check(again.head == ApfComposeResult::Head::Reused, "compose: a second start reuses the cached head");
    Check(again.file && ReadComposed(*again.file, 0, static_cast<uint32_t>(again.dataStart)) ==
                            ReadFile(root / "cache" / kApfHeadFile),
          "compose: the head is served from the cache file");
    WriteFile(root / "cache" / kApfStampFile, "writer = 0\n");
    Check(ComposeApf(input).head == ApfComposeResult::Head::Written, "compose: another stamp rebuilds the head");
    WriteFile(root / "cache" / kApfHeadFile, "broken");
    Check(ComposeApf(input).head == ApfComposeResult::Head::Written, "compose: a changed head file is rebuilt");
    // A missing head: a second cache folder with the stamp and no head. Removing the head and at once writing the same
    // name can meet the delete-pending entry a scanner keeps while it holds the just-deleted file open (P246).
    ApfComposeInput headless = input;
    headless.cacheDirectory = root / "cache-headless";
    fs::create_directories(headless.cacheDirectory);
    fs::copy_file(root / "cache" / kApfStampFile, headless.cacheDirectory / kApfStampFile);
    Check(ComposeApf(headless).head == ApfComposeResult::Head::Written &&
              fs::exists(headless.cacheDirectory / kApfHeadFile),
          "compose: a missing head is rebuilt");
    ApfComposeInput memory = input;
    memory.cacheDirectory.clear();
    const ApfComposeResult inMemory = ComposeApf(memory);
    Check(inMemory.head == ApfComposeResult::Head::Memory && inMemory.file &&
              EntryBytes(*inMemory.file, LoadComposed(*inMemory.file), "main/base.pac") ==
                  Bytes("base from b, longer than a's"),
          "compose: without a cache folder the head is kept in memory");

    // Nothing to compose.
    ApfComposeInput none = input;
    none.sources = {{"c", root / "mods" / "c" / "files" / "oga2.apf"}};
    const ApfComposeResult empty = ComposeApf(none);
    Check(!empty.file && !empty.refused && empty.entries.empty(), "compose: no mod file, nothing composed");

    // The whole-file base of a mod.
    ApfComposeInput owned = input;
    owned.baseOwner = "whole";
    owned.sources = {{"b", b}};
    Check(HasEntry(ComposeApf(owned), "/main/base.pac", "b", "whole"), "compose: over a mod's whole archive");
}

void Limits() {
    const fs::path root = NewRoot("limits");
    const fs::path apf = WriteArchive(root / "base.apf", {{"main/base.pac", "vanilla"}});
    const auto compose = [&](const std::string& name, const std::vector<std::pair<std::string, std::string>>& files,
                             ApfLimits limits = {}) {
        const fs::path dir = root / name / "files" / "oga2.apf";
        for (const auto& [path, content] : files) WriteFile(dir / fs::path(std::u8string(path.begin(), path.end())), content);
        ApfComposeInput input;
        input.base = apf;
        input.sources = {{name, dir}};
        input.limits = limits;
        return ComposeApf(input);
    };
    const std::string p63 = "d/" + std::string(57, 'x') + ".pac";  // 63 characters
    const std::string p64 = "d/" + std::string(58, 'x') + ".pac";
    Check(compose("ok63", {{p63, "x"}}).file != nullptr, "limits: a 63-character path is composed");
    const ApfComposeResult long64 = compose("long64", {{p64, "x"}});
    Check(!long64.file && long64.refused && HasLine(long64, ReportLine::Level::Error, "64 characters, more than 63") &&
              HasLine(long64, ReportLine::Level::Error, "the disc's oga2.apf is served as it is"),
          "limits: a 64-character path refuses the set");
    const ApfComposeResult ascii = compose("ascii", {{"d/caf\xC3\xA9.pac", "x"}});
    Check(ascii.refused && HasLine(ascii, ReportLine::Level::Error, "printable ASCII"), "limits: a non-ASCII name");
    ApfLimits files;
    files.maxFiles = 3;
    Check(compose("three", {{"n/1", "1"}, {"n/2", "2"}}, files).file != nullptr, "limits: 3 files of 3");
    const ApfComposeResult four = compose("four", {{"n/1", "1"}, {"n/2", "2"}, {"n/3", "3"}}, files);
    Check(four.refused && HasLine(four, ReportLine::Level::Error, "4 files, more than the 3"), "limits: 4 files of 3");
    ApfLimits depth;
    depth.maxWalkDepth = 3;
    // root: main/ (vanilla), then s0..s3: the walk recurses main -> s0 -> s1 -> s2 -> s3.
    Check(compose("deep3", {{"s0/f", "1"}, {"s1/f", "1"}, {"s2/f", "1"}}, depth).file != nullptr,
          "limits: a walk 3 levels deep");
    const ApfComposeResult deep = compose("deep4", {{"s0/f", "1"}, {"s1/f", "1"}, {"s2/f", "1"}, {"s3/f", "1"}}, depth);
    Check(deep.refused && HasLine(deep, ReportLine::Level::Error, "4 levels deep, more than the 3"),
          "limits: a walk 4 levels deep");
    ApfLimits size;
    size.maxSize = 0x1801;  // head 0x1000 + the vanilla data's block + 1 byte
    Check(compose("small", {{"n/1", "1"}}, size).file != nullptr, "limits: a composed file at the size limit");
    const ApfComposeResult big = compose("big", {{"n/1", "1"}, {"n/2", "2"}}, size);
    Check(big.refused && HasLine(big, ReportLine::Level::Error, "more than 6145"), "limits: past the size limit");
}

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
        std::printf("fsm writer: no extracted disc at %s; the disc checks are skipped\n", apf.string().c_str());
        return;
    }
    const std::vector<uint8_t> head = ReadFile(apf, 0, 0x5800);
    std::string error;
    const auto header = fsm::ParseHeader(head.data(), head.size(), &error);
    Check(header && header->files == 1362 && header->directories == 56 && header->tableSize == 0x4D16 &&
              header->align == 0x800 && header->indexWidth == 1 && header->bigEndian,
          "disc: the header of oga2.apf (1,362 files, 56 directories, tableSize 0x4D16)");
    if (!header) return;
    Check(header->DataStart() == 0x5800, "disc: the data area at 0x5800");
    Check(head[header->TableStart() + 1] == 3, "disc: the node table is packed with method 3");
    std::vector<uint8_t> table;
    Check(fsm::UnpackChunk(head.data() + header->TableStart(), head.size() - header->TableStart(), table, &error) &&
              table.size() == 0xAC64,
          "disc: the node table unpacks to 0xAC64 bytes: " + error);
    const auto nodes = fsm::ParseNodes(table, *header, &error);
    Check(nodes && nodes->size() == 1418, "disc: 1,418 nodes");
    if (!nodes) return;
    Check((*nodes)[4].name == "ACE_00.PAC" && (*nodes)[4].a == 0x81 && (*nodes)[4].b == 0x20E9 &&
              (*nodes)[3].name == "ARENA" && (*nodes)[3].a == 0x4A && (*nodes)[3].b == 0x46,
          "disc: node 3 ARENA (next 0x4A, 0x46 children), node 4 ACE_00.PAC (block 0x81, size 0x20E9)");
    const auto tree = fsm::BuildTree(*nodes, header->keyWords, &error);
    Check(tree.has_value(), "disc: the tree builds: " + error);
    if (!tree) return;
    const auto rebuilt = fsm::WriteNodeTable(*tree, true, 1, &error);
    Check(rebuilt && rebuilt->bytes == table && rebuilt->files == 1362 && rebuilt->directories == 56,
          "disc: the rebuilt table is the vanilla unpacked table byte for byte");
    if (rebuilt && rebuilt->bytes != table) {
        size_t at = 0;
        while (at < std::min(rebuilt->bytes.size(), table.size()) && rebuilt->bytes[at] == table[at]) ++at;
        std::fprintf(stderr, "      first difference at 0x%zX (sizes 0x%zX / 0x%zX)\n", at, rebuilt->bytes.size(),
                     table.size());
    }
    const fsm::WalkResult walk = fsm::GameWalk(table, *header);
    size_t longest = 0;
    for (const fsm::ListEntry& e : walk.list) longest = std::max(longest, e.path.size());
    Check(walk.ok && walk.list.size() == 1362 && walk.maxDepth == 26 && longest == 46,
          "disc: the walk lists 1,362 files, recursion depth 26, longest path 46 characters");
    const fsm::ListEntry* ace = fsm::GameFind(walk.list, "ARENA/ACE_00.PAC");
    Check(ace && header->DataStart() + uint64_t{ace->block} * 0x800 == 0x46000, "disc: arena/ace_00.pac at 0x46000");
    Check(ApfTableProblems(walk, 1362, ApfLimits{}).empty(), "disc: the vanilla table is inside the limits");
    if (rebuilt) {
        const std::vector<uint8_t> stored = fsm::WriteHead(*rebuilt, *header);
        const Loaded loaded = Load(stored);
        Check(loaded.header.tableSize == 0xAC84 && loaded.header.DataStart() == 0xB800 && stored.size() == 0xB800,
              "disc: the stored head: tableSize 0xAC84, data area 0xB800");
        bool same = loaded.walk.list.size() == walk.list.size();
        for (size_t i = 0; same && i < walk.list.size(); ++i) {
            same = walk.list[i].path == loaded.walk.list[i].path && walk.list[i].block == loaded.walk.list[i].block &&
                   walk.list[i].size == loaded.walk.list[i].size;
        }
        Check(same, "disc: the stored head gives the same flat list");
    }

    // A composition over the disc: a replaced boot pack, a new pack in an existing folder, a new folder.
    const fs::path root = NewRoot("disc");
    const fs::path mod = root / "mods" / "m" / "files" / "oga2.apf";
    const std::vector<uint8_t> memorycard = ReadFile(apf, 0xD0BF000, 6417);
    std::vector<uint8_t> marked = memorycard;
    marked.resize(memorycard.size() + 0x800, 0xA5);
    WriteFile(mod / "MEMORYCARD" / "Memorycard_Eng.pac", marked);
    WriteFile(mod / "chara" / "zz_new_1p.pac", std::string(0x1234, 'z'));
    WriteFile(mod / "mods" / "demo" / "new_screen.pac", std::string(0x800, 's'));
    ApfComposeInput input;
    input.base = apf;
    input.sources = {{"m", mod}};
    input.cacheDirectory = root / "cache";
    const ApfComposeResult r = ComposeApf(input);
    Check(r.file && r.replaced == 1 && r.added == 2 && r.files == 1364 && r.directories == 58,
          "disc: composed with 1 replaced and 2 added (1,364 files, 58 directories)");
    if (!r.file) return;
    Check(HasEntry(r, "/memorycard/memorycard_eng.pac", "m", "vanilla") && HasEntry(r, "/chara/zz_new_1p.pac", "m", ""),
          "disc: the archive entries");
    const Loaded loaded = LoadComposed(*r.file);
    Check(loaded.walk.list.size() == 1364, "disc: the composed walk lists 1,364 files");
    const fsm::ListEntry* card = fsm::GameFind(loaded.walk.list, "memorycard/memorycard_eng.pac");
    Check(card && card->block == 0x31741 && card->size == marked.size(),
          "disc: the replaced entry at block 0x31741 (the end of the vanilla data) with the mod file's size");
    Check(EntryBytes(*r.file, loaded, "memorycard/memorycard_eng.pac") == marked, "disc: the replaced entry's bytes");
    Check(EntryBytes(*r.file, loaded, "chara/zz_new_1p.pac") == Bytes(std::string(0x1234, 'z')) &&
              EntryBytes(*r.file, loaded, "mods/demo/new_screen.pac") == Bytes(std::string(0x800, 's')),
          "disc: the added entries' bytes");
    for (const char* path : {"arena/ace_00.pac", "main/base.pac", "treasure/voice_zor.pac"}) {
        const fsm::ListEntry* vanilla = fsm::GameFind(walk.list, path);
        if (!vanilla) {
            Check(false, std::string("disc: no ") + path);
            continue;
        }
        Check(EntryBytes(*r.file, loaded, path) ==
                  ReadFile(apf, 0x5800 + uint64_t{vanilla->block} * 0x800, vanilla->size),
              std::string("disc: ") + path + " reads the vanilla bytes through the moved data area");
    }
    Check(r.file->size == r.dataStart + (uint64_t{0x31741} + 5 + 3) * 0x800 + 0x800 &&
              r.dataStart == 0xB800,
          "disc: the composed size (head 0xB800, the vanilla data, then 5 + 3 + 1 blocks of mod data)");
}

}  // namespace

int main() {
    std::error_code ec;
    g_base = test::RunTempDir("opga_fsm_writer_tests");
    test::RemoveTree(g_base);
    fs::create_directories(g_base, ec);
    Method3();
    Synthetic();
    RangeMap();
    ComposeSynthetic();
    Limits();
    Disc();
    test::RemoveTree(g_base);
    if (g_failures != 0) {
        std::fprintf(stderr, "%d fsm writer check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("fsm writer: all checks passed\n");
    return 0;
}
