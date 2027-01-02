// Extended supports in battle (runtime/include/mods/support_content.h; docs/mod-system-phase9.md step 9).
//
// Game facts (Ghidra opga, read-only, 2027-01-01; vault entities/support-data, entities/status-effects):
// - CharaLoad::RequestSupportPac 8003FD00(handle, support id): sprintf("support/%s.pac" 0x802EDF70,
//   PrjRoot::GetSupportEntry(id)), so the pack name is the row's code (support.entry +0).
// - StageObjType::SetupSupportEntries 80125848(side): BattleParam::GetPlayerSupport, then the {id, type} pairs of
//   support.object_type (li 0x36 / mtctr 80125870) give the type (miss: 0xFFFF) it writes into the side's placeholder
//   record 0x203C / 0x203D (+0x08 type, +0x68 side); type 0x2000 (kjg) also fills a second record with 0x2001.
// - StageUnpac::UnpackPlayerCommonData 8012A51C (pack entries of type 0x28): StageObjType::Find(entry key 3, 0,
//   player); support/prl.pac's eleven entries all carry key 3 = 0x201D (read from the disc: models, motions, the .spd,
//   cam.cfd, the window picture and the sound bank entries).
#include "mods/support_content.h"

#include "mods/pack_edit.h"

#include <toml.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <system_error>

