// widescreen.cpp - native widescreen rendering (opga-recomp issue 6). See include/widescreen.h for the method.
//
// Game facts (vault entities/menu-framework "Screen coordinates" and "Widescreen", entities/main-dol-layout):
//   - The EFB is fbWidth x efbHeight of the render mode VideoSys::Init (80259D28) keeps at 803A9588 after
//     GXAdjustForOverscan: 512 x 448. Its viewport, scissor and display copy are the whole of it.
//   - 3D cameras build P[0][0] = cot(fov / 2) / aspect with the 4:3 aspect of 8025A3BC, so the game's pictures are
//     drawn for a 4:3 screen; 2D uses the 0-1 ortho matrix at 803E377C.
//
// Switch: OPGA_HLE_WIDESCREEN=0 keeps the stretched 4:3 picture whatever the setting says.
// Trace:  OPGA_TRACE_WIDESCREEN=1 logs every menu sprite KSSprite::Draw meets once (address, type, flags, model, caller).
#include "widescreen.h"

#include "abi_bridge.h"
#include "guest_function_imports.h"
#include "hle/opga/opga_hle_switch.h"
#include "memory.h"
#include "runtime_config.h"

#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <utility>
#include <cstdlib>
#include <set>

// gx_transform.cpp / gx_copy.cpp: send a projection / viewport / scissor to aurora through the adjustments below.
void GxSendProjection(const float* m16, uint32_t type);
void GxSendViewport(const float* v6);
void GxSendScissor(uint32_t left, uint32_t top, uint32_t width, uint32_t height);
bool IsEfbCopyDestination(uint32_t addr);

