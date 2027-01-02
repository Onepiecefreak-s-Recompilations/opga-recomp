// GX textures, TPL files, PNG pictures and pack.toml op = "pictures" (runtime/src/mods/gx_texture.cpp, pack_edit.cpp;
// P244, docs/mod-system-phase6.md "P244: pictures in packs"). Synthetic checks always: every format's colours come back
// where the format holds them, palettes from pictures with few and many colours, CMPR, the TPL layout, PNG colour types,
// the pictures rows and their refusals, a pictures row on a synthetic pack. The disc's oga2.apf when the extracted disc is
// there (OPGA_TEST_DISC_APF, default the workspace's data/extract/files/oga2.apf): the TPLs of eleven packs (the roles'
// char_sel / eng / sp / cmd packs and C4, C8, CMPR, IA4, RGB5A3 samples) written again byte-identical, each image
// decoded, encoded in its own format and decoded again within the tolerance of its format, and a pictures row composed
// over buff/char/char_sel_nam.pac. The game's bytes are read at test time only. Without the disc those checks are skipped
// with a line saying so.
#include "mods/fsm_writer.h"
#include "mods/gx_texture.h"
#include "mods/pack_edit.h"

#include "test_temp_dir.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;
using namespace mods;

namespace {

int g_failures = 0;
fs::path g_base;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

void WriteFile(const fs::path& path, const std::vector<uint8_t>& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}
void WriteFile(const fs::path& path, const std::string& text) { WriteFile(path, std::vector<uint8_t>(text.begin(), text.end())); }

std::vector<uint8_t> ReadFile(const fs::path& path, uint64_t offset = 0, uint64_t length = UINT64_MAX) {
    std::error_code ec;
    const uint64_t size = fs::file_size(path, ec);
    if (ec || offset >= size) return {};
    const uint64_t take = std::min<uint64_t>(size - offset, length);
    std::vector<uint8_t> out(static_cast<size_t>(take));
    std::ifstream file(path, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(offset));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(take));
    return out;
}

gx::Picture Make(uint32_t w, uint32_t h, auto fn) {
    gx::Picture p;
    p.width = w;
    p.height = h;
    p.rgba.resize(size_t{w} * h * 4);
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const std::array<uint8_t, 4> c = fn(x, y);
            std::copy(c.begin(), c.end(), p.rgba.begin() + (size_t{y} * w + x) * 4);
        }
    }
    return p;
}

// Decode(Encode(picture)).
gx::Picture Round(const gx::Picture& p, uint32_t format, uint32_t palette = gx::kPaletteRGB5A3) {
    std::string error;
    const auto image = gx::Encode(p, format, palette, &error);
    if (!image) {
        Check(false, std::string("encode ") + gx::FormatName(format) + ": " + error);
        return {};
    }
    const auto back = gx::Decode(*image, &error);
    if (!back) {
        Check(false, std::string("decode ") + gx::FormatName(format) + ": " + error);
        return {};
    }
    return *back;
}

// ---- PNG files a test can write without a deflater: stored deflate blocks ----
std::vector<uint8_t> ZlibStored(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> z = {0x78, 0x01};
    size_t at = 0;
    do {
        const size_t n = std::min<size_t>(data.size() - at, 0xFFFF);
        const bool last = at + n == data.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<uint8_t>(n));
        z.push_back(static_cast<uint8_t>(n >> 8));
        z.push_back(static_cast<uint8_t>(~n));
        z.push_back(static_cast<uint8_t>(~n >> 8));
        z.insert(z.end(), data.begin() + static_cast<std::ptrdiff_t>(at), data.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
    } while (at < data.size());
    uint32_t a = 1, b = 0;
    for (const uint8_t byte : data) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    const uint32_t adler = (b << 16) | a;
    for (int i = 3; i >= 0; --i) z.push_back(static_cast<uint8_t>(adler >> (8 * i)));
    return z;
}

uint32_t Crc(const std::vector<uint8_t>& d, size_t from) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = from; i < d.size(); ++i) {
        c ^= d[i];
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    return c ^ 0xFFFFFFFFu;
}

void Chunk(std::vector<uint8_t>& png, const char* type, const std::vector<uint8_t>& data) {
    const uint32_t n = static_cast<uint32_t>(data.size());
    for (int i = 3; i >= 0; --i) png.push_back(static_cast<uint8_t>(n >> (8 * i)));
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    const uint32_t crc = Crc(body, 0);
    png.insert(png.end(), body.begin(), body.end());
    for (int i = 3; i >= 0; --i) png.push_back(static_cast<uint8_t>(crc >> (8 * i)));
}

