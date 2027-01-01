#pragma once

// The Hook Hub (docs/mod-system-design.md 9.2, 9.3, 9.6; mod system phase 0 step 7 in docs/mod-system-phase0.md).
//
// Hook points are the mod-facing names of the game's wrap sites (mods/sites.h). A point is a typed object defined in
// runtime/src/mods/points/<group>.cpp; subscribers attach to points, never to addresses. Six kinds fix how several
// subscribers combine (design 9.3):
//
//   EventPoint<Ctx>                  observes; all run in tier, then load order; cannot change the call
//   FilterPoint<Ctx, T>              value in, value out; chained in tier, then priority, then load order
//   PhasedFilterPoint<Ctx, R>        before(ctx) halves in chain order, the base exactly once, after(ctx, result)
//                                    halves in reverse chain order
//   VetoPoint<Ctx>                   allow / deny; all run, any deny wins, the denying owner is reported
//   ProviderPoint<Key, Ctx, R>       one provider per key: the content's owner, otherwise vanilla; another owner takes
//                                    a key only with override = true (reported; two overrides: the later wins, reported
//                                    as a conflict); vanilla() runs the provider below, or the game's code
//   ListPoint<Ctx, Entry>            add / remove / move entries of an ordered list against stable ids and anchors,
//                                    in tier, then load order
//
// There is no "around any function" kind: no point lets a subscriber skip the game's code or run it twice, except a
// provider, which is bound to a key (design 9.3).
//
// Tiers (design 9.6): Runtime (the integrated fixes of 9.6.1), Bundled (the runtime's optional features, C++ mods,
// mods/bundled.h), User (mods from mods/, phase 1). The platform tier has no subscribers: it is the OPGA_PLATFORM
// providers of mods/site_adapter.h.
//
// Sites. A wrap site with provider = "hub" in projects/opga/sites.toml gets its layers from the hub, outermost first:
//
//   1. the runtime tier's handler of an integrated fix (HookHub::AttachRuntime), at most one per site; it reaches the
//      layer under it with HookHub::Next(site);
//   2. the adapter of the hook points built on the site (HookHub::BindSite, in runtime/src/mods/points/<group>.cpp):
//      it turns the guest call into the points' contexts and runs the game's code once through Sites::Base. It is
//      linked only when one of its points has a subscriber;
//   3. the game's code (Sites::Base).
//
// HookHub::Freeze resolves every point's subscriber list to a fixed order and every bound site to its outermost layer,
// which it attaches with Sites::Attach; the hub is the only caller of Sites::Attach. A hub site left without a layer
// (no integrated fix, no subscribed point, for instance because --disable-mod turned its bundled mod off) is not
// attached: Sites::Freeze registers its entry on the game's code (the pass-through of correction B14). After the
// freeze every registration is a HookError. The translator accepts a row's provider = "hub" when its source file names
// the site in HookHub::AttachRuntime(site::<identifier>, ...) or HookHub::BindSite(site::<identifier>, ...) (or a
// direct Sites::Attach), so those calls name the site object literally.
//
// Boot order (runtime/src/mods/boot.cpp): integrated fixes (AttachRuntime), bundled mods (owners and subscriptions),
// HookHub::Freeze, Sites::Freeze, then TranslatedFunctionRegistry::Finalize and the game.

#include "mods/sites.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace mods {

enum class Tier : uint8_t { Runtime = 0, Bundled = 1, User = 2 };
enum class HookKind : uint8_t { Event, Filter, PhasedFilter, Veto, Provider, List };

const char* TierName(Tier tier);
const char* HookKindName(HookKind kind);

// A registration the hub refuses: after the freeze, by an unknown owner, a second provider of a key without override,
// a second runtime handler or adapter on one site, two points with one name ... At boot this ends the start-up (the
// mod loader of phase 1 turns a user mod's errors into report lines instead).
struct HookError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// A subscriber: an integrated fix, a bundled mod or a user mod. Made by HookHub::RegisterOwner.
struct OwnerId {
    uint32_t index = UINT32_MAX;
    bool Valid() const { return index != UINT32_MAX; }
    friend bool operator==(OwnerId a, OwnerId b) { return a.index == b.index; }
};

