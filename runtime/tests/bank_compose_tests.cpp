// .nxd bank slots (runtime/src/mods/bank_compose.cpp, archive_compose.cpp; docs/mod-system-phase2.md step 4).
// Synthetic always: slot file names, a synthetic buff/eventface.nxd (137 slots of 0x1800, the table's size) inside a
// synthetic oga2.apf: slot offsets, the zero padding after a short slot pack, appends by index and by name, a gap, a
// slot pack larger than the slot, a file that is no pack, two files of one mod naming one slot, conflicting
// replacements of two mods (the later wins, both reported), pack edits of slots with their cache files, a mod's whole
// .nxd under slot edits, and a bank whose size disagrees with the table. The disc's oga2.apf when the extracted disc is
// there (OPGA_TEST_DISC_APF, default the workspace's data/extract/files/oga2.apf): the five banks have the table's slot
// size and count (vault references/fsm "Bank files (.nxd)") with a pack at every slot, and slot 1 of each bank replaced
// by its slot 0 composes and reads back. Without the disc those checks are skipped with a line saying so.
#include "mods/archive_compose.h"
#include "mods/bank_compose.h"
#include "mods/cache_file.h"
#include "mods/composed_file.h"
#include "mods/fsm_writer.h"
#include "mods/pack_edit.h"

#include "test_temp_dir.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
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

void Put32(std::vector<uint8_t>& out, size_t at, uint32_t value, bool bigEndian) {
    for (int i = 0; i < 4; ++i) out[at + i] = static_cast<uint8_t>(value >> (bigEndian ? 24 - 8 * i : 8 * i));
}

// A pack of one stored entry FACE.TPL of `size` bytes of `fill` (big-endian, align 0x20, five key words).
std::vector<uint8_t> SlotPack(uint8_t fill, size_t size = 0x40) {
    pack::Pack p;
    p.header.bigEndian = true;
    p.header.align = 0x20;
    p.header.indexWidth = 0;
    p.header.keyWords = 5;
    pack::Item item;
    item.node.name = "FACE.TPL";
    item.node.keys = {0x6E, 7, 0, 1, 0};
    std::vector<uint8_t> chunk(fsm::kChunkHeaderSize, 0);
    chunk[0] = 1;
    chunk[1] = 0;
    Put32(chunk, 4, static_cast<uint32_t>(size), true);
    Put32(chunk, 8, static_cast<uint32_t>(size), true);
    chunk.insert(chunk.end(), size, fill);
    item.chunk = std::move(chunk);
    item.serial = 1;
    p.items.push_back(std::move(item));
    std::string error;
    auto bytes = pack::WritePack(p, &error);
    Check(bytes.has_value(), "slot pack: " + error);
    return bytes ? *bytes : std::vector<uint8_t>{};
}

// The unpacked FACE.TPL of a slot's bytes (padding after the pack allowed).
std::vector<uint8_t> SlotEntry(const std::vector<uint8_t>& slot) {
    std::string error;
    const auto p = pack::ReadPack(slot.data(), slot.size(), &error);
    if (!p || p->items.empty()) return {};
    std::vector<uint8_t> out;
    if (!pack::UnpackItem(p->items.front(), out, &error)) return {};
    return out;
}

// A bank of `slots` slots of 0x1800, slot i a pack whose entry is 0x40 bytes of i.
std::vector<uint8_t> Bank(uint32_t slots, uint32_t slotSize = 0x1800) {
    std::vector<uint8_t> out;
    for (uint32_t i = 0; i < slots; ++i) {
        std::vector<uint8_t> slot = SlotPack(static_cast<uint8_t>(i));
        slot.resize(slotSize, 0);
        out.insert(out.end(), slot.begin(), slot.end());
    }
    return out;
}

// An outer archive like the disc's: one level of folders, files on 0x800 blocks.
std::vector<uint8_t> Outer(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files) {
    fsm::Tree tree;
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
    uint32_t at = 0;
    for (const auto& [path, bytes] : files) {
        out.resize(dataStart + size_t{at} * 0x800, 0);
        out.insert(out.end(), bytes.begin(), bytes.end());
        at += static_cast<uint32_t>((bytes.size() + 0x7FF) / 0x800);
    }
    return out;
}

