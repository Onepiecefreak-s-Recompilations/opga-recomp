// The pure part of the character select's runtime pages (mods/chara_pages.h): the page count, the cells of a page, the
// ring, the fighter cells of the grid and the costume pack group. Unit-tested by opga_chara_pages_tests.
#include "mods/chara_pages.h"

namespace mods::chara_pages {

int32_t PackGroup(uint32_t id) {
    if (id >= 0x20 && id <= 0x3F) return 0x48 + static_cast<int32_t>(id - 0x20);
    if (id >= 0x60 && id <= 0x7F) return 0x68 + static_cast<int32_t>(id - 0x60);
    return -1;
}

uint32_t PageCount(size_t count) {
    return static_cast<uint32_t>((count + kFighterCells - 1) / kFighterCells);
}

std::vector<Cell> Page(const std::vector<Fighter>& fighters, uint32_t page) {
    std::vector<Cell> cells(kFighterCells);
    if (page == 0) return cells;
    const size_t first = static_cast<size_t>(page - 1) * kFighterCells;
    for (uint32_t c = 0; c < kFighterCells && first + c < fighters.size(); ++c) {
        const Fighter& f = fighters[first + c];
        Cell& cell = cells[c];
        cell.fighter = static_cast<int32_t>(f.id);
        if (f.state <= 1) {
            cell.value = cell.picture = static_cast<int32_t>(f.id);
            cell.state = 1;
        } else if (f.state == 2) {
            cell.picture = static_cast<int32_t>(f.id);
            cell.state = 2;
        } else {
            cell.state = 3;
        }
    }
    return cells;
}

uint32_t NextPage(uint32_t page, uint32_t pages) {
    if (pages == 0) return 0;
    return page >= pages ? 0 : page + 1;
}

std::vector<uint32_t> FighterCells(uint32_t count, uint32_t rows) {
    std::vector<uint32_t> cells;
    if (count == kFighterCells && rows == 6) {
        for (uint32_t c = 0; c < kFighterCells; ++c) cells.push_back(c);
    } else if (count == 28 && rows == 7) {
        for (uint32_t c = 0; c < count; ++c) {
            if (c % 7 != 6) cells.push_back(c);
        }
    }
    return cells;
}

}  // namespace mods::chara_pages
