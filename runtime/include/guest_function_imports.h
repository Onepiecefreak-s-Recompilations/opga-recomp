#pragma once

// Guest functions the runtime calls directly, named by PAL identity and resolved through the function registry on
// first use.
//   MKW_GUEST_FUNC(GGGGGGGG /*mkw:MMMMMMMM*/)(ctx);   (G = GOQEAF, M = MKWii)
// The call goes to the address's entry (GuestFunctions::Entry) without the dispatcher's register guards, so it is for
// translated bodies; a provider that runs the body below its own site uses Sites::Base (mods/sites.h).

#include "guest_abi/cpu_context.h"
#include "guest_abi/guest_region.h"

namespace GuestFunctions {
using EntryPoint = void (*)(CpuContext*);

// The entry registered at a guest address once the mod system bound its sites (mods::Boot): the native of a site
// there, else the translated body. A missing one ends the process.
EntryPoint Entry(uint32_t address);
} // namespace GuestFunctions

#define MKW_GUEST_FUNC(pal)                                                                        \
    (*[] {                                                                                         \
        static const ::GuestFunctions::EntryPoint entry = ::GuestFunctions::Entry(MKW_GADDR(pal)); \
        return entry;                                                                              \
    }())

