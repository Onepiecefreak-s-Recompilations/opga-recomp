// The Hook Hub (runtime/include/mods/hook_hub.h, docs/mod-system-phase0.md step 7): owners, hook points, the layers
// of the hub's wrap sites and the freeze that turns them into Sites::Attach calls.
//
// The translator reads HookHub::AttachRuntime(site::<identifier>, ...) and HookHub::BindSite(site::<identifier>, ...)
// in the runtime sources to accept a row's provider = "hub", and a direct Sites::Attach(...) the same way. This file
// attaches the resolved sites in a loop, so its Sites::Attach call takes a dereferenced row (*row), which names no
// site.
#include "mods/hook_hub.h"

#include <atomic>
#include <cstdio>
#include <iomanip>
#include <mutex>
#include <set>
#include <sstream>

namespace mods {
namespace {

struct SiteLayers {
    SiteEntry runtime = nullptr;          // AttachRuntime
    const char* runtimeName = nullptr;
    SiteEntry adapter = nullptr;          // BindSite
    const char* adapterName = nullptr;
    std::vector<const HookPoint*> points;
};

struct HubState {
    std::recursive_mutex mutex;
    std::vector<OwnerInfo> owners;
    std::vector<HookPoint*> points;
    std::vector<SiteLayers> layers;       // by site row index, sized from the linked table on first use
    std::vector<SiteEntry> nexts;         // by row index, fixed at the freeze: what Next returns (null: the body)
    std::vector<std::string> report;
    std::set<std::string> reported;
    std::atomic<bool> frozen{false};  // Next reads it without the lock
};

HubState& Hub() {
    static HubState state;
    return state;
}

std::string Hex(uint32_t value) {
    std::ostringstream out;
    out << std::uppercase << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

std::string Label(const Site& site) {
    return Hex(site.address) + " " + site.name;
}

// The row of the linked table that `site` is, as a hub wrap site; a HookError otherwise.
SiteLayers& LayersOf(HubState& state, const Site& site, const char* what) {
    const SiteTable* table = Sites::Table();
    if (table == nullptr) throw HookError(std::string("HookHub::") + what + ": no site table is linked");
    if (site.index >= table->count || table->sites[site.index] != &site) {
        throw HookError(std::string("HookHub::") + what + "(" + site.name + "): not a row of the linked site table");
    }
    if (site.kind != SiteKind::Wrap || !site.hub) {
        throw HookError(std::string("HookHub::") + what + "(" + Label(site) + "): the hub binds wrap sites with provider "
                        "= \"hub\"; this row is a " + (site.kind == SiteKind::Platform ? "platform" : site.kind == SiteKind::Wrap ? "wrap" : "thunk") +
                        " site with provider '" + site.provider + "'");
    }
    if (state.layers.size() != table->count) state.layers.resize(table->count);
    return state.layers[site.index];
}

void RequireOpen(const HubState& state, const std::string& what) {
    if (state.frozen) throw HookError(what + " after HookHub::Freeze");
}

}  // namespace

const char* TierName(Tier tier) {
    switch (tier) {
    case Tier::Runtime: return "runtime";
    case Tier::Bundled: return "bundled";
    case Tier::User: return "user";
    }
    return "?";
}

const char* HookKindName(HookKind kind) {
    switch (kind) {
    case HookKind::Event: return "event";
    case HookKind::Filter: return "filter";
    case HookKind::PhasedFilter: return "filter (phased)";
    case HookKind::Veto: return "veto";
    case HookKind::Provider: return "provider";
    case HookKind::List: return "list";
    }
    return "?";
}

// --- hook points ---------------------------------------------------------------------------------------------------

HookPoint::HookPoint(const char* name, HookKind kind) : name_(name), kind_(kind) {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    RequireOpen(state, std::string("hook point ") + name + " created");
    state.points.push_back(this);
}

HookPoint::~HookPoint() {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    state.points.erase(std::remove(state.points.begin(), state.points.end(), this), state.points.end());
}

detail::ChainOrder HookPoint::Admit(OwnerId owner, int32_t priority) const {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    RequireOpen(state, std::string("a subscription to ") + name_);
    if (!owner.Valid() || owner.index >= state.owners.size()) {
        throw HookError(std::string("a subscription to ") + name_ + " by an unregistered owner");
    }
    const OwnerInfo& info = state.owners[owner.index];
    static uint32_t sequence = 0;
    return {static_cast<uint8_t>(info.tier), priority, info.order, sequence++};
}

void HookPoint::FailUnresolved() const {
    throw HookError(std::string("hook point ") + name_ + " used before HookHub::Freeze");
}

// --- owners ----------------------------------------------------------------------------------------------------------

OwnerId HookHub::RegisterOwner(std::string_view id, Tier tier) {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    RequireOpen(state, "owner " + std::string(id) + " registered");
    if (id.empty()) throw HookError("an owner needs an id");
    uint32_t order = 0;
    for (const OwnerInfo& owner : state.owners) {
        if (owner.id == id) throw HookError("owner " + std::string(id) + " is registered twice");
        if (owner.tier == tier) ++order;
    }
    state.owners.push_back({std::string(id), tier, order});
    return OwnerId{static_cast<uint32_t>(state.owners.size() - 1)};
}

const OwnerInfo& HookHub::Owner(OwnerId owner) {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    if (!owner.Valid() || owner.index >= state.owners.size()) throw HookError("an unregistered owner");
    return state.owners[owner.index];  // owners are never removed while the game runs
}

OwnerId HookHub::FindOwner(std::string_view id) {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    for (size_t i = 0; i < state.owners.size(); ++i) {
        if (state.owners[i].id == id) return OwnerId{static_cast<uint32_t>(i)};
    }
    return {};
}

// --- sites -----------------------------------------------------------------------------------------------------------

void HookHub::AttachRuntime(const Site& site, SiteEntry handler, const char* handlerName) {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    RequireOpen(state, std::string("AttachRuntime(") + site.name + ")");
    SiteLayers& layers = LayersOf(state, site, "AttachRuntime");
    if (handler == nullptr) throw HookError("AttachRuntime(" + Label(site) + ") without a handler");
    if (layers.runtime != nullptr) {
        throw HookError("AttachRuntime(" + Label(site) + "): the runtime tier already has " + layers.runtimeName +
                        " on it, now " + (handlerName ? handlerName : "?") + " (one integrated fix per site)");
    }
    layers.runtime = handler;
    layers.runtimeName = handlerName != nullptr ? handlerName : site.name;
}

void HookHub::BindSite(const Site& site, SiteEntry adapter, const char* adapterName,
                       std::initializer_list<const HookPoint*> points) {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    RequireOpen(state, std::string("BindSite(") + site.name + ")");
    SiteLayers& layers = LayersOf(state, site, "BindSite");
    if (adapter == nullptr) throw HookError("BindSite(" + Label(site) + ") without an adapter");
    if (points.size() == 0) throw HookError("BindSite(" + Label(site) + ") names no hook point");
    if (layers.adapter != nullptr) {
        throw HookError("BindSite(" + Label(site) + "): already bound to " + layers.adapterName + ", now " +
                        (adapterName ? adapterName : "?") + " (one adapter per site serves all its hook points)");
    }
    layers.adapter = adapter;
    layers.adapterName = adapterName != nullptr ? adapterName : site.name;
    layers.points.assign(points.begin(), points.end());
}

SiteEntry HookHub::Next(const Site& site) {
    auto& state = Hub();
    if (!state.frozen.load(std::memory_order_acquire)) {
        throw HookError(std::string("HookHub::Next(") + site.name + ") before HookHub::Freeze");
    }
    const SiteEntry next = site.index < state.nexts.size() ? state.nexts[site.index] : nullptr;
    return next != nullptr ? next : Sites::Base(site);
}

// --- freeze ----------------------------------------------------------------------------------------------------------

void HookHub::Freeze() {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    if (state.frozen) throw HookError("HookHub::Freeze twice");
    if (Sites::Frozen()) throw HookError("HookHub::Freeze after Sites::Freeze: the hub attaches its sites first");

    std::set<std::string_view> names;
    for (const HookPoint* point : state.points) {
        if (!names.insert(point->Name()).second) throw HookError(std::string("two hook points are named ") + point->Name());
    }
    size_t subscribed = 0;
    for (HookPoint* point : state.points) {
        point->Resolve();
        point->resolved_ = true;
        if (point->HasSubscribers()) ++subscribed;
    }

    const SiteTable* table = Sites::Table();
    size_t runtimeSites = 0, adapterSites = 0, idleSites = 0;
    state.nexts.assign(table != nullptr ? table->count : 0, nullptr);
    if (table != nullptr) {
        if (state.layers.size() != table->count) state.layers.resize(table->count);
        for (size_t i = 0; i < table->count; ++i) {
            const Site* row = table->sites[i];
            const SiteLayers& layers = state.layers[i];
            bool adapterActive = false;
            for (const HookPoint* point : layers.points) adapterActive = adapterActive || point->HasSubscribers();
            const SiteEntry adapter = adapterActive ? layers.adapter : nullptr;
            SiteEntry top = nullptr;
            const char* topName = nullptr;
            if (layers.runtime != nullptr) {
                top = layers.runtime;
                topName = layers.runtimeName;
                state.nexts[i] = adapter;  // null: the runtime handler's next is the game's code
                ++runtimeSites;
                if (adapter != nullptr) ++adapterSites;
            } else if (adapter != nullptr) {
                top = adapter;
                topName = layers.adapterName;
                ++adapterSites;
            }
            if (top != nullptr) {
                Sites::Attach(*row, top, topName);
            } else if (row->hub && row->kind == SiteKind::Wrap) {
                ++idleSites;  // Sites::Freeze registers its entry on the game's code
            }
        }
    }
    state.frozen.store(true, std::memory_order_release);
    std::fprintf(stderr,
                 "[hub] frozen: %zu hook points (%zu with subscribers), %zu owners; hub sites: %zu with a runtime "
                 "handler, %zu with a hook point adapter, %zu on the game's code\n",
                 state.points.size(), subscribed, state.owners.size(), runtimeSites, adapterSites, idleSites);
}

bool HookHub::Frozen() {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    return state.frozen;
}

std::vector<HookPoint*> HookHub::Points() {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    return state.points;
}

HookPoint* HookHub::FindPoint(std::string_view name) {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    for (HookPoint* point : state.points) {
        if (name == point->Name()) return point;
    }
    return nullptr;
}

// --- report ----------------------------------------------------------------------------------------------------------

void HookHub::Note(const std::string& line) {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    if (!state.reported.insert(line).second) return;
    state.report.push_back(line);
    std::fprintf(stderr, "[hub] %s\n", line.c_str());
}

std::vector<std::string> HookHub::Report() {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    return state.report;
}

void detail::ResetHookHubForTesting() {
    auto& state = Hub();
    std::lock_guard<std::recursive_mutex> lock(state.mutex);
    state.owners.clear();
    state.layers.clear();
    state.nexts.clear();
    state.report.clear();
    state.reported.clear();
    state.frozen.store(false);
    for (HookPoint* point : state.points) {
        point->Clear();
        point->resolved_ = false;
    }
}

}  // namespace mods