struct OwnerInfo {
    std::string id;     // "cheats-menu", "runtime:menu-pictures" ...
    Tier tier;
    uint32_t order;     // load order among the owners of its tier (registration order)
};

class HookPoint;

namespace HookHub {

// Owners. Ids are unique; registration order within a tier is the load order.
OwnerId RegisterOwner(std::string_view id, Tier tier);
const OwnerInfo& Owner(OwnerId owner);
OwnerId FindOwner(std::string_view id);  // invalid when there is none

// The runtime tier's handler of an integrated fix on its wrap site (design 9.6.1): one per site, provider = "hub".
// The handler calls HookHub::Next(site) to run what lies under it.
void AttachRuntime(const Site& site, SiteEntry handler, const char* handlerName);

// The adapter of the hook points built on a wrap site (provider = "hub"): one per site. Linked at the freeze when
// one of `points` has a subscriber; it calls Sites::Base(site) exactly once (or a provider decides, for a provider
// point).
void BindSite(const Site& site, SiteEntry adapter, const char* adapterName, std::initializer_list<const HookPoint*> points);

// For a runtime-tier handler: the layer under it (the site's adapter when linked, else the game's code). One load
// after the freeze; an error before it.
SiteEntry Next(const Site& site);

// Resolves the points and the sites and attaches the sites (Sites::Attach). Before Sites::Freeze; once.
void Freeze();
bool Frozen();

// Every point (registration order) and the point with a name.
std::vector<HookPoint*> Points();
HookPoint* FindPoint(std::string_view name);

// Report lines (overrides, conflicts, denials, list operations whose id or anchor was missing), in order, each once.
// Also printed to stderr with the prefix "[hub] ".
void Note(const std::string& line);
std::vector<std::string> Report();

}  // namespace HookHub

namespace detail {
// The position of a subscription in a chain: tier, then priority (lower first), then load order, then the order the
// owner subscribed in.
struct ChainOrder {
    uint8_t tier;
    int32_t priority;
    uint32_t owner;
    uint32_t sequence;
    friend bool operator<(const ChainOrder& a, const ChainOrder& b) {
        if (a.tier != b.tier) return a.tier < b.tier;
        if (a.priority != b.priority) return a.priority < b.priority;
        if (a.owner != b.owner) return a.owner < b.owner;
        return a.sequence < b.sequence;
    }
};

// Tests only: forget the owners, the sites' layers, the report and the freeze, and empty every point.
void ResetHookHubForTesting();
}  // namespace detail

// The common part of the six kinds. Points are long-lived objects (namespace scope in points/<group>.cpp) and register
// with the hub when constructed; that is before the freeze.
class HookPoint {
public:
    HookPoint(const HookPoint&) = delete;
    HookPoint& operator=(const HookPoint&) = delete;
    virtual ~HookPoint();

    const char* Name() const { return name_; }
    HookKind Kind() const { return kind_; }
    virtual size_t SubscriberCount() const = 0;
    bool HasSubscribers() const { return SubscriberCount() != 0; }
    // The owners subscribed, in chain order (after the freeze) or subscription order (before).
    virtual std::vector<OwnerId> Subscribers() const = 0;

protected:
    HookPoint(const char* name, HookKind kind);

    // Checks a subscription (the hub not frozen, a known owner) and gives its place in the chain.
    detail::ChainOrder Admit(OwnerId owner, int32_t priority) const;
    // Fails a call that comes before the freeze (the chains are not resolved yet).
    void RequireResolved() const {
        if (!resolved_) [[unlikely]] FailUnresolved();
    }
    bool resolved_ = false;

private:
    friend void HookHub::Freeze();
    friend void detail::ResetHookHubForTesting();
    virtual void Resolve() = 0;  // at the freeze: sort, fix, report
    virtual void Clear() = 0;    // tests
    [[noreturn]] void FailUnresolved() const;

