// Group item_effect (mods/points/item_effect.h; docs/mod-system-phase9.md step 11): the six points, their runtime-tier
// handlers on TryArmorAbsorb, AttackCheck, AttackExit, CheckCommand and GuardMain, the guard break around the game's
// ResolveHitResult (inside status_behaviour's handler), the query and actions, the script bindings and the status
// probe's lines (armor / guard / can_guard).
//
// Game facts (Ghidra opga, read-only, 2027-01-02; vault entities/status-effects "Item effects (slots 0-9)"):
// - TryArmorAbsorb 8003E220(fighter) -> r3: 0 unless GetStatusValue(cp, 1) (8003E25C) or fighter +0x28 & 0x40000000
//   (8003E290); 0 for +0x2038 & 2, without a pending hit (+0x2C & 0x4000), for attack classes (+0x1FD4) 0x18-0x1B and
//   reactions (+0x1FD8) 7, 8, 0x10-0x13, 0x15; else the damage (AddHp 8003E4C0) and 1 (DamageCheck 8003F79C then skips
//   the reaction).
// - AttackCheck 80033CAC(fighter, first move, last move) -> r3: fighter +0x230 & 0x100 (the jewel, 80033E50) or, for
//   move 0x15, & 0x1000 (slot 9, 80033E58) skip HasSkillCharges / AddSkillCharges; the move goes to +0x61B0 (80033D58).
// - AttackExit 80032278(fighter): +0x230 & 0x80 -> cleared, ClearStatus(cp, 3) 80032390; & 0x800 -> ClearStatus(cp, 9)
//   800323B0 (AttackMain set them when the move used the slot: 800328BC / 80032960 / 800329F4, 800328FC).
// - CheckCommand 800343DC(fighter, command) -> r3: command 0x25 (guard) refused for GetStatusValue(cp, 4) 8003464C or
//   (cp, 0) 80034664 and other states; a buffered command equal to it forces 1 (800347E8). r3 is a bool. With fighter
//   +0x28 & 0x40 (the pending grab, set by ItemThrowMain 8002E254) and a target (FindTargetExcept 80093E50, 800344A4) a
//   0x25 query is answered as command 0x30 (r29 = 0x30 at 800344B4, +0x28 |= 0x80 at 800344C0); 0x40 is cleared either
//   way (800344E4). Its callers are action-table entries only (BattleApi::UpdateJobs 80045684 at 80045804): grab 0x30
//   entry 802E8BE8 (GrabMain 8002D8B8), guard 0x25 entry 802E8C88 (GuardMain).
// - GuardMain 80031C20(fighter) -> r3 0 ends the guard: +0x64A2 == 0x28, GetStatusValue(cp, 4) 80031E30 or (cp, 0)
//   80031E4C.
// - ResolveHitResult 800543A0: breaks = hitter +0x40 & 0x481 (80054494) or hitter +0x3C & 0x1000000; shielded =
//   defender +0x40 & 2 (800544CC) or defender +0x34 & 0x400000, cancelled by hitter +0x3C & 0x80; a fighter's hit object
//   is fighter +0x1F0, so +0x40 is fighter +0x230.
#include "mods/points/item_effect.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/item_effects.h"
#include "mods/points/status.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"
#include "mods/status_behaviour.h"
#include "mods/status_content.h"
#include "mods/status_probe.h"

#include <cstdio>
#include <deque>
#include <map>

OPGA_SITE(game_CharaDamage__TryArmorAbsorb)   // 8003E220
OPGA_SITE(game_CharaAction__AttackCheck)      // 80033CAC
OPGA_SITE(game_CharaAction__AttackExit)       // 80032278
OPGA_SITE(game_CharaAction__CheckCommand)     // 800343DC
OPGA_SITE(game_CharaAction__GuardMain)        // 80031C20

