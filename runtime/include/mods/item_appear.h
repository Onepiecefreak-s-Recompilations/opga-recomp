#pragma once

// Appear lists, the spawner and spawning of mods (mod system phase 9 step 15, docs/mod-system-phase9.md L10 and step
// 15; design A.11 spawning rows). This header is the pure part (the plan, the table edit on a byte buffer; unit-tested
// in opga_registry_tests); the game side is runtime/src/mods/item_appear_guest.cpp, the points mods/points/item_spawn.h.
//
// The stage appear table (vault references/stage-setup-files "Stage table", entities/battle-items "Spawning system";
// Ghidra opga, read-only, 2027-01-02): the .obj_reg of the stage pack + 0x120, handed to StageTable::SetData 80129AA8
// (`stw r3,-0x7660(r13)`, the pointer 0x803F8740) by Stage::RelocateObjectRecords 8005FC14 (bl at 8005FC3C), the only
// caller, from UnpackStageSetupData 8012B224: each stage load. The table: u16 entry count at +0x22 (SetAppearIndex
// 80129A44 falls back to entry 0 for an index at or past it), entry n at +0x40 + 0x100 n, in an entry list A count u16 +2
// pairs +0x60 (capacity 4: what the spawner drops), B +4 / +0x80 (8: barrel and box contents), C +6 / +0xC0 (8: chest
// contents), a pair {s32 type, f32 weight}; +8 / +9 the coin bytes. Entry 3 (+0x340) is the working copy
// StageItemDrop::UpdateItemOdds 800BC150 writes (battle types 1-4, after the wait): for each slot i of entry 1's list
// (to the capacity, not the count) the first slot of entry 0 with the same non-zero type gives the blended pair at slot
// i, the count counts the matches, so a type only in entry 0 is dropped and an unmatched slot leaves a hole.
//
// L10 (what this module edits): after SetData and before the round starts (StageItemDrop::Update's round-start block
// calls SetDropLevel, RollContents x2 and the first drops), entries 0-2 of the loaded table, never entry 3:
//   - removes: content/items/appear.toml `[[remove]] item = "vanilla:toadstool"` (optional `list`, `stages`), and every
//     hidden item entry (`hidden = true` in an edit), from entries 0, 1 and 2 of every list (or the list named);
//   - adds: an item's `appear = [{ list, stages, weight }]` into entries 0 **and** 1 (the blend keeps only types in both)
//     within the capacities A 4, B 8, C 8; a type already in the list gets the weight; a full list refuses the add with
//     a report line naming the stage, the entry and the list;
//   - the point item.appear (a list, keyed by the context's stage, entry and list) sees the result: SetData runs on the
//     stage loader's thread (seen in a run), where no script may run, so the rows are applied there and item.appear (and
//     the report lines) at the next SetDropLevel, the first round start on the game fiber;
//   - in an edited list of entry 1 the types also in entry 0 come first (so the blend's matches fill slots 0..n-1), and
//     the slots past the count are zeroed (the blend reads to the capacity).
// content/items/appear.toml also takes `[training] items = "entry0" | "entry1" | "entry2"`: the appear entry Training
// (battle type 0) uses; vanilla SetDropLevel 800BC40C selects 2 there (the item.drop_level filter's default).

#include "mods/item_content.h"
#include "mods/registry.h"
#include "mods/loader.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::item_appear {

inline constexpr uint32_t kTablePointer = 0x803F8740;   // r13 - 0x7660: StageTable::SetData's word
inline constexpr uint32_t kAppearIndex = 0x803F873C;    // r13 - 0x7664: the entry the getters read
inline constexpr uint32_t kEntryCountAt = 0x22;         // u16
inline constexpr uint32_t kEntryBase = 0x40, kEntryStride = 0x100;
inline constexpr uint32_t kEntries = 4, kWorkingEntry = 3, kEditedEntries = 3;
inline constexpr uint32_t kTableBytes = kEntryBase + kEntries * kEntryStride;  // 0x440: through entry 3
inline constexpr uint32_t kLists = 3;
inline constexpr std::array<uint32_t, kLists> kCapacity = {4, 8, 8};
inline constexpr std::array<uint32_t, kLists> kCountAt = {2, 4, 6};
inline constexpr std::array<uint32_t, kLists> kPairsAt = {0x60, 0x80, 0xC0};
inline constexpr uint32_t kPairBytes = 8;
inline constexpr uint32_t kNoType = 0xFFFF;
char ListName(uint32_t list);                           // 'A', 'B', 'C'

// One add: `appear` of an item entry.
struct Add {
    uint32_t type = 0;
    std::string item;              // its string id
    uint32_t list = 0;             // 0 A, 1 B, 2 C
    bool allStages = true;
    std::vector<int32_t> stages;   // stage ids
    float weight = 0.0f;
    std::string mod;
};

