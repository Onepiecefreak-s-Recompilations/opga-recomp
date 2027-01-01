// The extended record and the mod save store (runtime/include/mods/extended_record.h, mods/save_store.h;
// docs/mod-system-phase4.md step 5) on two fake records in guest memory, with fake base bodies that do what the
// translated accessors do (read *(r13-0x77B0), then one row at pointer + offset + stride x id):
//   - every routed accessor with a vanilla id (the base body on the record: record bytes change) and an extended id
//     (only the extended row changes, the record bytes stay equal; the pointer word is restored);
//   - UnlockTreasurePage kinds 0-3 (rebase), 4 (the Gallery entry of the real record and the extended row), 5 (base);
//     CountCharasWithTime; CopyCharaTreasureData's shadow; a nested call (SetBelonging -> UnlockTreasurePage); the
//     OnUnlock guard, and a call that is not routed inside a rebase running on the real record;
//   - the record 0 / 1 choice; every mirror; the defaults (an entry from its base, a gap id hidden);
//   - the store: the text round trip, a commit and its read, an interrupted commit (the old files stay), a newer format
//     (read-only, nothing written), a missing mod (its file kept and not loaded), a snapshot dropped on a failed write,
//     no mods (nothing written), and the round trip through LoadSave.
#include "memory.h"
#include "mods/extended_record.h"
#include "mods/save_store.h"
#include "system_bridge.h"
#include "hle/audio/ax_internal.h"

#include "test_temp_dir.h"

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

namespace er = mods::extended_record;
namespace ss = mods::save_store;
namespace fs = std::filesystem;

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

constexpr uint32_t kRecord0 = 0x80100000u;  // each 0x4430 bytes: the record, then its compare copy
constexpr uint32_t kRecord1 = 0x80110000u;
constexpr uint32_t kAllocation = 0x4430u;
constexpr uint32_t kRegion = 0x80300000u;
constexpr uint32_t kBuffer = 0x80200000u;   // a card buffer for LoadSave
constexpr uint32_t kOut = 0x80210000u;      // CopyCharaTreasureData's out block
constexpr uint32_t kCharacter = 0x20u, kSupport = 0x40u, kStage = 0x40u;

std::vector<uint8_t> Bytes(uint32_t address, uint32_t size) {
    std::vector<uint8_t> out(size);
    for (uint32_t i = 0; i < size; ++i) out[i] = Memory::Read8(address + i);
    return out;
}

void Zero(uint32_t address, uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) Memory::Write8(address + i, 0);
}

er::Config TestConfig() {
    er::Config config;
    config.region = kRegion;
    config.routed = {true, true, true};
    config.entries = {
        {er::Key::Character, kCharacter, "probe:probe", "probe", 0, false},
        {er::Key::Support, kSupport, "probe:helper", "probe", 1, false},
        {er::Key::Stage, kStage, "probe:arena", "probe", 2, false},
    };
    return config;
}

// Vanilla defaults in record 0 for the bases: progress row 0 (id 0, state 0, experience 77), support row 1 (id 1,
// states 0 / 0), stage word 2 = 0; results row 0 rank 99.
void WriteVanillaDefaults(uint32_t record) {
    Zero(record, kAllocation);
    Memory::Write32(record, er::kRecordSize);
    for (uint32_t c = 0; c < 24; ++c) {
        Memory::Write32(record + 0xD08 + 0x34 * c, c);
        Memory::Write8(record + 0x4 + 0x48 * c + 0x44, 99);
    }
    Memory::Write32(record + 0xD08 + 0x14, 77);
    for (uint32_t s = 0; s < 54; ++s) Memory::Write32(record + 0x11E8 + 0x10 * s, s);
    // Treasure entries: {0, 0}, {1, 2}, {2, 2}.
    Memory::Write32(record + 0x20BC, 0);
    Memory::Write32(record + 0x20C0, 0);
    Memory::Write32(record + 0x20C4, 1);
    Memory::Write32(record + 0x20C8, 2);
    Memory::Write32(record + 0x20CC, 2);
    Memory::Write32(record + 0x20D0, 2);
}

// ---- fake base bodies ----

const er::Accessor* g_accessor = nullptr;
uint32_t g_calls = 0;
uint32_t g_pointerSeen = 0;

// A routed-accessor body: one byte at pointer + offset + stride x id + 1.
void FakeRowWrite(CpuContext* cpu) {
    ++g_calls;
    const er::ArrayInfo& info = er::kArrays[static_cast<size_t>(g_accessor->array)];
    const uint32_t pointer = Memory::Read32(er::kCurrentRecord);
    g_pointerSeen = pointer;
    const uint32_t id = cpu->gpr[g_accessor->idRegister];
    Memory::Write8(pointer + info.offset + info.stride * id + 1, 0xA5);
    cpu->gpr[3] = 0x55;
}

