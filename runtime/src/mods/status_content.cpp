// Statuses and item effects of mods (runtime/include/mods/status_content.h; mod system phase 9 step 2,
// docs/mod-system-phase9.md L1-L4).
#include "mods/status_content.h"

#include <toml.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <system_error>

namespace mods::statuses {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;
using registry::Kind;

const std::vector<KeyRule> kStatusKeys = {
    {"duration", 4}, {"scaled_by_stat", 4}, {"hit_type", 0}, {"tick", 4},  {"blocks", 4},   {"ends_on", 4},
    {"group", 4},    {"speed", 10},         {"input", 10},   {"contact", 10}, {"cleansed", 10}, {"ai", 10},
    {"look", 13},    {"sound", 13},
};
const std::vector<KeyRule> kEffectKeys = {
    {"duration", 5}, {"acts_as", 5}, {"mirror", 5}, {"group", 5}, {"speed", 10}, {"look", 13}, {"sound", 13},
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

// One [status] / [item_effect] table.
std::optional<Declaration> ParseTable(const TomlValue& head, const std::string& shown, const std::string& mod, Kind kind,
                                      const std::string& defaultName, bool inArray, std::vector<ReportLine>& report) {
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
        const int step = StepOf(kind, key);
        if (step < 0) {
            warn(line, "'" + key + "' is not a key of [" + kindName + "] (ignored)");
            continue;
        }
        bool ok = true;
        const auto bad = [&](const std::string& what) {
            error(line, key + " must be " + what + " (ignored)");
            ok = false;
        };
        const auto names = [&](std::vector<std::string>& out) {
            if (!value.is_array()) return bad("an array of string ids");
            for (const TomlValue& item : value.as_array()) {
                if (!item.is_string()) return bad("an array of string ids");
            }
            for (const TomlValue& item : value.as_array()) out.push_back(item.as_string());
        };
        if (key == "duration") {
            if (!value.is_integer() || value.as_integer() < 0 || value.as_integer() > 0x7FFF) bad("frames 0-0x7FFF (0: no time limit)");
            else d.duration = value.as_integer();
        } else if (key == "scaled_by_stat") {
            if (!value.is_boolean()) bad("true or false");
            else d.scaledByStat = value.as_boolean();
        } else if (key == "hit_type") {
            if (!value.is_integer() || value.as_integer() < 0 || value.as_integer() > 0xFFFF) bad("a number");
            else d.hitType = static_cast<uint32_t>(value.as_integer());
        } else if (key == "tick") {
            if (!value.is_table()) {
                bad("a table { percent, interval, can_ko }");
            } else {
                Tick tick;
                for (const auto& [part, field] : value.as_table()) {
                    const int at = ValueLine(field);
                    if (part == "percent" && IsNumber(field) && AsNumber(field) >= 0.0) tick.percent = AsNumber(field);
                    else if (part == "interval" && field.is_integer() && field.as_integer() > 0 && field.as_integer() <= 0x7FFF) tick.interval = field.as_integer();
                    else if (part == "can_ko" && field.is_boolean()) tick.canKo = field.as_boolean();
                    else if (part == "percent" || part == "interval" || part == "can_ko")
                        error(at, "tick." + part + (part == "percent" ? " must be a number >= 0" : part == "interval" ? " must be frames 1-0x7FFF" : " must be true or false") + " (ignored)");
                    else warn(at, "'tick." + part + "' is not a key of tick (percent, interval, can_ko; ignored)");
                }
                d.tick = tick;
                ok = tick.Set();
            }
        } else if (key == "speed") {
            if (!IsNumber(value) || AsNumber(value) <= 0.0) bad("a number above 0");
            else d.speed = AsNumber(value);
        } else if (key == "blocks") {
            names(d.blocks);
        } else if (key == "ends_on") {
            names(d.endsOn);
        } else if (key == "acts_as") {
            names(d.actsAs);
        } else if (key == "group") {
            if (!value.is_string() || value.as_string().empty()) bad("a group name");
            else d.group = value.as_string();
        } else if (key == "mirror") {
            if (!value.is_integer() || value.as_integer() < 0 || value.as_integer() > 0xFFFFFFFFll) bad("a 32-bit mask");
            else d.mirror = static_cast<uint32_t>(value.as_integer());
        } else if (key == "contact" || key == "cleansed") {
            if (!value.is_boolean()) bad("true or false");
            else (key == "contact" ? d.contact : d.cleansed) = value.as_boolean();
        } else if (key == "input") {
            if (!value.is_table()) {
                bad("a table { rotate, shuffle }");
            } else {
                for (const auto& [part, field] : value.as_table()) {
                    const int at = ValueLine(field);
                    if ((part == "rotate" || part == "shuffle") && field.is_boolean()) (part == "rotate" ? d.rotate : d.shuffle) = field.as_boolean();
                    else if (part == "rotate" || part == "shuffle") error(at, "input." + part + " must be true or false (ignored)");
                    else warn(at, "'input." + part + "' is not a key of input (rotate, shuffle; ignored)");
                }
                ok = d.rotate.has_value() || d.shuffle.has_value();
            }
        } else if (key == "ai") {
            if (!value.is_table()) {
                bad("a table { mirror, mirror_22c }");
            } else {
                for (const auto& [part, field] : value.as_table()) {
                    const int at = ValueLine(field);
                    const bool mask = field.is_integer() && field.as_integer() >= 0 && field.as_integer() <= 0xFFFFFFFFll;
                    if ((part == "mirror" || part == "mirror_22c") && mask) (part == "mirror" ? d.aiMirror : d.aiMirror22c) = static_cast<uint32_t>(field.as_integer());
                    else if (part == "mirror" || part == "mirror_22c") error(at, "ai." + part + " must be a 32-bit mask (ignored)");
                    else warn(at, "'ai." + part + "' is not a key of ai (mirror, mirror_22c; ignored)");
                }
                ok = d.aiMirror.has_value() || d.aiMirror22c.has_value();
            }
        }
        // look, sound: kept for their steps.
        if (ok) d.given.push_back(key);
    }
    if (!d.edit.empty()) {
        if (!id.empty()) {
            error(d.line, "an edit of " + d.edit + " has no id (entry skipped)");
            return std::nullopt;
        }
        if (kind == Kind::Status && d.hitType) {
            warn(d.line, "hit_type of " + d.edit + " is not read in an edit (an entry keeps its hit type; ignored)");
            d.hitType.reset();
            d.given.erase(std::remove(d.given.begin(), d.given.end(), "hit_type"), d.given.end());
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

std::string Join(const std::vector<std::string>& items) {
    std::string text;
    for (const std::string& item : items) text += (text.empty() ? "" : ", ") + item;
    return text;
}

}  // namespace

const std::vector<KeyRule>& KeysOf(Kind kind) {
    if (kind == Kind::Status) return kStatusKeys;
    if (kind == Kind::ItemEffect) return kEffectKeys;
    return kNoKeys;
}

std::string Tick::Describe() const {
    std::string text;
    if (percent) text += Number(*percent) + "%";
    if (interval) text += (text.empty() ? "every " : " every ") + std::to_string(*interval);
    if (canKo) text += std::string(text.empty() ? "" : ", ") + (*canKo ? "can_ko" : "no ko");
    return text;
}

std::vector<Declaration> ParseFile(std::string_view text, const std::string& shown, const std::string& mod, Kind kind,
                                   const std::string& stem, std::vector<ReportLine>& report) {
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
            if (std::optional<Declaration> d = ParseTable(value, shown, mod, kind, stem, false, report)) out.push_back(std::move(*d));
        } else if (value.is_array()) {
            for (const TomlValue& item : value.as_array()) {
                if (!item.is_table()) {
                    report.push_back({ReportLine::Level::Error, mod, At(shown, ValueLine(item)) + ": [[" + kindName + "]] holds tables (skipped)"});
                    continue;
                }
                if (std::optional<Declaration> d = ParseTable(item, shown, mod, kind, stem, true, report)) out.push_back(std::move(*d));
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
    for (const Kind kind : {Kind::Status, Kind::ItemEffect}) {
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
            if (file.extension() != ".toml" || fs::is_directory(file, ec)) {
                report.push_back({ReportLine::Level::Warning, mod, shownFolder + leaf + ": not a .toml file (ignored)"});
                continue;
            }
            std::ifstream stream(file, std::ios::binary);
            std::ostringstream text;
            text << stream.rdbuf();
            for (Declaration& d : ParseFile(text.str(), shownFolder + leaf, mod, kind, Utf8(file.stem()), report)) {
                out.push_back(std::move(d));
            }
        }
    }
    return out;
}

std::vector<Declaration> Screen(std::vector<Declaration> declarations, const registry::Set& vanilla,
                                std::vector<ReportLine>& report) {
    std::vector<Declaration> kept;
    std::map<uint32_t, std::string> claimed;  // hit type -> the status that has it
    for (const registry::Entry& entry : vanilla.Of(Kind::Status).entries) {
        if (const std::optional<int64_t> hit = entry.Value("hit_type")) claimed[static_cast<uint32_t>(*hit)] = entry.stringId;
    }
    const registry::Registry& slots = vanilla.Of(Kind::ItemEffect);
    for (Declaration& d : declarations) {
        const std::string where = At(d.file, d.line);
        const auto refuse = [&](const std::string& why) {
            report.push_back({ReportLine::Level::Error, d.mod, where + ": " + d.StringId() + " refused: " + why});
        };
        if (!d.edit.empty()) {
            const registry::Entry* target = vanilla.Of(d.kind).Find(d.edit);
            if (target != nullptr && target->Value("read_only").value_or(0) != 0) {
                refuse("vanilla:" + target->name + " is a read-only state without a slot (it cannot be edited or hidden)");
                continue;
            }
        }
        if (d.kind == Kind::Status && d.edit.empty()) {
            if (!d.duration) {
                refuse("an added status needs duration = <frames> (0: no time limit)");
                continue;
            }
            if (d.hitType) {
                const uint32_t hit = *d.hitType;
                const bool free = std::find(std::begin(kFreeVanillaHitTypes), std::end(kFreeVanillaHitTypes), hit) !=
                                  std::end(kFreeVanillaHitTypes);
                const auto found = claimed.find(hit);
                if (found != claimed.end()) {
                    refuse("hit type " + Hex(hit) + " gives " + found->second + " (the free vanilla hit types are 0x04, 0x05 "
                           "and 0x0B; leave hit_type out for the status's own)");
                    continue;
                }
                if (hit >= kExtendedHitTypeFirst && hit <= 0xFF) {
                    refuse("hit type " + Hex(hit) + " is an extended one: an added status's extended hit type is its own id "
                           "(leave hit_type out)");
                    continue;
                }
                if (!free) {
                    refuse("hit type " + Hex(hit) + " is no hit type a status can take (0x04, 0x05 or 0x0B; 0 is none, "
                           "0x13-0x1F are unassigned)");
                    continue;
                }
                claimed[hit] = d.StringId();
            }
        }
        if (d.kind == Kind::ItemEffect && d.edit.empty() && d.mirror && (*d.mirror & kAttackMirrorBits) != 0) {
            refuse("mirror " + Hex(*d.mirror) + " names " + Hex(*d.mirror & kAttackMirrorBits) + ", AttackMain's own bits of fighter "
                   "+0x230 (0x80 the jewel's move, 0x800 slot 9's; AttackExit clears them with slots 3 / 9 at 80032390 / 800323B0)");
            continue;
        }
        if (d.kind == Kind::ItemEffect) {
            std::string wrong;
            for (const std::string& name : d.actsAs) {
                if (slots.Find(name) == nullptr) wrong = name;
            }
            if (!wrong.empty()) {
                std::string list;
                for (const registry::Entry& slot : slots.entries) list += (list.empty() ? "" : ", ") + slot.stringId;
                refuse("acts_as '" + wrong + "' is no vanilla item-effect slot (" + list + ")");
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

const Entry* Plan::Find(Kind kind, uint32_t id) const {
    for (const Entry& entry : kind == Kind::Status ? statuses : effects) {
        if (entry.id == id) return &entry;
    }
    return nullptr;
}

const Entry* Plan::Find(Kind kind, std::string_view stringId) const {
    for (const Entry& entry : kind == Kind::Status ? statuses : effects) {
        if (entry.stringId == stringId) return &entry;
    }
    return nullptr;
}

std::optional<uint32_t> Plan::HitTypeOf(std::string_view stringId) const {
    const Entry* entry = Find(Kind::Status, stringId);
    return entry != nullptr ? entry->hitType : std::nullopt;
}

Plan BuildPlan(const registry::Set& set, const std::vector<Declaration>& declarations, std::vector<ReportLine>& report) {
    Plan plan;
    for (const Kind kind : {Kind::Status, Kind::ItemEffect}) {
        std::vector<Entry>& out = kind == Kind::Status ? plan.statuses : plan.effects;
        for (const registry::Entry& entry : set.Of(kind).entries) {
            Entry e;
            e.kind = kind;
            e.id = entry.id;
            e.stringId = entry.stringId;
            e.mod = entry.mod;
            e.vanilla = entry.Vanilla();
            e.visible = entry.visible;
            e.file = entry.file;
            if (e.vanilla) {
                e.readOnly = entry.Value("read_only").value_or(0) != 0;
                if (const auto hit = entry.Value("hit_type")) e.hitType = static_cast<uint32_t>(*hit);
                e.duration = entry.Value("duration");
                e.scaledByStat = entry.Value("scaled_by_stat").value_or(0) != 0;
                e.mirror = static_cast<uint32_t>(entry.Value("mirror").value_or(0));
                e.timed = entry.Value("timed").value_or(kind == Kind::Status ? 1 : 0) != 0;
                if (entry.Value("exclusive").value_or(0) != 0) e.group = kind == Kind::Status ? "0xE-0x10" : "item";
            }
            out.push_back(std::move(e));
        }
    }
    // The declarations' fields: an add's, then the edits in load order.
    const auto apply = [&](Entry& e, const Declaration& d) {
        const std::string where = At(d.file, d.line);
        if (d.duration) e.duration = d.duration;
        if (d.scaledByStat) e.scaledByStat = *d.scaledByStat;
        if (d.tick.Set()) {
            if (d.tick.percent) e.tick.percent = d.tick.percent;
            if (d.tick.interval) e.tick.interval = d.tick.interval;
            if (d.tick.canKo) e.tick.canKo = d.tick.canKo;
        }
        if (d.speed) e.speed = d.speed;
        if (!d.group.empty()) e.group = d.group;
        if (d.mirror) e.mirror = *d.mirror;
        if (d.rotate) e.rotate = *d.rotate;
        if (d.shuffle) e.shuffle = *d.shuffle;
        if (d.contact) e.contact = *d.contact;
        if (d.cleansed) e.cleansed = *d.cleansed;
        if (d.aiMirror) e.aiMirror = *d.aiMirror;
        if (d.aiMirror22c) e.aiMirror22c = *d.aiMirror22c;
        if (e.kind == Kind::ItemEffect && d.duration) e.timed = *d.duration != 0;
        const auto statuses = [&](const std::vector<std::string>& names, std::vector<uint32_t>& ids, const char* key,
                                  std::vector<std::string>* words) {
            if (names.empty()) return;
            ids.clear();
            if (words != nullptr) words->clear();
            for (const std::string& name : names) {
                if (words != nullptr && name == "water") {
                    words->push_back(name);
                    continue;
                }
                const registry::Entry* status = set.Of(Kind::Status).Find(name);
                if (status == nullptr) {
                    report.push_back({ReportLine::Level::Warning, d.mod,
                                      where + ": " + key + " '" + name + "' of " + d.StringId() +
                                          " names no status (vanilla:<name> or <mod>:<name> of a mod that is on; ignored)"});
                    continue;
                }
                ids.push_back(status->id);
            }
        };
        statuses(d.blocks, e.blocks, "blocks", nullptr);
        statuses(d.endsOn, e.endsOn, "ends_on", &e.endsOnWords);
        if (!d.actsAs.empty()) {
            e.actsAs.clear();
            for (const std::string& name : d.actsAs) {
                if (const registry::Entry* slot = set.Of(Kind::ItemEffect).Find(name)) e.actsAs.push_back(slot->id);
            }
        }
        for (const std::string& key : d.given) {
            if (std::find(e.given.begin(), e.given.end(), key) == e.given.end()) e.given.push_back(key);
        }
    };
    for (const Declaration& d : declarations) {
        if (!d.edit.empty()) continue;
        std::vector<Entry>& out = d.kind == Kind::Status ? plan.statuses : plan.effects;
        for (Entry& e : out) {
            if (e.vanilla || e.stringId != d.StringId()) continue;
            e.file = d.file;
            apply(e, d);
            if (d.kind == Kind::Status) e.hitType = d.hitType.value_or(e.id);  // L1: its own id by default
        }
    }
    for (const Declaration& d : declarations) {
        if (d.edit.empty()) continue;
        std::vector<Entry>& out = d.kind == Kind::Status ? plan.statuses : plan.effects;
        for (Entry& e : out) {
            if (e.stringId != d.edit) continue;
            apply(e, d);
            if (std::find(e.editedBy.begin(), e.editedBy.end(), d.mod) == e.editedBy.end()) e.editedBy.push_back(d.mod);
        }
    }
    // The registry has the last word on visibility (hides merged in load order).
    for (std::vector<Entry>* list : {&plan.statuses, &plan.effects}) {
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

std::string FieldsText(const Plan& plan, const Entry& e) {
    std::vector<std::string> parts;
    const auto names = [&](const std::vector<uint32_t>& ids, Kind kind) {
        std::vector<std::string> out;
        for (const uint32_t id : ids) {
            const Entry* entry = plan.Find(kind, id);
            out.push_back(entry != nullptr ? entry->stringId : Hex(id));
        }
        return Join(out);
    };
    for (const std::string& key : e.given) {
        std::string text = key;
        if (key == "duration" && e.duration) text += " " + std::to_string(*e.duration);
        else if (key == "scaled_by_stat") text += e.scaledByStat ? " true" : " false";
        else if (key == "hit_type" && e.hitType) text += " " + Hex(*e.hitType);
        else if (key == "tick") text += " " + e.tick.Describe();
        else if (key == "speed" && e.speed) text += " " + Number(*e.speed);
        else if (key == "blocks") text += " " + names(e.blocks, Kind::Status);
        else if (key == "ends_on") {
            std::vector<std::string> all;
            for (const uint32_t id : e.endsOn) {
                const Entry* entry = plan.Find(Kind::Status, id);
                all.push_back(entry != nullptr ? entry->stringId : Hex(id));
            }
            for (const std::string& word : e.endsOnWords) all.push_back(word);
            text += " " + Join(all);
        } else if (key == "group") text += " " + e.group;
        else if (key == "acts_as") text += " " + names(e.actsAs, Kind::ItemEffect);
        else if (key == "mirror") text += " " + Hex(e.mirror);
        else if (key == "input") text += std::string(e.rotate ? " rotate" : "") + (e.shuffle ? " shuffle" : "");
        else if (key == "contact") text += e.contact ? " true" : " false";
        else if (key == "cleansed") text += e.cleansed ? " true" : " false";
        else if (key == "ai") text += " mirror " + Hex(e.aiMirror) + (e.aiMirror22c ? " mirror_22c " + Hex(e.aiMirror22c) : "");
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
    for (const std::vector<Entry>* list : {&plan.statuses, &plan.effects}) {
        for (const Entry& e : *list) {
            if (e.vanilla && e.editedBy.empty()) continue;
            StatusItemRow row;
            row.registry = registry::KindName(e.kind);
            row.stringId = e.stringId;
            row.id = e.id;
            if (e.kind == Kind::Status && e.hitType) row.hitType = Hex(*e.hitType);
            row.fields = FieldsText(plan, e);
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

}  // namespace mods::statuses
