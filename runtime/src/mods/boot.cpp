// mods::Boot (runtime/include/mods/sites.h): the start-up of the mod system, called by main.cpp before the system
// bridge starts and before TranslatedFunctionRegistry::Finalize. Phase 0 step 5: the integrated fixes attach to their
// sites, then the site layer freezes. The Hook Hub (step 7) and the bundled mods (steps 8-9) come in between.
#include "mods/sites.h"

#include "mods/integrated.h"

void mods::Boot() {
    integrated::AttachMenuPictures();
    integrated::AttachStreamStop();
    integrated::AttachSoundMode();
    integrated::AttachHeapWatch();
    Sites::Freeze();
}
