#pragma once

// Hook sites: every address where host code meets a guest function (docs/mod-system-design.md 9.1, mod system
// phase 0 step 5 in docs/mod-system-phase0.md).
//
// The sites are the rows of projects/opga/sites.toml. The translator writes them into a table
// (generated/build_shards/sites/sites_table.cpp, from emit-build-shards) that defines one `mods::Site` per row,
// named `mods::site::<identifier>`: the row's name with `.` -> `_`, `::` -> `__`, `@` -> `_at_`
// (translator/src/Translator.Core/Sites/SiteIdentifiers.cs). Runtime code names a site it uses with
// `OPGA_SITE(<identifier>)`, so a site that is not in the table fails the link.
//
//   platform  an SDK function; its one provider is an OPGA_PLATFORM / OPGA_PLATFORM_BASE line
//             (mods/site_adapter.h), which the table links by name. During phase 0 the old registration macros
//             (abi_bridge.h, hle_stubs.h) still provide the rows they declare (correction B8).
//   wrap      a game function whose body stays. A row with provider = "hub" is bound at run time: Sites::Attach
//             gives it one handler, the outermost layer the Hook Hub resolved for it (mods/hook_hub.h: an
//             integrated fix of design 9.6.1, then the adapter of its hook points), which reaches the game's code
//             through Sites::Base. The hub is the only caller of Sites::Attach; a hub row nobody binds runs the
//             game's code.
//   thunk     a callback address of the thunk pool (phase 3); rejected by check-sites until then.
//
// Boot order (runtime/src/main.cpp): mods::Boot() binds the integrated fixes and the hook points, freezes the Hook Hub
// (which attaches the hub sites) and calls Sites::Freeze(), which registers the OPGA_PLATFORM providers and the entries of the hub sites with the function registry; then
// TranslatedFunctionRegistry::Finalize() publishes the registry and guest code starts.

#include <cstddef>
#include <cstdint>

struct CpuContext;

namespace mods {

enum class SiteKind : uint8_t { Platform = 0, Wrap = 1, Thunk = 2 };
enum class SiteThread : uint8_t { Game = 0, Job = 1, Interrupt = 2 };

// A guest entry: what the function registry calls for an address.
using SiteEntry = void (*)(CpuContext*);

struct PlatformProvider;  // mods/site_adapter.h

// One row of sites.toml, as the generated table defines it.
struct Site {
    uint32_t address;
    uint32_t index;               // position in the table (address order)
    const char* name;             // "game.KSBattleMenu::OpenPortraits"
    const char* identifier;       // "game_KSBattleMenu__OpenPortraits"
    SiteKind kind;
    SiteThread thread;
    bool base;                    // platform row with base = true: the guest body is kept for its provider
    bool hub;                     // provider = "hub": bound at run time by Sites::Attach
    const char* provider;         // the row's provider
    const char* source;           // the row's source (relative to runtime/src)
    const char* signature;        // "raw" or a typed prototype
    const PlatformProvider* platform;  // the row's OPGA_PLATFORM provider; null while an old macro provides it
    SiteEntry entry;              // wrap / thunk rows: the entry Freeze registers (it calls the site's slot)
};

struct SiteTable {
    uint32_t schema;              // sites.toml schema
    const Site* const* sites;     // count rows, address order
    size_t count;
    SiteEntry* slots;             // one per row: what a wrap / thunk entry calls, fixed at Freeze
    const char* manifestSha256;   // of sites.toml (LF line ends)
};

namespace Sites {

// The generated table registers itself from a static constructor; exactly one may be linked.
void RegisterTable(const SiteTable* table);
const SiteTable* Table();

// The row at a guest address, or with a name; null when there is none.
const Site* Find(uint32_t address);
const Site* FindByName(const char* name);

// Binds `handler` as the one entry of a wrap / thunk site whose row says provider = "hub". Once per site, before
// Freeze; anything else is a boot error. `handlerName` names the entry in the function registry (stack traces,
// OPGA_TRACE_NATIVE). HookHub::Freeze (mods/hook_hub.h) calls it with each site's outermost layer; runtime code binds
// a site through the hub, not here.
void Attach(const Site& site, SiteEntry handler, const char* handlerName);

// The translated body of a wrap site, or of a platform site with base = true: what a handler calls to run the
// game's own code. Fixed at Freeze (one load); before Freeze it is looked up.
SiteEntry Base(const Site& site);

// Ends the binding phase: registers every OPGA_PLATFORM provider and the entry of every hub site with the function
// registry, fixes the slots and bases, and checks the table (an OPGA_PLATFORM line without its row, a platform row
// without a provider, a second native on one address, a hub row registered by a macro are boot errors). Called by
// mods::Boot before TranslatedFunctionRegistry::Finalize; Attach after it is an error.
void Freeze();
bool Frozen();

}  // namespace Sites

// Start-up of the mod system (runtime/src/mods/boot.cpp): integrated fixes, then Sites::Freeze.
void Boot();

}  // namespace mods

// Declares the table's object for one site, at namespace scope: OPGA_SITE(game_KSBattleMenu__OpenPortraits) makes
// mods::site::game_KSBattleMenu__OpenPortraits usable here. The translator reads Sites::Attach(...) calls on it to
// accept the row's provider = "hub".
#define OPGA_SITE(identifier) \
    namespace mods::site {    \
    extern const ::mods::Site identifier; \
    }
