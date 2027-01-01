# Mod system phase 3: scripts and services

Status: complete (2026-12-31 to 2027-01-01). Commits: `af78e01` (plan), `8ef3cf7` (step 1, mod RAM), `e684630` (step 2,
the thunk pool), step 3 dropped (F15), `6b2396e` + `08b65fb` (step 4, Luau and the script host), `6706b37` (step 5, the
script API core), `63a513a` (step 6, options), `3cdbeee` (step 7, menu lists), `fa636e8` + `8dd206d` (step 8, battle
points), `d0de927` (step 9, the text service), `4c5f950` (step 10, the sound service and the pop fix), then the step 11
docs commit. As built: design `docs/mod-system-design.md` 17.7; each step's "As built" note below. Started after phase
2 completed (design 17.6). The user asked that the phases run back to back, so the open questions of the draft were
settled with their recommendations ("Decisions taken" at the end).

Phase 3 of `docs/mod-system-design.md` 18.1 adds the following, on branch `feature/mod-system` with one commit per
verified step, on top of phase 2:

- mod RAM at `0x81800000` (design 11.3) and its allocator (the mod heap, slot 14, is dropped: F15);
- the callback thunk pool (design 9.5);
- the Luau script host, one sandboxed VM per mod (design 10.1, 10.2, 16);
- the script API core (design 10.3, 10.4, 15);
- the options service (design 11.4);
- the text service (design 11.1);
- the sound service and the MusyX deferred pop fix (design 11.2, 9.6.1);
- the first user hook points: menu lists, battle, stage music, AI level (Appendix A.3, A.8, A.12, A.13).

R6 is settled (18.2). R6f (mod RAM on macOS) stays blocked: the macOS build must compile every step, but the runtime
check needs a Mac. The prototype branch `research/modram` that R6c used no longer exists in the repository, so step 1
rebuilds it from design 11.3.

## Decisions (where this plan narrows or fixes the design)

- **F1. Mod RAM layout.** 8 MiB at `0x81800000` with the aliases `0x01800000` and `0xC1800000` (design 11.3). Split:
  - `0x81800000`-`0x81FFBFFF`: the runtime arena. The host keeps its bookkeeping (no guest headers), with
    first-fit allocation, free and an owner tag per block. It holds text textures, records and the blocks the bundled
    mods kept at ArenaLo. (The plan had the arena end at `0x81BFFFFF` and the mod heap above it; with step 3
    dropped, F15, the arena runs up to the thunk pool.)
  - `0x81FFC000`-`0x81FFFFFF`: the thunk pool, filled with `trap` `0x7FE00008`.
  - Memory is not a design limit (section 11, F15). If mod RAM ever runs out, the fix is widening the window to
    40 MiB (design 11.3), not a smaller mod. The report lists use per owner.
- **F2. The thunk pool is one `[thunks]` table, not 4,096 rows.** `projects/opga/sites.toml` gets
  `[thunks] count = 4096, base = 0x81FFC000`. Pool addresses are not `MAP.txt` function starts, so per-address
  `kind = "thunk"` rows cannot pass `check-sites`' function-start rule. `check-sites` compares the table with the
  runtime's constants (`mods/thunks.h`), the way it compares rows with the code. `kind = "thunk"` rows stay rejected.
  - Codegen does not change. Indirect calls already resolve through `FindRawByAddressPtr` (a hash lookup,
    `guest_abi/dispatch.h`), so the runtime registers 4,096 natives before `TranslatedFunctionRegistry::Finalize`.
  - Each native is one instance of a template entry `ThunkEntry<I>`, so it knows its index without reading CTR or LR.
  - Thunks are C++ only. Services and registries hand them out with a typed handler; scripts never see one.
  - A call to a thunk nobody took is a fatal report naming the index, as an unknown address is today.
