// Content registries, string and extended ids, and the installation id map (runtime/include/mods/registry.h; mod
// system phase 4 step 3, docs/mod-system-phase4.md G10 / G11).
#include "mods/registry.h"

#include "mods/file_replace.h"

#include <toml.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <system_error>

namespace mods::registry {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

constexpr KindInfo kKinds[kKindCount] = {
    {Kind::Character, "character", "characters", "phase 6"},
    {Kind::Stage, "stage", "stages", "phase 5"},
    {Kind::Support, "support", "supports", "phase 6"},
    {Kind::SpecialGame, "special_game", nullptr, "phase 8"},
    {Kind::Belonging, "belonging", nullptr, "phase 6"},
    {Kind::EnemyGroup, "enemy_group", nullptr, "phase 7"},
    // Phase 9 step 2 (docs/mod-system-phase9.md L1): read by mods/status_content.h and mods/item_content.h.
    {Kind::Status, "status", "statuses", "phase 9", true},
    {Kind::ItemEffect, "item_effect", "item_effects", "phase 9", true},
    {Kind::Item, "item", "items", "phase 9", true},
    {Kind::Hazard, "hazard", "hazards", "phase 9", true},
};

std::string Hex(uint32_t value, int digits = 2) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%0*X", digits, value);
    return text;
}

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) {
    return line > 0 ? shown + ":" + std::to_string(line) : shown;
}

// The errors of a failed parse as "<shown>:<line>: <title>".
std::vector<std::string> ParseErrors(const std::vector<toml::error_info>& errors, const std::string& shown) {
    std::vector<std::string> out;
    for (const toml::error_info& error : errors) {
        int line = 0;
        if (!error.locations().empty() && error.locations().front().first.is_ok()) {
            line = static_cast<int>(error.locations().front().first.first_line_number());
        }
        std::string message = error.title();
        if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
        out.push_back(At(shown, line) + ": not valid TOML: " + message);
    }
    return out;
}

std::optional<TomlValue> ParseToml(std::string_view text, const std::string& shown, std::vector<std::string>& errors) {
    std::istringstream stream{std::string(text)};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
    if (parsed.is_err()) {
        for (std::string& error : ParseErrors(parsed.unwrap_err(), shown)) errors.push_back(std::move(error));
        return std::nullopt;
    }
    return parsed.unwrap();
}

