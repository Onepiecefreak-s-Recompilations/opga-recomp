// Stage slot providers 0-17 (mods/stage_slots.h; docs/mod-system-phase5.md H7, H8, steps 3 and 4): the provider points,
// their script bindings, the writer of the thunks into the stage.hooks copy and the thunks' dispatch.
#include "mods/stage_slots.h"

#include "mods/script_bindings.h"
#include "mods/thunks.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace mods::stage_slots {

namespace {

constexpr uint32_t kStageManPtr = 0x803F85B0;  // StageMan
constexpr uint32_t kCharaNode = 0x1F0;         // Chara +0x1F0: its HitContMan node
constexpr uint32_t kBodyPosition = 0x178;      // HitBody +0x178 / +0x17C / +0x180: the world position
constexpr uint32_t kBodyPush = 0x20 + 0xB8;    // HitBody +0x20 HitMove, +0xB8 / +0xBC / +0xC0 the push velocity

SlotPoint g_load("stage.load"), g_init("stage.init"), g_event("stage.handle_event"), g_exit("stage.exit"),
    g_update("stage.update"), g_draw("stage.draw"), g_alloc("stage.collision_alloc"), g_free("stage.collision_free"),
    g_partUpdate("stage.collision_update"), g_bodyContact("stage.body_contact"), g_push("stage.push");
NumberPoint g_ground("stage.ground_query"), g_slot16("stage.slot16");
BooleanPoint g_line("stage.line_query"), g_overFloor("stage.over_floor");
IntegerPoint g_attack("stage.attack_contact"), g_fighterLate("stage.fighter_late"), g_material("stage.material_at");

SlotPoint* const kVoid[kSlotCount] = {&g_load, &g_init,  &g_event, &g_exit,        &g_update, &g_draw,
                                      &g_alloc, &g_free, &g_partUpdate, nullptr,   nullptr,   nullptr,
                                      &g_bodyContact, &g_push, nullptr, nullptr, nullptr, nullptr};
NumberPoint* const kNumber[kSlotCount] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,   nullptr, nullptr,
                                          &g_ground, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &g_slot16, nullptr};
BooleanPoint* const kBoolean[kSlotCount] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                            nullptr, &g_line, nullptr, nullptr, nullptr, nullptr, &g_overFloor, nullptr,
                                            nullptr};
IntegerPoint* const kInteger[kSlotCount] = {nullptr, nullptr, nullptr, nullptr, nullptr,  nullptr,        nullptr, nullptr,
                                            nullptr, nullptr, nullptr, &g_attack, nullptr, nullptr, &g_fighterLate,
                                            nullptr, nullptr, &g_material};

constexpr const char* kSlotNames[kSlotCount] = {"load",         "init",         "handle_event",     "exit",
                                                "update",       "draw",         "collision_alloc",  "collision_free",
                                                "collision_update", "ground_query", "line_query",   "attack_contact",
                                                "body_contact", "push",         "fighter_late",     "over_floor",
                                                "slot16",       "material_at"};

// The point of a slot as its hub base (name, keys and holder through the typed point).
template <typename F>
auto WithPoint(uint32_t slot, F&& f) {
    switch (ResultOf(slot)) {
    case Result::Number: return f(*kNumber[slot]);
    case Result::Boolean: return f(*kBoolean[slot]);
    case Result::Integer: return f(*kInteger[slot]);
    case Result::None: break;
    }
    return f(*kVoid[slot]);
}

struct StageState {
    int64_t frame = 0;
    Counts counts;
};

struct State {
    std::mutex mutex;  // Install and the report; the thunks run on the game fiber
    std::map<uint32_t, StageState> stages;
    std::vector<uint32_t> thunks;  // taken by Install
    std::vector<uint32_t> nullWarned;
    std::vector<std::string> loadStages;  // SetLoadListener (phase 5 step 5)
    LoadListener loadListener;
};

State& Live() {
    static State state;
    return state;
}

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", value);
    return text;
}

