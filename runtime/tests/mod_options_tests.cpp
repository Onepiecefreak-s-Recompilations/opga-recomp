// User mod options (runtime/src/mods/options.cpp; docs/mod-system-phase3.md step 6, F10): options.toml of every type,
// the dropped rows and file errors, the checks of a value, the stored-value fallback, the store's get / set and a
// round trip through a temporary Config.toml written by RuntimeConfigFile::WriteSettingFile, and the report's
// "Options" section.
#include "mods/options.h"
#include "mods/report.h"
#include "runtime_config.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace opt = mods::options;

namespace {

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

size_t Count(const std::vector<mods::ReportLine>& report, mods::ReportLine::Level level) {
    size_t count = 0;
    for (const mods::ReportLine& line : report) count += line.level == level ? 1 : 0;
    return count;
}

bool Says(const std::vector<mods::ReportLine>& report, mods::ReportLine::Level level, const std::string& needle) {
    for (const mods::ReportLine& line : report) {
        if (line.level == level && line.text.find(needle) != std::string::npos) return true;
    }
    return false;
}

void DumpReport(const std::vector<mods::ReportLine>& report) {
    for (const mods::ReportLine& line : report) {
        std::fprintf(stderr, "  %s '%s': %s\n", mods::ReportLevelName(line.level), line.mod.c_str(), line.text.c_str());
    }
}

const char* kAllTypes = R"(
[[option]]
key = "fast"
type = "bool"
label = "Fast menus"
description = "Skips the fades."
default = true

[[option]]
key = "level"
type = "int"
min = 1
max = 9
step = 2
default = 3

[[option]]
key = "mode"
type = "choice"
help = "How hard."
choices = [{ value = "easy", label = "Easy" }, { value = "hard" }, "custom"]
default = "hard"

[[option]]
key = "title"
type = "string"
max_length = 5
default = "Luffy"

[[option]]
key = "plain-defaults_2"
type = "int"
min = -4
max = 4
)";

void ParseAllTypes() {
    std::vector<mods::ReportLine> report;
    const opt::ModOptions parsed = opt::ParseOptions(kAllTypes, "options.toml", "m", report);
    Check(report.empty(), "all types: no report lines");
    if (!report.empty()) DumpReport(report);
    Check(parsed.mod == "m" && parsed.options.size() == 5, "all types: five options");
    if (parsed.options.size() != 5) return;
    const opt::Option& fast = parsed.options[0];
    Check(fast.key == "fast" && fast.type == opt::OptionType::Bool && fast.label == "Fast menus" &&
              fast.description == "Skips the fades." && std::get<bool>(fast.defaultValue) && fast.line >= 2 && fast.line <= 3,
          "bool: key, label, description, default, line");
    const opt::Option& level = parsed.options[1];
    Check(level.type == opt::OptionType::Int && level.min == 1 && level.max == 9 && level.step == 2 &&
              std::get<int64_t>(level.defaultValue) == 3 && level.label == "level",
          "int: range, step, default; the label is the key");
    const opt::Option& mode = parsed.options[2];
    Check(mode.type == opt::OptionType::Choice && mode.choices.size() == 3 && mode.choices[0].label == "Easy" &&
              mode.choices[1].value == "hard" && mode.choices[1].label == "hard" && mode.choices[2].value == "custom" &&
              mode.choices[2].label == "custom" && std::get<std::string>(mode.defaultValue) == "hard" &&
              mode.description == "How hard.",
          "choice: tables and plain strings, label defaults, help as description");
    const opt::Option& title = parsed.options[3];
    Check(title.type == opt::OptionType::String && title.maxLength == 5 &&
              std::get<std::string>(title.defaultValue) == "Luffy",
          "string: max_length, default");
    const opt::Option& plain = parsed.options[4];
    Check(std::get<int64_t>(plain.defaultValue) == -4 && plain.step == 1, "int without a default: min, step 1");
    Check(parsed.Find("mode") == &parsed.options[2] && parsed.Find("nope") == nullptr, "Find");
    Check(std::string(opt::OptionTypeName(opt::OptionType::Choice)) == "choice", "type names");

    // Type defaults without a default key.
    std::vector<mods::ReportLine> more;
    const opt::ModOptions defaults = opt::ParseOptions(
        "[[option]]\nkey = \"b\"\ntype = \"bool\"\n[[option]]\nkey = \"c\"\ntype = \"choice\"\nchoices = [\"x\", \"y\"]\n"
        "[[option]]\nkey = \"s\"\ntype = \"string\"\n",
        "options.toml", "m", more);
    Check(more.empty() && defaults.options.size() == 3 && !std::get<bool>(defaults.options[0].defaultValue) &&
              std::get<std::string>(defaults.options[1].defaultValue) == "x" &&
              std::get<std::string>(defaults.options[2].defaultValue).empty() &&
              defaults.options[2].maxLength == opt::kDefaultMaxLength,
          "type defaults: false, the first choice, an empty string of 256");
}

