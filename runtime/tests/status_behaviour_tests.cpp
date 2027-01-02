// Status behaviour (runtime/include/mods/status_behaviour.h; docs/mod-system-phase9.md step 10) without the game: the
// rules of a plan, the speed product, contact passing (the hit results and attack classes of the game's burning tail),
// the water end, the cleanse list, the rotation angles, the button shuffle and the mirror bits the runtime adds and takes
// out again. Contact, water and the cleanse have no direct entry (no checked stage has water, the cleanse is Chopper's
// command 0x17), so these are their checks (docs/mod-system-phase9.md "Uncertainties").
#include "mods/status_behaviour.h"
#include "mods/status_content.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

class Buffer final : public mods::tables::GuestMemory {
public:
    Buffer(uint32_t base, size_t size) : base_(base), bytes_(size, 0) {}
    bool Read(uint32_t address, uint8_t* out, size_t size) const override {
        if (address < base_ || address - base_ + size > bytes_.size()) return false;
        std::memcpy(out, bytes_.data() + (address - base_), size);
        return true;
    }
    bool Write(uint32_t address, const uint8_t* in, size_t size) override {
        if (address < base_ || address - base_ + size > bytes_.size()) return false;
        std::memcpy(bytes_.data() + (address - base_), in, size);
        return true;
    }
    uint32_t R32(uint32_t a) const {
        uint8_t b[4];
        Read(a, b, 4);
        return static_cast<uint32_t>(b[0]) << 24 | static_cast<uint32_t>(b[1]) << 16 | static_cast<uint32_t>(b[2]) << 8 | b[3];
    }
    void W32(uint32_t a, uint32_t v) {
        const uint8_t b[4] = {static_cast<uint8_t>(v >> 24), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v)};
        Write(a, b, 4);
    }

private:
    uint32_t base_;
    std::vector<uint8_t> bytes_;
};

mods::statuses::Entry Status(uint32_t id, const std::string& name, bool vanilla = false) {
    mods::statuses::Entry e;
    e.kind = mods::registry::Kind::Status;
    e.id = id;
    e.stringId = name;
    e.vanilla = vanilla;
    return e;
}

}  // namespace

