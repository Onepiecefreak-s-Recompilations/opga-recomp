// Voice sets (runtime/include/mods/chara_voices.h; docs/mod-system-phase6.md step 9).
#include "mods/chara_voices.h"

#include <toml.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

namespace mods::voices {
namespace {

using TomlValue = toml::ordered_value;

// The slot names (chara_voices.h; Ghidra opga, read-only, 2027-01-01, the PlayVoice / PlayVoiceWithOption / PickVoiceId
// call sites with their slot constants). Empty: no constant call site, the name is slot<n>.
constexpr const char* kSlotNames[kSlotCount] = {
    "hurt",        "hurt_0a",        "hurt_0d",        "ringout", "ringout_water", "ko",           "hurt_10",
    "attack",      "dash",           "grab",           "item_release", "item_effect_0b", "item_effect_0c",
    "blown_away",  "jump",           "",               "idle",    "item_use",      "item_effect_12", "support",
    "support_ride", "",              "",               "",
};

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) { return line > 0 ? shown + ":" + std::to_string(line) : shown; }

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", value);
    return text;
}

}  // namespace

std::string SlotName(uint32_t slot) {
    if (slot >= kSlotCount) return "slot" + std::to_string(slot);
    return *kSlotNames[slot] != '\0' ? std::string(kSlotNames[slot]) : "slot" + std::to_string(slot);
}

std::optional<uint32_t> SlotOf(std::string_view name) {
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        if (*kSlotNames[slot] != '\0' && name == kSlotNames[slot]) return slot;
    }
    if (name.size() <= 4 || name.substr(0, 4) != "slot") return std::nullopt;
    const std::string digits(name.substr(4));
    char* end = nullptr;
    const unsigned long value = std::strtoul(digits.c_str(), &end, 0);
    if (end == nullptr || *end != '\0' || digits.empty() || value >= kSlotCount) return std::nullopt;
    return static_cast<uint32_t>(value);
}

const char* LineName(Line line) { return line == Line::Intro ? "intro" : "win"; }

std::string Describe(const Entry& entry) { return entry.number >= 0 ? Hex(static_cast<uint32_t>(entry.number)) : entry.text; }

size_t VoiceSet::Count() const {
    size_t count = 0;
    for (const Choice& choice : slots) count += choice.Empty() ? 0 : 1;
    for (const LineSet* lines : {&intro, &win}) count += (lines->any.Empty() ? 0 : 1) + lines->against.size();
    return count;
}

