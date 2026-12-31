# Mod system, phase 0 (substrate): implementation plan

Branch `feature/mod-system`, one commit per verified step. Design: `docs/mod-system-design.md` sections 4, 9, 17, 18.1.

Every step ends green on: `tools/build.ps1 -Stage translate` (when the translator changed), `build/all.ps1 build`,
`build/all.ps1` (ctest), `dotnet test translator/Translator.sln`, `node tools/m1-gate.mjs`, `m3-gate.mjs`,
`m10-gate.mjs`. Steps that change runtime behaviour also run m6 / m7 / m8 / m9 (check, then gate) and the module
checks named in the step.

## A. Today

- Translator: `Program.cs:67` builds a `RuntimeNativeIndex` from every `.cpp` / `.h` under
  `recomp.yml runtime.native_registration_root`, matching the regexes of `GeneratedMarkers.cs:60-95`
  (`PPC_NATIVE_OVERRIDE[_VOID]`, `REGISTER_NATIVE_FUNCTION[_AS]`, `_WRAPPER_AS`, `_REPLACEMENT_AS`). It yields
  winners (no `MKW_TRANSLATED_TRAIT`; callers use `InvokeDirectCpu<addr>` through the registry), exclusions (non-`_AS`
  forms drop the body; `_AS` forms reach it with `GuestFunctions::NextTranslation`, a linear scan per call) and effects
  (`RuntimeNativeGuestEffectAnalyzer`: typed stubs precise, `CpuContext*` bodies `CompleteContextContract`).
- Launcher caches the index as `runtime/native-index.json` (`build-cache.sh`, `ToolkitFingerprint.cs`,
  `SelfTests.cs`, `Build-Installer.ps1`, `build-appimage.sh`); local-build scripts pass `--native-source-dir`.
- Runtime: the macros build `AbiTrampoline`s (`abi_bridge.h`) registering `FunctionKind::Native`; typed natives get FPR
  mask 0, raw ones the full mask, natives get the non-volatile GPR guard (`dispatch.h:234`). `main.cpp:1377` finalizes
  the registry after `SystemBridge::Initialize()`.
- 282 macro uses (55 `PPC_NATIVE_OVERRIDE`, 161 `_VOID`, 8 `REGISTER_NATIVE_FUNCTION`, 1 `_AS`, 57 `_WRAPPER_AS`).

## B. Design corrections (apply to the design in step 12)

1. `sound_mode` wraps the base (`NextTranslation`): `wrap` sites in the `runtime` tier, not `platform` (9.6.1).
2. Platform rows may carry `base = true` (the translated body is kept; only its provider calls it via `Sites::Base`):
   the 4 `hle/opga/dvd.cpp` wrappers and `OSFatal`.
3. Wrap rows keep `effects = "full"` in phase 0 (subscribers still take `CpuContext*`); `"eabi"` later.
4. "Bound at link time" = a link-time check (the site table references each provider symbol); calls keep the registry
   path and its guards.
5. Thunks need mod RAM (phase 3): `kind = "thunk"` parses, `check-sites` rejects it until then.
6. The Ghidra signature check is opt-in (`check-sites --ghidra`).
7. Hook points for bundled mods are built on the sites the module uses today; new sites only where needed; deviations
   recorded in Appendix A (`menu.pause` uses `8015F70C` / `8015FBA8` / `8015EA5C`).
8. No "thin shim" stage: the old macros keep registering until their last user is ported; a step 3 cross-check keeps
   `sites.toml` equal to macros plus new bindings; a second native on one address is fatal at freeze.
9. Live `[game]` / `[video]` options migrate 1:1 to `[mods.<id>]` option keys (still live from F10); all six bundled
   mods on by default; `[mods] disabled` new and empty; the launcher writes the new keys.
