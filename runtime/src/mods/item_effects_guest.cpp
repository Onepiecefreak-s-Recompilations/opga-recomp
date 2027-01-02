// The game side of the item-effect side block (mods/item_effects.h; docs/mod-system-phase9.md L3, step 5; internal route
// item_effect.route of projects/opga/tables.toml): runtime-tier handlers on the six slot functions of CharaParam and on
// CharaStateFx::Update, the side blocks' lifetime on fighter.param_reset, the event status.fx_after and the status
// probe's lines of the extended slots. Without an extended item effect in the plan every handler runs the game's code
// alone.
#include "mods/item_effects.h"

#include "guest_abi/cpu_context.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/points/fighter_param.h"
#include "mods/points/item_effect.h"
#include "mods/sites.h"
#include "mods/status_probe.h"

#include <array>
#include <cstdio>
#include <set>
#include <string>

OPGA_SITE(game_CharaParam__GetStatusTimer)            // 80092708
OPGA_SITE(game_CharaParam__GetStatusValue)            // 80092728
OPGA_SITE(game_CharaParam__ClearStatus)               // 80092748
OPGA_SITE(game_CharaParam__SetStatusForDuration)      // 8009276C
OPGA_SITE(game_CharaParam__SetStatusDefaultDuration)  // 80092824
OPGA_SITE(game_CharaParam__Update)                    // 80093460
OPGA_SITE(game_CharaStateFx__Update)                  // 80082BE4

namespace mods::item_effects {

EventPoint<FxAfter> fxAfter("status.fx_after");
EventPoint<FxAfter> fxBefore("status.fx_before");

namespace {

bool Routed(uint32_t id) { return Active() && Find(id) != nullptr; }

namespace ip = ::mods::points::item_effect;

// Phase 9 step 11: item_effect.applying around a setter of a slot with an entry (vanilla 0-9, extended). frames is
// the call's (SetStatusForDuration) or the default (-1 for SetStatusDefaultDuration: the game's 900 / 0, or the
// extended entry's frames). set(frames, changed) runs the set (not called when denied).
template <typename SetFn>
void WithApplying(CpuContext* cpu, uint32_t cp, uint32_t id, int32_t frames, bool byDefault, SetFn&& set) {
    if (!ip::applying.HasSubscribers() || cp == 0 || !Memory::Contains(cp + 0x132, 2) || !ip::HasSlot(id)) return set(frames, false);
    ip::Applying ctx{cp, Memory::Read16(cp + 0x132), id, ip::StringIdOf(id), frames, byDefault, true};
    ip::applying.Run(ctx, [&](ip::Applying& c) {
        if (!c.allow) return;
        set(c.frames, c.frames != frames);
    });
    (void)cpu;
}

int32_t DefaultFrames(uint32_t id) {
    if (const Definition* d = Find(id)) return d->timed ? d->frames : 0;
    return (id <= 3 || id == 9) ? kDefaultFrames : 0;
}

// SetStatusForDuration(cp, slot, s16 frames).
void SetForEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4];
    WithApplying(cpu, cp, id, static_cast<int16_t>(cpu->gpr[5] & 0xFFFFu), false, [&](int32_t frames, bool) {
        cpu->gpr[5] = static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(frames)));
        if (Routed(id)) {
            SetFor(cp, id, static_cast<int16_t>(frames));
            return;
        }
        HookHub::Next(site::game_CharaParam__SetStatusForDuration)(cpu);
        if (Active()) AfterVanillaSet(cp, id);
    });
}

// SetStatusDefaultDuration(cp, slot).
void SetDefaultEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4];
    WithApplying(cpu, cp, id, DefaultFrames(id), true, [&](int32_t frames, bool changed) {
        if (Routed(id)) {
            if (changed) SetFor(cp, id, static_cast<int16_t>(frames));
            else SetDefault(cp, id);
            return;
        }
        HookHub::Next(site::game_CharaParam__SetStatusDefaultDuration)(cpu);
        // A changed duration of a timed vanilla slot (0-3, 9): its frames word, as SetStatusForDuration would write it.
        if (changed && id < kVanillaSlots && (id <= 3 || id == 9)) Memory::Write16(cp + kSlots + 8 * id + 4, static_cast<uint16_t>(static_cast<int16_t>(frames)));
        if (Active()) AfterVanillaSet(cp, id);
    });
}

