#pragma once

// Script bindings: the opt-in layer that makes a C++ hook point visible to Luau (docs/mod-system-phase3.md F6 and
// step 5; design 9.3, 10.3). A point is visible to scripts only when its group registers a binding here, from its Bind
// function (runtime/src/mods/points/<group>.cpp): the point's name and kind (from the point), the fields of its context
// (name, value type, read-only or writable, how each is read from and written to the C++ context), the value type of a
// filter's value or a provider's / phased filter's result, the key type of a provider, and for a list whether scripts
// may add entries. Scripts never see the CpuContext a phase-0 context carries (correction B3): only the fields.
//
// This header has no Luau in it: a group includes it and stays testable without the VM. The script API
// (mods/script_api.h, runtime/src/mods/script_api.cpp) implements Subscriber and turns fields into Luau values.
//
//   bindings::Register(bindings::Event(scene::change, {
//       bindings::ReadOnly("branch", &scene::Result::branch),
//       bindings::Computed<scene::Result>("to", ValueType::Record, [](const scene::Result& c) { ... }),
//   }));
//
// The kinds (design 9.3), as a script subscribes to them (script_api.h):
//   Event         handler(ctx)                    may write writable fields; the return value is ignored
//   Filter        handler(ctx, value) -> value    nil keeps the value; chained by tier, priority, load order
//   PhasedFilter  { before = f(ctx), after = g(ctx[, result]) -> result }   before may write writable fields
//   Veto          handler(ctx) -> false denies    true or nil allows
//   Provider      handler(ctx, vanilla) -> result one per key; another mod's key only with override = true
//   List          handler(ctx, list)              list:remove(id), list:move(id, anchor), list:add(id, entry, anchor)
//
// Threads (design 9.7): only points of the game thread can be bound; Register refuses another thread.

#include "mods/hook_hub.h"
#include "mods/sites.h"

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace mods::scripts::bindings {

// The API version the bindings of this runtime belong to (design 15: a minor release adds points and fields).
inline constexpr int kApiMinor = 0;

enum class ValueType : uint8_t { Nil, Boolean, Integer, Number, String, Record };
const char* ValueTypeName(ValueType type);  // "nil", "boolean", "integer", "number", "string", "record"

// A record: named integers, shown to scripts as a read-only table ({ type = 3, sub = 1, arg = 0 }).
struct Record {
    std::vector<std::pair<std::string, int64_t>> fields;
    friend bool operator==(const Record& a, const Record& b) { return a.fields == b.fields; }
};

using Value = std::variant<std::monostate, bool, int64_t, double, std::string, Record>;
ValueType TypeOf(const Value& value);
// "nil", "true", "42", "0.5", "\"text\"", "{type = 3, sub = 1}" (logs and tests).
std::string Describe(const Value& value);

// The value type of a C++ type a field, value or key may have.
template <typename T>
constexpr ValueType TypeFor() {
    if constexpr (std::is_same_v<T, bool>) return ValueType::Boolean;
    else if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) return ValueType::Integer;
    else if constexpr (std::is_floating_point_v<T>) return ValueType::Number;
    else if constexpr (std::is_convertible_v<T, std::string>) return ValueType::String;
    else if constexpr (std::is_same_v<T, Record>) return ValueType::Record;
    else if constexpr (std::is_void_v<T>) return ValueType::Nil;
    else static_assert(sizeof(T) == 0, "no script value type for this C++ type");
}

template <typename T>
Value ToValue(const T& value) {
    if constexpr (std::is_same_v<T, bool>) return Value(value);
    else if constexpr (std::is_enum_v<T>) return Value(static_cast<int64_t>(value));
    else if constexpr (std::is_integral_v<T>) return Value(static_cast<int64_t>(value));
    else if constexpr (std::is_floating_point_v<T>) return Value(static_cast<double>(value));
    else if constexpr (std::is_same_v<T, Record>) return Value(value);
    else return Value(std::string(value));
}

