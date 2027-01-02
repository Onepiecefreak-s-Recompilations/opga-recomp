// The game side of item behaviour (mods/item_behaviour.h, mods/points/item.h; docs/mod-system-phase9.md step 12): the
// runtime wraps ("runtime:item-behaviour", always attached: the item plan comes after the hub freezes; a wrap with no
// data and no subscriber is the base body), the callback / event thunks and the data defaults.
//
// Game facts (Ghidra opga, read-only, 2027-01-02; vault entities/battle-items):
// - CharaDamage::ApplyItemEffect 8003BD20(fighter, obj or 0, type), no result used (its callers go on with
//   StageObj::Destroy(owner) 8003C4D8 / 8003E150 or the TryAbsorbObject switch 8003D9C0). The meat case heals with
//   CharaParam::AddHp 80093318(cp, (int)(0.05 x cp +0x120), 0, 0) (8003C258) and adds the object's value with
//   AddSkillGauge 80092A2C(cp, s16) (8003C2F8); the coins add 1 / 5 to fighter +0x64B8; the Den Den Mushi
//   (0x1023) calls CharaScene::SpawnSupportActor 80041A3C(fighter, 0) when fighter +0x2C has 0x10000000 and battle flag
//   0x10000 is clear (8003C348-8003C37C), else Support::RecallAll. Fighter +8 is the player, +0x1E8 the CHARAPARAM.
// - AiItem::Register 8001A378(obj, entry, ai) -> bool: entry +0x10 the kind (stores 8001A5A8 ... 8001B364), +0xC the
//   flags.
// - CharaAction::HeldItemUseCheck 8002B3F4(fighter) -> 1 enters action 9; HeldItemUseMain 8002AFC8(fighter) -> 1 while
//   the use goes on (the held type at fighter +0x68F8 from its first frame).
// - CharaAction::PickUpItem 8002EEA8(fighter, entry, hit) -> 1 / 0 (entry +0x60 the object).
// - CharaAction::ReleaseHeldItem 8002E2DC(fighter, mode): the velocities are vectors in r4 of
//   HitMove::SetHeldVelocity 80069F98(move, &vec, frames, 0) (modes 2-5) and HitMove::SetVelocity 8006A164(move, &vec)
//   (modes 4, 5), on the caller's stack.
// - CharaDamage::OnHitReceived 8003C3C0(fighter, hit record): attack data = record +0, hit container = record +4 (+8 the
//   contact class; 3, 4, 6, 7 take the owner object, 5 / 9 are touches); ApplyHit 8003B3F0 adds the hit's damage (with
//   GetItemDamageScale 80059D8C / GetItemDamageBonus 80059D08 for the item attack types 3-6, 8, 0xE, 0x1C) to the s16 at
//   fighter +0x2028, which DamageMain 8003EA30 takes off later (AddHp at 8003EBD0); the coins knocked out are
//   StageObjCoin::SpawnBurstDefault 80105174(f1 speed, pos, dir, min, max, 0) -> the coins made (8003C9DC, 8003CB78,
//   8003CCC8, 8003CE34), each followed by AddSkillGauge(cp, -made).
// - StageObj::Break 800CE658(obj, dir, r5, mode, kind, sub, flags): Dispatch(obj, 0x19, -1, -1) first (800CE690);
//   contents only when flags bit 0 is clear; SpawnContents 800C5EF4(type, &pos, &rot, &scale, contents flags) at 800CE8EC.
// - StageObjEvent::AddHandler 80117E20(obj, event, handler), RemoveHandler 80117EDC(obj, event, handler); the list at
//   obj +0x33C (first node +0x340; node +4 next, +8 event, +0xC one-shot, +0x10 handler).
#include "mods/item_behaviour.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/item_types.h"
#include "mods/points/item.h"
#include "mods/sites.h"
#include "mods/tables.h"
#include "mods/thunks.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

OPGA_SITE(game_AiItem__Register)                    // 8001A378
OPGA_SITE(game_CharaAction__HeldItemUseMain)        // 8002AFC8
OPGA_SITE(game_CharaAction__HeldItemUseCheck)       // 8002B3F4
OPGA_SITE(game_CharaAction__ReleaseHeldItem)        // 8002E2DC
OPGA_SITE(game_CharaAction__PickUpItem)             // 8002EEA8
OPGA_SITE(game_CharaDamage__ApplyItemEffect)        // 8003BD20
OPGA_SITE(game_CharaDamage__OnHitReceived)          // 8003C3C0
OPGA_SITE(game_HitMove__SetHeldVelocity)            // 80069F98
OPGA_SITE(game_HitMove__SetVelocity)                // 8006A164
OPGA_SITE(game_StageObj__SpawnContents)             // 800C5EF4
OPGA_SITE(game_StageObj__Break)                     // 800CE658
OPGA_SITE(game_StageObjCoin__SpawnBurstDefault)     // 80105174
OPGA_SITE(game_StageObjEvent__RemoveHandler)        // 80117EDC (P211 fix: mirrored into the taken handlers)
OPGA_SITE(game_StageObjEvent__SetHandler)           // 80117F7C

