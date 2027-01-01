// Group ai (mods/points/ai.h): ai.level on BattleParam::GetPlayerCpuLevel 8005A3F4 (phase 3 step 8); ai.tick on
// AISystem::UpdateAiMan 80020564, ai.select_mode on CpuAI::Update 800177A0, ai.choose_command on CpuAI::SelectAttack
// 80010390 and CpuAI::SelectChaseAttack 80010F4C, ai.choose_target on AiPlan::ChooseTarget 8001E4C4 and
// AiPlan::ChooseTargetAndAttack 8001EC98 (runtime-tier wraps with the base-id default of I11; phase 6 step 10), and
// their script bindings.
#include "mods/points/ai.h"

#include "guest_abi/cpu_context.h"
#include "memory.h"
#include "mods/points/guest.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/sites.h"

#include <algorithm>
#include <array>
#include <optional>

OPGA_SITE(game_BattleParam__GetPlayerCpuLevel)  // 8005A3F4
OPGA_SITE(game_AISystem__UpdateAiMan)           // 80020564
OPGA_SITE(game_CpuAI__Update)                   // 800177A0
OPGA_SITE(game_CpuAI__SelectAttack)             // 80010390
OPGA_SITE(game_CpuAI__SelectChaseAttack)        // 80010F4C
OPGA_SITE(game_AiPlan__ChooseTarget)            // 8001E4C4
OPGA_SITE(game_AiPlan__ChooseTargetAndAttack)   // 8001EC98

