// The textures/ layers of the user mods (runtime/include/mods/texture_layers.h; docs/mod-system-phase1.md step 3, D5).
#include "mods/texture_layers.h"

#include "mods/boot.h"
#include "mods/file_layers.h"
#include "runtime_log.h"

#include <dolphin/gx/GXTexture.h>
#include <aurora/texture.hpp>

#include <filesystem>
#include <vector>

namespace mods {
namespace {

// D5: -1000 + the load index, below the button prompts (-1) and the user's texture_replacements (0).
constexpr int32_t kModTextureBasePriority = -1000;

std::vector<aurora::texture::ReplacementGroup>& TextureLayerGroups() {
    static std::vector<aurora::texture::ReplacementGroup> groups;
    return groups;
}

}  // namespace

void LoadTextureLayers() {
    const std::vector<const PlannedMod*> ordered = BootReport().Ordered();
    if (ordered.empty()) return;
    std::vector<TextureLayer> layers;
    std::vector<ReportLine> lines;
    for (size_t position = 0; position < ordered.size(); ++position) {
        const PlannedMod& mod = *ordered[position];
        const std::filesystem::path directory = mod.path / kModTexturesFolder;
        std::error_code ec;
        // load_replacement_directory creates a missing folder: only a mod that has one is loaded.
        if (!std::filesystem::is_directory(directory, ec)) continue;
        const int32_t priority = kModTextureBasePriority + static_cast<int32_t>(position);
        aurora::texture::ReplacementGroup group =
            aurora::texture::load_replacement_directory(directory, {.priority = priority});
        const size_t count = group.registrations.size();
        layers.push_back({mod.id, directory, priority, count});
        if (count == 0) {
            lines.push_back({ReportLine::Level::Warning, mod.id,
                             "textures/ holds no replacement texture aurora could register (tex1_<w>x<h>_<hash>_<format>"
                             ".png or .dds)"});
        }
        RT_LOG(RT_TAG_GX) << "user mod " << mod.id << ": " << count << " replacement texture(s), priority " << priority
                          << std::endl;
        TextureLayerGroups().push_back(std::move(group));
    }
    if (!layers.empty()) RecordTextureLayers(std::move(layers), std::move(lines));
}

void ReleaseTextureLayers() {
    for (const aurora::texture::ReplacementGroup& group : TextureLayerGroups()) {
        aurora::texture::unregister_replacements(group);
    }
    TextureLayerGroups().clear();
}

}  // namespace mods