namespace mods::item_behaviour {

namespace {

namespace item = ::mods::points::item;

constexpr const char* kOwner = "runtime:item-behaviour";
constexpr uint32_t kFighterPlayer = 0x8, kFighterCp = 0x1E8, kFighterHeld = 0x10D4, kFighterCoins = 0x64B8;
constexpr uint32_t kFighterUseType = 0x68F8, kFighterFrameDamage = 0x2028;
constexpr uint32_t kCpMaxHp = 0x120;
constexpr uint32_t kObjType = 0x18, kObjEvents = 0x340, kEntryObject = 0x60;
constexpr uint32_t kAddHp = 0x80093318, kAddSkillGauge = 0x80092A2C, kStatusSet = 0x800921F0;
constexpr uint32_t kSetStatusForDuration = 0x8009276C, kSetStatusDefaultDuration = 0x80092824;
constexpr uint32_t kAddHandler = 0x80117E20, kRemoveHandler = 0x80117EDC;
constexpr uint32_t kDenDenMushi = 0x1023;
constexpr uint32_t kVanillaEffectLast = 9;

TouchObserver g_touchObserver = nullptr;
ContentsHook g_contentsHook = nullptr;  // phase 9 step 15
bool g_log = false;

// Scopes (game fiber only).
bool g_inRelease = false;
double g_releaseSpeed = 1.0;
uint32_t g_releaseScaled = 0;
bool g_inDamage = false;
int32_t g_coinsMax = -1;
bool g_inBreak = false;
int32_t g_contents = -1;
bool g_taking = false;  // TakeEvents' own RemoveHandler / AddHandler calls

// The rows Install took: type -> the record's callback words before.
struct TypeWords {
    std::string key;
    uint32_t words[kCallbacks] = {};
    bool callbacks[kCallbacks] = {};
    bool events = false;
};
std::map<uint32_t, TypeWords> g_types;
// Per object (reset by the init thunk of each new object): the words the callback thunks stand for and the event
// handlers the event thunks stand for.
struct ObjectState {
    uint32_t type = 0;
    uint32_t words[kCallbacks] = {};
    std::vector<uint32_t> handlers[kEvents.size()];
};
std::map<uint32_t, ObjectState> g_objects;
uint32_t g_callbackThunks[kCallbacks] = {};
uint32_t g_eventThunks[kEvents.size()] = {};

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

void Log(const std::string& text) {
    if (!g_log) return;
    std::fprintf(stderr, "[item-probe] behaviour: %s\n", text.c_str());
    std::fflush(stderr);
}

uint32_t Word(uint32_t at) {
    uint32_t v = 0;
    return at != 0 && Memory::TryRead32(at, v) ? v : 0;
}

int32_t PlayerOf(uint32_t fighter) { return static_cast<int32_t>(Word(fighter + kFighterPlayer)); }
std::string Who(uint32_t fighter) { return "P" + std::to_string(PlayerOf(fighter) + 1); }

const TypeInfo* InfoOf(uint32_t type) { return Live().Find(type); }
std::string KeyOf(uint32_t type) {
    const TypeInfo* info = InfoOf(type);
    return info ? info->stringId : std::string();
}

uint32_t HeldObject(uint32_t fighter) {
    const uint32_t entry = Word(fighter + kFighterHeld);
    return entry ? Word(entry + kEntryObject) : 0;
}

// ---------------------------------------------------------------------------------------------- item.touch

void ApplyTouchData(const CpuContext& entry, uint32_t fighter, const TouchData& t, const SiteEntry& next, CpuContext* cpu) {
    const uint32_t cp = Word(fighter + kFighterCp);
    if (cp == 0) return;
    const int32_t maxHp = static_cast<int16_t>(Memory::Read16(cp + kCpMaxHp));
    if (t.heal) {
        const int32_t amount = HealAmount(maxHp, *t.heal);
        if (amount != 0) OpgaGuest::Call(entry, kAddHp, {cp, static_cast<uint32_t>(amount) & 0xFFFFu, 0, 0});
    }
    if (t.gauge != 0) OpgaGuest::Call(entry, kAddSkillGauge, {cp, static_cast<uint32_t>(t.gauge) & 0xFFFFu});
    if (t.itemEffect) {
        if (*t.itemEffect <= kVanillaEffectLast) OpgaGuest::Call(entry, kSetStatusDefaultDuration, {cp, *t.itemEffect});
        else OpgaGuest::Call(entry, kSetStatusForDuration, {cp, *t.itemEffect, static_cast<uint32_t>(t.itemEffectFrames) & 0xFFFFu});
    }
    if (t.status) OpgaGuest::Call(entry, kStatusSet, {cp, *t.status, static_cast<uint32_t>(t.statusFrames) & 0xFFFFu});
    if (t.coins != 0) Memory::Write32(fighter + kFighterCoins, Word(fighter + kFighterCoins) + static_cast<uint32_t>(t.coins));
    if (t.support) {
        // The Den Den Mushi's case of the game (the support call, or the recall), with the fighter's own guards.
        *cpu = entry;
        cpu->gpr[5] = kDenDenMushi;
        next(cpu);
    }
}

void TouchEntry(CpuContext* cpu) {
    if (g_touchObserver) g_touchObserver(*cpu);
    const SiteEntry next = HookHub::Next(site::game_CharaDamage__ApplyItemEffect);
    const uint32_t fighter = cpu->gpr[3], obj = cpu->gpr[4], type = cpu->gpr[5];
    const TypeInfo* info = InfoOf(type);
    if (info == nullptr || (!info->touch && !item::touch.Provided(info->stringId))) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    item::Touch ctx{PlayerOf(fighter), fighter, obj, type, info->stringId, 0, 0};
    std::string how = "the game's case";
    const auto base = [&](item::Touch&) {
        if (info->touch) {
            const uint32_t cp = Word(fighter + kFighterCp);
            how = "data: " + Describe(*info->touch, cp ? static_cast<int16_t>(Memory::Read16(cp + kCpMaxHp)) : 0);
            ApplyTouchData(entry, fighter, *info->touch, next, cpu);
        } else {
            how = "the game's case";
            *cpu = entry;
            next(cpu);
        }
    };
    if (item::touch.Provided(info->stringId)) {
        how = "item.touch without vanilla()";
        item::touch.Call(info->stringId, ctx, base);
        how += " (item.touch)";
    } else {
        base(ctx);
    }
    const uint32_t cp = Word(fighter + kFighterCp);
    if (ctx.gauge != 0 && cp != 0) OpgaGuest::Call(entry, kAddSkillGauge, {cp, static_cast<uint32_t>(ctx.gauge) & 0xFFFFu});
    if (ctx.coins != 0) Memory::Write32(fighter + kFighterCoins, Word(fighter + kFighterCoins) + static_cast<uint32_t>(ctx.coins));
    Log("touch " + Who(fighter) + " " + info->stringId + " " + Hex(type) + " by " + how + "; extra gauge " +
        std::to_string(ctx.gauge) + " coins " + std::to_string(ctx.coins));
}

// ---------------------------------------------------------------------------------------------- item.ai

void RegisterEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_AiItem__Register);
    const uint32_t obj = cpu->gpr[3], aiEntry = cpu->gpr[4];
    next(cpu);
    if (cpu->gpr[3] == 0 || obj == 0 || aiEntry == 0) return;
    const uint32_t type = Word(obj + kObjType);
    const TypeInfo* info = InfoOf(type);
    if (info == nullptr || (!info->ai && !item::ai.HasSubscribers())) return;
    const uint32_t kindBefore = Word(aiEntry + 0x10), flagsBefore = Word(aiEntry + 0xC);
    uint32_t kind = kindBefore, flags = flagsBefore;
    if (info->ai) {
        if (info->ai->kind) kind = *info->ai->kind;
        flags |= info->ai->flags;
    }
    item::Ai ctx{obj, type, info->stringId, flags};
    kind = item::ai.Apply(ctx, kind);
    flags = ctx.flags;
    Memory::Write32(aiEntry + 0x10, kind);
    Memory::Write32(aiEntry + 0xC, flags);
    if (kind != kindBefore || flags != flagsBefore) {
        Log("ai " + info->stringId + " " + Hex(type) + " object " + Hex(obj) + " kind " + std::to_string(kindBefore) + " -> " +
            std::to_string(kind) + " flags " + Hex(flagsBefore) + " -> " + Hex(flags));
    }
}

