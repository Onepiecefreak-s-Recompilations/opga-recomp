// mods::Boot (runtime/include/mods/boot.h): the start-up of the mod system, called by main.cpp before the system
// bridge starts and before TranslatedFunctionRegistry::Finalize (docs/mod-system-phase0.md steps 5, 7 and 8,
// docs/mod-system-phase1.md step 2): the integrated fixes take their sites as the Hook Hub's runtime tier, the hook
// point groups bind their sites, the user mods are discovered and resolved, the bundled mods that are on subscribe,
// the user mods that are on get their owners, the hub freezes (it attaches every site that has a layer) and then the
// site layer freezes (it registers the providers and the entries, the sites without a layer on the game's code).
// Last, the set cache and the load report.
#include "mods/boot.h"

#include "mods/bundled.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/points/points.h"
#include "mods/sites.h"

#include <cstdio>

namespace mods {
namespace {

BootResult& BootState() {
    static BootResult result;
    return result;
}

std::filesystem::path& BootLogsDirectory() {
    static std::filesystem::path directory;
    return directory;
}

}  // namespace

void Boot(const BootOptions& options) {
    integrated::AttachMenuPictures();
    integrated::AttachStreamStop();
    integrated::AttachSoundMode();
    integrated::AttachHeapWatch();
    points::BindAll();

    std::vector<std::string> bundledIds;
    for (const BundledMod* mod : bundled::All()) bundledIds.emplace_back(mod->id);
    BootResult result = PlanUserMods(options.modsRoot, options.enabledMods, options.disabledMods, bundledIds);

    const bundled::Selection selection = bundled::Subscribe(result.bundledDisabled);
    for (const BundledMod* mod : bundled::All()) {
        result.bundled.push_back({mod->id, mod->name, bundled::Enabled(mod->id)});
    }
    for (const std::string& id : selection.unknown) {
        result.plan.report.push_back({ReportLine::Level::Warning, "",
                                      "[mods] disabled / --disable-mod names '" + id +
                                          "', which is neither a bundled mod nor a mod of the mods folder (ignored)"});
    }

    // Phase 1 runs no mod code: a user mod gets its owner (for phase 3's subscriptions) but no handler yet.
    for (const PlannedMod* mod : result.Ordered()) HookHub::RegisterOwner(mod->id, Tier::User);
    HookHub::Freeze();
    Sites::Freeze();

    if (!options.userDataDirectory.empty()) {
        const SetCacheResult cache = UpdateSetCache(options.userDataDirectory / "Cache" / "mods", result.plan,
                                                    result.setHash);
        result.setDirectory = cache.directory;
        for (const std::string& error : cache.errors) {
            result.plan.report.push_back({ReportLine::Level::Warning, "", "set cache: " + error});
        }
        if (!cache.removed.empty()) {
            result.plan.report.push_back({ReportLine::Level::Note, "",
                                          "set cache: deleted " + std::to_string(cache.removed.size()) +
                                              " older set folder(s)"});
        }
        BootLogsDirectory() = options.userDataDirectory / "Logs";
        WriteReport(result, BootLogsDirectory());
    }
    for (const std::string& line : SummaryLines(result)) std::fprintf(stderr, "%s\n", line.c_str());
    BootState() = std::move(result);
}

const BootResult& BootReport() { return BootState(); }

namespace {

void AddBootLines(BootResult& result, std::vector<ReportLine> lines) {
    for (ReportLine& line : lines) {
        if (line.level != ReportLine::Level::Note) {
            const std::string mod = line.mod.empty() ? std::string() : " '" + line.mod + "'";
            std::fprintf(stderr, "[mods] %s%s: %s\n", ReportLevelName(line.level), mod.c_str(), line.text.c_str());
        }
        result.plan.report.push_back(std::move(line));
    }
}

}  // namespace

void RecordFileOverrides(std::vector<FileOverride> overrides, std::vector<ReportLine> lines) {
    BootResult& result = BootState();
    result.fileOverrides = std::move(overrides);
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void RecordArchiveEntries(std::vector<ArchiveEntry> entries, std::vector<ReportLine> lines,
                          std::vector<PackEdit> packEdits) {
    BootResult& result = BootState();
    result.archiveEntries = std::move(entries);
    result.packEdits = std::move(packEdits);
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void RecordTextureLayers(std::vector<TextureLayer> layers, std::vector<ReportLine> lines) {
    BootResult& result = BootState();
    result.textureLayers = std::move(layers);
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

}  // namespace mods
