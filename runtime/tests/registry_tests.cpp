// The registries of the mod system (runtime/include/mods/registry.h; docs/mod-system-phase4.md step 3): the embedded
// vanilla entries against main.dol and the phase 2 namespaces, content files (adds, edits, their refusals), flags from
// a base and from edits (the mask-flag refusal), extended-id allocation through the id map (load order, the 0x40-0x5F
// gap, the 65th character, reserved ids never handed out, a re-added mod keeping its ids), the map's round trip and a
// refused map, FillCopies with extended entries (a base's row, the default row with its pointer column, a searched
// table's record before its terminator), Limit and MaskBits. With the workspace's main.dol (OPGA_TEST_DISC_DOL) the
// vanilla names and the searched tables' word-0 rule are checked against it; without it those checks are skipped.
#include "gx_guest_write.h"
#include "hle/audio/ax_internal.h"
#include "memory.h"
#include "mods/item_content.h"
#include "mods/item_types.h"
#include "mods/object_remap.h"
#include "mods/item_behaviour.h"  // phase 9 step 12
#include "mods/item_appear.h"     // phase 9 step 15
#include "mods/registry.h"
#include "mods/status_content.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"
#include "system_bridge.h"

#include "test_temp_dir.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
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

// tables.toml's flags, a few of them: third_super (tree), duck_race_mount (a value field), default_hidden (mask) and a
// stage "as:" flag.
const uint32_t kThirdSuper[] = {0, 1, 2, 3, 4, 5, 10};
const uint32_t kMountNami[] = {2};
const uint32_t kMountAce[] = {0x11};
const uint32_t kHidden[] = {16, 18, 22, 23};
const uint32_t kAsArb[] = {0xA};
const uint32_t kFaceHit[] = {8, 9, 0xA, 0xC, 0xD, 0x10, 0x11};   // Stage::Update 80062BF8 (phase 5 step 1)
const uint32_t kActor[] = {0x2000};
const uint32_t kPackB[] = {0, 1, 3, 4};   // MakeCharaPacPath 8003FEB4 and its two twins (phase 6 step 1)
const uint32_t kStorm[] = {0};            // UpdateGrid 801B7050, SetSecretAttackValues 801CF758 (phase 6 step 1)
const tables::FlagSet kSets[] = {
    {"character", "default_hidden", 1, true, kHidden, 4},
    {"character", "duck_race_mount", 4, false, kMountNami, 1},
    {"character", "duck_race_mount", 0x23, false, kMountAce, 1},
    {"character", "third_super", 1, false, kThirdSuper, 7},
    {"object_type", "support_actor", 1, false, kActor, 1},
    {"stage", "as:0xA", 1, false, kAsArb, 1},
    {"stage", "face_hit", 1, false, kFaceHit, 7},
    {"character", "pack_b_per_costume", 1, false, kPackB, 4},
    {"character", "gum_gum_storm", 1, false, kStorm, 1},
};
const tables::MaskRow kMasks[] = {
    {0x8007665Cu, "character", "default_hidden", 0xC50000u},
    {0x8007665Cu, "character", "default_locked", 0x245C0u},
};
const tables::Flags kFlags{kSets, 9, kMasks, 2};

Declaration Add(Kind kind, const std::string& mod, const std::string& name, const std::string& base = "") {
    Declaration declaration;
    declaration.kind = kind;
    declaration.mod = mod;
    declaration.name = name;
    declaration.base = base;
    const char* folder = Info(kind).folder != nullptr ? Info(kind).folder : KindName(kind);
    declaration.file = std::string("content/") + folder + "/" + name + "/" + KindName(kind) + ".toml";
    declaration.line = 1;
    // Phase 6 step 2 (mods/chara_content.h I1): a fighter without a base gives packs a, b, c and a costume; these
    // tests of the registry's rules give them, so such an entry is still taken.
    if (kind == Kind::Character && base.empty()) {
        declaration.roles = {"a", "b", "c"};
        declaration.costumes = 1;
    }
    return declaration;
}

Declaration Edit(Kind kind, const std::string& mod, const std::string& target) {
    Declaration declaration;
    declaration.kind = kind;
    declaration.mod = mod;
    declaration.edit = target;
    declaration.file = std::string("content/") + Info(kind).folder + "/x.toml";
    declaration.line = 1;
    return declaration;
}

BuildResult Run(const std::vector<Declaration>& declarations, std::optional<std::string> map = std::nullopt,
                const tables::Flags* flags = &kFlags) {
    BuildOptions options;
    options.flags = flags;
    options.mapText = std::move(map);
    return Build(EmbeddedRegistryFiles(), declarations, options);
}

const Entry* Find(const BuildResult& result, Kind kind, std::string_view id) { return result.set.Of(kind).Find(id); }

std::vector<uint8_t> ReadFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// ---- vanilla ----

void TestVanilla() {
    const BuildResult result = Run({});
    Check(result.report.empty(), "vanilla: the embedded registries load without a report line" + Dump(result.report));
    // Phase 9 step 2: status, item_effect, item and hazard are sparse (Size = the highest id + 1).
    const uint32_t counts[kKindCount] = {24, 42, 54, 8, 124, 99, 18, 10, 23, 10};
    const uint32_t sizes[kKindCount] = {24, 42, 54, 8, 124, 99, 0x20, 10, 0x102B, 0x110A};
    for (size_t k = 0; k < kKindCount; ++k) {
        const Registry& registry = result.set.registries[k];
        Check(registry.VanillaCount() == counts[k] && registry.AddedCount() == 0 && registry.Size() == sizes[k],
              std::string("vanilla: ") + KindName(registry.kind) + " has " + std::to_string(counts[k]) + " entries");
        for (const Entry& entry : registry.entries) {
            Check(entry.Vanilla() && entry.visible && entry.saveFallback == entry.id && entry.stringId == "vanilla:" + entry.name,
                  "vanilla: " + entry.stringId + " is visible and its own fallback");
        }
    }
    Check(Find(result, Kind::Character, "vanilla:luf")->id == 0 && Find(result, Kind::Character, "vanilla:zef")->id == 0x17,
          "vanilla: luf 0, zef 0x17");
    Check(Find(result, Kind::Stage, "vanilla:arb_a")->id == 0xA && Find(result, Kind::Stage, "vanilla:db7")->id == 0x29,
          "vanilla: arb_a 0xA, db7 0x29");
    Check(Find(result, Kind::Support, "vanilla:kjg")->id == 0 && Find(result, Kind::Support, "vanilla:zmc")->id == 0x35,
          "vanilla: kjg 0, zmc 0x35");
    Check(Find(result, Kind::SpecialGame, "vanilla:box_crusher")->id == 5, "vanilla: box_crusher 5");
    Check(Find(result, Kind::Belonging, "vanilla:123")->id == 123 && Find(result, Kind::EnemyGroup, "vanilla:98")->id == 98,
          "vanilla: numeric names");
    // Phase 9 step 2: the sparse registries and their values.
    const Entry* burning = Find(result, Kind::Status, "vanilla:burning");
    const Entry* dizzy = Find(result, Kind::Status, "vanilla:dizzy");
    Check(burning != nullptr && burning->id == 0 && burning->Value("hit_type") == 1 && burning->Value("duration") == 300 &&
              burning->Value("scaled_by_stat") == 1 && Find(result, Kind::Status, "vanilla:carried")->id == 0x12 &&
              Find(result, Kind::Status, "vanilla:frozen")->Value("hit_type") == std::nullopt && dizzy != nullptr &&
              dizzy->id == 0x1E && dizzy->Value("read_only") == 1 && Find(result, Kind::Status, "vanilla:invincible")->id == 0x1F,
          "vanilla: status ids, hit types and the read-only states");
    Check(result.set.Of(Kind::Status).FindId(8) == nullptr && result.set.Of(Kind::Status).FindId(0xA) == nullptr &&
              result.set.Of(Kind::Status).FindId(0xB) == nullptr,
          "vanilla: statuses 8, 0xA, 0xB are no entries");
    Check(Find(result, Kind::ItemEffect, "vanilla:sword")->id == 0 && Find(result, Kind::ItemEffect, "vanilla:free_support")->id == 9 &&
              Find(result, Kind::ItemEffect, "vanilla:jewel")->Value("mirror") == 0x100,
          "vanilla: item-effect slots");
    Check(Find(result, Kind::Item, "vanilla:barrel")->id == 0x1000 && Find(result, Kind::Item, "vanilla:capsule")->id == 0x102A &&
              Find(result, Kind::Item, "vanilla:meat")->Value("category") == 3 && Find(result, Kind::Hazard, "vanilla:fire_patch")->id == 0x1107 &&
              Find(result, Kind::Hazard, "vanilla:bee_swarm")->Value("category") == 5,
          "vanilla: item and hazard type ids");
    Check(result.set.Of(Kind::Item).extended.size() == 1 && result.set.Of(Kind::Item).extended[0].first == 0x1300 &&
              result.set.Of(Kind::Hazard).extended[0].last == 0x1FFF && result.set.Of(Kind::Status).extended[0].first == 0x20 &&
              result.set.Of(Kind::ItemEffect).extended[0].last == 0x3F && SharesIds(Kind::Item, Kind::Hazard) &&
              !SharesIds(Kind::Item, Kind::Status),
          "vanilla: the phase 9 extended ranges (item and hazard one block)");
    // Flags from tables.toml's sets.
    const Entry* luffy = Find(result, Kind::Character, "vanilla:luf");
    const Entry* nami = Find(result, Kind::Character, "vanilla:nam");
    Check(luffy->Flag("third_super") == 1 && luffy->Flag("duck_race_mount") == 0 && nami->Flag("duck_race_mount") == 4 &&
              Find(result, Kind::Character, "vanilla:ace")->Flag("duck_race_mount") == 0x23 &&
              Find(result, Kind::Character, "vanilla:enl")->Flag("default_hidden") == 1,
          "vanilla: the flags of tables.toml's sets");
    Check(Find(result, Kind::Stage, "vanilla:arb_a")->Flag("as:0xA") == 1, "vanilla: a stage's as: flag");
    Check(result.set.fields[0].at("duck_race_mount").value && result.set.fields[0].at("default_hidden").mask &&
              !result.set.fields[0].at("third_super").value,
          "vanilla: the field kinds");
    Check(result.set.ids.empty() && !result.mapChanged && result.assigned == 0, "vanilla: no ids, nothing to write");

     // Phase 4 step 7: the registries are the table schemas' id namespaces; the schema files hold no second id table
    // (schemas/ids.toml is gone, the bgm names are in bgm.toml).
    const tables::Catalog& catalog = tables::EmbeddedCatalog();
    size_t kinds = 0;
    for (const char* ns : mods::kRegistryNamespaces) {
        Check(KindFromName(ns).has_value() && catalog.registries.count(ns) == 1 && catalog.FindNamespace(ns) == nullptr,
              std::string("vanilla: ") + ns + " is a registry namespace of the schemas, with no names of its own");
        ++kinds;
    }
    Check(kinds == kKindCount, "vanilla: kRegistryNamespaces names every registry");
    Check(catalog.namespaces.size() == 1 && catalog.FindNamespace("bgm") != nullptr, "vanilla: bgm is the schemas' one namespace");
    Check(Find(result, Kind::Stage, "vanilla:arb_a")->id == 0x0A && Find(result, Kind::Stage, "vanilla:arb_0") == nullptr &&
              Find(result, Kind::Character, "vanilla:krk")->id == 13,
          "vanilla: stage codes are arb_a / arb_b (no arb_0), krk is 13");
}

uint32_t Be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }

