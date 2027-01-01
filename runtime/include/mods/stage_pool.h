#pragma once

// The RANDOM / VARIOUS draw of stage.random_pool (docs/mod-system-phase5.md H12, step 10), as a pure function so the
// host tests check it without the game.
//
// The game's rule (PrjRoot::PickStage 80071848, modes 2 and 3; Ghidra opga, read-only, 2027-01-01, RQ11): the bag is
// one word at root +0x1990 (RANDOM) / +0x1998 (VARIOUS) with bit 1 << id per stage 0-0x13. Each draw builds the open
// set (PrjRecord::GetStageState 800758FC state 0 or 1), ANDs the bag with it and stores it (800719FC-80071A04 /
// 80071B44-80071B4C); an empty bag is refilled with the open set (80071A14 / 80071B5C); n = ((rand() >> 3) & 0xFFF) %
// count (rand 80226D54 at 80071A80 / 80071BC8, the game's one LCG, seed 0x803F8488); the n-th set bit from bit 0 is
// the stage, cleared from the bag (80071B08 / 80071C50). Nothing keeps the last stage from coming again right after a
// refill.
//
// The runtime draw is that rule over two bags: the game's word for the vanilla stages the pool holds and a runtime bag
// (the extended ids, in the pool's order) next to it. Both are ANDed with the pool, both are refilled when both are
// empty, n is taken over the count of the two, the vanilla bits come first (in id order), then the extended ids in the
// pool's order. With no extended id and the pool equal to the open set this is the game's draw bit for bit, with the
// same one rand() call.

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace mods::stage_pool {

struct Bags {
    uint32_t vanilla = 0;             // the game's word (bit 1 << id, ids 0-0x13)
    std::vector<uint32_t> extended;   // the runtime bag: extended ids not drawn since the last refill
};

struct Draw {
    uint32_t stage = 0;
    uint32_t count = 0;     // stages in the bags when n was taken
    uint32_t index = 0;     // n
    bool refilled = false;
};

// One draw. `vanillaSet`: bit 1 << id of the pool's vanilla stages (ids 0-0x13); `extendedSet`: the pool's extended
// ids in its order. `rand` is called once, only when the pool is not empty. nullopt: the pool is empty (the game would
// divide by zero; the caller runs the game's own draw).
std::optional<Draw> DrawStage(Bags& bags, uint32_t vanillaSet, const std::vector<uint32_t>& extendedSet,
                              const std::function<uint32_t()>& rand);

// n from a rand() result as PickStage computes it (80071A84: rlwinm r3,r3,29,20,31, then divw / mullw / subf).
inline uint32_t IndexOf(uint32_t randResult, uint32_t count) { return count == 0 ? 0 : ((randResult >> 3) & 0xFFFu) % count; }

}  // namespace mods::stage_pool
