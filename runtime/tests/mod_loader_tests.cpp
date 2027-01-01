// The mod loader core (runtime/src/mods/{version,manifest,loader}.cpp; docs/mod-system-phase1.md step 1): semver and
// requirements, mod.toml, discovery, the load plan's rules (design 5.4 / 5.5, phase 1 D2 and D3) and the set hash
// (D4), on mods folders the test writes under the temp directory.
#include "mods/file_layers.h"
#include "mods/loader.h"
#include "mods/manifest.h"
#include "mods/report.h"
#include "mods/version.h"

#include "test_temp_dir.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

// ---- semver and requirements ----

mods::Version V(const char* text) {
    const auto version = mods::ParseVersion(text);
    if (!version) {
        std::fprintf(stderr, "FAIL: '%s' does not parse as a version\n", text);
        ++g_failures;
        return {};
    }
    return *version;
}

bool Satisfies(const char* requirement, const char* version) {
    std::string error;
    const auto parsed = mods::ParseRequirement(requirement, &error);
    if (!parsed) {
        std::fprintf(stderr, "FAIL: requirement '%s' does not parse: %s\n", requirement, error.c_str());
        ++g_failures;
        return false;
    }
    return parsed->Satisfies(V(version));
}

void VersionParse() {
    const mods::Version full = V("1.2.3");
    Check(full.major == 1 && full.minor == 2 && full.patch == 3 && full.parts == 3, "1.2.3 parses");
    const mods::Version two = V("0.3");
    Check(two.major == 0 && two.minor == 3 && two.patch == 0 && two.parts == 2, "0.3 is 0.3.0 (two parts)");
    const mods::Version one = V("7");
    Check(one.major == 7 && one.minor == 0 && one.patch == 0 && one.parts == 1, "7 is 7.0.0 (one part)");
    const mods::Version pre = V("1.0.0-beta.11+build.5");
    Check(pre.prerelease == std::vector<std::string>{"beta", "11"} && pre.build == "build.5", "prerelease and build");
    Check(mods::FormatVersion(V("1.2")) == "1.2.0", "FormatVersion fills missing parts");
    Check(mods::FormatVersion(pre) == "1.0.0-beta.11", "FormatVersion keeps the prerelease, drops the build");
    for (const char* bad : {"", "1.", ".1", "1..2", "1.2.3.4", "01.2", "1.02", "a.b", "1.2.3-", "1.2.3-a..b",
                            "1.2.3-01", "1.2.3+", "1.2.x", " 1.2", "v1.2"}) {
        std::string error;
        Check(!mods::ParseVersion(bad, &error) && !error.empty(), std::string("'") + bad + "' is not a version");
    }
}

void VersionCompare() {
    // semver 2.0.0 section 11's example chain
    const char* chain[] = {"1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta", "1.0.0-beta.2",
                           "1.0.0-beta.11", "1.0.0-rc.1", "1.0.0"};
    for (size_t i = 0; i + 1 < std::size(chain); ++i) {
        Check(mods::CompareVersions(V(chain[i]), V(chain[i + 1])) < 0,
              std::string(chain[i]) + " < " + chain[i + 1]);
        Check(mods::CompareVersions(V(chain[i + 1]), V(chain[i])) > 0,
              std::string(chain[i + 1]) + " > " + chain[i]);
    }
    Check(mods::CompareVersions(V("1.2"), V("1.2.0")) == 0, "1.2 == 1.2.0");
    Check(mods::CompareVersions(V("1.0.0+a"), V("1.0.0+b")) == 0, "the build part is ignored");
    Check(mods::CompareVersions(V("1.10.0"), V("1.9.0")) > 0, "numbers compare numerically");
    Check(mods::CompareVersions(V("2.0.0"), V("1.99.99")) > 0, "major first");
}

void Requirements() {
    Check(Satisfies("*", "0.0.1") && Satisfies("*", "9.9.9-rc.1"), "* matches anything");
    Check(Satisfies(">=0.3", "0.3.0") && Satisfies(">=0.3", "1.0.0") && !Satisfies(">=0.3", "0.2.9"), ">=0.3");
    Check(Satisfies(">1.0", "1.0.1") && !Satisfies(">1.0", "1.0.0"), ">1.0");
    Check(Satisfies("<2", "1.99.0") && !Satisfies("<2", "2.0.0"), "<2");
    Check(Satisfies("<=2.1.0", "2.1.0") && !Satisfies("<=2.1.0", "2.1.1"), "<=2.1.0");
    Check(Satisfies("=1.2", "1.2.0") && !Satisfies("=1.2", "1.2.1"), "=1.2 is exactly 1.2.0");
    Check(Satisfies("1.2.3", "1.2.3") && !Satisfies("1.2.3", "1.2.4"), "a bare version is =");
    Check(Satisfies("^1.2.3", "1.9.0") && !Satisfies("^1.2.3", "2.0.0") && !Satisfies("^1.2.3", "1.2.2"), "^1.2.3");
    Check(!Satisfies("^1.2.3", "2.0.0-beta"), "^1.2.3 refuses 2.0.0-beta");
    Check(Satisfies("^0.2.3", "0.2.9") && !Satisfies("^0.2.3", "0.3.0"), "^0.2.3 is <0.3.0");
    Check(Satisfies("^0.0.3", "0.0.3") && !Satisfies("^0.0.3", "0.0.4"), "^0.0.3 is <0.0.4");
    Check(Satisfies("^1.2", "1.5.0") && !Satisfies("^1.2", "2.0.0"), "^1.2 is <2.0.0");
    Check(Satisfies("^0.0", "0.0.9") && !Satisfies("^0.0", "0.1.0"), "^0.0 is <0.1.0");
    Check(Satisfies("^0", "0.9.0") && !Satisfies("^0", "1.0.0"), "^0 is <1.0.0");
    Check(Satisfies("~1.2.3", "1.2.9") && !Satisfies("~1.2.3", "1.3.0") && !Satisfies("~1.2.3", "1.2.2"), "~1.2.3");
    Check(Satisfies("~1.2", "1.2.0") && !Satisfies("~1.2", "1.3.0"), "~1.2 is <1.3.0");
    Check(Satisfies("~1", "1.9.0") && !Satisfies("~1", "2.0.0"), "~1 is <2.0.0");
    Check(Satisfies(">= 1.0, < 2", "1.5.0") && !Satisfies(">= 1.0, < 2", "2.0.0") &&
              !Satisfies(">= 1.0, < 2", "0.9.0"),
          "a comma-separated AND, spaces allowed");
    Check(!Satisfies(">=1.0.0", "1.0.0-rc.1"), "a prerelease is below its release");
    for (const char* bad : {"", " ", ">=", ">=1.0,", ",1.0", "=>1.0", "!1.0", "1.0 || 2.0", ">=x"}) {
        std::string error;
        Check(!mods::ParseRequirement(bad, &error) && !error.empty(),
              std::string("'") + bad + "' is not a requirement");
    }
}

// ---- mods folders ----

fs::path g_base;
int g_caseCounter = 0;

// A fresh, empty mods root for one test.
fs::path NewRoot(const char* name) {
    const fs::path root = g_base / (std::to_string(++g_caseCounter) + "-" + name);
    test::RemoveTree(root);
    fs::create_directories(root);
    return root;
}

void WriteFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream << text;
}

std::string Manifest(const std::string& id, const std::string& version = "1.0.0", const std::string& extra = "",
                     const std::string& modExtra = "") {
    return "[mod]\nid = \"" + id + "\"\nname = \"" + id + "\"\nversion = \"" + version + "\"\napi = \"1\"\n" +
           modExtra + extra;
}

// mods/<folder>/mod.toml
void AddMod(const fs::path& root, const std::string& folder, const std::string& manifest) {
    WriteFile(root / folder / "mod.toml", manifest);
}

mods::Plan Load(const fs::path& root, const std::vector<std::string>& enabled,
                const std::vector<std::string>& bundled = {}) {
    return mods::Resolve(mods::Discover(root), enabled, bundled);
}

mods::ModState StateOf(const mods::Plan& plan, const std::string& id) {
    const mods::PlannedMod* mod = plan.Find(id);
    Check(mod != nullptr, "the plan lists " + id);
    return mod != nullptr ? mod->state : mods::ModState::New;
}

