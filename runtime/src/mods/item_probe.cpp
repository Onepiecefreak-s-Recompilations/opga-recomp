// Item probe (mods/item_probe.h; docs/test-entry.md, docs/mod-system-phase9.md step 1): the type table and its words at
// the fight anchor, the held objects and coins of the fighters, and every StageObj::Create and ApplyItemEffect call.
// Tests only: without OPGA_TEST_ITEM_PROBE Arm subscribes nothing and attaches neither site.
//
// Game facts (Ghidra opga, read-only, 2027-01-01; vault entities/battle-items "Item and hit-type tables in code for mod
// items", "Carried items"):
// - StageObj::Create 800D1F70(desc): allocates the 0x4D8-byte object and its task, runs StageObj::Setup 800D1330 (bl at
//   800D2ACC; CreateHit 800CAF7C stores the hit block at obj +0x194 and StageObjType::FindInfo's row at obj +0x198) and
//   returns *(task +0x14) = the object (lwz r3,0x14(r28) at 800D2B0C), or 0 when the object died in its setup. Object +0x18
//   type (StageObj::GetType 800C9260), +0x1C category; desc +0 type, +0xA0 / +0xA4 / +0xA8 position (SetPosition
//   8010EE34).
// - CharaDamage::ApplyItemEffect 8003BD20(fighter, object or 0, type): its three calls are OnHitReceived 8003C3C0 (bl at
//   8003C4D0), TryAbsorbObject 8003D5B0 (8003D9BC, object 0, type RollContentsForType(0x101A)) and OnAttackContact
//   8003DA7C (8003E148).
// - Fighter +0x10D4: the hit-container entry of the held object (PickUpItem 8002EEA8 stores r4 at 8002EF14), the object is
//   entry +0x60 (HitContMan::GetObjectOwner 800587E8); +0x64B8 the coins (s32; +1 at 8003C074 for 0x101F, +5 for 0x1020).
// - The type table r13-0x7678 and its count r13-0x7674 (LoadStageTable 80126014).
#include "mods/item_probe.h"

#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/item_appear.h"     // phase 9 step 15: the Create wrap is item spawning's, the appear dump
#include "mods/item_behaviour.h"  // phase 9 step 12: the ApplyItemEffect wrap is item behaviour's
#include "mods/item_types.h"
#include "mods/points/battle.h"
#include "mods/sites.h"
#include "mods/tables_layout.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>

OPGA_SITE(game_StageObj__Destroy)              // 800CE3B4 (phase 9 step 8)
OPGA_SITE(game_Support__Update)               // 8011DA6C, phase 9 step 9

