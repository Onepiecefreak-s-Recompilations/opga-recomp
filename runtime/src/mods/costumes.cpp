// The costume registry (runtime/include/mods/costumes.h; docs/mod-system-phase6.md step 3).
#include "mods/costumes.h"

#include "mods/save_store.h"

#include <toml.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <system_error>

namespace mods::costumes {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

constexpr const char* kRegistryFile = "registries/costume.toml";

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

std::optional<TomlValue> ParseToml(std::string_view text, const std::string& shown, std::vector<std::string>& errors) {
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
            errors.push_back(At(shown, line) + ": not valid TOML: " + message);
        }
        return std::nullopt;
    }
    return parsed.unwrap();
}

// `written` relative to `folder`, inside `modFolder`; nullopt with `why` otherwise.
std::optional<fs::path> InsideMod(const fs::path& folder, const fs::path& modFolder, const std::string& written,
                                  std::string& why) {
    const fs::path relative = fs::path(std::u8string(written.begin(), written.end()));
    if (written.empty() || relative.is_absolute() || relative.has_root_name()) {
        why = "'" + written + "' is not a path relative to the costume file's folder";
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

std::string CodeOf(const registry::Registry& characters, uint32_t id) {
    const registry::Entry* entry = characters.FindId(id);
    return entry != nullptr ? entry->name : std::string();
}

std::string VanillaId(const registry::Registry& characters, uint32_t id, uint32_t index) {
    return "vanilla:" + CodeOf(characters, id) + "/" + std::to_string(index);
}

std::optional<uint32_t> U32(const TomlValue& value) {
    if (!value.is_integer() || value.as_integer() < 0 || value.as_integer() > 0xFFFFFFFFll) return std::nullopt;
    return static_cast<uint32_t>(value.as_integer());
}

struct Anchor {
    enum class Where : uint8_t { First, Last, Before, After } where = Where::Last;
    std::string id;
};
std::optional<Anchor> ParseAnchor(const std::string& text) {
    if (text.empty() || text == "last") return Anchor{Anchor::Where::Last, {}};
    if (text == "first") return Anchor{Anchor::Where::First, {}};
    if (text.rfind("after:", 0) == 0 && text.size() > 6) return Anchor{Anchor::Where::After, text.substr(6)};
    if (text.rfind("before:", 0) == 0 && text.size() > 7) return Anchor{Anchor::Where::Before, text.substr(7)};
    return std::nullopt;
}

std::string Join(const std::vector<std::string>& parts, const char* with = ", ") {
    std::string out;
    for (const std::string& part : parts) out += (out.empty() ? "" : with) + part;
    return out;
}

}  // namespace

const char* ConditionName(Condition condition) {
    switch (condition) {
    case Condition::Owned: return "owned";
    case Condition::Locked: return "locked";
    case Condition::Later: return "later";
    }
    return "?";
}

std::string Model::Describe() const {
    std::vector<std::string> parts;
    if (defaultHide) parts.push_back("default_hide " + Hex(*defaultHide));
    if (hide) parts.push_back("hide " + Hex(*hide));
    if (show) parts.push_back("show " + Hex(*show));
    if (this->parts) parts.push_back(std::to_string(this->parts->size()) + " part name(s)");
    if (headOffsetY) {
        char text[32];
        std::snprintf(text, sizeof(text), "head_offset_y %g", static_cast<double>(*headOffsetY));
        parts.push_back(text);
    }
    return Join(parts);
}

// ---- the vanilla table ----

VanillaTable LoadVanilla(const std::vector<tables::EmbeddedFile>& files, const registry::Registry& characters) {
    VanillaTable table;
    bool found = false;
    for (const tables::EmbeddedFile& file : files) {
        std::vector<std::string> errors;
        const std::optional<TomlValue> root =
            ParseToml(std::string_view(reinterpret_cast<const char*>(file.data), file.size), kRegistryFile, errors);
        if (!root) {
            if (std::string_view(file.name) == "costume.toml") {
                for (std::string& error : errors) table.problems.push_back(std::move(error));
            }
            continue;
        }
        const TomlValue& doc = *root;
        if (!doc.contains("registry") || !doc.at("registry").is_table() || !doc.at("registry").contains("kind") ||
            !doc.at("registry").at("kind").is_string() || doc.at("registry").at("kind").as_string() != "costume") {
            continue;
        }
        found = true;
        if (!doc.contains("counts") || !doc.at("counts").is_table()) {
            table.problems.push_back(std::string(kRegistryFile) + ": no [counts] table");
            continue;
        }
        std::set<uint32_t> seen;
        for (const auto& [code, value] : doc.at("counts").as_table()) {
            const registry::Entry* entry = characters.Find("vanilla:" + code);
            if (entry == nullptr || entry->id >= kVanillaFighters) {
                table.problems.push_back(At(kRegistryFile, ValueLine(value)) + ": '" + code + "' is no vanilla character");
                continue;
            }
            const std::optional<uint32_t> count = U32(value);
            if (!count || *count == 0 || *count > kSlots) {
                table.problems.push_back(At(kRegistryFile, ValueLine(value)) + ": the count of '" + code + "' is not 1-5");
                continue;
            }
            table.counts[entry->id] = static_cast<uint8_t>(*count);
            seen.insert(entry->id);
        }
        for (uint32_t id = 0; id < kVanillaFighters; ++id) {
            if (!seen.count(id)) table.problems.push_back(std::string(kRegistryFile) + ": no count for id " + Hex(id));
        }
    }
    if (!found) table.problems.push_back(std::string(kRegistryFile) + " is not embedded");
    return table;
}

std::optional<std::pair<uint32_t, uint32_t>> ParseVanillaCostume(std::string_view text, const registry::Registry& characters,
                                                                 const VanillaTable& vanilla) {
    if (text.rfind("vanilla:", 0) != 0) return std::nullopt;
    const size_t slash = text.find('/');
    if (slash == std::string_view::npos || slash + 1 >= text.size()) return std::nullopt;
    const registry::Entry* entry = characters.Find(std::string(text.substr(0, slash)));
    if (entry == nullptr || entry->id >= kVanillaFighters) return std::nullopt;
    uint32_t index = 0;
    for (const char c : text.substr(slash + 1)) {
        if (c < '0' || c > '9' || index > 100) return std::nullopt;
        index = index * 10 + static_cast<uint32_t>(c - '0');
    }
    if (text.size() - slash > 2 && text[slash + 1] == '0') return std::nullopt;  // "/01"
    if (index >= vanilla.counts[entry->id]) return std::nullopt;
    return std::make_pair(entry->id, index);
}

// ---- content ----

Declaration ParseDeclaration(std::string_view text, const std::string& shown, const std::string& mod,
                             const fs::path& folder, const fs::path& modFolder, const std::string& defaultName,
                             const std::string& defaultCharacter, std::vector<ReportLine>& report, bool* ok) {
    Declaration d;
    d.mod = mod;
    d.file = shown;
    d.name = defaultName;
    d.character = defaultCharacter;
    *ok = false;
    const auto error = [&](int line, const std::string& what) {
        report.push_back({ReportLine::Level::Error, mod, At(shown, line) + ": " + what});
    };
    const auto warning = [&](int line, const std::string& what) {
        report.push_back({ReportLine::Level::Warning, mod, At(shown, line) + ": " + what});
    };
    std::vector<std::string> errors;
    const std::optional<TomlValue> root = ParseToml(text, shown, errors);
    if (!root) {
        for (const std::string& e : errors) report.push_back({ReportLine::Level::Error, mod, e});
        return d;
    }
    const TomlValue& doc = *root;
    if (!doc.contains("costume") || !doc.at("costume").is_table()) {
        error(0, "no [costume] table");
        return d;
    }
    for (const auto& [key, value] : doc.as_table()) {
        if (key != "costume" && key != "files" && key != "model" && key != "unlock") {
            warning(ValueLine(value), "'" + key + "' is not a table of a costume file (ignored)");
        }
    }
    const TomlValue& head = doc.at("costume");
    d.line = ValueLine(head);
    const auto text_of = [&](const TomlValue& table, const char* key, std::string& out, int* line) -> bool {
        if (!table.contains(key)) return false;
        const TomlValue& value = table.at(key);
        if (!value.is_string()) {
            error(ValueLine(value), std::string(key) + " is not a string");
            return false;
        }
        out = value.as_string();
        if (line) *line = ValueLine(value);
        return true;
    };
    std::string edit;
    const bool isEdit = text_of(head, "edit", edit, nullptr);
    if (isEdit) {
        d.edit = edit;
        d.character.clear();
    }
    for (const auto& [key, value] : head.as_table()) {
        static const std::set<std::string> added = {"id", "character", "base", "save_fallback", "label", "order"};
        if (key == "edit" || key == "label") continue;
        if (!added.count(key)) {
            warning(ValueLine(value), "'" + key + "' is not a key of [costume] (ignored)");
        } else if (isEdit) {
            warning(ValueLine(value), "'" + key + "' is not a key of a vanilla costume's edit (ignored)");
        }
    }
    d.labelSet = text_of(head, "label", d.label, nullptr);
    if (!isEdit) {
        std::string id;
        if (text_of(head, "id", id, nullptr)) d.name = id;
        if (!registry::IsValidName(d.name)) {
            error(d.line, "'" + d.name + "' is not a costume id ([a-z0-9][a-z0-9_-]*, at most 48)");
            return d;
        }
        text_of(head, "character", d.character, &d.characterLine);
        text_of(head, "base", d.base, &d.baseLine);
        text_of(head, "save_fallback", d.saveFallback, &d.fallbackLine);
        text_of(head, "order", d.order, &d.orderLine);
        if (d.character.empty()) {
            error(d.line, "no character (the fighter the costume belongs to)");
            return d;
        }
        if (!ParseAnchor(d.order)) {
            error(d.orderLine, "order '" + d.order + "' is not first, last, after:<costume> or before:<costume>");
            return d;
        }
    }
    if (doc.contains("files")) {
        const TomlValue& files = doc.at("files");
        if (!files.is_table()) {
            error(ValueLine(files), "[files] is not a table");
        } else {
            for (const auto& [role, value] : files.as_table()) {
                const int line = ValueLine(value);
                if (std::find_if(std::begin(kRoles), std::end(kRoles), [&](const char* r) { return role == r; }) ==
                    std::end(kRoles)) {
                    warning(line, "'" + role + "' is not a file role of a costume (ignored)");
                    continue;
                }
                if (value.is_table()) {
                    // Step 4: a derived pack { from, edits } (pack roles, vs_picture, secret_model).
                    if (role != "pack_a" && role != "pack_b" && role != "pack_d" && role != "vs_picture" &&
                        role != "secret_model") {
                        error(line, "files." + role + " is not a path (only pack roles, vs_picture and secret_model are "
                                    "derived packs)");
                        continue;
                    }
                    FileRole derived{role, "", {}, {}, {}, {}, line};
                    bool good = true;
                    for (const auto& [key, part] : value.as_table()) {
                        if (key != "from" && key != "edits") {
                            warning(ValueLine(part), "'" + key + "' is not a key of files." + role + " (ignored)");
                            continue;
                        }
                        if (!part.is_string() || part.as_string().empty()) {
                            error(ValueLine(part), "files." + role + "." + key + " is not a string");
                            good = false;
                            continue;
                        }
                        const std::string text = part.as_string();
                        if (key == "from" && text.rfind("vanilla:", 0) == 0) {
                            derived.from = text;  // a vanilla costume, checked when the plan is built
                            continue;
                        }
                        std::string why;
                        const std::optional<fs::path> host = InsideMod(folder, modFolder, text, why);
                        std::error_code ec;
                        if (!host || !fs::is_regular_file(*host, ec)) {
                            error(ValueLine(part), "files." + role + "." + key + ": " + (host ? "'" + text + "' is missing" : why));
                            good = false;
                            continue;
                        }
                        (key == "from" ? derived.fromHost : derived.edits) = *host;
                    }
                    if (!good) continue;
                    const std::string fromText = !derived.from.empty()          ? derived.from
                                                 : !derived.fromHost.empty()   ? Utf8(derived.fromHost.filename())
                                                                               : std::string("the base");
                    derived.written = fromText + (derived.edits.empty() ? "" : " + " + Utf8(derived.edits.filename()));
                    d.files.push_back(std::move(derived));
                    continue;
                }
                if (!value.is_string()) {
                    error(line, "files." + role + " is not a path");
                    continue;
                }
                std::string why;
                const std::optional<fs::path> host = InsideMod(folder, modFolder, value.as_string(), why);
                std::error_code ec;
                if (!host) {
                    error(line, "files." + role + ": " + why);
                    continue;
                }
                if (!fs::is_regular_file(*host, ec)) {
                    error(line, "files." + role + ": '" + value.as_string() + "' is missing");
                    continue;
                }
                d.files.push_back({role, value.as_string(), *host, {}, {}, {}, line});
            }
        }
    }
    if (doc.contains("model")) {
        const TomlValue& model = doc.at("model");
        if (!model.is_table()) {
            error(ValueLine(model), "[model] is not a table");
        } else {
            for (const auto& [key, value] : model.as_table()) {
                const int line = ValueLine(value);
                if (key == "default_hide" || key == "hide" || key == "show") {
                    const std::optional<uint32_t> mask = U32(value);
                    if (!mask) {
                        error(line, "model." + key + " is not a 32-bit mask");
                        continue;
                    }
                    (key == "default_hide" ? d.model.defaultHide : key == "hide" ? d.model.hide : d.model.show) = *mask;
                } else if (key == "head_offset_y") {
                    if (value.is_floating()) d.model.headOffsetY = static_cast<float>(value.as_floating());
                    else if (value.is_integer()) d.model.headOffsetY = static_cast<float>(value.as_integer());
                    else error(line, "model.head_offset_y is not a number");
                } else if (key == "parts") {
                    if (!value.is_array() || value.as_array().size() > kMaxParts) {
                        error(line, "model.parts is not a list of at most 32 node names");
                        continue;
                    }
                    std::vector<std::string> names;
                    bool good = true;
                    for (const TomlValue& name : value.as_array()) good = good && name.is_string() && !name.as_string().empty();
                    if (!good) {
                        error(line, "model.parts holds a value that is no node name");
                        continue;
                    }
                    for (const TomlValue& name : value.as_array()) names.push_back(name.as_string());
                    d.model.parts = std::move(names);
                } else {
                    warning(line, "'" + key + "' is not a key of [model] (ignored)");
                }
            }
        }
    }
    if (doc.contains("unlock")) {
        const TomlValue& unlock = doc.at("unlock");
        if (isEdit) {
            warning(ValueLine(unlock), "[unlock] of a vanilla costume's edit is ignored (the record keeps its owned bits)");
        } else if (!unlock.is_table()) {
            error(ValueLine(unlock), "[unlock] is not a table");
        } else {
            for (const auto& [key, value] : unlock.as_table()) {
                const int line = ValueLine(value);
                if (key != "condition") {
                    warning(line, "'" + key + "' is not a key of [unlock] (ignored)");
                    continue;
                }
                if (!value.is_string()) {
                    error(line, "unlock.condition is not a string");
                    continue;
                }
                d.conditionText = value.as_string();
                if (d.conditionText == "owned") {
                    d.condition = Condition::Owned;
                } else if (d.conditionText == "locked") {
                    d.condition = Condition::Locked;
                } else {
                    d.condition = Condition::Later;
                    warning(line, "unlock.condition '" + d.conditionText +
                                      "' is read in phase 7 (Grand Adventure unlocks); the costume stays locked until then");
                }
            }
        }
    }
    *ok = true;
    return d;
}

std::vector<Declaration> CollectContent(const fs::path& modFolder, const std::string& mod, std::vector<ReportLine>& report) {
    std::vector<Declaration> out;
    std::error_code ec;
    const auto readFolder = [&](const fs::path& folder, const std::string& shownFolder, const std::string& defaultCharacter) {
        if (!fs::is_directory(folder, ec)) return;
        std::vector<fs::path> files;
        for (const fs::directory_entry& item : fs::directory_iterator(folder, ec)) {
            const std::string leaf = Utf8(item.path().filename());
            const bool packEdits = leaf.size() > 10 && leaf.compare(leaf.size() - 10, 10, ".pack.toml") == 0;
            if (item.is_regular_file(ec) && item.path().extension() == ".toml" && !packEdits) {  // step 4: edits of a derived role
                files.push_back(item.path());
            } else if (item.is_directory(ec)) {
                report.push_back({ReportLine::Level::Warning, mod,
                                  shownFolder + Utf8(item.path().filename()) + "/: costumes are files, not folders (ignored)"});
            } else if (item.path().extension() != ".toml") {
                // Pictures and packs may sit beside the costume files.
            }
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& file : files) {
            std::ifstream stream(file, std::ios::binary);
            std::ostringstream text;
            text << stream.rdbuf();
            const std::string shown = shownFolder + Utf8(file.filename());
            if (!stream && !stream.eof()) {
                report.push_back({ReportLine::Level::Error, mod, shown + ": cannot be read"});
                continue;
            }
            bool ok = false;
            Declaration d = ParseDeclaration(text.str(), shown, mod, folder, modFolder, Utf8(file.stem()), defaultCharacter,
                                             report, &ok);
            if (ok) out.push_back(std::move(d));
        }
    };
    readFolder(modFolder / registry::kContentFolder / kFolder, std::string(registry::kContentFolder) + "/" + kFolder + "/", "");
    const fs::path characters = modFolder / registry::kContentFolder / "characters";
    if (fs::is_directory(characters, ec)) {
        std::vector<fs::path> folders;
        for (const fs::directory_entry& item : fs::directory_iterator(characters, ec)) {
            if (item.is_directory(ec) && fs::is_directory(item.path() / kFolder, ec)) folders.push_back(item.path());
        }
        std::sort(folders.begin(), folders.end());
        for (const fs::path& folder : folders) {
            const std::string leaf = Utf8(folder.filename());
            readFolder(folder / kFolder, std::string(registry::kContentFolder) + "/characters/" + leaf + "/" + kFolder + "/",
                       mod + ":" + leaf);
        }
    }
    return out;
}

// ---- the plan ----

const Costume* Plan::Find(std::string_view stringId) const {
    for (const Costume& costume : costumes) {
        if (costume.stringId == stringId) return &costume;
    }
    return nullptr;
}

const Costume* Plan::FindIndex(uint32_t fighter, uint32_t index) const {
    for (const Costume& costume : costumes) {
        if (costume.fighter == fighter && costume.index == index) return &costume;
    }
    return nullptr;
}

const Fighter* Plan::FighterOf(uint32_t id) const {
    for (const Fighter& fighter : fighters) {
        if (fighter.id == id) return &fighter;
    }
    return nullptr;
}

const Fighter* Plan::FighterOf(std::string_view stringId) const {
    for (const Fighter& fighter : fighters) {
        if (fighter.stringId == stringId) return &fighter;
    }
    return nullptr;
}

std::vector<const Costume*> Plan::List(uint32_t fighter) const {
    std::vector<const Costume*> out;
    if (const Fighter* f = FighterOf(fighter)) {
        for (const size_t at : f->list) out.push_back(&costumes[at]);
    }
    return out;
}

std::optional<uint8_t> Plan::SlotCount(uint32_t fighter) const {
    const Fighter* f = FighterOf(fighter);
    if (f == nullptr || !f->extended || !f->own) return std::nullopt;
    return static_cast<uint8_t>(f->slots);
}

std::optional<uint8_t> Plan::DefaultOwnedByte(uint32_t fighter) const {
    const Fighter* f = FighterOf(fighter);
    if (f == nullptr || !f->extended || !f->own) return std::nullopt;
    uint8_t bits = 0;
    for (const size_t at : f->list) {
        const Costume& c = costumes[at];
        if (c.Slot() && c.condition == Condition::Owned) bits = static_cast<uint8_t>(bits | (1u << c.index));
    }
    return bits;
}

size_t Plan::Added() const {
    size_t count = 0;
    for (const Costume& costume : costumes) count += (!costume.vanilla && !costume.implicit) ? 1 : 0;
    return count;
}

Plan Build(const registry::Set& set, const VanillaTable& vanilla, const std::vector<Declaration>& declarations,
           std::vector<ReportLine>& report) {
    const registry::Registry& characters = set.Of(registry::Kind::Character);
    for (const std::string& problem : vanilla.problems) report.push_back({ReportLine::Level::Error, "", problem});

    // Each fighter's costumes in list order, before the indexes.
    std::vector<Fighter> fighters;
    std::vector<std::vector<Costume>> lists;
    for (const registry::Entry& entry : characters.entries) {
        Fighter f;
        f.id = entry.id;
        f.stringId = entry.stringId;
        f.extended = !entry.Vanilla();
        f.base = f.extended ? entry.base : -1;
        std::vector<Costume> list;
        if (!f.extended && entry.id < kVanillaFighters) {
            f.vanillaCount = vanilla.counts[entry.id];
            for (uint32_t i = 0; i < f.vanillaCount; ++i) {
                Costume c;
                c.stringId = VanillaId(characters, entry.id, i);
                c.mod = "vanilla";
                c.fighter = entry.id;
                c.fighterId = entry.stringId;
                c.index = i;
                c.vanilla = true;
                c.saveFallback = c.stringId;
                c.file = kRegistryFile;
                list.push_back(std::move(c));
            }
        } else if (f.base >= 0 && static_cast<uint64_t>(f.base) < kVanillaFighters) {
            f.vanillaCount = vanilla.counts[static_cast<size_t>(f.base)];
        }
        fighters.push_back(std::move(f));
        lists.push_back(std::move(list));
    }
    const auto fighterIndex = [&](const std::string& stringId) -> std::optional<size_t> {
        for (size_t i = 0; i < fighters.size(); ++i) {
            if (fighters[i].stringId == stringId) return i;
        }
        return std::nullopt;
    };
    std::set<std::string> taken;
    for (const std::vector<Costume>& list : lists) {
        for (const Costume& c : list) taken.insert(c.stringId);
    }

    // Adds, in load order.
    for (const Declaration& d : declarations) {
        if (!d.edit.empty()) continue;
        const std::string stringId = d.mod + ":" + d.name;
        const auto refuse = [&](int line, const std::string& why) {
            report.push_back({ReportLine::Level::Error, d.mod, At(d.file, line) + ": costume " + stringId + " refused: " + why});
        };
        if (taken.count(stringId)) {
            refuse(d.line, "the id is already a costume (an earlier file or mod gives it)");
            continue;
        }
        const std::string fighterName = d.character.find(':') == std::string::npos ? d.mod + ":" + d.character : d.character;
        const std::optional<size_t> fi = fighterIndex(fighterName);
        if (!fi) {
            refuse(d.characterLine ? d.characterLine : d.line, "character '" + fighterName + "' is no fighter of the character registry");
            continue;
        }
        Fighter& f = fighters[*fi];
        // The vanilla fighter whose costumes base and save_fallback may name: the fighter, or an extended one's base.
        const int64_t own = f.extended ? f.base : static_cast<int64_t>(f.id);
        Costume c;
        c.stringId = stringId;
        c.mod = d.mod;
        c.fighter = f.id;
        c.fighterId = f.stringId;
        c.label = d.labelSet ? d.label : std::string();
        c.condition = d.condition;
        c.conditionText = d.conditionText;
        c.order = d.order;
        c.files = d.files;
        c.model = d.model;
        c.file = d.file;
        c.line = d.line;
        std::optional<std::pair<uint32_t, uint32_t>> base;
        if (!d.base.empty()) {
            base = ParseVanillaCostume(d.base, characters, vanilla);
            if (!base) {
                refuse(d.baseLine, "base '" + d.base + "' is no vanilla costume (vanilla:<code>/<index> within its count)");
                continue;
            }
            c.base = d.base;
        } else if (own >= 0 && static_cast<uint64_t>(own) < kVanillaFighters) {
            c.base = VanillaId(characters, static_cast<uint32_t>(own), 0);
            base = std::make_pair(static_cast<uint32_t>(own), 0u);
        }
        // Step 4: a derived role's `from` names a vanilla costume (or, left out, the base, which a base-less fighter has not).
        for (auto role = c.files.begin(); role != c.files.end();) {
            const bool vanillaFrom = !role->from.empty();
            if (role->Derived() && ((vanillaFrom && !ParseVanillaCostume(role->from, characters, vanilla)) ||
                                    (!vanillaFrom && role->fromHost.empty() && c.base.empty()))) {
                report.push_back({ReportLine::Level::Error, d.mod,
                                  At(d.file, role->line) + ": files." + role->role + ": " +
                                      (vanillaFrom ? "from '" + role->from + "' is no vanilla costume"
                                                   : std::string("no `from` and the costume has no base")) + " (dropped)"});
                role = c.files.erase(role);
                continue;
            }
            ++role;
        }
        if (!d.saveFallback.empty()) {
            const std::optional<std::pair<uint32_t, uint32_t>> fallback = ParseVanillaCostume(d.saveFallback, characters, vanilla);
            if (!fallback || static_cast<int64_t>(fallback->first) != own) {
                refuse(d.fallbackLine, "save_fallback '" + d.saveFallback + "' is no vanilla costume of " +
                                           (own >= 0 ? "vanilla:" + CodeOf(characters, static_cast<uint32_t>(own))
                                                     : std::string("the fighter (it has no base)")));
                continue;
            }
            c.saveFallback = d.saveFallback;
        } else if (base && static_cast<int64_t>(base->first) == own) {
            c.saveFallback = c.base;
        } else if (own >= 0) {
            c.saveFallback = VanillaId(characters, static_cast<uint32_t>(own), 0);
        }
        // The anchor in the fighter's list as it stands (tier, then load order).
        std::vector<Costume>& list = lists[*fi];
        const Anchor anchor = *ParseAnchor(d.order);
        size_t at = list.size();
        if (anchor.where == Anchor::Where::First) {
            at = 0;
        } else if (anchor.where == Anchor::Where::Before || anchor.where == Anchor::Where::After) {
            const auto found = std::find_if(list.begin(), list.end(), [&](const Costume& o) { return o.stringId == anchor.id; });
            if (found == list.end()) {
                report.push_back({ReportLine::Level::Warning, d.mod,
                                  At(d.file, d.orderLine) + ": order names '" + anchor.id + "', which is not (yet) in " +
                                      f.stringId + "'s costume list; " + stringId + " is appended"});
            } else {
                at = static_cast<size_t>(found - list.begin()) + (anchor.where == Anchor::Where::After ? 1 : 0);
            }
        }
        list.insert(list.begin() + static_cast<std::ptrdiff_t>(at), std::move(c));
        taken.insert(stringId);
    }

    // Indexes (I5).
    for (size_t i = 0; i < fighters.size(); ++i) {
        Fighter& f = fighters[i];
        std::vector<Costume>& list = lists[i];
        if (f.extended) {
            f.own = !list.empty();
            if (!f.own && f.vanillaCount > 0) {
                for (uint32_t k = 0; k < f.vanillaCount; ++k) {
                    Costume c;
                    c.stringId = f.stringId + "/" + std::to_string(k);
                    c.mod = f.stringId.substr(0, f.stringId.find(':'));
                    c.fighter = f.id;
                    c.fighterId = f.stringId;
                    c.index = k;
                    c.implicit = true;
                    c.base = VanillaId(characters, static_cast<uint32_t>(f.base), k);
                    c.saveFallback = c.base;
                    c.file = kRegistryFile;
                    list.push_back(std::move(c));
                }
            } else if (!f.own) {
                report.push_back({ReportLine::Level::Warning, f.stringId.substr(0, f.stringId.find(':')),
                                  f.stringId + " has no base and no costume: it has no costume to be played in"});
            }
        }
        uint32_t next = kSlots;
        uint32_t slots = 0;
        std::vector<Costume> kept;
        for (Costume& c : list) {
            if (c.vanilla || c.implicit) {
                slots = std::max(slots, c.index + 1);
            } else if (f.extended && slots < kSlots) {
                c.index = slots++;
            } else {
                if (next > kMaxIndex) {
                    report.push_back({ReportLine::Level::Error, c.mod,
                                      At(c.file, c.line) + ": costume " + c.stringId + " refused: " + f.stringId +
                                          " has no index left (the model number index + 1 is a byte: 5-254 hold 250 added costumes)"});
                    continue;
                }
                c.index = next++;
            }
            kept.push_back(std::move(c));
        }
        list = std::move(kept);
        f.slots = slots;
    }

    Plan plan;
    for (size_t i = 0; i < fighters.size(); ++i) {
        for (Costume& c : lists[i]) {
            fighters[i].list.push_back(plan.costumes.size());
            plan.costumes.push_back(std::move(c));
        }
    }
    plan.fighters = std::move(fighters);

    // Edits of vanilla costumes, in load order: each part's later edit wins; two mods on one part conflict.
    std::map<std::string, std::string> modelBy, labelBy;
    std::map<std::pair<std::string, std::string>, std::string> fileBy;
    for (const Declaration& d : declarations) {
        if (d.edit.empty()) continue;
        const std::optional<std::pair<uint32_t, uint32_t>> target = ParseVanillaCostume(d.edit, characters, vanilla);
        Costume* c = nullptr;
        if (target) {
            for (Costume& o : plan.costumes) {
                if (o.vanilla && o.fighter == target->first && o.index == target->second) c = &o;
            }
        }
        if (c == nullptr) {
            report.push_back({ReportLine::Level::Error, d.mod,
                              At(d.file, d.line) + ": edit '" + d.edit + "' refused: it is no vanilla costume (vanilla:<code>/<index> " +
                                  "within its count; a mod's own costume is changed in its own file)"});
            continue;
        }
        const auto conflict = [&](const std::string& part, std::map<std::string, std::string>::mapped_type& by) {
            if (!by.empty() && by != d.mod) {
                const std::string line = c->stringId + " " + part + ": " + by + ", then " + d.mod + " (" + d.mod + " wins)";
                plan.conflicts.push_back(line);
                report.push_back({ReportLine::Level::Warning, d.mod, At(d.file, d.line) + ": conflict: " + line});
            }
            by = d.mod;
        };
        if (d.model.Set()) {
            conflict("model", modelBy[c->stringId]);
            c->model = d.model;
        }
        for (const FileRole& role : d.files) {
            conflict("files." + role.role, fileBy[{c->stringId, role.role}]);
            c->files.erase(std::remove_if(c->files.begin(), c->files.end(), [&](const FileRole& r) { return r.role == role.role; }),
                           c->files.end());
            c->files.push_back(role);
        }
        if (d.labelSet) {
            labelBy[c->stringId] = d.mod;
            c->label = d.label;
        }
        if (std::find(c->editedBy.begin(), c->editedBy.end(), d.mod) == c->editedBy.end()) c->editedBy.push_back(d.mod);
    }
    return plan;
}

// ---- owned, label, unlock ----

bool DefaultOwned(const Costume& costume, const Backend& backend) {
    if (costume.Slot()) {
        const std::optional<uint8_t> bits = backend.recordBits ? backend.recordBits(costume.fighter) : std::nullopt;
        return bits && ((*bits >> costume.index) & 1u) != 0;
    }
    if (backend.store != nullptr) {
        if (const std::optional<bool> stored = backend.store->CostumeOwned(costume.mod, costume.stringId)) return *stored;
    }
    return costume.condition == Condition::Owned;
}

std::string DefaultLabel(const Costume& costume) {
    if (!costume.label.empty()) return costume.label;
    if (costume.Slot()) return "vanilla:" + std::to_string(costume.index);
    return std::to_string(costume.ModelNumber()) + "P";
}

UnlockResult Unlock(const Costume& costume, const Backend& backend) {
    UnlockResult result;
    if (costume.Slot()) {
        result.where = "SetCostumeOwned(" + Hex(costume.fighter) + ", " + std::to_string(costume.index) + ", 1)";
        const std::optional<bool> was =
            backend.setRecordOwned ? backend.setRecordOwned(costume.fighter, costume.index) : std::nullopt;
        if (!was) {
            result.why = "the game's record is not there (no game running)";
            return result;
        }
        result.done = true;
        result.newly = !*was;
        return result;
    }
    result.where = "store of " + costume.mod;
    if (backend.store == nullptr) {
        result.why = "no mod save store";
        return result;
    }
    result.newly = !DefaultOwned(costume, backend);
    backend.store->SetCostumeOwned(costume.mod, costume.stringId, true);
    result.done = true;
    return result;
}

// ---- report and tables ----

std::vector<CostumeRow> Rows(const Plan& plan, const std::function<std::string(const std::string&)>& providers) {
    std::vector<CostumeRow> rows;
    for (const Fighter& f : plan.fighters) {
        for (const size_t at : f.list) {
            const Costume& c = plan.costumes[at];
            if (c.vanilla && c.editedBy.empty()) continue;
            CostumeRow row;
            row.fighter = c.fighterId;
            row.stringId = c.stringId;
            row.index = c.index;
            row.model = c.ModelNumber();
            row.base = c.base == c.stringId ? std::string() : c.base;
            row.fallback = c.saveFallback == c.stringId ? std::string() : c.saveFallback;
            std::vector<std::string> files;
            for (const FileRole& role : c.files) files.push_back(role.role + " `" + role.written + "`");
            row.files = Join(files);
            if (const std::string model = c.model.Describe(); !model.empty()) {
                row.files += (row.files.empty() ? "" : "; ") + std::string("model: ") + model;
            }
            row.label = c.label;
            row.unlock = c.vanilla || c.implicit ? std::string("the record") : c.conditionText;
            if (providers) row.providers = providers(c.stringId);
            row.mod = c.vanilla ? Join(c.editedBy) : c.mod;
            if (c.vanilla) row.note = "vanilla costume, edited by " + Join(c.editedBy);
            else if (c.implicit) row.note = "the base's slot " + std::to_string(c.index);
            else if (c.Slot()) row.note = "slot " + std::to_string(c.index);
            else row.note = "extended index";
            if (!c.order.empty()) row.note += ", order " + c.order;
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

std::vector<std::string> WriteRows(const Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                   std::vector<ReportLine>& report) {
    std::vector<std::string> lines;
    const tables::TableCopy* table = nullptr;
    for (uint32_t i = 0; i < layout.count; ++i) {
        if (std::string_view(layout.tables[i].name) == "character.attributes") table = &layout.tables[i];
    }
    for (const Fighter& f : plan.fighters) {
        const std::optional<uint8_t> count = plan.SlotCount(f.id);
        if (!count) continue;
        if (table == nullptr || f.id >= table->capacity) {
            report.push_back({ReportLine::Level::Error, f.stringId.substr(0, f.stringId.find(':')),
                              f.stringId + ": character.attributes has no row " + Hex(f.id) +
                                  " in this runtime (no relocated copy); its costume count stays the base's"});
            continue;
        }
        const uint32_t at = table->copy + f.id * table->stride;
        uint8_t was = 0;
        memory.Read(at, &was, 1);
        const uint8_t value = *count;
        if (!memory.Write(at, &value, 1)) {
            report.push_back({ReportLine::Level::Error, f.stringId.substr(0, f.stringId.find(':')),
                              f.stringId + ": cannot write character.attributes row " + Hex(f.id)});
            continue;
        }
        char text[192];
        std::snprintf(text, sizeof(text), "[mods] costumes %s (0x%02X): character.attributes count %u (was %u), %zu costume(s)",
                      f.stringId.c_str(), f.id, value, was, f.list.size());
        lines.push_back(text);
    }
    return lines;
}

// ---- step 4: the five-slot rows and the costume files in battle ----

namespace {

const tables::TableCopy* CopyOf(const tables::Layout& layout, std::string_view name) {
    for (uint32_t i = 0; i < layout.count; ++i) {
        if (std::string_view(layout.tables[i].name) == name) return &layout.tables[i];
    }
    return nullptr;
}

uint32_t Get32(const tables::GuestMemory& memory, uint32_t at) {
    uint8_t b[4] = {};
    memory.Read(at, b, 4);
    return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
}

void Put32(uint8_t* to, uint32_t value) {
    to[0] = static_cast<uint8_t>(value >> 24);
    to[1] = static_cast<uint8_t>(value >> 16);
    to[2] = static_cast<uint8_t>(value >> 8);
    to[3] = static_cast<uint8_t>(value);
}

uint32_t FloatBits(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, 4);
    return bits;
}

float BitsFloat(uint32_t bits) {
    float value = 0;
    std::memcpy(&value, &bits, 4);
    return value;
}

// Whether the runtime writes rows for `c` (WriteBattleRows): an extended fighter's own slot, a costume past the slots,
// an edited vanilla costume with [model].
bool NeedsRows(const Plan& plan, const Costume& c) {
    if (c.implicit) return false;
    if (c.vanilla) return !c.editedBy.empty() && c.model.Set();
    if (!c.Slot()) return true;
    const Fighter* f = plan.FighterOf(c.fighter);
    return f != nullptr && f->extended && f->own;
}

// The costume whose rows are `c`'s defaults: its base, else (a base-less fighter) its own slot or slot 0; a vanilla
// costume (an edit) is its own.
std::pair<uint32_t, uint32_t> SourceOf(const Plan& plan, const Costume& c) {
    if (!c.vanilla && !c.base.empty()) {
        if (const Costume* base = plan.Find(c.base); base != nullptr) return {base->fighter, base->index};
    }
    return {c.fighter, c.Slot() ? c.index : 0u};
}

std::string FloatText(float value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%g", static_cast<double>(value));
    return text;
}

}  // namespace

const BattleCostume* BattleRows::Find(uint32_t fighter, uint32_t index) const {
    for (const BattleCostume& c : costumes) {
        if (c.fighter == fighter && c.index == index) return &c;
    }
    return nullptr;
}

bool BattleRows::AnyExtendedIndex() const {
    return std::any_of(costumes.begin(), costumes.end(), [](const BattleCostume& c) { return c.extendedIndex; });
}

std::vector<std::string> WriteBattleRows(const Plan& plan, const tables::Layout& layout, tables::GuestMemory& memory,
                                         const std::function<uint32_t(uint32_t, const std::string&)>& allocate,
                                         BattleRows& out, std::vector<ReportLine>& report) {
    std::vector<std::string> lines;
    out = {};
    const tables::TableCopy* models = CopyOf(layout, "character.model_number");
    const tables::TableCopy* parts = CopyOf(layout, "character.part_visibility");
    const tables::TableCopy* heads = CopyOf(layout, "character.head_offset_y");
    for (const Costume& c : plan.costumes) {
        if (!NeedsRows(plan, c)) continue;
        const auto [sf, sk] = SourceOf(plan, c);
        const uint32_t top = std::max(sf, c.fighter);
        if (models == nullptr || parts == nullptr || heads == nullptr || top >= models->capacity || top >= parts->capacity ||
            top >= heads->capacity) {
            report.push_back({ReportLine::Level::Error, c.mod,
                              c.stringId + ": the character.model_number / part_visibility / head_offset_y copies have no "
                                           "row " + Hex(top) + " in this runtime; the costume has no rows of its own"});
            continue;
        }
        // The defaults: the source costume's model number, part record and head offset (the relocated copies, which
        // FillCopies filled from the vanilla rows and earlier edits may have changed).
        uint8_t sourceModel = 1;
        memory.Read(models->copy + sf * models->stride + sk, &sourceModel, 1);
        const uint32_t sourceVariant = sourceModel == 0 ? 0u : sourceModel - 1u;
        std::array<uint8_t, kRecordSize> record{};
        memory.Read(parts->copy + sf * parts->stride + (sourceVariant % kSlots) * kRecordSize, record.data(), kRecordSize);
        float head = BitsFloat(Get32(memory, heads->copy + sf * heads->stride + 4 * sk));
        // The [model] keys.
        std::vector<std::string> changed;
        if (c.model.defaultHide) Put32(&record[4], *c.model.defaultHide), changed.push_back("default_hide");
        if (c.model.hide) Put32(&record[8], *c.model.hide), changed.push_back("hide");
        if (c.model.show) Put32(&record[0xC], *c.model.show), changed.push_back("show");
        if (c.model.parts) {
            uint32_t size = 0;
            for (const std::string& name : *c.model.parts) size += static_cast<uint32_t>(name.size()) + 1;
            const uint32_t strings = allocate ? allocate(std::max(size, 4u), "costume part names " + c.stringId) : 0;
            if (strings == 0) {
                report.push_back({ReportLine::Level::Error, c.mod, c.stringId + ": no mod RAM for model.parts; the base's parts are kept"});
            } else {
                uint32_t at = strings;
                for (uint32_t i = 0; i < kMaxParts; ++i) {
                    uint32_t word = 0;
                    if (i < c.model.parts->size()) {
                        const std::string& name = (*c.model.parts)[i];
                        memory.Write(at, reinterpret_cast<const uint8_t*>(name.c_str()), name.size() + 1);
                        word = at;
                        at += static_cast<uint32_t>(name.size()) + 1;
                    }
                    Put32(&record[kRecordNames + 4 * i], word);
                }
                changed.push_back("parts (" + std::to_string(c.model.parts->size()) + ")");
            }
        }
        if (c.model.headOffsetY) head = *c.model.headOffsetY, changed.push_back("head_offset_y");

        BattleCostume b;
        b.stringId = c.stringId;
        b.mod = c.mod;
        b.fighter = c.fighter;
        b.index = c.index;
        b.modelNumber = c.ModelNumber();
        b.headOffsetY = head;
        b.logicVariant = sourceVariant;
        b.extendedIndex = !c.Slot();
        const Costume* from = plan.FindIndex(sf, sk);
        b.from = from != nullptr ? from->stringId : c.stringId;
        uint8_t headBytes[4];
        Put32(headBytes, FloatBits(head));
        bool written = true;
        if (b.extendedIndex) {
            b.record = allocate ? allocate(kRecordSize, "costume part record " + c.stringId) : 0;
            written = b.record != 0 && memory.Write(b.record, record.data(), kRecordSize);
        } else {
            const uint32_t variant = c.vanilla ? sourceVariant : c.index;  // an edit keeps the vanilla model number
            if (!c.vanilla) {
                const uint8_t n = static_cast<uint8_t>(c.ModelNumber());
                written = memory.Write(models->copy + c.fighter * models->stride + c.index, &n, 1);
            } else {
                b.modelNumber = sourceModel;
                b.logicVariant = sourceVariant;
            }
            b.record = parts->copy + c.fighter * parts->stride + (variant % kSlots) * kRecordSize;
            written = written && memory.Write(b.record, record.data(), kRecordSize) &&
                      memory.Write(heads->copy + c.fighter * heads->stride + 4 * c.index, headBytes, 4);
        }
        if (!written) {
            report.push_back({ReportLine::Level::Error, c.mod, c.stringId + ": cannot write its part record"});
            continue;
        }
        char text[320];
        std::snprintf(text, sizeof(text),
                      "[mods] costume rows %s: %s 0x%02X index %u, model number %u, part record 0x%08X (%s of %s%s%s), "
                      "head offset %s, logic variant %u",
                      c.stringId.c_str(), c.fighterId.c_str(), c.fighter, c.index, b.modelNumber, b.record,
                      b.extendedIndex ? "mod RAM" : "the relocated row", b.from.c_str(), changed.empty() ? "" : "; ",
                      Join(changed).c_str(), FloatText(head).c_str(), b.logicVariant);
        lines.push_back(text);
        out.costumes.push_back(std::move(b));
    }
    return lines;
}

std::optional<uint32_t> ModelVariant(const BattleRows& rows, uint32_t fighter, uint32_t costume) {
    if (costume < kSlots) return std::nullopt;
    const BattleCostume* c = rows.Find(fighter, costume);
    if (c == nullptr) return std::nullopt;
    return c->modelNumber - 1;
}

std::optional<float> HeadOffset(const BattleRows& rows, uint32_t fighter, uint32_t index) {
    if (index < kSlots) return std::nullopt;
    const BattleCostume* c = rows.Find(fighter, index);
    if (c == nullptr || !(c->headOffsetY >= 0.0f)) return std::nullopt;
    return c->headOffsetY;
}

uint32_t PartRecord(const BattleRows& rows, const tables::Layout& layout, const tables::GuestMemory& memory, uint32_t fighter,
                    uint32_t costume) {
    if (costume >= kSlots) {
        const BattleCostume* c = rows.Find(fighter, costume);
        return c != nullptr ? c->record : 0;
    }
    const tables::TableCopy* models = CopyOf(layout, "character.model_number");
    const tables::TableCopy* parts = CopyOf(layout, "character.part_visibility");
    if (models == nullptr || parts == nullptr || fighter >= models->capacity || fighter >= parts->capacity) return 0;
    uint8_t n = 1;
    memory.Read(models->copy + fighter * models->stride + costume, &n, 1);
    return parts->copy + fighter * parts->stride + ((n == 0 ? 0u : n - 1u) % kSlots) * kRecordSize;
}

uint32_t VariantOf(const Costume& costume, const tables::Layout& layout, const tables::GuestMemory& memory) {
    if (!costume.Slot()) return costume.index;
    const tables::TableCopy* models = CopyOf(layout, "character.model_number");
    if (models == nullptr || costume.fighter >= models->capacity) return costume.index;
    uint8_t n = 1;
    memory.Read(models->copy + costume.fighter * models->stride + costume.index, &n, 1);
    return n == 0 ? 0u : n - 1u;
}

std::string FighterCode(const registry::Set& set, uint32_t fighter) {
    if (fighter >= kVanillaFighters) {
        char text[8];
        std::snprintf(text, sizeof(text), "x%02x", fighter);  // mods/chara_content.h CanonicalCode (I2)
        return text;
    }
    return CodeOf(set.Of(registry::Kind::Character), fighter);
}

std::string RoleArchivePath(const std::string& role, const std::string& code, uint32_t n) {
    const std::string number = std::to_string(n);
    if (role == "pack_a") return "chara/" + code + "_" + number + "p_a.pac";
    if (role == "pack_b") return "chara/" + code + "_" + number + "p_b.pac";
    if (role == "pack_d") return "chara/" + code + "_" + number + "p_d.pac";
    if (role == "vs_picture") return "battle/vs/eng_" + code + "_" + number + "p.pac";
    if (role == "secret_model") return "esoteric/" + code + "_" + number + "p.pac";
    return {};
}

std::vector<std::pair<std::string, ArchiveFiles>> CostumeArchiveFiles(const Plan& plan, const registry::Set& set) {
    std::vector<std::pair<std::string, ArchiveFiles>> out;
    const auto of = [&out](const std::string& mod) -> ArchiveFiles& {
        for (auto& [id, files] : out) {
            if (id == mod) return files;
        }
        out.emplace_back(mod, ArchiveFiles{});
        return out.back().second;
    };
    const registry::Registry& characters = set.Of(registry::Kind::Character);
    for (const Costume& c : plan.costumes) {
        if (!NeedsRows(plan, c) && !(c.vanilla && !c.files.empty())) continue;
        const Fighter* f = plan.FighterOf(c.fighter);
        const registry::Entry* entry = characters.FindId(c.fighter);
        if (f == nullptr || entry == nullptr) continue;
        const std::string code = FighterCode(set, c.fighter);
        const uint32_t n = c.vanilla ? c.index + 1 : c.ModelNumber();  // vanilla model numbers are index + 1 (checked)
        const bool bFollows = entry->Flag("pack_b_per_costume") != 0;
        const auto [sf, sk] = c.vanilla ? std::make_pair(c.fighter, c.index) : SourceOf(plan, c);
        const std::string sourceCode = FighterCode(set, sf);
        const uint32_t sourceN = sk + 1;
        ArchiveFiles& mine = of(c.mod);
        // The roles the content gives: files of the costume's mod.
        for (const FileRole& role : c.files) {
            const std::string path = RoleArchivePath(role.role, code, n);
            if (path.empty()) continue;  // select_picture, label_picture, arena_portrait, costume_art: step 5 and phase 8
            if (role.role == "pack_b" && !bFollows) continue;  // pack b is n = 1 for this fighter
            ApfStageFile file;
            file.path = path;
            file.stage = c.stringId;
            file.key = "files." + role.role;
            file.shown = c.file + " files." + role.role;
            if (!role.Derived()) {
                file.host = role.host;
            } else {
                if (!role.fromHost.empty()) {
                    file.fromHost = role.fromHost;
                } else {
                    auto [ff, fk] = std::make_pair(sf, sk);
                    if (!role.from.empty()) {
                        if (const Costume* from = plan.Find(role.from); from != nullptr) ff = from->fighter, fk = from->index;
                    }
                    file.from = RoleArchivePath(role.role, FighterCode(set, ff), fk + 1);
                }
                file.edits = role.edits;
            }
            mine.files.push_back(std::move(file));
        }
        if (c.vanilla) continue;  // an edit keeps the vanilla files it does not give
        // The source costume's other files under n. An extended fighter's slot: in the fighter's mod, first.
        ArchiveFiles& rules = f->extended && c.Slot() ? of(f->stringId.substr(0, f->stringId.find(':'))) : mine;
        std::vector<ApfAliasRule> add;
        const std::string letters = bFollows ? "abd" : "ad";
        add.push_back({"chara/" + sourceCode + "((?:_w|s|_e)?)_" + std::to_string(sourceN) + "p_([" + letters + "])\\.pac",
                       "chara/" + code + "$1_" + std::to_string(n) + "p_$2.pac", c.stringId, "files"});
        add.push_back({"battle/vs/eng_" + sourceCode + "_" + std::to_string(sourceN) + "p\\.pac",
                       "battle/vs/eng_" + code + "_" + std::to_string(n) + "p.pac", c.stringId, "files"});
        if (!f->extended) {
            // A vanilla fighter's Secret Attack models: <name>_<n>p.pac for its names (luf, lufa, lufw; snjm, snjw).
            add.push_back({"esoteric/(" + sourceCode + "[a-z]?)_" + std::to_string(sourceN) + "p\\.pac",
                           "esoteric/$1_" + std::to_string(n) + "p.pac", c.stringId, "files"});
        }
        rules.aliases.insert(rules.aliases.end(), add.begin(), add.end());
    }
    return out;
}

BattleRows& LiveBattle() {
    static BattleRows rows;
    return rows;
}

Plan& Live() {
    static Plan plan;
    return plan;
}

}  // namespace mods::costumes