    const char* name_;
    HookKind kind_;
};

namespace detail {

// Subscriptions of one point: handler and place, sorted at the freeze (stable).
template <typename Handler>
class Chain {
public:
    struct Entry {
        ChainOrder order;
        OwnerId owner;
        Handler handler;
    };
    void Add(ChainOrder order, OwnerId owner, Handler handler) {
        entries_.push_back({order, owner, std::move(handler)});
    }
    void Sort() {
        std::stable_sort(entries_.begin(), entries_.end(),
                         [](const Entry& a, const Entry& b) { return a.order < b.order; });
    }
    void Clear() { entries_.clear(); }
    const std::vector<Entry>& Entries() const { return entries_; }
    std::vector<OwnerId> Owners() const {
        std::vector<OwnerId> owners;
        owners.reserve(entries_.size());
        for (const Entry& entry : entries_) owners.push_back(entry.owner);
        return owners;
    }

private:
    std::vector<Entry> entries_;
};

// The after half of a phased filter: it sees the result, when the call has one.
template <typename Ctx, typename R>
struct PhasedAfter {
    using type = std::function<void(Ctx&, R&)>;
};
template <typename Ctx>
struct PhasedAfter<Ctx, void> {
    using type = std::function<void(Ctx&)>;
};

template <typename Key>
std::string KeyText(const Key& key) {
    if constexpr (std::is_arithmetic_v<Key>) {
        return std::to_string(key);
    } else if constexpr (std::is_convertible_v<const Key&, std::string_view>) {
        return std::string(std::string_view(key));
    } else {
        return "?";
    }
}

}  // namespace detail

// event: observes. Subscribers run in tier, then load order.
template <typename Ctx>
class EventPoint final : public HookPoint {
public:
    using Handler = std::function<void(Ctx&)>;
    explicit EventPoint(const char* name) : HookPoint(name, HookKind::Event) {}

    void Subscribe(OwnerId owner, Handler handler) { chain_.Add(Admit(owner, 0), owner, std::move(handler)); }
    void Fire(Ctx& ctx) const {
        RequireResolved();
        for (const auto& entry : chain_.Entries()) entry.handler(ctx);
    }
    size_t SubscriberCount() const override { return chain_.Entries().size(); }
    std::vector<OwnerId> Subscribers() const override { return chain_.Owners(); }

private:
    void Resolve() override { chain_.Sort(); }
    void Clear() override { chain_.Clear(); }
    detail::Chain<Handler> chain_;
};

// filter: a value in, a value out; each subscriber sees the previous one's result.
template <typename Ctx, typename T>
class FilterPoint final : public HookPoint {
public:
    using Handler = std::function<T(Ctx&, T)>;
    explicit FilterPoint(const char* name) : HookPoint(name, HookKind::Filter) {}

    void Subscribe(OwnerId owner, Handler handler, int32_t priority = 0) {
        chain_.Add(Admit(owner, priority), owner, std::move(handler));
    }
    T Apply(Ctx& ctx, T value) const {
        RequireResolved();
        for (const auto& entry : chain_.Entries()) value = entry.handler(ctx, std::move(value));
        return value;
    }
    size_t SubscriberCount() const override { return chain_.Entries().size(); }
    std::vector<OwnerId> Subscribers() const override { return chain_.Owners(); }

private:
    void Resolve() override { chain_.Sort(); }
    void Clear() override { chain_.Clear(); }
    detail::Chain<Handler> chain_;
};

// filter (phased): before(ctx) may change the call's inputs, after(ctx[, result]) its result. The base runs exactly
// once between the halves; a phased filter cannot skip it.
template <typename Ctx, typename R = void>
class PhasedFilterPoint final : public HookPoint {
public:
    using Before = std::function<void(Ctx&)>;
    using After = typename detail::PhasedAfter<Ctx, R>::type;
    explicit PhasedFilterPoint(const char* name) : HookPoint(name, HookKind::PhasedFilter) {}

