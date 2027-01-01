// A mod fighter's own pirate flag on stage 0x12: the texture and its block (runtime/include/mods/chara_stage_flag.h; P194).
// Pure: no guest memory but the GuestMemory of ApplyFlag.
#include "mods/chara_stage_flag.h"

#include <algorithm>
#include <cstring>

namespace mods::chara_stage {
// Named, not anonymous: the named namespace keeps these helpers from clashing with any file of the same unity chunk.
namespace flag_bytes {

uint32_t Be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }
uint16_t Be16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }

void Put32(std::vector<uint8_t>& out, size_t at, uint32_t v) {
    out[at] = static_cast<uint8_t>(v >> 24);
    out[at + 1] = static_cast<uint8_t>(v >> 16);
    out[at + 2] = static_cast<uint8_t>(v >> 8);
    out[at + 3] = static_cast<uint8_t>(v);
}
void Put16(std::vector<uint8_t>& out, size_t at, uint16_t v) {
    out[at] = static_cast<uint8_t>(v >> 8);
    out[at + 1] = static_cast<uint8_t>(v);
}

constexpr uint32_t Align32(uint32_t v) { return (v + 31u) & ~31u; }

// Palette bytes of a TPL palette header: count entries of 16 bits (IA8, RGB565, RGB5A3).
uint32_t PaletteBytes(uint16_t count) { return uint32_t{count} * 2u; }

}  // namespace flag_bytes
using namespace flag_bytes;

uint32_t TextureBytes(uint32_t format, uint32_t width, uint32_t height, uint32_t levels) {
    uint32_t bw = 0, bh = 0, block = 32;
    switch (format) {
    case 0: case 8: case 14: bw = 8; bh = 8; break;           // I4, C4, CMPR
    case 1: case 2: case 9: bw = 8; bh = 4; break;            // I8, IA4, C8
    case 3: case 4: case 5: case 10: bw = 4; bh = 4; break;   // IA8, RGB565, RGB5A3, C14X2
    case 6: bw = 4; bh = 4; block = 64; break;                // RGBA8
    default: return 0;
    }
    uint32_t total = 0;
    for (uint32_t level = 0; level < std::max(levels, 1u); ++level) {
        const uint32_t w = std::max(1u, width >> level), h = std::max(1u, height >> level);
        total += ((w + bw - 1) / bw) * ((h + bh - 1) / bh) * block;
    }
    return total;
}

FlagTexture FlagFromRgba(const stage_pages::Image& image) {
    const stage_pages::Image fitted =
        image.width == kFlagWidth && image.height == kFlagHeight ? image : stage_pages::Fit(image, kFlagWidth, kFlagHeight);
    FlagTexture texture;
    texture.width = static_cast<uint16_t>(kFlagWidth);
    texture.height = static_cast<uint16_t>(kFlagHeight);
    texture.format = kFormatRgba8;
    texture.texels = stage_pages::Rgba8Tiles(fitted);
    texture.header.assign(0x24, 0);
    Put16(texture.header, 0, texture.height);
    Put16(texture.header, 2, texture.width);
    Put32(texture.header, 4, kFormatRgba8);
    Put32(texture.header, 0xC, 0);     // wrap S / T clamp, as every stg_sfx<code>.tpl
    Put32(texture.header, 0x10, 0);
    Put32(texture.header, 0x14, 1);    // min / mag filter linear
    Put32(texture.header, 0x18, 1);
    return texture;                    // LOD bias 0.0, edge LOD 0, min / max LOD 0 0 (no mipmap)
}

