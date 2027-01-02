// Fighters with their own code and files (runtime/include/mods/chara_content.h; docs/mod-system-phase6.md step 2): the
// secret names and codes against main.dol (OPGA_TEST_DISC_DOL; skipped without it), the canonical names, every
// character.toml key and its problems, the refusals of registry::Build (no base without a / b / c or a costume), the
// template fill, the rows WriteRows gives relocated copies on a buffer (code, code copy, attributes, special hooks, own
// supports, the secret name), the stats patch rows, the archive files and alias rules, and ConfirmFiles (a role served by
// its alias, the code written back when nothing is served), the stage code swap of UnpackStageTextures (P190) and the
// stage flag role (P194: files.stage_flag parsed and refused, the PNG / TPL texture, the mod RAM block, the record).
#include "gx_guest_write.h"
#include "hle/audio/ax_internal.h"
#include "memory.h"
#include "mods/chara_content.h"
#include "mods/chara_stage_flag.h"
#include "mods/registry.h"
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
#include <regex>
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
using namespace mods::characters;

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

void WritePack(const fs::path& path) {
    std::string bytes(0x40, '\0');
    std::memcpy(bytes.data() + 8, "FSM_v1.2", 8);
    WriteText(path, bytes);
}

uint32_t Be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }

Declaration AddFighter(const std::string& mod, const std::string& name, const std::string& base) {
    Declaration declaration;
    declaration.kind = Kind::Character;
    declaration.mod = mod;
    declaration.name = name;
    declaration.base = base;
    declaration.file = "content/characters/" + name + "/character.toml";
    declaration.line = 1;
    return declaration;
}

BuildResult Run(const std::vector<Declaration>& declarations) {
    BuildOptions options;
    return Build(EmbeddedRegistryFiles(), declarations, options);
}

std::string RowString(const tables::BufferMemory& memory, uint32_t address, uint32_t size) {
    std::vector<uint8_t> bytes(size);
    memory.Read(address, bytes.data(), size);
    return std::string(reinterpret_cast<const char*>(bytes.data()), strnlen(reinterpret_cast<const char*>(bytes.data()), size));
}

uint32_t Word(const tables::BufferMemory& memory, uint32_t address) {
    uint8_t b[4] = {};
    memory.Read(address, b, 4);
    return Be32(b);
}

void PutWord(tables::BufferMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
                          static_cast<uint8_t>(value)};
    memory.Write(address, b, 4);
}

// ---- main.dol ----

void TestAgainstDol() {
    const std::vector<uint8_t> dol = ReadFile(OPGA_TEST_DISC_DOL);
    if (dol.size() < 0x100) {
        std::printf("chara: no main.dol at %s; the DOL checks are skipped\n", OPGA_TEST_DISC_DOL);
        return;
    }
    const auto bytesAt = [&](uint32_t address, uint32_t size) -> const uint8_t* {
        for (uint32_t i = 0; i < 18; ++i) {
            const uint32_t offset = Be32(&dol[4 * i]), start = Be32(&dol[0x48 + 4 * i]), length = Be32(&dol[0x90 + 4 * i]);
            if (length != 0 && address >= start && uint64_t{address} + size <= uint64_t{start} + length) return dol.data() + offset + (address - start);
        }
        return nullptr;
    };
    const auto text = [&](uint32_t address, uint32_t size) {
        const uint8_t* p = bytesAt(address, size);
        return p ? std::string(reinterpret_cast<const char*>(p), strnlen(reinterpret_cast<const char*>(p), size)) : std::string("?");
    };
    for (uint32_t id = 0; id < kVanillaFighters; ++id) {
        const std::string code = text(0x802EF490 + 4 * id, 4);
        Check(!code.empty() && code[0] != 'x', "dol: code of " + std::to_string(id) + " '" + code + "' does not start with x");
        const uint8_t* row = bytesAt(0x80348020 + 0xC * id, 4);
        const std::string name = row ? text(Be32(row), 0x20) : "?";
        Check(name == "esoteric/" + SecretName(id, code), "dol: secret name of " + std::to_string(id) + " is " + name);
        const uint8_t* models = bytesAt(0x80300DF0 + 5 * id, 1);
        Check(models && models[0] == 1, "dol: costume 0 of " + std::to_string(id) + " has model number 1 (roles name _1p)");
    }
    // own_supports: id, supports, -1, in 8 words (kOwnSupportWords).
    const uint8_t* luffy = bytesAt(0x802EF140, 0x20);
    Check(luffy && Be32(luffy) == 0 && Be32(luffy + 0xC) == 0xFFFFFFFFu, "dol: Luffy's own_supports record is 0, 0, 0x32, -1");
}

