// model_outline.h - the dark edge line the game draws around models ([video] model_outline, off by default; F10 >
// Graphics). The bundled mod model-outline (mods/bundled/model-outline.cpp) denies gfx.outline while it is off.
#pragma once

namespace ModelOutline {

// Whether GcOutline::Draw runs. Read by the game thread every call; changing it takes effect on the next frame.
bool Enabled();
void SetEnabled(bool enabled);

} // namespace ModelOutline