bool IsModId(std::string_view id) {
    if (id.empty()) return false;
    for (const char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

// "<mod>:<name>" with a mod id and a name.
bool SplitStringId(std::string_view text, std::string& mod, std::string& name) {
    const size_t colon = text.find(':');
    if (colon == std::string_view::npos) return false;
    mod = std::string(text.substr(0, colon));
    name = std::string(text.substr(colon + 1));
    return (mod == "vanilla" || IsModId(mod)) && IsValidName(name);
}

bool InRanges(const std::vector<Range>& ranges, uint32_t id) {
    for (const Range& range : ranges) {
        if (id >= range.first && id <= range.last) return true;
    }
    return false;
}

std::string RangesText(const std::vector<Range>& ranges) {
    if (ranges.empty()) return "none";
    std::string text;
    for (const Range& range : ranges) text += (text.empty() ? "" : ", ") + Hex(range.first) + "-" + Hex(range.last);
    return text;
}

using FieldInfo = Field;

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::map<std::string, FieldInfo> FieldsOf(const tables::Flags* flags, Kind kind) {
    std::map<std::string, FieldInfo> fields;
    if (flags == nullptr) return fields;
    for (uint32_t i = 0; i < flags->setCount; ++i) {
        const tables::FlagSet& set = flags->sets[i];
        if (set.key == nullptr || set.field == nullptr || std::string_view(set.key) != KindName(kind)) continue;
        FieldInfo& info = fields[set.field];
        info.value = info.value || set.value != 1;
        info.mask = info.mask || set.mask;
    }
    return fields;
}

// The vanilla registries from the embedded files.
void LoadVanilla(const std::vector<tables::EmbeddedFile>& files, Set& set, std::vector<ReportLine>& report) {
    for (size_t k = 0; k < kKindCount; ++k) set.registries[k].kind = static_cast<Kind>(k);
    std::set<std::string> seen;
    for (const tables::EmbeddedFile& file : files) {
        const std::string shown = std::string("registries/") + file.name;
        std::vector<std::string> errors;
        const std::optional<TomlValue> root =
            ParseToml(std::string_view(reinterpret_cast<const char*>(file.data), file.size), shown, errors);
        const auto fail = [&](int line, const std::string& text) {
            errors.push_back(At(shown, line) + ": " + text);
        };
        if (root) {
            const TomlValue& doc = *root;
            if (!doc.contains("registry") || !doc.at("registry").is_table()) {
                fail(0, "no [registry] table");
            } else {
                const TomlValue& head = doc.at("registry");
                // Phase 6 step 3: registries/costume.toml is read by mods::costumes (mods/costumes.h), not here.
                if (head.contains("kind") && head.at("kind").is_string() && head.at("kind").as_string() == "costume") continue;
                const std::optional<Kind> kind = head.contains("kind") && head.at("kind").is_string()
                                                     ? KindFromName(head.at("kind").as_string())
                                                     : std::nullopt;
                if (!kind) {
                    fail(ValueLine(head), "[registry] kind is not a registry");
                } else if (!seen.insert(KindName(*kind)).second) {
                    fail(ValueLine(head), std::string("a second file for the ") + KindName(*kind) + " registry");
                } else {
                    Registry& registry = set.Of(*kind);
                    if (head.contains("page") && head.at("page").is_string()) registry.page = head.at("page").as_string();
                    if (head.contains("source") && head.at("source").is_string()) registry.source = head.at("source").as_string();
                    if (head.contains("extended") && head.at("extended").is_array()) {
                        for (const TomlValue& pair : head.at("extended").as_array()) {
                            if (!pair.is_array() || pair.as_array().size() != 2 || !pair.as_array()[0].is_integer() ||
                                !pair.as_array()[1].is_integer()) {
                                fail(ValueLine(pair), "extended holds [first, last] pairs");
                                continue;
                            }
                            registry.extended.push_back({static_cast<uint32_t>(pair.as_array()[0].as_integer()),
                                                         static_cast<uint32_t>(pair.as_array()[1].as_integer())});
                        }
                    }
                    std::vector<std::pair<std::string, int64_t>> names;
                    std::map<std::string, std::map<std::string, int64_t>> values;
                    // numeric = <n>: the names "0" ... "<n - 1>" (a key of [registry]).
                    if (head.contains("numeric") && head.at("numeric").is_integer()) {
                        for (int64_t id = 0; id < head.at("numeric").as_integer(); ++id) names.emplace_back(std::to_string(id), id);
                    }
                    // Phase 9 step 2: sparse = true: the ids need not be 0 .. n - 1 (each once), and an entry may be an
                    // inline table { id = <id>, <key> = <integer or boolean> ... } whose other keys are its values.
                    const bool sparse = head.contains("sparse") && head.at("sparse").is_boolean() && head.at("sparse").as_boolean();
                    if (doc.contains("entries") && doc.at("entries").is_table()) {
                        for (const auto& [name, value] : doc.at("entries").as_table()) {
                            if (sparse && value.is_table() && IsValidName(name) && value.contains("id") && value.at("id").is_integer()) {
                                std::map<std::string, int64_t>& fields = values[name];
                                for (const auto& [key, field] : value.as_table()) {
                                    if (key == "id") continue;
                                    if (field.is_integer()) fields[key] = field.as_integer();
                                    else if (field.is_boolean()) fields[key] = field.as_boolean() ? 1 : 0;
                                    else fail(ValueLine(field), "entry '" + name + "': '" + key + "' is not a number or a boolean");
                                }
                                names.emplace_back(name, value.at("id").as_integer());
                                continue;
                            }
                            if (!value.is_integer() || !IsValidName(name)) {
                                fail(ValueLine(value), "entry '" + name + "' is not <name> = <id>" +
                                                           (sparse ? std::string(" or <name> = { id = <id>, ... }") : std::string()));
                                continue;
                            }
                            names.emplace_back(name, value.as_integer());
                        }
                    }
                    std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
                    for (size_t i = 0; i < names.size(); ++i) {
                        const bool inOrder = sparse ? names[i].second >= 0 && names[i].second <= 0xFFFF &&
                                                          (i == 0 || names[i].second != names[i - 1].second)
                                                    : names[i].second == static_cast<int64_t>(i);
                        if (!inOrder) {
                            fail(0, std::string("the ") + KindName(*kind) + " ids are not " +
                                        (sparse ? std::string("distinct ids 0-0xFFFF") : "0.." + std::to_string(names.size() - 1) + " in order") +
                                        " (id " + std::to_string(names[i].second) + ")");
                            registry.entries.clear();
                            break;
                        }
                        Entry entry;
                        entry.stringId = std::string(kVanillaIdPrefix) + names[i].first;
                        entry.mod = "vanilla";
                        entry.name = names[i].first;
                        entry.id = static_cast<uint32_t>(names[i].second);
                        entry.saveFallback = entry.id;
                        entry.file = shown;
                        if (const auto found = values.find(names[i].first); found != values.end()) entry.values = found->second;
                        registry.entries.push_back(std::move(entry));
                    }
                }
            }
        }
        for (const std::string& error : errors) {
            report.push_back({ReportLine::Level::Error, "", "registries of the runtime: " + error});
        }
    }
    for (const KindInfo& info : kKinds) {
        if (set.Of(info.kind).entries.empty()) {
            report.push_back({ReportLine::Level::Error, "",
                              std::string("registries of the runtime: the ") + info.name + " registry has no entries"});
        }
    }
}

// The vanilla values of tables.toml's flag sets.
void ApplyVanillaFlags(const tables::Flags* flags, Set& set) {
    if (flags == nullptr) return;
    for (uint32_t i = 0; i < flags->setCount; ++i) {
        const tables::FlagSet& flag = flags->sets[i];
        if (flag.key == nullptr || flag.field == nullptr) continue;
        const std::optional<Kind> kind = KindFromName(flag.key);
        if (!kind) continue;  // object_type: not a registry (its support_actor flag comes with phase 6)
        Registry& registry = set.Of(*kind);
        for (uint32_t n = 0; n < flag.count; ++n) {
            // By id, not by position: the phase 9 registries are sparse.
            for (Entry& entry : registry.entries) {
                if (entry.id == flag.ids[n] && entry.Vanilla()) entry.flags[flag.field] = flag.value;
            }
        }
    }
}

// Phase 6 step 11: the hook fields (HookFieldFlags).
constexpr uint32_t kSupportClass1[] = {0x0, 0x1, 0x4, 0xA, 0xB, 0x11, 0x12, 0x15, 0x17};
constexpr uint32_t kSupportClass2[] = {0x6, 0x7, 0x8, 0x9, 0xE, 0xF, 0x10};
constexpr uint32_t kSupportClass3[] = {0xD, 0x13};
constexpr uint32_t kPirate[] = {0x0, 0x1, 0x2, 0x3, 0x4, 0x5, 0x7, 0x8, 0x9, 0xA, 0xB, 0xC, 0xD, 0xE, 0xF, 0x11, 0x13, 0x17};
const tables::FlagSet kHookFieldSets[] = {
    {"character", "support_class", 1, false, kSupportClass1, 9},
    {"character", "support_class", 2, false, kSupportClass2, 7},
    {"character", "support_class", 3, false, kSupportClass3, 2},
    {"character", "pirate", 1, false, kPirate, 18},
};
const tables::Flags kHookFields{kHookFieldSets, 4, nullptr, 0};

// A `vanilla:<name>` of `registry`, or nullptr.
const Entry* VanillaEntry(const Registry& registry, std::string_view text) {
    const Entry* entry = registry.Find(text);
    return entry != nullptr && entry->Vanilla() ? entry : nullptr;
}

}  // namespace

const tables::Flags& HookFieldFlags() { return kHookFields; }

std::string Set::FlagText(Kind kind, const std::string& field, uint32_t value) const {
    const auto& known = fields[static_cast<size_t>(kind)];
    const auto found = known.find(field);
    if (found != known.end() && found->second.value) return Hex(value);
    if (found == known.end() && value > 1) return Hex(value);
    return value != 0 ? "true" : "false";
}

const char* KindName(Kind kind) { return kKinds[static_cast<size_t>(kind)].name; }

std::optional<Kind> KindFromName(std::string_view name) {
    for (const KindInfo& info : kKinds) {
        if (name == info.name) return info.kind;
    }
    return std::nullopt;
}

const KindInfo& Info(Kind kind) { return kKinds[static_cast<size_t>(kind)]; }

bool SharesIds(Kind a, Kind b) {
    const auto block = [](Kind kind) { return kind == Kind::Item || kind == Kind::Hazard; };
    return a == b || (block(a) && block(b));
}

uint32_t Entry::Flag(std::string_view field) const {
    const auto found = flags.find(std::string(field));
    return found == flags.end() ? 0 : found->second;
}

std::optional<int64_t> Entry::Value(std::string_view key) const {
    const auto found = values.find(std::string(key));
    if (found == values.end()) return std::nullopt;
    return found->second;
}

const Entry* Registry::Find(std::string_view stringId) const {
    for (const Entry& entry : entries) {
        if (entry.stringId == stringId) return &entry;
    }
    return nullptr;
}

const Entry* Registry::FindId(uint32_t id) const {
    for (const Entry& entry : entries) {
        if (entry.id == id) return &entry;
    }
    return nullptr;
}

Entry* Registry::FindMutable(std::string_view stringId) {
    for (Entry& entry : entries) {
        if (entry.stringId == stringId) return &entry;
    }
    return nullptr;
}

uint32_t Registry::VanillaCount() const {
    uint32_t count = 0;
    for (const Entry& entry : entries) count += entry.Vanilla() ? 1 : 0;
    return count;
}

uint32_t Registry::Size() const {
    uint32_t size = 0;
    for (const Entry& entry : entries) size = std::max(size, entry.id + 1);
    return size;
}

bool Registry::InExtendedRange(uint32_t id) const { return InRanges(extended, id); }

uint32_t Registry::ExtendedCapacity() const {
    uint32_t count = 0;
    for (const Range& range : extended) count += range.last - range.first + 1;
    return count;
}

uint32_t Limit(const Registry& registry, Over over, Body body, uint32_t vanilla, int32_t delta, int walk) {
    if (over == Over::Split || body == Body::Write || body == Body::Fixed) return vanilla;
    if (over == Over::Ids) return static_cast<uint32_t>(std::max<int64_t>(0, int64_t{registry.Size()} + delta));
    if (walk == static_cast<int>(tables::Fill::Order)) return vanilla;
    return vanilla + registry.AddedCount();
}

std::optional<uint32_t> IdMap::Find(Kind kind, std::string_view stringId) const {
    for (const MapEntry& entry : entries) {
        if (entry.kind == kind && entry.stringId == stringId) return entry.id;
    }
    return std::nullopt;
}

bool IdMap::Holds(Kind kind, uint32_t id) const {
    for (const MapEntry& entry : entries) {
        if (entry.kind == kind && entry.id == id) return true;
    }
    return false;
}

bool IsValidName(std::string_view name) {
    if (name.empty() || name.size() > kMaxNameLength) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && (i == 0 || (c != '_' && c != '-'))) return false;
    }
    return true;
}

