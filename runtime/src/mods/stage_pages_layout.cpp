// The pure part of the stage select's runtime pages (mods/stage_pages.h): the page layout and the RGBA8 texels of a
// picture. Linked by opga_stage_pages_tests without guest memory.
#include "mods/stage_pages.h"

#include <algorithm>
#include <cmath>

namespace mods::stage_pages {

uint32_t PageCount(size_t count) { return static_cast<uint32_t>((count + kPlaces - 1) / kPlaces); }

std::vector<Cell> Page(const std::vector<Stage>& stages, uint32_t page) {
    std::vector<Cell> cells(kCells);
    cells[kRandomCell] = {0x14, 0, 1, -1};
    cells[kVariousCell] = {0x15, 0, 1, -1};
    if (page == 0) return cells;
    for (uint32_t p = 0; p < kPlaces; ++p) {
        const size_t i = static_cast<size_t>(page - 1) * kPlaces + p;
        Cell& cell = cells[CellOfPlace(p)];
        if (i >= stages.size()) continue;  // empty: value -1, state 4
        const Stage& stage = stages[i];
        cell.stage = static_cast<int32_t>(stage.id);
        cell.dark = stage.id;
        if (stage.state <= 1) {
            cell.value = static_cast<int32_t>(stage.id);
            cell.state = 1;
        } else {
            cell.value = -1;
            cell.state = stage.state == 2 ? 2u : 3u;
        }
    }
    return cells;
}

uint32_t NextPage(uint32_t page, uint32_t pages, int direction) {
    const uint32_t ring = pages + 1;
    if (ring <= 1) return 0;
    return direction < 0 ? (page + ring - 1) % ring : (page + 1) % ring;
}

Image Fit(const Image& source, uint32_t width, uint32_t height) {
    Image out;
    out.width = width;
    out.height = height;
    out.rgba.assign(static_cast<size_t>(width) * height * 4, 0);
    if (source.width == 0 || source.height == 0 || source.rgba.size() < static_cast<size_t>(source.width) * source.height * 4) {
        return out;
    }
    const double sx = static_cast<double>(source.width) / width, sy = static_cast<double>(source.height) / height;
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            // The source pixels whose area the target pixel covers (at least one), weighted by alpha for the colour.
            const uint32_t x0 = static_cast<uint32_t>(std::floor(x * sx)), y0 = static_cast<uint32_t>(std::floor(y * sy));
            const uint32_t x1 = std::max(x0 + 1, std::min(source.width, static_cast<uint32_t>(std::ceil((x + 1) * sx))));
            const uint32_t y1 = std::max(y0 + 1, std::min(source.height, static_cast<uint32_t>(std::ceil((y + 1) * sy))));
            double r = 0, g = 0, b = 0, a = 0;
            uint32_t n = 0;
            for (uint32_t v = y0; v < y1 && v < source.height; ++v) {
                for (uint32_t u = x0; u < x1 && u < source.width; ++u) {
                    const uint8_t* px = &source.rgba[(static_cast<size_t>(v) * source.width + u) * 4];
                    const double alpha = px[3] / 255.0;
                    r += px[0] * alpha;
                    g += px[1] * alpha;
                    b += px[2] * alpha;
                    a += alpha;
                    ++n;
                }
            }
            uint8_t* out_px = &out.rgba[(static_cast<size_t>(y) * width + x) * 4];
            if (n == 0) continue;
            if (a > 0) {
                out_px[0] = static_cast<uint8_t>(std::lround(r / a));
                out_px[1] = static_cast<uint8_t>(std::lround(g / a));
                out_px[2] = static_cast<uint8_t>(std::lround(b / a));
            }
            out_px[3] = static_cast<uint8_t>(std::lround(255.0 * a / n));
        }
    }
    return out;
}

std::vector<uint8_t> Rgba8Tiles(const Image& image) {
    const uint32_t w = (image.width + 3) & ~3u, h = (image.height + 3) & ~3u;
    std::vector<uint8_t> out(static_cast<size_t>(w) * h * 4, 0);
    size_t at = 0;
    for (uint32_t ty = 0; ty < h; ty += 4) {
        for (uint32_t tx = 0; tx < w; tx += 4) {
            for (uint32_t k = 0; k < 16; ++k) {
                const uint32_t x = tx + (k & 3), y = ty + (k >> 2);
                uint8_t px[4] = {0, 0, 0, 0};
                if (x < image.width && y < image.height) {
                    const uint8_t* src = &image.rgba[(static_cast<size_t>(y) * image.width + x) * 4];
                    std::copy(src, src + 4, px);
                }
                out[at + 2 * k] = px[3];        // A
                out[at + 2 * k + 1] = px[0];    // R
                out[at + 32 + 2 * k] = px[1];   // G
                out[at + 32 + 2 * k + 1] = px[2];  // B
            }
            at += 64;
        }
    }
    return out;
}

}  // namespace mods::stage_pages
