#pragma once

// Shared by the mod system's host tests (hook_hub_tests.cpp, bundled_mods_tests.cpp): a fake function registry for the
// site layer (mods/sites_backend.h), a small site table and the check helpers. Include it from exactly one source
// file of a test executable: it defines the backend and the generated table's globals.

#include "mods/hook_hub.h"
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
SiteEntry opga_site_slots[6] = {};
}

namespace test {

struct Registration {
    uint32_t address;
    std::string name;
    void* entryPoint;
    mods::SiteEntry invoker;
    bool fullFprMask;
};

inline std::vector<Registration> g_registered;
inline std::vector<std::string> g_log;
inline int g_failures = 0;

inline void Check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

// True when `action` throws an exception of type E whose message contains `needle`.
template <typename E = std::runtime_error>
bool Throws(const std::function<void()>& action, const char* needle) {
    try {
        action();
    } catch (const E& error) {
        if (std::string(error.what()).find(needle) != std::string::npos) return true;
        std::fprintf(stderr, "  unexpected message: %s\n", error.what());
        return false;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "  unexpected exception: %s\n", error.what());
        return false;
    }
    return false;
}

inline const Registration* Registered(uint32_t address) {
    for (const auto& registration : g_registered) {
        if (registration.address == address) return &registration;
    }
    return nullptr;
}

// Runs the entry the site layer registered for an address, as the function registry would.
inline bool Call(uint32_t address, CpuContext& cpu) {
    const Registration* registration = Registered(address);
    if (registration == nullptr) return false;
    registration->invoker(&cpu);
    return true;
}

// The game's code of the table's wrap sites: each logs its name.
inline void BodyMacro(CpuContext*) { g_log.push_back("body-macro"); }
inline void BodyA(CpuContext* cpu) {
    g_log.push_back("body-A");
    cpu->gpr[3] *= 2;
}
inline void BodyB(CpuContext*) { g_log.push_back("body-B"); }
inline void BodyC(CpuContext*) { g_log.push_back("body-C"); }
inline void BodyE(CpuContext*) { g_log.push_back("body-E"); }
inline void ProviderFunction(CpuContext*) { g_log.push_back("platform"); }

inline const mods::PlatformProvider kProvider{0x80001000u, "ProviderFunction", reinterpret_cast<void*>(&ProviderFunction),
                                              &ProviderFunction, true, false, "mods_test_support.h"};

// 0 platform (OPGA_PLATFORM provider), 1 wrap whose native is registered outside the site layer (a non-hub row),
// 2-5 hub wrap sites A, B, C, E.
inline const mods::Site kPlatform{0x80001000u, 0, "sdk.Platform", "sdk_Platform", mods::SiteKind::Platform,
                                  mods::SiteThread::Game, false, false, "ProviderFunction", "hle/os/x.cpp", "raw",
                                  &kProvider, nullptr};
inline const mods::Site kMacroWrap{0x80002000u, 1, "game.Macro::Wrap", "game_Macro__Wrap", mods::SiteKind::Wrap,
                                   mods::SiteThread::Game, false, false, "OldWrapper", "hle/opga/x.cpp", "raw", nullptr,
                                   nullptr};
inline const mods::Site kSiteA{0x80003000u, 2, "game.A", "game_A", mods::SiteKind::Wrap, mods::SiteThread::Game, false,
                               true, "hub", "mods/points/test.cpp", "raw", nullptr, &mods::detail::WrapEntry<2>};
inline const mods::Site kSiteB{0x80004000u, 3, "game.B", "game_B", mods::SiteKind::Wrap, mods::SiteThread::Game, false,
                               true, "hub", "mods/points/test.cpp", "raw", nullptr, &mods::detail::WrapEntry<3>};
inline const mods::Site kSiteC{0x80005000u, 4, "game.C", "game_C", mods::SiteKind::Wrap, mods::SiteThread::Game, false,
                               true, "hub", "mods/points/test.cpp", "raw", nullptr, &mods::detail::WrapEntry<4>};
inline const mods::Site kSiteE{0x80006000u, 5, "game.E", "game_E", mods::SiteKind::Wrap, mods::SiteThread::Game, false,
                               true, "hub", "mods/points/test.cpp", "raw", nullptr, &mods::detail::WrapEntry<5>};
inline const mods::Site* const kSites[] = {&kPlatform, &kMacroWrap, &kSiteA, &kSiteB, &kSiteC, &kSiteE};
inline const mods::SiteTable kTable{1, kSites, 6, mods::detail::opga_site_slots, "0123456789abcdef"};

// A fresh site layer and hub; with `withTable` the table above is linked and its provider started up.
inline void Reset(bool withTable = true) {
    mods::detail::ResetSitesForTesting();
    mods::detail::ResetHookHubForTesting();
    for (auto& slot : mods::detail::opga_site_slots) slot = nullptr;
    g_registered.clear();
    g_log.clear();
    if (withTable) {
        mods::Sites::RegisterTable(&kTable);
        mods::detail::AddPlatformProvider(&kProvider);
    }
}

}  // namespace test

const mods::detail::SiteRegistryBackend& mods::detail::DefaultRegistryBackend() {
    static const SiteRegistryBackend backend{
        [](uint32_t address, const char* name, void* entryPoint, SiteEntry invoker, bool fullFprMask) {
            test::g_registered.push_back({address, name, entryPoint, invoker, fullFprMask});
        },
        [] {
            std::vector<uint32_t> addresses{0x80002000u};  // the native registered outside the site layer
            for (const auto& registration : test::g_registered) addresses.push_back(registration.address);
            return addresses;
        },
        [](uint32_t address) -> SiteEntry {
            switch (address) {
            case 0x80002000u: return &test::BodyMacro;
            case 0x80003000u: return &test::BodyA;
            case 0x80004000u: return &test::BodyB;
            case 0x80005000u: return &test::BodyC;
            case 0x80006000u: return &test::BodyE;
            default: return nullptr;
            }
        },
        [] { return false; },
        [](const std::string& message) { throw std::runtime_error(message); },
    };
    return backend;
}
