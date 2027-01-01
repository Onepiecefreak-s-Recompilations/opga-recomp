// The RANDOM / VARIOUS draw of stage.random_pool (mods/stage_pool.h): PickStage's bag rule over the game's word and a
// runtime bag of extended ids.
#include "mods/stage_pool.h"

#include <algorithm>

namespace mods::stage_pool {

std::optional<Draw> DrawStage(Bags& bags, uint32_t vanillaSet, const std::vector<uint32_t>& extendedSet,
                              const std::function<uint32_t()>& rand) {
    vanillaSet &= 0xFFFFFu;  // ids 0-0x13
    // AND each bag with the pool (the game: 800719FC-80071A04), keeping the pool's order in the runtime bag.
    bags.vanilla &= vanillaSet;
    std::vector<uint32_t> kept;
    for (const uint32_t id : extendedSet) {
        if (std::find(bags.extended.begin(), bags.extended.end(), id) != bags.extended.end() &&
            std::find(kept.begin(), kept.end(), id) == kept.end()) {
            kept.push_back(id);
        }
    }
    bags.extended = std::move(kept);
    Draw draw;
    // Both empty: refill both (the game: 80071A14).
    if (bags.vanilla == 0 && bags.extended.empty()) {
        bags.vanilla = vanillaSet;
        for (const uint32_t id : extendedSet) {
            if (std::find(bags.extended.begin(), bags.extended.end(), id) == bags.extended.end()) bags.extended.push_back(id);
        }
        draw.refilled = true;
    }
    uint32_t vanillaCount = 0;
    for (uint32_t bit = 0; bit < 0x14; ++bit) vanillaCount += (bags.vanilla >> bit) & 1u;
    draw.count = vanillaCount + static_cast<uint32_t>(bags.extended.size());
    if (draw.count == 0) return std::nullopt;
    draw.index = IndexOf(rand(), draw.count);
    if (draw.index < vanillaCount) {
        uint32_t seen = 0;
        for (uint32_t bit = 0; bit < 0x14; ++bit) {
            if (((bags.vanilla >> bit) & 1u) == 0) continue;
            if (seen++ == draw.index) {
                draw.stage = bit;
                bags.vanilla &= ~(1u << bit);
                break;
            }
        }
    } else {
        const size_t at = draw.index - vanillaCount;
        draw.stage = bags.extended[at];
        bags.extended.erase(bags.extended.begin() + static_cast<std::ptrdiff_t>(at));
    }
    return draw;
}

}  // namespace mods::stage_pool