std::optional<VoiceSet> ParseVoices(std::string_view text, const std::string& shown, const std::string& mod,
                                    const std::string& fighter, uint32_t id, const KnownFighter& known,
                                    std::vector<ReportLine>& report) {
    std::istringstream stream{std::string(text)};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
    if (parsed.is_err()) return std::nullopt;  // registry::CollectContent has reported it
    const TomlValue doc = parsed.unwrap();
    if (!doc.is_table() || !doc.contains("voices")) return std::nullopt;
    const auto warn = [&](int line, const std::string& message) {
        report.push_back({ReportLine::Level::Warning, mod, At(shown, line) + ": [voices] " + message});
    };
    const TomlValue& voices = doc.at("voices");
    VoiceSet set;
    set.mod = mod;
    set.fighter = fighter;
    set.id = id;
    set.shown = shown;
    if (!voices.is_table()) {
        warn(ValueLine(voices), "must be a table of event kinds (ignored)");
        return set;
    }
    // One value: a cue text, a sound id, or a list of them.
    const auto choiceOf = [&](const std::string& key, const TomlValue& value, Choice& out) {
        const auto one = [&](const TomlValue& v, Entry& entry) {
            if (v.is_string()) {
                entry.text = v.as_string();
                if (entry.text.empty()) {
                    warn(ValueLine(v), key + ": an empty cue id (dropped)");
                    return false;
                }
                return true;
            }
            if (v.is_integer() && v.as_integer() >= 0 && v.as_integer() < kNone) {
                entry.number = v.as_integer();
                return true;
            }
            warn(ValueLine(v), key + ": a cue id (\"<id>\", \"<mod>:<id>\", \"vanilla:<name>\") or a sound id 0-0xFFFE is expected (dropped)");
            return false;
        };
        Choice choice;
        choice.line = ValueLine(value);
        if (value.is_array()) {
            for (const TomlValue& v : value.as_array()) {
                Entry entry;
                if (one(v, entry)) choice.entries.push_back(std::move(entry));
            }
            if (value.as_array().empty()) warn(ValueLine(value), key + ": an empty list (dropped)");
        } else {
            Entry entry;
            if (one(value, entry)) choice.entries.push_back(std::move(entry));
        }
        out = std::move(choice);
    };
    // An opponent key: a vanilla code, a fighter of the mod, or "<mod>:<name>".
    const auto opponentOf = [&](const std::string& key) -> std::optional<std::string> {
        if (key.find(':') != std::string::npos) return known(key) ? std::optional<std::string>(key) : std::nullopt;
        if (known("vanilla:" + key)) return "vanilla:" + key;
        if (known(mod + ":" + key)) return mod + ":" + key;
        return std::nullopt;
    };
    for (const auto& [key, value] : voices.as_table()) {
        if (key == "intro" || key == "win") {
            LineSet& lines = key == "intro" ? set.intro : set.win;
            if (!value.is_table()) {
                choiceOf(key, value, lines.any);
                continue;
            }
            for (const auto& [against, v] : value.as_table()) {
                const std::string named = key + "." + against;
                if (against == "any") {
                    choiceOf(named, v, lines.any);
                    continue;
                }
                const std::optional<std::string> opponent = opponentOf(against);
                if (!opponent) {
                    warn(ValueLine(v), named + ": '" + against + "' is no fighter (a vanilla code, a fighter of the mod, or " +
                                           "\"<mod>:<name>\"; dropped)");
                    continue;
                }
                choiceOf(named, v, lines.against[*opponent]);
                if (lines.against[*opponent].Empty()) lines.against.erase(*opponent);
            }
            continue;
        }
        if (key == "continue") {
            warn(ValueLine(value), "continue: no picker of phase 6 plays it (PickContinueVoice 80098EBC is not wrapped; ignored)");
            continue;
        }
        const std::optional<uint32_t> slot = SlotOf(key);
        if (!slot) {
            warn(ValueLine(value), "'" + key + "' is no event kind (intro, win, a slot name such as attack or hurt, or " +
                                       "slot<n> for n 0-23; dropped)");
            continue;
        }
        if (!set.slots[*slot].Empty()) {
            warn(ValueLine(value), "'" + key + "' names slot " + std::to_string(*slot) + " (" + SlotName(*slot) +
                                       ") a second time (the first stays)");
            continue;
        }
        choiceOf(key, value, set.slots[*slot]);
    }
    return set;
}

const Choice* Find(const VoiceSet& set, const Ask& ask) {
    if (!ask.line) {
        if (ask.slot >= kSlotCount) return nullptr;
        const Choice& choice = set.slots[ask.slot];
        return choice.Empty() ? nullptr : &choice;
    }
    const LineSet& lines = ask.which == Line::Intro ? set.intro : set.win;
    for (const std::string& opponent : ask.opponents) {
        const auto it = lines.against.find(opponent);
        if (it != lines.against.end() && !it->second.Empty()) return &it->second;
    }
    return lines.any.Empty() ? nullptr : &lines.any;
}

std::optional<uint32_t> Resolve(const Entry& entry, const std::string& mod, const CueResolver& resolver, std::string* why) {
    if (entry.number >= 0) return static_cast<uint32_t>(entry.number);
    if (!resolver) {
        if (why) *why = "cue ids need the sound service";
        return std::nullopt;
    }
    const std::optional<uint32_t> id = resolver(mod, entry.text, why);
    if (id && *id >= kNone) {
        if (why) *why = "its id " + Hex(*id) + " is no sound id";
        return std::nullopt;
    }
    return id;
}

const VoiceSet* Plan::For(uint32_t id) const {
    const auto it = sets.find(id);
    return it == sets.end() ? nullptr : &it->second;
}

Plan BuildPlan(const std::vector<Source>& sources, const KnownFighter& known, std::vector<ReportLine>& report) {
    Plan plan;
    for (const Source& source : sources) {
        std::ifstream file(source.file, std::ios::binary);
        if (!file) continue;  // registry::CollectContent has reported it
        std::ostringstream text;
        text << file.rdbuf();
        std::optional<VoiceSet> set = ParseVoices(text.str(), source.shown, source.mod, source.fighter, source.id, known, report);
        if (!set || set->Count() == 0) continue;
        plan.sets.emplace(source.id, std::move(*set));
    }
    return plan;
}

Plan& Live() {
    static Plan plan;
    return plan;
}

}  // namespace mods::voices