std::string ReasonOf(const mods::Plan& plan, const std::string& id) {
    const mods::PlannedMod* mod = plan.Find(id);
    return mod != nullptr ? mod->reason : "";
}

bool Has(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

bool ReportHas(const mods::Plan& plan, mods::ReportLine::Level level, const std::string& mod,
               const std::string& needle) {
    for (const auto& line : plan.report) {
        if (line.level == level && line.mod == mod && Has(line.text, needle)) return true;
    }
    return false;
}

size_t Count(const mods::Plan& plan, mods::ReportLine::Level level) {
    size_t count = 0;
    for (const auto& line : plan.report) count += line.level == level ? 1 : 0;
    return count;
}

void CheckError(const mods::Plan& plan, const std::string& id, const std::string& needle, const std::string& what) {
    Check(StateOf(plan, id) == mods::ModState::Error, what + ": " + id + " is an error");
    Check(Has(ReasonOf(plan, id), needle), what + ": the reason names it (" + ReasonOf(plan, id) + ")");
    Check(ReportHas(plan, mods::ReportLine::Level::Error, id, needle), what + ": the report has the error");
    Check(plan.order.empty() || plan.Find(id)->loadIndex < 0, what + ": not in the load order");
}

void CheckOff(const mods::Plan& plan, const std::string& id, const std::string& needle, const std::string& what) {
    Check(StateOf(plan, id) == mods::ModState::Off, what + ": " + id + " is off");
    Check(Has(ReasonOf(plan, id), needle), what + ": the reason names it (" + ReasonOf(plan, id) + ")");
    Check(ReportHas(plan, mods::ReportLine::Level::Error, id, needle), what + ": the report says why");
}

void GoodMod() {
    const fs::path root = NewRoot("good");
    AddMod(root, "gear-luffy",
           "[mod]\n"
           "id = \"gear-luffy\"\n"
           "name = \"Gear Luffy\"\n"
           "version = \"1.2.0\"\n"
           "authors = [\"a\", \"b\"]\n"
           "api = \"1\"\n"
           "description = \"Gears.\"\n"
           "\n[dependencies]\n\"core-ui-kit\" = \">=0.3\"\n"
           "\n[order]\nafter = [\"hd-textures\"]\nbefore = []\n"
           "\n[conflicts]\n\"other-luffy-mod\" = \"both replace Luffy's moveset\"\n"
           "\n[scripts]\nentry = \"scripts/main.luau\"\n"
           "\n[capabilities]\nscripts = true\nmemory_raw = false\nsave = true\ninput_host = false\n"
           "settings_write = true\ncard_errors = true\n");
    AddMod(root, "core-ui-kit", Manifest("core-ui-kit", "0.3.1"));
    const mods::Plan plan = Load(root, {"gear-luffy", "core-ui-kit"});
    Check(StateOf(plan, "gear-luffy") == mods::ModState::On, "good mod: on");
    Check(plan.order == std::vector<std::string>{"core-ui-kit", "gear-luffy"}, "good mod: its dependency loads first");
    Check(plan.AllEnabledLoaded(), "good mod: every enabled mod loaded");
    Check(Count(plan, mods::ReportLine::Level::Error) == 0 && Count(plan, mods::ReportLine::Level::Warning) == 0,
          "good mod: no error or warning");
    const mods::PlannedMod* mod = plan.Find("gear-luffy");
    if (mod == nullptr || !mod->manifest) return;
    const mods::Manifest& m = *mod->manifest;
    Check(m.name == "Gear Luffy" && m.versionText == "1.2.0" && m.version.minor == 2, "good mod: name and version");
    Check(m.authors == std::vector<std::string>{"a", "b"} && m.description == "Gears.", "good mod: authors");
    Check(m.api == "1" && m.apiMajor == 1 && m.game == "GOQEAF", "good mod: api, game defaults to GOQEAF");
    Check(m.dependencies.size() == 1 && m.dependencies[0].id == "core-ui-kit" &&
              m.dependencies[0].requirement.text == ">=0.3",
          "good mod: dependencies");
    Check(m.after == std::vector<std::string>{"hd-textures"} && m.before.empty(), "good mod: order");
    Check(m.conflicts.size() == 1 && m.conflicts[0].id == "other-luffy-mod" &&
              m.conflicts[0].reason == "both replace Luffy's moveset",
          "good mod: conflicts");
    Check(m.scriptEntry == "scripts/main.luau", "good mod: scripts.entry");
    Check(m.capabilities.scripts && !m.capabilities.memoryRaw && m.capabilities.save && !m.capabilities.inputHost &&
              m.capabilities.settingsWrite && m.capabilities.cardErrors,
          "good mod: capabilities");
    Check(mod->enabled && mod->loadIndex == 1, "good mod: enabled, second in the order");
    Check(plan.Find("core-ui-kit")->manifest->capabilities.scripts == false, "capabilities default to false");
}

void MissingRequiredKey() {
    const fs::path root = NewRoot("missing-key");
    AddMod(root, "no-version", "[mod]\nid = \"no-version\"\nname = \"x\"\napi = \"1\"\n");
    AddMod(root, "no-mod", "[order]\nafter = []\n");
    AddMod(root, "bad-type", "[mod]\nid = \"bad-type\"\nname = 5\nversion = \"1.0\"\napi = \"1\"\n");
    AddMod(root, "bad-toml", "[mod\nid = ");
    AddMod(root, "bad-version", Manifest("bad-version", "1.0.x"));
    AddMod(root, "bad-cap", Manifest("bad-cap", "1.0.0", "[capabilities]\nsave = \"yes\"\n"));
    AddMod(root, "bad-dep", Manifest("bad-dep", "1.0.0", "[dependencies]\nlib = \"=>1\"\n"));
    const mods::Plan plan = Load(root, {"no-version", "no-mod", "bad-type", "bad-toml"});
    CheckError(plan, "no-version", "mod.version: missing (required)", "missing version");
    Check(Has(ReasonOf(plan, "no-version"), "mod.toml"), "missing version: the reason names the file");
    CheckError(plan, "no-mod", "mod: missing the [mod] section", "missing [mod]");
    CheckError(plan, "bad-type", "mod.name: must be a string", "name of the wrong type");
    Check(Has(ReasonOf(plan, "bad-type"), "mod.toml:3:"), "wrong type: the reason names the line");
    CheckError(plan, "bad-toml", "not valid TOML", "not TOML");
    CheckError(plan, "bad-version", "mod.version", "a version that does not parse");
    CheckError(plan, "bad-cap", "capabilities.save: must be true or false", "a capability that is not a bool");
    CheckError(plan, "bad-dep", "dependencies.lib", "a requirement that does not parse");
    Check(!plan.AllEnabledLoaded(), "missing key: not every enabled mod loaded");

    const mods::ManifestResult direct = mods::ParseManifest("[mod]\nname = \"x\"\n", "mem/mod.toml");
    Check(!direct.Ok() && !direct.manifest && direct.errors.size() == 3, "ParseManifest: id, version, api missing");
    Check(!direct.errors.empty() && direct.errors[0].file == "mem/mod.toml" && direct.errors[0].key == "mod.id",
          "ParseManifest: the diagnostic names the file and the key");
}

void BadId() {
    const fs::path root = NewRoot("bad-id");
    AddMod(root, "Bad_Id", Manifest("Bad_Id"));
    AddMod(root, "empty", Manifest(""));
    const mods::Plan plan = Load(root, {"Bad_Id"});
    CheckError(plan, "Bad_Id", "is not [a-z0-9-]", "bad id");
    CheckError(plan, "empty", "is not [a-z0-9-]", "empty id");
    Check(mods::IsValidModId("gear-luffy-2") && !mods::IsValidModId("Gear") && !mods::IsValidModId("a_b") &&
              !mods::IsValidModId("") && !mods::IsValidModId("a.b"),
          "IsValidModId");
}

void IdFolderMismatch() {
    const fs::path root = NewRoot("mismatch");
    AddMod(root, "alpha", Manifest("beta"));
    const mods::Plan plan = Load(root, {"alpha", "beta"});
    CheckError(plan, "alpha", "is not named after mod.id 'beta'", "id/folder mismatch");
    Check(plan.Find("beta") == nullptr, "mismatch: the plan names the mod by its folder");
    Check(ReportHas(plan, mods::ReportLine::Level::Error, "beta", "not in the mods folder"),
          "mismatch: the enabled id 'beta' names no folder");
}

void ReservedId() {
    const fs::path root = NewRoot("reserved");
    for (const char* id : mods::kReservedModIds) AddMod(root, id, Manifest(id));
    const mods::Plan plan = Load(root, {"runtime", "opga"});
    for (const char* id : mods::kReservedModIds) CheckError(plan, id, "is a reserved word", "reserved id");
}

void BundledIdClash() {
    const fs::path root = NewRoot("bundled");
    AddMod(root, "cheats-menu", Manifest("cheats-menu"));
    AddMod(root, "fine", Manifest("fine", "1.0.0", "[dependencies]\n\"quick-start\" = \"*\"\n"));
    const mods::Plan plan = Load(root, {"cheats-menu", "fine", "quick-start"}, {"cheats-menu", "quick-start"});
    CheckError(plan, "cheats-menu", "is the id of a bundled mod", "bundled-id clash");
    CheckOff(plan, "fine", "is a bundled mod", "a dependency on a bundled mod");
    Check(ReportHas(plan, mods::ReportLine::Level::Warning, "quick-start", "names the bundled mod"),
          "an enabled bundled id is a warning");
}

void DuplicateId() {
    const fs::path root = NewRoot("duplicate");
    AddMod(root, "dup", Manifest("dup"));
    AddMod(root, "dup-copy", Manifest("dup"));
    const mods::Plan plan = Load(root, {"dup", "dup-copy"});
    CheckError(plan, "dup", "declared by more than one folder: dup, dup-copy", "duplicate id");
    CheckError(plan, "dup-copy", "declared by more than one folder: dup, dup-copy", "duplicate id (copy)");
    Check(plan.order.empty(), "duplicate id: nothing loads");
    const mods::Plan twice = Load(root, {"dup", "dup"});
    Check(twice.requested == std::vector<std::string>{"dup"} &&
              ReportHas(twice, mods::ReportLine::Level::Warning, "dup", "more than once"),
          "an id listed twice in [mods] enabled counts once, with a warning");
}

void ApiMajor() {
    const fs::path root = NewRoot("api");
    AddMod(root, "api-two", "[mod]\nid = \"api-two\"\nname = \"x\"\nversion = \"1.0.0\"\napi = \"2\"\n");
    AddMod(root, "api-zero", "[mod]\nid = \"api-zero\"\nname = \"x\"\nversion = \"1.0.0\"\napi = \"0.9\"\n");
    AddMod(root, "api-int", "[mod]\nid = \"api-int\"\nname = \"x\"\nversion = \"1.0.0\"\napi = 1\n");
    AddMod(root, "api-minor", "[mod]\nid = \"api-minor\"\nname = \"x\"\nversion = \"1.0.0\"\napi = \"1.4\"\n");
    const mods::Plan plan = Load(root, {"api-two", "api-zero", "api-int", "api-minor"});
    CheckError(plan, "api-two", "needs mod API 2", "api major 2");
    CheckError(plan, "api-zero", "needs mod API 0", "api major 0");
    Check(StateOf(plan, "api-int") == mods::ModState::On, "api = 1 (an integer) is accepted");
    Check(StateOf(plan, "api-minor") == mods::ModState::On, "api = \"1.4\" has major 1");
}

void WrongGame() {
    const fs::path root = NewRoot("game");
    AddMod(root, "pal", Manifest("pal", "1.0.0", "", "game = \"GOQPAF\"\n"));
    AddMod(root, "ntsc", Manifest("ntsc", "1.0.0", "", "game = \"GOQEAF\"\n"));
    const mods::Plan plan = Load(root, {"pal", "ntsc"});
    CheckError(plan, "pal", "mod.game 'GOQPAF' is not GOQEAF", "wrong game");
    Check(StateOf(plan, "ntsc") == mods::ModState::On, "game = GOQEAF is accepted");
}

// Phase 3 step 4 (F8): [scripts] entry needs capabilities.scripts, and the entry is a module inside scripts/.
void ScriptEntryRules() {
    const fs::path root = NewRoot("script-entry");
    const std::string scripts = "[scripts]\nentry = \"scripts/main.luau\"\n";
    AddMod(root, "no-cap", Manifest("no-cap", "1.0.0", scripts));
    AddMod(root, "cap", Manifest("cap", "1.0.0", scripts + "[capabilities]\nscripts = true\n"));
    AddMod(root, "cap-only", Manifest("cap-only", "1.0.0", "[capabilities]\nscripts = true\n"));
    AddMod(root, "sub", Manifest("sub", "1.0.0", "[scripts]\nentry = \"scripts/lib/start.lua\"\n[capabilities]\nscripts = true\n"));
    int index = 0;
    std::vector<std::string> bad;
    for (const char* entry : {"main.luau", "scripts/../main.luau", "scripts/./main.luau", "scripts//main.luau",
                              "scripts\\\\main.luau", "scripts/main.txt", "/scripts/main.luau", "C:/scripts/main.luau",
                              "scripts/"}) {
        const std::string id = "bad-entry-" + std::to_string(index++);
        AddMod(root, id, Manifest(id, "1.0.0", std::string("[scripts]\nentry = \"") + entry +
                                              "\"\n[capabilities]\nscripts = true\n"));
        bad.push_back(id);
    }
    std::vector<std::string> enabled = {"no-cap", "cap", "cap-only", "sub"};
    enabled.insert(enabled.end(), bad.begin(), bad.end());
    const mods::Plan plan = Load(root, enabled);
    CheckError(plan, "no-cap", "scripts.entry needs capabilities.scripts = true", "an entry without the capability");
    Check(StateOf(plan, "cap") == mods::ModState::On, "an entry with capabilities.scripts is on");
    Check(StateOf(plan, "cap-only") == mods::ModState::On, "capabilities.scripts without an entry is on");
    Check(StateOf(plan, "sub") == mods::ModState::On, "an entry in a sub-folder of scripts/ is on");
    for (const std::string& id : bad) CheckError(plan, id, "is not a .luau or .lua file inside scripts/", id + ": a bad entry path");
    Check(mods::IsScriptEntryPath("scripts/main.luau") && !mods::IsScriptEntryPath("scripts/main.luau/"),
          "IsScriptEntryPath");
}

void UnknownKeyWarning() {
    const fs::path root = NewRoot("unknown");
    AddMod(root, "extra", Manifest("extra", "1.0.0",
                                   "[extras]\nfoo = 1\n[capabilities]\nteleport = true\n[order]\nsideways = []\n"
                                   "[scripts]\nlanguage = \"luau\"\n",
                                   "colour = \"red\"\n"));
    const mods::Plan plan = Load(root, {"extra"});
    Check(StateOf(plan, "extra") == mods::ModState::On, "unknown keys: the mod still loads");
    Check(ReportHas(plan, mods::ReportLine::Level::Warning, "extra", "mod.colour: unknown key"), "unknown [mod] key");
    Check(ReportHas(plan, mods::ReportLine::Level::Warning, "extra", "unknown section [extras]"), "unknown section");
    Check(ReportHas(plan, mods::ReportLine::Level::Warning, "extra", "capabilities.teleport: unknown capability"),
          "unknown capability");
    Check(ReportHas(plan, mods::ReportLine::Level::Warning, "extra", "order.sideways: unknown key"),
          "unknown order key");
    Check(ReportHas(plan, mods::ReportLine::Level::Warning, "extra", "scripts.language: unknown key"),
          "unknown scripts key");
    Check(Count(plan, mods::ReportLine::Level::Error) == 0, "unknown keys: no error");
}

void MissingDependency() {
    const fs::path root = NewRoot("missing-dep");
    AddMod(root, "app", Manifest("app", "1.0.0", "[dependencies]\nlib = \">=1\"\n"));
    const mods::Plan plan = Load(root, {"app"});
    CheckOff(plan, "app", "missing dependency 'lib' (>=1)", "missing dependency");
    Check(plan.order.empty() && !plan.AllEnabledLoaded(), "missing dependency: nothing loads");
}

void UnsatisfiedVersion() {
    const fs::path root = NewRoot("dep-version");
    AddMod(root, "lib", Manifest("lib", "0.2.0"));
    AddMod(root, "app", Manifest("app", "1.0.0", "[dependencies]\nlib = \">=0.3\"\n"));
    AddMod(root, "app-ok", Manifest("app-ok", "1.0.0", "[dependencies]\nlib = \"^0.2\"\n"));
    const mods::Plan plan = Load(root, {"lib", "app", "app-ok"});
    CheckOff(plan, "app", "needs 'lib' >=0.3, found 0.2.0", "unsatisfied version");
    Check(StateOf(plan, "lib") == mods::ModState::On && StateOf(plan, "app-ok") == mods::ModState::On,
          "unsatisfied version: the library and a satisfied dependent load");
    Check(plan.order == std::vector<std::string>{"lib", "app-ok"}, "unsatisfied version: order");
}

void DependencyOff() {
    const fs::path root = NewRoot("dep-off");
    AddMod(root, "lib", Manifest("lib"));
    AddMod(root, "broken", Manifest("broken", "1.0.0", "", "game = \"GOQJAF\"\n"));
    AddMod(root, "app", Manifest("app", "1.0.0", "[dependencies]\nlib = \"*\"\n"));
    AddMod(root, "app2", Manifest("app2", "1.0.0", "[dependencies]\nbroken = \"*\"\n"));
    const mods::Plan plan = Load(root, {"app", "app2"});
    Check(StateOf(plan, "lib") == mods::ModState::New, "dependency off: lib is not enabled");
    CheckOff(plan, "app", "dependency 'lib' is not enabled", "dependency not enabled");
    CheckOff(plan, "app2", "dependency 'broken' has an error", "dependency with an error");
}

void TransitiveChain() {
    const fs::path root = NewRoot("chain");
    AddMod(root, "a", Manifest("a", "1.0.0", "[dependencies]\nb = \"*\"\n"));
    AddMod(root, "b", Manifest("b", "1.0.0", "[dependencies]\nc = \"*\"\n"));
    AddMod(root, "c", Manifest("c", "1.0.0", "[dependencies]\nd = \"*\"\n"));
    AddMod(root, "e", Manifest("e"));
    const mods::Plan plan = Load(root, {"a", "b", "c", "e"});
    CheckOff(plan, "c", "missing dependency 'd'", "chain: c");
    CheckOff(plan, "b", "dependency 'c' is off", "chain: b");
    CheckOff(plan, "a", "dependency 'b' is off", "chain: a");
    Check(plan.order == std::vector<std::string>{"e"}, "chain: only the independent mod loads");

    // with d present the chain loads, deepest first, whatever the user order
    AddMod(root, "d", Manifest("d"));
    const mods::Plan fixed = Load(root, {"a", "b", "c", "d", "e"});
    Check(fixed.order == std::vector<std::string>{"d", "c", "b", "a", "e"}, "chain: dependencies first");
}

void ConflictPair() {
    const fs::path root = NewRoot("conflict");
    AddMod(root, "x", Manifest("x", "1.0.0", "[conflicts]\ny = \"both replace Luffy\"\n"));
    AddMod(root, "y", Manifest("y"));
    AddMod(root, "z", Manifest("z", "1.0.0", "[dependencies]\ny = \"*\"\n"));
    const mods::Plan plan = Load(root, {"x", "y", "z"});
    CheckOff(plan, "x", "conflicts with 'y': both replace Luffy", "conflict: x");
    CheckOff(plan, "y", "conflicts with 'x' (declared by 'x'): both replace Luffy", "conflict: y");
    CheckOff(plan, "z", "dependency 'y' is off", "conflict: a dependent of y");
    const mods::Plan one = Load(root, {"x"});
    Check(StateOf(one, "x") == mods::ModState::On && StateOf(one, "y") == mods::ModState::New,
          "conflict: with only one enabled it loads");
}

void AfterBefore() {
    const fs::path root = NewRoot("after-before");
    AddMod(root, "a", Manifest("a", "1.0.0", "[order]\nafter = [\"not-installed\"]\n"));
    AddMod(root, "b", Manifest("b", "1.0.0", "[order]\nafter = [\"c\"]\n"));
    AddMod(root, "c", Manifest("c", "1.0.0", "[order]\nbefore = [\"a\"]\n"));
    AddMod(root, "d", Manifest("d", "1.0.0", "[order]\nbefore = [\"a\"]\nafter = [\"d\"]\n"));
    const mods::Plan plan = Load(root, {"a", "b", "c"});
    Check(plan.order == std::vector<std::string>{"c", "a", "b"}, "after/before: c before a, b after c");
    Check(plan.AllEnabledLoaded() && Count(plan, mods::ReportLine::Level::Error) == 0,
          "after/before: an absent mod in after is not an error");
    const mods::Plan withD = Load(root, {"a", "b", "c", "d"});
    Check(withD.order == std::vector<std::string>{"c", "b", "d", "a"},
          "after/before: d before a; among the ready mods the user order picks");
    Check(ReportHas(withD, mods::ReportLine::Level::Warning, "d", "order.after names the mod itself"),
          "after/before: a self reference is a warning");
    const mods::Plan withoutC = Load(root, {"b", "a"});
    Check(withoutC.order == std::vector<std::string>{"b", "a"}, "after/before: soft, only when both are on");
}

void UserOrderTieBreak() {
    const fs::path root = NewRoot("user-order");
    AddMod(root, "a", Manifest("a"));
    AddMod(root, "b", Manifest("b"));
    AddMod(root, "c", Manifest("c"));
    Check(Load(root, {"c", "a", "b"}).order == std::vector<std::string>{"c", "a", "b"}, "user order c, a, b");
    Check(Load(root, {"b", "c", "a"}).order == std::vector<std::string>{"b", "c", "a"}, "user order b, c, a");
    AddMod(root, "app", Manifest("app", "1.0.0", "[dependencies]\nlib = \"*\"\n"));
    AddMod(root, "lib", Manifest("lib"));
    const mods::Plan plan = Load(root, {"app", "a", "lib", "b"});
    Check(plan.order == std::vector<std::string>{"a", "lib", "app", "b"},
          "user order: a dependency moves its dependent after it; the rest keep the user order");
    const mods::Plan again = Load(root, {"app", "a", "lib", "b"});
    Check(again.order == plan.order, "user order: the sort is deterministic");
}

void Cycle() {
    const fs::path root = NewRoot("cycle");
    AddMod(root, "p", Manifest("p", "1.0.0", "[dependencies]\nq = \"*\"\n"));
    AddMod(root, "q", Manifest("q", "1.0.0", "[dependencies]\np = \"*\"\n"));
    AddMod(root, "r", Manifest("r", "1.0.0", "[dependencies]\np = \"*\"\n"));
    AddMod(root, "s", Manifest("s", "1.0.0", "[order]\nafter = [\"t\"]\n"));
    AddMod(root, "t", Manifest("t", "1.0.0", "[order]\nafter = [\"s\"]\n"));
    AddMod(root, "self", Manifest("self", "1.0.0", "[dependencies]\nself = \"*\"\n"));
    AddMod(root, "free", Manifest("free"));
    const mods::Plan plan = Load(root, {"p", "q", "r", "s", "t", "self", "free"});
    CheckOff(plan, "p", "load-order cycle: p, q", "dependency cycle: p");
    CheckOff(plan, "q", "load-order cycle: p, q", "dependency cycle: q");
    CheckOff(plan, "r", "dependency 'p' is off", "dependency cycle: a dependent");
    CheckOff(plan, "s", "load-order cycle: s, t", "after cycle: s");
    CheckOff(plan, "t", "load-order cycle: s, t", "after cycle: t");
    CheckOff(plan, "self", "load-order cycle: self", "a self dependency");
    Check(plan.order == std::vector<std::string>{"free"}, "cycle: the rest loads");
}

void ArchiveListed() {
    const fs::path root = NewRoot("archive");
    WriteFile(root / "pack.opgamod", "PK\x03\x04");
    WriteFile(root / "loud.OPGAMOD", "PK\x03\x04");
    WriteFile(root / "readme.txt", "not a mod");
    fs::create_directories(root / "no-manifest" / "files");
    AddMod(root, "real", Manifest("real"));
    const mods::Discovery found = mods::Discover(root);
    Check(found.mods.size() == 3, "archive: discovery lists two archives and one folder");
    const mods::Plan plan = mods::Resolve(found, {"real", "pack"}, {});
    const mods::PlannedMod* pack = plan.Find("pack");
    Check(pack != nullptr && pack->kind == mods::FoundMod::Kind::Archive && pack->state == mods::ModState::Error &&
              Has(pack->reason, "archive mods are not supported yet"),
          "archive: listed, not loaded");
    Check(plan.Find("loud") != nullptr && plan.Find("loud")->kind == mods::FoundMod::Kind::Archive,
          "archive: the extension is matched without case");
    Check(ReportHas(plan, mods::ReportLine::Level::Error, "pack", "not supported yet") &&
              ReportHas(plan, mods::ReportLine::Level::Warning, "loud", "not supported yet"),
          "archive: the report lists it (an error when it is enabled)");
    Check(plan.order == std::vector<std::string>{"real"} && !plan.AllEnabledLoaded(), "archive: only the folder loads");
    Check(ReportHas(plan, mods::ReportLine::Level::Note, "", "no-manifest has no mod.toml"),
          "a folder without mod.toml is a note");
    Check(plan.Find("no-manifest") == nullptr && plan.Find("readme") == nullptr, "other entries are not mods");

    const mods::Plan missing = Load(root / "absent", {});
    Check(missing.mods.empty() && ReportHas(missing, mods::ReportLine::Level::Note, "", "does not exist"),
          "a missing mods root is an empty plan with a note");
}

// A folder and an archive of one name: the folder is the mod, the archive is ignored with a warning, and the plan has
// one entry for the id (phase 1 step 2, from the step 1 review).
void FolderBeatsArchive() {
    const fs::path root = NewRoot("folder-archive");
    AddMod(root, "twin", Manifest("twin"));
    WriteFile(root / "twin.opgamod", "PK\x03\x04");
    const mods::Discovery found = mods::Discover(root);
    Check(found.mods.size() == 2, "folder and archive: discovery lists both");
    const mods::Plan plan = mods::Resolve(found, {"twin"}, {});
    size_t entries = 0;
    for (const auto& mod : plan.mods) entries += mod.id == "twin" ? 1 : 0;
    Check(entries == 1, "folder and archive: one plan entry for the id");
    const mods::PlannedMod* twin = plan.Find("twin");
    Check(twin != nullptr && twin->kind == mods::FoundMod::Kind::Folder && twin->state == mods::ModState::On,
          "folder and archive: the folder is the mod, and it is on");
    Check(ReportHas(plan, mods::ReportLine::Level::Warning, "twin", "twin.opgamod is ignored"),
          "folder and archive: the archive is a warning");
    Check(plan.AllEnabledLoaded() && plan.order == std::vector<std::string>{"twin"}, "folder and archive: it loads");
}

void NewMod() {
    const fs::path root = NewRoot("new");
    AddMod(root, "old", Manifest("old"));
    AddMod(root, "fresh", Manifest("fresh"));
    const mods::Plan plan = Load(root, {"old", "gone"});
    Check(StateOf(plan, "fresh") == mods::ModState::New && !plan.Find("fresh")->enabled, "new: not listed is new");
    Check(ReportHas(plan, mods::ReportLine::Level::Note, "fresh", "new mod"), "new: the report notes it");
    Check(StateOf(plan, "old") == mods::ModState::On, "new: the listed mod is on");
    Check(ReportHas(plan, mods::ReportLine::Level::Error, "gone", "not in the mods folder") && !plan.AllEnabledLoaded(),
          "an enabled id with no folder is an error");
    Check(Load(root, {}).order.empty(), "nothing enabled: nothing loads");
    Check(std::string(mods::ModStateName(mods::ModState::New)) == "new" &&
              std::string(mods::ReportLevelName(mods::ReportLine::Level::Warning)) == "warning",
          "state and level names");
}

void SetHash() {
    const fs::path root = NewRoot("set-hash");
    AddMod(root, "a", Manifest("a"));
    AddMod(root, "b", Manifest("b"));
    WriteFile(root / "a" / "files" / "movie" / "oga2op.sfd", "0123456789");
    WriteFile(root / "b" / "textures" / "tex1_8x8_x.png", "png");
    Check(mods::SetHash(Load(root, {})).empty(), "set hash: no mod on, no hash");
    const std::string first = mods::SetHash(Load(root, {"a", "b"}));
    Check(first.size() == 16 && first.find_first_not_of("0123456789abcdef") == std::string::npos,
          "set hash: 16 hex digits (" + first + ")");
    Check(mods::SetHash(Load(root, {"a", "b"})) == first, "set hash: stable across runs");
    Check(mods::SetHash(Load(root, {"b", "a"})) != first, "set hash: changes with the order");
    Check(mods::SetHash(Load(root, {"a"})) != first, "set hash: changes with the set");

    const fs::path file = root / "a" / "files" / "movie" / "oga2op.sfd";
    const auto time = fs::last_write_time(file);
    WriteFile(file, "0123456789A");
    fs::last_write_time(file, time);
    const std::string bigger = mods::SetHash(Load(root, {"a", "b"}));
    Check(bigger != first, "set hash: changes with a file's size");
    WriteFile(file, "0123456789");
    fs::last_write_time(file, time);
    Check(mods::SetHash(Load(root, {"a", "b"})) == first, "set hash: back to the same size and time, the same hash");
    fs::last_write_time(file, time + std::chrono::seconds(10));
    Check(mods::SetHash(Load(root, {"a", "b"})) != first, "set hash: changes with a file's time");
    fs::last_write_time(file, time);

    const fs::path manifest = root / "b" / "mod.toml";
    const auto manifestTime = fs::last_write_time(manifest);
    WriteFile(manifest, Manifest("b") + "description = \"x\"\n");
    fs::last_write_time(manifest, manifestTime);
    Check(mods::SetHash(Load(root, {"a", "b"})) != first, "set hash: changes with the bytes of mod.toml");
    WriteFile(manifest, Manifest("b"));
    fs::last_write_time(manifest, manifestTime);
    Check(mods::SetHash(Load(root, {"a", "b"})) == first, "set hash: same mod.toml, same hash");
    Check(mods::SetHash(Load(root, {"a", "b", "absent"})) == first, "set hash: only mods that are on count");
}

// ---- step 2: the boot plan, the set cache and the report ----

void BootPlanDisabledList() {
    const fs::path root = NewRoot("boot-plan");
    AddMod(root, "user-mod", Manifest("user-mod"));
    const mods::BootResult result =
        mods::PlanUserMods(root, {"user-mod"}, {"cheats-menu", "user-mod", "user-mod", "nobody"}, {"cheats-menu"});
    Check(result.bundledDisabled == std::vector<std::string>{"cheats-menu", "nobody"},
          "boot plan: a user mod id leaves the bundled disabled list");
    size_t warnings = 0;
    for (const auto& line : result.plan.report) {
        warnings += line.level == mods::ReportLine::Level::Warning && line.mod == "user-mod" &&
                            Has(line.text, "names the user mod")
                        ? 1
                        : 0;
    }
    Check(warnings == 1, "boot plan: one warning for a user mod in the disabled list");
    Check(result.Ordered().size() == 1 && result.AllEnabledLoaded(), "boot plan: the user mod still loads");
    Check(result.setHash == mods::SetHash(result.plan) && result.setHash.size() == 16, "boot plan: the set hash");
    Check(result.modsRoot == root, "boot plan: the mods root");
}

fs::path SetFolder(const fs::path& cache, const std::string& name, int ageSeconds) {
    const fs::path file = cache / name / mods::kSetFileName;
    WriteFile(file, "hash = \"" + name + "\"\n");
    fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::seconds(ageSeconds));
    return cache / name;
}

