// The page indicator of the stage select's runtime pages (mods/stage_pages.h; docs/mod-system-phase5.md H11, step 9):
// "L <  Stages 2 / 2  > R" in a dark box at the bottom right of the game's picture while a stage select with runtime
// pages takes input. Drawn into the ImGui foreground list on the overlay thread (settings_overlay.cpp Draw), from the
// state the game thread publishes (stage_pages::Current). The bundled mouse-menus clicks its two arrows.
#include "mods/stage_pages.h"

#include <aurora/aurora.h>
#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace mods::stage_pages {

void DrawIndicator(bool overlayOpen) {
    if (overlayOpen) return;
    const Indicator state = Current();
    if (!state.shown) return;
    AuroraPresentViewport viewport{};
    const AuroraWindowSize window = aurora_get_window_size();
    if (!aurora_get_present_viewport(&viewport) || window.width == 0 || window.height == 0 || viewport.surface_width == 0 ||
        viewport.surface_height == 0) {
        return;
    }
    const float toX = static_cast<float>(window.width) / static_cast<float>(viewport.surface_width);
    const float toY = static_cast<float>(window.height) / static_cast<float>(viewport.surface_height);
    const float left = viewport.left * toX, top = viewport.top * toY;
    const float width = viewport.width * toX, height = viewport.height * toY;
    const auto at = [&](float fx, float fy) { return ImVec2(left + fx * width, top + fy * height); };
    ImDrawList* list = ImGui::GetForegroundDrawList();
    const ImVec2 b0 = at(state.box[0], state.box[1]), b1 = at(state.box[2], state.box[3]);
    list->AddRectFilled(b0, b1, IM_COL32(0, 0, 0, 170), (b1.y - b0.y) * 0.3f);
    const float size = std::max(10.0f, (b1.y - b0.y) * 0.62f);
    ImFont* font = ImGui::GetFont();
    const auto text = [&](const float* rect, const char* what) {
        const ImVec2 r0 = at(rect[0], rect[1]), r1 = at(rect[2], rect[3]);
        const ImVec2 extent = font->CalcTextSizeA(size, 1e9f, 0.0f, what);
        list->AddText(font, size, ImVec2((r0.x + r1.x - extent.x) * 0.5f, (r0.y + r1.y - extent.y) * 0.5f),
                      IM_COL32(255, 255, 255, 235), what);
    };
    char label[48];
    std::snprintf(label, sizeof(label), "Stages %u / %u", state.page + 1, state.pages + 1);
    text(state.prev, "L <");
    text(state.next, "> R");
    text(state.box, label);
}

}  // namespace mods::stage_pages