void FakeNoop(CpuContext*) {
    ++g_calls;
    g_pointerSeen = Memory::Read32(er::kCurrentRecord);
}

void FakeCount(CpuContext* cpu) {
    ++g_calls;
    cpu->gpr[3] = 3;
}

// CopyCharaTreasureData: out +0 = the progress row's experience, +4 = the results row's best damage (+0x38).
void FakeCopyTreasure(CpuContext* cpu) {
    ++g_calls;
    const uint32_t pointer = Memory::Read32(er::kCurrentRecord), id = cpu->gpr[3], out = cpu->gpr[4];
    Memory::Write32(out, Memory::Read32(pointer + 0xD08 + 0x34 * id + 0x14));
    Memory::Write16(out + 4, Memory::Read16(pointer + 0x4 + 0x48 * id + 0x38));
}

// OnUnlock's body: notes the pointer it ran on.
uint32_t g_unlockCalls = 0, g_unlockPointer = 0;
void FakeOnUnlock(CpuContext*) {
    ++g_unlockCalls;
    g_unlockPointer = Memory::Read32(er::kCurrentRecord);
}

// UnlockTreasurePage kinds 0-3: field +0x18 + 4 x kind of the progress row := 1, then OnUnlock(kind + 0x10, id).
void FakeUnlockTreasurePage(CpuContext* cpu) {
    ++g_calls;
    const uint32_t kind = cpu->gpr[3], id = cpu->gpr[4];
    const uint32_t pointer = Memory::Read32(er::kCurrentRecord);
    g_pointerSeen = pointer;
    if (kind > 3) return;
    Memory::Write32(pointer + 0xD08 + 0x34 * id + 0x18 + 4 * kind, 1);
    CpuContext unlock = *cpu;
    unlock.gpr[3] = 0x10 + kind;
    unlock.gpr[4] = id;
    er::RunOnUnlock(&unlock, &FakeOnUnlock);
}

// SetBelonging: bit 0 of the progress row's +0x30, then UnlockTreasurePage(1, id) (nested), then a read back.
uint32_t g_nestedPointer = 0;
void FakeSetBelonging(CpuContext* cpu) {
    ++g_calls;
    const uint32_t id = cpu->gpr[3];
    const uint32_t pointer = Memory::Read32(er::kCurrentRecord);
    CpuContext nested = *cpu;
    nested.gpr[3] = 1;
    nested.gpr[4] = id;
    er::RunAccessor(er::kAccessors[0], &nested, &FakeUnlockTreasurePage);
    g_nestedPointer = g_pointerSeen;
    Check(Memory::Read32(er::kCurrentRecord) == pointer, "nested: the pointer word is the outer rebase's again");
    Memory::Write16(pointer + 0xD08 + 0x34 * id + 0x30, 1);
}

// SnapshotRecord / HasUnsavedChanges / RefreshCompareCopy end with SelectRecord(0).
void FakeSelectRecord0(CpuContext* cpu) {
    ++g_calls;
    Memory::Write32(er::kCurrentRecord, kRecord0);
    cpu->gpr[3] = 0;
}

void FakeInitDefaults(CpuContext* cpu) {
    ++g_calls;
    WriteVanillaDefaults(cpu->gpr[3]);
}

void FakeLoadSave(CpuContext*) { ++g_calls; }

CpuContext Cpu(std::initializer_list<uint32_t> args) {
    CpuContext cpu{};
    uint32_t r = 3;
    for (uint32_t a : args) cpu.gpr[r++] = a;
    cpu.lr = 0x80191994u;
    return cpu;
}

uint32_t IdFor(er::Key key) { return key == er::Key::Character ? kCharacter : key == er::Key::Support ? kSupport : kStage; }

void Setup() {
    er::ResetForTests();
    ss::Live().Reset();
    WriteVanillaDefaults(kRecord0);
    WriteVanillaDefaults(kRecord1);
    Zero(kRegion, er::kRegionSize);
    er::Configure(TestConfig());
    Memory::Write32(er::kCurrentRecord, kRecord0);
    // PrjRoot::Create: InitDefaults of record 0, then record 1.
    CpuContext a = Cpu({kRecord0});
    er::RunInitDefaults(&a, &FakeInitDefaults);
    CpuContext b = Cpu({kRecord1});
    er::RunInitDefaults(&b, &FakeInitDefaults);
}

// ---- tests ----

