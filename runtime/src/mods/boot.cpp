// mods::Boot (runtime/include/mods/boot.h): the start-up of the mod system, called by main.cpp before the system
// bridge starts and before TranslatedFunctionRegistry::Finalize (docs/mod-system-phase0.md steps 5, 7 and 8,
// docs/mod-system-phase1.md step 2): the integrated fixes take their sites as the Hook Hub's runtime tier, the hook
// point groups bind their sites, the user mods are discovered and resolved, the bundled mods that are on subscribe,
// the user mods that are on get their owners, the hub freezes (it attaches every site that has a layer) and then the
// site layer freezes (it registers the providers and the entries, the sites without a layer on the game's code), then
// the thunk pool registers its 4,096 entries (phase 3 step 2). Last, the set cache and the load report. The script VMs
// of the user mods (phase 3 step 4, mods/script_host.h) are made and run their entry chunks right after the user mods
// get their owners, before the hub freezes (F7).
#include "mods/boot.h"

#include "mods/bundled.h"
#include "mods/content_remove.h"
#include "mods/extended_record.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/mod_ram.h"
#include "mods/options.h"
#include "mods/points/ai.h"
#include "mods/points/battle.h"
#include "mods/points/menu.h"
#include "mods/points/points.h"
#include "mods/points/stage.h"
#include "mods/registry.h"
#include "mods/script_api.h"
#include "mods/script_host.h"
#include "mods/sites.h"
#include "mods/sites_backend.h"
#include "mods/sound_service.h"
#include "mods/text_service.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"
#include "mods/stage_content.h"
#include "mods/chara_content.h"
#include "mods/chara_pages.h"
#include "mods/command_chart.h"
#include "mods/stage_gimmicks.h"
#include "mods/stage_pages.h"
#include "mods/stage_probe.h"
#include "mods/chara_probe.h"
#include "mods/chara_special.h"
#include "mods/chara_switches.h"
#include "mods/chara_voices.h"
#include "mods/points/fighter.h"
#include "mods/costumes.h"         // phase 6 step 3
#include "mods/costume_battle.h"    // phase 6 step 4
#include "mods/chara_stage.h"       // P190
#include "mods/chara_esoteric.h"    // P192
#include "mods/costume_picker.h"    // phase 6 step 5
#include "mods/points/costume.h"  // phase 6 step 3
#include "mods/stage_slots.h"
#include "mods/test_entry.h"
#include "mods/status_probe.h"      // phase 9 step 1
#include "mods/item_probe.h"        // phase 9 step 1
#include "mods/item_effects.h"      // phase 9 step 5
#include "mods/thunks.h"
#include "mods/status_content.h"  // phase 9 step 2
#include "mods/status_side.h"     // phase 9 step 4
#include "mods/status_hud.h"      // phase 9 step 14
#include "mods/points/hud.h"      // phase 9 step 14
#include "mods/status_behaviour.h"  // phase 9 step 10
#include "mods/status_look.h"  // phase 9 step 13
#include "mods/points/status.h"   // phase 9 step 7
#include "mods/points/item_effect.h"  // phase 9 step 11
#include "mods/item_content.h"    // phase 9 step 2
#include "mods/item_types.h"      // phase 9 step 6
#include "mods/object_remap.h"    // phase 9 step 8
#include "mods/support_content.h" // phase 9 step 9
#include "mods/item_behaviour.h"  // phase 9 step 12
#include "mods/points/item.h"     // phase 9 step 12
#include "mods/item_appear.h"      // phase 9 step 15
#include "mods/points/item_spawn.h"  // phase 9 step 15
#include "mods/support_pages.h"   // phase 9 step 16
#include "fiber_manager.h"
#include "memory.h"
#include "runtime_config.h"

#include <algorithm>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <optional>
#include <mutex>
#include <set>
#include <sstream>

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

// Phase 3 steps 1 and 2: the arena's blocks and the thunks taken, and the failed allocations not reported yet.
void ReadModRam(BootResult& result) {
    static size_t arenaFailuresReported = 0, thunkFailuresReported = 0;
    result.modRam.clear();
    for (const modram::Block& block : modram::Blocks()) {
        result.modRam.push_back({block.address, block.size, block.owner, block.what});
    }
    result.thunks.clear();
    for (const thunks::Thunk& thunk : thunks::Taken()) {
        const char* thread = thunk.thread == SiteThread::Game ? "game" : thunk.thread == SiteThread::Job ? "job" : "interrupt";
        result.thunks.push_back({thunk.index, thunk.address, thunk.owner, thunk.name, thread});
    }
    const std::vector<std::string> arenaFailures = modram::Failures();
    for (size_t i = arenaFailuresReported; i < arenaFailures.size(); ++i) {
        result.plan.report.push_back({ReportLine::Level::Error, "", arenaFailures[i]});
    }
    arenaFailuresReported = arenaFailures.size();
    const std::vector<std::string> thunkFailures = thunks::Failures();
    for (size_t i = thunkFailuresReported; i < thunkFailures.size(); ++i) {
        result.plan.report.push_back({ReportLine::Level::Error, "", thunkFailures[i]});
    }
    thunkFailuresReported = thunkFailures.size();
}

// The table patches of the mods that are on, as Boot parsed them (load order, then file and row order).
std::vector<tables::PatchRow>& BootTableRows() {
    static std::vector<tables::PatchRow> rows;
    return rows;
}

// Phase 4 step 7: the embedded schemas with the copies' rows of the relocated id tables (tables::RelocateSchemas with the
// linked layout), built once on first use (Boot, after the generated layout registered).
const tables::Catalog& LiveCatalog(std::vector<std::string>* errors = nullptr) {
    static const tables::Catalog catalog = [] {
        tables::Catalog live = tables::EmbeddedCatalog();
        tables::RelocateSchemas(live, tables::LinkedLayout());
        return live;
    }();
    if (errors != nullptr) tables::EmbeddedCatalog(errors);
    return catalog;
}

// Phase 4 step 7 (mods/tables.h "Ids"): the ids a table patch names. Registry ids through the live registries
// (registry::PatchIds); in the bgm namespace "<mod>:<cue>" is a music cue of the sound service: a stream cue's stream id,
// or a file cue whose stream id comes when the DVD layer composes oga_bgm.afs (ApplyCueCells).
class BootIds final : public tables::IdResolver {
public:
    BootIds(const registry::Set& set, std::vector<std::string> modsOn) : registries_(set, std::move(modsOn)) {}
    tables::IdAnswer Name(std::string_view ns, const std::string& text, const std::string& mod) const override {
        if (ns != "bgm") return registries_.Name(ns, text, mod);
        tables::IdAnswer answer;
        std::string why;
        const sound::Cue* cue = sound::Live().Find(mod, text, &why);
        if (cue == nullptr) {
            answer.error = "'" + text + "' is no music cue: " + why;
        } else if (cue->kind != sound::Kind::Music || cue->source == sound::Source::GameSound) {
            answer.error = "'" + text + "' is a cue of kind " + sound::KindName(cue->kind) + " (" +
                           sound::SourceName(cue->source) + "), not a music stream";
        } else if (cue->source == sound::Source::Stream) {
            answer.id = cue->stream;
        } else {
            answer.cue = cue->Id();
        }
        return answer;
    }
    tables::IdAnswer Number(std::string_view ns, int64_t number) const override {
        return registries_.Number(ns, number);
    }

private:
    registry::PatchIds registries_;
};

// Boot (phase 2 step 5): the embedded schemas (relocated: phase 4 step 7), then each mod's patches/ in load order,
// merged without guest RAM. After PlanRegistries: keys and id values name the live registries' entries.
void PlanTablePatches(BootResult& result) {
    std::vector<std::string> schemaErrors;
    const tables::Catalog& catalog = LiveCatalog(&schemaErrors);
    for (const std::string& error : schemaErrors) {
        result.plan.report.push_back({ReportLine::Level::Error, "", "table schemas of the runtime: " + error});
    }
    std::vector<std::string> modsOn;
    for (const PlannedMod* mod : result.Ordered()) modsOn.push_back(mod->id);
    const BootIds ids(registry::Live(), std::move(modsOn));
    std::vector<tables::PatchRow>& rows = BootTableRows();
    rows.clear();
    for (const PlannedMod* mod : result.Ordered()) {
        // Phase 5 step 2 (mods/stage_content.h H4): a stage's music is a stage.music row keyed by its string id, before
        // the mod's own patches/ files (their cells win).
        for (const stages::Stage& stage : stages::Live().stages) {
            if (stage.content.mod != mod->id) continue;
            const std::string text = stages::PatchText(stage.content);
            if (text.empty()) continue;
            for (tables::PatchRow& row : tables::ParsePatchFile(text, stage.content.shown, mod->id, catalog,
                                                                result.plan.report, &ids)) {
                rows.push_back(std::move(row));
            }
        }
        // Phase 6 step 2 (mods/chara_content.h I13): a fighter's [stats] are character.start_stats / start_exp rows keyed
        // by its string id, before the mod's own patches/ files.
        for (const characters::Fighter& fighter : characters::Live().fighters) {
            if (fighter.content.mod != mod->id) continue;
            const std::string text = characters::PatchText(fighter.content);
            if (text.empty()) continue;
            for (tables::PatchRow& row : tables::ParsePatchFile(text, fighter.content.shown, mod->id, catalog,
                                                                result.plan.report, &ids)) {
                rows.push_back(std::move(row));
            }
        }
        std::vector<tables::PatchRow> modRows =
            tables::CollectPatches(mod->path / kModPatchesFolder, mod->id, catalog, result.plan.report, &ids);
        for (tables::PatchRow& row : modRows) rows.push_back(std::move(row));
    }
    result.tablePatches = tables::Merge(rows, nullptr).patches;
}