namespace mods::item_probe {

namespace {

namespace battle = ::mods::points::battle;

constexpr uint32_t kFighterTable = 0x803F7E18;
constexpr uint32_t kHeld = 0x10D4, kHeldObject = 0x60, kCoins = 0x64B8;
constexpr uint32_t kTypeTable = 0x7678, kTypeCount = 0x7674;  // r13 - ...
constexpr uint32_t kCountSite = 0x80126040, kTypeCountSite = 0x80124800, kEndSite = 0x801260A0;
constexpr uint32_t kDataBank = 0x803E2F48;  // phase 9 step 6: DataBank's bank pointers (bank 0: the model slots)

std::set<int64_t> g_snapshots;
// Phase 9 step 9: Support::Update 8011DA6C(obj) calls per object type (obj +0x18), and the objects seen.
std::map<uint32_t, uint64_t> g_supportUpdates;
std::set<uint32_t> g_supportObjects;
bool g_fight = false;
int64_t g_fightFrames = 0;
uint32_t g_held[2] = {0, 0};
int32_t g_coins[2] = {0, 0};
bool g_seen[2] = {false, false};

void Line(const std::string& text) {
    std::fprintf(stderr, "[item-probe] %s\n", text.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

std::string At() { return g_fight ? " at " + std::to_string(g_fightFrames) : std::string(" at setup"); }


uint32_t Word(uint32_t at) {
    uint32_t v = 0;
    return Memory::TryRead32(at, v) ? v : 0;
}

// The region word the translator gave a bound row or an end site (the vanilla immediate without a layout).
std::string BoundWord(uint32_t at) {
    if (const tables::Words* words = tables::LinkedWords()) {
        for (uint32_t i = 0; i < words->boundCount; ++i) {
            if (words->bounds[i].at == at) return Hex(Memory::Read32(words->bounds[i].word));
        }
        for (uint32_t i = 0; i < words->endCount; ++i) {
            if (words->ends[i].at == at) return Hex(Memory::Read32(words->ends[i].word));
        }
    }
    return "none";
}

// " (row k of item.hit_types)" when `row` lies in the relocated copy, " (vanilla row k)" in the DOL table.
std::string HitRow(uint32_t row) {
    if (const tables::TableCopy* copy = tables::FindCopy("item.hit_types")) {
        if (row >= copy->copy && row < copy->copy + copy->capacity * copy->stride) {
            return " (row " + std::to_string((row - copy->copy) / copy->stride) + " of item.hit_types)";
        }
        if (copy->Holds(row)) return " (vanilla row " + std::to_string((row - copy->address) / copy->stride) + ")";
    } else if (const uint32_t table = 0x80340120u; row - table < 225u * 0x8Cu) {  // tables: vanilla (no layout linked)
        return " (vanilla row " + std::to_string((row - table) / 0x8Cu) + ")";
    }
    return "";
}

std::string HeldText(uint32_t entry) {
    if (entry == 0) return "none";
    const uint32_t obj = Word(entry + kHeldObject);
    return "object " + Hex(obj) + " type " + Hex(obj ? Word(obj + 0x18) : 0) + " (entry " + Hex(entry) + ")";
}

// P240: the vanilla supports' rows where the game reads them (the relocated copies, else the DOL tables), so a run with an
// extended support loaded can be compared with a run without a mod: FNV-1a over support.entry rows 0-53 (code, group,
// flag word; GetSupportEntry 80073770), over the record of each vanilla id 0-0x35 that the searches of support.object_type
// and support.enemy_health find (the first row with that word 0: SetupSupportEntries 80125848, UpdateEnemySpawner
// 80060ADC), and over the set types of the bit table object_type.support_actor without the extended types (0x203F-0x20FE);
// then each fighter's support (fighter +0x14) with its rows and its type's support_actor bit.
constexpr uint32_t kVanillaSupports = 54, kFighterSupportId = 0x14;
uint32_t Fnv(uint32_t hash, uint8_t byte) { return (hash ^ byte) * 0x01000193u; }
uint32_t FnvWord(uint32_t hash, uint32_t word) {
    for (int shift = 24; shift >= 0; shift -= 8) hash = Fnv(hash, static_cast<uint8_t>(word >> shift));
    return hash;
}
struct SupportTable {
    const char* name;
    uint32_t vanilla, stride, rows;  // the DOL table (tables.toml) when no copy is linked
};
constexpr SupportTable kSupportTables[] = {{"support.entry", 0x802EF508, 0xC, 54},         // tables: vanilla (no layout linked)
                                           {"support.object_type", 0x8030E6B8, 8, 54},    // tables: vanilla (no layout linked)
                                           {"support.enemy_health", 0x8033B308, 8, 55}};  // tables: vanilla (no layout linked)
// Row 0 and row count of a support table as the game reads it.
void SupportTableRows(const SupportTable& t, uint32_t& base, uint32_t& rows) {
    const tables::TableCopy* copy = tables::FindCopy(t.name);
    base = copy != nullptr ? copy->copy : t.vanilla;
    rows = copy != nullptr ? copy->capacity : t.rows;
}
// The record of support `id` in a searched table (word 0), 0 when none.
uint32_t SearchedRecord(const SupportTable& t, uint32_t id) {
    uint32_t base = 0, rows = 0;
    SupportTableRows(t, base, rows);
    for (uint32_t r = 0; r < rows; ++r) {
        if (Word(base + r * t.stride) == id) return base + r * t.stride;
    }
    return 0;
}
std::string CodeText(uint32_t row) {
    std::string code;
    for (uint32_t i = 0; i < 4 && Memory::Contains(row + i, 1); ++i) {
        const uint8_t c = Memory::Read8(row + i);
        if (c == 0) break;
        code += (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '?';
    }
    return code;
}
void SupportRows() {
    std::string line = "support rows:";
    {
        uint32_t base = 0, rows = 0, hash = 0x811C9DC5u;
        SupportTableRows(kSupportTables[0], base, rows);
        for (uint32_t at = base; at < base + kVanillaSupports * kSupportTables[0].stride; at += 4) hash = FnvWord(hash, Word(at));
        line += " support.entry rows 0-53 " + Hex(hash);
    }
    for (size_t t = 1; t < 3; ++t) {
        // The record the game's search finds for each vanilla id (the first with that word 0), in id order.
        uint32_t hash = 0x811C9DC5u, found = 0;
        for (uint32_t id = 0; id < kVanillaSupports; ++id) {
            const uint32_t record = SearchedRecord(kSupportTables[t], id);
            if (record == 0) continue;
            ++found;
            for (uint32_t at = record; at < record + kSupportTables[t].stride; at += 4) hash = FnvWord(hash, Word(at));
        }
        line += std::string(", ") + kSupportTables[t].name + " " + std::to_string(found) + " vanilla ids " + Hex(hash);
    }
    // The bit table the support_actor blocks read (0x2000 bytes, bit = object type; tables::Words::bitTables).
    const tables::FlagTable* actor = nullptr;
    if (const tables::Words* words = tables::LinkedWords()) {
        for (uint32_t i = 0; i < words->bitTableCount; ++i) {
            const tables::FlagTable& table = words->bitTables[i];
            if (table.key != nullptr && table.field != nullptr && std::string(table.key) == "object_type" &&
                std::string(table.field) == "support_actor") {
                actor = &table;
            }
        }
    }
    if (actor != nullptr) {
        uint32_t hash = 0x811C9DC5u, set = 0;
        for (uint32_t type = 0; type <= 0xFFFF; ++type) {
            if (type >= 0x203F && type <= 0x20FE) continue;
            const bool on = (Memory::Read8(actor->address + (type >> 3)) >> (type & 7)) & 1u;
            if (!on) continue;
            ++set;
            hash = FnvWord(hash, type);
        }
        line += ", object_type.support_actor " + std::to_string(set) + " vanilla type(s) " + Hex(hash);
    } else {
        line += ", object_type.support_actor none";
    }
    Line(line);
    for (uint32_t p = 0; p < 2; ++p) {
        const uint32_t fighter = Word(kFighterTable + 4 * p);
        if (fighter == 0) continue;
        const uint32_t id = Word(fighter + kFighterSupportId);
        uint32_t base = 0, rows = 0;
        SupportTableRows(kSupportTables[0], base, rows);
        std::string text = "support row: P" + std::to_string(p + 1) + " support " + Hex(id);
        if (id < rows) {
            const uint32_t row = base + id * kSupportTables[0].stride;
            text += " code '" + CodeText(row) + "' group " + Hex(Word(row + 4)) + " flags " + Hex(Word(row + 8));
        }
        const uint32_t type = SearchedRecord(kSupportTables[1], id), health = SearchedRecord(kSupportTables[2], id);
        text += "; object type " + (type != 0 ? Hex(Word(type + 4)) : std::string("none")) + "; enemy health " +
                (health != 0 ? Hex(Word(health + 4)) : std::string("none"));
        if (actor != nullptr && type != 0) {
            const uint32_t t = Word(type + 4);
            if (t <= 0xFFFF) text += "; support_actor " + std::to_string((Memory::Read8(actor->address + (t >> 3)) >> (t & 7)) & 1u);
        }
        Line(text);
    }
}

void Anchor(const CpuContext& cpu) {
    const uint32_t r13 = cpu.gpr[13];
    const uint32_t table = Word(r13 - kTypeTable);
    const uint32_t count = Word(r13 - kTypeCount);
    Line("type table " + Hex(table) + " count " + std::to_string(count) + " (stage " +
         std::to_string(static_cast<int32_t>(count) - 0x75) + " if the built-in count is 0x75)");
    Line("words: 80126040 " + BoundWord(kCountSite) + " 80124800 " + BoundWord(kTypeCountSite) + " 801260A0 " +
         BoundWord(kEndSite));
    for (const char* name : {"item.type_records", "item.hit_types"}) {
        if (const tables::TableCopy* copy = tables::FindCopy(name)) {
            Line(std::string("copy: ") + name + " " + Hex(copy->copy) + " rows " + std::to_string(copy->rows) + " capacity " +
                 std::to_string(copy->capacity));
        } else {
            Line(std::string("copy: ") + name + " none");
        }
    }
    SupportRows();  // P240
    // Phase 9 step 6 (mods/item_types.h): each appended type, its record in the heap type table and its model slot.
    // DataBank (RQ6a, Ghidra opga read-only): a static block at 0x803E2F48 whose word b points at bank b's slots of 0x14
    // bytes (Initialize 802C3568, 802C3638); bank 0 = models; a slot holds the model at +8 (Register 802C2F9C, 802C3008)
    // and +0 = 0 unless it waits in the release queue (Release 802C2E18, 802C2EC0). Stage-pack item models go to slot
    // 0x176 + key 2 (UnpackStageModel 8012B054-8012B068).
    const uint32_t bankSlots = Word(kDataBank);
    for (const item_types::Type& type : item_types::Live().types) {
        uint32_t inTable = 0;
        for (uint32_t r = 0; table != 0 && r < count && r < 0x400; ++r) {
            if (Word(table + r * item_types::kRecordStride + 8) == type.id) {
                inTable = table + r * item_types::kRecordStride;
                break;
            }
        }
        std::string model = "model key the base's";
        const uint32_t key = inTable ? Word(inTable + 0x1C) : 0;
        if (type.modelKey >= 0) model = "model key " + Hex(static_cast<uint32_t>(type.modelKey));
        if (inTable != 0 && bankSlots != 0 && static_cast<int32_t>(key) >= 0) {
            // RebaseResourceIndices made record +0x1C the slot (0x176 + key) in the heap table.
            const uint32_t slot = bankSlots + key * 0x14;
            const uint32_t data = Word(slot + 8), queued = Word(slot);
            model += " slot " + Hex(key) + (data != 0 && queued == 0 ? " registered (model " + Hex(data) + ")"
                                            : data != 0               ? " queued for release"
                                                                      : " empty");
        }
        Line("item type: " + Hex(type.id) + " " + type.stringId + " record " + Hex(type.record) + " in the type table " +
             (inTable ? Hex(inTable) : std::string("missing")) + " category " + Hex(inTable ? Word(inTable + 0xC) : 0) +
             " hit rows " + std::to_string(type.rows.size()) + (type.rows.empty() ? "" : " from" + HitRow(type.rows.front())) +
             " " + model);
    }
    // Phase 9 step 15 (mods/item_appear.h): the appear lists A / B / C of entries 0-3 of the loaded stage table.
    for (const std::string& line : item_appear::DumpLines()) Line(line);
}

void OnTick(battle::Tick& tick) {
    uint32_t params = 0, flags = 0;
    const bool running = Memory::TryRead32(battle::kBattleParamPtr, params) && params != 0 &&
                         Memory::TryRead32(params + 0x180, flags) && (flags & 1u) != 0;
    if (!g_fight) {
        if (!running) return;
        g_fight = true;
        Anchor(*tick.cpu);
    }
    if (running) ++g_fightFrames;
    std::string snapshot;
    for (uint32_t p = 0; p < 2; ++p) {
        const uint32_t fighter = Word(kFighterTable + 4 * p);
        if (fighter == 0 || !Memory::Contains(fighter + kCoins, 4)) continue;
        const uint32_t held = Memory::Read32(fighter + kHeld);
        const int32_t coins = static_cast<int32_t>(Memory::Read32(fighter + kCoins));
        const std::string who = "P" + std::to_string(p + 1);
        if (!g_seen[p] || held != g_held[p]) Line("held: " + who + " " + HeldText(held) + At());
        if (g_seen[p] && coins != g_coins[p]) {
            Line("coins: " + who + " " + std::to_string(g_coins[p]) + " -> " + std::to_string(coins) + At());
        }
        g_seen[p] = true;
        g_held[p] = held;
        g_coins[p] = coins;
        snapshot += (snapshot.empty() ? "" : "; ") + who + " held " + HeldText(held) + " coins " + std::to_string(coins);
    }
    if (running && g_snapshots.count(g_fightFrames) != 0) {
        Line("snapshot at " + std::to_string(g_fightFrames) + ": " + snapshot);
        std::string updates;
        for (const auto& [type, calls] : g_supportUpdates) {
            updates += (updates.empty() ? "" : ", ") + Hex(type) + " " + std::to_string(calls);
        }
        Line("support updates at " + std::to_string(g_fightFrames) + ": " + (updates.empty() ? std::string("none") : updates));
    }
}

// Phase 9 step 15: an observer of item spawning's always-attached StageObj::Create wrap (mods/item_appear.h), called after
// the call with the desc's type and position read before it.
std::string FloatText(float f) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.3f", f);
    return b;
}

void CreateObserve(uint32_t descType, float x, float y, float z, uint32_t obj) {
    const std::string where = "(" + FloatText(x) + ", " + FloatText(y) + ", " + FloatText(z) + ")";
    if (obj == 0 || !Memory::Contains(obj + 0x198, 4)) {
        Line("create: desc type " + Hex(descType) + " failed" + At());
        return;
    }
    const uint32_t row = Memory::Read32(obj + 0x198);
    // Phase 9 step 9: an allocated hit type (word 1 bit 31, StageObjHitType::IsAllocated 800F5B4C) with its attack records
    // (flag 0x1000: +0x18 the records, +0x14 their count; SetExtraData 800F5B78), as Support::SpawnActionObject 8011BDAC
    // gives the objects of a support's steps (the .spd's record of the step's attack index): the first record's hit type.
    std::string attacks;
    const uint32_t rowFlags = Word(row + 4);
    if (row != 0 && (rowFlags & 0x80001000u) == 0x80001000u) {
        const uint32_t records = Word(row + 0x18);
        if (records != 0) {
            attacks = " attacks " + std::to_string(Word(row + 0x14)) + " at " + Hex(records) + " hit type " + Hex(Word(records + 8));
        }
    }
    Line("create: type " + Hex(Memory::Read32(obj + 0x18)) + " category " + Hex(Memory::Read32(obj + 0x1C)) + " at " + where +
         " object " + Hex(obj) + " hit row " + Hex(row) + HitRow(row) + attacks + " desc type " + Hex(descType) + At());
}

// Phase 9 step 12: an observer of item behaviour's always-attached ApplyItemEffect wrap (mods/item_behaviour.h), called
// before anything of the call runs.
void TouchObserve(const CpuContext& call) {
    const CpuContext* cpu = &call;
    const uint32_t fighter = cpu->gpr[3], obj = cpu->gpr[4], type = cpu->gpr[5], lr = cpu->lr;
    const char* via = lr == 0x8003C4D4u ? "OnHitReceived" : lr == 0x8003E14Cu ? "OnAttackContact"
                    : lr == 0x8003D9C0u ? "TryAbsorbObject" : nullptr;
    const uint32_t player = Word(fighter + 8);
    Line("touch: P" + std::to_string(player + 1) + " type " + Hex(type) + " object " + Hex(obj) + " via " +
         (via ? std::string(via) : Hex(lr)) + At());
}

// Phase 9 step 8: an item or hazard object (type 0x1000-0x1FFF) leaving play, e.g. at the end of its pick-up timer.
void DestroyEntry(CpuContext* cpu) {
    const uint32_t obj = cpu->gpr[3];
    const uint32_t type = obj != 0 && Memory::Contains(obj + 0x18, 4) ? Memory::Read32(obj + 0x18) : 0;
    if (type >= 0x1000u && type < 0x2000u) Line("destroy: type " + Hex(type) + " object " + Hex(obj) + At());
    HookHub::Next(site::game_StageObj__Destroy)(cpu);
}

// Phase 9 step 9: Support::Update 8011DA6C (r3 = the support object; +0x3A0 its .spd copy, +0x3A0 +0x02 the .spd's id).
void SupportUpdateEntry(CpuContext* cpu) {
    const uint32_t obj = cpu->gpr[3];
    const uint32_t type = Word(obj + 0x18);
    ++g_supportUpdates[type];
    if (g_supportObjects.insert(obj).second) {
        const uint32_t data = Word(obj + 0x3A0);
        // +0x196C of the copy: the file's attack records (relocated by SupportData::RelocatePointers 80124694).
        Line("support: object " + Hex(obj) + " type " + Hex(type) + " first update (spd " + Hex(data) + " id " +
             Hex(data != 0 && Memory::Contains(data + 2, 1) ? Memory::Read8(data + 2) : 0) + " attacks " +
             Hex(data != 0 ? Word(data + 0x196C) : 0) + ")" + At());
    }
    HookHub::Next(site::game_Support__Update)(cpu);
}

}  // namespace

void Arm() {
    const char* probe = std::getenv("OPGA_TEST_ITEM_PROBE");
    if (probe == nullptr || *probe == '\0') return;
    const std::string text = probe;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find(',', pos);
        if (end == std::string::npos) end = text.size();
        const std::string item = text.substr(pos, end - pos);
        if (!item.empty()) g_snapshots.insert(std::strtoll(item.c_str(), nullptr, 0));
        pos = end + 1;
    }
    const OwnerId owner = HookHub::RegisterOwner("runtime:item-probe", Tier::Runtime);
    battle::tick.Subscribe(owner, &OnTick);
    item_appear::AddCreateObserver(&CreateObserve);  // phase 9 step 15 (was a runtime handler of StageObj::Create)
    item_behaviour::SetTouchObserver(&TouchObserve);  // phase 9 step 12 (was a runtime handler of ApplyItemEffect)
    HookHub::AttachRuntime(site::game_StageObj__Destroy, &DestroyEntry, "runtime:item-probe destroy");
    HookHub::AttachRuntime(site::game_Support__Update, &SupportUpdateEntry, "runtime:item-probe support");
    Line("armed: OPGA_TEST_ITEM_PROBE=" + text);
}

}  // namespace mods::item_probe