void Accessors() {
    Setup();
    for (size_t i = 0; i < er::kAccessorCount; ++i) {
        const er::Accessor& accessor = er::kAccessors[i];
        if (accessor.handler != er::Handler::Rebase) continue;
        g_accessor = &accessor;
        const er::ArrayInfo& info = er::kArrays[static_cast<size_t>(accessor.array)];
        // A vanilla id: the base body on the record.
        Memory::Write32(er::kCurrentRecord, kRecord0);
        const std::vector<uint8_t> before = Bytes(kRecord0, kAllocation);
        const std::vector<uint8_t> blockBefore = Bytes(kRegion, er::kRegionSize);
        CpuContext vanilla = Cpu({1});
        er::RunAccessor(accessor, &vanilla, &FakeRowWrite);
        Check(Memory::Read8(kRecord0 + info.offset + info.stride * 1 + 1) == 0xA5,
              std::string(accessor.name) + ": a vanilla id writes the record");
        Check(Bytes(kRegion, er::kRegionSize) == blockBefore, std::string(accessor.name) + ": a vanilla id leaves the blocks");
        Check(g_pointerSeen == kRecord0, std::string(accessor.name) + ": a vanilla id runs on the record pointer");
        // An extended id: only the extended row.
        const std::vector<uint8_t> after = Bytes(kRecord0, kAllocation);
        const uint32_t id = IdFor(info.key);
        CpuContext extended = Cpu({id});
        er::RunAccessor(accessor, &extended, &FakeRowWrite);
        const std::optional<er::BlockView> block = er::BlockOf(kRecord0);
        Check(block.has_value(), "record 0 has a block");
        if (!block) return;
        Check(Bytes(kRecord0, kAllocation) == after, std::string(accessor.name) + ": an extended id leaves the record bytes");
        Check(Memory::Read8(er::RowAddress(block->live, accessor.array, id) + 1) == 0xA5,
              std::string(accessor.name) + ": an extended id writes its extended row");
        Check(Memory::Read32(er::kCurrentRecord) == kRecord0, std::string(accessor.name) + ": the pointer word is restored");
        Check(extended.gpr[3] == 0x55, std::string(accessor.name) + ": the base body's result comes back");
        (void)before;
    }
    // A gap id (0x18) of the characters is routed to a hidden row: HasJoinedCrew reads +0x32 of the gap row.
    const er::Accessor* hasJoined = nullptr;
    for (size_t i = 0; i < er::kAccessorCount; ++i) {
        if (std::string(er::kAccessors[i].name) == "HasJoinedCrew") hasJoined = &er::kAccessors[i];
    }
    Check(hasJoined != nullptr && hasJoined->address == 0x80075AE4u, "HasJoinedCrew is a routed accessor at 80075AE4");
    Check(er::Routed(er::Key::Character, 0x18) && er::Routed(er::Key::Character, 0x20) && !er::Routed(er::Key::Character, 0x17),
          "characters are routed from 0x18");
    Check(er::Routed(er::Key::Support, 0x36) && !er::Routed(er::Key::Support, 0x35), "supports are routed from 0x36");
    Check(er::Routed(er::Key::Stage, 0x40) && !er::Routed(er::Key::Stage, 0x2B) && !er::Routed(er::Key::Stage, 0x3F),
          "stages are routed from 0x40 (0x2B-0x2D stay GetStageState's own answers)");
    Check(!er::Routed(er::Key::Character, 0x100) && !er::Routed(er::Key::Character, 0xFFFFFFFFu), "ids from 0x100 stay the base body");
}