// Where an entry of a composed archive is, by the ports of the walk and the lookup: {offset, size}; size 0 if missing.
std::pair<uint64_t, uint32_t> Locate(const ComposedFile& file, const std::string& path) {
    std::vector<uint8_t> head(0x800);
    ComposedReadError error;
    if (!file.Read(0, 0x800, head.data(), error)) return {0, 0};
    const auto header = fsm::ParseHeader(head.data(), head.size());
    if (!header) return {0, 0};
    std::vector<uint8_t> chunk(header->tableSize);
    if (!file.Read(header->TableStart(), header->tableSize, chunk.data(), error)) return {0, 0};
    std::vector<uint8_t> table;
    if (!fsm::UnpackChunk(chunk.data(), chunk.size(), table)) return {0, 0};
    const fsm::WalkResult walk = fsm::GameWalk(table, *header);
    const fsm::ListEntry* entry = fsm::GameFind(walk.list, path);
    if (!entry) return {0, 0};
    return {header->DataStart() + uint64_t{entry->block} * header->align, entry->size};
}

std::vector<uint8_t> ReadComposed(const ComposedFile& file, uint64_t offset, uint32_t length) {
    std::vector<uint8_t> out(length);
    ComposedReadError error;
    if (!file.Read(offset, length, out.data(), error)) {
        Check(false, "composed read at " + std::to_string(offset) + ": " + error.reason);
        return {};
    }
    return out;
}

const ArchiveEntry* FindSlotRow(const std::vector<ArchiveEntry>& entries, int64_t slot, const std::string& mod) {
    for (const ArchiveEntry& entry : entries) {
        if (entry.slot == slot && entry.mod == mod) return &entry;
    }
    return nullptr;
}

constexpr uint32_t kFace = 0x1800;
const std::string kFaceKey = "buff/eventface.nxd";

// ---- slot names ----

void Names() {
    const auto five = ParseBankSlotName("0005.pac");
    Check(five && !five->append && five->index == 5, "names: 0005.pac is slot 5");
    const auto upper = ParseBankSlotName("12.PAC");
    Check(upper && upper->index == 12, "names: the extension without case");
    const auto plus = ParseBankSlotName("+my face.pac");
    Check(plus && plus->append, "names: +<name>.pac appends");
    Check(!ParseBankSlotName("+.pac") && !ParseBankSlotName(".pac") && !ParseBankSlotName("5.tpl") &&
              !ParseBankSlotName("5a.pac") && !ParseBankSlotName("1234567890.pac") && !ParseBankSlotName("-1.pac"),
          "names: other names are not slot files");
    Check(ParseBankSlotFolder("7") == 7u && ParseBankSlotFolder("007") == 7u && !ParseBankSlotFolder("+7") &&
              !ParseBankSlotFolder("") && !ParseBankSlotFolder("x"),
          "names: slot folders are decimal");
    Check(FindBank("treasure/gallery_n.nxd") && FindBank("treasure/gallery_n.nxd")->slotSize == 0x66800 &&
              FindBank("card/card_normal.nxd")->slots == 266 && !FindBank("buff/top_main.pac"),
          "names: the bank table");
}

// ---- a synthetic bank inside a synthetic oga2.apf ----

struct Fixture {
    fs::path root;
    fs::path apf;
    std::vector<uint8_t> bank;
};

Fixture MakeFixture(const std::string& name, uint32_t slots = 137) {
    Fixture f;
    f.root = NewRoot(name);
    f.bank = Bank(slots);
    f.apf = f.root / "oga2.apf";
    WriteFile(f.apf, Outer({{"BUFF/EVENTFACE.NXD", f.bank}, {"MAIN/BASE.PAC", Bytes(std::string(0x900, 'm'))}}));
    return f;
}

fs::path SlotDir(const fs::path& root, const std::string& mod) {
    return root / mod / "files" / "oga2.apf" / "BUFF" / "EventFace.nxd";
}

