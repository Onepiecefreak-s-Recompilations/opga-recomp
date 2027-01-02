// Fighters with their own code and files (runtime/include/mods/chara_content.h; docs/mod-system-phase6.md step 2).
#include "mods/chara_content.h"

#include "mods/pack_edit.h"

#include <toml.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>

namespace mods::characters {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

constexpr const char* kRoleNames[kRoles] = {"a", "b", "c", "d", "select_portrait", "menu_portrait", "vs", "command_chart",
                                            "secret_model"};
// Roles the content may name that phase 7 reads (I3): kept and reported.
constexpr const char* kLaterRoles[] = {"new_skill", "party_portrait", "unlock_notice"};
// [stats]: the columns of character.start_stats, then character.start_exp's.
constexpr const char* kStatColumns[] = {"level", "hp", "atk", "def", "spr", "spt", "itm"};

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", value);
    return text;
}

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) { return line > 0 ? shown + ":" + std::to_string(line) : shown; }

std::string Lower(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 0x20);
    }
    return text;
}

std::string Quoted(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

std::optional<fs::path> InsideMod(const fs::path& folder, const fs::path& modFolder, const std::string& written,
                                  std::string& why) {
    const fs::path relative = fs::path(std::u8string(written.begin(), written.end()));
    if (written.empty() || relative.is_absolute() || relative.has_root_name()) {
        why = "'" + written + "' is not a path relative to character.toml's folder";
        return std::nullopt;
    }
    const fs::path full = (folder / relative).lexically_normal();
    const fs::path inside = full.lexically_relative(modFolder.lexically_normal());
    if (inside.empty() || *inside.begin() == "..") {
        why = "'" + written + "' leaves the mod's folder";
        return std::nullopt;
    }
    return full;
}

bool IsPack(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    char head[16] = {};
    stream.read(head, sizeof(head));
    return stream.gcount() == sizeof(head) && std::memcmp(head + 8, "FSM_v1.2", 8) == 0;
}

// A PNG (the 8-byte signature) or a GX TPL (magic 0x0020AF30): the pictures files.stage_flag takes (P194).
bool IsFlagPicture(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    unsigned char head[8] = {};
    stream.read(reinterpret_cast<char*>(head), sizeof(head));
    if (stream.gcount() != sizeof(head)) return false;
    static constexpr unsigned char kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    static constexpr unsigned char kTpl[4] = {0x00, 0x20, 0xAF, 0x30};
    return std::memcmp(head, kPng, 8) == 0 || std::memcmp(head, kTpl, 4) == 0;
}

const tables::TableCopy* TableNamed(const tables::Layout& layout, std::string_view name) {
    for (uint32_t i = 0; i < layout.count; ++i) {
        if (name == layout.tables[i].name) return &layout.tables[i];
    }
    return nullptr;
}

uint32_t ReadWord(const tables::GuestMemory& memory, uint32_t address) {
    uint8_t b[4] = {};
    memory.Read(address, b, 4);
    return uint32_t{b[0]} << 24 | uint32_t{b[1]} << 16 | uint32_t{b[2]} << 8 | b[3];
}

bool WriteWord(tables::GuestMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    return memory.Write(address, b, 4);
}

bool WriteText(tables::GuestMemory& memory, uint32_t address, uint32_t bytes, const std::string& text) {
    std::vector<uint8_t> row(bytes, 0);
    std::memcpy(row.data(), text.data(), std::min<size_t>(text.size(), bytes - 1));
    return memory.Write(address, row.data(), row.size());
}

// A regex that matches `text` literally (codes and paths: letters, digits, '_', '/', '.').
std::string Escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (std::strchr(".^$|()[]{}*+?\\", c) != nullptr) out += '\\';
        out += c;
    }
    return out;
}

// The code whose files a fighter's canonical names alias: its base's, or the template's.
std::string BaseCode(const registry::Set& set, int64_t base) {
    const registry::Entry* entry = set.Of(registry::Kind::Character).FindId(static_cast<uint32_t>(base >= 0 ? base : kTemplateId));
    return entry != nullptr ? entry->name : "luf";
}

Plan& LivePlan() {
    static Plan plan;
    return plan;
}

}  // namespace

const char* RoleName(Role role) { return kRoleNames[static_cast<size_t>(role)]; }

bool MenuRole(Role role) { return static_cast<size_t>(role) >= static_cast<size_t>(Role::SelectPortrait); }

std::string CanonicalCode(uint32_t id) {
    char text[16];
    std::snprintf(text, sizeof(text), "x%02x", id);
    return text;
}

std::string SecretName(uint32_t id, const std::string& code) { return id == 4 ? std::string("snjm") : code; }