// A PNG of `rows` (filter bytes included) with the given header values.
std::vector<uint8_t> Png(uint32_t w, uint32_t h, uint8_t depth, uint8_t type, const std::vector<uint8_t>& rows,
                         const std::vector<uint8_t>& plte = {}, const std::vector<uint8_t>& trns = {}) {
    std::vector<uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10};
    std::vector<uint8_t> ihdr(13, 0);
    for (int i = 0; i < 4; ++i) {
        ihdr[i] = static_cast<uint8_t>(w >> (24 - 8 * i));
        ihdr[4 + i] = static_cast<uint8_t>(h >> (24 - 8 * i));
    }
    ihdr[8] = depth;
    ihdr[9] = type;
    Chunk(png, "IHDR", ihdr);
    if (!plte.empty()) Chunk(png, "PLTE", plte);
    if (!trns.empty()) Chunk(png, "tRNS", trns);
    Chunk(png, "IDAT", ZlibStored(rows));
    Chunk(png, "IEND", {});
    return png;
}

// An RGBA PNG of a picture (filters 0 and 1, so the unfilter is exercised).
std::vector<uint8_t> PngOf(const gx::Picture& p) {
    std::vector<uint8_t> rows;
    const size_t stride = size_t{p.width} * 4;
    for (uint32_t y = 0; y < p.height; ++y) {
        const uint8_t* row = &p.rgba[y * stride];
        if (y & 1) {
            rows.push_back(1);  // Sub
            for (size_t x = 0; x < stride; ++x) rows.push_back(static_cast<uint8_t>(row[x] - (x >= 4 ? row[x - 4] : 0)));
        } else {
            rows.push_back(0);
            rows.insert(rows.end(), row, row + stride);
        }
    }
    return Png(p.width, p.height, 8, 6, rows);
}

// ---------------------------------------------------------------------------------------------------- the checks