namespace mods::points::item_effect {

PhasedFilterPoint<Applying> applying("item_effect.applying");
FilterPoint<Mirror, uint32_t> mirror("item_effect.mirror");
PhasedFilterPoint<GuardBreak> guardBreak("item_effect.guard_break");
PhasedFilterPoint<Armor> armor("item_effect.armor");
FilterPoint<FreeSkill, bool> freeSkill("item_effect.free_skill");
VetoPoint<CanGuard> canGuard("item_effect.can_guard");

namespace {

constexpr uint32_t kSetFor = 0x8009276Cu, kSetDefault = 0x80092824u, kClearStatus = 0x80092748u;
constexpr uint32_t kCp = 0x1E8, kCpPlayer = 0x132, kMirror = 0x230, kFlags28 = 0x28, kArmorBit = 0x40000000u;
constexpr uint32_t kHitOfFighter = 0x1F0, kMove = 0x61B0, kAttackClass = 0x1FD4, kReaction = 0x1FD8;
constexpr uint32_t kJewel = 0x100, kSlot9 = 0x1000, kUsedJewel = 0x80, kUsedSlot9 = 0x800;
constexpr uint32_t kBreaks = 0x481, kBreaks3C = 0x1000000, kShield = 0x2, kShield34 = 0x400000;
constexpr uint32_t kGuardCommand = 0x25;

uint32_t PlayerOf(uint32_t fighter) {
    if (fighter == 0 || !Memory::Contains(fighter + kCp, 4)) return 0;
    const uint32_t cp = Memory::Read32(fighter + kCp);
    return cp != 0 && Memory::Contains(cp + kCpPlayer, 2) ? Memory::Read16(cp + kCpPlayer) : 0;
}

bool ValidFighter(uint32_t fighter) { return fighter != 0 && Memory::Contains(fighter, 0x6500); }

// ---- the status probe's lines ----

std::map<uint32_t, std::deque<std::string>> g_events;  // player -> lines
uint64_t g_probeFrame = 0;
std::map<uint32_t, uint64_t> g_guardFrame, g_denyFrame, g_grabFrame;

void Event(uint32_t player, const std::string& text) {
    if (status_probe::Armed()) g_events[player].push_back(text);
}

void ProbeChanges(const status_probe::Fighter& f, std::vector<std::string>& lines) {
    if (f.player == 0) ++g_probeFrame;
    auto it = g_events.find(f.player);
    if (it == g_events.end()) return;
    for (const std::string& line : it->second) lines.push_back(line);
    it->second.clear();
}
void ProbeReset(const status_probe::Fighter&) {}
std::string ProbeSnapshot(const status_probe::Fighter&) { return std::string(); }

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}
std::string Who(uint32_t player) { return "P" + std::to_string(player + 1); }

// ---- item_effect.armor ----

void ArmorEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3];
    const SiteEntry next = HookHub::Next(site::game_CharaDamage__TryArmorAbsorb);
    if (!ValidFighter(fighter)) return next(cpu);
    const uint32_t cp = Memory::Read32(fighter + kCp);
    if (cp == 0 || !Memory::Contains(cp, 0x138)) return next(cpu);
    const uint32_t player = PlayerOf(fighter);
    Armor ctx{player, Memory::Read32(fighter + kAttackClass), Memory::Read32(fighter + kReaction), false, false};
    const bool slot1 = Memory::Read32(cp + item_effects::kSlots + 8) != 0 || item_effects::ActingFor(cp, 1) != 0;
    const bool vanilla = slot1 || (Memory::Read32(fighter + kFlags28) & kArmorBit) != 0;
    ctx.armored = vanilla;
    bool byPoint = false;
    const auto run = [&](Armor& c) {
        const uint32_t flags = Memory::Read32(fighter + kFlags28);
        if (c.armored && !vanilla) {
            Memory::Write32(fighter + kFlags28, flags | kArmorBit);
            next(cpu);
            Memory::Write32(fighter + kFlags28, Memory::Read32(fighter + kFlags28) & ~kArmorBit);
            byPoint = true;
        } else if (!c.armored && vanilla) {
            Memory::Write32(fighter + kFlags28, flags & ~kArmorBit);
            item_effects::HideValue(1);
            next(cpu);
            item_effects::HideValue(-1);
            if ((flags & kArmorBit) != 0) Memory::Write32(fighter + kFlags28, Memory::Read32(fighter + kFlags28) | kArmorBit);
        } else {
            next(cpu);
        }
        c.absorbed = cpu->gpr[3] != 0;
    };
    if (armor.HasSubscribers()) armor.Run(ctx, run);
    else run(ctx);
    if (ctx.absorbed) {
        Event(player, "armor: " + Who(player) + " absorbed (class " + Hex(ctx.attackClass) + " reaction " + Hex(ctx.reaction) +
                          (byPoint ? ", armour from item_effect.armor" : "") + ")");
    }
}

