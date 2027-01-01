// The game side of the status side block (mods/status_side.h; docs/mod-system-phase9.md L2 and step 4): the six
// runtime-tier wraps of status.route (owner runtime:status), the blocks in mod RAM on fighter.param_reset, the guest
// calls (CharaStatus::Set, CharaParam::ChangeHp, CharaParam::GetDamageStatFactor) and the side slots on the status
// probe's lines (OPGA_TEST_STATUS_PROBE, mods/status_probe.h).
//
// Game facts (Ghidra opga, read-only, 2027-01-01; vault entities/status-effects):
// - CharaStatus::Set 800921F0(cp, id, s16 frames): returns for cp 0 (800921F4), id < 0 (800921FC), id > 0x13
//   (80092200); clears the active halfwords of 0xE-0x10 for an id of that group (8009220C-8009224C); writes active 1,
//   duration, elapsed 0, +6 0 (80092250-80092280); the order loop 80092270-800922C8 (max from 1, an inactive slot's byte
//   zeroed before it is read), order[id] = max + 1 (800922CC).
// - Clear 800921D4(cp, id): the active halfword only, no bound. GetActive 8009215C(cp, id): lhax +0x6C + 8 id, no bound.
//   GetOrder 80092048(cp, id): 0 for cp 0 or an inactive slot, else the byte +0x104 + id.
// - UpdateTimedEffects 800922DC(cp): per active slot elapsed + 1, the end when duration > 0 and elapsed > duration, else
//   the case (table 0x8033C2B8); case 0's tick is elapsed % 20 == 0 and ChangeHp(cp, -(trunc(0.5 max) / 100), 2, 0, 1)
//   (8009242C); after the loop +0x118 &= ~0x6000 and ~0x30000.
// - ChangeHp 80092F88(cp, s16 delta, flags, attack, fx): flags 2 stops at max - 1 taken; flags 0 may KO.
// - ApplyStatusEffect 8003B178(fighter, type): the burning contact (+0x234 & 0x20000000), the status 9 and oil clears run
//   for every type before the bound cmplwi 0x12 (8003B240); frames x GetDamageStatFactor(*(fighter +8), 6) 80094750
//   (f1) with fctiwz (8003B354-8003B388); Set(cp, r31, r30) at 8003B398.
#include "mods/status_side.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/mod_ram.h"
#include "mods/points/fighter_param.h"
#include "mods/sites.h"
#include "mods/status_content.h"
#include "mods/status_probe.h"

#include <cstdio>
#include <deque>
#include <map>
#include <string>
#include <vector>

OPGA_SITE(game_CharaStatus__Set)                   // 800921F0
OPGA_SITE(game_CharaStatus__Clear)                 // 800921D4
OPGA_SITE(game_CharaStatus__GetActive)             // 8009215C
OPGA_SITE(game_CharaStatus__GetOrder)              // 80092048
OPGA_SITE(game_CharaParam__UpdateTimedEffects)     // 800922DC
OPGA_SITE(game_CharaDamage__ApplyStatusEffect)     // 8003B178

