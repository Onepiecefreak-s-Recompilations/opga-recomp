// The extended record's wrap sites and boot glue (runtime/include/mods/extended_record.h; docs/mod-system-phase4.md
// step 5): the 38 rows of projects/opga/sites.toml with users runtime:extended-record, bound as the Hook Hub's runtime
// tier (HookHub::AttachRuntime): 30 record.route accessors, 6 record.mirror functions (LoadSave and
// LoadSaveKeepSound are also record.loaded), record.sanitise (CreateSaveBuffer) and the G16 guard (OnUnlock). Each
// handler reaches the game's function through HookHub::Next. The card bridge's file observer feeds the save store.
#include "mods/extended_record.h"
#include "mods/costumes.h"

#include "fiber_manager.h"
#include "hle/card_bridge.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/boot.h"
#include "mods/chara_content.h"
#include "mods/hook_hub.h"
#include "mods/mod_ram.h"
#include "mods/registry.h"
#include "mods/sanitiser.h"
#include "mods/save_store.h"
#include "mods/support_content.h"
#include "mods/sites.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>
#include <set>
#include <string>
#include <thread>

OPGA_SITE(game_PrjRecord__UnlockTreasurePage)     // 80073FF8
OPGA_SITE(game_PrjRecord__SetBelonging)           // 800748F0
OPGA_SITE(game_PrjRecord__GetBelongingState)      // 80074990
OPGA_SITE(game_PrjRecord__MarkCostumeArtSeen)     // 800749E0
OPGA_SITE(game_PrjRecord__GetCostumeArtState)     // 80074A90
OPGA_SITE(game_PrjRecord__GetBestArenaRank)       // 80074B54
OPGA_SITE(game_PrjRecord__SetBestArenaRank)       // 80074B68
OPGA_SITE(game_PrjRecord__GetArenaClearCount)     // 80074BA0
OPGA_SITE(game_PrjRecord__AddArenaClearCount)     // 80074BB4
OPGA_SITE(game_PrjRecord__UpdateBestComboDamage)  // 80074C8C
OPGA_SITE(game_PrjRecord__UpdateBestComboHits)    // 80074CD4
OPGA_SITE(game_PrjRecord__CountCharasWithTime)    // 80074D1C
OPGA_SITE(game_PrjRecord__UpdateBestTime)         // 80074DC4
OPGA_SITE(game_PrjRecord__SetAllTechniquesUsed)   // 80074EF8
OPGA_SITE(game_PrjRecord__SetStageState)          // 80075870
OPGA_SITE(game_PrjRecord__GetStageState)          // 800758FC
OPGA_SITE(game_PrjRecord__CountSupportBattle)     // 8007592C
OPGA_SITE(game_PrjRecord__GetSupportBattleCount)  // 80075A04
OPGA_SITE(game_PrjRecord__SetSupportOwnerState)   // 80075A18
OPGA_SITE(game_PrjRecord__GetSupportOwnerState)   // 80075AA8
OPGA_SITE(game_PrjRecord__SetJoinedCrew)          // 80075ABC
OPGA_SITE(game_PrjRecord__HasJoinedCrew)          // 80075AE4
OPGA_SITE(game_PrjRecord__GetExperience)          // 80075B04
OPGA_SITE(game_PrjRecord__SetExperience)          // 80075B18
OPGA_SITE(game_PrjRecord__GetCharaStat)           // 80075B2C
OPGA_SITE(game_PrjRecord__SetCharaStat)           // 80075B44
OPGA_SITE(game_PrjRecord__SetCostumeOwned)        // 80075B5C
OPGA_SITE(game_PrjRecord__SetCharaState)          // 80075BFC
OPGA_SITE(game_PrjRecord__CopyCharaTreasureData)  // 80075C8C
OPGA_SITE(game_PrjRecord__GetCharaState)          // 80075DBC
OPGA_SITE(game_PrjRecord__SnapshotRecord)         // 8007607C
OPGA_SITE(game_PrjRecord__HasUnsavedChanges)      // 800760D8
OPGA_SITE(game_PrjRecord__RefreshCompareCopy)     // 800761E8
OPGA_SITE(game_PrjRecord__LoadSave)               // 8007621C
OPGA_SITE(game_PrjRecord__LoadSaveKeepSound)      // 800763B8
OPGA_SITE(game_PrjRecord__CreateSaveBuffer)       // 80076554
OPGA_SITE(game_PrjRecord__InitDefaults)           // 80076610
OPGA_SITE(game_PrjRecord__OnUnlock)               // 80076F2C