std::string RoleFile(const std::string& code, Role role) {
    switch (role) {
    case Role::A: return "chara/" + code + "_1p_a.pac";
    case Role::B: return "chara/" + code + "_1p_b.pac";
    case Role::C: return "chara/" + code + "_1p_c.pac";
    case Role::D: return "chara/" + code + "_1p_d.pac";
    case Role::SelectPortrait: return "buff/char/char_sel_" + code + ".pac";
    case Role::MenuPortrait: return "buff/char/" + code + "/sp_" + code + ".pac";
    case Role::Vs: return "battle/vs/eng_" + code + "_1p.pac";
    case Role::CommandChart: return "battle/pause/cmd_" + code + ".pac_eng";
    case Role::SecretModel: return "esoteric/" + code + "_1p.pac";
    }
    return {};
}

Content ParseContent(std::string_view text, const registry::Entry& entry, const registry::Set& set,
                     const fs::path& modFolder, std::vector<ReportLine>& report) {
    const registry::Registry& fighters = set.Of(registry::Kind::Character);
    Content content;
    content.stringId = entry.stringId;
    content.mod = entry.mod;
    content.id = entry.id;
    content.base = entry.base;
    if (entry.base >= 0) {
        if (const registry::Entry* base = fighters.FindId(static_cast<uint32_t>(entry.base))) content.baseStringId = base->stringId;
    }
    content.baseCode = BaseCode(set, entry.base);
    content.shown = entry.file;
    content.folder = (modFolder / fs::path(std::u8string(entry.file.begin(), entry.file.end()))).parent_path();
    const auto error = [&](int line, const std::string& message) {
        report.push_back({ReportLine::Level::Error, entry.mod, At(content.shown, line) + ": " + message});
    };
    const auto warn = [&](int line, const std::string& message) {
        report.push_back({ReportLine::Level::Warning, entry.mod, At(content.shown, line) + ": " + message});
    };
    std::istringstream stream{std::string(text)};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, content.shown);
    if (parsed.is_err()) return content;  // registry::CollectContent has reported it
    const TomlValue doc = parsed.unwrap();
    if (!doc.contains("character") || !doc.at("character").is_table()) return content;
    const TomlValue& head = doc.at("character");

    if (head.contains("name")) {
        const TomlValue& value = head.at("name");
        if (!value.is_string() || value.as_string().empty()) {
            error(ValueLine(value), "name must be a text id (\"@lang:<key>\") or a text (ignored)");
        } else {
            content.name = value.as_string();
            if (content.name.rfind("@lang:", 0) != 0) {
                warn(ValueLine(value), "name '" + content.name + "' is shown as written (a text id is \"@lang:<key>\")");
            }
        }
    }
    if (head.contains("code")) {
        const TomlValue& value = head.at("code");
        if (!value.is_string()) error(ValueLine(value), "code must be a string (ignored)");
        else content.code = value.as_string();
    }
    if (head.contains("supports")) {
        const TomlValue& value = head.at("supports");
        const registry::Registry& supports = set.Of(registry::Kind::Support);
        std::string problem;
        std::vector<uint32_t> ids;
        std::vector<std::string> names;
        if (!value.is_array()) {
            problem = "supports must be a list of \"vanilla:<support>\"";
        } else if (value.as_array().size() > kMaxOwnSupports) {
            problem = std::to_string(value.as_array().size()) + " supports, more than the " + std::to_string(kMaxOwnSupports) +
                      " of a character.own_supports record";
        } else {
            for (const TomlValue& item : value.as_array()) {
                // Phase 9 step 9: an extended support of the registry too (mods/support_content.h).
                const registry::Entry* support = item.is_string() ? supports.Find(item.as_string()) : nullptr;
                if (support == nullptr) {
                    problem = (item.is_string() ? "'" + item.as_string() + "'" : std::string("a value")) +
                              " is no entry of the support registry";
                    break;
                }
                ids.push_back(support->id);
                names.push_back(support->stringId);
            }
        }
        if (!problem.empty()) {
            error(ValueLine(value), problem + " (supports ignored; the base's stay)");
        } else {
            content.supportsSet = true;
            content.supports = std::move(ids);
            content.supportNames = std::move(names);
        }
    }

    // [files] and [files.menu]: a path, { from, edits } or nothing per role.
    const auto parseRole = [&](Role role, const TomlValue& value, const std::string& what) {
        const int line = ValueLine(value);
        FileSpec spec;
        spec.line = line;
        std::string why;
        const std::string stays = entry.base >= 0 ? " (ignored; the base's file stays)" : " (ignored; the template's file stays)";
        if (value.is_string()) {
            spec.written = value.as_string();
            const auto file = InsideMod(content.folder, modFolder, spec.written, why);
            if (!file) return error(line, what + ": " + why + stays);
            if (!fs::is_regular_file(*file)) return error(line, what + ": '" + spec.written + "' is missing" + stays);
            if (!IsPack(*file)) return error(line, what + ": '" + spec.written + "' is not a pack (no FSM_v1.2 header)" + stays);
            spec.kind = FileSpec::Kind::Whole;
            spec.host = *file;
        } else if (value.is_table()) {
            if (!value.contains("from") || !value.at("from").is_string()) {
                return error(line, what + " needs from = \"vanilla:<code>\" or the path of a pack" + stays);
            }
            for (const auto& [k, v] : value.as_table()) {
                if (k != "from" && k != "edits") warn(ValueLine(v), what + "." + k + " is not read (ignored)");
            }
            spec.from = value.at("from").as_string();
            if (spec.from.rfind("vanilla:", 0) == 0) {
                const registry::Entry* source = fighters.Find(spec.from);
                if (source == nullptr || !source->Vanilla()) return error(line, what + ": '" + spec.from + "' is no vanilla fighter" + stays);
                spec.fromArchive = role == Role::SecretModel
                                       ? "esoteric/" + SecretName(source->id, source->name) + "_1p.pac"
                                       : RoleFile(source->name, role);
            } else {
                const auto file = InsideMod(content.folder, modFolder, spec.from, why);
                if (!file || !fs::is_regular_file(*file) || !IsPack(*file)) {
                    return error(line, what + ": from " +
                                           (!file ? why : "'" + spec.from + "' is " + (fs::exists(*file) ? "not a pack" : "missing")) +
                                           stays);
                }
                spec.fromHost = *file;
            }
            if (value.contains("edits")) {
                const TomlValue& edits = value.at("edits");
                if (!edits.is_string()) return error(ValueLine(edits), what + ".edits must be the path of a pack.toml-format file" + stays);
                spec.edits = edits.as_string();
                const auto file = InsideMod(content.folder, modFolder, spec.edits, why);
                if (!file || !fs::is_regular_file(*file)) {
                    return error(ValueLine(edits), what + ".edits: " + (!file ? why : "'" + spec.edits + "' is missing") + stays);
                }
                spec.editsHost = *file;
                std::ifstream editsStream(*file, std::ios::binary);
                std::ostringstream editsText;
                editsText << editsStream.rdbuf();
                std::vector<std::string> errors;
                const std::string folderShown = content.shown.substr(0, content.shown.rfind('/') + 1);
                const std::vector<PackEditRow> rows = ParsePackToml(editsText.str(), folderShown + spec.edits, errors);
                for (const std::string& problem : errors) report.push_back({ReportLine::Level::Error, entry.mod, problem + " (row skipped)"});
                if (rows.empty()) return error(ValueLine(edits), what + ".edits: '" + spec.edits + "' has no entry edit" + stays);
            }
            spec.written = "from " + spec.from + (spec.edits.empty() ? "" : " + " + spec.edits);
            spec.kind = FileSpec::Kind::Derived;
        } else {
            return error(line, what + " must be a path or { from, edits }" + stays);
        }
        content.roles[static_cast<size_t>(role)] = std::move(spec);
    };
    // [files] stage_flag (P194): a PNG or a GX TPL in the mod; the runtime reads it when stage 0x12 loads the flags.
    const auto parseStageFlag = [&](const TomlValue& value) {
        const int line = ValueLine(value);
        const std::string stays = " (ignored; the base's flag stays)";
        if (!value.is_string()) return error(line, "files.stage_flag must be the path of a PNG or a TPL" + stays);
        std::string why;
        const auto file = InsideMod(content.folder, modFolder, value.as_string(), why);
        if (!file) return error(line, "files.stage_flag: " + why + stays);
        if (!fs::is_regular_file(*file)) return error(line, "files.stage_flag: '" + value.as_string() + "' is missing" + stays);
        if (!IsFlagPicture(*file)) return error(line, "files.stage_flag: '" + value.as_string() + "' is neither a PNG nor a TPL" + stays);
        content.stageFlag = *file;
        content.stageFlagWritten = value.as_string();
        content.stageFlagLine = line;
    };
    const auto roleTable = [&](const TomlValue& table, bool menu) {
        for (const auto& [name, value] : table.as_table()) {
            const std::string what = std::string(menu ? "files.menu." : "files.") + name;
            if (!menu && name == "menu") continue;
            if (!menu && name == "stage_flag") {
                parseStageFlag(value);
                continue;
            }
            if (menu && (name == "face" || name == "name")) {
                // The runtime pages' pictures (phase 6 step 7, mods/chara_pages.h): a PNG in the mod.
                std::string why;
                const auto file = value.is_string() ? InsideMod(content.folder, modFolder, value.as_string(), why) : std::nullopt;
                if (!value.is_string()) {
                    warn(ValueLine(value), what + " must be the path of a PNG (ignored; the base's picture is shown)");
                } else if (!file) {
                    warn(ValueLine(value), what + ": " + why + " (ignored; the base's picture is shown)");
                } else if (!fs::is_regular_file(*file)) {
                    warn(ValueLine(value), what + ": '" + value.as_string() + "' is missing (ignored; the base's picture is shown)");
                } else {
                    (name == "face" ? content.facePicture : content.namePicture) = *file;
                }
                continue;
            }
            size_t index = kRoles;
            for (size_t r = 0; r < kRoles; ++r) {
                if (name == kRoleNames[r] && MenuRole(static_cast<Role>(r)) == menu) index = r;
            }
            if (index == kRoles) {
                bool later = false;
                for (const char* role : kLaterRoles) later = later || (menu && name == role);
                if (later) {
                    content.later.push_back(name);
                    report.push_back({ReportLine::Level::Note, entry.mod,
                                      At(content.shown, ValueLine(value)) + ": " + what + " is kept; it is read in phase 7"});
                } else {
                    warn(ValueLine(value), what + " is not a file role of " + (menu ? "[files.menu]" : "[files] (a, b, c, d, stage_flag)") +
                                               " (ignored)");
                }
                continue;
            }
            parseRole(static_cast<Role>(index), value, what);
        }
    };
    if (doc.contains("files")) {
        const TomlValue& files = doc.at("files");
        if (!files.is_table()) {
            error(ValueLine(files), "[files] must be a table (ignored)");
        } else {
            roleTable(files, false);
            if (files.contains("menu")) {
                if (files.at("menu").is_table()) roleTable(files.at("menu"), true);
                else error(ValueLine(files.at("menu")), "[files.menu] must be a table (ignored)");
            }
        }
    }

    if (doc.contains("stats")) {
        const TomlValue& stats = doc.at("stats");
        content.statsLine = ValueLine(stats);
        if (!stats.is_table()) {
            error(content.statsLine, "[stats] must be a table (ignored)");
        } else {
            for (const auto& [name, value] : stats.as_table()) {
                bool known = name == "exp";
                for (const char* column : kStatColumns) known = known || name == column;
                if (!known) {
                    warn(ValueLine(value), "stats." + name + " is not a stat (level, hp, atk, def, spr, spt, itm, exp; ignored)");
                } else if (!value.is_integer()) {
                    error(ValueLine(value), "stats." + name + " must be a number (ignored)");
                } else {
                    content.stats[name] = value.as_integer();
                }
            }
        }
    }

    if (doc.contains("unlock")) {
        const TomlValue& unlock = doc.at("unlock");
        if (!unlock.is_table()) {
            error(ValueLine(unlock), "[unlock] must be a table (ignored)");
        } else {
            for (const auto& [name, value] : unlock.as_table()) {
                if (name == "default") {
                    const std::string state = value.is_string() ? value.as_string() : std::string();
                    if (state == "open") content.unlockDefault = 0;
                    else if (state == "locked") content.unlockDefault = 2;
                    else if (state == "hidden") content.unlockDefault = 3;
                    if (content.unlockDefault) content.unlockWritten = state;
                    else error(ValueLine(value), "unlock.default must be \"open\", \"locked\" or \"hidden\" (ignored)");
                } else if (name == "condition") {
                    report.push_back({ReportLine::Level::Note, entry.mod,
                                      At(content.shown, ValueLine(value)) + ": unlock.condition is kept; unlocking is read in phase 7"});
                } else {
                    warn(ValueLine(value), "unlock." + name + " is not read (ignored)");
                }
            }
        }
    }
    return content;
}

