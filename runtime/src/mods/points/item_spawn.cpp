// Group item, the spawning rows (mods/points/item_spawn.h; docs/mod-system-phase9.md step 15): the points and their
// script bindings. The wraps that fire them and the actions are mods/item_appear_guest.cpp.
#include "mods/points/item_spawn.h"

#include "mods/script_bindings.h"

namespace mods::points::item_spawn {

ListPoint<AppearList, double> appear("item.appear");
FilterPoint<DropLevel, int32_t> drop_level("item.drop_level");
FilterPoint<OddsBlend, double> odds_blend("item.odds_blend");
VetoPoint<Spawning> spawning("item.spawning");
EventPoint<Spawning> spawned("item.spawned");
FilterPoint<Contents, uint32_t> contents("item.contents");
VetoPoint<CanSpawn> can_spawn("item.can_spawn");

bool AnySubscribed() {
    for (const HookPoint* point : std::initializer_list<const HookPoint*>{&appear, &drop_level, &odds_blend, &spawning, &spawned,
                                                                           &contents, &can_spawn}) {
        if (point->HasSubscribers()) return true;
    }
    return false;
}

}  // namespace mods::points::item_spawn

void mods::points::BindItemSpawn() {
    namespace b = ::mods::scripts::bindings;
    using namespace ::mods::points::item_spawn;
    // list:add("<mod>:<item>", weight): the wrap resolves every id to a type (an unknown id is dropped with a line).
    const std::function<std::optional<double>(const b::Value&, std::string*)> adder =
        [](const b::Value& value, std::string* why) -> std::optional<double> {
        double w = 0.0;
        if (const auto* d = std::get_if<double>(&value)) w = *d;
        else if (const auto* i = std::get_if<int64_t>(&value)) w = static_cast<double>(*i);
        else {
            if (why) *why = "an appear entry is a weight (a number above 0, at most 1)";
            return std::nullopt;
        }
        if (!(w > 0.0 && w <= 1.0)) {
            if (why) *why = "an appear weight is above 0 and at most 1";
            return std::nullopt;
        }
        return w;
    };
    b::Register(b::List(appear, {b::ReadOnly("stage", &AppearList::stage), b::ReadOnly("stage_id", &AppearList::stageId),
                                 b::ReadOnly("entry", &AppearList::entry), b::ReadOnly("list", &AppearList::list)},
                        adder));
    b::Register(b::Filter(drop_level, {b::ReadOnly("battle_type", &DropLevel::battleType), b::ReadOnly("setting", &DropLevel::setting),
                                       b::ReadOnly("vanilla", &DropLevel::vanilla), b::Writable("limit", &DropLevel::limit, 0, 16),
                                       b::Writable("interval", &DropLevel::interval)}));
    b::Register(b::Filter(odds_blend, {b::ReadOnly("battle_type", &OddsBlend::battleType), b::Writable("wait", &OddsBlend::wait)}));
    const auto spawnFields = [] {
        return std::vector<b::Field>{b::ReadOnly("type", &Spawning::type), b::ReadOnly("id", &Spawning::id),
                                     b::ReadOnly("x", &Spawning::x), b::ReadOnly("y", &Spawning::y), b::ReadOnly("z", &Spawning::z),
                                     b::ReadOnly("point", &Spawning::point), b::ReadOnly("pair", &Spawning::pair),
                                     b::ReadOnly("object", &Spawning::object)};
    };
    b::Register(b::Veto(spawning, spawnFields()));
    b::Register(b::Event(spawned, spawnFields()));
    b::Register(b::Filter(contents, {b::ReadOnly("container", &Contents::container), b::ReadOnly("id", &Contents::id),
                                     b::ReadOnly("flags", &Contents::flags)}));
    b::Register(b::Veto(can_spawn, {b::ReadOnly("type", &CanSpawn::type), b::ReadOnly("id", &CanSpawn::id),
                                    b::ReadOnly("previous", &CanSpawn::previous), b::ReadOnly("flags", &CanSpawn::flags),
                                    b::ReadOnly("list", &CanSpawn::list)}));
}
