// Reskinned stages (runtime/include/mods/stage_content.h; docs/mod-system-phase5.md step 2): the vanilla file names
// against main.dol (OPGA_TEST_DISC_DOL; skipped without it), the canonical names, every stage.toml key and its
// refusals, the stage refusals of registry::Build (no base, a base without a hook record), the rows WriteRows gives the
// relocated copies (stage.files slots 0 / 3, stage.code, stage.enemy_spawn_points), the stage.music patch row, the
// archive files, ConfirmFiles writing a row back to the base's name, and the routes of the base-keyed switches (H6).
// The derived pack composed into oga2.apf is checked by opga_pack_edit_tests (StageFiles).
#include "gx_guest_write.h"
#include "hle/audio/ax_internal.h"
#include "memory.h"
#include "mods/registry.h"
#include "mods/stage_content.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"
#include "system_bridge.h"

#include "test_temp_dir.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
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
using namespace mods::stages;

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

std::string Dump(const std::vector<ReportLine>& report) {
    std::string text;
    for (const ReportLine& line : report) {
        const char* level = line.level == ReportLine::Level::Error ? "error" : line.level == ReportLine::Level::Warning ? "warning" : "note";
        text += std::string("\n    ") + level + " [" + line.mod + "] " + line.text;
    }
    return text;
}

bool Has(const std::vector<ReportLine>& report, std::string_view part, ReportLine::Level level) {
    for (const ReportLine& line : report) {
        if (line.level == level && line.text.find(part) != std::string::npos) return true;
    }
    return false;
}

std::vector<uint8_t> ReadFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

uint32_t Be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }

Declaration AddStage(const std::string& mod, const std::string& name, const std::string& base) {
    Declaration declaration;
    declaration.kind = Kind::Stage;
    declaration.mod = mod;
    declaration.name = name;
    declaration.base = base;
    declaration.file = "content/stages/" + name + "/stage.toml";
    declaration.line = 1;
    return declaration;
}

BuildResult Run(const std::vector<Declaration>& declarations) {
    BuildOptions options;
    return Build(EmbeddedRegistryFiles(), declarations, options);
}

// ---- the vanilla names ----

void TestAgainstDol() {
    const std::vector<uint8_t> dol = ReadFile(OPGA_TEST_DISC_DOL);
    if (dol.size() < 0x100) {
        std::printf("stage: no main.dol at %s; the DOL checks are skipped\n", OPGA_TEST_DISC_DOL);
        return;
    }
    const auto text = [&](uint32_t address, uint32_t size) {
        for (uint32_t i = 0; i < 18; ++i) {
            const uint32_t offset = Be32(&dol[4 * i]), start = Be32(&dol[0x48 + 4 * i]), length = Be32(&dol[0x90 + 4 * i]);
            if (length != 0 && address >= start && uint64_t{address} + size <= uint64_t{start} + length) {
                std::string out(reinterpret_cast<const char*>(dol.data() + offset + (address - start)), size);
                return out.substr(0, out.find('\0'));
            }
        }
        return std::string("?");
    };
    const BuildResult result = Run({});
    const Registry& stages = result.set.Of(Kind::Stage);
    for (uint32_t id = 0; id < 0x2A; ++id) {
        const std::string slot0 = text(0x8030E948 + 0xA0 * id, 0x20), slot3 = text(0x8030E948 + 0xA0 * id + 0x60, 0x20);
        const auto main = VanillaFile(id, FileKey::Main, stages), sound = VanillaFile(id, FileKey::Sound, stages);
        if (id < kHookedStages) {
            Check(main && *main == slot0 && sound && *sound == slot3,
                  "dol: stage " + std::to_string(id) + " files " + slot0 + " / " + slot3);
            for (uint32_t slot : {1u, 2u, 4u}) {
                Check(text(0x8030E948 + 0xA0 * id + 0x20 * slot, 0x20).empty(), "dol: stage " + std::to_string(id) + " slot " +
                                                                                     std::to_string(slot) + " is empty");
            }
        } else {
            // stage.files has 34 rows; 0x8030FE88 (row 0x22) is the next table (stage.sound_score).
            Check(!main && !sound, "dol: db stage " + std::to_string(id) + " has no files");
        }
        const auto preview = VanillaFile(id, FileKey::Preview, stages);
        Check(id < kPreviewStages ? preview && *preview == "buff/stage/" + text(0x802EF790 + 9 * id, 9) + ".pac" : !preview,
              "dol: stage " + std::to_string(id) + " preview");
    }
    // No vanilla code starts with 'x' (the canonical codes of H2 cannot collide).
    for (uint32_t id = 0; id < 0x2A; ++id) Check(text(0x802EF790 + 9 * id, 9)[0] != 'x', "dol: no code starts with x");
}

