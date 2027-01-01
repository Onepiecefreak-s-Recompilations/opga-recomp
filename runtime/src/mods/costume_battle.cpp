// The five-slot row readers in battle (runtime/include/mods/costume_battle.h; docs/mod-system-phase6.md step 4).
#include "mods/costume_battle.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/costumes.h"
#include "mods/hook_hub.h"
#include "mods/points/costume.h"
#include "mods/sites.h"
#include "mods/tables_layout.h"

#include <array>
#include <cstdio>
#include <set>
#include <string>

OPGA_SITE(game_CharaAction__CmdBranch)                    // 80023E50
OPGA_SITE(game_CharaAction__SetShapeVisibility)           // 80036894
OPGA_SITE(game_CharaAction__InitShapeTable)               // 80036B48
OPGA_SITE(game_CharaParam__ResetModelState)               // 80095AE0
OPGA_SITE(game_CharaParam__SetAllPartsVisible)            // 800982F8
OPGA_SITE(game_CharaParam__ApplyPartVisibility)           // 800983D0
OPGA_SITE(game_CharaParam__SetPartsVisibleByChara)        // 800984EC
OPGA_SITE(game_CharaParam__ApplyDefaultPartVisibility)    // 800985B8
OPGA_SITE(game_CharaParam__GetModelVariant)               // 80098678
OPGA_SITE(game_BattleData__GetCharaHeadOffsetY)           // 800AD3F0

