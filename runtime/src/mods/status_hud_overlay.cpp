// The runtime HUD layer's drawing (mods/points/hud.h; mod system phase 9 step 14, docs/mod-system-phase9.md L6): the
// icons the game thread placed (points::hud::Current), each PNG an ImGui texture made on first use through the aurora
// ImGui backend (TQ4: aurora_imgui_add_texture, as settings_overlay.cpp and mouse_pointer.cpp), drawn into the ImGui
// foreground list over the game's picture on the overlay thread (settings_overlay.cpp Draw), like the stage pages'
// indicator (stage_pages_overlay.cpp). Nothing while the F10 bar or a prompt is open, or when the last tick is older than
// 200 ms (the round is over, or the game is not in a battle).
#include "mods/points/hud.h"

#include <aurora/aurora.h>
#include <aurora/imgui.h>
#include <imgui.h>
#include <../lib/gfx/png_io.hpp>

#include <cstdio>
#include <filesystem>
#include <map>
#include <string>

namespace mods::points::hud {
namespace {

struct Texture {
    ImTextureID id{};
    bool ok = false;
};

// One texture per picture path, made on the drawing thread; a PNG that does not load is said once and not drawn.
const Texture& TextureOf(const std::string& picture) {
    static std::map<std::string, Texture> cache;
    const auto found = cache.find(picture);
    if (found != cache.end()) return found->second;
    Texture t;
    const std::filesystem::path file = std::filesystem::path(std::u8string(picture.begin(), picture.end()));
    const auto image = aurora::gfx::png::load_png_file(file);
    if (image && image->width > 0 && image->height > 0 &&
        image->data.size() == static_cast<size_t>(image->width) * image->height * 4) {
        t.id = aurora_imgui_add_texture(image->width, image->height, image->data.data());
        t.ok = true;
    } else {
        std::fprintf(stderr, "[status-hud] the icon %s does not load as an RGBA PNG; not drawn\n", picture.c_str());
    }
    return cache.emplace(picture, t).first->second;
}

}  // namespace

void DrawOverlay(bool overlayOpen) {
    if (overlayOpen) return;
    const Frame frame = Current();
    if (!frame.fresh || frame.icons.empty()) return;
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
    ImDrawList* list = ImGui::GetForegroundDrawList();
    for (const status_hud::Placed& placed : frame.icons) {
        const Texture& texture = TextureOf(placed.icon.picture);
        if (!texture.ok) continue;
        const float half = placed.size * height * 0.5f;
        const ImVec2 centre(left + placed.x * width, top + placed.y * height);
        list->AddImage(texture.id, ImVec2(centre.x - half, centre.y - half), ImVec2(centre.x + half, centre.y + half));
    }
}

}  // namespace mods::points::hud