std::string Hex8(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

uint32_t ReadCopyWord(const tables::GuestMemory& memory, uint32_t address, bool& ok) {
    uint8_t b[4] = {};
    ok = memory.Read(address, b, 4);
    return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
}

bool WriteCopyWord(tables::GuestMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    return memory.Write(address, b, 4);
}

// Guest scalars for the thunks (0 / 0.0 where the address is not guest RAM).
uint32_t Word(uint32_t address) {
    uint32_t value = 0;
    return address != 0 && detail::ReadWord(address, value) ? value : 0;
}
uint16_t Half(uint32_t address) {
    uint16_t value = 0;
    return address != 0 && detail::ReadHalf(address, value) ? value : 0;
}
double Float(uint32_t address) {
    const uint32_t bits = Word(address);
    float f = 0;
    std::memcpy(&f, &bits, 4);
    return f;
}
void SetFloat(uint32_t address, double value) {
    const float f = static_cast<float>(value);
    uint32_t bits = 0;
    std::memcpy(&bits, &f, 4);
    if (address != 0) detail::WriteWord(address, bits);
}
void SetHalf(uint32_t address, uint32_t value) {
    if (address != 0) detail::WriteHalf(address, static_cast<uint16_t>(value));
}

// 1-4 when `node` is fighter i's HitContMan node (Chara +0x1F0), else 0.
uint32_t PlayerOf(uint32_t node) {
    if (node == 0) return 0;
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t chara = Word(kFighters + 4 * i);
        if (chara != 0 && chara + kCharaNode == node) return i + 1;
    }
    return 0;
}

// The result block of a ground query (9) or line query (10) after the game's function: the fields scripts see.
void RefreshResult(uint32_t slot, Call& call) {
    if (call.result == 0) return;
    if (slot == GroundQuery) call.kind = Half(call.result + 0x1A);
    if (slot == LineQuery) {
        call.hitX = Float(call.result + 0);
        call.hitY = Float(call.result + 4);
        call.hitZ = Float(call.result + 8);
    }
    call.material = Half(call.result + 0x1C);
}

// The context of a call from the registers the game passed (mods/stage_slots.h, the slot table).
Call MakeCall(const Installed& at, const CpuContext& e) {
    Call call;
    call.stage = at.stage;
    call.id = at.id;
    const uint32_t* r = e.gpr;
    switch (at.slot) {
    case Load: call.stageMan = r[3]; call.work = r[4]; break;
    case HandleEvent: call.stageMan = r[3]; call.event = static_cast<int32_t>(r[4]); break;
    case Init:
    case Exit:
    case Update:
    case Draw: call.stageMan = r[3]; break;
    case CollisionAlloc:
    case CollisionFree: call.part = r[3]; call.callback = r[4]; break;
    case CollisionUpdate: call.part = r[3]; break;
    case GroundQuery:
    case LineQuery:
        call.part = r[3];
        call.query = r[4];
        call.result = r[5];
        call.x = Float(call.query + 4);
        call.y = Float(call.query + 8);
        call.z = Float(call.query + 0xC);
        if (at.slot == LineQuery) {
            call.dx = Float(call.query + 0x10);
            call.dy = Float(call.query + 0x14);
            call.dz = Float(call.query + 0x18);
        }
        RefreshResult(at.slot, call);
        break;
    case AttackContact:
    case BodyContact:
        call.node = r[3];
        call.body = r[4];
        call.hitPart = r[5];
        call.attack = r[6];
        call.stageMan = r[7];
        call.previous = r[8];
        call.player = PlayerOf(call.node);
        break;
    case Push:
        call.node = r[3];
        call.body = r[4];
        call.stageMan = r[5];
        call.nodeKind = Word(call.node + 8);
        call.player = PlayerOf(call.node);
        if (call.body != 0) {
            call.x = Float(call.body + kBodyPosition);
            call.y = Float(call.body + kBodyPosition + 4);
            call.z = Float(call.body + kBodyPosition + 8);
        }
        break;
    case FighterLate: call.node = r[3]; call.stageMan = r[4]; call.player = PlayerOf(call.node); break;
    case OverFloor:
        call.stageMan = r[3];
        call.x = Float(r[4]);
        call.y = Float(r[4] + 4);
        call.z = Float(r[4] + 8);
        break;
    case MaterialAt:
        call.part = r[3];
        call.mode = r[4];
        call.x = e.fpr[1].d;
        call.z = e.fpr[2].d;
        break;
    default: break;
    }
    if (call.stageMan == 0) call.stageMan = Word(kStageManPtr);
    return call;
}

