// The site layer (runtime/include/mods/sites.h, docs/mod-system-phase0.md step 5): the generated table of
// projects/opga/sites.toml, the OPGA_PLATFORM providers, the run-time attachments of hub sites, and the freeze that
// turns them into function registry entries before the registry is finalized.
#include "mods/sites.h"

#include "mods/site_adapter.h"
#include "mods/sites_backend.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace mods {
namespace {

struct SiteAttachment {
    SiteEntry handler = nullptr;
    const char* name = nullptr;
};

struct SiteLayerState {
    std::mutex mutex;
    const SiteTable* table = nullptr;
    const SiteTable* secondTable = nullptr;
    std::vector<const PlatformProvider*> providers;
    std::unordered_map<uint32_t, const Site*> byAddress;
    std::vector<SiteAttachment> attachments;  // by row index
    std::vector<SiteEntry> bases;             // by row index, fixed at Freeze
    std::atomic<bool> frozen{false};
};

SiteLayerState& SiteLayer() {
    static SiteLayerState state;
    return state;
}

std::string SiteHex(uint32_t value) {
    std::ostringstream out;
    out << std::uppercase << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

std::string SiteLabel(const Site& site) {
    return SiteHex(site.address) + " " + site.name;
}

[[noreturn]] void SiteBootError(const std::string& message) {
    throw std::runtime_error("[sites] " + message);
}

const char* SiteKindName(SiteKind kind) {
    switch (kind) {
    case SiteKind::Platform: return "platform";
    case SiteKind::Wrap: return "wrap";
    case SiteKind::Thunk: return "thunk";
    }
    return "?";
}

// The row `site` claims to be: the linked table's row at its index, or a boot error.
const Site& SiteRowOf(SiteLayerState& state, const Site& site) {
    if (state.table == nullptr) SiteBootError("no site table is linked (generated/build_shards/sites/sites_table.cpp)");
    if (site.index >= state.table->count || state.table->sites[site.index] != &site) {
        SiteBootError(std::string("site ") + site.name + " is not a row of the linked table");
    }
    return site;
}

void IndexSiteTable(SiteLayerState& state) {
    if (!state.byAddress.empty() || state.table == nullptr) return;
    state.byAddress.reserve(state.table->count);
    for (size_t i = 0; i < state.table->count; ++i) state.byAddress.emplace(state.table->sites[i]->address, state.table->sites[i]);
    state.attachments.assign(state.table->count, {});
    state.bases.assign(state.table->count, nullptr);
}

}  // namespace

void Sites::RegisterTable(const SiteTable* table) {
    auto& state = SiteLayer();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.table != nullptr && state.table != table) {
        state.secondTable = table;  // reported by Freeze: a static constructor cannot report it
        return;
    }
    state.table = table;
}

const SiteTable* Sites::Table() {
    return SiteLayer().table;
}

const Site* Sites::Find(uint32_t address) {
    auto& state = SiteLayer();
    std::lock_guard<std::mutex> lock(state.mutex);
    IndexSiteTable(state);
    const auto it = state.byAddress.find(address);
    return it != state.byAddress.end() ? it->second : nullptr;
}

const Site* Sites::FindByName(const char* name) {
    const SiteTable* table = SiteLayer().table;
    if (table == nullptr || name == nullptr) return nullptr;
    for (size_t i = 0; i < table->count; ++i) {
        if (std::strcmp(table->sites[i]->name, name) == 0) return table->sites[i];
    }
    return nullptr;
}

void Sites::Attach(const Site& site, SiteEntry handler, const char* handlerName) {
    auto& state = SiteLayer();
    std::lock_guard<std::mutex> lock(state.mutex);
    const Site& row = SiteRowOf(state, site);
    IndexSiteTable(state);
    if (state.frozen.load()) SiteBootError("Attach(" + SiteLabel(row) + ") after Sites::Freeze");
    if (handler == nullptr) SiteBootError("Attach(" + SiteLabel(row) + ") without a handler");
    if (row.kind == SiteKind::Platform) {
        SiteBootError("Attach(" + SiteLabel(row) + "): a platform site has one OPGA_PLATFORM provider");
    }
    if (!row.hub) {
        SiteBootError("Attach(" + SiteLabel(row) + "): its provider is '" + row.provider +
                      "', a registration macro; only provider = \"hub\" rows are attached at run time");
    }
    SiteAttachment& slot = state.attachments[row.index];
    if (slot.handler != nullptr) {
        SiteBootError("Attach(" + SiteLabel(row) + "): already attached to " + slot.name + ", now " +
                      (handlerName ? handlerName : "?") + " (one handler per site; chains come from the Hook Hub)");
    }
    slot.handler = handler;
    slot.name = handlerName != nullptr ? handlerName : row.name;
}

SiteEntry Sites::Base(const Site& site) {
    auto& state = SiteLayer();
    if (state.frozen.load(std::memory_order_acquire)) {
        const SiteEntry base = site.index < state.bases.size() ? state.bases[site.index] : nullptr;
        if (base != nullptr) return base;
        detail::DefaultRegistryBackend().fatal(std::string("[sites] Base(") + site.name +
                                               "): not a wrap site or a platform site with base = true");
        std::abort();
    }
    std::lock_guard<std::mutex> lock(state.mutex);
    const Site& row = SiteRowOf(state, site);
    if (row.kind == SiteKind::Platform && !row.base) {
        SiteBootError("Base(" + SiteLabel(row) + "): a platform site without base = true has no guest body");
    }
    const SiteEntry base = detail::DefaultRegistryBackend().baseTranslation(row.address);
    if (base == nullptr) SiteBootError("Base(" + SiteLabel(row) + "): no translated body is registered");
    return base;
}

