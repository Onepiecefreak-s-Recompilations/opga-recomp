// gx_tev.cpp - TEV Stage Configuration
#include "gx_internal.h"
#include "runtime_log.h"

// Aurora's CHECK() on these tev array indices compiles to nothing under NDEBUG, so this
// guest->native boundary must reject out-of-range IDs itself; a bad ID here is a malformed
// display list, never legitimate traffic.
namespace {

bool GxTevIdOk(uint32_t value, uint32_t limit, const char* what) {
    if (value < limit) return true;
    RT_LOGF(RT_TAG_GX, "%s out of range: %u (max %u), ignoring\n", what, value, limit - 1u);
    return false;
}

inline bool TevStageOk(uint32_t s) { return GxTevIdOk(s, GX_MAX_TEVSTAGE, "TEV stage"); }
inline bool TevRegOk(uint32_t id) { return GxTevIdOk(id, GX_MAX_TEVREG, "TEV register"); }
inline bool TevKColorOk(uint32_t id) { return GxTevIdOk(id, GX_MAX_KCOLOR, "TEV konstant color"); }
inline bool TevSwapOk(uint32_t id) { return GxTevIdOk(id, GX_MAX_TEVSWAP, "TEV swap selector"); }

} // namespace

// ============================================================================
// TEV Stage Count and Order
// ============================================================================

extern "C" void GX__SetNumTevStages_801722a8(uint32_t n) {
    GX_DEFER_CALL(GX__SetNumTevStages_801722a8, n);
    // GXSetNumTevStages takes a count, not an index, so the inclusive bound is
    // GX_MAX_TEVSTAGE itself.
    if (n > GX_MAX_TEVSTAGE) {
        RT_LOGF(RT_TAG_GX, "GXSetNumTevStages: invalid count %u, ignoring\n", n);
        return;
    }
    GXSetNumTevStages((u8)n);
}
OPGA_PLATFORM(0x8021657C /*mkw:801722A8*/, GX__SetNumTevStages_801722a8);

extern "C" void GX__SetTevOp_80171c4c(uint32_t s, uint32_t m) {
    GX_DEFER_CALL(GX__SetTevOp_80171c4c, s, m);
    if (!TevStageOk(s)) return;
    GXSetTevOp((GXTevStageID)s, (GXTevMode)m);
}
OPGA_PLATFORM(0x80215EE8 /*mkw:80171C4C*/, GX__SetTevOp_80171c4c);

extern "C" void GX__SetTevOrder_8017214c(uint32_t s, uint32_t c, uint32_t m, uint32_t col) {
    GX_DEFER_CALL(GX__SetTevOrder_8017214c, s, c, m, col);
    if (!TevStageOk(s)) return;
    GXSetTevOrder((GXTevStageID)s, (GXTexCoordID)c, (GXTexMapID)m, (GXChannelID)col);
}
OPGA_PLATFORM(0x802163E0 /*mkw:8017214C*/, GX__SetTevOrder_8017214c);

// ============================================================================
// TEV Color/Alpha Inputs
// ============================================================================

extern "C" void GX__SetTevColorIn_80171ce0(uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    GX_DEFER_CALL(GX__SetTevColorIn_80171ce0, s, a, b, c, d);
    if (!TevStageOk(s)) return;
    GXSetTevColorIn((GXTevStageID)s, (GXTevColorArg)a, (GXTevColorArg)b, (GXTevColorArg)c, (GXTevColorArg)d);
}
OPGA_PLATFORM(0x80215F74 /*mkw:80171CE0*/, GX__SetTevColorIn_80171ce0);

extern "C" void GX__SetTevAlphaIn_80171d20(uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    GX_DEFER_CALL(GX__SetTevAlphaIn_80171d20, s, a, b, c, d);
    if (!TevStageOk(s)) return;
    GXSetTevAlphaIn((GXTevStageID)s, (GXTevAlphaArg)a, (GXTevAlphaArg)b, (GXTevAlphaArg)c, (GXTevAlphaArg)d);
}
OPGA_PLATFORM(0x80215FB8 /*mkw:80171D20*/, GX__SetTevAlphaIn_80171d20);

// ============================================================================
// TEV Color/Alpha Operations
// ============================================================================

extern "C" void GX__SetTevColorOp_80171d60(uint32_t s, uint32_t op, uint32_t b, uint32_t sc, uint32_t cl, uint32_t or_) {
    GX_DEFER_CALL(GX__SetTevColorOp_80171d60, s, op, b, sc, cl, or_);
    if (!TevStageOk(s) || !TevRegOk(or_)) return;
    GXSetTevColorOp((GXTevStageID)s, (GXTevOp)op, (GXTevBias)b, (GXTevScale)sc, (GXBool)cl, (GXTevRegID)or_);
}
OPGA_PLATFORM(0x80215FFC /*mkw:80171D60*/, GX__SetTevColorOp_80171d60);