// The game's function of the slot with the registers of the call, or the slot's null default (the header's table).
detail::GameResult RunGame(const Installed& at, const CpuContext& entry, Call& call) {
    detail::GameResult game{entry.gpr[3], entry.fpr[1].d};
    if (at.word != 0) {
        game = detail::CallGame(at.word, entry);
        RefreshResult(at.slot, call);
        return game;
    }
    switch (at.slot) {
    case GroundQuery: game = detail::CallGame(kGroundTestRecursive, entry); break;
    case LineQuery: game = detail::CallGame(kLineTestRecursive, entry); break;
    case MaterialAt: game = detail::CallGame(kGetAttributeRecursive, entry); break;
    case AttackContact: game.r3 = entry.gpr[8]; break;  // the caller skips the call: the stored value stays
    case FighterLate: game.r3 = 0; break;
    case Slot16: game.f1 = 0.0; break;
    case OverFloor: {
        // Stage::IsPositionOverFloor 8005FEB4-8005FED0: GetGroundAttribute(GetStageCollision(), x, z) != 0x16.
        CpuContext c = entry;
        c.gpr[3] = detail::CallGame(kGetStageCollision, c).r3;
        c.fpr[1].d = Float(entry.gpr[4]);
        c.fpr[2].d = Float(entry.gpr[4] + 8);
        game.r3 = (detail::CallGame(kGetGroundAttribute, c).r3 & 0xFFFFu) != kNoMaterial ? 1u : 0u;
        break;
    }
    case Load:
    case Init:
    case HandleEvent:
    case Exit:
    case Update:
    case Draw: {
        // No vanilla record has a null word among slots 0-5; the game would branch to 0.
        State& state = Live();
        bool first = false;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            const uint32_t key = at.id * kSlotCount + at.slot;
            if (std::find(state.nullWarned.begin(), state.nullWarned.end(), key) == state.nullWarned.end()) {
                state.nullWarned.push_back(key);
                first = true;
            }
        }
        if (first) {
            std::fprintf(stderr, "[stage-slots] %s of %s (%s): the record's word is 0, vanilla() does nothing\n",
                         PointName(at.slot), at.stage.c_str(), Hex(at.id).c_str());
        }
        break;
    }
    default: break;  // 6-8, 12, 13: the caller skips a null slot
    }
    RefreshResult(at.slot, call);
    return game;
}

std::string CountsText(const StageState& stage, uint32_t from, uint32_t to, bool onlyCalled) {
    std::string text;
    for (uint32_t s = from; s < to; ++s) {
        if (onlyCalled && stage.counts.calls[s] == 0) continue;
        text += (text.empty() ? "" : ", ") + std::string(kSlotNames[s]) + " " + std::to_string(stage.counts.calls[s]) + "/" +
                std::to_string(stage.counts.vanilla[s]);
    }
    return text;
}