void Formats() {
    // Every RGB5A3 value decodes to a colour that comes back.
    gx::Image all;
    all.width = 256;
    all.height = 256;
    all.format = gx::kRGB5A3;
    all.data.resize(0x20000);
    for (uint32_t v = 0; v < 0x10000; ++v) {
        all.data[v * 2] = static_cast<uint8_t>(v >> 8);
        all.data[v * 2 + 1] = static_cast<uint8_t>(v);
    }
    const auto decoded = gx::Decode(all);
    Check(decoded.has_value(), "RGB5A3: the 65,536 values decode");
    if (decoded) {
        const gx::Difference d = gx::Compare(*decoded, Round(*decoded, gx::kRGB5A3));
        Check(d.max == 0, "RGB5A3: every value's colour comes back (max " + std::to_string(d.max) + ")");
    }
    // A gradient, snapped to what each format holds, comes back exactly.
    const gx::Picture grad = Make(37, 23, [](uint32_t x, uint32_t y) {
        return std::array<uint8_t, 4>{static_cast<uint8_t>(x * 7), static_cast<uint8_t>(y * 11), static_cast<uint8_t>(x * y),
                                      static_cast<uint8_t>(x * 5 + y * 3)};
    });
    for (const uint32_t format : {gx::kI4, gx::kI8, gx::kIA4, gx::kIA8, gx::kRGB565, gx::kRGB5A3, gx::kRGBA8}) {
        const gx::Picture once = Round(grad, format);
        const gx::Difference d = gx::Compare(once, Round(once, format));
        Check(d.max == 0, std::string(gx::FormatName(format)) + ": a decoded picture comes back (max " + std::to_string(d.max) + ")");
    }
    Check(gx::Compare(grad, Round(grad, gx::kRGBA8)).max == 0, "RGBA8: exact");
    // Palettes: 20 colours in C8, 16 in C4 exactly; a transparent entry kept; 7,000+ colours within a tolerance.
    const gx::Picture few = Make(40, 30, [](uint32_t x, uint32_t y) {
        const uint32_t k = (x >> 3) + (y >> 3) * 5;
        return std::array<uint8_t, 4>{static_cast<uint8_t>(k * 12), static_cast<uint8_t>(255 - k * 9), static_cast<uint8_t>(k * 40), 255};
    });
    const gx::Picture few16 = Make(19, 13, [](uint32_t x, uint32_t y) {
        const uint32_t k = (x + y) & 15;
        return k == 0 ? std::array<uint8_t, 4>{0, 0, 0, 0}
                      : std::array<uint8_t, 4>{static_cast<uint8_t>(k * 17), static_cast<uint8_t>(255 - k * 17), 136, 255};
    });
    const gx::Picture fewSnapped = Round(few, gx::kRGB5A3), few16Snapped = Round(few16, gx::kRGB5A3);
    Check(gx::Compare(fewSnapped, Round(fewSnapped, gx::kC8)).max == 0, "C8: 20 colours exactly");
    Check(gx::Compare(few16Snapped, Round(few16Snapped, gx::kC4)).max == 0, "C4: 16 colours exactly");
    const auto c4 = gx::Encode(few16Snapped, gx::kC4);
    Check(c4 && c4->palette && c4->palette->count == 16 && c4->data.size() == 24 * 16 / 2, "C4: 16 entries, 24 x 16 texels");
    const gx::Picture many = Make(96, 80, [](uint32_t x, uint32_t y) {
        return x < 8 && y < 8 ? std::array<uint8_t, 4>{0, 0, 0, 0}
                              : std::array<uint8_t, 4>{static_cast<uint8_t>(x * 2.6), static_cast<uint8_t>(y * 3.1),
                                                       static_cast<uint8_t>((x + y) * 1.4), 255};
    });
    for (const auto& [format, limit] : {std::pair<uint32_t, double>{gx::kC8, 3.0}, {gx::kC4, 14.0}}) {
        const gx::Picture back = Round(many, format);
        const gx::Difference d = gx::Compare(many, back);
        std::printf("gx texture: %s of a 96 x 80 gradient: mean %.2f, max %u\n", gx::FormatName(format), d.mean, d.max);
        Check(d.mean >= 0 && d.mean <= limit, std::string(gx::FormatName(format)) + ": the gradient within mean " + std::to_string(limit));
        Check(!back.rgba.empty() && back.rgba[3] == 0 && back.rgba[(7 * 96 + 7) * 4 + 3] == 0,
              std::string(gx::FormatName(format)) + ": the transparent corner stays transparent");
    }
    // Time: a 424 x 437 picture (the largest select picture) with tens of thousands of colours, in C8 and CMPR.
    const gx::Picture big = Make(424, 437, [](uint32_t x, uint32_t y) {
        return std::array<uint8_t, 4>{static_cast<uint8_t>(x * 0.6), static_cast<uint8_t>(y * 0.58), static_cast<uint8_t>((x ^ y) & 0xFF),
                                      static_cast<uint8_t>(y < 20 ? 0 : 255)};
    });
    for (const uint32_t format : {gx::kC8, gx::kCMPR}) {
        const auto t0 = std::chrono::steady_clock::now();
        const gx::Picture back = Round(big, format);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const gx::Difference d = gx::Compare(big, back);
        std::printf("gx texture: %s of a 424 x 437 picture of many colours: %.0f ms, mean %.2f, max %u\n", gx::FormatName(format), ms, d.mean, d.max);
        Check(d.mean >= 0 && d.mean <= 6, std::string(gx::FormatName(format)) + ": the 424 x 437 picture within mean 6");
    }
    // CMPR.
    const gx::Picture blocks = Make(64, 48, [](uint32_t x, uint32_t y) {
        return ((x >> 2) + (y >> 2)) & 1 ? std::array<uint8_t, 4>{165, 162, 74, 255} : std::array<uint8_t, 4>{24, 243, 247, 255};
    });
    Check(gx::Compare(Round(blocks, gx::kRGB565), Round(Round(blocks, gx::kRGB565), gx::kCMPR)).max == 0,
          "CMPR: blocks of one 565 colour exactly");
    const gx::Difference cm = gx::Compare(many, Round(many, gx::kCMPR));
    std::printf("gx texture: CMPR of the gradient: mean %.2f, max %u\n", cm.mean, cm.max);
    Check(cm.mean <= 2, "CMPR: the gradient within mean 2");
    const gx::Picture half = Make(16, 16, [](uint32_t x, uint32_t) {
        return x < 8 ? std::array<uint8_t, 4>{255, 0, 0, 255} : std::array<uint8_t, 4>{0, 0, 0, 0};
    });
    const gx::Picture halfBack = Round(half, gx::kCMPR);
    Check(!halfBack.rgba.empty() && halfBack.rgba[3] == 255 && halfBack.rgba[(8 * 16 + 12) * 4 + 3] == 0 &&
              halfBack.rgba[0] >= 240,
          "CMPR: opaque red and transparent halves");
    // Refusals.
    std::string error;
    Check(!gx::Encode(Make(0, 4, [](uint32_t, uint32_t) { return std::array<uint8_t, 4>{}; }), gx::kC8, gx::kPaletteRGB5A3, &error),
          "a 0-wide picture is refused");
    Check(!gx::Encode(Make(1025, 1, [](uint32_t, uint32_t) { return std::array<uint8_t, 4>{}; }), gx::kC8, gx::kPaletteRGB5A3, &error),
          "a 1025-wide picture is refused");
    Check(!gx::Encode(few, 7, gx::kPaletteRGB5A3, &error), "format 7 is refused");
    Check(gx::FormatByName("cmpr") == gx::kCMPR && gx::FormatByName("C8") == gx::kC8 && !gx::FormatByName("c16") &&
              gx::PaletteFormatByName("rgb565") == gx::kPaletteRGB565 && !gx::PaletteFormatByName("rgba8"),
          "format names");
    Check(gx::TextureBytes(gx::kC8, 152, 57) == 152 * 60 && gx::TextureBytes(gx::kC4, 104, 23) == 104 * 24 / 2 &&
              gx::TextureBytes(gx::kCMPR, 256, 256) == 32768 && gx::TextureBytes(gx::kRGBA8, 5, 5) == 8 * 8 * 4,
          "texture sizes");
}

