// gx_transform.cpp - Viewport, Projection, and Matrix Functions
#include "isa/big_endian.h"
#include "gx_internal.h"

namespace {
    static inline void SwapBeF32ArrayToHost(const uint32_t* srcBe, float* dst, size_t count) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(srcBe);
        for (size_t i = 0; i < count; ++i) {
            dst[i] = BigEndian::ReadFloat32(bytes + i * sizeof(uint32_t));
        }
    }

    static void UpdateProjectionVectorFromMatrix(const float* mtxRowMajor, GXProjectionType projType) {
        g_projectionVector[0] = (projType == GX_PERSPECTIVE) ? 0.0f : 1.0f;
        g_projectionVector[1] = mtxRowMajor[0];
        g_projectionVector[3] = mtxRowMajor[5];
        g_projectionVector[5] = mtxRowMajor[10];
        g_projectionVector[6] = mtxRowMajor[11];
        if (projType == GX_PERSPECTIVE) {
            g_projectionVector[2] = mtxRowMajor[2];
            g_projectionVector[4] = mtxRowMajor[6];
        } else {
            g_projectionVector[2] = mtxRowMajor[3];
            g_projectionVector[4] = mtxRowMajor[7];
        }
    }

    static void UpdateProjectionVectorFromProjV(const float* projV) {
        std::memcpy(g_projectionVector, projV, sizeof(g_projectionVector));
    }

}

// ============================================================================
// Viewport
// ============================================================================

// Viewport and scissor go to aurora in guest EFB coordinates, mapped to the active render target
// exactly once inside gx::map_logical_viewport/map_logical_scissor. A prior VI origin/scale
// transform double-transformed menu viewports and broke 640x480 overscan, so it was removed.
extern "C" void GX__SetViewportJitter_80173378(float l, float t, float w, float h, float nz, float fz, uint32_t f) {
    g_viewportState[0]=l; g_viewportState[1]=t; g_viewportState[2]=w; g_viewportState[3]=h; g_viewportState[4]=nz; g_viewportState[5]=fz;
    GxWorker::Run([=] { GXSetViewportJitter(l, t, w, h, nz, fz, f); });
}
OPGA_PLATFORM(0x80216F94 /*mkw:80173378*/, GX__SetViewportJitter_80173378);

extern "C" void GX__SetViewport_801733b4(float l, float t, float w, float h, float nz, float fz) {
    g_viewportState[0]=l; g_viewportState[1]=t; g_viewportState[2]=w; g_viewportState[3]=h; g_viewportState[4]=nz; g_viewportState[5]=fz;
    GxWorker::Run([=] { GXSetViewport(l, t, w, h, nz, fz); });
}
OPGA_PLATFORM(0x80216FEC /*mkw:801733B4*/, GX__SetViewport_801733b4);

// No GXGetViewportv / GXSetZScaleOffset HLE: GOQEAF does not link them (GXSetViewport 80216FEC ends at 80217030
// and GXSetScissor starts at 80217034).

extern "C" void GX__SetScissorBoxOffset_801734e0(int32_t xo, int32_t yo) {
    GxWorker::Run([xo, yo] { GXSetScissorBoxOffset(xo, yo); });
    try {
        const uint32_t gd = Memory::Read32(kGXDataPtrAddr);
        if (gd) Memory::Write16(gd + 2, 0);
    } catch (...) {}
}
OPGA_PLATFORM(0x802170AC /*mkw:801734E0*/, GX__SetScissorBoxOffset_801734e0);

// ============================================================================
// Scissor
// ============================================================================

extern "C" void GX__SetScissor_80173430(uint32_t l, uint32_t t, uint32_t w, uint32_t h) {
    g_scissorLeft=(int32_t)l; g_scissorTop=(int32_t)t; g_scissorWidth=(int32_t)w; g_scissorHeight=(int32_t)h;
    try { uint32_t gd=Memory::Read32(kGXDataPtrAddr); if(gd){
        uint32_t r148=Memory::Read32(gd+GxDataOffset(0x148u)), r14c=Memory::Read32(gd+GxDataOffset(0x14cu));
        uint32_t sx=g_scissorLeft+0x156, sy=g_scissorTop+0x156, ex=sx+g_scissorWidth-1, ey=sy+g_scissorHeight-1;
        Memory::Write32(gd+GxDataOffset(0x148u), ((sx<<12)&0x7ff000u)|(sy&0x7ffu)|(r148&0xff800800u));
        Memory::Write32(gd+GxDataOffset(0x14cu), ((ex<<12)&0x7ff000u)|(ey&0x7ffu)|(r14c&0xff800800u));
        Memory::Write16(gd+2, 0);
    } } catch(...) {}
    // No viewport replay here: aurora recomputes viewport and scissor together
    // on every scissor change (set_logical_scissor -> apply_logical_render_state),
    // so re-issuing the current viewport would be duplicate work.
    GxWorker::Run([l, t, w, h] { GXSetScissor(l, t, w, h); });
}
OPGA_PLATFORM(0x80217034 /*mkw:80173430*/, GX__SetScissor_80173430);