MapParse ParseIdMap(std::string_view text, const std::string& shown,
                    const std::array<std::vector<Range>, kKindCount>& ranges) {
    MapParse result;
    const std::optional<TomlValue> root = ParseToml(text, shown, result.errors);
    if (!root) return result;
    const TomlValue& doc = *root;
    bool format = false;
    for (const auto& [key, value] : doc.as_table()) {
        if (key == "format") {
            if (!value.is_table() || !value.contains("version") || !value.at("version").is_integer()) {
                result.errors.push_back(At(shown, ValueLine(value)) + ": [format] needs version = " + std::to_string(kIdMapFormat));
                continue;
            }
            const int64_t version = value.at("version").as_integer();
            if (version != kIdMapFormat) {
                result.errors.push_back(At(shown, ValueLine(value)) + ": format version " + std::to_string(version) +
                                        (version > kIdMapFormat ? " is newer than this runtime's " : " is not ") +
                                        std::to_string(kIdMapFormat));
                continue;
            }
            format = true;
            continue;
        }
        const std::optional<Kind> kind = KindFromName(key);
        if (!kind || !value.is_table()) {
            result.errors.push_back(At(shown, ValueLine(value)) + ": '" + key + "' is not a registry table");
            continue;
        }
        std::set<uint32_t> ids;
        for (const auto& [stringId, id] : value.as_table()) {
            std::string mod, name;
            const int line = ValueLine(id);
            if (!SplitStringId(stringId, mod, name) || mod == "vanilla") {
                result.errors.push_back(At(shown, line) + ": '" + stringId + "' is not <mod>:<name>");
                continue;
            }
            if (!id.is_integer() || id.as_integer() < 0 || id.as_integer() > 0xFFFF) {
                result.errors.push_back(At(shown, line) + ": the id of '" + stringId + "' is not a number");
                continue;
            }
            const uint32_t number = static_cast<uint32_t>(id.as_integer());
            if (!InRanges(ranges[static_cast<size_t>(*kind)], number)) {
                result.errors.push_back(At(shown, line) + ": " + key + " id " + Hex(number) + " of '" + stringId +
                                        "' is outside the extended ids (" + RangesText(ranges[static_cast<size_t>(*kind)]) + ")");
                continue;
            }
            if (!ids.insert(number).second) {
                result.errors.push_back(At(shown, line) + ": " + key + " id " + Hex(number) + " is held twice");
                continue;
            }
            result.map.entries.push_back({*kind, stringId, number});
        }
    }
    // Phase 9 step 2: item and hazard ids are one block, so one id in both tables is held twice.
    for (const MapEntry& a : result.map.entries) {
        for (const MapEntry& b : result.map.entries) {
            if (a.kind < b.kind && SharesIds(a.kind, b.kind) && a.id == b.id) {
                result.errors.push_back(shown + ": " + KindName(b.kind) + " id " + Hex(b.id) + " of '" + b.stringId +
                                        "' is held twice (the " + KindName(a.kind) + " '" + a.stringId +
                                        "' has it; item and hazard ids are one block)");
            }
        }
    }
    if (!format && result.errors.empty()) result.errors.push_back(shown + ": no [format] version = 1");
    std::stable_sort(result.map.entries.begin(), result.map.entries.end(), [](const MapEntry& a, const MapEntry& b) {
        return a.kind != b.kind ? a.kind < b.kind : a.id < b.id;
    });
    return result;
}

std::string RenderIdMap(const IdMap& map) {
    std::ostringstream out;
    out << "# USA/ModSaves/ids.toml: the extended ids of this installation's mod entries (mod system phase 4,\n"
           "# docs/mod-system-phase4.md G11). Written by the runtime at start-up. An entry keeps its id for good, also\n"
           "# while its mod is removed; deleting a line frees that id for the next new entry.\n\n"
        << "[format]\nversion = " << kIdMapFormat << "\n";
    std::vector<MapEntry> entries = map.entries;
    std::stable_sort(entries.begin(), entries.end(), [](const MapEntry& a, const MapEntry& b) {
        return a.kind != b.kind ? a.kind < b.kind : a.id < b.id;
    });
    for (const KindInfo& info : kKinds) {
        bool header = false;
        for (const MapEntry& entry : entries) {
            if (entry.kind != info.kind) continue;
            if (!header) out << "\n[" << info.name << "]\n";
            header = true;
            out << '"' << entry.stringId << "\" = " << Hex(entry.id) << "\n";
        }
    }
    return out.str();
}

