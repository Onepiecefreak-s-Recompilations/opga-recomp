#pragma once

// Appended item and hazard types (mod system phase 9 step 6, docs/mod-system-phase9.md L7, RQ1-RQ3, step 6; design 12.8
// item 4). Every item and hazard a mod adds (mods/item_content.h, ids 0x1300-0x1FFF) gets, before the first guest
// instruction (mods::FillTableCopies):
//
//   - a type record behind the 117 built-in ones of the relocated item.type_records copy, in id order: its base's
//     record with +0x08 the new id, +0x0C the category, +0x1C the model key and +0x3C the motion key when the item
//     brings its own files (else the base's, or those of `model = "vanilla:<item>"`), +0x14 bit 0x400000 clear
//     (RebaseResourceIndices 8012629C adds the item banks' bases 0x176 / 0x174 to keys without it);
//   - its base's hit-type rows (word 0 = the base id, in table order) behind the 225 of the relocated item.hit_types
//     copy, with word 0 the new id; when the content names `attacks`, the row's attack-data records (+0x14 count, +0x18
//     pointer, 0x50 bytes each) are copied to mod RAM and the record `set` gets the content's `damage` (s16 +0x10),
//     `type` (word 0), `reaction` (word 1) and hit type (word 2: the status's, or `hit_type`);
//   - the count spaces of the keys `item` (the appended records: LoadStageTable's count 80126040 = 0x75 + n) and
//     `hit_type` (the appended rows: GetTypeCount 80124800 and the end word 801260A0 = 225 + m), registry::CountSpace;
//   - the provider item.find_hit_type on StageObjType::FindInfo 801248EC (internal, runtime tier): for a type of this
//     plan, the n-th of its appended rows (n counted from 0; n past the rows gives the first, as the game's pass 2), the
//     base body for every other type (RQ1: the game's pass 1 scans exactly 225 rows and a miss returns row 224);
//   - in every stage pack of oga2.apf that carries the vanilla item set (a 0x21 model entry with key 3 = 0x1000, the
//     barrel: 62 of the 64 stage/*_0.pac, not db5_a, not dbg5_0), one 0x21 entry "x<id>.gmf" (key 2 = the model key,
//     key 3 = the id) per item with a model file and one 0x22 entry "x<id>_00.gaf" (key 2 = the motion key) per item
//     with a motion file, after the last file entry (so after the pack's obj_typ; mods/archive_compose.h ApfItemModel).
//
// Model keys 0x29-0x2F and motion keys 9-0x1F, in id order (the only keys inside what ReleaseStageData 8012BA74 frees
// per stage that no pack uses; vault entities/battle-items "Item models in the stage packs"): an eighth model or a
// 24th motion is refused with a report error and the item keeps its base's.
//
// No mod adds an item: nothing is written, the words stay vanilla and the provider runs the base body.

#include "mods/archive_compose.h"
#include "mods/item_content.h"
#include "mods/registry.h"
#include "mods/report.h"
#include "mods/tables.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mods::item_types {

inline constexpr uint32_t kRecordStride = 0xD0, kRowStride = 0x8C, kAttackStride = 0x50;
inline constexpr uint32_t kVanillaRecords = 117, kVanillaRows = 225;
inline constexpr uint32_t kFirstModelKey = 0x29, kLastModelKey = 0x2F;
inline constexpr uint32_t kFirstMotionKey = 9, kLastMotionKey = 0x1F;
inline constexpr uint32_t kBarrel = 0x1000;            // the pack test: a model entry of the barrel
inline constexpr uint32_t kRebasedFlag = 0x400000;     // record +0x14: the indices are absolute

// One appended type.
struct Type {
    registry::Kind kind = registry::Kind::Item;
    uint32_t id = 0;
    std::string stringId, mod;
    uint32_t category = 0;
    uint32_t base = 0;                 // the base's type id
    std::string baseStringId;
    std::optional<uint32_t> modelFrom;      // model = "vanilla:<item>": that type's record gives +0x1C / +0x3C
    std::string modelFromStringId;
    int32_t modelKey = -1;             // assigned (0x29-0x2F); -1: the base's (or modelFrom's)
    int32_t motionKey = -1;            // assigned (9-0x1F); -1: the base's (or modelFrom's)
    std::string model, motion;         // as written
    std::filesystem::path modelHost, motionHost;
    std::vector<items::Attack> attacks;
    std::vector<std::optional<uint32_t>> attackHitTypes;
    // Written by Write (FillTableCopies).
    uint32_t record = 0;               // the record's address in the copy; 0: not written
    std::vector<uint32_t> rows;        // the appended rows' addresses, in order
    uint32_t attackCopies = 0;         // attack-data arrays copied to mod RAM
    std::string problem;               // why it has no record / rows
};

struct Plan {
    std::vector<Type> types;           // by id
    bool written = false;              // Write ran
    uint32_t rows = 0;                 // the appended hit-type rows (known after Write)
    const Type* Find(uint32_t id) const;
    // The rows (as counted so far) of each key: item = types with a record (every type before Write), hit_type = rows.
    registry::CountSpaces Spaces() const;
};

// The appended types of the live item plan: every added item and hazard, in id order, with model and motion keys.
// Refusals (a model or motion past the free keys) are report errors; an edit of a vanilla entry's model, motion or
// attacks is a warning (step 6 appends added types only).
Plan BuildPlan(const items::Plan& items, std::vector<ReportLine>& report);
Plan& Live();

// The entry name of a type's model / motion in the stage packs: "x1302.gmf", "x1302_00.gaf".
std::string ModelEntryName(uint32_t id);
std::string MotionEntryName(uint32_t id);

// The stage-pack entries of the plan by adding mod (mods/archive_compose.h ApfSource::itemModels).
std::map<std::string, std::vector<ApfItemModel>> ArchiveModels(const Plan& plan);

// ---- the rows (pure, on byte buffers; big-endian words) ----

// The appended record of `type` from its base's record (0xD0 bytes) and the record of modelFrom (or nullptr).
std::vector<uint8_t> MakeRecord(const uint8_t* baseRecord, const uint8_t* modelFromRecord, const Type& type);
// Applies the content's attacks to a copy of one row's attack-data array (count x 0x50 bytes). Problems (a set past the
// array) go to `problems`.
void ApplyAttacks(std::vector<uint8_t>& attackData, uint32_t count, const Type& type, std::vector<std::string>& problems);

// Writes the records and rows into the relocated copies (`records` = item.type_records, `rows` = item.hit_types) from
// the vanilla rows the copies hold; `allocate(size, what)` gives mod RAM for the attack arrays (0: none). Fills the
// plan's record / rows. Returns the log lines; problems as report errors.
using Allocate = std::function<uint32_t(uint32_t size, const std::string& what)>;
std::vector<std::string> Write(Plan& plan, tables::GuestMemory& memory, uint32_t records, uint32_t recordCapacity,
                               uint32_t rows, uint32_t rowCapacity, const Allocate& allocate, std::vector<ReportLine>& lines);

// The report's "Items" rows.
std::vector<ItemTypeRow> Rows(const Plan& plan);

// ---- guest (mods/item_types_guest.cpp) ----

// Attaches the item.find_hit_type provider on FindInfo 801248EC (before the Hook Hub freezes, mods::Boot); it answers
// only the types of Live() and runs the base body for the rest.
void Attach();
// The n-th row of `type` among the appended ones (the provider's answer), or nullopt for a type without rows.
std::optional<uint32_t> FindRow(const Plan& plan, uint32_t type, uint32_t n);

}  // namespace mods::item_types