namespace mods::extended_record {
namespace {

// The sites of kAccessors, in its order.
const Site* const kRouteSites[] = {
    &site::game_PrjRecord__UnlockTreasurePage,    &site::game_PrjRecord__SetBelonging,
    &site::game_PrjRecord__GetBelongingState,     &site::game_PrjRecord__MarkCostumeArtSeen,
    &site::game_PrjRecord__GetCostumeArtState,    &site::game_PrjRecord__GetBestArenaRank,
    &site::game_PrjRecord__SetBestArenaRank,      &site::game_PrjRecord__GetArenaClearCount,
    &site::game_PrjRecord__AddArenaClearCount,    &site::game_PrjRecord__UpdateBestComboDamage,
    &site::game_PrjRecord__UpdateBestComboHits,   &site::game_PrjRecord__CountCharasWithTime,
    &site::game_PrjRecord__UpdateBestTime,        &site::game_PrjRecord__SetAllTechniquesUsed,
    &site::game_PrjRecord__SetStageState,         &site::game_PrjRecord__GetStageState,
    &site::game_PrjRecord__CountSupportBattle,    &site::game_PrjRecord__GetSupportBattleCount,
    &site::game_PrjRecord__SetSupportOwnerState,  &site::game_PrjRecord__GetSupportOwnerState,
    &site::game_PrjRecord__SetJoinedCrew,         &site::game_PrjRecord__HasJoinedCrew,
    &site::game_PrjRecord__GetExperience,         &site::game_PrjRecord__SetExperience,
    &site::game_PrjRecord__GetCharaStat,          &site::game_PrjRecord__SetCharaStat,
    &site::game_PrjRecord__SetCostumeOwned,       &site::game_PrjRecord__SetCharaState,
    &site::game_PrjRecord__CopyCharaTreasureData, &site::game_PrjRecord__GetCharaState,
};
constexpr size_t kRouteSiteCount = sizeof(kRouteSites) / sizeof(kRouteSites[0]);

// Accessor addresses (MAP.txt) for the probe's guest calls.
constexpr uint32_t kSetCharaState = 0x80075BFCu, kGetCharaState = 0x80075DBCu, kSetExperience = 0x80075B18u,
                   kGetExperience = 0x80075B04u, kSetStageState = 0x80075870u, kGetStageState = 0x800758FCu,
                   kHasJoinedCrew = 0x80075AE4u;
constexpr uint32_t kProbeCharacter = 0x20u, kProbeStage = 0x40u, kProbeExperience = 1234u;

enum class ProbeMode { Off, Set, Read };
ProbeMode Probe() {
    static const ProbeMode mode = [] {
        const char* value = std::getenv("OPGA_TEST_RECORD_PROBE");
        if (value == nullptr || value[0] == '\0') return ProbeMode::Off;
        if (std::string(value) == "1") return ProbeMode::Set;
        if (std::string(value) == "read") return ProbeMode::Read;
        std::fprintf(stderr, "[mods] record probe: unknown value '%s' (1 or read)\n", value);
        return ProbeMode::Off;
    }();
    return mode;
}

std::thread::id& BootThread() {
    static std::thread::id id;
    return id;
}

// RQ3: the record functions run on the game fiber (the default guest thread on the host thread that booted the mods).
// A call from another guest thread or host thread is logged once per function: a rebase there would need a lock.
void CheckThread(const char* name) {
    static std::set<std::string> logged;
    const char* where = nullptr;
    char text[64];
    if (std::this_thread::get_id() != BootThread()) {
        where = "another host thread";
    } else if (Fiber::GuestFiberManager::IsInitialized()) {
        const uint32_t thread = Fiber::GuestFiberManager::GetCurrentGuestThread();
        const Fiber::GuestFiber* fiber = thread != 0 ? Fiber::GuestFiberManager::GetFiber(thread) : nullptr;
        if (fiber != nullptr && !fiber->isSchedulerFiber) {
            std::snprintf(text, sizeof(text), "guest thread 0x%08X", thread);
            where = text;
        }
    }
    if (where == nullptr || !logged.insert(name).second) return;
    std::fprintf(stderr, "[mods] extended record: %s runs on %s, not the game fiber\n", name, where);
    std::fflush(stderr);
}

template <size_t I>
void RouteEntry(CpuContext* cpu) {
    if (Current().region != 0) CheckThread(kAccessors[I].name);
    RunAccessor(kAccessors[I], cpu, HookHub::Next(*kRouteSites[I]));
}

std::string ProbeValues(CpuContext* cpu) {
    const uint32_t state = OpgaGuest::Call(*cpu, kGetCharaState, {kProbeCharacter});
    const uint32_t experience = OpgaGuest::Call(*cpu, kGetExperience, {kProbeCharacter});
    const uint32_t stage = OpgaGuest::Call(*cpu, kGetStageState, {kProbeStage});
    char text[160];
    std::snprintf(text, sizeof(text), "character 0x%02X state %u experience %u, stage 0x%02X state %u", kProbeCharacter,
                  state, experience, kProbeStage, stage);
    std::string line = text;
    const uint32_t record = Memory::Read32(kCurrentRecord);
    if (const std::optional<BlockView> block = BlockOf(record)) {
        std::snprintf(text, sizeof(text), "; record 0x%08X, block 0x%08X (compare 0x%08X), progress row 0x%08X, stage row 0x%08X",
                      record, block->live, block->compare, RowAddress(block->live, Array::Progress, kProbeCharacter),
                      RowAddress(block->live, Array::Stage, kProbeStage));
        line += text;
    } else {
        std::snprintf(text, sizeof(text), "; record 0x%08X has no block", record);
        line += text;
    }
    return line;
}

// OPGA_TEST_RECORD_INJECT (tests only, docs/mod-system-phase4.md step 6): "1" writes, before the first card task copies
// the record (quick start's new save on a fresh card), the first added character's id into high-score table 0 entry 0
// (count byte 1), password slot 0 and captain 0's crew slot 1, and the first added support's id into captain 0's
// support slot 0. Any value logs these fields (and crew slots 0 and 2) after every accepted record.loaded.
const char* InjectMode() {
    static const char* value = std::getenv("OPGA_TEST_RECORD_INJECT");
    return value != nullptr && value[0] != '\0' ? value : nullptr;
}

constexpr uint32_t kRankingCount = 0x73Du, kRankingCharacter = 0x740u, kPasswordCharacter = 0xC94u, kCrew = 0x165Fu,
                   kSupports = 0x1667u;

std::string InjectedFields(uint32_t record) {
    char text[200];
    std::snprintf(text, sizeof(text), "ranking 0x%02X (count %u), password 0x%02X, crew 0x%02X 0x%02X 0x%02X, support 0x%02X",
                  Memory::Read32(record + kRankingCharacter), Memory::Read8(record + kRankingCount),
                  Memory::Read32(record + kPasswordCharacter), Memory::Read8(record + kCrew), Memory::Read8(record + kCrew + 1),
                  Memory::Read8(record + kCrew + 2), Memory::Read8(record + kSupports));
    return text;
}

void InjectSet() {
    static bool done = false;
    const char* mode = InjectMode();
    if (mode == nullptr || std::string(mode) != "1" || done) return;
    done = true;
    const uint32_t record = Memory::Read32(kCurrentRecord);
    int64_t character = -1, support = -1;
    for (const EntryInfo& entry : Current().entries) {
        if (entry.key == Key::Character && character < 0) character = entry.id;
        if (entry.key == Key::Support && support < 0) support = entry.id;
    }
    if (character >= 0) {
        Memory::Write8(record + kRankingCount, 1);
        Memory::Write32(record + kRankingCharacter, static_cast<uint32_t>(character));
        Memory::Write32(record + kPasswordCharacter, static_cast<uint32_t>(character));
        Memory::Write8(record + kCrew + 1, static_cast<uint8_t>(character));
    }
    if (support >= 0) Memory::Write8(record + kSupports, static_cast<uint8_t>(support));
    std::fprintf(stderr, "[mods] record inject (set): record 0x%08X: %s%s%s\n", record, InjectedFields(record).c_str(),
                 character < 0 ? "; no added character" : "", support < 0 ? "; no added support" : "");
    std::fflush(stderr);
}

// OPGA_TEST_RECORD_DUMP=<file> (tests only): after the first accepted record.loaded, the 0x23F0 bytes a save of the
// loaded record would put on the card (CreateSaveBuffer's copy, through the sanitiser) go to <file>.
void DumpLoaded(uint32_t record) {
    static bool done = false;
    const char* file = std::getenv("OPGA_TEST_RECORD_DUMP");
    if (file == nullptr || file[0] == '\0' || done) return;
    done = true;
    constexpr uint32_t kCardCopy = 0x23F0u;
    std::vector<uint8_t> live(kCardCopy);
    for (uint32_t i = 0; i < kCardCopy; ++i) live[i] = Memory::Read8(record + i);
    sanitiser::Sanitise(record, true);
    std::vector<uint8_t> copy(kCardCopy);
    for (uint32_t i = 0; i < kCardCopy; ++i) {
        copy[i] = Memory::Read8(record + i);
        Memory::Write8(record + i, live[i]);
    }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(copy.data()), static_cast<std::streamsize>(copy.size()));
    out.close();
    std::fprintf(stderr, "[mods] record dump: record 0x%08X, 0x%X bytes to %s%s\n", record, kCardCopy, file,
                 out ? "" : " (not written)");
    std::fflush(stderr);
}

void ProbeLoaded(CpuContext* cpu, uint32_t record) {
    if (InjectMode() != nullptr) {
        std::fprintf(stderr, "[mods] record inject (loaded): record 0x%08X: %s\n", record, InjectedFields(record).c_str());
        std::fflush(stderr);
    }
    DumpLoaded(record);
    static bool done = false;
    if (Probe() != ProbeMode::Read || done) return;
    done = true;
    std::fprintf(stderr, "[mods] record probe (loaded): %s\n", ProbeValues(cpu).c_str());
    std::fflush(stderr);
}

void ProbeSet(CpuContext* cpu) {
    static bool done = false;
    if (Probe() != ProbeMode::Set || done) return;
    done = true;
    // The setters take an "open" flag, not the state: 1 gives state 0 (open, seen), 0 gives 4 (SetCharaState 80075BFC
    // li r0,4 / beq / li r0,0; SetStageState 80075870 the same).
    OpgaGuest::Call(*cpu, kSetCharaState, {kProbeCharacter, 1});
    OpgaGuest::Call(*cpu, kSetExperience, {kProbeCharacter, kProbeExperience});
    OpgaGuest::Call(*cpu, kSetStageState, {kProbeStage, 1});
    std::string crew;
    for (uint32_t id = 0x17; id <= 0x21; ++id) {
        char text[16];
        std::snprintf(text, sizeof(text), "%s%X:%u", crew.empty() ? "" : " ", id, OpgaGuest::Call(*cpu, kHasJoinedCrew, {id}));
        crew += text;
    }
    const Stats stats = CurrentStats();
    std::fprintf(stderr, "[mods] record probe (set): %s; HasJoinedCrew %s; %llu routed, %llu on an unknown record\n",
                 ProbeValues(cpu).c_str(), crew.c_str(), static_cast<unsigned long long>(stats.routed),
                 static_cast<unsigned long long>(stats.unknownRecord));
    std::fflush(stderr);
}

void OnUnlockEntry(CpuContext* cpu) { RunOnUnlock(cpu, HookHub::Next(site::game_PrjRecord__OnUnlock)); }
void SnapshotRecordEntry(CpuContext* cpu) { RunSnapshotRecord(cpu, HookHub::Next(site::game_PrjRecord__SnapshotRecord)); }
void HasUnsavedChangesEntry(CpuContext* cpu) {
    RunHasUnsavedChanges(cpu, HookHub::Next(site::game_PrjRecord__HasUnsavedChanges));
}
void RefreshCompareCopyEntry(CpuContext* cpu) {
    RunRefreshCompareCopy(cpu, HookHub::Next(site::game_PrjRecord__RefreshCompareCopy));
}
void LoadSaveEntry(CpuContext* cpu) { RunLoadSave(cpu, HookHub::Next(site::game_PrjRecord__LoadSave), &ProbeLoaded); }
void LoadSaveKeepSoundEntry(CpuContext* cpu) {
    RunLoadSave(cpu, HookHub::Next(site::game_PrjRecord__LoadSaveKeepSound), &ProbeLoaded);
}
void InitDefaultsEntry(CpuContext* cpu) { RunInitDefaults(cpu, HookHub::Next(site::game_PrjRecord__InitDefaults)); }
void CreateSaveBufferEntry(CpuContext* cpu) {
    ProbeSet(cpu);
    InjectSet();
    RunCreateSaveBuffer(cpu, HookHub::Next(site::game_PrjRecord__CreateSaveBuffer));
}

void OnCardFile(const CardBridge::FileEvent& event) {
    save_store::CardEvent card;
    card.chan = event.chan;
    card.stem = event.gciStem;
    card.data = event.data;
    card.length = event.length > 0 ? static_cast<uint32_t>(event.length) : 0;
    card.offset = event.offset > 0 ? static_cast<uint32_t>(event.offset) : 0;
    card.result = event.result;
    if (event.write) save_store::Live().CardWrite(card);
    else save_store::Live().CardRead(card);
}

}  // namespace

