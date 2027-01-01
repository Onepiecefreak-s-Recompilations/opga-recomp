// The costume registry (runtime/include/mods/costumes.h; docs/mod-system-phase6.md step 3): the vanilla counts of
// registries/costume.toml against main.dol (OPGA_TEST_DISC_DOL; skipped without it: byte 0 of the attribute rows
// 0x802EF460 and the model numbers 0x80300DF0 of every vanilla costume), the content keys and their refusals, the index
// rule of I5 (vanilla indexes kept, extended ones from 5 in list order after the anchors, an extended fighter's slots
// 0-4 first, its base's slots without costumes of its own, the last index 254), save_fallback and base defaults, the
// owned state (the record bits of a slot, the mod save store for the rest, the condition as the default), costume.unlock,
// the labels, the attribute count byte WriteRows writes, the edits and their conflict, and the points costume.list /
// costume.owned / costume.label on the hub with C++ subscribers.
#include "gx_guest_write.h"
#include "hle/audio/ax_internal.h"
#include "memory.h"
#include "mods/costumes.h"
#include "mods/hook_hub.h"
#include "mods/points/costume.h"
#include "mods/registry.h"
#include "mods/save_store.h"
#include "mods/sites.h"
#include "mods/sites_backend.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"
#include "system_bridge.h"

#include "test_temp_dir.h"

#include <cstdio>
#include <cstdlib>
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

// No site is bound in these tests: the registry backend only has to exist.
const mods::detail::SiteRegistryBackend& mods::detail::DefaultRegistryBackend() {
    static const SiteRegistryBackend backend{
        [](uint32_t, const char*, void*, SiteEntry, bool) {},
        [] { return std::vector<uint32_t>{}; },
        [](uint32_t) -> SiteEntry { return nullptr; },
        [] { return false; },
        [](const std::string& message) {
            std::cerr << "FAIL: sites fatal: " << message << "\n";
            std::abort();
        },
    };
    return backend;
}

namespace {

namespace fs = std::filesystem;
using namespace mods;
using namespace mods::costumes;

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

size_t Errors(const std::vector<ReportLine>& report) {
    size_t count = 0;
    for (const ReportLine& line : report) count += line.level == ReportLine::Level::Error ? 1 : 0;
    return count;
}

uint32_t Be32(const uint8_t* p) { return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3]; }

// The live character registry with `added` fighters ("<mod>:<name>" = base, "" for none) in that order (0x20 up).
registry::Set Registry(const std::vector<std::pair<std::string, std::string>>& added) {
    std::vector<registry::Declaration> declarations;
    for (const auto& [stringId, base] : added) {
        registry::Declaration d;
        d.kind = registry::Kind::Character;
        d.mod = stringId.substr(0, stringId.find(':'));
        d.name = stringId.substr(stringId.find(':') + 1);
        d.base = base;
        d.file = "content/characters/" + d.name + "/character.toml";
        d.line = 1;
        if (base.empty()) {
            // Step 2's registry takes a base-less fighter only with its packs a / b / c and a costume file it counted; the
            // costume registry still warns when none of those files gave it a costume (a refused or missing one).
            d.roles = {"a", "b", "c"};
            d.costumes = 1;
        }
        declarations.push_back(std::move(d));
    }
    registry::BuildResult built = registry::Build(registry::EmbeddedRegistryFiles(), declarations, registry::BuildOptions{});
    Check(built.report.empty() || Errors(built.report) == 0, "registry build" + Dump(built.report));
    return std::move(built.set);
}

VanillaTable Vanilla(const registry::Set& set) {
    return LoadVanilla(registry::EmbeddedRegistryFiles(), set.Of(registry::Kind::Character));
}

// A costume file's declaration from its text (in a temporary mod folder, so file roles can be checked).
Declaration Parse(const std::string& mod, const std::string& name, const std::string& text, std::vector<ReportLine>& report,
                  const std::string& defaultCharacter = "", const fs::path& modFolder = fs::temp_directory_path()) {
    bool ok = false;
    Declaration d = ParseDeclaration(text, "content/costumes/" + name + ".toml", mod, modFolder / "content" / "costumes",
                                     modFolder, name, defaultCharacter, report, &ok);
    Check(ok, "parse " + name + Dump(report));
    return d;
}