void SetCache() {
    const fs::path root = NewRoot("set-cache-mods");
    AddMod(root, "a", Manifest("a", "1.2.0"));
    AddMod(root, "b", Manifest("b", "0.1.0-beta"));
    const fs::path cache = g_base / "set-cache" / "Cache" / "mods";
    test::RemoveTree(cache.parent_path());

    const mods::Plan none = Load(root, {});
    const mods::SetCacheResult empty = mods::UpdateSetCache(cache, none, mods::SetHash(none));
    Check(empty.directory.empty() && !fs::exists(cache), "set cache: no mod on, no folder");

    const mods::Plan plan = Load(root, {"b", "a"});
    const std::string hash = mods::SetHash(plan);
    const fs::path old1 = SetFolder(cache, "1111111111111111", 100);
    const fs::path old2 = SetFolder(cache, "2222222222222222", 200);
    const fs::path old3 = SetFolder(cache, "3333333333333333", 300);
    const fs::path bare = cache / "4444444444444444";
    fs::create_directories(bare);  // no set.toml: the oldest
    const fs::path other = cache / "not-a-set";
    fs::create_directories(other);
    const mods::SetCacheResult first = mods::UpdateSetCache(cache, plan, hash);
    Check(first.directory == cache / hash && fs::is_regular_file(cache / hash / mods::kSetFileName),
          "set cache: the current set has its folder and set.toml");
    Check(fs::exists(old1) && fs::exists(old2) && !fs::exists(old3) && !fs::exists(bare),
          "set cache: the two most recently used other sets stay, the rest go");
    Check(first.removed.size() == 2 && first.errors.empty(), "set cache: two folders deleted, no error");
    Check(fs::exists(other), "set cache: a folder not named like a set hash is left alone");
    std::string text;
    if (std::ifstream stream(cache / hash / mods::kSetFileName, std::ios::binary); stream) {
        text.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }
    Check(Has(text, "hash = \"" + hash + "\"") && text.find("id = \"b\"") < text.find("id = \"a\"") &&
              Has(text, "version = \"0.1.0-beta\"") && Has(text, "version = \"1.2.0\""),
          "set cache: set.toml holds the ordered ids and versions");

    // The current set is touched at every boot: after the next boot with another set it is the newest of the others.
    fs::last_write_time(cache / hash / mods::kSetFileName, fs::file_time_type::clock::now() - std::chrono::hours(1));
    mods::UpdateSetCache(cache, plan, hash);
    Check(fs::last_write_time(cache / hash / mods::kSetFileName) >
              fs::file_time_type::clock::now() - std::chrono::minutes(1),
          "set cache: the current set.toml is touched");
    const mods::Plan onlyA = Load(root, {"a"});
    const std::string hashA = mods::SetHash(onlyA);
    mods::UpdateSetCache(cache, onlyA, hashA);
    Check(fs::exists(cache / hashA) && fs::exists(cache / hash) && fs::exists(old1) && !fs::exists(old2),
          "set cache: a new set keeps the previous one and the most recent other");
    test::RemoveTree(cache.parent_path());
}