void TestAgainstDol() {
    const std::vector<uint8_t> dol = ReadFile(OPGA_TEST_DISC_DOL);
    if (dol.size() < 0x100) {
        std::printf("registry: no main.dol at %s; the DOL checks are skipped\n", OPGA_TEST_DISC_DOL);
        return;
    }
    const auto at = [&](uint32_t address, uint32_t size) -> const uint8_t* {
        for (uint32_t i = 0; i < 18; ++i) {
            const uint32_t offset = Be32(&dol[4 * i]), start = Be32(&dol[0x48 + 4 * i]), length = Be32(&dol[0x90 + 4 * i]);
            if (length != 0 && address >= start && uint64_t{address} + size <= uint64_t{start} + length) {
                return dol.data() + offset + (address - start);
            }
        }
        return nullptr;
    };
    const auto code = [&](uint32_t address, uint32_t size) {
        const uint8_t* p = at(address, size);
        if (p == nullptr) return std::string("?");
        std::string text(reinterpret_cast<const char*>(p), size);
        return text.substr(0, text.find('\0'));
    };
    const BuildResult result = Run({});
    for (const Entry& entry : result.set.Of(Kind::Character).entries) {
        Check(code(0x802EF490u + 4 * entry.id, 4) == entry.name, "dol: character " + std::to_string(entry.id) + " is " + entry.name);
    }
    for (const Entry& entry : result.set.Of(Kind::Stage).entries) {
        Check(code(0x802EF790u + 9 * entry.id, 9) == entry.name, "dol: stage " + std::to_string(entry.id) + " is " + entry.name);
    }
    for (const Entry& entry : result.set.Of(Kind::Support).entries) {
        Check(code(0x802EF508u + 12 * entry.id, 4) == entry.name, "dol: support " + std::to_string(entry.id) + " is " + entry.name);
    }
    // Belongings: records 0-123, record 124 the end mark (+0x3C = -1).
    const uint8_t* belongings = at(0x80315174u, 125 * 0x40);
    bool marks = belongings != nullptr && Be32(belongings + 124 * 0x40 + 0x3C) == 0xFFFFFFFFu;
    for (uint32_t i = 0; belongings != nullptr && i < 124; ++i) marks &= Be32(belongings + i * 0x40 + 0x3C) != 0xFFFFFFFFu;
    Check(marks, "dol: 124 belonging records, then the end mark");
    // The searched tables keyed by a registry: word 0 of each vanilla record is a distinct id below the vanilla count,
    // and a terminator row has a negative word 0 (FillCopies' rule for the records of extended entries).
    struct Searched {
        const char* name;
        uint32_t address, stride, rows, count;
        bool terminator;
    };
    for (const Searched& table : {Searched{"character.own_supports", 0x802EF140u, 0x20, 25, 24, true},
                                  Searched{"stage.hooks", 0x8032A0F0u, 0x4C, 34, 34, false},
                                  Searched{"support.enemy_health", 0x8033B308u, 8, 55, 54, true},
                                  Searched{"support.object_type", 0x8030E6B8u, 8, 54, 54, false}}) {
        const uint8_t* rows = at(table.address, table.rows * table.stride);
        std::vector<bool> seen(table.count, false);
        bool ok = rows != nullptr;
        for (uint32_t row = 0; ok && row < table.count; ++row) {
            const uint32_t id = Be32(rows + row * table.stride);
            ok = id < table.count && !seen[id];
            if (ok) seen[id] = true;
        }
        if (ok && table.terminator) ok = (Be32(rows + table.count * table.stride) & 0x80000000u) != 0;
        Check(ok, std::string("dol: ") + table.name + " holds each id once in word 0" + (table.terminator ? ", then a terminator" : ""));
    }
    // Phase 6 step 11: the hook fields are the jump tables of Support::Init (0x8033FDA0: 80123FC8 class 0, FD4 1, FE0 2,
    // FEC 3, FF8 the default 0) and IsCharaInFlagSet (0x8033BB8C: 80073700 1, 80073708 0).
    const uint8_t* classes = at(0x8033FDA0u, 24 * 4);
    const uint8_t* pirates = at(0x8033BB8Cu, 24 * 4);
    bool hookFields = classes != nullptr && pirates != nullptr;
    for (uint32_t id = 0; hookFields && id < 24; ++id) {
        const uint32_t target = Be32(classes + 4 * id);
        const uint32_t cls = target == 0x80123FD4u ? 1 : target == 0x80123FE0u ? 2 : target == 0x80123FECu ? 3 : 0;
        const bool known = target == 0x80123FC8u || target == 0x80123FD4u || target == 0x80123FE0u ||
                           target == 0x80123FECu || target == 0x80123FF8u;
        const uint32_t pirate = Be32(pirates + 4 * id);
        const Entry& entry = result.set.Of(Kind::Character).entries[id];
        hookFields = known && (pirate == 0x80073700u || pirate == 0x80073708u) && entry.Flag("support_class") == cls &&
                     entry.Flag("pirate") == (pirate == 0x80073700u ? 1u : 0u);
    }
    Check(hookFields, "dol: support_class and pirate of the 24 fighters equal Support::Init's and IsCharaInFlagSet's tables");

    // Phase 9 step 2: the item and hazard ids and categories against the 117 built-in type records (0xD0 bytes from
    // 0x80307DE8: +8 the type id, +0xC the category). The item registry is every type below 0x1100 of categories 2-5
    // but 0x102B; the hazard registry the types 0x1100-0x1109.
    const uint8_t* records = at(0x80307DE8u, 117 * 0xD0);
    std::map<uint32_t, uint32_t> category;
    for (uint32_t i = 0; records != nullptr && i < 117; ++i) category[Be32(records + i * 0xD0 + 8)] = Be32(records + i * 0xD0 + 0xC);
    Check(category.size() == 117, "dol: 117 type records with distinct ids");
    std::set<uint32_t> items, hazards;
    for (const auto& [id, value] : category) {
        if (id < 0x1100 && value >= 2 && value <= 5 && id != 0x102B) items.insert(id);
        if (id >= 0x1100 && id <= 0x1109) hazards.insert(id);
    }
    for (const auto& [kind, ids] : {std::pair<Kind, const std::set<uint32_t>*>{Kind::Item, &items}, {Kind::Hazard, &hazards}}) {
        const Registry& registry = result.set.Of(kind);
        bool same = registry.entries.size() == ids->size();
        for (const Entry& entry : registry.entries) {
            const auto found = category.find(entry.id);
            same = same && ids->count(entry.id) == 1 && found != category.end() &&
                   entry.Value("category") == static_cast<int64_t>(found->second);
            if (!same) {
                Check(false, std::string("dol: ") + KindName(kind) + " " + entry.stringId + " is a record of its id and category");
                break;
            }
        }
        Check(same, std::string("dol: the ") + KindName(kind) + " registry is the " + std::to_string(ids->size()) +
                        " records of its range and categories");
    }
    // The statuses against CharaDamage::ApplyStatusEffect's jump table (0x80327058, 0x13 words): a case is li r31,<status>;
    // li r30,<frames>; li r29,<scaled>; cases 0, 4, 5 and 0xB are the "no status" exit 8003B34C.
    const uint8_t* cases = at(0x80327058u, 0x13 * 4);
    std::map<uint32_t, uint32_t> statusOf;   // hit type -> status
    bool table = cases != nullptr;
    for (uint32_t hit = 0; table && hit < 0x13; ++hit) {
        const uint32_t target = Be32(cases + 4 * hit);
        if (target == 0x8003B34Cu) continue;
        const uint8_t* body = at(target, 12);
        table = body != nullptr && (Be32(body) & 0xFFFF0000u) == 0x3BE00000u && (Be32(body + 4) & 0xFFFF0000u) == 0x3BC00000u &&
                (Be32(body + 8) & 0xFFFF0000u) == 0x3BA00000u;
        if (!table) break;
        const uint32_t status = Be32(body) & 0xFFFF, frames = Be32(body + 4) & 0xFFFF, scaled = Be32(body + 8) & 0xFFFF;
        statusOf[hit] = status;
        const Entry* entry = result.set.Of(Kind::Status).FindId(status);
        Check(entry != nullptr && entry->Value("hit_type") == static_cast<int64_t>(hit) &&
                  entry->Value("duration") == static_cast<int64_t>(frames) &&
                  entry->Value("scaled_by_stat") == static_cast<int64_t>(scaled),
              "dol: hit type " + std::to_string(hit) + " gives status " + std::to_string(status) + " for " +
                  std::to_string(frames) + " frames (scaled " + std::to_string(scaled) + ") as status.toml says");
    }
    Check(table && statusOf.size() == 15, "dol: ApplyStatusEffect's table has 15 status cases, the rest the no-status exit");
    for (const Entry& entry : result.set.Of(Kind::Status).entries) {
        const std::optional<int64_t> hit = entry.Value("hit_type");
        Check(!hit || statusOf.count(static_cast<uint32_t>(*hit)) == 1, "dol: " + entry.stringId + "'s hit type is a case");
        Check(entry.id <= 0x12 || entry.Value("read_only") == 1, "dol: " + entry.stringId + " is a slot 0-0x12 or read-only");
    }
    // CharaStatus::Set 800921F0: cmpwi r4,0x13 (80092200), the group 0xE-0x10 (cmpwi 0x11 8009220C, cmpwi 0xE 80092214),
    // then sth of the three slots' active words (+0x6C + 8 x id: +0xDC, +0xE4, +0xEC).
    const uint8_t* set = at(0x800921F0u, 0x70);
    std::set<uint32_t> group;
    for (uint32_t i = 0; set != nullptr && i < 0x70; i += 4) {
        if ((Be32(set + i) & 0xFFFF0000u) == 0xB0030000u) group.insert(((Be32(set + i) & 0xFFFF) - 0x6C) / 8);
    }
    Check(set != nullptr && Be32(set + 0x10) == 0x2C040013u && Be32(set + 0x1C) == 0x2C040011u && Be32(set + 0x24) == 0x2C04000Eu &&
              group == std::set<uint32_t>{0xE, 0xF, 0x10},
          "dol: CharaStatus::Set takes ids up to 0x13 and clears the group 0xE-0x10");
    for (const Entry& entry : result.set.Of(Kind::Status).entries) {
        Check((entry.Value("exclusive").value_or(0) != 0) == (group.count(entry.id) == 1), "dol: " + entry.stringId + "'s exclusive");
    }
    // The item-effect slots: the mirror masks of CharaStateFx::Update's table (0x80300B58 + 0x50) and the trees of
    // SetStatusForDuration 8009276C / SetStatusDefaultDuration 80092824 (cmpwi r4,9; cmpwi r4,4 / bge: no timer for 4-8;
    // cmpwi r4,0; stw r0 of the group's active words +0x1C + 8 x slot).
    const uint8_t* masks = at(0x80300B58u + 0x50, 10 * 4);
    for (const Entry& entry : result.set.Of(Kind::ItemEffect).entries) {
        Check(masks != nullptr && entry.id < 10 && entry.Value("mirror") == static_cast<int64_t>(Be32(masks + 4 * entry.id)),
              "dol: " + entry.stringId + "'s mirror bit is the table's");
    }
    for (const uint32_t setter : {0x8009276Cu, 0x80092824u}) {
        const uint8_t* code = at(setter, 0x98);
        std::set<uint32_t> cleared;
        bool tree = code != nullptr && Be32(code + 0xC) == 0x2C040009u && Be32(code + 0x20) == 0x2C040004u &&
                    Be32(code + 0x28) == 0x2C040000u;
        for (uint32_t i = 0; tree && i < 0x98; i += 4) {
            if ((Be32(code + i) & 0xFFFF0000u) == 0x90030000u) cleared.insert(((Be32(code + i) & 0xFFFF) - 0x1C) / 8);
        }
        char name[16];
        std::snprintf(name, sizeof(name), "%08X", setter);
        Check(tree && cleared == std::set<uint32_t>{0, 1, 2, 3, 9}, std::string("dol: the setter ") + name +
                                                                      " tests 9, 4 and 0 and clears slots 0-3 and 9");
        for (const Entry& entry : result.set.Of(Kind::ItemEffect).entries) {
            Check((entry.Value("exclusive").value_or(0) != 0) == (cleared.count(entry.id) == 1) &&
                      (entry.Value("timed").value_or(0) != 0) == (entry.id < 4 || entry.id == 9),
                  "dol: " + entry.stringId + "'s group and timer follow the setters' tree");
        }
    }
}

// Phase 6 step 11 (mods/registry.h HookFieldFlags): the hook fields are known with tables.toml's flags, copied from the
// base, settable, typed; without the flags they do not exist.
void TestHookFields() {
    Declaration luf = Add(Kind::Character, "mod-a", "luf", "vanilla:luf");
    Declaration nam = Add(Kind::Character, "mod-a", "nam", "vanilla:nam");
    nam.flags["support_class"] = {3, false};
    nam.flags["pirate"] = {0, true};
    Declaration bad = Add(Kind::Character, "mod-a", "bad", "vanilla:smk");
    bad.flags["support_class"] = {1, true};   // a value field written as a boolean
    Declaration edit = Edit(Kind::Character, "mod-b", "vanilla:smk");
    edit.flags["pirate"] = {1, true};
    const BuildResult result = Run({luf, nam, bad, edit});
    const Entry* l = Find(result, Kind::Character, "mod-a:luf");
    const Entry* n = Find(result, Kind::Character, "mod-a:nam");
    const Entry* b = Find(result, Kind::Character, "mod-a:bad");
    Check(l != nullptr && l->Flag("support_class") == 1 && l->Flag("pirate") == 1, "hook fields: copied from Luffy (1, pirate)");
    Check(n != nullptr && n->Flag("support_class") == 3 && n->Flag("pirate") == 0, "hook fields: set in [flags]");
    Check(b != nullptr && b->Flag("support_class") == 2 &&
              Has(result.report, "'support_class' is a value field (a number)", ReportLine::Level::Warning),
          "hook fields: support_class is a value field" + Dump(result.report));
    Check(Find(result, Kind::Character, "vanilla:smk")->Flag("pirate") == 1 &&
              !Has(result.report, "'pirate' is not a character flag", ReportLine::Level::Warning),
          "hook fields: a vanilla fighter's pirate can be edited");
    Check(result.set.FlagText(Kind::Character, "support_class", 2) == "0x02" &&
              result.set.FlagText(Kind::Character, "pirate", 1) == "true",
          "hook fields: the report's value text");
    const BuildResult bare = Run({}, std::nullopt, nullptr);
    Check(Find(bare, Kind::Character, "vanilla:luf")->flags.empty(), "hook fields: none without tables.toml's flags");
}

// ---- content ----

void TestContentFiles() {
    const fs::path root = test::RunTempDir("opga_registry_tests") / "content";
    test::RemoveTree(root);
    WriteText(root / "content/characters/probe/character.toml",
              "[character]\nbase = \"vanilla:luf\"\nsave_fallback = \"vanilla:luf\"\nvisible = true\ncode = \"prb\"\n\n"
              "[flags]\nthird_super = false\nduck_race_mount = 4\n\n[stats]\nlevel = 5\n");
    WriteText(root / "content/characters/zor.toml", "[character]\nedit = \"vanilla:zor\"\n[flags]\nthird_super = false\n");
    WriteText(root / "content/characters/flat.toml", "[character]\nbase = \"vanilla:luf\"\n");
    WriteText(root / "content/characters/folder-edit/character.toml", "[character]\nedit = \"vanilla:nam\"\n");
    WriteText(root / "content/characters/Bad Name/character.toml", "[character]\n");
    WriteText(root / "content/characters/renamed/character.toml", "[character]\nid = \"gear-luffy\"\n");
    WriteText(root / "content/characters/empty/readme.txt", "no character.toml");
    WriteText(root / "content/characters/notes.txt", "x");
    WriteText(root / "content/characters/broken.toml", "[character\n");
    WriteText(root / "content/stages/arena/stage.toml", "[stage]\nbase = \"vanilla:arb_a\"\nmusic = \"x\"\n\n[logic]\nupdate = \"script\"\n");
    WriteText(root / "content/supports/helper/support.toml", "[support]\ntype = 0x2040\n");
    std::vector<ReportLine> report;
    const std::vector<Declaration> declarations = CollectContent(root, "mod-a", report);
    std::string names;
    for (const Declaration& d : declarations) names += std::string(KindName(d.kind)) + ":" + (d.edit.empty() ? d.name : "edit " + d.edit) + " ";
    Check(names == "character:probe character:gear-luffy character:edit vanilla:zor stage:arena support:helper ",
          "content: the declarations in kind and file order: " + names + Dump(report));
    const Declaration* probe = nullptr;
    for (const Declaration& d : declarations) if (d.name == "probe") probe = &d;
    Check(probe != nullptr && probe->base == "vanilla:luf" && probe->saveFallback == "vanilla:luf" && probe->visible == true &&
              probe->flags.at("third_super") == std::pair<uint32_t, bool>{0, true} &&
              probe->flags.at("duck_race_mount") == std::pair<uint32_t, bool>{4, false} &&
              probe->file == "content/characters/probe/character.toml",
          "content: the fields of an add");
    // Phase 6 step 2: code and [stats] are character keys (mods/chara_content.h), read by the character plan.
    Check(!Has(report, "'code'", ReportLine::Level::Warning) && !Has(report, "'stats'", ReportLine::Level::Warning) &&
              !Has(report, "'music'", ReportLine::Level::Warning) &&  // a stage key since phase 5 step 2 (stage_content.h)
              Has(report, "'logic' is not read yet", ReportLine::Level::Warning) &&
              Has(report, "'type' is read by phase 6", ReportLine::Level::Warning),
          "content: the keys of later phases are warnings naming the phase (a stage's music is read now)" + Dump(report));
    Check(Has(report, "a new character is content/characters/<name>/character.toml; this file needs edit", ReportLine::Level::Error) &&
              Has(report, "an edit is content/characters/<name>.toml", ReportLine::Level::Error) &&
              Has(report, "'Bad Name' is not a name", ReportLine::Level::Error) &&
              Has(report, "not valid TOML", ReportLine::Level::Error) &&
              Has(report, "content/characters/empty/: no character.toml", ReportLine::Level::Warning) &&
              Has(report, "content/characters/notes.txt: not a .toml file", ReportLine::Level::Warning) &&
              Has(report, "the entry is 'mod-a:gear-luffy' (its id), not the folder name 'renamed'", ReportLine::Level::Note),
          "content: the refusals of the file shapes" + Dump(report));
    test::RemoveTree(root);
}

