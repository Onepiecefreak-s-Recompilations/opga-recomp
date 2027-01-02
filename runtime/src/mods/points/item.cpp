// Group item (mods/points/item.h; docs/mod-system-phase9.md step 12): the points and their script bindings. The wraps
// that fire them are mods/item_behaviour_guest.cpp.
#include "mods/points/item.h"

#include "mods/script_bindings.h"

namespace mods::points::item {

ProviderPoint<std::string, Callback, uint32_t> callback_init("item.callback.init");
ProviderPoint<std::string, Callback, uint32_t> callback_exit("item.callback.exit");
ProviderPoint<std::string, Callback, uint32_t> callback_update("item.callback.update");
ProviderPoint<std::string, Callback, uint32_t> callback_draw("item.callback.draw");
ProviderPoint<std::string, Event> event("item.event");
ProviderPoint<std::string, Touch> touch("item.touch");
ProviderPoint<std::string, Use, bool> use("item.use");
VetoPoint<Pickup> pickup("item.pickup");
EventPoint<Pickup> picked_up("item.picked_up");
PhasedFilterPoint<Release, uint32_t> release("item.release");
PhasedFilterPoint<Damage, int32_t> damage("item.damage");
PhasedFilterPoint<Break> breaking("item.break");
FilterPoint<Ai, uint32_t> ai("item.ai");

ProviderPoint<std::string, Callback, uint32_t>& CallbackPoint(uint32_t callback) {
    switch (callback) {
    case 1: return callback_exit;
    case 2: return callback_update;
    case 3: return callback_draw;
    default: return callback_init;
    }
}

bool AnySubscribed() {
    for (const HookPoint* point : std::initializer_list<const HookPoint*>{
             &callback_init, &callback_exit, &callback_update, &callback_draw, &event, &touch, &use, &pickup, &picked_up,
             &release, &damage, &breaking, &ai}) {
        if (point->HasSubscribers()) return true;
    }
    return false;
}

}  // namespace mods::points::item

void mods::points::BindItem() {
    namespace b = ::mods::scripts::bindings;
    using namespace ::mods::points::item;
    const auto callbackFields = [] {
        return std::vector<b::Field>{b::ReadOnly("object", &Callback::object), b::ReadOnly("type", &Callback::type),
                                     b::ReadOnly("id", &Callback::id), b::ReadOnly("arg", &Callback::arg)};
    };
    for (uint32_t c = 0; c < 4; ++c) b::Register(b::Provider(CallbackPoint(c), callbackFields()));
    b::Register(b::Provider(event, {b::ReadOnly("object", &Event::object), b::ReadOnly("type", &Event::type),
                                    b::ReadOnly("id", &Event::id), b::ReadOnly("event", &Event::event),
                                    b::ReadOnly("a", &Event::a), b::ReadOnly("b", &Event::b)}));
    b::Register(b::Provider(touch, {b::ReadOnly("player", &Touch::player), b::ReadOnly("object", &Touch::object),
                                    b::ReadOnly("type", &Touch::type), b::ReadOnly("id", &Touch::id),
                                    b::Writable("gauge", &Touch::gauge, -30000, 30000),
                                    b::Writable("coins", &Touch::coins, -999, 999)}));
    b::Register(b::Provider(use, {b::ReadOnly("player", &Use::player), b::ReadOnly("object", &Use::object),
                                  b::ReadOnly("type", &Use::type), b::ReadOnly("id", &Use::id),
                                  b::ReadOnly("phase", &Use::phase)}));
    const auto pickupFields = [] {
        return std::vector<b::Field>{b::ReadOnly("player", &Pickup::player), b::ReadOnly("object", &Pickup::object),
                                     b::ReadOnly("type", &Pickup::type), b::ReadOnly("id", &Pickup::id)};
    };
    b::Register(b::Veto(pickup, pickupFields()));
    b::Register(b::Event(picked_up, pickupFields()));
    b::Register(b::Phased(release, {b::ReadOnly("player", &Release::player), b::ReadOnly("object", &Release::object),
                                    b::ReadOnly("type", &Release::type), b::ReadOnly("id", &Release::id),
                                    b::Writable("mode", &Release::mode, 0, 6), b::Writable("speed", &Release::speed)}));
    b::Register(b::Phased(damage, {b::ReadOnly("player", &Damage::player), b::ReadOnly("attack_type", &Damage::attackType),
                                   b::ReadOnly("owner", &Damage::owner), b::ReadOnly("type", &Damage::type),
                                   b::ReadOnly("id", &Damage::id), b::Writable("coins_max", &Damage::coinsMax, -1, 99)}));
    b::Register(b::Phased(breaking, {b::ReadOnly("object", &Break::object), b::ReadOnly("type", &Break::type),
                                     b::ReadOnly("id", &Break::id), b::ReadOnly("mode", &Break::mode),
                                     b::ReadOnly("kind", &Break::kind), b::ReadOnly("sub", &Break::sub),
                                     b::Writable("no_contents", &Break::noContents),
                                     b::Writable("contents", &Break::contents, -1, 0xF)}));
    b::Register(b::Filter(ai, {b::ReadOnly("object", &Ai::object), b::ReadOnly("type", &Ai::type), b::ReadOnly("id", &Ai::id),
                               b::Writable("flags", &Ai::flags)}));
}
