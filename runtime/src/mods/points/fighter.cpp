// Group fighter (mods/points/fighter.h): fighter.hit_reaction on CharaDamage::DamageMain 8003EA30; fighter.voice on the
// line pickers and CharaParam::PickVoiceId 80091F68 (phase 6 step 9, runtime-tier wraps).
#include "mods/points/fighter.h"

#include "memory.h"
#include "mods/chara_voices.h"
#include "mods/points/guest.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"

#include <array>
#include <cstdio>

OPGA_SITE(game_CharaDamage__DamageMain)  // 8003EA30
OPGA_SITE(game_CharaParam__PickVoiceId)              // 80091F68
OPGA_SITE(game_CharaParam__PickIntroVoiceAdvSpecial)  // 80098764
OPGA_SITE(game_CharaParam__PickIntroVoiceAdv)         // 8009891C
OPGA_SITE(game_CharaParam__PickWinVoiceAdvSpecial)    // 80098B44
OPGA_SITE(game_CharaParam__PickWinVoiceAdv)           // 80098CE0
OPGA_SITE(game_CharaParam__PickIntroVoice)            // 80098F8C
OPGA_SITE(game_CharaParam__PickWinVoice)              // 80099468

namespace mods::points::fighter {

PhasedFilterPoint<HitReaction> hitReaction("fighter.hit_reaction");
ProviderPoint<std::string, Voice, uint32_t> voice("fighter.voice");

namespace {

void DamageMainAdapter(CpuContext* cpu) {
    HitReaction ctx{cpu, cpu->gpr[3]};
    hitReaction.Run(ctx, [cpu](HitReaction&) { Sites::Base(site::game_CharaDamage__DamageMain)(cpu); });
}

// ---- phase 6 step 9: fighter.voice ----

constexpr uint32_t kFighterTable = 0x803F7E18;     // r13-0x7F88: GetByPlayer 80023B6C's table, fighter i at +4i
constexpr uint32_t kFighterSlots = 4;
constexpr uint32_t kCharaParam = 0x1E8;             // fighter +0x1E8: CHARAPARAM (PickVoiceId's r3)
constexpr uint32_t kGetSoundIdOffset = 0x800AD41C;  // BattleData::GetCharaSoundIdOffset(id, variant)
constexpr uint32_t kRand = 0x80226D54;              // rand()

bool g_trace = false;
VoiceRouter g_router;
VoiceSetAnswer g_setAnswer;
VoiceCueResolver g_cueResolver;

std::array<VoiceRoute, 256> g_routes;
bool g_routesBuilt = false;

const VoiceRoute& RouteOf(uint32_t id) {
    if (!g_routesBuilt) {
        g_routesBuilt = true;
        g_routes.fill(VoiceRoute{});
        const auto provided = [](const std::string& key) { return voice.Provided(key); };
        if (g_router) {
            for (uint32_t i = 0; i < g_routes.size(); ++i) g_routes[i] = g_router(i, provided);
        }
    }
    return g_routes[id & 0xFFu];
}

bool Active(const VoiceRoute& route) { return !route.key.empty() || route.set; }

std::string Hex(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", v);
    return text;
}

void Trace(const Voice& ctx, const char* source, uint32_t heard, const std::string& tail) {
    if (!g_trace) return;
    std::string what = ctx.kind;
    if (ctx.slot >= 0) what += " " + std::to_string(ctx.slot) + " " + ctx.slotName + " via " + ctx.caller;
    std::fprintf(stderr, "[chara-probe] voice: P%d id %s %s opponent %s: %s %s%s\n", ctx.player + 1, Hex(static_cast<uint32_t>(ctx.fighter)).c_str(),
                 what.c_str(), ctx.opponent < 0 ? "none" : Hex(static_cast<uint32_t>(ctx.opponent)).c_str(), source,
                 heard == voices::kNone ? "none" : Hex(heard).c_str(), tail.c_str());
    std::fflush(stderr);
}

// The context of a call for the fighter at `object` (its +8 player, +0xC id).
Voice Context(uint32_t object, uint32_t id, const VoiceRoute& route, const char* kind) {
    Voice ctx;
    ctx.fighterObject = object;
    ctx.player = static_cast<int32_t>(Memory::Read32(object + 8));
    ctx.fighter = static_cast<int32_t>(id);
    ctx.base = route.baseId >= 0 ? route.baseId : static_cast<int32_t>(id);
    ctx.fighterId = route.stringId;
    ctx.kind = kind;
    // The opponent as the pickers find it: GetByPlayer(1 - fighter +8) (PickIntroVoice 80098FA8-80098FB0).
    const uint32_t other = ctx.player == 0 || ctx.player == 1 ? static_cast<uint32_t>(1 - ctx.player) : kFighterSlots;
    uint32_t opponent = 0, opponentId = 0;
    if (other < kFighterSlots && Memory::TryRead32(kFighterTable + 4 * other, opponent) && opponent != 0 &&
        Memory::TryRead32(opponent + 0xC, opponentId) && opponentId <= 0xFFu) {
        ctx.opponent = static_cast<int32_t>(opponentId);
        const VoiceRoute& theirs = RouteOf(opponentId);
        ctx.opponentId = theirs.stringId;
        ctx.opponentBaseId = theirs.baseStringId.empty() ? theirs.stringId : theirs.baseStringId;
    }
    return ctx;
}

uint32_t GuestRandom(const CpuContext& entry, uint32_t n) {
    if (n <= 1) return 0;
    return detail::CallGuest(entry, kRand) % n;
}

// A line picker: s32 f(Fighter*) -> the id PlayVoiceStream plays.
void LineEntry(CpuContext* cpu, const Site& site, const char* kind) {
    const SiteEntry next = HookHub::Next(site);
    const uint32_t object = cpu->gpr[3];
    uint32_t id = 0;
    if (object == 0 || !Memory::TryRead32(object + 0xC, id) || id > 0xFFu || !Memory::Contains(object + 8, 4)) {
        next(cpu);
        return;
    }
    const VoiceRoute& route = RouteOf(id);
    const bool swap = route.baseId >= 0 && static_cast<uint32_t>(route.baseId) != id;
    if (!Active(route) && !swap && !g_trace) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    Voice ctx = Context(object, id, route, kind);
    const char* source = "game";
    const auto game = [&](Voice&) -> uint32_t {
        *cpu = entry;
        if (swap) Memory::Write32(object + 0xC, static_cast<uint32_t>(route.baseId));
        next(cpu);
        if (swap) Memory::Write32(object + 0xC, id);
        source = swap ? "game (as its base)" : "game";
        return cpu->gpr[3] & 0xFFFFu;
    };
    const auto below = [&](Voice& c) -> uint32_t {
        if (route.set && g_setAnswer) {
            if (const std::optional<uint32_t> answer = g_setAnswer(c, [&](uint32_t n) { return GuestRandom(entry, n); })) {
                source = "set";
                return *answer & 0xFFFFu;
            }
        }
        return game(c);
    };
    uint32_t answer = 0;
    if (route.key.empty()) {
        answer = below(ctx);
    } else {
        source = "script";  // below() names the set or the game when the chain reaches it
        answer = voice.Call(route.key, ctx, below) & 0xFFFFu;
    }
    cpu->gpr[3] = answer;
    Trace(ctx, source, answer, " (PlayVoiceStream, no offset)");
}

void PickIntroVoiceEntry(CpuContext* cpu) { LineEntry(cpu, site::game_CharaParam__PickIntroVoice, "intro"); }
void PickWinVoiceEntry(CpuContext* cpu) { LineEntry(cpu, site::game_CharaParam__PickWinVoice, "win"); }
void PickIntroAdvSpecialEntry(CpuContext* cpu) {
    LineEntry(cpu, site::game_CharaParam__PickIntroVoiceAdvSpecial, "intro_adventure_special");
}
void PickIntroAdvEntry(CpuContext* cpu) { LineEntry(cpu, site::game_CharaParam__PickIntroVoiceAdv, "intro_adventure"); }
void PickWinAdvSpecialEntry(CpuContext* cpu) {
    LineEntry(cpu, site::game_CharaParam__PickWinVoiceAdvSpecial, "win_adventure_special");
}
void PickWinAdvEntry(CpuContext* cpu) { LineEntry(cpu, site::game_CharaParam__PickWinVoiceAdv, "win_adventure"); }

// CharaParam::PickVoiceId(CHARAPARAM, slot) -> the raw id its caller plays (+ the caller's offset).
void PickVoiceIdEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_CharaParam__PickVoiceId);
    const uint32_t param = cpu->gpr[3];
    const int32_t slot = static_cast<int32_t>(cpu->gpr[4]);
    uint32_t object = 0;
    for (uint32_t i = 0; i < kFighterSlots && param != 0; ++i) {
        uint32_t f = 0, p = 0;
        if (Memory::TryRead32(kFighterTable + 4 * i, f) && f != 0 && Memory::TryRead32(f + kCharaParam, p) && p == param) {
            object = f;
            break;
        }
    }
    uint32_t id = 0;
    if (object == 0 || slot < 0 || slot >= static_cast<int32_t>(voices::kSlotCount) || !Memory::TryRead32(object + 0xC, id) ||
        id > 0xFFu) {
        next(cpu);
        return;
    }
    const VoiceRoute& route = RouteOf(id);
    if (!Active(route) && !g_trace) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    Voice ctx = Context(object, id, route, "slot");
    ctx.slot = slot;
    ctx.slotName = voices::SlotName(static_cast<uint32_t>(slot));
    const voices::Caller caller = voices::CallerOf(entry.lr);
    ctx.caller = voices::CallerName(caller);
    // The offset the caller adds: GetCharaSoundIdOffset(+0xC, +0x1C), as PlayVoice 8009787C asks it.
    const uint32_t offset =
        voices::AddsOffset(caller) ? detail::CallGuest(entry, kGetSoundIdOffset, {id, Memory::Read32(object + 0x1C)}) & 0xFFFFu : 0u;
    const char* source = "game";
    const auto game = [&](Voice&) -> uint32_t {
        *cpu = entry;
        next(cpu);
        source = "game";
        return voices::Heard(cpu->gpr[3] & 0xFFFFu, offset);
    };
    const auto below = [&](Voice& c) -> uint32_t {
        if (route.set && g_setAnswer) {
            if (const std::optional<uint32_t> answer = g_setAnswer(c, [&](uint32_t n) { return GuestRandom(entry, n); })) {
                source = "set";
                return *answer & 0xFFFFu;
            }
        }
        return game(c);
    };
    uint32_t heard = 0;
    if (route.key.empty()) {
        heard = below(ctx);
    } else {
        source = "script";  // below() names the set or the game when the chain reaches it
        heard = voice.Call(route.key, ctx, below) & 0xFFFFu;
    }
    const uint32_t raw = voices::Compensate(heard, offset);
    cpu->gpr[3] = raw;
    Trace(ctx, source, heard, " (PickVoiceId answers " + (raw == voices::kNone ? std::string("none") : Hex(raw)) + ", offset " +
                                  Hex(offset) + ")");
}

