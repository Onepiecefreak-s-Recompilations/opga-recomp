// Battle items and hazards of mods (runtime/include/mods/item_content.h; mod system phase 9 step 2,
// docs/mod-system-phase9.md L1, L7-L10).
#include "mods/item_content.h"

#include <toml.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>

namespace mods::items {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;
using registry::Kind;
using statuses::KeyRule;

const std::vector<KeyRule> kItemKeys = {
    {"category", 6}, {"base", 6},      {"model", 6},  {"motion", 6},  {"attacks", 6},  {"touch", 12}, {"use", 0},
    {"life", 0},     {"uses", 0},      {"contents", 0}, {"ai", 12},   {"appear", 15}, {"look", 13},
};
const std::vector<KeyRule> kHazardKeys = {
    {"category", 6}, {"base", 6}, {"model", 6}, {"motion", 6}, {"attacks", 6}, {"life", 0}, {"look", 13},
};
const std::vector<KeyRule> kNoKeys;

std::string Hex(uint32_t value, int digits = 2) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%0*X", digits, value);
    return text;
}

std::string Number(double value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%g", value);
    return text;
}

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) { return line > 0 ? shown + ":" + std::to_string(line) : shown; }

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

int StepOf(Kind kind, std::string_view key) {
    for (const KeyRule& rule : KeysOf(kind)) {
        if (key == rule.key) return rule.step;
    }
    return -1;
}

bool IsNumber(const TomlValue& value) { return value.is_integer() || value.is_floating(); }
double AsNumber(const TomlValue& value) {
    return value.is_integer() ? static_cast<double>(value.as_integer()) : value.as_floating();
}

// A relative path that stays inside the mod folder.
bool InsideMod(const std::string& text) {
    const fs::path path = fs::path(std::u8string(text.begin(), text.end())).lexically_normal();
    if (path.empty() || path.is_absolute() || path.has_root_name()) return false;
    for (const fs::path& part : path) {
        if (part == "..") return false;
    }
    return true;
}

