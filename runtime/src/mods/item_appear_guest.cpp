// The game side of appear lists, the spawner and spawning (mods/item_appear.h, mods/points/item_spawn.h;
// docs/mod-system-phase9.md L10 and step 15): the runtime wraps ("runtime:item-spawn", always attached: the plan comes
// after the hub freezes; a wrap with no plan and no subscriber is the base body), the actions and the probe's dump.
//
// Game facts (Ghidra opga, read-only, 2027-01-02; vault entities/battle-items "Spawning system"):
// - StageTable::SetData 80129AA8(table) is `stw r3,-0x7660(r13); blr` (0x803F8740); its one caller
//   Stage::RelocateObjectRecords 8005FC14 (bl at 8005FC3C, r3 = the .obj_reg + 0x120) runs at each stage load
//   (UnpackStageSetupData 8012B224). StageTable::Reset 80129A94 (ChangeStage 80064180, Stage Init 8006453C) zeroes
//   r13-0x7660 / -0x7664 / -0x7668.
// - StageItemDrop::SetDropLevel 800BC40C(work, Item Drop setting = BattleParam::GetItemDropSetting 8005A4D8), void, from
//   StageItemDrop::Update 800BD348 (800BD390) at each round start (work +4 bit 1, set by 800BC0FC from
//   ResetForNextRound 8005E2DC / ResetItemSpawner 8005D99C): limit +0x10 = the stage's count (+1 Lots, -1 Few), interval
//   +0x84 5.0 / 3.333 / 6.667; SetAppearIndex 80129A44 2 for battle types 0, 0xC, 0x12 and 10 (limit 2), 0 else (type
//   0xF limit 1); types 1-4: wait +0x88 45.0 (90.0 without a time limit), +0x8C 0, blend length +0x90 45.0
//   (800BC54C-800BC578). Then RollContents(0x1000, 0) 800BD39C / (0x101A, 0) 800BD3A8 seed the contents rings.
// - StageItemDrop::UpdateItemOdds 800BC150(work), every frame (800BD7AC): returns at once outside battle types 1-4,
//   with no time left, +0x90 == 0 or bit 8; counts +0x88 down, then SelectAppearIndex3 80129A24 and the blend.
// - StageItemDrop::SpawnItem 800BCD80(work, pos or 0, pair or -1, f1 yaw) -> 1 created / 0 (no point 800BCDD0, type
//   0xFFFF 800BCE88, type 0 800BCE98; 1 at 800BCEE0 after StageObj::Create 800BCEDC whatever it returned); the point
//   from PickSpawnPoint 800BCF18: *(work +0) + 0x10 + 0x10 i (x, y, z; yaw +0xC); the roll over list A by absolute weights.
// - StageObj::PickWeightedDrop 800C6728(getPair, count, previous, flags) -> type or 0xFFFF: count 1 with a previous
//   other than 0 / 0xFFFF returns it unrolled; enable[i] from the CanSpawn switch (six types: live count 0), flag 0x20
//   the whitelist 0x8033DC40, a type equal to previous disabled; a roll over the enabled weights. getPair(i) -> pair*:
//   GetAppearPairA0 80129698 / GetAppearPairC0 80129678 (list B) / GetAppearPair100 80129658 (list C).
// - StageObj::SpawnContents 800C5EF4(container, pos, rot, scale, flags) reads the queued type first (GetHistoryB
//   8005CB60(-1) at 800C5F7C for 0x1000 / 0x1007 and 800C5F9C for other types, GetHistoryA 8005CAD8(-1) at 800C5F8C for
//   0x101A); a ring is a u32 index (Stage +0x8AC A, +0x8A0 B) and two u32 slots (+0x8B0, +0x8A4); Get(-1) =
//   data[(index + 1) & 1], Push writes data[index] and advances. Stage = *(0x803F85B0).
// - StageObjFirePatch::Spawn 80103724(const float pos[3]) creates 0x1107 with Y = HitStage::GetSurfaceHeight(x, z).
#include "mods/item_appear.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/item_behaviour.h"
#include "mods/points/battle.h"
#include "mods/points/item_spawn.h"
#include "mods/registry.h"
#include "mods/sites.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <vector>

