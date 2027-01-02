// Appear lists of mods: the plan and the table edit (runtime/include/mods/item_appear.h; mod system phase 9 step 15,
// docs/mod-system-phase9.md L10). Pure: no guest memory; the game side is item_appear_guest.cpp.
#include "mods/item_appear.h"

#include <toml.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>

namespace mods::item_appear {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;
using registry::Kind;

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) { return line > 0 ? shown + ":" + std::to_string(line) : shown; }

uint32_t Be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
void SetBe32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v >> 24);
    p[1] = uint8_t(v >> 16);
    p[2] = uint8_t(v >> 8);
    p[3] = uint8_t(v);
}
uint16_t Be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }
void SetBe16(uint8_t* p, uint16_t v) {
    p[0] = uint8_t(v >> 8);
    p[1] = uint8_t(v);
}
float BitsFloat(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
uint32_t FloatBits(float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return bits;
}

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

std::string Weight(float w) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.2f", w);
    return b;
}

std::optional<int32_t> ListFromText(const std::string& text) {
    if (text == "A") return 0;
    if (text == "B") return 1;
    if (text == "C") return 2;
    return std::nullopt;
}

const registry::Entry* FindStage(const registry::Set& set, const std::string& text) {
    const registry::Registry& stages = set.Of(Kind::Stage);
    if (const registry::Entry* e = stages.Find(text)) return e;
    if (text.find(':') == std::string::npos) return stages.Find("vanilla:" + text);
    return nullptr;
}

// Stage strings -> ids (unknown ones: a warning each).
std::vector<int32_t> StageIds(const registry::Set& set, const std::vector<std::string>& names, const std::string& mod,
                              const std::string& where, const std::string& what, std::vector<ReportLine>& report) {
    std::vector<int32_t> ids;
    for (const std::string& name : names) {
        if (const registry::Entry* e = FindStage(set, name)) ids.push_back(static_cast<int32_t>(e->id));
        else report.push_back({ReportLine::Level::Warning, mod, where + ": " + what + " names no stage '" + name + "' (ignored)"});
    }
    return ids;
}

bool OnStage(bool all, const std::vector<int32_t>& stages, int32_t stage) {
    return all || std::find(stages.begin(), stages.end(), stage) != stages.end();
}

size_t FindType(const std::vector<Pair>& pairs, uint32_t type) {
    for (size_t i = 0; i < pairs.size(); ++i) {
        if (pairs[i].type == type) return i;
    }
    return pairs.size();
}

std::string PairsText(const std::vector<Pair>& pairs) {
    if (pairs.empty()) return "none";
    std::string text;
    for (const Pair& p : pairs) text += (text.empty() ? "" : " ") + Hex(p.type) + " " + Weight(p.weight);
    return text;
}

}  // namespace

char ListName(uint32_t list) { return list == 0 ? 'A' : list == 1 ? 'B' : 'C'; }

AppearFile ParseFile(std::string_view text, const std::string& shown, const std::string& mod, std::vector<ReportLine>& report) {
    AppearFile out;
    out.mod = mod;
    out.file = shown;
    out.present = true;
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
    const auto warn = [&](int line, const std::string& t) { report.push_back({ReportLine::Level::Warning, mod, At(shown, line) + ": " + t}); };
    const auto error = [&](int line, const std::string& t) { report.push_back({ReportLine::Level::Error, mod, At(shown, line) + ": " + t}); };
    for (const auto& [key, value] : doc.as_table()) {
        const int line = ValueLine(value);
        if (key == "remove") {
            if (!value.is_array()) {
                error(line, "remove must be an array of tables [[remove]] (ignored)");
                continue;
            }
            for (const TomlValue& row : value.as_array()) {
                const int at = ValueLine(row);
                if (!row.is_table()) {
                    error(at, "[[remove]] holds tables (skipped)");
                    continue;
                }
                RemoveRow r;
                r.line = at;
                bool ok = true;
                for (const auto& [part, field] : row.as_table()) {
                    const int pat = ValueLine(field);
                    if (part == "item" && field.is_string()) {
                        r.item = field.as_string();
                    } else if (part == "list" && field.is_string() && ListFromText(field.as_string())) {
                        r.list = *ListFromText(field.as_string());
                    } else if (part == "stages" && field.is_string() && field.as_string() == "all") {
                        r.allStages = true;
                    } else if (part == "stages" && field.is_array()) {
                        r.allStages = false;
                        for (const TomlValue& stage : field.as_array()) {
                            if (stage.is_string()) r.stages.push_back(stage.as_string());
                            else error(ValueLine(stage), "remove.stages holds stage string ids (ignored)");
                        }
                    } else if (part == "item" || part == "list" || part == "stages") {
                        error(pat, "remove." + part + " has the wrong value (row skipped)");
                        ok = false;
                    } else {
                        warn(pat, "'remove." + part + "' is not a key of [[remove]] (item, list, stages; ignored)");
                    }
                }
                if (ok && r.item.empty()) {
                    error(at, "a [[remove]] row needs item (skipped)");
                    ok = false;
                }
                if (ok) out.removes.push_back(std::move(r));
            }
        } else if (key == "training") {
            if (!value.is_table()) {
                error(line, "[training] must be a table (ignored)");
                continue;
            }
            for (const auto& [part, field] : value.as_table()) {
                const int pat = ValueLine(field);
                if (part != "items") {
                    warn(pat, "'training." + part + "' is not a key of [training] (items; ignored)");
                    continue;
                }
                const std::string v = field.is_string() ? field.as_string() : std::string();
                if (v == "entry0" || v == "entry1" || v == "entry2") {
                    out.trainingEntry = static_cast<uint32_t>(v[5] - '0');
                    out.trainingLine = pat;
                } else {
                    error(pat, "training.items must be \"entry0\", \"entry1\" or \"entry2\" (ignored)");
                }
            }
        } else {
            warn(line, "'" + key + "' is not read in appear.toml (remove, training; ignored)");
        }
    }
    return out;
}