namespace mods::costume_battle {
namespace {

constexpr uint32_t kFighterId = 0xC;
constexpr uint32_t kFighterCostume = 0x10;
constexpr uint32_t kFighterPlayer = 0x8;         // ResetModelState: GetByPlayer(*(A + 8))
constexpr uint32_t kPlayerTable = 0x7F88;        // Chara::GetByPlayer 80023B6C: *(r13 - 0x7F88 + 4 x player)
constexpr uint32_t kCtxFighter = 0x2C;           // CmdBranch: lwz r30,0x2c(r3) at 80023E9C
constexpr uint32_t kBranchCondition = 1;         // lbz r0,0x1(r4) at 80023E88
constexpr uint8_t kConditionModelVariant = 0x21; // jump table 0x8032679C entry 0x21 -> 8002483C

class GuestMemory final : public tables::GuestMemory {
public:
    bool Read(uint32_t address, uint8_t* out, size_t size) const override {
        if (!Memory::Contains(address, size)) return false;
        for (size_t i = 0; i < size; ++i) out[i] = Memory::Read8(address + static_cast<uint32_t>(i));
        return true;
    }
    bool Write(uint32_t address, const uint8_t* in, size_t size) override {
        if (!Memory::Contains(address, size)) return false;
        for (size_t i = 0; i < size; ++i) Memory::Write8(address + static_cast<uint32_t>(i), in[i]);
        return true;
    }
};

// fighter.costume_branch's answer for fighter.model while CmdBranch's base body runs.
struct Branch {
    bool active = false;
    uint32_t id = 0, costume = 0, variant = 0;
} g_branch;

// InitShapeTable's one-shot for SetupFighter's SetShapeVisibility call.
struct OneShot {
    bool armed = false;
    uint32_t fighter = 0, record = 0;
} g_oneShot;

void Once(const std::string& text) {
    static std::set<std::string> seen;
    if (!seen.insert(text).second) return;
    std::fprintf(stderr, "[mods] %s\n", text.c_str());
    std::fflush(stderr);
}

const costumes::BattleCostume* Extended(uint32_t id, uint32_t costume) {
    if (costume < costumes::kSlots) return nullptr;
    return costumes::LiveBattle().Find(id, costume);
}

uint32_t FighterOfPlayer(const CpuContext* cpu, uint32_t player) {
    uint32_t fighter = 0;
    if (player >= 8 || !Memory::TryRead32(cpu->gpr[13] - kPlayerTable + 4 * player, fighter)) return 0;
    return Memory::Contains(fighter + kFighterCostume, 4) ? fighter : 0;
}

// Slot 0 of fighter `id`'s relocated rows holds model number 1 and `record` for the length of one base body.
class SlotSwap {
public:
    SlotSwap(uint32_t id, uint32_t record) {
        const tables::TableCopy* models = tables::FindCopy("character.model_number");
        const tables::TableCopy* parts = tables::FindCopy("character.part_visibility");
        if (models == nullptr || parts == nullptr || id >= models->capacity || id >= parts->capacity || record == 0) return;
        modelAt_ = models->copy + id * models->stride;
        recordAt_ = parts->copy + id * parts->stride;
        model_ = Memory::Read8(modelAt_);
        for (uint32_t i = 0; i < costumes::kRecordSize; ++i) saved_[i] = Memory::Read8(recordAt_ + i);
        Memory::Write8(modelAt_, 1);
        for (uint32_t i = 0; i < costumes::kRecordSize; ++i) Memory::Write8(recordAt_ + i, Memory::Read8(record + i));
        ok_ = true;
    }
    ~SlotSwap() {
        if (!ok_) return;
        Memory::Write8(modelAt_, model_);
        for (uint32_t i = 0; i < costumes::kRecordSize; ++i) Memory::Write8(recordAt_ + i, saved_[i]);
    }
    bool ok() const { return ok_; }

private:
    bool ok_ = false;
    uint32_t modelAt_ = 0, recordAt_ = 0;
    uint8_t model_ = 0;
    std::array<uint8_t, costumes::kRecordSize> saved_{};
};

// ---- fighter.model ----
void GetModelVariantEntry(CpuContext* cpu) {
    const uint32_t id = cpu->gpr[3], costume = cpu->gpr[4];
    if (g_branch.active && id == g_branch.id && costume == g_branch.costume) {
        cpu->gpr[3] = g_branch.variant;
        return;
    }
    if (costume >= costumes::kSlots) {
        if (const std::optional<uint32_t> variant = costumes::ModelVariant(costumes::LiveBattle(), id, costume)) {
            cpu->gpr[3] = *variant;
            return;
        }
        char text[160];
        std::snprintf(text, sizeof(text), "fighter.model: fighter 0x%X has no costume %u; costume 0's model is used", id, costume);
        Once(text);
        cpu->gpr[4] = 0;
    }
    HookHub::Next(site::game_CharaParam__GetModelVariant)(cpu);
}

// ---- fighter.head_offset ----
void GetCharaHeadOffsetYEntry(CpuContext* cpu) {
    const uint32_t id = cpu->gpr[3], index = cpu->gpr[4];
    if (index >= costumes::kSlots) {
        if (const std::optional<float> head = costumes::HeadOffset(costumes::LiveBattle(), id, index)) {
            cpu->fpr[1].d = static_cast<double>(*head);
            return;
        }
        cpu->gpr[4] = 0;  // negative, or no such costume: slot 0 of the fighter
    }
    HookHub::Next(site::game_BattleData__GetCharaHeadOffsetY)(cpu);
}

// ---- fighter.part_records ----
// A reader that takes a player: the fighter's costume word is 0 and slot 0 holds the record for the body.
template <const mods::Site* S, bool kViaPlayerWord>
void PlayerReaderEntry(CpuContext* cpu) {
    uint32_t fighter = FighterOfPlayer(cpu, cpu->gpr[3]);
    if (kViaPlayerWord && fighter != 0) fighter = FighterOfPlayer(cpu, Memory::Read32(fighter + kFighterPlayer));
    const costumes::BattleCostume* c =
        fighter != 0 ? Extended(Memory::Read32(fighter + kFighterId), Memory::Read32(fighter + kFighterCostume)) : nullptr;
    if (c == nullptr) {
        HookHub::Next(*S)(cpu);
        return;
    }
    const uint32_t costume = Memory::Read32(fighter + kFighterCostume);
    SlotSwap swap(c->fighter, c->record);
    Memory::Write32(fighter + kFighterCostume, 0);
    HookHub::Next(*S)(cpu);
    Memory::Write32(fighter + kFighterCostume, costume);
}

// A reader that takes (id, costume): the argument is 0 and slot 0 holds the record for the body.
template <const mods::Site* S>
void IdReaderEntry(CpuContext* cpu) {
    const costumes::BattleCostume* c = Extended(cpu->gpr[3], cpu->gpr[4]);
    if (c == nullptr) {
        HookHub::Next(*S)(cpu);
        return;
    }
    SlotSwap swap(c->fighter, c->record);
    cpu->gpr[4] = 0;
    HookHub::Next(*S)(cpu);
}

void InitShapeTableEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3];
    const costumes::BattleCostume* c =
        Memory::Contains(fighter + kFighterCostume, 4)
            ? Extended(Memory::Read32(fighter + kFighterId), Memory::Read32(fighter + kFighterCostume))
            : nullptr;
    if (c != nullptr) {
        cpu->gpr[5] = c->record + costumes::kRecordNames;
        g_oneShot = {true, fighter, c->record};
        Once("fighter.part_records: " + c->stringId + " takes its part record (InitShapeTable, SetupFighter's masks)");
    }
    HookHub::Next(site::game_CharaAction__InitShapeTable)(cpu);
}

void SetShapeVisibilityEntry(CpuContext* cpu) {
    if (g_oneShot.armed && cpu->gpr[3] == g_oneShot.fighter) {
        cpu->gpr[4] = Memory::Read32(g_oneShot.record + 0);
        cpu->gpr[5] = Memory::Read32(g_oneShot.record + 4);
        g_oneShot.armed = false;
    }
    HookHub::Next(site::game_CharaAction__SetShapeVisibility)(cpu);
}

