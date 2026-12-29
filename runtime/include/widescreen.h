// widescreen.h - native widescreen rendering (opga-recomp issue 6). Game facts: vault entities/menu-framework
// "Widescreen" and entities/main-dol-layout.
//
// The game draws a 4:3 picture into a 512 x 448 EFB. Aurora maps that logical frame onto a render target with the
// window's shape (viewport policy "stretch") or a fixed 16:9 one, so without help a wide window shows a stretched 4:3
// picture. This module makes the picture wide instead, at the GX layer, for every scene at once:
//
//   - A projection used with a full-screen viewport gets its x row scaled by s = (4/3) / aspect. For a perspective
//     camera that is a wider horizontal field of view at the same vertical one; for the 2D orthographic layout (0-1)
//     it puts the 4:3 layout in the middle of the wide picture, undistorted. Menu models on the 9.2-unit plane, the
//     sea map nodes and the 2D pictures stay where they belong to each other, because they all go through the same s.
//   - A viewport, scissor or texture-copy rectangle smaller than the screen belongs to the 4:3 layout (a 3D window in a
//     menu, a clipped list, a copied part of the screen): its x range is moved and narrowed about the screen's centre
//     by the same s, and its projection is left alone, so what it shows keeps its proportions.
//   - Some passes must cover the whole wide picture: full-screen fades, the model outline, screen filters. Code that
//     runs them opens a FullWidthScope: inside it nothing is scaled, so the 0-1 layout spans the whole width.
//
// s is 1 (nothing changes) when the option is off ([video] widescreen = false, F10 "4:3"), when the picture is shown
// at 4:3 (forced 4:3), or when the switch OPGA_HLE_WIDESCREEN=0 is set.
#pragma once

#include <cstdint>

namespace Widescreen {

// [video] widescreen: true renders at the picture's own aspect. Takes effect with the next projection.
void SetEnabled(bool enabled);
bool Enabled();

// The aspect of the picture aurora presents (render target width / height). 0 or anything at or below 4:3 means a
// 4:3 picture, s = 1. Called once per frame by dynamic_aspect.cpp.
void SetPictureAspect(float aspect);

// The current horizontal layout scale s (1 when off). A point at layout x (0-1) is at picture x 0.5 + (x - 0.5) * s.
float LayoutScaleX();

// Picture fraction (0-1 across the presented picture) to the game's 0-1 layout; can leave 0-1 in the side areas.
float PictureToLayoutX(float pictureX);

// ---- GX side, game thread (hle/gx). Values are in guest EFB coordinates.
// Rewrites a row-major 4x4 projection for the current viewport.
void AdjustProjection(float* m16);
// Rewrite a viewport's / scissor's / copy source's x range (the full screen stays).
void AdjustViewport(float& left, float& width);
void AdjustScissor(uint32_t& left, uint32_t& width);
void AdjustCopySrc(uint32_t& left, uint32_t& width);

// Records the game's last raw projection / viewport so they can be applied again when the scale changes.
void NoteProjection(const float* m16, uint32_t type);
void NoteViewport(const float* v6);
void NoteScissor(uint32_t left, uint32_t top, uint32_t width, uint32_t height);

// While one is open, nothing is scaled (the 0-1 layout spans the whole picture). Nests. Entering and leaving apply
// the game's current projection and viewport again with the new scale.
struct FullWidthScope {
    FullWidthScope();
    ~FullWidthScope();
    FullWidthScope(const FullWidthScope&) = delete;
    FullWidthScope& operator=(const FullWidthScope&) = delete;
};

} // namespace Widescreen
