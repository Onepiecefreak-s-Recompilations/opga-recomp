// Group stage (mods/points/stage.h): stage.music on Battle::StartStageBgm 8004E428 and BattleSound::PlayStream
// 800A7364, and its script binding; stage.light_color on Battle::GetStageLightColor 8004BEA8 and stage.damage_ignore on
// StageObjHit::IsDamageIgnoredByStage 800F8280 (phase 5 step 2, runtime-tier wraps with the base-id default of H6).
#include "mods/points/stage.h"

#include "guest_abi/cpu_context.h"
#include "memory.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"

#include <array>

OPGA_SITE(game_Battle__StartStageBgm)      // 8004E428
OPGA_SITE(game_BattleSound__PlayStream)    // 800A7364
OPGA_SITE(game_Battle__GetStageLightColor)  // 8004BEA8
OPGA_SITE(game_StageObjHit__IsDamageIgnoredByStage)  // 800F8280

namespace mods::points::stage {

FilterPoint<Music, uint32_t> music("stage.music");
ProviderPoint<std::string, LightColor, uint32_t> light_color("stage.light_color");
ProviderPoint<std::string, DamageIgnore, bool> damage_ignore("stage.damage_ignore");

namespace {

// While StartStageBgm runs (game fiber only).
bool g_inStageBgm = false;

CueResolver& Resolver() {
    static CueResolver resolver;
    return resolver;
}

int32_t ParamWord(uint32_t offset) {
    uint32_t params = 0, value = 0;
    if (!Memory::TryRead32(0x803F85A0u, params) || params == 0 || !Memory::TryRead32(params + offset, value)) return -1;
    return static_cast<int32_t>(value);
}

void StartStageBgmAdapter(CpuContext* cpu) {
    const bool outer = g_inStageBgm;
    g_inStageBgm = true;
    Sites::Base(site::game_Battle__StartStageBgm)(cpu);
    g_inStageBgm = outer;
}

// BattleSound::PlayStream(entry, track): inside StartStageBgm, r4 is the stage's track.
void PlayStreamAdapter(CpuContext* cpu) {
    if (g_inStageBgm) {
        Music ctx{ParamWord(0x4), ParamWord(0x10)};
        const uint32_t track = cpu->gpr[4] & 0xFFFFu;
        cpu->gpr[4] = music.Apply(ctx, track) & 0xFFFFu;
    }
    Sites::Base(site::game_BattleSound__PlayStream)(cpu);
}

// ---- phase 5 step 2: the base-keyed switches (H6) ----

constexpr uint32_t kBattleParamPtr = 0x803F85A0;  // r13-0x7800: BattleParam::GetStageId 8005A67C reads +0x10 of it
constexpr uint32_t kStageManPtr = 0x803F85B0;     // r13-0x77F0: Stage::GetStageId 80060078 reads +4 of it

Router& TheRouter() {
    static Router router;
    return router;
}

// The routes of the two switches, built on their first call after SetRouter.
std::array<Route, 256> g_lightRoutes, g_damageRoutes;
bool g_lightBuilt = false, g_damageBuilt = false;

bool Active(const Route& route) { return !route.key.empty() || route.baseId >= 0; }

// The route of each stage id (0-0xFF) for one point, built on the first call (the registries and the providers are
// fixed by then: mods::Boot plans the registries after the hub froze, before the game starts).
template <typename Point>
const Route& RouteOf(const Point& point, std::array<Route, 256>& routes, bool& built, uint32_t id) {
    if (!built) {
        built = true;
        routes.fill(Route{});
        const auto provided = [&point](const std::string& key) { return point.Provided(key); };
        if (TheRouter()) {
            for (uint32_t i = 0; i < routes.size(); ++i) routes[i] = TheRouter()(i, provided);
        }
    }
    return routes[id & 0xFFu];
}

// Battle::GetStageLightColor(GXColor* out).
void LightColorEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_Battle__GetStageLightColor);
    uint32_t params = 0, word = 0;
    if (!Memory::TryRead32(kBattleParamPtr, params) || params == 0 || !Memory::TryRead32(params + 0x10, word) || word > 0xFFu) {
        next(cpu);
        return;
    }
    const Route& route = RouteOf(light_color, g_lightRoutes, g_lightBuilt, word);
    if (!Active(route)) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    const uint32_t out = entry.gpr[3];
    LightColor ctx{static_cast<int32_t>(word), route.baseId >= 0 ? route.baseId : static_cast<int32_t>(word), route.stringId};
    const auto base = [&](LightColor&) -> uint32_t {
        *cpu = entry;
        if (route.baseId >= 0) Memory::Write32(params + 0x10, static_cast<uint32_t>(route.baseId));
        next(cpu);
        if (route.baseId >= 0) Memory::Write32(params + 0x10, word);
        return Memory::Read32(out);
    };
    const uint32_t rgba = route.key.empty() ? base(ctx) : light_color.Call(route.key, ctx, base);
    Memory::Write32(out, rgba);
}