// The fixture runtime/tests/mods/options/bad-opts/options.toml in words: every row but one is dropped.
void ParseRefusals() {
    const char* text = R"(colour = "red"
[[option]]
type = "bool"
[[option]]
key = "shape"
type = "colour"
[[option]]
key = "range"
type = "int"
min = 10
max = 1
[[option]]
key = "pick"
type = "choice"
choices = ["a", "b"]
default = "c"
[[option]]
key = "name"
type = "string"
max_length = 4
default = "too long"
[[option]]
key = "kept"
type = "bool"
default = true
min = 3
colour = "blue"
[[option]]
key = "kept"
type = "int"
min = 0
max = 1
[[option]]
key = "has space"
type = "bool"
[[option]]
key = "n"
type = "int"
min = 0
[[option]]
key = "big"
type = "int"
min = 0
max = 5000000000
[[option]]
key = "stepped"
type = "int"
min = 0
max = 4
step = 0
[[option]]
key = "twice"
type = "choice"
choices = ["a", "a"]
[[option]]
key = "none"
type = "choice"
choices = []
[[option]]
key = "typed"
type = "bool"
default = "yes"
[[option]]
key = "long"
type = "string"
max_length = 5000
)";
    std::vector<mods::ReportLine> report;
    const opt::ModOptions parsed = opt::ParseOptions(text, "options.toml", "bad", report);
    Check(parsed.options.size() == 1 && parsed.options[0].key == "kept" && std::get<bool>(parsed.options[0].defaultValue),
          "refusals: only the first 'kept' stays");
    Check(Count(report, mods::ReportLine::Level::Error) == 0, "refusals: warnings only");
    const auto W = mods::ReportLine::Level::Warning;
    Check(Says(report, W, "options.toml:1: unknown key 'colour'"), "refusals: unknown top-level key");
    Check(Says(report, W, "an option needs a key (row dropped)"), "refusals: no key");
    Check(Says(report, W, "option 'shape': type must be bool, int, choice or string"), "refusals: unknown type");
    Check(Says(report, W, "option 'range': min 10 is above max 1"), "refusals: min above max");
    Check(Says(report, W, "option 'pick': default \"c\": not one of the choices (a, b)"), "refusals: default not a choice");
    Check(Says(report, W, "option 'name': default \"too long\": 8 characters, more than max_length 4"),
          "refusals: default too long");
    Check(Says(report, W, "option 'kept': 'min' is not a field of a bool option (ignored)"), "refusals: field of another type");
    Check(Says(report, W, "option 'kept': unknown field 'colour' (ignored)"), "refusals: unknown field");
    Check(Says(report, W, "option 'kept': a second option with this key"), "refusals: duplicate key");
    Check(Says(report, W, "key 'has space' must be 1 to 64"), "refusals: bad key");
    Check(Says(report, W, "option 'n': an int option needs max"), "refusals: int without max");
    Check(Says(report, W, "option 'big': max must fit in 32 bits"), "refusals: 64-bit bound");
    Check(Says(report, W, "option 'stepped': step must be an integer of 1 or more"), "refusals: step 0");
    Check(Says(report, W, "option 'twice': choice 'a' twice"), "refusals: a choice twice");
    Check(Says(report, W, "option 'none': a choice option needs choices"), "refusals: no choices");
    Check(Says(report, W, "option 'typed': default must be a bool, not a string"), "refusals: default of the wrong type");
    Check(Says(report, W, "option 'long': max_length must be an integer from 1 to 4096"), "refusals: max_length too big");
    Check(Count(report, W) == 17, "refusals: 17 warnings (" + std::to_string(Count(report, W)) + ")");
    for (const mods::ReportLine& line : report) Check(line.mod == "bad", "refusals: lines carry the mod's id");

    // File errors: not TOML; option not a list.
    std::vector<mods::ReportLine> broken;
    const opt::ModOptions none = opt::ParseOptions("[[option]\nkey = ", "options.toml", "bad", broken);
    Check(none.options.empty() && Count(broken, mods::ReportLine::Level::Error) >= 1 &&
              Says(broken, mods::ReportLine::Level::Error, "not valid TOML"),
          "not TOML: an error, no options");
    std::vector<mods::ReportLine> flat;
    const opt::ModOptions table = opt::ParseOptions("option = 3\n", "options.toml", "bad", flat);
    Check(table.options.empty() && Says(flat, mods::ReportLine::Level::Error, "option must be a list of [[option]] tables"),
          "option not a list: an error");
    std::vector<mods::ReportLine> nothing;
    Check(opt::ParseOptions("", "options.toml", "m", nothing).options.empty() && nothing.empty(), "empty file: nothing");
}

