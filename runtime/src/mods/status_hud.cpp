// The runtime HUD layer's pure part (runtime/include/mods/status_hud.h; mod system phase 9 step 14).
#include "mods/status_hud.h"

#include <toml.hpp>

#include <algorithm>
#include <cstring>
#include <optional>
#include <fstream>
#include <sstream>
#include <system_error>

namespace mods::status_hud {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;
using registry::Kind;

// The table and folder names of the two kinds (registry::Info's, kept here so the unit test needs no registry).
const char* TableName(Kind kind) { return kind == Kind::ItemEffect ? "item_effect" : "status"; }
const char* FolderName(Kind kind) { return kind == Kind::ItemEffect ? "item_effects" : "statuses"; }

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) { return line > 0 ? shown + ":" + std::to_string(line) : shown; }

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// The PNG a look.icon names, inside the mod's folder; an error text otherwise.
std::optional<fs::path> IconFile(const fs::path& modFolder, const std::string& written, std::string& why) {
    const fs::path relative = fs::path(std::u8string(written.begin(), written.end()));
    if (written.empty() || relative.is_absolute() || relative.has_root_name()) {
        why = "'" + written + "' is not a path relative to the mod's folder";
        return std::nullopt;
    }
    const fs::path full = (modFolder / relative).lexically_normal();
    const fs::path inside = full.lexically_relative(modFolder.lexically_normal());
    if (inside.empty() || *inside.begin() == "..") {
        why = "'" + written + "' leaves the mod's folder";
        return std::nullopt;
    }
    std::ifstream png(full, std::ios::binary);
    char signature[8] = {};
    png.read(signature, sizeof(signature));
    if (!png || std::memcmp(signature, "\x89PNG\r\n\x1a\n", 8) != 0) {
        std::error_code ec;
        why = "'" + written + "' is " + (fs::exists(full, ec) ? "not a PNG" : "missing");
        return std::nullopt;
    }
    return full;
}

void ReadTable(const TomlValue& table, const std::string& shown, const fs::path& modFolder, const std::string& mod, Kind kind,
               const std::string& stem, bool inArray, std::vector<IconDecl>& out, std::vector<ReportLine>& report) {
    if (!table.contains("look")) return;
    const TomlValue& look = table.at("look");
    if (!look.is_table() || !look.contains("icon")) return;   // step 13's keys; the content parser reports a wrong type
    std::string stringId;
    if (table.contains("edit") && table.at("edit").is_string()) {
        stringId = table.at("edit").as_string();
    } else if (table.contains("id") && table.at("id").is_string()) {
        stringId = mod + ":" + table.at("id").as_string();
    } else if (!inArray && !table.contains("edit") && !table.contains("id")) {
        stringId = mod + ":" + stem;
    } else {
        return;   // the content parser refuses the entry
    }
    const TomlValue& icon = look.at("icon");
    const std::string where = At(shown, ValueLine(icon));
    if (!icon.is_string()) {
        report.push_back({ReportLine::Level::Error, mod, where + ": look.icon of " + stringId +
                                                             " must be the path of a PNG in the mod (ignored)"});
        return;
    }
    std::string why;
    const std::optional<fs::path> file = IconFile(modFolder, icon.as_string(), why);
    if (!file) {
        report.push_back({ReportLine::Level::Error, mod, where + ": look.icon of " + stringId + ": " + why + " (ignored)"});
        return;
    }
    out.push_back({kind, stringId, mod, *file, icon.as_string(), where});
}

}  // namespace

std::vector<IconDecl> ParseIcons(std::string_view text, const std::string& shown, const fs::path& modFolder,
                                 const std::string& mod, Kind kind, const std::string& stem, std::vector<ReportLine>& report) {
    std::vector<IconDecl> out;
    std::istringstream stream{std::string(text)};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
    if (parsed.is_err()) return out;   // the content parser reports it
    const TomlValue& doc = parsed.unwrap();
    if (!doc.is_table() || !doc.contains(TableName(kind))) return out;
    const TomlValue& value = doc.at(TableName(kind));
    if (value.is_table()) {
        ReadTable(value, shown, modFolder, mod, kind, stem, false, out, report);
    } else if (value.is_array()) {
        for (const TomlValue& item : value.as_array()) {
            if (item.is_table()) ReadTable(item, shown, modFolder, mod, kind, stem, true, out, report);
        }
    }
    return out;
}

std::vector<IconDecl> CollectIcons(const fs::path& modFolder, const std::string& mod, std::vector<ReportLine>& report) {
    std::vector<IconDecl> out;
    for (const Kind kind : {Kind::Status, Kind::ItemEffect}) {
        const fs::path folder = modFolder / "content" / FolderName(kind);
        std::error_code ec;
        if (!fs::is_directory(folder, ec)) continue;
        std::vector<fs::path> files;
        for (const fs::directory_entry& item : fs::directory_iterator(folder, ec)) {
            if (item.path().extension() == ".toml" && !item.is_directory(ec)) files.push_back(item.path());
        }
        std::sort(files.begin(), files.end());
        for (const fs::path& file : files) {
            std::ifstream stream(file, std::ios::binary);
            std::ostringstream text;
            text << stream.rdbuf();
            const std::string shown = std::string("content/") + FolderName(kind) + "/" + Utf8(file.filename());
            for (IconDecl& d : ParseIcons(text.str(), shown, modFolder, mod, kind, Utf8(file.stem()), report)) {
                out.push_back(std::move(d));
            }
        }
    }
    return out;
}

IconPlan PlanIcons(const std::vector<IconDecl>& declarations, const std::function<bool(Kind, const std::string&)>& exists,
                   std::vector<ReportLine>& report) {
    IconPlan plan;
    for (const IconDecl& d : declarations) {
        if (!exists(d.kind, d.stringId)) {
            report.push_back({ReportLine::Level::Warning, d.mod, d.shown + ": look.icon of " + d.stringId + ": no " +
                                                                  TableName(d.kind) + " of that name is loaded (no icon)"});
            continue;
        }
        auto& map = d.kind == Kind::ItemEffect ? plan.effect : plan.status;
        const auto earlier = map.find(d.stringId);
        if (earlier != map.end()) {
            report.push_back({ReportLine::Level::Note, d.mod, d.shown + ": look.icon of " + d.stringId +
                                                              " replaces the icon an earlier mod gave"});
        }
        map[d.stringId] = d.file;
        report.push_back({ReportLine::Level::Note, d.mod, std::string(TableName(d.kind)) + " icon " + d.stringId + ": " +
                                                          d.written + " (look.icon, the runtime HUD layer, phase 9 step 14)"});
    }
    return plan;
}

std::vector<Placed> Layout(std::vector<Shown> shown) {
    std::erase_if(shown, [](const Shown& s) { return s.picture.empty() || s.player > 1; });
    std::stable_sort(shown.begin(), shown.end(), [](const Shown& a, const Shown& b) {
        if (a.player != b.player) return a.player < b.player;
        if (a.effect != b.effect) return !a.effect;          // statuses first
        if (!a.effect && a.order != b.order) return a.order < b.order;
        return a.id < b.id;
    });
    std::vector<Placed> out;
    uint32_t index[2] = {0, 0};
    for (Shown& s : shown) {
        const float step = kStepX * static_cast<float>(index[s.player]++);
        Placed p;
        p.x = s.player == 0 ? kFirstX + step : 1.0f - kFirstX - step;
        p.y = kRowY;
        p.size = kSize;
        p.icon = std::move(s);
        out.push_back(std::move(p));
    }
    return out;
}

}  // namespace mods::status_hud