// Phase 4 step 3 (mods/registry.h): the registries with the mods' content and the extended ids of the id map.
void PlanRegistries(BootResult& result, const BootOptions& options) {
    std::vector<registry::Declaration> declarations;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind != FoundMod::Kind::Folder) continue;
        for (registry::Declaration& declaration : registry::CollectContent(mod->path, mod->id, result.plan.report)) {
            declarations.push_back(std::move(declaration));
        }
    }
    // Phase 9 step 2 (mods/status_content.h, mods/item_content.h): statuses, item effects, items and hazards, screened
    // in load order against the vanilla registries before any id is handed out.
    std::vector<statuses::Declaration> statusDeclarations;
    std::vector<items::Declaration> itemDeclarations;
    std::vector<status_hud::IconDecl> iconDeclarations;  // phase 9 step 14: look.icon (mods/status_hud.h)
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind != FoundMod::Kind::Folder) continue;
        for (statuses::Declaration& d : statuses::CollectContent(mod->path, mod->id, result.plan.report)) statusDeclarations.push_back(std::move(d));
        for (status_hud::IconDecl& d : status_hud::CollectIcons(mod->path, mod->id, result.plan.report)) iconDeclarations.push_back(std::move(d));
        for (items::Declaration& d : items::CollectContent(mod->path, mod->id, result.plan.report)) itemDeclarations.push_back(std::move(d));
    }
    if (!statusDeclarations.empty() || !itemDeclarations.empty()) {
        const registry::Set vanilla = registry::Build(registry::EmbeddedRegistryFiles(), {}, {}).set;
        statusDeclarations = statuses::Screen(std::move(statusDeclarations), vanilla, result.plan.report);
        itemDeclarations = items::Screen(std::move(itemDeclarations), vanilla, result.plan.report);
        for (const statuses::Declaration& d : statusDeclarations) declarations.push_back(statuses::ToRegistry(d));
        for (const items::Declaration& d : itemDeclarations) declarations.push_back(items::ToRegistry(d));
    }
    registry::BuildOptions build;
    build.flags = tables::LinkedFlags();
    std::filesystem::path mapFile;
    if (!options.userDataDirectory.empty()) {
        mapFile = options.userDataDirectory / "USA" / "ModSaves" / registry::kIdMapFileName;
        std::ifstream file(mapFile, std::ios::binary);
        if (file) {
            std::ostringstream text;
            text << file.rdbuf();
            build.mapText = text.str();
        }
    }
    registry::BuildResult built = registry::Build(registry::EmbeddedRegistryFiles(), declarations, build);
    for (ReportLine& line : built.report) result.plan.report.push_back(std::move(line));
    for (const std::string& line : built.log) std::fprintf(stderr, "%s\n", line.c_str());

    result.idMapFile = mapFile.empty() ? std::string() : build.mapShown;
    if (mapFile.empty()) {
        result.idMapState = "not kept: no user data folder";
    } else if (!built.mapChanged) {
        result.idMapState = build.mapText ? "unchanged" : "none yet";
    } else if (options.planOnly) {
        result.idMapState = "planned: --mods-check writes no map";
    } else {
        std::string error;
        if (registry::WriteIdMap(mapFile, built.mapText, built.mapRefused, error)) {
            result.idMapState = built.mapRefused ? "written; the refused map is kept as ids.toml.bad" : "written";
        } else {
            result.idMapState = "not written: " + error;
            result.plan.report.push_back({ReportLine::Level::Error, "", "the id map: " + error});
        }
    }
    std::fprintf(stderr, "[mods] ids: %s %s (%zu assigned, %zu kept, %zu reserved, %zu refused)\n",
                 result.idMapFile.empty() ? "no map" : result.idMapFile.c_str(), result.idMapState.c_str(), built.assigned,
                 built.kept, built.reserved, built.refused);

    const registry::Set& set = built.set;
    result.registries.clear();
    result.registryEntries.clear();
    result.registryFlags.clear();
    result.idMap.clear();
    for (const registry::Registry& kind : set.registries) {
        std::string extended;
        for (const registry::Range& range : kind.extended) {
            char text[32];
            std::snprintf(text, sizeof(text), "%s0x%02X-0x%02X", extended.empty() ? "" : ", ", range.first, range.last);
            extended += text;
        }
        result.registries.push_back({registry::KindName(kind.kind), kind.VanillaCount(), kind.AddedCount(), kind.Size(),
                                     extended.empty() ? "none" : extended});
        for (const registry::Entry& entry : kind.entries) {
            if (entry.Vanilla()) continue;
            // By id (the phase 9 registries are sparse; their bases are their modules' and stay -1 here).
            const registry::Entry* baseEntry = entry.base >= 0 ? kind.FindId(static_cast<uint32_t>(entry.base)) : nullptr;
            const registry::Entry* fallbackEntry =
                entry.saveFallback >= 0 ? kind.FindId(static_cast<uint32_t>(entry.saveFallback)) : nullptr;
            const std::string base = baseEntry != nullptr ? baseEntry->stringId : "";
            const std::string fallback = fallbackEntry != nullptr ? fallbackEntry->stringId : "";
            result.registryEntries.push_back({registry::KindName(kind.kind), entry.stringId, entry.id, base, fallback,
                                              entry.visible, entry.mod, entry.file});
        }
    }
    for (const registry::FlagChange& change : set.flagChanges) {
        result.registryFlags.push_back({registry::KindName(change.kind), change.stringId, change.field,
                                        set.FlagText(change.kind, change.field, change.value),
                                        set.FlagText(change.kind, change.field, change.was), change.mod, change.over});
    }
    for (const registry::IdState& id : set.ids) {
        result.idMap.push_back({registry::KindName(id.kind), id.stringId, id.id, id.state});
    }
    registry::SetLive(std::move(built.set));

    // Phase 9 step 2: the fields of every status, item effect, item and hazard over the live registries, and the
    // report's "Statuses and items" rows (the steps that run them read statuses::Live() / items::Live()).
    statuses::Live() = statuses::BuildPlan(registry::Live(), statusDeclarations, result.plan.report);
    status_side::Plan(statuses::Live());  // phase 9 step 4: the side block's rules (mods/status_side.h)
    // Phase 9 step 14 (mods/points/hud.h): the content icons of the runtime HUD layer, over the live plan.
    points::hud::Configure(status_hud::PlanIcons(iconDeclarations, [](registry::Kind kind, const std::string& stringId) {
        return statuses::Live().Find(kind, stringId) != nullptr;
    }, result.plan.report));
    status_behaviour::Plan(statuses::Live());  // phase 9 step 10: speed, input, contact, water, cleanse, ai (mods/status_behaviour.h)
    // Phase 9 step 13 (mods/status_look.h): the mod models' common numbers (before the rows and the archive composition)
    // and the look rules.
    status_look::Plan(statuses::Live(), result.plan.report);
    items::Live() = items::BuildPlan(registry::Live(), statuses::Live(), itemDeclarations, result.plan.report);
    result.statusItems = statuses::Rows(statuses::Live());
    for (StatusItemRow& row : items::Rows(items::Live())) result.statusItems.push_back(std::move(row));
    for (const StatusItemRow& row : result.statusItems) {
        std::fprintf(stderr, "[mods] %s 0x%02X %s: %s%s%s%s%s\n", row.registry.c_str(), row.id, row.stringId.c_str(),
                     row.state.c_str(), row.hitType.empty() ? "" : ", hit type ", row.hitType.c_str(),
                     row.base.empty() ? "" : ", base ", row.base.c_str());
    }
    // Phase 9 step 6 (mods/item_types.h): the appended types with their model keys; records and rows by FillTableCopies.
    item_types::Live() = item_types::BuildPlan(items::Live(), result.plan.report);
    result.itemTypes = item_types::Rows(item_types::Live());
    // Phase 9 step 12 (mods/item_behaviour.h): the touch and ai data and the string ids the item points key on.
    item_behaviour::Live() = item_behaviour::BuildPlan(items::Live(), statuses::Live());
    // Phase 9 step 15 (mods/item_appear.h L10): the items' appear rows, content/items/appear.toml (removals, [training]).
    {
        std::vector<item_appear::AppearFile> files;
        for (const PlannedMod* mod : result.Ordered()) {
            if (mod->kind == FoundMod::Kind::Folder) files.push_back(item_appear::CollectFile(mod->path, mod->id, result.plan.report));
        }
        item_appear::Live() = item_appear::BuildPlan(items::Live(), registry::Live(), files, result.plan.report);
        const item_appear::Plan& appear = item_appear::Live();
        for (const item_appear::Add& a : appear.adds) {
            std::fprintf(stderr, "[mods] appear: %s 0x%X into list %c weight %.2f on %s (%s)\n", a.item.c_str(), a.type,
                         item_appear::ListName(a.list), a.weight, a.allStages ? "every stage" : (std::to_string(a.stages.size()) + " stage(s)").c_str(), a.mod.c_str());
        }
        for (const item_appear::Remove& r : appear.removes) {
            std::fprintf(stderr, "[mods] appear: %s 0x%X out of %s on %s (%s)\n", r.item.c_str(), r.type,
                         r.list < 0 ? "every list" : (std::string("list ") + item_appear::ListName(static_cast<uint32_t>(r.list))).c_str(),
                         r.allStages ? "every stage" : (std::to_string(r.stages.size()) + " stage(s)").c_str(), r.why.c_str());
        }
        if (appear.trainingEntry) std::fprintf(stderr, "[mods] appear: Training uses entry %u (%s)\n", *appear.trainingEntry, appear.trainingMod.c_str());
    }
    // Phase 4 step 4 (G7): the words the bounds of tables.toml read, as the runtime will write them (FillTableCopies);
    // phase 9 step 6: with the item count space (the hit-type rows are counted when FillTableCopies appends them).
    result.boundWords.clear();
    result.boundWordCount = 0;
    if (const tables::Words* words = tables::LinkedWords()) {
        const registry::WordsResult planned = registry::PlanWords(*words, registry::Live(), item_types::Live().Spaces());
        result.boundWordCount = static_cast<uint32_t>(planned.bounds + planned.ends);
        for (const registry::WordValue& value : planned.widened) {
            result.boundWords.push_back({value.at, value.key, value.what, value.vanilla, value.value});
        }
    }
}