void Validation() {
    std::vector<mods::ReportLine> report;
    const opt::ModOptions parsed = opt::ParseOptions(kAllTypes, "options.toml", "m", report);
    if (parsed.options.size() != 5) return;
    const opt::Option& fast = parsed.options[0];
    const opt::Option& level = parsed.options[1];
    const opt::Option& mode = parsed.options[2];
    const opt::Option& title = parsed.options[3];
    std::string why;
    Check(opt::Check(fast, false) && !opt::Check(fast, int64_t{1}, &why) && why == "not a bool", "check: bool");
    Check(opt::Check(level, int64_t{1}) && opt::Check(level, int64_t{9}) && !opt::Check(level, int64_t{10}, &why) &&
              why == "out of the range 1 to 9" && !opt::Check(level, int64_t{0}) && !opt::Check(level, true),
          "check: int range");
    Check(opt::Check(mode, std::string("custom")) && !opt::Check(mode, std::string("Easy"), &why) &&
              why == "not one of the choices (easy, hard, custom)",
          "check: choice by value, not label");
    // Five code points, more bytes: "ルフィだよ" is 15 bytes.
    Check(opt::Check(title, std::string("\xE3\x83\xAB\xE3\x83\x95\xE3\x82\xA3\xE3\x81\xA0\xE3\x82\x88")) &&
              !opt::Check(title, std::string("Zolo!!")),
          "check: string length in code points");
    Check(opt::CodePoints("a\xC3\xA9z") == 3, "code points");
    Check(opt::FormatValue(true) == "true" && opt::FormatValue(int64_t{-3}) == "-3" &&
              opt::FormatValue(std::string("a\"b")) == "\"a\\\"b\"",
          "TOML literals");
}