10. `--disable-mod <id>` on the command line (`main.cpp:1362`).
11. The native-index machinery in launcher and tools is deleted too.
12. `FunctionKind` keeps Base and Native; `ModTranslated`, priorities and `moduleId` go (runtime and emitter together).
13. `BaseTranslation` / `MKW_GUEST_FUNC` / `CallBase` become `GuestFunctions::Entry(addr)` (frozen registry winner);
    generated symbol names stay (`func_XXXX` / MAP names).
14. Every site address stays "dynamic" for the translator, so codegen does not change; an unsubscribed wrap site
    registers nothing.

## C. `sites.toml` row

```toml
schema = 1
[[site]]
address   = 0x801FD620
name      = "sdk.OSGetSystemTime"   # unique; platform = sdk.<MAP name>, wrap = game.<MAP name>
kind      = "platform"              # platform | wrap | thunk (thunk rejected until phase 3)
provider  = "OS____GetSystemTime_801aad7c"
source    = "hle/os/os_time.cpp"
signature = "u32(u32 low, u32 high, u32, s32, u32, u32)"  # or "raw"
effects   = { gpr_read = 0x18, gpr_write = 0x18, precise = true }  # or "full" / "eabi"
base      = false
mkw       = 0x801AAD7C
thread    = "game"                  # game | job | interrupt
users     = ["runtime:menu-pictures"]
vault     = "entities/main-dol-layout"
```

`recomp.yml` gets `runtime: { sites: projects/opga/sites.toml }` in place of `native_registration_root`,
`native_abi_directories` and `native_index`.

`provider` (since step 5): the C++ symbol the row's registration macro names (`OPGA_PLATFORM` / `OPGA_PLATFORM_BASE`,
or an old macro until step 11), or `"hub"` on a `wrap` or `thunk` row that no macro declares: the runtime binds it at
run time with `Sites::Attach(mods::site::<identifier>, handler, name)` in the row's `source` (the integrated fixes;
from step 7 the Hook Hub's resolved chains). The cross-check accepts a `"hub"` row only on those kinds, only without a
macro on its address and only with that `Sites::Attach` in its `source`; every other mismatch stays an error. A hub
row nobody attaches still gets its entry, calling the body (the generated indirect-dispatch table leaves every site
address out, B14). `<identifier>` is the row's name with `.` → `_`, `::` → `__`, `@` → `_at_`, any other character
outside `[A-Za-z0-9_]` → `_xHH_` (`Sites/SiteIdentifiers.cs`); two names with one identifier are a parse error.

`translator emit-sites` (since step 5) never rewrites `sites.toml`: it lists the rows the macros declare and the file
lacks (`+`), the rows the file has that no macro declares and that are not `"hub"` (`-`), and the fields of common
rows that differ (`~`); `--merge` adds the `+` rows in address order and touches nothing else, `--out <file>` writes
the macros' rows to another file. Exit 0 when the rows agree.

## D. Steps

0. **Baseline (S).** SHA-256 of `generated/functions`, `generated/build_shards`, `generated/*.cpp` and every gate /
   module-check verdict in `build/logs/phase0-baseline/`; new `tools/cheats-check.mjs` and a model-outline reference.
1. **TOML reader and site model in the translator (S-M).** Strict TOML-subset reader `Sites/SitesToml.cs`,
   `Sites/SitesManifest.cs`, tests `SitesManifestTests.cs`; not wired in.
2. **Generator and the initial `sites.toml` (M).** Temporary `emit-sites`; 10 game-module files are `wrap`, the rest
   `platform`; effects verbatim; `mkw` from the `/*mkw:*/` markers; names from MAP.txt; `thread = job` where the vault
   says so. Row count = index address count, each address once.
3. **Translator reads `sites.toml` (M).** `Program.cs`, `TranslatedBuildShardEmitter.cs`, `TranslationProjectConfig.cs`,
   `recomp.yml`; transitional cross-check against the regex scan; `generated/` byte-identical to step 0.