std::optional<Declaration> ParseTable(const TomlValue& head, const std::string& shown, const std::string& mod, Kind kind,
                                      const std::string& defaultName, bool inArray, const fs::path& folder,
                                      std::vector<ReportLine>& report) {
    const char* kindName = registry::KindName(kind);
    const auto warn = [&](int line, const std::string& text) {
        report.push_back({ReportLine::Level::Warning, mod, At(shown, line) + ": " + text});
    };
    const auto error = [&](int line, const std::string& text) {
        report.push_back({ReportLine::Level::Error, mod, At(shown, line) + ": " + text});
    };
    Declaration d;
    d.kind = kind;
    d.mod = mod;
    d.file = shown;
    d.line = ValueLine(head);
    std::string id;
    for (const auto& [key, value] : head.as_table()) {
        const int line = ValueLine(value);
        if (key == "id" || key == "edit") {
            if (!value.is_string()) {
                error(line, key + " must be a string (entry skipped)");
                return std::nullopt;
            }
            (key == "id" ? id : d.edit) = value.as_string();
            continue;
        }
        if (key == "hidden") {
            if (!value.is_boolean()) error(line, "hidden must be true or false (ignored)");
            else {
                d.hidden = value.as_boolean();
                d.given.push_back("hidden");
            }
            continue;
        }
        if (StepOf(kind, key) < 0) {
            warn(line, "'" + key + "' is not a key of [" + kindName + "] (ignored)");
            continue;
        }
        bool ok = true;
        const auto bad = [&](const std::string& what) {
            error(line, key + " must be " + what + " (ignored)");
            ok = false;
        };
        if (key == "category") {
            if (!value.is_string()) {
                bad("a category name (container, touch, coin, carried, hazard)");
            } else {
                d.categoryText = value.as_string();
                d.category = CategoryFromName(d.categoryText);
                if (!d.category) d.category = 0;   // refused by Screen, with its name
            }
        } else if (key == "base") {
            if (!value.is_string()) bad("\"vanilla:<item or hazard>\"");
            else d.base = value.as_string();
        } else if (key == "model") {
            if (!value.is_string() || value.as_string().empty()) {
                bad("a .gmf path in the mod or \"vanilla:<item>\"");
            } else if (value.as_string().rfind("vanilla:", 0) == 0) {
                d.model = value.as_string();
            } else if (!InsideMod(value.as_string())) {
                error(line, "model '" + value.as_string() + "' leaves the mod (ignored; the base's model stays)");
                ok = false;
            } else {
                const fs::path host = folder / fs::path(std::u8string(value.as_string().begin(), value.as_string().end()));
                std::error_code ec;
                if (!fs::is_regular_file(host, ec)) {
                    error(line, "model '" + value.as_string() + "' is missing (ignored; the base's model stays)");
                    ok = false;
                } else {
                    d.model = value.as_string();
                    d.modelHost = host;
                }
            }
        } else if (key == "motion") {
            // Phase 9 step 6: a .gaf of the mod beside the model (the stage packs' 0x22 entry; mods/item_types.h).
            if (!value.is_string() || value.as_string().empty()) {
                bad("a .gaf path in the mod");
            } else if (!InsideMod(value.as_string())) {
                error(line, "motion '" + value.as_string() + "' leaves the mod (ignored; the base's motion stays)");
                ok = false;
            } else {
                const fs::path host = folder / fs::path(std::u8string(value.as_string().begin(), value.as_string().end()));
                std::error_code ec;
                if (!fs::is_regular_file(host, ec)) {
                    error(line, "motion '" + value.as_string() + "' is missing (ignored; the base's motion stays)");
                    ok = false;
                } else {
                    d.motion = value.as_string();
                    d.motionHost = host;
                }
            }
        } else if (key == "attacks") {
            if (!value.is_array()) {
                bad("an array of attack tables");
            } else {
                for (const TomlValue& item : value.as_array()) {
                    if (!item.is_table()) {
                        error(ValueLine(item), "an attack must be a table { set, damage, type, status, reaction } (ignored)");
                        continue;
                    }
                    Attack attack;
                    attack.line = ValueLine(item);
                    for (const auto& [part, field] : item.as_table()) {
                        const int at = ValueLine(field);
                        std::optional<int64_t>* number = part == "set" ? &attack.set : part == "damage" ? &attack.damage
                                                       : part == "type" ? &attack.type : part == "reaction" ? &attack.reaction
                                                       : part == "hit_type" ? &attack.hitType : nullptr;
                        if (number != nullptr) {
                            if (field.is_integer() && field.as_integer() >= 0 && field.as_integer() <= 0xFFFF) *number = field.as_integer();
                            else error(at, "attacks." + part + " must be a number 0-0xFFFF (ignored)");
                        } else if (part == "status") {
                            if (field.is_string()) attack.status = field.as_string();
                            else error(at, "attacks.status must be a status string id (ignored)");
                        } else {
                            warn(at, "'attacks." + part + "' is not a key of an attack (set, damage, type, status, hit_type, "
                                     "reaction; ignored)");
                        }
                    }
                    if (attack.hitType && !attack.status.empty()) {
                        warn(attack.line, "an attack names status and hit_type: the status's hit type is taken");
                        attack.hitType.reset();
                    }
                    d.attacks.push_back(std::move(attack));
                }
            }
        } else if (key == "touch") {
            if (!value.is_table()) {
                bad("a table { heal, gauge, item_effect, status, support, coins }");
            } else {
                for (const auto& [part, field] : value.as_table()) {
                    const int at = ValueLine(field);
                    if (part == "heal" && IsNumber(field) && AsNumber(field) >= 0.0 && AsNumber(field) <= 1.0) d.touch.heal = AsNumber(field);
                    else if ((part == "gauge" || part == "coins") && field.is_integer() && field.as_integer() >= 0 && field.as_integer() <= 0xFFFF)
                        (part == "gauge" ? d.touch.gauge : d.touch.coins) = field.as_integer();
                    else if ((part == "item_effect" || part == "status") && field.is_string())
                        (part == "status" ? d.touch.status : d.touch.itemEffect) = field.as_string();
                    else if (part == "support" && field.is_boolean()) d.touch.support = field.as_boolean();
                    else if (part == "heal" || part == "gauge" || part == "coins" || part == "item_effect" || part == "status" || part == "support")
                        error(at, "touch." + part + " has the wrong type (ignored)");
                    else warn(at, "'touch." + part + "' is not a key of touch (heal, gauge, item_effect, status, support, coins; ignored)");
                }
                ok = d.touch.Set();
            }
        } else if (key == "ai") {
            // Phase 9 step 12 (mods/item_behaviour.h): the AI entry's kind (0-8, AiItem::Register's kinds) and flags.
            if (!value.is_table()) {
                bad("a table { kind, flags }");
            } else {
                for (const auto& [part, field] : value.as_table()) {
                    const int at = ValueLine(field);
                    if (part == "kind" && field.is_integer() && field.as_integer() >= 0 && field.as_integer() <= 8) d.ai.kind = field.as_integer();
                    else if (part == "flags" && field.is_integer() && field.as_integer() >= 0 && field.as_integer() <= 0xFFFFFFFFll) d.ai.flags = field.as_integer();
                    else if (part == "kind" || part == "flags") error(at, "ai." + part + " must be " + (part == "kind" ? "0-8" : "a 32-bit mask") + " (ignored)");
                    else warn(at, "'ai." + part + "' is not a key of ai (kind, flags; ignored)");
                }
                ok = d.ai.Set();
            }
        } else if (key == "appear") {
            // Phase 9 step 15 (mods/item_appear.h): [{ list = "A" | "B" | "C", stages = "all" | [...], weight = 0-1 }].
            if (!value.is_array()) {
                bad("an array of { list, stages, weight }");
            } else {
                for (const TomlValue& row : value.as_array()) {
                    const int at = ValueLine(row);
                    if (!row.is_table()) {
                        error(at, "appear holds tables { list, stages, weight } (row ignored)");
                        continue;
                    }
                    AppearRow a;
                    a.mod = mod;
                    a.file = shown;
                    a.line = at;
                    bool rowOk = true, hasList = false, hasWeight = false;
                    for (const auto& [part, field] : row.as_table()) {
                        const int pat = ValueLine(field);
                        if (part == "list") {
                            const std::string l = field.is_string() ? field.as_string() : std::string();
                            if (l == "A" || l == "B" || l == "C") {
                                a.list = l[0];
                                hasList = true;
                            } else {
                                error(pat, "appear.list must be \"A\", \"B\" or \"C\" (row ignored)");
                                rowOk = false;
                            }
                        } else if (part == "weight") {
                            if (IsNumber(field) && AsNumber(field) > 0.0 && AsNumber(field) <= 1.0) {
                                a.weight = AsNumber(field);
                                hasWeight = true;
                            } else {
                                error(pat, "appear.weight must be a number above 0 and at most 1 (row ignored)");
                                rowOk = false;
                            }
                        } else if (part == "stages") {
                            if (field.is_string() && field.as_string() == "all") {
                                a.allStages = true;
                            } else if (field.is_array()) {
                                a.allStages = false;
                                for (const TomlValue& stage : field.as_array()) {
                                    if (stage.is_string()) a.stages.push_back(stage.as_string());
                                    else error(ValueLine(stage), "appear.stages holds stage string ids (ignored)");
                                }
                            } else {
                                error(pat, "appear.stages must be \"all\" or an array of stage string ids (row ignored)");
                                rowOk = false;
                            }
                        } else {
                            warn(pat, "'appear." + part + "' is not a key of appear (list, stages, weight; ignored)");
                        }
                    }
                    if (rowOk && (!hasList || !hasWeight)) {
                        error(at, "an appear row needs list and weight (row ignored)");
                        rowOk = false;
                    }
                    if (rowOk) d.appear.push_back(std::move(a));
                }
                ok = !d.appear.empty();
            }
        }
        // use, life, uses, contents (no reader yet), look: kept for their steps.
        if (ok) d.given.push_back(key);
    }
    if (!d.edit.empty()) {
        if (!id.empty()) {
            error(d.line, "an edit of " + d.edit + " has no id (entry skipped)");
            return std::nullopt;
        }
        if (!d.base.empty()) {
            warn(d.line, "base of " + d.edit + " is not read in an edit (an entry keeps its base; ignored)");
            d.base.clear();
            d.given.erase(std::remove(d.given.begin(), d.given.end(), "base"), d.given.end());
        }
        return d;
    }
    if (inArray && id.empty()) {
        error(d.line, std::string("an entry of [[") + kindName + "]] needs id or edit (entry skipped)");
        return std::nullopt;
    }
    d.name = id.empty() ? defaultName : id;
    if (!registry::IsValidName(d.name)) {
        error(d.line, "'" + d.name + "' is not a name ([a-z0-9][a-z0-9_-]*, at most " + std::to_string(registry::kMaxNameLength) +
                          " characters; entry skipped)");
        return std::nullopt;
    }
    if (d.hidden) {
        warn(d.line, "hidden is read only in an edit (an added " + std::string(kindName) + " is left out by removing it; ignored)");
        d.hidden.reset();
        d.given.erase(std::remove(d.given.begin(), d.given.end(), "hidden"), d.given.end());
    }
    return d;
}