std::optional<FlagTexture> FlagFromTpl(const std::vector<uint8_t>& bytes, std::string& why) {
    if (bytes.size() < 0x14 || Be32(bytes.data()) != 0x0020AF30u) {
        why = "not a TPL (no 0x0020AF30 magic)";
        return std::nullopt;
    }
    const uint32_t count = Be32(bytes.data() + 4), table = Be32(bytes.data() + 8);
    if (count == 0 || table > bytes.size() || bytes.size() - table < 8) {
        why = "the TPL has no image";
        return std::nullopt;
    }
    const uint32_t headerAt = Be32(bytes.data() + table), paletteAt = Be32(bytes.data() + table + 4);
    if (headerAt > bytes.size() || bytes.size() - headerAt < 0x24) {
        why = "image 0's header lies outside the file";
        return std::nullopt;
    }
    FlagTexture texture;
    texture.header.assign(bytes.begin() + headerAt, bytes.begin() + headerAt + 0x24);
    texture.height = Be16(bytes.data() + headerAt);
    texture.width = Be16(bytes.data() + headerAt + 2);
    texture.format = Be32(bytes.data() + headerAt + 4);
    const uint32_t dataAt = Be32(bytes.data() + headerAt + 8);
    const uint8_t minLod = bytes[headerAt + 0x21], maxLod = bytes[headerAt + 0x22];
    const uint32_t levels = maxLod > minLod ? uint32_t{maxLod} - minLod + 1 : 1u;
    const uint32_t size = TextureBytes(texture.format, texture.width, texture.height, levels);
    if (texture.width == 0 || texture.height == 0 || texture.width > 1024 || texture.height > 1024) {
        why = "image 0 is " + std::to_string(texture.width) + " x " + std::to_string(texture.height) + " (1 to 1024 each)";
        return std::nullopt;
    }
    if (size == 0) {
        why = "image 0 has GX format " + std::to_string(texture.format) + ", which the flag cannot draw";
        return std::nullopt;
    }
    if (dataAt > bytes.size() || bytes.size() - dataAt < size) {
        why = "image 0's texels (" + std::to_string(size) + " bytes) run past the file's end";
        return std::nullopt;
    }
    texture.texels.assign(bytes.begin() + dataAt, bytes.begin() + dataAt + size);
    const bool indexed = texture.format == 8 || texture.format == 9 || texture.format == 10;
    if (indexed != (paletteAt != 0)) {
        why = indexed ? "image 0 is colour-indexed but has no palette" : "image 0 has a palette but is not colour-indexed";
        return std::nullopt;
    }
    if (indexed) {
        if (paletteAt > bytes.size() || bytes.size() - paletteAt < 0xC) {
            why = "image 0's palette header lies outside the file";
            return std::nullopt;
        }
        texture.palette.assign(bytes.begin() + paletteAt, bytes.begin() + paletteAt + 0xC);
        const uint16_t entries = Be16(bytes.data() + paletteAt);
        const uint32_t paletteData = Be32(bytes.data() + paletteAt + 8), paletteSize = PaletteBytes(entries);
        if (entries == 0 || paletteData > bytes.size() || bytes.size() - paletteData < paletteSize) {
            why = "image 0's palette (" + std::to_string(entries) + " entries) runs past the file's end";
            return std::nullopt;
        }
        texture.paletteData.assign(bytes.begin() + paletteData, bytes.begin() + paletteData + paletteSize);
    }
    return texture;
}

std::vector<uint8_t> FlagBlock(const FlagTexture& texture, uint32_t base) {
    const uint32_t texels = Align32(static_cast<uint32_t>(texture.texels.size()));
    const uint32_t paletteAt = kFlagData + texels;
    const uint32_t size = paletteAt + Align32(static_cast<uint32_t>(texture.paletteData.size()));
    std::vector<uint8_t> out(size, 0);
    Put32(out, 0, base + kFlagHeader);
    Put32(out, 4, texture.palette.empty() ? 0 : base + kFlagPaletteHeader);
    std::copy(texture.header.begin(), texture.header.begin() + std::min<size_t>(0x24, texture.header.size()), out.begin() + kFlagHeader);
    Put32(out, kFlagHeader + 8, base + kFlagData);
    if (!texture.palette.empty()) {
        std::copy(texture.palette.begin(), texture.palette.begin() + std::min<size_t>(0xC, texture.palette.size()), out.begin() + kFlagPaletteHeader);
        Put32(out, kFlagPaletteHeader + 8, base + paletteAt);
        std::copy(texture.paletteData.begin(), texture.paletteData.end(), out.begin() + paletteAt);
    }
    std::copy(texture.texels.begin(), texture.texels.end(), out.begin() + kFlagData);
    return out;
}

bool ApplyFlag(tables::GuestMemory& memory, uint32_t record, uint32_t base, const FlagTexture& texture) {
    std::vector<uint8_t> words(0x18, 0);
    if (!memory.Read(record, words.data(), words.size())) return false;
    Put32(words, 0, base);
    Put32(words, 0xC, texture.format);
    Put16(words, 0x10, texture.width);
    Put16(words, 0x12, texture.height);
    return memory.Write(record, words.data(), words.size());
}

}  // namespace mods::chara_stage