OPGA_SITE(game_StageItemDrop__UpdateItemOdds)   // 800BC150
OPGA_SITE(game_StageItemDrop__SetDropLevel)     // 800BC40C
OPGA_SITE(game_StageItemDrop__SpawnItem)        // 800BCD80
OPGA_SITE(game_StageObj__PickWeightedDrop)      // 800C6728
OPGA_SITE(game_StageObj__Create)                // 800D1F70 (phase 9 step 15: here; the item probe observes it)
OPGA_SITE(game_StageTable__SetData)             // 80129AA8

namespace mods::item_appear {

namespace {

namespace spawn = ::mods::points::item_spawn;
namespace battle = ::mods::points::battle;

constexpr uint32_t kStage = 0x803F85B0;
constexpr uint32_t kHistoryAIndex = 0x8AC, kHistoryAData = 0x8B0, kHistoryBIndex = 0x8A0, kHistoryBData = 0x8A4;
constexpr uint32_t kChest = 0x101A, kFirePatch = 0x1107;
constexpr uint32_t kSetAppearIndex = 0x80129A44;
constexpr uint32_t kPairA = 0x80129698, kPairB = 0x80129678, kPairC = 0x80129658;
constexpr uint32_t kWorkLimit = 0x10, kWorkInterval = 0x84, kWorkWait = 0x88, kWorkBlend = 0x90;
constexpr uint32_t kDescClear = 0x8010F318, kDescSetType = 0x8010F148, kDescSetPosition = 0x8010EE34;
constexpr uint32_t kDescRotation = 0x8010ED34, kObjCreate = 0x800D1F70, kFirePatchSpawn = 0x80103724;
constexpr uint32_t kObjKeptDesc = 0x4D4, kKeepsDesc = 0x200000;
constexpr uint32_t kRecordSize = 0xD0, kRecordFlags = 0x14;
constexpr uint32_t kTypeTables[3][2] = {{0x803F8728, 0x803F872C}, {0x803F8720, 0x803F8724}, {0x803F8718, 0x803F871C}};

bool g_log = false;
std::function<void(ReportLine)> g_sink;
std::set<std::string> g_reported;
std::vector<CreateObserver> g_createObservers;

// StageTable::SetData runs on the stage loader's thread (seen in a run: UnpackStageSetupData is not on the game fiber),
// where scripts must not run: the content's rows are applied there (data only), item.appear and the report lines wait for
// the next SetDropLevel (the round start, on the game fiber, before RollContents and the first drops).
uint32_t g_loadSerial = 0, g_hookSerial = 0;
uint32_t g_loadedTable = 0;
int32_t g_loadedStage = -1;
std::vector<std::string> g_pendingRefusals;

// Scopes (game fiber only).
uint32_t g_work = 0;
bool g_blendPending = false;
struct SpawnScope {
    int depth = 0;
    bool seen = false;
    bool vetoed = false;
    spawn::Spawning ctx;
};
// SpawnItem runs on the game fiber; StageObj::Create also runs on the stage loader's guest thread (the setup objects),
// which is never inside SpawnItem's scope (the scope does not wait, so no other guest thread runs during it).
SpawnScope g_spawn;

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

std::string Fixed(double v, int digits = 3) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.*f", digits, v);
    return b;
}

void Log(const std::string& text) {
    if (!g_log) return;
    std::fprintf(stderr, "[item-probe] %s\n", text.c_str());
    std::fflush(stderr);
}

uint32_t Word(uint32_t at) {
    uint32_t v = 0;
    return at != 0 && Memory::TryRead32(at, v) ? v : 0;
}
float FloatAt(uint32_t at) {
    const uint32_t bits = Word(at);
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
void WriteFloat(uint32_t at, float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    Memory::Write32(at, bits);
}

int32_t ParamWord(uint32_t offset) {
    const uint32_t params = Word(battle::kBattleParamPtr);
    return params ? static_cast<int32_t>(Word(params + offset)) : -1;
}
int32_t BattleType() { return ParamWord(4); }
int32_t StageId() { return ParamWord(0x10); }

std::string StageText(int32_t stage) {
    if (stage >= 0) {
        if (const registry::Entry* e = registry::Live().Of(registry::Kind::Stage).FindId(static_cast<uint32_t>(stage))) return e->stringId;
    }
    return Hex(static_cast<uint32_t>(stage));
}

std::string TypeKey(uint32_t type) {
    const item_behaviour::TypeInfo* info = item_behaviour::Live().Find(type);
    return info ? info->stringId : std::string();
}
std::string TypeText(uint32_t type) {
    const std::string key = TypeKey(type);
    return key.empty() ? Hex(type) : Hex(type) + " " + key;
}
uint32_t BaseOf(uint32_t type) {
    const item_behaviour::TypeInfo* info = item_behaviour::Live().Find(type);
    return info ? info->base : type;
}

void Report(ReportLine::Level level, const std::string& mod, const std::string& text) {
    std::fprintf(stderr, "[mods] appear: %s\n", text.c_str());
    std::fflush(stderr);
    if (g_sink && g_reported.insert(text).second) g_sink({level, mod, "appear: " + text});
}

// ---------------------------------------------------------------------------------------------- L10: the loaded table

// The content's rows (any thread: data only).
void SetDataEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageTable__SetData);
    const uint32_t table = cpu->gpr[3];
    next(cpu);
    ++g_loadSerial;
    g_loadedTable = table;
    g_loadedStage = StageId();
    const Plan& plan = Live();
    if ((plan.adds.empty() && plan.removes.empty()) || table == 0 || !Memory::Contains(table, kTableBytes)) return;
    const std::string stageText = StageText(g_loadedStage);
    uint8_t* host = Memory::GetPointer(table, kTableBytes);
    std::vector<uint8_t> buffer(host, host + kTableBytes);
    const ApplyResult result = Apply(plan, g_loadedStage, stageText, buffer.data());
    if (result.changed) std::memcpy(host, buffer.data(), kTableBytes);
    for (const std::string& line : result.refusals) g_pendingRefusals.push_back(line);
    for (const std::string& line : result.changes) Log("appear: edit " + line);
    Log("appear: table " + Hex(table) + " of stage " + stageText + (result.changed ? " edited" : " left as it is"));
}

