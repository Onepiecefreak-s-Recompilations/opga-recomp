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
// - Phase 9 step 7: the six callers of Set are 80034F1C / 80034F3C (UpdatePreAction, the rule words), 80039A84
//   (ReactionBindThenSpawn), 80039CC8 (ReactionBindFall), 8003B1EC and 8003B398 (ApplyStatusEffect); the wrap tells
//   them by the return address. UpdateTimedEffects skips a slot whose active word is 0 entirely (lha 800922FC, beq to
//   the loop tail 800926C8) and touches nothing but the slots, ChangeHp and +0x118 (cleared & ~0x36000 after the loop):
//   the ground of the hide-and-run. ChangeHp clamps HP taken at 0..max (a heal of a fighter at full HP does nothing) and
//   spawns particle 0x65/0x45 for a positive amount with fx 1.
#include "mods/status_side.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/mod_ram.h"
#include "mods/points/fighter_param.h"
#include "mods/points/status.h"
#include "mods/sites.h"
#include "mods/status_content.h"
#include "mods/status_probe.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <optional>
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
// Set's return addresses (the bl + 4 of its six callers) and their causes (status.applied / applying).
constexpr uint32_t kApplySetReturn = 0x8003B39Cu;    // ApplyStatusEffect, the hit type's Set at 8003B398
constexpr uint32_t kContactSetReturn = 0x8003B1F0u;  // ApplyStatusEffect, the burning contact at 8003B1EC

namespace sp = ::mods::points::status;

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
bool g_active = false;                  // the wraps do more than the base body (Plan)
std::vector<uint32_t> g_takeover;       // vanilla ids hidden across UpdateTimedEffects' base body (L4): a data tick
                                        // or a status.tick provider
int g_applyDepth = 0;                   // > 0 inside ApplyStatusEffect's wrap (cause "hit")
// The answer status.from_hit gives the game's Set at 8003B398 (one ApplyStatusEffect at a time; nested calls save it).
struct Intercept {
    bool on = false;
    uint32_t cp = 0;
    int32_t status = -1;
    int16_t frames = 0;
};
Intercept g_intercept;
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

// ---- the step 7 points (mods/points/status.h) ----

std::string StringIdOf(uint32_t id) {
    const Rule* rule = g_rules.Find(id);
    return rule != nullptr ? rule->stringId : sp::StringIdOf(id);
}

const char* CauseOf(uint32_t lr) {
    switch (lr) {
    case kApplySetReturn: return "hit";
    case kContactSetReturn: return "contact";
    case 0x80034F20u:
    case 0x80034F40u: return "rule";      // UpdatePreAction, rule words 8 / 9
    case 0x80039A88u:
    case 0x80039CCCu: return "reaction";  // ReactionBindThenSpawn, ReactionBindFall
    default: return g_applyDepth > 0 ? "hit" : "set";
    }
}

void FireChange(EventPoint<sp::Change>& point, uint32_t cp, uint32_t id, const Slot& slot, const char* cause) {
    if (!point.HasSubscribers()) return;
    sp::Change c{cp, Memory::Read16(cp + kPlayer), id, StringIdOf(id), slot.duration, slot.elapsed, cause};
    point.Fire(c);
}

Slot SlotOf(Block& block, uint32_t id) {
    return id < kVanillaCount ? block.Vanilla(id) : block.Side(g_rules.SlotOf(id));
}

// The active statuses of a CHARAPARAM (vanilla and side), for the ended events of the wrapped functions.
std::vector<uint32_t> ActiveIds(Block& block) {
    std::vector<uint32_t> ids;
    for (uint32_t i = 0; i < kVanillaCount; ++i) {
        if (block.VanillaActive(i)) ids.push_back(i);
    }
    for (const uint32_t id : g_rules.side) {
        if (block.Active(id)) ids.push_back(id);
    }
    return ids;
}

// ---- the wraps ----

void SetEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_CharaStatus__Set);
    const uint32_t cp = cpu->gpr[3];
    int32_t id = static_cast<int32_t>(cpu->gpr[4]);
    if (!g_active || !ValidCp(cp) || id < 0) return next(cpu);
    // status.from_hit's answer replaces the game's Set at 8003B398 (ApplyStatusEffectEntry).
    if (g_intercept.on && cpu->lr == kApplySetReturn && g_intercept.cp == cp) {
        g_intercept.on = false;
        if (g_intercept.status < 0) return;
        cpu->gpr[4] = static_cast<uint32_t>(g_intercept.status);
        cpu->gpr[5] = static_cast<uint32_t>(static_cast<uint16_t>(g_intercept.frames));
        id = g_intercept.status;
    }
    const uint32_t u = static_cast<uint32_t>(id);
    const bool side = g_rules.SlotOf(u) >= 0;
    if (u >= kVanillaCount && !side) return next(cpu);  // 0x13 and unknown ids: the base's answer
    const uint32_t player = Memory::Read16(cp + kPlayer);
    const std::string who = "status: P" + std::to_string(player + 1);
    Block block = BlockFor(cp, side);
    if (const auto why = block.Refusal(u)) {
        Event(cp, who + " refused " + Name(u) + " (" + *why + ")");
        return;
    }
    const char* cause = CauseOf(cpu->lr);
    const int16_t frames = static_cast<int16_t>(cpu->gpr[5] & 0xFFFFu);
    if (sp::applying.HasSubscribers()) {
        sp::Applying a{cp, player, u, StringIdOf(u), frames, cause};
        if (!sp::applying.Allowed(a)) {
            Event(cp, who + " refused " + Name(u) + " (denied by status.applying)");
            return;
        }
    }
    const bool events = sp::applied.HasSubscribers() || sp::ended.HasSubscribers();
    const bool wasActive = block.Active(u);
    std::vector<uint32_t> before;
    if (events) before = ActiveIds(block);
    std::vector<std::pair<uint32_t, Slot>> beforeSlots;
    for (const uint32_t other : before) beforeSlots.emplace_back(other, SlotOf(block, other));
    const std::vector<uint32_t> grouped = block.ClearGroup(u);
    for (const uint32_t other : grouped) Event(cp, who + " group cleared " + Name(other) + " by " + Name(u));
    if (side) {
        block.SetSide(u, frames);
    } else {
        next(cpu);
        block.AfterVanillaSet(u);
    }
    const std::vector<uint32_t> endedOn = block.EndsOn(u);
    for (const uint32_t other : endedOn) Event(cp, who + " ends_on ended " + Name(other) + " by " + Name(u));
    if (!events) return;
    // Ended: every status that was on and is off now (the group clears, the base's own 0xE-0x10 clear, ends_on).
    for (const auto& [other, slot] : beforeSlots) {
        if (other == u || block.Active(other)) continue;
        const bool byEndsOn = std::find(endedOn.begin(), endedOn.end(), other) != endedOn.end();
        FireChange(sp::ended, cp, other, slot, byEndsOn ? "ends_on" : "group");
    }
    if (!wasActive && block.Active(u)) FireChange(sp::applied, cp, u, SlotOf(block, u), cause);
}

void ClearEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4];
    if (!g_active || !ValidCp(cp) || id >= 0x100u) return HookHub::Next(site::game_CharaStatus__Clear)(cpu);
    const bool side = g_rules.SlotOf(id) >= 0;
    Block block = BlockFor(cp, false);
    const bool was = (id < kVanillaCount || side) && block.Active(id);
    const Slot slot = was ? SlotOf(block, id) : Slot{};
    if (side) {
        block.ClearSide(id);
    } else {
        HookHub::Next(site::game_CharaStatus__Clear)(cpu);
    }
    if (was && !block.Active(id)) FireChange(sp::ended, cp, id, slot, "clear");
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

void ChangeHp(const CpuContext& cpu, uint32_t cp, int32_t amount, bool canKo) {
    if (amount == 0) return;
    OpgaGuest::Call(cpu, kChangeHp, {cp, static_cast<uint32_t>(amount), canKo ? 0u : 2u, 0, 1});
}

// The status.tick chain of one status: a provider of its string id, else base.
int32_t TickChain(const std::string& key, sp::Tick& ctx, const std::function<int32_t(sp::Tick&)>& base) {
    if (sp::tick.HasSubscribers() && sp::tick.Provided(key)) return sp::tick.Call(key, ctx, base);
    return base(ctx);
}

