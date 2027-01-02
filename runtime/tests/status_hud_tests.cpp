// The runtime HUD layer's pure part (runtime/include/mods/status_hud.h; docs/mod-system-phase9.md L6 and step 14): the
// look.icon keys of content files (adds, edits, arrays, the default name, refusals), the plan by string id (a later mod
// wins, unknown entries warned) and the layout (statuses by order then id, then item effects by id; player 2 mirrored).
// The PNGs are written by the test into a temporary folder.
#include "mods/status_hud.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using mods::ReportLine;
using mods::registry::Kind;
namespace hud = mods::status_hud;

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

bool Near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

void WriteFile(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out << bytes;
}

size_t Count(const std::vector<ReportLine>& report, ReportLine::Level level, const std::string& part) {
    size_t n = 0;
    for (const ReportLine& line : report) n += line.level == level && line.text.find(part) != std::string::npos;
    return n;
}

void TestParse(const fs::path& mod) {
    WriteFile(mod / "icons" / "drop.png", std::string("\x89PNG\r\n\x1a\n", 8) + "rest");
    WriteFile(mod / "icons" / "fake.png", "not a png");
    std::vector<ReportLine> report;
    const std::string text =
        "[[status]]\nid = \"soaked\"\nduration = 300\nlook = { icon = \"icons/drop.png\", tint = [1, 2, 3] }\n\n"
        "[[status]]\nedit = \"vanilla:poison\"\nlook = { icon = \"icons/drop.png\" }\n\n"
        "[[status]]\nid = \"plain\"\nduration = 10\n\n"
        "[[status]]\nid = \"missing\"\nduration = 10\nlook = { icon = \"icons/none.png\" }\n\n"
        "[[status]]\nid = \"fake\"\nduration = 10\nlook = { icon = \"icons/fake.png\" }\n\n"
        "[[status]]\nid = \"out\"\nduration = 10\nlook = { icon = \"../other/x.png\" }\n\n"
        "[[status]]\nid = \"number\"\nduration = 10\nlook = { icon = 5 }\n\n"
        "[[status]]\nduration = 10\nlook = { icon = \"icons/drop.png\" }\n";
    const auto icons = hud::ParseIcons(text, "content/statuses/s.toml", mod, "m", Kind::Status, "s", report);
    Check(icons.size() == 2, "two icons read (" + std::to_string(icons.size()) + ")");
    if (icons.size() == 2) {
        Check(icons[0].stringId == "m:soaked" && icons[0].written == "icons/drop.png" &&
                  icons[0].file == (mod / "icons" / "drop.png").lexically_normal() && icons[0].shown == "content/statuses/s.toml:4",
              "an added status's icon: " + icons[0].stringId + " " + icons[0].shown);
        Check(icons[1].stringId == "vanilla:poison" && icons[1].kind == Kind::Status, "an edit's icon");
    }
    Check(Count(report, ReportLine::Level::Error, "look.icon of m:missing: 'icons/none.png' is missing") == 1, "missing PNG refused");
    Check(Count(report, ReportLine::Level::Error, "look.icon of m:fake: 'icons/fake.png' is not a PNG") == 1, "not a PNG refused");
    Check(Count(report, ReportLine::Level::Error, "look.icon of m:out: '../other/x.png' leaves the mod's folder") == 1, "outside refused");
    Check(Count(report, ReportLine::Level::Error, "look.icon of m:number must be the path of a PNG") == 1, "a number refused");
    Check(report.size() == 4, "four report lines (" + std::to_string(report.size()) + ")");

    // A single table takes the file's stem as its name; an item-effect file reads [item_effect].
    std::vector<ReportLine> r2;
    const auto one = hud::ParseIcons("[item_effect]\nduration = 60\nlook = { icon = \"icons/drop.png\" }\n", "e.toml", mod, "m",
                                     Kind::ItemEffect, "haste", r2);
    Check(one.size() == 1 && one[0].stringId == "m:haste" && one[0].kind == Kind::ItemEffect && r2.empty(), "the stem's name");
    const auto wrong = hud::ParseIcons("[status]\nduration = 60\nlook = { icon = \"icons/drop.png\" }\n", "e.toml", mod, "m",
                                       Kind::ItemEffect, "haste", r2);
    Check(wrong.empty(), "a [status] table in an item-effect file adds nothing");
    Check(hud::ParseIcons("not toml = = =", "bad.toml", mod, "m", Kind::Status, "bad", r2).empty() && r2.empty(),
          "bad TOML: nothing (the content parser reports it)");

    // CollectIcons walks content/statuses and content/item_effects in name order.
    WriteFile(mod / "content" / "statuses" / "b.toml", "[status]\nedit = \"vanilla:burning\"\nlook = { icon = \"icons/drop.png\" }\n");
    WriteFile(mod / "content" / "statuses" / "a.toml", "[status]\nedit = \"vanilla:poison\"\nlook = { icon = \"icons/drop.png\" }\n");
    WriteFile(mod / "content" / "item_effects" / "x.toml", "[item_effect]\nedit = \"vanilla:sword\"\nlook = { icon = \"icons/drop.png\" }\n");
    std::vector<ReportLine> r3;
    const auto all = hud::CollectIcons(mod, "m", r3);
    Check(all.size() == 3 && all[0].stringId == "vanilla:poison" && all[1].stringId == "vanilla:burning" &&
              all[2].stringId == "vanilla:sword" && all[0].shown == "content/statuses/a.toml:3",
          "CollectIcons order");
}

