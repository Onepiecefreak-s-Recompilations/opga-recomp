#pragma once

// The glue between the site table and the function registry (docs/mod-system-phase0.md step 5).
//
//   OPGA_PLATFORM(0xADDRESS, fn)       the provider of a platform site whose guest body is dropped;
//   OPGA_PLATFORM_BASE(0xADDRESS, fn)  the provider of a platform site with base = true (it may call Sites::Base).
//
// `fn` is a typed provider (arguments from r3.. / f1.., result to r3 / f1; abi_bridge.h AbiCall) or takes the guest
// context (`void fn(CpuContext*)`). The line defines the object `opga_platform_0xADDRESS`, which the generated site
// table links for the platform row at that address, so a row without its provider fails the link, and a provider
// without its row or a second one on an address fails the link or Sites::Freeze; write the address as 0x and eight
// upper-case hex digits (check-sites rejects any other spelling). check-sites reads these lines to compare them with
// the rows (translator/src/Translator.Core/GeneratedMarkers.cs); the translation itself reads only sites.toml. The
// expansion needs abi_bridge.h (AbiRawCpuThunk), which includes this header.
//
// The generated table (sites_table.cpp) also uses WrapEntry<index>: the registered entry of a wrap / thunk site, which
// calls the slot Sites::Freeze fixed for it.

#include "guest_abi/cpu_context.h"
#include "mods/sites.h"

#include <cstdint>

extern "C" bool g_opgaTraceNative;
extern "C" void OpgaNativeHit(uint32_t lr, uint32_t sp);

namespace mods {

// One OPGA_PLATFORM line.
struct PlatformProvider {
    uint32_t address;
    const char* name;           // the provider function
    void* entryPoint;           // the provider function itself (stack trace symbolication)
    SiteEntry invoker;          // reads the arguments from the guest context and calls it
    bool takesContext;          // void fn(CpuContext*): may write f14-f31, so the registry guards them
    bool keepsBase;             // OPGA_PLATFORM_BASE
    const char* file;
};

namespace detail {

// The wrap / thunk slots of the linked table, one per row (defined by the generated table).
extern SiteEntry opga_site_slots[];

template <uint32_t Index>
void WrapEntry(CpuContext* cpu) {
    if (g_opgaTraceNative) OpgaNativeHit(cpu->lr, cpu->gpr[1]);
    opga_site_slots[Index](cpu);
}

template <typename F>
inline constexpr bool kProviderTakesContext = false;
template <typename R>
inline constexpr bool kProviderTakesContext<R(CpuContext*)> = true;

template <typename F>
void* ProviderEntryPoint(F* function) {
    return reinterpret_cast<void*>(function);
}

// Every OPGA_PLATFORM line adds its provider at start-up; Sites::Freeze checks each against the table.
void AddPlatformProvider(const PlatformProvider* provider);

struct PlatformProviderRegistrar {
    explicit PlatformProviderRegistrar(const PlatformProvider* provider) { AddPlatformProvider(provider); }
};

struct SiteTableRegistrar {
    explicit SiteTableRegistrar(const SiteTable* table) { Sites::RegisterTable(table); }
};

}  // namespace detail
}  // namespace mods

#define OPGA_DETAIL_SITE_CAT(a, b) a##b
#define OPGA_DETAIL_SITE_UNIQUE(a, b) OPGA_DETAIL_SITE_CAT(a, b)

#define OPGA_DETAIL_PLATFORM(address, fn, keepsBase)                                                          \
    extern const ::mods::PlatformProvider opga_platform_##address;                                           \
    const ::mods::PlatformProvider opga_platform_##address{                                                  \
        address, #fn, ::mods::detail::ProviderEntryPoint(&fn), &AbiRawCpuThunk<&fn>::Invoke,                 \
        ::mods::detail::kProviderTakesContext<decltype(fn)>, keepsBase, __FILE__};                           \
    static const ::mods::detail::PlatformProviderRegistrar OPGA_DETAIL_SITE_UNIQUE(                          \
        opga_platform_registrar_, __COUNTER__)(&opga_platform_##address)

#define OPGA_PLATFORM(address, fn) OPGA_DETAIL_PLATFORM(address, fn, false)
#define OPGA_PLATFORM_BASE(address, fn) OPGA_DETAIL_PLATFORM(address, fn, true)