// A script's key: "<mod>:<name>" or "vanilla:<code>" as written, a bare name is a fighter of the script's own mod.
bool FighterKey(const ::mods::scripts::bindings::SubscribeRequest& request, std::string& key, std::string* why) {
    if (!::mods::scripts::bindings::FromValue(request.key, key, why)) return false;
    if (key.empty()) {
        if (why) *why = "a fighter key is \"vanilla:<code>\", \"<mod>:<name>\" or a fighter name of the mod";
        return false;
    }
    if (key.find(':') == std::string::npos) key = HookHub::Owner(request.owner).id + ":" + key;
    return true;
}

void BindVoiceScripts() {
    namespace b = ::mods::scripts::bindings;
    const std::vector<b::Field> fields = {
        b::ReadOnly("fighter", &Voice::fighter),       b::ReadOnly("base", &Voice::base),
        b::ReadOnly("fighter_id", &Voice::fighterId),  b::ReadOnly("player", &Voice::player),
        b::ReadOnly("opponent", &Voice::opponent),     b::ReadOnly("opponent_id", &Voice::opponentId),
        b::ReadOnly("kind", &Voice::kind),             b::ReadOnly("slot", &Voice::slot),
        b::ReadOnly("slot_name", &Voice::slotName),    b::ReadOnly("caller", &Voice::caller)};
    b::Binding binding{voice.Name(), HookKind::Provider, fields, b::ValueType::Integer, b::ValueType::String};
    binding.check = b::IntegerRange(0, 0xFFFF, "a sound id 0-0xFFFF (0xFFFF: no line)");
    binding.fromString = [](const std::string& mod, const std::string& text, b::Value& out, std::string* why) {
        if (!g_cueResolver) {
            if (why) *why = "cue ids need the sound service";
            return false;
        }
        const std::optional<uint32_t> id = g_cueResolver(mod, text, why);
        if (!id) return false;
        out = static_cast<int64_t>(*id);
        return true;
    };
    binding.subscribe = [](const b::SubscribeRequest& request, std::string* why) {
        std::string key;
        if (!FighterKey(request, key, why)) return false;
        std::shared_ptr<b::Subscriber> sub = request.subscriber;
        voice.Provide(request.owner, key, [sub](Voice& ctx, const decltype(voice)::Vanilla& vanilla) -> uint32_t {
            std::optional<uint32_t> below;
            const b::Value out = sub->Provide(&ctx, [&] {
                below = vanilla(ctx);
                return b::Value(static_cast<int64_t>(*below));
            });
            if (const int64_t* answer = std::get_if<int64_t>(&out)) return static_cast<uint32_t>(*answer) & 0xFFFFu;
            return below ? *below : vanilla(ctx);
        }, request.override);
        return true;
    };
    b::Register(std::move(binding));
}

}  // namespace

