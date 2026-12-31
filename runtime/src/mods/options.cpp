// User mod options (mods/options.h): options.toml, the checks of a value and the live store.
#include "mods/options.h"

#include <toml.hpp>

#include <algorithm>
#include <fstream>
#include <limits>
#include <sstream>
#include <system_error>

namespace mods::options {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) {
    return line > 0 ? shown + ":" + std::to_string(line) : shown;
}

template <typename T>
const char* TomlTypeName(const T& value) {
    if (value.is_boolean()) return "a bool";
    if (value.is_integer()) return "an integer";
    if (value.is_floating()) return "a float";
    if (value.is_string()) return "a string";
    if (value.is_array()) return "an array";
    if (value.is_table()) return "a table";
    return "a date or time";
}

const char* ValueTypeName(OptionType type) {
    switch (type) {
    case OptionType::Bool: return "a bool";
    case OptionType::Int: return "an integer";
    case OptionType::Choice:
    case OptionType::String: return "a string";
    }
    return "a value";
}

bool ValidKey(std::string_view key) {
    if (key.empty() || key.size() > kMaxKeyLength) return false;
    return std::all_of(key.begin(), key.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

// A TOML value as an option's value; nullopt when its type does not fit.
template <typename T>
std::optional<Value> FromToml(const T& value, OptionType type) {
    switch (type) {
    case OptionType::Bool:
        if (value.is_boolean()) return Value(value.as_boolean());
        break;
    case OptionType::Int:
        if (value.is_integer()) return Value(static_cast<int64_t>(value.as_integer()));
        break;
    case OptionType::Choice:
    case OptionType::String:
        if (value.is_string()) return Value(std::string(value.as_string()));
        break;
    }
    return std::nullopt;
}

// The fields each type reads besides the common ones.
constexpr const char* kCommonFields[] = {"key", "type", "label", "description", "help", "default"};
constexpr const char* kIntFields[] = {"min", "max", "step"};
constexpr const char* kChoiceFields[] = {"choices"};
constexpr const char* kStringFields[] = {"max_length"};

template <size_t N>
bool In(const char* const (&list)[N], const std::string& key) {
    return std::find_if(std::begin(list), std::end(list), [&](const char* item) { return key == item; }) != std::end(list);
}

class RowParser {
public:
    RowParser(const std::string& shown, const std::string& mod, std::vector<ReportLine>& report)
        : shown_(shown), mod_(mod), report_(report) {}

    void Warning(int line, const std::string& text) {
        report_.push_back({ReportLine::Level::Warning, mod_, At(shown_, line) + ": " + text});
    }

    // One [[option]] row; nullopt (with a warning) when it is dropped.
    std::optional<Option> Parse(const TomlValue& row, const ModOptions& sofar) {
        const int line = ValueLine(row);
        if (!row.is_table()) {
            Warning(line, "an [[option]] row must be a table (row dropped)");
            return std::nullopt;
        }
        const auto& table = row.as_table();
        Option option;
        option.line = line;
        const auto field = [&](const char* name) -> const TomlValue* {
            const auto found = table.find(name);
            return found == table.end() ? nullptr : &found->second;
        };
        const auto drop = [&](const TomlValue* at, const std::string& text) {
            const std::string name = option.key.empty() ? std::string() : "option '" + option.key + "': ";
            Warning(at != nullptr ? ValueLine(*at) : line, name + text + " (row dropped)");
            return std::nullopt;
        };

        const TomlValue* key = field("key");
        if (key == nullptr) return drop(nullptr, "an option needs a key");
        if (!key->is_string()) return drop(key, std::string("key must be a string, not ") + TomlTypeName(*key));
        if (!ValidKey(key->as_string())) {
            return drop(key, "key '" + key->as_string() + "' must be 1 to 64 of A-Z a-z 0-9 _ -");
        }
        option.key = key->as_string();
        if (sofar.Find(option.key) != nullptr) return drop(key, "a second option with this key");

        const TomlValue* type = field("type");
        if (type == nullptr) return drop(nullptr, "an option needs a type (bool, int, choice, string)");
        const std::string typeName = type->is_string() ? std::string(type->as_string()) : std::string();
        if (typeName == "bool") option.type = OptionType::Bool;
        else if (typeName == "int") option.type = OptionType::Int;
        else if (typeName == "choice") option.type = OptionType::Choice;
        else if (typeName == "string") option.type = OptionType::String;
        else return drop(type, "type must be bool, int, choice or string");

        option.label = option.key;
        if (const TomlValue* label = field("label")) {
            if (!label->is_string()) return drop(label, "label must be a string");
            if (!label->as_string().empty()) option.label = label->as_string();
        }
        const TomlValue* description = field("description");
        const TomlValue* help = field("help");
        if (description != nullptr && help != nullptr) {
            Warning(ValueLine(*help), "option '" + option.key + "': both description and help; help is ignored");
            help = nullptr;
        }
        if (const TomlValue* text = description != nullptr ? description : help) {
            if (!text->is_string()) return drop(text, "description must be a string");
            option.description = text->as_string();
        }

        for (const auto& [name, value] : table) {
            if (In(kCommonFields, name)) continue;
            const bool own = (option.type == OptionType::Int && In(kIntFields, name)) ||
                             (option.type == OptionType::Choice && In(kChoiceFields, name)) ||
                             (option.type == OptionType::String && In(kStringFields, name));
            if (own) continue;
            const bool other = In(kIntFields, name) || In(kChoiceFields, name) || In(kStringFields, name);
            Warning(ValueLine(value), "option '" + option.key + "': " +
                                          (other ? "'" + name + "' is not a field of a " + typeName + " option"
                                                 : "unknown field '" + name + "'") +
                                          " (ignored)");
        }

        switch (option.type) {
        case OptionType::Bool:
            option.defaultValue = false;
            break;
        case OptionType::Int: {
            const auto bound = [&](const char* name, int64_t& out) -> bool {
                const TomlValue* value = field(name);
                if (value == nullptr) {
                    drop(nullptr, std::string("an int option needs ") + name);
                    return false;
                }
                if (!value->is_integer()) {
                    drop(value, std::string(name) + " must be an integer");
                    return false;
                }
                const int64_t number = value->as_integer();
                if (number < std::numeric_limits<int32_t>::min() || number > std::numeric_limits<int32_t>::max()) {
                    drop(value, std::string(name) + " must fit in 32 bits");
                    return false;
                }
                out = number;
                return true;
            };
            if (!bound("min", option.min) || !bound("max", option.max)) return std::nullopt;
            if (option.min > option.max) {
                return drop(field("max"), "min " + std::to_string(option.min) + " is above max " +
                                              std::to_string(option.max));
            }
            if (const TomlValue* step = field("step")) {
                if (!step->is_integer() || step->as_integer() < 1) return drop(step, "step must be an integer of 1 or more");
                option.step = step->as_integer();
            }
            option.defaultValue = option.min;
            break;
        }
        case OptionType::Choice: {
            const TomlValue* choices = field("choices");
            if (choices == nullptr || !choices->is_array() || choices->as_array().empty()) {
                return drop(choices, "a choice option needs choices = [{ value, label }, ...]");
            }
            for (const TomlValue& item : choices->as_array()) {
                OptionChoice choice;
                if (item.is_string()) {
                    choice.value = choice.label = item.as_string();
                } else if (item.is_table() && item.contains("value") && item.at("value").is_string()) {
                    choice.value = item.at("value").as_string();
                    choice.label = choice.value;
                    if (item.contains("label")) {
                        if (!item.at("label").is_string()) return drop(&item, "a choice's label must be a string");
                        if (!item.at("label").as_string().empty()) choice.label = item.at("label").as_string();
                    }
                    for (const auto& [name, value] : item.as_table()) {
                        if (name == "value" || name == "label") continue;
                        Warning(ValueLine(value), "option '" + option.key + "': unknown field '" + name +
                                                      "' of a choice (ignored)");
                    }
                } else {
                    return drop(&item, "a choice is a string or { value = \"...\", label = \"...\" }");
                }
                if (choice.value.empty()) return drop(&item, "a choice's value must not be empty");
                if (option.ChoiceIndex(choice.value) >= 0) return drop(&item, "choice '" + choice.value + "' twice");
                option.choices.push_back(std::move(choice));
            }
            option.defaultValue = option.choices.front().value;
            break;
        }
        case OptionType::String:
            if (const TomlValue* length = field("max_length")) {
                if (!length->is_integer() || length->as_integer() < 1 ||
                    length->as_integer() > static_cast<int64_t>(kMaxMaxLength)) {
                    return drop(length, "max_length must be an integer from 1 to " + std::to_string(kMaxMaxLength));
                }
                option.maxLength = static_cast<size_t>(length->as_integer());
            }
            option.defaultValue = std::string();
            break;
        }

        if (const TomlValue* value = field("default")) {
            const std::optional<Value> parsed = FromToml(*value, option.type);
            if (!parsed) {
                return drop(value, std::string("default must be ") + ValueTypeName(option.type) + ", not " +
                                       TomlTypeName(*value));
            }
            std::string why;
            if (!Check(option, *parsed, &why)) return drop(value, "default " + FormatValue(*parsed) + ": " + why);
            option.defaultValue = *parsed;
        }
        return option;
    }

private:
    const std::string& shown_;
    const std::string& mod_;
    std::vector<ReportLine>& report_;
};

}  // namespace

const char* OptionTypeName(OptionType type) {
    switch (type) {
    case OptionType::Bool: return "bool";
    case OptionType::Int: return "int";
    case OptionType::Choice: return "choice";
    case OptionType::String: return "string";
    }
    return "?";
}

const char* SourceName(Source source) {
    return source == Source::Config ? "config" : "default";
}

int Option::ChoiceIndex(std::string_view value) const {
    for (size_t i = 0; i < choices.size(); ++i) {
        if (choices[i].value == value) return static_cast<int>(i);
    }
    return -1;
}

const Option* ModOptions::Find(std::string_view key) const {
    const auto found = std::find_if(options.begin(), options.end(), [&](const Option& option) { return option.key == key; });
    return found == options.end() ? nullptr : &*found;
}

size_t CodePoints(std::string_view text) {
    return static_cast<size_t>(std::count_if(text.begin(), text.end(), [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }));
}

bool Check(const Option& option, const Value& value, std::string* why) {
    const auto fail = [&](const std::string& text) {
        if (why != nullptr) *why = text;
        return false;
    };
    switch (option.type) {
    case OptionType::Bool:
        if (!std::holds_alternative<bool>(value)) return fail("not a bool");
        return true;
    case OptionType::Int: {
        if (!std::holds_alternative<int64_t>(value)) return fail("not an integer");
        const int64_t number = std::get<int64_t>(value);
        if (number < option.min || number > option.max) {
            return fail("out of the range " + std::to_string(option.min) + " to " + std::to_string(option.max));
        }
        return true;
    }
    case OptionType::Choice: {
        if (!std::holds_alternative<std::string>(value)) return fail("not a string");
        if (option.ChoiceIndex(std::get<std::string>(value)) < 0) {
            std::string list;
            for (const OptionChoice& choice : option.choices) list += (list.empty() ? "" : ", ") + choice.value;
            return fail("not one of the choices (" + list + ")");
        }
        return true;
    }
    case OptionType::String: {
        if (!std::holds_alternative<std::string>(value)) return fail("not a string");
        const size_t length = CodePoints(std::get<std::string>(value));
        if (length > option.maxLength) {
            return fail(std::to_string(length) + " characters, more than max_length " + std::to_string(option.maxLength));
        }
        return true;
    }
    }
    return fail("an unknown type");
}

std::string FormatValue(const Value& value) {
    if (const bool* flag = std::get_if<bool>(&value)) return *flag ? "true" : "false";
    if (const int64_t* number = std::get_if<int64_t>(&value)) return std::to_string(*number);
    return toml::format(toml::value(std::get<std::string>(value)));
}

ModOptions ParseOptions(const std::string& text, const std::string& shown, const std::string& mod,
                        std::vector<ReportLine>& report) {
    ModOptions result{mod, {}};
    std::istringstream stream{text};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
    if (parsed.is_err()) {
        for (const toml::error_info& error : parsed.unwrap_err()) {
            int line = 0;
            if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                line = static_cast<int>(error.locations().front().first.first_line_number());
            }
            std::string message = error.title();
            if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
            report.push_back({ReportLine::Level::Error, mod,
                              At(shown, line) + ": not valid TOML: " + message + " (no options)"});
        }
        return result;
    }
    const TomlValue& root = parsed.unwrap();
    for (const auto& [key, value] : root.as_table()) {
        if (key == "option") continue;
        report.push_back({ReportLine::Level::Warning, mod,
                          At(shown, ValueLine(value)) + ": unknown key '" + key + "' (ignored; options are [[option]] rows)"});
    }
    if (!root.contains("option")) return result;
    const TomlValue& rows = root.at("option");
    if (!rows.is_array()) {
        report.push_back({ReportLine::Level::Error, mod,
                          At(shown, ValueLine(rows)) + ": option must be a list of [[option]] tables (no options)"});
        return result;
    }
    RowParser parser(shown, mod, report);
    for (const TomlValue& row : rows.as_array()) {
        if (std::optional<Option> option = parser.Parse(row, result)) result.options.push_back(std::move(*option));
    }
    return result;
}