// Phase 6 step 2 (mods/chara_content.h): the character.toml keys of every added fighter of the live registries.
void PlanCharacters(BootResult& result) {
    std::vector<std::pair<std::string, std::filesystem::path>> folders;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind == FoundMod::Kind::Folder) folders.emplace_back(mod->id, mod->path);
    }
    characters::Live() = characters::BuildPlan(registry::Live(), folders, result.plan.report);
    result.characters = characters::Rows(characters::Live());
    for (const characters::Fighter& fighter : characters::Live().fighters) {
        if (fighter.content.name.rfind("@lang:", 0) == 0 && !text::Get(fighter.content.mod, fighter.content.name.substr(6))) {
            result.plan.report.push_back({ReportLine::Level::Warning, fighter.content.mod,
                                          fighter.content.shown + ": " + fighter.content.name + " is in no lang/ file of the mod"});
        }
        std::string files;
        for (size_t r = 0; r < characters::kRoles; ++r) {
            if (!fighter.files[r].set) continue;
            files += std::string(files.empty() ? "" : ", ") + characters::RoleName(static_cast<characters::Role>(r)) + " " +
                     fighter.files[r].path;
        }
        std::fprintf(stderr, "[mods] character 0x%02X %s: code %s; base %s; files %s\n", fighter.content.id,
                     fighter.content.stringId.c_str(), characters::CanonicalCode(fighter.content.id).c_str(),
                     fighter.content.base >= 0 ? fighter.content.baseStringId.c_str() : "none (template vanilla:luf)",
                     files.empty() ? "the base's" : files.c_str());
    }
    // Phase 6 step 8 (mods/command_chart.h I9): the Command Chart names of the added fighters from their lang/ keys.
    std::vector<command_chart::Fighter> charts;
    for (const characters::Fighter& fighter : characters::Live().fighters) {
        charts.push_back({fighter.content.id, fighter.content.stringId, fighter.content.mod,
                          fighter.files[static_cast<size_t>(characters::Role::CommandChart)].set});
    }
    for (const std::string& line : command_chart::Configure(charts, result.plan.report)) std::fprintf(stderr, "%s\n", line.c_str());
    // Phase 6 step 7 (mods/chara_pages.h I10): the visible extended fighters on the character select's runtime pages.
    if (const std::string note = chara_pages::Configure(); !note.empty()) {
        result.plan.report.push_back({ReportLine::Level::Note, "", note});
    }
}

// Phase 9 step 9 (mods/support_content.h): the support.toml keys of every added support of the live registries.
void PlanSupports(BootResult& result) {
    std::vector<std::pair<std::string, std::filesystem::path>> folders;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind == FoundMod::Kind::Folder) folders.emplace_back(mod->id, mod->path);
    }
    supports::Live() = supports::BuildPlan(registry::Live(), folders, result.plan.report);
    for (const supports::Support& support : supports::Live().supports) {
        std::fprintf(stderr, "[mods] support 0x%02X %s: code %s, type 0x%04X; base %s; pack %s (%s)\n", support.id,
                     support.stringId.c_str(), supports::CanonicalCode(support.id).c_str(), support.type,
                     support.baseStringId.empty() ? "none" : support.baseStringId.c_str(), support.path.c_str(),
                     !support.usable ? support.state.c_str()
                     : support.files.kind == supports::FileSpec::Kind::Copy ? ("a copy of " + support.files.fromArchive).c_str()
                                                                            : support.files.written.c_str());
    }
}

// Phase 5 step 2 (mods/stage_content.h): the stage.toml keys of every added stage of the live registries.
void PlanStages(BootResult& result) {
    std::vector<std::pair<std::string, std::filesystem::path>> folders;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind == FoundMod::Kind::Folder) folders.emplace_back(mod->id, mod->path);
    }
    stages::Live() = stages::BuildPlan(registry::Live(), folders, result.plan.report);
    // H6: the base-keyed switches route an id by the live registries.
    points::stage::SetRouter([](uint32_t id, const std::function<bool(const std::string&)>& provided) {
        const stages::SwitchRoute route = stages::RouteFor(registry::Live(), id, provided);
        return points::stage::Route{route.key, route.baseId, route.stringId};
    });
    // Phase 5 step 10 (H12, H13): the stages stage.random_pool and training.stage may name.
    points::stage::SetCatalog([] {
        std::vector<points::stage::CatalogStage> out;
        for (const registry::Entry& entry : registry::Live().Of(registry::Kind::Stage).entries) {
            out.push_back({entry.id, entry.stringId, entry.Vanilla(), entry.visible, entry.Vanilla() ? entry.id <= 0x21 : true});
        }
        return out;
    });
    result.stages = stages::Rows(stages::Live(), &points::stage::ProvidersOf);
    for (const stages::Stage& stage : stages::Live().stages) {
        // A text id names a string of the mod's lang/ files (the text service loaded them before).
        for (const std::string* text : {&stage.content.name, &stage.content.help}) {
            if (text->rfind("@lang:", 0) != 0) continue;
            if (!text::Get(stage.content.mod, text->substr(6))) {
                result.plan.report.push_back({ReportLine::Level::Warning, stage.content.mod,
                                              stage.content.shown + ": " + *text + " is in no lang/ file of the mod"});
            }
        }
        std::string files;
        for (size_t k = 0; k < stages::kFileKeys; ++k) {
            if (!stage.files[k].set) continue;
            files += std::string(files.empty() ? "" : ", ") + stages::FileKeyName(static_cast<stages::FileKey>(k)) + " " +
                     stage.files[k].path;
        }
        std::fprintf(stderr, "[mods] stage 0x%02X %s: files %s; music %s; spawn points %s\n", stage.content.id,
                     stage.content.stringId.c_str(), files.empty() ? "the base's" : files.c_str(),
                     stage.content.musicWritten.empty() ? "the base's" : stage.content.musicWritten.c_str(),
                     stage.content.spawnSet ? std::to_string(stage.content.spawn.size()).c_str() : "the base's");
    }
    // Phase 5 step 9 (mods/stage_pages.h H11): the visible extended stages on the stage select's runtime pages.
    if (const std::string note = stage_pages::Configure(); !note.empty()) {
        result.plan.report.push_back({ReportLine::Level::Note, "", note});
    }
}

// Phase 6 step 9 (mods/chara_voices.h, docs/mod-system-phase6.md I7, I11): the [voices] of every added fighter, and
// fighter.voice's routes (a fighter's key, else its base's; the base id the pickers' game code sees) and answers.
std::optional<uint32_t> VoiceCueId(const std::string& mod, std::string_view text, std::string* why) {
    const sound::Cue* cue = sound::Live().Find(mod, text, why);
    if (cue == nullptr) return std::nullopt;
    if (cue->source == sound::Source::GameSound) return cue->gameSound;
    if (cue->stream == 0) {
        if (why) *why = "cue " + cue->Id() + " has no stream id (its archive was not composed)";
        return std::nullopt;
    }
    return cue->stream;
}

void PlanVoices(BootResult& result) {
    std::map<std::string, std::filesystem::path> folders;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind == FoundMod::Kind::Folder) folders[mod->id] = mod->path;
    }
    const registry::Registry& characters = registry::Live().Of(registry::Kind::Character);
    std::vector<voices::Source> sources;
    for (const registry::Entry& entry : characters.entries) {
        const auto folder = folders.find(entry.mod);
        if (entry.Vanilla() || folder == folders.end()) continue;
        sources.push_back({entry.id, entry.stringId, entry.mod,
                           folder->second / std::filesystem::path(std::u8string(entry.file.begin(), entry.file.end())), entry.file});
    }
    const voices::KnownFighter known = [](const std::string& stringId) {
        return registry::Live().Of(registry::Kind::Character).Find(stringId) != nullptr;
    };
    voices::Live() = voices::BuildPlan(sources, known, result.plan.report);
    for (const auto& [id, set] : voices::Live().sets) {
        std::string lines;
        const auto add = [&](const std::string& kind, const voices::Choice& choice) {
            if (choice.Empty()) return;
            std::string cues;
            for (const voices::Entry& e : choice.entries) cues += (cues.empty() ? "" : "|") + voices::Describe(e);
            lines += (lines.empty() ? "" : ", ") + kind + " " + cues;
        };
        add("intro", set.intro.any);
        for (const auto& [opponent, choice] : set.intro.against) add("intro." + opponent, choice);
        add("win", set.win.any);
        for (const auto& [opponent, choice] : set.win.against) add("win." + opponent, choice);
        for (uint32_t slot = 0; slot < voices::kSlotCount; ++slot) add(voices::SlotName(slot), set.slots[slot]);
        std::fprintf(stderr, "[mods] voices %s (0x%02X): %zu line(s): %s\n", set.fighter.c_str(), id, set.Count(), lines.c_str());
    }
    points::fighter::SetVoiceRouter([](uint32_t id, const std::function<bool(const std::string&)>& provided) {
        points::fighter::VoiceRoute route;
        const registry::Registry& chars = registry::Live().Of(registry::Kind::Character);
        const registry::Entry* entry = chars.FindId(id);
        if (entry == nullptr) return route;
        route.stringId = entry->stringId;
        if (!entry->Vanilla() && entry->base >= 0 && static_cast<size_t>(entry->base) < chars.entries.size()) {
            route.baseId = static_cast<int32_t>(entry->base);
            route.baseStringId = chars.entries[static_cast<size_t>(entry->base)].stringId;
        }
        if (provided(route.stringId)) route.key = route.stringId;
        else if (!route.baseStringId.empty() && provided(route.baseStringId)) route.key = route.baseStringId;
        route.set = voices::Live().For(id) != nullptr;
        return route;
    });
    points::fighter::SetVoiceCueResolver(&VoiceCueId);
    points::fighter::SetVoiceSet([](const points::fighter::Voice& ctx, const std::function<uint32_t(uint32_t)>& random)
                                     -> std::optional<uint32_t> {
        const voices::VoiceSet* set = voices::Live().For(static_cast<uint32_t>(ctx.fighter));
        if (set == nullptr) return std::nullopt;
        voices::Ask ask;
        ask.line = ctx.kind != "slot";
        ask.which = ctx.kind.rfind("intro", 0) == 0 ? voices::Line::Intro : voices::Line::Win;
        ask.slot = ctx.slot < 0 ? voices::kSlotCount : static_cast<uint32_t>(ctx.slot);
        if (!ctx.opponentId.empty()) ask.opponents.push_back(ctx.opponentId);
        if (!ctx.opponentBaseId.empty() && ctx.opponentBaseId != ctx.opponentId) ask.opponents.push_back(ctx.opponentBaseId);
        const voices::Choice* choice = voices::Find(*set, ask);
        if (choice == nullptr) return std::nullopt;
        const voices::Entry& entry = choice->entries[choice->entries.size() > 1 ? random(static_cast<uint32_t>(choice->entries.size())) : 0];
        std::string why;
        const std::optional<uint32_t> id = voices::Resolve(entry, set->mod, &VoiceCueId, &why);
        if (!id) {
            RecordRuntimeLine({ReportLine::Level::Warning, set->mod,
                               set->shown + ":" + std::to_string(choice->line) + ": [voices] " +
                                   (ask.line ? ctx.kind : voices::SlotName(ask.slot)) + " '" + voices::Describe(entry) +
                                   "' does not play: " + why + " (the game's line plays)"});
            return std::nullopt;
        }
        return *id;
    });
}