Declaration ParseDeclaration(std::string_view text, const std::string& shown, const std::string& mod, Kind kind,
                             bool folderFile, const std::string& defaultName, std::vector<ReportLine>& report,
                             bool* ok) {
    Declaration declaration;
    declaration.kind = kind;
    declaration.mod = mod;
    declaration.file = shown;
    *ok = false;
    const KindInfo& info = Info(kind);
    std::vector<std::string> errors;
    const std::optional<TomlValue> root = ParseToml(text, shown, errors);
    if (!root) {
        for (const std::string& error : errors) report.push_back({ReportLine::Level::Error, mod, error + " (file skipped)"});
        return declaration;
    }
    const TomlValue& doc = *root;
    const auto warn = [&](int line, const std::string& message) {
        report.push_back({ReportLine::Level::Warning, mod, At(shown, line) + ": " + message});
    };
    const auto error = [&](int line, const std::string& message) {
        report.push_back({ReportLine::Level::Error, mod, At(shown, line) + ": " + message});
    };
    // Phase 5 step 2: the stage keys of mods/stage_content.h are read by the stage plan, not here.
    const bool stage = kind == Kind::Stage;
    // Phase 6 step 2: the character keys of mods/chara_content.h are read by the character plan.
    const bool character = kind == Kind::Character;
    for (const auto& [key, value] : doc.as_table()) {
        if (key == info.name || key == "flags") continue;
        // Phase 6 step 9: [voices] of a new fighter's character.toml is read by the voice plan (mods/chara_voices.h).
        if (character && key == "voices") {
            if (!folderFile) warn(ValueLine(value), "[voices] is read only in a new fighter's character.toml (ignored)");
            continue;
        }
        // Phase 9 step 16: [unlock] of a new support (mods/support_content.h, the extended record's support rows).
        if (kind == Kind::Support && key == "unlock" && folderFile) continue;
        if (character && (key == "files" || key == "stats" || key == "unlock")) {
            if (key == "files" && value.is_table()) {
                for (const char* role : {"a", "b", "c"}) {
                    if (value.contains(role)) declaration.roles.insert(role);
                }
            }
            continue;
        }
        warn(ValueLine(value), stage ? "'" + key + "' is not read yet (stage slot providers and gimmicks come with later "
                                                   "steps of phase 5; ignored)"
                                     : "'" + key + "' is read by " + info.phase + " (ignored in phase 4)");
    }
    if (!doc.contains(info.name) || !doc.at(info.name).is_table()) {
        error(0, std::string("no [") + info.name + "] table (file skipped)");
        return declaration;
    }
    const TomlValue& head = doc.at(info.name);
    declaration.line = ValueLine(head);
    const auto text_of = [&](const char* key, std::string& out) {
        if (!head.contains(key)) return;
        if (!head.at(key).is_string()) {
            error(ValueLine(head.at(key)), std::string(key) + " must be a string (ignored)");
            return;
        }
        out = head.at(key).as_string();
    };
    std::string id;
    text_of("edit", declaration.edit);
    text_of("id", id);
    text_of("base", declaration.base);
    text_of("save_fallback", declaration.saveFallback);
    if (head.contains("visible")) {
        if (head.at("visible").is_boolean()) declaration.visible = head.at("visible").as_boolean();
        else error(ValueLine(head.at("visible")), "visible must be true or false (ignored)");
    }
    for (const auto& [key, value] : head.as_table()) {
        if (key == "edit" || key == "id" || key == "base" || key == "save_fallback" || key == "visible") continue;
        if (stage && (key == "name" || key == "help" || key == "icon" || key == "name_picture" || key == "music" || key == "files" ||
                      key == "spawn_points")) {
            continue;
        }
        if (character && (key == "name" || key == "code" || key == "supports")) continue;  // phase 6 step 2
        if (kind == Kind::Support && (key == "code" || key == "files" || key == "icon")) continue;  // phase 9 steps 9, 16 (mods/support_content.h)
        warn(ValueLine(value), stage ? "'" + key + "' is not a key of [stage] (ignored)"
                                     : std::string("'") + key + "' is read by " + info.phase + " (ignored in phase 4)");
    }
    if (folderFile && !declaration.edit.empty()) {
        error(declaration.line, std::string("an edit is content/") + info.folder + "/<name>.toml, not a " + info.name +
                                    ".toml of a folder (file skipped)");
        return declaration;
    }
    if (!folderFile && declaration.edit.empty()) {
        error(declaration.line, std::string("a new ") + info.name + " is content/" + info.folder + "/<name>/" +
                                    info.name + ".toml; this file needs edit = \"vanilla:<name>\" (file skipped)");
        return declaration;
    }
    if (!declaration.edit.empty()) {
        for (const char* key : {"id", "base", "save_fallback", "visible"}) {
            if (head.contains(key)) warn(ValueLine(head.at(key)), std::string("'") + key + "' is not read in an edit (ignored)");
        }
        declaration.base.clear();
        declaration.saveFallback.clear();
        declaration.visible.reset();
    } else {
        declaration.name = id.empty() ? defaultName : id;
        if (!IsValidName(declaration.name)) {
            error(declaration.line, "'" + declaration.name + "' is not a name ([a-z0-9][a-z0-9_-]*, at most " +
                                        std::to_string(kMaxNameLength) + " characters; file skipped)");
            return declaration;
        }
        if (!id.empty() && id != defaultName) {
            report.push_back({ReportLine::Level::Note, mod,
                              At(shown, declaration.line) + ": the entry is '" + mod + ":" + id +
                                  "' (its id), not the folder name '" + defaultName + "'"});
        }
    }
    if (doc.contains("flags")) {
        const TomlValue& flags = doc.at("flags");
        if (!flags.is_table()) {
            error(ValueLine(flags), "[flags] must be a table (ignored)");
        } else {
            for (const auto& [field, value] : flags.as_table()) {
                if (value.is_boolean()) {
                    declaration.flags[field] = {value.as_boolean() ? 1u : 0u, true};
                } else if (value.is_integer() && value.as_integer() >= 0 && value.as_integer() <= 0xFFFFFFFFll) {
                    declaration.flags[field] = {static_cast<uint32_t>(value.as_integer()), false};
                } else {
                    error(ValueLine(value), "flag '" + field + "' must be true, false or a number (ignored)");
                    continue;
                }
                declaration.flagLines[field] = ValueLine(value);
            }
        }
    }
    *ok = true;
    return declaration;
}

// Phase 6 step 2: the costume files of fighter <mod>:<name>: every .toml in its folder's costumes/, and every
// content/costumes/*.toml whose [costume] character names it ("<mod>:<name>" or "<name>"). The costume registry
// (phase 6 step 3) reads them; this only counts them for the refusal of a fighter without a base.
static uint32_t CountCostumes(const fs::path& modFolder, const std::string& mod, const std::string& name, const fs::path& folder) {
    uint32_t count = 0;
    std::error_code ec;
    if (!folder.empty() && fs::is_directory(folder / "costumes", ec)) {
        for (const fs::directory_entry& item : fs::directory_iterator(folder / "costumes", ec)) {
            if (item.path().extension() == ".toml") ++count;
        }
    }
    const fs::path shared = modFolder / kContentFolder / "costumes";
    if (fs::is_directory(shared, ec)) {
        for (const fs::directory_entry& item : fs::directory_iterator(shared, ec)) {
            if (item.path().extension() != ".toml") continue;
            std::ifstream stream(item.path(), std::ios::binary);
            std::ostringstream text;
            text << stream.rdbuf();
            std::vector<std::string> errors;
            const std::optional<TomlValue> root = ParseToml(text.str(), Utf8(item.path().filename()), errors);
            if (!root || !root->contains("costume") || !root->at("costume").is_table()) continue;
            const TomlValue& head = root->at("costume");
            if (!head.contains("character") || !head.at("character").is_string()) continue;
            const std::string& fighter = head.at("character").as_string();
            if (fighter == mod + ":" + name || fighter == name) ++count;
        }
    }
    return count;
}

std::vector<Declaration> CollectContent(const fs::path& modFolder, const std::string& mod, std::vector<ReportLine>& report) {
    std::vector<Declaration> declarations;
    for (const KindInfo& info : kKinds) {
        if (info.folder == nullptr || info.ownContent) continue;  // phase 9: status_content / item_content read these
        const fs::path folder = modFolder / kContentFolder / info.folder;
        std::error_code ec;
        if (!fs::is_directory(folder, ec)) continue;
        std::vector<fs::directory_entry> items;
        for (const fs::directory_entry& item : fs::directory_iterator(folder, ec)) items.push_back(item);
        std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.path().filename() < b.path().filename(); });
        const std::string shownFolder = std::string(kContentFolder) + "/" + info.folder + "/";
        for (const fs::directory_entry& item : items) {
            const std::string leaf = Utf8(item.path().filename());
            fs::path file;
            std::string shown, name;
            bool folderFile = false;
            if (item.is_directory(ec)) {
                file = item.path() / (std::string(info.name) + ".toml");
                shown = shownFolder + leaf + "/" + info.name + ".toml";
                name = leaf;
                folderFile = true;
                if (!fs::is_regular_file(file, ec)) {
                    report.push_back({ReportLine::Level::Warning, mod,
                                      shownFolder + leaf + "/: no " + info.name + ".toml (folder skipped)"});
                    continue;
                }
            } else if (item.path().extension() == ".toml") {
                file = item.path();
                shown = shownFolder + leaf;
                name = Utf8(item.path().stem());
            } else {
                report.push_back({ReportLine::Level::Warning, mod, shownFolder + leaf + ": not a .toml file or a folder (ignored)"});
                continue;
            }
            std::ifstream stream(file, std::ios::binary);
            std::ostringstream text;
            text << stream.rdbuf();
            if (!stream && !stream.eof()) {
                report.push_back({ReportLine::Level::Error, mod, shown + ": cannot be read"});
                continue;
            }
            bool ok = false;
            Declaration declaration = ParseDeclaration(text.str(), shown, mod, info.kind, folderFile, name, report, &ok);
            // Phase 6 step 2 (mods/chara_content.h I1): the costume files of an added fighter.
            if (ok && info.kind == Kind::Character && declaration.edit.empty()) {
                declaration.costumes = CountCostumes(modFolder, mod, declaration.name, folderFile ? item.path() : fs::path());
            }
            if (ok) declarations.push_back(std::move(declaration));
        }
    }
    return declarations;
}

