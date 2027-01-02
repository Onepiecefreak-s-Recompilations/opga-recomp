// Extended supports in battle (runtime/src/mods/support_content.cpp, docs/mod-system-phase9.md step 9): the object types
// and canonical codes, the support.toml keys and their refusals (no base, vanilla:kjg), the rows written into relocated
// copies on a buffer, ConfirmFiles' fallback to the base's code and type, the archive files, and the support_actor bit
// table (tables.toml's vanilla set and the extended types).
#include "mods/support_content.h"

#include "mods/registry.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"
#include "system_bridge.h"

#include "test_temp_dir.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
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

namespace fs = std::filesystem;
using namespace mods;
using namespace mods::registry;

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

std::string Dump(const std::vector<ReportLine>& report) {
    std::string text;
    for (const ReportLine& line : report) text += "\n    [" + line.mod + "] " + line.text;
    return text;
}

bool Has(const std::vector<ReportLine>& report, std::string_view part) {
    for (const ReportLine& line : report) {
        if (line.level == ReportLine::Level::Error && line.text.find(part) != std::string::npos) return true;
    }
    return false;
}

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

uint32_t Be32(const tables::BufferMemory& memory, uint32_t address) {
    uint8_t b[4] = {};
    memory.Read(address, b, 4);
    return uint32_t{b[0]} << 24 | uint32_t{b[1]} << 16 | uint32_t{b[2]} << 8 | b[3];
}

void Put32(tables::BufferMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
                          static_cast<uint8_t>(value)};
    memory.Write(address, b, 4);
}

std::string Code(const tables::BufferMemory& memory, uint32_t address) {
    char text[5] = {};
    memory.Read(address, reinterpret_cast<uint8_t*>(text), 4);
    return text;
}

Declaration AddSupport(const std::string& name, const std::string& base) {
    Declaration declaration;
    declaration.kind = Kind::Support;
    declaration.mod = "m";
    declaration.name = name;
    declaration.base = base;
    declaration.file = "content/supports/" + name + "/support.toml";
    declaration.line = 1;
    return declaration;
}

void TestNames() {
    Check(supports::ObjectType(0x40) == 0x203F && supports::ObjectType(0x7F) == 0x207E, "types: 0x203F + id - 0x40");
    Check(supports::ObjectType(0x1D) == 0 && supports::ObjectType(0x3F) == 0, "types: a vanilla id has none here");
    Check(supports::CanonicalCode(0x40) == "s40" && supports::CanonicalCode(0x7F) == "s7f", "codes: s<id> in lower-case hex");
    Check(supports::PackPath("s40") == "support/s40.pac", "the pack path");
}

const tables::TableCopy kCopies[] = {
    {"support.entry", "support", 0x80010000u, 0xC, 54, 256, 0x80020000u, 256 * 0xC, tables::Fill::Id, false, nullptr, 0},
    {"support.object_type", "support", 0x80011000u, 8, 54, 256, 0x80021000u, 256 * 8, tables::Fill::Searched, false, nullptr, 0},
};
const tables::Layout kLayout{1, 0x80020000u, 0x10000, kCopies, 2, 0, false, ""};

