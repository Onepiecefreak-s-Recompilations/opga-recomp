// The Mods page of the F10 top bar (runtime/include/mods_page.h; docs/mod-system-phase1.md step 4 and D7).
#include "mods_page.h"

#include "mods/boot.h"
#include "mods/bundled.h"
#include "mods/options.h"
#include "mods/script_host.h"
#include "runtime_config.h"
#include "settings_overlay.h"

#include <imgui.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_misc.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace mods_page {
namespace {

// What the page holds between frames: the lists and options as they are in Config.toml now (read at the first draw,
// then changed only by the page itself).
struct ModsPageState {
    bool loaded = false;
    bool changed = false;
    std::vector<std::string> enabled;           // [mods] enabled, the user's order, without repeats
    std::vector<std::string> disabled;          // [mods] disabled, as written (unknown ids and user ids included)
    std::map<std::string, bool> options;        // "<id>/<key>" of the options without `current`
    std::string status;                         // the last "Open folder" / "Open report" failure
    std::map<std::string, std::vector<char>> texts;  // "<id>/<key>": the text fields of the user mods' string options
    std::vector<std::string> editing;                // "<id>/<key>" of a text field being edited
};

ModsPageState& PageState() {
    static ModsPageState state;
    return state;
}

bool ModsPageContains(const std::vector<std::string>& list, const std::string& id) {
    return std::find(list.begin(), list.end(), id) != list.end();
}

std::string ModsPageOptionKey(const char* id, const char* key) {
    return std::string(id) + "/" + key;
}

// The TOML literal of a list of ids.
std::string ModsPageTomlList(const std::vector<std::string>& ids) {
    std::string text = "[";
    for (size_t i = 0; i < ids.size(); ++i) {
        text += (i == 0 ? "" : ", ") + RuntimeConfigFile::FormatString(ids[i]);
    }
    return text + "]";
}

void ModsPageLoad(ModsPageState& state) {
    state.loaded = true;
    for (const auto& id : RuntimeConfigFile::EnabledMods()) {
        if (!ModsPageContains(state.enabled, id)) state.enabled.push_back(id);
    }
    state.disabled = RuntimeConfigFile::DisabledMods();

    // The options' values: read here from the file, since only some have a field of RuntimeUserConfig.
    std::optional<toml::value> document;
    const std::filesystem::path path = RuntimeConfigFile::ResolveConfigPath();
    std::ifstream file(path, std::ios::binary);
    if (file) {
        try {
            document = toml::parse(file, RuntimeConfigFile::PathToUtf8(path));
        } catch (const std::exception& exception) {
            std::cerr << "[mods] Mods page: Config.toml does not parse; the options show their defaults: "
                      << exception.what() << std::endl;
        }
    }
    for (const mods::BundledMod* mod : mods::bundled::All()) {
        for (size_t i = 0; i < mod->optionCount; ++i) {
            const mods::BundledModOption& option = mod->options[i];
            if (option.current != nullptr) continue;
            bool value = option.defaultValue;
            if (document) {
                value = RuntimeConfigFile::FindModOption<bool>(*document, mod->id, option.key).value_or(value);
            }
            state.options[ModsPageOptionKey(mod->id, option.key)] = value;
        }
    }
}

void ModsPageWriteEnabled(ModsPageState& state) {
    const std::string value = ModsPageTomlList(state.enabled);
    RuntimeConfigFile::WriteSetting("mods", "enabled", value);
    std::cerr << "[mods] Mods page: [mods] enabled = " << value << std::endl;
    state.changed = true;
}

void ModsPageWriteDisabled(ModsPageState& state) {
    const std::string value = ModsPageTomlList(state.disabled);
    RuntimeConfigFile::WriteSetting("mods", "disabled", value);
    std::cerr << "[mods] Mods page: [mods] disabled = " << value << std::endl;
    state.changed = true;
}

// A file:// URL of an absolute path: forward slashes, every byte but the unreserved ones and / : percent-encoded.
std::string ModsPageFileUrl(const std::filesystem::path& path) {
    std::error_code ec;
    std::filesystem::path absolute = std::filesystem::absolute(path, ec);
    if (ec) absolute = path;
    std::string text = RuntimeConfigFile::PathToUtf8(absolute.lexically_normal());
    std::replace(text.begin(), text.end(), '\\', '/');
    std::string url = "file://";
    if (text.empty() || text.front() != '/') url += '/';
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        const bool plain = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') ||
                           byte == '-' || byte == '.' || byte == '_' || byte == '~' || byte == '/' || byte == ':';
        if (plain) {
            url += c;
        } else {
            char escaped[4];
            std::snprintf(escaped, sizeof(escaped), "%%%02X", byte);
            url += escaped;
        }
    }
    return url;
}