namespace Widescreen {
namespace {

constexpr float kGameAspect = 4.0f / 3.0f;
constexpr uint32_t kRenderMode = 0x803A9588;  // GXRenderModeObj after GXAdjustForOverscan (VideoSys::Init 80259D28)

const bool g_hle = OpgaHleEnabled("OPGA_HLE_WIDESCREEN");
std::atomic_bool g_enabled{RuntimeConfigFile::WidescreenEnabled(true)};
std::atomic<float> g_pictureAspect{0.0f};
std::atomic<float> g_scale{1.0f};  // s, kept in step with the two above

// Game thread only.
int g_scopes = 0;
bool g_fullViewport = true;
float g_appliedScale = 1.0f;  // the s the game's current projection and viewport were sent with
std::array<float, 16> g_projection{};
uint32_t g_projectionType = 0;
bool g_haveProjection = false;
std::array<float, 6> g_viewport{};
bool g_haveViewport = false;
std::array<uint32_t, 4> g_scissor{};
bool g_haveScissor = false;
int g_pictureDepth = 0;  // inside KSSprite::Draw of a layout sprite: cut at the 4:3 box

void Recompute() {
    float s = 1.0f;
    const float aspect = g_pictureAspect.load(std::memory_order_relaxed);
    if (g_hle && g_enabled.load(std::memory_order_relaxed) && aspect > kGameAspect + 0.01f) s = kGameAspect / aspect;
    if (g_scale.exchange(s, std::memory_order_relaxed) != s) {
        std::fprintf(stderr, "[opga] widescreen: picture aspect %.3f, layout scale %.3f (%s)\n", aspect, s,
                     s != 1.0f ? "native wide" : (g_enabled.load(std::memory_order_relaxed) ? "4:3 picture" : "off"));
    }
}

float FbWidth() {
    const uint16_t w = Memory::Read16(kRenderMode + 4);
    return (w >= 16 && w <= 1024) ? static_cast<float>(w) : 512.0f;
}

// The scale the GX side uses now: 1 inside a full-width scope.
float ActiveScale() {
    return g_scopes > 0 ? 1.0f : g_scale.load(std::memory_order_relaxed);
}

void Reapply() {
    g_appliedScale = ActiveScale();
    if (g_haveViewport) GxSendViewport(g_viewport.data());
    if (g_haveScissor) GxSendScissor(g_scissor[0], g_scissor[1], g_scissor[2], g_scissor[3]);
    if (g_haveProjection) GxSendProjection(g_projection.data(), g_projectionType);
}

// Called before every GX projection / viewport / scissor / copy decision: a change of s since the last projection
// (window resized, option switched) sends the game's state again.
void Refresh() {
    if (ActiveScale() != g_appliedScale) Reapply();
}

} // namespace

void SetEnabled(bool enabled) {
    g_enabled.store(enabled, std::memory_order_relaxed);
    Recompute();
}

bool Enabled() { return g_enabled.load(std::memory_order_relaxed); }

void SetPictureAspect(float aspect) {
    if (g_pictureAspect.exchange(aspect, std::memory_order_relaxed) != aspect) Recompute();
}

float LayoutScaleX() { return g_scale.load(std::memory_order_relaxed); }

float PictureToLayoutX(float pictureX) {
    return 0.5f + (pictureX - 0.5f) / LayoutScaleX();
}

void NoteProjection(const float* m16, uint32_t type) {
    for (size_t i = 0; i < 16; ++i) g_projection[i] = m16[i];
    g_projectionType = type;
    g_haveProjection = true;
    g_appliedScale = ActiveScale();
}

void NoteViewport(const float* v6) {
    for (size_t i = 0; i < 6; ++i) g_viewport[i] = v6[i];
    g_haveViewport = true;
    const float fb = FbWidth();
    const bool full = v6[0] <= 0.5f && v6[0] + v6[2] >= fb - 0.5f;
    // The projection's treatment depends on the viewport: send it again when the viewport changes kind.
    if (full != g_fullViewport) {
        g_fullViewport = full;
        if (g_haveProjection && ActiveScale() != 1.0f) GxSendProjection(g_projection.data(), g_projectionType);
    }
}

void AdjustProjection(float* m) {
    Refresh();
    const float s = ActiveScale();
    if (s == 1.0f || !g_fullViewport) return;
    // NDC x' = s * x: row 0 of the row-major matrix (x scale and the x offset of either projection type).
    for (int i = 0; i < 4; ++i) m[i] *= s;
}

void AdjustViewport(float& left, float& width) {
    const float s = ActiveScale();
    if (s == 1.0f) return;
    const float fb = FbWidth();
    if (left <= 0.5f && left + width >= fb - 0.5f) return;
    const float c = fb * 0.5f;
    left = c + (left - c) * s;
    width *= s;
}

namespace {
void ScaleRect(uint32_t& left, uint32_t& width, float s, bool keepFull) {
    const float fb = FbWidth();
    if (keepFull && left == 0 && static_cast<float>(width) >= fb - 0.5f) return;
    const float c = fb * 0.5f;
    const long l = std::lround(c + (static_cast<float>(left) - c) * s);
    const long r = std::lround(c + (static_cast<float>(left + width) - c) * s);
    left = static_cast<uint32_t>(l < 0 ? 0 : l);
    width = static_cast<uint32_t>(r > l ? r - l : 0);
}
} // namespace

void NoteScissor(uint32_t left, uint32_t top, uint32_t width, uint32_t height) {
    g_scissor = {left, top, width, height};
    g_haveScissor = true;
}

void AdjustScissor(uint32_t& left, uint32_t& width) {
    Refresh();
    const float s = ActiveScale();
    // A menu picture is cut at the 4:3 box, as the console's screen edge cut it: items that slide in from outside
    // the screen stay hidden beside the box. Everything else keeps a full-screen scissor full.
    if (s != 1.0f) ScaleRect(left, width, s, g_pictureDepth == 0);
}

void AdjustCopySrc(uint32_t& left, uint32_t& width) {
    const float s = ActiveScale();
    if (s != 1.0f) ScaleRect(left, width, s, true);
}

namespace {
// Marks a KSSprite::Draw of a sprite placed on the 0-1 layout and sends the game's scissor again with the box.
struct PictureClipScope {
    bool active;
    // Only a full-screen scissor changes (a smaller one is moved into the box anyway), and only the outermost call sends.
    PictureClipScope()
        : active(g_pictureDepth == 0 && g_scopes == 0 && g_scale.load(std::memory_order_relaxed) != 1.0f && g_haveScissor &&
                 g_scissor[0] == 0 && static_cast<float>(g_scissor[2]) >= FbWidth() - 0.5f) {
        ++g_pictureDepth;
        if (active) GxSendScissor(g_scissor[0], g_scissor[1], g_scissor[2], g_scissor[3]);
    }
    ~PictureClipScope() {
        --g_pictureDepth;
        if (active) GxSendScissor(g_scissor[0], g_scissor[1], g_scissor[2], g_scissor[3]);
    }
};
} // namespace

FullWidthScope::FullWidthScope() {
    if (g_scopes++ == 0 && g_scale.load(std::memory_order_relaxed) != 1.0f) Reapply();
}

FullWidthScope::~FullWidthScope() {
    if (--g_scopes == 0 && g_scale.load(std::memory_order_relaxed) != 1.0f) Reapply();
}

} // namespace Widescreen

