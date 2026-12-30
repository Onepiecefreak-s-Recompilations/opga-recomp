// mods::Boot (runtime/include/mods/sites.h): the start-up of the mod system, called by main.cpp before the system
// bridge starts and before TranslatedFunctionRegistry::Finalize (docs/mod-system-phase0.md steps 5 and 7): the
// integrated fixes take their sites as the Hook Hub's runtime tier, the hook point groups bind their sites, the hub
// freezes (it attaches every site that has a layer) and then the site layer freezes (it registers the providers and
// the entries, the sites without a layer on the game's code). The bundled mods (step 8) subscribe before the hub
// freezes.
#include "mods/sites.h"

#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/points/points.h"

void mods::Boot() {
    integrated::AttachMenuPictures();
    integrated::AttachStreamStop();
    integrated::AttachSoundMode();
    integrated::AttachHeapWatch();
    points::BindAll();
    HookHub::Freeze();
    Sites::Freeze();
}