void Attach() {
    BootThread() = std::this_thread::get_id();
    if (kRouteSiteCount != kAccessorCount) {
        throw HookError("extended record: " + std::to_string(kRouteSiteCount) + " route sites for " +
                        std::to_string(kAccessorCount) + " accessors");
    }
    for (size_t i = 0; i < kAccessorCount; ++i) {
        if (kRouteSites[i]->address != kAccessors[i].address) {
            char text[96];
            std::snprintf(text, sizeof(text), "extended record: route site %zu is 0x%08X, the accessor 0x%08X", i,
                          kRouteSites[i]->address, kAccessors[i].address);
            throw HookError(text);
        }
    }
    HookHub::AttachRuntime(site::game_PrjRecord__UnlockTreasurePage, &RouteEntry<0>, "OpgaRecord_UnlockTreasurePage");
    HookHub::AttachRuntime(site::game_PrjRecord__SetBelonging, &RouteEntry<1>, "OpgaRecord_SetBelonging");
    HookHub::AttachRuntime(site::game_PrjRecord__GetBelongingState, &RouteEntry<2>, "OpgaRecord_GetBelongingState");
    HookHub::AttachRuntime(site::game_PrjRecord__MarkCostumeArtSeen, &RouteEntry<3>, "OpgaRecord_MarkCostumeArtSeen");
    HookHub::AttachRuntime(site::game_PrjRecord__GetCostumeArtState, &RouteEntry<4>, "OpgaRecord_GetCostumeArtState");
    HookHub::AttachRuntime(site::game_PrjRecord__GetBestArenaRank, &RouteEntry<5>, "OpgaRecord_GetBestArenaRank");
    HookHub::AttachRuntime(site::game_PrjRecord__SetBestArenaRank, &RouteEntry<6>, "OpgaRecord_SetBestArenaRank");
    HookHub::AttachRuntime(site::game_PrjRecord__GetArenaClearCount, &RouteEntry<7>, "OpgaRecord_GetArenaClearCount");
    HookHub::AttachRuntime(site::game_PrjRecord__AddArenaClearCount, &RouteEntry<8>, "OpgaRecord_AddArenaClearCount");
    HookHub::AttachRuntime(site::game_PrjRecord__UpdateBestComboDamage, &RouteEntry<9>, "OpgaRecord_UpdateBestComboDamage");
    HookHub::AttachRuntime(site::game_PrjRecord__UpdateBestComboHits, &RouteEntry<10>, "OpgaRecord_UpdateBestComboHits");
    HookHub::AttachRuntime(site::game_PrjRecord__CountCharasWithTime, &RouteEntry<11>, "OpgaRecord_CountCharasWithTime");
    HookHub::AttachRuntime(site::game_PrjRecord__UpdateBestTime, &RouteEntry<12>, "OpgaRecord_UpdateBestTime");
    HookHub::AttachRuntime(site::game_PrjRecord__SetAllTechniquesUsed, &RouteEntry<13>, "OpgaRecord_SetAllTechniquesUsed");
    HookHub::AttachRuntime(site::game_PrjRecord__SetStageState, &RouteEntry<14>, "OpgaRecord_SetStageState");
    HookHub::AttachRuntime(site::game_PrjRecord__GetStageState, &RouteEntry<15>, "OpgaRecord_GetStageState");
    HookHub::AttachRuntime(site::game_PrjRecord__CountSupportBattle, &RouteEntry<16>, "OpgaRecord_CountSupportBattle");
    HookHub::AttachRuntime(site::game_PrjRecord__GetSupportBattleCount, &RouteEntry<17>, "OpgaRecord_GetSupportBattleCount");
    HookHub::AttachRuntime(site::game_PrjRecord__SetSupportOwnerState, &RouteEntry<18>, "OpgaRecord_SetSupportOwnerState");
    HookHub::AttachRuntime(site::game_PrjRecord__GetSupportOwnerState, &RouteEntry<19>, "OpgaRecord_GetSupportOwnerState");
    HookHub::AttachRuntime(site::game_PrjRecord__SetJoinedCrew, &RouteEntry<20>, "OpgaRecord_SetJoinedCrew");
    HookHub::AttachRuntime(site::game_PrjRecord__HasJoinedCrew, &RouteEntry<21>, "OpgaRecord_HasJoinedCrew");
    HookHub::AttachRuntime(site::game_PrjRecord__GetExperience, &RouteEntry<22>, "OpgaRecord_GetExperience");
    HookHub::AttachRuntime(site::game_PrjRecord__SetExperience, &RouteEntry<23>, "OpgaRecord_SetExperience");
    HookHub::AttachRuntime(site::game_PrjRecord__GetCharaStat, &RouteEntry<24>, "OpgaRecord_GetCharaStat");
    HookHub::AttachRuntime(site::game_PrjRecord__SetCharaStat, &RouteEntry<25>, "OpgaRecord_SetCharaStat");
    HookHub::AttachRuntime(site::game_PrjRecord__SetCostumeOwned, &RouteEntry<26>, "OpgaRecord_SetCostumeOwned");
    HookHub::AttachRuntime(site::game_PrjRecord__SetCharaState, &RouteEntry<27>, "OpgaRecord_SetCharaState");
    HookHub::AttachRuntime(site::game_PrjRecord__CopyCharaTreasureData, &RouteEntry<28>, "OpgaRecord_CopyCharaTreasureData");
    HookHub::AttachRuntime(site::game_PrjRecord__GetCharaState, &RouteEntry<29>, "OpgaRecord_GetCharaState");
    HookHub::AttachRuntime(site::game_PrjRecord__SnapshotRecord, &SnapshotRecordEntry, "OpgaRecord_SnapshotRecord");
    HookHub::AttachRuntime(site::game_PrjRecord__HasUnsavedChanges, &HasUnsavedChangesEntry, "OpgaRecord_HasUnsavedChanges");
    HookHub::AttachRuntime(site::game_PrjRecord__RefreshCompareCopy, &RefreshCompareCopyEntry, "OpgaRecord_RefreshCompareCopy");
    HookHub::AttachRuntime(site::game_PrjRecord__LoadSave, &LoadSaveEntry, "OpgaRecord_LoadSave");
    HookHub::AttachRuntime(site::game_PrjRecord__LoadSaveKeepSound, &LoadSaveKeepSoundEntry, "OpgaRecord_LoadSaveKeepSound");
    HookHub::AttachRuntime(site::game_PrjRecord__CreateSaveBuffer, &CreateSaveBufferEntry, "OpgaRecord_CreateSaveBuffer");
    HookHub::AttachRuntime(site::game_PrjRecord__InitDefaults, &InitDefaultsEntry, "OpgaRecord_InitDefaults");
    HookHub::AttachRuntime(site::game_PrjRecord__OnUnlock, &OnUnlockEntry, "OpgaRecord_OnUnlock");
    CardBridge::SetFileObserver(&OnCardFile);
}

