// mods::Boot (runtime/include/mods/boot.h): the start-up of the mod system, called by main.cpp before the system
// bridge starts and before TranslatedFunctionRegistry::Finalize (docs/mod-system-phase0.md steps 5, 7 and 8): the
// integrated fixes take their sites as the Hook Hub's runtime tier, the hook point groups bind their sites, the
// bundled mods that are on subscribe, the hub freezes (it attaches every site that has a layer) and then the site
// layer freezes (it registers the providers and the entries, the sites without a layer on the game's code).
#include "mods/boot.h"

#include "mods/bundled.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/points/points.h"
#include "mods/sites.h"

void mods::Boot(const BootOptions& options) {
    integrated::AttachMenuPictures();
    integrated::AttachStreamStop();
    integrated::AttachSoundMode();
    integrated::AttachHeapWatch();
    points::BindAll();
    bundled::Subscribe(options.disabledMods);
    HookHub::Freeze();
    Sites::Freeze();
}