namespace mods::status_side {

namespace {

constexpr uint32_t kStatusSet = 0x800921F0u;
constexpr uint32_t kChangeHp = 0x80092F88u;
constexpr uint32_t kGetDamageStatFactor = 0x80094750u;
constexpr uint32_t kFighterCp = 0x1E8, kFighterPlayer = 0x8;

class GameMemory final : public tables::GuestMemory {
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

GameMemory g_memory;
Rules g_rules;
std::map<uint32_t, uint32_t> g_blocks;  // CHARAPARAM -> its side block (mod RAM)
OwnerId g_owner;

// The status probe's view: the side slots last seen per CHARAPARAM and the events (refusals, resets) since its tick.
std::map<uint32_t, std::vector<Slot>> g_seen;
std::map<uint32_t, std::deque<std::string>> g_events;

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

std::string Name(uint32_t id) {
    const Rule* rule = g_rules.Find(id);
    if (id < kVanillaCount) return Hex(id).substr(2);
    return (rule != nullptr ? rule->stringId : std::string("status")) + " (" + Hex(id) + ")";
}

void Event(uint32_t cp, const std::string& text) {
    if (!status_probe::Armed()) return;
    g_events[cp].push_back(text);
}

uint32_t BlockOf(uint32_t cp, bool allocate) {
    if (cp == 0 || g_rules.side.empty()) return 0;
    const auto it = g_blocks.find(cp);
    if (it != g_blocks.end()) return it->second;
    if (!allocate) return 0;
    const uint32_t block = modram::AllocateQuiet(g_rules.BlockBytes(), kOwner, "status side block of CHARAPARAM " + Hex(cp), 8);
    if (block == 0) return 0;
    for (uint32_t i = 0; i < g_rules.BlockBytes(); ++i) Memory::Write8(block + i, 0);
    g_blocks[cp] = block;
    return block;
}

Block BlockFor(uint32_t cp, bool allocate) { return Block(g_memory, g_rules, cp, BlockOf(cp, allocate)); }

bool ValidCp(uint32_t cp) { return cp != 0 && Memory::Contains(cp, 0x138); }

// ---- the wraps ----

void SetEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_CharaStatus__Set);
    const uint32_t cp = cpu->gpr[3];
    const int32_t id = static_cast<int32_t>(cpu->gpr[4]);
    if (!g_rules.live || !ValidCp(cp) || id < 0) return next(cpu);
    const uint32_t u = static_cast<uint32_t>(id);
    const bool side = g_rules.SlotOf(u) >= 0;
    if (u >= kVanillaCount && !side) return next(cpu);  // 0x13 and unknown ids: the base's answer
    Block block = BlockFor(cp, side);
    if (const auto why = block.Refusal(u)) {
        Event(cp, "status: P" + std::to_string(Memory::Read16(cp + kPlayer) + 1) + " refused " + Name(u) + " (" + *why + ")");
        return;
    }
    for (const uint32_t other : block.ClearGroup(u)) {
        Event(cp, "status: P" + std::to_string(Memory::Read16(cp + kPlayer) + 1) + " group cleared " + Name(other) + " by " + Name(u));
    }
    if (side) {
        block.SetSide(u, static_cast<int16_t>(cpu->gpr[5] & 0xFFFFu));
    } else {
        next(cpu);
        block.AfterVanillaSet(u);
    }
    for (const uint32_t other : block.EndsOn(u)) {
        Event(cp, "status: P" + std::to_string(Memory::Read16(cp + kPlayer) + 1) + " ends_on ended " + Name(other) + " by " + Name(u));
    }
}

void ClearEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4];
    if (g_rules.live && ValidCp(cp) && g_rules.SlotOf(id) >= 0) {
        BlockFor(cp, false).ClearSide(id);
        return;
    }
    HookHub::Next(site::game_CharaStatus__Clear)(cpu);
}

void GetActiveEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4];
    if (g_rules.live && g_rules.SlotOf(id) >= 0) {
        cpu->gpr[3] = ValidCp(cp) ? static_cast<uint32_t>(static_cast<int32_t>(BlockFor(cp, false).Side(g_rules.SlotOf(id)).active)) : 0;
        return;
    }
    HookHub::Next(site::game_CharaStatus__GetActive)(cpu);
}

void GetOrderEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4];
    if (g_rules.live && g_rules.SlotOf(id) >= 0) {
        cpu->gpr[3] = ValidCp(cp) ? BlockFor(cp, false).Order(id) : 0;
        return;
    }
    HookHub::Next(site::game_CharaStatus__GetOrder)(cpu);
}

void UpdateTimedEffectsEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3];
    HookHub::Next(site::game_CharaParam__UpdateTimedEffects)(cpu);
    if (!g_rules.live || !ValidCp(cp) || BlockOf(cp, false) == 0) return;
    Block block = BlockFor(cp, false);
    const Block::TickResult result = block.Tick();
    for (const Block::Damage& d : result.damage) {
        OpgaGuest::Call(*cpu, kChangeHp, {cp, static_cast<uint32_t>(static_cast<int32_t>(d.delta)), d.flags, 0, 1});
    }
}

void ApplyStatusEffectEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3], type = cpu->gpr[4];
    HookHub::Next(site::game_CharaDamage__ApplyStatusEffect)(cpu);
    if (!g_rules.live) return;
    const auto it = g_rules.hitTypes.find(type);
    if (it == g_rules.hitTypes.end() || !Memory::Contains(fighter + kFighterCp, 4)) return;
    const uint32_t cp = Memory::Read32(fighter + kFighterCp);
    const Rule* rule = g_rules.Find(it->second);
    if (rule == nullptr || !ValidCp(cp)) return;
    int16_t frames = static_cast<int16_t>(rule->duration);
    if (rule->scaledByStat) {
        CpuContext c = OpgaGuest::MakeCallContext(*cpu);
        c.gpr[3] = Memory::Read32(fighter + kFighterPlayer);
        c.gpr[4] = 6;
        {
            CpuContextScope scope(&c);
            InvokeIndirectCpu(kGetDamageStatFactor, &c);
        }
        frames = ScaledFrames(rule->duration, static_cast<float>(c.fpr[1].d));
    }
    // As the base's own call at 8003B398: through CharaStatus::Set (this wrap's Set: refusals, groups, order, ends_on).
    OpgaGuest::Call(*cpu, kStatusSet, {cp, rule->id, static_cast<uint32_t>(static_cast<uint16_t>(frames))});
}

// ---- fighter.param_reset ----

void OnParamReset(points::fighter::ParamReset& r) {
    if (!g_rules.live || g_rules.side.empty()) return;
    const uint32_t block = BlockOf(r.cp, r.create);
    if (block == 0) return;
    Block b = BlockFor(r.cp, false);
    const std::vector<uint32_t> cleared = b.Reset();
    if (!cleared.empty()) {
        std::string names;
        for (const uint32_t id : cleared) names += (names.empty() ? "" : ", ") + Name(id);
        Event(r.cp, "status: P" + std::to_string(r.player + 1) + " side cleared by " + (r.create ? "create" : "reset") + ": " + names);
    }
}

// ---- the status probe's Extra ----

std::vector<Slot> ReadAll(uint32_t cp) {
    std::vector<Slot> slots(g_rules.side.size());
    Block b = BlockFor(cp, false);
    for (size_t i = 0; i < slots.size(); ++i) slots[i] = b.Side(static_cast<int>(i));
    return slots;
}

void ProbeChanges(const status_probe::Fighter& f, std::vector<std::string>& lines) {
    const std::string who = "P" + std::to_string(f.player + 1);
    auto events = g_events.find(f.cp);
    if (events != g_events.end()) {
        for (const std::string& e : events->second) lines.push_back(e);
        events->second.clear();
    }
    if (g_rules.side.empty()) return;
    const std::vector<Slot> now = ReadAll(f.cp);
    std::vector<Slot>& old = g_seen[f.cp];
    if (old.size() != now.size()) old.assign(now.size(), Slot{});
    bool orders = false;
    for (size_t i = 0; i < now.size(); ++i) {
        const Slot& a = old[i];
        const Slot& b = now[i];
        const std::string id = Name(g_rules.side[i]);
        if (a.active == 0 && b.active != 0) {
            lines.push_back("status: " + who + " set " + id + " dur " + std::to_string(b.duration) + " order " +
                            std::to_string(b.order) + (b.elapsed != 0 ? " elapsed " + std::to_string(b.elapsed) : ""));
        } else if (a.active != 0 && b.active == 0) {
            lines.push_back("status: " + who + " end " + id + " dur " + std::to_string(a.duration) + " elapsed " +
                            std::to_string(a.elapsed));
        } else if (b.active != 0 && b.elapsed < a.elapsed) {
            lines.push_back("status: " + who + " set " + id + " dur " + std::to_string(b.duration) + " order " +
                            std::to_string(b.order) + " (again, elapsed " + std::to_string(a.elapsed) + " -> " +
                            std::to_string(b.elapsed) + ")");
        } else if (b.active != 0 && b.duration != a.duration) {
            lines.push_back("status: " + who + " dur " + id + " " + std::to_string(a.duration) + " -> " + std::to_string(b.duration));
        }
        if ((a.active != 0 ? a.order : 0) != (b.active != 0 ? b.order : 0)) orders = true;
    }
    if (orders) {
        std::string text;
        for (size_t i = 0; i < now.size(); ++i) {
            if (now[i].active != 0) text += (text.empty() ? "" : " ") + Hex(g_rules.side[i]).substr(2) + ":" + std::to_string(now[i].order);
        }
        lines.push_back("order: " + who + " side " + (text.empty() ? "-" : text));
    }
    old = now;
}