AppearFile CollectFile(const fs::path& modFolder, const std::string& mod, std::vector<ReportLine>& report) {
    const fs::path file = modFolder / registry::kContentFolder / "items" / "appear.toml";
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return AppearFile{mod, {}, {}, std::nullopt, 0, false};
    std::ifstream stream(file, std::ios::binary);
    std::ostringstream text;
    text << stream.rdbuf();
    return ParseFile(text.str(), std::string(registry::kContentFolder) + "/items/appear.toml", mod, report);
}

Plan BuildPlan(const items::Plan& items, const registry::Set& set, const std::vector<AppearFile>& files,
               std::vector<ReportLine>& report) {
    Plan plan;
    for (const items::Entry& e : items.items) {
        for (const items::AppearRow& row : e.appear) {
            Add add;
            add.type = e.id;
            add.item = e.stringId;
            add.list = static_cast<uint32_t>(*ListFromText(std::string(1, row.list)));
            add.allStages = row.allStages;
            add.stages = StageIds(set, row.stages, row.mod, At(row.file, row.line), "appear of " + e.stringId, report);
            add.weight = static_cast<float>(row.weight);
            add.mod = row.mod;
            if (!add.allStages && add.stages.empty()) continue;
            if (!e.visible) {
                report.push_back({ReportLine::Level::Warning, row.mod, At(row.file, row.line) + ": " + e.stringId +
                                                                           " is hidden: its appear rows are not added"});
                continue;
            }
            plan.adds.push_back(std::move(add));
        }
        if (!e.visible) {
            Remove r;
            r.type = e.id;
            r.item = e.stringId;
            std::string by;
            for (const std::string& mod : e.editedBy) by += (by.empty() ? "" : ", ") + mod;
            r.why = "hidden" + (by.empty() ? std::string() : " by " + by);
            plan.removes.push_back(std::move(r));
        }
    }
    for (const AppearFile& file : files) {
        if (!file.present) continue;
        for (const RemoveRow& row : file.removes) {
            const items::Entry* e = items.Find(Kind::Item, row.item);
            if (e == nullptr) {
                report.push_back({ReportLine::Level::Warning, file.mod, At(file.file, row.line) + ": [[remove]] item '" + row.item +
                                                                            "' names no item (ignored)"});
                continue;
            }
            Remove r;
            r.type = e->id;
            r.item = e->stringId;
            r.list = row.list;
            r.allStages = row.allStages;
            r.stages = StageIds(set, row.stages, file.mod, At(file.file, row.line), "[[remove]] " + row.item, report);
            r.mod = file.mod;
            r.why = "appear.toml of " + file.mod;
            if (!r.allStages && r.stages.empty()) continue;
            plan.removes.push_back(std::move(r));
        }
        if (file.trainingEntry) {
            if (plan.trainingEntry && *plan.trainingEntry != *file.trainingEntry) {
                report.push_back({ReportLine::Level::Warning, file.mod, At(file.file, file.trainingLine) + ": [training] items entry" +
                                                                            std::to_string(*file.trainingEntry) + " replaces entry" +
                                                                            std::to_string(*plan.trainingEntry) + " of " + plan.trainingMod});
            }
            plan.trainingEntry = file.trainingEntry;
            plan.trainingMod = file.mod;
        }
    }
    return plan;
}