// Phase 6 step 3 (mods/costumes.h): the vanilla costumes, the costume files of every folder mod that is on (load order),
// their indexes over the live character registry, and the backend of the costume points (the guest record, the store).
void PlanCostumes(BootResult& result) {
    std::vector<costumes::Declaration> declarations;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind != FoundMod::Kind::Folder) continue;
        for (costumes::Declaration& declaration : costumes::CollectContent(mod->path, mod->id, result.plan.report)) {
            declarations.push_back(std::move(declaration));
        }
    }
    const registry::Set& set = registry::Live();
    const costumes::VanillaTable vanilla =
        costumes::LoadVanilla(registry::EmbeddedRegistryFiles(), set.Of(registry::Kind::Character));
    costumes::Live() = costumes::Build(set, vanilla, declarations, result.plan.report);
    points::costume::SetBackend(points::costume::GuestBackend());
    const costumes::Plan& plan = costumes::Live();
    result.costumes = costumes::Rows(plan, &points::costume::ProvidersOf);
    for (const costumes::Costume& costume : plan.costumes) {
        if (costume.vanilla) continue;
        if (costume.label.rfind("@lang:", 0) == 0 && !costume.implicit && !text::Get(costume.mod, costume.label.substr(6))) {
            result.plan.report.push_back({ReportLine::Level::Warning, costume.mod,
                                          costume.file + ": label " + costume.label + " is in no lang/ file of the mod"});
        }
        std::fprintf(stderr, "[mods] costume %s: %s (0x%02X) index %u, model %u%s%s\n", costume.stringId.c_str(),
                     costume.fighterId.c_str(), costume.fighter, costume.index, costume.ModelNumber(),
                     costume.implicit ? ", the base's slot" : "", costume.Slot() ? "" : ", extended index");
    }
    size_t vanillaCount = 0, edited = 0;
    for (const costumes::Costume& costume : plan.costumes) {
        vanillaCount += costume.vanilla ? 1 : 0;
        edited += costume.vanilla && !costume.editedBy.empty() ? 1 : 0;
    }
    std::fprintf(stderr, "[mods] costumes: %zu vanilla, %zu added, %zu edited vanilla costume(s), %zu conflict(s)\n",
                 vanillaCount, plan.Added(), edited, plan.conflicts.size());
}

// Phase 3 step 6 (mods/options.h): the options.toml of each user mod that is on, with the values of Config.toml
// [mods.<id>], into the live store; the Mods page's changes go to Config.toml through RuntimeConfigFile::WriteSetting.
void LoadOptions(BootResult& result, const std::filesystem::path& configFile) {
    std::vector<options::ModOptions> mods;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind != FoundMod::Kind::Folder) continue;
        mods.push_back(options::CollectOptions(mod->path, mod->id, result.plan.report));
    }
    std::string configText;
    if (!configFile.empty()) {
        std::ifstream file(configFile, std::ios::binary);
        std::ostringstream text;
        if (file) text << file.rdbuf();
        configText = text.str();
    }
    options::Store& store = options::Live();
    store.Load(std::move(mods), configText, result.plan.report);
    store.SetWriter([](const std::string& section, const std::string& key, const std::string& literal) {
        return RuntimeConfigFile::WriteSetting(section, key, literal);
    });
    result.options.clear();
    for (const options::CurrentMod& mod : store.All()) {
        for (const options::CurrentOption& option : mod.options) {
            result.options.push_back({mod.mod, option.option.key, options::OptionTypeName(option.option.type),
                                      options::FormatValue(option.value), options::SourceName(option.source)});
        }
    }
}

// Phase 3 step 10 (mods/sound_service.h): the cues of every folder mod that is on, the vanilla names (the bgm id
// namespace of the table schemas), the guest player and stage.music's cue ids. Before the scripts, so opga.sound.cue
// works at top level; the encoding waits for the set folder (PrepareSounds).
void LoadSounds(BootResult& result) {
    sound::Registry& registry = sound::Live();
    registry.Clear();
    registry.SetVanillaNames([](std::string_view name) -> std::optional<uint32_t> {
        const tables::Namespace* bgm = tables::EmbeddedCatalog().FindNamespace("bgm");
        if (bgm == nullptr) return std::nullopt;
        const auto found = bgm->names.find(std::string(name));
        if (found == bgm->names.end() || found->second < 0x8000 || found->second > 0xBFFF) return std::nullopt;
        return static_cast<uint32_t>(found->second);
    });
    std::vector<sound::Cue> cues;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind != FoundMod::Kind::Folder) continue;
        for (sound::Cue& cue : sound::CollectCues(mod->path, mod->id, result.plan.report)) cues.push_back(std::move(cue));
    }
    registry.Load(std::move(cues), result.plan.report);
    sound::InstallGuestPlayer();
    points::stage::SetCueResolver([](const std::string& mod, std::string_view text, std::string* why) {
        return sound::Live().MusicStream(mod, text, why);
    });
}

// The file cues encoded into the set folder (none without one), and the report's rows.
void PrepareSounds(BootResult& result) {
    sound::Live().Prepare(result.setDirectory, result.plan.report);
    result.sounds = sound::Live().Rows();
}

void RecordScriptStop(scripts::Vm& vm);

// Phase 3 step 4 (mods/script_host.h): a VM for each user mod that is on and has [scripts] entry, in load order; each
// runs its entry chunk now, before the freeze (F7). A VM that stops later rewrites the report (RecordScriptStop).
void LoadScripts(BootResult& result) {
    std::vector<scripts::ModSpec> specs;
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind != FoundMod::Kind::Folder || !mod->manifest || mod->manifest->scriptEntry.empty()) continue;
        specs.push_back({mod->id, mod->path, mod->manifest->scriptEntry, mod->manifest->capabilities});
    }
    scripts::Host& host = scripts::Live();
    host.SetStopListener(&RecordScriptStop);
    // Phase 3 step 5 (mods/script_api.h): the API modules, the game fiber check and its fatal report.
    scripts::api::Install();
    scripts::api::InstallItemApi();  // phase 9 step 12: opga.item (mods/item_behaviour.h)
    scripts::api::InstallCostumeApi();  // phase 6 step 3: opga.costume (mods/costumes.h)
    scripts::api::InstallStatusApi();   // phase 9 step 7: opga.status (mods/points/status.h)
    scripts::api::SetFatalHandler([](const std::string& message) { detail::DefaultRegistryBackend().fatal(message); });
    scripts::api::SetFiberCheck([boot = std::this_thread::get_id()](std::string* where) {
        // The game fiber is the default guest thread (the scheduler's own context, which runs Main::RunGameLoop) on the
        // host thread that booted the mods; before the first thread switch no guest thread is registered (0).
        if (std::this_thread::get_id() != boot) {
            if (where) *where = "another host thread";
            return false;
        }
        if (!Fiber::GuestFiberManager::IsInitialized()) return true;
        const uint32_t thread = Fiber::GuestFiberManager::GetCurrentGuestThread();
        if (thread == 0) return true;
        const Fiber::GuestFiber* fiber = Fiber::GuestFiberManager::GetFiber(thread);
        if (fiber == nullptr || fiber->isSchedulerFiber) return true;
        if (where) {
            char text[64];
            std::snprintf(text, sizeof text, "guest thread 0x%08X", thread);
            *where = text;
        }
        return false;
    });
    if (!specs.empty()) host.Load(specs, result.plan.report);
    scripts::api::Arm(host);
    result.scripts = host.Rows();
}

// Guest RAM through the runtime's memory layer.
class RuntimeGuestMemory final : public tables::GuestMemory {
public:
    bool Read(uint32_t address, uint8_t* out, size_t size) const override {
        if (!Memory::Contains(address, size)) return false;
        for (size_t i = 0; i < size; ++i) out[i] = Memory::Read8(address + static_cast<uint32_t>(i));
        return true;
    }
    bool Write(uint32_t address, const uint8_t* in, size_t size) override {
        if (!Memory::Contains(address, size)) return false;
        for (size_t i = 0; i < size; ++i) Memory::Write8(address + static_cast<uint32_t>(i), in[i]);
        return true;
    }
};

// Phase 5 step 3 (mods/stage_slots.h): a stage string id -> its id in the live stage registry.
std::optional<uint32_t> StageIdOf(const std::string& stage) {
    const registry::Entry* entry = registry::Live().Of(registry::Kind::Stage).Find(stage);
    if (entry == nullptr) return std::nullopt;
    return entry->id;
}

// Phase 6 step 11 (mods/chara_special.h): a fighter string id -> its id in the live character registry.
std::optional<uint32_t> CharaIdOf(const std::string& fighter) {
    const registry::Entry* entry = registry::Live().Of(registry::Kind::Character).Find(fighter);
    if (entry == nullptr) return std::nullopt;
    return entry->id;
}

// Phase 5 step 3: a stage slot provider whose key names no stage is a warning (also under --mods-check, which installs
// nothing: the thunks are written by FillTableCopies).
void PlanStageSlots(BootResult& result) {
    for (const stage_slots::Planned& row : stage_slots::Plan(&StageIdOf)) {
        if (!row.problem.empty()) result.plan.report.push_back({ReportLine::Level::Warning, row.owner, row.problem});
    }
}

// Phase 5 step 5 (mods/stage_gimmicks.h H9): the gimmick files of the folder mods, checked against the live stage
// registry and the providers (after the freeze; the thunks are taken by FillTableCopies).
void PlanGimmicks(BootResult& result) {
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind == FoundMod::Kind::Folder) stage_gimmicks::CollectMod(mod->path, mod->id, result.plan.report);
    }
    for (ReportLine& line : stage_gimmicks::Check(&StageIdOf)) result.plan.report.push_back(std::move(line));
    for (const stage_gimmicks::Gimmick& gimmick : stage_gimmicks::Declared()) {
        std::string stages;
        for (const std::string& stage : gimmick.stages) stages += (stages.empty() ? "" : ", ") + stage;
        std::fprintf(stderr, "[mods] gimmick %s: type 0x%X on %s (%s)\n", gimmick.key.c_str(), gimmick.type, stages.c_str(),
                     gimmick.shown.c_str());
    }
}

}  // namespace