// ---- item_effect.free_skill ----

void AttackCheckEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3], first = cpu->gpr[4], last = cpu->gpr[5];
    const SiteEntry next = HookHub::Next(site::game_CharaAction__AttackCheck);
    if (!freeSkill.HasSubscribers() || !ValidFighter(fighter)) return next(cpu);
    const uint32_t m = Memory::Read32(fighter + kMirror);
    const bool vanilla = (m & kJewel) != 0 || (first <= 0x15 && 0x15 <= last && (m & kSlot9) != 0);
    FreeSkill ctx{PlayerOf(fighter), "check", first, last};
    const bool want = freeSkill.Apply(ctx, vanilla);
    if (want == vanilla) return next(cpu);
    if (want) {
        Memory::Write32(fighter + kMirror, m | kJewel);
        next(cpu);
        Memory::Write32(fighter + kMirror, Memory::Read32(fighter + kMirror) & ~kJewel);
    } else {
        const uint32_t hidden = m & (kJewel | kSlot9);
        Memory::Write32(fighter + kMirror, m & ~hidden);
        next(cpu);
        Memory::Write32(fighter + kMirror, Memory::Read32(fighter + kMirror) | hidden);
    }
    if (cpu->gpr[3] != 0) {
        Event(ctx.player, "free_skill: " + Who(ctx.player) + " moves " + Hex(first) + "-" + Hex(last) + (want ? " free" : " not free") +
                              " (move " + Hex(Memory::Read32(fighter + kMove)) + ")");
    }
}

void AttackExitEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3];
    const SiteEntry next = HookHub::Next(site::game_CharaAction__AttackExit);
    if (!freeSkill.HasSubscribers() || !ValidFighter(fighter)) return next(cpu);
    const uint32_t m = Memory::Read32(fighter + kMirror);
    const uint32_t used = m & (kUsedJewel | kUsedSlot9);
    if (used == 0) return next(cpu);
    const uint32_t move = Memory::Read32(fighter + kMove);
    FreeSkill ctx{PlayerOf(fighter), "use_up", move, move};
    if (freeSkill.Apply(ctx, true)) return next(cpu);
    // Kept: the markers out of the word before the game's code, so it clears neither slot (and leaves them cleared, as
    // it would).
    Memory::Write32(fighter + kMirror, m & ~used);
    next(cpu);
    Event(ctx.player, "free_skill: " + Who(ctx.player) + " kept the slot after move " + Hex(move));
}

// ---- item_effect.can_guard ----

// CheckCommand(fighter, 0x25) answers the grab instead of the guard when fighter +0x28 has the pending grab 0x40 and
// CharaParam::FindTargetExcept 80093E50(fighter, 0) finds a target (800344A4-800344C0): the command register becomes
// 0x30 (r29, the caller's r4 stays 0x25) and the game sets +0x28 |= 0x80 (the mark GrabMain 8002D8B8 reads); with or
// without a target it clears 0x40 and +0x10E4. The answer is a bool either way, so the wrap tells the grab answer by
// that mark: 0x40 before the call and 0x80 newly set after it. A grab answer is not a guard, so the veto passes it,
// and the GuardMain run it starts (the guard entry's main, action table 802E8C88) passes too while the mark stays.
std::map<uint32_t, bool> g_grabGuard;  // fighter -> GuardMain runs on a grab answer of CheckCommand(0x25)
constexpr uint32_t kPendingGrab = 0x40, kGrabMark = 0x80, kGrabCommand = 0x30;

void CheckCommandEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3], command = cpu->gpr[4];
    const bool valid = ValidFighter(fighter);
    const uint32_t before = valid ? Memory::Read32(fighter + kFlags28) : 0;
    HookHub::Next(site::game_CharaAction__CheckCommand)(cpu);
    if (!valid || cpu->gpr[3] == 0) return;
    if (command == kGrabCommand) {
        const uint32_t player = PlayerOf(fighter);
        const auto last = g_grabFrame.find(player);
        if (last == g_grabFrame.end() || g_probeFrame - last->second > 1) Event(player, "grab: " + Who(player) + " granted (command 0x30)");
        g_grabFrame[player] = g_probeFrame;
        return;
    }
    if (command != kGuardCommand) return;
    const uint32_t after = Memory::Read32(fighter + kFlags28);
    const bool grab = (before & kPendingGrab) != 0 && (before & kGrabMark) == 0 && (after & kGrabMark) != 0;
    g_grabGuard[fighter] = grab;
    if (!canGuard.HasSubscribers()) return;
    CanGuard ctx{PlayerOf(fighter), "command"};
    if (grab) {
        Event(ctx.player, "can_guard: " + Who(ctx.player) + " passed (grab answer)");
        return;
    }
    if (canGuard.Allowed(ctx)) return;
    cpu->gpr[3] = 0;
    const auto last = g_denyFrame.find(ctx.player);
    if (last == g_denyFrame.end() || g_probeFrame - last->second > 1) Event(ctx.player, "can_guard: " + Who(ctx.player) + " denied (command)");
    g_denyFrame[ctx.player] = g_probeFrame;
}

void GuardMainEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3];
    const SiteEntry next = HookHub::Next(site::game_CharaAction__GuardMain);
    if (!ValidFighter(fighter)) return next(cpu);
    const uint32_t player = PlayerOf(fighter);
    const auto seen = g_guardFrame.find(player);
    if (seen == g_guardFrame.end() || g_probeFrame - seen->second > 1) Event(player, "guard: " + Who(player) + " in GuardMain");
    g_guardFrame[player] = g_probeFrame;
    if (!canGuard.HasSubscribers()) return next(cpu);
    if (const auto grab = g_grabGuard.find(fighter); grab != g_grabGuard.end() && grab->second) {
        // Started by a grab answer: not the veto's guard. Passed while the game keeps the mark and the action runs.
        next(cpu);
        if (cpu->gpr[3] == 0 || (Memory::Read32(fighter + kFlags28) & kGrabMark) == 0) grab->second = false;
        return;
    }
    CanGuard ctx{player, "guard"};
    if (canGuard.Allowed(ctx)) return next(cpu);
    // The game's own exit for the sword (GetStatusValue(cp, 0) at 80031E4C).
    item_effects::ForceValue(0);
    next(cpu);
    item_effects::ForceValue(-1);
    Event(player, "can_guard: " + Who(player) + " denied (guard)");
}

// ---- item_effect.guard_break (inside status_behaviour's ResolveHitResult handler) ----

uint32_t FighterOfHit(uint32_t hit) {
    if (hit == 0 || !Memory::Contains(hit, 0x90) || Memory::Read32(hit + 8) != 1) return 0;
    return hit - kHitOfFighter;
}

