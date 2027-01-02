// The extended record (runtime/include/mods/extended_record.h; docs/mod-system-phase4.md G13, G16 and step 5): the
// blocks, the routing of the accessors and the mirrors of the whole-record functions. The sites and the boot glue are
// in extended_record_sites.cpp.
#include "mods/extended_record.h"
#include "mods/sanitiser.h"

#include "memory.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>

namespace mods::extended_record {

// Address order. The id register: r3, but UnlockTreasurePage(kind, id) takes it in r4.
const Accessor kAccessors[] = {
    {0x80073FF8u, "UnlockTreasurePage", Array::Progress, 4, Handler::UnlockTreasurePage},
    {0x800748F0u, "SetBelonging", Array::Progress, 3, Handler::Rebase},
    {0x80074990u, "GetBelongingState", Array::Progress, 3, Handler::Rebase},
    {0x800749E0u, "MarkCostumeArtSeen", Array::Progress, 3, Handler::Rebase},
    {0x80074A90u, "GetCostumeArtState", Array::Progress, 3, Handler::Rebase},
    {0x80074B54u, "GetBestArenaRank", Array::Results, 3, Handler::Rebase},
    {0x80074B68u, "SetBestArenaRank", Array::Results, 3, Handler::Rebase},
    {0x80074BA0u, "GetArenaClearCount", Array::Results, 3, Handler::Rebase},
    {0x80074BB4u, "AddArenaClearCount", Array::Results, 3, Handler::Rebase},
    {0x80074C8Cu, "UpdateBestComboDamage", Array::Results, 3, Handler::Rebase},
    {0x80074CD4u, "UpdateBestComboHits", Array::Results, 3, Handler::Rebase},
    {0x80074D1Cu, "CountCharasWithTime", Array::Results, 3, Handler::CountCharasWithTime},
    {0x80074DC4u, "UpdateBestTime", Array::Results, 3, Handler::Rebase},
    {0x80074EF8u, "SetAllTechniquesUsed", Array::Results, 3, Handler::Rebase},
    {0x80075870u, "SetStageState", Array::Stage, 3, Handler::Rebase},
    {0x800758FCu, "GetStageState", Array::Stage, 3, Handler::Rebase},
    {0x8007592Cu, "CountSupportBattle", Array::Support, 3, Handler::Rebase},
    {0x80075A04u, "GetSupportBattleCount", Array::Support, 3, Handler::Rebase},
    {0x80075A18u, "SetSupportOwnerState", Array::Support, 3, Handler::Rebase},
    {0x80075AA8u, "GetSupportOwnerState", Array::Support, 3, Handler::Rebase},
    {0x80075ABCu, "SetJoinedCrew", Array::Progress, 3, Handler::Rebase},
    {0x80075AE4u, "HasJoinedCrew", Array::Progress, 3, Handler::Rebase},
    {0x80075B04u, "GetExperience", Array::Progress, 3, Handler::Rebase},
    {0x80075B18u, "SetExperience", Array::Progress, 3, Handler::Rebase},
    {0x80075B2Cu, "GetCharaStat", Array::Progress, 3, Handler::Rebase},
    {0x80075B44u, "SetCharaStat", Array::Progress, 3, Handler::Rebase},
    {0x80075B5Cu, "SetCostumeOwned", Array::Progress, 3, Handler::Rebase},
    {0x80075BFCu, "SetCharaState", Array::Progress, 3, Handler::Rebase},
    {0x80075C8Cu, "CopyCharaTreasureData", Array::Progress, 3, Handler::CopyCharaTreasureData},
    {0x80075DBCu, "GetCharaState", Array::Progress, 3, Handler::Rebase},
};
const size_t kAccessorCount = sizeof(kAccessors) / sizeof(kAccessors[0]);

namespace {

// Progress row fields (vault entities/save-record "Progress per character").
constexpr uint32_t kProgressCostumes = 0x4u;  // the owned costume bits (SetCostumeOwned 80075B5C)
constexpr uint32_t kProgressState = 0x8u;
constexpr uint32_t kProgressTreasure = 0x18u;  // five words, kinds 0-4 of UnlockTreasurePage
constexpr uint32_t kProgressCostumeArt = 0x28u;
constexpr uint32_t kProgressCostumeArtOwned = 0x2Cu;
constexpr uint32_t kProgressCostumeArtSeen = 0x2Eu;
constexpr uint32_t kResultsHasTime = 0x35u;
constexpr uint32_t kResultsArenaRank = 0x44u;
constexpr uint32_t kTreasureEntries = 0x20BCu;  // 3 x {id, state}; id 2 = Gallery
constexpr uint32_t kStateHidden = 3u;
constexpr uint32_t kStateNotOwned = 4u;
constexpr uint8_t kArenaRankStart = 99u;

struct State {
    Config config;
    std::array<uint32_t, kBlockCount> records{};  // the record of each block; 0 = free
    bool defaultsKnown = false;
    std::map<size_t, std::array<std::vector<uint8_t>, kArrayCount>> defaults;  // by entry index
    bool rebasing = false;
    uint32_t real = 0;
    Stats stats;
    std::set<std::pair<uint32_t, uint32_t>> callers;  // (accessor, lr)
    std::set<std::tuple<uint32_t, uint32_t, uint32_t>> tracedIds;
    std::vector<std::string> callerLines;
    std::set<uint32_t> droppedKinds;
};

State& S() {
    static State state;
    return state;
}

bool Trace() {
    static const bool trace = [] {
        const char* value = std::getenv("OPGA_TRACE_RECORD");
        return value != nullptr && value[0] == '1';
    }();
    return trace;
}

void LogLine(const std::string& line) {
    std::fprintf(stderr, "%s\n", line.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t value, int digits = 8) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%0*X", digits, value);
    return text;
}

bool StateOpen(uint32_t state) { return state == 0 || state == 1; }

void Copy(uint32_t to, uint32_t from, uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) Memory::Write8(to + i, Memory::Read8(from + i));
}

void Fill(uint32_t to, uint8_t value, uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) Memory::Write8(to + i, value);
}