void TplAndPng() {
    std::string error;
    gx::Tpl tpl;
    for (const auto& [p, f, pal] : {std::tuple<gx::Picture, uint32_t, uint32_t>{Round(Make(40, 30, [](uint32_t x, uint32_t y) {
                                                                                   return std::array<uint8_t, 4>{static_cast<uint8_t>(x * 6), static_cast<uint8_t>(y * 8), 7, 255};
                                                                               }), gx::kRGB5A3),
                                                                         gx::kC8, gx::kPaletteRGB5A3},
                                    {Make(8, 8, [](uint32_t x, uint32_t) { return std::array<uint8_t, 4>{static_cast<uint8_t>(x * 30), 0, 0, 255}; }), gx::kRGB5A3, 0},
                                    {Make(16, 4, [](uint32_t x, uint32_t) { return std::array<uint8_t, 4>{static_cast<uint8_t>(x * 16), 0, 0, 255}; }), gx::kC4, gx::kPaletteRGB565}}) {
        auto image = gx::Encode(p, f, pal, &error);
        Check(image.has_value(), "tpl: encode " + error);
        if (image) tpl.images.push_back(std::move(*image));
    }
    const std::vector<uint8_t> bytes = gx::WriteTpl(tpl);
    const auto parsed = gx::ParseTpl(bytes.data(), bytes.size(), &error);
    Check(parsed && parsed->images.size() == 3 && parsed->images[2].palette && parsed->images[2].palette->format == gx::kPaletteRGB565 &&
              !parsed->images[1].palette,
          "tpl: three images read back");
    if (parsed) Check(gx::WriteTpl(*parsed) == bytes, "tpl: written again, the same bytes");
    // The layout: table at 0xC, palette headers, palette data from 0x40, image headers, data on 32-byte boundaries.
    // Table at 0xC (three pairs), palette headers of images 0 and 2 at 0x24 / 0x30, palette data from 0x40.
    Check(bytes.size() > 0x40 && bytes[0xB] == 0xC && bytes[0x13] == 0x24 && bytes[0x1B] == 0 && bytes[0x23] == 0x30 &&
              bytes[0x2F] == 0x40,
          "tpl: palette headers after the table, palette data from 0x40");
    Check(!gx::ParseTpl(bytes.data(), 8, &error), "tpl: a short file is refused");
    std::vector<uint8_t> badMagic = bytes;
    badMagic[1] = 0x21;
    Check(!gx::ParseTpl(badMagic.data(), badMagic.size(), &error) && error.find("magic") != std::string::npos, "tpl: another magic is refused");
    // ReplacePictures: image 1 fitted in its own format, image 3 appended (C8), image 5 refused.
    const gx::Picture big = Make(64, 64, [](uint32_t x, uint32_t y) { return std::array<uint8_t, 4>{static_cast<uint8_t>(x * 4), static_cast<uint8_t>(y * 4), 0, 255}; });
    std::vector<gx::PictureEdit> edits(2);
    edits[0].image = 1;
    edits[0].picture = big;
    edits[0].fit = true;
    edits[0].label = "big.png";
    edits[1].image = 3;
    edits[1].picture = big;
    edits[1].label = "more.png";
    std::string detail;
    const auto replaced = gx::ReplacePictures(bytes, edits, &error, &detail);
    const auto back = replaced ? gx::ParseTpl(replaced->data(), replaced->size(), &error) : std::nullopt;
    Check(back && back->images.size() == 4 && back->images[1].width == 8 && back->images[1].format == gx::kRGB5A3 &&
              back->images[3].format == gx::kC8 && back->images[3].width == 64 && back->images[0].data == tpl.images[0].data,
          "replace pictures: image 1 fitted, image 3 appended, image 0 kept");
    std::printf("gx texture: replace detail: %s\n", detail.c_str());
    Check(detail.find("image 1: 8 x 8 RGB5A3 from big.png") != std::string::npos &&
              detail.find("image 3 (appended): 64 x 64 C8 with an RGB5A3 palette from more.png") != std::string::npos &&
              back->images[3].palette && back->images[3].palette->format == gx::kPaletteRGB5A3,
          "replace pictures: the detail");
    edits.resize(1);
    edits[0].image = 5;
    Check(!gx::ReplacePictures(bytes, edits, &error) && error.find("has 3 images") != std::string::npos, "replace pictures: image 5 of 3 is refused");

    // PNG: RGBA with Sub rows; palette + tRNS (4 bits); grey 1 bit; grey + alpha; RGB 16 bits; refusals.
    const gx::Picture rgba = Make(13, 9, [](uint32_t x, uint32_t y) {
        return std::array<uint8_t, 4>{static_cast<uint8_t>(x * 19), static_cast<uint8_t>(y * 27), static_cast<uint8_t>(x ^ y), static_cast<uint8_t>(200 + x)};
    });
    const std::vector<uint8_t> png = PngOf(rgba);
    const auto read = gx::ReadPng(png.data(), png.size(), &error);
    Check(read && gx::Compare(*read, rgba).max == 0 && read->rgba[3] == 200, "png: RGBA 8 bits (filters 0 and 1): " + error);
    const std::vector<uint8_t> indexed = Png(3, 1, 4, 3, {0, 0x01, 0x20}, {10, 20, 30, 40, 50, 60, 70, 80, 90}, {0, 128});
    const auto palette = gx::ReadPng(indexed.data(), indexed.size(), &error);
    Check(palette && palette->rgba == std::vector<uint8_t>{10, 20, 30, 0, 40, 50, 60, 128, 70, 80, 90, 255}, "png: palette 4 bits with tRNS: " + error);
    const std::vector<uint8_t> g1 = Png(10, 1, 1, 0, {0, 0b10100000, 0b01000000});
    const auto grey = gx::ReadPng(g1.data(), g1.size(), &error);
    Check(grey && grey->width == 10 && grey->rgba[0] == 255 && grey->rgba[4] == 0 && grey->rgba[8] == 255 && grey->rgba[36] == 255 &&
              grey->rgba[3] == 255,
          "png: grey 1 bit: " + error);
    const std::vector<uint8_t> ga = Png(2, 1, 8, 4, {0, 100, 50, 200, 250});
    const auto greyAlpha = gx::ReadPng(ga.data(), ga.size(), &error);
    Check(greyAlpha && greyAlpha->rgba == std::vector<uint8_t>{100, 100, 100, 50, 200, 200, 200, 250}, "png: grey + alpha");
    const std::vector<uint8_t> rgb16 = Png(1, 1, 16, 2, {0, 0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC});
    const auto deep = gx::ReadPng(rgb16.data(), rgb16.size(), &error);
    Check(deep && deep->rgba == std::vector<uint8_t>{0x12, 0x56, 0x9A, 255}, "png: RGB 16 bits");
    std::vector<uint8_t> interlaced = Png(1, 1, 8, 6, {0, 1, 2, 3, 4});
    interlaced[8 + 8 + 12] = 1;  // IHDR interlace byte (the CRC is not checked)
    Check(!gx::ReadPng(interlaced.data(), interlaced.size(), &error) && error.find("interlaced") != std::string::npos, "png: Adam7 is refused");
    Check(!gx::ReadPng(png.data(), 20, &error), "png: a cut file is refused");
    const std::vector<uint8_t> notPng = {'G', 'I', 'F', '8', '9', 'a', 0, 0, 0};
    Check(!gx::ReadPng(notPng.data(), notPng.size(), &error) && error == "not a PNG", "png: a GIF is refused");
}