void Slots() {
    const Fixture f = MakeFixture("slots");
    const fs::path m1 = SlotDir(f.root, "m1");
    WriteFile(m1 / "0005.pac", SlotPack(0xA5, 0x100));      // replace slot 5 (short: padding)
    WriteFile(m1 / "137.pac", SlotPack(0xB7));              // slot = count: append
    WriteFile(m1 / "+b.pac", SlotPack(0xBB));               // appended after the indexed files, by name
    WriteFile(m1 / "+a.pac", SlotPack(0xAA));
    WriteFile(m1 / "200.pac", SlotPack(0xC8));              // a gap: warning
    WriteFile(m1 / "notes.txt", std::string("hello"));      // not a slot file: warning
    WriteFile(m1 / "6.pac", SlotPack(0x06, 0x1800));        // larger than the slot: error
    WriteFile(m1 / "7.pac", std::string(0x100, 'z'));       // not a pack: error
    WriteFile(m1 / "008.pac", SlotPack(0x08));              // 008 and 8 name one slot: the first by name wins
    WriteFile(m1 / "8.pac", SlotPack(0x88));
    WriteFile(m1 / "sub" / "9.pac", SlotPack(0x09));        // no subfolders: warning
    ApfComposeInput input;
    input.base = f.apf;
    input.sources = {{"m1", f.root / "m1" / "files" / "oga2.apf", {}}};
    const ApfComposeResult r = ComposeApf(input);
    PrintLines(r.report);
    Check(r.file && r.replaced == 1 && r.added == 0 && r.banks.size() == 1, "slots: the bank composes as one replaced entry");
    if (!r.file) return;
    const ApfComposedBank& bank = r.banks[0];
    Check(bank.path == "/buff/eventface.nxd" && bank.slots == 140 && bank.baseSlots == 137 && bank.replaced == 2 &&
              bank.appended == 3 && bank.rebuilt == 0 && bank.size == 140ull * kFace && bank.slotSize == kFace,
          "slots: 2 replaced (5, 8), 3 appended (137, 138, 139), 140 slots");
    Check(HasLine(r.report, ReportLine::Level::Warning, "200.pac: slot 200 is past the end", "m1") &&
              HasLine(r.report, ReportLine::Level::Warning, "notes.txt: not a slot file", "m1") &&
              HasLine(r.report, ReportLine::Level::Error, "6.pac has", "m1") &&
              HasLine(r.report, ReportLine::Level::Error, "more than the slot size 0x1800", "m1") &&
              HasLine(r.report, ReportLine::Level::Error, "7.pac is not an FSM_v1.2 pack", "m1") &&
              HasLine(r.report, ReportLine::Level::Error, "8.pac and 008.pac of the same mod name slot 8", "m1") &&
              HasLine(r.report, ReportLine::Level::Warning, "no subfolders", "m1"),
          "slots: the gap, the other names, the too-large slot, the non-pack, the double slot and the subfolder");
    const auto [at, size] = Locate(*r.file, "buff/eventface.nxd");
    Check(size == 140u * kFace, "slots: the lookup finds the bank at its composed size");
    if (size != 140u * kFace) return;
    const auto slot = [&](uint32_t i) { return ReadComposed(*r.file, at + uint64_t{i} * kFace, kFace); };
    const std::vector<uint8_t> five = slot(5);
    const std::vector<uint8_t> mod5 = SlotPack(0xA5, 0x100);
    Check(five.size() == kFace && std::equal(mod5.begin(), mod5.end(), five.begin()) &&
              std::all_of(five.begin() + static_cast<std::ptrdiff_t>(mod5.size()), five.end(),
                          [](uint8_t b) { return b == 0; }),
          "slots: slot 5 is the mod's pack, padded with zeros to 0x1800");
    Check(SlotEntry(five) == std::vector<uint8_t>(0x100, 0xA5), "slots: slot 5 reads as the mod's pack");
    bool vanilla = true;
    for (uint32_t i : {0u, 4u, 6u, 7u, 9u, 100u, 136u}) {
        vanilla = vanilla && slot(i) == std::vector<uint8_t>(f.bank.begin() + i * kFace, f.bank.begin() + (i + 1) * kFace);
    }
    Check(vanilla, "slots: untouched slots (and the skipped 6, 7, 9) read the archive's bytes");
    Check(SlotEntry(slot(8)) == std::vector<uint8_t>(0x40, 0x08) && SlotEntry(slot(137)) == std::vector<uint8_t>(0x40, 0xB7) &&
              SlotEntry(slot(138)) == std::vector<uint8_t>(0x40, 0xAA) &&
              SlotEntry(slot(139)) == std::vector<uint8_t>(0x40, 0xBB),
          "slots: 008.pac at 8, 137.pac at 137, +a.pac at 138, +b.pac at 139");
    const ComposedRange* r5 = r.file->RangeAt(at + 5 * kFace);
    const ComposedRange* pad5 = r.file->RangeAt(at + 5 * kFace + mod5.size());
    const ComposedRange* r0 = r.file->RangeAt(at);
    const ComposedRange* r4 = r.file->RangeAt(at + 4 * kFace + 0x10);
    Check(r5 && r5->source == RangeSource::Mod && r5->mod == 0 && r5->label == "/buff/eventface.nxd#5" &&
              r5->length == mod5.size() && !pad5,
          "slots: slot 5 is a mod range labelled /buff/eventface.nxd#5, its padding a gap");
    Check(r0 && r4 && r0 == r4 && r0->source == RangeSource::Vanilla && r0->mod == -1 &&
              r0->length == 5ull * kFace && r0->label == "/buff/eventface.nxd",
          "slots: slots 0-4 are one vanilla range");
    const ArchiveEntry* e5 = FindSlotRow(r.entries, 5, "m1");
    const ArchiveEntry* e137 = FindSlotRow(r.entries, 137, "m1");
    const ArchiveEntry* e139 = FindSlotRow(r.entries, 139, "m1");
    Check(e5 && e5->path == "/buff/eventface.nxd" && e5->over == "vanilla" && e5->file == "0005.pac" && e5->index == -1 &&
              e137 && e137->over.empty() && e139 && e139->file == "+b.pac" && r.entries.size() == 5,
          "slots: report rows with slot, file and what each replaces");
    // The first read of slot 5 names it.
    const ComposedRange* first = r.file->TakeFirstModRead(at + 5 * kFace);
    Check(first && first->label == "/buff/eventface.nxd#5" && !r.file->TakeFirstModRead(at + 5 * kFace),
          "slots: the first read of slot 5 is logged once");
}