// ClearStatus(cp, slot).
void ClearEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4];
    if (Routed(id)) {
        Clear(cp, id);
        return;
    }
    HookHub::Next(site::game_CharaParam__ClearStatus)(cpu);
    if (Active()) AfterVanillaClear(cp, id);
}

// GetStatusValue(cp, slot) -> the active word; acts_as answers 1 for a vanilla slot that is 0.
void ValueEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4], lr = cpu->lr;
    if (Routed(id)) {
        cpu->gpr[3] = cp != 0 ? Value(cp, id) : 0;
        return;
    }
    HookHub::Next(site::game_CharaParam__GetStatusValue)(cpu);
    // Phase 9 step 11: a forced or hidden answer for one call of the game (item_effect.armor / can_guard).
    if (static_cast<int32_t>(id) == HiddenValue() && lr != kFxLoopCall) {
        cpu->gpr[3] = 0;
        return;
    }
    if (static_cast<int32_t>(id) == ForcedValue() && lr != kFxLoopCall) {
        cpu->gpr[3] = 1;
        return;
    }
    if (!Active() || cpu->gpr[3] != 0 || cp == 0 || id >= kVanillaSlots || lr == kFxLoopCall) return;
    if (const uint32_t acting = ActingFor(cp, id)) {
        cpu->gpr[3] = 1;
        Record(cp, acting, id, lr);
    }
}

// GetStatusTimer(cp, slot) -> the frames left (s16, sign-extended).
void TimerEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3], id = cpu->gpr[4];
    if (Routed(id)) {
        cpu->gpr[3] = cp != 0 ? static_cast<uint32_t>(static_cast<int32_t>(Timer(cp, id))) : 0;
        return;
    }
    HookHub::Next(site::game_CharaParam__GetStatusTimer)(cpu);
}

// CharaParam::Update(cp): the game's countdown, then the side block's.
void UpdateEntry(CpuContext* cpu) {
    const uint32_t cp = cpu->gpr[3];
    HookHub::Next(site::game_CharaParam__Update)(cpu);
    if (Active() && cp != 0) Countdown(cp);
}

// CharaStateFx::Update(fighter): the mirror bits around the game's code, then status.fx_after.
void StateFxEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3];
    const bool active = Active() && fighter != 0 && Memory::Contains(fighter + kMirror, 4);
    const bool around = (fxAfter.SubscriberCount() != 0 || fxBefore.SubscriberCount() != 0) && fighter != 0 &&
                        Memory::Contains(fighter + 0x64D8, 2) && Memory::Contains(fighter + kCp, 4);
    FxAfter ctx{cpu, fighter, around ? Memory::Read32(fighter + kCp) : 0u,
                around ? static_cast<int16_t>(Memory::Read16(fighter + 0x64D8)) : int16_t{0}};
    if (around && fxBefore.SubscriberCount() != 0) fxBefore.Fire(ctx);
    if (active) MirrorBefore(fighter);
    HookHub::Next(site::game_CharaStateFx__Update)(cpu);
    if (active) MirrorAfter(fighter);
    if (around && fxAfter.SubscriberCount() != 0) {
        ctx.cp = Memory::Read32(fighter + kCp);
        fxAfter.Fire(ctx);
    }
}

// ---- the status probe's lines of the extended slots (mods/status_probe.h) ----

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

struct Seen {
    uint32_t active = 0;
    int16_t frames = 0;
    std::set<std::pair<uint32_t, uint32_t>> acts;  // (slot, caller) already shown
};
std::map<std::pair<uint32_t, uint32_t>, Seen> g_seen;  // (player, id)

std::string Name(const Definition& d) { return d.stringId + " (" + Hex(d.id) + ")"; }

std::string ActsText(uint32_t cp, const Definition& d) {
    std::map<uint32_t, std::string> bySlot;
    for (const auto& [key, count] : ActsOf(cp, d.id)) {
        std::string& text = bySlot[key.first];
        text += (text.empty() ? "" : ", ") + CallerName(key.second) + " " + std::to_string(count);
    }
    std::string text;
    for (const auto& [slot, callers] : bySlot) text += (text.empty() ? "" : "; ") + ("slot " + std::to_string(slot) + ": " + callers);
    return text;
}