std::vector<uint8_t> ReadBytes(uint32_t from, uint32_t size) {
    std::vector<uint8_t> bytes(size);
    for (uint32_t i = 0; i < size; ++i) bytes[i] = Memory::Read8(from + i);
    return bytes;
}

void WriteBytes(uint32_t to, const std::vector<uint8_t>& bytes) {
    for (uint32_t i = 0; i < bytes.size(); ++i) Memory::Write8(to + i, bytes[i]);
}

void Put32(std::vector<uint8_t>& row, uint32_t offset, uint32_t value) {
    row[offset] = static_cast<uint8_t>(value >> 24);
    row[offset + 1] = static_cast<uint8_t>(value >> 16);
    row[offset + 2] = static_cast<uint8_t>(value >> 8);
    row[offset + 3] = static_cast<uint8_t>(value);
}

uint32_t LiveOf(size_t slot) { return S().config.region + static_cast<uint32_t>(slot) * kBlockSize; }
uint32_t CompareOf(size_t slot) { return LiveOf(slot) + kCopySize; }
uint32_t ShadowOf() { return S().config.region + kBlockCount * kBlockSize; }

bool Active() { return S().config.region != 0; }

const EntryInfo* EntryOf(Key key, uint32_t id, size_t* index = nullptr) {
    const std::vector<EntryInfo>& entries = S().config.entries;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].key == key && entries[i].id == id) {
            if (index) *index = i;
            return &entries[i];
        }
    }
    return nullptr;
}

// The row of an id no entry has: zeros with the state hidden (8.3 R5m), a Treasure page not owned, an Arena rank of 99.
std::vector<uint8_t> BlankRow(Array array, uint32_t id) {
    const ArrayInfo& info = kArrays[static_cast<size_t>(array)];
    std::vector<uint8_t> row(info.stride, 0);
    switch (array) {
    case Array::Results: row[kResultsArenaRank] = kArenaRankStart; break;
    case Array::Progress:
        Put32(row, 0, id);
        Put32(row, kProgressState, kStateHidden);
        for (uint32_t k = 0; k < 5; ++k) Put32(row, kProgressTreasure + 4 * k, kStateNotOwned);
        break;
    case Array::Support:
        Put32(row, 0, id);
        Put32(row, 4, kStateHidden);
        Put32(row, 8, kStateHidden);
        break;
    case Array::Stage: Put32(row, 0, kStateHidden); break;
    }
    return row;
}

