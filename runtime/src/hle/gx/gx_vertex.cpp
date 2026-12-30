#include "hle/opga/milestones.h"
// gx_vertex.cpp - Vertex Descriptor and Attribute Functions
#include "gx_internal.h"
#include "gx_stream_common.h"
#include "fiber_manager.h"
#include "guest_interrupt_context.h"
#include "runtime_log.h"

#include <cstdio>
#include <cstdlib>

namespace {
uint32_t CanonicalVtxAttr(uint32_t attr) {
    return attr == GX_VA_NBT ? GX_VA_NRM : attr;
}

// Array bases as last set through GXSetArray on the game thread.
std::array<std::array<uint32_t, 2>, 26> g_apiVtxArrays{};

// There is deliberately no indexed-aurora path here. The immediate begin path
// streams vertex data incrementally, and aurora's indexed-array upload must
// precede the draw carrying the max-index bounds, which cannot be known without
// buffering the whole primitive. Indexed attributes are therefore expanded into
// the packed direct stream below (GX_INDEX8/16 -> GX_DIRECT).
void ApplyAuroraVtxStateForBegin(GXVtxFmt fmt) {
    GxStream::PublishAuroraVtxState(fmt,
                                    GxStream::AuroraVtxPublishOptions{
                                        /*includeNbt=*/false,
                                        /*fmtLoopFirst=*/static_cast<int>(GX_VA_POS),
                                        /*fmtLoopLast=*/static_cast<int>(GX_VA_TEX7)});
}
}

bool ApiVtxArray(uint32_t attr, uint32_t& base, uint32_t& stride) {
    if (attr >= 26) return false;
    base = g_apiVtxArrays[attr][0];
    stride = g_apiVtxArrays[attr][1];
    return base != 0 && stride != 0;
}

// ============================================================================
// Vertex Descriptor
// ============================================================================

extern "C" void GX__ClearVtxDesc_8016dc34() {
    GX_DEFER_CALL0(GX__ClearVtxDesc_8016dc34);
    bool changed = false;
    for(int i=0; i<26; ++i){
        changed |= g_hleGxState.vtxDesc[i] != GX_NONE;
        g_hleGxState.vtxDesc[i]=GX_NONE;
    }
    if (changed) g_hleGxState.InvalidateVtxLayoutHash();
    // GXClearVtxDesc resets descriptors only; array base/stride state persists.
    GXClearVtxDesc();
}
OPGA_PLATFORM(0x80212780 /*mkw:8016DC34*/, GX__ClearVtxDesc_8016dc34);

extern "C" void GX__SetVtxDesc_8016d3a4(uint32_t a, uint32_t t) {
    GX_DEFER_CALL(GX__SetVtxDesc_8016d3a4, a, t);
    const uint32_t attr = CanonicalVtxAttr(a);
    if(attr>=26||attr==GX_VA_NULL) return;
    const GXAttrType oldType = g_hleGxState.vtxDesc[attr];
    g_hleGxState.vtxDesc[attr]=(GXAttrType)t;
    if (a == GX_VA_NBT) {
        g_hleGxState.vtxDesc[GX_VA_NBT] = GX_NONE;
    }
    if (g_hleGxState.vtxDesc[attr] != oldType) g_hleGxState.InvalidateVtxLayoutHash();
    if(IsMatrixIndexAttr((GXAttr)attr)) return;
    GXSetVtxDesc((GXAttr)a, (t==GX_INDEX8||t==GX_INDEX16)?GX_DIRECT:(GXAttrType)t);
}
OPGA_PLATFORM(0x802120AC /*mkw:8016D3A4*/, GX__SetVtxDesc_8016d3a4);

extern "C" void GX__SetVtxDescv_8016d608(uint32_t la) {
    if(!la) return; uint32_t p=la;
    std::vector<std::array<uint32_t, 2>> list;
    while(true){
        uint32_t a=Memory::Read32(p);
        if(a==0xFFu) break;
        list.push_back({a, Memory::Read32(p+4)});
        p+=8;
    }
    GxWorker::Run([list = std::move(list)] {
        for (const auto& [a, t] : list) GX__SetVtxDesc_8016d3a4(a, t);
    });
}
OPGA_PLATFORM(0x80212318 /*mkw:8016D608*/, GX__SetVtxDescv_8016d608);

// No GXGetVtxDesc / GXGetVtxDescv HLE: GOQEAF does not link them (__GXCalculateVLim ends at 8021277C and
// GXClearVtxDesc starts at 80212780).

// ============================================================================
// Vertex Attribute Format
// ============================================================================