void ProbeChanges(const status_probe::Fighter& f, std::vector<std::string>& lines) {
    if (!Active() || BlockOf(f.cp) == 0) return;
    const std::string who = "P" + std::to_string(f.player + 1);
    for (const Definition& d : Definitions()) {
        Seen& old = g_seen[{f.player, d.id}];
        const uint32_t active = Value(f.cp, d.id);
        const int16_t frames = Timer(f.cp, d.id);
        const std::string value = active != 1 && active != 0 ? " value " + Hex(active) : "";
        if (old.active == 0 && active != 0) {
            lines.push_back("effect: " + who + " " + Name(d) + " on " + std::to_string(frames) + value);
            old.acts.clear();
        } else if (old.active != 0 && active == 0) {
            const std::string acts = ActsText(f.cp, d);
            if (!acts.empty()) lines.push_back("acts: " + who + " " + Name(d) + " answered " + acts);
            lines.push_back("effect: " + who + " " + Name(d) + " off");
        } else if (active != 0 && frames > old.frames) {
            lines.push_back("effect: " + who + " " + Name(d) + " on " + std::to_string(frames) + value + " (again)");
            old.acts.clear();
        }
        if (active != 0) {
            for (const auto& [key, count] : ActsOf(f.cp, d.id)) {
                if (!old.acts.insert(key).second) continue;
                lines.push_back("acts: " + who + " " + Name(d) + " answers slot " + std::to_string(key.first) + " for " +
                                CallerName(key.second) + " (" + Hex(key.second) + ")");
            }
        }
        old.active = active;
        old.frames = frames;
    }
}

void ProbeReset(const status_probe::Fighter& f) {
    for (const Definition& d : Definitions()) {
        Seen& s = g_seen[{f.player, d.id}];
        s.active = BlockOf(f.cp) != 0 ? Value(f.cp, d.id) : 0;
        s.frames = BlockOf(f.cp) != 0 ? Timer(f.cp, d.id) : 0;
        s.acts.clear();
    }
}

std::string ProbeSnapshot(const status_probe::Fighter& f) {
    if (!Active() || BlockOf(f.cp) == 0) return "";
    std::string text;
    for (const Definition& d : Definitions()) {
        if (Value(f.cp, d.id) == 0) continue;
        const std::string acts = ActsText(f.cp, d);
        text += (text.empty() ? "" : ", ") + Hex(d.id) + " left " + std::to_string(Timer(f.cp, d.id)) +
                (acts.empty() ? "" : " (acts " + acts + ")");
    }
    return text.empty() ? "" : "side effects " + text;
}

}  // namespace

void Attach() {
    HookHub::AttachRuntime(site::game_CharaParam__SetStatusForDuration, &SetForEntry, "runtime:item-effects SetStatusForDuration");
    HookHub::AttachRuntime(site::game_CharaParam__SetStatusDefaultDuration, &SetDefaultEntry, "runtime:item-effects SetStatusDefaultDuration");
    HookHub::AttachRuntime(site::game_CharaParam__ClearStatus, &ClearEntry, "runtime:item-effects ClearStatus");
    HookHub::AttachRuntime(site::game_CharaParam__GetStatusValue, &ValueEntry, "runtime:item-effects GetStatusValue");
    HookHub::AttachRuntime(site::game_CharaParam__GetStatusTimer, &TimerEntry, "runtime:item-effects GetStatusTimer");
    HookHub::AttachRuntime(site::game_CharaParam__Update, &UpdateEntry, "runtime:item-effects CharaParam::Update");
    HookHub::AttachRuntime(site::game_CharaStateFx__Update, &StateFxEntry, "runtime:item-effects CharaStateFx::Update");
    const OwnerId owner = HookHub::RegisterOwner("runtime:item-effects", Tier::Runtime);
    points::fighter::paramReset.Subscribe(owner, [](points::fighter::ParamReset& r) { OnParamReset(r.cp, r.player, r.create); });
    status_probe::AddExtra({&ProbeChanges, &ProbeReset, &ProbeSnapshot});
}

}  // namespace mods::item_effects
