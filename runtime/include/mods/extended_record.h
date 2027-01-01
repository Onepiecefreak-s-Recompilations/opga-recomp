#pragma once

// The extended record (docs/mod-system-design.md 8.3 "The save record is the exception", A.17 record.route /
// record.mirror; docs/mod-system-phase4.md G13, G16 and step 5): the rows of extended ids of the save record's per-id
// arrays, outside the 0x2218-byte record that goes to the memory card.
//
// The record is a heap block reached only through the SDA word *(r13-0x77B0) (0x803F85F0), so no table row can move
// its arrays (vault entities/save-record "Id sites (R5e)"). The accessors bound almost nothing: an extended index would
// read or write another field that goes to the card. So each accessor is a wrap site (projects/opga/sites.toml, users
// runtime:extended-record, runtime/src/mods/extended_record_sites.cpp) whose handler sends a routed index here and
// runs the base body for every other one.
//
// Routed ids. A key is routed only while its registry has an entry a mod added (character, support, stage; phase 4
// adds no special games, captains or battle types). Then every id from the key's first non-vanilla row up to 0xFF is
// routed: character 0x18 (the 24 rows), support 0x36 (54 rows), stage 0x40 (the first extended id; 0x14-0x3F stay the
// base body: GetStageState answers 0x2B-0x2D itself and no phase-4 loop reaches the rest). Gap ids (0x18-0x1F, the
// widened loops of step 4 reach them) get "hidden" rows. With no added entry nothing is routed and every handler is
// the base body alone, so a game without mod content runs as before.
//
// The blocks. One block per guest record (record 0 and record 1, told apart by their address: the two records
// InitDefaults 80076610 receives at PrjRoot::Create), each a live copy and a compare copy (the record's own is at
// +0x2218). A copy holds, for ids 0-0xFF, the results rows (0x48, record +0x4), the progress rows (0x34, +0xD08), the
// support rows (0x10, +0x11E8) and the stage state words (4, +0x1548) in the record's row layout; only routed ids are
// used. The region lies in mod RAM (owner runtime:extended-record), because the base bodies run on it.
//
// Routing (G13, RQ2 answered by the translated bodies, generated/build_shards): every routed accessor but three reads
// the record pointer, then one array at pointer + offset + stride x id, and calls nothing but OnUnlock 80076F2C and
// UnlockTreasurePage 80073FF8 (both wrapped too). So its handler stores into *(r13-0x77B0) a base B with
// B + offset + stride x id = the extended row, runs the base body and restores the word ("rebase"). A wrap reached
// while a rebase is active takes the real record from the rebase (nested calls: SetBelonging -> UnlockTreasurePage),
// and a wrap that is not routed runs its base body on the real record pointer and then puts B back (OnUnlock of a
// kind it has no registry key for: kinds 5 / 6 get the character id from SetAllTechniquesUsed / UpdateBestTime and
// queue nothing). The three handlers:
//   - CountCharasWithTime 80074D1C (the unrolled 24-row count): the base count plus the added characters whose
//     results +0x35 is set;
//   - CopyCharaTreasureData 80075C8C (two arrays): its base body runs on a shadow record in mod RAM that holds the
//     id's two extended rows at their record offsets;
//   - UnlockTreasurePage 80073FF8(kind, id): kinds 0-3 rebase (one progress field and an OnUnlock); kind 4 also opens the
//     Treasure menu's Gallery entry (record +0x20BC, which a rebase cannot reach): C++ on the real record's entry and
//     the extended row; kind 5 and the rest do not use the id (base body).
// The G16 guard on OnUnlock 80076F2C(kind, id): a routed id of the kind's key (character: kinds 0, 1, 0xF, 0x10, 0x12,
// 0x14; support: 2, 3; stage: 4, from the callers' arguments ^[inferred]) queues no notice and runs nothing (the
// provider record.unlock_notice comes with phase 6); it is logged once per kind.
//
// Mirrors (record.mirror): SnapshotRecord 8007607C copies the live block of record 0 to record 1's;
// HasUnsavedChanges 800760D8 also answers 1 when an entry's rows differ between record 0's live and compare copies;
// RefreshCompareCopy 800761E8 copies record 0's live block to its compare copy; LoadSave 8007621C /
// LoadSaveKeepSound 800763B8 (record.loaded) reset the live rows of the current record to the defaults and apply the
// mod save store's image (mods/save_store.h) when the base body accepted the buffer (size word 0x2218);
// InitDefaults 80076610(record) writes the default rows: an added entry gets its base's rows of the vanilla defaults
// (the first InitDefaults, of record 0 at boot), its own id and state 3 (hidden) while it is not visible; an id no entry
// has gets zero rows with state 3 (8.3 R5m). RestoreAdventureSlots 80076010 copies captain slots only, which the
// extended record does not hold in phase 4 (no captain registry): not wrapped.
// record.sanitise: CreateSaveBuffer 80076554 runs the field sanitiser (mods/sanitiser.h) on the card copy its base body
// returned and takes the store's pending snapshot with the sanitised fields. record.loaded also repairs the loaded
// record's id fields and restores the sanitised ones (mods/sanitiser.h, step 6).