- **F3. Luau.** Vendored as `runtime/third_party/luau`, beside `toml11` and `libco` (the runtime's third-party
  folder, not the repository's `third_party/`, which holds aurora). Licence MIT.
  - Pin the newest upstream release tag at the time of step 4, recording the tag and commit in
    `runtime/third_party/luau/VERSION`.
  - Only `Common`, `Ast`, `Compiler` and `VM` are built, as a static library from our own
    `runtime/cmake/Luau.cmake`. No CLI, no tests, no `CodeGen` (JIT), so the NativePrebuilt and macOS paths need no
    extra platform support. The JIT can come later behind a switch.
- **F4. Budget by interrupt, not by instruction count.** Luau has no instruction-count hook. The budget uses
  `lua_callbacks()->interrupt`, which runs at calls and loop back-edges, and checks elapsed time:
  - a warning past 2 ms in one handler call (developer mode);
  - stopped past 100 ms, after which the mod's scripts are disabled;
  - the top-level chunk at load gets 2 s.

  The numbers are starting values; the report shows per-handler maxima. There is no memory cap (section 11; the
  user's rule: the runtime gives mods what they need), but each VM's allocation total is reported.
- **F5. Errors disable the mod's scripts, not its files.** Every call from the hub into a VM is protected (pcall,
  and no Luau error or C++ exception crosses into guest code or a fiber switch). On the first error or budget stop,
  the mod's handlers become pass-throughs:
  - a filter returns its input;
  - a veto allows;
  - a provider calls `vanilla()`;
  - a list makes no edit;
  - phased halves do nothing.

  The chain shape stays frozen (design 9.3). The error goes to the log with a Luau traceback, to the report, and to
  the Mods page row ("scripts stopped: <reason>"). An on-screen toast is not built in phase 3 (no toast system
  exists in the runtime; searched `runtime/src`).
- **F6. Script bindings are a separate, opt-in layer over the C++ points.** A point is visible to scripts only when
  its group registers a script binding: name, kind, context fields (type, read-only or writable), value type and key
  type. Bindings expose typed fields from guest state, never the `CpuContext` that phase-0 contexts still carry
  (correction B3). `opga.api.has(name)` is true exactly for bound points and services. Points on `job` or `interrupt`
  threads (design 9.7) cannot be bound.
- **F7. Load-time rules.** Each mod's entry chunk runs inside `mods::Boot`, before `HookHub::Freeze`, so that is
  when its subscriptions are made. Guest memory does not exist yet: guest-reading API calls at top level fail with
  "not available while loading". `require` resolves only inside the mod's `scripts/` folder (read once at load).
  There is no other file API in phase 3.
- **F8. Capabilities.**
  - A mod with `[scripts] entry` but without `capabilities.scripts = true` is in error (load rule in `mods::Resolve`),
    so the Mods page never runs code it did not show.
  - `opga.mem` (read and write of MEM1 and mod RAM, marked unstable) needs `memory_raw`; otherwise calling it raises
    "capability memory_raw not declared".
  - `save`, `input_host`, `settings_write` and `card_errors` parse, but their APIs come in later phases.
    `opga.api.has` says false for them.
- **F9. Developer reload is not in phase 3.** Design 10.2's `developer = true` reload is not in the 18.1 row; it
  comes later and swaps handlers inside the frozen subscriptions.
- **F10. Options are read live; there is no change event yet.**
  - `options.toml` declares `[[option]]` rows with `key`, `type` (bool, int, choice, string), `label`,
    `description`, `default`, and per type `min` / `max` / `step`, `choices = [{ value, label }]` or `max_length`.
  - Values live in `Config.toml` `[mods.<id>]`.
  - The Mods page writes them, and `opga.options.get` reads a mutex-guarded store the page updates, so a script
    sees a change on its next call.
  - A bad row is dropped with a warning; a stored value of the wrong type or out of range falls back to the default
    with a warning.
  - `options.changed` comes later.
- **F11. The text service starts from the game's own glyphs.** Phase 3 generalizes the cheats menu's label builder
  (`runtime/src/hle/opga/cheats_labels.*`: the 33-px menu font cut from group 0xB words in guest RAM) into
  `mods/text_service.*`. Labels are C4 textures with texture records in mod RAM, served through `menu.texture`
  keys. A string with a letter the font lacks is refused with an error that names the letters. The bundled font and
  the dialogue styles (41-px lines, name plates; design 11.1) are not in phase 3: see open question 2.
- **F12. Sound in phase 3 is ADX only, plus the pop fix.**
  - Mods ship 16-bit PCM WAV at any rate, mono or stereo. The loader resamples to 48,000 Hz and encodes CRI ADX
    encoding 3, 4-bit (vault references/afs), cached per set hash.
  - Music (stereo) is appended to `oga_bgm.afs` (stream ids `0x8000 + index`); mono clips go to `eventeng.afs`
    (`0xA000 + index`), the way the game plays one-channel clips through `80231A20` / `80231928` (vault
    entities/main-dol-layout, LsStream).
  - Cues (`content/sounds/*.toml`) give string ids to vanilla AFS entries, mod files, and vanilla MusyX game sound
    ids.
  - Not in phase 3, because nothing in phase 3 needs a MusyX macro or positional mode (design 11.2 "Fallback"):
    FLAC and OGG input (open question 3), the MusyX mod bank writer, DSP-ADPCM encoding, the resident bank
    (`sound.resident_bank`) and `treasure.voice_group`. They come with phase 6 (fighter voices).
  - The MusyX deferred pop fix (`sound.pop_group`, 9.6.1) is a runtime-tier integrated change and is built here.
- **F13. Dropped (F15).** It placed the slot-14 retry of the mod heap in the runtime tier (`heap_watch.cpp`); there
  is no mod heap now.
- **F14. List points for scripts edit; they do not add behaviour.** Scripts may remove and move entries of
  `menu.top` and `menu.grand_battle` (phase 2 step 6 ids). Adding an entry there needs a mod screen (design 12.1)
  and is refused ("adding entries comes with mod screens"). The one list a script may add to in phase 3 is
  `menu.pause`: an item with a text-service label and an `on_select` callback (step 9). It is bounded by the eight
  rows the adapter allows (`mods/points/menu.h`).
- **F15. No memory fitting on PC** (user decision 2026-12-31). This is a PC recompilation with no memory limit. Mod RAM
  exists only because translated code can reach guest addresses alone, so it is one plain, generously sized guest
  region (the `0x81800000` windows, 8 MiB) with a simple arena allocator. There is no headroom or budget work: no
  heap-slot work, no retry on a failed game allocation, no soft-reset rebuild, no headroom measurement. Step 3 is
  dropped, step 2 is the thunk pool only (no mount fallback), and F13 goes with step 3.

## Steps

Each step ends with:

- a build (`build/all.ps1 build`);
- ctest through `build/all.ps1` only;
- the step's own check;
- one commit;
- one ledger point, verified by opga-verifier.

Game runs use `OPGA_TEST_USER_DATA_DIR` roots under `build/mods-check-tmp/` and fresh test cards. They never use
`build/native/UserData`, and nothing moves the dev memory card: `tools/cheats-check.mjs`, `m9-check.mjs` and
`adventure-save-check.mjs` move it aside, so routes are ported into `tools/mods-check.mjs` instead of run through
them. A card write is fine only inside the test root.

Ghidra work is read-only in project `opga` (`.claude/ghidra-mcp/project.md`, through the ghidra-mcp agent), and
results are filed in the vault by the step that finds them. Each step lists its questions as RQ. These are small
per-step lookups, not a restart of the closed research loop (memory: mod research loop).

### Step 1: mod RAM region and the runtime arena

- `Memory::Config` (`runtime/src/memory.cpp`) gets `MODRAM_PHYS`, `MODRAM` and `MODRAM_UNCACHED` on the MEM1 backing
  (`ClassifyBacking`). `guest_flat_memory.cpp` sizes the section from the highest region end (32 MiB).
- Widen the helpers design 11.3 names to the mod-RAM windows:
  - `CanonicalizeGxMainRamAddress` (`gx_guest_write.h`);
  - `MixResolveRange` (`hle/audio/ax_internal.h`);
  - the aurora write-tracking alias (`hle/gx/gx_guest_write_hooks.cpp`);
  - `InRam` (`hle/opga/heap_watch.cpp`);
  - also `milestones.cpp`'s `0x81800000` bound and `tables.cpp`'s schema check (which keeps MEM1 only).
- `mods/mod_ram.h` / `.cpp`: the runtime arena of F1 (allocate, free, owner, report rows), and the pool fill with
  `trap` words.
- Move the cheats-menu and adventure-autosave blocks from ArenaLo (`system_bridge.cpp` 480-484) into the arena, so
  ArenaLo is vanilla again (design 11.3: "the reserved block under ArenaLo is not needed").
- Test switch `OPGA_TEST_MODRAM=1` (R6c redone): stage disc reads, CMPR / C4 / C8 textures, ARQ uploads and AI DMA
  blocks through mod RAM.
- Unit tests (`opga_mod_ram_tests`, named in design 11.3):
  - aliasing at both ends of all three windows;
  - one host range across `0x81800000`;
  - `0x82000000` unmapped;
  - arena allocate / free / merge / owner rows;
  - the trap fill.
- Game check (`tools/mods-check.mjs modram`):
  - a 40 s run to the title with `OPGA_TEST_MODRAM=1` logs the staged counts with no mismatch, and the title capture
    matches a run without it (pixel diff below the noise of phase 1's texture check);
  - with no switch, the log shows ArenaLo at its vanilla value, and the "Saving" texture block's address in mod RAM
    (the auto-save allocation is made at boot).
- Shared vault (`@recomp`): the mod RAM mapping is a runtime pattern; record it on `projects/opga.md` and on the
  matching runtime page.

As built (`runtime/include/guest_abi/memory.h`, `src/memory.cpp`, `include/mods/mod_ram.h`, `src/mods/mod_ram.cpp`,
`src/mods/mod_ram_test.cpp`; tests `runtime/tests/mod_ram_tests.cpp`; check `tools/mods-check.mjs modram`):

- **The map.** `Memory` names the windows (`kModRam*`, and `kRam*` for MEM1 and mod RAM together, 32 MiB per window).
  `GameCubeDefaults` has seven regions: `MEM1_PHYS`, `MODRAM_PHYS`, `MEM1`, `MODRAM`, `MEM1_UNCACHED`,
  `MODRAM_UNCACHED`, `LOCKED_CACHE`. `ClassifyBacking` puts all six RAM windows on the MEM1 store, which
  `guest_flat_memory.cpp` already sized from the highest region end (now 32 MiB). `guest_flat_memory_macos.cpp` needed no
  change: it sizes its store the same way and maps with the same `0x01FFFFFF` offset mask. It was not compiled here,
  and R6f stays blocked.
- **Beyond the plan: one host range across 0x81800000.** The fast path already crossed the edge, because the page
  table's bias needs only adjacent host pages. The checked path did not: `TryResolveRegion` resolved per region, so a
  range longer than 8 bytes across `0x817FFFFF` / `0x81800000` (a DMA copy, `Memory::Contains(0x80000000, 32 MiB)`)
  failed. It now runs on into the next region when that region starts where the last one ended, in guest and host
  addresses. It keeps the 4 GiB overflow guard that `opga_memory_access_tests` checks.
- **Widened helpers.**
  - `CanonicalizeGxMainRamAddress` and the GX write-generation map now cover 32 MiB.
  - The aurora alias is `kRamSize` when mod RAM is mapped.
  - `MixResolveRange` reads the mapped span from a new `g_mixRamSize` (32 MiB, or MEM1 alone in a test map), set by
    `RefreshMixMemoryMap`.
  - `heap_watch.cpp` `InRam` (its heap walk) and the `milestones.cpp` battle-trace bound go to `0x82000000`.
  - `tables.cpp` keeps MEM1 only, with a comment: a schema names a game table.
  - The crash dump's hexdump also takes registers that point into mod RAM.
- **The arena** (`mods::modram`): `Arena` is first fit with the books on the host (a `std::map` of blocks; neighbouring
  gaps are one gap). A size rounds up to the alignment (32 by default; a power of two, at least 4). The runtime arena
  (`Allocate` / `Free` / `Blocks` / `UseByOwner` / `Failures`) locks a mutex. A request that does not fit returns 0 and
  is logged as `[mods] mod RAM arena: <owner> asked for ...`; `mods::Boot` makes each such line a report error.
  `InitializeGuest` runs from `SystemBridge::Initialize` right after `Memory::Init`. It writes the 4,096 trap words,
  reads them back, and logs `[mods] mod RAM: 8 MiB at 0x81800000 (physical 0x01800000, uncached 0xC1800000): arena
  0x81800000-0x81FFBFFF, thunk pool 0x81FFC000-0x81FFFFFF (4096 trap words)`. After the plan cut (F15) the arena
  takes all of mod RAM below the thunk pool (0x7FC000 bytes); there is no budget or headroom check, only the failure
  line of a request that does not fit.
- **The bundled blocks.** Both bundled mods take their block in `Subscribe` (before `Memory::Init`: allocating needs no
  guest memory), in registry order:
  - `adventure-autosave` at `0x81800000` (+0x1000, the "Saving" texture);
  - `cheats-menu` at `0x81801000` (+0x10000).

  `cheats_menu.h` and `adventure_save.h` keep the address in an atomic, and `BlockBase()` reads it.
  `SeedLowMemDefaults` writes the vanilla ArenaLo `0x8040E4A0`. Its log line is one `fprintf` now (it was torn by
  other threads' output in the game check).
  - Beyond the plan: the auto-save block is taken whenever the mod is on, whatever `adventure_auto_save` says. The
    arena is outside the game's memory, so a 4 KiB block costs the game nothing; it used to be added below ArenaLo only
    with the option on.
  - A mod whose block cannot be taken stays off.
  - The report has a "Mod RAM" section after "Hidden content": address, size, owner and purpose per block, the use per
    owner, and the bytes used of the arena.
- **`OPGA_TEST_MODRAM=1`.**
  - Each disc read (`ReadDiscToGuest`), ARQ / AR transfer (`ar.cpp` `Transfer`) and AI DMA block (`PushAudioBlock`, where
    the block is consumed) is copied into a staging block of the arena. The copy is written through the cached flat
    guest view and compared through the physical, uncached and cached views. The bytes read back through the physical
    window are what the copy delivers.
  - The staging blocks are dvd 0x80000, arq 0x40000, ai 0x10000 and textures 0x200000, owner `runtime:modram-test`.
  - CMPR / C4 / C8 textures (`GXInitTexObj`, `GXInitTexObjCI`) are copied into the texture block, and their texobj
    gets the copy's physical address (`0x018xxxxx`). A later init of the same source reuses the copy, or refreshes it
    when the bytes changed, with a GX write notice.
  - Differences from R6c: the textures are in arena blocks, not at a fixed `0x81C00000`. Disc reads are 31 rather
    than 77, because the check skips logos and movie.
- **Unit tests** (`opga_mod_ram_tests`, linked with `memory.cpp` and the real flat mapping):
  - the arena: first fit, rounding, alignment gaps, owner rows, free and merge, the last gaps filling up, refusals,
    the runtime arena's failure row;
  - the window conversions;
  - aliasing at both ends of all three windows, through `Memory` and through the flat guest views;
  - one host range across the edge in each window, and a word straddling it;
  - `0x02000000` / `0x82000000` / `0xC2000000` unmapped;
  - GX canonicalization and write tracking in mod RAM, `MixResolveRange` in mod RAM;
  - the trap fill.

  `opga_memory_access_tests` expects the seven regions. `opga_system_bridge_tests` checks that `InitializeGuest` runs
  once, after `Memory::Init` and before the DOL load.
- **Game check** (`node tools/mods-check.mjs modram`, also in `all` and `game`):
  - `modram`: with the switch, the last summary showed 31 disc reads (0x3BE000 bytes), about 870 ARQ transfers, about 4,000
    AI blocks and 59 textures moved (0x4FA20 bytes), with 0 mismatches. The titles 6 and 9 s after they start differ by
    0.5-1.0 per channel over the picture and 0.03-0.05 over the logo (bounds 4 and 8). Both runs log the layout line,
    the two blocks, ArenaLo `0x8040E4A0 - 0x817F0000` and the report rows.
  - `modram-autosave`: `tools/adventure-save-check.mjs` "credits" on a root with a copy of the dev card. The "Saving"
    hint is cut into its block and drawn 60 frames, the save writes the root's card copy, and no window shows.
  - The plan's "save" route of that check does not fit today's dev card: Luffy has an adventure, so a `ConfirmMessage`
    comes after the captain. Its YES continues to the sea map with "nothing new to save".
  - The cheats menu's block has no game case. It is built at the first battle pause menu, and the battle route is
    step 8 (step 9's check toggles Infinite HP).
- **No Ghidra question** in this step.
- **Regressions** (P134): ctest 306 passed (305 + `opga_mod_ram_tests`) plus the 14 aurora `NOT_BUILT`; mods-check
  all 29/29 (16 headless, 12 game cases with both modram cases, the dev UserData untouched); credits 25/25; cli-check
  8/8; controls 3837/3885 (the 48 failures are all prompt lines); check-sites 286/286; m3-gate and m10-gate FINISHED.

### Step 2: the thunk pool

- `[thunks]` table (F2) in `sites.toml`; `Translator.Core/Sites` parses it; `check-sites` checks it against
  `runtime/include/mods/thunks.h`.
- `Thunks::Take(owner, name, handler)` returns a guest address; `Thunks::Freeze` registers the 4,096 entries in
  `Sites::Freeze`. The report gets a "Thunks" section (index, address, owner, name).
- No first user in this step (F15): the mount fallback of the draft is dropped. The 3,762-file `oga2.apf` limit
  (`archive_compose.cpp` E5) stays a plain refusal. If a real mod set ever needs more, it can be lifted then by
  pointing the mount's alloc / free hook words (`0x80356708` / `0x8035670C`) at two thunks on the arena.
- Unit tests (`opga_thunk_tests`):
  - index and address mapping;
  - taking after the freeze is refused;
  - an untaken thunk is fatal;
  - the `[thunks]` parse and `check-sites` cross-check in the translator tests.
- Game check: a run to the title with a test thunk taken (a test switch) logs its call through an indirect call, and
  `archive-many` (2,000 files) is unchanged.

As built (`runtime/include/mods/thunks.h`, `src/mods/thunks.cpp`, `src/mods/thunks_test.cpp`; tests
`runtime/tests/thunk_tests.cpp`, the translator's `SitesManifestTests`, `SitesCheckerTests`, `SiteLayerTests`; check
`tools/mods-check.mjs modram`, case `modram-thunks`):

- **The table.** `projects/opga/sites.toml` has `[thunks] base = 0x81FFC000, count = 4096` after `schema`.
  `SitesManifest` parses it into `ThunkPool` (keys `base` and `count` only, both required, base 4-aligned, count > 0, no
  wrap past 0xFFFFFFFF, no `[[site]]` row inside the pool, not an inline table) and writes it back in `Serialize`.
  `RuntimeSourceScan` reads the literal constants `kPoolBase` / `kPoolCount` of `runtime/include/mods/thunks.h` and
  `kBase` / `kSize` / `kThunkPoolBase` of `mods/mod_ram.h`. `ThunkDifferences` then reports:
  - a table without the header, or the header without a table;
  - a base or count other than the runtime's;
  - a pool outside mod RAM, or one that overlaps the runtime arena.

  There is no MAP.txt check for the pool. These problems belong to no row. The check-sites summary gains
  `"thunks": 4096`.
- **`kind = "thunk"` rows stay refused** (F2), now with the reason "the thunk pool is the [thunks] table" in check-sites
  and in `SiteIndex` (the translator). That replaces design 17.4 item 5's "until mod RAM exists": the rule now exists
  because pool addresses are not function starts, not because mod RAM is missing.
- **Translate stage.** It was rerun. Only `generated/build_shards/sites/sites_table.cpp` changed (the sites.toml
  digest); the other 180 generated files are byte-identical. Codegen does not change.
- **The API (`mods::thunks`), as the task named it** (deviation: the plan's `Thunks::Take`):
  - `Allocate(owner, name, handler, thread = Game)` returns the guest address of the lowest free thunk, or 0 when all
    are taken. It logs `[mods] thunk <i> 0x<address> for <owner> (<name>, <thread> thread)`. A failure is logged and
    kept, and Boot / `RecordModRam` turn it into a report error.
  - `AllocateQuiet` does the same without the line.
  - `Release(address)` gives a thunk back.
  - Also `Taken()` (index, address, owner, name, thread, calls), `FreeCount()`, `Failures()`, `Freeze()`, `Frozen()`.
  - The handler is `std::function<void(CpuContext*)>`. `Typed(callable)` makes one from a typed C++ callable: integers,
    enums and guest pointers (`uint32_t`) from r3.., float / double from f1.. in EABI order, the result to r3 (signed
    values sign-extended) or f1.
  - Address helpers: `AddressOf`, `IndexOf`, `IsThunk`, `InPool`.
- **Beyond the plan: allocation works before and after the freeze.** The plan refused taking a thunk after the freeze.
  The entries are registered once for all 4,096 thunks, and holders only fill a slot (an atomic pointer the entry reads),
  so a mod screen or a scripted stage can take thunks while the game runs. Only `Freeze` after
  `TranslatedFunctionRegistry::Finalize`, or a native already registered inside the pool, is a boot error. A released
  holder is kept until exit, not freed, because a call on another thread may still be running it. Whoever stored a
  thunk's address in a game word must clear the word before releasing the thunk.
- **Beyond the plan: `thunks::Freeze` runs from `mods::Boot`, right after `Sites::Freeze`** and before `Finalize`, not
  inside `Sites::Freeze`. That way `opga_sites_tests`, `opga_hook_hub_tests` and `opga_mod_points_tests` do not link the
  pool.
- **Dispatch.** Each entry is the template instance `Entry<I>` (an array built with `std::make_integer_sequence`),
  registered with the function registry as `thunk#<i>` with the f14-f31 guard (`fullFprMask`). The generated
  `InvokeIndirectCpu` reaches it through `FindRawByAddressPtr`. A call to a thunk nobody holds goes to the site
  backend's fatal error:

  ```text
  [thunks] the game called thunk <i> at 0x<address>, which nobody holds (never taken | released by <owner> (<name>));
  LR 0x<lr>. ...
  ```

  A misaligned address inside the pool has no entry, so it stays the dispatcher's missing-target fatal error, as it was
  before the pool existed.
- **Threads (design 9.7).** Each thunk declares the thread the game calls it on (`SiteThread`, shown in the report).
  - A C++ handler runs on the calling guest thread and must not block on a job or interrupt thread.
  - A handler that ends in a script (step 4 on) must be declared Game, and its service checks the fiber before it
    enters the VM.
  - The pool itself runs no scripts and checks no thread in step 2: no script-backed thunk exists yet.
- **Quiet arena allocation.** `modram::AllocateQuiet` is `Allocate` without the per-block line, for owners that take
  many small blocks (the text service, step 9).
- **The report.** The "Mod RAM" section gets a `### Thunks` subsection after the arena tables: thunk, address, owner,
  name and thread per thunk, the count per owner, and "N of 4096 thunks taken".
  - `mods::RecordModRam()` (`mods/boot.h`) reads the arena and the pool again, adds the failures that are new since the
    last read, and rewrites the report.
  - Boot runs the same read. An owner that allocates after the boot calls it once its allocations are done.
- **`OPGA_TEST_THUNKS=1`** (test only):
  - `mods::Boot` takes thunk 0 for `runtime:thunk-test` before the hub freezes, and subscribes it (runtime tier) to
    `scene.change`.
  - At the first scene change it stores `0x81FFC000` in the task-update hook word `0x80399570`, takes a second thunk
    quietly, and calls `RecordModRam`.
  - `Task::RunUpdates` `80258F6C` calls that word with `bctrl` before each update node. The handler counts the calls
    and logs the first and every 1000th.
  - Deviation: the plan said "at the first frame". A store at the first `GXCopyDisp` milestone was wiped before the game
    called the word (the first run logged the store and no call), so the store moved to the first scene change.
- **Unit tests** (`opga_thunk_tests`, fake registry):
  - the mapping at both ends and the aliases;
  - 4,096 distinct entries named `thunk#<i>` with the FPR guard;
  - a second `Freeze` registers nothing; `Freeze` after `Finalize`, or with a native already in the pool, is refused;
  - allocation is lowest-first, before and after the freeze;
  - release, reuse, refused releases, a missing handler;
  - exhaustion at 4,097 with the failure row, and room again after a release;
  - a guest indirect call into a typed handler (r3, r4, f1, r5 in, signed r3 out, r1 / r31 / f14 untouched), into a
    float result in f1, and into a raw handler that sees LR;
  - call counts, and a new holder on the same entry;
  - fatal calls to a never-taken and to a released thunk, and the missing target of a misaligned pool address.

  `opga_mod_loader_tests` renders the report's thunk rows, and `opga_mod_ram_tests` a quiet arena block. The translator
  tests cover the `[thunks]` parse, its round trip, nine bad tables, and the check-sites cross-check (match, missing
  either side, other base / count, arena overlap, outside mod RAM).
- **Game check** (`modram-thunks`, in `modram`, `game` and `all`): headless, logos and movie skipped, about 18 s.
  - The pool is frozen with 1 thunk taken. The word is set at the first scene change (it was 0), and thunk `0x81FFC004`
    is taken after the boot.
  - The first call is `r3 0x803925A0 r4 0x00000203 lr 0x80258FE0`: a task in MEM1, its flags, and the return address
    after the `bctrl` at `80258FDC`. The run ends at the 1000th call.
  - The rewritten report lists both thunks and 2 for the owner.
  - The `modram` case also checks that without the switch the pool logs
    `[thunks] frozen: 4096 entries at 0x81FFC000-0x81FFFFFF, 0 taken` and the report has no thunks.
  - `archive-many` (2,000 files) still reaches the title.
- **No Ghidra change.** One read-only lookup in project `opga`:
  - `Task::RunUpdates` `80258F6C` loads the hook at `80258FCC` (`lwz r12,0x7030(r31)`, r31 = `0x80392540`) and calls it
    at `80258FDC`. The return value is unused: r3 is reloaded at `80258FE4`.
  - The only other access to `0x80399570` is the zero store in `InitSystem` `802590A0` at `80259694`.
  - `Task::RunDraws` `80258EE8` has no such hook.
- **Regressions** (P145):
  - build ok;
  - ctest 307 passed (306 + `opga_thunk_tests`) plus the 14 aurora `NOT_BUILT`;
  - `dotnet test` 847 passed;
  - check-sites 286/286 with `"thunks":4096`; m1-gate FINISHED;
  - mods-check all 30/30 (16 headless, 13 game cases with `modram-thunks`, dev UserData untouched). After the last
    change (`modram::AllocateQuiet`), headless 16/16 and `modram` 4/4 were run again;
  - credits 25/25; cli-check 8/8; m3-gate and m10-gate FINISHED.

### Step 3: the mod heap (slot 14)

Dropped (F15): no mod heap, no slot-15 retry, no soft-reset rebuild.

### Step 4: Luau and the script host

- Vendor Luau (F3): `runtime/third_party/luau/` with `LICENSE.txt`, `VERSION` and a README naming what is built.
  Add `runtime/cmake/Luau.cmake`, linked by `RuntimeLibrary.cmake` and the tests.
- Find where the runtime's third-party code is fingerprinted and shipped (the "own package fingerprint" of
  `RuntimeFingerprint.cmake`, the launcher's local build, NativePrebuilt) and add Luau there. Add its licence to the
  installer's third-party notices.
- `mods/script_host.h` / `.cpp`:
  - one `lua_State` per mod;
  - sandbox: base, `string`, `table`, `math`, `bit32`, `utf8`, `coroutine`; no `io`, `os` (except `os.clock`),
    `debug` (except `traceback`), `loadstring`, `getfenv` / `setfenv`, or bytecode loading; `luaL_sandbox` after
    setup;
  - `require` (F7), the budget (F4), errors (F5), capabilities (F8).
- `mods::Boot`: compile and run each on-mod's entry in load order, after the bundled mods subscribe and before the
  freeze.
- The report gets a "Scripts" section: entry, modules, VM memory, subscriptions, errors with file:line.
  `--mods-check` runs this too, so script errors fail it.
- Fixtures (`runtime/tests/mods/scripts-*`):
  - a good script;
  - a syntax error;
  - an error at load;
  - access to `io` / `os.execute` / `loadstring`;
  - `require` outside `scripts/`;
  - `opga.mem` without `memory_raw`;
  - an endless top-level loop;
  - `[scripts]` without `capabilities.scripts`.
- Unit tests (`opga_script_host_tests`): each fixture's outcome; the sandbox globals; the budget stop; the pass-through
  after an error; two VMs isolated.
- Checks:
  - headless `scripts` cases in `tools/mods-check.mjs` and `tools/cli-check.mjs` (exit codes, report rows);
  - a game run with the good fixture reaches the title, with its load line in the log.

As built (`runtime/third_party/luau/`, `runtime/cmake/Luau.cmake`, `runtime/include/mods/script_host.h`,
`script_rows.h`, `src/mods/script_host.cpp`; the F8 load rule in `src/mods/loader.cpp`; tests
`runtime/tests/script_host_tests.cpp` and `mod_loader_tests.cpp`; fixtures `runtime/tests/mods/scripts-*`; checks
`tools/mods-check.mjs` and `tools/cli-check.mjs`):

- **Luau 0.751** (the newest release tag on 2026-12-31), commit `658989e5a686c2983fc47bbf28c20a4733aef232`, downloaded
  with the user's approval. Deviations from F3:
  - `Bytecode` is vendored and built too: upstream moved the `BytecodeBuilder` the compiler needs out of `Compiler`.
  - The record is `runtime/third_party/luau/UPSTREAM.txt` (repository, tag, commit, folders kept, local changes: none),
    not `VERSION` and a README. The 127 upstream files are byte-identical to the tag's blobs (LF, as upstream stores
    them; the clone's CRLF working copy was converted back and checked with `git hash-object --no-filters`).
  - `THIRD-PARTY-NOTICES.md` lists Luau and its Lua 5.1 licence.
- **Build.** `Luau.cmake` makes the static library `opga_luau` (alias `opga::luau`) from the five `src` folders:
  `UNITY_BUILD OFF`, warnings off (`-w`), `-fno-math-errno` as upstream sets it, and none of the runtime's `-ffast-math`
  (Luau needs IEEE NaN and infinities). `CMakeLists.txt` includes it right after `HostLibraries.cmake`, so the
  products and the platform-test configuration share one definition. It is linked through
  `mkw_runtime_link_dependencies` (the runtime object library and the imported prebuilt runtime archive) and by
  `mkw_configure_product`, since an object library does not pass its links on. It is compiled from source in every
  configuration, like `opga_platform`: the native prebuilt package does not carry it. The package's third-party
  source fingerprint (`Get-OpgaThirdPartySourceFingerprint`) already hashes all of `runtime/third_party`, so a Luau
  update invalidates a harvested runtime archive. The macOS compile audit links it too. `script_host.cpp` stays in the
  runtime's unity groups; its file-local helpers carry a `Script` prefix.
- **The host** (`mods::scripts`): `Host` (`Load`, `Find`, `All`, `BeginFrame`, `Shutdown`, `Rows`, `StoppedCount`,
  `SetStopListener`, `RegisterApi`) and `Vm` (`Keep` / `Release` / `Call` of handlers, `Stop`, `AddSubscription`,
  `Of(L)`, `RequireCapability`, `RequireRunning`, `HasCapability`, `Loading`, `Stopped`, `StopReason`, `Row`).
  `scripts::Live()` is the runtime's host; it is never destroyed (a static destructor at exit could close a VM another
  thread still calls).
- **The sandbox.** `lua_newstate` with a counting allocator (bytes now and peak per VM, no cap). Opened: base,
  coroutine, table, string, math, utf8, bit32; `os` is replaced by a table with `clock` only and `debug` by one with
  `traceback` only; `loadstring`, `getfenv` and `setfenv` are removed. `buffer` and `vector` are not opened (not in the
  plan's list). `print` writes `[mod:<id>] <text>` to stderr. Every module is compiled from source with
  `luau_compile` (optimization 1, debug level 1 for lines and names); nothing loads bytecode a mod ships. `luaL_sandbox`
  seals the globals, the libraries, the string metatable and `opga`; the host also seals `opga`'s sub-tables. Each
  module, the entry included, runs in its own environment (`luaL_sandboxthread`).
- **`require`** (F7). The VM is made from a snapshot of every `*.luau` / `*.lua` file under the mod's `scripts/`,
  read once; a file whose real path is outside the folder (a link) is skipped with a warning. A name with `./` or `../`
  is relative to the requiring module's folder, any other name to `scripts/`; `.luau`, `.lua`, `/init.luau`, `/init.lua`
  are tried. A name that leaves `scripts/`, a backslash, a drive, an absolute path or an `@alias` is refused, a cycle is
  an error, a module runs once and its first result is cached (`true` when it returns nothing). Names are
  case-sensitive on every platform.
- **Lifetime** (F7). `mods::Boot` loads the VMs of the user mods that are on and have `[scripts] entry`, in load order,
  right after their Hub owners are registered and before the hidden-content subscriptions and `HookHub::Freeze`.
  `Vm::Loading()` is true while the entry runs; `RequireRunning(L, api)` raises "<api> is not available while
  loading". `main.cpp` calls `scripts::Live().Shutdown()` after the fibers stop at a normal exit and before
  `--mods-check` returns.
- **Budget** (F4), in `lua_callbacks()->interrupt` (no instruction count in Luau): the entry chunk 2,000 ms, one call
  100 ms, all calls of one frame 250 ms. The per-frame limit is new (the task asked for one); it is off until
  `Host::BeginFrame` first runs, which step 5's `frame` event will call. Over a limit the interrupt raises
  "<file>:<line>: <what> ran longer than <n> ms (the load | per-call | per-frame limit)" at the running Luau function
  and keeps raising at every later safepoint, so `pcall` inside the script cannot swallow it (the `scripts-loop` fixture
  tries). There is no developer mode in the runtime yet, so the 2 ms warning is not tied to one: every call over it is
  counted per handler (the report's Calls table), and the first one per handler is logged.
- **Errors** (F5). Every entry into a VM is `lua_pcall` with a traceback handler around a C body, inside a C++
  `try`; no Luau error or C++ exception leaves `Load` or `Call`. The first error or budget stop stops the VM:
  `Call` returns `Skipped` from then on (the caller passes through), the log gets
  `[scripts] <id>: scripts stopped: <message>` and the traceback, the report gets an error
  `scripts stopped: <message>` and the Scripts rows, the Mods page row shows "scripts stopped: <message>", and a stop
  after the boot rewrites the report (the stop listener). The mod stays on: its files, tables and textures are kept.
- **Capabilities** (F8). The loader turns `[scripts] entry` without `capabilities.scripts = true` into an error, and
  an entry that is not a `.luau` / `.lua` path inside `scripts/` (forward slashes, no `.` or `..`) too
  (`IsScriptEntryPath`). `opga.mem` (`read8/16/32`, `write8/16/32`) checks `memory_raw` first ("capability memory_raw
  not declared"), then the load phase, then raises "comes with the script API core (phase 3 step 5)": the reads and
  writes are step 5. Beyond the plan: the Mods page lists each user mod's declared capabilities under its row
  (design 16: "shown on the Mods page").
- **The report** gets a "Scripts" section after "Options": one row per VM (entry, modules loaded, VM memory,
  subscriptions, running / stopped), a block per stopped VM with its error and traceback, and a Calls table (handler,
  calls, longest, over 2 ms). The Calls times vary between runs, the only part of the report that does. The Result line
  says "; the scripts of N stopped". `--mods-check` exits 1 when a VM stopped ("every enabled user mod loaded, but the
  scripts of N mod(s) stopped").
- **Fixtures** (`runtime/tests/mods/scripts-*`): `scripts-good` (`script-good`: two modules, a relative `../` require,
  the sandbox asserts), `scripts-syntax`, `scripts-error` (an error at load with a traceback), `scripts-loop`,
  `scripts-capability` (`opga.mem` without `memory_raw`), `scripts-sandbox` (`script-io`, `script-os`,
  `script-loadstring`, `script-require-out`) and `scripts-nocap`.
- **Unit tests** (`opga_script_host_tests`, with the fixtures and temp mods; a test API `opga.test` registered with
  `RegisterApi` keeps handlers): each fixture's outcome and message; the sandbox's globals and read-only tables; require
  (relative, cached, cycle, refused names, non-script files outside the snapshot); the load phase and the capability at
  load and at call time; arguments and results of a call, a result of the wrong type; the pass-through after an error;
  the per-call limit through `pcall`; the per-frame limit after `BeginFrame`; the warning count; two VMs' globals
  isolated; the stop listener; `Shutdown`. `opga_mod_loader_tests` covers the F8 rule and the entry paths.
- **Checks.** `tools/mods-check.mjs`: eight headless script cases (good; syntax; error; loop; capability; the four
  sandbox mods; nocap; two mods isolated) and the game case `scripts-title` (in `all` and `game`; the good fixture's
  load line and print line, no stop, the title reached, the report's row running). `tools/cli-check.mjs` gains
  `--mods-check` on a root with `script-error` enabled (exit 1, "but the scripts of 1 mod stopped").
- **For step 5.** The API core registers its modules with `Host::RegisterApi(name, install)` before `mods::Boot`
  (an installer gets the `opga` table on the top of the stack; a name registered again replaces the earlier
  installer, so step 5's `mem` replaces the stub). A subscription keeps its handler with `Vm::Keep(L, index)`, names it
  with `Vm::AddSubscription(point)` and calls it with `Vm::Call(handler, point, args, nresults, results)`; `Skipped` and
  `Failed` mean pass through. `Vm::Of(L)` gives the calling mod (for `opga.log` and `opga.options.get`),
  `RequireCapability` / `RequireRunning` are the F8 / F7 checks, and the `frame` event calls `Host::BeginFrame` once
  per frame. `mods::RecordScripts()` rewrites the report with fresh rows. The fiber check (a VM call off the game fiber
  is fatal) belongs in the bindings. Options load after the freeze today (`LoadOptions` in `boot.cpp`); a top-level
  `opga.options.get` needs them loaded before `LoadScripts`.
- **Regressions** (P137): build ok; ctest through `build/all.ps1` 309 passed (308 + `opga_script_host_tests`) plus the
  14 aurora `NOT_BUILT`; mods-check all 41/41 (25 headless with the 8 script cases, 15 game cases with `scripts-title`:
  "scripts/main.luau loaded (3 modules, 475 KiB) in 5.3 ms", the title reached; the dev UserData untouched); cli-check
  9/9 (8 + the failing-script case); credits-check 25/25; m3-gate and m10-gate FINISHED.

### Step 5: the script API core

- `opga.log` (levels; lines `[mod:<id>] ...`), `opga.api.has`, and `opga.api.version`.
- `opga.hook.event / filter / veto / provide / list` over the bindings of F6. `provide` passes `vanilla` and takes
  `{ override = true }`; `filter` takes `{ priority = n }`.
- `opga.mem` behind `memory_raw` (F8).
- `opga.options.get(key)`, moved here from step 6 (its As built note): a thin binding over
  `mods::options::Live().Get(<the calling mod's id>, key)`, and the game run that logs it at each `scene.change` and
  sees a value changed through the Mods page during the run.
- A new `frame` event (A.1) and its action queue (design 10.4: actions queued to the next frame run there).
  - RQ: the function `8007F1C0` calls exactly once per loop pass on the game fiber. Begin frame `8025A544` is the
    candidate; the update pass `80258F6C` can run twice when VBlanks were missed (vault entities/menu-framework).
- Bindings for the points that exist and are safe to expose:
  - `scene.change`, with context `from`, `to`, `branch`;
  - `scene.result`, a phased filter with a writable `result`.

  The binding layer (`mods/script_bindings.*`) turns schema-typed context fields into Luau values; the per-group
  binding tables live in `points/<group>.cpp`.
- The thread check: a VM call off the game fiber is a fatal report.
- Unit tests (`opga_script_api_tests`, with the test hub of `mod_points_tests.cpp`):
  - each kind from Luau, combined with a C++ bundled subscriber in tier order;
  - provider `vanilla()` and override reporting;
  - list edits and their report lines;
  - writable vs read-only fields;
  - `opga.api.has` for bound and unbound names.
- Game check (fresh card to the title):
  - `script-scenes` logs every `scene.change` and a `frame` count once a second;
  - `script-broken` errors on its third `scene.change` call: one traceback, then silence, the Mods page row and the
    report say "scripts stopped", and the game reaches the title;
  - `script-slow` busy-loops in one `frame` call and is stopped at the 100 ms limit, with the same outcome.

As built (`runtime/include/mods/script_bindings.h`, `src/mods/script_bindings.cpp`, `include/mods/script_api.h`,
`src/mods/script_api.cpp`, `src/mods/points/scene.{h,cpp}`, `src/mods/boot.cpp`; sites `0x80071DCC` and `0x8007F4BC` in
`projects/opga/sites.toml`; tests `runtime/tests/script_api_tests.cpp`, `mod_points_tests.cpp` and their shared
`tests/mod_points_harness.h`; fixtures `runtime/tests/mods/scripts-api`, `scripts-hook`; checks `tools/mods-check.mjs`):

- **The binding layer** (F6), `mods::scripts::bindings`, has no Luau in it, so a group stays testable without the VM.
  A group registers a `Binding` from its `Bind` function with one helper per kind:
  - `Register(Event(point, fields))`, `Filter(point, fields)`, `Phased(point, fields)`, `Veto(point, fields)`,
    `Provider(point, fields)`, `List(point, fields, adder, refusal)`.
  - The value, result and key types come from the point's C++ types (`TypeFor<T>`: bool, integral or enum, floating,
    string, `Record`).
  - Fields: `ReadOnly("name", &Ctx::member)`, `Writable("name", &Ctx::member)` (type- and range-checked writes), and
    `Computed<Ctx>("name", type, getter)` (read-only; `std::monostate` is nil).
  - `Record` is a read-only table of named integers (`{ type = 3, sub = 5, arg = 0 }`).
  - A list's `adder` turns a script value into an entry; without one, `refusal` says why adds are refused (F14).
  - `Register(binding, thread)` refuses a point of the job or interrupt thread (HookError). A second registration under
    the same name replaces the first (the groups bind again at every test boot).
  - `Find(name)` and `All()` are the lookups.
  - The C++ side of a subscription is `Subscriber` (Event, Filter, Before, After, Veto, Provide with a `vanilla`
    function, List with a `ListAccess`), which `script_api.cpp` implements.

  Steps 7-10 bind their points the same way: menu lists with `List(...)` and an adder only for `menu.pause` (F14),
  `battle.damage` with `Phased(...)` and a `Writable("amount", ...)`, `ai.level` and `stage.music` with `Filter(...)`.
  Actions use `api::QueueAction(vm, name, run)`, which runs at the next frame point; `run` returns false with a reason
  when the game's state refuses it.
- **The API** (`mods/script_api.h`; `api::Install` registers it with `Host::RegisterApi` and replaces the step-4 stub
  of `opga.mem`; `mods::Boot` calls it before the VMs load):
  - **`opga.log`.** `info` / `warn` / `error` / `debug` write `[mod:<id>] ...`, `[mod:<id>] warning: ...` and
    `[mod:<id>] error: ...`. `debug` lines are written only with `OPGA_SCRIPTS_DEBUG=1`.
    - At most 60 lines a second per mod. The rest of that second is dropped and counted in one line
      (`(N log lines dropped by the limit of 60 a second)`).
  - **`opga.api.has(name)`** is true for:
    - every bound point;
    - the services `log`, `api`, `hook`, `options`, `actions`, `actions.ping` (with or without `opga.`);
    - `mem` only with `memory_raw`.

    `save`, `input_host` and the other later APIs are false. `opga.api.version` is `"1.0"`, with `.major` 1 and
    `.minor` 0 (`bindings::kApiMinor`).
  - **`opga.hook.event / filter / veto / provide / list`** check the point is bound, the kind fits (`filter` also takes
    a phased point), the entry chunk is running and the hub is not frozen (F7). The subscriber is the mod's
    `Tier::User` owner.
    - A phased filter takes a function (its before half) or `{ before = f, after = g }`.
    - `filter` takes `{ priority = n }`; `provide(point, key, fn, { override = true })`.
    - Each subscription is a report row: `scene.change (event)`, `test.provider (provider, key 1, override)`.
    - A bad subscription is the script's error at load, so the VM stops (F5). Examples: an unbound point ("there is no
      hook point 'battle.damage' for scripts"), another kind ("'x' is a filter point; use opga.hook.filter"), a second
      provider without override (the hub's HookError), a key of the wrong type, a subscription made later.
  - **Calls.** The context is a userdata proxy.
    - A field reads its value.
    - A write to a writable field is type-checked and stored in the C++ context.
    - A write to a read-only field, an unknown field, or any use after the call is the script's error.
    - A filter or after half returning nil keeps the value; another type is an error.
    - A veto: `false` denies, `true` or nil allows.
    - A provider gets `vanilla` (callable during its call only).
      - With a result type, returning nil uses vanilla's result, or is an error if vanilla was not called.
      - On a stop, the result of a vanilla call that already ran stands; otherwise vanilla runs once.
    - A list gets `list:ids()`, `contains`, `remove`, `move(id, "start" | "end" | { before = id } | { after = id })` and
      `add(id, entry, anchor)`.
      - A refused add returns false with a `[scripts] <id>: <point>: adding '<id>' refused: <why>` line. It is not an
        error.
      - The hub reports a missing id or anchor, as for C++.
  - **`opga.options.get(key)`** is the binding F10 and step 6 asked for: bool to boolean, int to number, choice and
    string to string, an unknown key or a mod without options to nil. `LoadOptions` now runs before `LoadScripts` in
    `boot.cpp`, so a top-level read works. As a side effect, the options' report lines come before the scripts' lines
    in the report.
  - **`opga.mem.read8/16/32`, `write8/16/32`** check, in order:
    - `memory_raw` (F8);
    - the load phase;
    - a 32-bit integer address;
    - `Memory::Contains(address, size)`: MEM1, mod RAM, their physical and uncached aliases, and the locked cache.

    An unmapped range is an error (`0x82000000+4 is not mapped guest memory`). Reads are unsigned. Writes take
    -2^(n-1) to 2^n - 1 (`write8(a, -1)` writes 0xFF).
  - **`opga.actions.ping(tag)`** is the minimal action. It is queued and logs
    `[mod:<id>] action ping '<tag>' queued in frame M, ran in frame N` at the next frame point.
- **The frame point** (A.1). Deviation: the plan named `8025A544`. It is built on `Main::UpdateSoundListener`
  `8007F4BC`, per the RQ:
  - it has one caller (`8007F368` in `Main::RunGameLoop` `8007F1C0`);
  - it runs once per loop pass, also on passes that skip the draws;
  - it never runs in the disc-error loop `80081188`, whose own frames call `BeginFrame` `8025A544` at `80081200`.

  Further details:
  - The adapter counts the frame points (`scene::FrameCount()`, from 1), fires `frame` and then runs the game's code
    (`Sites::Base`).
  - When any VM runs, `api::Arm` subscribes the runtime owner `runtime:scripts`. That subscriber runs before every
    script, being the runtime tier. It calls `Host::BeginFrame` (the per-frame budget) and runs the actions queued
    since the last frame point, in order. A stopped mod's actions are dropped.
  - Without scripts, nothing subscribes and the site stays on the game's code.
- **Beyond the plan: a second new site for `scene.change`'s `to`.** In the menu branch, the router `8006D934` starts the
  next scene itself: its cases call `PrjRoot::StartNextScene` `80071DCC` before they return.
  - `StartNextScene` takes the message at the ring's read index and clears it (Ghidra `opga`, read-only:
    `PrjRoot::StartNextScene` and `PrjRoot::OnSceneEnd` `80072730`).
  - So the first build, which read the ring after the router, saw an empty slot: `(3, 0, 0)` instead of the title
    `(3, 5, 0)`.
  - The `80071DCC` adapter records the message taken while the router runs (rootWork +0 still 0). `to` is that
    message, or else the one at the read index, which `OnSceneEnd`'s own call will take.
  - `from` is the previous change's `to`, and nil for the first change of a run.
  - Bound fields:
    - `scene.change` (event): `from`, `to` (records), `branch`, `result`, `data`;
    - `scene.result` (phased filter, no result value): `from`, `branch`, `result` (writable), `data`;
    - `frame` (event): `number`.
- **The game fiber check** (design 9.7). Every call into a VM first asks the check that `mods::Boot` sets: the host
  thread that booted the mods, and on it the default guest thread (the scheduler's own context, or no guest thread
  registered yet).
  - A call off it is fatal, through the site backend's fatal report: a runtime bug, not the script's.
  - `opga_script_api_tests` covers this with a failing check and a throwing fatal handler.
  - The game check logs the first frame point "on the game fiber".
- **The host stack guard.** Luau allows 200 nested C calls per VM (`LUAI_MAXCCALLS`, hard limit 225). A handler can run
  guest code through `vanilla()` that reaches another VM, so `api::StackHeadroom` is checked before every call into a
  VM.
  - It measures the stack pointer against the stack's lowest address:
    - Windows: `VirtualQuery`'s `AllocationBase`, which also holds for fiber stacks;
    - Linux: `pthread_getattr_np`;
    - macOS: `pthread_get_stackaddr_np` / `pthread_get_stacksize_np`.

    Off Windows, a libco fiber's stack is not the thread's, so the bounds do not match and only Luau's own limit
    applies.
  - A call with less than `kStackReserve` = 256 KiB left stops the mod's scripts. The reason reads "... was called with
    N KiB of host stack left, under the 256 KiB a call into Luau keeps in reserve".
  - Measured by `opga_script_api_tests` (Release, clang, x86-64 Windows): 688 bytes per nested Luau C call (`pcall` ->
    `luaD_call` -> `luau_execute`). 225 of them take 151 KiB, under the 192 KiB the test allows (the reserve less
    64 KiB for the API's C++ frames). A nesting of 400 stops at Luau's "C stack overflow".
  - In the game, the default guest thread runs on the process's main thread. The first frame point and every first
    `frame` / `scene.change` call had 1019-1021 KiB of host stack left.
- **Generated code.** Deviation: the plan expected only the site tables to change. The translate stage was rerun for
  the two new wrap rows, and as with every wrap row of phase 0, the calls to them now dispatch:
  - the call at `8007F368` and 42 calls to `80071DCC` became `InvokeDirectCpu`;
  - both functions left the static dispatch table, and their registrations are marked dispatchable;
  - three `base_common` shards got new names, and `registration_02` / `_14` / `_15`, `indirect_dispatch`,
    `shards.cmake` and `sites/*` changed.

  Nothing under `generated/` is committed. check-sites: 288/288, 62 wrap rows, `"thunks":4096`.
- **Tests.**
  - `opga_script_api_tests` (new) runs on the test hub, which moved from `mod_points_tests.cpp` into
    `tests/mod_points_harness.h` so both executables use it. Its site table gained `8007F4BC` and `80071DCC`. It runs
    on the shipped memory map, with test points of the four kinds scene has not (filter, phased filter with a result,
    veto, provider, list). It covers:
    - every kind from Luau together with a C++ subscriber of the bundled tier, in tier, then priority, then load order;
    - provider `vanilla()`, the override and its report line, a second provider refused, a missing key;
    - list remove / move / refused add and the hub's line for a missing id;
    - writable and read-only fields, unknown fields, a kept context, wrong types;
    - the scene bindings through their adapters;
    - `opga.api`;
    - the pass-through of every kind after an error;
    - the per-frame budget reset by the frame point, and the per-call limit;
    - `opga.mem` in MEM1 and mod RAM through two windows, its bounds and the capability;
    - `opga.options.get` at load and after a live `Set`;
    - the action queue (order, refusal, a stopped mod's action dropped, one queued from a handler waits a frame);
    - the off-fiber fatal report;
    - the stack reserve and the per-level measurement.
  - `opga_mod_points_tests` gains `SceneRingAndFrame`: `to` from the ring and from an in-router start, `from`
    chained, and `frame` firing before the body, counted.
- **Fixtures.**
  - `scripts-api`:
    - `script-scenes` logs at load, at each `scene.change` and every 120 frames, and queues a ping;
    - `script-broken` raises in its third `frame` call. Deviation: the plan said its third `scene.change`, but the
      boot to the title with logos and movie skipped has only one;
    - `script-slow` busy-loops in frame 30 inside its own `pcall`;
    - `script-options` has `options.toml` with `fast`, `level` and `mode`.
  - `scripts-hook`: `script-hook-unknown` subscribes to `battle.damage`.
- **Checks** (`tools/mods-check.mjs`): headless `scripts-hook` (stopped) and `scripts-api` (all four running, their
  subscription rows, the top-level log and options lines), and the game case `scripts-api` (in `all` and `game`).
  - The game case: a fresh card, logos and movie skipped, headless. `OPGA_INPUT_SCRIPT` turns `fast` on through
    F10 > Mods at 3 s. The run ends at script-scenes' 1200th frame after the title. Results:
    - the ping queued at load ran in frame 1;
    - one `scene.change` from `?` to `(3, 5, 0)`, the title, branch 0x40;
    - script-scenes' frame count against GXCopyDisp 0.947 (logged every 120 frames, so the ends are only 2 s exact);
    - script-broken stopped at `scripts/main.luau:9: attempt to index nil with 'field'` with its traceback and no fourth
      call, and its report error and stopped row;
    - script-slow stopped at `frame ran longer than 100 ms (the per-call limit)`, and its "still running" line never
      came;
    - script-scenes and script-options went on logging;
    - script-options logged `options at load: fast=false level=3 mode=easy missing=nil`, then the page's
      `[mods.script-options] fast = true`, then `options changed at frame N: fast=true ...`.
- **Regressions** (P138):
  - build ok; ctest through `build/all.ps1` 310 passed (309 + `opga_script_api_tests`) plus the 14 aurora `NOT_BUILT`;
  - check-sites 288/288; m1-gate FINISHED;
  - mods-check all 44/44 (27 headless with `scripts-hook` and `scripts-api`, 16 game cases with `scripts-api`, the dev
    UserData untouched);
  - credits-check 25/25; cli-check 9/9; controls-check 3837/3885 (the 48 failures are all prompt lines);
  - m3-gate and m10-gate FINISHED.

### Step 6: options

- `mods/options.h` / `.cpp`: parse `options.toml` (F10), the live store, and `opga.options.get(key)`.
- `RuntimeConfigFile` writes int and quoted string values under `[mods.<id>]`.
- The Mods page (`runtime/src/mods_page.cpp`) draws each user mod's options under its row: checkbox, slider or
  `InputInt`, combo, `InputText`. They are disabled while the mod is off, and each control is a test item. The report
  lists the options and their values.
- Unit tests (`opga_mod_options_tests`): every type, refusals, stored-value fallback, the store across a write.
- Checks:
  - `tools/mods-check.mjs page` drives the four controls of a fixture with `OPGA_INPUT_SCRIPT` and checks
    `Config.toml`;
  - a game run of the same fixture logs `opga.options.get` at each `scene.change`, and shows the value changed
    through the page during the run;
  - `--mods-check` reports a bad option row as a warning.

As built (C++ part, 2026-12-31): the options service without its script binding. This step was built while step 4
was still open (Luau was vendored in parallel, `6b2396e`, and the script host is step 4's), so **`opga.options.get`
moves to step 5**: it is a thin binding over
`mods::options::Live().Get(<the calling mod's id>, key)` (bool to boolean, int to integer, choice and string to string,
an unknown key to nil), and the game run that logs it at each `scene.change` moves with it. Everything else is built:

- `runtime/include/mods/options.h`, `runtime/src/mods/options.cpp`:
  - `ParseOptions` / `CollectOptions` read `options.toml` `[[option]]` rows: `key` (`[A-Za-z0-9_-]`, at most 64),
    `type`, `label` (default: the key), `description` (`help` is accepted as another name; F10's `description` is the
    key, the Mods page shows it as the tooltip), `default`. Per type: int `min` and `max` (both required, 32-bit) and
    `step` (default 1); choice `choices` (a table `{ value, label }` or a plain string, at least one, values unique);
    string `max_length` in code points (default 256, at most 4096). Type defaults: false, min, the first choice, "".
  - A file that is not TOML, or `option` that is not a list, is a report error and gives no options; a bad row is
    dropped with a warning (the list is in the header); an unknown field, a field of another type and an unknown
    top-level key are warnings. The mod stays on in every case.
  - `Check(option, value)` is the one rule for defaults, stored values and sets: type, range (not the step grid),
    choice by value (not label), length.
  - `Store`: `Load(mods, configText, report)` takes each value from Config.toml `[mods.<id>]`; a stored value of the
    wrong type, out of range, not a choice or too long is a warning and the default is used (Config.toml is not
    rewritten). `Get(mod, key)`, `Set(mod, key, value, persist)`, `Mod(id)`, `All()`, one mutex. `Set` refuses what
    `Check` refuses; with `persist` it writes the TOML literal through the store's writer outside the lock.
    `Live()` is the runtime's store.
- `mods::Boot` loads the store with the `options.toml` of each user mod that is on (folders only), from
  `BootOptions::configFile` (main.cpp passes `RuntimeConfigFile::ResolveConfigPath()`). It sets the writer to
  `RuntimeConfigFile::WriteSetting("mods.<id>", key, literal)`, which already wrote int and quoted string literals under
  dotted sections, so `RuntimeConfigFile` needed no change. `BootResult::options` (`OptionRow`: mod, key, type, value
  literal, source `config` / `default`) feeds the report's new "Options" section, one table per mod. It shows the values
  of the start: live changes are in Config.toml and in the next start's report, and the report is not rewritten per
  change.
- The Mods page draws the options under the row of a mod that is on at the start (only those are in the store; a mod
  turned on in the page shows its options after a restart), disabled while its checkbox is off. The controls are a
  checkbox (bool), a slider with `AlwaysClamp` snapped to the step grid from `min` (int; min and max are required, so
  always a slider, not `InputInt`), a combo of the labels (choice) and `InputText` (string; a value that is too long is
  not taken and shows why). Each has the description as its tooltip. Bool and choice write at once; the slider and the
  text field update the live store on every change and write Config.toml when the edit ends
  (`IsItemDeactivatedAfterEdit`), so a drag does not queue one write per frame. Writes log
  `[mods] Mods page: [mods.<id>] <key> = <literal>`. Option changes do not set "Restart to apply changes"; the page's
  first line now says a user mod's options apply at once. Test items: `mods.user.<id>.option.<key>`, and the entries of
  an open combo `mods.user.<id>.option.<key>.<value>`.
- Fixtures `runtime/tests/mods/options/`: `opts-mod` (one option of each type) and `bad-opts` (every row but one
  dropped, nine warnings).
- `opga_mod_options_tests`: every type and the type defaults, 17 refusals and the file errors, the checks, the
  stored-value fallback (wrong type, out of range, a Config.toml that does not parse, `[mods] <id>` not a table), the
  store across writes to a temporary Config.toml through `RuntimeConfigFile::WriteSettingFile` (refused sets change
  nothing, a live set does not write, a new store reads what the first wrote, the comments and other keys stay), gets
  on another thread during sets, and the report section.
- `tools/mods-check.mjs`: a headless `options` case (both fixtures, stored values out of range and not a choice), and an
  `options` page case (in `page` and `all`). The scripted F10 > Mods run turns on `fast` and picks `hard`; then
  `[mods.opts-mod]` holds `level = 5, fast = true, mode = "hard"`, Config.toml kept every line and gained only those
  two, and the next `--mods-check` reports both with source `config`.

### Step 7: menu lists for scripts

- Bind `menu.top` and `menu.grand_battle` (phase 2 step 6) for scripts: entries by their stable ids, with remove
  and move; add is refused (F14).
- Bind the phase-0 `menu.top.mode` (read-only use).
- Unit tests: script list edits combined with `content/remove.toml` (the runtime-tier subscriber of phase 2) in tier
  order; the refused add.
- Game check (fresh card, the main-menu route of phase 2 step 6):
  - a script moves Options above Grand Battle and removes Card Collection;
  - a screenshot shows the order, the cursor skips nothing that is visible, and record +0x15D8 is unchanged;
  - with the mod off, the vanilla list shows.

As built (`runtime/src/mods/points/menu.{h,cpp}`, `runtime/include/mods/menu_entries.h`, `runtime/include/mods/boot.h`,
`runtime/src/mods/boot.cpp`, `runtime/src/mods/script_api.cpp`; tests `runtime/tests/script_api_tests.cpp` `MenuLists`;
fixtures `runtime/tests/mods/scripts-menu`; checks `tools/mods-check.mjs`):

- **Bindings** (`menu::BindScripts`, from `BindMenu`):
  - `menu.top` and `menu.grand_battle`: `List(point, {}, {}, refusal)`, no context fields. A script gets `list:ids()`
    (the ids as the subscribers before it left them), `contains`, `remove` and `move` (`"start"`, `"end"`,
    `{ before = id }`, `{ after = id }`) on the phase 2 ids (`top.grand_adventure` ... `grand_battle.special_game`).
  - `list:add` is refused (F14) with "adding entries comes with mod screens; scripts may remove and move the game's
    entries": it returns false and logs `[scripts] <mod>: menu.top: adding '<id>' refused: <text>`. The script is not
    stopped.
  - `menu.top.mode` ("read-only use"): the C++ point stays a filter (credits-skip turns the credits' mode 4 into 6), but
    the script binding is an **event** with the read-only field `mode`. Its subscriber is a filter of the user tier that
    calls the script and returns the mode unchanged, so a script sees the mode the menu opens in, after every bundled
    filter. `opga.hook.filter("menu.top.mode", ...)` is the script's error ("'menu.top.mode' is an event point; use
    opga.hook.event"; `script_api.cpp` said "a event" until now), as is a write to `ctx.mode` ("the field 'mode' is
    read-only").
  - No site row changed: the seven list rows of phase 2 and `801CF608` already carry the points. A script subscription
    links their adapters the way `runtime:hidden-content` does; with no subscriber the game's code runs as before.
- **The order of the edits** is the hub's chain order (design 9.3): `content/remove.toml`'s `runtime:hidden-content`
  (runtime tier) first, then the bundled mods' C++ subscribers, then the scripts in load order. A script sees the list
  with the remove.toml entries already gone; removing or moving one of them returns false and the hub notes
  "list menu.top: <mod> removes 'top.card_collection', which is not in the list". A script cannot bring back an entry
  remove.toml hid (it cannot add).
- **The rules after all subscribers** stay those of `menu_entries::Arrange` (phase 2): the ids left are shown in the
  list's order, the rest hidden at the end with state 0, every id once. When nothing is left to show, the game's list
  is kept: all of it, including what remove.toml hid (the rule restores the game's slots, not the runtime tier's
  result). New: `Arrangement::keptGame`, and that case is a **report warning**, `<point>: its subscribers (<owners in
  chain order>) left no entry to show; the list needs one, so the game's list is kept`, given once per list and run.
  - The adapters pass it to `menu::SetWarningSink`, which `mods::Boot` points at the new `mods::RecordRuntimeLine`
    (a `ReportLine` added once, printed as `[mods] warning: ...`, `Logs/mods-report.md` rewritten), since the hub's
    notes never reached the report file. Without a sink (tests) it goes to stderr.
- **Tests** (`opga_script_api_tests` `MenuLists`, which now also builds `hidden_content.cpp`):
  - the three bindings, their kinds and the refusal text;
  - a script moving `top.options` before `top.treasure` and removing `top.card_collection` through the
    `SetupMainMenuItems` adapter on MEM1: slots 0 1 4 2 3, states 1 1 1 1 0, only the last label flagged;
  - the refused add (false, the list unchanged) and the same mod's later `menu.grand_battle` call;
  - `menu.top.mode` after a bundled filter (4 to 6: the script reads 6), a filter subscription refused, a write
    stopping the script with the mode unchanged;
  - with `SubscribeHiddenEntries` (Card Collection, Training): the bundled C++ subscriber sees the list after the
    runtime tier, the script after both, its removal of the hidden id false with the hub's line, the same slots;
  - a script removing every Grand Battle entry: the game's six slots and states, one warning naming
    `runtime:hidden-content, order, adder, hider`, not repeated, the script still running.
- **Fixtures** (`runtime/tests/mods/scripts-menu`, on in this order): `script-menu-order` (the move and the removal, its
  load line), `script-menu-add` (the refused add, `menu.top.mode`, a `menu.grand_battle` call that logs "still
  running"), `script-menu-hide-all` (removes every Grand Battle entry).
- **Checks** (`tools/mods-check.mjs`): the headless `scripts-menu` case (exit 0, the three Scripts rows running with
  their subscriptions) and the game case `scripts-menu` (in `all` and `game`) on the route and probe of the phase 2
  `hidden` case. Results:
  - mods on: the main menu cursor went 0 grand_adventure, 1 grand_battle, 2 options, 3 treasure, 0, 1 and after B
    1 grand_battle again; never Card Collection or a state 0 slot. The screenshot 2.5 s after the menu took input shows
    Grand Adventure, Grand Battle, Options, Treasure in the slots' stair-step places and the bottom slot empty
    (`build/logs/mods-check/scripts_menu_on_2.5.png`). Against the run without mods, slots 2-3 differ by a mean 17.1
    per channel, the bottom slot by 31.8, the first two slots by 0.9;
  - every help word was the slot's id + 1, and every probe line's record held the fresh card's pairs (`+0x15D8` ids 0-4
    with Card Collection locked, `+0x1600` ids 0-5 with Special Game locked), as with the mods off;
  - script-menu-add's add was refused and logged, the list it saw was the order script's, and its later
    `menu.grand_battle` call logged "still running" with the six ids; `menu.top.mode` was 5 (the title: the
    fresh-card route creates the top menu once, and START moves the same task on to the main menu);
  - script-menu-hide-all removed six entries; the Grand Battle cursor went 0-5 over the game's six entries (no
    `[mods] menu.grand_battle:` line), and the warning named `script-menu-add, script-menu-hide-all` on stderr and in
    the report; the three Scripts rows ran with their subscriptions;
  - mods off: five and six entries, the same record, no script line, no warning.
  - Deviation: the plan's check moved Options above Grand Battle; the task moved it above Treasure, which keeps Grand
    Battle in slot 1, so the phase 2 route's A on slot 1 and the way back (+0x20) are the same as in the `hidden` case.
- **Regressions** (P140, after P138's verdict): build ok; ctest through `build/all.ps1` 310 passed plus the 14 aurora
  `NOT_BUILT`; check-sites 288/288; mods-check all 46/46 (the headless and game `scripts-menu` cases new, the dev
  UserData untouched); credits-check 25/25; cli-check 9/9; controls-check 3837/3885 (the 48 failures are all prompt
  lines); m3-gate and m10-gate FINISHED.

### Step 8: a battle route and the battle, AI and stage-music points

- **Route first.** Port the Versus route of `tools/cheats-check.mjs` (`ROUTE`) into `tools/mods-check.mjs` on a test
  root.
  - Phase 2 step 5 found that route ending in Grand Adventure on the check's fresh card. A likely cause
    ^[inferred] is the bundled `quick-start` (on by default in a fresh `Config.toml`, 17.4 item 9) shifting the
    timings against `m9-check.mjs`'s dev configuration. Try `--disable-mod quick-start` and re-time.
  - Signal: the `[AI] P2 cpu level` line (`80035F48`) and `OPGA_TRACE_BATTLE` clock lines.
  - If no route reaches a Versus fight, use the first Grand Adventure battle (the phase 2 step 4 route plus A presses)
    and say so in the as-built note.
- **Points** (A.8, A.12, A.13), with sites and bindings:
  - `battle.damage`: phased; writable `amount`; fields `player`, `max_hp`, `hp_taken`;
  - `battle.tick`, and `battle.clock` (phased, writable clock);
  - new: `battle.start` / `battle.round_start` / `battle.ko` / `battle.end` (stage HandleEvent 5 / 6, vault
    entities/battle-flow-and-hud);
  - `ai.level` (filter: `8001F6B4`, `80035F48`);
  - `stage.music` (filter: `8004E428`), which takes a track number; cues come in step 10.
- RQ:
  - the sites and arguments of `battle.start`, `round_start`, `ko` and `end`;
  - what `80035F48` and `8001F6B4` take and return (the level 0-3 and its source);
  - where `8004E428` hands the chosen track on (a call or a stored word), so the filter changes the track the game
    plays and not a copy.
- Unit tests: each binding's fields against a fake guest, phased writes, the AI level range.
- Game check (one battle run):
  - `battle-script` halves all damage to P1 (P1's HP-taken trace against a run without it);
  - it sets the CPU level to 3 (the `[AI] ... cpu level 3` line);
  - it returns `bgm_tours` (0x80BF) for the stage music (AX trace: slot 0 plays file 0x80BF);
  - it logs `battle.start` / `round_start` / `ko` or `end` once each;
  - with the mod off, the vanilla values show.

As built (`runtime/src/mods/points/battle.{h,cpp}`, new groups `points/ai.{h,cpp}` and `points/stage.{h,cpp}`,
`points/points.h`, `include/mods/script_bindings.h`, `src/mods/script_bindings.cpp`, `src/mods/script_api.cpp`,
`src/hle/opga/ai_log.cpp`, `src/mods/integrated.h`, `src/mods/boot.cpp`; eight wrap rows in `projects/opga/sites.toml`;
tests `runtime/tests/script_api_tests.cpp` `BattleBindings`, `tests/mod_points_harness.h`; fixture
`runtime/tests/mods/battle-script`; checks `tools/mods-check.mjs`):

- **The route** (decision 1): Versus works on a fresh test card once the bundled quick-start is off. The `battle` game case
  writes `[mods] disabled = ["quick-start"]` into the root's Config.toml and plays `tools/m9-check.mjs`' Versus route
  unchanged (times from the first PADRead): the card question LEFT A at 8-9 s, START / A / START through the logos, the
  opening movie and the title at 16, 20 and 30 s, A 34, START 44, DOWN A on Grand Battle 47-48, Versus > Single Player
  52-56, # of Wins 1 (60-66), Time Limit 60 (67.5-72), Proceed! (73.5-78), fighters and supports 82-102 (Luffy against
  the CPU's pick), random stage 106-114. The fight starts at 123 s (the first battle trace with a clock) in both runs,
  windowed. Player 1 then stands still; both runs ended by a KO of player 1 and the game's own end
  (`Battle::SetBattleOver` from `BattleJob::Update`, reason `finished`). One run takes about 215 s; the case (two runs)
  432 s.
- **Points and sites** (all after the game's code of their site; vault entities/battle-flow-and-hud "Once-per-event
  sites"):
  - `battle.start` (event) on `Battle::Create` `800522C0`: `type`, `stage`, `adventure`, `wins_needed`, and the records
    `p1` / `p2` `{character, support, costume, cpu}` from the parameter block (every field a word, `lwz` in the
    BattleParam getters).
  - `battle.round_start` (event) on `BattleMain::Create` `800A3D00`(mode): `round` (`GetRoundIndex`, parameter +0x17C),
    `p1_wins`, `p2_wins`; not fired when the game's task allocation returned 0.
  - `battle.ko` (event) on `BattleMain::CheckKnockout` `800A2958` when it returns non-zero: `round`, `winner` (work +8,
    a word).
  - `battle.end` (event) on `Battle::SetBattleOver` `800501D4`(void), only when the battle work's flags & 0x70000000 were
    clear before the call (the game's own guard), so once per battle: `reason` from the return address (`main_menu`,
    `fighter_select`, `forfeit` for the pause menu's calls at `800A40B0` / `800A40C8` / `800A40EC`, else `finished`),
    `round`, `p1_wins`, `p2_wins`. The end record (+0x1CC) is not read: it is written about 400 ms later.
  - `ai.level` (filter) on `BattleParam::GetPlayerCpuLevel` `8005A3F4` (RQ option a). Deviation: the plan named
    `8001F6B4` / `80035F48`, which return nothing. **The value is the CPU level 0-3**, the scale of the game's
    "[AI] P%d cpu level" line (the parameter word less 1: words 1-4). It runs only for a CPU (word 1-4), so a human (0)
    and "no block" (-1) are never filtered; a result is kept within 0-3, and a script's result out of 0-3 is its error.
    Every reader of the word sees the filtered level (`InitAiMan`, `SetupFighter`, the VS screen, `Battle::Setup`,
    `StepStartRoundCall`).
  - `stage.music` (filter) on two wrap rows: `Battle::StartStageBgm` `8004E428` sets a scope flag (restored, not
    cleared, after it) and `BattleSound::PlayStream` `800A7364` filters r4 (the track, a stream id) only while it is set.
    Battle work +0x490 keeps the game's track, so a later round's call matches the game's pick and the filtered track
    plays on. Scripts may return 0x8000-0x9FFF (oga_bgm.afs stream ids); the value is masked to 16 bits for C++.
  - Bound for scripts (beyond the four events): `battle.damage` (phased; `player`, `max_hp`, `hp_taken` read from the
    CHARAPARAM, `amount` writable within -32768..32767), `battle.clock` (phased; `clock`, the float at controller +0xC,
    writable in a before half and written back only when changed, so cheats-menu's own write stays as it was),
    `battle.tick` (event; `remaining`, `elapsed` from parameter +0x194 / +0x198). `battle.hit_result` stays unbound (its
    context is the game's hit objects); the step-5 fixtures that used `battle.damage` as the unbound example now use it.
  - `Damage` gained `vanilla` (the game's r4), for the probe.
- **The binding layer** gained ranges: `Writable(name, member, min, max)` (a write out of range is the script's error,
  "field 'amount': 40000 is out of range (-32768 to 32767)") and `Binding::check` with `IntegerRange(min, max[, what])`
  for a filter's, after half's or provider's result ("ai.level returned 4, which is out of range (0 to 3)",
  "stage.music returned 40961, which is not a stream id of oga_bgm.afs (0x8000-0x9FFF)"); `script_api.cpp`'s
  `ReadResult` applies it.
- **Beyond the plan: the AI log.** No "[AI]" line exists in this build: `SetPlayerCpuLevel` `8001FF84` and
  `SetCpuLevel` `8001F6B4` print through `DebugStub::CpuAILog` `8007763C`, whose retail body only saves r3-r10 (and
  f1-f8) and returns (Ghidra `opga`, read-only). `hle/opga/ai_log.cpp` binds the eighth wrap row on it as the hub's runtime
  tier (owner `runtime:ai-log`, like the integrated changes): with `OPGA_TRACE_AI=1` it formats the call with the
  OSReport formatter and prints the game's line ("[AI] P2 cpu level 3"); without the switch it only passes the call on.
- **The probe** `OPGA_TEST_BATTLE_PROBE=1` (`battle::SubscribeBattleProbe`, runtime owner `runtime:battle-probe`): each
  damage call (`damage P<n> amount <game's> applied <final> hp_taken <t>/<max>`, from its after half, which runs last),
  the four events, `ai.level` (the game's level per player, on change) and `stage.music` (the game's track).
- **Generated code.** The translate stage was rerun for the eight new wrap rows; the calls to them now dispatch, as in
  step 5. Nothing under `generated/` is committed. check-sites 296/296 (70 wrap rows).
- **Tests** (`opga_script_api_tests` `BattleBindings`; the harness's site table gained the seven point sites, 58 rows):
  - the damage fields and P1's -21 halved to -10 through `amount`, P2's damage and P1's healing kept;
  - the clock written to controller +0xC before the game's step; the tick's clock fields;
  - `ai.level`: P2's word 2 (level 1) to word 4, the human P1 not filtered, a bundled C++ filter (level + 7) kept at 3
    and seen by the script after it, the site on the game's code without subscribers;
  - `stage.music`: only the `PlayStream` call inside `StartStageBgm` filtered, the flag cleared after it, +0x490 kept;
  - the events after the game's code: `battle.start`'s fields and records, no `round_start` for a failed allocation,
    no `ko` while `CheckKnockout` returns 0, `battle.end` with reason `forfeit` from `800A40F0` and not again once the
    battle work says over;
  - the ranges (amount, level, track) as the script's errors with the game's values kept, a read-only `winner`;
  - the bindings and kinds of the nine bound battle / AI / stage points, `battle.hit_result` unbound.
- **Fixture** `battle-script`: halves P1's damage (`-((-amount) // 2)`), returns 3 from `ai.level`, 0x80BF from
  `stage.music`, and logs each battle event once (plus its first three halvings and each level change).
- **Checks** (`tools/mods-check.mjs`): the headless `battle-script` case (seven subscriptions, the load line) and the game
  case `battle` (in `all` and `game`; quick-start off, windowed, probe, `OPGA_TRACE_AI=1`, `OPGA_TRACE_BATTLE=1`; the run
  ends 3 s after the probe's `battle.end`). Results (P141):
  - mod on: `battle.start type 1 stage 11 p1 character 0 cpu 0 p2 character 9 cpu 1`; one `round_start` (round 0, mode
    0, wins 0-0); `ko round 0 winner 2`; `end reason finished round 0 wins 0-1`; 153 hits on P1, every one halved
    (-30 -> -15), P1 KO'd at 2600 of 2600; "[AI] P1 cpu level 0", "[AI] P2 cpu level 3"; slot 0 played 0x80BF (two
    voices) after the title's 0x80BD and the menus' 0x808E; battle-script's event lines once each, its row running;
  - mod off: the same route, stage 3; 41 hits on P1 unchanged (-160, -100, -30 ...), KO by P2 (`winner 2`); "[AI] P2 cpu
    level 0" (the CPU's word 1, the lowest level, on the fresh card); slot 0 played the stage's own track 0x8095; no
    script line, no 0x80BF.
  - The `all` run repeated it: on, stage 7, 146 hits on P1 all halved (-30 -> -15, -10 -> -5), the same events and
    "[AI] P2 cpu level 3", 0x80BF on slot 0; off, stage 11, 62 hits unchanged, P2 level 0, slot 0 played 0x8090 (row 11
    of the stage table, as the table case reads it).
  - Regressions: build ok; ctest through `build/all.ps1` 310 passed plus the 14 aurora `NOT_BUILT`; check-sites 296/296;
    m1-gate FINISHED; mods-check all 48/48 (29 headless with `battle-script`, 18 game and page cases with `battle`, the
    dev UserData untouched); credits-check 25/25; cli-check 9/9; controls-check 3837/3885 (the 48 failures are all prompt
    lines); m3-gate and m10-gate FINISHED.

### Step 9: the text service and a scripted pause item

- `mods/text_service.*` (F11): the cheats-menu builder generalized.
  - `lang/<language>.toml` is read (English only).
  - `opga.text.get(key)` returns the string; `opga.text.label(text_or_key)` returns a picture handle, served through
    `menu.texture`, with keys from a range the service owns. Textures and records go in the step-1 arena.
  - RQ: the record fields the pause draw path reads (record 0x18 bytes, `TexObj::AttachHeader` `802CC5F4`, vault
    references/menu-texture-groups), and that group-0xB keys past the group's count are safe through the provider
    (the cheats menu already uses 0xB:0x100-0x105).
- Port `cheats-menu` onto the service; its labels must come out byte-identical.
- Bind `menu.pause` (list, F14) with an add that takes `{ label = handle, on_select = fn }`; the selection comes
  through `menu.pause.input`.
- Unit tests (`opga_text_service_tests`): cheats labels equal before and after the port; a label with a missing
  letter is refused, naming the letter; `lang` lookup and fallback.
- Game check (step 8's battle route):
  - `pause-item` adds "MOD TEST", and the pause menu screenshot shows it under the vanilla items and Cheats;
  - A on it logs the callback once;
  - the cheats item still toggles Infinite HP (its log line);
  - with the mod off, the vanilla pause menu and Cheats show.

As built (`runtime/include/mods/text_service.h`, `src/mods/text_service.cpp`, `src/mods/text_points.cpp`,
`src/mods/points/menu.{h,cpp}`, `src/mods/points/battle.{h,cpp}`, `include/mods/script_bindings.h`,
`src/mods/script_bindings.cpp`, `include/mods/script_api.h`, `src/mods/script_api.cpp`, `src/mods/boot.cpp`,
`src/mods/bundled/cheats-menu.cpp`, `include/cheats_menu.h`; removed `src/hle/opga/cheats_labels.{h,cpp}`; tests
`runtime/tests/text_service_tests.cpp` with the reference copy `tests/cheats_labels_v1.{h,cpp}`, `script_api_tests.cpp`
`PauseItems`; fixture `runtime/tests/mods/pause-item`; checks `tools/mods-check.mjs`):

- **The service** (`mods::text`, F11).
  - The label builder is the cheats menu's, moved into `text::font` without a change (`Builder`, `SourceWords`,
    `Palette`; `GlyphWidth` added). `font::ReadWord` (the guest read of one word) and `GameRecord(group, index)` (the
    group table `0x803E3248` read directly, not through `TexMan::Get`) moved with it.
  - **Strings.** `lang/<code>.toml` of every folder mod that is on is read in `mods::Boot` before the scripts (so a
    top-level `opga.text.get` works): flat keys, or tables joined with `.`. A value that is not a string is a warning; a
    file that is not TOML is a report error with no strings; each file read is a note (`lang/en.toml: 1 strings`).
    `Get(mod, key)` looks in the current language (`Language()`, `"en"`), then English, else nil.
  - **Pictures.** `Label(owner, text)` checks the text against the font's letters (`font::Letters()`: the 28 source
    words' letters plus the drawn `w`, `K`, `B`, `:`, which is `':ABCDEFGHIJKMNOPRSUVYabcdefghiklmnoprstuwy`), at most
    48 bytes, not empty, and caches by (owner, text). A missing letter is refused naming each once (`the game's menu
    font has no 'T', 'x' (in "Debug Text")`; a byte outside ASCII as `0xC3`). The picture id is its key's index.
  - `Record(picture)` renders on first use: it reads the 28 words once group 0xB holds them (0 before, so callers try
    again), renders, and takes an arena block owned by the picture's owner (`text: "<text>"`): record +0, image entry
    +0x18, TPL image header +0x20, texels +0x60. The 16-word palette is one shared block of `runtime:text`. A game font
    that lacks a letter (a word that did not read) is logged once and the picture is not drawn. Each new block calls the
    boot's listener (`mods::RecordModRam`), so the report's "Mod RAM" section shows the text blocks.
  - **The record** (RQ, Ghidra `opga`, read-only, the research report): `PauseMenu::Draw` `801605B0` reads record +0
    (the image entry), +0x10 / +0x12 (`DrawSpriteImage` `80157360`) and the tag +0x14 (`DrawPrim::SetupState`
    `802DDE70`; 1 selects the swap-table TEV). The service writes +0 entry, +4 = +8 = 0, +0xC = 8, +0x10 width, +0x12
    33, +0x14 = 0, as the cheats menu did.
  - **Keys** (group 0xB; `TexMan::Get` `802CC200` has no bound check, the group is opened with 0xBD records at
    `8015E60C`): 0x100-0x10E the cheats menu, 0x10F the pause menu's scripted rows, 0x110-0x1FF the service's 240
    pictures. `text::Arm` (`text_points.cpp`, after the scripts load, before the freeze) gives each picture key a
    `menu.texture` provider of the owner `runtime:text` when a picture exists or a script runs; a key without a drawn
    picture falls back to the game's 0xB:0x22, so no caller gets a record past the group's end.
  - `OPGA_TEST_TEXT_DUMP=<file>` appends the 28 words when the font is read and each picture's texels and record as
    written to guest memory.
- **The cheats menu on the service.** It asks for its 11 labels at subscribe (`text::Label("cheats-menu", ...)`,
  pictures 0x110-0x11A) and gets their records at its first pause menu; its own providers 0xB:0x100-0x105 return the
  service's records (Off / On by the flag). Its block is now 0x100 bytes (flags, x offset, selector table); the labels
  are the service's blocks. The log line keeps its form (`cheats_menu: 11 labels made from 28 words of the game's menu
  font (text service pictures 0x110-0x11a, records ...); block 0x81801000`).
- **Byte-identical labels.** `opga_text_service_tests` keeps the builder of `fa636e8` as `tests/cheats_labels_v1.*`
  (only its namespace changed) and is built with the runtime library's float flags (`-O3 -ffast-math`, the baseline CPU
  profile). On a synthetic font it renders the 11 cheats texts and eight more with both builders: same width and texels.
  With a dump file it renders every label of a game run from the run's own words with the old builder and compares
  width, texels and record fields with what the game wrote. In every game run of the check all labels were the same
  bytes: 12 of 12 with the mod (the 11 cheats labels and "Mod item", 28 words read) and 11 of 11 without it.
- **`menu.pause` for scripts** (F14: the one list scripts may add to).
  - Bound as a list with the field `mode` (battle parameter block `*(0x803F85A0)` +4) and an adder. A script's
    `list:add(id, { label = picture or text, on_select = fn }, anchor)` passes a table: the script API turns a table
    entry into a `Record` (a function becomes a kept callback id, `bindings::RunCallback`; a picture or a text a picture
    id; integers and booleans themselves; the same function keeps its id). The adder takes `label` and `on_select` only.
  - The item is the game's type 9 in its slot: no case in the dispatch `8015FBA8` (types > 7 fall to the default), and
    the draw's table entry 9 is the halfword `0x803118CA`, which only `PauseMenu::Draw` reads (as part of the word at
    `0x803118C8`, Ghidra xref `80160618`; nothing refers to `0x803118CA`; it was 0x0023). The adapter sets it to 0x10F.
  - **Per-row labels.** The draw fetches the title 0xB:0x22, then the highlighted row's label, then the others in slot
    order without it (Ghidra `opga` decompile of `801605B0`). The provider of 0x22 (owner `runtime:pause-items`) resets
    a count and calls the game; the provider of 0x10F gives the n-th lookup since the title the n-th scripted row in
    that order (the highlighted one first when it is scripted).
  - **A on an item** (`menu.pause.input`, runtime owner): the game's own A conditions (+0xE8 == 0, +0xF0 != 0, +0xE4 ==
    0, trigger 0x8000 without START, `8016E890` != 0), then the confirm sound (`800A6040(1)`, `800A75A8(0, 1)`), the log
    line `[mods] menu.pause: '<id>' selected`, and `on_select` on the game fiber. `PauseTask::TakeInput()` (new) hides
    the paused player's pad words +8 / +0x10 from the game's update for that call and puts them back, so the game does
    not also buzz (sound 6) for an A on a type without a case.
  - **Rules.** Scripts may also remove and move the game's items (`item.<type>`, `cheats-menu.cheats`). Beyond the plan:
    the adapter now writes -1 into the slots after the list (a shorter list left stale types there), a list left empty
    keeps the game's list with a report warning (the cursor loop skips -1 slots and would not end), and scripted items
    past the 8th row or whose label cannot be drawn yet are left out with a hub note. The adapter logs `[mods]
    menu.pause: scripted item '<id>' in slot N of M` per pause menu.
- **`opga.text`** (script API): `opga.text.get(key)`, `opga.text.label(text_or_key)` (a picture userdata: `.key`,
  `.group`, `.index`, `.text`, `.width` once drawn; `tostring` `picture 0xB:0x110 "Mod item"`; `==` by id; works at top
  level), `opga.text.language` (`"en"`). `opga.api.has` is true for `text`, `text.get`, `text.label`.
- **Fixture** `pause-item`: `lang/en.toml` `mod_item = "Mod item"`; the label from the key; the item added at the end of
  the list; its `on_select` logs `Mod item selected (n): slow clock on|off` and turns a `battle.clock` before half on
  that gives back 5/9 of the 10/9 step, so the time limit runs at half speed. "MOD TEST" of the plan has a T, which the
  font lacks (the refusal is a unit test).
- **Tests.** `opga_text_service_tests` (new): the builder against the reference, the layout (x = 3, 2 px between
  letters, 8 px a space, the width a multiple of 8 with 3 px right margin, 5 rows of C4 tiles), the letters and every
  refusal, lang parsing, the fallback to English, the key ranges and the 241st picture refused, the records, entry,
  header, palette and texels in mod RAM from a font in guest memory, a game font without "Jump" (J not drawn, marked
  failed, the rest drawn). `opga_script_api_tests` `PauseItems`: the label of a lang key, the refusal of "MOD TEST", the
  table entry, the slots `0, 3, 9, 1, 9, -1, -1, -1` after a move and two adds (one with an anchor), table entry 9 =
  0x10F, the per-row label for the cursor on a scripted and on a game row, A on each scripted item (once, the game's
  update without A, the pad words back, the confirm sound), A on a game row and before the sprite pack loaded left to
  the game, the item table not growing on a second menu, an `on_select` that raises stopping the mod, and a list emptied
  keeping the game's list with a warning.
- **Checks** (`tools/mods-check.mjs`): the headless `pause-item` case (two subscriptions, its picture 0x11B after the
  cheats menu's eleven, the lang note) and the game case `pause-item` (in `all` and `game`; the battle route, then START
  at 128 s, UP, A on the item, UP, A on Cheats, A on Infinite HP, B, START at 140 s; captures 1.5, 3.5, 13 and 20 s
  after the cheats menu made its labels; about 300 s). Results (two runs alone and the `all` run):
  - mod on: `[mods] menu.pause: scripted item 'pause-item.mod_item' in slot 4 of 5`; the script's list line `pause menu
    (mode 1): item.3, item.1, item.0, cheats-menu.cheats, pause-item.mod_item; added true`; the selection once (`[mods]
    menu.pause: 'pause-item.mod_item' selected`, `Mod item selected (1): slow clock on`), then `cheats_menu: Infinite HP
    on` (and 3-10 P1 hits set to 0 after the pause menu closed), the slow clock's first tick only after it closed, and
    the time limit falling 33.3 a second over the last six battle traces (66.7 without; the last two runs check it); 13
    text blocks in the report's "Mod RAM" section (11 cheats labels, Mod item, the palette).
  - The captures (`build/logs/mods-check/pause_on_3.5.png`): Command Chart, Fighter Select, Main Menu, Cheats and "Mod
    item" in the game's font, the cursor on Mod item drawn in the highlight colour. From the capture with the cursor on
    the first row, the Mod item row changed by a mean 14.1-15.0 per channel, the first row by 12.7-13.9, a middle row by
    0.4-0.6.
  - mod off: no script line and no `[mods] menu.pause:` line; the pause menu shows the game's three items and Cheats
    (`pause_off_1.5.png`).
- **Beyond the plan: `battle.clock`'s after half** now reads the clock the game's step left (the adapter refreshes
  `clock` after the base). The fixture needs it: `UpdateTimer` `800A2C38` still runs every frame while the pause menu is
  open but does not count then (the parameter flags of 0x7E, vault entities/main-dol-layout "Battle timer"), so a before
  half that adds a half step must take it back after a frame the game did not count. `opga_script_api_tests`
  `BattleBindings` checks the after half sees the stepped clock.
- **No translate rerun**: no site row changed (check-sites 296/296).
- **Regressions** (P142): build ok; ctest through `build/all.ps1` 311 passed (310 + `opga_text_service_tests`) plus the
  14 aurora `NOT_BUILT`; check-sites 296/296; mods-check all 50/50 (30 headless with `pause-item`, 19 game and page
  cases with `pause-item`, the dev UserData untouched); credits-check 25/25; cli-check 9/9; controls-check 3837/3885
  (the 48 failures are all prompt lines); m3-gate and m10-gate FINISHED.

### Step 10: the sound service and the MusyX pop fix

- `mods/sound_service.*` (F12):
  - read WAV; resample to 48,000 Hz;
  - encode ADX encoding 3 with a vanilla-shaped header;
  - cache `Cache/mods/<set-hash>/sounds/<mod>/<name>.adx` with a stamp;
  - append through the phase-2 AFS composer (`afs_writer.cpp`, a cache range).
- Cues: `content/sounds/*.toml` (`<mod>:<name>` ids → AFS entry or game sound id). The report gets a "Sounds"
  section (cue, source, archive, index, stream id).
- `opga.sound.play(cue)`: an action queued to `frame`. It calls `Sound::Play` `80231A20` for clips and MusyX ids,
  and `LsStream::Play` `80232FC0` with 2 channels for music. Busy slots return false and are logged (`80232FC0`
  returns 0 when no slot is free).
- `stage.music` and `opga.sound` accept cue ids.
- RQ:
  - the arguments of `80231A20` / `80231928` / `80232FC0` and whether one may be called from the `frame` point;
  - the ADX header fields CRI checks: version, loop data, highpass cutoff (vault references/afs, filed there).
- **Pop fix** (`hle/opga/sound_pop.cpp`, runtime tier on a new `wrap` row `80231520`, `OPGA_HLE_SOUND_POP`):
  - the handler snapshots the deferred lists `0x80369818` / `0x803697D8` (count `0x803F84D4`) and runs the layer
    below it;
  - for each deferred word that was drained, it clears its FX base itself (u16 `0x80369900[word >> 23] = 0xFFFF`,
    as `ClearFxBase` `80232730`), since the drain cleared the caller's (vault references/musyx-banks, "Push, pop and
    the resource table").
  - The shared vault page `synthesis/shared-hle-runtime.md` has no MusyX pop row (read 2026-12-31). This is
    Ganbarion library code, not SDK HLE. Add an OPGA row to the fix matrix, with the Wii Ganbarion games as
    candidates only.
- Unit tests (`opga_sound_service_tests`):
  - WAV parse;
  - resampler;
  - ADX encode, then decode with the test's own decoder: SNR above a threshold set from a vanilla entry decoded and
    re-encoded;
  - the cue parse;
  - the pop fix on a fake stack (push A, push B, pop A deferred, pop B drains A: A's FX base is 0xFFFF with the fix,
    kept without).
- Game checks:
  - `sound-menu`: a script plays a mod cue (a 1 s mono WAV) at the main menu; log "[mods] eventeng.afs:#1409 ... from
    sound-menu" and the AX trace's voice start;
  - `sound-battle` (step 8 route): `stage.music` returns a mod music cue, and the appended `oga_bgm.afs` entry plays
    on slot 0;
  - pop fix: `OPGA_TRACE_SOUND_GROUPS=1` logs push, pop, defer and drain on the battle and Grand Adventure routes. If
    no vanilla route defers ^[inferred: stage and fighter releases follow the push order], the run shows the handler
    changed nothing, and the out-of-order release stays the 18.2 check for phase 6 (mod fighter banks).

As built (`runtime/include/mods/adx_encoder.h`, `src/mods/adx_encoder.cpp`, `include/mods/sound_service.h`,
`src/mods/sound_service.cpp`, `src/mods/sound_play.cpp`, `src/mods/script_sound.cpp`, `src/hle/opga/sound_pop.{h,cpp}`;
changed `include/mods/afs_writer.h` / `src/mods/afs_writer.cpp` (AfsExtraFile), `src/hle/storage/dvd.cpp`,
`src/hle/audio/ax_gc.cpp`, `src/mods/boot.cpp`, `include/mods/boot.h`, `include/mods/report.h`, `src/mods/report.cpp`,
`include/mods/script_api.h`, `src/mods/script_api.cpp`, `include/mods/script_bindings.h`, `src/mods/points/stage.{h,cpp}`,
`src/mods/integrated.h`; one wrap row in `projects/opga/sites.toml`; tests `runtime/tests/sound_service_tests.cpp`
(`opga_sound_service_tests`), `script_api_tests.cpp` `Sounds`; fixture `runtime/tests/mods/sound-script`; checks
`tools/mods-check.mjs`):

- **RQ answers** (Ghidra `opga`, read-only, 2027-01-01; filed for the vault by the orchestrator):
  - The decoder (`ADX_DecodeMono4` `802A8528`, `ADX_DecodeSte4AsSte` `802A7FD8`): scale = ((word ^ key) & 0x1FFF) + 1,
    the key 0 without encryption; high nibble first, both signed; sample = nibble * scale + ((c1 * h1 + c2 * h2) >> 12)
    (one shift of the 32-bit sum), clamped to s16, the clamped value is the history; 18-byte frames hard-coded
    (stereo: L then R); a frame whose word has bit 0x8000 ends the decode. The stream ends at the header's sample count
    (`adxsjd_decexec_start` `8029C164`, `ADXSJD_ExecHndl` `8029BC94`) or on a 0x8001 chunk; no end frame is needed.
  - `ADX_GetCoefficient` `802A1CB8`: single precision (2*pi as a float, cos in double), `fctiwz` truncation: 500 Hz at
    48,000 Hz gives 7400 / -3342 (44,100: 7334 / -3283; 32,000: 7034 / -3020; 24,000: 6687 / -2729).
  - The disc's ADX: version 4, flags 0, cutoff 500; a clip that does not loop has copyright offset 0x24, "(c)CRI" at
    +0x22, history words at +0x18 (entry 0: 0x0027 0x0027) and ends with the frame 0x8001 0x000E + 14 zero bytes; a
    looping track has the v4 loop block at +0x20 (bgm_title: +0x20 s16 0x000C, count 1, type 1, start sample 0x186940,
    byte 0x1B7800), its data offset chosen so the loop start's frame lies on a sector (bgm_title data at 0x198, bgm_tours
    at 0x7CC: loop start byte 0x223000), zero padding to a sector, no end frame.
  - `SoundBank::PopGroup` `80231520`: 0x803F84D0 is the index of the top word (-1 empty) and 0x803F84D4 the last index of
    the deferred lists (-1 empty; append pre-increments, 802315A0-802315BC); the drain (802315C0-80231718) runs after
    both paths, pops a deferred word equal to stack[top] (full 32-bit compare), shifts the later entries down, and
    restarts from the new last entry until a pass finds nothing; its ClearFxBase at 80231604 gets r28, the caller's
    word. `sndPopGroup` `8024601C` takes no argument (MusyX pops its own stack). `ClearFxBase` writes u16
    0x80369900 + 2 * ((word >> 23) & 0x1FF) = 0xFFFF.
  - Sound::Play / LsStream::Play arguments and the frame point: phase3-rq Q6, as the plan had them.
- **The encoder** (`mods/adx_encoder.h`): WAV (RIFF, 16-bit PCM, format 1 or extensible PCM, mono or stereo, any rate
  1,000-384,000 Hz; anything else is refused naming the reason), a windowed-sinc resampler to 48,000 Hz (Blackman, 32
  taps a side, cutoff 0.95 of the lower Nyquist), remix (mono to stereo copies, stereo to mono the mean), gain, and the
  ADX in the disc's shape (above). Each frame's scale is the best of nine candidates around the open-loop peak, the
  nibbles quantized in a closed loop against the decoder's own arithmetic. Loops: start rounded down to a frame, data
  offset from 0x40 padded so the loop start byte is on a sector, as on the disc.
- **Cues** (`content/sounds/*.toml`, `[[cue]]` rows: `id`, `kind` music / effect / voice, one of `file` (a WAV next to
  the .toml), `stream` (0x8000-0xBFFF or "vanilla:<bgm name>") and `game_sound` (below 0x4000); `volume` 0-4 and `loop`,
  `loop_start`, `loop_end` (seconds) for file cues; bad rows are report errors and dropped). Music is encoded stereo and
  appended to `oga_bgm.afs`, effects and voices mono to `eventeng.afs` (F12). Cache
  `Cache/mods/<set-hash>/sounds/<mod>/<id>.adx` with `<id>.stamp` (encoder version, WAV size and time, the cue's fields,
  ADX size and FNV-1a 64): a matching stamp skips the encode. Boot loads the cues before the scripts (so
  `opga.sound.cue` works at top level) and encodes them once the set folder exists.
- **The archives**: `AfsSource::extra` (`AfsExtraFile`) gives the composer files that are always appended (never a
  replacement, whatever the name), after the mod's own `files/<archive>/` files; the DVD layer composes `oga_bgm.afs` /
  `eventeng.afs` when a cue needs it even without a `files/` folder, and `Registry::Resolve` takes each cue's index and
  stream id from the composer's rows. The entry name is `<id>.adx` (a hash when it would not fit 31 printable
  characters). The report gains a "Sounds" section (cue, kind, source with length and cache state, archive, index, id).
  The mixer's audio categories (`ax_gc.cpp` `ClassifyStreamFile`) ask `sound::StreamKind` first, so a mod's music goes to
  the Music slider and its effects to Effects instead of the Voices default of the appended indexes.
- **Scripts**: `opga.sound.play(cue)` (not at top level) queues an action to the frame point and returns a handle whose
  `state` is "queued" until then, then "playing" (with `slot`, the LsStream slot 0-5 from the manager's +0xC0 table),
  "busy" (no free slot, logged "[mods] sound <cue> ...: busy: ...") or "failed" (no stream). Deviation: the handle does
  not tell busy at the call itself, because the play runs at the next frame point (the plan's queued action); there is
  no stop in phase 3. `opga.sound.cue(cue)` returns the cue's id, kind, source, stream / game_sound, archive and index,
  or nil. "<id>" names the mod's own cue, "<mod>:<id>" another mod's, "vanilla:<name>" a disc stream of the bgm id
  namespace. Music plays with `LsStream::Play(id, 2, -1)`; effects, voices and game sounds with `Sound::Play(handle, id)`.
  `Binding::fromString` lets a script return a name where an integer is expected: `stage.music` takes a cue id (a music
  cue with an `oga_bgm.afs` stream; an effect is the script's error "stage.music returned \"x\": cue 'x' is not music").
- **The pop fix** (`hle/opga/sound_pop.{h,cpp}`, runtime tier on the new wrap row `80231520`, owner `runtime:sound-pop`,
  `OPGA_HLE_SOUND_POP=0` off, `OPGA_TRACE_SOUND_GROUPS=1` logs every call): snapshot the deferred words and the caller's
  FX base, run the game's function, clear the FX base of every drained word (one of the snapshot no longer listed)
  unless another pushed or deferred word has the same group, and give the caller's base back when the caller was
  deferred (the append-path drain clears it while its group stays pushed). **A vanilla route defers**: on the battle
  route (`sound-battle`) PopGroup ran 5 times when the battle ended, 3 of them deferred: 0x05000373, 0x080004D8
  (group 0x10, oga2_lufe) and 0x0C8006FC waited while 0x07000488 (arb_a, the stage) was popped on top, then the pop of
  0x170007D4 drained all three in one call, and the fix cleared their FX bases (the game's drain would have cleared
  0x170007D4's three times and left the three set). The same five calls in both runs (`sound-battle` alone and in `all`).
  So the out-of-order release happens in vanilla, not only with mod banks.
- **Generated code.** The translate stage was rerun for the new wrap row. check-sites 297/297 (71 wrap rows).
- **Tests**: `opga_sound_service_tests` (WAV parse and refusals, resampler level and alias rejection, remix, gain, the
  coefficients at four rates, the disc's `oga_bgm.afs` entry 0 and the first 0x40000 bytes of entry 189 decoded by the
  test's own decoder and encoded again (43.1 dB and 38.6 dB), the threshold 37.1 dB (entry 0 less 6 dB) for a mono tone
  (45.5 dB) and a looping stereo tone (53.4 dB), header fields, the end frame, the loop block and its sector, a
  full-scale square, silence; cue rows and refusals, the registry, the encode cache and its reuse, the composer's extra
  files and stream ids, Play on a fake player, the rows; the pop fix on a fake guest of PushGroup / PopGroup with the
  drain bug: push A, push B, pop A, pop B leaves A's base without the fix and 0xFFFF with it, a double drain, pops in
  order, the append-path restore, a shared group id). `opga_script_api_tests` `Sounds`: `opga.sound.cue`, the load-time
  refusal, four plays queued at frame 1 and their guest calls and handles at frame 2, `stage.music` returning "theme"
  (0x836E) and an effect cue stopping its script. Built with the runtime's float flags.
- **Fixture** `sound-script`: cues `chime` (effect, 0.9), `theme` (looping music) and `tours` (`vanilla:bgm_tours`); the
  WAV files are written by `tools/mods-check.mjs` (1 s mono 22,050 Hz, 4 s stereo 44,100 Hz). The script plays `chime`
  180 frames after the title scene (3, 5, 0) and returns "theme" from `stage.music`.
- **Checks**: headless `sound-script` (three subscriptions, the load line, the Sounds rows, both ADX in the set cache,
  reused on a second start); game `sound-menu` (with the mod: eventeng.afs 1410 and oga_bgm.afs 879 entries, the chime
  queued at frame 858 and "playing, slot 2", the read of `eventeng.afs:#1409 chime.adx (stream 0xA581)`, an AX voice of
  slot 2 playing 0xA581 in the effects category, the Sounds rows 1409 / 0xA581 and 878 / 0x836E; without it: nothing
  composed, no script line, the title's 0x80BD on slot 0) and `sound-battle` (the battle route, random stage: "stage.music:
  type 1 stage 0 track 0x80A1 -> theme (0x836E)", in `all` stage 11 track 0x8090; AX slot 0 playing 0x836E, the read of
  `oga_bgm.afs:#878 theme.adx (stream 0x836E)`). The mod-off battle is the `battle` case's. Not observed: whether CRI
  loops an encoded cue (the DVD log shows a single 0xA000 read of the theme entry; the 4 s theme is 0x35000 bytes).
- Regressions: build ok; ctest through `build/all.ps1` 312 passed plus the 14 aurora `NOT_BUILT`; check-sites 297/297;
  m1-gate FINISHED; mods-check all 53/53 (31 headless with `sound-script`, 21 game and page cases with `sound-menu` and
  `sound-battle`, the dev UserData untouched); credits-check 25/25; cli-check 9/9; controls-check 3837/3885 (the 48
  failures are all prompt lines); m3-gate and m10-gate FINISHED.

### Step 11: docs

- `docs/mod-system-design.md`:
  - 17.7 "Phase 3 as built": F1-F14 and what changed while building;
  - pointers from 9.1, 9.5, 10.1-10.4, 11.1-11.4, A.17-A.19 and 18.1;
  - A.19 gains the script-bound points.
- README, STATUS and CONTRIBUTING: scripting, `options.toml`, `lang/`, `content/sounds/`, the new checks and
  switches.
- A short modder guide (`docs/modding-scripts.md`): the API surface as built, with the fixtures as examples.
- Shared vault `@recomp`:
  - a phase 3 entry on `projects/opga.md`;
  - the mod RAM mapping, the thunk pool via the dispatch registry, the Luau embedding (sandbox, budget, error
    isolation) and the pop-fix row, on their pages;
  - then `obsidian-wiki memory sync --vault @recomp`.
- OPGA vault: each step files its game facts (RQ answers, ADX header rules, routes) when it finds them, and step 11
  checks that `index.md`, `log.md` and `hot.md` were synced.

As built (docs only, no code change):

- `docs/mod-system-design.md`: 17.7 "Phase 3 as built" (F1-F15 and what the steps added, in 26 items) and "As built in
  phase 3" notes in 5.4, 6.2, 9.1, 9.5, 9.6.1, 10, 11.1-11.4, 17.4-17.6 (items that said "phase 3"), 18.1, 18.2 (the
  pop-fix check), 19 (heap budget), A.1, A.3, A.8, A.12, A.13, A.17, A.18 and A.19 (the 16 script-bound points); the
  status line says phases 0-3 are built.
- README, STATUS (history entry, "Next" = phase 4) and CONTRIBUTING describe scripts, `options.toml`, `lang/`,
  `content/sounds/`, the new checks and switches.
- The modder guide `docs/modding-scripts.md` of the plan is not written: the API as built is 17.7 items 10-20, and the
  fixtures with their expectations are in `runtime/tests/mods/README.md`.
- Shared vault `@recomp`: `projects/opga.md` has a phase 3 summary after the per-step entries; the mod RAM, thunk pool
  and Luau facts were filed on `frameworks/wiicompiled.md` and the pop-fix row in `synthesis/shared-hle-runtime.md` by
  steps 1, 2, 4 and 10.
- OPGA vault: every step that found game facts synced `index.md`, `log.md` and `hot.md` (the last at 2027-01-01
  01:38, step 10).

## Decisions taken (2026-12-31)

The draft asked six questions. They were settled with the draft's recommendations; any of them can be reopened later:

1. **Battle route.** Try a Versus route on a fresh test card first (with quick-start off). If none works, the first
   Grand Adventure battle serves the battle checks.
2. **Font.** No bundled rasterizer or font in phase 3: labels use the game's glyphs. A font comes with dialogue (phase 7).
3. **Audio input.** WAV only in phase 3; FLAC / OGG later.
4. **MusyX mod banks.** The bank writer, DSP-ADPCM, `sound.resident_bank` and `treasure.voice_group` move to phase 6.
5. **Errors.** Script errors show on the Mods page, in the log and in the report; no on-screen toast in phase 3.
6. **Luau JIT.** Interpreter only; revisit when per-frame hook costs are measured (design 19).

Also deferred with the draft's reasons: design 10.2's developer reload (F9), an `options.changed` event (F10), and the
secret-attack leftover report (no scripted route reaches a secret attack).