// ============================================================================
// Passes and draws that must span the whole picture (vault entities/menu-framework "Widescreen")
// ============================================================================

namespace Widescreen {
namespace {

bool HookOn() {
    return g_hle && g_scale.load(std::memory_order_relaxed) != 1.0f;
}

float ReadF32(uint32_t address) { return std::bit_cast<float>(Memory::Read32(address)); }

// A 2D rectangle (0-1 layout) that spans the 4:3 screen from edge to edge belongs to the whole wide picture when it
// is a fill, not a picture: no texture (battle fades and flashes), a copy of the screen (a capture drawn back), or a
// texture of at most 32 x 32 texels stretched over the screen (the menus' 16 x 16 black fade picture in c16.tpl).
// Pictures from files at their own size (menu backgrounds, 512 x 448) stay 4:3. texHolder is a TexObj: its first
// word points to the texture record: +0 u16 height, +2 u16 width, +8 image address (TexObj::InitGXTexObj 802CCBD4).
bool IsFill(uint32_t texHolder) {
    if (texHolder == 0) return true;
    const uint32_t record = Memory::Read32(texHolder);
    if (record == 0) return false;
    if (Memory::Read16(record) <= 32 && Memory::Read16(record + 2) <= 32) return true;
    return IsEfbCopyDestination(Memory::Read32(record + 8));
}

bool CoversScreen(float x, float width, uint32_t texHolder) {
    return x <= 0.001f && x + width >= 0.999f && IsFill(texHolder);
}

void CallThrough(CpuContext* ctx, uint32_t address) {
    GuestFunctions::NextTranslation(address)(ctx);
}

} // namespace

} // namespace Widescreen

// BattleShadow::RenderCasters (800A5C4C): GcShadow::BeginCasterPass draws the casters with the shadow camera into the
// scissor (32, 0, 448, 448) and CopyShadowTexture copies the centred 448 x 448 square; the receivers project it with a
// texture matrix built by Camera::BuildProjection, which the GX layer never sees. Left unscaled, both sides agree.
extern "C" void OpgaWidescreen_RenderCasters(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x800A5C4C;
    if (!Widescreen::HookOn()) return Widescreen::CallThrough(ctx, kAddress);
    Widescreen::FullWidthScope wide;
    Widescreen::CallThrough(ctx, kAddress);
}
REGISTER_NATIVE_WRAPPER_AS(0x800A5C4C, OpgaWidescreen_RenderCasters, "OpgaWidescreen_RenderCasters");

// GcGlare::DrawFilter (8014CE2C): copies the whole screen to 256 x 224, shrinks it three times by drawing 2D quads
// at (0, 0)-(1/f, 1/f) and copying fixed pixel rectangles, then adds the blur back with full-screen 0-1 quads.
extern "C" void OpgaWidescreen_GlareFilter(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x8014CE2C;
    if (!Widescreen::HookOn()) return Widescreen::CallThrough(ctx, kAddress);
    Widescreen::FullWidthScope wide;
    Widescreen::CallThrough(ctx, kAddress);
}
REGISTER_NATIVE_WRAPPER_AS(0x8014CE2C, OpgaWidescreen_GlareFilter, "OpgaWidescreen_GlareFilter");

// DrawPrim::DrawRectSize(rect* {x, y, w, h}, colour*, TexObj*, flags) (802DBC64): battle fades and flashes
// (BattleEffect::DrawLayer100 / 200 with the rect 803010C8 = 0, 0, 1, 1), Battle::DrawOverlayIcons' capture.
extern "C" void OpgaWidescreen_DrawRectSize(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x802DBC64;
    const uint32_t rect = ctx->gpr[3];
    if (!Widescreen::HookOn() || rect == 0 ||
        !Widescreen::CoversScreen(Widescreen::ReadF32(rect), Widescreen::ReadF32(rect + 8), ctx->gpr[5])) {
        return Widescreen::CallThrough(ctx, kAddress);
    }
    Widescreen::FullWidthScope wide;
    Widescreen::CallThrough(ctx, kAddress);
}
REGISTER_NATIVE_WRAPPER_AS(0x802DBC64, OpgaWidescreen_DrawRectSize, "OpgaWidescreen_DrawRectSize");