#include "guest_abi/cpu_context.h"
#include "mods/save_store.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mods::extended_record {

using SiteEntry = void (*)(CpuContext*);

inline constexpr uint32_t kCurrentRecord = 0x803F85F0u;  // *(r13-0x77B0), PrjRecord::GetCurrent 80076ED0
inline constexpr uint32_t kRecordSize = 0x2218u;
inline constexpr uint32_t kRows = 0x100u;  // ids 0-0xFF in every copy

enum class Key : uint8_t { Character = 0, Support = 1, Stage = 2 };
inline constexpr size_t kKeyCount = 3;
const char* KeyName(Key key);  // "character", "support", "stage"

enum class Array : uint8_t { Results = 0, Progress = 1, Support = 2, Stage = 3 };
inline constexpr size_t kArrayCount = 4;

struct ArrayInfo {
    const char* name;     // the store's block name
    Key key;
    uint32_t offset;      // record offset of row 0
    uint32_t stride;      // row size
    uint32_t vanillaRows; // rows in the record
    uint32_t section;     // offset of the array in a copy
};
inline constexpr ArrayInfo kArrays[kArrayCount] = {
    {"results", Key::Character, 0x4u, 0x48u, 24u, 0x0000u},
    {"progress", Key::Character, 0xD08u, 0x34u, 24u, 0x4800u},
    {"support", Key::Support, 0x11E8u, 0x10u, 54u, 0x7C00u},
    {"stage", Key::Stage, 0x1548u, 0x4u, 20u, 0x8C00u},
};
inline constexpr uint32_t kCopySize = 0x9000u;          // the four sections of 0x100 rows
inline constexpr uint32_t kBlockSize = 2u * kCopySize;  // live, then compare
inline constexpr uint32_t kBlockCount = 2u;             // record 0 and record 1
// CopyCharaTreasureData's shadow record: ids below 0x80 need up to +0xD08 + 0x34 x 0x80 = 0x2708 (the results row ends by
// +0x4 + 0x48 x 0x80 = 0x2404; the two rows of one id overlap only for ids 0xA3-0xA9).
inline constexpr uint32_t kShadowSize = 0x2800u;
inline constexpr uint32_t kShadowIds = 0x80u;
inline constexpr uint32_t kRegionSize = kBlockCount * kBlockSize + kShadowSize;
// The first routed id of each key (the rows the record has; stage: the first extended id).
inline constexpr std::array<uint32_t, kKeyCount> kFirstRouted = {0x18u, 0x36u, 0x40u};

// How a routed accessor runs.
enum class Handler : uint8_t { Rebase, UnlockTreasurePage, CountCharasWithTime, CopyCharaTreasureData };

struct Accessor {
    uint32_t address;
    const char* name;  // "HasJoinedCrew"
    Array array;
    uint8_t idRegister;
    Handler handler;
};
// The routed accessors, in address order (the wrap rows of sites.toml with users runtime:extended-record, less the
// mirrors, CreateSaveBuffer and OnUnlock).
extern const Accessor kAccessors[];
extern const size_t kAccessorCount;

// One added entry the extended record holds.
struct EntryInfo {
    Key key = Key::Character;
    uint32_t id = 0;
    std::string stringId;  // "registry-probe:probe"
    std::string mod;
    int64_t base = -1;     // vanilla id, -1 none
    bool visible = false;
    int64_t saveFallback = -1;  // the vanilla id the card gets in a record field (mods/sanitiser.h); -1: the field's empty value
    int64_t defaultState = -1;  // phase 6 step 2: a fighter's [unlock] default (0 open, 2 locked, 3 hidden) while visible; -1: the rule above
    // Phase 6 step 3 (mods/costumes.h): the default of the progress row's owned-costume byte (+4) of an extended fighter
    // with costumes of its own (the slots whose condition is "owned"); nullopt: the base's byte.
    std::optional<uint8_t> costumesOwned;
};