std::string PatchText(const Content& content) {
    if (content.stats.empty()) return {};
    // Blank lines first, so the patch parser's messages cite the [stats] line of character.toml.
    std::string text(content.statsLine > 4 ? static_cast<size_t>(content.statsLine - 4) : 0, '\n');
    std::string set;
    for (const char* column : kStatColumns) {
        const auto found = content.stats.find(column);
        if (found != content.stats.end()) set += (set.empty() ? "" : ", ") + std::string(column) + " = " + std::to_string(found->second);
    }
    if (!set.empty()) {
        text += "[[table]]\nschema = \"character.start_stats\"\nkey = " + Quoted(content.stringId) + "\nset = { " + set + " }\n";
    }
    if (const auto exp = content.stats.find("exp"); exp != content.stats.end()) {
        text += "[[table]]\nschema = \"character.start_exp\"\nkey = " + Quoted(content.stringId) + "\nset = { exp = " +
                std::to_string(exp->second) + " }\n";
    }
    return text;
}

const Fighter* Plan::Find(uint32_t id) const {
    for (const Fighter& fighter : fighters) {
        if (fighter.content.id == id) return &fighter;
    }
    return nullptr;
}

Fighter* Plan::FindMutable(uint32_t id) {
    for (Fighter& fighter : fighters) {
        if (fighter.content.id == id) return &fighter;
    }
    return nullptr;
}