// Converts a script value to T: an integer must fit T, a number may be given as an integer. False (and `why`) when it
// does not fit; `out` is unchanged then.
template <typename T>
bool FromValue(const Value& value, T& out, std::string* why = nullptr) {
    auto fail = [&](const std::string& text) {
        if (why) *why = text;
        return false;
    };
    if constexpr (std::is_same_v<T, bool>) {
        if (!std::holds_alternative<bool>(value)) return fail("a boolean was expected, got " + Describe(value));
        out = std::get<bool>(value);
        return true;
    } else if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
        if (!std::holds_alternative<int64_t>(value)) return fail("an integer was expected, got " + Describe(value));
        using U = std::conditional_t<std::is_enum_v<T>, std::underlying_type<T>, std::type_identity<T>>;
        using I = typename U::type;
        const int64_t v = std::get<int64_t>(value);
        if constexpr (std::is_signed_v<I>) {
            if (v < static_cast<int64_t>(std::numeric_limits<I>::min()) ||
                v > static_cast<int64_t>(std::numeric_limits<I>::max())) {
                return fail(std::to_string(v) + " is out of range");
            }
        } else {
            if (v < 0 || static_cast<uint64_t>(v) > static_cast<uint64_t>(std::numeric_limits<I>::max())) {
                return fail(std::to_string(v) + " is out of range");
            }
        }
        out = static_cast<T>(static_cast<I>(v));
        return true;
    } else if constexpr (std::is_floating_point_v<T>) {
        if (std::holds_alternative<double>(value)) out = static_cast<T>(std::get<double>(value));
        else if (std::holds_alternative<int64_t>(value)) out = static_cast<T>(std::get<int64_t>(value));
        else return fail("a number was expected, got " + Describe(value));
        return true;
    } else if constexpr (std::is_same_v<T, Record>) {
        if (!std::holds_alternative<Record>(value)) return fail("a record was expected, got " + Describe(value));
        out = std::get<Record>(value);
        return true;
    } else {
        if (!std::holds_alternative<std::string>(value)) return fail("a string was expected, got " + Describe(value));
        out = std::get<std::string>(value);
        return true;
    }
}

// One field of a context. `get` reads it from the C++ context; `set` (writable fields only) writes a value of `type`
// (the API has checked the type; `set` may refuse a value out of range, with `why`).
struct Field {
    std::string name;
    ValueType type = ValueType::Nil;
    bool writable = false;
    std::function<Value(const void* ctx)> get;
    std::function<bool(void* ctx, const Value& value, std::string* why)> set;
};

template <typename Ctx, typename M>
Field ReadOnly(std::string name, M Ctx::*member) {
    Field field{std::move(name), TypeFor<M>(), false, nullptr, nullptr};
    field.get = [member](const void* ctx) { return ToValue(static_cast<const Ctx*>(ctx)->*member); };
    return field;
}

template <typename Ctx, typename M>
Field Writable(std::string name, M Ctx::*member) {
    Field field = ReadOnly(std::move(name), member);
    field.writable = true;
    field.set = [member](void* ctx, const Value& value, std::string* why) {
        M converted{};
        if (!FromValue(value, converted, why)) return false;
        static_cast<Ctx*>(ctx)->*member = converted;
        return true;
    };
    return field;
}

// A writable integer field that takes only min..max: a write out of the range is the script's error ("<v> is out of
// range (min to max)").
template <typename Ctx, typename M>
Field Writable(std::string name, M Ctx::*member, int64_t min, int64_t max) {
    static_assert(std::is_integral_v<M>, "a ranged field is an integer");
    Field field = Writable(std::move(name), member);
    field.set = [member, min, max](void* ctx, const Value& value, std::string* why) {
        if (std::holds_alternative<int64_t>(value)) {
            const int64_t v = std::get<int64_t>(value);
            if (v < min || v > max) {
                if (why) {
                    *why = std::to_string(v) + " is out of range (" + std::to_string(min) + " to " + std::to_string(max) +
                           ")";
                }
                return false;
            }
        }
        M converted{};
        if (!FromValue(value, converted, why)) return false;
        static_cast<Ctx*>(ctx)->*member = converted;
        return true;
    };
    return field;
}