void SpecialHandlers() {
    Setup();
    const std::optional<er::BlockView> block = er::BlockOf(kRecord0);
    Check(block.has_value(), "record 0 has a block");
    if (!block) return;
    const er::Accessor& unlock = er::kAccessors[0];
    Check(std::string(unlock.name) == "UnlockTreasurePage" && unlock.idRegister == 4, "UnlockTreasurePage takes its id in r4");
    // Kind 0-3 rebase; the nested OnUnlock of an extended id runs nothing.
    g_unlockCalls = 0;
    CpuContext k2 = Cpu({2, kCharacter});
    er::RunAccessor(unlock, &k2, &FakeUnlockTreasurePage);
    const uint32_t row = er::RowAddress(block->live, er::Array::Progress, kCharacter);
    Check(Memory::Read32(row + 0x20) == 1, "UnlockTreasurePage(2, 0x20) opens the extended row's voice page");
    Check(g_unlockCalls == 0, "OnUnlock(0x12, 0x20) queues no notice");
    // Kind 4: the Gallery entry of the real record and the extended row (its Costume Art page not owned: 4).
    Memory::Write32(row + 0x28, 4);
    CpuContext k4 = Cpu({4, kCharacter});
    g_calls = 0;
    er::RunAccessor(unlock, &k4, &FakeUnlockTreasurePage);
    Check(g_calls == 0, "UnlockTreasurePage(4, 0x20) runs in C++, not the base body");
    Check(Memory::Read32(kRecord0 + 0x20D0) == 0, "kind 4 opens the Gallery entry of the real record");
    Check(Memory::Read32(kRecord0 + 0x20C8) == 2, "kind 4 leaves the Music entry");
    Check(Memory::Read32(row + 0x28) == 1 && Memory::Read16(row + 0x2C) == 0xFFFF && Memory::Read16(row + 0x2E) == 0,
          "kind 4 owns the extended row's Costume Art");
    Check(k4.gpr[3] == 0, "kind 4 returns the old owned halfword");
    // Kind 5 does not use the id: the base body.
    CpuContext k5 = Cpu({5, kCharacter});
    g_calls = 0;
    er::RunAccessor(unlock, &k5, &FakeUnlockTreasurePage);
    Check(g_calls == 1 && g_pointerSeen == kRecord0, "kind 5 runs the base body on the record");
    // A vanilla id of kind 1 runs on the record and its OnUnlock too.
    g_unlockCalls = 0;
    CpuContext vanilla = Cpu({1, 3});
    er::RunAccessor(unlock, &vanilla, &FakeUnlockTreasurePage);
    Check(Memory::Read32(kRecord0 + 0xD08 + 0x34 * 3 + 0x1C) == 1 && g_unlockCalls == 1, "a vanilla id unlocks on the record");

    // CountCharasWithTime: the base count plus the added characters with a time; a gap row does not count.
    const er::Accessor* count = nullptr;
    const er::Accessor* copy = nullptr;
    const er::Accessor* belonging = nullptr;
    for (size_t i = 0; i < er::kAccessorCount; ++i) {
        if (er::kAccessors[i].handler == er::Handler::CountCharasWithTime) count = &er::kAccessors[i];
        if (er::kAccessors[i].handler == er::Handler::CopyCharaTreasureData) copy = &er::kAccessors[i];
        if (std::string(er::kAccessors[i].name) == "SetBelonging") belonging = &er::kAccessors[i];
    }
    Memory::Write8(er::RowAddress(block->live, er::Array::Results, 0x19) + 0x35, 1);
    CpuContext c = Cpu({});
    er::RunAccessor(*count, &c, &FakeCount);
    Check(c.gpr[3] == 3, "CountCharasWithTime: an entry without a time and a gap row add nothing");
    Memory::Write8(er::RowAddress(block->live, er::Array::Results, kCharacter) + 0x35, 1);
    c = Cpu({});
    er::RunAccessor(*count, &c, &FakeCount);
    Check(c.gpr[3] == 4, "CountCharasWithTime: the base count + 1");

    // CopyCharaTreasureData: the shadow holds both extended rows at their record offsets.
    Memory::Write32(row + 0x14, 1234);
    Memory::Write16(er::RowAddress(block->live, er::Array::Results, kCharacter) + 0x38, 4321);
    const std::vector<uint8_t> record = Bytes(kRecord0, kAllocation);
    CpuContext t = Cpu({kCharacter, kOut});
    er::RunAccessor(*copy, &t, &FakeCopyTreasure);
    Check(Memory::Read32(kOut) == 1234 && Memory::Read16(kOut + 4) == 4321, "CopyCharaTreasureData reads the extended rows");
    Check(Bytes(kRecord0, kAllocation) == record && Memory::Read32(er::kCurrentRecord) == kRecord0,
          "CopyCharaTreasureData leaves the record and the pointer");
    t = Cpu({2, kOut});
    er::RunAccessor(*copy, &t, &FakeCopyTreasure);
    Check(Memory::Read32(kOut) == 0, "CopyCharaTreasureData of a vanilla id reads the record");

    // A nested routed call (SetBelonging -> UnlockTreasurePage) rebases on the same block; the pointer comes back.
    CpuContext nested = Cpu({kCharacter, 0, 1});
    er::RunAccessor(*belonging, &nested, &FakeSetBelonging);
    Check(Memory::Read32(row + 0x1C) == 1 && Memory::Read16(row + 0x30) == 1, "nested: both writes land in the extended row");
    Check(g_nestedPointer == block->live + er::kArrays[1].section - er::kArrays[1].offset, "nested: the inner call runs on the same base");
    Check(Memory::Read32(er::kCurrentRecord) == kRecord0, "nested: the pointer word is the record again");

    // OnUnlock: an extended id runs nothing; a vanilla id and a kind without a registry id run on the real record even
    // inside a rebase.
    g_unlockCalls = 0;
    CpuContext u = Cpu({0, kCharacter});
    er::RunOnUnlock(&u, &FakeOnUnlock);
    CpuContext s3 = Cpu({3, kSupport});
    er::RunOnUnlock(&s3, &FakeOnUnlock);
    CpuContext st = Cpu({4, kStage});
    er::RunOnUnlock(&st, &FakeOnUnlock);
    Check(g_unlockCalls == 0, "OnUnlock of extended character, support and stage ids queues nothing");
    CpuContext v = Cpu({0, 5});
    er::RunOnUnlock(&v, &FakeOnUnlock);
    CpuContext k = Cpu({7, kCharacter});  // CPU action 0x20: not a registry id
    er::RunOnUnlock(&k, &FakeOnUnlock);
    Check(g_unlockCalls == 2 && g_unlockPointer == kRecord0, "OnUnlock of a vanilla id and of kind 7 run their base body");
    Check(er::CurrentStats().noticesDropped >= 4, "the dropped notices are counted");
}