void HitAround(CpuContext* cpu, void (*base)(CpuContext*)) {
    const uint32_t defenderHit = cpu->gpr[3], info = cpu->gpr[4];
    if (!guardBreak.HasSubscribers() || !Memory::Contains(info, 8)) return base(cpu);
    const uint32_t hitterHit = Memory::Read32(info + 4), attack = Memory::Read32(info);
    const uint32_t defender = FighterOfHit(defenderHit), attacker = FighterOfHit(hitterHit);
    if (defender == 0 || attacker == 0) return base(cpu);
    const uint32_t h40 = Memory::Read32(hitterHit + 0x40), h3c = Memory::Read32(hitterHit + 0x3C);
    const uint32_t d40 = Memory::Read32(defenderHit + 0x40), d34 = Memory::Read32(defenderHit + 0x34);
    const bool breaks = (h40 & kBreaks) != 0 || (h3c & kBreaks3C) != 0;
    const bool shielded = (d40 & kShield) != 0 || (d34 & kShield34) != 0;
    GuardBreak ctx{PlayerOf(attacker), PlayerOf(defender), breaks, shielded,
                   Memory::Contains(attack, 4) ? Memory::Read32(attack) : 0u, 0};
    guardBreak.Run(ctx, [&](GuardBreak& c) {
        uint32_t addH40 = 0, dropH40 = 0, dropH3c = 0, addD40 = 0, dropD40 = 0, dropD34 = 0;
        if (c.breaks && !breaks) addH40 = 0x1;  // the sword's bit
        if (!c.breaks && breaks) {
            dropH40 = h40 & kBreaks;
            dropH3c = h3c & kBreaks3C;
        }
        if (c.shielded && !shielded) addD40 = kShield;
        if (!c.shielded && shielded) {
            dropD40 = d40 & kShield;
            dropD34 = d34 & kShield34;
        }
        const auto mod = [](uint32_t at, uint32_t add, uint32_t drop) {
            if (add | drop) Memory::Write32(at, (Memory::Read32(at) | add) & ~drop);
        };
        mod(hitterHit + 0x40, addH40, dropH40);
        mod(hitterHit + 0x3C, 0, dropH3c);
        mod(defenderHit + 0x40, addD40, dropD40);
        mod(defenderHit + 0x34, 0, dropD34);
        base(cpu);
        mod(hitterHit + 0x40, dropH40, addH40);
        mod(hitterHit + 0x3C, dropH3c, 0);
        mod(defenderHit + 0x40, dropD40, addD40);
        mod(defenderHit + 0x34, dropD34, 0);
        c.result = Memory::Read32(defenderHit + 0x80);
        if (c.breaks != breaks || c.shielded != shielded) {
            Event(c.defender, "guard_break: P" + std::to_string(c.attacker + 1) + " on P" + std::to_string(c.defender + 1) + " breaks " +
                                  (c.breaks ? "yes" : "no") + " shielded " + (c.shielded ? "yes" : "no") + " result " + std::to_string(c.result));
        }
    });
}

// ---- item_effect.mirror ----

uint32_t MirrorOf(uint32_t cp, const item_effects::Definition& d, uint32_t bits) {
    if (!mirror.HasSubscribers() || !Memory::Contains(cp + kCpPlayer, 2)) return bits;
    Mirror ctx{Memory::Read16(cp + kCpPlayer), d.id, d.stringId};
    uint32_t out = mirror.Apply(ctx, bits);
    if ((out & (kUsedJewel | kUsedSlot9)) != 0) {
        // P225: AttackMain's own markers; an extended slot must not carry them (AttackExit's ClearStatus would be
        // skipped once the runtime takes its added bits out).
        static bool noted = false;
        if (!noted) HookHub::Note("item_effect.mirror: bits 0x80 / 0x800 of " + d.stringId + " are AttackMain's own and were taken out");
        noted = true;
        out &= ~(kUsedJewel | kUsedSlot9);
    }
    return out;
}

// ---- bindings ----

namespace bindings = ::mods::scripts::bindings;

void BindScripts() {
    namespace b = bindings;
    b::Register(b::Phased(applying, {
        b::ReadOnly("player", &Applying::player),
        b::ReadOnly("slot", &Applying::slot),
        b::ReadOnly("slot_id", &Applying::slotId),
        b::Writable("frames", &Applying::frames, -32768, 32767),
        b::ReadOnly("by_default", &Applying::byDefault),
        b::Writable("allow", &Applying::allow),
    }));
    b::Register(b::Filter(mirror, {
        b::ReadOnly("player", &Mirror::player),
        b::ReadOnly("slot", &Mirror::slot),
        b::ReadOnly("slot_id", &Mirror::slotId),
    }));
    b::Register(b::Phased(guardBreak, {
        b::ReadOnly("attacker", &GuardBreak::attacker),
        b::ReadOnly("defender", &GuardBreak::defender),
        b::Writable("breaks", &GuardBreak::breaks),
        b::Writable("shielded", &GuardBreak::shielded),
        b::ReadOnly("attack_class", &GuardBreak::attackClass),
        b::ReadOnly("result", &GuardBreak::result),
    }));
    b::Register(b::Phased(armor, {
        b::ReadOnly("player", &Armor::player),
        b::ReadOnly("attack_class", &Armor::attackClass),
        b::ReadOnly("reaction", &Armor::reaction),
        b::Writable("armored", &Armor::armored),
        b::ReadOnly("absorbed", &Armor::absorbed),
    }));
    b::Register(b::Filter(freeSkill, {
        b::ReadOnly("player", &FreeSkill::player),
        b::ReadOnly("phase", &FreeSkill::phase),
        b::ReadOnly("first", &FreeSkill::first),
        b::ReadOnly("last", &FreeSkill::last),
    }));
    b::Register(b::Veto(canGuard, {
        b::ReadOnly("player", &CanGuard::player),
        b::ReadOnly("where", &CanGuard::where),
    }));
}

}  // namespace