namespace mods::points::ai {

FilterPoint<Level, int32_t> level("ai.level");
EventPoint<Tick> tick("ai.tick");
ProviderPoint<std::string, ChooseCommand, Command> choose_command("ai.choose_command");
ProviderPoint<std::string, SelectMode, int32_t> select_mode("ai.select_mode");
ProviderPoint<std::string, ChooseTarget, int32_t> choose_target("ai.choose_target");

namespace {

namespace b = ::mods::scripts::bindings;

// The pairs of CpuAI::SelectAttack 80010390 and SelectChaseAttack 80010F4C (main.dol, RQ6): the immediates of
// 80010600-80010614 (0x11, 2), 80010674-80010688 (0x12, 5), 800106C0-800106D4 (0x10, 1) and the byte lists at r13 - 0x7FFC
// .. -0x7FC0 (0x803F7DA4-0x803F7DE0), action list / attack id list / step: -0x7FD4 / -0x7FD0 (5 / 4, step 0xB),
// -0x7FDC / -0x7FD8 (0xE / 6, 0xB), -0x7FCC / -0x7FC8 (0xD / 7, 0xB), -0x7FC4 / -0x7FC0 (0 0xA 0xF / 0 3 8, 0xB),
// -0x7FF4 / -0x7FF0 (2 3 0xC 0xD / 0 1 2 7, 0x12), -0x7FFC / -0x7FF8 (7 8 / 4 5, 0x12), -0x7FEC / -0x7FE8 (6 9 / 3 4,
// 0xE), -0x7FE4 / -0x7FE0 (1 4 0xB 0xD / 0 1 2 7, 0xE). Each (attack id, step) is one pair.
constexpr std::array<Pair, 21> kPairs = {{
    {0x11, 2, 0xB}, {0x12, 5, 0xB}, {0x10, 1, 0xB}, {0x5, 4, 0xB}, {0xE, 6, 0xB}, {0xD, 7, 0xB},
    {0x0, 0, 0xB},  {0xA, 3, 0xB},  {0xF, 8, 0xB},
    {0x2, 0, 0x12}, {0x3, 1, 0x12}, {0xC, 2, 0x12}, {0xD, 7, 0x12}, {0x7, 4, 0x12}, {0x8, 5, 0x12},
    {0x6, 3, 0xE},  {0x9, 4, 0xE},  {0x1, 0, 0xE},  {0x4, 1, 0xE},  {0xB, 2, 0xE},  {0xD, 7, 0xE},
}};

constexpr uint32_t kHasActionEntry = 0x800941A0;   // CharaParam::HasActionEntry(fighter, action) -> nonzero
constexpr uint32_t kPendingMode = 0x803F7DF4;      // r13-0x7FAC: SetAiMode's pending mode of slot 0 (slot 1 at +4)
constexpr uint32_t kPendingFlag = 0x803F7DFC;      // r13-0x7FA4: its pending flag of slot 0 (slot 1 at +4)
constexpr uint32_t kAiManSize = 0x1B0;             // the AI_MAN fields the points read lie below +0x1B0
constexpr int32_t kMaxMode = 10;                   // SetupFighter's modes 1, 3-10; InitAiMan's 0 and 2

std::array<Counters, 2> g_counters;
TargetTrace g_targetTrace = nullptr;

// ---- routes (the live character registry, mods::Boot) ----

Router& TheRouter() {
    static Router router;
    return router;
}

struct RouteCache {
    std::array<Route, 256> routes;
    bool built = false;
};
RouteCache g_commandRoutes, g_modeRoutes, g_targetRoutes;

template <typename Point>
const Route& RouteOf(const Point& point, RouteCache& cache, uint32_t id) {
    if (!cache.built) {
        cache.built = true;
        cache.routes.fill(Route{});
        const auto provided = [&point](const std::string& key) { return point.Provided(key); };
        if (TheRouter()) {
            for (uint32_t i = 0; i < cache.routes.size(); ++i) cache.routes[i] = TheRouter()(i, provided);
        }
    }
    static const Route none;
    return id < cache.routes.size() ? cache.routes[id] : none;
}

int32_t Half(uint32_t at) { return static_cast<int16_t>(Memory::Read16(at)); }

bool AiManAt(uint32_t ai) { return ai != 0 && Memory::Contains(ai, kAiManSize); }

uint32_t SlotOf(uint32_t ai) { return Memory::Read32(ai + kAiSlot) & 1u; }

void FillView(View& view, uint32_t ai, const Route& route) {
    view.ai = ai;
    view.player = SlotOf(ai);
    view.fighter = static_cast<int32_t>(Memory::Read32(ai + kAiChara));
    view.fighterId = route.stringId;
    view.base = route.baseId >= 0 ? route.baseId : view.fighter;
    view.level = Half(ai + kAiLevel) - 1;
    view.mode = Half(ai + kAiMode);
    view.step = static_cast<int32_t>(Memory::Read32(ai + kAiStep));
    view.attack = Half(ai + kAiAttack);
    view.state = static_cast<int32_t>(Memory::Read32(ai + kAiState));
    view.pad = Memory::Read32(ai + kAiPad);
}

// ---- ai.level ----

void GetPlayerCpuLevelAdapter(CpuContext* cpu) {
    const uint32_t player = cpu->gpr[3];
    Sites::Base(site::game_BattleParam__GetPlayerCpuLevel)(cpu);
    const int32_t word = static_cast<int32_t>(cpu->gpr[3]);
    if (word < 1 || word > 4) return;  // a human (0) or no parameter block (-1)
    Level ctx{player, word};
    int32_t filtered = level.Apply(ctx, word - 1);
    if (filtered < 0) filtered = 0;
    if (filtered > 3) filtered = 3;
    cpu->gpr[3] = static_cast<uint32_t>(filtered + 1);
}

// ---- ai.tick and ai.select_mode ----

// The mode the game requests, per slot: a value the runtime wrote to +0x190 is not the game's. UpdateAiMan's pending
// flag (SetAiMode) and a +0x190 that differs from the last answer are the game's writes.
struct ModeShadow {
    uint32_t ai = 0;
    int32_t game = 0;
    int32_t written = -1;  // the last answer written to +0x190; -1: none
};
std::array<ModeShadow, 2> g_modes;
uint32_t g_updated = 0;  // the AI_MAN whose CpuAI::Update ran inside the current UpdateAiMan call

ModeShadow& ShadowOf(uint32_t ai) {
    ModeShadow& shadow = g_modes[SlotOf(ai)];
    if (shadow.ai != ai) shadow = {ai, Half(ai + kAiModeRequest), -1};
    return shadow;
}

// AISystem::UpdateAiMan(fighter).
void UpdateAiManAdapter(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3];
    uint32_t ai = 0;
    if (fighter != 0 && Memory::TryRead32(fighter + kFighterAiMan, ai) && AiManAt(ai) && select_mode.SubscriberCount() != 0) {
        const uint32_t slot = SlotOf(ai);
        if (Memory::Read32(kPendingFlag + 4 * slot) != 0) {
            ModeShadow& shadow = ShadowOf(ai);
            shadow.game = static_cast<int16_t>(Memory::Read32(kPendingMode + 4 * slot) & 0xFFFFu);
            shadow.written = -1;
        }
    }
    const uint32_t outer = g_updated;
    g_updated = 0;
    Sites::Base(site::game_AISystem__UpdateAiMan)(cpu);
    const uint32_t ran = g_updated;
    g_updated = outer;
    if (ran == 0 || ran != ai || tick.SubscriberCount() == 0) return;
    Tick ctx;
    FillView(ctx, ai, RouteOf(select_mode, g_modeRoutes, Memory::Read32(ai + kAiChara)));
    tick.Fire(ctx);
}

// CpuAI::Update(ai): the pending mode is applied; the mode is copied at 80017C48.
void CpuAiUpdateAdapter(CpuContext* cpu) {
    const uint32_t ai = cpu->gpr[3];
    if (AiManAt(ai)) {
        g_updated = ai;
        if (select_mode.SubscriberCount() != 0) {
            const Route& route = RouteOf(select_mode, g_modeRoutes, Memory::Read32(ai + kAiChara));
            if (!route.key.empty()) {
                ModeShadow& shadow = ShadowOf(ai);
                const int32_t now = Half(ai + kAiModeRequest);
                if (shadow.written < 0 || now != shadow.written) shadow.game = now;
                SelectMode ctx;
                FillView(ctx, ai, route);
                ctx.requested = shadow.game;
                int32_t mode = select_mode.Call(route.key, ctx, [&](SelectMode&) { return shadow.game; });
                mode = std::clamp(mode, 0, kMaxMode);
                Memory::Write16(ai + kAiModeRequest, static_cast<uint16_t>(mode));
                shadow.written = mode;
                if (mode != shadow.game) ++g_counters[ctx.player].modeAnswers;
            }
        }
    }
    Sites::Base(site::game_CpuAI__Update)(cpu);
}

// ---- ai.choose_command ----

// The call a script's answer is checked against (the check runs inside choose_command.Call).
struct CommandCall {
    const ChooseCommand* ctx = nullptr;
    const CpuContext* cpu = nullptr;
};
CommandCall g_command;

bool HasAction(const CpuContext& cpu, uint32_t fighter, int32_t action) {
    return ::mods::points::detail::CallGuest(cpu, kHasActionEntry, {fighter, static_cast<uint32_t>(action)}) != 0;
}

// Why an answer cannot run for this fighter ("" when it can).
std::string Refusal(const Command& answer, const ChooseCommand& ctx, const CpuContext& cpu) {
    if (answer.attack == -1) return {};
    const Pair* pair = FindPair(answer.attack, answer.step);
    if (pair == nullptr) {
        return "{attack = " + std::to_string(answer.attack) + ", step = " + std::to_string(answer.step) +
               "}, which is no pair of the game's pickers";
    }
    if (!HasAction(cpu, Memory::Read32(ctx.ai + kAiFighter), pair->action)) {
        return "{attack = " + std::to_string(answer.attack) + ", step = " + std::to_string(answer.step) + "}, whose action " +
               std::to_string(pair->action) + " " + (ctx.fighterId.empty() ? std::to_string(ctx.fighter) : ctx.fighterId) +
               " has no entry for";
    }
    return {};
}

void PickerAdapter(CpuContext* cpu, const Site& site, bool chase) {
    const uint32_t ai = cpu->gpr[3];
    if (!AiManAt(ai)) {
        Sites::Base(site)(cpu);
        return;
    }
    const Route& route = RouteOf(choose_command, g_commandRoutes, Memory::Read32(ai + kAiChara));
    if (route.key.empty()) {
        Sites::Base(site)(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    ChooseCommand ctx;
    FillView(ctx, ai, route);
    ctx.chase = chase;
    ctx.arg = chase ? -1 : static_cast<int32_t>(entry.gpr[5]);
    ctx.opponent = entry.gpr[4] != 0 && Memory::Contains(entry.gpr[4] + 0xAA, 2) ? Half(entry.gpr[4] + 0xAA) : -1;
    const uint32_t flags = Memory::Read32(ai + kAiStepFlags), step = Memory::Read32(ai + kAiStep);
    const uint16_t attack = Memory::Read16(ai + kAiAttack);
    std::optional<Command> game;
    const auto base = [&](ChooseCommand&) -> Command {
        *cpu = entry;
        Sites::Base(site)(cpu);
        game = cpu->gpr[3] != 0 ? Command{Half(ai + kAiAttack), static_cast<int32_t>(Memory::Read32(ai + kAiStep))}
                                : Command{-1, 0};
        return *game;
    };
    const CommandCall outer = g_command;
    g_command = {&ctx, &entry};
    Command answer = choose_command.Call(route.key, ctx, base);
    g_command = outer;
    if (const std::string why = Refusal(answer, ctx, entry); !why.empty()) {
        // A C++ provider's answer (a script's was checked and refused before): the game's pick runs.
        HookHub::Note("provider ai.choose_command key " + route.key + ": answered " + why + "; the game's pick runs");
        answer = game ? *game : base(ctx);
    }
    if (game && answer == *game) return;  // the game's pick, as the picker left it
    if (answer.attack < 0) {
        // No attack: the fields as they were (a picker that ran may have written them).
        Memory::Write32(ai + kAiStepFlags, flags);
        Memory::Write32(ai + kAiStep, step);
        Memory::Write16(ai + kAiAttack, attack);
        cpu->gpr[3] = 0;
    } else {
        Memory::Write16(ai + kAiAttack, static_cast<uint16_t>(answer.attack));
        Memory::Write32(ai + kAiStep, static_cast<uint32_t>(answer.step));
        Memory::Write32(ai + kAiStepFlags, 0);
        cpu->gpr[3] = 1;
    }
    ++g_counters[ctx.player].commandAnswers;
}

void SelectAttackAdapter(CpuContext* cpu) { PickerAdapter(cpu, site::game_CpuAI__SelectAttack, false); }
void SelectChaseAttackAdapter(CpuContext* cpu) { PickerAdapter(cpu, site::game_CpuAI__SelectChaseAttack, true); }

// ---- ai.choose_target (runtime tier, I11) ----

void TargetEntry(CpuContext* cpu, const Site& site, int32_t plan) {
    const SiteEntry next = HookHub::Next(site);
    const uint32_t ai = cpu->gpr[3];
    if (!AiManAt(ai)) {
        next(cpu);
        return;
    }
    const uint32_t id = Memory::Read32(ai + kAiChara);
    const Route& route = RouteOf(choose_target, g_targetRoutes, id);
    const uint32_t slot = SlotOf(ai);
    Counters& counters = g_counters[slot];
    const uint32_t call = ++counters.targetCalls;
    if (route.key.empty() && route.baseId < 0) {
        next(cpu);
        if (cpu->gpr[3] != 0) ++counters.targetHandled;
        if (g_targetTrace != nullptr) g_targetTrace(slot, call, plan, cpu->gpr[3] != 0 ? 1 : 0);
        return;
    }
    const CpuContext entry = *cpu;
    ChooseTarget ctx;
    FillView(ctx, ai, route);
    ctx.plan = plan;
    const auto base = [&](ChooseTarget&) -> int32_t {
        *cpu = entry;
        if (route.baseId >= 0) {
            Memory::Write32(ai + kAiChara, static_cast<uint32_t>(route.baseId));
            ++counters.targetSwaps;
        }
        next(cpu);
        if (route.baseId >= 0) Memory::Write32(ai + kAiChara, id);
        return static_cast<int32_t>(cpu->gpr[3]);
    };
    const int32_t handled = route.key.empty() ? base(ctx) : choose_target.Call(route.key, ctx, base);
    cpu->gpr[3] = handled != 0 ? 1u : 0u;
    if (handled != 0) ++counters.targetHandled;
    if (g_targetTrace != nullptr) g_targetTrace(slot, call, plan, handled != 0 ? 1 : 0);
}

void ChooseTargetEntry(CpuContext* cpu) { TargetEntry(cpu, site::game_AiPlan__ChooseTarget, 0); }
void ChooseTargetAndAttackEntry(CpuContext* cpu) { TargetEntry(cpu, site::game_AiPlan__ChooseTargetAndAttack, 1); }

// ---- script bindings ----

// A script's key: "<mod>:<name>" or "vanilla:<code>" as written, a bare name is a fighter of the script's own mod.
bool FighterKey(const b::SubscribeRequest& request, std::string& key, std::string* why) {
    if (!b::FromValue(request.key, key, why)) return false;
    if (key.empty()) {
        if (why) *why = "a fighter key is \"vanilla:<code>\", \"<mod>:<name>\" or a fighter name of the mod";
        return false;
    }
    if (key.find(':') == std::string::npos) key = HookHub::Owner(request.owner).id + ":" + key;
    return true;
}

template <typename Ctx>
std::vector<b::Field> ViewFields() {
    const auto integer = [](const char* name, int64_t (*get)(const Ctx&)) {
        return b::Computed<Ctx>(name, b::ValueType::Integer, [get](const Ctx& c) -> b::Value { return get(c); });
    };
    return {
        integer("player", [](const Ctx& c) -> int64_t { return c.player; }),
        integer("fighter", [](const Ctx& c) -> int64_t { return c.fighter; }),
        b::Computed<Ctx>("fighter_id", b::ValueType::String, [](const Ctx& c) -> b::Value { return c.fighterId; }),
        integer("base", [](const Ctx& c) -> int64_t { return c.base; }),
        integer("level", [](const Ctx& c) -> int64_t { return c.level; }),
        integer("mode", [](const Ctx& c) -> int64_t { return c.mode; }),
        integer("step", [](const Ctx& c) -> int64_t { return c.step; }),
        integer("attack", [](const Ctx& c) -> int64_t { return c.attack; }),
        integer("state", [](const Ctx& c) -> int64_t { return c.state; }),
        integer("pad", [](const Ctx& c) -> int64_t { return c.pad; }),
    };
}

b::Record CommandRecord(const Command& c) {
    if (c.attack < 0) return b::Record{{{"attack", -1}}};
    return b::Record{{{"attack", c.attack}, {"step", c.step}}};
}

// A script's { attack, step } (attack -1: no attack), or nullopt with `why`.
std::optional<Command> CommandOf(const b::Record& record, std::string* why) {
    std::optional<int64_t> attack, step;
    for (const auto& [name, value] : record.fields) {
        if (name == "attack") attack = value;
        else if (name == "step") step = value;
        else {
            if (why) *why = "a record with the field '" + name + "' (a command is { attack, step })";
            return std::nullopt;
        }
    }
    if (!attack || (*attack != -1 && !step)) {
        if (why) *why = b::Describe(b::Value(record)) + " (a command is { attack, step }, or { attack = -1 } for none)";
        return std::nullopt;
    }
    if (*attack < -1 || *attack > 0x7FFF || (step && (*step < 0 || *step > 0x1A))) {
        if (why) *why = b::Describe(b::Value(record)) + ", which is out of range";
        return std::nullopt;
    }
    return Command{static_cast<int32_t>(*attack), *attack == -1 ? 0 : static_cast<int32_t>(*step)};
}

template <typename Point, typename Ctx, typename R, typename ToValue, typename FromValue>
b::Binding ProviderBinding(Point& point, std::vector<b::Field> fields, b::ValueType type, ToValue toValue, FromValue fromValue) {
    b::Binding binding{point.Name(), HookKind::Provider, std::move(fields), type, b::ValueType::String};
    binding.subscribe = [&point, toValue, fromValue](const b::SubscribeRequest& request, std::string* why) {
        std::string key;
        if (!FighterKey(request, key, why)) return false;
        std::shared_ptr<b::Subscriber> sub = request.subscriber;
        using Vanilla = typename Point::Vanilla;
        point.Provide(request.owner, key, [sub, toValue, fromValue](Ctx& ctx, const Vanilla& vanilla) -> R {
            std::optional<R> below;
            const b::Value out = sub->Provide(&ctx, [&] {
                below = vanilla(ctx);
                return toValue(*below);
            });
            if (const std::optional<R> answer = fromValue(out)) return *answer;
            return below ? *below : vanilla(ctx);
        }, request.override);
        return true;
    };
    return binding;
}

void BindScripts() {
    b::Binding levelBinding = b::Filter(level, {b::ReadOnly("player", &Level::player)});
    levelBinding.check = b::IntegerRange(0, 3);
    b::Register(std::move(levelBinding));

    b::Register(b::Event(tick, ViewFields<Tick>()));

    std::vector<b::Field> commandFields = ViewFields<ChooseCommand>();
    commandFields.push_back(b::Computed<ChooseCommand>("chase", b::ValueType::Boolean,
                                                       [](const ChooseCommand& c) -> b::Value { return c.chase; }));
    commandFields.push_back(b::Computed<ChooseCommand>("arg", b::ValueType::Integer,
                                                       [](const ChooseCommand& c) -> b::Value { return int64_t{c.arg}; }));
    commandFields.push_back(b::Computed<ChooseCommand>("opponent", b::ValueType::Integer,
                                                       [](const ChooseCommand& c) -> b::Value { return int64_t{c.opponent}; }));
    b::Binding command = ProviderBinding<decltype(choose_command), ChooseCommand, Command>(
        choose_command, std::move(commandFields), b::ValueType::Record,
        [](const Command& c) { return b::Value(CommandRecord(c)); },
        [](const b::Value& v) -> std::optional<Command> {
            const b::Record* record = std::get_if<b::Record>(&v);
            return record ? CommandOf(*record, nullptr) : std::nullopt;
        });
    command.check = [](const b::Value& value, std::string* why) {
        const b::Record* record = std::get_if<b::Record>(&value);
        if (record == nullptr) return true;  // the type check reports it
        const std::optional<Command> answer = CommandOf(*record, why);
        if (!answer) return false;
        if (g_command.ctx == nullptr || g_command.cpu == nullptr) return true;
        const std::string refusal = Refusal(*answer, *g_command.ctx, *g_command.cpu);
        if (!refusal.empty() && why) *why = refusal;
        return refusal.empty();
    };
    b::Register(std::move(command));

    std::vector<b::Field> modeFields = ViewFields<SelectMode>();
    modeFields.push_back(b::Computed<SelectMode>("requested", b::ValueType::Integer,
                                                 [](const SelectMode& c) -> b::Value { return int64_t{c.requested}; }));
    b::Binding mode = ProviderBinding<decltype(select_mode), SelectMode, int32_t>(
        select_mode, std::move(modeFields), b::ValueType::Integer, [](int32_t m) { return b::Value(int64_t{m}); },
        [](const b::Value& v) -> std::optional<int32_t> {
            if (const int64_t* m = std::get_if<int64_t>(&v)) return static_cast<int32_t>(*m);
            return std::nullopt;
        });
    mode.check = b::IntegerRange(0, kMaxMode, "an AI mode (0-10)");
    b::Register(std::move(mode));

    std::vector<b::Field> targetFields = ViewFields<ChooseTarget>();
    targetFields.push_back(b::Computed<ChooseTarget>("plan", b::ValueType::Integer,
                                                     [](const ChooseTarget& c) -> b::Value { return int64_t{c.plan}; }));
    b::Binding target = ProviderBinding<decltype(choose_target), ChooseTarget, int32_t>(
        choose_target, std::move(targetFields), b::ValueType::Integer, [](int32_t r) { return b::Value(int64_t{r}); },
        [](const b::Value& v) -> std::optional<int32_t> {
            if (const int64_t* r = std::get_if<int64_t>(&v)) return static_cast<int32_t>(*r);
            return std::nullopt;
        });
    target.check = b::IntegerRange(0, 1, "0 (the caller's default plan) or 1 (a target was set)");
    b::Register(std::move(target));
}

}  // namespace

const Pair* FindPair(int32_t attack, int32_t step) {
    for (const Pair& pair : kPairs) {
        if (pair.attack == attack && pair.step == step) return &pair;
    }
    return nullptr;
}

void SetRouter(Router router) {
    TheRouter() = std::move(router);
    g_commandRoutes.built = g_modeRoutes.built = g_targetRoutes.built = false;
}

const Counters& CountersOf(uint32_t player) { return g_counters[player & 1u]; }

void SetTargetTrace(TargetTrace trace) { g_targetTrace = trace; }

namespace detail {
void ResetAiForTesting() {
    g_counters = {};
    g_modes = {};
    g_updated = 0;
    g_command = {};
    g_commandRoutes.built = g_modeRoutes.built = g_targetRoutes.built = false;
}
}  // namespace detail

}  // namespace mods::points::ai

void mods::points::BindAi() {
    HookHub::BindSite(site::game_BattleParam__GetPlayerCpuLevel, &ai::GetPlayerCpuLevelAdapter, "ai.level@8005A3F4",
                      {&ai::level});
    // Phase 6 step 10 (I8).
    HookHub::BindSite(site::game_AISystem__UpdateAiMan, &ai::UpdateAiManAdapter, "ai.tick@80020564",
                      {&ai::tick, &ai::select_mode});
    HookHub::BindSite(site::game_CpuAI__Update, &ai::CpuAiUpdateAdapter, "ai.select_mode@800177A0",
                      {&ai::tick, &ai::select_mode});
    HookHub::BindSite(site::game_CpuAI__SelectAttack, &ai::SelectAttackAdapter, "ai.choose_command@80010390",
                      {&ai::choose_command});
    HookHub::BindSite(site::game_CpuAI__SelectChaseAttack, &ai::SelectChaseAttackAdapter, "ai.choose_command@80010F4C",
                      {&ai::choose_command});
    // I11: always attached (the registries are planned after the freeze); a vanilla fighter without a provider runs the
    // game's function as it is.
    HookHub::AttachRuntime(site::game_AiPlan__ChooseTarget, &ai::ChooseTargetEntry, "runtime:chara-base choose_target");
    HookHub::AttachRuntime(site::game_AiPlan__ChooseTargetAndAttack, &ai::ChooseTargetAndAttackEntry,
                           "runtime:chara-base choose_target_and_attack");
    ai::BindScripts();
}