    // Either half may be empty.
    void Subscribe(OwnerId owner, Before before, After after, int32_t priority = 0) {
        chain_.Add(Admit(owner, priority), owner, Halves{std::move(before), std::move(after)});
    }
    template <typename Base>
    R Run(Ctx& ctx, Base&& base) const {
        RequireResolved();
        const auto& entries = chain_.Entries();
        for (const auto& entry : entries) {
            if (entry.handler.before) entry.handler.before(ctx);
        }
        if constexpr (std::is_void_v<R>) {
            base(ctx);
            for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
                if (it->handler.after) it->handler.after(ctx);
            }
        } else {
            R result = base(ctx);
            for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
                if (it->handler.after) it->handler.after(ctx, result);
            }
            return result;
        }
    }
    size_t SubscriberCount() const override { return chain_.Entries().size(); }
    std::vector<OwnerId> Subscribers() const override { return chain_.Owners(); }

private:
    struct Halves {
        Before before;
        After after;
    };
    void Resolve() override { chain_.Sort(); }
    void Clear() override { chain_.Clear(); }
    detail::Chain<Halves> chain_;
};

// veto: allow (true) or deny (false). All subscribers run; any deny wins; each denying owner is reported once.
template <typename Ctx>
class VetoPoint final : public HookPoint {
public:
    using Handler = std::function<bool(Ctx&)>;
    explicit VetoPoint(const char* name) : HookPoint(name, HookKind::Veto) {}

    void Subscribe(OwnerId owner, Handler handler) { chain_.Add(Admit(owner, 0), owner, std::move(handler)); }
    bool Allowed(Ctx& ctx) const {
        RequireResolved();
        bool allowed = true;
        const auto& entries = chain_.Entries();
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].handler(ctx)) continue;
            allowed = false;
            if (!reported_[i].exchange(true, std::memory_order_relaxed)) {
                HookHub::Note(std::string("veto ") + Name() + ": denied by " + HookHub::Owner(entries[i].owner).id);
            }
        }
        return allowed;
    }
    size_t SubscriberCount() const override { return chain_.Entries().size(); }
    std::vector<OwnerId> Subscribers() const override { return chain_.Owners(); }

private:
    void Resolve() override {
        chain_.Sort();
        reported_ = std::make_unique<std::atomic<bool>[]>(chain_.Entries().size());
    }
    void Clear() override {
        chain_.Clear();
        reported_.reset();
    }
    detail::Chain<Handler> chain_;
    std::unique_ptr<std::atomic<bool>[]> reported_;  // a denial of each subscriber is reported once
};

// provider: decides for one key. The first owner to provide a key without override owns it (the content's owner);
// another owner needs override = true. With overrides the chain is the winning override (the last in tier, then load
// order), then the owner's provider; vanilla() runs the next one, and after the last the game's code.
template <typename Key, typename Ctx, typename R = void>
class ProviderPoint final : public HookPoint {
public:
    class Vanilla;
    using Base = std::function<R(Ctx&)>;
    using Handler = std::function<R(Ctx&, const Vanilla&)>;

    class Vanilla {
    public:
        R operator()(Ctx& ctx) const {
            if (next_ < chain_->size()) {
                const Vanilla below(chain_, next_ + 1, base_);
                return (*chain_)[next_].handler(ctx, below);
            }
            return (*base_)(ctx);
        }

    private:
        friend class ProviderPoint;
        struct Link {
            OwnerId owner;
            Handler handler;
        };
        Vanilla(const std::vector<Link>* chain, size_t next, const Base* base) : chain_(chain), next_(next), base_(base) {}
        const std::vector<Link>* chain_;
        size_t next_;
        const Base* base_;
    };

    explicit ProviderPoint(const char* name) : HookPoint(name, HookKind::Provider) {}

    void Provide(OwnerId owner, Key key, Handler handler, bool override = false) {
        const detail::ChainOrder order = Admit(owner, 0);
        Claims& claims = keys_[key];
        if (!override) {
            if (claims.owner.handler) {
                throw HookError(std::string("provider ") + Name() + " key " + detail::KeyText(key) + ": " +
                                HookHub::Owner(owner).id + " provides it without override = true, but " +
                                HookHub::Owner(claims.owner.owner).id + " already provides it");
            }
            claims.owner = {order, owner, std::move(handler)};
            return;
        }
        claims.overrides.push_back({order, owner, std::move(handler)});
    }