// The vanilla item or hazard `text` names, or nullptr.
const registry::Entry* VanillaType(const registry::Set& set, std::string_view text, Kind* kind) {
    for (const Kind k : {Kind::Item, Kind::Hazard}) {
        const registry::Entry* entry = set.Of(k).Find(text);
        if (entry != nullptr && entry->Vanilla()) {
            if (kind != nullptr) *kind = k;
            return entry;
        }
    }
    return nullptr;
}

}  // namespace

std::optional<uint32_t> CategoryFromName(std::string_view name) {
    for (const CategoryName& category : kCategories) {
        if (name == category.name) return category.value;
    }
    return std::nullopt;
}

const char* CategoryText(uint32_t value) {
    for (const CategoryName& category : kCategories) {
        if (value == category.value) return category.name;
    }
    return "other";
}

std::optional<std::pair<Kind, std::string>> DefaultBase(uint32_t category) {
    switch (category) {
    case 2: return std::make_pair(Kind::Item, std::string("vanilla:box"));
    case 3: return std::make_pair(Kind::Item, std::string("vanilla:meat"));
    case 4: return std::make_pair(Kind::Item, std::string("vanilla:coin_00"));
    case 5: return std::make_pair(Kind::Item, std::string("vanilla:bat"));
    case 7: return std::make_pair(Kind::Hazard, std::string("vanilla:fire_patch"));
    default: return std::nullopt;
    }
}

