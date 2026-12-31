// The site layer (runtime/src/mods/sites.cpp) against a fake function registry: attaching hub sites, OPGA_PLATFORM
// providers, the freeze and its boot errors (docs/mod-system-phase0.md step 5).
#include "mods/site_adapter.h"
#include "mods/sites.h"
#include "mods/sites_backend.h"

#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" bool g_opgaTraceNative = false;
extern "C" void OpgaNativeHit(uint32_t, uint32_t) {}

namespace mods::detail {
SiteEntry opga_site_slots[4] = {};
}

namespace {

struct Registration {
    uint32_t address;
    std::string name;
    void* entryPoint;
    mods::SiteEntry invoker;
    bool fullFprMask;
};

std::vector<Registration> g_registered;
std::vector<uint32_t> g_macroNatives;  // natives registered outside the site layer
bool g_finalized = false;
std::vector<std::string> g_log;

void BodyWrap(CpuContext* cpu) { g_log.push_back("body-wrap r3=" + std::to_string(cpu->gpr[3])); }
void BodyHub(CpuContext*) { g_log.push_back("body-hub"); }
void BodyPlatformBase(CpuContext*) { g_log.push_back("body-platform-base"); }

void Handler(CpuContext* cpu) {
    g_log.push_back("handler");
    cpu->gpr[3] += 1;
}
void OtherHandler(CpuContext*) { g_log.push_back("other"); }
void ProviderInvoke(CpuContext*) { g_log.push_back("provider"); }
void ProviderFunction(CpuContext*) {}

}  // namespace

const mods::detail::SiteRegistryBackend& mods::detail::DefaultRegistryBackend() {
    static const SiteRegistryBackend backend{
        [](uint32_t address, const char* name, void* entryPoint, SiteEntry invoker, bool fullFprMask) {
            g_registered.push_back({address, name, entryPoint, invoker, fullFprMask});
        },
        [] {
            std::vector<uint32_t> addresses = g_macroNatives;
            for (const auto& registration : g_registered) addresses.push_back(registration.address);
            return addresses;
        },
        [](uint32_t address) -> SiteEntry {
            switch (address) {
            case 0x80001000u: return &BodyPlatformBase;
            case 0x80002000u: return &BodyWrap;
            case 0x80003000u: return &BodyHub;
            case 0x80004000u: return &BodyHub;
            default: return nullptr;
            }
        },
        [] { return g_finalized; },
        [](const std::string& message) {
            throw std::runtime_error(message);
        },
    };
    return backend;
}

namespace {

const mods::PlatformProvider kProvider{0x80001000u, "ProviderFunction", reinterpret_cast<void*>(&ProviderFunction),
                                       &ProviderInvoke, true, true, "sites_tests.cpp"};
const mods::PlatformProvider kStrayProvider{0x80005000u, "Stray", reinterpret_cast<void*>(&ProviderFunction),
                                            &ProviderInvoke, false, false, "sites_tests.cpp"};

// 0: platform, base = true, OPGA_PLATFORM provider; 1: a non-hub wrap row (its native registered outside the site
// layer); 2: hub wrap (attached);
// 3: hub wrap (not attached).
const mods::Site kPlatform{0x80001000u, 0, "sdk.Platform", "sdk_Platform", mods::SiteKind::Platform,
                           mods::SiteThread::Game, true, false, "ProviderFunction", "hle/os/x.cpp", "raw", &kProvider,
                           nullptr};
const mods::Site kMacroWrap{0x80002000u, 1, "game.Macro::Wrap", "game_Macro__Wrap", mods::SiteKind::Wrap,
                            mods::SiteThread::Game, false, false, "OldWrapper", "hle/opga/x.cpp", "raw", nullptr, nullptr};
const mods::Site kHub{0x80003000u, 2, "game.Hub::Wrap", "game_Hub__Wrap", mods::SiteKind::Wrap, mods::SiteThread::Job,
                      false, true, "hub", "hle/opga/y.cpp", "raw", nullptr, &mods::detail::WrapEntry<2>};
const mods::Site kIdleHub{0x80004000u, 3, "game.Hub::Idle", "game_Hub__Idle", mods::SiteKind::Wrap,
                          mods::SiteThread::Game, false, true, "hub", "hle/opga/y.cpp", "raw", nullptr,
                          &mods::detail::WrapEntry<3>};
const mods::Site* const kSites[] = {&kPlatform, &kMacroWrap, &kHub, &kIdleHub};
const mods::SiteTable kTable{1, kSites, 4, mods::detail::opga_site_slots, "0123456789abcdef"};

int g_failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

bool Throws(const std::function<void()>& action, const char* needle) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        if (std::string(error.what()).find(needle) != std::string::npos) return true;
        std::fprintf(stderr, "  unexpected message: %s\n", error.what());
        return false;
    }
    return false;
}

void Reset(bool withProvider = true) {
    mods::detail::ResetSitesForTesting();
    for (auto& slot : mods::detail::opga_site_slots) slot = nullptr;
    g_registered.clear();
    g_macroNatives = {0x80002000u};
    g_finalized = false;
    g_log.clear();
    mods::Sites::RegisterTable(&kTable);
    if (withProvider) mods::detail::AddPlatformProvider(&kProvider);
}

