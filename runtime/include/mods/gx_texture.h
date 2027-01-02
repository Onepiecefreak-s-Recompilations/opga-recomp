#pragma once

// GX textures, GX TPL files and PNG pictures for mod packs (P244; docs/mod-system-phase6.md "P244: pictures in packs").
// Pure: no guest memory, no aurora (the PNG reader inflates with fsm::DecodeMethod7), so the platform test build has it.
// The Node port is tools/gxtex.mjs (command line tools/tpl.mjs); both encode alike.
//
// A pack.toml row (mods/pack_edit.h) re-encodes images of a TPL entry from a mod's PNGs when the runtime composes the
// pack, so a mod ships pictures, never the game's bytes:
//
//   [[entry]]
//   name = "char_sel_nam.tpl"
//   op = "pictures"
//   pictures = [
//     { image = 0, file = "select0.png" },                       # in the image's own format (here C8, RGB5A3 palette)
//     { image = 1, file = "name.png", format = "c4", fit = true }, # fitted to the image's size
//   ]
//
// TPL: u32 magic 0x0020AF30, u32 count, u32 table offset (0xC); table of {image header, palette header or 0}; image
// header 0x24 bytes (u16 height, u16 width, u32 format, u32 data, wrap s / t, min / mag filter, f32 LOD bias, u8 edge
// LOD, min LOD, max LOD, unpacked); palette header 0xC bytes (u16 count, u8 unpacked, u8 pad, u32 format 0 IA8 / 1
// RGB565 / 2 RGB5A3, u32 data). WriteTpl lays a file out as the game's menu TPLs are (read from the disc's oga2.apf,
// 2027-01-02): header, table, the palette headers, the palette data from a 32-byte boundary (only when there are
// palettes), the image headers, the image data from a 32-byte boundary, each image on one. A parsed game TPL written
// again is byte-identical (51 of 51 entries of the samples in tools/tpl.mjs selftest and opga_gx_texture_tests).
//
// Texel layouts: blocks of 32 bytes in raster order, texels in raster order in a block: I4 / C4 / CMPR 8 x 8, I8 / IA4 /
// C8 8 x 4, IA8 / RGB565 / RGB5A3 / C14X2 4 x 4, RGBA8 4 x 4 in 64 bytes (AR pairs, then GB pairs). 4-bit texels: high
// nibble left. IA4: high nibble alpha; IA8: alpha byte first. CMPR: four DXT1 blocks per 8 x 8 (top left, top right,
// bottom left, bottom right), big-endian RGB565 colours, index rows MSB first; colour 0 > colour 1 gives four colours
// (2 = (5 c0 + 3 c1) / 8, 3 = (3 c0 + 5 c1) / 8), else three and a transparent index 3. Decoding follows aurora
// (third_party/aurora/lib/gfx/texture_convert.cpp), which draws the recompilation's textures.
//
// Encoding: C4 / C8 take the picture's colours as palette colours (RGB5A3 by default) exactly when there are at most
// 16 / 256 of them, else median cut and k-means on premultiplied RGBA; fully transparent pixels keep one fully transparent
// entry. The palette is written with 16 / 256 entries. RGB5A3 picks the RGB555 form for 3-bit alpha 7 unless the
// A3RGB444 form is nearer. Intensity = (77 R + 150 G + 29 B + 128) >> 8. CMPR: per 4 x 4 block the principal-axis and
// bounding-box endpoint pairs, refined by least squares, both modes tried (the 3-colour mode only when a texel has
// alpha < 128). Decoding a game texture and encoding it in its own format gives the same pixels for C4, C8, IA4 and
// RGB5A3, and for CMPR a mean difference of at most 0.22 (opga_gx_texture_tests on the disc's files).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::gx {

inline constexpr uint32_t kTplMagic = 0x0020AF30;