// item.appear and the refusals of the last load, once per load, from SetDropLevel (the game fiber).
void AfterLoad() {
    if (g_hookSerial == g_loadSerial) return;
    g_hookSerial = g_loadSerial;
    for (const std::string& line : g_pendingRefusals) Report(ReportLine::Level::Error, "", line);
    g_pendingRefusals.clear();
    const uint32_t table = Word(kTablePointer);
    if (!spawn::appear.HasSubscribers() || table == 0 || table != g_loadedTable || !Memory::Contains(table, kTableBytes)) return;
    const int32_t stage = g_loadedStage;
    const std::string stageText = StageText(stage);
    uint8_t* host = Memory::GetPointer(table, kTableBytes);
    std::vector<uint8_t> buffer(host, host + kTableBytes);
    ListHook hook;
    {
        hook = [&](uint32_t entry, uint32_t list, std::vector<Pair>& pairs) {
            std::vector<ListPoint<spawn::AppearList, double>::Item> items;
            for (const Pair& p : pairs) {
                const std::string key = TypeKey(p.type);
                items.push_back({key.empty() ? Hex(p.type) : key, p.weight});
            }
            spawn::AppearList ctx{stage, stageText, static_cast<int32_t>(entry), std::string(1, ListName(list))};
            spawn::appear.Apply(ctx, items);
            std::vector<Pair> out;
            for (const auto& item : items) {
                uint32_t type = 0;
                if (const item_behaviour::TypeInfo* info = item_behaviour::Live().Find(item.id)) type = info->id;
                else if (item.id.rfind("0x", 0) == 0) type = static_cast<uint32_t>(std::strtoul(item.id.c_str(), nullptr, 16));
                if (type == 0 || !(item.entry > 0.0 && item.entry <= 1.0)) {
                    Report(ReportLine::Level::Warning, "", "item.appear: stage " + stageText + " entry " + std::to_string(entry) + " list " +
                                                               ListName(list) + ": '" + item.id + "' (weight " + Fixed(item.entry, 2) +
                                                               ") is no item with a weight above 0 and at most 1 (dropped)");
                    continue;
                }
                out.push_back({type, static_cast<float>(item.entry)});
            }
            pairs = std::move(out);
        };
    }
    const ApplyResult result = Apply(Plan{}, stage, stageText, buffer.data(), hook);
    if (result.changed) std::memcpy(host, buffer.data(), kTableBytes);
    for (const std::string& line : result.refusals) Report(ReportLine::Level::Error, "", line);
    for (const std::string& line : result.changes) Log("appear: item.appear " + line);
}