// StageObjHit::IsDamageIgnoredByStage(obj, unused, hit) -> 1 to ignore.
void DamageIgnoreEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageObjHit__IsDamageIgnoredByStage);
    uint32_t stageMan = 0, word = 0;
    if (!Memory::TryRead32(kStageManPtr, stageMan) || stageMan == 0 || !Memory::TryRead32(stageMan + 4, word) || word > 0xFFu) {
        next(cpu);
        return;
    }
    const Route& route = RouteOf(damage_ignore, g_damageRoutes, g_damageBuilt, word);
    if (!Active(route)) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    DamageIgnore ctx{static_cast<int32_t>(word), route.baseId >= 0 ? route.baseId : static_cast<int32_t>(word), route.stringId,
                     entry.gpr[3], entry.gpr[5]};
    const auto base = [&](DamageIgnore&) -> bool {
        *cpu = entry;
        if (route.baseId >= 0) Memory::Write32(stageMan + 4, static_cast<uint32_t>(route.baseId));
        next(cpu);
        if (route.baseId >= 0) Memory::Write32(stageMan + 4, word);
        return cpu->gpr[3] != 0;
    };
    const bool ignore = route.key.empty() ? base(ctx) : damage_ignore.Call(route.key, ctx, base);
    cpu->gpr[3] = ignore ? 1u : 0u;
}

// A script's key: "<mod>:<name>" or "vanilla:<code>" as written, a bare name is a stage of the script's own mod.
bool StageKey(const ::mods::scripts::bindings::SubscribeRequest& request, std::string& key, std::string* why) {
    if (!::mods::scripts::bindings::FromValue(request.key, key, why)) return false;
    if (key.empty()) {
        if (why) *why = "a stage key is \"vanilla:<code>\", \"<mod>:<name>\" or a stage name of the mod";
        return false;
    }
    if (key.find(':') == std::string::npos) key = HookHub::Owner(request.owner).id + ":" + key;
    return true;
}