const std::vector<KeyRule>& KeysOf(Kind kind) {
    if (kind == Kind::Item) return kItemKeys;
    if (kind == Kind::Hazard) return kHazardKeys;
    return kNoKeys;
}

std::vector<Declaration> ParseFile(std::string_view text, const std::string& shown, const std::string& mod, Kind kind,
                                   const std::string& stem, const fs::path& folder, std::vector<ReportLine>& report) {
    std::vector<Declaration> out;
    std::istringstream stream{std::string(text)};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
    if (parsed.is_err()) {
        for (const toml::error_info& error : parsed.unwrap_err()) {
            int line = 0;
            if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                line = static_cast<int>(error.locations().front().first.first_line_number());
            }
            std::string message = error.title();
            if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
            report.push_back({ReportLine::Level::Error, mod, At(shown, line) + ": not valid TOML: " + message + " (file skipped)"});
        }
        return out;
    }
    const TomlValue& doc = parsed.unwrap();
    const std::string kindName = registry::KindName(kind);
    bool found = false;
    for (const auto& [key, value] : doc.as_table()) {
        if (key != kindName) {
            report.push_back({ReportLine::Level::Warning, mod,
                              At(shown, ValueLine(value)) + ": '" + key + "' is not read in a " + kindName + " file (ignored)"});
            continue;
        }
        found = true;
        if (value.is_table()) {
            if (std::optional<Declaration> d = ParseTable(value, shown, mod, kind, stem, false, folder, report)) out.push_back(std::move(*d));
        } else if (value.is_array()) {
            for (const TomlValue& item : value.as_array()) {
                if (!item.is_table()) {
                    report.push_back({ReportLine::Level::Error, mod, At(shown, ValueLine(item)) + ": [[" + kindName + "]] holds tables (skipped)"});
                    continue;
                }
                if (std::optional<Declaration> d = ParseTable(item, shown, mod, kind, stem, true, folder, report)) out.push_back(std::move(*d));
            }
        } else {
            report.push_back({ReportLine::Level::Error, mod, At(shown, ValueLine(value)) + ": " + kindName + " must be a table (file skipped)"});
        }
    }
    if (!found) report.push_back({ReportLine::Level::Error, mod, shown + ": no [" + kindName + "] table (file skipped)"});
    return out;
}