void TestPlan() {
    std::vector<hud::IconDecl> decls = {
        {Kind::Status, "a:soaked", "a", "A/drop.png", "drop.png", "a.toml:1"},
        {Kind::Status, "a:soaked", "b", "B/drop.png", "drop.png", "b.toml:1"},
        {Kind::ItemEffect, "vanilla:sword", "b", "B/sword.png", "sword.png", "b.toml:2"},
        {Kind::Status, "a:gone", "b", "B/gone.png", "gone.png", "b.toml:3"},
    };
    std::vector<ReportLine> report;
    const auto plan = hud::PlanIcons(decls, [](Kind, const std::string& id) { return id != "a:gone"; }, report);
    Check(plan.status.size() == 1 && plan.status.at("a:soaked") == fs::path("B/drop.png"), "the later mod's icon wins");
    Check(plan.effect.size() == 1 && plan.effect.at("vanilla:sword") == fs::path("B/sword.png"), "the effect icon");
    Check(Count(report, ReportLine::Level::Warning, "look.icon of a:gone: no status of that name is loaded") == 1, "unknown warned");
    Check(Count(report, ReportLine::Level::Note, "replaces the icon an earlier mod gave") == 1, "the replacement noted");
    Check(Count(report, ReportLine::Level::Note, "item_effect icon vanilla:sword: sword.png") == 1, "the icon noted");
}

void TestLayout() {
    std::vector<hud::Shown> shown = {
        {0, true, 0x10, "e:haste", 0, "h.png"},
        {0, false, 0x01, "vanilla:poison", 3, "p.png"},
        {0, false, 0x20, "s:soaked", 2, "d.png"},
        {0, true, 0x00, "vanilla:sword", 0, "s.png"},
        {0, false, 0x00, "vanilla:burning", 1, ""},      // no picture: not shown
        {1, false, 0x20, "s:soaked", 2, "d.png"},
        {1, false, 0x21, "s:venom", 2, "v.png"},          // the same order: by id
        {2, false, 0x21, "s:venom", 2, "v.png"},          // no player 3
    };
    const auto placed = hud::Layout(shown);
    Check(placed.size() == 6, "six placed (" + std::to_string(placed.size()) + ")");
    if (placed.size() != 6) return;
    const char* order[] = {"s:soaked", "vanilla:poison", "vanilla:sword", "e:haste", "s:soaked", "s:venom"};
    for (int i = 0; i < 6; ++i) Check(placed[i].icon.stringId == order[i], "order " + std::to_string(i) + ": " + placed[i].icon.stringId);
    Check(Near(placed[0].x, 0.13f) && Near(placed[1].x, 0.17f) && Near(placed[3].x, 0.25f), "player 1 from 0.13 by 0.04");
    Check(Near(placed[4].x, 0.87f) && Near(placed[5].x, 0.83f), "player 2 from 0.87 inward");
    for (const auto& p : placed) Check(Near(p.y, hud::kRowY) && Near(p.size, hud::kSize), "row and size");
    Check(hud::Layout({}).empty(), "nothing: nothing placed");
}

}  // namespace

int main() {
    const fs::path temp = fs::temp_directory_path() / "opga_status_hud_tests";
    fs::remove_all(temp);
    TestParse(temp / "mod");
    TestPlan();
    TestLayout();
    fs::remove_all(temp);
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "status hud tests passed\n";
    return 0;
}
