// The base-keyed character switches (mods/chara_switches.h; docs/mod-system-phase6.md I11, step 11): the answers, apart
// from the game (the handlers are in chara_switches_sites.cpp), so the unit tests link this file alone.
#include "mods/chara_switches.h"

#include <utility>

namespace mods::chara_switches {

namespace {

Router& TheRouter() {
    static Router router;
    return router;
}

Counters g_counters;

}  // namespace

void SetRouter(Router router) { TheRouter() = std::move(router); }

const Counters& CountersOf() { return g_counters; }

uint32_t SupportClassId(const Fighter& fighter, uint32_t id) {
    if (!fighter.known) return id;
    const uint32_t wanted = fighter.supportClass < kClassCount ? fighter.supportClass : 0;
    if (wanted == VanillaSupportClass(id)) return id;
    return kClassIds[wanted];
}

Masks AddExtendedEntrants(uint32_t mask, const Entrant* entrants, uint32_t count, uint32_t winner, Masks body) {
    Masks out = body;
    for (uint32_t e = 0; e < count && e < 32; ++e) {
        const Fighter& f = entrants[e].fighter;
        if (!f.known || !f.extended || f.base < 0 || f.base > 0x1F) continue;
        if ((mask & (1u << static_cast<uint32_t>(f.base))) == 0) continue;
        const uint32_t bit = 1u << e;
        out.result |= bit;
        if (winner == e) out.won |= bit;
        else out.other |= bit;
        if (f.pirate) out.pirate |= bit;
    }
    return out;
}

namespace detail {
const Router& CurrentRouter() { return TheRouter(); }

Counters& MutableCounters() { return g_counters; }

void ResetForTests() {
    g_counters = {};
    TheRouter() = {};
}
}  // namespace detail

}  // namespace mods::chara_switches
