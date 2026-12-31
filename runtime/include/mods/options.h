#pragma once

// User mod options: <mod>/options.toml and the live value store (docs/mod-system-design.md 11.4; mod system phase 3
// step 6 and F10 in docs/mod-system-phase3.md).
//
//   # <mod>/options.toml
//   [[option]]
//   key = "fast_menus"            # [A-Za-z0-9_-], at most 64 characters; the key under [mods.<id>] in Config.toml
//   type = "bool"                 # bool, int, choice, string
//   label = "Fast menus"          # what the Mods page shows; default: the key
//   description = "..."           # the tooltip ("help" is accepted as another name for it)
//   default = false               # bool: false; int: min; choice: the first choice; string: ""
//
//   [[option]]                    # int: min and max are required (32-bit), step defaults to 1
//   key = "level"
//   type = "int"
//   min = 1
//   max = 9
//   step = 2
//   default = 3
//
//   [[option]]                    # choice: a value and a label per choice (a plain string is both)
//   key = "mode"
//   type = "choice"
//   choices = [{ value = "easy", label = "Easy" }, { value = "hard", label = "Hard" }, "custom"]
//   default = "easy"
//
//   [[option]]                    # string: max_length (Unicode code points) defaults to 256, at most 4096
//   key = "title"
//   type = "string"
//   max_length = 24
//
// The parse: a file that is not TOML, or whose `option` is not a list of tables, is a report error and gives no
// options. A row that is not a table, has no key or type, a bad key, an unknown type, a duplicate key, a wrong-typed
// or invalid field (min > max, step < 1, no choices, a choice value given twice, a default out of range, not a choice
// or too long) is dropped with a warning; the other rows stay. An unknown key of a row, a field of another type (min on
// a bool) and an unknown top-level key are warnings and ignored. The mod stays on in every case.
//
// The store holds the options of the mods that are on and their current values. Load takes them from Config.toml
// [mods.<id>] <key>: a missing value is the default (source "default"); a stored value of the wrong type, out of range,
// not a choice or too long is a warning and the default is used (Config.toml is not rewritten). Get and Set are safe from
// any thread (one mutex): the Mods page sets, scripts get (F10: a script sees a change at its next call; there is no
// change event yet). Set checks the value like a stored one, and when `persist` writes its TOML literal through the
// store's writer (the runtime's is RuntimeConfigFile::WriteSetting("mods.<id>", key, literal), set by mods::Boot).
//
// The script binding opga.options.get(key) is the thin layer of phase 3 step 5 over Live().Get(<the calling mod>, key):
// bool -> boolean, int -> integer, choice and string -> string, an unknown key -> nil.

#include "mods/loader.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace mods::options {

inline constexpr const char* kOptionsFileName = "options.toml";
inline constexpr size_t kMaxKeyLength = 64;
inline constexpr size_t kDefaultMaxLength = 256;
inline constexpr size_t kMaxMaxLength = 4096;

enum class OptionType { Bool, Int, Choice, String };
const char* OptionTypeName(OptionType type);  // "bool", "int", "choice", "string"

// bool for Bool, int64_t for Int, std::string for Choice (the choice's value) and String.
using Value = std::variant<bool, int64_t, std::string>;

struct OptionChoice {
    std::string value;
    std::string label;
};

struct Option {
    std::string key;
    OptionType type = OptionType::Bool;
    std::string label;        // the key when options.toml gives none
    std::string description;  // the tooltip; may be empty
    Value defaultValue = false;
    int64_t min = 0, max = 0, step = 1;  // Int
    std::vector<OptionChoice> choices;   // Choice, in file order
    size_t maxLength = kDefaultMaxLength;  // String, in code points
    int line = 0;                        // the row's line in options.toml

    // The index of a choice value, or -1.
    int ChoiceIndex(std::string_view value) const;
};

struct ModOptions {
    std::string mod;
    std::vector<Option> options;  // in file order, the dropped rows left out

    const Option* Find(std::string_view key) const;
};

// Parses the text of an options.toml (`shown` names the file in messages); problems go to `report` with the mod's id.
ModOptions ParseOptions(const std::string& text, const std::string& shown, const std::string& mod,
                        std::vector<ReportLine>& report);

// <modFolder>/options.toml when it exists; no options otherwise.
ModOptions CollectOptions(const std::filesystem::path& modFolder, const std::string& mod, std::vector<ReportLine>& report);

// Whether `value` fits `option` (its type, range, choices, length); `why` says what is wrong.
bool Check(const Option& option, const Value& value, std::string* why = nullptr);

// The TOML literal of a value: true, 3, "hard".
std::string FormatValue(const Value& value);

// The number of Unicode code points of UTF-8 text (bytes that do not continue a sequence).
size_t CodePoints(std::string_view text);

enum class Source { Default, Config };
const char* SourceName(Source source);  // "default", "config"

// An option with its current value.
struct CurrentOption {
    Option option;
    Value value;
    Source source = Source::Default;  // where the value of the start came from; "config" once the page set it
};

struct CurrentMod {
    std::string mod;
    std::vector<CurrentOption> options;
};

class Store {
public:
    // Writes a TOML literal as section.key (section "mods.<id>"); true when written or queued.
    using Writer = std::function<bool(const std::string& section, const std::string& key, const std::string& literal)>;

    // Replaces the store's mods with `mods` (load order) and their values from `configText`, the text of Config.toml
    // (empty: no stored values). A Config.toml that does not parse is a warning and every value is its default.
    void Load(std::vector<ModOptions> mods, const std::string& configText, std::vector<ReportLine>& report);
    void SetWriter(Writer writer);

    // The current value; nullopt for a mod or key the store does not hold.
    std::optional<Value> Get(std::string_view mod, std::string_view key) const;
    // Sets a value that passes Check (false and `why` otherwise, nothing changed); with `persist` also writes it.
    bool Set(std::string_view mod, std::string_view key, const Value& value, bool persist = true,
             std::string* why = nullptr);

    bool Has(std::string_view mod) const;
    // A copy of one mod's options and values; nullopt for a mod the store does not hold.
    std::optional<CurrentMod> Mod(std::string_view mod) const;
    // Every mod's, in load order.
    std::vector<CurrentMod> All() const;

private:
    mutable std::mutex mutex_;
    std::vector<CurrentMod> mods_;
    Writer writer_;
};

// The runtime's store (mods::Boot loads it; the Mods page and the script binding use it).
Store& Live();

}  // namespace mods::options