void RecordChoice() {
    Setup();
    g_accessor = &er::kAccessors[22];  // GetExperience
    Check(std::string(g_accessor->name) == "GetExperience", "kAccessors[22] is GetExperience");
    Memory::Write32(er::kCurrentRecord, kRecord1);
    CpuContext a = Cpu({kCharacter});
    er::RunAccessor(*g_accessor, &a, &FakeRowWrite);
    const std::optional<er::BlockView> b0 = er::BlockOf(kRecord0), b1 = er::BlockOf(kRecord1);
    Check(b0 && b1 && b0->live != b1->live, "records 0 and 1 have blocks of their own");
    if (!b0 || !b1) return;
    Check(Memory::Read8(er::RowAddress(b1->live, er::Array::Progress, kCharacter) + 1) == 0xA5, "record 1's call writes block 1");
    Check(Memory::Read8(er::RowAddress(b0->live, er::Array::Progress, kCharacter) + 1) != 0xA5, "record 1's call leaves block 0");
    Check(Memory::Read32(er::kCurrentRecord) == kRecord1, "the pointer word is record 1 again");
    Memory::Write32(er::kCurrentRecord, 0x80120000u);  // neither record: a third one takes no block (two only)
    CpuContext c = Cpu({kCharacter});
    const uint64_t unknown = er::CurrentStats().unknownRecord;
    er::RunAccessor(*g_accessor, &c, &FakeRowWrite);
    Check(er::CurrentStats().unknownRecord == unknown + 1 && g_pointerSeen == 0x80120000u,
          "a third record pointer runs the base body");
    Memory::Write32(er::kCurrentRecord, kRecord0);
}

void Mirrors() {
    Setup();
    const std::optional<er::BlockView> b0 = er::BlockOf(kRecord0), b1 = er::BlockOf(kRecord1);
    Check(b0 && b1, "both records have blocks after InitDefaults");
    if (!b0 || !b1) return;
    // Defaults: the character from Luffy's row (experience 77), its own id, hidden; a gap id hidden, no crew.
    const uint32_t row = er::RowAddress(b0->live, er::Array::Progress, kCharacter);
    Check(Memory::Read32(row) == kCharacter && Memory::Read32(row + 8) == 3 && Memory::Read32(row + 0x14) == 77,
          "the entry's defaults: id 0x20, state 3, the base's experience");
    const uint32_t gap = er::RowAddress(b0->live, er::Array::Progress, 0x18);
    Check(Memory::Read32(gap) == 0x18 && Memory::Read32(gap + 8) == 3 && Memory::Read8(gap + 0x32) == 0, "a gap id is hidden");
    Check(Memory::Read8(er::RowAddress(b0->live, er::Array::Results, kCharacter) + 0x44) == 99, "the base's Arena rank 99");
    const uint32_t support = er::RowAddress(b0->live, er::Array::Support, kSupport);
    Check(Memory::Read32(support) == kSupport && Memory::Read32(support + 4) == 3 && Memory::Read32(support + 8) == 3,
          "the support's defaults: its id, hidden");
    Check(Memory::Read32(er::RowAddress(b0->live, er::Array::Stage, kStage)) == 3, "the stage's default: hidden");

    // HasUnsavedChanges: a change only in the extended record counts; RefreshCompareCopy clears it.
    CpuContext refresh = Cpu({});
    er::RunRefreshCompareCopy(&refresh, &FakeSelectRecord0);
    CpuContext has = Cpu({});
    er::RunHasUnsavedChanges(&has, &FakeSelectRecord0);
    Check(has.gpr[3] == 0, "no change after the refresh");
    Memory::Write32(row + 0x14, 500);
    has = Cpu({});
    er::RunHasUnsavedChanges(&has, &FakeSelectRecord0);
    Check(has.gpr[3] == 1, "a change only in the extended record counts as unsaved");
    Check(Memory::Read32(er::RowAddress(b0->compare, er::Array::Progress, kCharacter) + 0x14) == 77, "the compare copy kept 77");
    refresh = Cpu({});
    er::RunRefreshCompareCopy(&refresh, &FakeSelectRecord0);
    Check(Memory::Read32(er::RowAddress(b0->compare, er::Array::Progress, kCharacter) + 0x14) == 500, "the refresh copies the row");

    // SnapshotRecord: record 0's block to record 1's.
    CpuContext snap = Cpu({});
    Memory::Write32(er::kCurrentRecord, kRecord1);
    er::RunSnapshotRecord(&snap, &FakeSelectRecord0);
    Check(Memory::Read32(er::RowAddress(b1->live, er::Array::Progress, kCharacter) + 0x14) == 500, "the snapshot copies record 0's rows");

    // InitDefaults again (a soft reset of record 0): back to the defaults.
    CpuContext init = Cpu({kRecord0});
    er::RunInitDefaults(&init, &FakeInitDefaults);
    Check(Memory::Read32(row + 0x14) == 77, "InitDefaults resets the extended rows");
}