void ProbeReset(const status_probe::Fighter& f) {
    if (!g_rules.side.empty()) g_seen[f.cp] = ReadAll(f.cp);
}

std::string ProbeSnapshot(const status_probe::Fighter& f) {
    const std::string text = SlotsText(f.cp);
    return text.empty() ? std::string() : "side " + text;
}

}  // namespace

void Attach() {
    g_owner = HookHub::RegisterOwner(kOwner, Tier::Runtime);
    HookHub::AttachRuntime(site::game_CharaStatus__Set, &SetEntry, "runtime:status set");
    HookHub::AttachRuntime(site::game_CharaStatus__Clear, &ClearEntry, "runtime:status clear");
    HookHub::AttachRuntime(site::game_CharaStatus__GetActive, &GetActiveEntry, "runtime:status get_active");
    HookHub::AttachRuntime(site::game_CharaStatus__GetOrder, &GetOrderEntry, "runtime:status get_order");
    HookHub::AttachRuntime(site::game_CharaParam__UpdateTimedEffects, &UpdateTimedEffectsEntry, "runtime:status tick");
    HookHub::AttachRuntime(site::game_CharaDamage__ApplyStatusEffect, &ApplyStatusEffectEntry, "runtime:status hit");
    // Before the status probe subscribes (mods::Boot arms it later), so a reset clears the block before the probe reads it.
    points::fighter::paramReset.Subscribe(g_owner, &OnParamReset);
    status_probe::AddExtra({&ProbeChanges, &ProbeReset, &ProbeSnapshot});
}

void Plan(const statuses::Plan& plan) {
    g_rules = FromPlan(plan);
    g_blocks.clear();
    if (!g_rules.live) return;
    std::string side, vanilla;
    for (const uint32_t id : g_rules.side) {
        const Rule& r = *g_rules.Find(id);
        side += (side.empty() ? "" : ", ") + r.stringId + " " + Hex(id) + (r.hitType ? " hit " + Hex(*r.hitType) : "") +
                (r.visible ? "" : " hidden");
    }
    for (const auto& [id, r] : g_rules.byId) {
        if (!r.vanilla) continue;
        if (r.visible && r.blocks.empty() && r.endsOn.empty()) continue;
        vanilla += (vanilla.empty() ? "" : ", ") + r.stringId + (r.visible ? "" : " hidden") +
                   (r.blocks.empty() ? "" : " blocks") + (r.endsOn.empty() ? "" : " ends_on");
    }
    std::fprintf(stderr, "[mods] status side block: %zu extended status(es)%s%s%s%s\n", g_rules.side.size(),
                 side.empty() ? "" : ": ", side.c_str(), vanilla.empty() ? "" : "; vanilla rules: ", vanilla.c_str());
    std::fflush(stderr);
}

const Rules& LiveRules() { return g_rules; }

bool Holds(uint32_t id) { return g_rules.SlotOf(id) >= 0; }

std::vector<std::pair<uint32_t, uint8_t>> ActiveSide(uint32_t cp) {
    std::vector<std::pair<uint32_t, uint8_t>> out;
    if (!g_rules.live || !ValidCp(cp) || BlockOf(cp, false) == 0) return out;
    const Block block = BlockFor(cp, false);
    for (size_t slot = 0; slot < g_rules.side.size(); ++slot) {
        const Slot s = block.Side(static_cast<int>(slot));
        if (s.active != 0) out.emplace_back(g_rules.side[slot], s.order);
    }
    return out;
}

std::string SlotsText(uint32_t cp) {
    if (g_rules.side.empty() || BlockOf(cp, false) == 0) return std::string();
    Block b = BlockFor(cp, false);
    std::string text;
    for (size_t i = 0; i < g_rules.side.size(); ++i) {
        const Slot s = b.Side(static_cast<int>(i));
        if (s.active == 0) continue;
        text += (text.empty() ? "" : ", ") + Name(g_rules.side[i]) + " dur " + std::to_string(s.duration) + " elapsed " +
                std::to_string(s.elapsed) + " order " + std::to_string(s.order);
    }
    return text;
}

}  // namespace mods::status_side
