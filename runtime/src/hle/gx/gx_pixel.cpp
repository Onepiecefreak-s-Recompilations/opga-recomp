// gx_pixel.cpp - Pixel Processing, Blending, and Fog
#include "gx_internal.h"

// Ported from the Lost in Shadow recompilation (shared vault: synthesis/shared-hle-runtime).
// The SDK keeps cmode0 (blend / dither / colour and alpha update, __GXData+0x1D0 on GameCube) and cmode1 (dst alpha,
// __GXData+0x1D4) in its guest shadow, and game code can read them back (Lost in Shadow inlines a
// GXGetAlphaUpdate-style read of the alpha-update bit around its shadow pass). These HLEs program Aurora directly,
// so they mirror the fields into the guest shadow the way the SDK setters do. Only the game thread writes it: the
// GX worker replays the same calls later.
static void MirrorGxDataField(uint32_t offset, uint32_t regId, uint32_t shift, uint32_t width, uint32_t value) {
    if (GxWorker::OnWorker()) {
        return;
    }
    try {
        const uint32_t gd = Memory::Read32(kGXDataPtrAddr);
        if (gd == 0) {
            return;
        }
        uint32_t reg = Memory::Read32(gd + offset);
        if ((reg >> 24) != regId) {
            reg = regId << 24;
        }
        const uint32_t mask = ((1u << width) - 1u) << shift;
        reg = (reg & ~mask) | ((value << shift) & mask);
        Memory::Write32(gd + offset, reg);
    } catch (const ::Memory::AccessViolation&) {
    }
}
constexpr uint32_t kGxDataCmode0 = GxDataOffset(0x220u);
constexpr uint32_t kGxDataCmode1 = GxDataOffset(0x224u);


// ============================================================================
// Blend Mode
// ============================================================================

extern "C" void GX__SetBlendMode_8017277c(uint32_t t, uint32_t s, uint32_t d, uint32_t op) {
    MirrorGxDataField(kGxDataCmode0, 0x41, 0, 1, (t == GX_BM_BLEND || t == GX_BM_SUBTRACT) ? 1u : 0u);
    MirrorGxDataField(kGxDataCmode0, 0x41, 11, 1, t == GX_BM_SUBTRACT ? 1u : 0u);
    MirrorGxDataField(kGxDataCmode0, 0x41, 1, 1, t == GX_BM_LOGIC ? 1u : 0u);
    MirrorGxDataField(kGxDataCmode0, 0x41, 12, 4, op);
    MirrorGxDataField(kGxDataCmode0, 0x41, 8, 3, s);
    MirrorGxDataField(kGxDataCmode0, 0x41, 5, 3, d);
    GX_DEFER_CALL(GX__SetBlendMode_8017277c, t, s, d, op);
    GXSetBlendMode(static_cast<GXBlendMode>(t), static_cast<GXBlendFactor>(s),
                   static_cast<GXBlendFactor>(d), static_cast<GXLogicOp>(op));
}
OPGA_PLATFORM(0x802168DC /*mkw:8017277C*/, GX__SetBlendMode_8017277c);

extern "C" void GX__SetColorUpdate_801727cc(uint32_t en) {
    MirrorGxDataField(kGxDataCmode0, 0x41, 3, 1, en ? 1u : 0u);
    GX_DEFER_CALL(GX__SetColorUpdate_801727cc, en);
    GXSetColorUpdate(static_cast<GXBool>(en));
}
OPGA_PLATFORM(0x80216930 /*mkw:801727CC*/, GX__SetColorUpdate_801727cc);

extern "C" void GX__SetAlphaUpdate_801727f8(uint32_t en) {
    MirrorGxDataField(kGxDataCmode0, 0x41, 4, 1, en ? 1u : 0u);
    GX_DEFER_CALL(GX__SetAlphaUpdate_801727f8, en);
    GXSetAlphaUpdate(static_cast<GXBool>(en));
}
OPGA_PLATFORM(0x8021695C /*mkw:801727F8*/, GX__SetAlphaUpdate_801727f8);

// ============================================================================
// Z Buffer
// ============================================================================

extern "C" void GX__SetZMode_80172824(uint32_t ce, uint32_t f, uint32_t ue) {
    GX_DEFER_CALL(GX__SetZMode_80172824, ce, f, ue);
    GXSetZMode(static_cast<GXBool>(ce), static_cast<GXCompare>(f), static_cast<GXBool>(ue));
}
OPGA_PLATFORM(0x80216988 /*mkw:80172824*/, GX__SetZMode_80172824);