std::vector<Declaration> CollectContent(const fs::path& modFolder, const std::string& mod, std::vector<ReportLine>& report) {
    std::vector<Declaration> out;
    for (const Kind kind : {Kind::Item, Kind::Hazard}) {
        const registry::KindInfo& info = registry::Info(kind);
        const fs::path folder = modFolder / registry::kContentFolder / info.folder;
        std::error_code ec;
        if (!fs::is_directory(folder, ec)) continue;
        std::vector<fs::path> files;
        for (const fs::directory_entry& item : fs::directory_iterator(folder, ec)) files.push_back(item.path());
        std::sort(files.begin(), files.end());
        const std::string shownFolder = std::string(registry::kContentFolder) + "/" + info.folder + "/";
        for (const fs::path& file : files) {
            const std::string leaf = Utf8(file.filename());
            if (fs::is_directory(file, ec)) continue;   // models/ and other data folders beside the files
            // Phase 9 step 15: content/items/appear.toml holds the appear lists' removals (mods/item_appear.h).
            if (kind == Kind::Item && leaf == "appear.toml") continue;
            if (file.extension() != ".toml") {
                report.push_back({ReportLine::Level::Warning, mod, shownFolder + leaf + ": not a .toml file (ignored)"});
                continue;
            }
            std::ifstream stream(file, std::ios::binary);
            std::ostringstream text;
            text << stream.rdbuf();
            for (Declaration& d : ParseFile(text.str(), shownFolder + leaf, mod, kind, Utf8(file.stem()), modFolder, report)) {
                out.push_back(std::move(d));
            }
        }
    }
    return out;
}

std::vector<Declaration> Screen(std::vector<Declaration> declarations, const registry::Set& vanilla,
                                std::vector<ReportLine>& report) {
    std::vector<Declaration> kept;
    for (Declaration& d : declarations) {
        const std::string where = At(d.file, d.line);
        const auto refuse = [&](const std::string& why) {
            report.push_back({ReportLine::Level::Error, d.mod, where + ": " + d.StringId() + " refused: " + why});
        };
        if (d.category && *d.category == 0) {
            refuse("category '" + d.categoryText + "' is none of container, touch, coin, carried, hazard");
            continue;
        }
        if (d.category && d.kind == Kind::Item && *d.category == 7) {
            refuse("category 'hazard' is a hazard's: an item is content/items, a hazard content/hazards");
            continue;
        }
        if (!d.base.empty() && VanillaType(vanilla, d.base, nullptr) == nullptr) {
            std::string what = "no vanilla item or hazard";
            for (const registry::Registry& other : vanilla.registries) {
                if (other.kind == Kind::Item || other.kind == Kind::Hazard) continue;
                if (other.Find(d.base) != nullptr) {
                    what = std::string("a ") + registry::KindName(other.kind) + " entry, not a vanilla item or hazard";
                    break;
                }
            }
            if (d.base.rfind("vanilla:", 0) != 0) what = "not a vanilla entry (a base is \"vanilla:<item or hazard>\")";
            refuse("base '" + d.base + "' is " + what);
            continue;
        }
        if (d.edit.empty() && d.base.empty() && !d.category) {
            if (d.kind == Kind::Hazard) {
                d.category = 7;   // a hazard without either: the fire patch's template (L8)
            } else {
                refuse("an added item needs category = \"container\" | \"touch\" | \"coin\" | \"carried\" or a base");
                continue;
            }
        }
        kept.push_back(std::move(d));
    }
    return kept;
}

registry::Declaration ToRegistry(const Declaration& d) {
    registry::Declaration out;
    out.kind = d.kind;
    out.mod = d.mod;
    out.name = d.name;
    out.edit = d.edit;
    out.file = d.file;
    out.line = d.line;
    if (!d.edit.empty() && d.hidden) out.visible = !*d.hidden;
    return out;
}

const Entry* Plan::Find(Kind kind, std::string_view stringId) const {
    for (const Entry& entry : kind == Kind::Hazard ? hazards : items) {
        if (entry.stringId == stringId) return &entry;
    }
    return nullptr;
}