// ---- adds, edits, flags ----

void TestAddAndEdit() {
    Declaration probe = Add(Kind::Character, "mod-a", "probe", "vanilla:luf");
    probe.saveFallback = "vanilla:luf";
    probe.visible = true;
    probe.flags["third_super"] = {0, true};
    probe.flags["duck_race_mount"] = {0x23, false};
    probe.flags["no_such_flag"] = {1, true};
    probe.flags["default_hidden"] = {1, true};     // a mask field of an added entry: allowed
    Declaration arena = Add(Kind::Stage, "mod-a", "arena", "vanilla:arb_a");
    Declaration wrongBase = Add(Kind::Character, "mod-a", "nobase", "vanilla:xyz");
    Declaration modBase = Add(Kind::Character, "mod-b", "child", "mod-a:probe");
    Declaration badFallback = Add(Kind::Character, "mod-b", "fallback");
    badFallback.saveFallback = "mod-a:probe";
    Declaration twice = Add(Kind::Character, "mod-a", "probe");
    Declaration edit1 = Edit(Kind::Character, "mod-a", "vanilla:zor");
    edit1.flags["third_super"] = {0, true};
    Declaration edit2 = Edit(Kind::Character, "mod-b", "vanilla:zor");
    edit2.flags["third_super"] = {1, true};
    edit2.flags["duck_race_mount"] = {1, true};    // a value field written as a boolean
    Declaration maskEdit = Edit(Kind::Character, "mod-b", "vanilla:enl");
    maskEdit.flags["default_hidden"] = {0, true};
    Declaration modEdit = Edit(Kind::Character, "mod-b", "mod-a:probe");
    modEdit.flags["third_super"] = {1, true};
    Declaration unknownEdit = Edit(Kind::Stage, "mod-b", "vanilla:nowhere");
    Declaration special = Add(Kind::SpecialGame, "mod-b", "game");
    const BuildResult result = Run({probe, arena, wrongBase, modBase, badFallback, twice, edit1, edit2, maskEdit, modEdit,
                                    unknownEdit, special});
    const Entry* added = Find(result, Kind::Character, "mod-a:probe");
    Check(added != nullptr && added->id == 0x20 && added->base == 0 && added->saveFallback == 0 && added->visible,
          "add: mod-a:probe is 0x20, base luf, fallback luf, visible (phase 6 step 7)");
    Check(added != nullptr && added->Flag("third_super") == 1 && added->Flag("duck_race_mount") == 0x23 &&
              added->Flag("default_hidden") == 1 && added->flags.count("no_such_flag") == 0,
          "add: its flags: the base's, then its own (third_super set again by mod-b's edit)");
    const Entry* stage = Find(result, Kind::Stage, "mod-a:arena");
    Check(stage != nullptr && stage->id == 0x40 && stage->Flag("as:0xA") == 1, "add: mod-a:arena is 0x40 with its base's as:0xA");
    Check(Find(result, Kind::Character, "mod-a:nobase") == nullptr &&
              Has(result.report, "mod-a:nobase refused: base 'vanilla:xyz' is not a vanilla character", ReportLine::Level::Error),
          "add: an unknown base refuses the entry" + Dump(result.report));
    Check(Find(result, Kind::Character, "mod-b:child") == nullptr &&
              Has(result.report, "(a base is a vanilla entry)", ReportLine::Level::Error),
          "add: a mod entry is no base");
    const Entry* fallback = Find(result, Kind::Character, "mod-b:fallback");
    Check(fallback != nullptr && fallback->saveFallback == -1 &&
              Has(result.report, "save_fallback 'mod-a:probe' of mod-b:fallback is not a vanilla character", ReportLine::Level::Error),
          "add: a non-vanilla save_fallback is an error, the entry keeps the empty value");
    Check(Has(result.report, "mod-a:probe refused: a second character of that name", ReportLine::Level::Error),
          "add: a second entry of one name is refused");
    // Phase 6 step 7 (mods/chara_pages.h): a character's visible = true is honoured (the character select's runtime pages).
    Check(Find(result, Kind::Character, "mod-a:probe") != nullptr && Find(result, Kind::Character, "mod-a:probe")->visible &&
              !Has(result.report, "stays hidden (visible = false)", ReportLine::Level::Note),
          "add: a character's visible = true is honoured");
    Check(Has(result.report, "'no_such_flag' is not a character flag of tables.toml", ReportLine::Level::Warning),
          "flags: an unknown field is a warning");
    Check(Has(result.report, "'duck_race_mount' is a value field (a number)", ReportLine::Level::Warning),
          "flags: a value field written as a boolean is a warning");
    Check(Has(result.report, "'default_hidden' of vanilla:enl cannot be edited", ReportLine::Level::Warning) &&
              Find(result, Kind::Character, "vanilla:enl")->Flag("default_hidden") == 1,
          "flags: a mask field of a vanilla entry cannot be edited");
    Check(Find(result, Kind::Character, "vanilla:zor")->Flag("third_super") == 1, "edit: the later mod's value wins");
    Check(Has(result.report, "edit 'vanilla:nowhere' names no stage entry", ReportLine::Level::Error), "edit: an unknown target");
    Check(Has(result.report, "mod-b:game refused: mods add no special_game entries in phase 4", ReportLine::Level::Error),
          "add: special games take no entries in phase 4");
    // The flag rows with what they replace.
    std::string rows;
    for (const FlagChange& c : result.set.flagChanges) {
        rows += c.stringId + " " + c.field + "=" + std::to_string(c.value) + " was " + std::to_string(c.was) + " over " + c.over +
                " by " + c.mod + "; ";
    }
    Check(rows == "mod-a:probe default_hidden=1 was 0 over base by mod-a; mod-a:probe duck_race_mount=35 was 0 over base by mod-a; "
                  "mod-a:probe third_super=0 was 1 over base by mod-a; vanilla:zor third_super=0 was 1 over vanilla by mod-a; "
                  "vanilla:zor third_super=1 was 0 over mod-a by mod-b; mod-a:probe third_super=1 was 0 over mod-a by mod-b; ",
          "flags: the rows: " + rows);
    Check(result.set.FlagText(Kind::Character, "duck_race_mount", 0x23) == "0x23" &&
              result.set.FlagText(Kind::Character, "third_super", 1) == "true",
          "flags: the report's value text");
    // Without tables.toml's flags, fields are not checked.
    Declaration loose = Add(Kind::Character, "mod-a", "loose");
    loose.flags["anything"] = {1, true};
    const BuildResult unchecked = Run({loose}, std::nullopt, nullptr);
    Check(Find(unchecked, Kind::Character, "mod-a:loose")->Flag("anything") == 1 &&
              Has(unchecked.report, "are not checked (no tables layout is linked", ReportLine::Level::Note),
          "flags: without a layout they are taken as written, with a note");
}

// ---- ids ----

void TestAllocation() {
    // Load order gives the ids; characters skip 0x40-0x5F.
    std::vector<Declaration> many;
    for (int i = 0; i < 65; ++i) many.push_back(Add(Kind::Character, "many", "c" + std::to_string(i)));
    const BuildResult result = Run(many);
    Check(Find(result, Kind::Character, "many:c0")->id == 0x20 && Find(result, Kind::Character, "many:c31")->id == 0x3F &&
              Find(result, Kind::Character, "many:c32")->id == 0x60 && Find(result, Kind::Character, "many:c63")->id == 0x7F,
          "ids: 0x20-0x3F, then 0x60-0x7F in load order");
    bool gap = true;
    for (const Entry& entry : result.set.Of(Kind::Character).entries) gap &= entry.id < 0x40 || entry.id >= 0x60;
    Check(gap, "ids: no character takes 0x40-0x5F");
    Check(Find(result, Kind::Character, "many:c64") == nullptr && result.assigned == 64 && result.refused == 1 &&
              Has(result.report, "many:c64 refused: no free character id (0x20-0x3F, 0x60-0x7F: 64 ids, 0 reserved",
                  ReportLine::Level::Error),
          "ids: the 65th character is refused" + Dump(result.report));
    Check(result.set.Of(Kind::Character).Size() == 0x80, "ids: Size is the highest id + 1");
    Check(result.mapChanged && result.set.ids.size() == 64 && result.set.ids.front().state == "assigned",
          "ids: every assignment goes into the map");

    // Two starts: the map keeps the ids; another mod loaded before keeps nothing from them.
    const BuildResult first = Run({Add(Kind::Character, "registry-probe", "probe", "vanilla:luf"),
                                   Add(Kind::Stage, "registry-probe", "arena", "vanilla:arb_a")});
    Check(Find(first, Kind::Character, "registry-probe:probe")->id == 0x20 && Find(first, Kind::Stage, "registry-probe:arena")->id == 0x40,
          "ids: the first start assigns 0x20 and 0x40");
    const BuildResult second = Run({Add(Kind::Character, "registry-other", "other"), Add(Kind::Stage, "registry-other", "field", "vanilla:fsm_a"),
                                    Add(Kind::Character, "registry-probe", "probe", "vanilla:luf"),
                                    Add(Kind::Stage, "registry-probe", "arena", "vanilla:arb_a")},
                                   first.mapText);
    Check(Find(second, Kind::Character, "registry-probe:probe")->id == 0x20 &&
              Find(second, Kind::Stage, "registry-probe:arena")->id == 0x40 &&
              Find(second, Kind::Character, "registry-other:other")->id == 0x21 &&
              Find(second, Kind::Stage, "registry-other:field")->id == 0x41 && second.kept == 2 && second.assigned == 2,
          "ids: a mod loaded before keeps nobody's id");
    // The probe removed: its ids stay reserved and a new entry does not get them.
    const BuildResult third = Run({Add(Kind::Character, "registry-other", "other"), Add(Kind::Character, "registry-third", "new")},
                                  second.mapText);
    Check(Find(third, Kind::Character, "registry-third:new")->id == 0x22 && third.reserved == 3,
          "ids: a removed mod's ids are reserved, a new entry takes the next free id");
    bool reservedRows = false;
    for (const IdState& id : third.set.ids) reservedRows |= id.stringId == "registry-probe:probe" && id.id == 0x20 && id.state == "reserved";
    Check(reservedRows && Has(third.report, "character id 0x20 stays reserved for registry-probe:probe", ReportLine::Level::Note),
          "ids: the reserved ids are reported");
    // Re-added: the same ids again.
    const BuildResult fourth = Run({Add(Kind::Character, "registry-probe", "probe", "vanilla:luf"),
                                    Add(Kind::Stage, "registry-probe", "arena", "vanilla:arb_a")},
                                   third.mapText);
    Check(Find(fourth, Kind::Character, "registry-probe:probe")->id == 0x20 && Find(fourth, Kind::Stage, "registry-probe:arena")->id == 0x40 &&
              !fourth.mapChanged && fourth.kept == 2,
          "ids: a re-added mod gets its ids back and the map is unchanged");
    // A range used up by reserved ids: the new entry is refused, the reserved ids are not handed out.
    const BuildResult full = Run(many);
    std::vector<Declaration> late = {Add(Kind::Character, "late", "one")};
    const BuildResult refused = Run(late, full.mapText);
    Check(Find(refused, Kind::Character, "late:one") == nullptr && refused.reserved == 64 &&
              Has(refused.report, "late:one refused: no free character id (0x20-0x3F, 0x60-0x7F: 64 ids, 64 reserved",
                  ReportLine::Level::Error),
          "ids: reserved ids are never handed out" + Dump(refused.report));
}

void TestMap() {
    const BuildResult built = Run({Add(Kind::Character, "a", "x"), Add(Kind::Stage, "a", "y", "vanilla:fsm_a"), Add(Kind::Support, "b", "z")});
    std::array<std::vector<Range>, kKindCount> ranges;
    for (size_t k = 0; k < kKindCount; ++k) ranges[k] = built.set.registries[k].extended;
    const MapParse parsed = ParseIdMap(built.mapText, "ids.toml", ranges);
    Check(parsed.Ok() && parsed.map.entries.size() == 3 && parsed.map.Find(Kind::Character, "a:x") == 0x20u &&
              parsed.map.Find(Kind::Stage, "a:y") == 0x40u && parsed.map.Find(Kind::Support, "b:z") == 0x40u,
          "map: the round trip");
    Check(RenderIdMap(parsed.map) == built.mapText, "map: rendering the parsed map gives the same text");
    Check(built.mapText.find("[character]\n\"a:x\" = 0x20\n") != std::string::npos && built.mapText.find("[format]\nversion = 1\n") != std::string::npos,
          "map: the text:\n" + built.mapText);
    const auto refused = [&](const std::string& text, std::string_view why) {
        const MapParse bad = ParseIdMap(text, "ids.toml", ranges);
        bool found = false;
        for (const std::string& error : bad.errors) found |= error.find(why) != std::string::npos;
        Check(!bad.Ok() && found, "map: refused (" + std::string(why) + "): " + (bad.errors.empty() ? "" : bad.errors.front()));
    };
    refused("[format\n", "not valid TOML");
    refused("[character]\n\"a:x\" = 0x20\n", "no [format] version = 1");
    refused("[format]\nversion = 2\n", "format version 2 is newer");
    refused("[format]\nversion = 1\n[character]\n\"a:x\" = 0x40\n", "outside the extended ids");
    refused("[format]\nversion = 1\n[character]\n\"a:x\" = 0x20\n\"a:y\" = 0x20\n", "held twice");
    refused("[format]\nversion = 1\n[character]\n\"vanilla:luf\" = 0x20\n", "is not <mod>:<name>");
    refused("[format]\nversion = 1\n[fighters]\n\"a:x\" = 0x20\n", "is not a registry table");
    refused("[format]\nversion = 1\n[special_game]\n\"a:x\" = 0x20\n", "outside the extended ids (none)");

    // A refused map: every entry gets a new id, the start says so, and the old file is kept as .bad.
    const BuildResult rebuilt = Run({Add(Kind::Character, "a", "x")}, std::string("[format]\nversion = 1\n[character]\n\"a:x\" = 0x7F\n\"b:y\" = 0x7F\n"));
    Check(rebuilt.mapRefused && rebuilt.mapChanged && Find(rebuilt, Kind::Character, "a:x")->id == 0x20 &&
              Has(rebuilt.report, "the id map is refused: USA/ModSaves/ids.toml:", ReportLine::Level::Error),
          "map: a refused map is rebuilt with a report error" + Dump(rebuilt.report));
    const fs::path dir = test::RunTempDir("opga_registry_tests") / "map";
    test::RemoveTree(dir);
    const fs::path file = dir / "USA" / "ModSaves" / "ids.toml";
    std::string error;
    WriteText(file, "[broken\n");
    Check(WriteIdMap(file, rebuilt.mapText, true, error), "map: written: " + error);
    const std::vector<uint8_t> written = ReadFile(file), bad = ReadFile(fs::path(file).concat(".bad"));
    Check(std::string(written.begin(), written.end()) == rebuilt.mapText && std::string(bad.begin(), bad.end()) == "[broken\n" &&
              !fs::exists(fs::path(file).concat(".tmp")),
          "map: the new map is in place, the refused one kept as ids.toml.bad, no .tmp left");
    Check(WriteIdMap(file, built.mapText, false, error) && ReadFile(fs::path(file).concat(".bad")).size() == 8,
          "map: a second write replaces the map and leaves the .bad alone: " + error);
    test::RemoveTree(dir);
}