// One remove: a [[remove]] row of appear.toml, or a hidden entry.
struct Remove {
    uint32_t type = 0;
    std::string item;
    int32_t list = -1;             // -1: every list
    bool allStages = true;
    std::vector<int32_t> stages;
    std::string mod;               // "" for a hidden entry
    std::string why;               // "appear.toml of <mod>", "hidden by <mod>"
};

struct Plan {
    std::vector<Add> adds;
    std::vector<Remove> removes;
    std::optional<uint32_t> trainingEntry;   // [training] items
    std::string trainingMod;
    bool Empty() const { return adds.empty() && removes.empty() && !trainingEntry; }
};

// content/items/appear.toml of one mod, as read.
struct RemoveRow {
    std::string item;
    int32_t list = -1;
    bool allStages = true;
    std::vector<std::string> stages;
    int line = 0;
};
struct AppearFile {
    std::string mod;
    std::string file;
    std::vector<RemoveRow> removes;
    std::optional<uint32_t> trainingEntry;
    int trainingLine = 0;
    bool present = false;
};
AppearFile ParseFile(std::string_view text, const std::string& shown, const std::string& mod, std::vector<ReportLine>& report);
AppearFile CollectFile(const std::filesystem::path& modFolder, const std::string& mod, std::vector<ReportLine>& report);

// The plan over the live item entries and the stage registry (unknown stages or items are warnings and dropped).
Plan BuildPlan(const items::Plan& items, const registry::Set& set, const std::vector<AppearFile>& files,
               std::vector<ReportLine>& report);
Plan& Live();

// The pairs of a list (count clamped to the capacity) in a table buffer of kTableBytes, and their write (the count and
// the pairs, the slots past the count zeroed).
struct Pair {
    uint32_t type = 0;
    float weight = 0.0f;
    friend bool operator==(const Pair& a, const Pair& b) { return a.type == b.type && a.weight == b.weight; }
};
uint32_t EntryCount(const uint8_t* table);
std::vector<Pair> ReadList(const uint8_t* table, uint32_t entry, uint32_t list);
void WriteList(uint8_t* table, uint32_t entry, uint32_t list, const std::vector<Pair>& pairs);

// L10 on one stage's table (entries 0-2). `hook` (may be empty) is the item.appear point for each list of each edited
// entry, after the plan's rows; it may change the pairs (more than the capacity are cut with a refusal line). Returns
// the lines: "change: ..." for what changed, "refused: ..." for what did not fit. `stage` the stage id, `stageText` its
// string id for the lines.
struct ApplyResult {
    std::vector<std::string> changes;
    std::vector<std::string> refusals;
    bool changed = false;
};
using ListHook = std::function<void(uint32_t entry, uint32_t list, std::vector<Pair>& pairs)>;
ApplyResult Apply(const Plan& plan, int32_t stage, const std::string& stageText, uint8_t* table, const ListHook& hook = {});

// "entry 0 A 0x101A 0.30 0x1007 0.35 0x1000 0.35" (none: "entry 0 A none").
std::string ListText(const uint8_t* table, uint32_t entry, uint32_t list);

// ---- the game side (item_appear_guest.cpp) ----

// The runtime wraps ("runtime:item-spawn", always; mods::Boot before the freeze): StageTable::SetData 80129AA8 (L10,
// item.appear), StageItemDrop::SetDropLevel 800BC40C (item.drop_level, [training] items), UpdateItemOdds 800BC150
// (item.odds_blend), SpawnItem 800BCD80 and StageObj::Create 800D1F70 (item.spawning / item.spawned; the item probe's
// create lines through the observer), StageObj::PickWeightedDrop 800C6728 (item.can_spawn), and item.contents through
// item behaviour's SpawnContents wrap (mods/item_behaviour.h SetContentsHook). With OPGA_TEST_ITEM_PROBE they log
// "[item-probe] appear: edit ...", "drop level: ...", "odds blend: ...", "spawner: drop <type> at (x, y, z) point <n>
// pair <p> object <obj> = 1" / "spawner: no drop ...", "can spawn: ...", "contents: ...", "spawn: ...".
void Attach();
// Refusals (a full list) as report lines, once each (mods::Boot: the runtime report).
void SetReportSink(std::function<void(ReportLine)> sink);
// Called after every StageObj::Create with the desc's type and position (read before the call) and the result, in the
// order added (P240: the item probe's create lines and the contact force of mods/test_forces.h); one added twice is
// called once.
using CreateObserver = void (*)(uint32_t descType, float x, float y, float z, uint32_t object);
void AddCreateObserver(CreateObserver observer);
// The item probe's dump at its anchor: "appear: table <addr> stage <id> entries <n> index <i>", then "appear: entry <e>
// <L> ..." for entries 0-3, lists A, B, C.
std::vector<std::string> DumpLines();

}  // namespace mods::item_appear