// ---------------------------------------------------------------------------------------------- item.use

void UseEntry(CpuContext* cpu, const Site& site, const char* phase) {
    const SiteEntry next = HookHub::Next(site);
    const uint32_t fighter = cpu->gpr[3];
    const uint32_t obj = HeldObject(fighter);
    uint32_t type = obj ? Word(obj + kObjType) : 0;
    if (type == 0 && std::strcmp(phase, "main") == 0) type = Word(fighter + kFighterUseType);
    const std::string key = KeyOf(type);
    if (key.empty() || !item::use.Provided(key)) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    item::Use ctx{PlayerOf(fighter), fighter, obj, type, key, phase};
    const bool go = item::use.Call(key, ctx, [&](item::Use&) {
        *cpu = entry;
        next(cpu);
        return cpu->gpr[3] != 0;
    });
    cpu->gpr[3] = go ? 1u : 0u;
}

void UseCheckEntry(CpuContext* cpu) { UseEntry(cpu, site::game_CharaAction__HeldItemUseCheck, "check"); }
void UseMainEntry(CpuContext* cpu) { UseEntry(cpu, site::game_CharaAction__HeldItemUseMain, "main"); }

// ---------------------------------------------------------------------------------------------- item.pickup

void PickUpEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_CharaAction__PickUpItem);
    if (!item::pickup.HasSubscribers() && !item::picked_up.HasSubscribers()) {
        next(cpu);
        return;
    }
    const uint32_t fighter = cpu->gpr[3], hc = cpu->gpr[4];
    const uint32_t obj = hc ? Word(hc + kEntryObject) : 0;
    const uint32_t type = obj ? Word(obj + kObjType) : 0;
    item::Pickup ctx{PlayerOf(fighter), fighter, obj, type, KeyOf(type)};
    if (obj != 0 && !item::pickup.Allowed(ctx)) {
        Log("pickup " + Who(fighter) + " " + (ctx.id.empty() ? Hex(type) : ctx.id) + " object " + Hex(obj) + " denied (item.pickup)");
        cpu->gpr[3] = 0;
        return;
    }
    next(cpu);
    if (cpu->gpr[3] != 0 && obj != 0) item::picked_up.Fire(ctx);
}

