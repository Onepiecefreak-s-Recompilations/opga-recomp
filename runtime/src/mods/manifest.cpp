// The mod manifest mod.toml (runtime/include/mods/manifest.h, docs/mod-system-design.md 5.3,
// docs/mod-system-phase1.md step 1), parsed with toml11.
#include "mods/manifest.h"

#include <fstream>
#include <iterator>
#include <sstream>

#include <toml.hpp>

namespace mods {
namespace {

using TomlValue = toml::ordered_value;

std::string ManifestPathText(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

int ManifestLine(const TomlValue& value) {
    const auto& location = value.location();
    if (!location.is_ok()) return 0;
    return static_cast<int>(location.first_line_number());
}

class ManifestParser {
public:
    ManifestParser(std::string file, ManifestResult& result) : file_(std::move(file)), result_(result) {}

    void Error(const std::string& key, const std::string& message, int line = 0) {
        result_.errors.push_back({file_, line, key, message});
    }
    void Warning(const std::string& key, const std::string& message, int line = 0) {
        result_.warnings.push_back({file_, line, key, message});
    }

    // A string value; an error when the type is wrong.
    bool String(const TomlValue& value, const std::string& key, std::string& out) {
        if (!value.is_string()) {
            Error(key, "must be a string", ManifestLine(value));
            return false;
        }
        out = value.as_string();
        return true;
    }

    bool Bool(const TomlValue& value, const std::string& key, bool& out) {
        if (!value.is_boolean()) {
            Error(key, "must be true or false", ManifestLine(value));
            return false;
        }
        out = value.as_boolean();
        return true;
    }

    bool StringArray(const TomlValue& value, const std::string& key, std::vector<std::string>& out) {
        if (!value.is_array()) {
            Error(key, "must be an array of strings", ManifestLine(value));
            return false;
        }
        out.clear();
        bool ok = true;
        for (const TomlValue& item : value.as_array()) {
            if (!item.is_string()) {
                Error(key, "must be an array of strings", ManifestLine(item));
                ok = false;
                continue;
            }
            out.push_back(item.as_string());
        }
        return ok;
    }

    // A section that must be a table; false (and an error) otherwise.
    bool Table(const TomlValue& value, const std::string& key) {
        if (value.is_table()) return true;
        Error(key, "must be a table ([" + key + "])", ManifestLine(value));
        return false;
    }

    void ParseMod(const TomlValue& section, Manifest& manifest) {
        bool haveId = false, haveName = false, haveVersion = false, haveApi = false;
        for (const auto& [key, value] : section.as_table()) {
            const std::string where = "mod." + key;
            if (key == "id") {
                haveId = true;
                String(value, where, manifest.id);
            } else if (key == "name") {
                haveName = true;
                String(value, where, manifest.name);
            } else if (key == "version") {
                haveVersion = true;
                if (String(value, where, manifest.versionText)) {
                    std::string error;
                    if (const auto version = ParseVersion(manifest.versionText, &error)) {
                        manifest.version = *version;
                    } else {
                        Error(where, error, ManifestLine(value));
                    }
                }
            } else if (key == "api") {
                haveApi = true;
                ParseApi(value, where, manifest);
            } else if (key == "authors") {
                StringArray(value, where, manifest.authors);
            } else if (key == "game") {
                String(value, where, manifest.game);
            } else if (key == "description") {
                String(value, where, manifest.description);
            } else {
                Warning(where, "unknown key (ignored)", ManifestLine(value));
            }
        }
        const int line = ManifestLine(section);
        if (!haveId) Error("mod.id", "missing (required)", line);
        if (!haveName) Error("mod.name", "missing (required)", line);
        if (!haveVersion) Error("mod.version", "missing (required)", line);
        if (!haveApi) Error("mod.api", "missing (required)", line);
    }

    void ParseApi(const TomlValue& value, const std::string& key, Manifest& manifest) {
        if (value.is_integer()) {
            if (value.as_integer() < 0) {
                Error(key, "must be a version such as \"1\"", ManifestLine(value));
                return;
            }
            manifest.apiMajor = static_cast<uint64_t>(value.as_integer());
            manifest.api = std::to_string(manifest.apiMajor);
            return;
        }
        if (!value.is_string()) {
            Error(key, "must be a version string such as \"1\"", ManifestLine(value));
            return;
        }
        manifest.api = value.as_string();
        std::string error;
        if (const auto version = ParseVersion(manifest.api, &error)) {
            manifest.apiMajor = version->major;
        } else {
            Error(key, error, ManifestLine(value));
        }
    }

    void ParseDependencies(const TomlValue& section, Manifest& manifest) {
        for (const auto& [id, value] : section.as_table()) {
            const std::string where = "dependencies." + id;
            std::string text;
            if (!String(value, where, text)) continue;
            std::string error;
            if (const auto requirement = ParseRequirement(text, &error)) {
                manifest.dependencies.push_back({id, *requirement});
            } else {
                Error(where, error, ManifestLine(value));
            }
        }
    }

    void ParseOrder(const TomlValue& section, Manifest& manifest) {
        for (const auto& [key, value] : section.as_table()) {
            const std::string where = "order." + key;
            if (key == "after") {
                StringArray(value, where, manifest.after);
            } else if (key == "before") {
                StringArray(value, where, manifest.before);
            } else {
                Warning(where, "unknown key (ignored)", ManifestLine(value));
            }
        }
    }

    void ParseConflicts(const TomlValue& section, Manifest& manifest) {
        for (const auto& [id, value] : section.as_table()) {
            std::string reason;
            if (String(value, "conflicts." + id, reason)) manifest.conflicts.push_back({id, reason});
        }
    }

    void ParseScripts(const TomlValue& section, Manifest& manifest) {
        for (const auto& [key, value] : section.as_table()) {
            const std::string where = "scripts." + key;
            if (key == "entry") {
                String(value, where, manifest.scriptEntry);
            } else {
                Warning(where, "unknown key (ignored)", ManifestLine(value));
            }
        }
    }

    void ParseCapabilities(const TomlValue& section, Manifest& manifest) {
        struct Capability {
            const char* key;
            bool ManifestCapabilities::*field;
        };
        static constexpr Capability kCapabilities[] = {
            {"scripts", &ManifestCapabilities::scripts},
            {"memory_raw", &ManifestCapabilities::memoryRaw},
            {"save", &ManifestCapabilities::save},
            {"input_host", &ManifestCapabilities::inputHost},
            {"settings_write", &ManifestCapabilities::settingsWrite},
            {"card_errors", &ManifestCapabilities::cardErrors},
            {"status", &ManifestCapabilities::status},  // phase 9 step 7
            {"item", &ManifestCapabilities::item},  // phase 9 step 12
        };
        for (const auto& [key, value] : section.as_table()) {
            const std::string where = "capabilities." + key;
            const Capability* known = nullptr;
            for (const Capability& capability : kCapabilities) {
                if (key == capability.key) known = &capability;
            }
            if (known == nullptr) {
                Warning(where, "unknown capability (ignored)", ManifestLine(value));
                continue;
            }
            Bool(value, where, manifest.capabilities.*(known->field));
        }
    }

    void Parse(std::string_view text) {
        std::istringstream stream{std::string(text)};
        auto parsed = toml::try_parse<toml::ordered_type_config>(stream, file_);
        if (parsed.is_err()) {
            for (const toml::error_info& error : parsed.unwrap_err()) {
                int line = 0;
                if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                    line = static_cast<int>(error.locations().front().first.first_line_number());
                }
                std::string message = error.title();
                if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
                Error("", "not valid TOML: " + message, line);
            }
            return;
        }
        const TomlValue& root = parsed.unwrap();
        Manifest manifest;
        bool haveMod = false;
        for (const auto& [name, section] : root.as_table()) {
            if (name == "mod") {
                haveMod = true;
                if (Table(section, name)) ParseMod(section, manifest);
            } else if (name == "dependencies") {
                if (Table(section, name)) ParseDependencies(section, manifest);
            } else if (name == "order") {
                if (Table(section, name)) ParseOrder(section, manifest);
            } else if (name == "conflicts") {
                if (Table(section, name)) ParseConflicts(section, manifest);
            } else if (name == "scripts") {
                if (Table(section, name)) ParseScripts(section, manifest);
            } else if (name == "capabilities") {
                if (Table(section, name)) ParseCapabilities(section, manifest);
            } else if (section.is_table()) {
                Warning(name, "unknown section [" + name + "] (ignored)", ManifestLine(section));
            } else {
                Warning(name, "unknown key (ignored)", ManifestLine(section));
            }
        }
        if (!haveMod) Error("mod", "missing the [mod] section (required)");
        if (result_.errors.empty()) result_.manifest = std::move(manifest);
    }

private:
    std::string file_;
    ManifestResult& result_;
};

}  // namespace

std::string ManifestDiagnostic::Text() const {
    std::string text = file;
    if (line > 0) text += ":" + std::to_string(line);
    text += ": ";
    if (!key.empty()) text += key + ": ";
    return text + message;
}

ManifestResult ParseManifest(std::string_view text, const std::string& file) {
    ManifestResult result;
    ManifestParser(file, result).Parse(text);
    return result;
}

ManifestResult LoadManifest(const std::filesystem::path& file) {
    const std::string name = ManifestPathText(file);
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        ManifestResult result;
        result.errors.push_back({name, 0, "", "cannot be read"});
        return result;
    }
    const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    return ParseManifest(text, name);
}

}  // namespace mods