Plan BuildPlan(const registry::Set& set, const std::vector<std::pair<std::string, fs::path>>& modFolders,
               std::vector<ReportLine>& report) {
    Plan plan;
    for (const registry::Entry& entry : set.Of(registry::Kind::Character).entries) {
        if (entry.Vanilla()) continue;
        const auto folder = std::find_if(modFolders.begin(), modFolders.end(),
                                         [&](const auto& item) { return item.first == entry.mod; });
        if (folder == modFolders.end()) continue;
        const fs::path file = folder->second / fs::path(std::u8string(entry.file.begin(), entry.file.end()));
        std::ifstream stream(file, std::ios::binary);
        std::ostringstream text;
        text << stream.rdbuf();
        Fighter fighter;
        fighter.content = ParseContent(text.str(), entry, set, folder->second, report);
        const std::string code = CanonicalCode(entry.id);
        for (size_t r = 0; r < kRoles; ++r) {
            const FileSpec& spec = fighter.content.roles[r];
            FileState& state = fighter.files[r];
            state.path = RoleFile(code, static_cast<Role>(r));
            state.set = spec.kind != FileSpec::Kind::None;
            if (state.set) {
                state.source = spec.kind == FileSpec::Kind::Whole ? "`" + spec.written + "`"
                                                                  : "`" + spec.from + "`" + (spec.edits.empty() ? "" : " + `" + spec.edits + "`");
                state.state = "planned";
            } else {
                state.state = entry.base >= 0 ? "the base's" : "the template's";
            }
        }
        plan.fighters.push_back(std::move(fighter));
    }
    return plan;
}