Plan BuildPlan(const registry::Set& set, const statuses::Plan& statusPlan, const std::vector<Declaration>& declarations,
               std::vector<ReportLine>& report) {
    Plan plan;
    for (const Kind kind : {Kind::Item, Kind::Hazard}) {
        std::vector<Entry>& out = kind == Kind::Item ? plan.items : plan.hazards;
        for (const registry::Entry& entry : set.Of(kind).entries) {
            Entry e;
            e.kind = kind;
            e.id = entry.id;
            e.stringId = entry.stringId;
            e.mod = entry.mod;
            e.vanilla = entry.Vanilla();
            e.visible = entry.visible;
            e.file = entry.file;
            e.category = static_cast<uint32_t>(entry.Value("category").value_or(0));
            out.push_back(std::move(e));
        }
    }
    const auto apply = [&](Entry& e, const Declaration& d) {
        const std::string where = At(d.file, d.line);
        if (d.category) e.category = *d.category;
        if (!d.model.empty()) {
            if (d.model.rfind("vanilla:", 0) == 0 && VanillaType(set, d.model, nullptr) == nullptr) {
                report.push_back({ReportLine::Level::Warning, d.mod,
                                  where + ": model '" + d.model + "' of " + d.StringId() +
                                      " names no vanilla item or hazard (ignored; the base's model stays)"});
            } else {
                e.model = d.model;
                e.modelHost = d.modelHost;
            }
        }
        if (!d.motion.empty()) {
            e.motion = d.motion;
            e.motionHost = d.motionHost;
        }
        if (!d.attacks.empty()) {
            e.attacks = d.attacks;
            e.attackHitTypes.clear();
            for (const Attack& attack : d.attacks) {
                std::optional<uint32_t> hit;
                if (!attack.status.empty()) {
                    hit = statusPlan.HitTypeOf(attack.status);
                    if (!hit) {
                        report.push_back({ReportLine::Level::Warning, d.mod,
                                          At(d.file, attack.line) + ": attack status '" + attack.status + "' of " + d.StringId() +
                                              (statusPlan.Find(Kind::Status, attack.status) != nullptr
                                                   ? " has no hit type (ignored)"
                                                   : " names no status (vanilla:<name> or <mod>:<name> of a mod that is on; ignored)")});
                    }
                } else if (attack.hitType) {
                    hit = static_cast<uint32_t>(*attack.hitType);
                }
                e.attackHitTypes.push_back(hit);
            }
        }
        if (d.ai.Set()) e.ai = d.ai;  // phase 9 step 12
        for (const AppearRow& row : d.appear) e.appear.push_back(row);  // phase 9 step 15: every mod's rows
        if (d.touch.Set()) {
            e.touch = d.touch;
            e.touchStatus.reset();
            e.touchEffect.reset();
            if (!d.touch.status.empty()) {
                if (const statuses::Entry* status = statusPlan.Find(Kind::Status, d.touch.status)) e.touchStatus = status->id;
                else report.push_back({ReportLine::Level::Warning, d.mod, where + ": touch.status '" + d.touch.status + "' of " +
                                                                              d.StringId() + " names no status (ignored)"});
            }
            if (!d.touch.itemEffect.empty()) {
                if (const statuses::Entry* effect = statusPlan.Find(Kind::ItemEffect, d.touch.itemEffect)) e.touchEffect = effect->id;
                else report.push_back({ReportLine::Level::Warning, d.mod, where + ": touch.item_effect '" + d.touch.itemEffect +
                                                                              "' of " + d.StringId() + " names no item effect (ignored)"});
            }
        }
        for (const std::string& key : d.given) {
            if (std::find(e.given.begin(), e.given.end(), key) == e.given.end()) e.given.push_back(key);
        }
    };
    for (const Declaration& d : declarations) {
        if (!d.edit.empty()) continue;
        std::vector<Entry>& out = d.kind == Kind::Item ? plan.items : plan.hazards;
        for (Entry& e : out) {
            if (e.vanilla || e.stringId != d.StringId()) continue;
            e.file = d.file;
            // The base (L8): as written, else the template of the category.
            Kind baseKind = Kind::Item;
            const registry::Entry* base = nullptr;
            if (!d.base.empty()) {
                base = VanillaType(set, d.base, &baseKind);
            } else if (d.category) {
                if (const auto fallback = DefaultBase(*d.category)) base = VanillaType(set, fallback->second, &baseKind);
            } else if (d.kind == Kind::Hazard) {
                base = VanillaType(set, "vanilla:fire_patch", &baseKind);
            }
            if (base != nullptr) {
                e.base = base->id;
                e.baseKind = baseKind;
                e.baseStringId = base->stringId;
                e.category = static_cast<uint32_t>(base->Value("category").value_or(0));
            }
            apply(e, d);
        }
    }
    for (const Declaration& d : declarations) {
        if (d.edit.empty()) continue;
        std::vector<Entry>& out = d.kind == Kind::Item ? plan.items : plan.hazards;
        for (Entry& e : out) {
            if (e.stringId != d.edit) continue;
            apply(e, d);
            if (std::find(e.editedBy.begin(), e.editedBy.end(), d.mod) == e.editedBy.end()) e.editedBy.push_back(d.mod);
        }
    }
    for (std::vector<Entry>* list : {&plan.items, &plan.hazards}) {
        for (Entry& e : *list) {
            if (const registry::Entry* entry = set.Of(e.kind).Find(e.stringId)) e.visible = entry->visible;
        }
    }
    return plan;
}

