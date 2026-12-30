// The registry of bundled mods (runtime/include/mods/bundled.h, docs/mod-system-phase0.md step 8): the OPGA_BUNDLED_MOD
// lines, which of them are on, and their owners and subscriptions at boot.
#include "mods/bundled.h"

#include <algorithm>
#include <cstdio>
#include <mutex>
#include <string>

namespace mods {
namespace {

struct BundledState {
    std::mutex mutex;
    std::vector<const BundledMod*> mods;  // as registered (static construction order)
    std::vector<std::string> enabled;
    bool subscribed = false;
};

BundledState& State() {
    static BundledState state;
    return state;
}

bool ValidId(std::string_view id) {
    if (id.empty()) return false;
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

std::string Join(const std::vector<std::string>& ids) {
    std::string text;
    for (const auto& id : ids) text += (text.empty() ? "" : ", ") + id;
    return text.empty() ? "none" : text;
}

}  // namespace

void detail::RegisterBundledMod(const BundledMod* mod) {
    auto& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.mods.push_back(mod);
}

std::vector<const BundledMod*> bundled::All() {
    auto& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    std::vector<const BundledMod*> mods = state.mods;
    std::sort(mods.begin(), mods.end(), [](const BundledMod* a, const BundledMod* b) {
        return std::string_view(a->id) < std::string_view(b->id);
    });
    return mods;
}

const BundledMod* bundled::Find(std::string_view id) {
    for (const BundledMod* mod : All()) {
        if (id == mod->id) return mod;
    }
    return nullptr;
}

bundled::Selection bundled::Subscribe(const std::vector<std::string>& disabled) {
    const std::vector<const BundledMod*> mods = All();
    for (size_t i = 0; i < mods.size(); ++i) {
        if (!ValidId(mods[i]->id)) {
            throw HookError(std::string("bundled mod '") + mods[i]->id + "': an id is [a-z0-9-]");
        }
        if (mods[i]->subscribe == nullptr) {
            throw HookError(std::string("bundled mod ") + mods[i]->id + " has no subscribe function");
        }
        if (i > 0 && std::string_view(mods[i - 1]->id) == mods[i]->id) {
            throw HookError(std::string("bundled mod ") + mods[i]->id + " is declared twice (OPGA_BUNDLED_MOD)");
        }
    }
    {
        auto& state = State();
        std::lock_guard<std::mutex> lock(state.mutex);
        if (state.subscribed) throw HookError("bundled mods subscribed twice");
        state.subscribed = true;
    }

    Selection selection;
    for (const auto& id : disabled) {
        if (Find(id) == nullptr && std::find(selection.unknown.begin(), selection.unknown.end(), id) == selection.unknown.end()) {
            selection.unknown.push_back(id);
        }
    }
    for (const BundledMod* mod : mods) {
        if (std::find(disabled.begin(), disabled.end(), mod->id) != disabled.end()) {
            selection.disabled.push_back(mod->id);
            continue;
        }
        const OwnerId owner = HookHub::RegisterOwner(mod->id, Tier::Bundled);
        mod->subscribe(owner);
        selection.enabled.push_back(mod->id);
    }
    {
        auto& state = State();
        std::lock_guard<std::mutex> lock(state.mutex);
        state.enabled = selection.enabled;
    }
    std::fprintf(stderr, "[mods] bundled mods: %zu on (%s), %zu off (%s)\n", selection.enabled.size(),
                 Join(selection.enabled).c_str(), selection.disabled.size(), Join(selection.disabled).c_str());
    for (const auto& id : selection.unknown) {
        std::fprintf(stderr, "[mods] '%s' in [mods] disabled / --disable-mod names no bundled mod; ignored\n", id.c_str());
    }
    return selection;
}

bool bundled::Enabled(std::string_view id) {
    auto& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    return std::find(state.enabled.begin(), state.enabled.end(), id) != state.enabled.end();
}

void detail::ResetBundledModsForTesting() {
    auto& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.enabled.clear();
    state.subscribed = false;
}

}  // namespace mods
