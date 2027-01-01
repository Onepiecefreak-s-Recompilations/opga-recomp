// The RANDOM / VARIOUS draw of stage.random_pool (runtime/src/mods/stage_pool.cpp; docs/mod-system-phase5.md H12, step
// 10): without extended stages the draw is PrjRoot::PickStage 80071848's (a reference copy of the game's mode 2 / 3 code
// below, run on the same rand() sequence: the same stages and the same bag word after every draw); no stage repeats until
// both bags are empty; n is taken over the two bags together (vanilla bits first, then the extended ids in pool order);
// a pool without vanilla stages draws only extended ones; an empty pool draws nothing and calls no rand().
#include "mods/stage_pool.h"

#include <cstdio>
#include <set>
#include <vector>

namespace pool = mods::stage_pool;

namespace {

int g_failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

// rand 80226D54: seed = seed * 0x41C64E6D + 0x3039, returns (seed >> 16) & 0x7FFF.
struct Lcg {
    uint32_t seed;
    uint32_t operator()() {
        seed = seed * 0x41C64E6Du + 0x3039u;
        return (seed >> 16) & 0x7FFFu;
    }
};

// PickStage modes 2 / 3 as the game runs them (800719C8-80071B08): bag &= open; empty -> bag = open; count the bits;
// n = ((rand() >> 3) & 0xFFF) % count; the n-th set bit from bit 0, cleared.
uint32_t GameDraw(uint32_t& bag, uint32_t open, Lcg& rand) {
    bag &= open;
    if (bag == 0) bag = open;
    uint32_t count = 0;
    for (uint32_t i = 0; i < 0x14; ++i) count += (bag >> i) & 1u;
    const uint32_t n = ((rand() >> 3) & 0xFFFu) % count;
    uint32_t seen = 0;
    for (uint32_t i = 0; i < 0x14; ++i) {
        if (((bag >> i) & 1u) != 0 && seen++ == n) {
            bag &= ~(1u << i);
            return i;
        }
    }
    return 0;
}

void VanillaIdentity() {
    // The open set of a fresh save (record defaults 0xBE666: eight open stages) and of a full save.
    for (const uint32_t open : {0x000199u, 0xFFFFFu, 0x41001u}) {
        Lcg gameRand{0x1234u}, poolRand{0x1234u};
        uint32_t gameBag = 0x5u;  // a bag left by earlier battles
        pool::Bags bags{0x5u, {}};
        bool same = true;
        for (int i = 0; i < 300; ++i) {
            const uint32_t want = GameDraw(gameBag, open, gameRand);
            const auto got = pool::DrawStage(bags, open, {}, [&] { return poolRand(); });
            same = same && got && got->stage == want && bags.vanilla == gameBag && poolRand.seed == gameRand.seed;
        }
        Check(same, "without extended stages the draw and the bag word are the game's, with one rand() per draw");
    }
}

void NoRepeatUntilEmpty() {
    Lcg rand{7};
    pool::Bags bags;
    const uint32_t vanilla = (1u << 2) | (1u << 5) | (1u << 0x13);
    const std::vector<uint32_t> added = {0x40, 0x41};
    bool eachOnce = true, refillAtStart = true;
    for (int cycle = 0; cycle < 50; ++cycle) {
        std::set<uint32_t> seen;
        for (int i = 0; i < 5; ++i) {
            const auto d = pool::DrawStage(bags, vanilla, added, [&] { return rand(); });
            if (!d) { eachOnce = false; break; }
            if (i == 0) refillAtStart = refillAtStart && d->refilled && d->count == 5;
            else refillAtStart = refillAtStart && !d->refilled && d->count == static_cast<uint32_t>(5 - i);
            seen.insert(d->stage);
        }
        eachOnce = eachOnce && seen == std::set<uint32_t>{2, 5, 0x13, 0x40, 0x41};
    }
    Check(eachOnce, "five stages (three vanilla, two added): each drawn once per five draws");
    Check(refillAtStart, "both bags are refilled together, only when both are empty");
}

void Weight() {
    // n over the two bags: vanilla bits first (id order), then the added ids in pool order.
    const uint32_t vanilla = (1u << 1) | (1u << 4);
    const std::vector<uint32_t> added = {0x42, 0x40};
    const auto drawWith = [&](uint32_t n) {
        pool::Bags bags;
        return pool::DrawStage(bags, vanilla, added, [n] { return n << 3; })->stage;
    };
    Check(drawWith(0) == 1 && drawWith(1) == 4 && drawWith(2) == 0x42 && drawWith(3) == 0x40,
          "n 0-3 give vanilla 1, 4, then the added 0x42, 0x40 in pool order");
    Check(pool::IndexOf(0x7FFFu, 5) == ((0x7FFFu >> 3) & 0xFFFu) % 5, "n = ((rand() >> 3) & 0xFFF) % count");
    // Over many full cycles each stage's share is the same (one each per cycle of four).
    Lcg rand{99};
    pool::Bags bags;
    std::vector<int> hits(0x80, 0);
    for (int i = 0; i < 4000; ++i) ++hits[pool::DrawStage(bags, vanilla, added, [&] { return rand(); })->stage];
    Check(hits[1] == 1000 && hits[4] == 1000 && hits[0x40] == 1000 && hits[0x42] == 1000,
          "4000 draws of four stages: 1000 each (no repeat until empty)");
}

void AddedOnly() {
    Lcg rand{3};
    pool::Bags bags{0xFFFFFu, {}};  // the game's word full from earlier battles: the pool has no vanilla stage
    bool onlyAdded = true;
    uint32_t previous = 0;
    bool alternates = true;
    for (int i = 0; i < 20; ++i) {
        const auto d = pool::DrawStage(bags, 0, {0x40, 0x41}, [&] { return rand(); });
        onlyAdded = onlyAdded && d && (d->stage == 0x40 || d->stage == 0x41);
        if (d && i % 2 == 1) alternates = alternates && d->stage != previous;
        if (d) previous = d->stage;
    }
    Check(onlyAdded, "a pool without vanilla stages draws only the added ones");
    Check(alternates, "two added stages: the second draw of a cycle is the other one");
    Check(bags.vanilla == 0, "the game's word is ANDed with the pool (no vanilla stage left in it)");
    pool::Bags one;
    const auto d = pool::DrawStage(one, 0, {0x40}, [&] { return rand(); });
    Check(d && d->stage == 0x40 && d->count == 1, "a pool of one added stage draws it");
}

void Removal() {
    // A vanilla stage the pool drops mid-cycle is not drawn (the AND before the draw), and an added id it drops leaves
    // the runtime bag.
    Lcg rand{11};
    pool::Bags bags;
    pool::DrawStage(bags, 0x7u, {0x40}, [&] { return 0u; });  // draws stage 0
    bool never = true;
    for (int i = 0; i < 3; ++i) {
        const auto d = pool::DrawStage(bags, 0x3u, {}, [&] { return rand(); });
        never = never && d && d->stage != 2 && d->stage != 0x40;
    }
    Check(never, "stages the pool dropped are not drawn");
}

void Empty() {
    int calls = 0;
    pool::Bags bags{0xFFu, {0x40}};
    const auto d = pool::DrawStage(bags, 0, {}, [&] { ++calls; return 0u; });
    Check(!d && calls == 0, "an empty pool draws nothing and calls no rand()");
}

}  // namespace

int main() {
    VanillaIdentity();
    NoRepeatUntilEmpty();
    Weight();
    AddedOnly();
    Removal();
    Empty();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("stage pool tests passed\n");
    return 0;
}