BuildResult Build(const std::vector<tables::EmbeddedFile>& files, const std::vector<Declaration>& declarations,
                  const BuildOptions& options) {
    BuildResult result;
    Set& set = result.set;
    LoadVanilla(files, set, result.report);
    ApplyVanillaFlags(options.flags, set);
    set.flagsKnown = options.flags != nullptr;
    std::array<std::map<std::string, FieldInfo>, kKindCount>& fields = set.fields;
    for (const KindInfo& info : kKinds) fields[static_cast<size_t>(info.kind)] = FieldsOf(options.flags, info.kind);
    if (set.flagsKnown) {
        // Phase 6 step 11: the hook fields of the character switches (HookFieldFlags).
        ApplyVanillaFlags(&kHookFields, set);
        for (const KindInfo& info : kKinds) {
            for (auto& [field, known] : FieldsOf(&kHookFields, info.kind)) fields[static_cast<size_t>(info.kind)][field] = known;
        }
    }
    std::set<std::string> assigned[kKindCount];

    // The map of the installation (G11).
    std::array<std::vector<Range>, kKindCount> ranges;
    for (size_t k = 0; k < kKindCount; ++k) ranges[k] = set.registries[k].extended;
    if (options.mapText) {
        MapParse parsed = ParseIdMap(*options.mapText, options.mapShown, ranges);
        if (parsed.Ok()) {
            set.map = std::move(parsed.map);
        } else {
            result.mapRefused = true;
            result.mapChanged = true;
            std::string why = parsed.errors.front();
            if (parsed.errors.size() > 1) why += " (and " + std::to_string(parsed.errors.size() - 1) + " more)";
            result.report.push_back({ReportLine::Level::Error, "",
                                     "the id map is refused: " + why + "; it is kept as " + options.mapShown +
                                         ".bad and a new map is made, so every mod entry gets a new id"});
        }
    }

    // Adds, in load order: an id from the map, else the lowest free one.
    std::set<std::string> declared[kKindCount];
    for (const Declaration& declaration : declarations) {
        if (!declaration.edit.empty()) continue;
        Registry& registry = set.Of(declaration.kind);
        const KindInfo& info = Info(declaration.kind);
        const std::string where = At(declaration.file, declaration.line);
        const std::string stringId = declaration.mod + ":" + declaration.name;
        const auto refuse = [&](const std::string& why) {
            result.report.push_back({ReportLine::Level::Error, declaration.mod, where + ": " + stringId + " refused: " + why});
            ++result.refused;
        };
        if (info.folder == nullptr || registry.extended.empty()) {
            refuse(std::string("mods add no ") + info.name + " entries in phase 4");
            continue;
        }
        if (!declared[static_cast<size_t>(declaration.kind)].insert(stringId).second) {
            refuse(std::string("a second ") + info.name + " of that name in the mod");
            continue;
        }
        Entry entry;
        entry.stringId = stringId;
        entry.mod = declaration.mod;
        entry.name = declaration.name;
        entry.file = declaration.file;
        entry.line = declaration.line;
        // Phase 5 step 9 (docs/mod-system-phase5.md H4, H11): a stage's visible = true is honoured (the runtime stage
        // select pages show it), and a character's since phase 6 step 7 (the character select's runtime pages,
        // mods/chara_pages.h); the other kinds stay hidden until their phase. Phase 9 step 2: a status, item effect,
        // item or hazard is visible (its module gives it no visible key; `hidden` is an edit's).
        // Phase 9 step 16: a support's visible = true too (the character select's support pages, mods/support_pages.h).
        entry.visible = info.ownContent ||
                        ((declaration.kind == Kind::Stage || declaration.kind == Kind::Character ||
                          declaration.kind == Kind::Support) && declaration.visible.value_or(false));
        // Phase 5 step 2 (docs/mod-system-phase5.md H1): a stage plays as its base, one of the 34 stages with a hook
        // record (ids 0-0x21); db0-db7 have neither a record nor files.
        if (declaration.kind == Kind::Stage && declaration.base.empty()) {
            refuse("no base: a stage needs base = \"vanilla:<code>\" (one of the 34 stages with a hook record, ids "
                   "0-0x21) until a stage can bring all 18 hook slots of its own");
            continue;
        }
        if (declaration.kind == Kind::Stage) {
            const Entry* base = VanillaEntry(registry, declaration.base);
            if (base != nullptr && base->id >= 0x22) {
                refuse("base '" + declaration.base + "' has no hook record and no files (ids 0x22-0x29, db0-db7, are no "
                       "base; a base is one of the ids 0-0x21)");
                continue;
            }
        }
        // Phase 6 step 2 (mods/chara_content.h I1): a fighter without a base takes the template's body rows and must
        // bring its own battle packs and a costume.
        if (declaration.kind == Kind::Character && declaration.base.empty()) {
            std::string missing;
            for (const char* role : {"a", "b", "c"}) {
                if (declaration.roles.count(role) == 0) missing += (missing.empty() ? "" : ", ") + std::string("files.") + role;
            }
            if (!missing.empty()) {
                refuse("no base and no " + missing + ": a fighter without a base gives its battle packs a, b and c (or "
                       "names base = \"vanilla:<code>\")");
                continue;
            }
            if (declaration.costumes == 0) {
                refuse("no base and no costume: a fighter without a base needs a costume file (content/costumes/*.toml "
                       "with character = \"" + stringId + "\", or content/characters/" + declaration.name + "/costumes/*.toml)");
                continue;
            }
        }
        if (!declaration.base.empty()) {
            const Entry* base = VanillaEntry(registry, declaration.base);
            if (base == nullptr) {
                refuse("base '" + declaration.base + "' is not a vanilla " + info.name +
                       (registry.Find(declaration.base) != nullptr ? " (a base is a vanilla entry)" : ""));
                continue;
            }
            entry.base = base->id;
            entry.flags = base->flags;
        }
        if (!declaration.saveFallback.empty()) {
            const Entry* fallback = VanillaEntry(registry, declaration.saveFallback);
            if (fallback == nullptr) {
                result.report.push_back({ReportLine::Level::Error, declaration.mod,
                                         where + ": save_fallback '" + declaration.saveFallback + "' of " + stringId +
                                             " is not a vanilla " + info.name +
                                             "; the memory card gets the field's empty value instead"});
            } else {
                entry.saveFallback = fallback->id;
            }
        }
        if (declaration.visible.value_or(false) && declaration.kind != Kind::Stage && declaration.kind != Kind::Character &&
            declaration.kind != Kind::Support) {
            result.report.push_back({ReportLine::Level::Note, declaration.mod,
                                     where + ": " + stringId + " stays hidden (visible = false) until " + info.phase +
                                         " makes added " + info.name + " entries playable"});
        }
        // Its id.
        std::optional<uint32_t> id = set.map.Find(declaration.kind, stringId);
        std::string state = "kept";
        if (!id) {
            // Phase 9 step 2: an id of a shared block (item and hazard) is free only when no registry of the block and
            // no map entry of it holds it.
            const auto free = [&](uint32_t candidate) {
                for (const KindInfo& other : kKinds) {
                    if (!SharesIds(declaration.kind, other.kind)) continue;
                    if (set.map.Holds(other.kind, candidate) || set.Of(other.kind).FindId(candidate) != nullptr) return false;
                }
                return true;
            };
            for (const Range& range : registry.extended) {
                for (uint32_t candidate = range.first; candidate <= range.last && !id; ++candidate) {
                    if (free(candidate)) id = candidate;
                }
                if (id) break;
            }
            state = "assigned";
            if (!id) {
                uint32_t reserved = 0;
                for (const MapEntry& held : set.map.entries) {
                    if (held.kind == declaration.kind && registry.Find(held.stringId) == nullptr) ++reserved;
                }
                refuse(std::string("no free ") + info.name + " id (" + RangesText(registry.extended) + ": " +
                       std::to_string(registry.ExtendedCapacity()) + " ids, " + std::to_string(reserved) +
                       " reserved for entries that are not loaded; deleting a line of " + options.mapShown +
                       " frees its id)");
                continue;
            }
            set.map.entries.push_back({declaration.kind, stringId, *id});
            assigned[static_cast<size_t>(declaration.kind)].insert(stringId);
            result.mapChanged = true;
            ++result.assigned;
        } else {
            ++result.kept;
        }
        entry.id = *id;
        if (!set.flagsKnown && !declaration.flags.empty()) {
            result.report.push_back({ReportLine::Level::Note, declaration.mod,
                                     where + ": the [flags] of " + stringId +
                                         " are not checked (no tables layout is linked: a --no-tables build)"});
        }
        // Its own flags over the base's.
        for (const auto& [field, value] : declaration.flags) {
            const int line = declaration.flagLines.count(field) ? declaration.flagLines.at(field) : declaration.line;
            const auto known = fields[static_cast<size_t>(declaration.kind)].find(field);
            if (set.flagsKnown && known == fields[static_cast<size_t>(declaration.kind)].end()) {
                result.report.push_back({ReportLine::Level::Warning, declaration.mod,
                                         At(declaration.file, line) + ": '" + field + "' is not a " + info.name +
                                             " flag of tables.toml (ignored)"});
                continue;
            }
            if (set.flagsKnown && known->second.value == value.second) {
                result.report.push_back({ReportLine::Level::Warning, declaration.mod,
                                         At(declaration.file, line) + ": '" + field + "' is " +
                                             (known->second.value ? "a value field (a number)" : "true or false") + " (ignored)"});
                continue;
            }
            const uint32_t was = entry.Flag(field);
            entry.flags[field] = value.first;
            set.flagChanges.push_back({declaration.kind, stringId, field, value.first, was, declaration.mod,
                                       entry.base >= 0 ? "base" : "vanilla"});
        }
        result.log.push_back("[mods] registry " + std::string(info.name) + " " + Hex(entry.id) + " = " + stringId + " (" +
                             state + (entry.base >= 0 ? ", base " + registry.FindId(static_cast<uint32_t>(entry.base))->stringId : "") +
                             (entry.visible ? ", visible)" : ", hidden)"));
        registry.entries.push_back(std::move(entry));
    }

    // Edits, in load order: later values win.
    for (const Declaration& declaration : declarations) {
        if (declaration.edit.empty()) continue;
        Registry& registry = set.Of(declaration.kind);
        const KindInfo& info = Info(declaration.kind);
        const std::string where = At(declaration.file, declaration.line);
        Entry* entry = registry.FindMutable(declaration.edit);
        if (entry == nullptr) {
            result.report.push_back({ReportLine::Level::Error, declaration.mod,
                                     where + ": edit '" + declaration.edit + "' names no " + info.name +
                                         " entry (vanilla:<name>, or <mod>:<name> of a mod that is on; file skipped)"});
            continue;
        }
        // Phase 9 step 2: an edit of a status, item effect, item or hazard may hide the entry (or show it again); its
        // other fields are its module's (mods/status_content.h, mods/item_content.h).
        if (info.ownContent) {
            if (declaration.visible) {
                entry->visible = *declaration.visible;
                result.log.push_back("[mods] registry " + std::string(info.name) + " " + Hex(entry->id) + " = " +
                                     entry->stringId + " " + (entry->visible ? "shown" : "hidden") + " by " + declaration.mod);
            }
        } else if (declaration.flags.empty()) {
            result.report.push_back({ReportLine::Level::Note, declaration.mod, where + ": the edit of " + entry->stringId +
                                                                                    " sets no flag"});
        }
        for (const auto& [field, value] : declaration.flags) {
            const int line = declaration.flagLines.count(field) ? declaration.flagLines.at(field) : declaration.line;
            const auto known = fields[static_cast<size_t>(declaration.kind)].find(field);
            if (set.flagsKnown && known == fields[static_cast<size_t>(declaration.kind)].end()) {
                result.report.push_back({ReportLine::Level::Warning, declaration.mod,
                                         At(declaration.file, line) + ": '" + field + "' is not a " + info.name +
                                             " flag of tables.toml (ignored)"});
                continue;
            }
            if (set.flagsKnown && known->second.value == value.second) {
                result.report.push_back({ReportLine::Level::Warning, declaration.mod,
                                         At(declaration.file, line) + ": '" + field + "' is " +
                                             (known->second.value ? "a value field (a number)" : "true or false") + " (ignored)"});
                continue;
            }
            if (set.flagsKnown && known->second.mask && entry->Vanilla()) {
                result.report.push_back({ReportLine::Level::Warning, declaration.mod,
                                         At(declaration.file, line) + ": '" + field + "' of " + entry->stringId +
                                             " cannot be edited: the game tests it as 1 << id (a mask quirk, G8; ignored)"});
                continue;
            }
            std::string over = "vanilla";
            for (auto it = set.flagChanges.rbegin(); it != set.flagChanges.rend(); ++it) {
                if (it->kind == declaration.kind && it->stringId == entry->stringId && it->field == field) {
                    over = it->mod;
                    break;
                }
            }
            if (over == "vanilla" && !entry->Vanilla()) over = entry->mod;
            const uint32_t was = entry->Flag(field);
            entry->flags[field] = value.first;
            set.flagChanges.push_back({declaration.kind, entry->stringId, field, value.first, was, declaration.mod, over});
        }
    }

    // Every id of the map, and where it stands.
    for (const MapEntry& held : set.map.entries) {
        const Entry* entry = set.Of(held.kind).Find(held.stringId);
        IdState state{held.kind, held.stringId, held.id, "reserved"};
        if (entry != nullptr) {
            state.state = assigned[static_cast<size_t>(held.kind)].count(held.stringId) ? "assigned" : "kept";
        } else {
            ++result.reserved;
            result.report.push_back({ReportLine::Level::Note, "",
                                     std::string(KindName(held.kind)) + " id " + Hex(held.id) + " stays reserved for " +
                                         held.stringId + ", which is not loaded (its mod is off or removed)"});
        }
        set.ids.push_back(std::move(state));
    }
    std::stable_sort(set.ids.begin(), set.ids.end(), [](const IdState& a, const IdState& b) {
        return a.kind != b.kind ? a.kind < b.kind : a.id < b.id;
    });
    result.mapText = RenderIdMap(set.map);
    return result;
}