// An entry's default row: its base's row of the vanilla defaults in `record` (when the record has that row), its own
// id, and the state hidden while the entry is not visible.
std::vector<uint8_t> EntryDefault(const EntryInfo& entry, Array array, uint32_t record) {
    const ArrayInfo& info = kArrays[static_cast<size_t>(array)];
    std::vector<uint8_t> row;
    const bool fromBase = record != 0 && entry.base >= 0 && static_cast<uint64_t>(entry.base) < info.vanillaRows;
    if (fromBase) {
        row = ReadBytes(record + info.offset + info.stride * static_cast<uint32_t>(entry.base), info.stride);
    } else {
        row = BlankRow(array, entry.id);
        if (entry.visible) {
            if (array == Array::Progress) Put32(row, kProgressState, 0);
            if (array == Array::Support) { Put32(row, 4, 0); Put32(row, 8, 0); }
            if (array == Array::Stage) Put32(row, 0, 0);
        }
    }
    switch (array) {
    case Array::Results: break;
    case Array::Progress:
        Put32(row, 0, entry.id);
        if (entry.visible && entry.defaultState >= 0) Put32(row, kProgressState, static_cast<uint32_t>(entry.defaultState));
        if (entry.costumesOwned) row[kProgressCostumes] = *entry.costumesOwned;  // phase 6 step 3
        if (!entry.visible) Put32(row, kProgressState, kStateHidden);
        break;
    case Array::Support:
        Put32(row, 0, entry.id);
        // Phase 9 step 16: a visible support's [unlock] default (mods/support_content.h) in both state words.
        if (entry.visible && entry.defaultState >= 0) {
            Put32(row, 4, static_cast<uint32_t>(entry.defaultState));
            Put32(row, 8, static_cast<uint32_t>(entry.defaultState));
        }
        if (!entry.visible) { Put32(row, 4, kStateHidden); Put32(row, 8, kStateHidden); }
        break;
    case Array::Stage:
        if (!entry.visible) Put32(row, 0, kStateHidden);
        break;
    }
    return row;
}

void BuildDefaults(uint32_t record) {
    State& s = S();
    s.defaults.clear();
    for (size_t i = 0; i < s.config.entries.size(); ++i) {
        const EntryInfo& entry = s.config.entries[i];
        for (size_t a = 0; a < kArrayCount; ++a) {
            if (kArrays[a].key != entry.key) continue;
            s.defaults[i][a] = EntryDefault(entry, static_cast<Array>(a), record);
        }
    }
    s.defaultsKnown = true;
}

// Every routed row of a copy: an entry's default, else the blank row.
void WriteDefaults(uint32_t copy) {
    State& s = S();
    for (size_t a = 0; a < kArrayCount; ++a) {
        const ArrayInfo& info = kArrays[a];
        const size_t key = static_cast<size_t>(info.key);
        if (!s.config.routed[key]) continue;
        for (uint32_t id = kFirstRouted[key]; id < kRows; ++id) {
            size_t index = 0;
            const EntryInfo* entry = EntryOf(info.key, id, &index);
            std::vector<uint8_t> row;
            if (entry != nullptr) {
                auto found = s.defaults.find(index);
                row = found != s.defaults.end() && !found->second[a].empty() ? found->second[a]
                                                                             : EntryDefault(*entry, static_cast<Array>(a), 0);
            } else {
                row = BlankRow(static_cast<Array>(a), id);
            }
            WriteBytes(RowAddress(copy, static_cast<Array>(a), id), row);
        }
    }
}

// The block of `record`, taking a free one the first time a record is seen.
std::optional<size_t> SlotOf(uint32_t record, bool add) {
    State& s = S();
    if (record == 0 || !Active()) return std::nullopt;
    for (size_t i = 0; i < kBlockCount; ++i) {
        if (s.records[i] == record) return i;
    }
    if (!add) return std::nullopt;
    for (size_t i = 0; i < kBlockCount; ++i) {
        if (s.records[i] != 0) continue;
        if (!Memory::Contains(LiveOf(i), kBlockSize)) return std::nullopt;
        s.records[i] = record;
        Fill(LiveOf(i), 0, kBlockSize);
        WriteDefaults(LiveOf(i));
        WriteDefaults(CompareOf(i));
        LogLine("[mods] extended record: block " + Hex(LiveOf(i)) + " +" + Hex(kBlockSize, 1) + " (live, compare copy) for record " + Hex(record));
        return i;
    }
    return std::nullopt;
}