extern "C" void GX__SetZCompLoc_80172858(uint32_t bt) {
    GX_DEFER_CALL(GX__SetZCompLoc_80172858, bt);
    GXSetZCompLoc(static_cast<GXBool>(bt));
}
OPGA_PLATFORM(0x802169BC /*mkw:80172858*/, GX__SetZCompLoc_80172858);

// ============================================================================
// Pixel Format and Dither
// ============================================================================

extern "C" void GX__SetPixelFmt_80172888(uint32_t pf, uint32_t zf) {
    GX_DEFER_CALL(GX__SetPixelFmt_80172888, pf, zf);
    GXSetPixelFmt(static_cast<GXPixelFmt>(pf), static_cast<GXZFmt16>(zf));
}
OPGA_PLATFORM(0x802169F0 /*mkw:80172888*/, GX__SetPixelFmt_80172888);

extern "C" void GX__SetDither_80172930(uint32_t d) {
    MirrorGxDataField(kGxDataCmode0, 0x41, 2, 1, d ? 1u : 0u);
    GX_DEFER_CALL(GX__SetDither_80172930, d);
    GXSetDither(static_cast<GXBool>(d));
}
OPGA_PLATFORM(0x80216AC4 /*mkw:80172930*/, GX__SetDither_80172930);

extern "C" void GX__SetDstAlpha_8017295c(uint32_t en, uint32_t a) {
    MirrorGxDataField(kGxDataCmode1, 0x42, 0, 8, a);
    MirrorGxDataField(kGxDataCmode1, 0x42, 8, 1, en ? 1u : 0u);
    GX_DEFER_CALL(GX__SetDstAlpha_8017295c, en, a);
    GXSetDstAlpha(static_cast<GXBool>(en), static_cast<u8>(a));
}
OPGA_PLATFORM(0x80216AF0 /*mkw:8017295C*/, GX__SetDstAlpha_8017295c);

// ============================================================================
// Fog and Alpha Compare
// ============================================================================

extern "C" void GX__SetFog_801722cc(uint32_t t, float sz, float ez, float nz, float fz, uint32_t cp) {
    const GXColor color = DecodeGxColor(Memory::Read32(cp));
    GxWorker::Run([=] { GXSetFog((GXFogType)t, sz, ez, nz, fz, color); });
}
OPGA_PLATFORM(0x802165A4 /*mkw:801722CC*/, GX__SetFog_801722cc);

extern "C" void GX__SetAlphaCompare_80172088(uint32_t c0, uint32_t r0, uint32_t op, uint32_t c1, uint32_t r1) {
    GX_DEFER_CALL(GX__SetAlphaCompare_80172088, c0, r0, op, c1, r1);
    g_alphaCompareValid = true;
    GXSetAlphaCompare((GXCompare)c0, (u8)r0, (GXAlphaOp)op, (GXCompare)c1, (u8)r1);
}
OPGA_PLATFORM(0x80216310 /*mkw:80172088*/, GX__SetAlphaCompare_80172088);

extern "C" void GX__SetZTexture_801720c0(uint32_t op, uint32_t f, uint32_t b) {
    GX_DEFER_CALL(GX__SetZTexture_801720c0, op, f, b); GXSetZTexture((GXZTexOp)op, (GXTexFmt)f, b); }
OPGA_PLATFORM(0x80216354 /*mkw:801720C0*/, GX__SetZTexture_801720c0);

// ============================================================================
// Culling and Clipping
// ============================================================================

extern "C" void GX__SetCullMode_8016f3b8(uint32_t m) {
    GX_DEFER_CALL(GX__SetCullMode_8016f3b8, m);
    GXSetCullMode(static_cast<GXCullMode>(m));
}
OPGA_PLATFORM(0x80213B94 /*mkw:8016F3B8*/, GX__SetCullMode_8016f3b8);

extern "C" void GX__SetCoPlanar_8016f3e0(uint32_t en) {
    GX_DEFER_CALL(GX__SetCoPlanar_8016f3e0, en); GXSetCoPlanar((GXBool)en); }
OPGA_PLATFORM(0x80213BBC /*mkw:8016F3E0*/, GX__SetCoPlanar_8016f3e0);

extern "C" void GX__SetClipMode_8017351c(uint32_t m) {
    GX_DEFER_CALL(GX__SetClipMode_8017351c, m); GXSetClipMode((GXClipMode)m); }
OPGA_PLATFORM(0x802170EC /*mkw:8017351C*/, GX__SetClipMode_8017351c);