void Conflicts() {
    const Fixture f = MakeFixture("conflicts");
    WriteFile(SlotDir(f.root, "m1") / "5.pac", SlotPack(0x51));
    WriteFile(SlotDir(f.root, "m1") / "+one.pac", SlotPack(0x11));
    WriteFile(SlotDir(f.root, "m2") / "5.pac", SlotPack(0x52));
    WriteFile(SlotDir(f.root, "m2") / "137.pac", SlotPack(0x37));  // over m1's appended slot
    WriteFile(SlotDir(f.root, "m2") / "+two.pac", SlotPack(0x22));
    // Pack edits: m1's of slot 5 is under m2's slot 5 (not applied); m3's of slot 5 edits m2's; m3's of slot 10 edits
    // the archive's; a pack.toml at the bank and one for a slot past the end are warnings.
    const std::string patch = "[[entry]]\nname = \"face.tpl\"\nop = \"patch\"\npatch = [{ offset = 0, u32 = 0xDEADBEEF }]\n";
    const fs::path packs1 = f.root / "m1" / "packs" / "oga2.apf" / "buff" / "eventface.nxd";
    const fs::path packs3 = f.root / "m3" / "packs" / "oga2.apf" / "BUFF" / "EVENTFACE.NXD";
    WriteFile(packs1 / "5" / kPackTomlFile, patch);
    WriteFile(packs3 / "5" / kPackTomlFile, patch);
    WriteFile(packs3 / "010" / kPackTomlFile, patch);
    WriteFile(packs3 / "999" / kPackTomlFile, patch);
    WriteFile(packs3 / "x" / kPackTomlFile, patch);
    WriteFile(packs3 / kPackTomlFile, patch);
    ApfComposeInput input;
    input.base = f.apf;
    input.sources = {{"m1", f.root / "m1" / "files" / "oga2.apf", f.root / "m1" / "packs" / "oga2.apf"},
                     {"m2", f.root / "m2" / "files" / "oga2.apf", {}},
                     {"m3", {}, f.root / "m3" / "packs" / "oga2.apf"}};
    input.cacheDirectory = f.root / "cache";
    const ApfComposeResult r = ComposeApf(input);
    PrintLines(r.report);
    Check(r.file && r.banks.size() == 1, "conflicts: composed");
    if (!r.file) return;
    const ApfComposedBank& bank = r.banks[0];
    Check(bank.slots == 139 && bank.replaced == 3 && bank.appended == 2 && bank.rebuilt == 2,
          "conflicts: m1 5 + m2 5 + m2 137 replaced, +one at 137 and +two at 138 appended, slots 5 and 10 rebuilt");
    const ArchiveEntry* a = FindSlotRow(r.entries, 5, "m1");
    const ArchiveEntry* b = FindSlotRow(r.entries, 5, "m2");
    const ArchiveEntry* c = FindSlotRow(r.entries, 5, "m3");
    const ArchiveEntry* d = FindSlotRow(r.entries, 137, "m2");
    const ArchiveEntry* e = FindSlotRow(r.entries, 10, "m3");
    Check(a && a->over == "vanilla" && b && b->over == "m1" && c && c->over == "m2" && c->file == "pack.toml" && d &&
              d->over == "m1" && e && e->over == "vanilla",
          "conflicts: the later mod wins and each row names what it replaces");
    Check(HasLine(r.report, ReportLine::Level::Warning, "is not applied: mod 'm2', later in the load order, replaces slot 5",
                  "m1") &&
              HasLine(r.report, ReportLine::Level::Warning, "has no slot 999", "m3") &&
              HasLine(r.report, ReportLine::Level::Warning, "is its decimal index", "m3") &&
              HasLine(r.report, ReportLine::Level::Warning, "is a bank of packs, not a pack", "m3"),
          "conflicts: m1's pack.toml under m2's slot, a slot past the end, a bad folder, a pack.toml at the bank");
    Check(r.packEdits.size() == 2 && r.packEdits[0].pack == "/buff/eventface.nxd#5" && r.packEdits[0].mod == "m3" &&
              r.packEdits[1].pack == "/buff/eventface.nxd#10",
          "conflicts: the pack edit rows name the slot");
    const auto [at, size] = Locate(*r.file, "buff/eventface.nxd");
    if (size != 139u * kFace) {
        Check(false, "conflicts: the bank's size");
        return;
    }
    const auto slot = [&](uint32_t i) { return ReadComposed(*r.file, at + uint64_t{i} * kFace, kFace); };
    std::vector<uint8_t> want5(0x40, 0x52);
    want5[0] = 0xDE, want5[1] = 0xAD, want5[2] = 0xBE, want5[3] = 0xEF;
    std::vector<uint8_t> want10(0x40, 10);
    want10[0] = 0xDE, want10[1] = 0xAD, want10[2] = 0xBE, want10[3] = 0xEF;
    Check(SlotEntry(slot(5)) == want5, "conflicts: slot 5 is m2's pack with m3's patch");
    Check(SlotEntry(slot(10)) == want10, "conflicts: slot 10 is the archive's pack with m3's patch");
    Check(SlotEntry(slot(137)) == std::vector<uint8_t>(0x40, 0x37) && SlotEntry(slot(138)) == std::vector<uint8_t>(0x40, 0x22),
          "conflicts: m2's 137.pac over m1's appended slot, +two.pac at 138");
    const fs::path cached = f.root / "cache" / "packs" / "buff" / "eventface.nxd" / "10.pac";
    const ComposedRange* r10 = r.file->RangeAt(at + 10 * kFace);
    Check(fs::exists(cached) && fs::exists(fs::path(cached).concat(".stamp")) && r10 &&
              r10->source == RangeSource::Cache && r10->mod == 2 && r10->label == "/buff/eventface.nxd#10",
          "conflicts: the rebuilt slot 10 is served from the set's cache, owned by m3");
    const ApfComposeResult again = ComposeApf(input);
    Check(again.file && HasLine(again.report, ReportLine::Level::Note, "reused from the set's cache"),
          "conflicts: a second start reuses the cached slots");
}