void TestNames() {
    Check(CanonicalCode(0x40) == "x40" && CanonicalCode(0x7F) == "x7f", "names: the canonical code");
    Check(CanonicalFile(0x40, FileKey::Main) == "stage/x40_0.pac" && CanonicalFile(0x40, FileKey::Sound) == "stage/x40_9.pac" &&
              CanonicalFile(0x41, FileKey::Preview) == "buff/stage/x41.pac",
          "names: the canonical files");
    Check(CanonicalFile(0x7F, FileKey::Main).size() + 1 <= kFilesSlotBytes && CanonicalCode(0x7F).size() + 1 <= kCodeBytes,
          "names: the longest canonical name fits its slot");
}

void TestRegistryRefusals() {
    const BuildResult result = Run({AddStage("m", "nobase", ""), AddStage("m", "db", "vanilla:db0"),
                                    AddStage("m", "last", "vanilla:sp_rac"), AddStage("m", "ok", "vanilla:arb_a")});
    Check(Has(result.report, "m:nobase refused: no base", ReportLine::Level::Error) &&
              Has(result.report, "m:db refused: base 'vanilla:db0' has no hook record", ReportLine::Level::Error),
          "registry: a stage without a base and one based on db0 are refused" + Dump(result.report));
    const Registry& stages = result.set.Of(Kind::Stage);
    Check(stages.Find("m:nobase") == nullptr && stages.Find("m:db") == nullptr && stages.Find("m:last") != nullptr &&
              stages.Find("m:ok") != nullptr && stages.Find("m:last")->id == 0x40 && stages.Find("m:ok")->id == 0x41,
          "registry: the refused stages take no id; sp_rac (0x21) is a base");
}

// ---- stage.toml ----

const char* kPackBytes = "\0\0\0\0\0\0\0\0FSM_v1.2 packbytes";

void WritePack(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write(kPackBytes, 27);
}

// The relocated copies of the test: stage.files, stage.code, stage.enemy_spawn_points.
const tables::TableCopy kCopies[] = {
    {"stage.files", "stage", 0x80010000u, 0xA0, 34, 256, 0x80020000u, 256 * 0xA0, tables::Fill::Id, false, nullptr, 0},
    {"stage.code", "stage", 0x80030000u, 9, 42, 256, 0x80031000u, 256 * 9, tables::Fill::Id, false, nullptr, 0},
    {"stage.enemy_spawn_points", "stage", 0x80040000u, 0xC8, 33, 256, 0x80050000u, 256 * 0xC8, tables::Fill::Id, false, nullptr, 0},
};
const tables::Layout kLayout{1, 0x80020000u, 0x40000, kCopies, 3, 0, false, ""};

std::string RowString(const tables::BufferMemory& memory, uint32_t address, uint32_t size) {
    std::vector<uint8_t> bytes(size);
    memory.Read(address, bytes.data(), size);
    return std::string(reinterpret_cast<const char*>(bytes.data()), strnlen(reinterpret_cast<const char*>(bytes.data()), size));
}