void BindSwitchScripts() {
    namespace b = ::mods::scripts::bindings;
    const std::vector<b::Field> lightFields = {b::ReadOnly("stage", &LightColor::stage), b::ReadOnly("base", &LightColor::base),
                                               b::ReadOnly("stage_id", &LightColor::stageId)};
    b::Binding light{light_color.Name(), HookKind::Provider, lightFields, b::ValueType::Record, b::ValueType::String};
    light.check = [](const b::Value& value, std::string* why) {
        const b::Record* record = std::get_if<b::Record>(&value);
        if (record == nullptr) return true;  // the type check reports it
        for (const char* channel : {"r", "g", "b", "a"}) {
            const auto it = std::find_if(record->fields.begin(), record->fields.end(),
                                         [&](const auto& field) { return field.first == channel; });
            if (it == record->fields.end() || it->second < 0 || it->second > 255) {
                if (why) *why = std::string("a colour { r, g, b, a } of 0-255 (") + channel + " is missing or out of range)";
                return false;
            }
        }
        return true;
    };
    light.subscribe = [](const b::SubscribeRequest& request, std::string* why) {
        std::string key;
        if (!StageKey(request, key, why)) return false;
        std::shared_ptr<b::Subscriber> sub = request.subscriber;
        light_color.Provide(request.owner, key, [sub](LightColor& ctx, const decltype(light_color)::Vanilla& vanilla) -> uint32_t {
            std::optional<uint32_t> below;
            const auto record = [](uint32_t rgba) {
                return b::Record{{{"r", (rgba >> 24) & 0xFF}, {"g", (rgba >> 16) & 0xFF}, {"b", (rgba >> 8) & 0xFF}, {"a", rgba & 0xFF}}};
            };
            const b::Value out = sub->Provide(&ctx, [&] {
                below = vanilla(ctx);
                return b::Value(record(*below));
            });
            if (const b::Record* answer = std::get_if<b::Record>(&out)) {
                uint32_t rgba = 0;
                for (const auto& [channel, value] : answer->fields) {
                    const uint32_t v = static_cast<uint32_t>(value) & 0xFF;
                    if (channel == "r") rgba |= v << 24;
                    else if (channel == "g") rgba |= v << 16;
                    else if (channel == "b") rgba |= v << 8;
                    else if (channel == "a") rgba |= v;
                }
                return rgba;
            }
            return below ? *below : vanilla(ctx);
        }, request.override);
        return true;
    };
    b::Register(std::move(light));

    const std::vector<b::Field> damageFields = {b::ReadOnly("stage", &DamageIgnore::stage), b::ReadOnly("base", &DamageIgnore::base),
                                                b::ReadOnly("stage_id", &DamageIgnore::stageId),
                                                b::ReadOnly("object", &DamageIgnore::object), b::ReadOnly("hit", &DamageIgnore::hit)};
    b::Binding damage{damage_ignore.Name(), HookKind::Provider, damageFields, b::ValueType::Boolean, b::ValueType::String};
    damage.subscribe = [](const b::SubscribeRequest& request, std::string* why) {
        std::string key;
        if (!StageKey(request, key, why)) return false;
        std::shared_ptr<b::Subscriber> sub = request.subscriber;
        damage_ignore.Provide(request.owner, key, [sub](DamageIgnore& ctx, const decltype(damage_ignore)::Vanilla& vanilla) -> bool {
            std::optional<bool> below;
            const b::Value out = sub->Provide(&ctx, [&] {
                below = vanilla(ctx);
                return b::Value(*below);
            });
            if (const bool* answer = std::get_if<bool>(&out)) return *answer;
            return below ? *below : vanilla(ctx);
        }, request.override);
        return true;
    };
    b::Register(std::move(damage));
}

void BindScripts() {
    namespace b = ::mods::scripts::bindings;
    b::Binding binding = b::Filter(music, {b::ReadOnly("type", &Music::type), b::ReadOnly("stage", &Music::stage)});
    binding.check = b::IntegerRange(0x8000, 0x9FFF, "a stream id of oga_bgm.afs (0x8000-0x9FFF)");
    // A cue id (phase 3 step 10): the sound service's music stream of the cue.
    binding.fromString = [](const std::string& mod, const std::string& text, b::Value& out, std::string* why) {
        if (!Resolver()) {
            if (why) *why = "cue ids need the sound service";
            return false;
        }
        const std::optional<uint32_t> stream = Resolver()(mod, text, why);
        if (!stream) return false;
        out = static_cast<int64_t>(*stream);
        return true;
    };
    b::Register(std::move(binding));
}

}  // namespace

void SetCueResolver(CueResolver resolver) { Resolver() = std::move(resolver); }

void SetRouter(Router router) {
    TheRouter() = std::move(router);
    g_lightBuilt = g_damageBuilt = false;
}

std::string ProvidersOf(const std::string& stringId) {
    std::string out;
    const auto add = [&](const auto& point) {
        if (!point.Provided(stringId)) return;
        out += (out.empty() ? "" : ", ") + std::string(point.Name()) + " (" + HookHub::Owner(point.Holder(stringId)).id + ")";
    };
    add(light_color);
    add(damage_ignore);
    return out;
}

namespace detail {
bool InStageBgmForTesting() { return g_inStageBgm; }
}  // namespace detail

}  // namespace mods::points::stage

void mods::points::BindStage() {
    HookHub::BindSite(site::game_Battle__StartStageBgm, &stage::StartStageBgmAdapter, "stage.music@8004E428",
                      {&stage::music});
    HookHub::BindSite(site::game_BattleSound__PlayStream, &stage::PlayStreamAdapter, "stage.music@800A7364",
                      {&stage::music});
    stage::BindScripts();
    // Phase 5 step 2 (H6): always attached (the registries are planned after the freeze); a vanilla stage without a
    // provider runs the base body as it is.
    HookHub::AttachRuntime(site::game_Battle__GetStageLightColor, &stage::LightColorEntry, "runtime:stage-base light_color");
    HookHub::AttachRuntime(site::game_StageObjHit__IsDamageIgnoredByStage, &stage::DamageIgnoreEntry,
                           "runtime:stage-base damage_ignore");
    stage::BindSwitchScripts();
}