void Dispatch(const Installed& at, CpuContext* cpu) {
    const CpuContext entry = *cpu;
    Call call = MakeCall(at, entry);
    call.cpu = cpu;
    State& state = Live();
    StageState* stage = nullptr;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        stage = &state.stages[at.id];
        if (at.slot == Init) stage->frame = 0;
        if (at.slot == Update) ++stage->frame;
        ++stage->counts.calls[at.slot];
        call.frame = stage->frame;
    }
    bool ran = false;
    detail::GameResult game;
    auto base = [&](Call& c) {
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            ++stage->counts.vanilla[at.slot];
        }
        game = RunGame(at, entry, c);
        ran = true;
        return game;
    };
    switch (ResultOf(at.slot)) {
    case Result::None:
        kVoid[at.slot]->Call(at.stage, call, [&](Call& c) { base(c); });
        if (ran) cpu->gpr[3] = game.r3;
        break;
    case Result::Number: {
        const double value = kNumber[at.slot]->Call(at.stage, call, [&](Call& c) { return base(c).f1; });
        const bool same = ran && value == game.f1;
        cpu->fpr[1].d = same ? value : static_cast<double>(static_cast<float>(value));
        if (at.slot == GroundQuery && call.result != 0) {
            if (!ran) {
                // A floor the provider made alone (as StageSpSou 80129410): the hit under the point, normal up, the part.
                SetFloat(call.result + 0, call.x);
                SetFloat(call.result + 8, call.z);
                SetFloat(call.result + 0xC, 0.0);
                SetFloat(call.result + 0x10, 1.0);
                SetFloat(call.result + 0x14, 0.0);
                detail::WriteWord(call.result + 0x20, call.part);
            }
            if (!same) SetFloat(call.result + 4, value);
            SetHalf(call.result + 0x1A, call.kind);
            SetHalf(call.result + 0x1C, call.material);
        }
        break;
    }
    case Result::Boolean: {
        const bool value = kBoolean[at.slot]->Call(at.stage, call, [&](Call& c) { return base(c).r3 != 0; });
        cpu->gpr[3] = value ? 1u : 0u;
        if (at.slot == LineQuery && value && call.result != 0) {
            SetFloat(call.result + 0, call.hitX);
            SetFloat(call.result + 4, call.hitY);
            SetFloat(call.result + 8, call.hitZ);
            SetHalf(call.result + 0x1C, call.material);
        }
        break;
    }
    case Result::Integer: {
        uint32_t value = kInteger[at.slot]->Call(at.stage, call, [&](Call& c) { return base(c).r3; });
        if (at.slot == MaterialAt) value &= 0xFFFFu;
        cpu->gpr[3] = value;
        break;
    }
    }
    if (at.slot == Push && call.body != 0 && (call.pushX != 0 || call.pushY != 0 || call.pushZ != 0)) {
        const uint32_t push = call.body + kBodyPush;
        SetFloat(push + 0, Float(push + 0) + call.pushX);
        SetFloat(push + 4, Float(push + 4) + call.pushY);
        SetFloat(push + 8, Float(push + 8) + call.pushZ);
    }
    if (at.slot == Load) {
        // Phase 5 step 5: the gimmick registration, after the base's Load registered its own types.
        LoadListener listener;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            if (std::find(state.loadStages.begin(), state.loadStages.end(), at.stage) != state.loadStages.end()) {
                listener = state.loadListener;
            }
        }
        if (listener) listener(call);
    }
    if (at.slot == Exit) {
        // The stage's unload: one line with what its thunks of slots 0-5 saw since the boot, one for the slots 6-17
        // that were called.
        std::string text, more;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            text = CountsText(*stage, 0, 6, false);
            more = CountsText(*stage, 6, kSlotCount, true);
        }
        std::fprintf(stderr, "[stage-slots] exit of %s (%s): %s (calls / vanilla)\n", at.stage.c_str(), Hex(at.id).c_str(),
                     text.c_str());
        if (!more.empty()) {
            std::fprintf(stderr, "[stage-slots] exit of %s (%s), slots 6-17: %s (calls / vanilla)\n", at.stage.c_str(),
                         Hex(at.id).c_str(), more.c_str());
        }
        std::fflush(stderr);
    }
}

}  // namespace

Result ResultOf(uint32_t slot) {
    switch (slot) {
    case GroundQuery:
    case Slot16: return Result::Number;
    case LineQuery:
    case OverFloor: return Result::Boolean;
    case AttackContact:
    case FighterLate:
    case MaterialAt: return Result::Integer;
    default: return Result::None;
    }
}

const char* PointName(uint32_t slot) {
    if (slot >= kSlotCount) return nullptr;
    return WithPoint(slot, [](auto& point) { return point.Name(); });
}

SlotPoint& Point(uint32_t slot) {
    if (slot >= kSlotCount || kVoid[slot] == nullptr) {
        throw std::out_of_range("stage slot " + std::to_string(slot) + " has no provider point without a result");
    }
    return *kVoid[slot];
}

NumberPoint& NumberSlot(uint32_t slot) {
    if (slot >= kSlotCount || kNumber[slot] == nullptr) {
        throw std::out_of_range("stage slot " + std::to_string(slot) + " has no provider point with a number result");
    }
    return *kNumber[slot];
}

BooleanPoint& BooleanSlot(uint32_t slot) {
    if (slot >= kSlotCount || kBoolean[slot] == nullptr) {
        throw std::out_of_range("stage slot " + std::to_string(slot) + " has no provider point with a boolean result");
    }
    return *kBoolean[slot];
}

IntegerPoint& IntegerSlot(uint32_t slot) {
    if (slot >= kSlotCount || kInteger[slot] == nullptr) {
        throw std::out_of_range("stage slot " + std::to_string(slot) + " has no provider point with an integer result");
    }
    return *kInteger[slot];
}