// ---------------------------------------------------------------------------------------------- item.release

void ReleaseEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_CharaAction__ReleaseHeldItem);
    if (!item::release.HasSubscribers()) {
        next(cpu);
        return;
    }
    const uint32_t fighter = cpu->gpr[3];
    const uint32_t obj = HeldObject(fighter);
    const uint32_t type = obj ? Word(obj + kObjType) : 0;
    const CpuContext entry = *cpu;
    item::Release ctx{PlayerOf(fighter), fighter, obj, type, KeyOf(type), static_cast<int32_t>(cpu->gpr[4]), 1.0};
    const uint32_t result = item::release.Run(ctx, [&](item::Release& c) -> uint32_t {
        *cpu = entry;
        cpu->gpr[4] = static_cast<uint32_t>(c.mode < 0 ? 0 : c.mode > 6 ? 6 : c.mode);
        const bool outer = g_inRelease;
        const double outerSpeed = g_releaseSpeed;
        g_inRelease = true;
        g_releaseSpeed = c.speed < 0.0 ? 0.0 : c.speed > 16.0 ? 16.0 : c.speed;
        g_releaseScaled = 0;
        next(cpu);
        g_inRelease = outer;
        g_releaseSpeed = outerSpeed;
        return cpu->gpr[3];
    });
    cpu->gpr[3] = result;
    Log("release " + Who(fighter) + " " + (ctx.id.empty() ? Hex(type) : ctx.id) + " mode " + std::to_string(entry.gpr[4]) + " -> " +
        std::to_string(ctx.mode) + " speed " + std::to_string(ctx.speed) + " (" + std::to_string(g_releaseScaled) +
        " velocity vector(s) scaled) = " + std::to_string(result));
}

// The vector in r4 scaled in place for the call (the release's speed), then restored.
void VelocityEntry(CpuContext* cpu, const Site& site) {
    const SiteEntry next = HookHub::Next(site);
    const uint32_t vec = cpu->gpr[4];
    if (!g_inRelease || g_releaseSpeed == 1.0 || vec == 0 || !Memory::Contains(vec, 12)) {
        next(cpu);
        return;
    }
    uint32_t saved[3];
    for (uint32_t i = 0; i < 3; ++i) {
        saved[i] = Memory::Read32(vec + 4 * i);
        float f;
        std::memcpy(&f, &saved[i], 4);
        f = static_cast<float>(f * g_releaseSpeed);
        uint32_t bits;
        std::memcpy(&bits, &f, 4);
        Memory::Write32(vec + 4 * i, bits);
    }
    ++g_releaseScaled;
    next(cpu);
    for (uint32_t i = 0; i < 3; ++i) Memory::Write32(vec + 4 * i, saved[i]);
}
void HeldVelocityEntry(CpuContext* cpu) { VelocityEntry(cpu, site::game_HitMove__SetHeldVelocity); }
void SetVelocityEntry(CpuContext* cpu) { VelocityEntry(cpu, site::game_HitMove__SetVelocity); }

// ---------------------------------------------------------------------------------------------- item.damage

bool ItemAttackType(uint32_t type) {
    return (type >= 3 && type <= 6) || type == 8 || type == 0xE || type == 0x1C;
}

void HitReceivedEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_CharaDamage__OnHitReceived);
    if (!item::damage.HasSubscribers()) {
        next(cpu);
        return;
    }
    const uint32_t fighter = cpu->gpr[3], record = cpu->gpr[4];
    const uint32_t attack = Word(record), hc = Word(record + 4);
    const uint32_t contact = hc ? Word(hc + 8) : 0;
    const uint32_t attackType = attack ? Word(attack) : 0;
    const uint32_t owner = (contact == 3 || contact == 4 || contact == 6 || contact == 7) ? Word(hc + kEntryObject) : 0;
    const uint32_t type = owner ? Word(owner + kObjType) : 0;
    const bool itemOwner = type >= 0x1000u && type < 0x2000u;
    if (contact == 5 || contact == 9 || (!ItemAttackType(attackType) && !itemOwner) ||
        !Memory::Contains(fighter + kFighterFrameDamage, 2)) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    item::Damage ctx{PlayerOf(fighter), fighter, attackType, itemOwner ? owner : 0, itemOwner ? type : 0,
                     itemOwner ? KeyOf(type) : std::string(), -1};
    const int16_t before = static_cast<int16_t>(Memory::Read16(fighter + kFighterFrameDamage));
    int32_t vanilla = 0;
    const int32_t damage = item::damage.Run(ctx, [&](item::Damage& c) -> int32_t {
        *cpu = entry;
        const bool outer = g_inDamage;
        const int32_t outerMax = g_coinsMax;
        g_inDamage = true;
        g_coinsMax = c.coinsMax;
        next(cpu);
        g_inDamage = outer;
        g_coinsMax = outerMax;
        vanilla = static_cast<int16_t>(Memory::Read16(fighter + kFighterFrameDamage)) - before;
        return vanilla;
    });
    if (damage != vanilla) {
        const int32_t total = before + damage;
        Memory::Write16(fighter + kFighterFrameDamage, static_cast<uint16_t>(static_cast<int16_t>(total < -32768 ? -32768 : total > 32767 ? 32767 : total)));
    }
    Log("damage " + Who(fighter) + " attack type " + Hex(attackType) + " owner " + (ctx.id.empty() ? Hex(type) : ctx.id) + " " +
        std::to_string(vanilla) + " -> " + std::to_string(damage) + " coins_max " + std::to_string(ctx.coinsMax));
}

void BurstEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageObjCoin__SpawnBurstDefault);
    if (!g_inDamage || g_coinsMax < 0) {
        next(cpu);
        return;
    }
    if (g_coinsMax == 0) {
        Log("coins: a burst of " + std::to_string(cpu->gpr[5]) + "-" + std::to_string(cpu->gpr[6]) + " not made (coins_max 0)");
        cpu->gpr[3] = 0;
        return;
    }
    const uint32_t max = static_cast<uint32_t>(g_coinsMax);
    if (cpu->gpr[5] > max) cpu->gpr[5] = max;
    if (cpu->gpr[6] > max) cpu->gpr[6] = max;
    next(cpu);
}

// ---------------------------------------------------------------------------------------------- item.break

void BreakEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageObj__Break);
    if (!item::breaking.HasSubscribers()) {
        next(cpu);
        return;
    }
    const uint32_t obj = cpu->gpr[3];
    const uint32_t type = obj ? Word(obj + kObjType) : 0;
    const CpuContext entry = *cpu;
    item::Break ctx{obj, type, KeyOf(type), static_cast<int32_t>(cpu->gpr[6]), static_cast<int32_t>(cpu->gpr[7]),
                    static_cast<int32_t>(cpu->gpr[8]), (cpu->gpr[9] & 1u) != 0, -1};
    item::breaking.Run(ctx, [&](item::Break& c) {
        *cpu = entry;
        cpu->gpr[9] = c.noContents ? (cpu->gpr[9] | 1u) : (cpu->gpr[9] & ~1u);
        const bool outer = g_inBreak;
        const int32_t outerContents = g_contents;
        g_inBreak = true;
        g_contents = c.contents;
        next(cpu);
        g_inBreak = outer;
        g_contents = outerContents;
    });
    Log("break " + (ctx.id.empty() ? Hex(type) : ctx.id) + " object " + Hex(obj) + " mode " + std::to_string(ctx.mode) + " kind " +
        std::to_string(ctx.kind) + " no_contents " + (ctx.noContents ? "true" : "false") + " contents " + std::to_string(ctx.contents));
}

void SpawnContentsEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageObj__SpawnContents);
    if (g_inBreak && g_contents >= 0) cpu->gpr[7] = static_cast<uint32_t>(g_contents);
    if (g_contentsHook) g_contentsHook(cpu);  // phase 9 step 15: item.contents (mods/item_appear.h)
    next(cpu);
}

// ---------------------------------------------------------------------------------------------- callbacks and events

uint32_t CallWord(const CpuContext& cpu, uint32_t word) { return word ? OpgaGuest::Call(cpu, word) : 0; }