bool Sites::Frozen() {
    return SiteLayer().frozen.load(std::memory_order_acquire);
}

void Sites::Freeze() {
    auto& state = SiteLayer();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.frozen.load()) return;
    const auto& registry = detail::DefaultRegistryBackend();
    if (registry.registryFinalized()) SiteBootError("Freeze after TranslatedFunctionRegistry::Finalize");
    if (state.secondTable != nullptr) SiteBootError("two site tables are linked; one product links one generated table");
    const SiteTable* table = state.table;
    if (table == nullptr) {
        SiteBootError("no site table is linked: generated/build_shards/sites/sites_table.cpp is written by the "
                      "translator's emit-build-shards (tools/build.ps1 -Stage translate)");
    }
    IndexSiteTable(state);

    // Every OPGA_PLATFORM line is the provider its platform row links, and only that.
    for (const PlatformProvider* provider : state.providers) {
        const auto it = state.byAddress.find(provider->address);
        const std::string where = std::string(provider->name) + " (" + provider->file + ", 0x" + SiteHex(provider->address) + ")";
        if (it == state.byAddress.end()) SiteBootError("OPGA_PLATFORM " + where + " has no sites.toml row");
        const Site& row = *it->second;
        if (row.kind != SiteKind::Platform) {
            SiteBootError("OPGA_PLATFORM " + where + ": " + SiteLabel(row) + " is a " + SiteKindName(row.kind) + " site");
        }
        if (row.platform != provider) {
            SiteBootError("OPGA_PLATFORM " + where + " is not the provider the site table links for " + SiteLabel(row) +
                          " (a stale table: run tools/build.ps1 -Stage translate)");
        }
        if (row.base != provider->keepsBase) {
            SiteBootError(SiteLabel(row) + ": the row says base = " + (row.base ? "true" : "false") + ", the provider is " +
                          (provider->keepsBase ? "OPGA_PLATFORM_BASE" : "OPGA_PLATFORM"));
        }
    }

    size_t platformProviders = 0, attached = 0, hubBases = 0, bases = 0;
    for (size_t i = 0; i < table->count; ++i) {
        const Site& row = *table->sites[i];
        if (row.index != i) SiteBootError(std::string("site ") + row.name + " has index " + std::to_string(row.index) + ", row " + std::to_string(i));
        if (row.kind == SiteKind::Platform && row.platform != nullptr) {
            const PlatformProvider& provider = *row.platform;
            if (std::find(state.providers.begin(), state.providers.end(), &provider) == state.providers.end()) {
                SiteBootError(SiteLabel(row) + ": its OPGA_PLATFORM provider " + provider.name + " never started up");
            }
            registry.registerNative(row.address, provider.name, provider.entryPoint, provider.invoker, provider.takesContext);
            ++platformProviders;
        }
        const bool hasBody = row.kind == SiteKind::Wrap || (row.kind == SiteKind::Platform && row.base);
        if (hasBody) {
            state.bases[i] = registry.baseTranslation(row.address);
            if (state.bases[i] == nullptr) SiteBootError(SiteLabel(row) + ": no translated body is registered");
            ++bases;
        }
        if (row.hub && (row.kind == SiteKind::Wrap || row.kind == SiteKind::Thunk)) {
            if (row.entry == nullptr) SiteBootError(SiteLabel(row) + ": the site table has no entry for it");
            const SiteAttachment& attachment = state.attachments[i];
            // An unattached wrap site still gets its entry, calling the body: the translator treats every site
            // address as dynamic, so the generated indirect-dispatch table leaves it out (correction B14).
            if (attachment.handler != nullptr) {
                table->slots[i] = attachment.handler;
                registry.registerNative(row.address, attachment.name, reinterpret_cast<void*>(attachment.handler), row.entry, true);
                ++attached;
            } else if (row.kind == SiteKind::Wrap) {
                table->slots[i] = state.bases[i];
                registry.registerNative(row.address, row.name, reinterpret_cast<void*>(state.bases[i]), row.entry, true);
                ++hubBases;
            }
        }
    }

    // One native per address; every platform site has its provider; a hub site only the entry registered above.
    std::unordered_map<uint32_t, size_t> natives;
    for (const uint32_t address : registry.nativeAddresses()) ++natives[address];
    for (const auto& [address, count] : natives) {
        if (count > 1) {
            const auto it = state.byAddress.find(address);
            SiteBootError(std::to_string(count) + " natives are registered at 0x" + SiteHex(address) +
                          (it != state.byAddress.end() ? std::string(" (") + it->second->name + ")" : std::string()) +
                          "; one declaration per address");
        }
    }
    for (size_t i = 0; i < table->count; ++i) {
        const Site& row = *table->sites[i];
        const auto it = natives.find(row.address);
        const size_t count = it != natives.end() ? it->second : 0;
        if (row.kind == SiteKind::Platform && count == 0) SiteBootError(SiteLabel(row) + ": a platform site without a provider");
    }

    state.frozen.store(true, std::memory_order_release);
    std::fprintf(stderr,
                 "[sites] frozen: %zu sites (sites.toml %.12s), %zu OPGA_PLATFORM providers, %zu hub sites attached, "
                 "%zu on their body, %zu bases\n",
                 table->count, table->manifestSha256 != nullptr ? table->manifestSha256 : "?", platformProviders, attached,
                 hubBases, bases);
}

void detail::AddPlatformProvider(const PlatformProvider* provider) {
    auto& state = SiteLayer();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.providers.push_back(provider);
}

void detail::ResetSitesForTesting() {
    auto& state = SiteLayer();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.table = nullptr;
    state.secondTable = nullptr;
    state.providers.clear();
    state.byAddress.clear();
    state.attachments.clear();
    state.bases.clear();
    state.frozen.store(false);
}

}  // namespace mods