void TestAgainstDol() {
    const registry::Set set = Registry({});
    const VanillaTable vanilla = Vanilla(set);
    Check(vanilla.problems.empty(), "costume.toml loads without problems");
    uint32_t five = 0;
    for (uint32_t id = 0; id < kVanillaFighters; ++id) five += vanilla.counts[id] == 5 ? 1 : 0;
    Check(five == 7 && vanilla.counts[0] == 5 && vanilla.counts[0xA] == 5 && vanilla.counts[6] == 2,
          "seven five-costume fighters (0-5, 0xA), two costumes for the others");
    std::ifstream file(OPGA_TEST_DISC_DOL, std::ios::binary);
    const std::vector<uint8_t> dol((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (dol.size() < 0x100) {
        std::printf("costume: no main.dol at %s; the DOL checks are skipped\n", OPGA_TEST_DISC_DOL);
        return;
    }
    const auto byte = [&](uint32_t address) -> int {
        for (uint32_t i = 0; i < 18; ++i) {
            const uint32_t offset = Be32(&dol[4 * i]), start = Be32(&dol[0x48 + 4 * i]), length = Be32(&dol[0x90 + 4 * i]);
            if (length != 0 && address >= start && address < start + length) return dol[offset + (address - start)];
        }
        return -1;
    };
    for (uint32_t id = 0; id < kVanillaFighters; ++id) {
        Check(byte(0x802EF460 + 2 * id) == vanilla.counts[id], "dol: the costume count of id " + std::to_string(id));
        for (uint32_t k = 0; k < vanilla.counts[id]; ++k) {
            Check(byte(0x80300DF0 + 5 * id + k) == static_cast<int>(k + 1),
                  "dol: model number of id " + std::to_string(id) + " costume " + std::to_string(k) + " is index + 1");
        }
    }
}

void TestIndexes() {
    const registry::Set set = Registry({{"ext:red", "vanilla:uso"}, {"ext:plain", "vanilla:smk"}, {"ext:none", ""}});
    const VanillaTable vanilla = Vanilla(set);
    std::vector<ReportLine> report;
    std::vector<Declaration> ds;
    ds.push_back(Parse("a", "sun", "[costume]\ncharacter = \"vanilla:luf\"\n", report));
    ds.push_back(Parse("a", "coat", "[costume]\ncharacter = \"vanilla:luf\"\norder = \"first\"\nbase = \"vanilla:luf/1\"\n", report));
    ds.push_back(Parse("b", "beach", "[costume]\ncharacter = \"vanilla:luf\"\norder = \"before:a:sun\"\n", report));
    ds.push_back(Parse("b", "smk3", "[costume]\ncharacter = \"vanilla:smk\"\n", report));
    ds.push_back(Parse("ext", "r1", "[costume]\n", report, "ext:red"));
    ds.push_back(Parse("ext", "r2", "[costume]\n[unlock]\ncondition = \"locked\"\n", report, "ext:red"));
    ds.push_back(Parse("ext", "r0", "[costume]\norder = \"before:ext:r1\"\n", report, "ext:red"));
    for (int i = 0; i < 4; ++i) {
        ds.push_back(Parse("ext", "rx" + std::to_string(i), "[costume]\ncharacter = \"red\"\n", report));
    }
    report.clear();
    const costumes::Plan plan = Build(set, vanilla, ds, report);
    Check(Errors(report) == 0, "index plan has no error" + Dump(report));
    const auto index = [&](const std::string& id) -> int64_t {
        const Costume* c = plan.Find(id);
        return c != nullptr ? static_cast<int64_t>(c->index) : -1;
    };
    Check(index("vanilla:luf/4") == 4 && index("vanilla:smk/1") == 1 && index("vanilla:smk/2") == -1, "vanilla indexes kept");
    Check(index("a:coat") == 5 && index("b:beach") == 6 && index("a:sun") == 7, "extended indexes from 5 in list order");
    std::vector<std::string> luf;
    for (const Costume* c : plan.List(0)) luf.push_back(c->stringId);
    Check(luf == std::vector<std::string>{"a:coat", "vanilla:luf/0", "vanilla:luf/1", "vanilla:luf/2", "vanilla:luf/3",
                                          "vanilla:luf/4", "b:beach", "a:sun"},
          "Luffy's list follows the anchors");
    Check(index("b:smk3") == 5 && plan.Find("b:smk3")->ModelNumber() == 6, "a two-costume fighter's third costume is index 5");
    const uint32_t red = set.Of(registry::Kind::Character).Find("ext:red")->id;
    Check(red == 0x20, "ext:red is 0x20");
    Check(index("ext:r0") == 0 && index("ext:r1") == 1 && index("ext:r2") == 2 && index("ext:rx0") == 3 &&
              index("ext:rx1") == 4 && index("ext:rx2") == 5 && index("ext:rx3") == 6,
          "an extended fighter fills slots 0-4, then 5 up");
    Check(plan.SlotCount(red) == std::optional<uint8_t>(5), "its attribute count is 5 (slots filled)");
    Check(plan.DefaultOwnedByte(red) == std::optional<uint8_t>(0x1B), "its owned byte: the owned slots 0, 1, 3, 4 (r2 locked)");
    Check(plan.Find("ext:r0")->base == "vanilla:uso/0" && plan.Find("ext:r0")->saveFallback == "vanilla:uso/0",
          "base and save_fallback default to the base's costume 0");
    const uint32_t plain = set.Of(registry::Kind::Character).Find("ext:plain")->id;
    Check(plan.List(plain).size() == 2 && plan.Find("ext:plain/1") != nullptr && plan.Find("ext:plain/1")->implicit &&
              plan.Find("ext:plain/1")->base == "vanilla:smk/1",
          "an extended fighter without costumes has its base's slots");
    Check(!plan.SlotCount(plain) && !plan.DefaultOwnedByte(plain), "and keeps its base's count and owned byte");
    Check(Has(report, "ext:none has no base and no costume", ReportLine::Level::Warning), "a base-less fighter without costumes");
    Check(plan.Find("a:coat")->base == "vanilla:luf/1" && plan.Find("a:coat")->saveFallback == "vanilla:luf/1",
          "save_fallback defaults to the base when it is the fighter's");

    // The last index: 250 added costumes fit a fighter (5-254), the 251st is refused.
    std::vector<Declaration> many;
    for (int i = 0; i < 251; ++i) many.push_back(Parse("m", "c" + std::to_string(i), "[costume]\ncharacter = \"vanilla:nam\"\n", report));
    report.clear();
    const costumes::Plan full = Build(set, vanilla, many, report);
    Check(index("a:coat") == 5, "");
    Check(full.Find("m:c249") != nullptr && full.Find("m:c249")->index == 254 && full.Find("m:c249")->ModelNumber() == 255,
          "the 250th added costume is index 254 (model 255)");
    Check(full.Find("m:c250") == nullptr && Has(report, "m:c250 refused: vanilla:nam has no index left", ReportLine::Level::Error),
          "the 251st is refused" + Dump(report));
}

void TestRefusals() {
    const registry::Set set = Registry({{"ext:red", "vanilla:uso"}});
    const VanillaTable vanilla = Vanilla(set);
    const fs::path mod = test::RunTempDir("opga-costume-tests");
    fs::create_directories(mod / "content" / "costumes");
    std::ofstream(mod / "content" / "costumes" / "a.pac") << "pack";
    std::vector<ReportLine> report;
    std::vector<Declaration> ds;
    ds.push_back(Parse("x", "dup", "[costume]\ncharacter = \"vanilla:nam\"\n", report));
    ds.push_back(Parse("x", "dup", "[costume]\ncharacter = \"vanilla:zor\"\n", report));
    ds.push_back(Parse("x", "who", "[costume]\ncharacter = \"vanilla:xyz\"\n", report));
    ds.push_back(Parse("x", "own", "[costume]\ncharacter = \"nobody\"\n", report));
    ds.push_back(Parse("x", "base", "[costume]\ncharacter = \"vanilla:luf\"\nbase = \"vanilla:smk/2\"\n", report));
    ds.push_back(Parse("x", "fall", "[costume]\ncharacter = \"vanilla:luf\"\nsave_fallback = \"vanilla:zor/0\"\n", report));
    ds.push_back(Parse("x", "extfall", "[costume]\ncharacter = \"ext:red\"\nsave_fallback = \"vanilla:uso/4\"\n", report));
    ds.push_back(Parse("x", "edit", "[costume]\nedit = \"vanilla:smk/2\"\n", report));
    ds.push_back(Parse("x", "files",
                       "[costume]\ncharacter = \"vanilla:luf\"\n[files]\npack_a = \"a.pac\"\npack_d = \"gone.pac\"\n"
                       "vs_picture = \"../../../out.pac\"\n",
                       report, "", mod));
    ds.push_back(Parse("y", "m1", "[costume]\nedit = \"vanilla:luf/1\"\n[model]\ndefault_hide = 0x18\n", report));
    ds.push_back(Parse("z", "m1", "[costume]\nedit = \"vanilla:luf/1\"\nlabel = \"Coat\"\n[model]\nhide = 3\n", report));
    Check(Has(report, "files.pack_d: 'gone.pac' is missing", ReportLine::Level::Error), "a missing role file" + Dump(report));
    Check(Has(report, "files.vs_picture: '../../../out.pac' leaves the mod's folder", ReportLine::Level::Error), "a role outside the mod");
    bool ok = true;
    std::vector<ReportLine> shape;
    ParseDeclaration("[costume]\ncharacter = \"vanilla:luf\"\norder = \"middle\"\n", "c.toml", "x", mod, mod, "c", "", shape, &ok);
    Check(!ok && Has(shape, "order 'middle' is not first", ReportLine::Level::Error), "a bad anchor");
    ParseDeclaration("[costume]\ncharacter = \"vanilla:luf\"\nhat = 1\n[unlock]\ncondition = \"adventure.x\"\n", "c.toml", "x", mod, mod,
                     "c", "", shape, &ok);
    Check(ok && Has(shape, "'hat' is not a key of [costume]", ReportLine::Level::Warning) &&
              Has(shape, "is read in phase 7", ReportLine::Level::Warning),
          "unknown keys and later conditions are warnings");
    report.clear();
    const costumes::Plan plan = Build(set, vanilla, ds, report);
    Check(Has(report, "costume x:dup refused: the id is already a costume", ReportLine::Level::Error) &&
              plan.Find("x:dup")->fighter == 2,
          "the second costume with an id is refused" + Dump(report));
    Check(Has(report, "x:who refused: character 'vanilla:xyz'", ReportLine::Level::Error), "an unknown fighter");
    Check(Has(report, "x:own refused: character 'x:nobody'", ReportLine::Level::Error), "a bare name is of the mod");
    Check(Has(report, "x:base refused: base 'vanilla:smk/2' is no vanilla costume", ReportLine::Level::Error), "a bad base");
    Check(Has(report, "x:fall refused: save_fallback 'vanilla:zor/0' is no vanilla costume of vanilla:luf", ReportLine::Level::Error),
          "a fallback of another fighter");
    Check(plan.Find("x:extfall") != nullptr && plan.Find("x:extfall")->saveFallback == "vanilla:uso/4",
          "an extended fighter's fallback is a costume of its base");
    Check(Has(report, "edit 'vanilla:smk/2' refused", ReportLine::Level::Error), "an edit of no vanilla costume");
    const Costume* files = plan.Find("x:files");
    Check(files != nullptr && files->files.size() == 1 && files->files[0].role == "pack_a", "only the good role stays");
    const Costume* coat = plan.Find("vanilla:luf/1");
    Check(coat->model.hide == std::optional<uint32_t>(3) && !coat->model.defaultHide && coat->label == "Coat" &&
              coat->editedBy == std::vector<std::string>{"y", "z"},
          "the later edit wins");
    Check(plan.conflicts.size() == 1 && plan.conflicts[0] == "vanilla:luf/1 model: y, then z (z wins)" &&
              Has(report, "conflict: vanilla:luf/1 model: y, then z", ReportLine::Level::Warning),
          "two model edits of one vanilla costume conflict");
    fs::remove_all(mod);
}

void TestOwned() {
    const registry::Set set = Registry({{"ext:red", "vanilla:uso"}});
    const VanillaTable vanilla = Vanilla(set);
    std::vector<ReportLine> report;
    std::vector<Declaration> ds;
    ds.push_back(Parse("a", "sun", "[costume]\ncharacter = \"vanilla:luf\"\n", report));
    ds.push_back(Parse("a", "moon", "[costume]\ncharacter = \"vanilla:luf\"\nlabel = \"@lang:costume.moon\"\n[unlock]\ncondition = \"locked\"\n",
                       report));
    ds.push_back(Parse("a", "r0", "[costume]\ncharacter = \"ext:red\"\n[unlock]\ncondition = \"locked\"\n", report));
    const costumes::Plan plan = Build(set, vanilla, ds, report);
    const Costume& sun = *plan.Find("a:sun");
    const Costume& moon = *plan.Find("a:moon");
    const Costume& coat = *plan.Find("vanilla:luf/1");
    const Costume& r0 = *plan.Find("a:r0");
    save_store::Store store;
    uint8_t bits[0x40] = {0x11};
    std::vector<std::pair<uint32_t, uint32_t>> setCalls;
    Backend backend;
    backend.recordBits = [&](uint32_t fighter) -> std::optional<uint8_t> { return bits[fighter]; };
    backend.setRecordOwned = [&](uint32_t fighter, uint32_t index) -> std::optional<bool> {
        setCalls.emplace_back(fighter, index);
        const bool was = (bits[fighter] >> index) & 1u;
        bits[fighter] = static_cast<uint8_t>(bits[fighter] | (1u << index));
        return was;
    };
    backend.store = &store;
    Check(DefaultOwned(*plan.Find("vanilla:luf/0"), backend) && !DefaultOwned(coat, backend), "a slot is its record bit");
    Check(DefaultOwned(sun, backend) && !DefaultOwned(moon, backend), "past the slots: the condition without a stored value");
    Check(!DefaultOwned(r0, backend), "an extended fighter's slot is its (extended) record bit");
    Check(plan.DefaultOwnedByte(r0.fighter) == std::optional<uint8_t>(0), "a locked slot is not in the default byte");

    UnlockResult result = Unlock(moon, backend);
    Check(result.done && result.newly && result.where == "store of a" && store.CostumeOwned("a", "a:moon") == std::optional<bool>(true),
          "unlocking an extended index writes the store");
    Check(DefaultOwned(moon, backend) && setCalls.empty(), "and it is owned now, without a record call");
    store.SetCostumeOwned("a", "a:sun", false);
    Check(!DefaultOwned(sun, backend), "a stored value wins over the condition");
    result = Unlock(coat, backend);
    Check(result.done && result.newly && setCalls.size() == 1 && setCalls[0] == std::make_pair(0u, 1u) &&
              result.where == "SetCostumeOwned(0x0, 1, 1)" && DefaultOwned(coat, backend),
          "unlocking a slot calls SetCostumeOwned(c, index, 1)");
    result = Unlock(coat, backend);
    Check(result.done && !result.newly, "a second unlock finds it owned");
    Check(store.CostumeOwned("vanilla", "vanilla:luf/1") == std::nullopt, "a slot never reaches the store by string id");
    result = Unlock(r0, backend);
    Check(result.done && setCalls.back() == std::make_pair(0x20u, 0u), "an extended fighter's slot goes through the record");
    Backend none;
    result = Unlock(coat, none);
    Check(!result.done && result.why.find("no game running") != std::string::npos, "no record without the game");
    Check(!DefaultOwned(coat, none) && DefaultOwned(sun, none), "and no bits: a slot is not owned");

    // The store keeps costume states through a mod file's text (the owned bits of extended costumes, G14).
    save_store::ModData data;
    data.costumes["a:moon"] = true;
    const std::string text = save_store::RenderMod("a", data);
    save_store::ModData back;
    std::string error;
    bool newer = false;
    Check(save_store::ParseMod(text, back, error, newer) && back.costumes.at("a:moon"), "the store file keeps [costumes]");

    Check(DefaultLabel(coat) == "vanilla:1" && DefaultLabel(sun) == "6P" && DefaultLabel(moon) == "@lang:costume.moon",
          "labels: the game's picture for a slot, <n>P past them, the content's");
}

void TestRows() {
    const registry::Set set = Registry({{"ext:red", "vanilla:uso"}, {"ext:plain", "vanilla:smk"}});
    const VanillaTable vanilla = Vanilla(set);
    std::vector<ReportLine> report;
    std::vector<Declaration> ds;
    ds.push_back(Parse("ext", "r0", "[costume]\ncharacter = \"red\"\n", report));
    ds.push_back(Parse("ext", "r1", "[costume]\ncharacter = \"red\"\n", report));
    ds.push_back(Parse("ext", "r2", "[costume]\ncharacter = \"red\"\n", report));
    const costumes::Plan plan = Build(set, vanilla, ds, report);
    const tables::TableCopy copies[] = {
        {"character.attributes", "character", 0x802EF460u, 2, 24, 256, 0x81000000u, 512, tables::Fill::Id, false, nullptr, 0},
    };
    const tables::Layout layout{1, 0x81000000u, 0x1000, copies, 1, 0, false, ""};
    tables::BufferMemory memory(0x81000000u, 0x1000);
    const uint8_t base[2] = {5, 0};
    memory.Write(0x81000000u + 0x20 * 2, base, 2);
    memory.Write(0x81000000u + 0x21 * 2, base, 2);
    report.clear();
    const std::vector<std::string> lines = WriteRows(plan, layout, memory, report);
    uint8_t got[2] = {};
    memory.Read(0x81000000u + 0x20 * 2, got, 2);
    Check(got[0] == 3 && got[1] == 0 && lines.size() == 1 && report.empty(), "the attribute count of ext:red is 3" + Dump(report));
    memory.Read(0x81000000u + 0x21 * 2, got, 2);
    Check(got[0] == 5, "ext:plain keeps its base's row");
    const std::vector<CostumeRow> rows = Rows(plan);
    Check(rows.size() == 5 && rows[0].stringId == "ext:r0" && rows[0].note == "slot 0" && rows[3].stringId == "ext:plain/0" &&
              rows[3].note == "the base's slot 0" && rows[3].unlock == "the record",
          "the report's rows: the fighter's costumes and the base's slots");
}

// costume.list / costume.owned / costume.label on the hub, with C++ subscribers.
void TestPoints() {
    const registry::Set set = Registry({});
    const VanillaTable vanilla = Vanilla(set);
    std::vector<ReportLine> report;
    std::vector<Declaration> ds;
    ds.push_back(Parse("a", "sun", "[costume]\ncharacter = \"vanilla:luf\"\n", report));
    ds.push_back(Parse("a", "moon", "[costume]\ncharacter = \"vanilla:zor\"\n", report));
    Live() = Build(set, vanilla, ds, report);
    mods::detail::ResetSitesForTesting();
    mods::detail::ResetHookHubForTesting();
    const OwnerId owner = HookHub::RegisterOwner("a", Tier::User);
    points::costume::list.Subscribe(owner, [](points::costume::ListCtx& ctx, points::costume::CostumeList::Edit& edit) {
        if (ctx.fighter != 0) return;
        edit.Remove("vanilla:luf/2");
        edit.Move("a:sun", Anchor::Start());
        edit.Add("a:moon", 0, Anchor::End());  // Zolo's: dropped by the adapter
    });
    points::costume::owned.Subscribe(owner, [](points::costume::CostumeCtx& ctx, bool value) {
        return ctx.costume == "vanilla:luf/3" ? true : value;
    });
    points::costume::label.Provide(owner, "a:sun", [](points::costume::CostumeCtx& ctx, const auto& vanilla) {
        return "Sun " + vanilla(ctx) + " " + std::to_string(ctx.index);
    });
    HookHub::Freeze();
    uint8_t bits = 0x11;
    Backend backend;
    backend.recordBits = [&](uint32_t) -> std::optional<uint8_t> { return bits; };
    points::costume::SetBackend(backend);
    std::vector<std::string> ids;
    for (const Costume* c : points::costume::List(0)) ids.push_back(c->stringId);
    Check(ids == std::vector<std::string>{"a:sun", "vanilla:luf/0", "vanilla:luf/1", "vanilla:luf/3", "vanilla:luf/4"},
          "costume.list after the subscriber");
    ids.clear();
    for (const Costume* c : points::costume::List(1)) ids.push_back(c->stringId);
    Check(ids.size() == 6 && ids[5] == "a:moon", "another fighter's list is its own");
    Check(points::costume::Owned(*Live().Find("vanilla:luf/3")) && !points::costume::Owned(*Live().Find("vanilla:luf/1")) &&
              points::costume::Owned(*Live().Find("vanilla:luf/4")),
          "costume.owned: the filter over the record bits");
    Check(points::costume::Label(*Live().Find("a:sun")) == "Sun 6P 5" && points::costume::Label(*Live().Find("a:moon")) == "6P",
          "costume.label: the provider with vanilla(), the default without");
    Check(points::costume::ProvidersOf("a:sun") == "costume.label (a)" && points::costume::ProvidersOf("a:moon").empty(),
          "the report's providers");
    bool dropped = false;
    for (const std::string& line : HookHub::Report()) dropped = dropped || line.find("'a:moon' is no costume of vanilla:luf") != std::string::npos;
    Check(dropped, "an added costume of another fighter is dropped with a note");
    mods::detail::ResetHookHubForTesting();
    Live() = costumes::Plan{};
}

}  // namespace

int main() {
    try {
        TestAgainstDol();
        TestIndexes();
        TestRefusals();
        TestOwned();
        TestRows();
        TestPoints();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: threw " << error.what() << "\n";
        return 1;
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "opga_costume_tests: pass\n";
    return 0;
}
