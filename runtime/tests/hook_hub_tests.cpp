// The Hook Hub (runtime/src/mods/hook_hub.cpp) on the site layer and a fake function registry
// (docs/mod-system-phase0.md step 7): every hook kind, the tier and load order, the provider override rules, the
// freeze, and the sites' layers including a hub site that nobody binds (it runs the game's code).
#include "mods_test_support.h"

#include <string>
#include <vector>

using mods::Anchor;
using mods::HookError;
using mods::OwnerId;
using mods::Tier;
namespace HookHub = mods::HookHub;
using test::Check;
using test::g_log;
using test::Throws;

namespace {

struct Ctx {
    int value = 0;
    std::vector<std::string> seen;
};

// Points live at namespace scope, as in runtime/src/mods/points/<group>.cpp.
mods::EventPoint<Ctx> g_event("test.event");
mods::FilterPoint<Ctx, int> g_filter("test.filter");
mods::PhasedFilterPoint<Ctx, int> g_phased("test.phased");
mods::PhasedFilterPoint<Ctx> g_phasedVoid("test.phased_void");
mods::VetoPoint<Ctx> g_veto("test.veto");
mods::ProviderPoint<int, Ctx, int> g_provider("test.provider");
mods::ListPoint<Ctx, int> g_list("test.list");
mods::EventPoint<Ctx> g_siteA("test.site_a");
mods::EventPoint<Ctx> g_siteB("test.site_b");
mods::EventPoint<Ctx> g_siteE("test.site_e");

struct Owners {
    OwnerId runtime, bundled1, bundled2, user;
};

// Registered out of tier order: user, bundled 2, runtime, bundled 1. Load order within a tier is registration order,
// so the chain order is runtime, bundled-2, bundled-1, user.
Owners RegisterOwners() {
    Owners owners;
    owners.user = HookHub::RegisterOwner("user-mod", Tier::User);
    owners.bundled2 = HookHub::RegisterOwner("bundled-2", Tier::Bundled);
    owners.runtime = HookHub::RegisterOwner("runtime:fix", Tier::Runtime);
    owners.bundled1 = HookHub::RegisterOwner("bundled-1", Tier::Bundled);
    return owners;
}

bool Reported(const std::string& line) {
    for (const auto& entry : HookHub::Report()) {
        if (entry == line) return true;
    }
    return false;
}

size_t ReportedCount(const std::string& line) {
    size_t count = 0;
    for (const auto& entry : HookHub::Report()) count += entry == line;
    return count;
}

void Events() {
    test::Reset(false);
    const Owners o = RegisterOwners();
    Check(HookHub::Owner(o.bundled1).order == 1 && HookHub::Owner(o.bundled2).order == 0 &&
              HookHub::Owner(o.user).order == 0 && HookHub::FindOwner("bundled-1") == o.bundled1 &&
              !HookHub::FindOwner("nobody").Valid(),
          "owners: load order within the tier, lookup by id");
    for (const OwnerId owner : {o.user, o.bundled1, o.runtime, o.bundled2}) {
        const std::string id = HookHub::Owner(owner).id;
        g_event.Subscribe(owner, [id](Ctx& ctx) { ctx.seen.push_back(id); });
    }
    HookHub::Freeze();
    Ctx ctx;
    g_event.Fire(ctx);
    Check(ctx.seen == std::vector<std::string>{"runtime:fix", "bundled-2", "bundled-1", "user-mod"},
          "event: all run, in tier, then load order");
    Check(g_event.Subscribers() == std::vector<OwnerId>{o.runtime, o.bundled2, o.bundled1, o.user},
          "event: Subscribers in chain order");
}

void Filters() {
    test::Reset(false);
    const Owners o = RegisterOwners();
    // Each appends its digit: the result spells the chain order.
    auto digit = [](int d) { return [d](Ctx&, int value) { return value * 10 + d; }; };
    g_filter.Subscribe(o.user, digit(4));
    g_filter.Subscribe(o.bundled1, digit(3));
    g_filter.Subscribe(o.bundled2, digit(2), 5);    // a higher priority value runs later within its tier
    g_filter.Subscribe(o.bundled1, digit(1), -1);   // a lower one earlier
    g_filter.Subscribe(o.runtime, digit(9), 100);   // the tier comes before the priority
    HookHub::Freeze();
    Ctx ctx;
    Check(g_filter.Apply(ctx, 0) == 91324, "filter: tier, then priority, then load order; each sees the last result");
}

void PhasedFilters() {
    test::Reset(false);
    const Owners o = RegisterOwners();
    auto halves = [](const char* id) {
        return std::make_pair(
            [id](Ctx& ctx) {
                ctx.seen.push_back(std::string("before ") + id);
                ctx.value += 1;
            },
            [id](Ctx& ctx, int& result) {
                ctx.seen.push_back(std::string("after ") + id);
                result += 100;
            });
    };
    const auto user = halves("user");
    const auto bundled = halves("bundled");
    g_phased.Subscribe(o.user, user.first, user.second);
    g_phased.Subscribe(o.bundled1, bundled.first, bundled.second);
    g_phased.Subscribe(o.runtime, nullptr, [](Ctx& ctx, int& result) {
        ctx.seen.push_back("after runtime");
        result *= 2;
    });
    g_phasedVoid.Subscribe(o.bundled1, [](Ctx& ctx) { ctx.seen.push_back("void before"); },
                           [](Ctx& ctx) { ctx.seen.push_back("void after"); });
    HookHub::Freeze();
    Ctx ctx;
    int baseRuns = 0;
    const int result = g_phased.Run(ctx, [&](Ctx& call) {
        ++baseRuns;
        call.seen.push_back("base value=" + std::to_string(call.value));
        return 7;
    });
    Check(baseRuns == 1, "phased filter: the base runs exactly once");
    Check(ctx.seen == std::vector<std::string>{"before bundled", "before user", "base value=2", "after user",
                                               "after bundled", "after runtime"},
          "phased filter: before halves in chain order, the base, after halves in reverse chain order");
    Check(result == (7 + 100 + 100) * 2, "phased filter: the after halves change the result");
    Ctx plain;
    g_phasedVoid.Run(plain, [](Ctx& call) { call.seen.push_back("void base"); });
    Check(plain.seen == std::vector<std::string>{"void before", "void base", "void after"}, "phased filter without a result");
}

void Vetoes() {
    test::Reset(false);
    const Owners o = RegisterOwners();
    int ran = 0;
    g_veto.Subscribe(o.user, [&](Ctx&) { ++ran; return true; });
    g_veto.Subscribe(o.bundled1, [&](Ctx& ctx) { ++ran; return ctx.value != 1; });
    g_veto.Subscribe(o.runtime, [&](Ctx&) { ++ran; return true; });
    HookHub::Freeze();
    Ctx allow;
    Check(g_veto.Allowed(allow) && ran == 3, "veto: all allow");
    Ctx deny;
    deny.value = 1;
    ran = 0;
    Check(!g_veto.Allowed(deny) && ran == 3, "veto: all run, one deny wins");
    g_veto.Allowed(deny);
    Check(ReportedCount("veto test.veto: denied by bundled-1") == 1, "veto: the denying owner is reported once");
}

void Providers() {
    test::Reset(false);
    const Owners o = RegisterOwners();
    auto provider = [](const char* id) {
        return [id](Ctx& ctx, const mods::ProviderPoint<int, Ctx, int>::Vanilla& vanilla) {
            ctx.seen.push_back(id);
            return vanilla(ctx) + 1;
        };
    };
    // Key 1: bundled-1 owns it; the user mod overrides it.
    g_provider.Provide(o.bundled1, 1, provider("bundled-1"));
    Check(Throws<HookError>([&] { g_provider.Provide(o.user, 1, provider("user-mod")); },
                            "provides it without override = true, but bundled-1 already provides it"),
          "provider: a second provider of a key needs override = true");
    g_provider.Provide(o.user, 1, provider("user-mod"), true);
    // Key 2: two overrides, no owner; the later (user tier) wins, the other is a reported conflict.
    g_provider.Provide(o.user, 2, provider("user-mod"), true);
    g_provider.Provide(o.bundled2, 2, provider("bundled-2"), true);
    // Key 4: a provider that does not call vanilla replaces the game's code for its key.
    g_provider.Provide(o.bundled2, 4, [](Ctx& ctx, const auto&) { ctx.seen.push_back("bundled-2"); return 40; });
    HookHub::Freeze();

    auto base = [](Ctx& ctx) { ctx.seen.push_back("vanilla"); return 0; };
    Ctx one;
    Check(g_provider.Call(1, one, base) == 2 &&
              one.seen == std::vector<std::string>{"user-mod", "bundled-1", "vanilla"},
          "provider: the override runs first, vanilla() reaches the owner's provider, then the game's code");
    Check(g_provider.Holder(1) == o.user && g_provider.Provided(1), "provider: the override holds the key");
    Check(Reported("provider test.provider key 1: user-mod overrides bundled-1"), "provider: an override is reported");
    Ctx two;
    Check(g_provider.Call(2, two, base) == 1 && two.seen == std::vector<std::string>{"user-mod", "vanilla"},
          "provider: of two overrides the later wins");
    Check(Reported("provider test.provider key 2: user-mod overrides vanilla") &&
              Reported("provider test.provider key 2: conflict: bundled-2 and user-mod both override it; user-mod "
                       "(later) wins"),
          "provider: two overrides are a reported conflict");
    Ctx three;
    Check(g_provider.Call(3, three, base) == 0 && three.seen == std::vector<std::string>{"vanilla"} &&
              !g_provider.Provided(3) && !g_provider.Holder(3).Valid(),
          "provider: a key nobody provides runs the game's code");
    Ctx four;
    Check(g_provider.Call(4, four, base) == 40 && four.seen == std::vector<std::string>{"bundled-2"},
          "provider: the owner of a key decides whether the game's code runs");
}

void Lists() {
    test::Reset(false);
    const Owners o = RegisterOwners();
    using Edit = mods::ListPoint<Ctx, int>::Edit;
    g_list.Subscribe(o.user, [](Ctx&, Edit& edit) {
        edit.Move("x", Anchor::Start());
        edit.Add("y", 25, Anchor::Before("missing"));
        edit.Remove("nope");
        edit.Add("a", 0);
    });
    g_list.Subscribe(o.bundled1, [](Ctx&, Edit& edit) {
        edit.Add("x", 15, Anchor::After("a"));
        edit.Remove("c");
    });
    HookHub::Freeze();
    std::vector<mods::ListPoint<Ctx, int>::Item> items{{"a", 1}, {"b", 2}, {"c", 3}};
    Ctx ctx;
    g_list.Apply(ctx, items);
    std::vector<std::string> ids;
    for (const auto& item : items) ids.push_back(item.id);
    Check(ids == std::vector<std::string>{"x", "a", "b", "y"} && items[0].entry == 15 && items[3].entry == 25,
          "list: operations in tier, then load order, against ids and anchors");
    Check(Reported("list test.list: user-mod places 'y' at 'missing', which is not in the list; appended") &&
              Reported("list test.list: user-mod removes 'nope', which is not in the list") &&
              Reported("list test.list: user-mod adds 'a', which is already in the list"),
          "list: a missing anchor or id and a repeated id are reported");
}

void FreezeRules() {
    test::Reset(false);
    const Owners o = RegisterOwners();
    Check(Throws<HookError>([] { HookHub::RegisterOwner("bundled-1", Tier::User); }, "registered twice"),
          "an owner id is unique");
    Check(Throws<HookError>([] { g_event.Subscribe(OwnerId{}, [](Ctx&) {}); }, "unregistered owner"),
          "a subscription needs a registered owner");
    Ctx ctx;
    Check(Throws<HookError>([&] { g_event.Fire(ctx); }, "used before HookHub::Freeze"), "a point fires after the freeze");
    Check(Throws<HookError>([] { HookHub::Next(test::kSiteA); }, "before HookHub::Freeze"), "Next after the freeze");
    {
        mods::EventPoint<Ctx> twin("test.event");
        Check(Throws<HookError>([] { HookHub::Freeze(); }, "two hook points are named test.event"),
              "two points with one name");
    }
    HookHub::Freeze();
    Check(HookHub::Frozen(), "frozen");
    Check(Throws<HookError>([&] { g_event.Subscribe(o.user, [](Ctx&) {}); }, "after HookHub::Freeze"),
          "an event subscription after the freeze is an error");
    Check(Throws<HookError>([&] { g_filter.Subscribe(o.user, [](Ctx&, int v) { return v; }); }, "after HookHub::Freeze"),
          "a filter subscription after the freeze is an error");
    Check(Throws<HookError>([&] { g_provider.Provide(o.user, 9, [](Ctx&, const auto&) { return 0; }); },
                            "after HookHub::Freeze"),
          "a provider after the freeze is an error");
    Check(Throws<HookError>([&] { g_list.Subscribe(o.user, [](Ctx&, auto&) {}); }, "after HookHub::Freeze"),
          "a list subscription after the freeze is an error");
    Check(Throws<HookError>([] { HookHub::RegisterOwner("late", Tier::User); }, "after HookHub::Freeze"),
          "an owner after the freeze is an error");
    Check(Throws<HookError>([] { mods::EventPoint<Ctx> late("test.late"); }, "after HookHub::Freeze"),
          "a point created after the freeze is an error");
    Check(Throws<HookError>([] { HookHub::Freeze(); }, "twice"), "one freeze");
    g_event.Fire(ctx);  // no subscriber: nothing runs
}

void RuntimeHandlerA(CpuContext* cpu) {
    g_log.push_back("runtime-A");
    HookHub::Next(test::kSiteA)(cpu);
}
void RuntimeHandlerB(CpuContext* cpu) {
    g_log.push_back("runtime-B");
    HookHub::Next(test::kSiteB)(cpu);
}
void AdapterA(CpuContext* cpu) {
    Ctx ctx;
    ctx.value = static_cast<int>(cpu->gpr[3]);
    g_siteA.Fire(ctx);
    mods::Sites::Base(test::kSiteA)(cpu);
}
void AdapterB(CpuContext* cpu) {
    Ctx ctx;
    g_siteB.Fire(ctx);
    mods::Sites::Base(test::kSiteB)(cpu);
}
void AdapterE(CpuContext* cpu) {
    Ctx ctx;
    g_siteE.Fire(ctx);
    mods::Sites::Base(test::kSiteE)(cpu);
}

// A: runtime handler + adapter with a subscriber; B: runtime handler + adapter without one; C: nothing bound;
// E: adapter with a subscriber.
void SiteLayers() {
    test::Reset();
    const Owners o = RegisterOwners();
    HookHub::AttachRuntime(test::kSiteA, &RuntimeHandlerA, "RuntimeHandlerA");
    HookHub::AttachRuntime(test::kSiteB, &RuntimeHandlerB, "RuntimeHandlerB");
    HookHub::BindSite(test::kSiteA, &AdapterA, "AdapterA", {&g_siteA});
    HookHub::BindSite(test::kSiteB, &AdapterB, "AdapterB", {&g_siteB});
    HookHub::BindSite(test::kSiteE, &AdapterE, "AdapterE", {&g_siteE, &g_siteA});
    g_siteA.Subscribe(o.bundled1, [](Ctx& ctx) { g_log.push_back("point-A value=" + std::to_string(ctx.value)); });
    g_siteE.Subscribe(o.user, [](Ctx&) { g_log.push_back("point-E"); });

    Check(Throws<HookError>([] { HookHub::AttachRuntime(test::kSiteA, &RuntimeHandlerB, "Again"); },
                            "the runtime tier already has RuntimeHandlerA on it"),
          "one runtime handler per site");
    Check(Throws<HookError>([] { HookHub::BindSite(test::kSiteA, &AdapterB, "Again", {&g_siteB}); },
                            "already bound to AdapterA"),
          "one adapter per site");
    Check(Throws<HookError>([] { HookHub::AttachRuntime(test::kMacroWrap, &RuntimeHandlerA, "X"); },
                            "with provider = \"hub\""),
          "the hub binds only provider = \"hub\" rows");
    Check(Throws<HookError>([] { HookHub::BindSite(test::kPlatform, &AdapterA, "X", {&g_siteA}); }, "platform site"),
          "a platform site is not the hub's");
    Check(Throws<HookError>([] { HookHub::BindSite(test::kSiteC, &AdapterA, "X", {}); }, "names no hook point"),
          "an adapter serves at least one point");

    HookHub::Freeze();
    mods::Sites::Freeze();
    Check(Throws<HookError>([] { HookHub::AttachRuntime(test::kSiteC, &RuntimeHandlerA, "late"); }, "after HookHub::Freeze"),
          "AttachRuntime after the freeze is an error");
    Check(Throws<HookError>([] { HookHub::BindSite(test::kSiteC, &AdapterA, "late", {&g_siteA}); }, "after HookHub::Freeze"),
          "BindSite after the freeze is an error");

    const test::Registration* a = test::Registered(0x80003000u);
    const test::Registration* b = test::Registered(0x80004000u);
    const test::Registration* c = test::Registered(0x80005000u);
    const test::Registration* e = test::Registered(0x80006000u);
    Check(a != nullptr && a->name == "RuntimeHandlerA" && b != nullptr && b->name == "RuntimeHandlerB" &&
              c != nullptr && c->name == "game.C" && e != nullptr && e->name == "AdapterE",
          "every hub site has its entry, named after its outermost layer or the site");

    CpuContext cpu{};
    cpu.gpr[3] = 21;
    test::Call(0x80003000u, cpu);
    Check(g_log == std::vector<std::string>{"runtime-A", "point-A value=21", "body-A"} && cpu.gpr[3] == 42,
          "runtime handler, then the adapter of the subscribed point, then the game's code");
    g_log.clear();
    test::Call(0x80004000u, cpu);
    Check(g_log == std::vector<std::string>{"runtime-B", "body-B"},
          "an adapter whose points have no subscriber is not linked: the runtime handler's next is the game's code");
    g_log.clear();
    test::Call(0x80005000u, cpu);
    Check(g_log == std::vector<std::string>{"body-C"}, "a hub site nobody binds runs the game's code (pass-through)");
    g_log.clear();
    test::Call(0x80006000u, cpu);
    Check(g_log == std::vector<std::string>{"point-E", "body-E"}, "an adapter alone");
    Check(HookHub::Next(test::kSiteC) == &test::BodyC && HookHub::Next(test::kSiteA) == &AdapterA,
          "Next: the adapter when linked, else the game's code");
}

void HubAfterSites() {
    test::Reset();
    mods::Sites::Freeze();
    Check(Throws<HookError>([] { HookHub::Freeze(); }, "after Sites::Freeze"), "the hub freezes before the site layer");
}

}  // namespace

int main() {
    Events();
    Filters();
    PhasedFilters();
    Vetoes();
    Providers();
    Lists();
    FreezeRules();
    SiteLayers();
    HubAfterSites();
    if (test::g_failures != 0) {
        std::fprintf(stderr, "%d hook hub check(s) failed\n", test::g_failures);
        return 1;
    }
    std::printf("hook hub: all checks passed\n");
    return 0;
}