void StoreFallback() {
    std::vector<mods::ReportLine> parseReport;
    std::vector<opt::ModOptions> mods{opt::ParseOptions(kAllTypes, "options.toml", "m", parseReport)};
    const std::string config = R"([mods]
enabled = ["m"]

[mods.m]
fast = "yes"
level = 11
mode = "custom"
title = "Nami"
unknown = 1
)";
    opt::Store store;
    std::vector<mods::ReportLine> report;
    store.Load(mods, config, report);
    if (report.size() != 2) DumpReport(report);
    const auto W = mods::ReportLine::Level::Warning;
    Check(Says(report, W, "Config.toml [mods.m] fast is a string, not a bool; the default true is used"),
          "fallback: wrong type");
    Check(Says(report, W, "Config.toml [mods.m] level = 11: out of the range 1 to 9; the default 3 is used"),
          "fallback: out of range");
    Check(report.size() == 2, "fallback: two warnings (an unknown stored key is left alone)");
    Check(store.Get("m", "fast") == opt::Value(true) && store.Get("m", "level") == opt::Value(int64_t{3}) &&
              store.Get("m", "mode") == opt::Value(std::string("custom")) &&
              store.Get("m", "title") == opt::Value(std::string("Nami")),
          "fallback: defaults where wrong, stored values where good");
    const auto current = store.Mod("m");
    Check(current && current->options.size() == 5 && current->options[0].source == opt::Source::Default &&
              current->options[2].source == opt::Source::Config && current->options[4].source == opt::Source::Default,
          "fallback: sources");
    Check(!store.Get("m", "nope") && !store.Get("other", "fast") && store.Has("m") && !store.Has("other"),
          "unknown mod or key: nothing");

    std::vector<mods::ReportLine> bad;
    opt::Store broken;
    broken.Load(mods, "[mods\n", bad);
    Check(Says(bad, W, "Config.toml does not parse") && broken.Get("m", "level") == opt::Value(int64_t{3}),
          "a Config.toml that does not parse: defaults and a warning");
    std::vector<mods::ReportLine> table;
    opt::Store notTable;
    notTable.Load(mods, "[mods]\nm = 3\n", table);
    Check(Says(table, W, "[mods] m is not a table"), "[mods] <id> not a table: a warning");
    std::vector<mods::ReportLine> empty;
    opt::Store fresh;
    fresh.Load(mods, "", empty);
    Check(empty.empty() && fresh.Get("m", "mode") == opt::Value(std::string("hard")), "no Config.toml: the defaults");
}

std::string ReadFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

void StoreRoundTrip() {
    const fs::path dir = fs::temp_directory_path() / ("opga_mod_options_tests_" + std::to_string(std::rand()));
    fs::create_directories(dir);
    const fs::path config = dir / "Config.toml";
    const std::string before = "# Written by the test\n[mods]\nenabled = [\"m\"]\n\n[mods.m]\n# By hand\nlevel = 5\n\n"
                               "[video]\nwindow_width = 1280\n";
    {
        std::ofstream file(config, std::ios::binary);
        file << before;
    }
    std::vector<mods::ReportLine> parseReport;
    std::vector<opt::ModOptions> mods{opt::ParseOptions(kAllTypes, "options.toml", "m", parseReport)};
    opt::Store store;
    std::vector<mods::ReportLine> report;
    store.Load(mods, ReadFile(config), report);
    Check(report.empty() && store.Get("m", "level") == opt::Value(int64_t{5}), "round trip: the stored level");
    int writes = 0;
    store.SetWriter([&](const std::string& section, const std::string& key, const std::string& literal) {
        ++writes;
        return RuntimeConfigFile::WriteSettingFile(config, section, key, literal);
    });

    std::string why;
    Check(store.Set("m", "fast", false) && store.Set("m", "mode", std::string("custom")) &&
              store.Set("m", "title", std::string("Usopp")),
          "round trip: three sets");
    Check(!store.Set("m", "level", int64_t{10}, true, &why) && why == "out of the range 1 to 9" &&
              store.Get("m", "level") == opt::Value(int64_t{5}),
          "round trip: a refused set changes nothing");
    Check(!store.Set("m", "mode", true, true, &why) && why == "not a string", "round trip: a set of the wrong type");
    Check(!store.Set("m", "nope", true, true, &why) && why == "no option 'nope' of mod 'm'", "round trip: unknown key");
    Check(store.Set("m", "level", int64_t{7}, false) && store.Get("m", "level") == opt::Value(int64_t{7}),
          "round trip: a live set without a write");
    Check(writes == 3, "round trip: three writes (" + std::to_string(writes) + ")");
    Check(store.Mod("m")->options[0].source == opt::Source::Config, "round trip: a written value's source is config");

    const std::string after = ReadFile(config);
    Check(after.find("# Written by the test") != std::string::npos && after.find("# By hand") != std::string::npos &&
              after.find("level = 5") != std::string::npos && after.find("window_width = 1280") != std::string::npos,
          "round trip: the other lines stay");
    Check(after.find("fast = false") != std::string::npos && after.find("mode = \"custom\"") != std::string::npos &&
              after.find("title = \"Usopp\"") != std::string::npos,
          "round trip: the written values");
    if (g_failures) std::fprintf(stderr, "Config.toml after the writes:\n%s\n", after.c_str());

    // A new store on the written file reads what the first one wrote.
    opt::Store next;
    std::vector<mods::ReportLine> nextReport;
    next.Load(mods, after, nextReport);
    Check(nextReport.empty() && next.Get("m", "fast") == opt::Value(false) &&
              next.Get("m", "mode") == opt::Value(std::string("custom")) &&
              next.Get("m", "title") == opt::Value(std::string("Usopp")) && next.Get("m", "level") == opt::Value(int64_t{5}),
          "round trip: the next start reads the written values");
    const auto sources = next.Mod("m");
    Check(sources && sources->options[0].source == opt::Source::Config && sources->options[4].source == opt::Source::Default,
          "round trip: the next start's sources");

    // Gets from another thread while the page sets (the store's mutex).
    int seen = 0;
    std::thread reader([&] {
        for (int i = 0; i < 20000; ++i) {
            const auto value = next.Get("m", "level");
            if (value && std::get<int64_t>(*value) % 2 == 1) ++seen;
        }
    });
    for (int i = 0; i < 2000; ++i) next.Set("m", "level", int64_t{1 + 2 * (i % 5)}, false);
    reader.join();
    Check(seen == 20000, "threads: every read saw an odd level");

    std::error_code ec;
    fs::remove_all(dir, ec);
}