namespace mods::supports {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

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

std::optional<fs::path> InsideMod(const fs::path& folder, const fs::path& modFolder, const std::string& written,
                                  std::string& why) {
    const fs::path relative = fs::path(std::u8string(written.begin(), written.end()));
    if (written.empty() || relative.is_absolute() || relative.has_root_name()) {
        why = "'" + written + "' is not a path relative to support.toml's folder";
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

bool WriteCode(tables::GuestMemory& memory, uint32_t address, const std::string& code) {
    uint8_t row[kCodeBytes] = {};
    std::memcpy(row, code.data(), std::min<size_t>(code.size(), kCodeBytes - 1));
    return memory.Write(address, row, kCodeBytes);
}

// The record of support `id` in the relocated support.object_type (searched by word 0); 0 when none.
uint32_t TypeRecord(const tables::Layout& layout, const tables::GuestMemory& memory, uint32_t id) {
    const tables::TableCopy* table = TableNamed(layout, "support.object_type");
    if (table == nullptr) return 0;
    for (uint32_t row = 0; row < table->capacity; ++row) {
        const uint32_t record = table->copy + row * table->stride;
        if (ReadWord(memory, record) == id) return record;
    }
    return 0;
}

// The base type of each support, read from its record before WriteRows changes it (ConfirmFiles puts it back).
std::map<uint32_t, uint32_t>& BaseTypes() {
    static std::map<uint32_t, uint32_t> types;
    return types;
}

}  // namespace

uint32_t ObjectType(uint32_t id) { return id >= kFirstExtendedId && id <= 0xFF ? kFirstType + (id - kFirstExtendedId) : 0; }

std::string CanonicalCode(uint32_t id) {
    char text[16];
    std::snprintf(text, sizeof(text), "s%02x", id);
    return text;
}

std::string PackPath(const std::string& code) { return "support/" + code + ".pac"; }

const Support* Plan::Find(uint32_t id) const {
    for (const Support& support : supports) {
        if (support.id == id) return &support;
    }
    return nullptr;
}

Plan& Live() {
    static Plan plan;
    return plan;
}

Plan BuildPlan(const registry::Set& set, const std::vector<std::pair<std::string, fs::path>>& modFolders,
               std::vector<ReportLine>& report) {
    Plan plan;
    const registry::Registry& registry = set.Of(registry::Kind::Support);
    for (const registry::Entry& entry : registry.entries) {
        if (entry.Vanilla()) continue;
        const auto folder = std::find_if(modFolders.begin(), modFolders.end(), [&](const auto& item) { return item.first == entry.mod; });
        if (folder == modFolders.end()) continue;
        Support support;
        support.stringId = entry.stringId;
        support.mod = entry.mod;
        support.id = entry.id;
        support.base = entry.base;
        support.type = ObjectType(entry.id);
        support.shown = entry.file;
        support.path = PackPath(CanonicalCode(entry.id));
        const fs::path file = folder->second / fs::path(std::u8string(entry.file.begin(), entry.file.end()));
        support.folder = file.parent_path();
        const auto error = [&](int line, const std::string& message) {
            report.push_back({ReportLine::Level::Error, entry.mod, At(support.shown, line) + ": " + message});
        };
        const auto warn = [&](int line, const std::string& message) {
            report.push_back({ReportLine::Level::Warning, entry.mod, At(support.shown, line) + ": " + message});
        };
        if (entry.base < 0) {
            error(0, "a support needs base = \"vanilla:<code>\" (its rows, group and pack come from it); the support plays "
                     "nothing of its own");
            support.state = "not used: no base";
            plan.supports.push_back(std::move(support));
            continue;
        }
        const registry::Entry* base = registry.FindId(static_cast<uint32_t>(entry.base));
        support.baseStringId = base != nullptr ? base->stringId : "";
        support.baseCode = base != nullptr ? base->name : "";
        if (entry.base == kTwoBodies) {
            error(0, "vanilla:kjg has two bodies (kjg0 / kjg1, the second type is the constant 0x2001 at 80125C20) and cannot "
                     "be a base; the support plays as vanilla:kjg with the default rows");
            support.state = "not used: base vanilla:kjg";
            plan.supports.push_back(std::move(support));
            continue;
        }
        support.usable = true;
        support.files.fromArchive = PackPath(support.baseCode);
        std::ifstream stream(file, std::ios::binary);
        std::ostringstream text;
        text << stream.rdbuf();
        std::istringstream input{text.str()};
        auto parsed = toml::try_parse<toml::ordered_type_config>(input, support.shown);
        if (parsed.is_ok() && parsed.unwrap().contains("support") && parsed.unwrap().at("support").is_table()) {
            const TomlValue doc = parsed.unwrap();
            const TomlValue& head = doc.at("support");
            if (head.contains("code")) {
                if (!head.at("code").is_string()) error(ValueLine(head.at("code")), "code must be a string (ignored)");
                else support.code = head.at("code").as_string();
            }
            if (head.contains("files")) {
                const TomlValue& value = head.at("files");
                const int line = ValueLine(value);
                FileSpec spec;
                spec.line = line;
                spec.fromArchive = support.files.fromArchive;
                std::string why;
                const std::string stays = " (ignored; a copy of the base's pack)";
                bool ok = false;
                if (value.is_string()) {
                    spec.written = value.as_string();
                    const auto host = InsideMod(support.folder, folder->second, spec.written, why);
                    if (!host) error(line, "files: " + why + stays);
                    else if (!fs::is_regular_file(*host)) error(line, "files: '" + spec.written + "' is missing" + stays);
                    else if (!IsPack(*host)) error(line, "files: '" + spec.written + "' is not a pack (no FSM_v1.2 header)" + stays);
                    else {
                        spec.kind = FileSpec::Kind::Whole;
                        spec.host = *host;
                        ok = true;
                    }
                } else if (value.is_table() && value.contains("from") && value.at("from").is_string()) {
                    ok = true;
                    for (const auto& [k, v] : value.as_table()) {
                        if (k != "from" && k != "edits") warn(ValueLine(v), "files." + k + " is not read (ignored)");
                    }
                    spec.from = value.at("from").as_string();
                    if (spec.from.rfind("vanilla:", 0) == 0) {
                        const registry::Entry* source = registry.Find(spec.from);
                        if (source == nullptr || !source->Vanilla()) {
                            error(line, "files: '" + spec.from + "' is no vanilla support" + stays);
                            ok = false;
                        } else if (source->id == kTwoBodies) {
                            error(line, "files: vanilla:kjg has two bodies and cannot serve one support" + stays);
                            ok = false;
                        } else {
                            spec.fromArchive = PackPath(source->name);
                        }
                    } else {
                        const auto host = InsideMod(support.folder, folder->second, spec.from, why);
                        if (!host || !fs::is_regular_file(*host) || !IsPack(*host)) {
                            error(line, "files: from " + (!host ? why : "'" + spec.from + "' is " + (fs::exists(*host) ? "not a pack" : "missing")) + stays);
                            ok = false;
                        } else {
                            spec.fromArchive.clear();
                            spec.fromHost = *host;
                        }
                    }
                    if (ok && value.contains("edits")) {
                        const TomlValue& edits = value.at("edits");
                        const auto host = edits.is_string() ? InsideMod(support.folder, folder->second, edits.as_string(), why) : std::nullopt;
                        if (!edits.is_string()) {
                            error(ValueLine(edits), "files.edits must be the path of a pack.toml-format file" + stays);
                            ok = false;
                        } else if (!host || !fs::is_regular_file(*host)) {
                            error(ValueLine(edits), "files.edits: " + (!host ? why : "'" + edits.as_string() + "' is missing") + stays);
                            ok = false;
                        } else {
                            spec.edits = edits.as_string();
                            spec.editsHost = *host;
                        }
                    }
                    spec.kind = FileSpec::Kind::Derived;
                    spec.written = "from " + spec.from + (spec.edits.empty() ? "" : " + " + spec.edits);
                } else {
                    error(line, "files must be the path of a pack or { from = \"vanilla:<code>\", edits = \"<file>\" }" + stays);
                }
                if (ok) support.files = spec;
            }
            // Phase 9 step 16 (mods/support_pages.h): the name picture and the unlock default.
            if (head.contains("icon")) {
                const TomlValue& value = head.at("icon");
                std::string why;
                const auto host = value.is_string() ? InsideMod(support.folder, folder->second, value.as_string(), why) : std::nullopt;
                if (!value.is_string()) error(ValueLine(value), "icon must be the path of a PNG (ignored; the base's name is shown)");
                else if (!host) error(ValueLine(value), "icon: " + why + " (ignored; the base's name is shown)");
                else if (!fs::is_regular_file(*host)) error(ValueLine(value), "icon: '" + value.as_string() + "' is missing (ignored; the base's name is shown)");
                else {
                    support.icon = *host;
                    support.iconWritten = value.as_string();
                }
            }
            if (doc.contains("unlock")) {
                const TomlValue& unlock = doc.at("unlock");
                if (!unlock.is_table()) {
                    error(ValueLine(unlock), "[unlock] must be a table (ignored)");
                } else {
                    for (const auto& [name, value] : unlock.as_table()) {
                        if (name != "default") {
                            warn(ValueLine(value), "[unlock] " + name + " is not read (ignored)");
                            continue;
                        }
                        const std::string state = value.is_string() ? value.as_string() : std::string();
                        if (state == "open") support.unlockDefault = 0;
                        else if (state == "locked") support.unlockDefault = 2;
                        else if (state == "hidden") support.unlockDefault = 3;
                        if (support.unlockDefault) support.unlockWritten = state;
                        else error(ValueLine(value), "[unlock] default must be \"open\", \"locked\" or \"hidden\" (ignored)");
                    }
                }
            }
        }
        plan.supports.push_back(std::move(support));
    }
    return plan;
}

std::optional<uint32_t> DefaultState(uint32_t id) {
    const Support* support = Live().Find(id);
    return support != nullptr ? support->unlockDefault : std::nullopt;
}

std::vector<std::string> WriteRows(Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                   std::vector<ReportLine>& report) {
    std::vector<std::string> log;
    const tables::TableCopy* entries = TableNamed(layout, "support.entry");
    for (Support& support : plan.supports) {
        if (!support.usable) continue;
        const std::string who = "[mods] support " + Hex(support.id) + " " + support.stringId + ": ";
        const std::string code = CanonicalCode(support.id);
        const uint32_t record = TypeRecord(layout, memory, support.id);
        if (entries == nullptr || support.id >= entries->capacity || record == 0) {
            report.push_back({ReportLine::Level::Error, support.mod,
                              support.shown + ": support.entry / support.object_type have no row of " + Hex(support.id) +
                                  " in this runtime (no relocated copy); the support plays as its base"});
            continue;
        }
        BaseTypes()[support.id] = ReadWord(memory, record + 4);
        const bool ok = WriteCode(memory, entries->copy + support.id * entries->stride, code) &&
                        WriteWord(memory, record + 4, support.type);
        if (!ok) {
            report.push_back({ReportLine::Level::Error, support.mod, support.shown + ": its rows could not be written"});
            continue;
        }
        support.codeWritten = true;
        log.push_back(who + "code " + code + " in support.entry, type " + Hex(support.type) + " in support.object_type (base " +
                      support.baseStringId + " type " + Hex(BaseTypes()[support.id]) + "); pack " + support.path);
    }
    return log;
}

std::string FillActorFlags(const tables::Words& words, const tables::Flags* flags, const registry::Set& set,
                           tables::GuestMemory& memory, std::vector<ReportLine>& report) {
    std::string line;
    for (uint32_t t = 0; t < words.bitTableCount; ++t) {
        const tables::FlagTable& table = words.bitTables[t];
        if (table.key == nullptr || table.field == nullptr || std::string_view(table.key) != "object_type") continue;
        std::vector<uint8_t> bits(0x2000, 0);
        size_t vanilla = 0, extended = 0;
        const auto set_bit = [&](uint32_t id) {
            if (id <= 0xFFFF) bits[id >> 3] = static_cast<uint8_t>(bits[id >> 3] | (1u << (id & 7)));
        };
        for (uint32_t i = 0; flags != nullptr && i < flags->setCount; ++i) {
            const tables::FlagSet& flag = flags->sets[i];
            if (flag.key == nullptr || flag.field == nullptr || std::string_view(flag.key) != table.key ||
                std::string_view(flag.field) != table.field || flag.value != 1) {
                continue;
            }
            for (uint32_t n = 0; n < flag.count; ++n) set_bit(flag.ids[n]);
            vanilla += flag.count;
        }
        if (std::string_view(table.field) == "support_actor") {
            for (const registry::Entry& entry : set.Of(registry::Kind::Support).entries) {
                if (const uint32_t type = ObjectType(entry.id)) {
                    set_bit(type);
                    ++extended;
                }
            }
        }
        if (!memory.Write(table.address, bits.data(), bits.size())) {
            report.push_back({ReportLine::Level::Error, "", std::string("cannot write the bit table of object_type.") + table.field});
            continue;
        }
        char text[192];
        std::snprintf(text, sizeof(text), "%sobject_type.%s at 0x%08X: %zu vanilla type(s), %zu extended support type(s)",
                      line.empty() ? "" : "; ", table.field, table.address, vanilla, extended);
        line += text;
    }
    return line.empty() ? std::string() : "[mods] bit tables: " + line;
}

std::vector<std::pair<std::string, std::vector<ApfStageFile>>> ArchiveFiles(const Plan& plan) {
    std::vector<std::pair<std::string, std::vector<ApfStageFile>>> out;
    for (const Support& support : plan.supports) {
        if (!support.usable) continue;
        auto mod = std::find_if(out.begin(), out.end(), [&](const auto& item) { return item.first == support.mod; });
        if (mod == out.end()) {
            out.push_back({support.mod, {}});
            mod = out.end() - 1;
        }
        ApfStageFile file;
        file.path = support.path;
        file.stage = support.stringId;
        file.key = "files";
        file.shown = support.shown + " files";
        file.supportType = support.type;
        const FileSpec& spec = support.files;
        if (spec.kind == FileSpec::Kind::Whole) {
            file.host = spec.host;
        } else {
            file.from = spec.fromArchive;
            file.fromHost = spec.fromHost;
            file.edits = spec.editsHost;
        }
        mod->second.push_back(std::move(file));
    }
    return out;
}

std::vector<std::string> ConfirmFiles(Plan& plan, const std::vector<ApfStageResult>& results, const tables::Layout* layout,
                                      tables::GuestMemory* memory, std::vector<ReportLine>& report) {
    std::vector<std::string> log;
    for (Support& support : plan.supports) {
        if (!support.usable) continue;
        const ApfStageResult* done = nullptr;
        for (const ApfStageResult& result : results) {
            if (result.stage == support.stringId && result.path == support.path) done = &result;
        }
        const std::string who = "[mods] support " + Hex(support.id) + " " + support.stringId + ": ";
        if (done != nullptr && done->ok) {
            support.state = "composed (" + std::to_string(done->size) + " bytes, " + std::to_string(done->operations) +
                            " operation(s) with the retyped entries)";
            log.push_back(who + support.path + " " + support.state);
            continue;
        }
        support.state = std::string("not composed: ") + (done != nullptr ? done->why : "oga2.apf was not composed") +
                        "; the base's code and type";
        report.push_back({ReportLine::Level::Error, support.mod, support.shown + ": " + support.path + " " + support.state});
        if (layout != nullptr && memory != nullptr && support.codeWritten) {
            const tables::TableCopy* entries = TableNamed(*layout, "support.entry");
            const uint32_t record = TypeRecord(*layout, *memory, support.id);
            if (entries != nullptr && record != 0) {
                WriteCode(*memory, entries->copy + support.id * entries->stride, support.baseCode);
                WriteWord(*memory, record + 4, BaseTypes()[support.id]);
                support.codeWritten = false;
            }
        }
        log.push_back(who + support.state);
    }
    return log;
}

}  // namespace mods::supports