Plan& Live() {
    static Plan plan;
    return plan;
}

uint32_t EntryCount(const uint8_t* table) { return Be16(table + kEntryCountAt); }

std::vector<Pair> ReadList(const uint8_t* table, uint32_t entry, uint32_t list) {
    const uint8_t* e = table + kEntryBase + entry * kEntryStride;
    const uint32_t count = std::min<uint32_t>(Be16(e + kCountAt[list]), kCapacity[list]);
    std::vector<Pair> out;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* p = e + kPairsAt[list] + i * kPairBytes;
        out.push_back({Be32(p), BitsFloat(Be32(p + 4))});
    }
    return out;
}

void WriteList(uint8_t* table, uint32_t entry, uint32_t list, const std::vector<Pair>& pairs) {
    uint8_t* e = table + kEntryBase + entry * kEntryStride;
    const uint32_t count = std::min<uint32_t>(static_cast<uint32_t>(pairs.size()), kCapacity[list]);
    SetBe16(e + kCountAt[list], static_cast<uint16_t>(count));
    for (uint32_t i = 0; i < kCapacity[list]; ++i) {
        uint8_t* p = e + kPairsAt[list] + i * kPairBytes;
        SetBe32(p, i < count ? pairs[i].type : 0);
        SetBe32(p + 4, i < count ? FloatBits(pairs[i].weight) : 0);
    }
}

ApplyResult Apply(const Plan& plan, int32_t stage, const std::string& stageText, uint8_t* table, const ListHook& hook) {
    ApplyResult result;
    for (uint32_t list = 0; list < kLists; ++list) {
        std::array<std::vector<Pair>, kEditedEntries> before, now;
        for (uint32_t entry = 0; entry < kEditedEntries; ++entry) before[entry] = now[entry] = ReadList(table, entry, list);
        const std::string name(1, ListName(list));
        for (const Remove& r : plan.removes) {
            if ((r.list >= 0 && static_cast<uint32_t>(r.list) != list) || !OnStage(r.allStages, r.stages, stage)) continue;
            for (uint32_t entry = 0; entry < kEditedEntries; ++entry) {
                const size_t at = FindType(now[entry], r.type);
                if (at == now[entry].size()) continue;
                now[entry].erase(now[entry].begin() + static_cast<std::ptrdiff_t>(at));
            }
        }
        for (const Add& a : plan.adds) {
            if (a.list != list || !OnStage(a.allStages, a.stages, stage)) continue;
            for (uint32_t entry = 0; entry < 2; ++entry) {
                const size_t at = FindType(now[entry], a.type);
                if (at != now[entry].size()) {
                    now[entry][at].weight = a.weight;
                } else if (now[entry].size() < kCapacity[list]) {
                    now[entry].push_back({a.type, a.weight});
                } else {
                    result.refusals.push_back("stage " + stageText + " entry " + std::to_string(entry) + " list " + name + " is full (" +
                                              std::to_string(kCapacity[list]) + " pairs): " + a.item + " (" + a.mod + ") not added");
                }
            }
        }
        if (hook) {
            for (uint32_t entry = 0; entry < kEditedEntries; ++entry) {
                hook(entry, list, now[entry]);
                if (now[entry].size() > kCapacity[list]) {
                    result.refusals.push_back("stage " + stageText + " entry " + std::to_string(entry) + " list " + name + ": item.appear left " +
                                              std::to_string(now[entry].size()) + " pairs, the capacity is " +
                                              std::to_string(kCapacity[list]) + " (the rest cut)");
                    now[entry].resize(kCapacity[list]);
                }
            }
        }
        const bool edited01 = now[0] != before[0] || now[1] != before[1];
        if (edited01) {
            // Entry 1: the types also in entry 0 first (UpdateItemOdds writes its matches at entry 1's slot index).
            std::stable_partition(now[1].begin(), now[1].end(), [&](const Pair& p) {
                return p.type != 0 && FindType(now[0], p.type) != now[0].size();
            });
        }
        for (uint32_t entry = 0; entry < kEditedEntries; ++entry) {
            if (now[entry] == before[entry]) continue;
            WriteList(table, entry, list, now[entry]);
            result.changed = true;
            result.changes.push_back("stage " + stageText + " entry " + std::to_string(entry) + " " + name + ": " +
                                     PairsText(before[entry]) + " -> " + PairsText(now[entry]));
        }
    }
    return result;
}

std::string ListText(const uint8_t* table, uint32_t entry, uint32_t list) {
    return "entry " + std::to_string(entry) + " " + ListName(list) + " " + PairsText(ReadList(table, entry, list));
}

}  // namespace mods::item_appear