void ModsPageOpen(ModsPageState& state, const std::filesystem::path& path) {
    const std::string url = ModsPageFileUrl(path);
    if (SDL_OpenURL(url.c_str())) {
        state.status.clear();
        std::cerr << "[mods] Mods page: opened " << url << std::endl;
    } else {
        state.status = std::string("Could not open ") + url + ": " + SDL_GetError();
        std::cerr << "[mods] Mods page: " << state.status << std::endl;
    }
}

// The tooltip of the last item, also while it is disabled.
void ModsPageTooltip(const std::string& text) {
    if (!text.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip)) {
        ImGui::SetTooltip("%s", text.c_str());
    }
}

const ImVec4 kModsPageNotice(1.0f, 0.82f, 0.3f, 1.0f);
const ImVec4 kModsPageError(1.0f, 0.45f, 0.4f, 1.0f);
const ImVec4 kModsPageOn(0.5f, 0.9f, 0.5f, 1.0f);

void DrawBundledMods(ModsPageState& state) {
    const mods::BootResult& boot = mods::BootReport();
    ImGui::SeparatorText("Bundled");
    for (const mods::BundledMod* mod : mods::bundled::All()) {
        const std::string id = mod->id;
        ImGui::PushID(mod->id);
        bool on = !ModsPageContains(state.disabled, id);
        if (ImGui::Checkbox(mod->name, &on)) {
            if (on) {
                state.disabled.erase(std::remove(state.disabled.begin(), state.disabled.end(), id), state.disabled.end());
            } else {
                state.disabled.push_back(id);
            }
            ModsPageWriteDisabled(state);
        }
        settings_overlay::MarkTestItem("mods.bundled." + id);
        ImGui::SameLine();
        ImGui::TextDisabled("%s", mod->id);
        const auto booted = std::find_if(boot.bundled.begin(), boot.bundled.end(),
                                         [&](const mods::BundledModState& s) { return s.id == id; });
        if (booted != boot.bundled.end() && booted->on != on) {
            ImGui::SameLine();
            ImGui::TextColored(kModsPageNotice, on ? "(on after a restart)" : "(off after a restart)");
        }
        ImGui::Indent();
        for (size_t i = 0; i < mod->optionCount; ++i) {
            const mods::BundledModOption& option = mod->options[i];
            if (option.type != mods::BundledOptionType::Bool) continue;
            const std::string key = ModsPageOptionKey(mod->id, option.key);
            bool value = option.current != nullptr ? option.current() : state.options[key];
            if (ImGui::Checkbox(option.label, &value)) {
                if (option.apply != nullptr) {
                    option.apply(value);
                } else {
                    state.options[key] = value;
                    state.changed = true;
                }
                const std::string section = std::string("mods.") + mod->id;
                RuntimeConfigFile::WriteSetting(section, option.key, value ? "true" : "false");
                std::cerr << "[mods] Mods page: [" << section << "] " << option.key << " = " << (value ? "true" : "false")
                          << std::endl;
            }
            settings_overlay::MarkTestItem("mods.bundled." + id + "." + option.key);
            ModsPageTooltip(option.description != nullptr ? option.description : "");
        }
        ImGui::Unindent();
        ImGui::PopID();
    }
}

// A user mod's option into the live store and Config.toml [mods.<id>] (mods/options.h).
void ModsPageWriteOption(const std::string& id, const mods::options::Option& option, const mods::options::Value& value) {
    std::string why;
    if (mods::options::Live().Set(id, option.key, value, true, &why)) {
        std::cerr << "[mods] Mods page: [mods." << id << "] " << option.key << " = " << mods::options::FormatValue(value)
                  << std::endl;
    } else {
        std::cerr << "[mods] Mods page: [mods." << id << "] " << option.key << " not set: " << why << std::endl;
    }
}