std::vector<Planned> Plan(const Resolver& resolve) {
    std::vector<Planned> rows;
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        WithPoint(slot, [&](auto& point) {
            for (const std::string& key : point.Keys()) {
                const OwnerId holder = point.Holder(key);
                Planned row{key, slot, holder.Valid() ? HookHub::Owner(holder).id : std::string("?"),
                            resolve ? resolve(key) : std::nullopt, {}};
                if (!row.id) {
                    row.problem = std::string(PointName(slot)) + ": the key '" + key + "' (" + row.owner +
                                  ") names no stage of the stage registry; the provider never runs";
                }
                rows.push_back(std::move(row));
            }
        });
    }
    // Phase 5 step 5: a stage with gimmicks and no stage.load provider still gets the slot 0 thunk (the listener runs
    // after the game's Load). Its unknown key is reported by the gimmick plan, so no problem here.
    std::vector<std::string> loadStages;
    {
        std::lock_guard<std::mutex> lock(Live().mutex);
        loadStages = Live().loadStages;
    }
    for (const std::string& key : loadStages) {
        if (g_load.Provided(key)) continue;
        const std::optional<uint32_t> id = resolve ? resolve(key) : std::nullopt;
        if (id) rows.push_back({key, Load, kLoadListenerOwner, id, {}});
    }
    return rows;
}

void SetLoadListener(std::vector<std::string> stages, LoadListener listener) {
    std::sort(stages.begin(), stages.end());
    stages.erase(std::unique(stages.begin(), stages.end()), stages.end());
    std::lock_guard<std::mutex> lock(Live().mutex);
    Live().loadStages = std::move(stages);
    Live().loadListener = Live().loadStages.empty() ? LoadListener{} : std::move(listener);
}

InstallResult Install(tables::GuestMemory& memory, uint32_t copy, uint32_t rows, uint32_t stride, const Resolver& resolve) {
    InstallResult result;
    if (stride < kRecordWords * 4) {
        result.problems.push_back("stage slots: the stage.hooks copy has records of " + Hex(stride) + " bytes, not 0x4C");
        return result;
    }
    for (const Planned& planned : Plan(resolve)) {
        if (!planned.id) {
            result.problems.push_back(planned.problem);
            continue;
        }
        uint32_t record = 0;
        for (uint32_t row = 0; row < rows; ++row) {
            bool ok = false;
            const uint32_t word0 = ReadCopyWord(memory, copy + row * stride, ok);
            if (!ok || static_cast<int32_t>(word0) < 0) break;
            if (word0 == *planned.id) {
                record = copy + row * stride;
                break;
            }
        }
        if (record == 0) {
            result.problems.push_back(std::string(PointName(planned.slot)) + ": the stage " + planned.stage + " (" +
                                      Hex(*planned.id) + ") has no record in the stage.hooks copy; the provider never runs");
            continue;
        }
        const uint32_t at = record + 4 + planned.slot * 4;
        bool ok = false;
        const uint32_t word = ReadCopyWord(memory, at, ok);
        if (!ok) {
            result.problems.push_back(std::string(PointName(planned.slot)) + ": cannot read " + Hex8(at));
            continue;
        }
        Installed installed{planned.stage, *planned.id, planned.slot, planned.owner, record, 0, word};
        const std::string name = std::string(PointName(planned.slot)) + " " + planned.stage + " (" + planned.owner +
                                 "; record " + Hex(*planned.id) + " slot " + std::to_string(planned.slot) + ", was " +
                                 Hex8(word) + ")";
        installed.thunk = thunks::Allocate(kOwner, name, [installed](CpuContext* cpu) { Dispatch(installed, cpu); });
        if (installed.thunk == 0) {
            result.problems.push_back(std::string(PointName(planned.slot)) + " " + planned.stage +
                                      ": no thunk is free; the slot keeps the game's function");
            continue;
        }
        if (!WriteCopyWord(memory, at, installed.thunk)) {
            thunks::Release(installed.thunk);
            result.problems.push_back(std::string(PointName(planned.slot)) + ": cannot write " + Hex8(at));
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(Live().mutex);
            Live().thunks.push_back(installed.thunk);
        }
        result.installed.push_back(std::move(installed));
    }
    return result;
}

Counts CountsOf(uint32_t id) {
    State& state = Live();
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto it = state.stages.find(id);
    return it == state.stages.end() ? Counts{} : it->second.counts;
}