// ---- fighter.costume_branch ----
void CmdBranchEntry(CpuContext* cpu) {
    const uint32_t ctx = cpu->gpr[3], command = cpu->gpr[4];
    uint32_t fighter = 0;
    if (costumes::LiveBattle().costumes.empty() || !Memory::Contains(command + kBranchCondition, 1) ||
        Memory::Read8(command + kBranchCondition) != kConditionModelVariant || !Memory::TryRead32(ctx + kCtxFighter, fighter) ||
        !Memory::Contains(fighter + kFighterCostume, 4)) {
        HookHub::Next(site::game_CharaAction__CmdBranch)(cpu);
        return;
    }
    const uint32_t id = Memory::Read32(fighter + kFighterId), costume = Memory::Read32(fighter + kFighterCostume);
    const costumes::BattleCostume* rows = costumes::LiveBattle().Find(id, costume);
    const costumes::Costume* planned = rows != nullptr ? costumes::Live().Find(rows->stringId) : nullptr;
    if (planned == nullptr) {
        HookHub::Next(site::game_CharaAction__CmdBranch)(cpu);
        return;
    }
    const costumes::Costume* logic = points::costume::Logic(*planned);
    const tables::Layout* layout = tables::LinkedLayout();
    GuestMemory memory;
    const uint32_t variant = logic == planned ? rows->logicVariant
                             : layout != nullptr ? costumes::VariantOf(*logic, *layout, memory)
                                                 : logic->index;
    char text[200];
    std::snprintf(text, sizeof(text), "fighter.costume_branch: %s branches on condition 0x21 as %s (variant %u)",
                  planned->stringId.c_str(), logic->stringId.c_str(), variant);
    Once(text);
    const Branch outer = g_branch;
    g_branch = {true, id, costume, variant};
    HookHub::Next(site::game_CharaAction__CmdBranch)(cpu);
    g_branch = outer;
}

}  // namespace

void Attach() {
    HookHub::AttachRuntime(site::game_CharaParam__GetModelVariant, &GetModelVariantEntry, "OpgaCostume_GetModelVariant");
    HookHub::AttachRuntime(site::game_BattleData__GetCharaHeadOffsetY, &GetCharaHeadOffsetYEntry, "OpgaCostume_GetCharaHeadOffsetY");
    HookHub::AttachRuntime(site::game_CharaParam__ResetModelState,
                           &PlayerReaderEntry<&site::game_CharaParam__ResetModelState, true>, "OpgaCostume_ResetModelState");
    HookHub::AttachRuntime(site::game_CharaParam__SetAllPartsVisible,
                           &PlayerReaderEntry<&site::game_CharaParam__SetAllPartsVisible, false>, "OpgaCostume_SetAllPartsVisible");
    HookHub::AttachRuntime(site::game_CharaParam__ApplyPartVisibility,
                           &PlayerReaderEntry<&site::game_CharaParam__ApplyPartVisibility, false>, "OpgaCostume_ApplyPartVisibility");
    HookHub::AttachRuntime(site::game_CharaParam__SetPartsVisibleByChara,
                           &IdReaderEntry<&site::game_CharaParam__SetPartsVisibleByChara>, "OpgaCostume_SetPartsVisibleByChara");
    HookHub::AttachRuntime(site::game_CharaParam__ApplyDefaultPartVisibility,
                           &IdReaderEntry<&site::game_CharaParam__ApplyDefaultPartVisibility>, "OpgaCostume_ApplyDefaultPartVisibility");
    HookHub::AttachRuntime(site::game_CharaAction__InitShapeTable, &InitShapeTableEntry, "OpgaCostume_InitShapeTable");
    HookHub::AttachRuntime(site::game_CharaAction__SetShapeVisibility, &SetShapeVisibilityEntry, "OpgaCostume_SetShapeVisibility");
    HookHub::AttachRuntime(site::game_CharaAction__CmdBranch, &CmdBranchEntry, "OpgaCostume_CmdBranch");
}

std::string DescribeRecord(uint32_t id, uint32_t costume) {
    const tables::Layout* layout = tables::LinkedLayout();
    if (layout == nullptr) return "no layout";
    GuestMemory memory;
    const uint32_t record = costumes::PartRecord(costumes::LiveBattle(), *layout, memory, id, costume);
    if (record == 0 || !Memory::Contains(record, costumes::kRecordSize)) return "no part record";
    uint32_t names = 0;
    while (names < costumes::kMaxParts && Memory::Read32(record + costumes::kRecordNames + 4 * names) != 0) ++names;
    char text[200];
    std::snprintf(text, sizeof(text), "record 0x%08X: +0 0x%X +4 0x%X +8 0x%X +C 0x%X, %u part(s)", record,
                  Memory::Read32(record), Memory::Read32(record + 4), Memory::Read32(record + 8), Memory::Read32(record + 0xC),
                  names);
    return text;
}

std::optional<float> HeadOffset(CpuContext& caller, uint32_t id, uint32_t index) {
    constexpr uint32_t kGetCharaHeadOffsetY = 0x800AD3F0u;
    CpuContext c = OpgaGuest::MakeCallContext(caller);
    c.gpr[3] = id;
    c.gpr[4] = index;
    CpuContextScope scope(&c);
    InvokeIndirectCpu(kGetCharaHeadOffsetY, &c);
    return static_cast<float>(c.fpr[1].d);
}

}  // namespace mods::costume_battle