    // Whether a provider holds the key (after the freeze).
    bool Provided(const Key& key) const {
        RequireResolved();
        return resolved_keys_.find(key) != resolved_keys_.end();
    }
    // The keys a provider holds (after the freeze), in key order (phase 5 step 3: the stage slot writer installs a thunk
    // per provided stage).
    std::vector<Key> Keys() const {
        RequireResolved();
        std::vector<Key> keys;
        for (const auto& [key, chain] : resolved_keys_) keys.push_back(key);
        return keys;
    }
    // The owner whose provider runs first for the key, or an invalid id (vanilla).
    OwnerId Holder(const Key& key) const {
        RequireResolved();
        const auto it = resolved_keys_.find(key);
        return it == resolved_keys_.end() ? OwnerId{} : it->second.front().owner;
    }
    // Runs the key's chain; without a provider, `base` (the game's code).
    R Call(const Key& key, Ctx& ctx, const Base& base) const {
        RequireResolved();
        const auto it = resolved_keys_.find(key);
        if (it == resolved_keys_.end()) return base(ctx);
        const Vanilla top(&it->second, 0, &base);
        return top(ctx);
    }

    size_t SubscriberCount() const override {
        size_t count = 0;
        for (const auto& [key, claims] : keys_) count += (claims.owner.handler ? 1 : 0) + claims.overrides.size();
        return count;
    }
    std::vector<OwnerId> Subscribers() const override {
        std::vector<OwnerId> owners;
        for (const auto& [key, claims] : keys_) {
            if (claims.owner.handler) owners.push_back(claims.owner.owner);
            for (const auto& claim : claims.overrides) owners.push_back(claim.owner);
        }
        return owners;
    }

private:
    struct Claim {
        detail::ChainOrder order{};
        OwnerId owner;
        Handler handler;
    };
    struct Claims {
        Claim owner;
        std::vector<Claim> overrides;
    };
    using Link = typename Vanilla::Link;

    void Resolve() override {
        resolved_keys_.clear();
        for (auto& [key, claims] : keys_) {
            std::vector<Link> chain;
            if (!claims.overrides.empty()) {
                std::stable_sort(claims.overrides.begin(), claims.overrides.end(),
                                 [](const Claim& a, const Claim& b) { return a.order < b.order; });
                const Claim& winner = claims.overrides.back();
                const std::string where = std::string("provider ") + Name() + " key " + detail::KeyText(key) + ": ";
                const std::string holder =
                    claims.owner.handler ? HookHub::Owner(claims.owner.owner).id : std::string("vanilla");
                HookHub::Note(where + HookHub::Owner(winner.owner).id + " overrides " + holder);
                for (size_t i = 0; i + 1 < claims.overrides.size(); ++i) {
                    HookHub::Note(where + "conflict: " + HookHub::Owner(claims.overrides[i].owner).id + " and " +
                                  HookHub::Owner(winner.owner).id + " both override it; " +
                                  HookHub::Owner(winner.owner).id + " (later) wins");
                }
                chain.push_back({winner.owner, winner.handler});
            }
            if (claims.owner.handler) chain.push_back({claims.owner.owner, claims.owner.handler});
            if (!chain.empty()) resolved_keys_.emplace(key, std::move(chain));
        }
    }
    void Clear() override {
        keys_.clear();
        resolved_keys_.clear();
    }

    std::map<Key, Claims> keys_;
    std::map<Key, std::vector<Link>> resolved_keys_;
};

// Where a list operation puts an entry: at the start or the end, or before / after the entry with a stable id.
struct Anchor {
    enum class Where : uint8_t { Start, End, Before, After };
    Where where = Where::End;
    std::string id;
    static Anchor Start() { return {Where::Start, {}}; }
    static Anchor End() { return {Where::End, {}}; }
    static Anchor Before(std::string id) { return {Where::Before, std::move(id)}; }
    static Anchor After(std::string id) { return {Where::After, std::move(id)}; }
};