// A vanilla status of g_takeover after the base body ran without it (L4): elapsed + 1 and the end as the base's loop,
// then status.tick, whose vanilla() is the edit's data tick or the game's case run alone.
void TakeoverTick(CpuContext* cpu, const CpuContext& entry, uint32_t cp, uint32_t id, uint32_t flags) {
    Block block = BlockFor(cp, false);
    Slot s = block.Vanilla(id);
    s.elapsed = static_cast<int16_t>(s.elapsed + 1);
    if (s.duration > 0 && s.elapsed > s.duration) {
        s.active = 0;
        block.WriteVanilla(id, s);
        FireChange(sp::ended, cp, id, s, "time");
        return;
    }
    block.WriteVanilla(id, s);
    const Rule* rule = g_rules.Find(id);
    sp::Tick ctx{cp, Memory::Read16(cp + kPlayer), id, StringIdOf(id), s.duration, s.elapsed, rule != nullptr && rule->canKo};
    const int32_t amount = TickChain(ctx.statusId, ctx, [&](sp::Tick& c) -> int32_t {
        if (rule != nullptr && rule->editTick) {
            return DataTick(*rule, static_cast<int16_t>(c.elapsed), static_cast<int16_t>(Memory::Read16(cp + kMaxHp)));
        }
        // The game's case alone: the other 18 words hidden, elapsed - 1, the frame's flags back, the base body again.
        const Hidden others = Isolate(g_memory, cp, id, flags);
        CpuContext again = entry;
        {
            CpuContextScope scope(&again);
            HookHub::Next(site::game_CharaParam__UpdateTimedEffects)(&again);
        }
        Restore(g_memory, cp, others);
        return 0;
    });
    ChangeHp(*cpu, cp, amount, ctx.canKo);
    // The case may end the slot (none does: the end test is the loop's); a provider's Clear fires its own event.
}

void UpdateTimedEffectsEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3];
    const SiteEntry next = HookHub::Next(site::game_CharaParam__UpdateTimedEffects);
    if (!g_active || !ValidCp(cp)) return next(cpu);
    const CpuContext entry = *cpu;
    const uint32_t flags = Memory::Read32(cp + kFrameFlags);
    Block vanilla = BlockFor(cp, false);
    const bool endedEvents = sp::ended.HasSubscribers();
    Slot before[kVanillaCount];
    if (endedEvents) {
        for (uint32_t i = 0; i < kVanillaCount; ++i) before[i] = vanilla.Vanilla(i);
    }
    const Hidden hidden = Hide(g_memory, cp, g_takeover);
    next(cpu);
    Restore(g_memory, cp, hidden);
    if (endedEvents) {
        for (uint32_t i = 0; i < kVanillaCount; ++i) {
            if (before[i].active == 0 || vanilla.VanillaActive(i)) continue;
            Slot s = vanilla.Vanilla(i);
            FireChange(sp::ended, cp, i, s, "time");
        }
    }
    for (const auto& [id, word] : hidden) TakeoverTick(cpu, entry, cp, id, flags);
    if (BlockOf(cp, false) == 0) return;
    Block block = BlockFor(cp, false);
    const Block::TickResult result = block.Tick();
    for (const uint32_t id : result.ended) {
        Slot s = block.Side(g_rules.SlotOf(id));
        FireChange(sp::ended, cp, id, s, "time");
    }
    for (const uint32_t id : result.running) {
        const Rule* rule = g_rules.Find(id);
        if (rule == nullptr) continue;
        const Block::Damage* data = nullptr;
        for (const Block::Damage& d : result.damage) {
            if (d.id == id) data = &d;
        }
        const Slot s = block.Side(g_rules.SlotOf(id));
        sp::Tick ctx{cp, Memory::Read16(cp + kPlayer), id, rule->stringId, s.duration, s.elapsed, rule->canKo};
        const int32_t amount = TickChain(rule->stringId, ctx, [data](sp::Tick&) -> int32_t { return data ? data->delta : 0; });
        ChangeHp(*cpu, cp, amount, ctx.canKo);
    }
}

// GetDamageStatFactor(player, 6) 80094750 -> f1 (the factor ApplyStatusEffect scales by).
float StatFactor(const CpuContext& cpu, uint32_t fighter) {
    CpuContext c = OpgaGuest::MakeCallContext(cpu);
    c.gpr[3] = Memory::Read32(fighter + kFighterPlayer);
    c.gpr[4] = 6;
    {
        CpuContextScope scope(&c);
        InvokeIndirectCpu(kGetDamageStatFactor, &c);
    }
    return static_cast<float>(c.fpr[1].d);
}

// A status id status.from_hit may answer: one with a slot (vanilla 0-0x12 with an entry, an added one); else none.
bool Answerable(int32_t status) {
    if (status < 0) return false;
    const Rule* rule = g_rules.Find(static_cast<uint32_t>(status));
    return rule != nullptr && (rule->vanilla ? status < static_cast<int32_t>(kVanillaCount) : g_rules.SlotOf(rule->id) >= 0);
}

void ApplyStatusEffectEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3], type = cpu->gpr[4];
    const SiteEntry next = HookHub::Next(site::game_CharaDamage__ApplyStatusEffect);
    if (!g_active || !Memory::Contains(fighter + kFighterCp, 4)) return next(cpu);
    const uint32_t cp = Memory::Read32(fighter + kFighterCp);
    if (!ValidCp(cp)) return next(cpu);
    const HitAnswer plan = g_rules.FromHit(type);
    sp::FromHit ctx{cpu, fighter, cp, Memory::Read16(cp + kPlayer), type, plan.status, static_cast<int32_t>(plan.frames),
                    plan.scaled, type};
    ++g_applyDepth;
    sp::fromHit.Run(ctx, [&](sp::FromHit& c) {
        // A before half that changed only the hit type gets the new hit type's answer.
        if (c.hitType != type && c.status == plan.status && c.frames == plan.frames && c.scaled == plan.scaled) {
            const HitAnswer now = g_rules.FromHit(c.hitType);
            c.status = now.status;
            c.frames = static_cast<int32_t>(now.frames);
            c.scaled = now.scaled;
        }
        if (c.status >= 0 && !Answerable(c.status)) {
            HookHub::Note("status.from_hit: status " + std::to_string(c.status) + " has no slot; the hit gives none");
            c.status = -1;
        }
        cpu->gpr[4] = c.hitType;
        const std::optional<HitAnswer> game = GameCase(c.hitType);
        const HitAnswer asked{c.status, c.frames, c.scaled};
        const bool same = game && *game == asked;
        int16_t frames = static_cast<int16_t>(c.frames);
        if (c.status >= 0 && c.scaled && !same) frames = ScaledFrames(c.frames, StatFactor(*cpu, fighter));
        const Intercept saved = g_intercept;
        g_intercept = Intercept{game && !same, cp, c.status, frames};
        next(cpu);
        g_intercept = saved;
        // A hit type without a case (0, 4, 5, 0xB, above 0x12): the answer's Set after the base body, as the base's own
        // call at 8003B398 would (through this Set wrap: refusals, vetoes, groups, order, ends_on).
        if (!game && c.status >= 0) {
            OpgaGuest::Call(*cpu, kStatusSet, {cp, static_cast<uint32_t>(c.status), static_cast<uint32_t>(static_cast<uint16_t>(frames))});
        }
    });
    --g_applyDepth;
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
    // Step 7 (L4): the vanilla statuses hidden across UpdateTimedEffects' base body: an edit's data tick or a
    // status.tick provider of its string id. A provider key that names no status with a slot is a hub note.
    g_takeover = g_rules.dataTicks;
    if (sp::tick.HasSubscribers()) {
        for (const std::string& key : sp::tick.Keys()) {
            const Rule* found = nullptr;
            for (const auto& [id, rule] : g_rules.byId) {
                if (rule.stringId == key) found = &rule;
            }
            if (found == nullptr) {
                HookHub::Note("provider status.tick key " + key + ": no status with a slot has this id; never called");
                continue;
            }
            if (found->vanilla && std::find(g_takeover.begin(), g_takeover.end(), found->id) == g_takeover.end()) {
                g_takeover.push_back(found->id);
            }
        }
        std::sort(g_takeover.begin(), g_takeover.end());
    }
    g_active = g_rules.live || !g_takeover.empty() || sp::AnySubscribed();
    if (!g_takeover.empty()) {
        std::string ids;
        for (const uint32_t id : g_takeover) ids += (ids.empty() ? "" : ", ") + g_rules.Find(id)->stringId;
        std::fprintf(stderr, "[mods] status ticks taken over (L4): %s\n", ids.c_str());
        std::fflush(stderr);
    }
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

bool Active() { return g_active; }

std::optional<Slot> Read(uint32_t cp, uint32_t id) {
    if (!ValidCp(cp)) return std::nullopt;
    if (id < kVanillaCount) {
        if (g_rules.Find(id) == nullptr) return std::nullopt;  // 8, 0xA, 0xB: no entries
        Block b = BlockFor(cp, false);
        Slot s = b.Vanilla(id);
        s.order = b.Order(id);
        return s;
    }
    const int slot = g_rules.SlotOf(id);
    if (slot < 0) return std::nullopt;
    return BlockFor(cp, false).Side(slot);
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