uint32_t RealRecord() {
    const State& s = S();
    return s.rebasing ? s.real : Memory::Read32(kCurrentRecord);
}

// Runs `next` with *(r13-0x77B0) = pointer, the rebase of a routed call.
void WithPointer(uint32_t pointer, uint32_t real, CpuContext* cpu, SiteEntry next) {
    State& s = S();
    const uint32_t saved = Memory::Read32(kCurrentRecord);
    const bool wasRebasing = s.rebasing;
    const uint32_t wasReal = s.real;
    s.rebasing = true;
    s.real = real;
    Memory::Write32(kCurrentRecord, pointer);
    next(cpu);
    Memory::Write32(kCurrentRecord, saved);
    s.rebasing = wasRebasing;
    s.real = wasReal;
}

// Runs `next` on the real record: inside a rebase, the real pointer goes back for the call.
void OnReal(CpuContext* cpu, SiteEntry next) {
    State& s = S();
    if (!s.rebasing) {
        next(cpu);
        return;
    }
    const uint32_t saved = Memory::Read32(kCurrentRecord);
    const uint32_t real = s.real;
    s.rebasing = false;
    Memory::Write32(kCurrentRecord, real);
    next(cpu);
    Memory::Write32(kCurrentRecord, saved);
    s.rebasing = true;
    s.real = real;
}

void NoteCaller(const Accessor& accessor, uint32_t id, uint32_t lr, uint32_t record, uint32_t row) {
    State& s = S();
    const bool first = s.callers.insert({accessor.address, lr}).second;
    const bool traced = Trace() && s.tracedIds.insert({accessor.address, lr, id}).second;
    if (!first && !traced) return;
    std::string line = std::string(accessor.name) + " " + Hex(id, 2) + " from " + Hex(lr);
    if (first) s.callerLines.push_back(line);
    LogLine("[mods] extended record: " + line + " -> record " + Hex(record) + " row " + Hex(row) +
            (first ? " (first routed call from there)" : ""));
}

void DropNotice(uint32_t kind, uint32_t id) {
    State& s = S();
    ++s.stats.noticesDropped;
    if (!s.droppedKinds.insert(kind).second) return;
    LogLine("[mods] extended record: OnUnlock kind " + Hex(kind, 2) + " of id " + Hex(id, 2) +
            " queues no notice (an extended id's notices come with record.unlock_notice, phase 6; logged once per kind)");
}

// The key whose id OnUnlock(kind, id) takes, from the arguments its callers pass ^[inferred]: character for 0
// (SetCharaState), 1 (SetCostumeOwned), 0xF / 0x10 / 0x12 / 0x14 (UnlockTreasurePage kinds 2, 1, 3, 4); support for
// 2 (SetSupportOwnerState) and 3 (CountSupportBattle); stage for 4 (SetStageState). SetAllTechniquesUsed 80074EF8 (kind 5)
// and UpdateBestTime 80074DC4 (kind 6) pass the character id too (or r4,r3,r3 at 80074F28 / 80074ED0), but OnUnlock has
// no case for 5 or 6 and queues nothing, so the base body runs. The other kinds take no registry id.
bool KindKey(uint32_t kind, Key& key) {
    switch (kind) {
    case 0x0: case 0x1: case 0xF: case 0x10: case 0x12: case 0x14: key = Key::Character; return true;
    case 0x2: case 0x3: key = Key::Support; return true;
    case 0x4: key = Key::Stage; return true;
    default: return false;
    }
}