void FillEntries(std::vector<tables::ExtendedEntry>& entries, const registry::Set& set) {
    for (tables::ExtendedEntry& entry : entries) {
        if (entry.key != "character" || entry.base >= 0) continue;
        const registry::Entry* known = set.Of(registry::Kind::Character).FindId(entry.id);
        if (known != nullptr && !known->Vanilla()) entry.base = kTemplateId;
    }
}

std::vector<std::string> WriteRows(Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                   const std::function<uint32_t(uint32_t, const std::string&)>& allocate,
                                   std::vector<ReportLine>& report) {
    std::vector<std::string> log;
    for (Fighter& fighter : plan.fighters) {
        const Content& content = fighter.content;
        const std::string who = "[mods] character " + Hex(content.id) + " " + content.stringId + ": ";
        const std::string code = CanonicalCode(content.id);
        const auto rowOf = [&](const char* name) -> uint32_t {
            const tables::TableCopy* table = TableNamed(layout, name);
            if (table == nullptr || content.id >= table->capacity) {
                report.push_back({ReportLine::Level::Error, content.mod,
                                  content.shown + ": " + name + " has no row " + Hex(content.id) + " in this runtime (no relocated copy)"});
                return 0;
            }
            return table->copy + content.id * table->stride;
        };
        // I2: the canonical code in both code tables.
        bool written = true;
        for (const char* name : {"character.code", "character.code_copy"}) {
            const uint32_t at = rowOf(name);
            written = at != 0 && WriteText(memory, at, kCodeBytes, code) && written;
        }
        fighter.codeWritten = written;
        if (written) log.push_back(who + "character.code = character.code_copy = " + code);
        // I1: a fighter without a base: the template's rows, less the ones a template does not give.
        if (content.base < 0) {
            fighter.templateRows.clear();
            for (uint32_t i = 0; i < layout.count; ++i) {
                const tables::TableCopy& table = layout.tables[i];
                const std::string name = table.name;
                if (std::string(table.key) != "character" || table.fill != tables::Fill::Id) continue;
                if (name == "character.code" || name == "character.code_copy" || name == "character.attributes" ||
                    name == "character.special_hooks") {
                    continue;
                }
                if (name == "character.secret_attack_files" && content.roles[static_cast<size_t>(Role::SecretModel)].kind != FileSpec::Kind::None) continue;
                fighter.templateRows.push_back(name);
            }
            if (const uint32_t at = rowOf("character.attributes"); at != 0) {
                const uint8_t zero[2] = {0, 0};
                memory.Write(at, zero, 2);
            }
            if (const uint32_t at = rowOf("character.special_hooks"); at != 0) {
                const uint8_t zero[12] = {};
                memory.Write(at, zero, 12);
            }
            log.push_back(who + "no base: " + std::to_string(fighter.templateRows.size()) +
                          " row(s) from the template vanilla:luf; character.attributes 0 0, character.special_hooks 0 0 0");
        }
        // I13: own supports (the searched record FillCopies gave the id; cleared for a fighter without a base).
        if (content.supportsSet || content.base < 0) {
            const tables::TableCopy* table = TableNamed(layout, "character.own_supports");
            uint32_t record = 0;
            for (uint32_t r = 0; table != nullptr && r < table->capacity; ++r) {
                const uint32_t word = ReadWord(memory, table->copy + r * table->stride);
                if (static_cast<int32_t>(word) < 0) break;
                if (word == content.id) {
                    record = table->copy + r * table->stride;
                    break;
                }
            }
            if (record == 0) {
                report.push_back({ReportLine::Level::Error, content.mod,
                                  content.shown + ": character.own_supports has no record of " + Hex(content.id) + " (supports not written)"});
            } else {
                std::vector<uint32_t> words(kOwnSupportWords, 0);
                words[0] = content.id;
                const std::vector<uint32_t> ids = content.supportsSet ? content.supports : std::vector<uint32_t>{};
                for (size_t i = 0; i < ids.size(); ++i) words[1 + i] = ids[i];
                words[1 + ids.size()] = 0xFFFFFFFFu;
                for (size_t i = 0; i < words.size(); ++i) WriteWord(memory, record + static_cast<uint32_t>(4 * i), words[i]);
                std::string names;
                for (const std::string& name : content.supportNames) names += (names.empty() ? "" : " ") + name;
                log.push_back(who + "character.own_supports = " + (names.empty() ? std::string("(none)") : names));
            }
        }
        // secret_model: the nonzero secret name words point at "esoteric/x20".
        if (content.roles[static_cast<size_t>(Role::SecretModel)].kind != FileSpec::Kind::None) {
            const uint32_t at = rowOf("character.secret_attack_files");
            const std::string name = "esoteric/" + code;
            const uint32_t string = at != 0 && allocate ? allocate(static_cast<uint32_t>(name.size() + 1), "secret name " + name) : 0;
            if (at != 0 && string == 0) {
                report.push_back({ReportLine::Level::Error, content.mod, content.shown + ": no mod RAM for the secret name " + name});
            } else if (at != 0) {
                WriteText(memory, string, static_cast<uint32_t>(name.size() + 1), name);
                uint32_t words = 0;
                for (uint32_t v = 0; v < 3; ++v) {
                    if (v == 0 || ReadWord(memory, at + 4 * v) != 0) {
                        WriteWord(memory, at + 4 * v, string);
                        ++words;
                    }
                }
                log.push_back(who + "character.secret_attack_files = " + name + " (" + std::to_string(words) + " word(s), " + Hex(string) + ")");
            }
        }
    }
    return log;
}

