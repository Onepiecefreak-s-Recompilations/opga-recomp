// The text service's hook point side (runtime/include/mods/text_service.h Arm): the menu.texture providers of the
// pictures' keys, and the picture resolver of menu.pause's scripted rows. Apart from text_service.cpp so that the
// service's tests need no hub.
#include "mods/text_service.h"

#include "mods/hook_hub.h"
#include "mods/points/menu.h"

namespace mods::text {

namespace {

namespace menu = mods::points::menu;

// TexMan::Get(0xB, index) for a picture: its record, rendered on first use. Before the font is in RAM (or for a key
// without a picture) the lookup goes to the game's "Pause" title record 0xB:0x22 instead, so a caller never gets a
// record past the group's 0xBD.
uint32_t TextProvidePicture(menu::Texture& lookup, const menu::TexturePoint::Vanilla& vanilla) {
    const uint32_t record = Record(static_cast<uint32_t>(lookup.index));
    if (record != 0) return record;
    if (lookup.cpu != nullptr) lookup.cpu->gpr[4] = 0x22;
    return vanilla(lookup);
}

}  // namespace

void Arm(bool scriptsRunning) {
    menu::SetPictureResolver([](uint32_t picture) { return Record(picture); });
    if (Pictures().empty() && !scriptsRunning) return;
    if (HookHub::FindOwner(kOwner).Valid()) return;  // armed already (this hub)
    const OwnerId owner = HookHub::RegisterOwner(kOwner, Tier::Runtime);
    for (int32_t index = kPictureFirst; index <= kPictureLast; ++index) {
        menu::texture.Provide(owner, menu::TextureKey(kGroup, index), &TextProvidePicture);
    }
}

}  // namespace mods::text