enum : uint32_t {
    kI4 = 0, kI8 = 1, kIA4 = 2, kIA8 = 3, kRGB565 = 4, kRGB5A3 = 5, kRGBA8 = 6, kC4 = 8, kC8 = 9, kC14X2 = 10, kCMPR = 14,
};
enum : uint32_t { kPaletteIA8 = 0, kPaletteRGB565 = 1, kPaletteRGB5A3 = 2 };

// A picture: straight alpha, 8 bits a channel, rows from the top.
struct Picture {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

struct Palette {
    uint16_t count = 0;
    uint8_t unpacked = 0, pad = 0;
    uint32_t format = kPaletteRGB5A3;
    std::vector<uint8_t> data;  // count big-endian u16
};

struct Image {
    uint16_t width = 0, height = 0;
    uint32_t format = 0;
    uint32_t wrapS = 0, wrapT = 0, minFilter = 1, magFilter = 1;
    float lodBias = 0;
    uint8_t edgeLod = 0, minLod = 0, maxLod = 0, unpacked = 0;
    std::vector<uint8_t> data;      // the texels of all levels (max LOD + 1)
    std::optional<Palette> palette;
};

struct Tpl {
    std::vector<Image> images;
};

// "c8", "CMPR", "rgb5a3" ... -> the format; nothing for another name.
std::optional<uint32_t> FormatByName(std::string_view name);
std::optional<uint32_t> PaletteFormatByName(std::string_view name);
const char* FormatName(uint32_t format);         // "C8"; "?" for an unknown one
const char* PaletteFormatName(uint32_t format);  // "RGB5A3"
bool IsPaletted(uint32_t format);                // C4, C8, C14X2
// Bytes of one level of w x h texels (padded to whole blocks); 0 for an unknown format.
uint32_t TextureBytes(uint32_t format, uint32_t width, uint32_t height);

std::optional<Tpl> ParseTpl(const uint8_t* data, size_t size, std::string* error = nullptr);
std::vector<uint8_t> WriteTpl(const Tpl& tpl);

std::optional<Picture> Decode(const Image& image, std::string* error = nullptr);
// The image of `picture` in `format` (header fields: wrap clamp, filter linear, LOD 0); a paletted format gets a
// palette of `paletteFormat`. Refused: a size of 0 or over 1024, C14X2 with more than 16,384 colours, an unknown format.
std::optional<Image> Encode(const Picture& picture, uint32_t format, uint32_t paletteFormat = kPaletteRGB5A3,
                            std::string* error = nullptr);
// Area average of the premultiplied pixels.
Picture Fit(const Picture& picture, uint32_t width, uint32_t height);

// A PNG (colour types 0, 2, 3, 4, 6; bit depths 1-16; not interlaced) as RGBA.
std::optional<Picture> ReadPng(const uint8_t* data, size_t size, std::string* error = nullptr);

// One image of a TPL re-encoded from a picture: `image` < count replaces it (its format and palette format unless
// given, its wrap / filter / LOD bias kept, LOD 0), `image` == count appends one (C8 with an RGB5A3 palette unless given,
// the last image's header fields). `fit` fits the picture to the image's size first, `fitSize` to that size.
struct PictureEdit {
    uint32_t image = 0;
    Picture picture;
    std::optional<uint32_t> format, paletteFormat;
    bool fit = false;
    std::optional<std::pair<uint32_t, uint32_t>> fitSize;
    std::string label;  // for the detail ("select0.png")
};
// The TPL with the edits applied in order and written again (WriteTpl); nothing and `error` when the bytes are no TPL
// or an edit is refused. `detail` gets one "image <i>: <w> x <h> <format> from <label>" per edit.
std::optional<std::vector<uint8_t>> ReplacePictures(const std::vector<uint8_t>& tpl, const std::vector<PictureEdit>& edits,
                                                    std::string* error = nullptr, std::string* detail = nullptr);

// Mean and largest difference over the RGBA channels of two pictures of one size (texels transparent in both count as
// equal); mean -1 for different sizes.
struct Difference {
    double mean = 0;
    uint32_t max = 0;
    uint64_t differing = 0;
};
Difference Compare(const Picture& a, const Picture& b);

}  // namespace mods::gx