4. **`check-sites` (M).** Translator command plus `tools/check-sites.mjs`; checks from section B; `m1-gate.mjs` calls
   it; `rebind-runtime.mjs` drops its registration branch; `LOOP.md` tool table.
5. **Site layer in the runtime (L).** Generated `sites_table.cpp` / `sites.h`; `runtime/include/mods/sites.h`,
   `runtime/src/mods/sites.cpp`, `mods/site_adapter.h`; `OPGA_PLATFORM`, `Sites::Attach / Base / Freeze`; `mods::Boot()`
   in `main.cpp`; the 4 integrated fixes ported (13 sites). Verify m7, m8, m9, heap_watch.
   As built: `emit-build-shards` writes `generated/build_shards/sites/sites.h` and `sites_table.cpp` (in
   `MKW_BASE_REGISTRATION_SOURCES`; the runtime library never includes them, so it still compiles without a
   translation); runtime code names a site with `OPGA_SITE(<identifier>)`, a missing row fails the link. `OPGA_PLATFORM` /
   `OPGA_PLATFORM_BASE(0xADDRESS, fn)` (`runtime/include/mods/site_adapter.h`, address as `0x` + 8 upper-case hex
   digits, at global namespace scope) defines `opga_platform_0xADDRESS`, which the table references, and registers at
   `Sites::Freeze` exactly as `REGISTER_NATIVE_FUNCTION` did. `mods::Boot()` runs before `SystemBridge::Initialize()`;
   `Sites::Attach` takes one handler per hub site (a second is a boot error); `Sites::Base` is one array load after
   the freeze. `runtime/tests/sites_tests.cpp` (ctest `opga_sites_tests`) covers the layer against a fake registry.
6. **Port the 226 platform registrations (M, parallel by directory).** Codemod to `OPGA_PLATFORM`; verify link, ctest,
   m6-m9, controls-check, exit-save-check.
   As built: one codemod over 31 files of `runtime/src/hle`: 214 `PPC_NATIVE_OVERRIDE[_VOID]` and 7
   `REGISTER_NATIVE_FUNCTION` lines became `OPGA_PLATFORM(0xADDRESS, fn)`, `OSFatal`'s `REGISTER_NATIVE_FUNCTION_AS` and
   the 4 `hle/opga/dvd.cpp` `REGISTER_NATIVE_WRAPPER_AS` lines `OPGA_PLATFORM_BASE` (the wrappers call
   `Sites::Base(mods::site::sdk_DVD...)` instead of `NextTranslation`). None sat inside a namespace. The translator now
   reads each provider's own definition for its effects instead of the macro's argument list; the two agreed on 225 of
   226 (same register classes, return kind and `CpuContext*` name). `LCQueueWait_HLE_801a1988(CpuContext*)` had an
   unnamed context parameter, which would have read as a typed r3 argument, so it is named (`[[maybe_unused]]
   CpuContext* ctx`) and its contract stays the empty precise one. `sites.toml` is unchanged: its `signature` fields
   keep the guest prototypes the old argument lists documented, so `emit-sites` lists 19 `~ signature` rows (a
   hand-written field; 0 rows missing, 0 extra). With no `PPC_NATIVE_OVERRIDE_VOID` left the scan has no void-stub ABIs
   (they were only read for the empty `native_abi_directories`). `generated/` differs from step 0 only in
   `shards.cmake` (+1 line) and `sites/sites_table.cpp` (the 226 rows link their `opga_platform_0x...` provider).
