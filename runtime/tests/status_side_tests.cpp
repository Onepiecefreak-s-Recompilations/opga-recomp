// The status side block (runtime/include/mods/status_side.h; docs/mod-system-phase9.md L2 and step 4) on a buffer that
// stands for guest RAM: the rules of a plan, the side slots, the one order across both arrays (the base's floor of 1,
// renumbering past 0xF0), blocks, hidden entries, groups, ends_on, the reset and the tick arithmetic (elapsed first,
// the end past the duration, a tick on elapsed % interval, the amount as the base's case 0 computes it, flags 2 / 0).
#include "mods/status_content.h"
#include "mods/status_side.h"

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
    uint16_t R16(uint32_t a) const { uint8_t b[2]; Read(a, b, 2); return static_cast<uint16_t>(b[0] << 8 | b[1]); }
    uint8_t R8(uint32_t a) const { uint8_t b = 0; Read(a, &b, 1); return b; }
    void W16(uint32_t a, uint16_t v) { const uint8_t b[2] = {uint8_t(v >> 8), uint8_t(v)}; Write(a, b, 2); }
    void W8(uint32_t a, uint8_t v) { Write(a, &v, 1); }

private:
    uint32_t base_;
    std::vector<uint8_t> bytes_;
};

constexpr uint32_t kCp = 0x80500000, kBlock = 0x81900000;
using namespace mods::status_side;
namespace statuses = mods::statuses;

statuses::Entry Vanilla(uint32_t id, const std::string& name, bool exclusive = false) {
    statuses::Entry e;
    e.id = id;
    e.stringId = "vanilla:" + name;
    e.vanilla = true;
    if (exclusive) e.group = "0xE-0x10";
    return e;
}

statuses::Entry Added(uint32_t id, const std::string& name, int64_t duration) {
    statuses::Entry e;
    e.id = id;
    e.stringId = "status-add:" + name;
    e.mod = "status-add";
    e.vanilla = false;
    e.duration = duration;
    e.hitType = id;
    return e;
}

// The status-add fixture's plan: soaked 0x20 (1 % every 30, blocks burning), venom 0x21 (2 % every 20, can_ko, scaled),
// slow 0x22, over the vanilla slots 0-7, 9, 0xC-0x12.
statuses::Plan FixturePlan() {
    statuses::Plan plan;
    const char* names[] = {"burning", "poison", "spin", "frozen", "oil", "bind", "strong_poison", "spin_model"};
    for (uint32_t i = 0; i < 8; ++i) plan.statuses.push_back(Vanilla(i, names[i]));
    plan.statuses.push_back(Vanilla(9, "frozen_hold"));
    plan.statuses.push_back(Vanilla(0xC, "script_timer"));
    plan.statuses.push_back(Vanilla(0xD, "shock_mark"));
    plan.statuses.push_back(Vanilla(0xE, "confusion", true));
    plan.statuses.push_back(Vanilla(0xF, "forced_combo", true));
    plan.statuses.push_back(Vanilla(0x10, "status_10", true));
    plan.statuses.push_back(Vanilla(0x11, "overlay"));
    plan.statuses.push_back(Vanilla(0x12, "carried"));
    statuses::Entry dizzy = Vanilla(0x1E, "dizzy");
    dizzy.readOnly = true;
    plan.statuses.push_back(dizzy);
    statuses::Entry soaked = Added(0x20, "soaked", 300);
    soaked.tick.percent = 1.0;
    soaked.tick.interval = 30;
    soaked.blocks = {0};
    statuses::Entry venom = Added(0x21, "venom", 240);
    venom.scaledByStat = true;
    venom.tick.percent = 2.0;
    venom.tick.interval = 20;
    venom.tick.canKo = true;
    plan.statuses.push_back(soaked);
    plan.statuses.push_back(venom);
    plan.statuses.push_back(Added(0x22, "slow", 600));
    return plan;
}

// What the base CharaStatus::Set writes for a vanilla id (800921F0): the 0xE-0x10 clear, the slot, the order loop.
void BaseSet(Buffer& m, uint32_t id, int16_t frames) {
    if (id >= 0xE && id < 0x11) {
        for (uint32_t g = 0xE; g <= 0x10; ++g) m.W16(kCp + kSlots + 8 * g, 0);
    }
    const uint32_t s = kCp + kSlots + 8 * id;
    m.W16(s, 1);
    m.W16(s + 2, static_cast<uint16_t>(frames));
    m.W16(s + 4, 0);
    m.W16(s + 6, 0);
    uint32_t max = 1;
    for (uint32_t i = 0; i < 0x13; ++i) {
        if (m.R16(kCp + kSlots + 8 * i) == 0) m.W8(kCp + kOrderBytes + i, 0);
        max = std::max<uint32_t>(max, m.R8(kCp + kOrderBytes + i));
    }
    m.W8(kCp + kOrderBytes + id, static_cast<uint8_t>(max + 1));
}