// ---------------------------------------------------------------------------------------------- item.drop_level

void SetDropLevelEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageItemDrop__SetDropLevel);
    const CpuContext entry = *cpu;
    next(cpu);
    const uint32_t work = entry.gpr[3];
    g_work = work;
    g_blendPending = true;
    AfterLoad();
    const int32_t type = BattleType();
    const int32_t index = static_cast<int32_t>(Word(kAppearIndex));
    const int32_t limit = static_cast<int32_t>(Word(work + kWorkLimit));
    const float interval = FloatAt(work + kWorkInterval);
    const bool training = type == 0 && Live().trainingEntry.has_value();
    if (!training && !spawn::drop_level.HasSubscribers()) {
        Log("drop level: battle type " + std::to_string(type) + " setting " + std::to_string(static_cast<int32_t>(entry.gpr[4])) +
            " entry " + std::to_string(index) + " limit " + std::to_string(limit) + " interval " + Fixed(interval));
        return;
    }
    int32_t want = training ? static_cast<int32_t>(*Live().trainingEntry) : index;
    spawn::DropLevel ctx{type, static_cast<int32_t>(entry.gpr[4]), index, limit, interval};
    if (spawn::drop_level.HasSubscribers()) want = spawn::drop_level.Apply(ctx, want);
    if (want < 0 || want > 2) want = index;
    if (want != index) OpgaGuest::Call(entry, kSetAppearIndex, {static_cast<uint32_t>(want)});
    if (ctx.limit != limit) Memory::Write32(work + kWorkLimit, static_cast<uint32_t>(ctx.limit));
    if (static_cast<float>(ctx.interval) != interval && ctx.interval > 0.0) WriteFloat(work + kWorkInterval, static_cast<float>(ctx.interval));
    Log("drop level: battle type " + std::to_string(type) + " setting " + std::to_string(ctx.setting) + " entry " + std::to_string(index) +
        " -> " + std::to_string(want) + (training ? " ([training] items of " + Live().trainingMod + ")" : std::string()) + " (index now " +
        std::to_string(static_cast<int32_t>(Word(kAppearIndex))) + ") limit " + std::to_string(limit) + " -> " +
        std::to_string(static_cast<int32_t>(Word(work + kWorkLimit))) + " interval " + Fixed(FloatAt(work + kWorkInterval)));
}

// ---------------------------------------------------------------------------------------------- item.odds_blend

void UpdateItemOddsEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageItemDrop__UpdateItemOdds);
    if (g_blendPending && cpu->gpr[3] == g_work) {
        g_blendPending = false;
        const uint32_t work = g_work;
        const float wait = FloatAt(work + kWorkWait), blend = FloatAt(work + kWorkBlend);
        if (spawn::odds_blend.HasSubscribers()) {
            spawn::OddsBlend ctx{BattleType(), wait};
            double length = spawn::odds_blend.Apply(ctx, static_cast<double>(blend));
            if (!(length >= 0.0)) length = blend;
            if (static_cast<float>(ctx.wait) != wait && ctx.wait >= 0.0) WriteFloat(work + kWorkWait, static_cast<float>(ctx.wait));
            if (static_cast<float>(length) != blend) WriteFloat(work + kWorkBlend, static_cast<float>(length));
            Log("odds blend: battle type " + std::to_string(ctx.battleType) + " wait " + Fixed(wait) + " -> " + Fixed(FloatAt(work + kWorkWait)) +
                " blend " + Fixed(blend) + " -> " + Fixed(FloatAt(work + kWorkBlend)) + " (item.odds_blend)");
        } else {
            Log("odds blend: battle type " + std::to_string(BattleType()) + " wait " + Fixed(wait) + " blend " + Fixed(blend));
        }
    }
    next(cpu);
}