// ---- the tables ----

constexpr uint32_t kGuestBase = 0x80000000u;
constexpr uint32_t kIdTable = 0x80010000u;        // 24 rows of 8: a value word and a pointer word
constexpr uint32_t kSearched = 0x80010200u;       // 4 rows of 8: ids 0-2 in word 0, then a terminator (-1)
constexpr uint32_t kHooks = 0x80010300u;          // 3 rows of 8: ids 0-2, no terminator

void TestFill() {
    const tables::TableCopy copies[] = {
        {"character.test", "character", kIdTable, 8, 24, 0x40, 0x80020000u, 0x200, tables::Fill::Id, false, nullptr, 0},
        {"character.own_supports", "character", kSearched, 8, 4, 16, 0x80020200u, 0x80, tables::Fill::Searched, false, nullptr, 0},
        {"stage.hooks", "stage", kHooks, 8, 3, 0x48, 0x80020300u, 0x240, tables::Fill::Searched, false, nullptr, 0},
    };
    const tables::Layout layout{1u, 0x80020000u, 0x600u, copies, 3u, 0u, false, "test"};
    tables::BufferMemory memory(kGuestBase, 0x40000);
    auto put = [&](uint32_t address, uint32_t value) {
        const uint8_t raw[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
                                static_cast<uint8_t>(value)};
        memory.Write(address, raw, 4);
    };
    auto word = [&](uint32_t address) {
        uint8_t raw[4] = {};
        memory.Read(address, raw, 4);
        return Be32(raw);
    };
    for (uint32_t row = 0; row < 24; ++row) {
        put(kIdTable + 8 * row, 0x100 + row);             // a value
        put(kIdTable + 8 * row + 4, 0x80300000u + row);   // a pointer
    }
    for (uint32_t row = 0; row < 3; ++row) {
        put(kSearched + 8 * row, row);
        put(kSearched + 8 * row + 4, 0x500 + row);
        put(kHooks + 8 * row, row);
        put(kHooks + 8 * row + 4, 0x80400000u + row);
    }
    put(kSearched + 24, 0xFFFFFFFFu);
    put(kSearched + 28, 0x77);
    const std::vector<tables::ExtendedEntry> extended = {{"character", 0x20, 1}, {"character", 0x21, -1}, {"stage", 0x40, 2}};
    const tables::FillResult result = tables::FillCopies(layout, memory, extended);
    Check(result.problems.empty() && result.extendedRows == 5, "fill: five rows of extended entries (2 + 2 records + 1)");
    Check(word(0x80020000u + 8 * 0x20) == 0x101 && word(0x80020000u + 8 * 0x20 + 4) == 0x80300001u,
          "fill id: 0x20 holds its base's row (1)");
    Check(word(0x80020000u + 8 * 0x21) == 0 && word(0x80020000u + 8 * 0x21 + 4) == 0x80300000u,
          "fill id: 0x21 without a base: zero, with row 0's pointer column");
    Check(word(0x80020000u + 8 * 0x22) == 0x100 && word(0x80020000u + 8 * 0x22 + 4) == 0x80300000u,
          "fill id: an id without an entry keeps row 0");
    Check(word(0x80020200u + 24) == 0x20 && word(0x80020200u + 28) == 0x501 && word(0x80020200u + 32) == 0x21 &&
              word(0x80020200u + 36) == 0 && word(0x80020200u + 40) == 0xFFFFFFFFu && word(0x80020200u + 44) == 0x77,
          "fill searched: records of 0x20 (base 1) and 0x21 (zero), then the terminator moved behind them");
    Check(word(0x80020300u + 24) == 0x40 && word(0x80020300u + 28) == 0x80400002u && word(0x80020300u + 32) == 0,
          "fill searched: stage.hooks gets a 4th record, word 0 = 0x40, its base's hooks");
    const std::vector<uint8_t> bytes = [&] {
        std::vector<uint8_t> out(24 * 8);
        memory.Read(kIdTable, out.data(), out.size());
        return out;
    }();
    Check(tables::PointerColumns(copies[0], bytes) == std::vector<uint32_t>{4}, "fill: the pointer column of the id table");
    // No extended entries: every copy as before step 3.
    tables::BufferMemory plain(kGuestBase, 0x40000);
    std::vector<uint8_t> source(0x40000);
    memory.Read(kGuestBase, source.data(), 0x20000);
    plain.Write(kGuestBase, source.data(), 0x20000);
    tables::FillCopies(layout, plain, {});
    std::vector<uint8_t> a(0x80), b(0x80);
    plain.Read(0x80020200u, a.data(), a.size());
    Check(Be32(a.data() + 24) == 0xFFFFFFFFu && Be32(a.data() + 32) == 0, "fill searched without entries: the terminator stays in place");
}

void TestLimitAndMask() {
    const BuildResult result = Run({Add(Kind::Character, "a", "x", "vanilla:enl"), Add(Kind::Character, "a", "y", "vanilla:luf")});
    const Registry& characters = result.set.Of(Kind::Character);
    Check(Limit(characters, Over::Ids, Body::Read, 0x18, 0) == 0x22 && Limit(characters, Over::Ids, Body::Read, 0x17, -1) == 0x21,
          "limit: ids / read widens to the highest id + 1");
    Check(Limit(characters, Over::Entries, Body::Order, 0x18, 0) == 26 && Limit(characters, Over::Entries, Body::Read, 0x19, 1) == 27,
          "limit: entries widens to the entry count");
    Check(Limit(characters, Over::Ids, Body::Write, 0x18, 0) == 0x18 && Limit(characters, Over::Entries, Body::Fixed, 0x18, 0) == 0x18 &&
              Limit(characters, Over::Split, Body::Read, 0x18, 0) == 0x18,
          "limit: write, fixed and split keep the vanilla value");
    const BuildResult none = Run({});
    Check(Limit(none.set.Of(Kind::Character), Over::Ids, Body::Read, 0x18, 0) == 0x18 &&
              Limit(none.set.Of(Kind::Support), Over::Entries, Body::Order, 0x37, 1) == 0x37,
          "limit: without mod entries every word is the vanilla immediate");
    Check(MaskBits(result.set, &kFlags, Kind::Character, 0x8007665Cu, 0x10) == 0x10000u, "mask: a vanilla id is 1 << id");
    Check(MaskBits(result.set, &kFlags, Kind::Character, 0x8007665Cu, 0x20) == 0xC50000u,
          "mask: an extended id based on Eneru has default_hidden's mask");
    Check(MaskBits(result.set, &kFlags, Kind::Character, 0x8007665Cu, 0x21) == 0 &&
              MaskBits(result.set, &kFlags, Kind::Character, 0x8007665Cu, 0x30) == 0,
          "mask: an extended id without the flag, and an id no entry has, give 0");
    const std::vector<tables::ExtendedEntry> entries = ExtendedEntries(result.set);
    Check(entries.size() == 2 && entries[0].key == "character" && entries[0].id == 0x20 && entries[0].base == 0x10 &&
              entries[1].id == 0x21 && entries[1].base == 0,
          "extended entries for FillCopies");
}

}  // namespace