void TestContent() {
    const fs::path root = test::RunTempDir("opga_support_tests") / "content";
    fs::remove_all(root);
    const fs::path mod = root / "m";
    WriteText(mod / "content/supports/hot/support.toml",
              "[support]\nbase = \"vanilla:prl\"\ncode = \"hotpearl\"\nfiles = { from = \"vanilla:prl\", edits = \"hot.pack.toml\" }\n"
              "icon = \"icon.png\"\n\n[unlock]\ndefault = \"open\"\n");
    WriteText(mod / "content/supports/hot/icon.png", "png");  // phase 9 step 16: read as a path here, drawn in the game
    WriteText(mod / "content/supports/hot/hot.pack.toml", "[[entry]]\nname = \"prl.spd\"\nop = \"replace\"\nfile = \"hot.spd\"\n");
    WriteText(mod / "content/supports/kj/support.toml", "[support]\nbase = \"vanilla:kjg\"\n");
    WriteText(mod / "content/supports/whole/support.toml.unused", "");
    WriteText(mod / "content/supports/nob/support.toml", "[support]\n");
    std::string pack(0x40, '\0');
    std::memcpy(pack.data() + 8, "FSM_v1.2", 8);
    WriteText(mod / "content/supports/whole/whole.pac", pack);
    WriteText(mod / "content/supports/whole/support.toml", "[support]\nbase = \"vanilla:prl\"\nfiles = \"whole.pac\"\n");
    WriteText(mod / "content/supports/bad/support.toml",
              "[support]\nbase = \"vanilla:prl\"\nfiles = \"missing.pac\"\nicon = \"none.png\"\n\n[unlock]\ndefault = \"maybe\"\n");
    BuildOptions options;
    const BuildResult built = Build(EmbeddedRegistryFiles(),
                                    {AddSupport("hot", "vanilla:prl"), AddSupport("kj", "vanilla:kjg"), AddSupport("nob", ""),
                                     AddSupport("whole", "vanilla:prl"), AddSupport("bad", "vanilla:prl")},
                                    options);
    std::vector<ReportLine> report;
    supports::Plan plan = supports::BuildPlan(built.set, {{"m", mod}}, report);
    Check(plan.supports.size() == 5, "plan: five added supports" + Dump(report));
    const supports::Support* hot = plan.Find(0x40);
    Check(hot != nullptr && hot->usable && hot->type == 0x203F && hot->baseCode == "prl" && hot->code == "hotpearl" &&
              hot->path == "support/s40.pac",
          "plan: hot 0x40 on prl, type 0x203F, support/s40.pac" + Dump(report));
    Check(hot != nullptr && hot->files.kind == supports::FileSpec::Kind::Derived && hot->files.fromArchive == "support/prl.pac" &&
              hot->files.editsHost.filename() == "hot.pack.toml",
          "plan: hot is derived from support/prl.pac with hot.pack.toml");
    // Phase 9 step 16 (mods/support_pages.h): the icon and the unlock default.
    Check(hot != nullptr && hot->icon.filename() == "icon.png" && hot->iconWritten == "icon.png" && hot->unlockDefault == 0u &&
              hot->unlockWritten == "open",
          "plan: hot's icon icon.png and [unlock] default open" + Dump(report));
    const supports::Support* kj = plan.Find(0x41);
    Check(kj != nullptr && !kj->usable && Has(report, "vanilla:kjg has two bodies"), "plan: a kjg base is refused" + Dump(report));
    const supports::Support* nob = plan.Find(0x42);
    Check(nob != nullptr && !nob->usable && Has(report, "a support needs base"), "plan: no base is refused");
    const supports::Support* whole = plan.Find(0x43);
    Check(whole != nullptr && whole->usable && whole->files.kind == supports::FileSpec::Kind::Whole, "plan: a whole pack");
    const supports::Support* bad = plan.Find(0x44);
    Check(bad != nullptr && bad->usable && bad->files.kind == supports::FileSpec::Kind::Copy && Has(report, "'missing.pac' is missing"),
          "plan: a missing pack is an error and a copy of the base's pack" + Dump(report));
    Check(bad != nullptr && bad->icon.empty() && !bad->unlockDefault && Has(report, "icon: 'none.png' is missing") &&
              Has(report, "[unlock] default must be"),
          "plan: a missing icon and a bad unlock default are errors" + Dump(report));

    // The archive files: usable supports only, each retyped.
    const auto files = supports::ArchiveFiles(plan);
    Check(files.size() == 1 && files[0].first == "m" && files[0].second.size() == 3, "archive: one mod, three packs");
    if (files.size() == 1 && files[0].second.size() == 3) {
        const ApfStageFile& a = files[0].second[0];
        Check(a.path == "support/s40.pac" && a.from == "support/prl.pac" && a.supportType == 0x203F && a.edits.filename() == "hot.pack.toml",
              "archive: s40 from prl.pac with the edits, type 0x203F");
        Check(!files[0].second[1].host.empty() && files[0].second[1].supportType == 0x2042, "archive: the whole pack, type 0x2042");
        Check(files[0].second[2].from == "support/prl.pac" && files[0].second[2].edits.empty(), "archive: a plain copy of prl.pac");
    }

    // The rows: FillCopies gave every added support its base's record in support.object_type (prl: type 0x201D).
    tables::BufferMemory memory(0x80020000u, 0x10000);
    for (uint32_t i = 0; i < 5; ++i) {
        Put32(memory, 0x80021000u + (54 + i) * 8, 0x40 + i);
        Put32(memory, 0x80021000u + (54 + i) * 8 + 4, i == 1 ? 0x2000u : 0x201Du);
    }
    std::vector<ReportLine> rows;
    const std::vector<std::string> log = supports::WriteRows(plan, kLayout, memory, rows);
    Check(log.size() == 3 && rows.empty(), "rows: three supports written" + Dump(rows));
    Check(Code(memory, 0x80020000u + 0x40 * 0xC) == "s40" && Be32(memory, 0x80021000u + 54 * 8 + 4) == 0x203F, "rows: s40 and 0x203F");
    Check(Code(memory, 0x80020000u + 0x41 * 0xC).empty() && Be32(memory, 0x80021000u + 55 * 8 + 4) == 0x2000, "rows: kj untouched");
    // ConfirmFiles: s40 composed, s43 not: its base's code and type come back.
    std::vector<ApfStageResult> results;
    results.push_back({"support/s40.pac", "m:hot", "files", "m", true, 1234, 0, 12});
    ApfStageResult failed{"support/s43.pac", "m:whole", "files", "m", false};
    failed.why = "not a pack";
    results.push_back(failed);
    std::vector<ReportLine> confirm;
    supports::ConfirmFiles(plan, results, &kLayout, &memory, confirm);
    Check(plan.Find(0x40)->state.rfind("composed (1234 bytes, 12 operation(s)", 0) == 0, "confirm: s40 composed");
    Check(Code(memory, 0x80020000u + 0x43 * 0xC) == "prl" && Be32(memory, 0x80021000u + 57 * 8 + 4) == 0x201D && Has(confirm, "not a pack"),
          "confirm: s43 back to prl / 0x201D" + Dump(confirm));
    Check(Code(memory, 0x80020000u + 0x40 * 0xC) == "s40", "confirm: s40 keeps its code");

    // The bit table: tables.toml's 60 vanilla types and the extended types of every support entry.
    std::vector<uint32_t> vanilla;
    for (uint32_t id = 0x2000; id <= 0x203B; ++id) vanilla.push_back(id);
    const tables::FlagSet sets[] = {{"object_type", "support_actor", 1, false, vanilla.data(), static_cast<uint32_t>(vanilla.size())}};
    const tables::Flags flags{sets, 1, nullptr, 0};
    const tables::FlagTable bitTable{"object_type", "support_actor", 0x80028000u};
    tables::Words words{};
    words.bitTables = &bitTable;
    words.bitTableCount = 1;
    std::vector<ReportLine> bits;
    const std::string line = supports::FillActorFlags(words, &flags, built.set, memory, bits);
    const auto bit = [&](uint32_t id) {
        uint8_t byte = 0;
        memory.Read(0x80028000u + (id >> 3), &byte, 1);
        return ((byte >> (id & 7)) & 1) != 0;
    };
    Check(line.find("60 vanilla type(s), 5 extended support type(s)") != std::string::npos, "bits: the line (" + line + ")");
    Check(bit(0x2000) && bit(0x201D) && bit(0x203B) && !bit(0x1FFF) && !bit(0x203C) && !bit(0x203E), "bits: the vanilla range only");
    Check(bit(0x203F) && bit(0x2043) && !bit(0x2044) && !bit(0x207E), "bits: the five extended types");
}

}  // namespace

int main() {
    TestNames();
    TestContent();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)\n";
        return 1;
    }
    std::printf("opga_support_tests: ok\n");
    return 0;
}