void Report() {
    const fs::path root = NewRoot("report");
    AddMod(root, "good-mod", Manifest("good-mod", "1.0.0"));
    AddMod(root, "needs", Manifest("needs", "2.0.0", "\n[dependencies]\n\"absent\" = \">=1\"\n"));
    AddMod(root, "fresh", Manifest("fresh"));
    WriteFile(root / "pack.opgamod", "PK");
    mods::BootResult result = mods::PlanUserMods(root, {"good-mod", "needs", "gone"}, {}, {"cheats-menu"});
    result.bundled = {{"cheats-menu", "Cheats | menu", true}, {"credits-skip", "Credits skip", false}};
    result.setDirectory = g_base / "Cache" / "mods" / result.setHash;
    const std::string text = mods::RenderReport(result);
    Check(Has(text, "# Mod report") && Has(text, "- Set hash: `" + result.setHash + "`"),
          "report: title and set hash");
    Check(Has(text, "- Mods root: `"), "report: mods root");
    Check(Has(text, "| `cheats-menu` | Cheats \\| menu | on |") && Has(text, "| `credits-skip` | Credits skip | off |"),
          "report: bundled mods on and off, a | escaped");
    Check(Has(text, "| `good-mod` | good-mod | 1.0.0 | on |") && Has(text, "| `fresh` | fresh | 1.0.0 | new |") &&
              Has(text, "| `needs` | needs | 2.0.0 | off | missing dependency"),
          "report: user mods with state, version and reason");
    Check(Has(text, "| `pack` | pack.opgamod |  | error | archive mods are not supported yet"),
          "report: the archive is listed");
    Check(Has(text, "Enabled, but not in the mods folder: `gone`."), "report: an enabled id with no folder");
    Check(Has(text, "## Load order\n\n1. `good-mod` 1.0.0 - `"), "report: the load order");
    Check(Has(text, "## File overrides\n\nNone.\n"), "report: no file overrides yet");
    Check(Has(text, "- **error** `gone`: [mods] enabled names") && Has(text, "- **warning** `pack`: pack.opgamod"),
          "report: errors and warnings");
    Check(Has(text, "## Notes\n\n") && Has(text, "- `fresh`: new mod"), "report: notes");
    Check(Has(text, "- Result: 2 of 3 enabled user mods did not load"), "report: the result line");
    Check(mods::RenderReport(result) == text, "report: the same input renders the same text");

    result.fileOverrides = {{"/opening.bnr", "good-mod", "vanilla"}, {"/new.bin", "good-mod", ""}};
    const std::string withFiles = mods::RenderReport(result);
    Check(Has(withFiles, "| `/opening.bnr` | `good-mod` | the disc's file |") &&
              Has(withFiles, "| `/new.bin` | `good-mod` | nothing (a new file) |"),
          "report: file overrides");

    const fs::path logs = g_base / "report-logs" / "Logs";
    test::RemoveTree(logs.parent_path());
    Check(mods::WriteReport(result, logs) && result.reportPath == logs / mods::kReportFileName &&
              fs::is_regular_file(result.reportPath),
          "report: written to Logs/mods-report.md");
    const auto summary = mods::SummaryLines(result);
    Check(!summary.empty() && Has(summary.front(), "1 on (good-mod), 1 new, 1 off, 1 error") &&
              Has(summary.back(), "[mods] report "),
          "report: the stderr summary");

    const mods::BootResult nothing = mods::PlanUserMods(root / "absent", {}, {}, {});
    const std::string empty = mods::RenderReport(nothing);
    Check(Has(empty, "- Set hash: none (no user mod is on)") && Has(empty, "No mod in the mods folder.") &&
              Has(empty, "- Result: no user mod is enabled") && Has(empty, "No user mod is on.") && nothing.AllEnabledLoaded(),
          "report: nothing enabled");
    test::RemoveTree(logs.parent_path());
}