// ---- names ----

void TestNames() {
    Check(CanonicalCode(0x20) == "x20" && CanonicalCode(0x7F) == "x7f", "names: canonical codes");
    Check(RoleFile("x20", Role::A) == "chara/x20_1p_a.pac" && RoleFile("x20", Role::C) == "chara/x20_1p_c.pac" &&
              RoleFile("x20", Role::SelectPortrait) == "buff/char/char_sel_x20.pac" &&
              RoleFile("x20", Role::MenuPortrait) == "buff/char/x20/sp_x20.pac" && RoleFile("x20", Role::Vs) == "battle/vs/eng_x20_1p.pac" &&
              RoleFile("x20", Role::CommandChart) == "battle/pause/cmd_x20.pac_eng" && RoleFile("x20", Role::SecretModel) == "esoteric/x20_1p.pac",
          "names: role files");
    Check(SecretName(4, "snj") == "snjm" && SecretName(0, "luf") == "luf", "names: secret names");
}

// ---- registry refusals ----

void TestRefusals() {
    Declaration none = AddFighter("m", "none", "");
    Declaration half = AddFighter("m", "half", "");
    half.roles = {"a", "b"};
    Declaration bare = AddFighter("m", "bare", "");
    bare.roles = {"a", "b", "c"};
    Declaration full = AddFighter("m", "full", "");
    full.roles = {"a", "b", "c"};
    full.costumes = 1;
    const BuildResult result = Run({none, half, bare, full});
    const Registry& fighters = result.set.Of(Kind::Character);
    Check(!fighters.Find("m:none") && !fighters.Find("m:half") && !fighters.Find("m:bare"), "refusals: three fighters refused" + Dump(result.report));
    Check(Has(result.report, "m:none refused: no base and no files.a, files.b, files.c", ReportLine::Level::Error) &&
              Has(result.report, "m:half refused: no base and no files.c", ReportLine::Level::Error) &&
              Has(result.report, "m:bare refused: no base and no costume", ReportLine::Level::Error),
          "refusals: the errors name the missing keys" + Dump(result.report));
    const Entry* entry = fighters.Find("m:full");
    Check(entry && entry->base < 0 && entry->flags.empty(), "refusals: a fighter with a, b, c and a costume is taken, no base, no flag");
    std::vector<tables::ExtendedEntry> entries = ExtendedEntries(result.set);
    FillEntries(entries, result.set);
    Check(entries.size() == 1 && entries[0].key == "character" && entries[0].base == kTemplateId, "fill: the template is the fill source");
}

// ---- content ----

const tables::TableCopy kCopies[] = {
    {"character.code", "character", 0x80010000u, 4, 24, 128, 0x80020000u, 128 * 4, tables::Fill::Id, false, nullptr, 0},
    {"character.code_copy", "character", 0x80011000u, 4, 24, 128, 0x80021000u, 128 * 4, tables::Fill::Id, false, nullptr, 0},
    {"character.attributes", "character", 0x80012000u, 2, 24, 128, 0x80022000u, 128 * 2, tables::Fill::Id, false, nullptr, 0},
    {"character.special_hooks", "character", 0x80013000u, 0xC, 24, 128, 0x80023000u, 128 * 0xC, tables::Fill::Id, false, nullptr, 0},
    {"character.own_supports", "character", 0x80014000u, 0x20, 25, 160, 0x80024000u, 160 * 0x20, tables::Fill::Searched, false, nullptr, 0},
    {"character.secret_attack_files", "character", 0x80015000u, 0xC, 24, 128, 0x80025000u, 128 * 0xC, tables::Fill::Id, false, nullptr, 0},
    {"character.height", "character", 0x80016000u, 4, 24, 128, 0x80026000u, 128 * 4, tables::Fill::Id, false, nullptr, 0},
};
const tables::Layout kLayout{1, 0x80020000u, 0x10000, kCopies, 7, 0, false, ""};