void Boot(const BootOptions& options) {
    integrated::AttachMenuPictures();
    integrated::AttachStreamStop();
    integrated::AttachSoundMode();
    integrated::AttachHeapWatch();
    integrated::AttachSoundPop();
    integrated::AttachAiLog();
    // Phase 4 step 5 (mods/extended_record.h): the save record's accessors, whole-record functions, CreateSaveBuffer and
    // OnUnlock as runtime-tier wraps (their base bodies alone until a registry has an added entry) and the card
    // bridge's observer for the mod save store.
    extended_record::Attach();
    points::BindAll();
    stage_slots::Bind();  // phase 5 step 3: stage.load ... stage.draw (mods/stage_slots.h)
    stage_gimmicks::Bind();  // phase 5 step 5: gimmick.init ... gimmick.draw (mods/stage_gimmicks.h)
    stage_pages::Attach();   // phase 5 step 9: the stage select's runtime pages (mods/stage_pages.h)
    // Phase 6 step 11: fighter.special.init / release / update (mods/chara_special.h) and the base-keyed character
    // switches support_class, flag_set, entrant_masks (mods/chara_switches.h).
    chara_special::Bind();
    chara_switches::Attach();
    command_chart::Attach();  // phase 6 step 8: the Command Chart names of extended fighters (mods/command_chart.h)
    points::BindCostume();   // phase 6 step 3: costume.list / owned / label (mods/points/costume.h)
    costume_battle::Attach();  // phase 6 step 4: the five-slot row readers (mods/costume_battle.h)
    chara_stage::Attach();     // P190: per-character stage textures of extended fighters (mods/chara_stage.h)
    chara_esoteric::Attach();  // P192: Secret Attack scenes of extended fighters (mods/chara_esoteric.h)
    costume_picker::Attach();  // phase 6 step 5: the costume picker, random pick and Tournament roll (mods/costume_picker.h)
    chara_pages::Attach();     // phase 6 step 7: the character select's runtime pages (mods/chara_pages.h)
    // Phase 9 step 5 (mods/item_effects.h): the item-effect side block on the six slot functions and CharaStateFx::Update
    // (before the status probe arms, so its fighter.param_reset handler runs first).
    item_effects::Attach();
    // Phase 9 step 4 (mods/status_side.h): the status side block's six wraps and its fighter.param_reset subscriber,
    // always (the plan comes after the freeze; with no live rule each wrap is the base body), before the status probe.
    status_side::Attach();
    // Phase 9 step 14 (mods/points/hud.h): the runtime HUD layer's reader on battle.tick (reads nothing without an icon).
    points::hud::Attach();
    points::BindStatus();  // phase 9 step 7: status.from_hit / applying / applied / ended / tick (mods/points/status.h)
    item_types::Attach();      // phase 9 step 6: item.find_hit_type on FindInfo (mods/item_types.h; base body without items)
    // Phase 9 step 10 (mods/status_behaviour.h): GetMoveSpeedRate, RemapInput (status.input), the ResolveHitResult runtime
    // handler (status.contact) and the status.fx_before / fx_after subscribers.
    status_behaviour::Attach();
    points::BindItemEffect();  // phase 9 step 11: item_effect.* (mods/points/item_effect.h)
    // Phase 9 step 12 (mods/item_behaviour.h): the item behaviour wraps, always (the plan comes after the freeze; with no
    // data and no subscriber each is the base body), before the item probe, which observes the ApplyItemEffect wrap.
    item_behaviour::Attach();
    points::BindItem();        // the item.* script bindings (mods/points/item.h)
    // Phase 9 step 15 (mods/item_appear.h): appear lists, the spawner and spawning, always (with no plan and no subscriber
    // each wrap is the base body); the item probe observes its StageObj::Create wrap.
    item_appear::Attach();
    points::BindItemSpawn();   // item.appear ... item.can_spawn (mods/points/item_spawn.h)
    // Phase 9 step 13 (mods/status_look.h): the UpdateTint handler (status.tint), the status.fx_after subscriber
    // (particles, models, sounds, status.look) and its fighter.param_reset subscriber.
    status_look::Attach();
    // Phase 9 step 16 (mods/support_pages.h): the support lists of the character select and the chart's support row.
    support_pages::Attach();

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

    // Each user mod that is on gets its owner (Tier::User, load order); its scripts subscribe through it (phase 3).
    for (const PlannedMod* mod : result.Ordered()) HookHub::RegisterOwner(mod->id, Tier::User);
    // The options before the scripts, so an entry chunk can read them (opga.options.get at top level, phase 3 step 5).
    LoadOptions(result, options.configFile);
    // Phase 3 step 9 (mods/text_service.h): each folder mod's lang/ strings, before the scripts (opga.text.get at top
    // level), then the service's menu.texture providers when a picture exists or a script runs.
    for (const PlannedMod* mod : result.Ordered()) {
        if (mod->kind == FoundMod::Kind::Folder) text::LoadLanguages(mod->id, mod->path, result.plan.report);
    }
    LoadSounds(result);
    LoadScripts(result);
    bool scriptsRunning = false;
    for (scripts::Vm* vm : scripts::Live().All()) scriptsRunning = scriptsRunning || !vm->Stopped();
    text::Arm(scriptsRunning);
    text::SetModRamListener([] { RecordModRam(); });
    // Phase 2 step 6: content/remove.toml of the mods that are on, given to the menu lists before the freeze.
    std::vector<content::RemoveRequest> removes;
    for (const PlannedMod* mod : result.Ordered()) {
        removes.push_back(content::CollectRemove(mod->path, mod->id, result.plan.report));
    }
    result.hiddenEntries = content::MergeRemoves(removes, result.plan.report);
    content::SubscribeHiddenEntries(result.hiddenEntries);
    content::SubscribeMenuProbe();
    points::battle::SubscribeBattleProbe();
    // Phase 9 step 1: the status and item probes before the test entry, so their battle.tick reads come before the
    // forces of the same tick (docs/test-entry.md).
    status_probe::Arm();  // OPGA_TEST_STATUS_PROBE (tests only, mods/status_probe.h)
    item_probe::Arm();    // OPGA_TEST_ITEM_PROBE (tests only, mods/item_probe.h)
    test_entry::Arm();  // OPGA_TEST_ENTER / OPGA_TEST_FORCE (tests only, mods/test_entry.h)
    stage_probe::Arm();  // OPGA_TEST_STAGE_PROBE (tests only, mods/stage_probe.h)
    chara_probe::Arm();  // OPGA_TEST_CHARA_PROBE (tests only, mods/chara_probe.h; phase 6 step 1)
    chara_special::ArmKoLine();  // with OPGA_TEST_CHARA_PROBE: the special slot counts at battle.ko (phase 6 step 11)
    stage_gimmicks::ArmProbe();  // OPGA_TEST_GIMMICK_PROBE (tests only, mods/stage_gimmicks.h)
    stage_gimmicks::SetReportSink([](ReportLine line) { RecordRuntimeLine(std::move(line)); });
    item_appear::SetReportSink([](ReportLine line) { RecordRuntimeLine(std::move(line)); });  // phase 9 step 15
    // Phase 3 step 7: a menu list whose subscribers (scripts) leave no entry to show is a report warning.
    points::menu::SetWarningSink([](const std::string& text) { RecordRuntimeLine({ReportLine::Level::Warning, "", text}); });
    thunks::test::Arm();
    HookHub::Freeze();
    Sites::Freeze();
    thunks::Freeze();

    // Phase 3 steps 1 and 2: the mod RAM arena's blocks (the bundled mods took theirs while they subscribed) and the
    // thunks taken.
    ReadModRam(result);

    // Phase 4 step 7: the registries first, so the table patches name their entries.
    PlanRegistries(result, options);
    // Phase 9 step 5 (mods/item_effects.h): the extended item effects the side block runs (none: the game's code alone).
    item_effects::Configure(item_effects::FromPlan(statuses::Live()));
    for (const item_effects::Definition& d : item_effects::Definitions()) {
        const std::string frames = d.timed ? std::to_string(d.frames) + " frames" + (d.duration ? "" : " (default)") : "no timer";
        std::fprintf(stderr, "[mods] item effect 0x%X %s: side slot, %s, acts as 0x%X, mirror 0x%X%s\n", d.id, d.stringId.c_str(),
                     frames.c_str(), d.actsAs, d.mirror, d.group ? ", group item" : "");
    }
    // Phase 5 step 2: the stage keys of the added stages (their music is a table patch row).
    PlanStages(result);
    PlanCharacters(result);  // phase 6 step 2: the fighters' keys (their stats are table patch rows)
    PlanSupports(result);    // phase 9 step 9: the extended supports' code, type and pack
    // Phase 9 step 16 (mods/support_pages.h): the visible extended supports on the All Support list's runtime lists.
    if (const std::string note = support_pages::Configure(); !note.empty()) result.plan.report.push_back({ReportLine::Level::Note, "", note});
    // Phase 6 step 3: the costume registry over the live character registry (before the extended record's defaults).
    PlanCostumes(result);
    // Phase 6 step 10 (I8, I11): the AI points route a fighter by the live character registry: its own provider key,
    // else its base's, and the base's id for the base-keyed ChooseTarget switches.
    points::ai::SetRouter([](uint32_t id, const std::function<bool(const std::string&)>& provided) {
        points::ai::Route route;
        const registry::Registry& characters = registry::Live().Of(registry::Kind::Character);
        const registry::Entry* entry = characters.FindId(id);
        if (entry == nullptr) return route;
        route.stringId = entry->stringId;
        if (provided(entry->stringId)) route.key = entry->stringId;
        if (!entry->Vanilla() && entry->base >= 0) {
            route.baseId = static_cast<int32_t>(entry->base);
            const registry::Entry* base = characters.FindId(static_cast<uint32_t>(entry->base));
            if (route.key.empty() && base != nullptr && provided(base->stringId)) route.key = base->stringId;
        }
        return route;
    });
    // Phase 6 step 11 (I11, I12): the character switches answer the live registry's fields; a fighter special provider
    // whose key names no fighter is a warning (the thunks are written by FillTableCopies).
    chara_switches::SetRouter([](uint32_t id) {
        chara_switches::Fighter fighter;
        const registry::Entry* entry = registry::Live().Of(registry::Kind::Character).FindId(id);
        if (entry == nullptr) return fighter;
        fighter.known = true;
        fighter.extended = !entry->Vanilla();
        fighter.base = static_cast<int32_t>(entry->base);
        fighter.stringId = entry->stringId;
        fighter.supportClass = entry->Flag("support_class");
        fighter.pirate = entry->Flag("pirate") != 0;
        return fighter;
    });
    for (const chara_special::Planned& row : chara_special::Plan(&CharaIdOf)) {
        if (!row.problem.empty()) result.plan.report.push_back({ReportLine::Level::Warning, row.owner, row.problem});
    }
    PlanVoices(result);  // phase 6 step 9: the voice sets of the added fighters (mods/chara_voices.h)
    PlanStageSlots(result);
    PlanGimmicks(result);
    PlanTablePatches(result);
    // Phase 4 step 5: the extended record's routed keys and entries from the live registries, its region in mod RAM,
    // and the mod save store of USA/ModSaves (none under --mods-check, which runs no game).
    if (!options.planOnly) {
        std::vector<std::string> modsOn;
        for (const PlannedMod* mod : result.Ordered()) {
            if (mod->kind == FoundMod::Kind::Folder) modsOn.push_back(mod->id);
        }
        extended_record::ConfigureForBoot(options.userDataDirectory, modsOn);
        ReadModRam(result);
    }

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
        PrepareSounds(result);
        BootLogsDirectory() = options.userDataDirectory / "Logs";
        WriteReport(result, BootLogsDirectory());
    } else {
        PrepareSounds(result);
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

void ApplyCueCells(BootResult& result);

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
    // Phase 4 step 7: the composed archives gave the file music cues their stream ids.
    ApplyCueCells(result);
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void RecordTextureLayers(std::vector<TextureLayer> layers, std::vector<ReportLine> lines) {
    BootResult& result = BootState();
    result.textureLayers = std::move(layers);
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void ConfirmStageFiles(const std::set<std::string>& composed, const std::vector<ApfStageResult>& results) {
    BootResult& result = BootState();
    if (stages::Live().stages.empty()) return;
    RuntimeGuestMemory memory;
    std::vector<ReportLine> lines;
    for (const std::string& line :
         stages::ConfirmFiles(stages::Live(), composed, results, tables::LinkedLayout(), &memory, lines)) {
        std::fprintf(stderr, "%s\n", line.c_str());
    }
    result.stages = stages::Rows(stages::Live(), &points::stage::ProvidersOf);
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void ConfirmCharacterFiles(const std::set<std::string>& composed, const std::vector<ApfStageResult>& results) {
    BootResult& result = BootState();
    if (characters::Live().fighters.empty()) return;
    RuntimeGuestMemory memory;
    std::vector<ReportLine> lines;
    for (const std::string& line :
         characters::ConfirmFiles(characters::Live(), composed, results, tables::LinkedLayout(), &memory, lines)) {
        std::fprintf(stderr, "%s\n", line.c_str());
    }
    result.characters = characters::Rows(characters::Live());
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void ConfirmSupportFiles(const std::vector<ApfStageResult>& results) {
    BootResult& result = BootState();
    if (supports::Live().supports.empty()) return;
    RuntimeGuestMemory memory;
    std::vector<ReportLine> lines;
    for (const std::string& line : supports::ConfirmFiles(supports::Live(), results, tables::LinkedLayout(), &memory, lines)) {
        std::fprintf(stderr, "%s\n", line.c_str());
    }
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void ConfirmCostumeFiles(const std::vector<ApfStageResult>& results) {
    BootResult& result = BootState();
    std::vector<ReportLine> lines;
    size_t served = 0, aliases = 0;
    for (const ApfStageResult& r : results) {
        const costumes::Costume* c = costumes::Live().Find(r.stage);
        if (c == nullptr) continue;  // a file of a stage or a fighter
        char text[400];
        if (!r.ok) {
            lines.push_back({ReportLine::Level::Error, r.mod, r.stage + ": " + r.key + " /" + r.path + " is not served: " + r.why});
            continue;
        }
        if (r.alias) {
            ++aliases;
            std::snprintf(text, sizeof(text), "[mods] costume %s: /%s an alias of /%s", r.stage.c_str(), r.path.c_str(),
                          r.aliasOf.c_str());
        } else {
            ++served;
            std::snprintf(text, sizeof(text), "[mods] costume %s: %s /%s composed, %llu bytes, FNV-1a 64 %016llX, %zu entry operation(s)",
                          r.stage.c_str(), r.key.c_str(), r.path.c_str(), static_cast<unsigned long long>(r.size),
                          static_cast<unsigned long long>(r.fnv), r.operations);
        }
        std::fprintf(stderr, "%s\n", text);
    }
    std::fprintf(stderr, "[mods] costume files: %zu file(s), %zu alias(es) in oga2.apf\n", served, aliases);
    std::fflush(stderr);
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void RecordModRam() {
    BootResult& result = BootState();
    ReadModRam(result);
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void RecordSounds(std::vector<SoundRow> rows, bool write) {
    BootResult& result = BootState();
    result.sounds = std::move(rows);
    if (write && !BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void RecordScripts() {
    BootResult& result = BootState();
    result.scripts = scripts::Live().Rows();
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void RecordRuntimeLine(ReportLine line) {
    BootResult& result = BootState();
    for (const ReportLine& known : result.plan.report) {
        if (known.level == line.level && known.mod == line.mod && known.text == line.text) return;
    }
    AddBootLines(result, {std::move(line)});
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

void RecordSaveRow(SaveRow row) {
    BootResult& result = BootState();
    for (SaveRow& known : result.saves) {
        if (known.action == row.action && known.field == row.field && known.value == row.value &&
            known.written == row.written && known.mod == row.mod && known.note == row.note) {
            ++known.times;
            if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
            return;
        }
    }
    result.saves.push_back(std::move(row));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

namespace {

void RecordScriptStop(scripts::Vm& vm) {
    BootState().plan.report.push_back({ReportLine::Level::Error, vm.Mod(), "scripts stopped: " + vm.StopReason()});
    RecordScripts();
}

}  // namespace

void FillTableCopies() {
    static bool filled = false;
    if (filled) return;
    filled = true;
    BootResult& result = BootState();
    const tables::Layout* layout = tables::LinkedLayout();
    if (layout == nullptr || layout->count == 0) {
        std::fprintf(stderr, "[tables] not relocated: every table stays in place (no tables layout is linked)\n");
        return;
    }
    RuntimeGuestMemory memory;
    // Phase 4 step 3: the extended entries of the registries get their rows (their base's, or the default row).
    std::vector<tables::ExtendedEntry> extendedEntries = registry::ExtendedEntries(registry::Live());
    characters::FillEntries(extendedEntries, registry::Live());  // phase 6 step 2: a fighter without a base fills from the template
    const tables::FillResult fill = tables::FillCopies(*layout, memory, extendedEntries);
    uint32_t byFill[4] = {};
    result.tableCopies.clear();
    for (uint32_t i = 0; i < layout->count; ++i) {
        const tables::TableCopy& table = layout->tables[i];
        ++byFill[static_cast<int>(table.fill)];
        result.tableCopies.push_back({table.name, table.key, table.address, table.copy, table.rows, table.capacity,
                                      table.size, tables::FillName(table.fill), table.writable, "runtime:tables"});
    }
    result.tablesBase = layout->base;
    result.tablesSize = layout->size;
    result.tablesSites = layout->sites;
    result.tablesGuard = layout->guard;
    std::fprintf(stderr,
                 "[tables] %zu of %u copies filled at 0x%08X +0x%X (%u id, %u searched, %u order, %u zero; %zu data "
                 "ref(s)); %u site(s) point at them%s%s\n",
                 fill.copies, layout->count, layout->base, layout->size, byFill[0], byFill[1], byFill[2], byFill[3],
                 fill.dataRefs, layout->sites, layout->guard ? "; table guard on" : "",
                 fill.extendedRows ? ("; " + std::to_string(fill.extendedRows) + " row(s) of extended entries").c_str() : "");
    std::vector<ReportLine> lines;
    for (const std::string& problem : fill.problems) {
        std::fprintf(stderr, "[tables] %s\n", problem.c_str());
        lines.push_back({ReportLine::Level::Error, "", problem});
    }
    // Phase 9 step 6 (mods/item_types.h L7): the type records and hit-type rows of the added items and hazards behind the
    // vanilla rows of the two copies (before the words, which count them).
    if (!item_types::Live().types.empty()) {
        const tables::TableCopy* records = tables::FindCopy("item.type_records");
        const tables::TableCopy* rows = tables::FindCopy("item.hit_types");
        if (records != nullptr && rows != nullptr) {
            const auto allocateAttacks = [](uint32_t size, const std::string& what) {
                return modram::Allocate(size, "runtime:item-types", what, 4);
            };
            for (const std::string& line : item_types::Write(item_types::Live(), memory, records->copy, records->capacity,
                                                             rows->copy, rows->capacity, allocateAttacks, lines)) {
                std::fprintf(stderr, "%s\n", line.c_str());
            }
        } else {
            lines.push_back({ReportLine::Level::Error, "", "added items and hazards need the relocated item.type_records and "
                                                            "item.hit_types (this build keeps the tables in place); none is appended"});
        }
        result.itemTypes = item_types::Rows(item_types::Live());
        ReadModRam(result);  // the attack copies' blocks
    }
    // Phase 4 step 4 (G7, G8): the bound and end words and the flag tables, from the live registries, before the first
    // guest instruction.
    if (const tables::Words* words = tables::LinkedWords()) {
        const registry::WordsResult written =
            registry::WriteWords(*words, registry::Live(), tables::LinkedFlags(), memory, item_types::Live().Spaces());
        if (!item_types::Live().types.empty()) {
            result.boundWords.clear();
            for (const registry::WordValue& value : written.widened) {
                result.boundWords.push_back({value.at, value.key, value.what, value.vanilla, value.value});
            }
        }
        std::string widened;
        for (const registry::WordValue& value : written.widened) {
            char text[128];
            std::snprintf(text, sizeof(text), "%s0x%08X %s %s 0x%X -> 0x%X", widened.empty() ? ": " : "; ", value.at,
                          value.key.c_str(), value.what.c_str(), value.vanilla, value.value);
            widened += text;
        }
        std::fprintf(stderr, "[mods] bounds: %zu bound word(s), %zu end word(s) at 0x%08X; %zu widened%s\n", written.bounds,
                     written.ends, words->start, written.widened.size(), widened.c_str());
        std::fprintf(stderr,
                     "[mods] quirk flags: %zu flag table(s), %zu split table(s), %zu mask table(s); %u quirk row(s) read "
                     "them (%u kept as code), %u instruction(s) rewritten; %zu byte(s) / word(s) differ from the vanilla "
                     "sets\n",
                     written.flagTables, written.splitTables, written.maskTables, words->quirks, words->keptQuirks,
                     words->instructions, written.flagBytes);
        for (const std::string& problem : written.problems) {
            std::fprintf(stderr, "[tables] %s\n", problem.c_str());
            lines.push_back({ReportLine::Level::Error, "", problem});
        }
        // Phase 9 step 9 (mods/support_content.h TQ2): the support_actor bit table, vanilla types and extended supports.
        const std::string bits = supports::FillActorFlags(*words, tables::LinkedFlags(), registry::Live(), memory, lines);
        if (!bits.empty()) std::fprintf(stderr, "%s\n", bits.c_str());
    }
    // Phase 9 step 8 (mods/object_remap.h L8): the object_type remap table the remap quirks read, the identity and each
    // added item's and hazard's base.
    {
        const object_remap::WriteResult remap = object_remap::WriteLinked(item_types::Live(), memory);
        if (remap.table != 0) std::fprintf(stderr, "%s\n", object_remap::Describe(remap).c_str());
        for (const std::string& problem : remap.problems) {
            std::fprintf(stderr, "[tables] %s\n", problem.c_str());
            lines.push_back({ReportLine::Level::Error, "", problem});
        }
    }
    // Phase 9 step 12 (mods/item_behaviour.h L9): the init thunk in the item.type_records rows of the types an
    // item.callback.* or item.event provider holds (after the appended records).
    item_behaviour::Install();
    // Phase 5 step 2 (mods/stage_content.h H2, H13): the canonical file names and spawn points of the added stages.
    for (const std::string& line : stages::WriteRows(stages::Live(), *layout, memory, lines)) {
        std::fprintf(stderr, "%s\n", line.c_str());
    }
    // Phase 6 step 2 (mods/chara_content.h I1, I2, I13): the canonical codes, the template's cleared rows, own supports
    // and secret names of the added fighters.
    const auto allocateString = [](uint32_t size, const std::string& what) {
        return modram::Allocate(size, "runtime:characters", what, 4);
    };
    const std::vector<std::string> characterLines = characters::WriteRows(characters::Live(), *layout, memory, allocateString, lines);
    for (const std::string& line : characterLines) std::fprintf(stderr, "%s\n", line.c_str());
    if (!characters::Live().fighters.empty()) result.characters = characters::Rows(characters::Live());
    // Phase 9 step 9 (mods/support_content.h): the canonical codes and object types of the added supports.
    for (const std::string& line : supports::WriteRows(supports::Live(), *layout, memory, lines)) {
        std::fprintf(stderr, "%s\n", line.c_str());
    }
    // Phase 6 step 3 (mods/costumes.h): the costume count byte of each extended fighter with costumes of its own.
    for (const std::string& line : costumes::WriteRows(costumes::Live(), *layout, memory, lines)) {
        std::fprintf(stderr, "%s\n", line.c_str());
    }
    // Phase 6 step 4 (mods/costumes.h WriteBattleRows): the model numbers, part records and head offsets of the costumes
    // that have rows of their own (an extended fighter's slots, the rows past the slots in mod RAM, edited vanilla ones).
    const auto allocateCostume = [](uint32_t size, const std::string& what) {
        return modram::Allocate(size, "runtime:costumes", what, 4);
    };
    for (const std::string& line :
         costumes::WriteBattleRows(costumes::Live(), *layout, memory, allocateCostume, costumes::LiveBattle(), lines)) {
        std::fprintf(stderr, "%s\n", line.c_str());
    }
    // Phase 5 step 3 (mods/stage_slots.h, docs/mod-system-phase5.md H7): a thunk in each provided slot of the stage.hooks
    // copy, before the first guest instruction. No provider: nothing is written.
    if (const tables::TableCopy* hooks = tables::FindCopy("stage.hooks"); hooks != nullptr) {
        // Phase 5 step 5 (mods/stage_gimmicks.h): the gimmick thunks and the slot 0 listener first, so every stage with a
        // gimmick gets its slot 0 thunk from the writer below.
        std::vector<std::string> gimmickProblems;
        for (const stage_gimmicks::Installed& at : stage_gimmicks::Install(&StageIdOf, gimmickProblems)) {
            std::fprintf(stderr, "[mods] gimmick thunk: %s %s 0x%08X\n", stage_gimmicks::PointName(at.callback),
                         at.gimmick.c_str(), at.thunk);
        }
        for (const std::string& problem : gimmickProblems) lines.push_back({ReportLine::Level::Warning, "", problem});
        const stage_slots::InstallResult slots =
            stage_slots::Install(memory, hooks->copy, hooks->capacity, hooks->stride, &StageIdOf);
        for (const stage_slots::Installed& at : slots.installed) {
            std::fprintf(stderr, "[mods] stage slot: %s %s (0x%X) slot %u by %s: thunk 0x%08X in record 0x%08X (was 0x%08X)\n",
                         stage_slots::PointName(at.slot), at.stage.c_str(), at.id, at.slot, at.owner.c_str(), at.thunk,
                         at.record, at.word);
        }
        std::fprintf(stderr, "[mods] stage slots: %zu thunk(s) written into the stage.hooks copy\n", slots.installed.size());
        for (const std::string& problem : slots.problems) lines.push_back({ReportLine::Level::Warning, "", problem});
        if (!slots.installed.empty()) ReadModRam(result);
    } else if (!stage_slots::Plan(&StageIdOf).empty() || !stage_gimmicks::Declared().empty()) {
        lines.push_back({ReportLine::Level::Error, "", "stage slot providers and gimmicks need the relocated stage.hooks "
                                                        "table (this build keeps the tables in place); none is installed"});
    }
    // Phase 6 step 11 (mods/chara_special.h, docs/mod-system-phase6.md I12): a thunk in each provided word of the
    // character.special_hooks copy, after the fill (an extended fighter's row holds its base's words). No provider:
    // nothing is written.
    if (const tables::TableCopy* special = tables::FindCopy("character.special_hooks"); special != nullptr) {
        const chara_special::InstallResult slots =
            chara_special::Install(memory, special->copy, special->capacity, special->stride, &CharaIdOf);
        for (const chara_special::Installed& at : slots.installed) {
            std::fprintf(stderr, "[mods] fighter special: %s %s (0x%X) word %u by %s: thunk 0x%08X in row 0x%08X (was 0x%08X)\n",
                         chara_special::PointName(at.slot), at.fighter.c_str(), at.id, at.slot, at.owner.c_str(), at.thunk,
                         at.row, at.word);
        }
        std::fprintf(stderr, "[mods] fighter specials: %zu thunk(s) written into the character.special_hooks copy\n",
                     slots.installed.size());
        for (const std::string& problem : slots.problems) lines.push_back({ReportLine::Level::Warning, "", problem});
        if (!slots.installed.empty()) ReadModRam(result);
    } else if (!chara_special::Plan(&CharaIdOf).empty()) {
        lines.push_back({ReportLine::Level::Error, "", "fighter special providers need the relocated character.special_hooks "
                                                        "table (this build keeps the tables in place); none is installed"});
    }
    AddBootLines(result, std::move(lines));
    if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
}

namespace {

// Phase 4 step 7: the cells whose value is a file music cue (tables::Cell::cue), written when the DVD layer composed
// their archive and the sound service gave the cue its stream id (RecordArchiveEntries).
std::vector<tables::Cell>& PendingCueCells() {
    static std::vector<tables::Cell> cells;
    return cells;
}

// Resolves and writes the pending cue cells (the sound service's cues have their stream ids now).
void ApplyCueCells(BootResult& result) {
    std::vector<tables::Cell> cells = std::move(PendingCueCells());
    PendingCueCells().clear();
    if (cells.empty()) return;
    RuntimeGuestMemory guest;
    tables::RelocatedView memory(guest, tables::LinkedLayout());
    std::vector<ReportLine> lines;
    std::vector<tables::Cell> ready;
    for (tables::Cell& cell : cells) {
        std::string why;
        const std::optional<uint32_t> stream = sound::Live().MusicStream(cell.mod, cell.cue, &why);
        const tables::Column& column = *cell.column;
        const std::string where = "table " + cell.schema->name + " row " + std::to_string(cell.row) + " " + column.name;
        if (!stream || (column.min && *stream < *column.min) || (column.max && *stream > *column.max)) {
            lines.push_back({ReportLine::Level::Error, cell.mod,
                             where + ": the music cue '" + cell.cue + "' " +
                                 (stream ? "is " + tables::FormatValue(column, *stream) + ", outside the column's range"
                                         : "gives no stream id: " + why) +
                                 "; not written"});
            continue;
        }
        cell.bits = *stream;
        for (const size_t patch : cell.patches) {
            if (patch < result.tablePatches.size() && result.tablePatches[patch].value.find("music cue") != std::string::npos) {
                result.tablePatches[patch].value = "`" + cell.cue + "` (" + tables::FormatValue(column, *stream) + ")";
            }
        }
        cell.cue.clear();
        ready.push_back(cell);
    }
    tables::ApplyResult written = tables::Apply(ready, memory, result.tablePatches);
    for (const std::string& line : written.log) std::fprintf(stderr, "%s (music cue)\n", line.c_str());
    std::fprintf(stderr, "[mods] tables: %zu music cue cell(s) written after oga_bgm.afs was composed\n", written.written);
    for (ReportLine& line : written.report) lines.push_back(std::move(line));
    AddBootLines(result, std::move(lines));
    ProbeTables("after the music cues");
}

}  // namespace

void ApplyTablePatches() {
    static bool applied = false;
    if (applied) return;
    applied = true;
    BootResult& result = BootState();
    RuntimeGuestMemory guest;
    // Phase 4 step 2 (G6): a schema whose rows lie in a relocated table reads and writes its copy; the vanilla table
    // stays as the DOL loaded it.
    tables::RelocatedView memory(guest, tables::LinkedLayout());
    const std::vector<tables::PatchRow>& rows = BootTableRows();
    if (!rows.empty()) {
        tables::MergeResult merged = tables::Merge(rows, &memory);
        // Phase 4 step 7: a file music cue's stream id comes when oga_bgm.afs is composed (ApplyCueCells); a cue that
        // has no ADX (not encoded) is an error now.
        std::vector<tables::Cell> now;
        for (tables::Cell& cell : merged.cells) {
            if (cell.cue.empty()) {
                now.push_back(cell);
                continue;
            }
            std::string why;
            const sound::Cue* cue = sound::Live().Find(cell.mod, cell.cue, &why);
            if (cue == nullptr || cue->adx.empty()) {
                merged.report.push_back({ReportLine::Level::Error, cell.mod,
                                         "table " + cell.schema->name + " row " + std::to_string(cell.row) + " " +
                                             cell.column->name + ": the music cue '" + cell.cue + "' " +
                                             (cue == nullptr ? "is gone: " + why : std::string("has no ADX (not encoded)")) +
                                             "; not written"});
                continue;
            }
            PendingCueCells().push_back(cell);
        }
        tables::ApplyResult written = tables::Apply(now, memory, merged.patches);
        for (const std::string& line : written.log) std::fprintf(stderr, "%s\n", line.c_str());
        std::set<const tables::Schema*> schemas;
        for (const tables::Cell& cell : merged.cells) schemas.insert(cell.schema);
        const std::string waiting = PendingCueCells().empty()
                                        ? std::string()
                                        : "; " + std::to_string(PendingCueCells().size()) +
                                              " music cue cell(s) wait for oga_bgm.afs";
        std::fprintf(stderr, "[mods] tables: %zu cell(s) of %zu schema(s) written after the DOL load%s\n",
                     written.written, schemas.size(), waiting.c_str());
        result.tablePatches = std::move(merged.patches);
        std::vector<ReportLine> lines = std::move(merged.report);
        for (ReportLine& line : written.report) lines.push_back(std::move(line));
        AddBootLines(result, std::move(lines));
        if (!BootLogsDirectory().empty()) WriteReport(result, BootLogsDirectory());
    }
    ProbeTables("after the DOL load");
}

void ProbeTables(const char* moment) {
    const char* probe = std::getenv("OPGA_TEST_TABLE_PROBE");
    if (probe == nullptr || probe[0] == '\0') return;
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    const tables::Catalog& catalog = LiveCatalog();
    RuntimeGuestMemory guest;
    // Phase 4 step 2: "<schema>" and "table:<schema>" read the rows the game reads (a relocated table's copy),
    // "vanilla:<schema>" the table as the DOL loaded it, and "copies" compares every copy's vanilla rows with the table.
    const tables::RelocatedView relocated(guest, tables::LinkedLayout());
    std::string list = probe;
    size_t start = 0;
    while (start <= list.size()) {
        const size_t comma = std::min(list.find(',', start), list.size());
        std::string item = list.substr(start, comma - start);
        start = comma + 1;
        if (item.empty()) continue;
        if (item == "copies") {
            const tables::Layout* layout = tables::LinkedLayout();
            if (layout == nullptr) {
                std::fprintf(stderr, "[mods] table probe (%s) copies: no tables layout is linked\n", moment);
                continue;
            }
            uint32_t equal = 0;
            for (uint32_t i = 0; i < layout->count; ++i) {
                const tables::TableCopy& table = layout->tables[i];
                const std::vector<int64_t> rows = tables::RowsDifferingFromVanilla(table, guest);
                if (rows.empty()) {
                    ++equal;
                    continue;
                }
                std::string text;
                for (size_t r = 0; r < rows.size() && r < 16; ++r) {
                    text += (r ? ", " : "") + (rows[r] < 0 ? std::string("?") : std::to_string(rows[r]));
                }
                if (rows.size() > 16) text += ", ...";
                std::fprintf(stderr, "[mods] table probe (%s) copy %s differs from the vanilla table in %zu row(s): %s%s\n",
                             moment, table.name, rows.size(), text.c_str(), table.writable ? " (writable)" : "");
            }
            std::fprintf(stderr, "[mods] table probe (%s) copies: %u of %u equal to the vanilla rows\n", moment, equal,
                         layout->count);
            continue;
        }
        if (item == "words") {
            // Phase 4 step 4: every bound and end word as the game reads it.
            const tables::Words* words = tables::LinkedWords();
            if (words == nullptr) {
                std::fprintf(stderr, "[mods] table probe (%s) words: no words are linked\n", moment);
                continue;
            }
            for (uint32_t i = 0; i < words->boundCount; ++i) {
                const tables::BoundWord& bound = words->bounds[i];
                uint8_t bytes[4] = {};
                const bool ok = guest.Read(bound.word, bytes, 4);
                const uint32_t value = (uint32_t{bytes[0]} << 24) | (uint32_t{bytes[1]} << 16) | (uint32_t{bytes[2]} << 8) | bytes[3];
                std::fprintf(stderr, "[mods] table probe (%s) word 0x%08X %s %s/%s vanilla 0x%X = %s0x%X\n", moment, bound.at,
                             bound.key, bound.over == tables::BoundOver::Ids ? "ids" : "entries",
                             bound.body == tables::BoundBody::Order ? "order" : bound.body == tables::BoundBody::Read ? "read" : "write",
                             bound.vanilla, ok ? "" : "unreadable ", value);
            }
            continue;
        }
        if (item.rfind("flag:", 0) == 0) {
            // Phase 4 step 4: flag:<key>:<field>:<first>[-<last>], the bytes of a registry field's table.
            const std::string rest = item.substr(5);
            const size_t first = rest.find(':'), last = rest.rfind(':');
            const tables::FlagTable* table = first == std::string::npos || first == last
                                                 ? nullptr
                                                 : tables::FindFlagTable(rest.substr(0, first), rest.substr(first + 1, last - first - 1));
            char* end = nullptr;
            const std::string range = last == std::string::npos ? std::string() : rest.substr(last + 1);
            const unsigned long lo = std::strtoul(range.c_str(), &end, 0);
            unsigned long hi = lo;
            if (end != nullptr && *end == '-') hi = std::strtoul(end + 1, &end, 0);
            if (table == nullptr || range.empty() || end == nullptr || *end != '\0' || hi < lo || hi > 0xFF) {
                std::fprintf(stderr, "[mods] table probe (%s): '%s' is not flag:<key>:<field>:<first>[-<last>] of a flag table\n",
                             moment, item.c_str());
                continue;
            }
            for (unsigned long id = lo; id <= hi; ++id) {
                uint8_t byte = 0;
                const bool ok = guest.Read(table->address + static_cast<uint32_t>(id), &byte, 1);
                std::fprintf(stderr, "[mods] table probe (%s) flag %s.%s id 0x%02lX = %s%u\n", moment, table->key, table->field, id,
                             ok ? "" : "unreadable ", byte);
            }
            continue;
        }
        if (item.rfind("rows:", 0) == 0) {
            // Phase 4 step 3: raw rows of a copy, with the bytes at the vanilla row's address beside them.
            const std::string rest = item.substr(5);
            const size_t colon = rest.rfind(':');
            const tables::TableCopy* table = colon == std::string::npos ? nullptr : tables::FindCopy(rest.substr(0, colon));
            char* end = nullptr;
            const std::string range = colon == std::string::npos ? std::string() : rest.substr(colon + 1);
            const unsigned long first = std::strtoul(range.c_str(), &end, 0);
            unsigned long last = first;
            if (end != nullptr && *end == '-') last = std::strtoul(end + 1, &end, 0);
            if (table == nullptr || range.empty() || end == nullptr || *end != '\0' || last < first || last >= table->capacity) {
                std::fprintf(stderr, "[mods] table probe (%s): '%s' is not rows:<relocated table>:<first>[-<last>]\n", moment,
                             item.c_str());
                continue;
            }
            for (unsigned long row = first; row <= last; ++row) {
                std::vector<uint8_t> copy(table->stride), dol(table->stride);
                const bool copyOk = guest.Read(table->copy + static_cast<uint32_t>(row) * table->stride, copy.data(), copy.size());
                const bool dolOk = guest.Read(table->address + static_cast<uint32_t>(row) * table->stride, dol.data(), dol.size());
                const auto hex = [](const std::vector<uint8_t>& bytes, bool ok) {
                    if (!ok) return std::string("unreadable");
                    std::string text;
                    char digits[4];
                    for (const uint8_t byte : bytes) {
                        std::snprintf(digits, sizeof(digits), "%02X", byte);
                        text += digits;
                    }
                    return text;
                };
                std::fprintf(stderr, "[mods] table probe (%s) rows %s row 0x%02lX copy %s dol %s\n", moment, table->name, row,
                             hex(copy, copyOk).c_str(), hex(dol, dolOk).c_str());
            }
            continue;
        }
        std::string prefix;
        if (item.rfind("vanilla:", 0) == 0 || item.rfind("table:", 0) == 0) {
            prefix = item.substr(0, item.find(':') + 1);
            item = item.substr(prefix.size());
        }
        const tables::GuestMemory& memory =
            prefix == "vanilla:" ? static_cast<const tables::GuestMemory&>(guest) : relocated;
        const size_t colon = item.find(':');
        const std::string name = item.substr(0, colon);
        const std::string shown = prefix + name;
        const tables::Schema* schema = catalog.FindSchema(name);
        if (schema == nullptr || !schema->inGuestRam) {
            std::fprintf(stderr, "[mods] table probe (%s): no schema '%s' in guest RAM\n", moment, name.c_str());
            continue;
        }
        int64_t first = 0, last = static_cast<int64_t>(schema->rows) - 1;
        if (colon != std::string::npos) {
            char* end = nullptr;
            const long long row = std::strtoll(item.c_str() + colon + 1, &end, 0);
            // Phase 4 step 7: an extended row of a relocated schema too (its copy's row).
            if (end == item.c_str() + colon + 1 || *end != '\0' || !schema->HasRow(row)) {
                std::fprintf(stderr, "[mods] table probe (%s): '%s' is not a row of %s\n", moment, item.c_str(),
                             name.c_str());
                continue;
            }
            first = last = row;
        }
        for (int64_t row = first; row <= last; ++row) {
            for (const tables::Column& column : schema->columns) {
                const auto value = tables::ReadField(*schema, row, column, memory);
                std::fprintf(stderr, "[mods] table probe (%s) %s row %lld %s = %s\n", moment, shown.c_str(),
                             static_cast<long long>(row), column.name.c_str(),
                             value ? tables::FormatValue(column, *value).c_str() : "unreadable");
            }
        }
    }
    std::fflush(stderr);
}

}  // namespace mods
