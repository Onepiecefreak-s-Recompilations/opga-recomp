// The stage select's runtime pages (runtime/include/mods/stage_pages.h; docs/mod-system-phase5.md H11, step 9): the page
// layout for 0, 1, 20, 21 and 41 visible extended stages (RANDOM and VARIOUS at cells 10 / 11 on every page, 20 stages a
// page in place order, empty cells of state 4, locked and "?" cells with value -1), the L / R ring, the picture
// indexes (icons 0xAF-0xEE and names 0x6F-0xAE inside the 0xFF records of group 8, not overlapping each other or the
// sheet's 0-0x42), the box filter and the GX RGBA8 tile order.
#include "mods/stage_pages.h"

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

using namespace mods::stage_pages;

std::vector<Stage> Stages(size_t n, uint32_t lockedEvery = 0) {
    std::vector<Stage> out;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t id = kFirstExtended + static_cast<uint32_t>(i);
        out.push_back({id, lockedEvery != 0 && i % lockedEvery == lockedEvery - 1 ? 2u : 0u});
    }
    return out;
}

void CheckFixed(const std::vector<Cell>& cells, const std::string& what) {
    Check(cells.size() == kCells, what + ": 22 cells");
    if (cells.size() != kCells) return;
    Check(cells[kRandomCell].value == 0x14 && cells[kRandomCell].state == 1, what + ": RANDOM at cell 10");
    Check(cells[kVariousCell].value == 0x15 && cells[kVariousCell].state == 1, what + ": VARIOUS at cell 11");
}

void TestLayout() {
    Check(PageCount(0) == 0 && PageCount(1) == 1 && PageCount(20) == 1 && PageCount(21) == 2 && PageCount(41) == 3,
          "page counts 0 / 1 / 20 / 21 / 41 -> 0 / 1 / 1 / 2 / 3");
    for (const size_t n : {size_t{0}, size_t{1}, size_t{20}, size_t{21}, size_t{41}}) {
        const std::vector<Stage> stages = Stages(n);
        const uint32_t pages = PageCount(n);
        size_t shown = 0;
        for (uint32_t page = 1; page <= pages; ++page) {
            const std::vector<Cell> cells = Page(stages, page);
            CheckFixed(cells, std::to_string(n) + " stages, page " + std::to_string(page));
            for (uint32_t p = 0; p < kPlaces; ++p) {
                const Cell& cell = cells[CellOfPlace(p)];
                const size_t i = static_cast<size_t>(page - 1) * kPlaces + p;
                if (i < n) {
                    ++shown;
                    Check(cell.stage == static_cast<int32_t>(stages[i].id) && cell.value == cell.stage && cell.state == 1 &&
                              cell.dark == stages[i].id,
                          std::to_string(n) + " stages: place " + std::to_string(p) + " of page " + std::to_string(page));
                } else {
                    Check(cell.stage == -1 && cell.value == -1 && cell.state == kStateEmpty,
                          std::to_string(n) + " stages: empty place " + std::to_string(p) + " of page " + std::to_string(page));
                }
            }
        }
        Check(shown == n, std::to_string(n) + " stages: each on one page once");
    }
    // 21 stages: the 21st alone on page 2, at cell 0.
    const std::vector<Cell> second = Page(Stages(21), 2);
    Check(second[0].value == 0x54 && second[1].state == kStateEmpty && second[12].state == kStateEmpty, "21 stages: 0x54 alone on page 2");
    // 41 stages: page 3 holds 0x68 at cell 0; page 2's place 10 is cell 12 (0x5E).
    Check(Page(Stages(41), 3)[0].value == 0x68 && Page(Stages(41), 2)[12].value == 0x5E, "41 stages: places after RANDOM / VARIOUS");
    // Locked and "?" cells: value -1 (A refused), the dark id kept.
    std::vector<Stage> mixed = {{0x40, 0}, {0x41, 2}, {0x42, 3}, {0x43, 4}, {0x44, 1}};
    const std::vector<Cell> cells = Page(mixed, 1);
    Check(cells[0].value == 0x40 && cells[0].state == 1, "open stage");
    Check(cells[1].value == -1 && cells[1].state == 2 && cells[1].dark == 0x41 && cells[1].stage == 0x41, "locked stage (state 2)");
    Check(cells[2].value == -1 && cells[2].state == 3 && cells[3].state == 3, "\"?\" stages (states 3 / 4)");
    Check(cells[4].value == 0x44 && cells[4].state == 1, "state 1 is open");
    CheckFixed(Page(mixed, 0), "page 0");
}