// Phase 4 step 4 (G7, G8): the words and flag tables WriteWords writes, with no mod entry (every word the vanilla
// immediate, every table the vanilla sets), with hidden entries (ids / read widened to 0x21, write rows unchanged, an
// entries row over an order table unchanged, over a searched table + the added entries) and the texman step count.
void TestWords() {
    constexpr uint32_t kWords = 0x80030000u;
    const int64_t splitRanges[] = {0x20, -1};
    const tables::BoundWord bounds[] = {
        {0x80001000u, "character", 0x18, 0, tables::BoundOver::Ids, tables::BoundBody::Read, -1, 0, 0, 0, kWords + 0x00},
        {0x80001004u, "character", 0x17, -1, tables::BoundOver::Ids, tables::BoundBody::Read, -1, 0, 0, 0, kWords + 0x04},
        {0x80001008u, "character", 0x18, 0, tables::BoundOver::Ids, tables::BoundBody::Write, -1, 0, 0, 0, kWords + 0x08},
        {0x8000100Cu, "character", 0x18, 0, tables::BoundOver::Entries, tables::BoundBody::Order, static_cast<int32_t>(tables::Fill::Order), 0, 0, 0, kWords + 0x0C},
        {0x80001010u, "stage", 0x22, 0, tables::BoundOver::Entries, tables::BoundBody::Order, static_cast<int32_t>(tables::Fill::Searched), 0, 0, 0, kWords + 0x10},
        {0x80001014u, "texman_slot", 3, 0, tables::BoundOver::Entries, tables::BoundBody::Write, -1, 0x60, 4, 11, kWords + 0x14},
        {0x80001018u, "character", 0x1B, 0, tables::BoundOver::Entries, tables::BoundBody::Write, -1, 0x20, 0x24, 0, kWords + 0x18},
        {0x8000101Cu, "item", 0x75, 0, tables::BoundOver::Entries, tables::BoundBody::Read, -1, 0, 0, 0, kWords + 0x1C},
        // 800626DC: cmplwi 0x21 over the 34 stages with spawn points (42 stages): covers fewer ids, stays vanilla.
        {0x80001028u, "stage", 0x21, -1, tables::BoundOver::Ids, tables::BoundBody::Read, -1, 0, 0, 0, kWords + 0x24},
    };
    const tables::EndWord ends[] = {{0x80001020u, "item.hit_types", "hit_type", 225, kWords + 0x20}};
    const tables::FlagTable flagTables[] = {{"character", "third_super", kWords + 0x100},
                                            {"character", "duck_race_mount", kWords + 0x200},
                                            {"stage", "face_hit", kWords + 0x800},
                                            {"stage", "as:0xA", kWords + 0x900},
                                            {"character", "pack_b_per_costume", kWords + 0xA00},
                                            {"character", "gum_gum_storm", kWords + 0xB00}};
    const tables::SplitTable splits[] = {{0x80001024u, "character", 0x18, splitRanges, 1, true, 0x1C, kWords + 0x300}};
    const tables::MaskTable masks[] = {{0x8007665Cu, "character", kWords + 0x400}};
    const tables::Words words{1u, kWords, kWords + 0xC00, bounds, 9, ends, 1, flagTables, 6, splits, 1, masks, 1, 10, 5, 1};
    auto byteAt = [](tables::BufferMemory& memory, uint32_t address) {
        uint8_t b = 0;
        memory.Read(address, &b, 1);
        return b;
    };
    auto wordAt = [](tables::BufferMemory& memory, uint32_t address) {
        uint8_t raw[4] = {};
        memory.Read(address, raw, 4);
        return Be32(raw);
    };

    // No mod entries: the vanilla immediates and sets (texman's steps widen with its copy in any case).
    const BuildResult none = Run({});
    tables::BufferMemory plain(kGuestBase, 0x40000);
    const WordsResult vanilla = WriteWords(words, none.set, &kFlags, plain);
    Check(vanilla.problems.empty() && vanilla.bounds == 9 && vanilla.ends == 1, "words: every word written");
    Check(wordAt(plain, kWords) == 0x18 && wordAt(plain, kWords + 4) == 0x17 && wordAt(plain, kWords + 8) == 0x18 &&
              wordAt(plain, kWords + 0xC) == 0x18 && wordAt(plain, kWords + 0x10) == 0x22 && wordAt(plain, kWords + 0x18) == 0x1B &&
              wordAt(plain, kWords + 0x1C) == 0x75 && wordAt(plain, kWords + 0x20) == 225,
          "words without mod entries: the vanilla immediates");
    Check(wordAt(plain, kWords + 0x14) == 11, "words: the texman step count widens with its copy (11 steps of 0x60)");
    Check(vanilla.widened.size() == 1 && vanilla.widened[0].at == 0x80001014u && vanilla.flagBytes == 0,
          "words without mod entries: only texman's steps differ, every table holds the vanilla sets");
    std::string third;
    for (uint32_t id = 0; id < 0x20; ++id) third += byteAt(plain, kWords + 0x100 + id) ? '1' : '0';
    Check(third == "11111100001000000000000000000000", "flags: third_super holds the vanilla ids 0-5 and 10: " + third);
    std::string face;
    for (uint32_t id = 0; id < 0x42; ++id) face += byteAt(plain, kWords + 0x800 + id) ? '1' : '0';
    Check(face == "000000001110110011" + std::string(0x42 - 18, '0'), "flags: face_hit holds the vanilla stages 8-0xA, 0xC, 0xD, 0x10, 0x11: " + face);
    Check(byteAt(plain, kWords + 0x200 + 2) == 4 && byteAt(plain, kWords + 0x200 + 0x11) == 0x23 && byteAt(plain, kWords + 0x200 + 3) == 0,
          "flags: a value field holds its values");
    Check(byteAt(plain, kWords + 0x300 + 0x17) == 0 && byteAt(plain, kWords + 0x300 + 0x18) == 0 && byteAt(plain, kWords + 0x300 + 0x1B) == 0 &&
              byteAt(plain, kWords + 0x300 + 0x1C) == 1 && byteAt(plain, kWords + 0x300 + 0xFF) == 1,
          "split: nothing forced below the range's hi, the range forces hi and up");
    Check(wordAt(plain, kWords + 0x400 + 4 * 0x10) == 0x10000u && wordAt(plain, kWords + 0x400 + 4 * 0x20) == 0 &&
              wordAt(plain, kWords + 0x400 + 4 * 0x41) == 2 && wordAt(plain, kWords + 0x400 + 4 * 0x60) == 0,
          "mask: 1 << id below 0x20, the vanilla slw above (0 for 0x20-0x3F, 1 << (id & 31) for 0x40-0x5F)");

    // Hidden entries: character 0x20 (base Luffy) and a stage 0x40; an edit drops Luffy's third_super.
    Declaration edit = Edit(Kind::Character, "b", "vanilla:luf");
    edit.flags["third_super"] = {0, true};
    const BuildResult hidden = Run({Add(Kind::Character, "a", "probe", "vanilla:luf"), Add(Kind::Stage, "a", "arena", "vanilla:arb_a"), edit});
    tables::BufferMemory memory(kGuestBase, 0x40000);
    const WordsResult widened = WriteWords(words, hidden.set, &kFlags, memory);
    Check(widened.problems.empty(), "words with hidden entries: no problem");
    Check(wordAt(memory, kWords) == 0x21 && wordAt(memory, kWords + 4) == 0x20, "words: ids / read = the highest id + 1 (+ delta)");
    Check(wordAt(memory, kWords + 8) == 0x18 && wordAt(memory, kWords + 0x18) == 0x1B, "words: write rows keep the vanilla immediate");
    Check(wordAt(memory, kWords + 0xC) == 0x18, "words: an entries row over an order table keeps the vanilla count (nothing is appended)");
    Check(wordAt(memory, kWords + 0x10) == 0x23, "words: an entries row over a searched table counts the added entry's record");
    Check(wordAt(memory, kWords + 0x1C) == 0x75 && wordAt(memory, kWords + 0x20) == 225, "words: keys without a registry keep their values");
    Check(byteAt(memory, kWords + 0x100) == 0 && byteAt(memory, kWords + 0x101) == 1 && byteAt(memory, kWords + 0x100 + 0x20) == 1,
          "flags: the edit clears Luffy's third_super; the hidden entry has its base's flags");
    Check(byteAt(memory, kWords + 0x300 + 0x20) == 1 && byteAt(memory, kWords + 0x300 + 0x1F) == 1,
          "split: the extended range [0x20, Size) is forced (and the range's ids from hi)");
    Check(wordAt(memory, kWords + 0x24) == 0x21, "words: an ids row over fewer ids than its registry stays vanilla");
    Check(widened.widened.size() == 4, "words: ids / read twice, the searched count and texman differ from vanilla");

    // Phase 5 step 1: an extended stage plays as its base: 0x40 (arb_a) and 0x41 (drm_a) have face_hit, 0x42 (fsm_a) not;
    // only 0x40 has as:0xA.
    const BuildResult stages = Run({Add(Kind::Stage, "a", "arena", "vanilla:arb_a"), Add(Kind::Stage, "a", "drum", "vanilla:drm_a"),
                                    Add(Kind::Stage, "a", "docks", "vanilla:fsm_a")});
    tables::BufferMemory stageMemory(kGuestBase, 0x40000);
    Check(WriteWords(words, stages.set, &kFlags, stageMemory).problems.empty(), "words with three hidden stages: no problem");
    Check(byteAt(stageMemory, kWords + 0x800 + 0x40) == 1 && byteAt(stageMemory, kWords + 0x800 + 0x41) == 1 && byteAt(stageMemory, kWords + 0x800 + 0x42) == 0 &&
              byteAt(stageMemory, kWords + 0x800 + 0xA) == 1 && byteAt(stageMemory, kWords + 0x800 + 0xB) == 0,
          "flags: face_hit copied from the base (arb_a, drm_a set; fsm_a clear)");
    Check(byteAt(stageMemory, kWords + 0x900 + 0x40) == 1 && byteAt(stageMemory, kWords + 0x900 + 0x41) == 0 && byteAt(stageMemory, kWords + 0x900 + 0xA) == 1,
          "flags: as:0xA only for arb_a and the stage based on it");
    const Entry* drum = Find(stages, Kind::Stage, "a:drum");
    Check(drum != nullptr && drum->id == 0x41 && drum->Flag("face_hit") == 1 && drum->Flag("as:0xA") == 0,
          "entries: the stage based on drm_a carries face_hit from its base");

    // Phase 6 step 1: an extended fighter plays as its base: 0x20 (luf) and 0x21 (uso) take pack b per costume, 0x22
    // (cho) does not; only 0x20 has gum_gum_storm.
    std::string packB;
    for (uint32_t id = 0; id < 0x18; ++id) packB += byteAt(plain, kWords + 0xA00 + id) ? '1' : '0';
    Check(packB == "110110000000000000000000", "flags: pack_b_per_costume holds the vanilla ids 0, 1, 3, 4: " + packB);
    const BuildResult fighters = Run({Add(Kind::Character, "a", "luf", "vanilla:luf"), Add(Kind::Character, "a", "uso", "vanilla:uso"),
                                      Add(Kind::Character, "a", "cho", "vanilla:cho")});
    tables::BufferMemory fighterMemory(kGuestBase, 0x40000);
    Check(WriteWords(words, fighters.set, &kFlags, fighterMemory).problems.empty(), "words with three hidden fighters: no problem");
    Check(byteAt(fighterMemory, kWords + 0xA00 + 0x20) == 1 && byteAt(fighterMemory, kWords + 0xA00 + 0x21) == 1 &&
              byteAt(fighterMemory, kWords + 0xA00 + 0x22) == 0 && byteAt(fighterMemory, kWords + 0xA00 + 5) == 0,
          "flags: pack_b_per_costume copied from the base (luf, uso set; cho clear)");
    Check(byteAt(fighterMemory, kWords + 0xB00 + 0x20) == 1 && byteAt(fighterMemory, kWords + 0xB00 + 0x21) == 0 &&
              byteAt(fighterMemory, kWords + 0xB00) == 1,
          "flags: gum_gum_storm only for Luffy and the fighter based on him");
    const Entry* uso = Find(fighters, Kind::Character, "a:uso");
    Check(uso != nullptr && uso->id == 0x21 && uso->Flag("pack_b_per_costume") == 1 && uso->Flag("gum_gum_storm") == 0,
          "entries: the fighter based on uso carries pack_b_per_costume from its base");
}

// ---- phase 4 step 7: table patches on registry ids ----

void TestTablePatches() {
    // Mod "probe" adds a character and a stage; mod "off" is not on, its character's id reserved in the map.
    const BuildResult built = Run({Add(Kind::Character, "probe", "hero", "vanilla:luf"), Add(Kind::Stage, "probe", "field", "vanilla:arb_a")},
                                  std::string("[format]\nversion = 1\n[character]\n\"off:gone\" = 0x20\n"));
    Check(Find(built, Kind::Character, "probe:hero")->id == 0x21 && Find(built, Kind::Stage, "probe:field")->id == 0x40,
          "patches: probe:hero is 0x21 (0x20 is reserved), probe:field 0x40" + Dump(built.report));
    const PatchIds ids(built.set, {"probe"});

    // The embedded schemas on a test layout: character.start_stats and stage.music are whole relocated id tables (their
    // copies beside the DOL's tables in one buffer), character.start_exp and arena.ladder are not relocated.
    const tables::TableCopy copies[] = {
        {"character.start_stats", "character", 0x802F0214u, 7, 24, 256, 0x80300000u, 7 * 256, tables::Fill::Id, false, nullptr, 0},
        {"stage.music", "stage", 0x802EE1B0u, 2, 34, 256, 0x80301000u, 2 * 256, tables::Fill::Id, false, nullptr, 0},
    };
    const tables::Layout layout{1u, 0x80300000u, 0x2000u, copies, 2u, 0u, false, "test"};
    tables::Catalog catalog = tables::EmbeddedCatalog();
    Check(tables::RelocateSchemas(catalog, &layout) == 2, "patches: two schemas are whole relocated id tables");
    const tables::Schema* stats = catalog.FindSchema("character.start_stats");
    const tables::Schema* music = catalog.FindSchema("stage.music");
    Check(stats->Relocated() && stats->extendedFrom == 0x20 && stats->capacity == 256 &&
              stats->RowAddress(1) == 0x802F0214u + 7 && stats->RowAddress(0x21) == 0x80300000u + 7 * 0x21 &&
              !stats->HasRow(0x18) && stats->HasRow(0x21) && music->extendedFrom == 0x40 && !music->HasRow(0x22),
          "patches: a relocated schema has its vanilla rows and the copy's rows from the first extended id");
    Check(!catalog.FindSchema("character.start_exp")->Relocated() && !catalog.FindSchema("arena.ladder")->Relocated(),
          "patches: start_exp (no copy in the test layout) and arena.ladder (no key) stay as they are");

    std::vector<ReportLine> report;
    const std::vector<tables::PatchRow> rows = tables::ParsePatchFile(R"(
[[table]]
schema = "character.start_stats"
key = "probe:hero"
set = { level = 9 }

[[table]]
schema = "character.start_stats"
key = "vanilla:zor"
set = { hp = 3 }

[[table]]
schema = "arena.ladder"
row = 37
set = { character = "vanilla:krk", level = 60 }

[[table]]
schema = "stage.music"
key = "probe:field"
set = { track = "vanilla:bgm_tours" }

[[table]]
schema = "character.start_stats"
key = 2
set = { level = 5 }

[[table]]
schema = "arena.ladder"
row = 1
set = { character = 4 }
)",
                                                                      "patches/ids.patch.toml", "probe", catalog, report, &ids);
    Check(rows.size() == 6, "patches: six rows" + Dump(report));
    if (rows.size() == 6) {
        Check(rows[0].row == 0x21 && rows[0].keyText == "probe:hero" && tables::RowText(rows[0]) == "33 (`probe:hero`)",
              "patches: a registry key names the added entry's row");
        Check(rows[1].row == 1 && rows[2].cells[0].bits == 13 && rows[3].row == 0x40 && rows[3].cells[0].bits == 0x80BF,
              "patches: vanilla keys and a registry value");
        Check(rows[4].row == 2 && rows[5].cells[0].bits == 4, "patches: numbers of vanilla entries are taken");
    }
    Check(Has(report, "character.start_stats key 2 is a number, the phase 2 form; \"vanilla:nam\" names this entry (taken)",
              ReportLine::Level::Warning) &&
              Has(report, "arena.ladder character 4 is a number, the phase 2 form; \"vanilla:snj\" names this entry (taken)",
                  ReportLine::Level::Warning),
          "patches: a vanilla number is a warning naming the entry" + Dump(report));
    size_t errors = 0;
    for (const ReportLine& line : report) errors += line.level == ReportLine::Level::Error;
    Check(errors == 0, "patches: no errors" + Dump(report));

    // Apply through the relocated view: the extended row and a vanilla row land in the copy, the DOL's table is untouched.
    tables::BufferMemory memory(0x802EE000u, 0x14000);
    tables::RelocatedView view(memory, &layout);
    tables::MergeResult merged = tables::Merge(rows, &view);
    const tables::ApplyResult applied = tables::Apply(merged.cells, view, merged.patches);
    const auto byte = [&](uint32_t address) { return memory.Bytes()[address - memory.Base()]; };
    Check(applied.report.empty() && byte(0x80300000u + 7 * 0x21) == 9 && byte(0x80300000u + 7 + 1) == 3 &&
              byte(0x802F0214u + 7 + 1) == 0 && byte(0x802F0214u + 7 * 0x21) == 0,
          "patches: the copy's rows 0x21 and 1 are written, the DOL's table is not" + Dump(applied.report));
    Check(byte(0x80301000u + 2 * 0x40) == 0x80 && byte(0x80301000u + 2 * 0x40 + 1) == 0xBF,
          "patches: stage.music's copy row 0x40 holds bgm_tours");
    Check(std::find(applied.log.begin(), applied.log.end(), "[mods] table character.start_stats row 33 level = 9 (probe)") !=
              applied.log.end(),
          "patches: the readback line of the extended row");
    bool shown = false;
    for (const TablePatch& patch : merged.patches) {
        shown = shown || (patch.schema == "character.start_stats" && patch.row == "33 (`probe:hero`)" && patch.value == "9");
    }
    Check(shown, "patches: the report row names the entry");

    // Refusals.
    struct Bad {
        const char* text;
        const char* error;
    };
    const Bad bad[] = {
        {"[[table]]\nschema = \"character.start_stats\"\nkey = \"probe:nobody\"\nset = { level = 2 }\n",
         "'probe:nobody': mod 'probe' adds no character 'nobody' (its character entries: probe:hero)"},
        {"[[table]]\nschema = \"character.start_stats\"\nkey = \"off:gone\"\nset = { level = 2 }\n",
         "'off:gone': no mod 'off' is on, so the character registry has no such entry (its id 0x20 stays reserved in the id map)"},
        {"[[table]]\nschema = \"character.start_stats\"\nkey = \"nobody:x\"\nset = { level = 2 }\n",
         "'nobody:x': no mod 'nobody' is on, so the character registry has no such entry"},
        {"[[table]]\nschema = \"character.start_stats\"\nkey = \"vanilla:xyz\"\nset = { level = 2 }\n",
         "'vanilla:xyz' is no vanilla entry of the character registry"},
        {"[[table]]\nschema = \"character.start_exp\"\nkey = \"probe:hero\"\nset = { exp = 2 }\n",
         "key probe:hero is 0x21, an extended id; character.start_exp is not relocated in this runtime"},
        {"[[table]]\nschema = \"character.start_stats\"\nkey = 0x21\nset = { level = 2 }\n",
         "33 (0x21) is the extended id of 'probe:hero' in this installation only"},
        {"[[table]]\nschema = \"character.start_stats\"\nkey = 0x30\nset = { level = 2 }\n",
         "48 is no vanilla entry of the character registry"},
        {"[[table]]\nschema = \"stage.music\"\nkey = \"vanilla:db0\"\nset = { track = 0x80BD }\n",
         "key vanilla:db0 is 34, past the 34 rows of stage.music"},
        {"[[table]]\nschema = \"arena.ladder\"\nrow = 0\nset = { character = \"probe:hero\" }\n",
         "arena.ladder character = probe:hero (33) is out of range 0 to 23"},
        {"[[table]]\nschema = \"character.start_stats\"\nkey = \"hero\"\nset = { level = 2 }\n",
         "'hero' must be \"vanilla:<code>\", \"<mod>:<name>\" or a number"},
        {"[[table]]\nschema = \"character.start_stats\"\nrow = 0x21\nset = { level = 2 }\n",
         "row must be an integer from 0 to 23"},
        {"[[table]]\nschema = \"stage.music\"\nrow = 0\nset = { track = \"probe:theme\" }\n",
         "the bgm namespace has the game's names (\"vanilla:<name>\") and numbers only"},
    };
    for (const Bad& item : bad) {
        std::vector<ReportLine> lines;
        const std::vector<tables::PatchRow> parsed = tables::ParsePatchFile(item.text, "patches/b.patch.toml", "probe", catalog, lines, &ids);
        Check(parsed.empty() && Has(lines, item.error, ReportLine::Level::Error),
              std::string("patches: refused with '") + item.error + "'" + Dump(lines));
    }
    // Without a resolver a registry id has nothing to name.
    std::vector<ReportLine> lines;
    Check(tables::ParsePatchFile("[[table]]\nschema = \"character.start_stats\"\nkey = \"vanilla:luf\"\nset = { level = 2 }\n",
                                 "patches/c.patch.toml", "probe", catalog, lines).empty() &&
              Has(lines, "the character registry is not available here", ReportLine::Level::Error),
          "patches: no resolver, no registry ids" + Dump(lines));
    // Without relocation an extended key is refused by the embedded (not relocated) catalog too.
    lines.clear();
    Check(tables::ParsePatchFile("[[table]]\nschema = \"character.start_stats\"\nkey = \"probe:hero\"\nset = { level = 2 }\n",
                                 "patches/d.patch.toml", "probe", tables::EmbeddedCatalog(), lines, &ids).empty() &&
              Has(lines, "is not relocated in this runtime", ReportLine::Level::Error),
          "patches: an extended row of a schema that is not relocated is refused" + Dump(lines));
}