// UnlockTreasurePage(4, id) for a routed id: the Treasure menu's Gallery entry of the real record, then the
// extended row's Costume Art page (80074188-8007425C).
void UnlockCostumeArt(CpuContext* cpu, uint32_t real, uint32_t row, uint32_t id) {
    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t entry = real + kTreasureEntries + 8 * i;
        if (Memory::Read32(entry) != 2) continue;
        if (!StateOpen(Memory::Read32(entry + 4))) Memory::Write32(entry + 4, 0);
        break;
    }
    if (!StateOpen(Memory::Read32(row + kProgressCostumeArt))) Memory::Write32(row + kProgressCostumeArt, 1);
    const uint16_t owned = Memory::Read16(row + kProgressCostumeArtOwned);
    if (owned == 0) {
        Memory::Write16(row + kProgressCostumeArtOwned, 0xFFFF);
        Memory::Write16(row + kProgressCostumeArtSeen, 0);
        DropNotice(0x14, id);
    }
    cpu->gpr[3] = owned;
}

bool EntryRowsDiffer(size_t slot) {
    const State& s = S();
    for (const EntryInfo& entry : s.config.entries) {
        for (size_t a = 0; a < kArrayCount; ++a) {
            if (kArrays[a].key != entry.key) continue;
            const uint32_t live = RowAddress(LiveOf(slot), static_cast<Array>(a), entry.id);
            const uint32_t compare = RowAddress(CompareOf(slot), static_cast<Array>(a), entry.id);
            for (uint32_t i = 0; i < kArrays[a].stride; ++i) {
                if (Memory::Read8(live + i) != Memory::Read8(compare + i)) return true;
            }
        }
    }
    return false;
}

}  // namespace

const char* KeyName(Key key) {
    switch (key) {
    case Key::Character: return "character";
    case Key::Support: return "support";
    case Key::Stage: return "stage";
    }
    return "?";
}

void Configure(Config config) {
    State& s = S();
    s.config = std::move(config);
    bool any = false;
    for (bool routed : s.config.routed) any = any || routed;
    if (!any) s.config.region = 0;
    s.records = {};
    s.defaultsKnown = false;
    s.defaults.clear();
    s.rebasing = false;
    s.real = 0;
}

const Config& Current() { return S().config; }

bool Routed(Key key, uint32_t id) {
    const State& s = S();
    const size_t k = static_cast<size_t>(key);
    return s.config.region != 0 && s.config.routed[k] && id >= kFirstRouted[k] && id < kRows;
}

std::optional<BlockView> BlockOf(uint32_t record) {
    const std::optional<size_t> slot = SlotOf(record, false);
    if (!slot) return std::nullopt;
    return BlockView{record, LiveOf(*slot), CompareOf(*slot)};
}

uint32_t RowAddress(uint32_t copy, Array array, uint32_t id) {
    const ArrayInfo& info = kArrays[static_cast<size_t>(array)];
    return copy + info.section + info.stride * id;
}

void RunAccessor(const Accessor& accessor, CpuContext* cpu, SiteEntry next) {
    State& s = S();
    const ArrayInfo& info = kArrays[static_cast<size_t>(accessor.array)];
    if (accessor.handler == Handler::CountCharasWithTime) {
        OnReal(cpu, next);
        if (!Routed(Key::Character, kFirstRouted[0])) return;
        const std::optional<size_t> slot = SlotOf(RealRecord(), true);
        if (!slot) return;
        uint32_t extra = 0;
        for (const EntryInfo& entry : s.config.entries) {
            if (entry.key != Key::Character) continue;
            if (Memory::Read8(RowAddress(LiveOf(*slot), Array::Results, entry.id) + kResultsHasTime) != 0) ++extra;
        }
        cpu->gpr[3] += extra;
        return;
    }
    const uint32_t id = cpu->gpr[accessor.idRegister];
    bool routed = Routed(info.key, id);
    if (routed && accessor.handler == Handler::UnlockTreasurePage && cpu->gpr[3] > 4) routed = false;  // no id used
    if (routed && accessor.handler == Handler::CopyCharaTreasureData && id >= kShadowIds) routed = false;
    if (!routed) {
        ++s.stats.passedThrough;
        OnReal(cpu, next);
        return;
    }
    const uint32_t real = RealRecord();
    const std::optional<size_t> slot = SlotOf(real, true);
    if (!slot) {
        ++s.stats.unknownRecord;
        OnReal(cpu, next);
        return;
    }
    ++s.stats.routed;
    const uint32_t live = LiveOf(*slot);
    const uint32_t row = RowAddress(live, accessor.array, id);
    NoteCaller(accessor, id, cpu->lr, real, row);
    switch (accessor.handler) {
    case Handler::UnlockTreasurePage:
        if (cpu->gpr[3] == 4) {
            UnlockCostumeArt(cpu, real, row, id);
            return;
        }
        [[fallthrough]];
    case Handler::Rebase:
        WithPointer(live + info.section - info.offset, real, cpu, next);
        return;
    case Handler::CopyCharaTreasureData: {
        const uint32_t shadow = ShadowOf();
        const ArrayInfo& results = kArrays[static_cast<size_t>(Array::Results)];
        const ArrayInfo& progress = kArrays[static_cast<size_t>(Array::Progress)];
        Copy(shadow + results.offset + results.stride * id, RowAddress(live, Array::Results, id), results.stride);
        Copy(shadow + progress.offset + progress.stride * id, RowAddress(live, Array::Progress, id), progress.stride);
        WithPointer(shadow, real, cpu, next);
        return;
    }
    case Handler::CountCharasWithTime: return;  // above
    }
}