// A read-only field computed from the context (nil when the getter returns std::monostate).
template <typename Ctx>
Field Computed(std::string name, ValueType type, std::function<Value(const Ctx&)> get) {
    Field field{std::move(name), type, false, nullptr, nullptr};
    field.get = [get = std::move(get)](const void* ctx) { return get(*static_cast<const Ctx*>(ctx)); };
    return field;
}

// A list as a script edits it (ListPoint::Edit behind it).
class ListAccess {
public:
    virtual ~ListAccess() = default;
    virtual std::vector<std::string> Ids() const = 0;
    virtual bool Contains(std::string_view id) const = 0;
    virtual bool Remove(std::string_view id) = 0;
    virtual bool Move(std::string_view id, const Anchor& anchor) = 0;
    // False with `why` when the binding refuses adds or the entry value; the hub reports a repeated id.
    virtual bool Add(std::string id, const Value& entry, const Anchor& anchor, std::string* why) = 0;
};

// A script subscription, as the binding's typed handler calls it (implemented by the script API). Each call passes
// through when the mod's scripts are stopped: an event does nothing, a filter returns `value`, a before / after half
// changes nothing, a veto allows, a provider runs `vanilla`, a list makes no edit.
class Subscriber {
public:
    virtual ~Subscriber() = default;
    virtual void Event(void* ctx) = 0;
    virtual Value Filter(void* ctx, Value value) = 0;
    virtual void Before(void* ctx) = 0;
    // `result` is null for a call without a result (R = void); the half may replace *result.
    virtual void After(void* ctx, Value* result) = 0;
    virtual bool Veto(void* ctx) = 0;
    virtual Value Provide(void* ctx, const std::function<Value()>& vanilla) = 0;
    virtual void List(void* ctx, ListAccess& list) = 0;
};

// What opga.hook.* asks of a binding.
struct SubscribeRequest {
    OwnerId owner;
    std::shared_ptr<Subscriber> subscriber;
    int32_t priority = 0;    // filters (and phased filters)
    bool before = false;     // phased: which halves the script gave
    bool after = false;
    Value key;               // provider
    bool override = false;   // provider
};

// A check of the value a script returns from a filter, an after half or a provider, beyond its type (phase 3 step 8):
// false with `why`, which completes "<point> returned <why>"; the script's error.
using ValueCheck = std::function<bool(const Value& value, std::string* why)>;
// Integers min..max: "<v>, which is out of range (min to max)", or with `what` "<v>, which is not <what>".
ValueCheck IntegerRange(int64_t min, int64_t max, std::string what = {});

struct Binding {
    std::string name;
    HookKind kind = HookKind::Event;
    std::vector<Field> fields;
    ValueType value = ValueType::Nil;  // filter: the value; phased filter / provider: the result (Nil: none)
    ValueType key = ValueType::Nil;    // provider
    bool listAdds = false;             // list: whether scripts may add entries
    std::string addRefusal;            // list: why an add is refused when listAdds is false
    ValueCheck check;                  // filter / phased filter / provider: a script's value must pass it (or none)
    // A string a script returns in place of an integer value (phase 3 step 10: stage.music takes a sound cue id): the
    // value it stands for, or false with `why` (the script's error). `mod` is the script's mod (a cue without "<mod>:" is
    // its own). Unset: a string is the wrong type.
    std::function<bool(const std::string& mod, const std::string& text, Value& out, std::string* why)> fromString;
    // Provider without a result (phase 5 step 3, stage.load / init / exit): a script that returns without calling
    // vanilla() is the script's error (its mod's scripts stop and the game's code runs).
    bool vanillaRequired = false;
    std::string since = "1." + std::to_string(kApiMinor);  // the API version that added it (design 15)
    // Subscribes on the typed point. False (and `why`) when the request does not fit (a key of the wrong type); a
    // HookError of the hub (after the freeze, a second provider of a key) passes through.
    std::function<bool(const SubscribeRequest& request, std::string* why)> subscribe;