extern "C" void GX__SetVtxAttrFmt_8016dc68(uint32_t vf, uint32_t a, uint32_t c, uint32_t t, uint32_t fr) {
    GX_DEFER_CALL(GX__SetVtxAttrFmt_8016dc68, vf, a, c, t, fr);
    const uint32_t attr = CanonicalVtxAttr(a);
    if(vf<8&&attr<26){
        const VtxAttrFmt oldFmt = g_hleGxState.vtxAttrFmt[vf][attr];
        g_hleGxState.vtxAttrFmt[vf][attr].cnt=(GXCompCnt)c;
        g_hleGxState.vtxAttrFmt[vf][attr].type=(GXCompType)t;
        g_hleGxState.vtxAttrFmt[vf][attr].frac=(u8)fr;
        if (a == GX_VA_NBT) {
            g_hleGxState.vtxAttrFmt[vf][GX_VA_NBT] = {};
        }
        const auto& newFmt = g_hleGxState.vtxAttrFmt[vf][attr];
        if (oldFmt.cnt != newFmt.cnt || oldFmt.type != newFmt.type || oldFmt.frac != newFmt.frac) {
            g_hleGxState.InvalidateVtxLayoutHash();
        }
    }
    if (vf >= GX_MAX_VTXFMT || a < GX_VA_POS || a >= GX_VA_MAX_ATTR) {
        return;
    }
    GXSetVtxAttrFmt((GXVtxFmt)vf, (GXAttr)a, (GXCompCnt)c, (GXCompType)t, (u8)fr);
}
OPGA_PLATFORM(0x802127B8 /*mkw:8016DC68*/, GX__SetVtxAttrFmt_8016dc68);

extern "C" void GX__SetVtxAttrFmtv_8016de08(uint32_t vf, uint32_t la) {
    if(!la) return; uint32_t p=la;
    std::vector<std::array<uint32_t, 4>> list;
    while(true){
        uint32_t a=Memory::Read32(p);
        if(a==0xFFu) break;
        list.push_back({a, Memory::Read32(p+4), Memory::Read32(p+8), Memory::Read8(p+12)});
        p+=16;
    }
    GxWorker::Run([vf, list = std::move(list)] {
        for (const auto& [a, c, t, fr] : list) GX__SetVtxAttrFmt_8016dc68(vf, a, c, t, fr);
    });
}
OPGA_PLATFORM(0x80212A14 /*mkw:8016DE08*/, GX__SetVtxAttrFmtv_8016de08);

// No GXGetVtxAttrFmt / GXGetVtxAttrFmtv HLE: GOQEAF does not link them (__GXSetVAT ends at 80212D18 and GXSetArray
// starts at 80212D1C).

// ============================================================================
// Vertex Arrays
// ============================================================================

extern "C" void GX__SetArray_8016e32c(uint32_t a, uint32_t ba, uint32_t str) {
    if (!GxWorker::OnWorker()) {
        const uint32_t attr = CanonicalVtxAttr(a);
        if (attr < 26) g_apiVtxArrays[attr] = {ba, str};
    }
    GX_DEFER_CALL(GX__SetArray_8016e32c, a, ba, str);
    const uint32_t attr = CanonicalVtxAttr(a);
    if(attr<26){ g_hleGxState.vtxArray[attr].base=ba; g_hleGxState.vtxArray[attr].stride=str; }
}
OPGA_PLATFORM(0x80212D1C /*mkw:8016E32C*/, GX__SetArray_8016e32c);

// No HLE at the MKWii GXSetArray jump-table label 8016E1C4: GOQEAF GXSetArray (80212D1C) is one function and is
// bound above.

// ============================================================================
// Texture Coordinate Generation
// ============================================================================

extern "C" void GX__SetNumTexGens_8016e5a4(uint32_t n) {
    GX_DEFER_CALL(GX__SetNumTexGens_8016e5a4, n);
    GXSetNumTexGens((u8)n);
}
OPGA_PLATFORM(0x80212FF0 /*mkw:8016E5A4*/, GX__SetNumTexGens_8016e5a4);

extern "C" void GX__SetTexCoordGen2_8016e37c(uint32_t dc, uint32_t f, uint32_t sp, uint32_t m, uint32_t n, uint32_t pm) {
    GX_DEFER_CALL(GX__SetTexCoordGen2_8016e37c, dc, f, sp, m, n, pm);
    if (sp >= static_cast<uint32_t>(GX_MAX_TEXGENSRC)) {
        uint32_t pc = 0;
        uint32_t lr = 0;
        if (auto* cpu = TryGetCpuContext()) {
            pc = cpu->pc;
            lr = cpu->lr;
        }
        RT_LOGF(RT_TAG_GX,
                "GXSetTexCoordGen2 invalid src=%u dst=%u type=%u mtx=%u norm=%u post=%u PC=0x%08X LR=0x%08X\n",
                sp, dc, f, m, n, pm, pc, lr);
    }
    GXSetTexCoordGen2((GXTexCoordID)dc, (GXTexGenType)f, (GXTexGenSrc)sp, m, (GXBool)n, pm);
}
OPGA_PLATFORM(0x80212D70 /*mkw:8016E37C*/, GX__SetTexCoordGen2_8016e37c);

