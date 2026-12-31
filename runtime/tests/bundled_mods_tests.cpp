// The bundled-mod frame (runtime/src/mods/bundled/registry.cpp, docs/mod-system-phase0.md step 8) on the Hook Hub and
// the site layer: two test mods declared with OPGA_BUNDLED_MOD, turned on and off as [mods] disabled / --disable-mod
// do; a hub site that only a turned-off mod used runs the game's code.
#include "mods/bundled.h"
#include "mods_test_support.h"

#include <string>
#include <vector>

using mods::OwnerId;
namespace HookHub = mods::HookHub;
using test::Check;
using test::g_log;

namespace {

struct Ctx {
    std::vector<std::string> seen;
};

mods::EventPoint<Ctx> g_onSiteA("test.on_site_a");     // built on hub site A
mods::FilterPoint<Ctx, std::string> g_name("test.name");

void AdapterA(CpuContext* cpu) {
    Ctx ctx;
    g_onSiteA.Fire(ctx);
    for (const auto& line : ctx.seen) g_log.push_back(line);
    mods::Sites::Base(test::kSiteA)(cpu);
}

// test-beta is declared first, test-alpha second: the load order is the id order all the same.
void SubscribeBeta(OwnerId owner) {
    g_name.Subscribe(owner, [](Ctx&, std::string value) { return value + "+beta"; });
}
void SubscribeAlpha(OwnerId owner) {
    g_onSiteA.Subscribe(owner, [](Ctx& ctx) { ctx.seen.push_back("alpha on A"); });
    g_name.Subscribe(owner, [](Ctx&, std::string value) { return value + "+alpha"; });
}

bool g_live = false;
bool LiveValue() { return g_live; }
void SetLive(bool value) { g_live = value; }

// test-beta has options for the Mods page (OPGA_BUNDLED_MOD_WITH_OPTIONS, phase 1 D7); test-alpha has none.
const mods::BundledModOption kBetaOptions[] = {
    {"start_option", "Read at the start", mods::BundledOptionType::Bool, true, "tooltip"},
    {"live_option", "Takes effect at once", mods::BundledOptionType::Bool, false, nullptr, &LiveValue, &SetLive},
};

}  // namespace

OPGA_BUNDLED_MOD_WITH_OPTIONS("test-beta", "Test beta", SubscribeBeta, kBetaOptions);
OPGA_BUNDLED_MOD("test-alpha", "Test alpha", SubscribeAlpha);

namespace {

void Reset() {
    test::Reset();
    mods::detail::ResetBundledModsForTesting();
    HookHub::BindSite(test::kSiteA, &AdapterA, "AdapterA", {&g_onSiteA});
}

void Boot(const std::vector<std::string>& disabled) {
    mods::bundled::Subscribe(disabled);
    HookHub::Freeze();
    mods::Sites::Freeze();
}

void Registry() {
    const auto all = mods::bundled::All();
    Check(all.size() == 2 && std::string(all[0]->id) == "test-alpha" && std::string(all[1]->id) == "test-beta",
          "All: the OPGA_BUNDLED_MOD lines in id order");
    Check(mods::bundled::Find("test-beta") == all[1] && mods::bundled::Find("nothing") == nullptr, "Find by id");
    Check(all[0]->options == nullptr && all[0]->optionCount == 0, "OPGA_BUNDLED_MOD: no options");
    const mods::BundledMod* beta = all[1];
    Check(beta->optionCount == 2 && beta->options == kBetaOptions, "OPGA_BUNDLED_MOD_WITH_OPTIONS: the array and its size");
    if (beta->optionCount == 2) {
        const mods::BundledModOption& start = beta->options[0];
        const mods::BundledModOption& live = beta->options[1];
        Check(std::string(start.key) == "start_option" && std::string(start.label) == "Read at the start" &&
                  start.type == mods::BundledOptionType::Bool && start.defaultValue &&
                  std::string(start.description) == "tooltip" && start.current == nullptr && start.apply == nullptr,
              "an option read at the start: key, label, type, default, description, no live functions");
        Check(!live.defaultValue && live.description == nullptr && live.current != nullptr && live.apply != nullptr,
              "a live option: default false, current and apply");
        if (live.apply != nullptr && live.current != nullptr) {
            live.apply(true);
            Check(live.current(), "a live option's apply changes what current gives");
            live.apply(false);
        }
    }
}

void AllOn() {
    Reset();
    Boot({});
    Check(mods::bundled::Enabled("test-alpha") && mods::bundled::Enabled("test-beta"), "both on by default");
    Check(HookHub::FindOwner("test-alpha").Valid() &&
              HookHub::Owner(HookHub::FindOwner("test-alpha")).tier == mods::Tier::Bundled &&
              HookHub::Owner(HookHub::FindOwner("test-alpha")).order == 0 &&
              HookHub::Owner(HookHub::FindOwner("test-beta")).order == 1,
          "each mod is a bundled-tier owner; load order is the id order");
    Ctx ctx;
    Check(g_name.Apply(ctx, "x") == "x+alpha+beta", "their subscriptions chain in load order");
    CpuContext cpu{};
    test::Call(0x80003000u, cpu);
    Check(g_log == std::vector<std::string>{"alpha on A", "body-A"}, "test-alpha's point runs on site A");
}

void AlphaOff() {
    Reset();
    const auto selection = mods::bundled::Subscribe({"test-alpha", "no-such-mod"});
    HookHub::Freeze();
    mods::Sites::Freeze();
    Check(selection.enabled == std::vector<std::string>{"test-beta"} &&
              selection.disabled == std::vector<std::string>{"test-alpha"} &&
              selection.unknown == std::vector<std::string>{"no-such-mod"},
          "the disabled list turns test-alpha off; an unknown id is reported");
    Check(!mods::bundled::Enabled("test-alpha") && mods::bundled::Enabled("test-beta") &&
              !HookHub::FindOwner("test-alpha").Valid(),
          "a mod that is off has no owner");
    Ctx ctx;
    Check(g_name.Apply(ctx, "x") == "x+beta", "only test-beta's filter runs");
    const test::Registration* a = test::Registered(0x80003000u);
    Check(a != nullptr && a->name == "game.A", "site A, used only by test-alpha, is left unattached");
    CpuContext cpu{};
    cpu.gpr[3] = 5;
    test::Call(0x80003000u, cpu);
    Check(g_log == std::vector<std::string>{"body-A"} && cpu.gpr[3] == 10,
          "the unattached hub site runs the game's code (pass-through)");
}

void Twice() {
    Reset();
    mods::bundled::Subscribe({});
    Check(test::Throws<mods::HookError>([] { mods::bundled::Subscribe({}); }, "subscribed twice"), "Subscribe once");
}

}  // namespace

int main() {
    Registry();
    AllOn();
    AlphaOff();
    Twice();
    if (test::g_failures != 0) {
        std::fprintf(stderr, "%d bundled mod check(s) failed\n", test::g_failures);
        return 1;
    }
    std::printf("bundled mods: all checks passed\n");
    return 0;
}