// ---- the store ----

fs::path TempRoot(const char* name) {
    const fs::path root = test::RunTempDir("opga_extended_record_tests") / name;
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    return root;
}

std::string ReadText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void WriteText(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << text;
}

constexpr const char* kStem = "AF-GOQE-ONE PIECE_GRAND ADVENTURE";

std::vector<uint8_t> CardData(uint32_t sum) {
    std::vector<uint8_t> data(0x6000, 0);
    std::memcpy(data.data() + ss::kDataGanb, "GANB", 4);
    data[ss::kDataSum] = static_cast<uint8_t>(sum >> 24);
    data[ss::kDataSum + 1] = static_cast<uint8_t>(sum >> 16);
    data[ss::kDataSum + 2] = static_cast<uint8_t>(sum >> 8);
    data[ss::kDataSum + 3] = static_cast<uint8_t>(sum);
    data[ss::kDataRecordSize + 2] = 0x22;
    data[ss::kDataRecordSize + 3] = 0x18;
    return data;
}

ss::CardEvent Event(int chan, const std::vector<uint8_t>& data, int32_t result) {
    ss::CardEvent event;
    event.chan = chan;
    event.stem = kStem;
    event.data = data.data();
    event.length = static_cast<uint32_t>(data.size());
    event.offset = 0;
    event.result = result;
    return event;
}

ss::ModData SampleMod() {
    ss::ModData data;
    ss::EntryData entry;
    entry.registry = "character";
    entry.blocks["progress"] = std::vector<uint8_t>(0x34, 0x11);
    entry.blocks["results"] = std::vector<uint8_t>(0x48, 0x22);
    data.entries["probe:probe"] = entry;
    data.costumes["probe:gear"] = true;
    data.save["wins"] = 3.0;
    data.save["name \"x\""] = std::string("line\nwith \\ quote \"");
    data.save["flag"] = false;
    data.save["ratio"] = 0.125;
    data.cardSum = 0x2D499;
    return data;
}

void StoreText() {
    const ss::ModData data = SampleMod();
    const std::string text = ss::RenderMod("probe", data);
    ss::ModData back;
    std::string error;
    bool newer = false;
    Check(ss::ParseMod(text, back, error, newer), "a rendered mod file parses: " + error);
    Check(back.entries == data.entries && back.costumes == data.costumes && back.save == data.save && back.cardSum == data.cardSum,
          "the mod file round trip");
    Check(ss::RenderMod("probe", back) == text, "the mod file text is canonical");
    ss::Stamp stamp;
    Check(ss::ParseStore(ss::RenderStore({0x2D499, 0x2218}, {"probe"}), stamp, error, newer) && stamp == ss::Stamp{0x2D499, 0x2218},
          "the store file round trip");
    Check(!ss::ParseMod("[format]\nversion = 2\n", back, error, newer) && newer, "a newer mod file format is refused");
    Check(!ss::ParseMod("[format\n", back, error, newer) && !newer, "a mod file that is not TOML is refused");
}

void StoreCommit() {
    const fs::path root = TempRoot("commit");
    const fs::path folder = ss::Folder(root, 0, kStem);
    Check(folder == root / "USA" / "ModSaves" / "Card A" / kStem, "the store folder is USA/ModSaves/Card A/<stem>");
    ss::Image image;
    image.mods["probe"] = SampleMod();
    std::string error;
    Check(ss::Commit(folder, image, {0x2D499, 0x2218}, {"probe"}, std::string("[format]\nversion = 1\n"), {}, error),
          "a commit: " + error);
    const ss::Image read = ss::Read(folder);
    Check(read.exists && !read.readOnly && read.stamp == ss::Stamp{0x2D499, 0x2218} && read.mods.count("probe") == 1,
          "the commit reads back");
    Check(fs::exists(folder / "ids.toml") && !fs::exists(folder.parent_path() / (std::string(kStem) + ".gci")),
          "ids.toml is kept beside the mod files; nothing goes into Card A itself");
    // An interrupted commit leaves the old files.
    const std::string oldMod = ReadText(folder / "probe.toml"), oldStore = ReadText(folder / "store.toml");
    image.mods["probe"].save["wins"] = 9.0;
    ss::CommitOptions interrupted;
    interrupted.failBeforeRename = true;
    Check(!ss::Commit(folder, image, {0x1111, 0x2218}, {"probe"}, std::nullopt, interrupted, error), "the interrupted commit fails");
    Check(ReadText(folder / "probe.toml") == oldMod && ReadText(folder / "store.toml") == oldStore,
          "an interrupted commit leaves the old files");
    test::RemoveTree(root);
}