void TestRing() {
    Check(NextPage(0, 0, 1) == 0 && NextPage(0, 0, -1) == 0, "no runtime page: L / R stay on the vanilla page");
    Check(NextPage(0, 1, 1) == 1 && NextPage(1, 1, 1) == 0 && NextPage(0, 1, -1) == 1 && NextPage(1, 1, -1) == 0, "one page");
    Check(NextPage(2, 3, 1) == 3 && NextPage(3, 3, 1) == 0 && NextPage(0, 3, -1) == 3 && NextPage(1, 3, -1) == 0, "three pages");
}

void TestIndexes() {
    Check(IconIndex(0x40) == 0xAF && IconIndex(0x7F) == 0xEE, "icon indexes 0xAF-0xEE");
    Check(NameIndex(0x40) == 0x6F && NameIndex(0x7F) == 0xAE, "name indexes 0x6F-0xAE (0x2F + id, the game's own)");
    Check(NameIndex(kLastExtended) < IconIndex(kFirstExtended), "names and icons do not overlap");
    Check(NameIndex(kFirstExtended) > 0x42, "above the sheet's records 0-0x42");
    Check(IconIndex(kLastExtended) < 0xFF, "inside group 8's 0xFF records (KSSprite::Draw refuses 0xFF)");
}

void TestPixels() {
    Image source;
    source.width = 4;
    source.height = 2;
    source.rgba.assign(4 * 2 * 4, 0);
    for (uint32_t y = 0; y < 2; ++y) {
        for (uint32_t x = 0; x < 4; ++x) {
            uint8_t* px = &source.rgba[(y * 4 + x) * 4];
            px[0] = x < 2 ? 255 : 0;
            px[1] = 0;
            px[2] = x < 2 ? 0 : 255;
            px[3] = 255;
        }
    }
    const Image fitted = Fit(source, 2, 1);
    Check(fitted.width == 2 && fitted.height == 1 && fitted.rgba.size() == 8, "fit: size");
    Check(fitted.rgba[0] == 255 && fitted.rgba[2] == 0 && fitted.rgba[3] == 255 && fitted.rgba[4] == 0 && fitted.rgba[6] == 255,
          "fit: each half keeps its colour");
    const Image up = Fit(source, 48, 56);
    Check(up.width == 48 && up.height == 56 && up.rgba[0] == 255 && up.rgba[3] == 255 && up.rgba[(47) * 4 + 2] == 255,
          "fit: up to the icon size");
    // A transparent pixel does not darken its neighbour's colour.
    Image half = source;
    half.rgba[3] = 0;
    const Image mixed = Fit(half, 2, 1);
    Check(mixed.rgba[0] == 255 && mixed.rgba[3] == 191, "fit: straight alpha (three of four pixels)");

    Image image;
    image.width = 5;
    image.height = 1;
    image.rgba.assign(5 * 4, 0);
    for (uint32_t x = 0; x < 5; ++x) {
        image.rgba[x * 4 + 0] = static_cast<uint8_t>(0x10 + x);
        image.rgba[x * 4 + 1] = static_cast<uint8_t>(0x20 + x);
        image.rgba[x * 4 + 2] = static_cast<uint8_t>(0x30 + x);
        image.rgba[x * 4 + 3] = static_cast<uint8_t>(0x40 + x);
    }
    const std::vector<uint8_t> tiles = Rgba8Tiles(image);
    Check(tiles.size() == 8 * 4 * 4, "rgba8: padded to 8 x 4");
    Check(tiles[0] == 0x40 && tiles[1] == 0x10 && tiles[32] == 0x20 && tiles[33] == 0x30, "rgba8: pixel 0 (AR, then GB)");
    Check(tiles[6] == 0x43 && tiles[7] == 0x13 && tiles[38] == 0x23 && tiles[39] == 0x33, "rgba8: pixel 3 of the first tile");
    Check(tiles[64] == 0x44 && tiles[65] == 0x14 && tiles[96] == 0x24 && tiles[97] == 0x34, "rgba8: pixel 4 starts the second tile");
    Check(tiles[8] == 0 && tiles[66] == 0, "rgba8: padding is transparent");
}

}  // namespace

int main() {
    TestLayout();
    TestRing();
    TestIndexes();
    TestPixels();
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "opga_stage_pages_tests: pass\n";
    return 0;
}