// ---- the report's Mod RAM section (phase 3 steps 1 and 2) ----

void ReportModRam() {
    Check(Has(mods::RenderReport(mods::BootResult{}), "## Mod RAM\n\nNone.\n"), "report: no mod RAM");

    mods::BootResult thunksOnly;
    thunksOnly.thunks.push_back({0, 0x81FFC000u, "runtime:thunk-test", "task-update hook 0x80399570", "game"});
    thunksOnly.thunks.push_back({1, 0x81FFC004u, "runtime:thunk-test", "after the boot", "game"});
    thunksOnly.thunks.push_back({7, 0x81FFC01Cu, "stage-mod", "stage hook 3", "job"});
    const std::string text = mods::RenderReport(thunksOnly);
    Check(Has(text, "## Mod RAM\n\n### Thunks\n\n| Thunk | Address | Owner | Name | Thread |\n| --- | --- | --- | --- | --- |\n"
                    "| 0 | `0x81FFC000` | `runtime:thunk-test` | task-update hook 0x80399570 | game |\n"),
          "report: a thunk row");
    Check(Has(text, "| 7 | `0x81FFC01C` | `stage-mod` | stage hook 3 | job |\n"), "report: a job-thread thunk");
    Check(Has(text, "| Owner | Thunks |\n| --- | --- |\n| `runtime:thunk-test` | 2 |\n| `stage-mod` | 1 |\n"),
          "report: thunks per owner");
    Check(Has(text, "\n3 of 4096 thunks taken.\n"), "report: thunks taken");
    Check(!Has(text, "| Address | Size | Owner | What |"), "report: no arena table without arena blocks");

    mods::BootResult both = thunksOnly;
    both.modRam.push_back({0x81800000u, 0x1000u, "adventure-autosave", "\"Saving\" texture"});
    const std::string bothText = mods::RenderReport(both);
    const size_t arena = bothText.find("| `0x81800000` | 0x1000 | `adventure-autosave` |");
    const size_t thunks = bothText.find("### Thunks");
    Check(arena != std::string::npos && thunks != std::string::npos && arena < thunks &&
              Has(bothText, "0x1000 of 0x7FC000 bytes of the arena used.\n\n### Thunks"),
          "report: the arena blocks, then the thunks");
}