void StoreLive() {
    // A snapshot dropped on a failed write; no mods: nothing written; a missing mod kept; a newer format read-only.
    const fs::path root = TempRoot("live");
    ss::Store& store = ss::Live();
    store.Reset();
    std::vector<std::string> logged;
    store.SetSinks([&](const std::string& line) { logged.push_back(line); }, nullptr, nullptr);
    store.Configure(root, {"probe"}, root / "USA" / "ModSaves" / "ids.toml");
    const fs::path folder = ss::Folder(root, 0, kStem);
    std::map<std::string, ss::ModData> snapshot;
    snapshot["probe"].entries = SampleMod().entries;
    store.Snapshot(snapshot);
    const std::vector<uint8_t> data = CardData(0x2D499);
    store.CardWrite(Event(0, data, -5));
    Check(!store.HasPending() && !fs::exists(folder) && store.Commits() == 0, "a failed card write drops the snapshot, writes nothing");
    store.CardWrite(Event(0, data, 0));
    Check(!fs::exists(folder), "a later write without a new snapshot writes nothing");
    store.Snapshot(snapshot);
    store.CardWrite(Event(1, data, 0));
    Check(!fs::exists(ss::Folder(root, 1, kStem)), "a write of slot B is not kept");
    store.Set("probe", "wins", 2.0);
    store.Snapshot(snapshot);
    store.CardWrite(Event(0, data, 0));
    Check(fs::exists(folder / "probe.toml") && fs::exists(folder / "store.toml") && store.Commits() == 1, "a successful write commits");
    // A missing mod's file is kept through a commit and noted, not loaded.
    WriteText(folder / "gone.toml", ss::RenderMod("gone", SampleMod()));
    const std::string gone = ReadText(folder / "gone.toml");
    store.Configure(root, {"probe"}, {});
    std::vector<std::string> notes;
    store.SetSinks([&](const std::string& line) { logged.push_back(line); }, [&](const std::string& line) { notes.push_back(line); }, nullptr);
    store.CardRead(Event(0, data, 0));
    const ss::Image* image = store.Loaded();
    Check(image != nullptr && image->mods.count("gone") == 1 && image->mods.count("probe") == 1, "the loaded image holds both files");
    bool noted = false;
    for (const std::string& note : notes) noted = noted || note.find("gone.toml kept, not loaded") != std::string::npos;
    Check(noted, "the missing mod's file is noted");
    const std::optional<ss::Value> wins = store.Get("probe", "wins");
    Check(wins && std::get<double>(*wins) == 2.0, "the loaded values are the mod's opga.save values");
    Check(!store.Get("gone", "wins").has_value(), "a missing mod's values are not loaded");
    store.Snapshot(snapshot);
    store.CardWrite(Event(0, CardData(0x3000), 0));
    Check(ReadText(folder / "gone.toml") == gone, "a commit keeps the missing mod's file as it is");
    Check(ReadText(folder / "store.toml").find("\"gone\"") != std::string::npos, "store.toml lists the kept file");
    // A newer format: read-only, nothing written.
    WriteText(folder / "store.toml", "[format]\nversion = 7\n");
    const std::string probe = ReadText(folder / "probe.toml");
    std::vector<std::string> errors;
    store.Configure(root, {"probe"}, {});
    store.SetSinks(nullptr, nullptr, [&](const std::string& line) { errors.push_back(line); });
    store.Set("probe", "wins", 5.0);
    store.Snapshot(snapshot);
    store.CardWrite(Event(0, data, 0));
    Check(ReadText(folder / "probe.toml") == probe && ReadText(folder / "store.toml") == "[format]\nversion = 7\n",
          "a newer store is never written");
    Check(!errors.empty(), "a newer store is a report error");
    // No mods: nothing written.
    const fs::path empty = TempRoot("none");
    store.Reset();
    store.Configure(empty, {}, {});
    store.Snapshot({});
    store.CardWrite(Event(0, data, 0));
    Check(!fs::exists(empty / "USA"), "with no mods no ModSaves file is written");
    test::RemoveTree(root);
    test::RemoveTree(empty);
    store.Reset();
}

