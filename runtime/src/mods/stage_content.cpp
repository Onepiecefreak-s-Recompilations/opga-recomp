// Reskinned stages (runtime/include/mods/stage_content.h; docs/mod-system-phase5.md step 2).
#include "mods/stage_content.h"

#include "mods/pack_edit.h"

#include <toml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

namespace mods::stages {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

// main.dol 0x8030E948 (stage.files; tables: vanilla), slots 0 and 3 of ids 0-0x21; slots 1, 2 and 4 are empty in
// every row, and ids 0x22-0x29 (db0-db7) have no files. Checked against main.dol by opga_stage_tests.
constexpr const char* kVanillaFiles[kHookedStages][2] = {
    {"stage/fsm_a_0.pac", "stage/fsm_a_9.pac"},       {"stage/fsm_b_0.pac", "stage/fsm_b_9.pac"},
    {"stage/brt_a_0.pac", "stage/brt_a_9.pac"},       {"stage/brt_b_0.pac", "stage/brt_b_9.pac"},
    {"stage/arp_a_0.pac", "stage/arp_a_9.pac"},       {"stage/arp_b_0.pac", "stage/arp_b_9.pac"},
    {"stage/lgt_a_0.pac", "stage/lgt_a_9.pac"},       {"stage/lgt_b_0.pac", "stage/lgt_b_9.pac"},
    {"stage/drm_a_0.pac", "stage/drm_a_9.pac"},       {"stage/drm_b_0.pac", "stage/drm_b_9.pac"},
    {"stage/arb_a_0.pac", "stage/arb_a_9.pac"},       {"stage/arb_b_0.pac", "stage/arb_b_9.pac"},
    {"stage/mrj_a_0.pac", "stage/mrj_a_9.pac"},       {"stage/mrj_b_0.pac", "stage/mrj_b_9.pac"},
    {"stage/sky_a_0.pac", "stage/sky_a_9.pac"},       {"stage/sky_b_0.pac", "stage/sky_b_9.pac"},
    {"stage/mxm_a_0.pac", "stage/mxm_a_9.pac"},       {"stage/mxm_b_0.pac", "stage/mxm_b_9.pac"},
    {"stage/sfx_a_0.pac", "stage/sfx_a_9.pac"},       {"stage/sfx_b_0.pac", "stage/sfx_b_9.pac"},
    {"stage/sp_sou_a_0.pac", "stage/sp_sou_a_9.pac"}, {"stage/sp_dnt_a_0.pac", "stage/sp_dnt_a_9.pac"},
    {"stage/sp_grk_a_0.pac", "stage/sp_grk_a_9.pac"}, {"stage/sp_det_a_0.pac", "stage/sp_det_a_9.pac"},
    {"stage/sp_det_b_0.pac", "stage/sp_det_b_9.pac"}, {"stage/sp_shp_a_0.pac", "stage/sp_shp_a_9.pac"},
    {"stage/sp_shp_b_0.pac", "stage/sp_shp_b_9.pac"}, {"stage/sp_twn_a_0.pac", "stage/sp_twn_a_9.pac"},
    {"stage/sp_twn_b_0.pac", "stage/sp_twn_b_9.pac"}, {"stage/sp_mry_a_0.pac", "stage/sp_mry_a_9.pac"},
    {"stage/sp_mry_b_0.pac", "stage/sp_mry_b_9.pac"}, {"stage/sp_mrf_a_0.pac", "stage/sp_mrf_a_9.pac"},
    {"stage/sp_mrf_b_0.pac", "stage/sp_mrf_b_9.pac"}, {"stage/sp_rac_c_0.pac", "stage/sp_rac_c_9.pac"},
};

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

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

// A TOML basic string.
std::string Quoted(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

// `written` relative to `folder`, staying inside `modFolder`; nullopt with `why` otherwise.
std::optional<fs::path> InsideMod(const fs::path& folder, const fs::path& modFolder, const std::string& written,
                                  std::string& why) {
    const fs::path relative = fs::path(std::u8string(written.begin(), written.end()));
    if (written.empty() || relative.is_absolute() || relative.has_root_name()) {
        why = "'" + written + "' is not a path relative to stage.toml's folder";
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

void WriteBigEndian(std::vector<uint8_t>& out, size_t at, uint32_t value) {
    out[at] = static_cast<uint8_t>(value >> 24);
    out[at + 1] = static_cast<uint8_t>(value >> 16);
    out[at + 2] = static_cast<uint8_t>(value >> 8);
    out[at + 3] = static_cast<uint8_t>(value);
}

uint32_t FloatBits(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

const tables::TableCopy* TableNamed(const tables::Layout& layout, std::string_view name) {
    for (uint32_t i = 0; i < layout.count; ++i) {
        if (name == layout.tables[i].name) return &layout.tables[i];
    }
    return nullptr;
}

// Where a file key's name lives: the table, the byte offset in the row, the bytes.
struct RowSlot {
    const char* table;
    uint32_t offset;
    uint32_t bytes;
};
RowSlot SlotOf(FileKey key) {
    switch (key) {
    case FileKey::Main: return {"stage.files", 0, kFilesSlotBytes};
    case FileKey::Sound: return {"stage.files", 3 * kFilesSlotBytes, kFilesSlotBytes};
    case FileKey::Preview: return {"stage.code", 0, kCodeBytes};
    }
    return {"stage.files", 0, kFilesSlotBytes};
}

// The text a key's row holds for `id` (a file name, or the code for the preview).
std::string RowText(uint32_t id, FileKey key) {
    return key == FileKey::Preview ? CanonicalCode(id) : CanonicalFile(id, key);
}

bool WriteText(tables::GuestMemory& memory, uint32_t address, uint32_t bytes, const std::string& text) {
    std::vector<uint8_t> row(bytes, 0);
    std::memcpy(row.data(), text.data(), std::min<size_t>(text.size(), bytes - 1));
    return memory.Write(address, row.data(), row.size());
}

Plan& LivePlan() {
    static Plan plan;
    return plan;
}

}  // namespace

const char* FileKeyName(FileKey key) {
    switch (key) {
    case FileKey::Main: return "main";
    case FileKey::Sound: return "sound";
    case FileKey::Preview: return "preview";
    }
    return "?";
}

std::optional<std::string> VanillaFile(uint32_t id, FileKey key, const registry::Registry& stages) {
    if (id >= kHookedStages) return std::nullopt;
    switch (key) {
    case FileKey::Main: return std::string(kVanillaFiles[id][0]);
    case FileKey::Sound: return std::string(kVanillaFiles[id][1]);
    case FileKey::Preview: {
        const registry::Entry* entry = stages.FindId(id);
        if (id >= kPreviewStages || entry == nullptr) return std::nullopt;
        return "buff/stage/" + entry->name + ".pac";
    }
    }
    return std::nullopt;
}

std::string CanonicalCode(uint32_t id) {
    char text[16];
    std::snprintf(text, sizeof(text), "x%02x", id);
    return text;
}

std::string CanonicalFile(uint32_t id, FileKey key) {
    switch (key) {
    case FileKey::Main: return "stage/" + CanonicalCode(id) + "_0.pac";
    case FileKey::Sound: return "stage/" + CanonicalCode(id) + "_9.pac";
    case FileKey::Preview: return "buff/stage/" + CanonicalCode(id) + ".pac";
    }
    return {};
}

Content ParseContent(std::string_view text, const registry::Entry& entry, const registry::Registry& stages,
                     const fs::path& modFolder, std::vector<ReportLine>& report) {
    Content content;
    content.stringId = entry.stringId;
    content.mod = entry.mod;
    content.id = entry.id;
    content.base = entry.base;
    if (entry.base >= 0) {
        if (const registry::Entry* base = stages.FindId(static_cast<uint32_t>(entry.base))) content.baseStringId = base->stringId;
    }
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
    if (!doc.contains("stage") || !doc.at("stage").is_table()) return content;
    const TomlValue& head = doc.at("stage");

    const auto textKey = [&](const char* key, std::string& out) {
        if (!head.contains(key)) return;
        const TomlValue& value = head.at(key);
        if (!value.is_string() || value.as_string().empty()) {
            error(ValueLine(value), std::string(key) + " must be a text id (\"@lang:<key>\") or a text (ignored)");
            return;
        }
        out = value.as_string();
        if (out.rfind("@lang:", 0) != 0) {
            warn(ValueLine(value), std::string(key) + " '" + out + "' is shown as written (a text id is \"@lang:<key>\")");
        }
    };
    textKey("name", content.name);
    textKey("help", content.help);

    // icon and name_picture (step 9): a PNG in the mod, next to stage.toml or below it.
    const auto pngKey = [&](const char* key, fs::path& out, std::string& written) {
        if (!head.contains(key)) return;
        const TomlValue& value = head.at(key);
        std::string why;
        if (!value.is_string()) {
            error(ValueLine(value), std::string(key) + " must be the path of a PNG next to stage.toml (ignored)");
        } else if (const auto file = InsideMod(content.folder, modFolder, value.as_string(), why); !file) {
            error(ValueLine(value), std::string(key) + ": " + why + " (ignored)");
        } else {
            std::ifstream png(*file, std::ios::binary);
            char signature[8] = {};
            png.read(signature, sizeof(signature));
            if (!png || std::memcmp(signature, "\x89PNG\r\n\x1a\n", 8) != 0) {
                error(ValueLine(value), std::string(key) + " '" + value.as_string() + "' is " +
                                            (fs::exists(*file) ? "not a PNG" : "missing") + " (ignored)");
            } else {
                out = *file;
                written = value.as_string();
            }
        }
    };
    pngKey("icon", content.icon, content.iconWritten);
    pngKey("name_picture", content.namePicture, content.namePictureWritten);

    if (head.contains("music")) {
        const TomlValue& value = head.at("music");
        content.musicLine = ValueLine(value);
        if (value.is_integer()) {
            content.music = Hex(static_cast<uint32_t>(value.as_integer()));
            content.musicWritten = *content.music;
        } else if (value.is_string() && !value.as_string().empty()) {
            content.music = Quoted(value.as_string());
            content.musicWritten = value.as_string();
        } else {
            error(content.musicLine, "music must be a stream id, \"vanilla:<bgm>\" or a music cue id (ignored)");
        }
    }

    if (head.contains("files")) {
        const TomlValue& files = head.at("files");
        if (!files.is_table()) {
            error(ValueLine(files), "files must be a table { main, sound, preview } (ignored)");
        } else {
            for (const auto& [name, value] : files.as_table()) {
                size_t index = kFileKeys;
                for (size_t k = 0; k < kFileKeys; ++k) {
                    if (name == FileKeyName(static_cast<FileKey>(k))) index = k;
                }
                const int line = ValueLine(value);
                if (index == kFileKeys) {
                    warn(line, "files." + name + " is not a stage file (main, sound, preview; ignored)");
                    continue;
                }
                const FileKey key = static_cast<FileKey>(index);
                const std::string what = "files." + name;
                FileSpec spec;
                spec.line = line;
                std::string why;
                if (value.is_string()) {
                    spec.written = value.as_string();
                    const auto file = InsideMod(content.folder, modFolder, spec.written, why);
                    if (!file) {
                        error(line, what + ": " + why + " (ignored; the base's file stays)");
                        continue;
                    }
                    if (!fs::is_regular_file(*file)) {
                        error(line, what + ": '" + spec.written + "' is missing (ignored; the base's file stays)");
                        continue;
                    }
                    if (!IsPack(*file)) {
                        error(line, what + ": '" + spec.written + "' is not a pack (no FSM_v1.2 header; ignored; the "
                                           "base's file stays)");
                        continue;
                    }
                    spec.kind = FileSpec::Kind::Whole;
                    spec.host = *file;
                } else if (value.is_table()) {
                    if (!value.contains("from") || !value.at("from").is_string()) {
                        error(line, what + " needs from = \"vanilla:<code>\" or the path of a pack (ignored; the base's "
                                           "file stays)");
                        continue;
                    }
                    for (const auto& [k, v] : value.as_table()) {
                        if (k != "from" && k != "edits") warn(ValueLine(v), what + "." + k + " is not read (ignored)");
                    }
                    spec.from = value.at("from").as_string();
                    spec.written = "from " + spec.from;
                    if (spec.from.rfind("vanilla:", 0) == 0) {
                        const registry::Entry* source = stages.Find(spec.from);
                        const std::optional<std::string> archive =
                            source && source->Vanilla() ? VanillaFile(source->id, key, stages) : std::nullopt;
                        if (!archive) {
                            error(line, what + ": " +
                                            (source && source->Vanilla() ? spec.from + " has no " + name + " pack" +
                                                                               (key == FileKey::Preview
                                                                                    ? std::string(" (only ids 0-0x13 have a preview)")
                                                                                    : std::string())
                                                                         : "'" + spec.from + "' is no vanilla stage") +
                                            " (ignored; the base's file stays)");
                            continue;
                        }
                        spec.fromArchive = *archive;
                    } else {
                        const auto file = InsideMod(content.folder, modFolder, spec.from, why);
                        if (!file || !fs::is_regular_file(*file) || !IsPack(*file)) {
                            error(line, what + ": from " +
                                            (!file ? why : "'" + spec.from + "' is " +
                                                               (fs::exists(*file) ? "not a pack" : "missing")) +
                                            " (ignored; the base's file stays)");
                            continue;
                        }
                        spec.fromHost = *file;
                    }
                    if (value.contains("edits")) {
                        const TomlValue& edits = value.at("edits");
                        if (!edits.is_string()) {
                            error(ValueLine(edits), what + ".edits must be the path of a pack.toml-format file (ignored; "
                                                           "the base's file stays)");
                            continue;
                        }
                        spec.edits = edits.as_string();
                        const auto file = InsideMod(content.folder, modFolder, spec.edits, why);
                        if (!file || !fs::is_regular_file(*file)) {
                            error(ValueLine(edits), what + ".edits: " + (!file ? why : "'" + spec.edits + "' is missing") +
                                                        " (ignored; the base's file stays)");
                            continue;
                        }
                        spec.editsHost = *file;
                        spec.written += " + " + spec.edits;
                        // The rows are parsed now, so --mods-check reports their problems (the composer parses again).
                        std::ifstream editsStream(*file, std::ios::binary);
                        std::ostringstream editsText;
                        editsText << editsStream.rdbuf();
                        std::vector<std::string> errors;
                        const std::string folderShown = content.shown.substr(0, content.shown.rfind('/') + 1);
                        const std::vector<PackEditRow> rows = ParsePackToml(editsText.str(), folderShown + spec.edits, errors);
                        for (const std::string& problem : errors) {
                            report.push_back({ReportLine::Level::Error, entry.mod, problem + " (row skipped)"});
                        }
                        if (rows.empty()) {
                            error(ValueLine(edits), what + ".edits: '" + spec.edits + "' has no entry edit (ignored; the "
                                                           "base's file stays)");
                            continue;
                        }
                    }
                    spec.kind = FileSpec::Kind::Derived;
                } else {
                    error(line, what + " must be a path or { from, edits } (ignored; the base's file stays)");
                    continue;
                }
                content.files[index] = std::move(spec);
            }
        }
    }

    if (head.contains("spawn_points")) {
        const TomlValue& table = head.at("spawn_points");
        const int line = ValueLine(table);
        const TomlValue* points = table.is_table() && table.contains("points") ? &table.at("points") : nullptr;
        std::vector<SpawnPoint> spawn;
        std::string problem;
        if (points == nullptr || !points->is_array()) {
            problem = "[stage.spawn_points] needs points = [ { pos = [x, y, z], yaw, groups }, ... ]";
        } else if (points->as_array().size() > kMaxSpawnPoints) {
            problem = std::to_string(points->as_array().size()) + " spawn points, more than the " +
                      std::to_string(kMaxSpawnPoints) + " of a stage.enemy_spawn_points row";
        } else {
            for (const TomlValue& point : points->as_array()) {
                SpawnPoint made;
                const auto number = [](const TomlValue& v, float& out) {
                    if (v.is_floating()) out = static_cast<float>(v.as_floating());
                    else if (v.is_integer()) out = static_cast<float>(v.as_integer());
                    else return false;
                    return std::isfinite(out);
                };
                if (!point.is_table() || !point.contains("pos") || !point.at("pos").is_array() ||
                    point.at("pos").as_array().size() != 3 || !number(point.at("pos").as_array()[0], made.pos[0]) ||
                    !number(point.at("pos").as_array()[1], made.pos[1]) || !number(point.at("pos").as_array()[2], made.pos[2])) {
                    problem = "spawn point " + std::to_string(spawn.size()) + ": pos must be three numbers";
                    break;
                }
                if (point.contains("yaw") && !number(point.at("yaw"), made.yaw)) {
                    problem = "spawn point " + std::to_string(spawn.size()) + ": yaw must be a number (radians)";
                    break;
                }
                if (point.contains("groups")) {
                    if (!point.at("groups").is_array()) {
                        problem = "spawn point " + std::to_string(spawn.size()) + ": groups must be a list of 0-5";
                        break;
                    }
                    for (const TomlValue& group : point.at("groups").as_array()) {
                        if (!group.is_integer() || group.as_integer() < 0 || group.as_integer() > 5) {
                            problem = "spawn point " + std::to_string(spawn.size()) +
                                      ": a group is a support group 0-5 (GetSupportGroup 80073758)";
                            break;
                        }
                        made.groups |= 1u << group.as_integer();
                    }
                    if (!problem.empty()) break;
                }
                if (made.groups == 0) {
                    warn(ValueLine(point), "spawn point " + std::to_string(spawn.size()) +
                                               " has no groups: the spawner never uses it (mask 0)");
                }
                spawn.push_back(made);
            }
        }
        if (!problem.empty()) {
            error(line, problem + " (spawn_points ignored; the base's row stays)");
        } else {
            content.spawnSet = true;
            content.spawn = std::move(spawn);
        }
    }
    return content;
}

std::string PatchText(const Content& content) {
    if (!content.music) return {};
    // Blank lines first, so the set line is the music's line of stage.toml (the patch parser's messages cite it).
    const std::string lead(content.musicLine > 4 ? static_cast<size_t>(content.musicLine - 4) : 0, '\n');
    return lead + "[[table]]\nschema = \"stage.music\"\nkey = " + Quoted(content.stringId) + "\nset = { track = " +
           *content.music + " }\n";
}

const Stage* Plan::Find(uint32_t id) const {
    for (const Stage& stage : stages) {
        if (stage.content.id == id) return &stage;
    }
    return nullptr;
}

Stage* Plan::FindMutable(uint32_t id) {
    for (Stage& stage : stages) {
        if (stage.content.id == id) return &stage;
    }
    return nullptr;
}

Plan BuildPlan(const registry::Set& set, const std::vector<std::pair<std::string, fs::path>>& modFolders,
               std::vector<ReportLine>& report) {
    Plan plan;
    const registry::Registry& stages = set.Of(registry::Kind::Stage);
    for (const registry::Entry& entry : stages.entries) {
        if (entry.Vanilla()) continue;
        const auto folder = std::find_if(modFolders.begin(), modFolders.end(),
                                         [&](const auto& item) { return item.first == entry.mod; });
        if (folder == modFolders.end()) continue;
        const fs::path file = folder->second / fs::path(std::u8string(entry.file.begin(), entry.file.end()));
        std::ifstream stream(file, std::ios::binary);
        std::ostringstream text;
        text << stream.rdbuf();
        Stage stage;
        stage.content = ParseContent(text.str(), entry, stages, folder->second, report);
        for (size_t k = 0; k < kFileKeys; ++k) {
            const FileKey key = static_cast<FileKey>(k);
            FileState& state = stage.files[k];
            const FileSpec& spec = stage.content.files[k];
            const std::optional<std::string> baseFile =
                entry.base >= 0 ? (key == FileKey::Preview ? std::optional<std::string>(stages.FindId(static_cast<uint32_t>(entry.base))->name)
                                                           : VanillaFile(static_cast<uint32_t>(entry.base), key, stages))
                                : std::nullopt;
            state.set = spec.kind != FileSpec::Kind::None;
            if (state.set) {
                state.path = RowText(entry.id, key);
                state.source = spec.kind == FileSpec::Kind::Whole ? "`" + spec.written + "`"
                                                                  : "`" + spec.from + "`" + (spec.edits.empty() ? "" : " + `" + spec.edits + "`");
                state.state = "planned";
            } else {
                state.path = baseFile.value_or("");
                state.state = "the base's";
            }
        }
        plan.stages.push_back(std::move(stage));
    }
    return plan;
}

std::vector<std::string> WriteRows(const Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                   std::vector<ReportLine>& report) {
    std::vector<std::string> log;
    for (const Stage& stage : plan.stages) {
        const Content& content = stage.content;
        const std::string who = "[mods] stage " + Hex(content.id) + " " + content.stringId + ": ";
        for (size_t k = 0; k < kFileKeys; ++k) {
            if (!stage.files[k].set) continue;
            const RowSlot slot = SlotOf(static_cast<FileKey>(k));
            const tables::TableCopy* table = TableNamed(layout, slot.table);
            if (table == nullptr || content.id >= table->capacity) {
                report.push_back({ReportLine::Level::Error, content.mod,
                                  content.shown + ": files." + FileKeyName(static_cast<FileKey>(k)) + ": " + slot.table +
                                      " has no row " + Hex(content.id) + " in this runtime (no relocated copy)"});
                continue;
            }
            const uint32_t at = table->copy + content.id * table->stride + slot.offset;
            if (!WriteText(memory, at, slot.bytes, stage.files[k].path)) {
                report.push_back({ReportLine::Level::Error, content.mod,
                                  content.shown + ": cannot write " + std::string(slot.table) + " row " + Hex(content.id)});
                continue;
            }
            log.push_back(who + slot.table + (static_cast<FileKey>(k) == FileKey::Preview
                                                  ? std::string()
                                                  : " slot " + std::to_string(slot.offset / kFilesSlotBytes)) +
                          " = " + stage.files[k].path);
        }
        if (content.spawnSet) {
            const tables::TableCopy* table = TableNamed(layout, "stage.enemy_spawn_points");
            if (table == nullptr || content.id >= table->capacity) {
                report.push_back({ReportLine::Level::Error, content.mod,
                                  content.shown + ": spawn_points: stage.enemy_spawn_points has no row " + Hex(content.id) +
                                      " in this runtime"});
                continue;
            }
            std::vector<uint8_t> row(kMaxSpawnPoints * kSpawnPointBytes, 0);
            for (size_t i = 0; i < content.spawn.size(); ++i) {
                const SpawnPoint& point = content.spawn[i];
                const size_t at = i * kSpawnPointBytes;
                WriteBigEndian(row, at + 0x0, FloatBits(point.pos[0]));
                WriteBigEndian(row, at + 0x4, FloatBits(point.pos[1]));
                WriteBigEndian(row, at + 0x8, FloatBits(point.pos[2]));
                WriteBigEndian(row, at + 0xC, FloatBits(point.yaw));
                WriteBigEndian(row, at + 0x10, point.groups);
            }
            if (!memory.Write(table->copy + content.id * table->stride, row.data(), row.size())) {
                report.push_back({ReportLine::Level::Error, content.mod,
                                  content.shown + ": cannot write stage.enemy_spawn_points row " + Hex(content.id)});
                continue;
            }
            log.push_back(who + "stage.enemy_spawn_points = " + std::to_string(content.spawn.size()) + " point(s)");
        }
    }
    return log;
}

std::vector<std::pair<std::string, std::vector<ApfStageFile>>> ArchiveFiles(const Plan& plan) {
    std::vector<std::pair<std::string, std::vector<ApfStageFile>>> out;
    for (const Stage& stage : plan.stages) {
        for (size_t k = 0; k < kFileKeys; ++k) {
            const FileSpec& spec = stage.content.files[k];
            if (spec.kind == FileSpec::Kind::None) continue;
            ApfStageFile file;
            const FileKey key = static_cast<FileKey>(k);
            file.path = CanonicalFile(stage.content.id, key);
            file.stage = stage.content.stringId;
            file.key = std::string("files.") + FileKeyName(key);
            file.shown = stage.content.shown + " " + file.key;
            if (spec.kind == FileSpec::Kind::Whole) {
                file.host = spec.host;
            } else {
                file.from = spec.fromArchive;
                file.fromHost = spec.fromHost;
                file.edits = spec.editsHost;
            }
            auto mod = std::find_if(out.begin(), out.end(), [&](const auto& item) { return item.first == stage.content.mod; });
            if (mod == out.end()) {
                out.push_back({stage.content.mod, {}});
                mod = out.end() - 1;
            }
            mod->second.push_back(std::move(file));
        }
    }
    return out;
}

std::vector<std::string> ConfirmFiles(Plan& plan, const std::set<std::string>& composed,
                                      const std::vector<ApfStageResult>& results, const tables::Layout* layout,
                                      tables::GuestMemory* memory, std::vector<ReportLine>& report) {
    std::vector<std::string> log;
    for (Stage& stage : plan.stages) {
        const Content& content = stage.content;
        for (size_t k = 0; k < kFileKeys; ++k) {
            FileState& state = stage.files[k];
            if (!state.set) continue;
            const FileKey key = static_cast<FileKey>(k);
            const std::string canonical = CanonicalFile(content.id, key);
            const auto result = std::find_if(results.begin(), results.end(),
                                             [&](const ApfStageResult& r) { return Lower(r.path) == canonical; });
            if (composed.count(canonical) != 0) {
                state.state = "composed (" + std::to_string(result != results.end() ? result->size : 0) + " bytes)";
                char fnv[24];
                std::snprintf(fnv, sizeof(fnv), "%016llX",
                              static_cast<unsigned long long>(result != results.end() ? result->fnv : 0));
                log.push_back("[mods] stage " + Hex(content.id) + " " + content.stringId + ": files." + FileKeyName(key) +
                              " /" + canonical + " composed from " + state.source + ", " +
                              std::to_string(result != results.end() ? result->size : 0) + " bytes, FNV-1a 64 " + fnv +
                              (result != results.end() && result->operations
                                   ? ", " + std::to_string(result->operations) + " entry operation(s)"
                                   : std::string()));
                continue;
            }
            // Not served: the row gets the base's name back (the vanilla table keeps it).
            const RowSlot slot = SlotOf(key);
            const std::string why = result != results.end() && !result->why.empty() ? result->why : "oga2.apf was not composed";
            std::string baseName = "-";
            if (layout != nullptr && memory != nullptr && content.base >= 0) {
                const tables::TableCopy* table = TableNamed(*layout, slot.table);
                if (table != nullptr && content.id < table->capacity) {
                    std::vector<uint8_t> bytes(slot.bytes, 0);
                    const uint32_t from = table->address + static_cast<uint32_t>(content.base) * table->stride + slot.offset;
                    if (memory->Read(from, bytes.data(), bytes.size()) &&
                        memory->Write(table->copy + content.id * table->stride + slot.offset, bytes.data(), bytes.size())) {
                        baseName.assign(reinterpret_cast<const char*>(bytes.data()),
                                        strnlen(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                    }
                }
            }
            state.path = baseName;
            state.state = "not composed: " + why + "; the row keeps the base's `" + baseName + "`";
            report.push_back({ReportLine::Level::Error, content.mod,
                              content.shown + ": files." + FileKeyName(key) + " /" + canonical + " is not served (" + why +
                                  "); " + slot.table + " row " + Hex(content.id) + " keeps the base's " + baseName});
            log.push_back("[mods] stage " + Hex(content.id) + " " + content.stringId + ": files." + FileKeyName(key) +
                          " not composed; " + slot.table + " keeps " + baseName);
        }
    }
    return log;
}

std::vector<StageRow> Rows(const Plan& plan, const std::function<std::string(const std::string&)>& providers) {
    std::vector<StageRow> rows;
    for (const Stage& stage : plan.stages) {
        const Content& content = stage.content;
        StageRow row;
        row.stringId = content.stringId;
        row.id = content.id;
        row.mod = content.mod;
        row.base = content.baseStringId;
        for (size_t k = 0; k < kFileKeys; ++k) {
            const FileState& state = stage.files[k];
            row.files[k] = state.set ? "`" + CanonicalFile(content.id, static_cast<FileKey>(k)) + "` from " + state.source + ", " + state.state
                                     : "the base's" + (state.path.empty() ? std::string() : " `" + state.path + "`");
        }
        row.music = content.musicWritten;
        std::string names;
        if (!content.name.empty()) names += "name `" + content.name + "`";
        if (!content.help.empty()) names += (names.empty() ? "" : ", ") + std::string("help `") + content.help + "`";
        if (!content.iconWritten.empty()) names += (names.empty() ? "" : ", ") + std::string("icon `") + content.iconWritten + "`";
        if (!content.namePictureWritten.empty()) {
            names += (names.empty() ? "" : ", ") + std::string("name picture `") + content.namePictureWritten + "`";
        }
        row.names = names;
        row.spawnSet = content.spawnSet;
        row.spawnPoints = static_cast<uint32_t>(content.spawn.size());
        if (providers) row.providers = providers(content.stringId);
        rows.push_back(std::move(row));
    }
    return rows;
}

SwitchRoute RouteFor(const registry::Set& set, uint32_t id, const std::function<bool(const std::string&)>& provided) {
    SwitchRoute route;
    const registry::Registry& stages = set.Of(registry::Kind::Stage);
    const registry::Entry* entry = stages.FindId(id);
    if (entry == nullptr) return route;
    route.stringId = entry->stringId;
    if (provided && provided(entry->stringId)) route.key = entry->stringId;
    if (!entry->Vanilla() && entry->base >= 0) {
        route.baseId = static_cast<int32_t>(entry->base);
        const registry::Entry* base = stages.FindId(static_cast<uint32_t>(entry->base));
        if (route.key.empty() && base != nullptr && provided && provided(base->stringId)) route.key = base->stringId;
    }
    return route;
}

Plan& Live() { return LivePlan(); }

}  // namespace mods::stages