// ---- pack.toml rows ----

std::vector<uint8_t> SyntheticPack(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries) {
    pack::Pack p;
    p.header.bigEndian = false;
    p.header.align = 0x20;
    p.header.indexWidth = 0;
    p.header.keyWords = 5;
    uint64_t serial = 1;
    for (const auto& [name, data] : entries) {
        pack::Item item;
        item.node.name = name;
        item.node.keys = {0x6Eu, 0x21, 2, static_cast<uint32_t>(serial), 0};
        item.chunk = fsm::StoredChunk(data, false);
        item.serial = serial++;
        p.items.push_back(std::move(item));
    }
    std::string error;
    auto bytes = pack::WritePack(p, &error);
    Check(bytes.has_value(), "synthetic pack: " + error);
    return bytes ? *bytes : std::vector<uint8_t>{};
}

std::vector<uint8_t> EntryOf(const std::vector<uint8_t>& packBytes, const std::string& upperName, std::vector<uint32_t>* keys = nullptr) {
    std::string error;
    const auto p = pack::ReadPack(packBytes.data(), packBytes.size(), &error);
    if (!p) return {};
    for (const pack::Item& item : p->items) {
        if (item.directory || item.node.name != upperName) continue;
        std::vector<uint8_t> out;
        if (!pack::UnpackItem(item, out, &error)) return {};
        if (keys) *keys = item.node.keys;
        return out;
    }
    return {};
}

bool HasLine(const std::vector<ReportLine>& lines, const std::string& part) {
    for (const ReportLine& line : lines) {
        if (line.text.find(part) != std::string::npos) return true;
    }
    return false;
}

void Rows() {
    std::vector<std::string> errors;
    const auto rows = ParsePackToml(R"([[entry]]
name = "char_sel_x.tpl"
op = "pictures"
pictures = [ { image = 0, file = "a.png" }, { image = 2, file = "sub/b.PNG", format = "cmpr", palette = "rgb565", fit = true },
             { image = 1, file = "c.png", fit = [152, 57] } ]
)", "pack.toml", errors);
    Check(errors.empty() && rows.size() == 1 && rows[0].op == PackOp::Pictures && rows[0].pictures.size() == 3,
          "toml: a pictures row with three pictures");
    if (rows.size() == 1 && rows[0].pictures.size() == 3) {
        const auto& p = rows[0].pictures;
        Check(p[0].image == 0 && p[0].file == "a.png" && !p[0].format && !p[0].palette && !p[0].fit, "toml: picture 0");
        Check(p[1].image == 2 && p[1].format == gx::kCMPR && p[1].palette == gx::kPaletteRGB565 && p[1].fit, "toml: picture 1");
        Check(p[2].fitSize && p[2].fitSize->first == 152 && p[2].fitSize->second == 57, "toml: picture 2's fit size");
    }
    const std::pair<const char*, const char*> bad[] = {
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\n", "op = \"pictures\" needs pictures"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"a.tga\" } ]\n", "file must name a .png"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\npictures = [ { file = \"a.png\" } ]\n", "needs an image"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\npictures = [ { image = 0 } ]\n", "needs a file"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"a.png\", format = \"c16\" } ]\n", "format must be one of"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"a.png\", palette = \"rgba8\" } ]\n", "palette must be one of"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"a.png\", fit = [0, 4] } ]\n", "fit = [w, h] takes 1 to 1024"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"a.png\", size = 3 } ]\n", "unknown pictures key 'size'"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"pictures\"\nfile = \"x.tpl\"\npictures = [ { image = 0, file = \"a.png\" } ]\n", "takes no file, type or keys"},
        {"[[entry]]\nname = \"a.tpl\"\nop = \"replace\"\nfile = \"x.tpl\"\npictures = [ { image = 0, file = \"a.png\" } ]\n", "pictures belongs to op = \"pictures\""},
    };
    for (const auto& [text, want] : bad) {
        errors.clear();
        const auto r = ParsePackToml(text, "pack.toml", errors);
        const bool found = std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.find(want) != std::string::npos; });
        Check(r.empty() && found, std::string("toml: refused with \"") + want + "\"" + (errors.empty() ? "" : " (got: " + errors[0] + ")"));
    }
}