// The options of a user mod that is on (phase 3 step 6): disabled while its checkbox is off. Bool and choice write at
// once; an int slider and a text field update the store while they are edited and write when the edit ends.
void DrawUserModOptions(ModsPageState& state, const std::string& id, bool on) {
    namespace opt = mods::options;
    const std::optional<opt::CurrentMod> current = opt::Live().Mod(id);
    if (!current || current->options.empty()) return;
    ImGui::BeginDisabled(!on);
    for (const opt::CurrentOption& entry : current->options) {
        const opt::Option& option = entry.option;
        const std::string item = "mods.user." + id + ".option." + option.key;
        ImGui::PushID(option.key.c_str());
        switch (option.type) {
        case opt::OptionType::Bool: {
            bool value = std::get<bool>(entry.value);
            if (ImGui::Checkbox(option.label.c_str(), &value)) ModsPageWriteOption(id, option, value);
            settings_overlay::MarkTestItem(item);
            ModsPageTooltip(option.description);
            break;
        }
        case opt::OptionType::Int: {
            int64_t value = std::get<int64_t>(entry.value);
            ImGui::SetNextItemWidth(260.0f);
            const bool changed = ImGui::SliderScalar(option.label.c_str(), ImGuiDataType_S64, &value, &option.min,
                                                     &option.max, "%lld", ImGuiSliderFlags_AlwaysClamp);
            settings_overlay::MarkTestItem(item);
            ModsPageTooltip(option.description);
            if (changed) {
                // On the step grid from min, inside the range.
                value = option.min + (value - option.min + option.step / 2) / option.step * option.step;
                value = std::clamp(value, option.min, option.max);
                opt::Live().Set(id, option.key, value, false);
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                if (const auto now = opt::Live().Get(id, option.key)) ModsPageWriteOption(id, option, *now);
            }
            break;
        }
        case opt::OptionType::Choice: {
            const int index = option.ChoiceIndex(std::get<std::string>(entry.value));
            ImGui::SetNextItemWidth(260.0f);
            const char* shown = index >= 0 ? option.choices[static_cast<size_t>(index)].label.c_str() : "";
            if (ImGui::BeginCombo(option.label.c_str(), shown)) {
                for (size_t i = 0; i < option.choices.size(); ++i) {
                    const opt::OptionChoice& choice = option.choices[i];
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::Selectable(choice.label.c_str(), static_cast<int>(i) == index) &&
                        static_cast<int>(i) != index) {
                        ModsPageWriteOption(id, option, choice.value);
                    }
                    settings_overlay::MarkTestItem(item + "." + choice.value);
                    if (static_cast<int>(i) == index) ImGui::SetItemDefaultFocus();
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            } else {
                settings_overlay::MarkTestItem(item);
                ModsPageTooltip(option.description);
            }
            break;
        }
        case opt::OptionType::String: {
            const std::string bufferKey = ModsPageOptionKey(id.c_str(), option.key.c_str());
            std::vector<char>& buffer = state.texts[bufferKey];
            const bool editing = ModsPageContains(state.editing, bufferKey);
            if (!editing) {
                // Up to max_length code points of up to 4 bytes each, and the terminator.
                const std::string& text = std::get<std::string>(entry.value);
                buffer.assign(option.maxLength * 4 + 1, '\0');
                std::copy(text.begin(), text.end(), buffer.begin());
            }
            ImGui::SetNextItemWidth(260.0f);
            ImGui::InputText(option.label.c_str(), buffer.data(), buffer.size());
            const bool active = ImGui::IsItemActive();
            settings_overlay::MarkTestItem(item);
            ModsPageTooltip(option.description);
            const std::string text(buffer.data());
            std::string why;
            const bool fits = opt::Check(option, opt::Value(text), &why);
            if (ImGui::IsItemEdited() && fits) opt::Live().Set(id, option.key, text, false);
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                if (const auto now = opt::Live().Get(id, option.key)) ModsPageWriteOption(id, option, *now);
            }
            if (active && !fits) {
                ImGui::SameLine();
                ImGui::TextColored(kModsPageError, "%s", why.c_str());
            }
            if (active && !editing) state.editing.push_back(bufferKey);
            if (!active && editing) {
                state.editing.erase(std::remove(state.editing.begin(), state.editing.end(), bufferKey),
                                    state.editing.end());
            }
            break;
        }
        }
        ImGui::PopID();
    }
    ImGui::EndDisabled();
}

std::string ModsPageAuthors(const mods::Manifest& manifest) {
    std::string text;
    for (const auto& author : manifest.authors) text += (text.empty() ? "" : ", ") + author;
    return text;
}

// The capabilities a manifest declares (design 5.3 and 16: shown to the user), "" for none.
std::string ModsPageCapabilities(const mods::Manifest& manifest) {
    const mods::ManifestCapabilities& c = manifest.capabilities;
    std::string text;
    const std::pair<bool, const char*> names[] = {{c.scripts, "scripts"},        {c.memoryRaw, "memory_raw"},
                                                  {c.save, "save"},              {c.inputHost, "input_host"},
                                                  {c.settingsWrite, "settings_write"}, {c.cardErrors, "card_errors"},
                                                  {c.status, "status"}, {c.item, "item"}};
    for (const auto& [declared, name] : names) {
        if (declared) text += (text.empty() ? "" : ", ") + std::string(name);
    }
    return text;
}

