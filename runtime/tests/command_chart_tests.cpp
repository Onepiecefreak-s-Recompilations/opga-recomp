// The Command Chart's names (runtime/include/mods/command_chart.h; docs/mod-system-phase6.md I9, step 8): the lang/ keys,
// the registry name of a string id, the names collected for indexes 0-24 only, the size a 33-px text picture gets at
// the chart's 23-px names, and the index list of the report. The guest side (command_chart.cpp) runs in the game cases
// chart-own and chart-base.
#include "mods/command_chart.h"

#include <iostream>
#include <map>
#include <string>

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

using namespace mods::command_chart;

void TestKeys() {
    Check(NameKey("own", 0) == "chart.own.0", "key of index 0");
    Check(NameKey("own", 24) == "chart.own.24", "key of index 24");
    Check(FighterName("chart-own:own") == "own", "registry name of a string id");
    Check(FighterName("plain") == "plain", "a name without a mod");
}

void TestCollect() {
    const std::map<std::string, std::string> strings = {
        {"chart.own.0", "Own Jab"}, {"chart.own.19", "Magenta Storm"}, {"chart.own.24", "Magenta Comet"},
        {"chart.own.25", "Cannot"}, {"chart.own.26", "Unknown"}, {"chart.other.1", "Not mine"}, {"chart.own", "no index"}};
    const auto get = [&](const std::string& key) -> std::optional<std::string> {
        const auto found = strings.find(key);
        if (found == strings.end()) return std::nullopt;
        return found->second;
    };
    const std::vector<Name> names = CollectNames("own", get);
    Check(names.size() == 3, "three names of indexes 0-24 (25 and 26 stay the file's)");
    if (names.size() == 3) {
        Check(names[0].index == 0 && names[0].text == "Own Jab" && names[0].key == "chart.own.0", "name 0");
        Check(names[1].index == 19 && names[1].text == "Magenta Storm", "name 19");
        Check(names[2].index == 24 && names[2].text == "Magenta Comet", "name 24");
    }
    Check(CollectNames("nobody", get).empty(), "no keys, no names");
}

void TestSize() {
    const Size a = ChartSize(160, 33);
    Check(a.width == 112 && a.height == 23, "160 x 33 -> 112 x 23 (111.5 rounds up)");
    const Size b = ChartSize(8, 33);
    Check(b.width == 6 && b.height == 23, "8 x 33 -> 6 x 23");
    const Size c = ChartSize(128, 23);
    Check(c.width == 128 && c.height == 23, "a picture of the chart's height keeps its size");
    const Size d = ChartSize(0, 33);
    Check(d.width == 0 && d.height == 0, "no picture, no size");
}

void TestIndexList() {
    Check(IndexList({0, 1, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24}) == "0-2, 4-24",
          "runs of indexes");
    Check(IndexList({19}) == "19", "one index");
    Check(IndexList({3, 5, 6}) == "3, 5-6", "a single and a run");
    Check(IndexList({}).empty(), "no index");
}

}  // namespace

int main() {
    TestKeys();
    TestCollect();
    TestSize();
    TestIndexList();
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "opga_command_chart_tests: pass\n";
    return 0;
}