void ConfigureForBoot(const std::filesystem::path& userData, const std::vector<std::string>& modsOn) {
    const registry::Set& set = registry::Live();
    Config config;
    struct KindKey {
        registry::Kind kind;
        Key key;
    };
    const KindKey kinds[] = {{registry::Kind::Character, Key::Character},
                             {registry::Kind::Support, Key::Support},
                             {registry::Kind::Stage, Key::Stage}};
    for (const KindKey& kind : kinds) {
        for (const registry::Entry& entry : set.Of(kind.kind).entries) {
            if (entry.Vanilla()) continue;
            config.routed[static_cast<size_t>(kind.key)] = true;
            config.entries.push_back({kind.key, entry.id, entry.stringId, entry.mod, entry.base, entry.visible, entry.saveFallback});
            if (kind.key == Key::Character) {
                // Phase 6 step 2: [unlock] default (mods/chara_content.h I13).
                if (const auto state = characters::DefaultState(entry.id)) config.entries.back().defaultState = *state;
                // Phase 6 step 3: an extended fighter with costumes of its own owns the slots whose condition is "owned".
                config.entries.back().costumesOwned = costumes::Live().DefaultOwnedByte(entry.id);
            }
            // Phase 9 step 16: a support's [unlock] default (mods/support_content.h).
            if (kind.key == Key::Support) {
                if (const auto state = supports::DefaultState(entry.id)) config.entries.back().defaultState = *state;
            }
        }
    }
    std::string routed;
    for (size_t k = 0; k < kKeyCount; ++k) {
        if (!config.routed[k]) continue;
        char text[48];
        std::snprintf(text, sizeof(text), "%s%s from 0x%02X", routed.empty() ? "" : ", ", KeyName(static_cast<Key>(k)),
                      kFirstRouted[k]);
        routed += text;
    }
    if (!routed.empty()) {
        config.region = modram::Allocate(kRegionSize, "runtime:extended-record",
                                         "the extended record: 2 records x (live, compare copy) of the character, support "
                                         "and stage rows of ids 0-0xFF, and CopyCharaTreasureData's shadow record");
    }
    const size_t entries = config.entries.size();
    const uint32_t region = config.region;
    Configure(std::move(config));
    if (!routed.empty()) {
        std::fprintf(stderr, "[mods] extended record: %zu entr%s, routed ids: %s; region 0x%08X +0x%X\n", entries,
                     entries == 1 ? "y" : "ies", routed.c_str(), region, kRegionSize);
    }
    sanitiser::SetSink([](const sanitiser::Event& event) {
        auto hex = [](uint32_t value) {
            char text[16];
            std::snprintf(text, sizeof(text), "0x%02X", value);
            return std::string(text);
        };
        SaveRow row;
        row.action = sanitiser::EventKindName(event.kind);
        row.field = event.field + " row " + std::to_string(event.row) + " [" + std::to_string(event.index) + "]";
        const bool entry = !event.stringId.empty();
        switch (event.kind) {
        case sanitiser::Event::Kind::Restored:
            row.value = "`" + event.stringId + "`";
            row.written = hex(event.replacement);
            break;
        case sanitiser::Event::Kind::NotRestored:
            row.value = "`" + event.stringId + "`";
            row.written = "-";
            row.note = event.note;
            break;
        default:
            row.value = entry ? "`" + event.stringId + "` (" + hex(event.value) + ")" : hex(event.value);
            row.written = hex(event.replacement);
            break;
        }
        row.mod = event.mod;
        RecordSaveRow(std::move(row));
    });
    save_store::Store& store = save_store::Live();
    store.SetSinks([](const std::string& line) { std::fprintf(stderr, "%s\n", line.c_str()); std::fflush(stderr); },
                   [](const std::string& line) { RecordRuntimeLine({ReportLine::Level::Note, "", line}); },
                   [](const std::string& line) { RecordRuntimeLine({ReportLine::Level::Error, "", line}); });
    std::filesystem::path idMap;
    if (!userData.empty()) idMap = userData / "USA" / "ModSaves" / registry::kIdMapFileName;
    store.Configure(userData, modsOn, idMap);
}

}  // namespace mods::extended_record