// ---- the report's Scripts section (phase 3 step 4) ----

void ReportScripts() {
    Check(Has(mods::RenderReport(mods::BootResult{}), "## Scripts\n\nNo user mod that is on has scripts.\n"),
          "report: no scripts");
    mods::BootResult result;
    result.plan.requested = {"good", "bad"};
    mods::PlannedMod good, bad;
    good.id = "good";
    bad.id = "bad";
    good.state = bad.state = mods::ModState::On;
    result.plan.mods = {bad, good};
    result.plan.order = {"good", "bad"};
    mods::ScriptRow running;
    running.mod = "good";
    running.entry = "scripts/main.luau";
    running.modules = {"scripts/main.luau", "scripts/util.luau"};
    running.memoryBytes = 400 * 1024;
    running.subscriptions = {"scene.change"};
    running.handlers = {{"load", 1, 1.25, 0}, {"scene.change", 12, 3.5, 2}};
    mods::ScriptRow stopped;
    stopped.mod = "bad";
    stopped.entry = "scripts/main.luau";
    stopped.modules = {"scripts/main.luau"};
    stopped.memoryBytes = 300 * 1024;
    stopped.stopped = true;
    stopped.error = "scripts/main.luau:3: attempt to index nil with `x`";
    stopped.traceback = {"scripts/main.luau:3 function f", "scripts/main.luau:5"};
    result.scripts = {running, stopped};
    const std::string text = mods::RenderReport(result);
    Check(Has(text, "## Scripts\n\n| Mod | Entry | Modules | VM memory | Subscriptions | State |\n"
                    "| --- | --- | --- | --- | --- | --- |\n"
                    "| `good` | `scripts/main.luau` | 2 (`scripts/main.luau`, `scripts/util.luau`) | 400 KiB | 1 "
                    "(`scene.change`) | running |\n"
                    "| `bad` | `scripts/main.luau` | 1 (`scripts/main.luau`) | 300 KiB | none | stopped |\n"),
          "report: the Scripts rows");
    Check(Has(text, "\n### `bad`: scripts stopped\n\n- Error: `scripts/main.luau:3: attempt to index nil with 'x'`\n"
                    "- Traceback:\n  - `scripts/main.luau:3 function f`\n  - `scripts/main.luau:5`\n"),
          "report: the stopped VM's error and traceback");
    Check(Has(text, "| `good` | `load` | 1 | 1.2 ms | - |\n| `good` | `scene.change` | 12 | 3.5 ms | 2 |\n") ||
              Has(text, "| `good` | `load` | 1 | 1.3 ms | - |\n| `good` | `scene.change` | 12 | 3.5 ms | 2 |\n"),
          "report: the Calls table");
    Check(Has(text, "- Result: every enabled user mod loaded (2 of 2); the scripts of 1 stopped\n"),
          "report: the result line counts the stopped scripts");
    Check(result.ScriptsStopped() == 1 && result.AllEnabledLoaded(), "ScriptsStopped");
    const size_t scripts = text.find("\n## Scripts\n"), options = text.find("\n## Options\n"),
                 modRam = text.find("\n## Mod RAM\n");
    Check(options < scripts && scripts < modRam, "report: Scripts after Options, before Mod RAM");
}