ModOptions CollectOptions(const fs::path& modFolder, const std::string& mod, std::vector<ReportLine>& report) {
    const fs::path file = modFolder / kOptionsFileName;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return {mod, {}};
    std::ifstream stream(file, std::ios::binary);
    std::ostringstream text;
    text << stream.rdbuf();
    if (!stream && !stream.eof()) {
        report.push_back({ReportLine::Level::Error, mod, std::string(kOptionsFileName) + ": cannot be read (no options)"});
        return {mod, {}};
    }
    return ParseOptions(text.str(), kOptionsFileName, mod, report);
}

void Store::Load(std::vector<ModOptions> mods, const std::string& configText, std::vector<ReportLine>& report) {
    std::optional<toml::value> config;
    if (!configText.empty()) {
        std::istringstream stream{configText};
        auto parsed = toml::try_parse(stream, "Config.toml");
        if (parsed.is_ok()) {
            config = std::move(parsed.unwrap());
        } else {
            bool any = false;
            for (const ModOptions& mod : mods) any = any || !mod.options.empty();
            if (any) {
                report.push_back({ReportLine::Level::Warning, "",
                                  "Config.toml does not parse; the user mods' options use their defaults"});
            }
        }
    }
    const toml::value* modsTable = nullptr;
    if (config && config->is_table() && config->contains("mods") && config->at("mods").is_table()) {
        modsTable = &config->at("mods");
    }

    std::vector<CurrentMod> loaded;
    for (ModOptions& mod : mods) {
        CurrentMod current{mod.mod, {}};
        const toml::value* section = nullptr;
        if (modsTable != nullptr && modsTable->contains(mod.mod)) {
            const toml::value& value = modsTable->at(mod.mod);
            if (value.is_table()) {
                section = &value;
            } else if (!mod.options.empty()) {
                report.push_back({ReportLine::Level::Warning, mod.mod,
                                  "Config.toml [mods] " + mod.mod + " is not a table; the options use their defaults"});
            }
        }
        for (Option& option : mod.options) {
            CurrentOption entry{std::move(option), Value(false), Source::Default};
            entry.value = entry.option.defaultValue;
            if (section != nullptr && section->contains(entry.option.key)) {
                const toml::value& stored = section->at(entry.option.key);
                const std::string where = "Config.toml [mods." + mod.mod + "] " + entry.option.key;
                const std::optional<Value> value = FromToml(stored, entry.option.type);
                std::string why;
                if (!value) {
                    report.push_back({ReportLine::Level::Warning, mod.mod,
                                      where + " is " + TomlTypeName(stored) + ", not " +
                                          ValueTypeName(entry.option.type) + "; the default " +
                                          FormatValue(entry.value) + " is used"});
                } else if (!Check(entry.option, *value, &why)) {
                    report.push_back({ReportLine::Level::Warning, mod.mod,
                                      where + " = " + FormatValue(*value) + ": " + why + "; the default " +
                                          FormatValue(entry.value) + " is used"});
                } else {
                    entry.value = *value;
                    entry.source = Source::Config;
                }
            }
            current.options.push_back(std::move(entry));
        }
        loaded.push_back(std::move(current));
    }
    std::lock_guard lock{mutex_};
    mods_ = std::move(loaded);
}