// ---------------------------------------------------------------------------------------------- item.spawning / spawned

int32_t PointOf(uint32_t work, float x, float y, float z) {
    const uint32_t list = Word(work);
    const uint32_t count = list ? Word(list + 8) : 0;
    for (uint32_t i = 0; i < count && i < 16; ++i) {
        const uint32_t at = list + 0x10 + 0x10 * i;
        if (FloatAt(at) == x && FloatAt(at + 4) == y && FloatAt(at + 8) == z) return static_cast<int32_t>(i);
    }
    return -1;
}

void SpawnItemEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageItemDrop__SpawnItem);
    const uint32_t work = cpu->gpr[3];
    const int32_t pair = static_cast<int32_t>(cpu->gpr[5]);
    const SpawnScope outer = g_spawn;
    g_spawn = SpawnScope{};
    g_spawn.depth = outer.depth + 1;
    g_spawn.ctx.pair = pair;
    next(cpu);
    if (g_spawn.vetoed) cpu->gpr[3] = 0;
    const SpawnScope done = g_spawn;
    g_spawn = outer;
    if (!g_log) return;
    const spawn::Spawning& c = done.ctx;
    if (!done.seen) {
        Log("spawner: no drop (pair " + std::to_string(pair) + ") = " + std::to_string(cpu->gpr[3]));
        return;
    }
    const int32_t point = PointOf(work, static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.z));
    Log("spawner: drop " + TypeText(c.type) + " at (" + Fixed(c.x) + ", " + Fixed(c.y) + ", " + Fixed(c.z) + ") point " +
        std::to_string(point) + " pair " + std::to_string(pair) + (done.vetoed ? " denied (item.spawning)" : " object " + Hex(c.object)) +
        " = " + std::to_string(cpu->gpr[3]));
}

void CreateEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageObj__Create);
    const uint32_t desc = cpu->gpr[3];
    const uint32_t descType = Word(desc);
    const float x = FloatAt(desc + 0xA0), y = FloatAt(desc + 0xA4), z = FloatAt(desc + 0xA8);
    const bool spawner = g_spawn.depth > 0 && !g_spawn.seen;
    if (spawner) {
        g_spawn.seen = true;
        spawn::Spawning& c = g_spawn.ctx;
        c.type = descType;
        c.id = TypeKey(descType);
        c.x = x;
        c.y = y;
        c.z = z;
        c.point = PointOf(g_work, x, y, z);
        if (spawn::spawning.HasSubscribers() && !spawn::spawning.Allowed(c)) {
            g_spawn.vetoed = true;
            cpu->gpr[3] = 0;
            return;
        }
    }
    next(cpu);
    const uint32_t obj = cpu->gpr[3];
    for (const CreateObserver observer : g_createObservers) observer(descType, x, y, z, obj);
    if (spawner) {
        g_spawn.ctx.object = obj;
        if (obj != 0 && spawn::spawned.HasSubscribers()) spawn::spawned.Fire(g_spawn.ctx);
    }
}

// ---------------------------------------------------------------------------------------------- item.can_spawn

void PickWeightedDropEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageObj__PickWeightedDrop);
    if (!spawn::can_spawn.HasSubscribers()) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    const uint32_t getPair = entry.gpr[3], count = entry.gpr[4], previous = entry.gpr[5], flags = entry.gpr[6];
    const char* list = getPair == kPairA ? "A" : getPair == kPairB ? "B" : getPair == kPairC ? "C" : "";
    struct Denied {
        uint32_t at, type;
    };
    std::vector<Denied> denied;
    std::set<uint32_t> deniedTypes;
    for (uint32_t i = 0; i < count && i < 10; ++i) {
        const uint32_t at = OpgaGuest::Call(entry, getPair, {i});
        if (at == 0 || !Memory::Contains(at, 8)) continue;
        const uint32_t type = Memory::Read32(at);
        spawn::CanSpawn ctx{type, TypeKey(type), previous, flags, list};
        if (spawn::can_spawn.Allowed(ctx)) continue;
        denied.push_back({at, type});
        deniedTypes.insert(type);
    }
    for (const Denied& d : denied) Memory::Write32(d.at, previous);
    *cpu = entry;
    next(cpu);
    for (const Denied& d : denied) Memory::Write32(d.at, d.type);
    const uint32_t result = cpu->gpr[3];
    if (deniedTypes.count(result) != 0) cpu->gpr[3] = kNoType;
    if (!denied.empty()) {
        std::string text;
        for (const uint32_t t : deniedTypes) text += (text.empty() ? "" : ", ") + TypeText(t);
        Log("can spawn: list " + std::string(*list ? list : "?") + " previous " + Hex(previous) + " denied " + text + " (item.can_spawn) -> " +
            Hex(cpu->gpr[3]));
    }
}