std::vector<std::pair<std::string, ModFiles>> ArchiveFiles(const Plan& plan) {
    std::vector<std::pair<std::string, ModFiles>> out;
    for (const Fighter& fighter : plan.fighters) {
        const Content& content = fighter.content;
        auto mod = std::find_if(out.begin(), out.end(), [&](const auto& item) { return item.first == content.mod; });
        if (mod == out.end()) {
            out.push_back({content.mod, {}});
            mod = out.end() - 1;
        }
        ModFiles& files = mod->second;
        const std::string code = CanonicalCode(content.id);
        const std::string bc = content.baseCode;
        for (size_t r = 0; r < kRoles; ++r) {
            const FileSpec& spec = content.roles[r];
            if (spec.kind == FileSpec::Kind::None) continue;
            const Role role = static_cast<Role>(r);
            const std::string key = std::string(MenuRole(role) ? "files.menu." : "files.") + RoleName(role);
            if (spec.kind == FileSpec::Kind::Derived && spec.edits.empty() && !spec.fromArchive.empty()) {
                // A plain copy of an archive file: an alias of its data (first, so it wins over the base's alias).
                files.aliases.push_back({Escaped(spec.fromArchive), fighter.files[r].path, content.stringId, key});
                continue;
            }
            ApfStageFile file;
            file.path = fighter.files[r].path;
            file.stage = content.stringId;
            file.key = key;
            file.shown = content.shown + " " + key;
            if (spec.kind == FileSpec::Kind::Whole) {
                file.host = spec.host;
            } else if (spec.edits.empty()) {
                file.host = spec.fromHost;  // a plain copy of a mod file: that file
            } else {
                file.from = spec.fromArchive;
                file.fromHost = spec.fromHost;
                file.edits = spec.editsHost;
            }
            files.files.push_back(std::move(file));
        }
        // I3: every code-formed file of the base (or the template) under its canonical name.
        const std::string owner = content.stringId;
        files.aliases.push_back({"chara/" + Escaped(bc) + "((?:_w|s|_e)?_[0-9]+p_[a-d])\\.pac", "chara/" + code + "$1.pac", owner, "files"});
        files.aliases.push_back({"battle/vs/eng_" + Escaped(bc) + "(_[0-9]+p)\\.pac", "battle/vs/eng_" + code + "$1.pac", owner, "files.menu.vs"});
        files.aliases.push_back({"battle/pause/cmd_" + Escaped(bc) + "(\\.pac_[a-z]+)", "battle/pause/cmd_" + code + "$1", owner, "files.menu.command_chart"});
        files.aliases.push_back({"buff/char/char_sel_" + Escaped(bc) + "\\.pac", "buff/char/char_sel_" + code + ".pac", owner, "files.menu.select_portrait"});
        files.aliases.push_back({"buff/char/" + Escaped(bc) + "/sp_" + Escaped(bc) + "\\.pac", "buff/char/" + code + "/sp_" + code + ".pac", owner, "files.menu.menu_portrait"});
        files.aliases.push_back({"buff/nskill/" + Escaped(bc) + "_nskill\\.pac", "buff/nskill/" + code + "_nskill.pac", owner, "new_skill"});
        if (content.roles[static_cast<size_t>(Role::SecretModel)].kind != FileSpec::Kind::None) {
            const uint32_t baseId = static_cast<uint32_t>(content.base >= 0 ? content.base : kTemplateId);
            files.aliases.push_back({"esoteric/" + Escaped(SecretName(baseId, bc)) + "((?:_[0-9]+p)?)\\.pac", "esoteric/" + code + "$1.pac",
                                     owner, "files.menu.secret_model"});
        }
    }
    return out;
}