// After the init and after each callback the game may have set a callback word of its own (SetUpdateCallback ...):
// keep it and put the thunk back.
void Retake(uint32_t obj, ObjectState& state, const TypeWords& words) {
    for (uint32_t c = kCallbackExit; c < kCallbacks; ++c) {
        if (!words.callbacks[c]) continue;
        const uint32_t at = obj + kObjectCallbacks + 4 * c;
        const uint32_t now = Word(at);
        if (now == 0 || now == g_callbackThunks[c]) continue;
        state.words[c] = now;
        Memory::Write32(at, g_callbackThunks[c]);
    }
}

void TakeEvents(const CpuContext& cpu, uint32_t obj, ObjectState& state) {
    for (size_t e = 0; e < kEvents.size(); ++e) {
        state.handlers[e].clear();
        for (uint32_t node = Word(obj + kObjEvents), guard = 0; node != 0 && guard < 0x81; node = Word(node + 4), ++guard) {
            if (Word(node + 8) == kEvents[e] && Word(node + 0xC) == 0) state.handlers[e].push_back(Word(node + 0x10));
        }
        g_taking = true;
        for (const uint32_t h : state.handlers[e]) OpgaGuest::Call(cpu, kRemoveHandler, {obj, kEvents[e], h});
        OpgaGuest::Call(cpu, kAddHandler, {obj, kEvents[e], g_eventThunks[e]});
        g_taking = false;
    }
}

// The handlers an event thunk of `obj` stands for (the first non-one-shot node of the event is the thunk: TakeEvents
// removed every older one, later ones are linked behind it), or null when the object's list holds no thunk of it.
std::vector<uint32_t>* TakenHandlers(uint32_t obj, uint32_t event, size_t* index = nullptr) {
    const auto it = g_objects.find(obj);
    if (it == g_objects.end()) return nullptr;
    for (size_t e = 0; e < kEvents.size(); ++e) {
        if (kEvents[e] != event) continue;
        for (uint32_t node = Word(obj + kObjEvents), guard = 0; node != 0 && guard < 0x81; node = Word(node + 4), ++guard) {
            if (Word(node + 8) != event || Word(node + 0xC) != 0) continue;
            if (Word(node + 0x10) != g_eventThunks[e]) return nullptr;  // the first such node is not the thunk
            if (index) *index = e;
            return &it->second.handlers[e];
        }
    }
    return nullptr;
}

std::string HandlerList(const std::vector<uint32_t>& handlers) {
    std::string text;
    for (const uint32_t h : handlers) text += (text.empty() ? "" : " ") + Hex(h);
    return "[" + text + "]";
}

// StageObjEvent::RemoveHandler 80117EDC(obj, event, handler) removes the first node of the event with the handler. The
// logical list of an event taken by a thunk is the kept handlers (where the thunk stands), then the nodes behind it: a
// kept handler is dropped from the kept list instead (the game's call would find no node), any other goes to the game.
// P211 fix: UpdateTurretCannon 80110648 removes the bomb's OnContact 801009AC this way after StageObjBomb::Spawn.
void RemoveHandlerEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageObjEvent__RemoveHandler);
    if (!g_taking) {
        const uint32_t obj = cpu->gpr[3], event = cpu->gpr[4], handler = cpu->gpr[5];
        if (std::vector<uint32_t>* kept = TakenHandlers(obj, event)) {
            const auto at = std::find(kept->begin(), kept->end(), handler);
            if (at != kept->end()) {
                kept->erase(at);
                Log("removehandler object " + Hex(obj) + " event " + Hex(event) + " handler " + Hex(handler) +
                    ": dropped from the event thunk's handlers, now " + HandlerList(*kept));
                return;
            }
        }
    }
    next(cpu);
}

// StageObjEvent::SetHandler 80117F7C(obj, event, handler, nth): the nth non-one-shot node of the event gets the handler
// (0: the node is removed); without an nth node a handler is added. Mapped onto the logical list as above: nth inside
// the kept handlers edits them, past them it is the game's nth - kept + 1 (the thunk node counts one).
void SetHandlerEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageObjEvent__SetHandler);
    if (!g_taking) {
        const uint32_t obj = cpu->gpr[3], event = cpu->gpr[4], handler = cpu->gpr[5], nth = cpu->gpr[6];
        if (std::vector<uint32_t>* kept = TakenHandlers(obj, event)) {
            if (nth < kept->size()) {
                if (handler != 0) (*kept)[nth] = handler;
                else kept->erase(kept->begin() + nth);
                Log("sethandler object " + Hex(obj) + " event " + Hex(event) + " handler " + Hex(handler) + " nth " +
                    std::to_string(nth) + ": the event thunk's handlers, now " + HandlerList(*kept));
                return;
            }
            cpu->gpr[6] = nth - static_cast<uint32_t>(kept->size()) + 1;
        }
    }
    next(cpu);
}