// DrawPrim::DrawTextureAt(pos* {x, y}, colour*, TexObj*, flags) (802DBEB4): drawn at the texture's pixel size / 512;
// a 512-wide copy of the screen at x 0 (CharaScene::DrawSupport / DrawSpecial) spans the screen.
extern "C" void OpgaWidescreen_DrawTextureAt(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x802DBEB4;
    const uint32_t pos = ctx->gpr[3], tex = ctx->gpr[5];
    bool cover = false;
    if (Widescreen::HookOn() && pos != 0 && tex != 0) {
        const uint32_t record = Memory::Read32(tex);
        const float width = record != 0 ? static_cast<float>(Memory::Read16(record + 2)) / 512.0f : 0.0f;
        cover = Widescreen::CoversScreen(Widescreen::ReadF32(pos), width, tex);
    }
    if (!cover) return Widescreen::CallThrough(ctx, kAddress);
    Widescreen::FullWidthScope wide;
    Widescreen::CallThrough(ctx, kAddress);
}
REGISTER_NATIVE_WRAPPER_AS(0x802DBEB4, OpgaWidescreen_DrawTextureAt, "OpgaWidescreen_DrawTextureAt");

// SnDraw::DrawTiledRect(f1 x, f2 y, f3 w, f4 h, r3 Mtx*, r4 colour*, r5 count, r6 TexObj*, r7, r8) (80154444), also
// reached through DrawTiledRectCorners: EsotericScnplay::Draw draws the frame-buffer texture over (0, 0, 1, 1).
extern "C" void OpgaWidescreen_DrawTiledRect(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x80154444;
    if (!Widescreen::HookOn() || ctx->gpr[3] != 0 ||
        !Widescreen::CoversScreen(static_cast<float>(ctx->fpr[1].d), static_cast<float>(ctx->fpr[3].d), ctx->gpr[6])) {
        return Widescreen::CallThrough(ctx, kAddress);
    }
    Widescreen::FullWidthScope wide;
    Widescreen::CallThrough(ctx, kAddress);
}
REGISTER_NATIVE_WRAPPER_AS(0x80154444, OpgaWidescreen_DrawTiledRect, "OpgaWidescreen_DrawTiledRect");

// KSSprite::DrawPicture(sprite*) (801C8488): every menu sprite's flat picture. Sprite +0 flags, +0xC / +0x10 texture
// group / index (TexMan::Get), +0x48 / +0x4C position, +0x60 / +0x64 size when flag 0x10 is set (else the texture's
// size), +0x68 scale when flag 0x800 is set. Drawn through DrawRectSize (flag 0x10000), DrawQuad2D, or the sprite
// camera (DrawQuad / DrawQuad3D, a 45 degree perspective). A fade picture stretched over the screen spans the wide
// picture; the position may be the rectangle's corner or its centre, so both are accepted.
extern "C" void OpgaWidescreen_DrawPicture(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x801C8488;
    constexpr uint32_t kTexMan = 0x803E3248;  // texture groups: *(group slot) -> TexObj array, 0x18 bytes each
    const uint32_t sprite = ctx->gpr[3];
    bool cover = false;
    if (Widescreen::HookOn() && sprite != 0) {
        const uint32_t flags = Memory::Read32(sprite);
        if (flags & 0x10) {
            const int16_t group = static_cast<int16_t>(Memory::Read32(sprite + 0xC));
            const int16_t index = static_cast<int16_t>(Memory::Read32(sprite + 0x10));
            const uint32_t slot = (group >= 0 && group < 64) ? Memory::Read32(kTexMan + 4u * group) : 0;
            const uint32_t base = slot != 0 ? Memory::Read32(slot) : 0;
            const uint32_t tex = (base != 0 && index >= 0) ? base + 0x18u * index : 0;
            float x = Widescreen::ReadF32(sprite + 0x48);
            float w = Widescreen::ReadF32(sprite + 0x60);
            if (flags & 0x800) w *= Widescreen::ReadF32(sprite + 0x68);
            cover = tex != 0 && w > 0.999f && Widescreen::IsFill(tex) &&
                    ((x <= 0.001f && x + w >= 0.999f) || (x - 0.5f * w <= 0.001f && x + 0.5f * w >= 0.999f));
        }
    }
    if (!cover) return Widescreen::CallThrough(ctx, kAddress);
    Widescreen::FullWidthScope wide;
    Widescreen::CallThrough(ctx, kAddress);
}
REGISTER_NATIVE_WRAPPER_AS(0x801C8488, OpgaWidescreen_DrawPicture, "OpgaWidescreen_DrawPicture");