// The ids of the installation id map whose entries belong to mod `id` ("<id>:<name>"), one line each.
void DrawModIds(const std::string& id) {
    const mods::BootResult& boot = mods::BootReport();
    const std::string prefix = id + ":";
    for (const mods::IdMapRow& row : boot.idMap) {
        if (row.stringId.rfind(prefix, 0) != 0) continue;
        // Added entries stay hidden until their system's phase (docs/mod-system-phase4.md G10).
        const char* state = row.state == "reserved"   ? "reserved, not loaded"
                            : row.state == "assigned" ? "assigned in this start, hidden"
                                                      : "hidden";
        ImGui::TextDisabled("%s %s: id 0x%02X (%s)", row.registry.c_str(), row.stringId.c_str(), row.id, state);
    }
}

// One row of a user mod; `mod` is null for an id of [mods] enabled that names no mod of the folder.
void DrawUserMod(ModsPageState& state, const std::string& id, const mods::PlannedMod* mod) {
    ImGui::PushID(id.c_str());
    const bool error = mod != nullptr && mod->state == mods::ModState::Error;
    bool on = ModsPageContains(state.enabled, id);
    // A mod in error cannot be turned on; one that is listed anyway can be turned off.
    ImGui::BeginDisabled(error && !on);
    if (ImGui::Checkbox("##enabled", &on)) {
        if (on) {
            state.enabled.push_back(id);
        } else {
            state.enabled.erase(std::remove(state.enabled.begin(), state.enabled.end(), id), state.enabled.end());
        }
        ModsPageWriteEnabled(state);
    }
    ImGui::EndDisabled();
    settings_overlay::MarkTestItem("mods.user." + id + ".enabled");
    if (error) ModsPageTooltip("Cannot be enabled: " + mod->reason);

    ImGui::SameLine();
    const mods::Manifest* manifest = mod != nullptr && mod->manifest ? &*mod->manifest : nullptr;
    ImGui::TextUnformatted(manifest != nullptr && !manifest->name.empty() ? manifest->name.c_str() : id.c_str());
    if (manifest != nullptr) ModsPageTooltip(manifest->description);
    if (manifest != nullptr) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", manifest->versionText.c_str());
        const std::string authors = ModsPageAuthors(*manifest);
        if (!authors.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("by %s", authors.c_str());
        }
    }
    ImGui::SameLine();
    if (mod == nullptr) {
        ImGui::TextColored(kModsPageError, "missing");
    } else {
        const ImVec4 color = mod->state == mods::ModState::On      ? kModsPageOn
                             : mod->state == mods::ModState::Error ? kModsPageError
                                                                   : ImGui::GetStyle().Colors[ImGuiCol_TextDisabled];
        ImGui::TextColored(color, "%s", mods::ModStateName(mod->state));
    }
    if (mod != nullptr && on != mod->enabled) {
        ImGui::SameLine();
        ImGui::TextColored(kModsPageNotice, on ? "(enabled at the next start)" : "(off after a restart)");
    }

    if (on) {
        const auto at = std::find(state.enabled.begin(), state.enabled.end(), id);
        const size_t index = static_cast<size_t>(at - state.enabled.begin());
        ImGui::SameLine();
        ImGui::BeginDisabled(index == 0);
        if (ImGui::SmallButton("Up")) {
            std::swap(state.enabled[index], state.enabled[index - 1]);
            ModsPageWriteEnabled(state);
        }
        ImGui::EndDisabled();
        settings_overlay::MarkTestItem("mods.user." + id + ".up");
        ImGui::SameLine();
        ImGui::BeginDisabled(index + 1 >= state.enabled.size());
        if (ImGui::SmallButton("Down")) {
            std::swap(state.enabled[index], state.enabled[index + 1]);
            ModsPageWriteEnabled(state);
        }
        ImGui::EndDisabled();
        settings_overlay::MarkTestItem("mods.user." + id + ".down");
    }

    ImGui::Indent();
    ImGui::TextDisabled("%s", id.c_str());
    if (mod == nullptr) {
        ImGui::SameLine();
        ImGui::TextDisabled("- listed in [mods] enabled, but not in the mods folder");
    } else if (!mod->reason.empty() && (mod->state == mods::ModState::Off || mod->state == mods::ModState::Error)) {
        // The reason on a line of its own: a parse error names the whole path of mod.toml.
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 640.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, mod->state == mods::ModState::Error
                                                 ? kModsPageError
                                                 : ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
        ImGui::TextWrapped("%s", mod->reason.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    }
    if (manifest != nullptr) {
        const std::string capabilities = ModsPageCapabilities(*manifest);
        if (!capabilities.empty()) ImGui::TextDisabled("capabilities: %s", capabilities.c_str());
    }
    // Phase 4 step 3 (mods/registry.h): the mod's registry entries with their extended ids, or the ids the id map
    // keeps for it while it is not loaded.
    DrawModIds(id);
    // Phase 3 step 4 (F5): a mod whose scripts stopped stays on; its row says why.
    if (mod != nullptr && mod->state == mods::ModState::On) {
        const mods::scripts::Vm* vm = mods::scripts::Live().Find(id);
        if (vm != nullptr && vm->Stopped()) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 640.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, kModsPageError);
            ImGui::TextWrapped("scripts stopped: %s", vm->StopReason().c_str());
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
        }
    }
    // The options of a mod that is on (the store holds those); a mod turned on here shows them after a restart.
    if (mod != nullptr && mod->state == mods::ModState::On) DrawUserModOptions(state, id, on);
    ImGui::Unindent();
    ImGui::PopID();
}

