// The mod loader core (runtime/src/mods/{version,manifest,loader}.cpp; docs/mod-system-phase1.md step 1): semver and
// requirements, mod.toml, discovery, the load plan's rules (design 5.4 / 5.5, phase 1 D2 and D3) and the set hash
// (D4), on mods folders the test writes under the temp directory.
#include "mods/loader.h"
#include "mods/manifest.h"
#include "mods/version.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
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
    fs::remove_all(root);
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

}  // namespace

int main() {
    VersionParse();
    VersionCompare();
    Requirements();

    std::error_code ec;
    g_base = fs::temp_directory_path(ec) / "opga_mod_loader_tests";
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
    NewMod();
    SetHash();
    fs::remove_all(g_base, ec);

    if (g_failures != 0) {
        std::fprintf(stderr, "%d mod loader check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("mod loader: all checks passed\n");
    return 0;
}