// ============================================================================
// Projection
// ============================================================================

extern "C" void GX__SetProjection_8017301c(uint32_t ma, uint32_t pt) {
    const uint32_t* raw=(const uint32_t*)GuestToHostPtr(ma, 64); float m[16];
    SwapBeF32ArrayToHost(raw, m, 16);
    GxWorker::Run([mtx = std::to_array(m), pt]() mutable { GXSetProjection(mtx.data(), (GXProjectionType)pt); });
    UpdateProjectionVectorFromMatrix(m, (GXProjectionType)pt);
}
OPGA_PLATFORM(0x80216C4C /*mkw:8017301C*/, GX__SetProjection_8017301c);

extern "C" void GX__SetProjectionv_80173080(uint32_t pa) {
    const uint32_t* raw=(const uint32_t*)GuestToHostPtr(pa, 28); float v[7];
    SwapBeF32ArrayToHost(raw, v, 7);
    GXProjectionType pt=(v[0]!=0.f)?GX_ORTHOGRAPHIC:GX_PERSPECTIVE;
    float m[16]={0.f}; m[0]=v[1]; m[5]=v[3]; m[10]=v[5]; m[11]=v[6];
    if(pt==GX_PERSPECTIVE){ m[2]=v[2]; m[6]=v[4]; m[14]=-1.f; } else { m[3]=v[2]; m[7]=v[4]; m[15]=1.f; }
    GxWorker::Run([mtx = std::to_array(m), pt]() mutable { GXSetProjection(mtx.data(), pt); });
    UpdateProjectionVectorFromProjV(v);
}
OPGA_PLATFORM(0x80216CF0 /*mkw:80173080*/, GX__SetProjectionv_80173080);

// No GXGetProjectionv HLE: GOQEAF does not link it (the GXSetProjectionv body ends at 80216D78 and GXLoadPosMtxImm
// starts at 80216D7C).

// ============================================================================
// Matrix Loading
// ============================================================================

extern "C" void GX__LoadPosMtxImm_8017310c(uint32_t ma, uint32_t id) {
    const uint32_t* raw=(const uint32_t*)GuestToHostPtr(ma); float m[12];
    SwapBeF32ArrayToHost(raw, m, 12);
    GxWorker::Run([mtx = std::to_array(m), id]() mutable { GXLoadPosMtxImm((float(*)[4])mtx.data(), id); });
}
OPGA_PLATFORM(0x80216D7C /*mkw:8017310C*/, GX__LoadPosMtxImm_8017310c);

// No GXLoadPosMtxIndx HLE: GOQEAF does not link it (GXLoadPosMtxImm 80216D7C is followed by GXLoadNrmMtxImm
// 80216DCC).

extern "C" void GX__LoadNrmMtxImm_80173188(uint32_t ma, uint32_t id) {
    const uint32_t* raw=(const uint32_t*)GuestToHostPtr(ma, 48); float m[12];
    SwapBeF32ArrayToHost(raw, m, 12);
    GxWorker::Run([mtx = std::to_array(m), id]() mutable { GXLoadNrmMtxImm((float(*)[4])mtx.data(), id); });
}
OPGA_PLATFORM(0x80216DCC /*mkw:80173188*/, GX__LoadNrmMtxImm_80173188);

// No GXLoadNrmMtxIndx3x3 HLE: GOQEAF does not link it (GXLoadNrmMtxImm 80216DCC is followed by GXSetCurrentMtx
// 80216E1C).

extern "C" void GX__LoadTexMtxImm_80173234(uint32_t ma, uint32_t id, uint32_t t) {
    size_t c=(t==(uint32_t)GX_MTX3x4)?12:8;
    const uint32_t* raw=(const uint32_t*)GuestToHostPtr(ma,c*4); float l[12]={};
    SwapBeF32ArrayToHost(raw,l,c);
    GxWorker::Run([mtx = std::to_array(l), id, t]() mutable { GXLoadTexMtxImm(mtx.data(), id, (GXTexMtxType)t); });
}
OPGA_PLATFORM(0x80216E50 /*mkw:80173234*/, GX__LoadTexMtxImm_80173234);

extern "C" void GX__SetCurrentMtx_80173214(uint32_t id) {
    GX_DEFER_CALL(GX__SetCurrentMtx_80173214, id);
    GXSetCurrentMtx(id);
}
OPGA_PLATFORM(0x80216E1C /*mkw:80173214*/, GX__SetCurrentMtx_80173214);