void Build() {
    // A pack with a two-image TPL entry and another entry; mod m1 replaces image 0, mod m2 image 1 (both apply).
    gx::Tpl tpl;
    const gx::Picture grey = Make(16, 8, [](uint32_t, uint32_t) { return std::array<uint8_t, 4>{128, 128, 128, 255}; });
    for (int i = 0; i < 2; ++i) {
        auto image = gx::Encode(grey, gx::kC8);
        if (image) tpl.images.push_back(*image);
    }
    tpl.images[1].wrapS = 1;
    const std::vector<uint8_t> tplBytes = gx::WriteTpl(tpl);
    const std::vector<uint8_t> other = {1, 2, 3, 4};
    PackBuildInput input;
    input.pack = "/buff/char/char_sel_x.pac";
    input.base = SyntheticPack({{"CHAR_SEL_X.TPL", tplBytes}, {"OTHER.BIN", other}});
    const fs::path root = g_base / "build";
    const gx::Picture red = Make(20, 10, [](uint32_t x, uint32_t) { return std::array<uint8_t, 4>{255, 0, 0, static_cast<uint8_t>(x < 2 ? 0 : 255)}; });
    const gx::Picture blue = Make(32, 16, [](uint32_t, uint32_t) { return std::array<uint8_t, 4>{0, 0, 255, 255}; });
    WriteFile(root / "m1" / "red.png", PngOf(red));
    WriteFile(root / "m2" / "blue.png", PngOf(blue));
    WriteFile(root / "m2" / "bad.png", std::string("not a png"));
    std::vector<std::string> errors;
    const auto layer = [&](size_t index, const std::string& id, const std::string& text) {
        PackLayer l;
        l.layer = index;
        l.id = id;
        l.file.pack = "buff/char/char_sel_x.pac";
        l.file.toml = root / id / "pack.toml";
        l.file.shown = "packs/oga2.apf/buff/char/char_sel_x.pac/pack.toml";
        l.file.rows = ParsePackToml(text, l.file.shown, errors);
        return l;
    };
    input.layers.push_back(layer(0, "m1", "[[entry]]\nname = \"char_sel_x.tpl\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"red.png\" } ]\n"));
    input.layers.push_back(layer(1, "m2", "[[entry]]\nname = \"char_sel_x.tpl\"\nop = \"pictures\"\npictures = [ { image = 1, file = \"blue.png\", format = \"rgb5a3\", fit = true } ]\n"
                                          "[[entry]]\nname = \"char_sel_x.tpl\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"bad.png\" } ]\n"
                                          "[[entry]]\nname = \"other.bin\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"blue.png\" } ]\n"
                                          "[[entry]]\nname = \"char_sel_x.tpl\"\nop = \"pictures\"\npictures = [ { image = 7, file = \"blue.png\" } ]\n"));
    Check(errors.empty(), "build: the rows parse");
    const PackBuildResult r = BuildPack(input);
    for (const ReportLine& line : r.report) std::printf("gx texture: build: %s: %s\n", line.mod.c_str(), line.text.c_str());
    for (const PackEdit& e : r.edits) std::printf("gx texture: build: edit %s %s by %s: %s\n", e.op.c_str(), e.entry.c_str(), e.mod.c_str(), e.detail.c_str());
    Check(r.bytes.has_value() && r.edits.size() == 2 && r.mods == std::vector<std::string>{"m1", "m2"}, "build: two pictures rows applied");
    Check(HasLine(r.report, "bad.png: not a PNG (row skipped)"), "build: a file that is no PNG is an error");
    Check(HasLine(r.report, "other.bin: the entry is not a GX TPL"), "build: an entry that is no TPL is an error");
    Check(HasLine(r.report, "image 7: the TPL has 2 images"), "build: image 7 of 2 is an error");
    if (!r.bytes) return;
    std::vector<uint32_t> keys;
    const std::vector<uint8_t> entry = EntryOf(*r.bytes, "CHAR_SEL_X.TPL", &keys);
    const auto back = gx::ParseTpl(entry.data(), entry.size());
    Check(back && back->images.size() == 2, "build: the entry is a TPL of two images");
    Check(keys.size() == 5 && keys[1] == 0x21 && keys[2] == 2 && keys[3] == 1, "build: the entry's keys stay");
    Check(EntryOf(*r.bytes, "OTHER.BIN") == other, "build: the other entry stays");
    if (!back || back->images.size() != 2) return;
    const auto p0 = gx::Decode(back->images[0]);
    const auto p1 = gx::Decode(back->images[1]);
    Check(back->images[0].format == gx::kC8 && back->images[0].width == 20 && p0 && gx::Compare(*p0, red).max == 0,
          "build: image 0 is m1's red picture in C8 (its size)");
    Check(back->images[1].format == gx::kRGB5A3 && back->images[1].width == 16 && back->images[1].height == 8 &&
              back->images[1].wrapS == 1 && !back->images[1].palette && p1 && p1->rgba[2] == 255,
          "build: image 1 is m2's blue picture fitted to 16 x 8 in RGB5A3, wrap kept");
}