bool HasSlot(uint32_t slot) { return statuses::Live().Find(registry::Kind::ItemEffect, slot) != nullptr; }

std::string StringIdOf(uint32_t slot) {
    if (const statuses::Entry* e = statuses::Live().Find(registry::Kind::ItemEffect, slot)) return e->stringId;
    return "item effect " + Hex(slot);
}

std::optional<View> Get(uint32_t player, uint32_t slot) {
    const uint32_t cp = status::CpOf(player);
    if (cp == 0 || !HasSlot(slot)) return std::nullopt;
    View v;
    v.slot = slot;
    v.slotId = StringIdOf(slot);
    if (slot < item_effects::kVanillaSlots) {
        v.active = Memory::Read32(cp + item_effects::kSlots + 8 * slot) != 0;
        v.frames = static_cast<int16_t>(Memory::Read16(cp + item_effects::kSlots + 8 * slot + 4));
    } else {
        v.active = item_effects::Value(cp, slot) != 0;
        v.frames = item_effects::Timer(cp, slot);
    }
    return v;
}

bool Set(uint32_t player, uint32_t slot, int32_t frames, std::string* why) {
    auto fail = [why](const char* text) {
        if (why) *why = text;
        return false;
    };
    const uint32_t cp = status::CpOf(player);
    if (cp == 0) return fail("no fighter (not in a battle)");
    if (!HasSlot(slot)) return fail("the item effect has no slot");
    CpuContext* cpu = TryGetCpuContext();
    if (cpu == nullptr) return fail("no guest context");
    if (frames < 0) OpgaGuest::Call(*cpu, kSetDefault, {cp, slot});
    else OpgaGuest::Call(*cpu, kSetFor, {cp, slot, static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(frames)))});
    const std::optional<View> after = Get(player, slot);
    return after && after->active ? true : fail("refused");
}

bool Clear(uint32_t player, uint32_t slot, std::string* why) {
    auto fail = [why](const char* text) {
        if (why) *why = text;
        return false;
    };
    const uint32_t cp = status::CpOf(player);
    if (cp == 0) return fail("no fighter (not in a battle)");
    const std::optional<View> before = Get(player, slot);
    if (!before) return fail("the item effect has no slot");
    if (!before->active) return fail("not active");
    CpuContext* cpu = TryGetCpuContext();
    if (cpu == nullptr) return fail("no guest context");
    OpgaGuest::Call(*cpu, kClearStatus, {cp, slot});
    const std::optional<View> after = Get(player, slot);
    return after && !after->active ? true : fail("still active");
}

}  // namespace mods::points::item_effect

void mods::points::BindItemEffect() {
    namespace ie = ::mods::points::item_effect;
    HookHub::AttachRuntime(site::game_CharaDamage__TryArmorAbsorb, &ie::ArmorEntry, "runtime:item-effect-filters armor");
    HookHub::AttachRuntime(site::game_CharaAction__AttackCheck, &ie::AttackCheckEntry, "runtime:item-effect-filters free_skill");
    HookHub::AttachRuntime(site::game_CharaAction__AttackExit, &ie::AttackExitEntry, "runtime:item-effect-filters use_up");
    HookHub::AttachRuntime(site::game_CharaAction__CheckCommand, &ie::CheckCommandEntry, "runtime:item-effect-filters can_guard");
    HookHub::AttachRuntime(site::game_CharaAction__GuardMain, &ie::GuardMainEntry, "runtime:item-effect-filters guard");
    HookHub::RegisterOwner("runtime:item-effect-filters", Tier::Runtime);
    status_behaviour::SetHitAround(&ie::HitAround);
    item_effects::SetMirrorFilter(&ie::MirrorOf);
    status_probe::AddExtra({&ie::ProbeChanges, &ie::ProbeReset, &ie::ProbeSnapshot});
    ie::BindScripts();
}
