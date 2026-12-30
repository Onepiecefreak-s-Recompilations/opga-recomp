#pragma once

// Start-up of the mod system (runtime/src/mods/boot.cpp; docs/mod-system-phase0.md steps 5, 7 and 8). main.cpp calls
// mods::Boot once, after the configuration is loaded and before SystemBridge::Initialize and
// TranslatedFunctionRegistry::Finalize: the integrated fixes take their sites (the Hook Hub's runtime tier), the hook
// point groups bind theirs, the bundled mods that are on subscribe, the hub freezes, then the site layer.

#include <string>
#include <vector>

namespace mods {

struct BootOptions {
    // Bundled mods turned off (mods/bundled.h): Config.toml [mods] disabled, then every --disable-mod <id> of the
    // command line.
    std::vector<std::string> disabledMods;
};

void Boot(const BootOptions& options);

}  // namespace mods