// ---- phase 9 step 2: statuses, item effects, items and hazards (mods/status_content.h, mods/item_content.h) ----

struct Phase9 {
    std::vector<ReportLine> report;
    BuildResult built;
    statuses::Plan statusPlan;
    items::Plan itemPlan;
};

// The boot's order: collect, screen against the vanilla registries, build, plan.
Phase9 RunPhase9(const fs::path& root, const std::vector<std::string>& mods, std::optional<std::string> map = std::nullopt) {
    Phase9 out;
    std::vector<statuses::Declaration> s;
    std::vector<items::Declaration> i;
    for (const std::string& mod : mods) {
        for (statuses::Declaration& d : statuses::CollectContent(root / mod, mod, out.report)) s.push_back(std::move(d));
        for (items::Declaration& d : items::CollectContent(root / mod, mod, out.report)) i.push_back(std::move(d));
    }
    const registry::Set vanilla = Run({}).set;
    s = statuses::Screen(std::move(s), vanilla, out.report);
    i = items::Screen(std::move(i), vanilla, out.report);
    std::vector<Declaration> declarations;
    for (const statuses::Declaration& d : s) declarations.push_back(statuses::ToRegistry(d));
    for (const items::Declaration& d : i) declarations.push_back(items::ToRegistry(d));
    out.built = Run(declarations, std::move(map));
    for (ReportLine& line : out.built.report) out.report.push_back(line);
    out.statusPlan = statuses::BuildPlan(out.built.set, s, out.report);
    out.itemPlan = items::BuildPlan(out.built.set, out.statusPlan, i, out.report);
    return out;
}