void TestContent() {
    const fs::path root = test::RunTempDir("opga_chara_tests") / "content";
    test::RemoveTree(root);
    const fs::path mod = root / "m";
    WriteText(mod / "content/characters/red/character.toml",
              "[character]\nbase = \"vanilla:luf\"\nname = \"@lang:char.red\"\ncode = \"red\"\nsupports = [\"vanilla:kjg\", \"vanilla:jon\"]\n"
              "[files]\na = { from = \"vanilla:luf\", edits = \"red.pack.toml\" }\nb = \"red_b.pac\"\nc = { from = \"vanilla:zor\" }\n"
              "e = \"e.pac\"\n[files.menu]\nsecret_model = { from = \"vanilla:snj\" }\nnew_skill = \"n.pac\"\nvs = \"../../../../x.pac\"\n"
              "[stats]\nlevel = 7\nhp = 3\nexp = 1234\nspeed = 2\n[unlock]\ndefault = \"locked\"\ncondition = \"x\"\n");
    WriteText(mod / "content/characters/red/red.pack.toml", "[[entry]]\nname = \"luf_1p.gmf\"\nop = \"patch\"\npatch = [{ offset = 0x10, bytes = \"00\" }]\n");
    WritePack(mod / "content/characters/red/red_b.pac");
    WriteText(mod / "content/characters/tmpl/character.toml",
              "[character]\n[files]\na = { from = \"vanilla:zor\" }\nb = { from = \"vanilla:zor\" }\nc = { from = \"vanilla:zor\" }\n");
    WriteText(mod / "content/characters/bad/character.toml",
              "[character]\nbase = \"vanilla:nam\"\nsupports = [\"vanilla:nope\"]\n[files]\na = \"gone.pac\"\n[unlock]\ndefault = \"maybe\"\n");

    std::vector<ReportLine> collected;
    std::vector<Declaration> declarations = CollectContent(mod, "m", collected);
    Check(collected.empty(), "collect: no warning for the character keys" + Dump(collected));
    for (Declaration& declaration : declarations) {
        if (declaration.name == "tmpl") {
            Check(declaration.roles.size() == 3 && declaration.costumes == 0, "collect: tmpl has a, b, c and no costume");
            declaration.costumes = 1;  // as if it had a costume file
        }
    }
    const BuildResult built = Run(declarations);
    Check(built.set.Of(Kind::Character).Find("m:tmpl") != nullptr, "collect: tmpl taken" + Dump(built.report));
    std::vector<ReportLine> report;
    characters::Plan plan = BuildPlan(built.set, {{"m", mod}}, report);
    Check(plan.fighters.size() == 3, "plan: three fighters");
    const Fighter* red = nullptr;
    const Fighter* tmpl = nullptr;
    for (const Fighter& f : plan.fighters) {
        if (f.content.stringId == "m:red") red = &f;
        if (f.content.stringId == "m:tmpl") tmpl = &f;
    }
    Check(red && tmpl, "plan: red and tmpl");
    if (!red || !tmpl) return;
    const Content& c = red->content;
    const std::string code = CanonicalCode(c.id);
    Check(c.name == "@lang:char.red" && c.code == "red" && c.baseCode == "luf", "content: name, code, base code");
    Check(c.roles[0].kind == FileSpec::Kind::Derived && c.roles[0].fromArchive == "chara/luf_1p_a.pac" && !c.roles[0].editsHost.empty() &&
              c.roles[1].kind == FileSpec::Kind::Whole && c.roles[2].fromArchive == "chara/zor_1p_c.pac" && c.roles[2].edits.empty() &&
              c.roles[static_cast<size_t>(Role::SecretModel)].fromArchive == "esoteric/snjm_1p.pac" &&
              c.roles[static_cast<size_t>(Role::Vs)].kind == FileSpec::Kind::None,
          "content: the roles");
    Check(red->files[0].path == "chara/" + code + "_1p_a.pac" && red->files[0].set && !red->files[3].set, "plan: canonical role paths");
    Check(c.later.size() == 1 && c.later[0] == "new_skill", "content: new_skill kept for phase 7");
    Check(c.stats.size() == 3 && c.stats.at("level") == 7 && c.stats.at("exp") == 1234, "content: stats");
    Check(c.supportsSet && c.supports.size() == 2 && c.supports[0] == 0 && c.supports[1] == 1, "content: supports kjg, jon");
    Check(c.unlockDefault && *c.unlockDefault == 2, "content: unlock default locked");
    Check(Has(report, "files.e is not a file role", ReportLine::Level::Warning) && Has(report, "files.menu.vs: '../../../../x.pac' leaves the mod's folder", ReportLine::Level::Error) &&
              Has(report, "stats.speed is not a stat", ReportLine::Level::Warning) && Has(report, "unlock.condition is kept", ReportLine::Level::Note) &&
              Has(report, "files.a: 'gone.pac' is missing", ReportLine::Level::Error) && Has(report, "'vanilla:nope' is no entry of the support registry", ReportLine::Level::Error) &&
              Has(report, "unlock.default must be", ReportLine::Level::Error),
          "content: the problems" + Dump(report));
    const std::string patch = PatchText(c);
    Check(patch.find("schema = \"character.start_stats\"\nkey = \"m:red\"\nset = { level = 7, hp = 3 }") != std::string::npos &&
              patch.find("schema = \"character.start_exp\"\nkey = \"m:red\"\nset = { exp = 1234 }") != std::string::npos,
          "patch: the stats rows:\n" + patch);

    // WriteRows on a buffer: FillCopies gave each fighter its (template) base's rows.
    tables::BufferMemory memory(0x80000000u, 0x40000);
    for (const Fighter& f : plan.fighters) {
        memory.Write(0x80020000u + 4 * f.content.id, reinterpret_cast<const uint8_t*>("luf"), 4);
        memory.Write(0x80021000u + 4 * f.content.id, reinterpret_cast<const uint8_t*>("luf"), 4);
        const uint8_t attributes[2] = {5, 0};
        memory.Write(0x80022000u + 2 * f.content.id, attributes, 2);
        PutWord(memory, 0x80023000u + 0xC * f.content.id, 0x80082000u);
        PutWord(memory, 0x80025000u + 0xC * f.content.id, 0x80310608u);
        PutWord(memory, 0x80025000u + 0xC * f.content.id + 4, 0x80310618u);
    }
    // own_supports: 24 vanilla records, then one per extended fighter (id, Luffy's supports), then the terminator.
    for (uint32_t r = 0; r < 24; ++r) PutWord(memory, 0x80024000u + 0x20 * r, r);
    uint32_t next = 24;
    for (const Fighter& f : plan.fighters) {
        PutWord(memory, 0x80024000u + 0x20 * next, f.content.id);
        PutWord(memory, 0x80024000u + 0x20 * next + 4, 0);
        PutWord(memory, 0x80024000u + 0x20 * next + 8, 0x32);
        PutWord(memory, 0x80024000u + 0x20 * next + 0xC, 0xFFFFFFFFu);
        ++next;
    }
    PutWord(memory, 0x80024000u + 0x20 * next, 0xFFFFFFFFu);
    std::vector<ReportLine> rowReport;
    uint32_t allocated = 0;
    const auto allocate = [&](uint32_t size, const std::string&) {
        allocated = 0x80030000u;
        (void)size;
        return allocated;
    };
    const std::vector<std::string> log = WriteRows(plan, kLayout, memory, allocate, rowReport);
    Check(rowReport.empty(), "rows: no problem" + Dump(rowReport));
    const uint32_t rid = c.id, tid = tmpl->content.id;
    Check(RowString(memory, 0x80020000u + 4 * rid, 4) == code && RowString(memory, 0x80021000u + 4 * rid, 4) == code,
          "rows: canonical code in both code tables");
    uint8_t attributes[2] = {};
    memory.Read(0x80022000u + 2 * rid, attributes, 2);
    Check(attributes[0] == 5, "rows: a based fighter keeps its base's attributes");
    memory.Read(0x80022000u + 2 * tid, attributes, 2);
    Check(attributes[0] == 0 && attributes[1] == 0 && Word(memory, 0x80023000u + 0xC * tid) == 0 &&
              Word(memory, 0x80023000u + 0xC * rid) == 0x80082000u,
          "rows: the template fighter has attributes 0 0 and no CharaSpecial word");
    uint32_t redRecord = 0, tmplRecord = 0;
    for (uint32_t r = 24; r < next; ++r) {
        if (Word(memory, 0x80024000u + 0x20 * r) == rid) redRecord = 0x80024000u + 0x20 * r;
        if (Word(memory, 0x80024000u + 0x20 * r) == tid) tmplRecord = 0x80024000u + 0x20 * r;
    }
    Check(redRecord && Word(memory, redRecord + 4) == 0 && Word(memory, redRecord + 8) == 1 && Word(memory, redRecord + 0xC) == 0xFFFFFFFFu,
          "rows: red's own supports kjg, jon, -1");
    Check(tmplRecord && Word(memory, tmplRecord + 4) == 0xFFFFFFFFu, "rows: the template fighter has no own support");
    Check(allocated && RowString(memory, allocated, 0x20) == "esoteric/" + code && Word(memory, 0x80025000u + 0xC * rid) == allocated &&
              Word(memory, 0x80025000u + 0xC * rid + 4) == allocated && Word(memory, 0x80025000u + 0xC * rid + 8) == 0,
          "rows: secret_model points the nonzero secret words at esoteric/<code>");
    const Fighter* tmplAfter = plan.Find(tid);
    Check(tmplAfter && std::find(tmplAfter->templateRows.begin(), tmplAfter->templateRows.end(), "character.height") != tmplAfter->templateRows.end() &&
              std::find(tmplAfter->templateRows.begin(), tmplAfter->templateRows.end(), "character.code") == tmplAfter->templateRows.end(),
          "rows: the template rows are listed (height), the written ones not (code)");

    // The archive files and alias rules.
    const auto files = ArchiveFiles(plan);
    Check(files.size() == 1 && files[0].first == "m", "archive: one mod");
    if (files.size() != 1) return;
    const ModFiles& mf = files[0].second;
    const auto fileFor = [&](const std::string& path) {
        return std::find_if(mf.files.begin(), mf.files.end(), [&](const ApfStageFile& f) { return f.path == path; });
    };
    const auto a = fileFor("chara/" + code + "_1p_a.pac"), b = fileFor("chara/" + code + "_1p_b.pac");
    Check(a != mf.files.end() && a->from == "chara/luf_1p_a.pac" && !a->edits.empty() && b != mf.files.end() && !b->host.empty(),
          "archive: a derived, b whole");
    const auto served = [&](const std::string& from) {
        for (const ApfAliasRule& rule : mf.aliases) {
            if (rule.owner != "m:red") continue;
            std::smatch match;
            if (std::regex_match(from, match, std::regex(rule.pattern))) return match.format(rule.replace);
        }
        return std::string();
    };
    Check(served("chara/zor_1p_c.pac") == "chara/" + code + "_1p_c.pac", "alias: c from vanilla:zor (a plain copy is an alias)");
    Check(served("chara/luf_2p_a.pac") == "chara/" + code + "_2p_a.pac" && served("chara/luf_e_3p_b.pac") == "chara/" + code + "_e_3p_b.pac" &&
              served("chara/lufx_1p_a.pac").empty() && served("battle/vs/eng_luf_4p.pac") == "battle/vs/eng_" + code + "_4p.pac" &&
              served("battle/pause/cmd_luf.pac_eng") == "battle/pause/cmd_" + code + ".pac_eng" &&
              served("buff/char/char_sel_luf.pac") == "buff/char/char_sel_" + code + ".pac" &&
              served("buff/char/luf/sp_luf.pac") == "buff/char/" + code + "/sp_" + code + ".pac" &&
              served("buff/nskill/luf_nskill.pac") == "buff/nskill/" + code + "_nskill.pac" &&
              served("esoteric/luf.pac") == "esoteric/" + code + ".pac" && served("esoteric/luf_2p.pac") == "esoteric/" + code + "_2p.pac" &&
              served("esoteric/lufa.pac").empty(),
          "alias: the base's code-formed files under the canonical code");
    Check(served("esoteric/snjm_1p.pac") == "esoteric/" + code + "_1p.pac", "alias: secret_model from vanilla:snj");
    // The role alias comes before the base's rule (so it wins the target).
    size_t roleAt = mf.aliases.size(), baseAt = mf.aliases.size();
    for (size_t i = 0; i < mf.aliases.size(); ++i) {
        if (mf.aliases[i].owner != "m:red") continue;
        if (mf.aliases[i].key == "files.c" && roleAt == mf.aliases.size()) roleAt = i;
        if (mf.aliases[i].key == "files" && baseAt == mf.aliases.size()) baseAt = i;
    }
    Check(roleAt < baseAt, "alias: a role's alias precedes the base's rule");

    // ConfirmFiles: red's a failed (the alias of the base serves it), b composed; tmpl composed nothing.
    std::vector<ApfStageResult> results;
    ApfStageResult aFail{"chara/" + code + "_1p_a.pac", "m:red", "files.a", "m"};
    aFail.why = "0 of the 1 entry edit(s) applied";
    ApfStageResult aAlias{"chara/" + code + "_1p_a.pac", "m:red", "files", "m"};
    aAlias.ok = true;
    aAlias.alias = true;
    aAlias.aliasOf = "chara/luf_1p_a.pac";
    aAlias.size = 480140;
    ApfStageResult bOk{"chara/" + code + "_1p_b.pac", "m:red", "files.b", "m"};
    bOk.ok = true;
    bOk.size = 552039;
    ApfStageResult cAlias{"chara/" + code + "_1p_c.pac", "m:red", "files.c", "m"};
    cAlias.ok = true;
    cAlias.alias = true;
    cAlias.aliasOf = "chara/zor_1p_c.pac";
    cAlias.size = 1;
    results = {aFail, bOk, cAlias, aAlias};
    std::vector<ReportLine> confirm;
    ConfirmFiles(plan, {aAlias.path, bOk.path, cAlias.path}, results, &kLayout, &memory, confirm);
    const Fighter* r2 = plan.Find(rid);
    const Fighter* t2 = plan.Find(tid);
    Check(r2 && r2->files[0].state.find("not composed: 0 of the 1 entry edit(s) applied; served with the base's bytes (/chara/luf_1p_a.pac)") == 0 &&
              r2->files[1].state == "composed (552039 bytes)" && r2->files[2].state.find("composed (1 bytes, the data of /chara/zor_1p_c.pac)") == 0 &&
              r2->codeWritten && r2->aliases == 2,
          "confirm: red's states" + (r2 ? "\n    " + r2->files[0].state + "\n    " + r2->files[1].state + "\n    " + r2->files[2].state : std::string()));
    Check(t2 && !t2->codeWritten && RowString(memory, 0x80020000u + 4 * tid, 4) == "luf" && RowString(memory, 0x80021000u + 4 * tid, 4) == "luf" &&
              RowString(memory, 0x80020000u + 4 * rid, 4) == code,
          "confirm: a fighter with no file served gets the template's code back, red keeps x<id>");
    // P190: while UnpackStageTextures runs, red's code row holds its base's code (strstr finds stg_sfxluf.tpl); tmpl's
    // row holds "luf" already (its code was written back) and is not in the swap; both code rows come back after it.
    {
        StageCodeSwap swap(plan, kLayout, memory);
        Check(swap.Swapped().size() == 1 && swap.Swapped()[0].first == rid && swap.Swapped()[0].second == "luf" &&
                  RowString(memory, 0x80020000u + 4 * rid, 4) == "luf" && RowString(memory, 0x80021000u + 4 * rid, 4) == code &&
                  RowString(memory, 0x80020000u + 4 * tid, 4) == "luf",
              "stage code swap: red's character.code row holds luf, its code_copy row x<id>");
        StageCodeSwap inner(plan, kLayout, memory);
        Check(inner.Swapped().empty(), "stage code swap: a nested swap finds no canonical row");
    }
    Check(RowString(memory, 0x80020000u + 4 * rid, 4) == code && RowString(memory, 0x80020000u + 4 * tid, 4) == "luf",
          "stage code swap: the canonical code is back after the call");
    Check(Has(confirm, "files.a /chara/" + code + "_1p_a.pac is not served from the mod", ReportLine::Level::Error) &&
              Has(confirm, "no file of m:tmpl is served", ReportLine::Level::Error),
          "confirm: the errors" + Dump(confirm));
    const std::vector<CharacterRow> rows = Rows(plan);
    const auto redRow = std::find_if(rows.begin(), rows.end(), [](const CharacterRow& row) { return row.stringId == "m:red"; });
    Check(rows.size() == 3 && redRow != rows.end() && redRow->supports == "vanilla:kjg, vanilla:jon" && redRow->unlock == "locked" &&
              redRow->stats == "exp 1234, hp 3, level 7",
          "rows: the report row of red");
}