// ---- files/ layers (phase 1 step 3, D6) ----

bool HasOverride(const mods::FileLayerPlan& plan, const std::string& path, const std::string& mod,
                 const std::string& over) {
    for (const mods::FileOverride& file : plan.overrides) {
        if (file.path == path && file.mod == mod && file.over == over) return true;
    }
    return false;
}

bool LayerReportHas(const mods::FileLayerPlan& plan, mods::ReportLine::Level level, const std::string& mod,
                    const std::string& needle) {
    for (const mods::ReportLine& line : plan.report) {
        if (line.level == level && line.mod == mod && Has(line.text, needle)) return true;
    }
    return false;
}

void FileLayers() {
    const fs::path root = NewRoot("file-layers");
    // Mod a: a replacement in other case, a new file, an archive as a folder, sys/, a plain file as a folder.
    WriteFile(root / "a" / "files" / "MOVIE" / "OGA2OP.SFD", "a-movie");
    WriteFile(root / "a" / "files" / "new" / "thing.bin", "a-new");
    WriteFile(root / "a" / "files" / "oga2.apf" / "chara" / "x.bin", "entry");
    WriteFile(root / "a" / "files" / "sys" / "main.dol", "dol");
    WriteFile(root / "a" / "files" / "opening.bnr" / "y.bin", "y");
    WriteFile(root / "a" / "files" / "oga_bgm.afs" / "0001.adx", "adx");
    // Mod b: over mod a's file, a file where mod a made a folder, a whole archive, an archive folder of no disc file.
    WriteFile(root / "b" / "files" / "movie" / "oga2op.sfd", "b-movie");
    WriteFile(root / "b" / "files" / "new", "b-file");
    WriteFile(root / "b" / "files" / "eventeng.afs", "whole archive");
    WriteFile(root / "b" / "files" / "extra.afs" / "z.bin", "z");
    WriteFile(root / "b" / "files" / "Sys", "a file named sys");
    fs::create_directories(root / "c");  // no files/
    const std::set<std::string> vanilla = {"/movie/oga2op.sfd", "/movie/e3demo.sfd", "/oga2.apf", "/eventeng.afs",
                                           "/oga_bgm.afs", "/opening.bnr", "/sys/main.dol", "/sys/boot.bin"};
    const mods::FileLayerPlan plan =
        mods::PlanFileLayers({{"a", root / "a" / "files"}, {"b", root / "b" / "files"}, {"c", root / "c" / "files"}},
                             vanilla);

    Check(HasOverride(plan, "/MOVIE/OGA2OP.SFD", "a", "vanilla"), "file layers: a replaces the disc's file, case-folded");
    Check(HasOverride(plan, "/movie/oga2op.sfd", "b", "a"), "file layers: b replaces a's file");
    Check(HasOverride(plan, "/new/thing.bin", "a", ""), "file layers: a new file");
    Check(HasOverride(plan, "/eventeng.afs", "b", "vanilla"), "file layers: a whole archive as a plain file");
    Check(HasOverride(plan, "/extra.afs/z.bin", "b", ""), "file layers: a .afs folder the disc has no file for is plain");
    Check(plan.overrides.size() == 5 && plan.files.size() == 5, "file layers: five files served");
    Check(plan.overrides.size() == 5 && plan.overrides[0].path == "/eventeng.afs" && plan.overrides[2].mod == "a" &&
              plan.overrides[3].mod == "b" && plan.overrides[3].path == "/movie/oga2op.sfd",
          "file layers: overrides by path, then load order");
    Check(!plan.files.empty() && plan.files.front().layer == 0 && plan.files.back().layer == 1 &&
              plan.files.front().size == 7,
          "file layers: registered in load order with sizes");
    Check(plan.archiveFolders.size() == 2 && plan.archiveFolders[0].dvdPath == "/oga2.apf" &&
              plan.archiveFolders[0].layer == 0 && plan.archiveFolders[0].directory == root / "a" / "files" / "oga2.apf",
          "file layers: files/oga2.apf/ is an archive folder for the composer (phase 2 step 1)");
    Check(plan.archiveFolders.size() == 2 && plan.archiveFolders[1].dvdPath == "/oga_bgm.afs" &&
              plan.archiveFolders[1].layer == 0 &&
              plan.archiveFolders[1].directory == root / "a" / "files" / "oga_bgm.afs",
          "file layers: files/oga_bgm.afs/ is an archive folder for the AFS composer (phase 2 step 2)");
    Check(!LayerReportHas(plan, mods::ReportLine::Level::Note, "a", "files/oga_bgm.afs/"),
          "file layers: no note for an AFS folder any more");
    Check(LayerReportHas(plan, mods::ReportLine::Level::Error, "a", "files/sys/: /sys/ holds the disc's system files") &&
              LayerReportHas(plan, mods::ReportLine::Level::Error, "b", "files/Sys: /sys/"),
          "file layers: sys/ is refused, folder or file, any case");
    Check(LayerReportHas(plan, mods::ReportLine::Level::Warning, "a", "files/opening.bnr/ is a folder, but the disc has a file"),
          "file layers: a plain disc file as a folder");
    Check(LayerReportHas(plan, mods::ReportLine::Level::Warning, "b", "files/new is a file, but /new is a folder"),
          "file layers: a file where an earlier mod has a folder");
    for (const mods::LayerFile& file : plan.files) {
        Check(file.dvdPath.rfind("/sys", 0) != 0 && file.dvdPath.rfind("/oga2.apf/", 0) != 0 &&
                  file.dvdPath.rfind("/oga_bgm.afs/", 0) != 0 && file.dvdPath.rfind("/opening.bnr/", 0) != 0,
              "file layers: nothing served from a skipped folder: " + file.dvdPath);
    }
    Check(mods::FileLayerKey("\\Movie\\OGA2OP.sfd") == "/movie/oga2op.sfd", "file layers: the lookup key");

    const mods::FileLayerPlan none = mods::PlanFileLayers({}, vanilla);
    Check(none.files.empty() && none.overrides.empty() && none.report.empty(), "file layers: no mod, nothing");

    mods::BootResult result;
    result.textureLayers = {{"tex-mod", root / "tex-mod" / "textures", -999, 3}};
    result.fileOverrides = plan.overrides;
    const std::string text = mods::RenderReport(result);
    Check(Has(text, "## Texture layers\n\n| Mod | Folder | Priority | Textures |") &&
              Has(text, "| `tex-mod` | `") && Has(text, "` | -999 | 3 |"),
          "report: texture layers");
    Check(Has(text, "| `/movie/oga2op.sfd` | `b` | `a` |"), "report: a mod over an earlier mod");
    Check(Has(mods::RenderReport(mods::BootResult{}), "## Texture layers\n\nNone.\n"), "report: no texture layers");

    // Archive entries (phase 2): oga2.apf paths, then the AFS entries with index and stream id.
    mods::BootResult archives;
    archives.archiveEntries.push_back({"oga2.apf", "/chara/x.pac", "a", "vanilla"});
    mods::ArchiveEntry title{"oga_bgm.afs", "bgm_title.adx", "b", "vanilla"};
    title.index = 189;
    title.streamId = 0x80BD;
    archives.archiveEntries.push_back(title);
    mods::ArchiveEntry added{"oga_bgm.afs", "mod_new.adx", "b", ""};
    added.index = 878;
    added.streamId = 0x836E;
    archives.archiveEntries.push_back(added);
    const std::string archiveText = mods::RenderReport(archives);
    Check(Has(archiveText, "| `oga2.apf` | `/chara/x.pac` | `a` | the archive's entry |\n\n| Archive | Index | Stream id |"),
          "report: oga2.apf paths, then the AFS table");
    Check(Has(archiveText, "| `oga_bgm.afs` | 189 | `0x80BD` | `bgm_title.adx` | `b` | the archive's entry |") &&
              Has(archiveText, "| `oga_bgm.afs` | 878 | `0x836E` | `mod_new.adx` | `b` | nothing (a new entry) |"),
          "report: AFS entries with index and stream id");
    // Bank slots (phase 2 step 4): a third table with the slot and the mod's file.
    mods::ArchiveEntry slot{"oga2.apf", "/treasure/gallery_n.nxd", "c", "vanilla"};
    slot.slot = 5;
    slot.file = "0005.pac";
    archives.archiveEntries.push_back(slot);
    mods::ArchiveEntry appended{"oga2.apf", "/card/card_normal.nxd", "c", ""};
    appended.slot = 266;
    appended.file = "+my_card.pac";
    archives.archiveEntries.push_back(appended);
    mods::ArchiveEntry rebuilt{"oga2.apf", "/treasure/gallery_n.nxd", "d", "c"};
    rebuilt.slot = 5;
    rebuilt.file = "pack.toml";
    archives.archiveEntries.push_back(rebuilt);
    const std::string slotText = mods::RenderReport(archives);
    Check(Has(slotText, "nothing (a new entry) |\n\n| Archive | Bank | Slot | File | Mod | Replaces |\n"),
          "report: the bank slot table after the AFS table");
    Check(Has(slotText, "| `oga2.apf` | `/treasure/gallery_n.nxd` | 5 | `0005.pac` | `c` | the archive's slot |\n") &&
              Has(slotText, "| `oga2.apf` | `/card/card_normal.nxd` | 266 | `+my_card.pac` | `c` | nothing (an appended slot) |\n") &&
              Has(slotText, "| `oga2.apf` | `/treasure/gallery_n.nxd` | 5 | `pack.toml` | `d` | `c` |\n") &&
              !Has(slotText, "| `oga2.apf` | `/treasure/gallery_n.nxd` | `c` |"),
          "report: bank slot rows, not in the path table");
    Check(Has(mods::RenderReport(mods::BootResult{}), "## Archive entries\n\nNone.\n"), "report: no archive entries");

    // Pack edits (phase 2 step 3): one row per entry operation.
    mods::BootResult packs;
    packs.packEdits.push_back({"oga2.apf", "/buff/top_main.pac", "logo.gmf", 19, "patch", "pack-logo",
                               "0x23020-0x2501F of 0x70020 bytes, stored (was method 7)"});
    packs.packEdits.push_back({"oga2.apf", "/buff/top_main.pac", "new.tpl", -1, "add", "b", ""});
    const std::string packText = mods::RenderReport(packs);
    Check(Has(packText, "## Pack edits\n\n| Archive | Pack | Entry | Index | Op | Mod | Detail |\n") &&
              Has(packText, "| `oga2.apf` | `/buff/top_main.pac` | `logo.gmf` | 19 | patch | `pack-logo` | "
                            "0x23020-0x2501F of 0x70020 bytes, stored (was method 7) |\n") &&
              Has(packText, "| `oga2.apf` | `/buff/top_main.pac` | `new.tpl` | - | add | `b` | - |\n"),
          "report: pack edit rows");
    Check(Has(mods::RenderReport(mods::BootResult{}), "## Pack edits\n\nNone.\n"), "report: no pack edits");
}

}  // namespace