void RunOnUnlock(CpuContext* cpu, SiteEntry next) {
    const uint32_t kind = cpu->gpr[3], id = cpu->gpr[4];
    Key key;
    if (KindKey(kind, key) && Routed(key, id)) {
        DropNotice(kind, id);
        return;
    }
    OnReal(cpu, next);
}

void RunSnapshotRecord(CpuContext* cpu, SiteEntry next) {
    OnReal(cpu, next);
    if (!Active()) return;
    // SnapshotRecord ends with SelectRecord(0): the current record is record 0; record 1 is the other known one.
    const uint32_t record0 = Memory::Read32(kCurrentRecord);
    const std::optional<size_t> from = SlotOf(record0, true);
    if (!from) return;
    for (size_t i = 0; i < kBlockCount; ++i) {
        if (i == *from || S().records[i] == 0) continue;
        Copy(LiveOf(i), LiveOf(*from), kCopySize);
    }
}

void RunHasUnsavedChanges(CpuContext* cpu, SiteEntry next) {
    OnReal(cpu, next);
    if (!Active() || cpu->gpr[3] != 0) return;
    const std::optional<size_t> slot = SlotOf(Memory::Read32(kCurrentRecord), true);
    if (slot && EntryRowsDiffer(*slot)) cpu->gpr[3] = 1;
}

void RunRefreshCompareCopy(CpuContext* cpu, SiteEntry next) {
    OnReal(cpu, next);
    if (!Active()) return;
    const std::optional<size_t> slot = SlotOf(Memory::Read32(kCurrentRecord), true);
    if (slot) Copy(CompareOf(*slot), LiveOf(*slot), kCopySize);
}

void RunLoadSave(CpuContext* cpu, SiteEntry next, void (*loaded)(CpuContext*, uint32_t)) {
    const uint32_t buffer = cpu->gpr[3];
    const bool accepted = Memory::Contains(buffer, 4) && Memory::Read32(buffer) == kRecordSize;
    // The record the buffer goes to: the current one at entry. LoadSaveKeepSound 800763B8 selects record 0 before it
    // returns (li r3,0 / bl SelectRecord 8006EEF8 at 800764F4, then the compare copy of record 0), so a load into
    // record 1 (UpdateFlow 8007BE34-8007BE44) leaves record 0 current.
    const uint32_t record = RealRecord();
    OnReal(cpu, next);
    if (!accepted) return;
    // Load repair (G15): a foreign value in an id field of the loaded record, with or without mods.
    sanitiser::Repair(record);
    save_store::Store& store = save_store::Live();
    const save_store::Image* image = store.Enabled() ? store.Loaded() : nullptr;
    if (Active()) {
        const size_t applied = ApplyImage(record, image, store.ModsOn());
        sanitiser::Restore(record, image, store.ModsOn(), store.LoadedSum());
        ++S().stats.loads;
        const std::string folder = store.LoadedFolderName();
        LogLine("[mods] extended record: record " + Hex(record) + " loaded; " + std::to_string(applied) +
                " entr" + (applied == 1 ? "y" : "ies") + " from the mod save store" +
                (folder.empty() ? std::string(" (no card file read or written yet)") : " " + folder) +
                (image && !image->exists ? " (no store yet)" : ""));
    }
    if (loaded) loaded(cpu, record);
}