    const Field* FindField(std::string_view field) const {
        for (const Field& f : fields) {
            if (f.name == field) return &f;
        }
        return nullptr;
    }
};

// Registers a binding; a second one with the same name replaces it (the groups bind again in every test boot). A
// point of another thread than the game's is a HookError (F6).
void Register(Binding binding, SiteThread thread = SiteThread::Game);
const Binding* Find(std::string_view name);
std::vector<const Binding*> All();  // in registration order

// Script functions kept for later (phase 3 step 9): a list entry a script gives as a table ({ label = picture,
// on_select = fn }) reaches the binding's adder as a Record whose function fields are callback ids (the script API keeps
// the function; ids start at 1, the same function of a VM keeps its id) and whose picture or string fields are text
// service picture ids. A group runs a callback later, on the game fiber, with RunCallback: false when no runner is set,
// the id is unknown, or the mod's scripts are stopped (F5: nothing runs then). `what` names the call in the report and
// in budget errors ("menu.pause item 'x' on_select"). api::Install sets the runner.
using CallbackRunner = std::function<bool(int64_t callback, const std::string& what)>;
void SetCallbackRunner(CallbackRunner runner);
bool RunCallback(int64_t callback, const std::string& what);

namespace detail {
void ResetBindingsForTesting();

template <typename Ctx, typename Entry>
class ListAccessOf final : public ListAccess {
public:
    using Edit = typename ListPoint<Ctx, Entry>::Edit;
    using Adder = std::function<std::optional<Entry>(const Value&, std::string*)>;
    ListAccessOf(Edit& edit, const Adder* adder, const std::string* refusal)
        : edit_(edit), adder_(adder), refusal_(refusal) {}
    std::vector<std::string> Ids() const override {
        std::vector<std::string> ids;
        for (const auto& item : edit_.Items()) ids.push_back(item.id);
        return ids;
    }
    bool Contains(std::string_view id) const override { return edit_.Contains(id); }
    bool Remove(std::string_view id) override { return edit_.Remove(id); }
    bool Move(std::string_view id, const Anchor& anchor) override { return edit_.Move(id, anchor); }
    bool Add(std::string id, const Value& entry, const Anchor& anchor, std::string* why) override {
        if (adder_ == nullptr || !*adder_) {
            if (why) *why = *refusal_;
            return false;
        }
        std::optional<Entry> made = (*adder_)(entry, why);
        if (!made) return false;
        if (!edit_.Add(std::move(id), std::move(*made), anchor)) {
            if (why) *why = "the id is already in the list";
            return false;
        }
        return true;
    }

private:
    Edit& edit_;
    const Adder* adder_;
    const std::string* refusal_;
};
}  // namespace detail

template <typename Ctx>
Binding Event(EventPoint<Ctx>& point, std::vector<Field> fields) {
    Binding binding{point.Name(), HookKind::Event, std::move(fields)};
    binding.subscribe = [&point](const SubscribeRequest& request, std::string*) {
        std::shared_ptr<Subscriber> sub = request.subscriber;
        point.Subscribe(request.owner, [sub](Ctx& ctx) { sub->Event(&ctx); });
        return true;
    };
    return binding;
}

template <typename Ctx, typename T>
Binding Filter(FilterPoint<Ctx, T>& point, std::vector<Field> fields) {
    Binding binding{point.Name(), HookKind::Filter, std::move(fields), TypeFor<T>()};
    binding.subscribe = [&point](const SubscribeRequest& request, std::string*) {
        std::shared_ptr<Subscriber> sub = request.subscriber;
        point.Subscribe(request.owner, [sub](Ctx& ctx, T value) {
            const Value out = sub->Filter(&ctx, ToValue(value));
            T result = value;
            return FromValue(out, result) ? result : value;
        }, request.priority);
        return true;
    };
    return binding;
}