Plan& Live() {
    static Plan plan;
    return plan;
}

std::string FieldsText(const Entry& e) {
    std::vector<std::string> parts;
    for (const std::string& key : e.given) {
        if (key == "base") continue;   // the report's Base column
        std::string text = key;
        if (key == "category") text += std::string(" ") + CategoryText(e.category);
        else if (key == "model" && !e.model.empty()) text += " " + e.model;
        else if (key == "motion" && !e.motion.empty()) text += " " + e.motion;
        else if (key == "attacks") {
            std::string sets;
            for (size_t i = 0; i < e.attacks.size(); ++i) {
                const Attack& a = e.attacks[i];
                std::string one;
                if (a.set) one += "set " + std::to_string(*a.set);
                if (a.damage) one += (one.empty() ? "" : " ") + std::string("damage ") + std::to_string(*a.damage);
                if (a.type) one += (one.empty() ? "" : " ") + std::string("type ") + std::to_string(*a.type);
                if (i < e.attackHitTypes.size() && e.attackHitTypes[i]) one += (one.empty() ? "" : " ") + std::string("hit type ") + Hex(*e.attackHitTypes[i]);
                if (!a.status.empty()) one += " (" + a.status + ")";
                sets += (sets.empty() ? "" : ", ") + one;
            }
            text += " " + sets;
        } else if (key == "touch") {
            std::string touch;
            const auto add = [&](const std::string& part) { touch += (touch.empty() ? "" : ", ") + part; };
            if (e.touch.heal) add("heal " + Number(*e.touch.heal));
            if (e.touch.gauge) add("gauge " + std::to_string(*e.touch.gauge));
            if (e.touchEffect) add("item_effect " + e.touch.itemEffect);
            if (e.touchStatus) add("status " + e.touch.status);
            if (e.touch.support) add(*e.touch.support ? "support" : "no support");
            if (e.touch.coins) add("coins " + std::to_string(*e.touch.coins));
            text += " " + touch;
        } else if (key == "appear") {
            for (const AppearRow& row : e.appear) {
                std::string stages = "all";
                if (!row.allStages) {
                    stages.clear();
                    for (const std::string& stage : row.stages) stages += (stages.empty() ? "" : ",") + stage;
                }
                text += std::string(" ") + row.list + " " + Number(row.weight) + " " + stages;
            }
        } else if (key == "ai") {
            if (e.ai.kind) text += " kind " + std::to_string(*e.ai.kind);
            if (e.ai.flags) text += " flags " + Hex(static_cast<uint32_t>(*e.ai.flags));
        }
        const int step = StepOf(e.kind, key);
        if (step > 0) text += " (step " + std::to_string(step) + ")";
        parts.push_back(text);
    }
    std::string out;
    for (const std::string& part : parts) out += (out.empty() ? "" : "; ") + part;
    return out;
}

std::vector<StatusItemRow> Rows(const Plan& plan) {
    std::vector<StatusItemRow> rows;
    for (const std::vector<Entry>* list : {&plan.items, &plan.hazards}) {
        for (const Entry& e : *list) {
            if (e.vanilla && e.editedBy.empty()) continue;
            StatusItemRow row;
            row.registry = registry::KindName(e.kind);
            row.stringId = e.stringId;
            row.id = e.id;
            row.base = e.baseStringId;
            const bool category = std::find(e.given.begin(), e.given.end(), "category") != e.given.end();
            row.fields = category ? FieldsText(e) : std::string("category ") + CategoryText(e.category) + " (the base's)";
            if (!category && !FieldsText(e).empty()) row.fields += "; " + FieldsText(e);
            std::string by;
            for (const std::string& mod : e.editedBy) by += (by.empty() ? "`" : ", `") + mod + "`";
            row.state = e.vanilla ? std::string(e.visible ? "edited by " : "hidden by ") + by
                                  : std::string("added") + (by.empty() ? "" : ", edited by " + by) + (e.visible ? "" : ", hidden");
            row.mod = e.mod;
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

}  // namespace mods::items