void TestRules() {
    const Rules rules = FromPlan(FixturePlan());
    Check(rules.live, "a plan with added statuses is live");
    Check(rules.side.size() == 3 && rules.side[0] == 0x20 && rules.side[2] == 0x22, "side slots in registry order");
    Check(rules.SlotOf(0x21) == 1 && rules.SlotOf(0x1) == -1 && rules.SlotOf(0x1E) == -1, "SlotOf");
    Check(rules.Find(0x1E) == nullptr, "read-only dizzy has no rule");
    Check(rules.hitTypes.size() == 3 && rules.hitTypes.at(0x21) == 0x21, "hit types of the added statuses");
    Check(rules.BlockBytes() == 24, "8 bytes per side slot");
    const Rule* venom = rules.Find(0x21);
    Check(venom && venom->tick && venom->interval == 20 && venom->canKo && venom->scaledByStat, "venom's rule");

    statuses::Plan vanillaOnly = FixturePlan();
    vanillaOnly.statuses.resize(vanillaOnly.statuses.size() - 3);
    Check(!FromPlan(vanillaOnly).live, "vanilla entries alone are not live");
    vanillaOnly.statuses[1].visible = false;
    Check(FromPlan(vanillaOnly).live, "a hidden vanilla entry is live");

    statuses::Plan hiddenAdd = FixturePlan();
    hiddenAdd.statuses.back().visible = false;
    Check(FromPlan(hiddenAdd).hitTypes.count(0x22) == 0, "a hidden added status owns no hit type");
}

void TestOrder() {
    const Rules rules = FromPlan(FixturePlan());
    Buffer m(0x80000000, 0x02000000);
    Block b(m, rules, kCp, kBlock);
    b.SetSide(0x20, 300);
    Check(b.Side(0).active == 1 && b.Side(0).duration == 300 && b.Side(0).elapsed == 0, "side set writes the slot");
    Check(b.Order(0x20) == 2, "the first set on a fresh CHARAPARAM gets 2 (the base's floor of 1)");
    BaseSet(m, 0, 300);
    Check(m.R8(kCp + kOrderBytes + 0) == 2, "the base alone gives burning 2");
    b.AfterVanillaSet(0);
    Check(b.Order(0) == 3, "after a vanilla set over an active side slot the vanilla byte passes it");
    b.SetSide(0x21, 240);
    Check(b.Order(0x21) == 4, "a side set passes the vanilla bytes");
    b.SetSide(0x20, 300);
    Check(b.Order(0x20) == 5, "a re-set counts its own order (the base's loop includes the slot)");
    b.ClearSide(0x21);
    Check(!b.Active(0x21) && b.Side(1).order == 4 && b.Order(0x21) == 0, "Clear keeps the order byte, GetOrder answers 0");
    b.SetSide(0x22, 600);
    Check(b.Side(1).order == 0, "a side set zeroes the order of inactive side slots");
    Check(b.Order(0x22) == 6, "order over the active slots");

    // No side slot active: a vanilla set keeps the base's byte.
    Buffer m2(0x80000000, 0x02000000);
    Block b2(m2, rules, kCp, kBlock);
    BaseSet(m2, 1, 600);
    b2.AfterVanillaSet(1);
    Check(m2.R8(kCp + kOrderBytes + 1) == 2, "no side slot active: the vanilla byte stays the base's");

    // Renumbering past 0xF0.
    Buffer m3(0x80000000, 0x02000000);
    Block b3(m3, rules, kCp, kBlock);
    BaseSet(m3, 4, 900);
    m3.W8(kCp + kOrderBytes + 4, 0xEE);
    b3.SetSide(0x20, 300);
    Check(b3.Order(0x20) == 0xEF, "order 0xEF: no renumbering yet");
    b3.SetSide(0x21, 240);
    Check(b3.Order(0x21) == 0xF0, "order 0xF0: no renumbering yet");
    b3.SetSide(0x22, 600);
    Check(b3.Order(4) == 2 && b3.Order(0x20) == 3 && b3.Order(0x21) == 4 && b3.Order(0x22) == 5,
          "past 0xF0 every active order is renumbered from 2 in sequence");
}