void LoadRoundTrip() {
    // CreateSaveBuffer takes the snapshot, the card write commits it, LoadSave after a restart brings the rows back.
    const fs::path root = TempRoot("round");
    Setup();
    ss::Store& store = ss::Live();
    store.Configure(root, {"probe"}, {});
    std::optional<er::BlockView> block = er::BlockOf(kRecord0);
    if (!block) return;
    Memory::Write32(er::RowAddress(block->live, er::Array::Progress, kCharacter) + 0x14, 1234);
    Memory::Write32(er::RowAddress(block->live, er::Array::Stage, kStage), 0);
    CpuContext create = Cpu({});
    er::RunCreateSaveBuffer(&create, &FakeNoop);
    Check(store.HasPending(), "CreateSaveBuffer takes the snapshot");
    store.CardWrite(Event(0, CardData(0x2D499), 0));
    const fs::path file = ss::Folder(root, 0, kStem) / "probe.toml";
    Check(fs::exists(file) && ReadText(file).find("[entries.\"probe:probe\"]") != std::string::npos, "the entry is in probe.toml");
    // A new start: fresh blocks, the card read, then LoadSave.
    Setup();
    store.Configure(root, {"probe"}, {});
    block = er::BlockOf(kRecord0);
    if (!block) return;
    Check(Memory::Read32(er::RowAddress(block->live, er::Array::Progress, kCharacter) + 0x14) == 77, "a new start has the defaults");
    store.CardRead(Event(0, CardData(0x2D499), 0));
    Memory::Write32(kBuffer, er::kRecordSize);
    CpuContext load = Cpu({kBuffer});
    er::RunLoadSave(&load, &FakeLoadSave);
    Check(Memory::Read32(er::RowAddress(block->live, er::Array::Progress, kCharacter) + 0x14) == 1234, "LoadSave brings the experience back");
    Check(Memory::Read32(er::RowAddress(block->live, er::Array::Stage, kStage)) == 0, "LoadSave brings the stage state back");
    // A buffer LoadSave refuses (no size word) changes nothing.
    Memory::Write32(er::RowAddress(block->live, er::Array::Progress, kCharacter) + 0x14, 5);
    Memory::Write32(kBuffer, 0x1234);
    load = Cpu({kBuffer});
    er::RunLoadSave(&load, &FakeLoadSave);
    Check(Memory::Read32(er::RowAddress(block->live, er::Array::Progress, kCharacter) + 0x14) == 5, "a refused buffer loads nothing");
    // The mod off: its file is not loaded (defaults), and kept.
    const std::string text = ReadText(file);
    Setup();
    store.Configure(root, {}, {});
    store.CardRead(Event(0, CardData(0x2D499), 0));
    Memory::Write32(kBuffer, er::kRecordSize);
    load = Cpu({kBuffer});
    er::RunLoadSave(&load, &FakeLoadSave);
    block = er::BlockOf(kRecord0);
    Check(block && Memory::Read32(er::RowAddress(block->live, er::Array::Progress, kCharacter) + 0x14) == 77,
          "a mod that is off loads nothing");
    Check(ReadText(file) == text, "its file is unchanged");
    test::RemoveTree(root);
    store.Reset();
}

void NotRouted() {
    // No added entry: nothing is routed and no block is taken; every handler is the base body.
    er::ResetForTests();
    WriteVanillaDefaults(kRecord0);
    er::Config config;
    config.region = kRegion;
    er::Configure(config);
    Check(!er::Routed(er::Key::Character, 0x20) && er::Current().region == 0, "no routed key: no region");
    Memory::Write32(er::kCurrentRecord, kRecord0);
    g_accessor = &er::kAccessors[22];
    CpuContext a = Cpu({0x20});
    er::RunAccessor(*g_accessor, &a, &FakeRowWrite);
    Check(g_pointerSeen == kRecord0 && Memory::Read8(kRecord0 + 0xD08 + 0x34 * 0x20 + 1) == 0xA5, "the base body on the record");
    CpuContext init = Cpu({kRecord0});
    er::RunInitDefaults(&init, &FakeInitDefaults);
    Check(!er::BlockOf(kRecord0).has_value(), "no block without a routed key");
}

}  // namespace

int main() {
    try {
        Memory::Init(Memory::Config::GameCubeDefaults());
        StoreText();
        StoreCommit();
        StoreLive();
        Accessors();
        SpecialHandlers();
        RecordChoice();
        Mirrors();
        LoadRoundTrip();
        NotRouted();
        Memory::Reset();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: threw " << error.what() << "\n";
        return 1;
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::printf("extended record tests passed\n");
    return 0;
}