// KSSprite::Draw(sprite*) (801C5CE4): sprite +8 type 1 = flat picture (DrawPicture, drawn at once), 2 = model
// (LibObjMan::Draw). Pictures are the 4:3 layout: they are cut at the 4:3 box, as the console's screen edge cut menu
// items sliding in from outside. Fill pictures open their own full-width scope inside. Models are left alone: a scissor
// set around LibObjMan::Draw did not cut them (the title's "Press START" sign, a model, stayed visible beside the box
// with it), so they are drawn later by the 3D pass ^[inferred].
extern "C" void OpgaWidescreen_SpriteDraw(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x801C5CE4;
    const uint32_t sprite = ctx->gpr[3];
    bool layout = false;
    if (Widescreen::HookOn() && sprite != 0) {
        const uint32_t type = Memory::Read32(sprite + 8);
        layout = type == 1;
    }
    static const bool trace = std::getenv("OPGA_TRACE_WIDESCREEN") != nullptr;
    if (trace && sprite != 0) {
        static std::set<uint32_t> seen;
        if (seen.insert(sprite).second) {
            std::fprintf(stderr, "[opga] widescreen sprite %08X type %u flags %08X %08X model %08X lr %08X\n", sprite,
                         Memory::Read32(sprite + 8), Memory::Read32(sprite), Memory::Read32(sprite + 4),
                         Memory::Read32(sprite + 0x24), ctx->lr);
        }
    }
    if (!layout) return Widescreen::CallThrough(ctx, kAddress);
    Widescreen::PictureClipScope clip;
    Widescreen::CallThrough(ctx, kAddress);
}
REGISTER_NATIVE_WRAPPER_AS(0x801C5CE4, OpgaWidescreen_SpriteDraw, "OpgaWidescreen_SpriteDraw");

// SnDraw::DrawGridSprite(r3 rect* (size at +8 / +0xC) or 0, r4 Mtx* or 0, r5 colour*, r6 TexObj*, r7 grid, r8 draw
// flags, r9 state flags) (801567F0): a quad cut into cells, size from the rect or the texture (ToScreenRatio), moved
// left by the width (flags & 0x3000 == 0x3000) or half of it (0x1000 or 0x2000, the constant 0.5 at 803FBAF8), then
// through the matrix. The battle pause menu (PauseMenu::Draw 801605B0) darkens the screen with it: rect 803118A8
// (0, 0, 1, 1), flags 0x8000A000, no texture, a translation by 0.5 (803FBD44).
extern "C" void OpgaWidescreen_DrawGridSprite(CpuContext* ctx) {
    constexpr uint32_t kAddress = 0x801567F0;
    bool cover = false;
    const uint32_t rect = ctx->gpr[3], mtx = ctx->gpr[4], tex = ctx->gpr[6], flags = ctx->gpr[8];
    if (Widescreen::HookOn() && rect != 0 && Widescreen::IsFill(tex)) {
        const float w = Widescreen::ReadF32(rect + 8);
        float x0 = 0.0f;
        if ((flags & 0x3000) == 0x3000) x0 = -w;
        else if (flags & 0x3000) x0 = -0.5f * w;
        float x1 = x0 + w;
        if (mtx != 0) {
            const float m00 = Widescreen::ReadF32(mtx), m03 = Widescreen::ReadF32(mtx + 0xC);
            x0 = m00 * x0 + m03;
            x1 = m00 * x1 + m03;
            if (x0 > x1) std::swap(x0, x1);
        }
        cover = Widescreen::CoversScreen(x0, x1 - x0, tex);
    }
    if (!cover) return Widescreen::CallThrough(ctx, kAddress);
    Widescreen::FullWidthScope wide;
    Widescreen::CallThrough(ctx, kAddress);
}
REGISTER_NATIVE_WRAPPER_AS(0x801567F0, OpgaWidescreen_DrawGridSprite, "OpgaWidescreen_DrawGridSprite");