// list: add, remove and move entries of an ordered list with stable ids. Each subscriber edits the list as the
// previous ones left it (tier, then load order). A missing anchor appends at the end, a missing id or a repeated one
// is refused; each is reported once.
template <typename Ctx, typename Entry>
class ListPoint final : public HookPoint {
public:
    struct Item {
        std::string id;
        Entry entry;
    };

    class Edit {
    public:
        const std::vector<Item>& Items() const { return *items_; }
        bool Contains(std::string_view id) const { return Find(id) != items_->size(); }

        bool Add(std::string id, Entry entry, const Anchor& anchor = Anchor::End()) {
            if (Contains(id)) {
                Report("adds '" + id + "', which is already in the list");
                return false;
            }
            const size_t at = Position(anchor, id);
            items_->insert(items_->begin() + static_cast<std::ptrdiff_t>(at), Item{std::move(id), std::move(entry)});
            return true;
        }
        bool Remove(std::string_view id) {
            const size_t index = Find(id);
            if (index == items_->size()) {
                Report("removes '" + std::string(id) + "', which is not in the list");
                return false;
            }
            items_->erase(items_->begin() + static_cast<std::ptrdiff_t>(index));
            return true;
        }
        bool Move(std::string_view id, const Anchor& anchor) {
            const size_t index = Find(id);
            if (index == items_->size()) {
                Report("moves '" + std::string(id) + "', which is not in the list");
                return false;
            }
            Item item = std::move((*items_)[index]);
            items_->erase(items_->begin() + static_cast<std::ptrdiff_t>(index));
            const size_t at = Position(anchor, item.id);
            items_->insert(items_->begin() + static_cast<std::ptrdiff_t>(at), std::move(item));
            return true;
        }

    private:
        friend class ListPoint;
        Edit(const ListPoint* point, OwnerId owner, std::vector<Item>* items) : point_(point), owner_(owner), items_(items) {}
        size_t Find(std::string_view id) const {
            for (size_t i = 0; i < items_->size(); ++i) {
                if ((*items_)[i].id == id) return i;
            }
            return items_->size();
        }
        size_t Position(const Anchor& anchor, const std::string& id) const {
            switch (anchor.where) {
            case Anchor::Where::Start: return 0;
            case Anchor::Where::End: return items_->size();
            case Anchor::Where::Before:
            case Anchor::Where::After: {
                const size_t at = Find(anchor.id);
                if (at == items_->size()) {
                    Report("places '" + id + "' at '" + anchor.id + "', which is not in the list; appended");
                    return items_->size();
                }
                return anchor.where == Anchor::Where::Before ? at : at + 1;
            }
            }
            return items_->size();
        }
        void Report(const std::string& what) const {
            HookHub::Note(std::string("list ") + point_->Name() + ": " + HookHub::Owner(owner_).id + " " + what);
        }
        const ListPoint* point_;
        OwnerId owner_;
        std::vector<Item>* items_;
    };

    using Handler = std::function<void(Ctx&, Edit&)>;
    explicit ListPoint(const char* name) : HookPoint(name, HookKind::List) {}

    void Subscribe(OwnerId owner, Handler handler) { chain_.Add(Admit(owner, 0), owner, std::move(handler)); }
    void Apply(Ctx& ctx, std::vector<Item>& items) const {
        RequireResolved();
        for (const auto& entry : chain_.Entries()) {
            Edit edit(this, entry.owner, &items);
            entry.handler(ctx, edit);
        }
    }
    size_t SubscriberCount() const override { return chain_.Entries().size(); }
    std::vector<OwnerId> Subscribers() const override { return chain_.Owners(); }

private:
    void Resolve() override { chain_.Sort(); }
    void Clear() override { chain_.Clear(); }
    detail::Chain<Handler> chain_;
};

}  // namespace mods