// ---- P194: files.stage_flag ----

void Put32(std::vector<uint8_t>& out, size_t at, uint32_t v) {
    for (int k = 0; k < 4; ++k) out[at + k] = static_cast<uint8_t>(v >> (24 - 8 * k));
}

// A GX TPL with one image (format, w x h, texels of `size` bytes of `fill`), with a 16-entry palette when `palette`.
std::vector<uint8_t> Tpl(uint32_t format, uint16_t width, uint16_t height, uint32_t size, uint8_t fill, bool palette) {
    std::vector<uint8_t> out(0x80 + size + (palette ? 0x40 : 0), 0);
    Put32(out, 0, 0x0020AF30u);
    Put32(out, 4, 1);
    Put32(out, 8, 0xC);
    Put32(out, 0xC, 0x20);                      // image header
    Put32(out, 0x10, palette ? 0x50 : 0);       // palette header
    out[0x20] = static_cast<uint8_t>(height >> 8); out[0x21] = static_cast<uint8_t>(height);
    out[0x22] = static_cast<uint8_t>(width >> 8); out[0x23] = static_cast<uint8_t>(width);
    Put32(out, 0x24, format);
    Put32(out, 0x28, 0x80);                     // data
    Put32(out, 0x2C, 1);                        // wrap S repeat (kept as written)
    Put32(out, 0x34, 1);
    Put32(out, 0x38, 1);
    if (palette) {
        out[0x50] = 0; out[0x51] = 16;          // 16 entries
        Put32(out, 0x54, 2);                    // RGB5A3
        Put32(out, 0x58, 0x80 + size);
        for (uint32_t i = 0; i < 0x20; ++i) out[0x80 + size + i] = 0xAB;
    }
    for (uint32_t i = 0; i < size; ++i) out[0x80 + i] = fill;
    return out;
}