7. **Hook Hub (L, parallel with 6).** `runtime/include/mods/hook_hub.h`, `runtime/src/mods/hook_hub.cpp`, points in
   `runtime/src/mods/points/<group>.cpp`; kinds event / filter / phased filter / veto / provider / list; tiers; freeze;
   host tests `hook_hub_tests.cpp`.
   As built: points are typed objects at namespace scope (`EventPoint<Ctx>`, `FilterPoint<Ctx, T>`,
   `PhasedFilterPoint<Ctx, R>`, `VetoPoint<Ctx>`, `ProviderPoint<Key, Ctx, R>`, `ListPoint<Ctx, Entry>`); subscribers
   are owners (`HookHub::RegisterOwner(id, Tier::Runtime | Bundled | User)`, load order = registration order within
   the tier) and chains run in tier, then priority (filters; lower first), then load order. A phased filter runs the
   base exactly once; a veto reports each denying owner once; a provider key belongs to the first owner that provides
   it without `override`, a second such claim is a `HookError`, an override is reported and of two overrides the later
   (tier, load order) wins and the loser is reported as a conflict, `vanilla()` runs the provider below, then the
   game's code; list operations work on stable ids and anchors (a missing anchor appends, a missing or repeated id is
   refused, both reported). There is no around kind. A hub site has up to two layers above the game's code: the
   runtime tier's handler of an integrated fix (`HookHub::AttachRuntime`, which reaches the rest with
   `HookHub::Next`) and the adapter of the hook points built on it (`HookHub::BindSite`, linked only when one of its
   points has a subscriber, calling `Sites::Base` once). `HookHub::Freeze` (in `mods::Boot`, before `Sites::Freeze`)
   resolves the chains, attaches each site's outermost layer and leaves a site without one to `Sites::Freeze`, which
   registers its entry on the game's code; registering anything after the freeze is a `HookError`. The hub is the
   only caller of `Sites::Attach`; the translator's scan accepts `HookHub::AttachRuntime(site::X, ...)` and
   `HookHub::BindSite(site::X, ...)` as the binding of a hub row (the row's `source` must be one of the files that bind
   it). The four integrated fixes moved to `AttachRuntime` and `Next`, unchanged otherwise. The first group file is
   `points/heap.cpp`: `heap.alloc_failed` (A.17), an event on the heap watch's two sites (`802BC2C4`, `802BBEE4`), no
   subscriber yet; the groups of step 9a need sites the old macros still hold. Run log:
   `[hub] frozen: 1 hook points (0 with subscribers), 0 owners; hub sites: 13 with a runtime handler, 0 with a hook
   point adapter, 0 on the game's code`. ctest `opga_hook_hub_tests`.