void InitThunk(CpuContext* cpu) {
    const CpuContext entry = *cpu;
    const uint32_t obj = entry.gpr[3];
    const uint32_t type = Word(obj + kObjType);
    const auto found = g_types.find(type);
    if (found == g_types.end()) {  // not ours (a stage record of another type cannot carry the thunk): as vanilla
        cpu->gpr[3] = 1;
        return;
    }
    const TypeWords& words = found->second;
    ObjectState& state = g_objects[obj];
    state = ObjectState{};
    state.type = type;
    for (uint32_t c = 0; c < kCallbacks; ++c) state.words[c] = Word(obj + kObjectCallbacks + 4 * c);
    state.words[kCallbackInit] = words.words[kCallbackInit];
    item::Callback ctx{kCallbackInit, obj, type, words.key, entry.gpr[4]};
    const auto base = [&](item::Callback&) -> uint32_t {
        return words.words[kCallbackInit] ? CallWord(entry, words.words[kCallbackInit]) : 1u;
    };
    const uint32_t lived = words.callbacks[kCallbackInit] ? item::callback_init.Call(words.key, ctx, base) : base(ctx);
    if (lived != 0) {
        Retake(obj, state, words);
        if (words.events) TakeEvents(entry, obj, state);
    }
    cpu->gpr[3] = lived;
}

template <uint32_t C>
void CallbackThunk(CpuContext* cpu) {
    const CpuContext entry = *cpu;
    const uint32_t obj = entry.gpr[3];
    const auto it = g_objects.find(obj);
    const uint32_t type = Word(obj + kObjType);
    const auto found = g_types.find(type);
    uint32_t word = it != g_objects.end() ? it->second.words[C] : 0;
    if (word == 0 && found != g_types.end()) word = found->second.words[C];
    item::Callback ctx{C, obj, type, found != g_types.end() ? found->second.key : std::string(), entry.gpr[4]};
    const auto base = [&](item::Callback&) -> uint32_t { return CallWord(entry, word); };
    const uint32_t result = found != g_types.end() && found->second.callbacks[C]
                                ? item::CallbackPoint(C).Call(found->second.key, ctx, base)
                                : base(ctx);
    if (it != g_objects.end() && found != g_types.end() && Word(obj + kObjType) == type) Retake(obj, it->second, found->second);
    cpu->gpr[3] = result;
}

template <size_t E>
void EventThunk(CpuContext* cpu) {
    const CpuContext entry = *cpu;
    const uint32_t obj = entry.gpr[3];
    const uint32_t type = Word(obj + kObjType);
    const auto it = g_objects.find(obj);
    const std::vector<uint32_t> handlers = it != g_objects.end() ? it->second.handlers[E] : std::vector<uint32_t>{};
    item::Event ctx{obj, type, KeyOf(type), kEvents[E], entry.gpr[4], entry.gpr[5]};
    const auto base = [&](item::Event& c) {
        for (const uint32_t h : handlers) OpgaGuest::Call(entry, h, {obj, c.a, c.b});
    };
    const auto found = g_types.find(type);
    Log("event " + ctx.id + " " + Hex(kEvents[E]) + " object " + Hex(obj) + ": " + std::to_string(handlers.size()) +
        " kept handler(s) " + HandlerList(handlers));
    if (found != g_types.end() && found->second.events) item::event.Call(found->second.key, ctx, base);
    else base(ctx);
}

template <size_t... E>
void AllocateEventThunks(std::index_sequence<E...>) {
    ((g_eventThunks[E] = thunks::Allocate(kOwner, "item.event " + Hex(kEvents[E]), &EventThunk<E>)), ...);
}

// The row of `type` in the relocated item.type_records copy (an appended type's own row, else the first vanilla row).
uint32_t RecordRow(uint32_t type) {
    if (const item_types::Type* added = item_types::Live().Find(type); added != nullptr && added->record != 0) return added->record;
    const tables::TableCopy* copy = tables::FindCopy("item.type_records");
    if (copy == nullptr) return 0;
    for (uint32_t r = 0; r < copy->rows && r < copy->capacity; ++r) {
        const uint32_t row = copy->copy + r * item_types::kRecordStride;
        if (Word(row + 8) == type) return row;
    }
    return 0;
}

}  // namespace

void SetTouchObserver(TouchObserver observer) { g_touchObserver = observer; }
void SetContentsHook(ContentsHook hook) { g_contentsHook = hook; }