std::vector<std::string> ConfirmFiles(Plan& plan, const std::set<std::string>& composed,
                                      const std::vector<ApfStageResult>& results, const tables::Layout* layout,
                                      tables::GuestMemory* memory, std::vector<ReportLine>& report) {
    std::vector<std::string> log;
    for (Fighter& fighter : plan.fighters) {
        Content& content = fighter.content;
        const std::string who = "[mods] character " + Hex(content.id) + " " + content.stringId + ": ";
        fighter.aliases = 0;
        fighter.confirmed = true;
        bool any = false;
        for (const ApfStageResult& result : results) {
            if (result.stage != content.stringId || !result.ok || composed.count(Lower(result.path)) == 0) continue;
            any = true;
            if (result.alias) ++fighter.aliases;
        }
        for (size_t r = 0; r < kRoles; ++r) {
            FileState& state = fighter.files[r];
            if (!state.set) continue;
            const std::string key = std::string(MenuRole(static_cast<Role>(r)) ? "files.menu." : "files.") + RoleName(static_cast<Role>(r));
            const ApfStageResult* own = nullptr;
            const ApfStageResult* fallback = nullptr;
            for (const ApfStageResult& result : results) {
                if (result.stage != content.stringId || Lower(result.path) != state.path) continue;
                if (result.key == key && (!result.alias || result.aliasOf == Lower(content.roles[r].fromArchive))) own = &result;
                else if (result.alias && result.ok) fallback = &result;
            }
            if (own != nullptr && own->ok && composed.count(state.path) != 0) {
                state.state = own->alias ? "composed (" + std::to_string(own->size) + " bytes, the data of /" + own->aliasOf + ")"
                                         : "composed (" + std::to_string(own->size) + " bytes)";
                char fnv[24];
                std::snprintf(fnv, sizeof(fnv), "%016llX", static_cast<unsigned long long>(own->fnv));
                log.push_back(who + key + " /" + state.path + " composed from " + state.source + ", " + std::to_string(own->size) +
                              " bytes" + (own->alias ? ", an alias of /" + own->aliasOf : ", FNV-1a 64 " + std::string(fnv)) +
                              (own->operations ? ", " + std::to_string(own->operations) + " entry operation(s)" : std::string()));
                continue;
            }
            const std::string why = own != nullptr && !own->why.empty() ? own->why : "oga2.apf was not composed";
            const bool served = fallback != nullptr && composed.count(state.path) != 0;
            state.state = "not composed: " + why + (served ? "; served with the base's bytes (/" + fallback->aliasOf + ")" : "");
            report.push_back({ReportLine::Level::Error, content.mod,
                              content.shown + ": " + key + " /" + state.path + " is not served from the mod (" + why + ")" +
                                  (served ? "; the base's /" + fallback->aliasOf + " is served there" : "")});
            log.push_back(who + key + " not composed" + (served ? "; served with /" + fallback->aliasOf : ""));
        }
        if (!any && fighter.codeWritten) {
            // Nothing is served under the canonical names: the code rows get the base's code back.
            if (layout != nullptr && memory != nullptr) {
                for (const char* name : {"character.code", "character.code_copy"}) {
                    const tables::TableCopy* table = TableNamed(*layout, name);
                    if (table != nullptr && content.id < table->capacity) {
                        WriteText(*memory, table->copy + content.id * table->stride, kCodeBytes, content.baseCode);
                    }
                }
            }
            fighter.codeWritten = false;
            report.push_back({ReportLine::Level::Error, content.mod,
                              content.shown + ": no file of " + content.stringId + " is served under " + CanonicalCode(content.id) +
                                  " (oga2.apf was not composed); character.code keeps the base's " + content.baseCode});
            log.push_back(who + "not composed; character.code keeps " + content.baseCode);
        } else if (any) {
            log.push_back(who + std::to_string(fighter.aliases) + " file(s) of " + content.baseCode + " served under " +
                          CanonicalCode(content.id));
        }
    }
    return log;
}