void TestPhase9Content() {
    const fs::path root = test::RunTempDir("opga_registry_tests") / "phase9";
    test::RemoveTree(root);
    // The fixtures of docs/mod-system-phase9.md step 2 (status-add, effect-add, item-add, status-bad), in short.
    WriteText(root / "status-add/content/statuses/statuses.toml",
              "[[status]]\nid = \"soaked\"\nduration = 300\ntick = { percent = 1.0, interval = 30 }\nblocks = [\"vanilla:burning\"]\n\n"
              "[[status]]\nid = \"venom\"\nduration = 240\nscaled_by_stat = true\ntick = { percent = 2.0, interval = 20, can_ko = true }\n\n"
              "[[status]]\nid = \"slow\"\nduration = 600\nspeed = 0.5\nlook = { tint = { colour = [1, 2, 3] } }\n");
    WriteText(root / "status-add/content/statuses/fire.toml",
              "[status]\nedit = \"vanilla:burning\"\nduration = 600\ntick = { percent = 1.0 }\nwobble = 1\n");
    WriteText(root / "status-add/content/statuses/poison.toml", "[status]\nedit = \"vanilla:poison\"\nhidden = true\n");
    WriteText(root / "effect-add/content/item_effects/effects.toml",
              "[[item_effect]]\nid = \"haste\"\nduration = 600\nacts_as = [\"vanilla:shoes\"]\nmirror = 4\n\n"
              "[[item_effect]]\nid = \"edge\"\nduration = 600\nacts_as = [\"vanilla:sword\"]\nmirror = 1\ngroup = \"item\"\n\n"
              "[[item_effect]]\nid = \"wall\"\nacts_as = [\"vanilla:shield\"]\nmirror = 2\n");
    WriteText(root / "item-add/content/items/items.toml",
              "[[item]]\nid = \"crate\"\ncategory = \"container\"\nbase = \"vanilla:box\"\nmodel = \"vanilla:box\"\n\n"
              "[[item]]\nid = \"tonic\"\ncategory = \"touch\"\nbase = \"vanilla:meat\"\ntouch = { heal = 0.2, status = \"status-add:soaked\" }\n\n"
              "[[item]]\nid = \"firepot\"\ncategory = \"carried\"\nbase = \"vanilla:kagari\"\nmodel = \"models/firepot.gmf\"\n"
              "attacks = [{ set = 0, damage = 120, status = \"status-add:venom\" }]\n");
    WriteText(root / "item-add/models/firepot.gmf", "gmf");
    WriteText(root / "item-add/content/hazards/puddle.toml", "[hazard]\nmodel = \"models/missing.gmf\"\n");
    WriteText(root / "item-add/content/items/toadstool.toml", "[item]\nedit = \"vanilla:toadstool\"\nhidden = true\n");
    WriteText(root / "status-bad/content/statuses/bad.toml",
              "[[status]]\nid = \"nodur\"\ntick = { percent = 1.0 }\n\n[[status]]\nid = \"stolen\"\nduration = 60\nhit_type = 1\n\n"
              "[[status]]\nid = \"free\"\nduration = 60\nhit_type = 5\n\n[[status]]\nid = \"twice\"\nduration = 60\nhit_type = 5\n\n"
              "[[status]]\nid = \"gap\"\nduration = 60\nhit_type = 0x15\n\n[[status]]\nedit = \"vanilla:dizzy\"\nduration = 5\n");
    WriteText(root / "status-bad/content/item_effects/bad.toml", "[item_effect]\nid = \"noslot\"\nacts_as = [\"vanilla:cape\"]\n");
    WriteText(root / "status-bad/content/items/bad.toml",
              "[[item]]\nid = \"helper\"\nbase = \"vanilla:kjg\"\n\n[[item]]\nid = \"nothing\"\n\n[[item]]\nid = \"odd\"\ncategory = \"weird\"\n");

    const Phase9 run = RunPhase9(root, {"status-add", "effect-add", "item-add", "status-bad"});
    const auto id = [&](Kind kind, const char* stringId) -> int64_t {
        const Entry* entry = run.built.set.Of(kind).Find(stringId);
        return entry != nullptr ? int64_t{entry->id} : -1;
    };
    Check(id(Kind::Status, "status-add:soaked") == 0x20 && id(Kind::Status, "status-add:venom") == 0x21 &&
              id(Kind::Status, "status-add:slow") == 0x22 && id(Kind::Status, "status-bad:free") == 0x23,
          "phase 9: statuses 0x20-0x23 in load order" + Dump(run.report));
    Check(run.statusPlan.HitTypeOf("status-add:soaked") == 0x20u && run.statusPlan.HitTypeOf("status-add:venom") == 0x21u &&
              run.statusPlan.HitTypeOf("status-bad:free") == 0x05u && run.statusPlan.HitTypeOf("vanilla:burning") == 0x01u,
          "phase 9: an added status's hit type is its id, or the free vanilla one it names");
    Check(id(Kind::ItemEffect, "effect-add:haste") == 0x10 && id(Kind::ItemEffect, "effect-add:edge") == 0x11 &&
              id(Kind::ItemEffect, "effect-add:wall") == 0x12,
          "phase 9: item effects 0x10-0x12");
    Check(id(Kind::Item, "item-add:crate") == 0x1300 && id(Kind::Item, "item-add:tonic") == 0x1301 &&
              id(Kind::Item, "item-add:firepot") == 0x1302 && id(Kind::Hazard, "item-add:puddle") == 0x1303,
          "phase 9: items 0x1300-0x1302 and the hazard after them in the shared block");
    for (const char* refused : {"status-bad:nodur", "status-bad:stolen", "status-bad:twice", "status-bad:gap", "status-bad:noslot",
                                "status-bad:helper", "status-bad:nothing", "status-bad:odd"}) {
        Check(id(Kind::Status, refused) < 0 && id(Kind::ItemEffect, refused) < 0 && id(Kind::Item, refused) < 0,
              std::string("phase 9: ") + refused + " has no id");
    }
    for (const char* part : {"status-bad:nodur refused: an added status needs duration",
                             "status-bad:stolen refused: hit type 0x01 gives vanilla:burning",
                             "status-bad:twice refused: hit type 0x05 gives status-bad:free",
                             "status-bad:gap refused: hit type 0x15 is no hit type a status can take",
                             "vanilla:dizzy refused: vanilla:dizzy is a read-only state",
                             "status-bad:noslot refused: acts_as 'vanilla:cape' is no vanilla item-effect slot",
                             "status-bad:helper refused: base 'vanilla:kjg' is a support entry, not a vanilla item or hazard",
                             "status-bad:nothing refused: an added item needs category",
                             "status-bad:odd refused: category 'weird' is none of",
                             "model 'models/missing.gmf' is missing"}) {
        Check(Has(run.report, part, ReportLine::Level::Error), std::string("phase 9: error \"") + part + "\"" + Dump(run.report));
    }
    Check(Has(run.report, "'wobble' is not a key of [status]", ReportLine::Level::Warning), "phase 9: an unknown key is a warning");
    // The plan's fields.
    const statuses::Entry* soaked = run.statusPlan.Find(Kind::Status, "status-add:soaked");
    Check(soaked != nullptr && soaked->duration == 300 && soaked->tick.percent == 1.0 && soaked->tick.interval == 30 &&
              soaked->blocks == std::vector<uint32_t>{0},
          "phase 9: soaked's fields");
    const statuses::Entry* fire = run.statusPlan.Find(Kind::Status, "vanilla:burning");
    Check(fire != nullptr && fire->duration == 600 && fire->editedBy == std::vector<std::string>{"status-add"} && fire->visible,
          "phase 9: the burning edit");
    Check(!run.statusPlan.Find(Kind::Status, "vanilla:poison")->visible && !Find(run.built, Kind::Status, "vanilla:poison")->visible,
          "phase 9: hidden = true hides vanilla:poison");
    const statuses::Entry* haste = run.statusPlan.Find(Kind::ItemEffect, "effect-add:haste");
    Check(haste != nullptr && haste->actsAs == std::vector<uint32_t>{2} && haste->mirror == 4 &&
              run.statusPlan.Find(Kind::ItemEffect, "effect-add:edge")->group == "item" &&
              run.statusPlan.Find(Kind::ItemEffect, "vanilla:sword")->group == "item",
          "phase 9: haste acts as the shoes with mirror 4, edge in the item group");
    const items::Entry* crate = run.itemPlan.Find(Kind::Item, "item-add:crate");
    const items::Entry* tonic = run.itemPlan.Find(Kind::Item, "item-add:tonic");
    const items::Entry* firepot = run.itemPlan.Find(Kind::Item, "item-add:firepot");
    const items::Entry* puddle = run.itemPlan.Find(Kind::Hazard, "item-add:puddle");
    Check(crate != nullptr && crate->base == 0x1007 && crate->category == 2 && crate->model == "vanilla:box",
          "phase 9: crate is a container on the box");
    Check(tonic != nullptr && tonic->base == 0x1013 && tonic->touchStatus == 0x20u && tonic->touch.heal == 0.2,
          "phase 9: tonic heals and gives soaked");
    Check(firepot != nullptr && firepot->base == 0x1011 && firepot->category == 5 && firepot->model == "models/firepot.gmf" &&
              firepot->attackHitTypes.size() == 1 && firepot->attackHitTypes[0] == 0x21u,
          "phase 9: firepot's model and its attack's hit type (venom 0x21)");
    Check(puddle != nullptr && puddle->base == 0x1107 && puddle->baseKind == Kind::Hazard && puddle->category == 7 && puddle->model.empty(),
          "phase 9: a hazard without base takes the fire patch; its missing model is dropped");
    Check(!Find(run.built, Kind::Item, "vanilla:toadstool")->visible, "phase 9: the toadstool is hidden");
    // The report rows.
    const std::vector<StatusItemRow> rows = statuses::Rows(run.statusPlan);
    const auto row = [&](const std::vector<StatusItemRow>& list, const char* stringId) -> const StatusItemRow* {
        for (const StatusItemRow& r : list) {
            if (r.stringId == stringId) return &r;
        }
        return nullptr;
    };
    const StatusItemRow* soakedRow = row(rows, "status-add:soaked");
    Check(soakedRow != nullptr && soakedRow->hitType == "0x20" && soakedRow->state == "added" &&
              soakedRow->fields == "duration 300 (step 4); tick 1% every 30 (step 4); blocks vanilla:burning (step 4)",
          "phase 9: soaked's row: " + (soakedRow ? soakedRow->fields : std::string("none")));
    const StatusItemRow* slowRow = row(rows, "status-add:slow");
    Check(slowRow != nullptr && slowRow->fields == "duration 600 (step 4); speed 0.5 (step 10); look tint (1, 2, 3) fade 30 priority order (step 13)",
          "phase 9: slow's row: " + (slowRow ? slowRow->fields : std::string("none")));
    Check(row(rows, "vanilla:poison") != nullptr && row(rows, "vanilla:poison")->state == "hidden by `status-add`" &&
              row(rows, "vanilla:frozen") == nullptr,
          "phase 9: an edited vanilla status has a row, an untouched one none");
    const std::vector<StatusItemRow> itemRows = items::Rows(run.itemPlan);
    const StatusItemRow* firepotRow = row(itemRows, "item-add:firepot");
    Check(firepotRow != nullptr && firepotRow->base == "vanilla:kagari" &&
              firepotRow->fields == "category carried (step 6); model models/firepot.gmf (step 6); attacks set 0 damage 120 hit type "
                                    "0x21 (status-add:venom) (step 6)",
          "phase 9: firepot's row: " + (firepotRow ? firepotRow->fields : std::string("none")));

    // The id map: the four kinds round-trip; an id in the shared block is free only when neither kind holds it.
    const std::string text = run.built.mapText;
    Check(text.find("\n[status]\n\"status-add:soaked\" = 0x20\n") != std::string::npos &&
              text.find("\n[item_effect]\n\"effect-add:haste\" = 0x10\n") != std::string::npos &&
              text.find("\n[item]\n\"item-add:crate\" = 0x1300\n") != std::string::npos &&
              text.find("\n[hazard]\n\"item-add:puddle\" = 0x1303\n") != std::string::npos,
          "phase 9: ids.toml holds the four kinds:\n" + text);
    const Phase9 held = RunPhase9(root, {"item-add"}, std::string("[format]\nversion = 1\n\n[hazard]\n\"gone:pit\" = 0x1300\n"));
    Check(held.built.set.Of(Kind::Item).Find("item-add:crate")->id == 0x1301,
          "phase 9: a hazard id in the map is not handed to an item" + Dump(held.report));
    std::array<std::vector<Range>, kKindCount> ranges;
    for (size_t k = 0; k < kKindCount; ++k) ranges[k] = run.built.set.registries[k].extended;
    const MapParse twice = ParseIdMap("[format]\nversion = 1\n[item]\n\"a:x\" = 0x1300\n[hazard]\n\"b:y\" = 0x1300\n", "ids.toml", ranges);
    Check(!twice.Ok() && twice.errors.front().find("hazard id 0x1300 of 'b:y' is held twice") != std::string::npos,
          "phase 9: one id as an item and a hazard is refused");

    // The bound word of `item` (80126040), GetTypeCount (80124800) and the end word 801260A0: the registries leave them
    // vanilla; phase 9 step 6's count spaces widen them (docs/mod-system-phase9.md TQ1).
    const tables::BoundWord bounds[] = {{0x80126040u, "item", 0x75, 0, tables::BoundOver::Entries, tables::BoundBody::Read, 1, 0, 0, 0, 0x80030000u},
                                        {0x80124800u, "hit_type", 0xE1, 0, tables::BoundOver::Entries, tables::BoundBody::Order, -1, 0, 0, 0, 0x80030008u}};
    const tables::EndWord ends[] = {{0x801260A0u, "item.hit_types", "hit_type", 225, 0x80030004u}};
    const tables::Words words{1u, 0x80030000u, 0x80031000u, bounds, 2, ends, 1, nullptr, 0, nullptr, 0, nullptr, 0, 0, 0, 0};
    const WordsResult planned = PlanWords(words, run.built.set);
    Check(planned.widened.empty(), "phase 9: without count spaces the registries widen no item word");
    const WordsResult spaced = PlanWords(words, run.built.set, {{"item", 4}, {"hit_type", 7}});
    const auto widened = [&](uint32_t at) -> int64_t {
        for (const WordValue& value : spaced.widened) {
            if (value.at == at) return value.value;
        }
        return -1;
    };
    Check(widened(0x80126040u) == 0x75 + 4 && widened(0x80124800u) == 0xE1 + 7 && widened(0x801260A0u) == 225 + 7,
          "phase 9 step 6: the count spaces widen 80126040, 80124800 and 801260A0");
    Check(PlanWords(words, run.built.set, {{"item", 0}}).widened.empty(), "phase 9 step 6: an empty count space widens nothing");

    // Phase 9 step 6 (mods/item_types.h): the appended types of the plan, their keys, records, rows and attacks.
    std::vector<ReportLine> typeReport;
    item_types::Plan types = item_types::BuildPlan(run.itemPlan, typeReport);
    Check(typeReport.empty(), "phase 9 step 6: the plan of the fixture has no report line" + Dump(typeReport));
    std::string order;
    for (const item_types::Type& t : types.types) order += t.stringId + " ";
    Check(order == "item-add:crate item-add:tonic item-add:firepot item-add:puddle ", "phase 9 step 6: the types in id order: " + order);
    const item_types::Type* crateType = types.Find(0x1300);
    const item_types::Type* firepotType = types.Find(0x1302);
    Check(crateType != nullptr && crateType->modelKey == -1 && crateType->modelFrom == 0x1007u && firepotType != nullptr &&
              firepotType->modelKey == 0x29 && firepotType->motionKey == -1 && types.Find(0x1303)->modelKey == -1,
          "phase 9 step 6: the firepot takes model key 0x29, the crateType the box's, the puddle its base's");
    Check(item_types::ArchiveModels(types).size() == 1 && item_types::ArchiveModels(types).at("item-add").size() == 1 &&
              item_types::ArchiveModels(types).at("item-add")[0].name == "x1302.gmf" &&
              item_types::ArchiveModels(types).at("item-add")[0].key == 0x29,
          "phase 9 step 6: one stage-pack entry x1302.gmf, key 2 = 0x29");
    // Guest memory: records at 0x80100000 (box 0x1007, meat 0x1013, kagari 0x1011, fire patch 0x1107 and fillers), rows
    // at 0x80120000 (kagari rows 14 and 15 with 5 and 1 attack records at 0x80150000), mod RAM from 0x80160000.
    tables::BufferMemory memory(0x80000000u, 0x200000);
    const auto put = [&](uint32_t address, uint32_t value) {
        const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
                              static_cast<uint8_t>(value)};
        memory.Write(address, b, 4);
    };
    const auto get = [&](uint32_t address) {
        uint8_t b[4] = {};
        memory.Read(address, b, 4);
        return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
    };
    const uint32_t recordsAt = 0x80100000u, rowsAt = 0x80120000u, attacksAt = 0x80150000u;
    const uint32_t ids[] = {0x1000, 0x1007, 0x1011, 0x1013, 0x1107};
    for (uint32_t r = 0; r < 117; ++r) {
        const uint32_t id = r < 5 ? ids[r] : 0x1200 + r;
        put(recordsAt + r * 0xD0 + 8, id);
        put(recordsAt + r * 0xD0 + 0xC, id == 0x1011 ? 5 : 2);
        put(recordsAt + r * 0xD0 + 0x14, 0x80408049u);   // with 0x400000, to see it cleared
        put(recordsAt + r * 0xD0 + 0x18, 1);
        put(recordsAt + r * 0xD0 + 0x1C, id & 0xFF);
        put(recordsAt + r * 0xD0 + 0x3C, id == 0x1011 ? 0xFFFFFFFFu : 4);
        put(recordsAt + r * 0xD0 + 0x50, 0x80103408u);
    }
    for (uint32_t r = 0; r < 225; ++r) put(rowsAt + r * 0x8C, r == 14 || r == 15 ? 0x1011 : r == 3 ? 0x1007 : r == 9 ? 0x1013 : 0xFFFF);
    put(rowsAt + 14 * 0x8C + 0x14, 5);
    put(rowsAt + 14 * 0x8C + 0x18, attacksAt);
    put(rowsAt + 15 * 0x8C + 0x14, 1);
    put(rowsAt + 15 * 0x8C + 0x18, attacksAt + 5 * 0x50);
    for (uint32_t a = 0; a < 6; ++a) {
        put(attacksAt + a * 0x50, 8);
        put(attacksAt + a * 0x50 + 8, 1);
        put(attacksAt + a * 0x50 + 0x10, 0x012CFF00u);
    }
    uint32_t nextRam = 0x80160000u;
    std::vector<ReportLine> writeLines;
    const std::vector<std::string> log = item_types::Write(types, memory, recordsAt, 512, rowsAt, 1024,
        [&](uint32_t size, const std::string&) { const uint32_t at = nextRam; nextRam += (size + 3) & ~3u; return at; }, writeLines);
    Check(writeLines.empty() && log.size() == 4, "phase 9 step 6: four types written" + Dump(writeLines));
    const uint32_t firepotRecord = recordsAt + 119 * 0xD0;
    Check(firepotType->record == firepotRecord && get(firepotRecord + 8) == 0x1302 && get(firepotRecord + 0xC) == 5 &&
              get(firepotRecord + 0x1C) == 0x29 && get(firepotRecord + 0x3C) == 0xFFFFFFFFu && get(firepotRecord + 0x14) == 0x80008049u &&
              get(firepotRecord + 0x50) == 0x80103408u && get(firepotRecord) == 0,
          "phase 9 step 6: the firepot's record: id, category, model key 0x29, no motion, 0x400000 clear, the base's callbacks");
    Check(crateType->record == recordsAt + 117 * 0xD0 && get(crateType->record + 0x1C) == 0x07 && get(crateType->record + 0x3C) == 4,
          "phase 9 step 6: the crateType's record keeps the box's model and motion keys");
    Check(crateType->rows.size() == 1 && firepotType->rows.size() == 2 && types.Find(0x1301)->rows.size() == 1 &&
              types.Find(0x1303)->rows.empty() && types.rows == 4 && crateType->rows[0] == rowsAt + 225 * 0x8C &&
              get(firepotType->rows[0]) == 0x1302 && get(firepotType->rows[1]) == 0x1302,
          "phase 9 step 6: each type gets its base's rows behind the 225 (the fire patch has none here)");
    const uint32_t attacks0 = get(firepotType->rows[0] + 0x18), attacks1 = get(firepotType->rows[1] + 0x18);
    Check(attacks0 >= 0x80160000u && attacks1 >= 0x80160000u && get(attacks0 + 8) == 0x21 && (get(attacks0 + 0x10) >> 16) == 120 &&
              (get(attacks0 + 0x10) & 0xFFFF) == 0xFF00 && get(attacks0 + 0x50 + 8) == 1 && get(attacks1 + 8) == 0x21 &&
              get(attacksAt + 8) == 1 && firepotType->attackCopies == 2,
          "phase 9 step 6: attack set 0 of each firepot row gets damage 120 and hit type 0x21 in a mod RAM copy; the base's stay");
    Check(item_types::FindRow(types, 0x1302, 0) == firepotType->rows[0] && item_types::FindRow(types, 0x1302, 1) == firepotType->rows[1] &&
              item_types::FindRow(types, 0x1302, 5) == firepotType->rows[0] && !item_types::FindRow(types, 0x1303, 0) &&
              !item_types::FindRow(types, 0x1011, 0),
          "phase 9 step 6: find_hit_type answers the n-th row (past the rows: the first), nothing for a type without rows");
    const registry::CountSpaces spaces = types.Spaces();
    Check(spaces.size() == 2 && spaces[0].key == "item" && spaces[0].added == 4 && spaces[1].key == "hit_type" && spaces[1].added == 4,
          "phase 9 step 6: the count spaces after the write: 4 records, 4 rows");
    const std::vector<ItemTypeRow> typeRows = item_types::Rows(types);
    Check(typeRows.size() == 4 && typeRows[2].model == "0x29 `models/firepot.gmf` as x1302.gmf" &&
              typeRows[2].rows == "2 (the base's), attacks edited" && typeRows[0].model == "the key of vanilla:box",
          "phase 9 step 6: the report's Items rows: " + (typeRows.size() > 2 ? typeRows[2].model + " / " + typeRows[2].rows : std::string()));
    bool rows9 = false;
    for (const tables::ExtendedEntry& entry : ExtendedEntries(run.built.set)) {
        rows9 = rows9 || entry.key == "item" || entry.key == "status";
    }
    Check(!rows9, "phase 9: FillCopies gets no rows for the phase 9 registries");

    // Phase 9 step 8 (mods/object_remap.h): each added type's base in the object_type remap table, the identity elsewhere.
    std::vector<std::string> remapProblems;
    const std::vector<std::pair<uint32_t, uint32_t>> based = object_remap::Entries(types, 0x10000, remapProblems);
    Check(remapProblems.empty() && based.size() == 4 && based[0] == std::pair<uint32_t, uint32_t>{0x1300, 0x1007} &&
              based[1] == std::pair<uint32_t, uint32_t>{0x1301, 0x1013} && based[2] == std::pair<uint32_t, uint32_t>{0x1302, 0x1011} &&
              based[3].first == 0x1303 && based[3].second == types.Find(0x1303)->base,
          "phase 9 step 8: the remap entries are the bases of crate, tonic, firepot and puddle");
    const auto half = [&](uint32_t address) {
        uint8_t b[2] = {};
        memory.Read(address, b, 2);
        return static_cast<uint32_t>((b[0] << 8) | b[1]);
    };
    const tables::RemapTable remapTable{"object_type", 0x80180000u, 0x10000};
    const object_remap::WriteResult remapped = object_remap::Write(remapTable, types, memory);
    Check(remapped.problems.empty() && remapped.based.size() == 4 && half(0x80180000u + 2 * 0x1301) == 0x1013 &&
              half(0x80180000u + 2 * 0x1300) == 0x1007 && half(0x80180000u + 2 * 0x1013) == 0x1013 &&
              half(0x80180000u + 2 * 0x2025) == 0x2025 && half(0x80180000u + 2 * 0xFFFF) == 0xFFFF && half(0x80180000u) == 0,
          "phase 9 step 8: the table holds the identity and the four bases");
    Check(object_remap::Describe(remapped) == "[mods] object remap: 4 based type(s) in the object_type table 0x80180000 (0x10000 halfwords): "
                                              "0x1300 -> 0x1007, 0x1301 -> 0x1013, 0x1302 -> 0x1011, 0x1303 -> 0x" +
                                                  [&] { char b[8]; std::snprintf(b, sizeof(b), "%X", types.Find(0x1303)->base); return std::string(b); }(),
          "phase 9 step 8: the log line: " + object_remap::Describe(remapped));
    // A base that is an added type is followed to its vanilla base; a loop is refused.
    item_types::Plan chain;
    for (const auto& [id, base] : std::vector<std::pair<uint32_t, uint32_t>>{{0x1400, 0x1401}, {0x1401, 0x1013}, {0x1500, 0x1501}, {0x1501, 0x1500}}) {
        item_types::Type t;
        t.id = id;
        t.base = base;
        t.stringId = "chain:" + std::to_string(id);
        chain.types.push_back(t);
    }
    std::vector<std::string> chainProblems;
    const auto chained = object_remap::Entries(chain, 0x10000, chainProblems);
    Check(chained.size() == 2 && chained[0] == std::pair<uint32_t, uint32_t>{0x1400, 0x1013} && chained[1] == std::pair<uint32_t, uint32_t>{0x1401, 0x1013} &&
              chainProblems.size() == 2,
          "phase 9 step 8: a chain of bases ends at the vanilla one, a loop is a problem");

    // Phase 9 step 12 (mods/item_behaviour.h): the touch and ai data the wraps read, by id and by string id.
    const fs::path more = test::RunTempDir("opga_registry_tests") / "phase9-step12";
    test::RemoveTree(more);
    WriteText(more / "item-behaviour/content/items/items.toml",
              "[[item]]\nid = \"charm\"\ncategory = \"touch\"\ntouch = { gauge = 100, coins = 3, item_effect = \"vanilla:shoes\", support = true }\n"
              "ai = { kind = 4, flags = 0x88 }\n\n"
              "[[item]]\nid = \"odd\"\ncategory = \"carried\"\nai = { kind = 9, level = 2 }\n\n"
              "[[item]]\nedit = \"vanilla:meat\"\ntouch = { heal = 0.5 }\n");
    const Phase9 behaviourRun = RunPhase9(more, {"item-behaviour"});
    Check(Has(behaviourRun.report, "ai.kind must be 0-8", ReportLine::Level::Error) &&
              Has(behaviourRun.report, "'ai.level' is not a key of ai", ReportLine::Level::Warning),
          "phase 9 step 12: ai.kind 9 is an error, ai.level a warning" + Dump(behaviourRun.report));
    const item_behaviour::Plan behaviour = item_behaviour::BuildPlan(behaviourRun.itemPlan, behaviourRun.statusPlan);
    const item_behaviour::TypeInfo* charm = behaviour.Find("item-behaviour:charm");
    const item_behaviour::TypeInfo* odd = behaviour.Find("item-behaviour:odd");
    const item_behaviour::TypeInfo* meat = behaviour.Find(0x1013);
    const item_behaviour::TypeInfo* barrel = behaviour.Find(0x1000);
    Check(charm != nullptr && charm->added && charm->base == 0x1013 && charm->touch && charm->touch->gauge == 100 &&
              charm->touch->coins == 3 && charm->touch->itemEffect == 2u && charm->touch->itemEffectFrames == 900 &&
              charm->touch->support && !charm->touch->heal && charm->ai && charm->ai->kind == 4u && charm->ai->flags == 0x88,
          "phase 9 step 12: charm's touch (gauge, coins, the shoes for 900 frames, support) and ai (kind 4, flags 0x88)");
    Check(odd != nullptr && !odd->ai && !odd->touch, "phase 9 step 12: a refused ai kind gives no ai data");
    Check(meat != nullptr && !meat->added && meat->stringId == "vanilla:meat" && meat->touch && meat->touch->heal == 0.5 &&
              barrel != nullptr && !barrel->touch && !barrel->ai && behaviour.HasData(),
          "phase 9 step 12: an edit of vanilla:meat gives it touch data, the barrel has none");
    Check(behaviour.Find(0x1100) != nullptr && behaviour.Find(0x1100)->stringId == "vanilla:blast" && behaviour.Find(0x1025) == nullptr,
          "phase 9 step 12: hazards are keyed too; 0x1025 has no entry");
    Check(item_behaviour::HealAmount(2600, 0.2) == 520 && item_behaviour::HealAmount(2600, 0.05) == 130 &&
              item_behaviour::HealAmount(999, 0.5) == 499,
          "phase 9 step 12: the heal amount truncates as fctiwz");
    Check(item_behaviour::Describe(*charm->touch, 2600) == "gauge 100, item_effect 0x2 900 frames, support, coins 3" &&
              item_behaviour::Describe(*meat->touch, 2600) == "heal 0.5 (1300)",
          "phase 9 step 12: the touch log text: " + item_behaviour::Describe(*charm->touch, 2600));
    const items::Entry* tonicEntry = run.itemPlan.Find(Kind::Item, "item-add:tonic");
    const item_behaviour::Plan fixturePlan = item_behaviour::BuildPlan(run.itemPlan, run.statusPlan);
    const item_behaviour::TypeInfo* tonicInfo = fixturePlan.Find(0x1301);
    Check(tonicEntry != nullptr && tonicInfo != nullptr && tonicInfo->touch && tonicInfo->touch->status == 0x20u &&
              tonicInfo->touch->statusFrames == 300 && tonicInfo->touch->heal == 0.2,
          "phase 9 step 12: the tonic gives soaked 0x20 for its 300 frames and heals 0.2");
}