struct Config {
    uint32_t region = 0;                  // guest address of kRegionSize bytes; 0: nothing is routed
    std::array<bool, kKeyCount> routed{};  // a key whose registry has an added entry
    std::vector<EntryInfo> entries;
};

// Resets the blocks (their records are learnt again) and the default rows.
void Configure(Config config);
const Config& Current();
bool Routed(Key key, uint32_t id);

// The address of a row in a copy (live or compare) of the block of `record`; nullopt for a record not seen yet.
struct BlockView {
    uint32_t record = 0;
    uint32_t live = 0;
    uint32_t compare = 0;
};
std::optional<BlockView> BlockOf(uint32_t record);
uint32_t RowAddress(uint32_t copy, Array array, uint32_t id);

// The handlers, with the layer under them (HookHub::Next in the product, a fake in the tests).
void RunAccessor(const Accessor& accessor, CpuContext* cpu, SiteEntry next);
void RunOnUnlock(CpuContext* cpu, SiteEntry next);
void RunSnapshotRecord(CpuContext* cpu, SiteEntry next);
void RunHasUnsavedChanges(CpuContext* cpu, SiteEntry next);
void RunRefreshCompareCopy(CpuContext* cpu, SiteEntry next);
// LoadSave and LoadSaveKeepSound; `loaded` runs after the store's image was applied (the test probe).
// Every accepted load repairs the id fields (with or without mods), then applies the store's image and restores.
// `record`: the record the buffer went to (the current one at entry; LoadSaveKeepSound selects record 0 on its way out).
void RunLoadSave(CpuContext* cpu, SiteEntry next, void (*loaded)(CpuContext*, uint32_t record) = nullptr);
void RunInitDefaults(CpuContext* cpu, SiteEntry next);
void RunCreateSaveBuffer(CpuContext* cpu, SiteEntry next);

// The live rows of every entry of `record` by mod, as the store keeps them.
std::map<std::string, save_store::ModData> SnapshotEntries(uint32_t record);
// Resets the live rows of `record` to the defaults, then applies the entries of the mods that are on (`image` may be
// null). Returns the entries applied.
size_t ApplyImage(uint32_t record, const save_store::Image* image, const std::vector<std::string>& modsOn);

// What the handlers did, for the probes and the tests.
struct Stats {
    uint64_t routed = 0;          // routed accessor calls
    uint64_t passedThrough = 0;   // accessor calls with a vanilla id
    uint64_t unknownRecord = 0;   // routed ids on a record pointer that is no known record (base body)
    uint64_t noticesDropped = 0;  // OnUnlock calls of a routed id
    uint64_t loads = 0, snapshots = 0, defaults = 0;
};
Stats CurrentStats();
// One line per (accessor, caller) of a routed call, the first time: "HasJoinedCrew 0x18 from 0x80191994".
std::vector<std::string> RoutedCallers();

// Tests: forget everything (Configure({}) and the statistics).
void ResetForTests();

// The product's glue (extended_record_sites.cpp). Attach: the runtime-tier handlers of the 38 wrap sites (mods::Boot,
// before HookHub::Freeze) and the card bridge's file observer. ConfigureForBoot: after the registries are planned, the
// routed keys and entries of registry::Live(), the region in mod RAM when a key is routed, and the save store
// (`userData` empty: no store; `modsOn`: the folder mods that are on, in load order).
//
// Test switch OPGA_TEST_RECORD_PROBE (tests only): "1" calls, through the game's dispatcher, SetCharaState(0x20, 1),
// SetExperience(0x20, 1234) and SetStageState(0x40, 1) (the setters take an "open" flag: 1 gives state 0, 0 gives
// state 4) before the first card task copies the record (the boot load's
// CreateSaveBuffer: the first scene change comes only after quick start's new save), then the getters and HasJoinedCrew
// 0x17-0x21, and logs "[mods] record probe (set): ..."; "read" logs the getters after the first record.loaded
// ("[mods] record probe (loaded): ..."). OPGA_TRACE_RECORD=1 logs every routed (accessor, caller, id) once.
// OPGA_TEST_RECORD_INJECT and OPGA_TEST_RECORD_DUMP (tests only, step 6): see extended_record_sites.cpp.
void Attach();
void ConfigureForBoot(const std::filesystem::path& userData, const std::vector<std::string>& modsOn);

}  // namespace mods::extended_record
