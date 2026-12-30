// gx_indirect.cpp - Indirect Texture / Bump Mapping
#include "gx_internal.h"

// ============================================================================
// Indirect Texture Stages
// ============================================================================

extern "C" void GX__SetNumIndStages_80171b38(uint32_t n) {
    GX_DEFER_CALL(GX__SetNumIndStages_80171b38, n); GXSetNumIndStages((u8)n); }
OPGA_PLATFORM(0x80215E24 /*mkw:80171B38*/, GX__SetNumIndStages_80171b38);

// No GXSetIndTexMtx / GXSetIndTexOrder HLE: GOQEAF does not link them. GXBump.o runs GXSetTevIndirect 80215C74 ->
// GXSetIndTexCoordScale 80215CE0 (switch on stage, blr at 80215E20) -> GXSetNumIndStages 80215E24 with no gap.

extern "C" void GX__SetIndTexCoordScale_80171968(uint32_t s, uint32_t ss, uint32_t ts) {
    GX_DEFER_CALL(GX__SetIndTexCoordScale_80171968, s, ss, ts);
    GXSetIndTexCoordScale((GXIndTexStageID)s, (GXIndTexScale)ss, (GXIndTexScale)ts);
}
OPGA_PLATFORM(0x80215CE0 /*mkw:80171968*/, GX__SetIndTexCoordScale_80171968);

// ============================================================================
// TEV Indirect Texture Control
// ============================================================================

extern "C" void GX__SetTevDirect_80171b58(uint32_t s) {
    GX_DEFER_CALL(GX__SetTevDirect_80171b58, s); GXSetTevDirect((GXTevStageID)s); }
OPGA_PLATFORM(0x80215E48 /*mkw:80171B58*/, GX__SetTevDirect_80171b58);

// No GXSetTevIndWarp HLE: GOQEAF does not link it (GXBump.o runs GXSetNumIndStages 80215E24 -> GXSetTevDirect
// 80215E48 -> empty blr 80215E90 -> __GXSetIndirectMask 80215E94 back to back).

extern "C" void GX__SetTevIndirect_801717ac(uint32_t ts, uint32_t is, uint32_t f, uint32_t bs, uint32_t ms, uint32_t ws, uint32_t wt, uint32_t ap, uint32_t il, uint32_t as) {
    GX_DEFER_CALL(GX__SetTevIndirect_801717ac, ts, is, f, bs, ms, ws, wt, ap, il, as);
    GXSetTevIndirect((GXTevStageID)std::min(ts,15u), (GXIndTexStageID)std::min(is,3u), (GXIndTexFormat)f,
        (GXIndTexBiasSel)bs, (GXIndTexMtxID)ms, (GXIndTexWrap)ws, (GXIndTexWrap)wt,
        (GXBool)ap, (GXBool)il, (GXIndTexAlphaSel)as);
}
OPGA_PLATFORM(0x80215C74 /*mkw:801717AC*/, GX__SetTevIndirect_801717ac);