void RunInitDefaults(CpuContext* cpu, SiteEntry next) {
    const uint32_t record = cpu->gpr[3];
    OnReal(cpu, next);
    if (!Active()) return;
    const std::optional<size_t> slot = SlotOf(record, true);
    if (!slot) return;
    // The defaults of the added entries come from the first record InitDefaults fills (record 0 at PrjRoot::Create,
    // the current one then; the second call writes some fields through the current-record pointer).
    if (!S().defaultsKnown) BuildDefaults(record);
    WriteDefaults(LiveOf(*slot));
    ++S().stats.defaults;
}

void RunCreateSaveBuffer(CpuContext* cpu, SiteEntry next) {
    OnReal(cpu, next);
    // The card copy (r3, 0x23F0 bytes of the current record) gets vanilla values in its id fields; the live record keeps
    // its own (G15). With no extended id and no foreign value this changes nothing.
    std::map<std::string, std::vector<save_store::SanitisedField>> sanitised = sanitiser::Sanitise(cpu->gpr[3]);
    save_store::Store& store = save_store::Live();
    if (!store.Enabled()) return;
    std::map<std::string, save_store::ModData> entries;
    if (Active()) entries = SnapshotEntries(Memory::Read32(kCurrentRecord));
    for (auto& [mod, fields] : sanitised) entries[mod].sanitised = std::move(fields);
    store.Snapshot(std::move(entries));
    ++S().stats.snapshots;
}

std::map<std::string, save_store::ModData> SnapshotEntries(uint32_t record) {
    std::map<std::string, save_store::ModData> out;
    const std::optional<size_t> slot = SlotOf(record, true);
    if (!slot) return out;
    for (const EntryInfo& entry : S().config.entries) {
        save_store::EntryData data;
        data.registry = KeyName(entry.key);
        for (size_t a = 0; a < kArrayCount; ++a) {
            if (kArrays[a].key != entry.key) continue;
            data.blocks[kArrays[a].name] = ReadBytes(RowAddress(LiveOf(*slot), static_cast<Array>(a), entry.id), kArrays[a].stride);
        }
        out[entry.mod].entries[entry.stringId] = std::move(data);
    }
    return out;
}

size_t ApplyImage(uint32_t record, const save_store::Image* image, const std::vector<std::string>& modsOn) {
    const std::optional<size_t> slot = SlotOf(record, true);
    if (!slot) return 0;
    WriteDefaults(LiveOf(*slot));
    if (image == nullptr) return 0;
    size_t applied = 0;
    for (const EntryInfo& entry : S().config.entries) {
        if (std::find(modsOn.begin(), modsOn.end(), entry.mod) == modsOn.end()) continue;
        const auto mod = image->mods.find(entry.mod);
        if (mod == image->mods.end()) continue;
        const auto found = mod->second.entries.find(entry.stringId);
        if (found == mod->second.entries.end() || found->second.registry != KeyName(entry.key)) continue;
        bool any = false;
        for (size_t a = 0; a < kArrayCount; ++a) {
            if (kArrays[a].key != entry.key) continue;
            const auto block = found->second.blocks.find(kArrays[a].name);
            if (block == found->second.blocks.end() || block->second.size() != kArrays[a].stride) continue;
            std::vector<uint8_t> row = block->second;
            // The id word is the entry's id of this installation (a store read elsewhere may hold another).
            if (a == static_cast<size_t>(Array::Progress) || a == static_cast<size_t>(Array::Support)) Put32(row, 0, entry.id);
            WriteBytes(RowAddress(LiveOf(*slot), static_cast<Array>(a), entry.id), row);
            any = true;
        }
        if (any) ++applied;
    }
    return applied;
}

Stats CurrentStats() { return S().stats; }

std::vector<std::string> RoutedCallers() { return S().callerLines; }

void ResetForTests() {
    Configure({});
    State& s = S();
    s.stats = Stats{};
    s.callers.clear();
    s.tracedIds.clear();
    s.callerLines.clear();
    s.droppedKinds.clear();
}

}  // namespace mods::extended_record