uint32_t MaskBits(const Set& set, const tables::Flags* flags, Kind kind, uint32_t at, uint32_t id) {
    if (id < 0x20) return 1u << id;
    const Entry* entry = set.Of(kind).FindId(id);
    if (entry == nullptr || flags == nullptr) return 0;
    uint32_t bits = 0;
    for (uint32_t i = 0; i < flags->maskCount; ++i) {
        const tables::MaskRow& row = flags->masks[i];
        if (row.at != at || row.key == nullptr || std::string_view(row.key) != KindName(kind)) continue;
        if (entry->Flag(row.field) != 0) bits |= row.mask;
    }
    return bits;
}

namespace {

const Registry* RegistryOf(const Set& set, const char* key) {
    if (key == nullptr) return nullptr;
    const std::optional<Kind> kind = KindFromName(key);
    // Phase 9 step 2: the phase 9 registries do not size the words and tables of their keys; step 6 widens the `item`
    // count 80126040 and the `hit_type` words through count spaces (PlanWords, docs/mod-system-phase9.md TQ1).
    if (!kind || Info(*kind).ownContent) return nullptr;
    const Registry& registry = set.Of(*kind);
    return registry.entries.empty() ? nullptr : &registry;
}

void PutBig32(tables::GuestMemory& memory, uint32_t address, uint32_t value, WordsResult& result) {
    const uint8_t bytes[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                              static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    if (!memory.Write(address, bytes, 4)) {
        char text[64];
        std::snprintf(text, sizeof(text), "cannot write the word at 0x%08X", address);
        result.problems.push_back(text);
    }
}

uint32_t VanillaSlw(uint32_t id) { return (id & 0x20u) != 0 ? 0u : 1u << (id & 31u); }

std::string BoundWhat(const tables::BoundWord& bound) {
    std::string text = bound.over == tables::BoundOver::Ids ? "ids/" : "entries/";
    text += bound.body == tables::BoundBody::Order ? "order" : bound.body == tables::BoundBody::Read ? "read" : "write";
    if (bound.stepBytes != 0) text += " (copy steps)";
    return text;
}

// The vanilla value a flag set gives (key, field, id): what the vanilla code tests.
uint32_t VanillaFlag(const tables::Flags* flags, std::string_view key, std::string_view field, uint32_t id) {
    if (flags == nullptr) return 0;
    for (uint32_t i = 0; i < flags->setCount; ++i) {
        const tables::FlagSet& set = flags->sets[i];
        if (set.key == nullptr || set.field == nullptr || key != set.key || field != set.field) continue;
        for (uint32_t k = 0; k < set.count; ++k) {
            if (set.ids[k] == id) return set.value;
        }
    }
    return 0;
}

}  // namespace

WordsResult PlanWords(const tables::Words& words, const Set& set, const CountSpaces& spaces) {
    WordsResult result;
    // Phase 9 step 6 (TQ1): the rows appended to the tables of a key no registry sizes.
    const auto spaceOf = [&](const char* key) -> const CountSpace* {
        if (key == nullptr || RegistryOf(set, key) != nullptr) return nullptr;
        for (const CountSpace& space : spaces) {
            if (space.key == key && space.added != 0) return &space;
        }
        return nullptr;
    };
    for (uint32_t i = 0; i < words.boundCount; ++i) {
        const tables::BoundWord& bound = words.bounds[i];
        uint32_t value = bound.vanilla;
        if (const CountSpace* space = spaceOf(bound.key)) {
            const bool counts = bound.over == tables::BoundOver::Entries && bound.body != tables::BoundBody::Write &&
                                bound.stepBytes == 0 && bound.walk != static_cast<int32_t>(tables::Fill::Order);
            if (counts) value = bound.vanilla + space->added;
        } else if (const Registry* registry = RegistryOf(set, bound.key)) {
            const Over over = bound.over == tables::BoundOver::Ids ? Over::Ids : Over::Entries;
            const Body body = bound.body == tables::BoundBody::Order ? Body::Order
                              : bound.body == tables::BoundBody::Read ? Body::Read
                                                                      : Body::Write;
            // An ids row whose immediate is not the vanilla registry's size + delta covers fewer ids than the registry
            // (stage 800626DC: cmplwi 0x21 over the 34 stages with spawn points, of 42): widening it would let vanilla
            // ids through that the game keeps out, so it stays vanilla until its system's phase.
            const bool subset = over == Over::Ids && int64_t{bound.vanilla} != int64_t{registry->VanillaCount()} + bound.delta;
            value = bound.stepBytes != 0 || subset ? bound.vanilla : Limit(*registry, over, body, bound.vanilla, bound.delta, bound.walk);
        } else if (bound.stepBytes != 0 && bound.copySteps != 0) {
            value = bound.copySteps;
        }
        ++result.bounds;
        if (value != bound.vanilla) result.widened.push_back({bound.at, bound.key ? bound.key : "", BoundWhat(bound), bound.vanilla, value});
    }
    for (uint32_t i = 0; i < words.endCount; ++i) {
        const tables::EndWord& end = words.ends[i];
        const Registry* registry = RegistryOf(set, end.key);
        const CountSpace* space = spaceOf(end.key);
        const uint32_t value = registry != nullptr ? std::max(registry->Size(), end.rows)
                               : space != nullptr  ? end.rows + space->added
                                                   : end.rows;
        ++result.ends;
        if (value != end.rows) {
            result.widened.push_back({end.at, end.key ? end.key : "", std::string("end of ") + (end.table ? end.table : "?"), end.rows, value});
        }
    }
    return result;
}

WordsResult WriteWords(const tables::Words& words, const Set& set, const tables::Flags* flags, tables::GuestMemory& memory,
                       const CountSpaces& spaces) {
    WordsResult result = PlanWords(words, set, spaces);
    const WordsResult planned = result;
    // The bound words, in the order PlanWords gave them.
    for (uint32_t i = 0; i < words.boundCount; ++i) {
        const tables::BoundWord& bound = words.bounds[i];
        uint32_t value = bound.vanilla;
        for (const WordValue& widened : planned.widened) {
            if (widened.at == bound.at && widened.what.rfind("end of ", 0) != 0) value = widened.value;
        }
        PutBig32(memory, bound.word, value, result);
    }
    for (uint32_t i = 0; i < words.endCount; ++i) {
        const tables::EndWord& end = words.ends[i];
        uint32_t value = end.rows;
        for (const WordValue& widened : planned.widened) {
            if (widened.at == end.at && widened.what.rfind("end of ", 0) == 0) value = widened.value;
        }
        PutBig32(memory, end.word, value, result);
    }
    // The registry fields' byte tables.
    for (uint32_t i = 0; i < words.flagTableCount; ++i) {
        const tables::FlagTable& table = words.flagTables[i];
        const Registry* registry = RegistryOf(set, table.key);
        uint8_t bytes[256] = {};
        for (uint32_t id = 0; id < 256; ++id) {
            uint32_t value = 0;
            if (registry != nullptr) {
                if (const Entry* entry = registry->FindId(id)) value = entry->Flag(table.field ? table.field : "");
            } else {
                value = VanillaFlag(flags, table.key ? table.key : "", table.field ? table.field : "", id);
            }
            bytes[id] = static_cast<uint8_t>(std::min<uint32_t>(value, 0xFF));
            if (bytes[id] != VanillaFlag(flags, table.key ? table.key : "", table.field ? table.field : "", id)) ++result.flagBytes;
        }
        if (!memory.Write(table.address, bytes, sizeof(bytes))) result.problems.push_back(std::string("cannot write the flag table of ") + (table.field ? table.field : "?"));
        ++result.flagTables;
    }
    // The split tables.
    for (uint32_t i = 0; i < words.splitCount; ++i) {
        const tables::SplitTable& split = words.splits[i];
        const Registry* registry = RegistryOf(set, split.key);
        const uint32_t limit = registry != nullptr ? registry->Size() : split.compare;
        uint8_t bytes[256] = {};
        for (uint32_t id = 0; id < 256; ++id) {
            bool forced = split.range && id >= split.hi;
            bool vanillaForced = forced;
            for (uint32_t r = 0; r < split.rangeCount; ++r) {
                const int64_t start = split.ranges[2 * r];
                const int64_t end = split.ranges[2 * r + 1] < 0 ? int64_t{limit} : split.ranges[2 * r + 1];
                const int64_t vanillaEnd = split.ranges[2 * r + 1] < 0 ? int64_t{split.compare} : split.ranges[2 * r + 1];
                if (int64_t{id} >= start && int64_t{id} < end) forced = true;
                if (int64_t{id} >= start && int64_t{id} < vanillaEnd) vanillaForced = true;
            }
            bytes[id] = forced ? 1 : 0;
            if (forced != vanillaForced) ++result.flagBytes;
        }
        if (!memory.Write(split.address, bytes, sizeof(bytes))) result.problems.push_back("cannot write a split table");
        ++result.splitTables;
    }
    // The mask word tables.
    for (uint32_t i = 0; i < words.maskCount; ++i) {
        const tables::MaskTable& mask = words.masks[i];
        const std::optional<Kind> kind = mask.key ? KindFromName(mask.key) : std::nullopt;
        uint8_t bytes[1024] = {};
        for (uint32_t id = 0; id < 256; ++id) {
            uint32_t value = VanillaSlw(id);
            if (id >= 0x20 && kind && set.Of(*kind).FindId(id) != nullptr) value = MaskBits(set, flags, *kind, mask.at, id);
            if (value != VanillaSlw(id)) ++result.flagBytes;
            bytes[4 * id] = static_cast<uint8_t>(value >> 24);
            bytes[4 * id + 1] = static_cast<uint8_t>(value >> 16);
            bytes[4 * id + 2] = static_cast<uint8_t>(value >> 8);
            bytes[4 * id + 3] = static_cast<uint8_t>(value);
        }
        if (!memory.Write(mask.address, bytes, sizeof(bytes))) result.problems.push_back("cannot write a mask table");
        ++result.maskTables;
    }
    return result;
}

tables::IdAnswer PatchIds::Name(std::string_view ns, const std::string& text, const std::string& mod) const {
    (void)mod;
    tables::IdAnswer answer;
    const std::optional<Kind> kind = KindFromName(ns);
    if (!kind) return answer;
    const Registry& registry = set_.Of(*kind);
    if (const Entry* entry = registry.Find(text)) {
        answer.id = entry->id;
        return answer;
    }
    const size_t colon = text.find(':');
    const std::string owner = colon == std::string::npos ? std::string() : text.substr(0, colon);
    const std::string name = colon == std::string::npos ? text : text.substr(colon + 1);
    const std::string kindName = KindName(*kind);
    if (owner == "vanilla") {
        answer.error = "'" + text + "' is no vanilla entry of the " + kindName + " registry (references: vault " +
                       registry.page + ")";
    } else if (std::find(modsOn_.begin(), modsOn_.end(), owner) == modsOn_.end()) {
        const std::optional<uint32_t> reserved = set_.map.Find(*kind, text);
        answer.error = "'" + text + "': no mod '" + owner + "' is on, so the " + kindName + " registry has no such entry" +
                       (reserved ? " (its id " + Hex(*reserved) + " stays reserved in the id map)" : std::string());
    } else {
        std::string names;
        for (const Entry& entry : registry.entries) {
            if (entry.mod == owner) names += (names.empty() ? "" : ", ") + entry.stringId;
        }
        answer.error = "'" + text + "': mod '" + owner + "' adds no " + kindName + " '" + name + "' (its " + kindName +
                       " entries: " + (names.empty() ? std::string("none") : names) + ")";
    }
    return answer;
}

tables::IdAnswer PatchIds::Number(std::string_view ns, int64_t number) const {
    tables::IdAnswer answer;
    const std::optional<Kind> kind = KindFromName(ns);
    if (!kind) return answer;
    const Registry& registry = set_.Of(*kind);
    const Entry* entry = number >= 0 && number <= 0xFFFFFFFF ? registry.FindId(static_cast<uint32_t>(number)) : nullptr;
    if (entry != nullptr && entry->Vanilla()) {
        answer.id = number;
        answer.warning = std::to_string(number) + " is a number, the phase 2 form; \"" + entry->stringId +
                         "\" names this entry (taken)";
    } else if (entry != nullptr) {
        answer.error = std::to_string(number) + " (" + Hex(static_cast<uint32_t>(number)) + ") is the extended id of '" +
                       entry->stringId + "' in this installation only; extended ids differ between installations, so "
                       "name it \"" + entry->stringId + "\"";
    } else {
        answer.error = std::to_string(number) + " is no vanilla entry of the " + std::string(KindName(*kind)) +
                       " registry; name an entry as \"vanilla:<code>\" or \"<mod>:<name>\"";
    }
    return answer;
}

std::vector<tables::ExtendedEntry> ExtendedEntries(const Set& set) {
    std::vector<tables::ExtendedEntry> out;
    for (const Registry& registry : set.registries) {
        // Phase 9 step 2: no rows for statuses, item effects, items and hazards (item.type_records is a searched
        // table whose id is at +8, not word 0: mods/item_types.h (step 6) fills it, docs/mod-system-phase9.md L7).
        if (Info(registry.kind).ownContent) continue;
        for (const Entry& entry : registry.entries) {
            if (entry.Vanilla()) continue;
            out.push_back({KindName(registry.kind), entry.id, entry.base});
        }
    }
    return out;
}

namespace {

std::mutex& LiveMutex() {
    static std::mutex mutex;
    return mutex;
}

Set& LiveSet() {
    static Set set;
    return set;
}

}  // namespace

const Set& Live() { return LiveSet(); }

void SetLive(Set set) {
    std::lock_guard<std::mutex> lock(LiveMutex());
    LiveSet() = std::move(set);
}

bool WriteIdMap(const fs::path& file, const std::string& text, bool keepBad, std::string& error) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec) {
        error = "cannot create " + file.parent_path().string() + ": " + ec.message();
        return false;
    }
    if (keepBad && fs::exists(file, ec)) {
        const fs::path bad = fs::path(file).concat(".bad");
        fs::remove(bad, ec);
        files::RenameOver(file, bad, ec);
        if (ec) {
            error = "cannot keep the refused map as " + bad.string() + ": " + ec.message();
            return false;
        }
    }
    const fs::path temp = fs::path(file).concat(".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "cannot write " + temp.string();
            return false;
        }
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out) {
            error = "cannot write " + temp.string();
            return false;
        }
    }
    files::RenameOver(temp, file, ec);
    if (ec) {
        fs::remove(temp, ec);
        error = "cannot rename " + temp.string() + " to " + file.string() + ": " + ec.message();
        return false;
    }
    return true;
}

}  // namespace mods::registry