void WholeBank() {
    const Fixture f = MakeFixture("whole");
    // m1's slot file, then m2's whole .nxd of 10 slots, then m3's slot 3 and an append.
    WriteFile(SlotDir(f.root, "m1") / "3.pac", SlotPack(0x31));
    std::vector<uint8_t> whole = Bank(10);
    for (size_t i = 0; i < whole.size(); i += kFace) {
        std::vector<uint8_t> marked = SlotPack(static_cast<uint8_t>(0x80 + i / kFace));
        std::copy(marked.begin(), marked.end(), whole.begin() + static_cast<std::ptrdiff_t>(i));
    }
    WriteFile(f.root / "m2" / "files" / "oga2.apf" / "buff" / "eventface.nxd", whole);
    WriteFile(SlotDir(f.root, "m3") / "3.pac", SlotPack(0x33));
    WriteFile(SlotDir(f.root, "m3") / "+new.pac", SlotPack(0x3A));
    ApfComposeInput input;
    input.base = f.apf;
    input.sources = {{"m1", f.root / "m1" / "files" / "oga2.apf", {}},
                     {"m2", f.root / "m2" / "files" / "oga2.apf", {}},
                     {"m3", f.root / "m3" / "files" / "oga2.apf", {}}};
    const ApfComposeResult r = ComposeApf(input);
    PrintLines(r.report);
    Check(r.file && r.banks.size() == 1 && r.banks[0].baseSlots == 10 && r.banks[0].slots == 11 &&
              r.banks[0].baseOwner == "m2",
          "whole: m3's slots over m2's whole .nxd of 10 slots");
    Check(HasLine(r.report, ReportLine::Level::Warning, "is not applied: mod 'm2', later in the load order, replaces the whole",
                  "m1"),
          "whole: m1's slot file under m2's whole .nxd is not applied");
    if (!r.file) return;
    const auto [at, size] = Locate(*r.file, "buff/eventface.nxd");
    Check(size == 11u * kFace, "whole: 11 slots");
    if (size != 11u * kFace) return;
    const auto slot = [&](uint32_t i) { return ReadComposed(*r.file, at + uint64_t{i} * kFace, kFace); };
    Check(SlotEntry(slot(2)) == std::vector<uint8_t>(0x40, 0x82) && SlotEntry(slot(3)) == std::vector<uint8_t>(0x40, 0x33) &&
              SlotEntry(slot(4)) == std::vector<uint8_t>(0x40, 0x84) && SlotEntry(slot(10)) == std::vector<uint8_t>(0x40, 0x3A),
          "whole: m2's slots around m3's slot 3, m3's append at 10");
    const ComposedRange* r0 = r.file->RangeAt(at);
    Check(r0 && r0->source == RangeSource::Mod && r0->mod == 1 && r0->label == "/buff/eventface.nxd",
          "whole: the untouched slots are m2's file, owned by m2");
    const ArchiveEntry* row = FindSlotRow(r.entries, 3, "m3");
    Check(row && row->over == "m2", "whole: m3's slot 3 replaces m2's");

    // A whole .nxd that is not a multiple of the slot size refuses the slot edits over it.
    WriteFile(f.root / "m2" / "files" / "oga2.apf" / "buff" / "eventface.nxd", std::vector<uint8_t>(kFace + 1, 0));
    const ApfComposeResult bad = ComposeApf(input);
    Check(bad.file && bad.banks.empty() &&
              HasLine(bad.report, ReportLine::Level::Error, "not a multiple of the slot size 0x1800"),
          "whole: a whole .nxd of another size is served as it is, its slot edits refused");
}

