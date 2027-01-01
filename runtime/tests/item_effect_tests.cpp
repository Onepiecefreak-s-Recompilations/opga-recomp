// The item-effect side block (runtime/src/mods/item_effects.cpp; docs/mod-system-phase9.md L3, step 5) on plain guest
// memory: the definitions from the item_effect plan (duration, the 900-frame default, duration 0 = no timer, acts_as,
// mirror, group), the side blocks' lifetime (Create makes one in mod RAM, Reset zeroes it, a player's new CHARAPARAM
// frees the old block, nothing without an extended effect), set / clear / value / timer, the countdown by the game's
// rule, the group "item" both ways (the game's group clear of both words), acts_as answers and the clear of acting slots,
// the mirror bits added after CharaStateFx::Update and taken out before the next call (the game's own bits kept), the
// acts_as counters and caller names, the force text.
#include "gx_guest_write.h"
#include "memory.h"
#include "mods/item_effects.h"
#include "mods/mod_ram.h"
#include "mods/status_content.h"
#include "system_bridge.h"

#include <cstdio>
#include <exception>
#include <cstdlib>
#include <string>

// The links memory.cpp needs (as registry_tests.cpp).
void SystemBridge::DumpCpuState(const CpuContext*) {}
void ShowRuntimeFatalPopup(std::string_view, std::string_view) noexcept { std::abort(); }
extern "C" void GX_HLE_FIFO_WriteFloat(float) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write32(uint32_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write16(uint16_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write8(uint8_t) { std::abort(); }

namespace fx = mods::item_effects;
namespace statuses = mods::statuses;

namespace {

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

constexpr uint32_t kCp = 0x80400000u, kCp2 = 0x80401000u, kFighter = 0x80410000u;

uint32_t VanillaActive(uint32_t cp, uint32_t slot) { return Memory::Read32(cp + 0x1C + 8 * slot); }
int16_t VanillaFrames(uint32_t cp, uint32_t slot) { return static_cast<int16_t>(Memory::Read16(cp + 0x20 + 8 * slot)); }
void SetVanilla(uint32_t cp, uint32_t slot, uint32_t active, int16_t frames) {
    Memory::Write32(cp + 0x1C + 8 * slot, active);
    Memory::Write16(cp + 0x20 + 8 * slot, static_cast<uint16_t>(frames));
}

statuses::Entry Effect(uint32_t id, const std::string& stringId, std::optional<int64_t> duration, std::vector<uint32_t> actsAs,
                       uint32_t mirror, const std::string& group, bool vanilla = false) {
    statuses::Entry e;
    e.kind = mods::registry::Kind::ItemEffect;
    e.id = id;
    e.stringId = stringId;
    e.vanilla = vanilla;
    e.duration = duration;
    e.timed = !(duration && *duration == 0);
    e.actsAs = std::move(actsAs);
    e.mirror = mirror;
    e.group = group;
    return e;
}

// The effect-add fixture's three effects, one untimed and a vanilla entry.
statuses::Plan FixturePlan() {
    statuses::Plan plan;
    plan.effects.push_back(Effect(2, "vanilla:shoes", std::nullopt, {}, 4, "item", true));
    plan.effects.push_back(Effect(0x10, "effect-add:haste", 600, {2}, 4, ""));
    plan.effects.push_back(Effect(0x11, "effect-add:edge", 600, {0}, 1, "item"));
    plan.effects.push_back(Effect(0x12, "effect-add:wall", std::nullopt, {1}, 2, ""));
    plan.effects.push_back(Effect(0x13, "test:aura", 0, {3, 9}, 0x80000, ""));
    return plan;
}

void Definitions() {
    const std::vector<fx::Definition> defs = fx::FromPlan(FixturePlan());
    Check(defs.size() == 4, "FromPlan: the four extended entries, not the vanilla one");
    if (defs.size() != 4) return;
    Check(defs[0].id == 0x10 && defs[0].timed && defs[0].frames == 600 && defs[0].actsAs == 4u && defs[0].mirror == 4 && !defs[0].group,
          "haste: 600 frames, acts as slot 2, mirror 4");
    Check(defs[1].group && defs[1].actsAs == 1u, "edge: group item, acts as slot 0");
    Check(defs[2].timed && defs[2].frames == 900 && !defs[2].duration, "wall: no duration -> 900 frames (the game's default)");
    Check(!defs[3].timed && defs[3].actsAs == ((1u << 3) | (1u << 9)), "aura: duration 0 -> no timer; acts as 3 and 9");
}

void Lifetime() {
    fx::ForgetAll();
    fx::Configure({});
    fx::OnParamReset(kCp, 0, true);
    Check(!fx::Active() && fx::BlockOf(kCp) == 0, "no extended effect: no side block");
    fx::Configure(fx::FromPlan(FixturePlan()));
    Check(fx::Active() && fx::Find(0x10) != nullptr && fx::Find(0x14) == nullptr && fx::Find(2) == nullptr && fx::Find(0x40) == nullptr,
          "Find: only the configured extended ids");
    fx::OnParamReset(kCp, 0, true);
    const uint32_t block = fx::BlockOf(kCp);
    Check(block != 0 && mods::modram::Contains(block), "Create: a side block in mod RAM");
    fx::SetDefault(kCp, 0x10);
    fx::OnParamReset(kCp, 0, false);
    Check(fx::BlockOf(kCp) == block && fx::Value(kCp, 0x10) == 0 && fx::Timer(kCp, 0x10) == 0, "Reset: the same block, zeroed");
    fx::OnParamReset(kCp2, 0, true);
    Check(fx::BlockOf(kCp) == 0 && fx::BlockOf(kCp2) != 0, "a new CHARAPARAM of the player frees the old block");
    fx::OnParamReset(kCp, 1, true);
    Check(fx::BlockOf(kCp) != 0 && fx::BlockOf(kCp2) != 0, "another player's CHARAPARAM keeps its own");
}

void SetAndCount() {
    fx::ForgetAll();
    fx::Configure(fx::FromPlan(FixturePlan()));
    fx::OnParamReset(kCp, 0, true);
    fx::SetDefault(kCp, 0x10);
    Check(fx::Value(kCp, 0x10) == 1 && fx::Timer(kCp, 0x10) == 600, "SetDefault: active 1, the entry's 600 frames");
    fx::SetDefault(kCp, 0x12);
    Check(fx::Timer(kCp, 0x12) == 900, "SetDefault without duration: 900 frames");
    fx::SetFor(kCp, 0x12, 120);
    Check(fx::Timer(kCp, 0x12) == 120, "SetFor: the call's frames");
    fx::SetFor(kCp, 0x13, 120);
    Check(fx::Value(kCp, 0x13) == 1 && fx::Timer(kCp, 0x13) == 0, "SetFor of an untimed effect: frames 0 (as slots 4-8)");
    for (uint32_t i = 0; i < 599; ++i) fx::Countdown(kCp);
    Check(fx::Value(kCp, 0x10) == 1 && fx::Timer(kCp, 0x10) == 1, "599 countdowns: one frame left");
    fx::Countdown(kCp);
    Check(fx::Value(kCp, 0x10) == 0 && fx::Timer(kCp, 0x10) == 0, "the 600th countdown ends it");
    Check(fx::Value(kCp, 0x13) == 1, "frames 0 never runs out");
    fx::Clear(kCp, 0x13);
    Check(fx::Value(kCp, 0x13) == 0, "Clear");
    for (uint32_t s = 0; s < 10; ++s) Check(VanillaActive(kCp, s) == 0, "the vanilla slots are untouched by extended sets");
}

void Group() {
    fx::ForgetAll();
    fx::Configure(fx::FromPlan(FixturePlan()));
    fx::OnParamReset(kCp, 0, true);
    for (uint32_t s = 0; s < 10; ++s) SetVanilla(kCp, s, 1, 50);
    fx::SetDefault(kCp, 0x10);  // haste: no group
    fx::SetDefault(kCp, 0x11);  // edge: group item
    bool cleared = true;
    for (const uint32_t s : {0u, 1u, 2u, 3u, 9u}) cleared = cleared && VanillaActive(kCp, s) == 0 && VanillaFrames(kCp, s) == 0;
    Check(cleared, "an extended group set clears slots 0-3 and 9 (both words)");
    Check(VanillaActive(kCp, 4) == 1 && VanillaFrames(kCp, 8) == 50, "slots 4-8 stay");
    Check(fx::Value(kCp, 0x11) == 1 && fx::Value(kCp, 0x10) == 1, "edge on, haste (no group) kept");
    fx::AfterVanillaSet(kCp, 4);
    Check(fx::Value(kCp, 0x11) == 1, "a vanilla set of slot 4 leaves the group");
    fx::AfterVanillaSet(kCp, 1);
    Check(fx::Value(kCp, 0x11) == 0 && fx::Value(kCp, 0x10) == 1, "a vanilla group set (slot 1) clears edge, not haste");
    fx::SetDefault(kCp, 0x11);
    fx::AfterVanillaSet(kCp, 9);
    Check(fx::Value(kCp, 0x11) == 0, "slot 9 is of the group");
}

void ActsAs() {
    fx::ForgetAll();
    fx::Configure(fx::FromPlan(FixturePlan()));
    fx::OnParamReset(kCp, 0, true);
    Check(fx::ActingFor(kCp, 2) == 0, "nothing acts while haste is off");
    fx::SetDefault(kCp, 0x10);
    Check(fx::ActingFor(kCp, 2) == 0x10 && fx::ActingFor(kCp, 1) == 0 && fx::ActingFor(kCp, 10) == 0, "haste acts as slot 2 only");
    fx::Record(kCp, 0x10, 2, 0x8002FFA4u);
    fx::Record(kCp, 0x10, 2, 0x8002FFA4u);
    fx::Record(kCp, 0x10, 2, 0x8002F5C4u);
    const auto acts = fx::ActsOf(kCp, 0x10);
    Check(acts.size() == 2 && acts.at({2u, 0x8002FFA4u}) == 2, "the answers per slot and caller");
    Check(fx::CallerName(0x8002FFA4u) == "GetMoveSpeedRate" && fx::CallerName(0x8002F5C4u) == "JumpMain" &&
              fx::CallerName(0x80031648u) == "DashMain" && fx::CallerName(0x80000004u) == "0x80000004",
          "caller names by return address");
    fx::SetDefault(kCp, 0x10);
    Check(fx::ActsOf(kCp, 0x10).empty(), "a set starts the counts again");
    fx::AfterVanillaClear(kCp, 1);
    Check(fx::Value(kCp, 0x10) == 1, "ClearStatus of another slot leaves haste");
    fx::AfterVanillaClear(kCp, 2);
    Check(fx::Value(kCp, 0x10) == 0, "ClearStatus(2) ends haste, which acts as 2");
    fx::SetFor(kCp, 0x13, 0);
    Check(fx::ActingFor(kCp, 3) == 0x13 && fx::ActingFor(kCp, 9) == 0x13, "aura acts as 3 and 9");
    Check(fx::SlotsText(kCp) == "0x13 test:aura left 0", "the force text of the side slots");
}

void Mirror() {
    fx::ForgetAll();
    fx::Configure(fx::FromPlan(FixturePlan()));
    fx::OnParamReset(kCp, 0, true);
    Memory::Write32(kFighter + 0x1E8, kCp);
    Memory::Write32(kFighter + 0x230, 0x100);  // the game's jewel bit
    fx::MirrorBefore(kFighter);
    fx::MirrorAfter(kFighter);
    Check(Memory::Read32(kFighter + 0x230) == 0x100, "no active slot: the word as the game left it");
    fx::SetDefault(kCp, 0x10);
    fx::SetDefault(kCp, 0x11);
    fx::MirrorBefore(kFighter);
    fx::MirrorAfter(kFighter);
    Check(Memory::Read32(kFighter + 0x230) == 0x105, "haste 4 and edge 1 ORed in");
    fx::MirrorBefore(kFighter);
    Check(Memory::Read32(kFighter + 0x230) == 0x100, "taken out before the game's next call");
    Memory::Write32(kFighter + 0x230, 0x104);  // the game set bit 4 itself (the shoes)
    fx::MirrorAfter(kFighter);
    fx::MirrorBefore(kFighter);
    Check(Memory::Read32(kFighter + 0x230) == 0x104, "a bit the game set is not taken out");
    fx::MirrorAfter(kFighter);
    fx::Clear(kCp, 0x10);
    fx::Clear(kCp, 0x11);
    fx::MirrorBefore(kFighter);
    fx::MirrorAfter(kFighter);
    Check(Memory::Read32(kFighter + 0x230) == 0x104, "the slots ended: only the game's bits");
}

}  // namespace

int main() {
    try {
        Memory::Init(Memory::Config::GameCubeDefaults());
        mods::modram::ResetForTests();
        Definitions();
        Lifetime();
        SetAndCount();
        Group();
        ActsAs();
        Mirror();
        fx::ForgetAll();
        Memory::Reset();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: threw %s\n", error.what());
        return 1;
    }
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("item effect tests passed\n");
    return 0;
}