int main() {
    VersionParse();
    VersionCompare();
    Requirements();

    std::error_code ec;
    g_base = test::RunTempDir("opga_mod_loader_tests");
    fs::remove_all(g_base, ec);
    fs::create_directories(g_base, ec);
    if (ec) {
        std::fprintf(stderr, "FAIL: cannot create %s: %s\n", g_base.string().c_str(), ec.message().c_str());
        return 1;
    }
    GoodMod();
    MissingRequiredKey();
    BadId();
    IdFolderMismatch();
    ReservedId();
    BundledIdClash();
    DuplicateId();
    ApiMajor();
    WrongGame();
    ScriptEntryRules();
    UnknownKeyWarning();
    MissingDependency();
    UnsatisfiedVersion();
    DependencyOff();
    TransitiveChain();
    ConflictPair();
    AfterBefore();
    UserOrderTieBreak();
    Cycle();
    ArchiveListed();
    FolderBeatsArchive();
    NewMod();
    SetHash();
    BootPlanDisabledList();
    SetCache();
    Report();
    ReportModRam();
    ReportScripts();
    FileLayers();
    fs::remove_all(g_base, ec);

    if (g_failures != 0) {
        std::fprintf(stderr, "%d mod loader check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("mod loader: all checks passed\n");
    return 0;
}
