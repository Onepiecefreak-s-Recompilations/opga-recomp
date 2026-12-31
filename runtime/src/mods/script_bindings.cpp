// The registry of script bindings (runtime/include/mods/script_bindings.h; docs/mod-system-phase3.md F6, step 5).
// No Luau here: the groups of runtime/src/mods/points register their bindings through it, the script API reads them.
#include "mods/script_bindings.h"

#include <cstdio>
#include <memory>

namespace mods::scripts::bindings {
namespace {

std::vector<std::unique_ptr<Binding>>& BindingRegistry() {
    static std::vector<std::unique_ptr<Binding>> registry;
    return registry;
}

CallbackRunner& BindingCallbackRunner() {
    static CallbackRunner runner;
    return runner;
}

}  // namespace

const char* ValueTypeName(ValueType type) {
    switch (type) {
    case ValueType::Nil: return "nil";
    case ValueType::Boolean: return "boolean";
    case ValueType::Integer: return "integer";
    case ValueType::Number: return "number";
    case ValueType::String: return "string";
    case ValueType::Record: return "record";
    }
    return "?";
}

ValueType TypeOf(const Value& value) {
    switch (value.index()) {
    case 1: return ValueType::Boolean;
    case 2: return ValueType::Integer;
    case 3: return ValueType::Number;
    case 4: return ValueType::String;
    case 5: return ValueType::Record;
    default: return ValueType::Nil;
    }
}

std::string Describe(const Value& value) {
    switch (value.index()) {
    case 1: return std::get<bool>(value) ? "true" : "false";
    case 2: return std::to_string(std::get<int64_t>(value));
    case 3: {
        char text[48];
        std::snprintf(text, sizeof text, "%g", std::get<double>(value));
        return text;
    }
    case 4: return "\"" + std::get<std::string>(value) + "\"";
    case 5: {
        std::string text = "{";
        for (const auto& [name, field] : std::get<Record>(value).fields) {
            text += (text.size() > 1 ? ", " : "") + name + " = " + std::to_string(field);
        }
        return text + "}";
    }
    default: return "nil";
    }
}

ValueCheck IntegerRange(int64_t min, int64_t max, std::string what) {
    return [min, max, what = std::move(what)](const Value& value, std::string* why) {
        if (!std::holds_alternative<int64_t>(value)) return true;
        const int64_t v = std::get<int64_t>(value);
        if (v >= min && v <= max) return true;
        if (why) {
            const std::string range = "out of range (" + std::to_string(min) + " to " + std::to_string(max) + ")";
            *why = std::to_string(v) + ", which is " + (what.empty() ? range : "not " + what);
        }
        return false;
    };
}

void Register(Binding binding, SiteThread thread) {
    if (thread != SiteThread::Game) {
        throw HookError("script binding " + binding.name +
                        ": only points of the game thread can be bound for scripts (design 9.7, F6)");
    }
    if (!binding.subscribe) throw HookError("script binding " + binding.name + " has no subscribe function");
    auto& registry = BindingRegistry();
    for (auto& existing : registry) {
        if (existing->name == binding.name) {
            *existing = std::move(binding);
            return;
        }
    }
    registry.push_back(std::make_unique<Binding>(std::move(binding)));
}

const Binding* Find(std::string_view name) {
    for (const auto& binding : BindingRegistry()) {
        if (binding->name == name) return binding.get();
    }
    return nullptr;
}

std::vector<const Binding*> All() {
    std::vector<const Binding*> all;
    for (const auto& binding : BindingRegistry()) all.push_back(binding.get());
    return all;
}

void SetCallbackRunner(CallbackRunner runner) { BindingCallbackRunner() = std::move(runner); }

bool RunCallback(int64_t callback, const std::string& what) {
    const CallbackRunner& runner = BindingCallbackRunner();
    return runner ? runner(callback, what) : false;
}

void detail::ResetBindingsForTesting() { BindingRegistry().clear(); }

}  // namespace mods::scripts::bindings
