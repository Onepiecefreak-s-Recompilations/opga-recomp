// The site layer's view of the function registry (mods/sites_backend.h): a site's entry is a FunctionKind::Native
// registration, dynamically dispatchable, with f14-f31 guarded for providers that take the guest context (a typed
// provider cannot write them).
#include "mods/sites_backend.h"

#include "abi_bridge.h"
#include "system_bridge.h"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace {

void SitesRegisterNative(uint32_t address, const char* name, void* entryPoint, mods::SiteEntry invoker, bool fullFprMask) {
    TranslatedFunctionInfo info;
    info.address = address;
    info.name = name != nullptr ? name : "";
    info.nonvolatileFprWriteMask = fullFprMask ? kPpcAllNonvolatileFprMask : 0u;
    info.entryPoint = entryPoint;
    info.rawCpuInvoker = invoker;
    info.mustRemainDynamicallyDispatchable = true;
    info.kind = FunctionKind::Native;
    TranslatedFunctionRegistry::Register(std::move(info));
}

bool SitesRegistryFinalized() {
    return TranslatedFunctionRegistry::IsLookupPublished();
}

void SitesFatal(const std::string& message) {
    RT_LOG(RT_TAG_RUNTIME) << message << std::endl;
    RuntimeCrash::WriteCrashArtifacts("site_error", message, nullptr);
    SetRuntimeExitCode(EXIT_FAILURE);
    ShowRuntimeFatalPopup("Hook site error", message);
    MarkFatalErrorReported();
    std::exit(EXIT_FAILURE);
}

const mods::detail::SiteRegistryBackend kSitesRegistryBackend{
    &SitesRegisterNative,
    &NativeRegistrationAddresses,
    &FindBaseTranslation,
    &SitesRegistryFinalized,
    &SitesFatal,
};

}  // namespace

const mods::detail::SiteRegistryBackend& mods::detail::DefaultRegistryBackend() {
    return kSitesRegistryBackend;
}