extern "C" void GX__SetTevAlphaOp_80171db8(uint32_t s, uint32_t op, uint32_t b, uint32_t sc, uint32_t cl, uint32_t or_) {
    GX_DEFER_CALL(GX__SetTevAlphaOp_80171db8, s, op, b, sc, cl, or_);
    if (!TevStageOk(s) || !TevRegOk(or_)) return;
    GXSetTevAlphaOp((GXTevStageID)s, (GXTevOp)op, (GXTevBias)b, (GXTevScale)sc, (GXBool)cl, (GXTevRegID)or_);
}
OPGA_PLATFORM(0x80216064 /*mkw:80171DB8*/, GX__SetTevAlphaOp_80171db8);

// ============================================================================
// TEV Color Registers
// ============================================================================

extern "C" void GX__SetTevColor_80171e10(uint32_t id, uint32_t cp) {
    if (!TevRegOk(id)) return;
    const uint8_t* p=Memory::GetPointer(cp, 4); GXColor c; c.r=p[0]; c.g=p[1]; c.b=p[2]; c.a=p[3];
    GxWorker::Run([id, c] { GXSetTevColor((GXTevRegID)id, c); });
}
OPGA_PLATFORM(0x802160CC /*mkw:80171E10*/, GX__SetTevColor_80171e10);

// No GXSetTevColorS10 HLE: GOQEAF does not link it (GXSetTevColor 802160CC ends with blr at 80216128 and
// GXSetTevKColor starts at 8021612C).

extern "C" void GX__SetTevKColor_80171ed4(uint32_t id, uint32_t cp) {
    if (!TevKColorOk(id)) return;
    const uint8_t* p=Memory::GetPointer(cp, 4); GXColor c; c.r=p[0]; c.g=p[1]; c.b=p[2]; c.a=p[3];
    GxWorker::Run([id, c] { GXSetTevKColor((GXTevKColorID)id, c); });
}
OPGA_PLATFORM(0x8021612C /*mkw:80171ED4*/, GX__SetTevKColor_80171ed4);

extern "C" void GX__SetTevKColorSel_80171f30(uint32_t s, uint32_t sel) {
    GX_DEFER_CALL(GX__SetTevKColorSel_80171f30, s, sel); if (!TevStageOk(s)) return; GXSetTevKColorSel((GXTevStageID)s, (GXTevKColorSel)sel); }
OPGA_PLATFORM(0x80216190 /*mkw:80171F30*/, GX__SetTevKColorSel_80171f30);

extern "C" void GX__SetTevKAlphaSel_80171f80(uint32_t s, uint32_t sel) {
    GX_DEFER_CALL(GX__SetTevKAlphaSel_80171f80, s, sel); if (!TevStageOk(s)) return; GXSetTevKAlphaSel((GXTevStageID)s, (GXTevKAlphaSel)sel); }
OPGA_PLATFORM(0x802161EC /*mkw:80171F80*/, GX__SetTevKAlphaSel_80171f80);

// ============================================================================
// TEV Swap Tables
// ============================================================================

extern "C" void GX__SetTevSwapModeTable_8017200c(uint32_t id, uint32_t r, uint32_t g, uint32_t b, uint32_t a) {
    GX_DEFER_CALL(GX__SetTevSwapModeTable_8017200c, id, r, g, b, a);
    if (!TevSwapOk(id)) return;
    GXSetTevSwapModeTable((GXTevSwapSel)id, (GXTevColorChan)r, (GXTevColorChan)g, (GXTevColorChan)b, (GXTevColorChan)a);
}
OPGA_PLATFORM(0x80216290 /*mkw:8017200C*/, GX__SetTevSwapModeTable_8017200c);

extern "C" void GX__SetTevSwapMode_80171fd0(uint32_t s, uint32_t rs, uint32_t ts) {
    GX_DEFER_CALL(GX__SetTevSwapMode_80171fd0, s, rs, ts);
    if (!TevStageOk(s) || !TevSwapOk(rs) || !TevSwapOk(ts)) return;
    GXSetTevSwapMode((GXTevStageID)s, (GXTevSwapSel)rs, (GXTevSwapSel)ts);
}
OPGA_PLATFORM(0x80216248 /*mkw:80171FD0*/, GX__SetTevSwapMode_80171fd0);