8. **Bundled-mod frame (S-M).** `runtime/src/mods/bundled/registry.cpp`, `OPGA_BUNDLED_MOD`, `[mods]` config,
   `--disable-mod`.
   As built: `OPGA_BUNDLED_MOD("<id>", "<name>", Subscribe)` (`runtime/include/mods/bundled.h`, one line per mod in
   `runtime/src/mods/bundled/<id>.cpp`) registers `void Subscribe(mods::OwnerId)`. `mods::Boot(BootOptions)`
   (`runtime/include/mods/boot.h`) runs, in order: the integrated fixes, `points::BindAll`, `bundled::Subscribe`, the
   hub's freeze, the site layer's freeze. `bundled::Subscribe` gives every mod that is not turned off a `Tier::Bundled`
   owner named by its id and calls its function, in id order (the bundled tier's load order); an id outside
   `[a-z0-9-]`, a repeated id or a second call is a `HookError`. Turned off by `Config.toml` `[mods] disabled =
   ["<id>", ...]` (new, empty in the default file, read once) plus every `--disable-mod <id>` / `--disable-mod=<id>` of
   the command line (`main.cpp`; the runtime still refuses any other option); an id that names no bundled mod is logged
   and ignored. A turned-off mod has no owner, so its points have no subscriber and a hub site only it used keeps no
   layer and runs the game's code. Run log: `[mods] bundled mods: 0 on (none), 0 off (none)` until step 9 ports the
   six. ctest `opga_bundled_mods_tests` (two test mods on and off, the unbound site running the body) and a
   `runtime_config_tests` case for `[mods] disabled`.
9. **Port the six modules (XL).** 9a shared points (card, `adventure.map.idle`, `scene.*`; delete
   `adventure_save_hooks.h`); 9b one mod per agent: model-outline, credits-skip, quick-start, adventure-autosave,
   cheats-menu, mouse-menus; each with its check verdict equal to the baseline.
   As built (one change: `adventure_save_hooks.h` tied quick-start, adventure-autosave and mouse-menus together, so
   9a and 9b went in as one commit): eight point groups beside step 7's `heap` in `runtime/src/mods/points/`,
   `scene`, `input`, `menu`, `card`, `battle`, `fighter`, `adventure` and `gfx` (27 points, of which 24 have a
   subscriber, and the actions `card.follow_up`, `gfx.clear_color`, `adventure.credits.skip`, the map's `Hold()` and
   the sea map's `ReplaceFrame()`), each header stating its points; design Appendix A.19 lists where they differ
   from the catalogue. The 40 `wrap` rows the modules held are `provider = "hub"` with the group file as `source`;
   one adapter per site, the sea map's idle state `801A4AE4` fires `adventure.map.idle` (autosave may hold the map)
   and then `menu.update`, the card task `8007C488` / `8007BB60` serves both card mods through `card.task.start` /
   `card.task.update`, and the boot load's finish state `8016E938` carries out `card.follow_up` (quick-start's new
   save). Guest calls of adapters and actions go through `points/guest.h`. The six modules are
   `runtime/src/mods/bundled/<id>.cpp` (`git mv` from `hle/opga/`), each in its own namespace (the runtime's unity
   build may join two; `OPGA_BUNDLED_MOD` names its objects with `__COUNTER__` for the same reason), subscribing only
   to points; their logic, log lines, `OPGA_HLE_<X>` switches and `[game]` / `[video]` keys are unchanged.
   `adventure_save_hooks.h`, `hle/opga/mouse_menus.h` and the 40 `REGISTER_NATIVE_WRAPPER_AS` lines are gone. A
   turned-off mod is off entirely: cheats-menu and adventure-autosave keep no guest block (`CheatsMenu::ModOn`,
   `AdventureSave::ModOn`), mouse-menus takes the arrow with it (`MousePointer::SetMenusActive`), the PADRead HLE
   fires `input.pad_read` instead of calling the mod. `tools/run.ps1` passes `OPGA_RUN_EXTRA_ARGS` (for check runs
   with `--disable-mod`). Run log: `[mods] bundled mods: 6 on (...)`, `[hub] frozen: 27 hook points (24 with
   subscribers), 6 owners; hub sites: 13 with a runtime handler, 40 with a hook point adapter, 0 on the game's code`,
   `[sites] frozen: 279 sites (...), 226 OPGA_PLATFORM providers, 53 hub sites attached, 0 on their body, 58 bases`.
   ctest `opga_mod_points_tests` (every group's adapter and actions on a fake registry and real MEM1, and
   model-outline on and off). `generated/` differs from step 0 only in `shards.cmake` and `sites/sites_table.cpp`.
10. **Config migration (M).** Old keys to `[mods.<id>]`; F10 and launcher; remove the bundled mods' `OPGA_HLE_<X>`.
    As built: the two switches of before (`[game] cheats_menu`, `mouse_menus`) are `[mods] disabled` (a `false` adds
    `cheats-menu` / `mouse-menus` to the list); the options keep their key under `[mods.<id>]`: `[mods.quick-start]`
    `auto_load_save`, `skip_logos`, `skip_opening_movie`, `[mods.adventure-autosave] adventure_auto_save`,
    `[mods.model-outline] model_outline` (F10 > Graphics writes it there; the other options have no F10 control and
    their unused setters went). `runtime_config.h` `MigrateLegacyModKeys` runs on every parse: a document with an old
    key is rewritten (toml11, comments kept, the moved key takes its comment along, an emptied `[game]` goes; a key
    the new place has is dropped, the new one wins), the moves are logged (`[runtime-config] Config.toml: [game]
    cheats_menu = false moved to [mods] disabled ("cheats-menu")`) and `LoadConfigFile` writes the file back once.
    The launcher's `EnsureFeatureDefaults` writes `[mods.quick-start]` and adds no default beside a key still under
    `[game]`; the `cheats_menu` default went (the mod is on unless listed). `CheatsMenu::Enabled` is the mod being on;
    `AdventureSave::Enabled` the mod on and its option. `tools/run.ps1` and `tools/instance.mjs` write
    `[mods.quick-start]` (and look for it in the extra TOML), `adventure-save-check.mjs` writes
    `[mods.adventure-autosave]`. ctest `runtime_config_tests` reads an old-style and a new-style `Config.toml` to the
    same mod state.
11. **Delete the old system (M-L).** Macros, trampolines' registration, priorities, `NextTranslation` /
    `BaseTranslation`, native index in translator / launcher / tools, `native_entries.tsv`, `check-bindings.mjs`.
    As built: runtime: `PPC_NATIVE_OVERRIDE[_VOID]`, `REGISTER_NATIVE_*`, `REGISTER_TRANSLATED_FUNCTION` and the
    registering `AbiTrampoline`s are gone (the argument marshalling stays as `AbiCall<Sig>::InvokeCpu`, used by
    `OPGA_PLATFORM`); `FunctionKind` is `BaseTranslated` / `Native`, the winner of an address its native, and a second
    native is no longer dropped as a "duplicate" (only the same function registered twice is), so `Sites::Freeze`
    sees it; `GuestFunctions::Entry(addr)` replaces `BaseTranslation` / `NextTranslation` / `MKW_GUEST_NEXT`, and
    `OpgaGuest::CallBase` (unused) went. Translator: `SiteIndex` (`Sites/SiteIndex.cs`, the rows of `sites.toml`) is
    the only input about host code of `translate-recursive` and `emit-build-shards` (no `--native-source-dir` /
    `--native-index`; a project without `runtime.sites` has none); `RuntimeNativeIndex`, `RuntimeNativeIndexFile`,
    `emit-native-index`, `RuntimeNativeFunctionAbiProvider` (void-stub ABIs), `emit-sites` and `SitesGenerator`
    (with its stale `hle/opga/*.cpp` paths) are deleted, and `recomp.yml` `runtime:` has only `sites`. The scan of
    `runtime/src` stays for `check-sites` only (`Sites/RuntimeSourceScan.cs`: `OPGA_PLATFORM` lines, the providers'
    effects, hub bindings) and `native_entries.tsv` with it went (a row off a MAP start is an error). The emitter
    writes `BulkTranslatedFunctionRecord`s without `priority` / `moduleId`: `generated/` differs from step 0 in
    `shards.cmake`, `sites/` and the 16 `base_registration` tables, which equal step 0 byte for byte with `0u, 0ull,`
    put back (`build/logs/p109/s11-generated-diff.txt`); the other 148 files are identical. Launcher: the native-index
    steps of `Build-Installer.ps1`, `build-appimage.sh`, `macos/build-setup-pkg.command`, the native-index identity
    of `build-cache.sh` (now `opga-translation-v2`) and `ToolkitFingerprint.cs` (`opga-toolkit-translation-v2`: a
    runtime source change no longer touches the translation identity, a `sites.toml` change does) and
    `--native-source-dir` of the local-build scripts are gone. CI's tools job runs `check-sites.mjs`.
12. **Records (S).** Design corrections (B), `STATUS.md`, `translator/README.md`, `LOOP.md`, `CONTRIBUTING.md`, vault.
    As built: design 17.4 ("Phase 0 as built") lists the corrections and what steps 10 and 11 added; README,
    CONTRIBUTING, LOOP and STATUS name the new keys, paths and checks; the vaults record the step.

Order: 1-4 in sequence; 5; then 6 and 7 in parallel; 8 after 7; 9a then 9b in parallel; 10, 11, 12 in sequence.