extern "C" void GX__EnableTexOffsets_8016f37c(uint32_t coord, uint32_t lineEnable, uint32_t pointEnable) {
    GX_DEFER_CALL(GX__EnableTexOffsets_8016f37c, coord, lineEnable, pointEnable);
    GXEnableTexOffsets(static_cast<GXTexCoordID>(coord),
                       lineEnable ? GX_TRUE : GX_FALSE,
                       pointEnable ? GX_TRUE : GX_FALSE);
}
OPGA_PLATFORM(0x80213B4C /*mkw:8016F37C*/, GX__EnableTexOffsets_8016f37c);

extern "C" void GX__SetLineWidth_8016f314(uint32_t width, uint32_t texOffsets) {
    GX_DEFER_CALL(GX__SetLineWidth_8016f314, width, texOffsets);
    GXSetLineWidth(static_cast<u8>(width), static_cast<GXTexOffset>(texOffsets));
}
OPGA_PLATFORM(0x80213ACC /*mkw:8016F314*/, GX__SetLineWidth_8016f314);

extern "C" void GX__SetPointSize_8016f348(uint32_t pointSize, uint32_t texOffsets) {
    GX_DEFER_CALL(GX__SetPointSize_8016f348, pointSize, texOffsets);
    GXSetPointSize(static_cast<u8>(pointSize), static_cast<GXTexOffset>(texOffsets));
}
OPGA_PLATFORM(0x80213B0C /*mkw:8016F348*/, GX__SetPointSize_8016f348);

// ============================================================================
// Begin/End Drawing
// ============================================================================

namespace {
thread_local bool g_inGxBeginOrFifo = false;
thread_local std::chrono::steady_clock::time_point g_nextDeferredTimingPoll{};

void ServiceDeferredTimingDuringGxWork() {
    if (g_inGxBeginOrFifo) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (now < g_nextDeferredTimingPoll) {
        return;
    }
    g_nextDeferredTimingPoll = now + std::chrono::milliseconds(1);

    g_inGxBeginOrFifo = true;
    try {
        if (Fiber::GuestFiberManager::IsInitialized()) {
            // VI callbacks are what advance EGG::AsyncDisplay on NTSC/PAL60;
            // PAL50 uses an OS alarm. Keep both clocks moving while a slow
            // host frame is still being submitted, but defer fiber switches
            // and Aurora work until the native GX call has unwound.
            VI_HLE_ProcessRetracesDeferred(8);
            OS_HLE_ProcessAlarmsDeferred(8);
        } else if (TryGetCpuContext() != nullptr) {
            // Same interrupt isolation as the deferred paths above: this GX call
            // is mid-execution of a translated function, so the retrace
            // callbacks must not publish their registers into its context.
            GuestInterruptCallbackContext interrupt;
            VI_HLE_PollRetrace(interrupt.get());
        }
    } catch (...) {
        g_inGxBeginOrFifo = false;
        throw;
    }
    g_inGxBeginOrFifo = false;
}
}

static void GxBeginImpl(uint32_t t, uint32_t vf, uint32_t nv);

extern "C" bool g_opgaTraceNative;
extern "C" void GX__Begin_8016f0f0(uint32_t t, uint32_t vf, uint32_t nv) {
    OPGA_MILESTONE("first-draw");
    if (g_opgaTraceNative) OpgaCountDraw(t, vf, nv);
    if(IsDisplayListActive()){
        WriteDisplayListData((u8)(t|vf), 1);
        WriteDisplayListData((u16)nv, 2);
        return;
    }
    ServiceDeferredTimingDuringGxWork();
    GX_DEFER_CALL(GxBeginImpl, t, vf, nv);
    GxBeginImpl(t, vf, nv);
}

static void GxBeginImpl(uint32_t t, uint32_t vf, uint32_t nv) {
    ApplyAuroraVtxStateForBegin(static_cast<GXVtxFmt>(vf));
    g_hleGxState.currentVtxFmt=(GXVtxFmt)vf; g_hleGxState.currentPrim=(GXPrimitive)t;
    g_hleGxState.vertsRemaining=nv; g_hleGxState.inBegin=nv!=0; g_hleGxState.auroraBeginCalled=false;
    g_hleGxState.fifoReadOffset = 0;
    g_hleGxState.fifoByteCount=0; g_hleGxState.ResetVertex();
    g_hleGxState.fifoPendingDrawBytes = 0;
    GxStream::PrepareImmediateDirectDraw();
}
OPGA_PLATFORM(0x80213974 /*mkw:8016F0F0*/, GX__Begin_8016f0f0);

// No GXEnd / GXDrawSphere HLE: MKWii 80044B30 / 80048C30 are MKWii game-code copies of GXEnd, which is inline in
// this SDK (no GXEnd body found in GOQEAF's GX range). GOQEAF does not link the GXDraw object (GXSetFieldMode ends
// with blr at 80216BD8 and GXCallDisplayList starts at 80216BDC).