// ---------------------------------------------------------------------------------------------- item.contents

void ContentsHook(CpuContext* cpu) {
    if (!spawn::contents.HasSubscribers()) return;
    const uint32_t container = cpu->gpr[3], flags = cpu->gpr[7];
    const uint32_t stage = Word(kStage);
    if (stage == 0) return;
    const bool chest = BaseOf(container) == kChest;
    const uint32_t index = Word(stage + (chest ? kHistoryAIndex : kHistoryBIndex));
    const uint32_t slot = stage + (chest ? kHistoryAData : kHistoryBData) + 4 * ((index + 1) & 1u);
    const uint32_t queued = Word(slot);
    spawn::Contents ctx{container, TypeKey(container), flags};
    const uint32_t type = spawn::contents.Apply(ctx, queued);
    if (type != queued) Memory::Write32(slot, type);
    Log("contents: " + TypeText(container) + " flags " + Hex(flags) + " queued " + Hex(queued) + " -> " + Hex(type) + " (item.contents, ring " +
        (chest ? "A" : "B") + ")");
}

// ---------------------------------------------------------------------------------------------- the actions

uint32_t KeepsDescRecord(uint32_t type) {
    for (const auto& table : kTypeTables) {
        const uint32_t base = Word(table[0]), count = Word(table[1]);
        if (base == 0 || count == 0 || count > 0x1000 || !Memory::Contains(base, count * kRecordSize)) continue;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t record = base + i * kRecordSize;
            if (Memory::Read32(record + 8) == type && (Memory::Read32(record + kRecordFlags) & kKeepsDesc)) return record;
        }
    }
    return 0;
}

// A context whose r1 leaves room for a 0x588-byte desc and a position between it and the caller's r1.
constexpr uint32_t kScratch = 0x1000, kDescAt = 0x100, kPosAt = 0x800;
CpuContext ScratchContext(const CpuContext& cpu, uint32_t& desc, uint32_t& pos) {
    CpuContext c = cpu;
    c.gpr[1] = (cpu.gpr[1] - kScratch) & ~0xFu;
    Memory::Write32(c.gpr[1], cpu.gpr[1]);  // back chain
    desc = c.gpr[1] + kDescAt;
    pos = c.gpr[1] + kPosAt;
    return c;
}

}  // namespace

void SetReportSink(std::function<void(ReportLine)> sink) { g_sink = std::move(sink); }
void AddCreateObserver(CreateObserver observer) {
    if (observer != nullptr && std::find(g_createObservers.begin(), g_createObservers.end(), observer) == g_createObservers.end()) {
        g_createObservers.push_back(observer);
    }
}

void Attach() {
    const char* probe = std::getenv("OPGA_TEST_ITEM_PROBE");
    g_log = probe != nullptr && *probe != '\0';
    HookHub::AttachRuntime(site::game_StageTable__SetData, &SetDataEntry, "runtime:item-spawn item.appear");
    HookHub::AttachRuntime(site::game_StageItemDrop__SetDropLevel, &SetDropLevelEntry, "runtime:item-spawn item.drop_level");
    HookHub::AttachRuntime(site::game_StageItemDrop__UpdateItemOdds, &UpdateItemOddsEntry, "runtime:item-spawn item.odds_blend");
    HookHub::AttachRuntime(site::game_StageItemDrop__SpawnItem, &SpawnItemEntry, "runtime:item-spawn item.spawning");
    HookHub::AttachRuntime(site::game_StageObj__Create, &CreateEntry, "runtime:item-spawn create");
    HookHub::AttachRuntime(site::game_StageObj__PickWeightedDrop, &PickWeightedDropEntry, "runtime:item-spawn item.can_spawn");
    item_behaviour::SetContentsHook(&ContentsHook);
}

