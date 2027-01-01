// The character select's runtime pages (runtime/include/mods/chara_pages.h; docs/mod-system-phase6.md I10, step 7): the
// page layout for 0, 1, 24, 25 and 64 visible extended fighters (24 a page in cell order, empty cells of state 4, locked
// cells with value -1 and the id as picture, "?" cells with both -1), the Z ring, the fighter cells of the 24-cell and
// the Versus 28-cell grid (the DATA row kept), the costume pack groups (0x48 + i, past the 72 vanilla TexMan slots and
// before the party select's 0x88 + i) and the picture indexes of group 5 (0xD5-0xEE, past the sheet's 0-0xD4 and before
// the costume picker's labels 0xF5-0xFE).
#include "mods/chara_pages.h"

#include <cstdint>
#include <iostream>
#include <set>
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

using namespace mods::chara_pages;

// n fighters 0x20 .. (then 0x60 ..), every third locked, every fifth "?".
std::vector<Fighter> Fighters(size_t n) {
    std::vector<Fighter> out;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t id = i < 0x20 ? 0x20 + static_cast<uint32_t>(i) : 0x60 + static_cast<uint32_t>(i - 0x20);
        const uint32_t state = i % 5 == 4 ? 3u : i % 3 == 2 ? 2u : i % 2 == 0 ? 0u : 1u;
        out.push_back({id, state});
    }
    return out;
}

void CheckPage(const std::vector<Fighter>& fighters, uint32_t page, const std::string& what) {
    const std::vector<Cell> cells = Page(fighters, page);
    Check(cells.size() == kFighterCells, what + ": 24 cells");
    for (uint32_t c = 0; c < cells.size(); ++c) {
        const size_t k = static_cast<size_t>(page - 1) * kFighterCells + c;
        const Cell& cell = cells[c];
        const std::string at = what + " cell " + std::to_string(c);
        if (k >= fighters.size()) {
            Check(cell.value == -1 && cell.picture == -1 && cell.state == kStateEmpty && cell.fighter == -1, at + ": empty (state 4)");
            continue;
        }
        const Fighter& f = fighters[k];
        Check(cell.fighter == static_cast<int32_t>(f.id), at + ": the fighter of cell order");
        if (f.state <= 1) Check(cell.value == static_cast<int32_t>(f.id) && cell.picture == cell.value && cell.state == 1, at + ": open");
        else if (f.state == 2) Check(cell.value == -1 && cell.picture == static_cast<int32_t>(f.id) && cell.state == 2, at + ": locked");
        else Check(cell.value == -1 && cell.picture == -1 && cell.state == 3, at + ": \"?\"");
    }
}

void TestLayout() {
    Check(PageCount(0) == 0 && PageCount(1) == 1 && PageCount(24) == 1 && PageCount(25) == 2 && PageCount(64) == 3, "page counts 0 / 1 / 1 / 2 / 3");
    for (const size_t n : {size_t{1}, size_t{24}, size_t{25}, size_t{64}}) {
        const std::vector<Fighter> fighters = Fighters(n);
        for (uint32_t page = 1; page <= PageCount(n); ++page) CheckPage(fighters, page, std::to_string(n) + " fighters page " + std::to_string(page));
    }
    const std::vector<Cell> none = Page({}, 1);
    Check(none.size() == kFighterCells && none[0].state == kStateEmpty, "0 fighters: page 1 is empty");
    const std::vector<Cell> last = Page(Fighters(64), 3);
    Check(last[15].fighter == 0x7F && last[16].fighter == -1, "64 fighters: page 3 ends with 0x7F at cell 15");
    Check(Page(Fighters(25), 2)[0].fighter == 0x38 && Page(Fighters(25), 2)[1].fighter == -1, "25 fighters: page 2 holds 0x38 alone");
}

void TestRing() {
    Check(NextPage(0, 0) == 0, "ring: no page stays on the vanilla page");
    Check(NextPage(0, 1) == 1 && NextPage(1, 1) == 0, "ring: vanilla -> 1 -> vanilla");
    Check(NextPage(0, 3) == 1 && NextPage(1, 3) == 2 && NextPage(2, 3) == 3 && NextPage(3, 3) == 0, "ring of 3 pages");
}

void TestGrid() {
    const std::vector<uint32_t> plain = FighterCells(24, 6);
    Check(plain.size() == 24 && plain.front() == 0 && plain.back() == 23, "the 24-cell grid: cells 0-23");
    const std::vector<uint32_t> versus = FighterCells(28, 7);
    const std::set<uint32_t> data{6, 13, 20, 27};
    bool noData = versus.size() == 24;
    for (const uint32_t c : versus) noData = noData && !data.contains(c);
    Check(noData && versus[6] == 7 && versus.back() == 26, "the Versus grid: 24 cells, the DATA row 6 / 13 / 20 / 27 kept");
    Check(FighterCells(20, 5).empty() && FighterCells(28, 6).empty(), "another grid shape: no fighter cells");
}

void TestGroups() {
    Check(PackGroup(0x20) == 0x48 && PackGroup(0x3F) == 0x67 && PackGroup(0x60) == 0x68 && PackGroup(0x7F) == 0x87,
          "pack groups 0x48-0x87 for 0x20-0x3F, 0x60-0x7F");
    Check(PackGroup(0x17) == -1 && PackGroup(0x18) == -1 && PackGroup(0x40) == -1 && PackGroup(0x80) == -1, "no pack group outside the extended ids");
    std::set<int32_t> indexes;
    for (uint32_t c = 0; c < kFighterCells; ++c) indexes.insert(kFaceBase + static_cast<int32_t>(c));
    indexes.insert(kNameIndex);
    indexes.insert(kNameIndex + 1);
    Check(indexes.size() == 26 && *indexes.begin() == 0xD5 && *indexes.rbegin() == 0xEE, "group 5 indexes 0xD5-0xEE, none twice");
    Check(*indexes.begin() > 0xBD + 0x17 && *indexes.rbegin() < 0xF5, "past the Tournament faces (0xBD-0xD4), before the costume labels (0xF5)");
}

}  // namespace

int main() {
    TestLayout();
    TestRing();
    TestGrid();
    TestGroups();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)\n";
        return 1;
    }
    std::cout << "opga_chara_pages_tests: pass\n";
    return 0;
}
