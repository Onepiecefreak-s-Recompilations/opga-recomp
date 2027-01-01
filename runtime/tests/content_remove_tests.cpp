// Hidden content (mod system phase 2 step 6, docs/mod-system-phase2.md E7): content/remove.toml (mods/content_remove.h),
// the stable menu entry ids and the arrangement of a list's slots (mods/menu_entries.h), and the report's section
// "Hidden content" (mods/report.h). Pure C++: files under the temp directory, no guest memory (the adapters are tested
// in opga_mod_points_tests).
#include "mods/content_remove.h"
#include "mods/menu_entries.h"
#include "mods/report.h"

#include "test_temp_dir.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace content = mods::content;
namespace entries = mods::menu_entries;
using mods::ReportLine;

int g_failures = 0;
void Check(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

size_t Count(const std::vector<ReportLine>& report, ReportLine::Level level, const std::string& part = "") {
    size_t n = 0;
    for (const ReportLine& line : report) {
        if (line.level == level && line.text.find(part) != std::string::npos) ++n;
    }
    return n;
}

content::RemoveRequest Parse(const std::string& text, std::vector<ReportLine>& report, const std::string& mod = "m") {
    return content::ParseRemove(text, "content/remove.toml", mod, report);
}

void Ids() {
    Check(entries::TopList().Id(3) == "top.card_collection", "ids: top.card_collection is game id 3");
    Check(entries::GrandBattleList().Id(3) == "grand_battle.training", "ids: grand_battle.training is game id 3");
    Check(entries::TopList().Count() == 5 && entries::GrandBattleList().Count() == 6, "ids: five and six entries");
    Check(entries::TopList().GameId("top.options") == 4u && !entries::TopList().GameId("grand_battle.versus") &&
              !entries::TopList().GameId("top.") && !entries::TopList().GameId("topx.options") &&
              !entries::TopList().GameId("top.option"),
          "ids: GameId takes only this list's ids");
    Check(entries::ListOfEntry("grand_battle.special_game") == &entries::GrandBattleList() &&
              entries::ListOfEntry("top.nope") == nullptr,
          "ids: the list of an entry");
    Check(entries::SlotsAreEntries(entries::TopList(), {0, 1, 2, 3, 4}) &&
              entries::SlotsAreEntries(entries::TopList(), {4, 3, 2, 1, 0}) &&
              !entries::SlotsAreEntries(entries::TopList(), {0, 1, 2, 3, 3}) &&
              !entries::SlotsAreEntries(entries::TopList(), {0, 1, 2, 3, 5}) &&
              !entries::SlotsAreEntries(entries::TopList(), {0, 1, 2, 3}),
          "ids: slots hold each entry once");
}

void ParseCases() {
    std::vector<ReportLine> report;
    auto request = Parse("menu_entries = [\"top.card_collection\", \"grand_battle.training\", \"top.card_collection\"]\n", report);
    Check(request.menuEntries == std::vector<std::string>{"top.card_collection", "grand_battle.training"} && report.empty(),
          "parse: two ids, a repeat taken once, no report");

    report.clear();
    request = Parse("menu_entries = [\"top.nope\", \"top.options\", 3]\n", report);
    Check(request.menuEntries == std::vector<std::string>{"top.options"}, "parse: the known id applies");
    Check(Count(report, ReportLine::Level::Error, "'top.nope' names no menu entry") == 1 &&
              Count(report, ReportLine::Level::Error, "top.grand_adventure, top.grand_battle") == 1,
          "parse: an unknown id is an error that lists the entries");
    Check(Count(report, ReportLine::Level::Error, "as strings") == 1, "parse: a number is an error");
    Check(!report.empty() && report[0].mod == "m" && report[0].text.rfind("content/remove.toml:1: ", 0) == 0,
          "parse: errors name the mod, the file and the line");

    report.clear();
    request = Parse("menu_entries = \"top.options\"\n", report);
    Check(request.menuEntries.empty() && Count(report, ReportLine::Level::Error, "must be a list") == 1,
          "parse: menu_entries that is not a list");

    report.clear();
    request = Parse("characters = [\"vanilla:wpo\"]\nstages = [\"vanilla:sou\"]\ncolour = 1\nmenu_entries = []\n", report);
    Check(request.menuEntries.empty() && Count(report, ReportLine::Level::Warning, "later phase") == 2 &&
              Count(report, ReportLine::Level::Warning, "unknown key 'colour'") == 1 &&
              Count(report, ReportLine::Level::Error) == 0,
          "parse: the later keys of design 7.3 and an unknown key are warnings");

    report.clear();
    request = Parse("menu_entries = [\"top.options\"\n", report);
    Check(request.menuEntries.empty() && Count(report, ReportLine::Level::Error, "not valid TOML") >= 1,
          "parse: a file that does not parse adds nothing");

    report.clear();
    request = Parse("", report);
    Check(request.menuEntries.empty() && report.empty(), "parse: an empty file hides nothing");
}

void CollectCases() {
    const fs::path root = test::RunTempDir("opga-content-remove-tests");
    test::RemoveTree(root);
    fs::create_directories(root / "a" / "content");
    fs::create_directories(root / "b");
    std::ofstream(root / "a" / "content" / "remove.toml") << "menu_entries = [\"top.treasure\"]\n";
    std::vector<ReportLine> report;
    const auto a = content::CollectRemove(root / "a", "a", report);
    const auto b = content::CollectRemove(root / "b", "b", report);
    Check(a.mod == "a" && a.menuEntries == std::vector<std::string>{"top.treasure"}, "collect: content/remove.toml read");
    Check(b.mod == "b" && b.menuEntries.empty() && report.empty(), "collect: a mod without the file hides nothing");
    test::RemoveTree(root);
}

void MergeCases() {
    std::vector<ReportLine> report;
    std::vector<content::RemoveRequest> requests = {
        {"first", {"grand_battle.training", "top.card_collection"}},
        {"second", {"top.card_collection", "top.treasure"}},
        {"third", {}},
    };
    auto hidden = content::MergeRemoves(requests, report);
    Check(report.empty() && hidden.size() == 3, "merge: the union, three entries");
    Check(hidden.size() == 3 && hidden[0].id == "top.treasure" && hidden[0].point == "menu.top" &&
              hidden[0].mods == std::vector<std::string>{"second"} && hidden[1].id == "top.card_collection" &&
              hidden[1].mods == std::vector<std::string>{"first", "second"} && hidden[2].id == "grand_battle.training" &&
              hidden[2].point == "menu.grand_battle",
          "merge: list order, then the game's order; every mod that hides an entry, in load order");

    report.clear();
    requests = {
        {"first", {"top.grand_adventure", "top.grand_battle", "top.treasure", "grand_battle.records"}},
        {"second", {"top.card_collection", "top.options"}},
    };
    hidden = content::MergeRemoves(requests, report);
    Check(hidden.size() == 1 && hidden[0].id == "grand_battle.records", "merge: a list that would lose every entry stays");
    Check(Count(report, ReportLine::Level::Error, "menu.top: the mods that are on (first, second) hide every entry") == 1,
          "merge: the refusal is an error naming the list and its mods");
}

void ArrangeCases() {
    const auto& top = entries::TopList();
    const std::vector<uint32_t> vanilla = {0, 1, 2, 3, 4};
    auto a = entries::Arrange(top, vanilla, {"top.grand_adventure", "top.grand_battle", "top.treasure", "top.options"});
    Check(a.ids == std::vector<uint32_t>{0, 1, 2, 4, 3} && a.visible == 4 && a.changed && a.notes.empty(),
          "arrange: Card Collection hidden goes to the end, the rest close up");
    a = entries::Arrange(top, vanilla, {"top.grand_battle", "top.treasure", "top.card_collection"});
    Check(a.ids == std::vector<uint32_t>{1, 2, 3, 0, 4} && a.visible == 3, "arrange: two hidden, in the game's order at the end");
    a = entries::Arrange(top, vanilla, {"top.options", "top.grand_adventure", "top.grand_battle", "top.treasure",
                                        "top.card_collection"});
    Check(a.ids == std::vector<uint32_t>{4, 0, 1, 2, 3} && a.visible == 5 && a.changed, "arrange: a move");
    a = entries::Arrange(top, vanilla, {"top.grand_adventure", "top.grand_battle", "top.treasure", "top.card_collection",
                                        "top.options"});
    Check(a.ids == vanilla && a.visible == 5 && !a.changed, "arrange: the game's list unchanged");
    a = entries::Arrange(top, vanilla, {"top.grand_adventure", "mod:gallery", "grand_battle.versus"});
    Check(a.ids == std::vector<uint32_t>{0, 1, 2, 3, 4} && a.visible == 1 && a.notes.size() == 2,
          "arrange: entries the game's list does not have are ignored with a note");
    a = entries::Arrange(top, vanilla, {});
    Check(a.ids == vanilla && a.visible == 5 && !a.changed && a.notes.size() == 1 &&
              a.notes[0].find("every entry would be hidden") != std::string::npos,
          "arrange: nothing left to show keeps the game's list");
    a = entries::Arrange(top, {4, 3, 2, 1, 0}, {"top.options", "top.treasure", "top.grand_battle", "top.grand_adventure"});
    Check(a.ids == std::vector<uint32_t>{4, 2, 1, 0, 3} && a.visible == 4, "arrange: from slots in another order");
    const auto& gb = entries::GrandBattleList();
    a = entries::Arrange(gb, {0, 1, 2, 3, 4, 5}, {"grand_battle.versus", "grand_battle.arena", "grand_battle.tournament",
                                                  "grand_battle.records", "grand_battle.special_game"});
    Check(a.ids == std::vector<uint32_t>{0, 1, 2, 4, 5, 3} && a.visible == 5, "arrange: Grand Battle without Training");
    // Every id exactly once, whatever was hidden.
    for (uint32_t mask = 1; mask < (1u << 6); ++mask) {
        std::vector<std::string> keep;
        for (uint32_t id = 0; id < 6; ++id) {
            if ((mask & (1u << id)) != 0) keep.push_back(gb.Id(id));
        }
        a = entries::Arrange(gb, {0, 1, 2, 3, 4, 5}, keep);
        std::vector<bool> seen(6, false);
        bool once = a.ids.size() == 6;
        for (const uint32_t id : a.ids) {
            once = once && id < 6 && !seen[id];
            if (id < 6) seen[id] = true;
        }
        if (!once || a.visible != keep.size()) {
            Check(false, "arrange: every id once and the shown count, for every hidden set");
            break;
        }
    }
    Check(entries::HelpWord(0) == 1 && entries::HelpWord(4) == 5, "help: word 0 = id + 1");
}

void ReportCases() {
    mods::BootResult result;
    Check(mods::RenderReport(result).find("## Hidden content\n\nNone.\n") != std::string::npos, "report: none hidden");
    result.hiddenEntries = {{"menu.top", "top.card_collection", {"first", "second"}}};
    const std::string text = mods::RenderReport(result);
    Check(text.find("| List | Entry | Hidden by |") != std::string::npos &&
              text.find("| `menu.top` | `top.card_collection` | `first`, `second` |") != std::string::npos,
          "report: one row per hidden entry with its mods");
    bool summary = false;
    for (const std::string& line : mods::SummaryLines(result)) {
        summary = summary || line == "[mods] hidden content: 1 menu entry (top.card_collection)";
    }
    Check(summary, "report: the summary line");
}

}  // namespace

int main() {
    Ids();
    ParseCases();
    CollectCases();
    MergeCases();
    ArrangeCases();
    ReportCases();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("content remove tests passed\n");
    return 0;
}