void Bind() {
    namespace b = ::mods::scripts::bindings;
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        // Slots 6-8 manage HitStage's own memory (allocator, free, the part's update): C++ only (H8).
        if (slot == CollisionAlloc || slot == CollisionFree || slot == CollisionUpdate) continue;
        std::vector<b::Field> fields = {b::ReadOnly("stage", &Call::stage), b::ReadOnly("id", &Call::id),
                                        b::ReadOnly("stage_man", &Call::stageMan)};
        auto add = [&](std::initializer_list<b::Field> more) { fields.insert(fields.end(), more); };
        switch (slot) {
        case Load: add({b::ReadOnly("work", &Call::work)}); break;
        case HandleEvent: add({b::ReadOnly("event", &Call::event)}); break;
        case Update:
        case Draw: add({b::ReadOnly("frame", &Call::frame)}); break;
        case GroundQuery:
            add({b::ReadOnly("x", &Call::x), b::ReadOnly("y", &Call::y), b::ReadOnly("z", &Call::z),
                 b::Writable("kind", &Call::kind, 0, 0xFFFF), b::Writable("material", &Call::material, 0, 0xFFFF)});
            break;
        case LineQuery:
            add({b::ReadOnly("x", &Call::x), b::ReadOnly("y", &Call::y), b::ReadOnly("z", &Call::z),
                 b::ReadOnly("dx", &Call::dx), b::ReadOnly("dy", &Call::dy), b::ReadOnly("dz", &Call::dz),
                 b::Writable("hit_x", &Call::hitX), b::Writable("hit_y", &Call::hitY), b::Writable("hit_z", &Call::hitZ),
                 b::Writable("material", &Call::material, 0, 0xFFFF)});
            break;
        case AttackContact:
            add({b::ReadOnly("node", &Call::node), b::ReadOnly("body", &Call::body), b::ReadOnly("part", &Call::hitPart),
                 b::ReadOnly("attack", &Call::attack), b::ReadOnly("previous", &Call::previous),
                 b::ReadOnly("player", &Call::player)});
            break;
        case BodyContact:
            add({b::ReadOnly("node", &Call::node), b::ReadOnly("body", &Call::body), b::ReadOnly("player", &Call::player)});
            break;
        case Push:
            add({b::ReadOnly("node", &Call::node), b::ReadOnly("body", &Call::body), b::ReadOnly("kind", &Call::nodeKind),
                 b::ReadOnly("player", &Call::player), b::ReadOnly("x", &Call::x), b::ReadOnly("y", &Call::y),
                 b::ReadOnly("z", &Call::z), b::Writable("push_x", &Call::pushX), b::Writable("push_y", &Call::pushY),
                 b::Writable("push_z", &Call::pushZ)});
            break;
        case FighterLate: add({b::ReadOnly("node", &Call::node), b::ReadOnly("player", &Call::player)}); break;
        case OverFloor: add({b::ReadOnly("x", &Call::x), b::ReadOnly("y", &Call::y), b::ReadOnly("z", &Call::z)}); break;
        case MaterialAt:
            add({b::ReadOnly("x", &Call::x), b::ReadOnly("z", &Call::z), b::ReadOnly("mode", &Call::mode),
                 b::ReadOnly("part", &Call::part)});
            break;
        default: break;
        }
        b::Binding binding = WithPoint(slot, [&](auto& point) { return b::Provider(point, std::move(fields)); });
        // The base's Load allocates the stage work, Init and Exit set it up and free it (H8).
        binding.vanillaRequired = slot == Load || slot == Init || slot == Exit;
        if (slot == MaterialAt) binding.check = b::IntegerRange(0, 0xFFFF, "a material (0 to 0xFFFF)");
        if (slot == FighterLate) {
            // Chara::LateUpdate picks up what the slot returns (PickUpItem 8002EEA8): 0 or a node in guest RAM.
            binding.check = [](const b::Value& value, std::string* why) {
                uint32_t word = 0;
                if (!std::holds_alternative<int64_t>(value)) return true;
                const int64_t v = std::get<int64_t>(value);
                if (v == 0 || (v > 0 && v <= 0xFFFFFFFFll && detail::ReadWord(static_cast<uint32_t>(v), word))) return true;
                if (why) *why = std::to_string(v) + ", which is neither 0 nor an item node in guest RAM";
                return false;
            };
        }
        b::Register(std::move(binding));
    }
}

namespace detail {
void ResetForTests() {
    State& state = Live();
    std::vector<uint32_t> taken;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        taken = std::move(state.thunks);
        state.thunks.clear();
        state.stages.clear();
        state.nullWarned.clear();
        state.loadStages.clear();
        state.loadListener = {};
    }
    for (const uint32_t thunk : taken) thunks::Release(thunk);
}
}  // namespace detail

}  // namespace mods::stage_slots