std::vector<std::string> DumpLines() {
    std::vector<std::string> lines;
    const uint32_t table = Word(kTablePointer);
    if (table == 0 || !Memory::Contains(table, kTableBytes)) {
        lines.push_back("appear: no table (0x803F8740 = " + Hex(table) + ")");
        return lines;
    }
    const uint8_t* host = Memory::GetPointer(table, kTableBytes);
    lines.push_back("appear: table " + Hex(table) + " stage " + StageText(StageId()) + " entries " + std::to_string(EntryCount(host)) +
                    " index " + std::to_string(static_cast<int32_t>(Word(kAppearIndex))));
    for (uint32_t entry = 0; entry < kEntries; ++entry) {
        for (uint32_t list = 0; list < kLists; ++list) lines.push_back("appear: " + ListText(host, entry, list));
    }
    return lines;
}

}  // namespace mods::item_appear

// ------------------------------------------------------------------------------------------------- item.spawn actions

namespace mods::points::item_spawn {

using namespace ::mods::item_appear;

uint32_t Spawn(const CpuContext& cpu, uint32_t type, float x, float y, float z, float yaw, std::string* why) {
    if (type < 0x1000u || type >= 0x2000u) {
        if (why) *why = "type " + Hex(type) + " is no item or hazard type (0x1000-0x1FFF)";
        return 0;
    }
    if (const uint32_t record = KeepsDescRecord(type)) {
        if (why) *why = "type " + Hex(type) + " record " + Hex(record) + " keeps its desc (flags 0x200000): not spawned";
        return 0;
    }
    uint32_t desc = 0, pos = 0;
    const CpuContext c = ScratchContext(cpu, desc, pos);
    OpgaGuest::Call(c, kDescClear, {desc});
    OpgaGuest::Call(c, kDescSetType, {desc, type, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu});
    WriteFloat(pos, x);
    WriteFloat(pos + 4, y);
    WriteFloat(pos + 8, z);
    OpgaGuest::Call(c, kDescSetPosition, {desc, pos});
    const uint32_t rotation = OpgaGuest::Call(c, kDescRotation, {desc});
    if (rotation != 0) WriteFloat(rotation + 4, yaw);
    if (Memory::Read32(desc + 0xC) & kKeepsDesc) {
        if (why) *why = "the desc keeps itself (+0xC 0x200000): not spawned";
        return 0;
    }
    const uint32_t obj = OpgaGuest::Call(c, kObjCreate, {desc});
    if (obj != 0 && Memory::Contains(obj + kObjKeptDesc, 4) && Memory::Read32(obj + kObjKeptDesc) == desc) Memory::Write32(obj + kObjKeptDesc, 0);
    if (obj == 0 && why) *why = "StageObj::Create returned 0";
    Log("spawn: " + TypeText(type) + " at (" + Fixed(x) + ", " + Fixed(y) + ", " + Fixed(z) + ") -> object " + Hex(obj) + " (item.spawn)");
    return obj;
}

uint32_t SpawnHazard(const CpuContext& cpu, uint32_t type, float x, float y, float z, std::string* why) {
    if (type != kFirePatch) return Spawn(cpu, type, x, y, z, 0.0f, why);
    uint32_t desc = 0, pos = 0;
    const CpuContext c = ScratchContext(cpu, desc, pos);
    WriteFloat(pos, x);
    WriteFloat(pos + 4, y);
    WriteFloat(pos + 8, z);
    const uint32_t obj = OpgaGuest::Call(c, kFirePatchSpawn, {pos});
    if (obj == 0 && why) *why = "StageObjFirePatch::Spawn returned 0";
    Log("spawn: " + TypeText(type) + " at (" + Fixed(x) + ", " + Fixed(y) + ", " + Fixed(z) + ") through StageObjFirePatch::Spawn -> object " +
        Hex(obj) + " (hazard.spawn)");
    return obj;
}

}  // namespace mods::points::item_spawn