void Store::SetWriter(Writer writer) {
    std::lock_guard lock{mutex_};
    writer_ = std::move(writer);
}

std::optional<Value> Store::Get(std::string_view mod, std::string_view key) const {
    std::lock_guard lock{mutex_};
    for (const CurrentMod& current : mods_) {
        if (current.mod != mod) continue;
        for (const CurrentOption& option : current.options) {
            if (option.option.key == key) return option.value;
        }
        return std::nullopt;
    }
    return std::nullopt;
}

bool Store::Set(std::string_view mod, std::string_view key, const Value& value, bool persist, std::string* why) {
    Writer writer;
    std::string section, literal, keyText;
    {
        std::lock_guard lock{mutex_};
        CurrentOption* target = nullptr;
        for (CurrentMod& current : mods_) {
            if (current.mod != mod) continue;
            for (CurrentOption& option : current.options) {
                if (option.option.key == key) target = &option;
            }
        }
        if (target == nullptr) {
            if (why != nullptr) *why = "no option '" + std::string(key) + "' of mod '" + std::string(mod) + "'";
            return false;
        }
        if (!Check(target->option, value, why)) return false;
        target->value = value;
        if (!persist) return true;
        target->source = Source::Config;
        writer = writer_;
        section = "mods." + std::string(mod);
        keyText = std::string(key);
        literal = FormatValue(value);
    }
    // Outside the lock: the writer may take the configuration's own locks.
    if (writer && !writer(section, keyText, literal)) {
        if (why != nullptr) *why = "Config.toml could not be written";
        return false;
    }
    return true;
}

bool Store::Has(std::string_view mod) const {
    std::lock_guard lock{mutex_};
    return std::any_of(mods_.begin(), mods_.end(), [&](const CurrentMod& current) { return current.mod == mod; });
}

std::optional<CurrentMod> Store::Mod(std::string_view mod) const {
    std::lock_guard lock{mutex_};
    for (const CurrentMod& current : mods_) {
        if (current.mod == mod) return current;
    }
    return std::nullopt;
}

std::vector<CurrentMod> Store::All() const {
    std::lock_guard lock{mutex_};
    return mods_;
}

Store& Live() {
    static Store store;
    return store;
}

}  // namespace mods::options