void TestBlocksGroupsEnds() {
    statuses::Plan plan = FixturePlan();
    plan.statuses[plan.statuses.size() - 1].group = "storm";   // slow
    plan.statuses[plan.statuses.size() - 2].group = "storm";   // venom
    plan.statuses[plan.statuses.size() - 3].endsOn = {4};      // soaked ends on oil
    plan.statuses[plan.statuses.size() - 1].group = "0xE-0x10"; // slow joins the vanilla 0xE-0x10 set instead
    statuses::Entry storm = Added(0x23, "storm", 100);
    storm.group = "storm";
    plan.statuses.push_back(storm);
    plan.statuses[2].visible = false;                           // vanilla:spin hidden
    const Rules rules = FromPlan(plan);
    Buffer m(0x80000000, 0x02000000);
    Block b(m, rules, kCp, kBlock);

    Check(b.Refusal(2) && *b.Refusal(2) == "hidden", "a hidden vanilla entry is refused");
    Check(!b.Refusal(0), "burning may go on while soaked is off");
    b.SetSide(0x20, 300);
    Check(b.Refusal(0) && *b.Refusal(0) == "blocked by status-add:soaked", "soaked blocks burning");
    Check(!b.Refusal(1), "soaked does not block poison");
    Check(!b.Refusal(0x13), "an id without a rule is not refused here");

    b.SetSide(0x21, 240);
    Check(b.ClearGroup(0x23) == std::vector<uint32_t>{0x21}, "storm clears venom (same group)");
    Check(!b.Active(0x21), "venom cleared");

    BaseSet(m, 0xE, 600);
    Check(b.ClearGroup(0x22) == std::vector<uint32_t>{0xE}, "slow in the 0xE-0x10 group clears vanilla 0xE");
    Check(!b.VanillaActive(0xE), "vanilla 0xE cleared (the active halfword)");
    b.SetSide(0x22, 600);
    Check(b.ClearGroup(0xF) == std::vector<uint32_t>{0x22}, "vanilla 0xF clears slow");

    BaseSet(m, 4, 900);
    Check(b.EndsOn(4) == std::vector<uint32_t>{0x20}, "oil ends soaked");
    Check(!b.Active(0x20), "soaked ended");
    Check(b.EndsOn(4).empty(), "nothing left to end");

    b.SetSide(0x20, 300);
    b.SetSide(0x23, 100);
    const std::vector<uint32_t> reset = b.Reset();
    Check(reset == (std::vector<uint32_t>{0x20, 0x23}), "Reset names the active side slots");
    Check(!b.AnySideActive() && b.Side(0).order == 0 && b.Side(0).duration == 0, "Reset zeroes the block");
}

void TestTick() {
    Check(TickDelta(0.5, 2600) == -13, "0.5 % of 2600 is 13");
    Check(TickDelta(0.5, 1000) == -5, "0.5 % of 1000 is 5");
    Check(TickDelta(1.0, 2600) == -26, "1 % of 2600 is 26");
    Check(TickDelta(2.0, 2600) == -52, "2 % of 2600 is 52");
    Check(TickDelta(1.0, 99) == 0, "1 % of 99 truncates to 0");
    Check(TickDelta(-5.0, 2600) == 130, "a negative percent heals");
    Check(ScaledFrames(240, 1.0f) == 240, "240 x 1.0");
    Check(ScaledFrames(300, 0.75f) == 225, "300 x 0.75");
    Check(ScaledFrames(600, 0.15f) == 90, "600 x 0.15 truncates to 90");
    Check(ScaledFrames(600, 10.0f / 3.0f) == 2000, "600 x 3.33 truncates to 2000");

    const Rules rules = FromPlan(FixturePlan());
    Buffer m(0x80000000, 0x02000000);
    m.W16(kCp + kMaxHp, 2600);
    Block b(m, rules, kCp, kBlock);
    b.SetSide(0x20, 300);   // soaked: 1 % every 30, 300 frames
    b.SetSide(0x21, 240);   // venom: 2 % every 20, can_ko, 240 frames
    int soakedTicks = 0, venomTicks = 0, soakedEnd = 0, venomEnd = 0;
    bool amounts = true;
    for (int frame = 1; frame <= 320; ++frame) {
        const Block::TickResult r = b.Tick();
        for (const Block::Damage& d : r.damage) {
            if (d.id == 0x20) {
                ++soakedTicks;
                amounts = amounts && d.delta == -26 && d.flags == 2 && frame % 30 == 0;
            } else if (d.id == 0x21) {
                ++venomTicks;
                amounts = amounts && d.delta == -52 && d.flags == 0 && frame % 20 == 0;
            }
        }
        for (const uint32_t id : r.ended) (id == 0x20 ? soakedEnd : venomEnd) = frame;
    }
    Check(soakedTicks == 10, "soaked ticks 10 times (elapsed 30 ... 300)");
    Check(venomTicks == 12, "venom ticks 12 times (elapsed 20 ... 240)");
    Check(amounts, "tick amounts, flags and frames");
    Check(soakedEnd == 301, "soaked ends on the pass where elapsed passes 300");
    Check(venomEnd == 241, "venom ends on the pass where elapsed passes 240");
    Check(b.Side(0).elapsed == 301 && b.Side(0).active == 0, "the end keeps the elapsed count");

    // Duration 0: no end; a status without tick deals nothing.
    Buffer m2(0x80000000, 0x02000000);
    m2.W16(kCp + kMaxHp, 2600);
    Block b2(m2, rules, kCp, kBlock);
    b2.SetSide(0x22, 0);
    bool quiet = true;
    for (int frame = 0; frame < 1000; ++frame) {
        const Block::TickResult r = b2.Tick();
        quiet = quiet && r.damage.empty() && r.ended.empty();
    }
    Check(quiet && b2.Active(0x22), "duration 0 lasts, no tick without percent");

    // No block: every side slot reads inactive, Tick does nothing.
    Block none(m2, rules, kCp, 0);
    Check(!none.Active(0x20) && none.Tick().damage.empty(), "no block: inactive");
}

}  // namespace

int main() {
    TestRules();
    TestOrder();
    TestBlocksGroupsEnds();
    TestTick();
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "status side tests passed\n";
    return 0;
}
