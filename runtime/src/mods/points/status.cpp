// Group status (mods/points/status.h; docs/mod-system-phase9.md step 7): the five status hook points, fired by the
// wraps of the status side block (mods/status_side_guest.cpp), the query and the two actions, and their script
// bindings.
#include "mods/points/status.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/points/points.h"
#include "mods/script_bindings.h"
#include "mods/status_content.h"
#include "mods/status_side.h"

#include <cstdio>

namespace mods::points::status {

PhasedFilterPoint<FromHit> fromHit("status.from_hit");
VetoPoint<Applying> applying("status.applying");
EventPoint<Change> applied("status.applied");
EventPoint<Change> ended("status.ended");
ProviderPoint<std::string, Tick, int32_t> tick("status.tick");
FilterPoint<Speed, float> speed("status.speed");
PhasedFilterPoint<Input> input("status.input");
PhasedFilterPoint<Contact> contact("status.contact");
FilterPoint<Environment, bool> environment("status.environment");
ListPoint<Cleanse, uint32_t> cleanse("status.cleanse");

namespace {

constexpr uint32_t kFighterTable = 0x803F7E18;  // Chara::GetByPlayer 80023B6C: *(0x803F7E18 + 4 player)
constexpr uint32_t kFighterCp = 0x1E8;
constexpr uint32_t kCpBytes = 0x138;
constexpr uint32_t kStatusSet = 0x800921F0u;    // CharaStatus::Set(cp, id, s16 frames)
constexpr uint32_t kStatusClear = 0x800921D4u;  // CharaStatus::Clear(cp, id)

namespace bindings = ::mods::scripts::bindings;

void BindScripts() {
    namespace b = bindings;
    b::Register(b::Phased(fromHit, {
        b::ReadOnly("player", &FromHit::player),
        b::Writable("hit_type", &FromHit::hitType, 0, 0xFF),
        b::Writable("status", &FromHit::status, -1, 0xFF),
        b::Writable("frames", &FromHit::frames, -32768, 32767),
        b::Writable("scaled", &FromHit::scaled),
        b::Computed<FromHit>("status_id", b::ValueType::String, [](const FromHit& c) -> b::Value {
            if (c.status < 0) return std::monostate{};
            return StringIdOf(static_cast<uint32_t>(c.status));
        }),
        b::ReadOnly("vanilla_hit_type", &FromHit::vanillaHitType),
    }));
    b::Register(b::Veto(applying, {
        b::ReadOnly("player", &Applying::player),
        b::ReadOnly("status", &Applying::status),
        b::ReadOnly("status_id", &Applying::statusId),
        b::ReadOnly("frames", &Applying::frames),
        b::ReadOnly("cause", &Applying::cause),
    }));
    auto change = [](EventPoint<Change>& point) {
        return b::Event(point, {
            b::ReadOnly("player", &Change::player),
            b::ReadOnly("status", &Change::status),
            b::ReadOnly("status_id", &Change::statusId),
            b::ReadOnly("duration", &Change::duration),
            b::ReadOnly("elapsed", &Change::elapsed),
            b::ReadOnly("cause", &Change::cause),
        });
    };
    b::Register(change(applied));
    b::Register(change(ended));
    b::Binding provider = b::Provider(tick, {
        b::ReadOnly("player", &Tick::player),
        b::ReadOnly("status", &Tick::status),
        b::ReadOnly("status_id", &Tick::statusId),
        b::ReadOnly("duration", &Tick::duration),
        b::ReadOnly("elapsed", &Tick::elapsed),
        b::Writable("can_ko", &Tick::canKo),
    });
    provider.check = b::IntegerRange(-32768, 32767, "an HP amount (-32768 to 32767)");
    b::Register(std::move(provider));
    // Phase 9 step 10.
    b::Register(b::Filter(speed, {
        b::ReadOnly("player", &Speed::player),
        b::ReadOnly("vanilla", &Speed::vanilla),
        b::ReadOnly("factor", &Speed::factor),
    }));
    b::Register(b::Phased(input, {
        b::ReadOnly("player", &Input::player),
        b::Writable("x", &Input::x),
        b::Writable("z", &Input::z),
        b::Writable("buttons", &Input::buttons, 0, 0xFFFFFFFF),
        b::ReadOnly("rotate", &Input::rotate),
        b::ReadOnly("shuffle", &Input::shuffle),
    }));
    b::Register(b::Phased(contact, {
        b::ReadOnly("attacker", &Contact::attacker),
        b::ReadOnly("defender", &Contact::defender),
        b::ReadOnly("status", &Contact::status),
        b::ReadOnly("status_id", &Contact::statusId),
        b::ReadOnly("attack_class", &Contact::attackClass),
        b::ReadOnly("result", &Contact::result),
        b::Writable("pass", &Contact::pass),
    }));
    b::Register(b::Filter(environment, {
        b::ReadOnly("player", &Environment::player),
        b::ReadOnly("status", &Environment::status),
        b::ReadOnly("status_id", &Environment::statusId),
        b::ReadOnly("kind", &Environment::kind),
        b::ReadOnly("y", &Environment::y),
        b::ReadOnly("level", &Environment::level),
        b::ReadOnly("has_water", &Environment::hasWater),
    }));
    b::Register(b::List(cleanse, {
        b::ReadOnly("player", &Cleanse::player),
        b::ReadOnly("counter", &Cleanse::counter),
    }, std::function<std::optional<uint32_t>(const b::Value&, std::string*)>([](const b::Value& value, std::string* why) -> std::optional<uint32_t> {
        if (const auto* text = std::get_if<std::string>(&value)) {
            if (const statuses::Entry* e = statuses::Live().Find(registry::Kind::Status, *text); e != nullptr && !e->readOnly) return e->id;
            if (why) *why = "'" + *text + "' is no status with a slot";
            return std::nullopt;
        }
        if (why) *why = "an entry is a status string id";
        return std::nullopt;
    })));
}

}  // namespace

bool AnySubscribed() {
    return fromHit.HasSubscribers() || applying.HasSubscribers() || applied.HasSubscribers() || ended.HasSubscribers() ||
           tick.HasSubscribers();
}

uint32_t CpOf(uint32_t player) {
    uint32_t fighter = 0, cp = 0;
    if (player >= 2 || !Memory::TryRead32(kFighterTable + 4u * player, fighter) || fighter == 0) return 0;
    if (!Memory::TryRead32(fighter + kFighterCp, cp) || cp == 0 || !Memory::Contains(cp, kCpBytes)) return 0;
    return cp;
}

std::string StringIdOf(uint32_t status) {
    if (const statuses::Entry* e = statuses::Live().Find(registry::Kind::Status, status)) return e->stringId;
    char text[24];
    std::snprintf(text, sizeof(text), "status 0x%X", status);
    return text;
}

std::optional<View> Get(uint32_t player, uint32_t status) {
    const uint32_t cp = CpOf(player);
    if (cp == 0) return std::nullopt;
    const std::optional<status_side::Slot> slot = status_side::Read(cp, status);
    if (!slot) return std::nullopt;
    View view;
    view.id = status;
    view.stringId = StringIdOf(status);
    view.active = slot->active != 0;
    view.duration = slot->duration;
    view.elapsed = slot->elapsed;
    view.order = view.active ? slot->order : 0;
    return view;
}

bool Set(uint32_t player, uint32_t status, int32_t frames, std::string* why) {
    auto fail = [why](const char* text) {
        if (why) *why = text;
        return false;
    };
    const uint32_t cp = CpOf(player);
    if (cp == 0) return fail("no fighter (not in a battle)");
    if (!status_side::Read(cp, status)) return fail("the status has no slot");
    CpuContext* cpu = TryGetCpuContext();
    if (cpu == nullptr) return fail("no guest context");
    OpgaGuest::Call(*cpu, kStatusSet, {cp, status, static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(frames)))});
    const std::optional<status_side::Slot> after = status_side::Read(cp, status);
    if (!after || after->active == 0 || after->elapsed != 0) return fail("refused");
    return true;
}

bool Clear(uint32_t player, uint32_t status, std::string* why) {
    auto fail = [why](const char* text) {
        if (why) *why = text;
        return false;
    };
    const uint32_t cp = CpOf(player);
    if (cp == 0) return fail("no fighter (not in a battle)");
    const std::optional<status_side::Slot> before = status_side::Read(cp, status);
    if (!before) return fail("the status has no slot");
    if (before->active == 0) return fail("not active");
    CpuContext* cpu = TryGetCpuContext();
    if (cpu == nullptr) return fail("no guest context");
    OpgaGuest::Call(*cpu, kStatusClear, {cp, status});
    const std::optional<status_side::Slot> after = status_side::Read(cp, status);
    return after && after->active == 0 ? true : fail("still active");
}

}  // namespace mods::points::status

void mods::points::BindStatus() { status::BindScripts(); }