// ---- the disc ----

fs::path DiscApf() {
    if (const char* env = std::getenv("OPGA_TEST_DISC_APF")) return fs::path(env);
#ifdef OPGA_TEST_DISC_APF
    return fs::path(OPGA_TEST_DISC_APF);
#else
    return {};
#endif
}

void Disc() {
    const fs::path apf = DiscApf();
    std::error_code ec;
    if (apf.empty() || !fs::is_regular_file(apf, ec)) {
        std::printf("gx texture: no extracted disc at %s; the disc checks are skipped\n", apf.string().c_str());
        return;
    }
    const auto started = std::chrono::steady_clock::now();
    const std::vector<uint8_t> head = ReadFile(apf, 0, 0x5800);
    std::string error;
    const auto header = fsm::ParseHeader(head.data(), head.size(), &error);
    std::vector<uint8_t> table;
    if (!header || !fsm::UnpackChunk(head.data() + header->TableStart(), head.size() - header->TableStart(), table)) {
        Check(false, "disc: the oga2.apf table");
        return;
    }
    const fsm::WalkResult walk = fsm::GameWalk(table, *header);
    const auto packOf = [&](const std::string& path) -> std::vector<uint8_t> {
        const fsm::ListEntry* e = fsm::GameFind(walk.list, path);
        if (!e) return {};
        return ReadFile(apf, header->DataStart() + uint64_t{e->block} * header->align, e->size);
    };
    const char* samples[] = {"buff/char/char_sel_nam.pac", "buff/char/char_sel_zor.pac", "battle/vs/eng_nam_1p.pac",
                             "battle/vs/eng_luf_1p.pac", "buff/char/nam/sp_nam.pac", "buff/char/luf/sp_luf.pac",
                             "battle/pause/cmd_nam.pac_eng", "battle/vs/vs_nam_1p.pac", "battle/battle.pac", "arena/ace_00.pac",
                             "stage/sfx_a_0.pac"};
    struct Stat {
        size_t images = 0;
        uint64_t texels = 0;
        double worst = 0;
        uint32_t max = 0;
    };
    std::map<std::string, Stat> stats;
    size_t tpls = 0, identical = 0;
    for (const char* path : samples) {
        const std::vector<uint8_t> bytes = packOf(path);
        const auto p = pack::ReadPack(bytes.data(), bytes.size(), &error);
        if (!p) {
            Check(false, std::string("disc: ") + path + " reads as a pack");
            continue;
        }
        for (const pack::Item& item : p->items) {
            if (item.directory) continue;
            const std::string name = fsm::GameLower(item.node.name);
            if (name.size() < 4 || name.compare(name.size() - 4, 4, ".tpl") != 0) continue;
            if (std::string(path) == "stage/sfx_a_0.pac" && name != "stg_sfxnam.tpl" && name != "stg_sfxluf.tpl" && name != "stg_sfxzor.tpl") continue;
            std::vector<uint8_t> data;
            if (!pack::UnpackItem(item, data, &error)) continue;
            const auto tpl = gx::ParseTpl(data.data(), data.size(), &error);
            if (!tpl) continue;
            ++tpls;
            if (gx::WriteTpl(*tpl) == data) ++identical;
            else Check(false, std::string("disc: ") + path + "#" + name + " written again is not byte-identical");
            for (size_t i = 0; i < tpl->images.size(); ++i) {
                const gx::Image& im = tpl->images[i];
                const auto first = gx::Decode(im, &error);
                if (!first) {
                    Check(false, std::string("disc: ") + path + "#" + name + " image " + std::to_string(i) + " decodes");
                    continue;
                }
                const auto again = gx::Encode(*first, im.format, im.palette ? im.palette->format : gx::kPaletteRGB5A3, &error);
                const auto second = again ? gx::Decode(*again) : std::nullopt;
                if (!second) {
                    Check(false, std::string("disc: ") + path + "#" + name + " image " + std::to_string(i) + " encodes: " + error);
                    continue;
                }
                const gx::Difference d = gx::Compare(*first, *second);
                std::string key = gx::FormatName(im.format);
                if (im.palette) key += std::string("+") + gx::PaletteFormatName(im.palette->format);
                Stat& s = stats[key];
                ++s.images;
                s.texels += uint64_t{im.width} * im.height;
                s.worst = std::max(s.worst, d.mean);
                s.max = std::max(s.max, d.max);
                const bool exact = im.format != gx::kCMPR;
                if (exact ? d.max != 0 : (d.mean > 1.0 || d.max > 48)) {
                    Check(false, std::string("disc: ") + path + "#" + name + " image " + std::to_string(i) + " (" + key +
                                     "): decode -> encode -> decode mean " + std::to_string(d.mean) + " max " + std::to_string(d.max));
                }
            }
        }
    }
    std::printf("gx texture: disc: %zu TPL entries of %zu packs, %zu written again byte-identical\n", tpls, std::size(samples), identical);
    for (const auto& [key, s] : stats) {
        std::printf("gx texture: disc: %s: %zu images, %llu texels, round trip worst mean %.3f, worst max %u\n", key.c_str(), s.images,
                    static_cast<unsigned long long>(s.texels), s.worst, s.max);
    }
    for (const char* need : {"C4+RGB5A3", "C8+RGB5A3", "CMPR", "IA4", "RGB5A3"}) {
        Check(stats.count(need) != 0, std::string("disc: a ") + need + " image among the samples");
    }
    Check(tpls == 51 && identical == tpls, "disc: 51 TPL entries, all written again byte-identical");

    // A pictures row over the disc's buff/char/char_sel_nam.pac: image 0 from a 208 x 428 picture, the rest kept.
    const fs::path root = g_base / "disc";
    const gx::Picture art = Make(208, 428, [](uint32_t x, uint32_t y) {
        if (x < 4 || y < 4) return std::array<uint8_t, 4>{0, 0, 0, 0};
        return x < 40 && y < 40 ? std::array<uint8_t, 4>{255, 255, 255, 255} : std::array<uint8_t, 4>{0, 200, 80, 255};
    });
    WriteFile(root / "m" / "select0.png", PngOf(art));
    PackBuildInput input;
    input.pack = "/buff/char/char_sel_nam.pac";
    input.base = packOf("buff/char/char_sel_nam.pac");
    std::vector<std::string> errors;
    PackLayer l;
    l.id = "m";
    l.file.pack = "buff/char/char_sel_nam.pac";
    l.file.toml = root / "m" / "pack.toml";
    l.file.shown = "packs/oga2.apf/buff/char/char_sel_nam.pac/pack.toml";
    l.file.rows = ParsePackToml("[[entry]]\nname = \"char_sel_nam.tpl\"\nop = \"pictures\"\npictures = [ { image = 0, file = \"select0.png\" } ]\n",
                                l.file.shown, errors);
    input.layers.push_back(l);
    const PackBuildResult r = BuildPack(input);
    for (const PackEdit& e : r.edits) std::printf("gx texture: disc: edit %s %s: %s\n", e.op.c_str(), e.entry.c_str(), e.detail.c_str());
    Check(r.bytes.has_value() && r.report.empty(), "disc: the pictures row over char_sel_nam.pac applies");
    if (r.bytes) {
        const std::vector<uint8_t> vanillaEntry = [&] {
            const auto p = pack::ReadPack(input.base.data(), input.base.size());
            std::vector<uint8_t> out;
            for (const pack::Item& item : p->items) {
                if (!item.directory && item.node.name == "CHAR_SEL_NAM.TPL") pack::UnpackItem(item, out);
            }
            return out;
        }();
        const std::vector<uint8_t> entry = EntryOf(*r.bytes, "CHAR_SEL_NAM.TPL");
        const auto mine = gx::ParseTpl(entry.data(), entry.size());
        const auto vanilla = gx::ParseTpl(vanillaEntry.data(), vanillaEntry.size());
        Check(mine && vanilla && mine->images.size() == 5 && entry.size() == vanillaEntry.size(), "disc: five images, the vanilla size");
        if (mine && vanilla && mine->images.size() == 5) {
            const auto p0 = gx::Decode(mine->images[0]);
            Check(p0 && gx::Compare(*p0, Round(art, gx::kRGB5A3)).max == 0 && mine->images[0].format == gx::kC8,
                  "disc: image 0 is the picture (in RGB5A3 colours), C8");
            bool kept = true;
            for (size_t i = 1; i < 5; ++i) kept = kept && mine->images[i].data == vanilla->images[i].data && mine->images[i].palette->data == vanilla->images[i].palette->data;
            Check(kept, "disc: images 1-4 keep the disc's texels and palettes");
        }
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::printf("gx texture: disc checks took %.1f s\n", seconds);
}

}  // namespace

int main() {
    std::error_code ec;
    g_base = test::RunTempDir("opga_gx_texture_tests");
    fs::remove_all(g_base, ec);
    fs::create_directories(g_base, ec);
    Formats();
    TplAndPng();
    Rows();
    Build();
    Disc();
    fs::remove_all(g_base, ec);
    if (g_failures != 0) {
        std::fprintf(stderr, "%d gx texture check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("gx texture: all checks passed\n");
    return 0;
}
