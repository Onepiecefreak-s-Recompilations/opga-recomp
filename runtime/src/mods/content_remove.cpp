// Hidden content (mods/content_remove.h): content/remove.toml, its ids and the union over the mods that are on.
#include "mods/content_remove.h"

#include "mods/menu_entries.h"

#include <toml.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>

namespace mods::content {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) {
    return line > 0 ? shown + ":" + std::to_string(line) : shown;
}

// The keys of design 7.3 whose content comes with the registries of a later phase.
constexpr const char* kLaterKeys[] = {"characters", "stages", "adventure_events"};

}  // namespace

RemoveRequest ParseRemove(const std::string& text, const std::string& shown, const std::string& mod,
                          std::vector<ReportLine>& report) {
    RemoveRequest request{mod, {}};
    std::istringstream stream{text};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
    if (parsed.is_err()) {
        for (const toml::error_info& error : parsed.unwrap_err()) {
            int line = 0;
            if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                line = static_cast<int>(error.locations().front().first.first_line_number());
            }
            std::string message = error.title();
            if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
            report.push_back({ReportLine::Level::Error, mod, At(shown, line) + ": not valid TOML: " + message +
                                                                 " (file skipped)"});
        }
        return request;
    }
    const TomlValue& root = parsed.unwrap();
    for (const auto& [key, value] : root.as_table()) {
        if (key == "menu_entries") continue;
        const bool later = std::find(std::begin(kLaterKeys), std::end(kLaterKeys), key) != std::end(kLaterKeys);
        report.push_back({ReportLine::Level::Warning, mod,
                          At(shown, ValueLine(value)) + ": " +
                              (later ? "'" + key + "': hiding these comes with their registries in a later phase (ignored)"
                                     : "unknown key '" + key + "' (ignored; phase 2 hides menu_entries)")});
    }
    if (!root.contains("menu_entries")) return request;
    const TomlValue& list = root.at("menu_entries");
    if (!list.is_array()) {
        report.push_back({ReportLine::Level::Error, mod, At(shown, ValueLine(list)) +
                                                             ": menu_entries must be a list of entry ids (file skipped)"});
        return request;
    }
    for (const TomlValue& item : list.as_array()) {
        if (!item.is_string()) {
            report.push_back({ReportLine::Level::Error, mod, At(shown, ValueLine(item)) +
                                                                 ": menu_entries holds entry ids as strings (value skipped)"});
            continue;
        }
        const std::string& id = item.as_string();
        if (menu_entries::ListOfEntry(id) == nullptr) {
            report.push_back({ReportLine::Level::Error, mod,
                              At(shown, ValueLine(item)) + ": '" + id + "' names no menu entry (skipped); the entries are " +
                                  menu_entries::KnownIds()});
            continue;
        }
        if (std::find(request.menuEntries.begin(), request.menuEntries.end(), id) != request.menuEntries.end()) continue;
        request.menuEntries.push_back(id);
    }
    return request;
}

RemoveRequest CollectRemove(const fs::path& modFolder, const std::string& mod, std::vector<ReportLine>& report) {
    const fs::path file = modFolder / kContentFolder / kRemoveFileName;
    const std::string shown = std::string(kContentFolder) + "/" + kRemoveFileName;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return {mod, {}};
    std::ifstream stream(file, std::ios::binary);
    std::ostringstream text;
    text << stream.rdbuf();
    if (!stream && !stream.eof()) {
        report.push_back({ReportLine::Level::Error, mod, shown + ": cannot be read"});
        return {mod, {}};
    }
    return ParseRemove(text.str(), shown, mod, report);
}

std::vector<HiddenEntry> MergeRemoves(const std::vector<RemoveRequest>& requests, std::vector<ReportLine>& report) {
    std::vector<HiddenEntry> hidden;
    for (const menu_entries::MenuList& list : menu_entries::Lists()) {
        std::vector<HiddenEntry> rows;
        for (uint32_t id = 0; id < list.Count(); ++id) {
            HiddenEntry row{list.point, list.Id(id), {}};
            for (const RemoveRequest& request : requests) {
                if (std::find(request.menuEntries.begin(), request.menuEntries.end(), row.id) == request.menuEntries.end()) {
                    continue;
                }
                row.mods.push_back(request.mod);
            }
            if (!row.mods.empty()) rows.push_back(std::move(row));
        }
        if (rows.size() == list.Count()) {
            std::string names;  // the mods that hide an entry of the list, in load order
            for (const RemoveRequest& request : requests) {
                for (const HiddenEntry& row : rows) {
                    if (std::find(row.mods.begin(), row.mods.end(), request.mod) == row.mods.end()) continue;
                    names += (names.empty() ? "" : ", ") + request.mod;
                    break;
                }
            }
            report.push_back({ReportLine::Level::Error, "",
                              std::string(list.point) + ": the mods that are on (" + names +
                                  ") hide every entry; the list needs one, so none of its entries is hidden"});
            continue;
        }
        for (HiddenEntry& row : rows) hidden.push_back(std::move(row));
    }
    return hidden;
}

}  // namespace mods::content