void TestContent() {
    const fs::path root = test::RunTempDir("opga_stage_tests") / "content";
    test::RemoveTree(root);
    const fs::path mod = root / "m";
    WriteText(mod / "content/stages/docks/stage.toml",
              "[stage]\nbase = \"vanilla:arb_a\"\nname = \"@lang:stage.docks\"\nhelp = \"plain help\"\nicon = \"icon.png\"\n"
              "music = \"vanilla:bgm_tours\"\nfiles.main = { from = \"vanilla:arb_a\", edits = \"floor.pack.toml\" }\n"
              "files.sound = \"sound/docks_9.pac\"\nfiles.preview = { from = \"vanilla:fsm_a\" }\ncolour = 3\n\n"
              "[stage.spawn_points]\npoints = [ { pos = [1.0, 2, -3.5], yaw = 1.5, groups = [0, 5] }, { pos = [0, 0, 0] } ]\n");
    WriteText(mod / "content/stages/docks/icon.png", std::string("\x89PNG\r\n\x1a\n", 8) + "rest");
    WriteText(mod / "content/stages/docks/floor.pack.toml",
              "[[entry]]\nname = \"arb_field.gmf\"\nop = \"patch\"\npatch = [{ offset = 0, bytes = \"F81F\", repeat = 2 }]\n");
    WritePack(mod / "content/stages/docks/sound/docks_9.pac");
    WriteText(mod / "content/stages/bad/stage.toml",
              "[stage]\nbase = \"vanilla:fsm_a\"\nicon = \"missing.png\"\nmusic = true\nfiles.main = \"nothere.pac\"\n"
              "files.sound = { from = \"vanilla:sp_sou\", edits = \"gone.pack.toml\" }\nfiles.preview = { from = \"vanilla:sp_sou\" }\n"
              "files.extra = \"x.pac\"\nname = 3\n\n[stage.spawn_points]\npoints = [" +
                  [] {
                      std::string points;
                      for (int i = 0; i < 11; ++i) points += std::string(i ? ", " : "") + "{ pos = [0, 0, 0], groups = [1] }";
                      return points;
                  }() +
                  "]\n");
    WriteText(mod / "content/stages/escape/stage.toml",
              "[stage]\nbase = \"vanilla:drm_a\"\nfiles.main = \"../../../../outside.pac\"\nfiles.sound = { from = \"notapack.pac\" }\n"
              "[stage.spawn_points]\npoints = [ { pos = [0, 0], groups = [7] } ]\n");
    WriteText(mod / "content/stages/escape/notapack.pac", "plain text");

    std::vector<ReportLine> report;
    std::vector<Declaration> declarations = CollectContent(mod, "m", report);
    Check(declarations.size() == 3, "content: three stage declarations" + Dump(report));
    Check(!Has(report, "'music'", ReportLine::Level::Warning) && !Has(report, "'files'", ReportLine::Level::Warning) &&
              Has(report, "'colour' is not a key of [stage]", ReportLine::Level::Warning),
          "content: the stage keys are known to the registry, another key is a warning" + Dump(report));
    BuildOptions options;
    BuildResult built = Build(EmbeddedRegistryFiles(), declarations, options);
    for (ReportLine& line : built.report) report.push_back(std::move(line));
    report.clear();
    const stages::Plan plan = BuildPlan(built.set, {{"m", mod}}, report);
    Check(plan.stages.size() == 3, "content: three stages in the plan" + Dump(report));
    if (plan.stages.size() != 3) return;
    // The stages sort by file name: bad 0x40, docks 0x41, escape 0x42.
    const Stage* docks = plan.Find(0x41);
    const Stage* bad = plan.Find(0x40);
    const Stage* escape = plan.Find(0x42);
    Check(docks && bad && escape && docks->content.stringId == "m:docks" && bad->content.stringId == "m:bad",
          "content: the ids in load order");
    if (!docks || !bad || !escape) return;
    const Content& c = docks->content;
    Check(c.name == "@lang:stage.docks" && c.help == "plain help" && c.iconWritten == "icon.png" &&
              c.musicWritten == "vanilla:bgm_tours" && c.music == std::string("\"vanilla:bgm_tours\""),
          "content: name, help, icon and music");
    Check(Has(report, "help 'plain help' is shown as written", ReportLine::Level::Warning), "content: a plain help text warns");
    Check(c.files[0].kind == FileSpec::Kind::Derived && c.files[0].fromArchive == "stage/arb_a_0.pac" &&
              c.files[0].edits == "floor.pack.toml" && fs::exists(c.files[0].editsHost) &&
              c.files[1].kind == FileSpec::Kind::Whole && fs::exists(c.files[1].host) &&
              c.files[2].kind == FileSpec::Kind::Derived && c.files[2].fromArchive == "buff/stage/fsm_a.pac" && c.files[2].edits.empty(),
          "content: a derived main with edits, a whole sound pack, a preview copied from fsm_a");
    Check(c.spawnSet && c.spawn.size() == 2 && c.spawn[0].pos[1] == 2.0f && c.spawn[0].pos[2] == -3.5f &&
              c.spawn[0].yaw == 1.5f && c.spawn[0].groups == 0x21 && c.spawn[1].groups == 0,
          "content: two spawn points");
    Check(Has(report, "spawn point 1 has no groups", ReportLine::Level::Warning), "content: a point without groups warns");
    Check(docks->files[0].set && docks->files[0].path == "stage/x41_0.pac" && docks->files[1].path == "stage/x41_9.pac" &&
              docks->files[2].path == "x41" && docks->files[0].state == "planned",
          "content: the planned row names");
    // The refusals.
    const Content& b = bad->content;
    Check(b.files[0].kind == FileSpec::Kind::None && b.files[1].kind == FileSpec::Kind::None &&
              b.files[2].kind == FileSpec::Kind::None && b.iconWritten.empty() && !b.music && !b.spawnSet && b.name.empty(),
          "content: every bad key is dropped");
    Check(Has(report, "files.main: 'nothere.pac' is missing", ReportLine::Level::Error) &&
              Has(report, "files.sound.edits: 'gone.pack.toml' is missing", ReportLine::Level::Error) &&
              Has(report, "files.preview: vanilla:sp_sou has no preview pack (only ids 0-0x13 have a preview)", ReportLine::Level::Error) &&
              Has(report, "files.extra is not a stage file", ReportLine::Level::Warning) &&
              Has(report, "icon 'missing.png' is missing", ReportLine::Level::Error) &&
              Has(report, "music must be a stream id", ReportLine::Level::Error) &&
              Has(report, "name must be a text id", ReportLine::Level::Error) &&
              Has(report, "11 spawn points, more than the 10", ReportLine::Level::Error),
          "content: the refusals" + Dump(report));
    Check(!bad->files[0].set && bad->files[0].path == "stage/fsm_a_0.pac" && bad->files[2].path == "fsm_a",
          "content: a dropped key keeps the base's name");
    Check(Has(report, "files.main: '../../../../outside.pac' leaves the mod's folder", ReportLine::Level::Error) &&
              Has(report, "files.sound: from 'notapack.pac' is not a pack", ReportLine::Level::Error) &&
              Has(report, "spawn point 0: pos must be three numbers", ReportLine::Level::Error),
          "content: a path out of the mod, a file that is no pack, a short pos" + Dump(report));

    // The patch row of the music.
    Check(PatchText(c) == "\n\n[[table]]\nschema = \"stage.music\"\nkey = \"m:docks\"\nset = { track = \"vanilla:bgm_tours\" }\n",
          "music: the patch row, its set line on the music's line 6");
    Check(PatchText(b).empty(), "music: none without music");

    // The rows.
    tables::BufferMemory memory(0x80000000u, 0x60000);
    const std::string arb = "stage/arb_a_0.pac", arb9 = "stage/arb_a_9.pac";
    std::vector<uint8_t> row(0xA0, 0);
    std::memcpy(row.data(), arb.data(), arb.size());
    std::memcpy(row.data() + 0x60, arb9.data(), arb9.size());
    memory.Write(0x80010000u + 0xA * 0xA0, row.data(), row.size());        // the vanilla row of arb_a
    memory.Write(0x80020000u + 0x41 * 0xA0, row.data(), row.size());       // FillCopies gave 0x41 its base's row
    memory.Write(0x80030000u + 0xA * 9, reinterpret_cast<const uint8_t*>("arb_a\0\0\0"), 9);
    memory.Write(0x80031000u + 0x41 * 9, reinterpret_cast<const uint8_t*>("arb_a\0\0\0"), 9);
    std::vector<uint8_t> spawnRow(0xC8, 0xAB);
    memory.Write(0x80050000u + 0x41 * 0xC8, spawnRow.data(), spawnRow.size());
    std::vector<ReportLine> rowReport;
    const std::vector<std::string> log = WriteRows(plan, kLayout, memory, rowReport);
    Check(rowReport.empty(), "rows: written without a problem" + Dump(rowReport));
    Check(RowString(memory, 0x80020000u + 0x41 * 0xA0, 0x20) == "stage/x41_0.pac" &&
              RowString(memory, 0x80020000u + 0x41 * 0xA0 + 0x60, 0x20) == "stage/x41_9.pac" &&
              RowString(memory, 0x80031000u + 0x41 * 9, 9) == "x41",
          "rows: stage.files slots 0 and 3 and stage.code of 0x41");
    Check(RowString(memory, 0x80020000u + 0x40 * 0xA0, 0x20).empty(), "rows: the bad stage's row is not written");
    std::vector<uint8_t> spawn(0xC8);
    memory.Read(0x80050000u + 0x41 * 0xC8, spawn.data(), spawn.size());
    float x = 0;
    const uint32_t xBits = Be32(&spawn[0]);
    std::memcpy(&x, &xBits, 4);
    Check(x == 1.0f && Be32(&spawn[0x10]) == 0x21 && Be32(&spawn[0x14 + 0x10]) == 0 && spawn[0x28] == 0 && spawn[0xC7] == 0,
          "rows: the spawn row holds the two points and zeros after them");
    Check(std::find(log.begin(), log.end(), "[mods] stage 0x41 m:docks: stage.files slot 0 = stage/x41_0.pac") != log.end() &&
              std::find(log.begin(), log.end(), "[mods] stage 0x41 m:docks: stage.code = x41") != log.end() &&
              std::find(log.begin(), log.end(), "[mods] stage 0x41 m:docks: stage.enemy_spawn_points = 2 point(s)") != log.end(),
          "rows: the log lines");

    // The archive files.
    const auto files = ArchiveFiles(plan);
    Check(files.size() == 1 && files[0].first == "m" && files[0].second.size() == 3 &&
              files[0].second[0].path == "stage/x41_0.pac" && files[0].second[0].from == "stage/arb_a_0.pac" &&
              !files[0].second[0].edits.empty() && files[0].second[1].path == "stage/x41_9.pac" && !files[0].second[1].host.empty() &&
              files[0].second[2].path == "buff/stage/x41.pac" && files[0].second[2].from == "buff/stage/fsm_a.pac",
          "archive: three canonical files of m");

    // ConfirmFiles: the main file composed, the sound not (its row gets arb_a_9 back), the preview not (arb_a).
    stages::Plan confirmed = plan;
    std::vector<ApfStageResult> results = {{"stage/x41_0.pac", "m:docks", "files.main", "m", true, 123, 0xABCDu, 1, ""},
                                           {"stage/x41_9.pac", "m:docks", "files.sound", "m", false, 0, 0, 0, "a test reason"}};
    std::vector<ReportLine> confirmReport;
    const std::vector<std::string> confirmLog =
        ConfirmFiles(confirmed, {"stage/x41_0.pac"}, results, &kLayout, &memory, confirmReport);
    const Stage* after = confirmed.Find(0x41);
    Check(after && after->files[0].state == "composed (123 bytes)" &&
              after->files[1].state.find("not composed: a test reason") == 0 && after->files[1].path == "stage/arb_a_9.pac" &&
              after->files[2].path == "arb_a",
          "confirm: the states");
    Check(RowString(memory, 0x80020000u + 0x41 * 0xA0, 0x20) == "stage/x41_0.pac" &&
              RowString(memory, 0x80020000u + 0x41 * 0xA0 + 0x60, 0x20) == "stage/arb_a_9.pac" &&
              RowString(memory, 0x80031000u + 0x41 * 9, 9) == "arb_a",
          "confirm: a file that is not served gets its base's name back");
    Check(Has(confirmReport, "files.sound /stage/x41_9.pac is not served (a test reason)", ReportLine::Level::Error) &&
              Has(confirmReport, "files.preview /buff/stage/x41.pac is not served (oga2.apf was not composed)", ReportLine::Level::Error),
          "confirm: the errors" + Dump(confirmReport));
    Check(!confirmLog.empty() && confirmLog[0].find("files.main /stage/x41_0.pac composed from `vanilla:arb_a` + `floor.pack.toml`, 123 "
                                                    "bytes, FNV-1a 64 000000000000ABCD, 1 entry operation(s)") != std::string::npos,
          "confirm: the log line of a composed file" + (confirmLog.empty() ? std::string() : "\n    " + confirmLog[0]));
    const std::vector<StageRow> rows = Rows(confirmed, [](const std::string& id) { return id == "m:docks" ? std::string("p (x)") : std::string(); });
    const auto docksRow = std::find_if(rows.begin(), rows.end(), [](const StageRow& r) { return r.stringId == "m:docks"; });
    Check(docksRow != rows.end() && docksRow->base == "vanilla:arb_a" &&
              docksRow->files[0] == "`stage/x41_0.pac` from `vanilla:arb_a` + `floor.pack.toml`, composed (123 bytes)" &&
              docksRow->music == "vanilla:bgm_tours" && docksRow->spawnPoints == 2 && docksRow->providers == "p (x)" &&
              docksRow->names == "name `@lang:stage.docks`, help `plain help`, icon `icon.png`",
          "report: the docks row");
    test::RemoveTree(root);
}