void TestStageFlag() {
    using namespace mods::chara_stage;
    Check(TextureBytes(14, 256, 256, 1) == 32768 && TextureBytes(6, 256, 256, 1) == 262144 && TextureBytes(9, 8, 4, 1) == 32 &&
              TextureBytes(14, 16, 16, 2) == 128 + 32 && TextureBytes(7, 8, 8, 1) == 0,
          "flag: texture bytes (stg_sfx<code>.tpl: 256 x 256 CMPR = 0x8000)");

    // The role in character.toml.
    const fs::path root = test::RunTempDir("opga_chara_tests") / "flag";
    test::RemoveTree(root);
    const fs::path mod = root / "f";
    const std::string png = std::string("\x89PNG\r\n\x1A\n", 8) + std::string(8, '\0');
    WriteText(mod / "content/characters/own/character.toml", "[character]\nbase = \"vanilla:luf\"\n[files]\nstage_flag = \"flag.png\"\n");
    WriteText(mod / "content/characters/own/flag.png", png);
    WriteText(mod / "content/characters/tpl/character.toml", "[character]\nbase = \"vanilla:zor\"\n[files]\nstage_flag = \"flag.tpl\"\n");
    const std::vector<uint8_t> cmpr = Tpl(14, 8, 8, 32, 0x5A, false);
    WriteText(mod / "content/characters/tpl/flag.tpl", std::string(cmpr.begin(), cmpr.end()));
    WriteText(mod / "content/characters/bad/character.toml", "[character]\nbase = \"vanilla:luf\"\n[files]\nstage_flag = \"flag.txt\"\n");
    WriteText(mod / "content/characters/bad/flag.txt", "not a picture");
    WriteText(mod / "content/characters/gone/character.toml", "[character]\nbase = \"vanilla:luf\"\n[files]\nstage_flag = \"gone.png\"\n");
    WriteText(mod / "content/characters/out/character.toml", "[character]\nbase = \"vanilla:luf\"\n[files]\nstage_flag = \"../../../../x.png\"\n");
    WriteText(mod / "content/characters/num/character.toml", "[character]\nbase = \"vanilla:luf\"\n[files]\nstage_flag = 3\n");
    WriteText(mod / "content/characters/none/character.toml", "[character]\nbase = \"vanilla:luf\"\n");
    std::vector<ReportLine> collected;
    const std::vector<Declaration> declarations = CollectContent(mod, "f", collected);
    const BuildResult built = Run(declarations);
    std::vector<ReportLine> report;
    const characters::Plan plan = BuildPlan(built.set, {{"f", mod}}, report);
    const auto fighter = [&](const std::string& name) -> const Fighter* {
        for (const Fighter& f : plan.fighters) if (f.content.stringId == "f:" + name) return &f;
        return nullptr;
    };
    const Fighter* own = fighter("own");
    const Fighter* tpl = fighter("tpl");
    Check(plan.fighters.size() == 7 && own && tpl, "flag: seven fighters" + Dump(built.report));
    if (!own || !tpl) return;
    Check(own->content.stageFlag == (mod / "content/characters/own/flag.png").lexically_normal() && own->content.stageFlagWritten == "flag.png" &&
              own->content.stageFlagLine == 4 && tpl->content.stageFlagWritten == "flag.tpl",
          "flag: the role's file (a PNG, a TPL)");
    for (const char* name : {"bad", "gone", "out", "num", "none"}) {
        const Fighter* f = fighter(name);
        Check(f && f->content.stageFlag.empty(), std::string("flag: ") + name + " keeps the base's flag");
    }
    Check(Has(report, "files.stage_flag: 'flag.txt' is neither a PNG nor a TPL (ignored; the base's flag stays)", ReportLine::Level::Error) &&
              Has(report, "files.stage_flag: 'gone.png' is missing", ReportLine::Level::Error) &&
              Has(report, "files.stage_flag: '../../../../x.png' leaves the mod's folder", ReportLine::Level::Error) &&
              Has(report, "files.stage_flag must be the path of a PNG or a TPL", ReportLine::Level::Error) &&
              !Has(report, "stage_flag is not a file role", ReportLine::Level::Warning),
          "flag: the problems" + Dump(report));
    const std::vector<CharacterRow> rows = Rows(plan);
    const auto ownRow = std::find_if(rows.begin(), rows.end(), [](const CharacterRow& row) { return row.stringId == "f:own"; });
    Check(ownRow != rows.end() && ownRow->files.find("; stage_flag `flag.png` (the pirate flag of stage 0x12, 9:6 / 9:7)") != std::string::npos,
          "flag: the report row names the role");

    // A PNG's pixels: 2 x 2 magenta, fitted to 256 x 256 RGBA8 (4 x 4 tiles: the AR pairs, then the GB pairs).
    stage_pages::Image image;
    image.width = image.height = 2;
    for (int i = 0; i < 4; ++i) image.rgba.insert(image.rgba.end(), {255, 0, 255, 255});
    const FlagTexture rgba = FlagFromRgba(image);
    Check(rgba.width == 256 && rgba.height == 256 && rgba.format == 6 && rgba.texels.size() == 262144 && rgba.palette.empty() &&
              rgba.texels[0] == 255 && rgba.texels[1] == 255 && rgba.texels[32] == 0 && rgba.texels[33] == 255 &&
              rgba.texels[262144 - 1] == 255 && rgba.header.size() == 0x24 && Be32(rgba.header.data() + 0x14) == 1 && Be32(rgba.header.data() + 0xC) == 0,
          "flag: a PNG's texture (256 x 256 RGBA8, clamp, linear)");

    // A TPL: its first image as written.
    std::string why;
    const auto fromTpl = FlagFromTpl(cmpr, why);
    Check(fromTpl && fromTpl->width == 8 && fromTpl->height == 8 && fromTpl->format == 14 && fromTpl->texels.size() == 32 &&
              fromTpl->texels[31] == 0x5A && fromTpl->palette.empty() && Be32(fromTpl->header.data() + 0xC) == 1,
          "flag: a TPL's image 0 (" + why + ")");
    const auto ci = FlagFromTpl(Tpl(9, 8, 4, 32, 7, true), why);
    Check(ci && ci->format == 9 && ci->palette.size() == 0xC && ci->paletteData.size() == 32 && ci->paletteData[0] == 0xAB,
          "flag: a C8 TPL with its palette (" + why + ")");
    const std::vector<std::pair<std::vector<uint8_t>, std::string>> bad = {
        {std::vector<uint8_t>(0x20, 0), "not a TPL"},
        {Tpl(9, 8, 4, 32, 7, false), "colour-indexed but has no palette"},
        {Tpl(7, 8, 8, 32, 7, false), "GX format 7"},
        {[] { auto t = Tpl(14, 8, 8, 32, 1, false); t.resize(0x90); return t; }(), "run past the file's end"},
        {Tpl(14, 0, 8, 32, 1, false), "is 0 x 8"},
    };
    for (const auto& [bytes, part] : bad) {
        why.clear();
        Check(!FlagFromTpl(bytes, why) && why.find(part) != std::string::npos, "flag: a bad TPL is refused: " + part + " (" + why + ")");
    }

    // The block in mod RAM and the record.
    constexpr uint32_t kBase = 0x81800000u;
    const std::vector<uint8_t> block = FlagBlock(rgba, kBase);
    Check(block.size() == kFlagData + 262144 && Be32(block.data()) == kBase + kFlagHeader && Be32(block.data() + 4) == 0 &&
              Be32(block.data() + kFlagHeader + 8) == kBase + kFlagData && block[kFlagHeader + 1] == 0 && block[kFlagHeader] == 1 &&
              Be32(block.data() + kFlagHeader + 4) == 6 && block[kFlagData] == 255,
          "flag: the RGBA8 block (entry, header at +0x20, texels at +0x60)");
    const std::vector<uint8_t> ciBlock = FlagBlock(*ci, kBase);
    Check(Be32(ciBlock.data() + 4) == kBase + kFlagPaletteHeader && Be32(ciBlock.data() + kFlagPaletteHeader + 8) == kBase + kFlagData + 32 &&
              Be32(ciBlock.data() + kFlagPaletteHeader + 4) == 2 && ciBlock[kFlagPaletteHeader + 1] == 16 && ciBlock[kFlagData + 32] == 0xAB &&
              ciBlock.size() == kFlagData + 64,
          "flag: the C8 block (palette header at +0x48, its data after the texels)");
    tables::BufferMemory memory(0x80000000u, 0x1000);
    PutWord(memory, 0x80000100u, 0x80500020u);  // the game's entry (the base's chunk)
    PutWord(memory, 0x80000104u, 0x80500000u);  // the chunk's block, freed by TexMan::Close
    PutWord(memory, 0x8000010Cu, 14);
    PutWord(memory, 0x80000114u, 0x12345678u);
    Check(ApplyFlag(memory, 0x80000100u, kBase, rgba) && Word(memory, 0x80000100u) == kBase && Word(memory, 0x80000104u) == 0x80500000u &&
              Word(memory, 0x8000010Cu) == 6 && Word(memory, 0x80000110u) == 0x01000100u && Word(memory, 0x80000114u) == 0x12345678u,
          "flag: the record points at the block, +4 and +0x14 kept");
    Check(!ApplyFlag(memory, 0x90000000u, kBase, rgba), "flag: a record outside memory is refused");
}

}  // namespace

int main() {
    TestAgainstDol();
    TestNames();
    TestRefusals();
    TestContent();
    TestStageFlag();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)\n";
        return 1;
    }
    std::printf("opga_chara_tests: ok\n");
    return 0;
}