void Mismatch() {
    const Fixture f = MakeFixture("mismatch", 136);
    WriteFile(SlotDir(f.root, "m1") / "5.pac", SlotPack(0x55));
    ApfComposeInput input;
    input.base = f.apf;
    input.sources = {{"m1", f.root / "m1" / "files" / "oga2.apf", {}}};
    const ApfComposeResult r = ComposeApf(input);
    PrintLines(r.report);
    Check(!r.file && r.banks.empty() && HasLine(r.report, ReportLine::Level::Error, "not 137 slots of 0x1800", "m1"),
          "mismatch: a bank of another size than the table's is refused with an error");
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
        std::printf("bank compose: no extracted disc at %s; the disc checks are skipped\n", apf.string().c_str());
        return;
    }
    const std::vector<uint8_t> head = ReadFile(apf, 0, 0x5800);
    const auto header = fsm::ParseHeader(head.data(), head.size());
    std::vector<uint8_t> table;
    if (!header || !fsm::UnpackChunk(head.data() + header->TableStart(), head.size() - header->TableStart(), table)) {
        Check(false, "disc: the oga2.apf table");
        return;
    }
    const fsm::WalkResult walk = fsm::GameWalk(table, *header);
    size_t nxd = 0;
    for (const fsm::ListEntry& entry : walk.list) {
        if (entry.path.size() > 4 && entry.path.compare(entry.path.size() - 4, 4, ".nxd") == 0) ++nxd;
    }
    Check(nxd == 5, "disc: oga2.apf has five .nxd files");
    const fs::path root = NewRoot("disc");
    const fs::path mod = root / "m" / "files" / "oga2.apf";
    std::vector<std::vector<uint8_t>> slot0(std::size(kBanks));
    for (size_t b = 0; b < std::size(kBanks); ++b) {
        const BankSpec& bank = kBanks[b];
        const fsm::ListEntry* entry = fsm::GameFind(walk.list, bank.path);
        if (!entry) {
            Check(false, std::string("disc: no ") + bank.path);
            continue;
        }
        const uint64_t at = header->DataStart() + uint64_t{entry->block} * header->align;
        size_t packs = 0;
        for (uint32_t i = 0; i < bank.slots; ++i) {
            const std::vector<uint8_t> h = ReadFile(apf, at + uint64_t{i} * bank.slotSize, fsm::kHeaderSize);
            if (fsm::ParseHeader(h.data(), h.size())) ++packs;
        }
        std::printf("bank compose: disc: %s %u bytes = %u slots of 0x%X, %zu packs\n", bank.path, entry->size,
                    entry->size / bank.slotSize, bank.slotSize, packs);
        Check(entry->size == uint64_t{bank.slots} * bank.slotSize && packs == bank.slots,
              std::string("disc: ") + bank.path + " is " + std::to_string(bank.slots) + " packs of " +
                  std::to_string(bank.slotSize) + " bytes");
        slot0[b] = ReadFile(apf, at, bank.slotSize);
        WriteFile(mod / bank.path / "1.pac", slot0[b]);
    }
    ApfComposeInput input;
    input.base = apf;
    input.sources = {{"m", mod, {}}};
    input.cacheDirectory = root / "cache";
    const ApfComposeResult r = ComposeApf(input);
    PrintLines(r.report);
    Check(r.file && r.banks.size() == 5 && r.files == 1362 && r.replaced == 5, "disc: the five banks compose");
    if (!r.file) return;
    for (size_t b = 0; b < std::size(kBanks); ++b) {
        const BankSpec& bank = kBanks[b];
        const auto [at, size] = Locate(*r.file, bank.path);
        const fsm::ListEntry* vanilla = fsm::GameFind(walk.list, bank.path);
        if (size != uint64_t{bank.slots} * bank.slotSize || !vanilla) {
            Check(false, std::string("disc: ") + bank.path + " keeps its size");
            continue;
        }
        const uint64_t vat = header->DataStart() + uint64_t{vanilla->block} * header->align;
        const std::vector<uint8_t> one = ReadComposed(*r.file, at + bank.slotSize, bank.slotSize);
        const std::vector<uint8_t> two = ReadComposed(*r.file, at + 2ull * bank.slotSize, bank.slotSize);
        const std::vector<uint8_t> last = ReadComposed(*r.file, at + uint64_t{bank.slots - 1} * bank.slotSize, bank.slotSize);
        Check(one == slot0[b] && two == ReadFile(apf, vat + 2ull * bank.slotSize, bank.slotSize) &&
                  last == ReadFile(apf, vat + uint64_t{bank.slots - 1} * bank.slotSize, bank.slotSize),
              std::string("disc: ") + bank.path + ": slot 1 reads slot 0's bytes, slots 2 and the last the disc's");
        const ComposedRange* range = r.file->RangeAt(at + bank.slotSize);
        Check(range && range->label == "/" + std::string(bank.path) + "#1" && range->source == RangeSource::Mod,
              std::string("disc: ") + bank.path + ": slot 1 is labelled #1");
    }
}

}  // namespace

int main() {
    std::error_code ec;
    g_base = test::RunTempDir("opga_bank_compose_tests");
    fs::remove_all(g_base, ec);
    fs::create_directories(g_base, ec);
    Names();
    Slots();
    Conflicts();
    WholeBank();
    Mismatch();
    Disc();
    fs::remove_all(g_base, ec);
    if (g_failures != 0) {
        std::fprintf(stderr, "%d bank compose check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("bank compose: all checks passed\n");
    return 0;
}