void Attach() {
    const char* probe = std::getenv("OPGA_TEST_ITEM_PROBE");
    g_log = probe != nullptr && *probe != '\0';
    HookHub::AttachRuntime(site::game_CharaDamage__ApplyItemEffect, &TouchEntry, "runtime:item-behaviour item.touch");
    HookHub::AttachRuntime(site::game_AiItem__Register, &RegisterEntry, "runtime:item-behaviour item.ai");
    HookHub::AttachRuntime(site::game_CharaAction__HeldItemUseCheck, &UseCheckEntry, "runtime:item-behaviour item.use check");
    HookHub::AttachRuntime(site::game_CharaAction__HeldItemUseMain, &UseMainEntry, "runtime:item-behaviour item.use main");
    HookHub::AttachRuntime(site::game_CharaAction__PickUpItem, &PickUpEntry, "runtime:item-behaviour item.pickup");
    HookHub::AttachRuntime(site::game_CharaAction__ReleaseHeldItem, &ReleaseEntry, "runtime:item-behaviour item.release");
    HookHub::AttachRuntime(site::game_HitMove__SetHeldVelocity, &HeldVelocityEntry, "runtime:item-behaviour release speed");
    HookHub::AttachRuntime(site::game_HitMove__SetVelocity, &SetVelocityEntry, "runtime:item-behaviour release speed");
    HookHub::AttachRuntime(site::game_CharaDamage__OnHitReceived, &HitReceivedEntry, "runtime:item-behaviour item.damage");
    HookHub::AttachRuntime(site::game_StageObjCoin__SpawnBurstDefault, &BurstEntry, "runtime:item-behaviour coins");
    HookHub::AttachRuntime(site::game_StageObj__Break, &BreakEntry, "runtime:item-behaviour item.break");
    HookHub::AttachRuntime(site::game_StageObj__SpawnContents, &SpawnContentsEntry, "runtime:item-behaviour contents");
    HookHub::AttachRuntime(site::game_StageObjEvent__RemoveHandler, &RemoveHandlerEntry, "runtime:item-behaviour item.event remove");
    HookHub::AttachRuntime(site::game_StageObjEvent__SetHandler, &SetHandlerEntry, "runtime:item-behaviour item.event set");
}

std::vector<Installed> Install() {
    std::vector<Installed> out;
    std::map<std::string, Installed> byKey;
    const auto take = [&](const std::string& key, int callback) {
        Installed& row = byKey[key];
        row.stringId = key;
        if (callback >= 0) row.callbacks[callback] = true;
        else row.events = true;
    };
    for (uint32_t c = 0; c < kCallbacks; ++c) {
        for (const std::string& key : item::CallbackPoint(c).Keys()) take(key, static_cast<int>(c));
    }
    for (const std::string& key : item::event.Keys()) take(key, -1);
    if (byKey.empty()) return out;
    const auto allocate = [](const char* name, thunks::Handler handler) { return thunks::Allocate(kOwner, name, std::move(handler)); };
    const uint32_t initThunk = allocate("item.callback.init", &InitThunk);
    g_callbackThunks[kCallbackInit] = initThunk;
    g_callbackThunks[kCallbackExit] = allocate("item.callback.exit", &CallbackThunk<kCallbackExit>);
    g_callbackThunks[kCallbackUpdate] = allocate("item.callback.update", &CallbackThunk<kCallbackUpdate>);
    g_callbackThunks[kCallbackDraw] = allocate("item.callback.draw", &CallbackThunk<kCallbackDraw>);
    AllocateEventThunks(std::make_index_sequence<kEvents.size()>{});
    for (auto& [key, row] : byKey) {
        const TypeInfo* info = Live().Find(key);
        if (info == nullptr) {
            std::fprintf(stderr, "[mods] item behaviour: %s names no item or hazard (its providers never run)\n", key.c_str());
            continue;
        }
        row.type = info->id;
        row.record = RecordRow(info->id);
        if (row.record == 0) {
            std::fprintf(stderr, "[mods] item behaviour: %s 0x%X has no row in item.type_records (its providers never run)\n",
                         key.c_str(), info->id);
            continue;
        }
        TypeWords words;
        words.key = key;
        words.events = row.events;
        for (uint32_t c = 0; c < kCallbacks; ++c) {
            row.words[c] = Word(row.record + kRecordCallbacks + 4 * c);
            words.words[c] = row.words[c];
            words.callbacks[c] = row.callbacks[c];
        }
        g_types[info->id] = words;
        Memory::Write32(row.record + kRecordCallbacks, initThunk);
        std::string taken;
        for (uint32_t c = 0; c < kCallbacks; ++c) {
            if (row.callbacks[c]) taken += std::string(taken.empty() ? "" : ", ") + "item.callback." + CallbackName(c);
        }
        if (row.events) taken += std::string(taken.empty() ? "" : ", ") + "item.event";
        std::fprintf(stderr,
                     "[mods] item behaviour: %s 0x%X row 0x%08X init 0x%08X exit 0x%08X update 0x%08X draw 0x%08X -> init "
                     "thunk 0x%08X (%s)\n",
                     key.c_str(), info->id, row.record, row.words[0], row.words[1], row.words[2], row.words[3], initThunk,
                     taken.c_str());
        out.push_back(row);
    }
    return out;
}

}  // namespace mods::item_behaviour