void ReportSection() {
    mods::BootResult result;
    Check(mods::RenderReport(result).find("\n## Options\n\nNone.\n") != std::string::npos, "report: no options");
    result.options.push_back({"m", "fast", "bool", "true", "config"});
    result.options.push_back({"m", "title", "string", "\"a|b\"", "default"});
    result.options.push_back({"n", "level", "int", "3", "default"});
    const std::string text = mods::RenderReport(result);
    Check(text.find("\n## Options\n\n### `m`\n\n| Key | Type | Value | Source |\n| --- | --- | --- | --- |\n"
                    "| `fast` | bool | `true` | config |\n| `title` | string | `\"a\\|b\"` | default |\n\n### `n`\n\n"
                    "| Key | Type | Value | Source |\n| --- | --- | --- | --- |\n| `level` | int | `3` | default |\n") !=
              std::string::npos,
          "report: an Options table per mod");
    if (g_failures) std::fprintf(stderr, "%s\n", text.c_str());
}

void CollectFromFolder() {
    const fs::path dir = fs::temp_directory_path() / ("opga_mod_options_collect_" + std::to_string(std::rand()));
    fs::create_directories(dir);
    std::vector<mods::ReportLine> report;
    Check(opt::CollectOptions(dir, "m", report).options.empty() && report.empty(), "collect: no options.toml, nothing");
    {
        std::ofstream file(dir / opt::kOptionsFileName, std::ios::binary);
        file << "[[option]]\nkey = \"on\"\ntype = \"bool\"\n";
    }
    const opt::ModOptions found = opt::CollectOptions(dir, "m", report);
    Check(found.options.size() == 1 && found.mod == "m" && report.empty(), "collect: options.toml read");
    std::error_code ec;
    fs::remove_all(dir, ec);
}

}  // namespace

int main() {
    ParseAllTypes();
    ParseRefusals();
    Validation();
    StoreFallback();
    StoreRoundTrip();
    ReportSection();
    CollectFromFolder();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("opga_mod_options_tests: all passed\n");
    return 0;
}