// ---- H6: the routes ----

void TestRoutes() {
    const BuildResult built = Run({AddStage("m", "docks", "vanilla:arb_a"), AddStage("m", "drum", "vanilla:drm_a")});
    const auto none = [](const std::string&) { return false; };
    Check(!RouteFor(built.set, 0xA, none).Active(), "route: a vanilla stage without a provider runs the base body as it is");
    Check(!RouteFor(built.set, 0x30, none).Active(), "route: an id without an entry too");
    const SwitchRoute docks = RouteFor(built.set, 0x40, none);
    Check(docks.Active() && docks.key.empty() && docks.baseId == 0xA, "route: an extended stage runs its base's case");
    const auto baseOnly = [](const std::string& key) { return key == "vanilla:arb_a"; };
    Check(RouteFor(built.set, 0x40, baseOnly).key == "vanilla:arb_a" && RouteFor(built.set, 0xA, baseOnly).key == "vanilla:arb_a" &&
              RouteFor(built.set, 0xA, baseOnly).baseId == -1,
          "route: an extended stage takes its base's provider; the base itself keeps its id");
    const auto own = [](const std::string& key) { return key == "vanilla:arb_a" || key == "m:docks"; };
    Check(RouteFor(built.set, 0x40, own).key == "m:docks" && RouteFor(built.set, 0x41, own).key.empty() &&
              RouteFor(built.set, 0x41, own).baseId == 8,
          "route: its own provider first; another stage's base is its own");
}

}  // namespace

int main() {
    try {
        TestAgainstDol();
        TestNames();
        TestRegistryRefusals();
        TestContent();
        TestRoutes();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: threw " << error.what() << "\n";
        return 1;
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "opga_stage_tests: pass\n";
    return 0;
}