void SetVoiceRouter(VoiceRouter router) {
    g_router = std::move(router);
    g_routesBuilt = false;
}
void SetVoiceSet(VoiceSetAnswer answer) { g_setAnswer = std::move(answer); }
void SetVoiceCueResolver(VoiceCueResolver resolver) { g_cueResolver = std::move(resolver); }
void SetVoiceTrace(bool on) { g_trace = on; }

}  // namespace mods::points::fighter

void mods::points::BindFighter() {
    HookHub::BindSite(site::game_CharaDamage__DamageMain, &fighter::DamageMainAdapter, "fighter.hit_reaction@8003EA30",
                      {&fighter::hitReaction});
    // Phase 6 step 9 (I7, I11): always attached (the registries and voice sets are planned after the freeze); a vanilla
    // fighter without a provider or a voice set runs the game's code as it is.
    HookHub::AttachRuntime(site::game_CharaParam__PickVoiceId, &fighter::PickVoiceIdEntry, "runtime:voices slot");
    HookHub::AttachRuntime(site::game_CharaParam__PickIntroVoiceAdvSpecial, &fighter::PickIntroAdvSpecialEntry,
                           "runtime:voices intro_adventure_special");
    HookHub::AttachRuntime(site::game_CharaParam__PickIntroVoiceAdv, &fighter::PickIntroAdvEntry, "runtime:voices intro_adventure");
    HookHub::AttachRuntime(site::game_CharaParam__PickWinVoiceAdvSpecial, &fighter::PickWinAdvSpecialEntry,
                           "runtime:voices win_adventure_special");
    HookHub::AttachRuntime(site::game_CharaParam__PickWinVoiceAdv, &fighter::PickWinAdvEntry, "runtime:voices win_adventure");
    HookHub::AttachRuntime(site::game_CharaParam__PickIntroVoice, &fighter::PickIntroVoiceEntry, "runtime:voices intro");
    HookHub::AttachRuntime(site::game_CharaParam__PickWinVoice, &fighter::PickWinVoiceEntry, "runtime:voices win");
    fighter::BindVoiceScripts();
}