// Phase 9 step 15 (mods/item_appear.h L10): appear rows of items, appear.toml, the plan and the table edit on a buffer.
void TestItemAppear() {
    const fs::path root = test::RunTempDir("opga_registry_tests") / "appear";
    test::RemoveTree(root);
    WriteText(root / "appear-a/content/items/items.toml",
              "[[item]]\nid = \"crate\"\nbase = \"vanilla:box\"\nappear = [{ list = \"A\", weight = 1.0 }]\n\n"
              "[[item]]\nid = \"tonic\"\ncategory = \"touch\"\nappear = [{ list = \"B\", stages = [\"vanilla:arb_a\", \"mrj_a\", \"vanilla:nowhere\"], weight = 0.5 },"
              " { list = \"D\", weight = 0.5 }, { list = \"C\", weight = 2.0 }, { list = \"C\" }]\n\n"
              "[[item]]\nedit = \"vanilla:meat\"\nappear = [{ list = \"C\", weight = 0.25 }]\n\n"
              "[[item]]\nedit = \"vanilla:bat\"\nhidden = true\n");
    WriteText(root / "appear-a/content/items/appear.toml",
              "[[remove]]\nitem = \"vanilla:toadstool\"\n\n[[remove]]\nitem = \"vanilla:box\"\nlist = \"A\"\nstages = [\"vanilla:arb_a\"]\n\n"
              "[[remove]]\nitem = \"vanilla:unknown\"\n\n[[remove]]\nlist = \"B\"\n\n[training]\nitems = \"entry0\"\n\n[other]\nx = 1\n");
    const Phase9 run = RunPhase9(root, {"appear-a"});
    const items::Entry* crate = run.itemPlan.Find(Kind::Item, "appear-a:crate");
    const items::Entry* tonic = run.itemPlan.Find(Kind::Item, "appear-a:tonic");
    Check(crate != nullptr && crate->appear.size() == 1 && crate->appear[0].list == 'A' && crate->appear[0].allStages &&
              crate->appear[0].weight == 1.0,
          "phase 9 step 15: the crate's appear row (list A, every stage, 1.0)" + Dump(run.report));
    Check(tonic != nullptr && tonic->appear.size() == 1 && tonic->appear[0].list == 'B' && !tonic->appear[0].allStages &&
              tonic->appear[0].stages.size() == 3,
          "phase 9 step 15: the tonic keeps its one good row (the list D, weight 2 and weightless rows refused)");
    const auto has = [&](const std::vector<ReportLine>& report, const std::string& part) {
        return std::any_of(report.begin(), report.end(), [&](const ReportLine& l) { return l.text.find(part) != std::string::npos; });
    };
    Check(has(run.report, "appear.list must be \"A\", \"B\" or \"C\"") && has(run.report, "appear.weight must be a number above 0") &&
              has(run.report, "an appear row needs list and weight") && !has(run.report, "appear.toml"),
          "phase 9 step 15: the row refusals, and appear.toml is not read as an item file" + Dump(run.report));
    std::vector<ReportLine> report;
    const item_appear::AppearFile file = item_appear::CollectFile(root / "appear-a", "appear-a", report);
    Check(file.present && file.removes.size() == 3 && file.trainingEntry == 0u && file.removes[1].list == 0 &&
              !file.removes[1].allStages && has(report, "a [[remove]] row needs item") && has(report, "'other' is not read in appear.toml"),
          "phase 9 step 15: appear.toml: three removals, [training] entry0, the refusals" + Dump(report));
    const item_appear::Plan plan = item_appear::BuildPlan(run.itemPlan, run.built.set, {file}, report);
    const auto addOf = [&](const std::string& item) -> const item_appear::Add* {
        for (const item_appear::Add& a : plan.adds) {
            if (a.item == item) return &a;
        }
        return nullptr;
    };
    const item_appear::Add* tonicAdd = addOf("appear-a:tonic");
    Check(plan.adds.size() == 3 && addOf("appear-a:crate") && addOf("appear-a:crate")->type == 0x1300 && tonicAdd &&
              tonicAdd->stages == std::vector<int32_t>{0xA, 0xC} && addOf("vanilla:meat") && addOf("vanilla:meat")->list == 2 &&
              has(report, "names no stage 'vanilla:nowhere'"),
          "phase 9 step 15: the plan's adds (stages resolved, an unknown stage a warning)" + Dump(report));
    bool batOut = false, toadOut = false;
    for (const item_appear::Remove& r : plan.removes) {
        batOut = batOut || (r.item == "vanilla:bat" && r.why.rfind("hidden", 0) == 0);
        toadOut = toadOut || (r.item == "vanilla:toadstool" && r.list < 0 && r.allStages);
    }
    Check(batOut && toadOut && plan.removes.size() == 3 && plan.trainingEntry == 0u && has(report, "[[remove]] item 'vanilla:unknown' names no item"),
          "phase 9 step 15: removals (toadstool, box on arb_a, the hidden bat) and the Training entry");

    // The table edit on a buffer: entry 0 A chest / box / barrel, B bomb / toadstool / bat; entry 1 A barrel / box / chest
    // (another order), B toadstool / bomb; entry count 2.
    std::vector<uint8_t> table(item_appear::kTableBytes, 0);
    table[item_appear::kEntryCountAt + 1] = 2;
    const auto put = [&](uint32_t entry, uint32_t list, std::vector<item_appear::Pair> pairs) { item_appear::WriteList(table.data(), entry, list, pairs); };
    put(0, 0, {{0x101A, 0.3f}, {0x1007, 0.35f}, {0x1000, 0.35f}});
    put(0, 1, {{0x1006, 0.1f}, {0x1019, 0.4f}, {0x1021, 0.1f}});
    put(1, 0, {{0x1000, 0.3f}, {0x1007, 0.3f}, {0x101A, 0.4f}});
    put(1, 1, {{0x1019, 0.3f}, {0x1006, 0.1f}});
    std::vector<uint8_t> vanilla = table;
    const item_appear::ApplyResult none = item_appear::Apply(item_appear::Plan{}, 0xA, "vanilla:arb_a", table.data());
    Check(!none.changed && table == vanilla && none.changes.empty(), "phase 9 step 15: an empty plan leaves the table as it is");
    const item_appear::ApplyResult onArb = item_appear::Apply(plan, 0xA, "vanilla:arb_a", table.data());
    const auto list = [&](uint32_t entry, uint32_t l) { return item_appear::ListText(table.data(), entry, l); };
    Check(onArb.changed && list(0, 0) == "entry 0 A 0x101A 0.30 0x1000 0.35 0x1300 1.00" &&
              list(1, 0) == "entry 1 A 0x1000 0.30 0x101A 0.40 0x1300 1.00" && list(0, 1) == "entry 0 B 0x1006 0.10 0x1301 0.50" &&
              list(1, 1) == "entry 1 B 0x1006 0.10 0x1301 0.50" && list(0, 2) == "entry 0 C 0x1013 0.25" && list(1, 2) == "entry 1 C 0x1013 0.25" &&
              list(2, 0) == "entry 2 A none" && list(3, 0) == "entry 3 A none",
          "phase 9 step 15: arb_a: the box out of A, the toadstool and the hidden bat out, the crate, tonic and meat into entries 0 and 1 (" +
              list(0, 0) + "; " + list(1, 0) + "; " + list(0, 1) + "; " + list(1, 1) + ")");
    // Past the count the slots are zeroed (UpdateItemOdds reads entry 1 to the capacity).
    const uint32_t bSlot2 = item_appear::kEntryBase + item_appear::kPairsAt[1] + 2 * item_appear::kPairBytes;  // entry 0 B: the bat was here
    Check(table[bSlot2 + 2] == 0 && table[bSlot2 + 3] == 0 && table[bSlot2 + 4] == 0, "phase 9 step 15: the slots past a list's count are zeroed");
    const item_appear::ApplyResult again = item_appear::Apply(plan, 0xA, "vanilla:arb_a", table.data());
    Check(!again.changed, "phase 9 step 15: the edit is idempotent (a second SetData of the same table changes nothing)");
    // Stage 0 (fsm_a, not named by the tonic or the box removal): the tonic is not added, the box stays.
    table = vanilla;
    item_appear::Apply(plan, 0, "vanilla:fsm_a", table.data());
    Check(list(0, 0) == "entry 0 A 0x101A 0.30 0x1007 0.35 0x1000 0.35 0x1300 1.00" && list(0, 1) == "entry 0 B 0x1006 0.10",
          "phase 9 step 15: fsm_a: the crate into a full-to-four A, no tonic (" + list(0, 0) + "; " + list(0, 1) + ")");
    // A full list refuses the add; the item.appear hook sees the result and may change it; entry 1 is ordered by entry 0.
    item_appear::Plan more = plan;
    item_appear::Add extra{0x1022, "vanilla:bblade", 0, true, {}, 0.5f, "appear-a"};
    more.adds.push_back(extra);
    table = vanilla;
    int hooked = 0;
    const item_appear::ApplyResult full = item_appear::Apply(more, 0, "vanilla:fsm_a", table.data(),
                                                             [&](uint32_t entry, uint32_t l, std::vector<item_appear::Pair>& pairs) {
                                                                 ++hooked;
                                                                 if (entry == 1 && l == 1) pairs.insert(pairs.begin(), {0x1005, 0.2f});
                                                             });
    Check(full.refusals.size() == 2 && full.refusals[0] == "stage vanilla:fsm_a entry 0 list A is full (4 pairs): vanilla:bblade (appear-a) not added" &&
              hooked == 9 && list(1, 1) == "entry 1 B 0x1006 0.10 0x1005 0.20",
          "phase 9 step 15: a full list refuses the add (entries 0 and 1), the hook runs for 3 x 3 lists, entry 1's types of entry 0 first (" +
              (full.refusals.empty() ? std::string("no refusal") : full.refusals[0]) + "; " + list(1, 1) + ")");
}

int main() {
    try {
        TestVanilla();
        TestPhase9Content();
        TestItemAppear();  // phase 9 step 15
        TestAgainstDol();
        TestContentFiles();
        TestAddAndEdit();
        TestHookFields();
        TestAllocation();
        TestMap();
        TestFill();
        TestLimitAndMask();
        TestWords();
        TestTablePatches();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: threw " << error.what() << "\n";
        return 1;
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "opga_registry_tests: pass\n";
    return 0;
}