const Registration* Registered(uint32_t address) {
    for (const auto& registration : g_registered) {
        if (registration.address == address) return &registration;
    }
    return nullptr;
}

void AttachAndFreeze() {
    Reset();
    mods::Sites::Attach(kHub, &Handler, "Handler");
    mods::Sites::Freeze();
    Check(mods::Sites::Frozen(), "frozen after Freeze");

    const Registration* platform = Registered(0x80001000u);
    Check(platform != nullptr && platform->invoker == &ProviderInvoke && platform->name == "ProviderFunction" &&
              platform->fullFprMask,
          "the OPGA_PLATFORM provider is registered from the table");
    const Registration* hub = Registered(0x80003000u);
    Check(hub != nullptr && hub->invoker == kHub.entry && hub->name == "Handler" &&
              hub->entryPoint == reinterpret_cast<void*>(&Handler) && hub->fullFprMask,
          "the attached hub site registers its entry under the handler's name");
    const Registration* idle = Registered(0x80004000u);
    Check(idle != nullptr && idle->invoker == kIdleHub.entry && mods::detail::opga_site_slots[3] == &BodyHub,
          "an unattached hub wrap site gets its entry on the body");
    Check(Registered(0x80002000u) == nullptr, "a macro wrap site is left to its macro");

    CpuContext cpu{};
    cpu.gpr[3] = 41;
    kHub.entry(&cpu);
    Check(g_log.size() == 1 && g_log[0] == "handler" && cpu.gpr[3] == 42, "the entry calls the attached handler");
    Check(mods::Sites::Base(kHub) == &BodyHub, "Base of a wrap site is its body");
    Check(mods::Sites::Base(kMacroWrap) == &BodyWrap, "Base of a macro wrap site is its body");
    Check(mods::Sites::Base(kPlatform) == &BodyPlatformBase, "Base of a base = true platform site is its body");
    Check(mods::Sites::Find(0x80003000u) == &kHub && mods::Sites::Find(0x80009000u) == nullptr, "Find by address");
    Check(mods::Sites::FindByName("game.Hub::Idle") == &kIdleHub, "FindByName");
    Check(Throws([] { mods::Sites::Attach(kIdleHub, &Handler, "late"); }, "after Sites::Freeze"),
          "Attach after Freeze is an error");
}

void AttachErrors() {
    Reset();
    Check(Throws([] { mods::Sites::Attach(kMacroWrap, &Handler, "Handler"); }, "only provider = \"hub\" rows"),
          "a macro row cannot be attached");
    Check(Throws([] { mods::Sites::Attach(kPlatform, &Handler, "Handler"); }, "one OPGA_PLATFORM provider"),
          "a platform row cannot be attached");
    mods::Sites::Attach(kHub, &Handler, "Handler");
    Check(Throws([] { mods::Sites::Attach(kHub, &OtherHandler, "OtherHandler"); }, "already attached to Handler"),
          "one handler per site");
    const mods::Site stranger{0x80003000u, 2, "game.Hub::Wrap", "game_Hub__Wrap", mods::SiteKind::Wrap,
                              mods::SiteThread::Game, false, true, "hub", "x", "raw", nullptr, nullptr};
    Check(Throws([&] { mods::Sites::Attach(stranger, &Handler, "Handler"); }, "not a row of the linked table"),
          "a site object that is not the table's row");
}

void FreezeErrors() {
    Reset();
    mods::detail::AddPlatformProvider(&kStrayProvider);
    Check(Throws([] { mods::Sites::Freeze(); }, "has no sites.toml row"), "an OPGA_PLATFORM line without its row");

    Reset();
    g_macroNatives.push_back(0x80003000u);  // something else registers a native at a hub site
    Check(Throws([] { mods::Sites::Freeze(); }, "2 natives are registered at 0x80003000"),
          "a second native on one address");

    Reset(false);  // the provider never started up
    Check(Throws([] { mods::Sites::Freeze(); }, "never started up"), "a table provider that did not register");

    Reset();
    g_finalized = true;
    Check(Throws([] { mods::Sites::Freeze(); }, "after TranslatedFunctionRegistry::Finalize"),
          "Freeze after the registry is published");

    mods::detail::ResetSitesForTesting();
    g_finalized = false;
    Check(Throws([] { mods::Sites::Freeze(); }, "no site table is linked"), "Freeze without a table");
}

void PlatformWithoutProvider() {
    static const mods::Site bare{0x80006000u, 0, "sdk.Bare", "sdk_Bare", mods::SiteKind::Platform,
                                 mods::SiteThread::Game, false, false, "Bare", "hle/os/x.cpp", "raw", nullptr, nullptr};
    static const mods::Site* const sites[] = {&bare};
    static const mods::SiteTable table{1, sites, 1, mods::detail::opga_site_slots, "x"};
    mods::detail::ResetSitesForTesting();
    g_registered.clear();
    g_macroNatives.clear();
    mods::Sites::RegisterTable(&table);
    Check(Throws([] { mods::Sites::Freeze(); }, "a platform site without a provider"), "a platform row needs a native");
    Check(Throws([] { mods::Sites::Base(bare); }, "has no guest body"), "Base of a platform site without base = true");
}

}  // namespace

int main() {
    AttachAndFreeze();
    AttachErrors();
    FreezeErrors();
    PlatformWithoutProvider();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d site layer check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("site layer: all checks passed\n");
    return 0;
}