void DrawUserMods(ModsPageState& state) {
    const mods::BootResult& boot = mods::BootReport();
    ImGui::SeparatorText("Installed");
    // The enabled mods first, in the order of [mods] enabled (the order Up and Down change), then the others by folder.
    const std::vector<std::string> enabled = state.enabled;  // a click below may change the list
    for (const auto& id : enabled) DrawUserMod(state, id, boot.plan.Find(id));
    size_t others = 0;
    for (const mods::PlannedMod& mod : boot.plan.mods) {
        if (ModsPageContains(enabled, mod.id)) continue;
        DrawUserMod(state, mod.id, &mod);
        ++others;
    }
    if (enabled.empty() && others == 0) ImGui::TextDisabled("No mods in the mods folder.");
}

void DrawModsFooter(ModsPageState& state) {
    const mods::BootResult& boot = mods::BootReport();
    ImGui::Separator();
    const std::filesystem::path root = boot.modsRoot.empty() ? RuntimeConfigFile::ModsRoot() : boot.modsRoot;
    ImGui::Text("Mods folder: %s", RuntimeConfigFile::PathToUtf8(root).c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("Open folder")) {
        std::error_code ec;
        std::filesystem::create_directories(root, ec);
        if (ec) {
            state.status = "Could not create " + RuntimeConfigFile::PathToUtf8(root) + ": " + ec.message();
            std::cerr << "[mods] Mods page: " << state.status << std::endl;
        } else {
            ModsPageOpen(state, root);
        }
    }
    settings_overlay::MarkTestItem("mods.open_folder");
    ImGui::Text("Set hash: %s", boot.setHash.empty() ? "none (no user mod is on)" : boot.setHash.c_str());
    // Phase 4 step 3: the installation id map and the ids reserved for entries whose mod is not in the mods folder.
    if (!boot.idMapFile.empty()) {
        size_t reserved = 0;
        for (const mods::IdMapRow& row : boot.idMap) reserved += row.state == "reserved" ? 1 : 0;
        ImGui::Text("Extended ids: %zu in %s (%s), %zu reserved", boot.idMap.size(), boot.idMapFile.c_str(),
                    boot.idMapState.c_str(), reserved);
        for (const mods::IdMapRow& row : boot.idMap) {
            const std::string mod = row.stringId.substr(0, row.stringId.find(':'));
            if (row.state != "reserved" || boot.plan.Find(mod) != nullptr) continue;
            ImGui::TextDisabled("  %s %s: id 0x%02X, reserved (the mod is not in the mods folder)", row.registry.c_str(),
                                row.stringId.c_str(), row.id);
        }
    }
    if (boot.reportPath.empty()) {
        ImGui::TextDisabled("Report: not written");
    } else {
        ImGui::Text("Report: %s", RuntimeConfigFile::PathToUtf8(boot.reportPath).c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Open report")) ModsPageOpen(state, boot.reportPath);
        settings_overlay::MarkTestItem("mods.open_report");
    }
    if (!state.status.empty()) ImGui::TextColored(kModsPageError, "%s", state.status.c_str());
}

}  // namespace

void Draw() {
    ModsPageState& state = PageState();
    if (!state.loaded) ModsPageLoad(state);
    if (state.changed) {
        ImGui::TextColored(kModsPageNotice, "Restart to apply changes");
    } else {
        ImGui::TextDisabled("Changes apply at the next start (a user mod's options at once).");
    }
    DrawBundledMods(state);
    DrawUserMods(state);
    DrawModsFooter(state);
}

bool Changed() {
    return PageState().changed;
}

}  // namespace mods_page