std::vector<CharacterRow> Rows(const Plan& plan) {
    std::vector<CharacterRow> rows;
    for (const Fighter& fighter : plan.fighters) {
        const Content& content = fighter.content;
        CharacterRow row;
        row.stringId = content.stringId;
        row.id = content.id;
        row.mod = content.mod;
        row.code = CanonicalCode(content.id) + (content.code.empty() ? std::string() : " (written `" + content.code + "`)") +
                   (!fighter.confirmed || fighter.codeWritten ? std::string() : ", the base's `" + content.baseCode + "`: no file is served");
        row.base = content.base >= 0 ? "`" + content.baseStringId + "`"
                                     : "template `vanilla:luf`" + (fighter.templateRows.empty() ? std::string() : " (" + std::to_string(fighter.templateRows.size()) + " rows: " + [&] {
                                               std::string names;
                                               for (const std::string& name : fighter.templateRows) names += (names.empty() ? "" : ", ") + name;
                                               return names;
                                           }() + ")");
        for (size_t r = 0; r < kRoles; ++r) {
            const FileState& state = fighter.files[r];
            std::string& cell = MenuRole(static_cast<Role>(r)) ? row.menu : row.files;
            cell += (cell.empty() ? "" : "; ") + std::string(RoleName(static_cast<Role>(r))) + " `" + state.path + "` " +
                    (state.set ? "from " + state.source + ", " + state.state : state.state);
        }
        for (const std::string& later : content.later) row.menu += "; " + later + " (read in phase 7)";
        if (fighter.aliases) row.files += "; " + std::to_string(fighter.aliases) + " file(s) of `" + content.baseCode + "` under `" + CanonicalCode(content.id) + "`";
        if (!content.stageFlag.empty()) row.files += "; stage_flag `" + content.stageFlagWritten + "` (the pirate flag of stage 0x12, 9:6 / 9:7)";
        for (const auto& [name, value] : content.stats) row.stats += (row.stats.empty() ? "" : ", ") + name + " " + std::to_string(value);
        if (content.supportsSet) {
            for (const std::string& name : content.supportNames) row.supports += (row.supports.empty() ? "" : ", ") + name;
            if (row.supports.empty()) row.supports = "none";
        } else if (content.base < 0) {
            row.supports = "none";
        }
        row.unlock = content.unlockWritten;
        row.name = content.name;
        rows.push_back(std::move(row));
    }
    return rows;
}

std::optional<uint32_t> DefaultState(uint32_t id) {
    const Fighter* fighter = LivePlan().Find(id);
    return fighter != nullptr ? fighter->content.unlockDefault : std::nullopt;
}

StageCodeSwap::StageCodeSwap(const Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory) : memory_(memory) {
    const tables::TableCopy* table = TableNamed(layout, "character.code");
    if (table == nullptr) return;
    for (const Fighter& fighter : plan.fighters) {
        const Content& content = fighter.content;
        if (!fighter.codeWritten || content.id >= table->capacity || content.baseCode.empty()) continue;
        const uint32_t at = table->copy + content.id * table->stride;
        std::array<uint8_t, kCodeBytes> row{};
        if (!memory.Read(at, row.data(), row.size())) continue;
        if (std::string(reinterpret_cast<const char*>(row.data()), strnlen(reinterpret_cast<const char*>(row.data()), kCodeBytes)) !=
            CanonicalCode(content.id)) {
            continue;
        }
        if (!WriteText(memory, at, kCodeBytes, content.baseCode)) continue;
        saved_.emplace_back(at, row);
        swapped_.emplace_back(content.id, content.baseCode);
    }
}

StageCodeSwap::~StageCodeSwap() {
    for (auto it = saved_.rbegin(); it != saved_.rend(); ++it) memory_.Write(it->first, it->second.data(), it->second.size());
}

Plan& Live() { return LivePlan(); }

}  // namespace mods::characters
