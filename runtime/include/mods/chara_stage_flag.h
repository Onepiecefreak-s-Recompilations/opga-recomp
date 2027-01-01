#pragma once

// A mod fighter's own pirate flag on stage 0x12 (P194; docs/mod-system-phase6.md step 2 "P194"; mods/chara_stage.h).
//
// character.toml:
//
//   [files]
//   stage_flag = "flag.png"    # a PNG (fitted to 256 x 256, GX RGBA8) or a GX TPL (its first image, as written)
//
// What the game does (Ghidra opga, read-only, 2027-01-01):
//   - stage/sfx_a_0.pac holds one stg_sfx<code>.tpl per vanilla code (entry type 0x23, key 1): one image each, 256 x 256
//     CMPR (14), no palette, wrap clamp / clamp, filter linear / linear, LOD 0 0 0 (read from the disc's oga2.apf);
//   - StageUnpac::UnpackStageTextures 8012ACCC loads the chunk whose name holds GetCharaCode(GetPlayerCharacter
//     8005A460(player)) into group 9 slot player * entry[+0x18] + 6 (TexMan::LoadGroup 802CCE24: record +0 the entry
//     through TexObj::AttachHeader, +4 the chunk's block (image 0), +0xC the format, +0x10 / +0x12 width / height);
//   - StageObjSfx::InitFlags 80110B7C puts TexMan::Get(9, 6) / (9, 7) on sfx_flag1pShape / sfx_flag2pShape
//     (LMDisp::SetTexReplaceObject 802D4C30: material +0x6C = the record); LMDisp::LoadTexture 802D1A98 reads record
//     word 0 on every draw of the material (802D1BC0) and takes TexObj::InitGXTexObj 802CCBD4 when the entry's palette
//     word (+4) is 0, TexObj::InitGXTexObjCI 802CCAD4 (palette header: +0 count u16, +4 format, +8 data) otherwise;
//   - TexMan::Close 802CC228 calls TexObj::Destroy 802CCA74 on each record whose +4 is nonzero: it frees +4 and clears
//     the record. Word 0 is never freed.
// So after the game's body ran, the fighter's slot record word 0 may point at an entry of the runtime's own (in mod
// RAM): the chunk the base's code loaded stays in +4 and is freed as before.

#include "mods/stage_pages.h"
#include "mods/tables.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mods::chara_stage {

inline constexpr uint32_t kFlagWidth = 256, kFlagHeight = 256;  // stg_sfx<code>.tpl's image
inline constexpr uint32_t kFormatRgba8 = 6;
// The block in mod RAM: +0 the entry (image header, palette header or 0), +0x20 the image header (0x24 bytes, the TPL
// layout), +0x48 the palette header (0xC bytes), texels from +0x60, the palette's data after them (32-byte aligned).
inline constexpr uint32_t kFlagHeader = 0x20, kFlagPaletteHeader = 0x48, kFlagData = 0x60;

struct FlagTexture {
    uint16_t width = 0, height = 0;
    uint32_t format = 0;
    std::vector<uint8_t> header;      // 0x24 bytes: height, width, format, data (written by FlagBlock), wrap, filter, LOD
    std::vector<uint8_t> texels;
    std::vector<uint8_t> palette;     // 0xC bytes (count, unpacked, format, data), or empty
    std::vector<uint8_t> paletteData;
};

// Bytes of `levels` mip levels of a w x h texture of GX format `format` (32-byte blocks: 8 x 8 texels for I4, C4 and
// CMPR, 8 x 4 for I8, IA4 and C8, 4 x 4 for IA8, RGB565, RGB5A3 and C14X2; RGBA8 64 bytes a 4 x 4 block); 0 for an
// unknown format.
uint32_t TextureBytes(uint32_t format, uint32_t width, uint32_t height, uint32_t levels);
// A PNG's pixels, fitted to 256 x 256 (stage_pages::Fit), as GX RGBA8; wrap clamp and filter linear as the game's flags.
FlagTexture FlagFromRgba(const stage_pages::Image& image);
// The first image of a GX TPL (magic 0x0020AF30), header as written; nullopt (and `why`) for a file that is none.
std::optional<FlagTexture> FlagFromTpl(const std::vector<uint8_t>& bytes, std::string& why);
// The block's bytes for guest address `base` (32-byte aligned).
std::vector<uint8_t> FlagBlock(const FlagTexture& texture, uint32_t base);
// Points the TexMan record at `record` (0x18 bytes) at the block's entry: word 0 = base, +0xC format, +0x10 / +0x12 width
// and height (as LoadGroup writes them); +4 (the game's chunk, freed by TexMan::Close) is kept. False when the memory
// refuses.
bool ApplyFlag(tables::GuestMemory& memory, uint32_t record, uint32_t base, const FlagTexture& texture);

}  // namespace mods::chara_stage
