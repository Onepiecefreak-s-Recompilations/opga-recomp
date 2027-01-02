// The All Support list's runtime lists (runtime/include/mods/support_pages.h; docs/mod-system-phase9.md step 16): the
// list count (28 supports of one type a page), the six typed pages of a list (open supports in order, then the closed
// ones as 0x37 with state 3, as BuildTypePages lists a page), the Z ring and the first filled page.
#include "mods/support_pages.h"

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

using namespace mods::support_pages;

void TestCounts() {
    Check(ListCount({}) == 0, "no support: no runtime list");
    Check(ListCount({{0x40, 1, true}}) == 1, "one support: one list");
    std::vector<Entry> many;
    for (uint32_t i = 0; i < 29; ++i) many.push_back({0x40 + i, 2, i % 2 == 0});
    many.push_back({0x60, 0, true});
    Check(ListCount(many) == 2, "29 of one type: two lists");
    Check(NextList(0, 2) == 1 && NextList(1, 2) == 2 && NextList(2, 2) == 0 && NextList(0, 0) == 0, "the ring 0, 1, 2, 0");
}

void TestPages() {
    const std::vector<Entry> entries = {{0x40, 1, true}, {0x41, 1, false}, {0x42, 1, true}, {0x43, 5, true}};
    const auto pages = List(entries, 1);
    Check(pages.size() == kPages, "six pages");
    Check(pages[0].empty() && pages[2].empty() && pages[3].empty() && pages[4].empty(), "empty types stay empty");
    Check(pages[1].size() == 3 && pages[1][0].id == 0x40 && pages[1][0].state == 1 && pages[1][1].id == 0x42 &&
              pages[1][2].id == kClosed && pages[1][2].state == 3,
          "type 1: the open 0x40, 0x42, then the closed one as 0x37 / 3");
    Check(pages[5].size() == 1 && pages[5][0].id == 0x43, "type 5: 0x43");
    Check(List(entries, 0)[1].empty(), "list 0 is the vanilla list: no runtime cells");
    Check(FirstFilledPage(pages, 0) == 1 && FirstFilledPage(pages, 1) == 1 && FirstFilledPage(pages, 2) == 5 &&
              FirstFilledPage(pages, 5) == 5,
          "the first filled page from the current one, wrapping");
    std::vector<Entry> many;
    for (uint32_t i = 0; i < 30; ++i) many.push_back({0x40 + i, 0, true});
    const auto second = List(many, 2);
    Check(List(many, 1)[0].size() == kCellsPerPage && second[0].size() == 2 && second[0][0].id == 0x40 + 28,
          "30 of one type: 28 on list 1, 2 on list 2 from the 29th");
    Check(FirstFilledPage(List({}, 1), 3) == 3, "no cells anywhere: the page stays");
}

}  // namespace

int main() {
    TestCounts();
    TestPages();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)\n";
        return 1;
    }
    std::cout << "opga_support_pages_tests: pass\n";
    return 0;
}