template <typename Ctx, typename R>
Binding Phased(PhasedFilterPoint<Ctx, R>& point, std::vector<Field> fields) {
    Binding binding{point.Name(), HookKind::PhasedFilter, std::move(fields), TypeFor<R>()};
    binding.subscribe = [&point](const SubscribeRequest& request, std::string*) {
        std::shared_ptr<Subscriber> sub = request.subscriber;
        typename PhasedFilterPoint<Ctx, R>::Before before;
        typename PhasedFilterPoint<Ctx, R>::After after;
        if (request.before) before = [sub](Ctx& ctx) { sub->Before(&ctx); };
        if (request.after) {
            if constexpr (std::is_void_v<R>) {
                after = [sub](Ctx& ctx) { sub->After(&ctx, nullptr); };
            } else {
                after = [sub](Ctx& ctx, R& result) {
                    Value value = ToValue(result);
                    sub->After(&ctx, &value);
                    R changed = result;
                    if (FromValue(value, changed)) result = changed;
                };
            }
        }
        point.Subscribe(request.owner, std::move(before), std::move(after), request.priority);
        return true;
    };
    return binding;
}

template <typename Ctx>
Binding Veto(VetoPoint<Ctx>& point, std::vector<Field> fields) {
    Binding binding{point.Name(), HookKind::Veto, std::move(fields)};
    binding.subscribe = [&point](const SubscribeRequest& request, std::string*) {
        std::shared_ptr<Subscriber> sub = request.subscriber;
        point.Subscribe(request.owner, [sub](Ctx& ctx) { return sub->Veto(&ctx); });
        return true;
    };
    return binding;
}

template <typename Key, typename Ctx, typename R>
Binding Provider(ProviderPoint<Key, Ctx, R>& point, std::vector<Field> fields) {
    Binding binding{point.Name(), HookKind::Provider, std::move(fields), TypeFor<R>(), TypeFor<Key>()};
    binding.subscribe = [&point](const SubscribeRequest& request, std::string* why) {
        Key key{};
        if (!FromValue(request.key, key, why)) return false;
        std::shared_ptr<Subscriber> sub = request.subscriber;
        using Vanilla = typename ProviderPoint<Key, Ctx, R>::Vanilla;
        point.Provide(request.owner, key, [sub](Ctx& ctx, const Vanilla& vanilla) -> R {
            if constexpr (std::is_void_v<R>) {
                sub->Provide(&ctx, [&] {
                    vanilla(ctx);
                    return Value{};
                });
            } else {
                std::optional<R> below;
                const Value out = sub->Provide(&ctx, [&] {
                    below = vanilla(ctx);
                    return ToValue(*below);
                });
                R result{};
                if (FromValue(out, result)) return result;
                return below ? *below : vanilla(ctx);
            }
        }, request.override);
        return true;
    };
    return binding;
}

// A list: `adder` turns a script's entry value into an Entry (empty: scripts may not add, `refusal` says why; F14).
template <typename Ctx, typename Entry>
Binding List(ListPoint<Ctx, Entry>& point, std::vector<Field> fields,
             std::function<std::optional<Entry>(const Value&, std::string*)> adder = {},
             std::string refusal = "scripts cannot add entries to this list") {
    Binding binding{point.Name(), HookKind::List, std::move(fields)};
    binding.listAdds = static_cast<bool>(adder);
    binding.addRefusal = refusal;
    auto shared = std::make_shared<std::pair<typename detail::ListAccessOf<Ctx, Entry>::Adder, std::string>>(
        std::move(adder), std::move(refusal));
    binding.subscribe = [&point, shared](const SubscribeRequest& request, std::string*) {
        std::shared_ptr<Subscriber> sub = request.subscriber;
        point.Subscribe(request.owner, [sub, shared](Ctx& ctx, typename ListPoint<Ctx, Entry>::Edit& edit) {
            detail::ListAccessOf<Ctx, Entry> access(edit, &shared->first, &shared->second);
            sub->List(&ctx, access);
        });
        return true;
    };
    return binding;
}

}  // namespace mods::scripts::bindings
