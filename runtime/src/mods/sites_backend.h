#pragma once

// What the site layer (sites.cpp) needs from the function registry. The product's definition is
// sites_registry.cpp (abi_bridge.cpp underneath); runtime/tests/sites_tests.cpp defines its own, so the site layer is
// tested without the registry.

#include "mods/sites.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mods::detail {

struct SiteRegistryBackend {
    // TranslatedFunctionRegistry::Register of a FunctionKind::Native entry, as REGISTER_NATIVE_FUNCTION makes it.
    void (*registerNative)(uint32_t address, const char* name, void* entryPoint, SiteEntry invoker, bool fullFprMask);
    // The address of every FunctionKind::Native registration so far, one per registration (unsorted).
    std::vector<uint32_t> (*nativeAddresses)();
    // The translated body at an address, or null.
    SiteEntry (*baseTranslation)(uint32_t address);
    // True once TranslatedFunctionRegistry::Finalize has published the registry.
    bool (*registryFinalized)();
    // A site error after Freeze, on a running game: reports it and ends the process.
    void (*fatal)(const std::string& message);
};

const SiteRegistryBackend& DefaultRegistryBackend();

// Tests only: forget the table, the providers, the attachments and the freeze.
void ResetSitesForTesting();

}  // namespace mods::detail