int main() {
    using namespace mods::status_behaviour;
    mods::statuses::Plan plan;
    plan.statuses.push_back(Status(1, "vanilla:poison", true));  // unedited: no rule
    mods::statuses::Entry burning = Status(0, "vanilla:burning", true);
    burning.editedBy = {"edit-mod"};
    burning.cleansed = true;
    plan.statuses.push_back(burning);
    mods::statuses::Entry slow = Status(0x22, "status-add:slow");
    slow.speed = 0.5;
    plan.statuses.push_back(slow);
    mods::statuses::Entry spin = Status(0x23, "b:dizzy_spin");
    spin.rotate = true;
    plan.statuses.push_back(spin);
    mods::statuses::Entry spark = Status(0x24, "b:spark");
    spark.contact = true;
    spark.endsOnWords = {"water"};
    spark.cleansed = true;
    plan.statuses.push_back(spark);
    mods::statuses::Entry ai = Status(0x25, "b:spin_ai");
    ai.aiMirror = 4;
    ai.aiMirror22c = 0x2000;
    ai.shuffle = true;
    plan.statuses.push_back(ai);
    mods::statuses::Entry quiet = Status(0x26, "b:quiet");  // no behaviour
    plan.statuses.push_back(quiet);
    mods::statuses::Entry hidden = Status(0x27, "b:hidden");
    hidden.speed = 2.0;
    hidden.visible = false;
    plan.statuses.push_back(hidden);
    mods::statuses::Entry haste;
    haste.kind = mods::registry::Kind::ItemEffect;
    haste.id = 0x10;
    haste.stringId = "effect-add:haste";
    haste.vanilla = false;
    haste.speed = 1.5;
    plan.effects.push_back(haste);
    mods::statuses::Entry shoes = haste;
    shoes.id = 2;
    shoes.vanilla = true;
    shoes.speed = 3.0;  // a vanilla slot's speed is the game's code
    plan.effects.push_back(shoes);

    const Rules rules = FromPlan(plan);
    Check(rules.live, "rules live");
    Check(rules.statuses.size() == 5, "5 status rules (burning edit, slow, spin, spark, spin_ai), got " + std::to_string(rules.statuses.size()));
    Check(rules.Status(1) == nullptr && rules.Status(0x26) == nullptr && rules.Status(0x27) == nullptr, "no rule for an unedited vanilla, a quiet or a hidden status");
    Check(rules.effects.size() == 1 && rules.effects[0].id == 0x10, "one effect rule: effect-add:haste");
    Check(rules.AnySpeed(), "AnySpeed");
    Check(rules.Status(0x25)->Bits228() == (4u | kShuffleBit), "spin_ai +0x228 bits: ai.mirror 4 and the shuffle bit 0x80");
    Check(rules.Status(0x23)->Bits228() == kRotateBit, "dizzy_spin +0x228 bit 4");
    Check(rules.Status(0x24)->water && rules.Status(0x24)->contact, "spark: water and contact");

    // Speed: the product of the active rules.
    const auto none = [](uint32_t) { return false; };
    Check(SpeedFactor(rules, none, none) == 1.0, "no speed while nothing is on");
    Check(SpeedFactor(rules, [](uint32_t id) { return id == 0x22; }, none) == 0.5, "slow alone: 0.5");
    Check(SpeedFactor(rules, [](uint32_t id) { return id == 0x22; }, [](uint32_t id) { return id == 0x10; }) == 0.75, "slow and haste: 0.75");
    Check(SpeedFactor(rules, none, [](uint32_t id) { return id == 2; }) == 1.0, "a vanilla slot's speed is not applied twice");

    // Contact: results 0, 1, 5, 6 with classes 9 / 10 (the burning tail 80054994).
    for (uint32_t result = 0; result < 8; ++result) {
        const bool reaches = result == 0 || result == 1 || result == 5 || result == 6;
        for (uint32_t cls = 0; cls < 0x20; ++cls) {
            const bool want = reaches && (cls == 9 || cls == 10);
            if (ContactPasses(result, cls) != want) Check(false, "contact result " + std::to_string(result) + " class " + std::to_string(cls));
        }
    }

    // Water: HasWater and y <= the height.
    Check(EndsInWater(true, -1.0f, 0.0f) && EndsInWater(true, 0.0f, 0.0f), "y at or below the water ends it");
    Check(!EndsInWater(true, 0.5f, 0.0f), "y above the water keeps it");
    Check(!EndsInWater(false, -100.0f, 0.0f), "a stage without water keeps it");

    // Cleanse: the game's six, then cleansed = true in rule order, no repeats.
    const std::vector<uint32_t> cleanse = CleanseIds(rules);
    const std::vector<uint32_t> wantCleanse = {1, 6, 2, 0xE, 0xF, 0x10, 0, 0x24};
    Check(cleanse == wantCleanse, "cleanse list 1, 6, 2, 0xE, 0xF, 0x10, 0, 0x24");

    // Angles: the game's three floats.
    auto bits = [](float f) {
        uint32_t u;
        std::memcpy(&u, &f, 4);
        return u;
    };
    Check(bits(AngleOf(0)) == 0xBFC90FDBu && bits(AngleOf(1)) == 0x3FC90FDBu && bits(AngleOf(2)) == 0x40490FDBu && bits(AngleOf(3)) == 0xBFC90FDBu,
          "angles -pi/2, +pi/2, pi (0x803F9CF8-0x803F9D00), cycling");

    // Shuffle: swaps, and the fixed order when the first three stay.
    const std::vector<uint32_t> identity = ShuffleButtons(std::vector<uint32_t>(16, 3));
    Check(identity == std::vector<uint32_t>(std::begin(kFixedButtons), std::end(kFixedButtons)), "an unchanged table becomes the fixed order");
    const std::vector<uint32_t> swapped = ShuffleButtons({0, 1});
    Check(swapped == std::vector<uint32_t>({0x20000, 0x40000, 0x8000, 0x10000}), "one swap of [0] and [1]");

    // Mirror bits: added bits come out again, bits the game had stay.
    Buffer memory(0x80000000u, 0x8000);
    const uint32_t fighter = 0x80001000u;
    memory.W32(fighter + kMirror228, 0x4);        // the game's own rotation bit
    memory.W32(fighter + kMirror22C, 0x2000000);
    const Added added = MirrorAfter(memory, fighter, 0x84, 0x2000);
    Check(memory.R32(fighter + kMirror228) == 0x84 && memory.R32(fighter + kMirror22C) == 0x2002000, "bits ORed in");
    Check(added.w228 == 0x80 && added.w22c == 0x2000, "only the bits the game had not set are remembered");
    MirrorBefore(memory, fighter, added);
    Check(memory.R32(fighter + kMirror228) == 0x4 && memory.R32(fighter + kMirror22C) == 0x2000000, "the added bits come out, the game's stay");

    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)\n";
        return 1;
    }
    std::cout << "opga_status_behaviour_tests: ok\n";
    return 0;
}
