# Mod system phase 1: the frame

Status: complete (2026-12-31, branch `feature/mod-system`): plan `a2adcb8`, step 1 `16aa230`, step 2 `6df5b1a`,
step 3 `5b43dd9`, step 4 `7fd55f9`, docs (step 5) in the commit that adds this line. Where the build differs from
the design, `docs/mod-system-design.md` 17.5 lists it.

Phase 1 of `docs/mod-system-design.md` 18.1 adds the following, on branch `feature/mod-system` with one commit per
verified step, on top of phase 0 (`docs/mod-system-phase0.md`):

- mod discovery, the manifest and the load order;
- the Mods page in the F10 overlay;
- the load report;
- the set-hash cache key;
- aurora texture layers per mod;
- whole-file `files/`.

Nothing in phase 1 runs mod code. Scripts, thunks and mod RAM are phase 3, so a user mod gets a Hook Hub owner but no
subscription yet.

## Decisions (where this plan differs from the design)

- **D1. The load order lives in `Config.toml`, not in `mods/load_order.toml`.** Design 5.1 and 5.4 put
  `load_order.toml` in `mods/`, but the installed `game/` folder may not be writable (Program Files). The user data
  folder always is, and it already holds `[mods] disabled`. So:
  - `[mods] enabled = ["id", ...]` lists the user mods that are on, in the user's order. A mod found in `mods/` but not
    listed is off and shown as new (design 5.4 step 2).
  - `[mods] disabled` stays the list of bundled mods that are off (phase 0, 17.4 item 9). A user mod id in it is
    ignored with a report line.
  - `[paths] mods_root` moves the mods folder. A relative value is relative to `Config.toml`, like `dvd_root`. The
    default is `<executable dir>/mods`.
- **D2. Folders only.** A `mods/*.opgamod` zip is listed in the report as "archive mods are not supported yet" and is
  not loaded. The runtime has no zip reader; one comes with the modkit's `pack` (design 14).
- **D3. The folder name is the id.** `mods/<id>/mod.toml` must say `id = "<id>"`. A mismatch is a load error, so the
  report and the Mods page always name a mod by its folder.
- **D4. The set hash uses a fast fingerprint.** It is a 64-bit FNV-1a over the ordered list of
  (id, version, the bytes of `mod.toml`, and every other file's relative path, size and last-write time). Design 5.4
  says "file hashes". Size plus time is the usual stand-in, and hashing large packs on every start would cost more
  than the cache saves. Phase 2, which first writes composed files into the cache, may switch to content hashes
  for the files it composes.
- **D5. Texture priority.** A mod's `textures/` is registered with
  `aurora::texture::load_replacement_directory(root, {.priority = -1000 + position})`, where `position` is 0 for the
  first enabled mod. Later mods therefore win over earlier ones. The user's own `texture_replacements` folder is at
  priority 0 and the button prompts are at -1 (`button_prompts.cpp` `kBundledPriority`), so both stay above every
  mod. Mod textures load whether or not `[video] texture_replacements` is on: that switch is for the user's own folder.
- **D6. `files/` covers plain disc files only in phase 1.** A first path component that names a disc archive
  (`oga2.apf/`, `<name>.afs/` as a directory) is phase 2 (composed archives). It is skipped and listed in the report
  as "archive entry edits come in phase 2". A whole replacement of the archive file itself (`files/oga2.apf` as a
  file) works like any other plain file.
- **D7. Bundled mods on the Mods page.** The page lists the bundled mods with an on/off switch, which writes
  `[mods] disabled`, and their existing `[mods.<id>]` options. `BundledMod` gains an optional option list (key,
  label, type bool, default) for this. User mods' `options.toml` is phase 3 (design 11.4, with `opga.options`).

## Steps

Each step ends with a build (`build/all.ps1 build`), ctest through `build/all.ps1` only, the step's own check, and
one commit. Each step is a ledger point verified by opga-verifier.

### Step 1: loader core (pure C++, no game)

New files:
- `runtime/include/mods/manifest.h` and `runtime/src/mods/manifest.cpp`: parse `mod.toml` (design 5.3). The sections
  are `[mod]` (id, name, version, authors, api, game, description), `[dependencies]`, `[order] after / before`,
  `[conflicts]`, `[scripts] entry` and `[capabilities]`. The parse uses toml11 (already a runtime dependency) and
  gives typed errors with the file and the key. Unknown sections and keys are warnings.
- `runtime/include/mods/version.h` and `runtime/src/mods/version.cpp`: semver parse and compare, plus a requirement
  that is a comma-separated AND of `>= > <= < = ^ ~ *` terms (design 5.3 `">=0.3"`).
- `runtime/include/mods/loader.h` and `runtime/src/mods/loader.cpp`: `mods::Discover(root)` lists the folders and
  archives. `mods::Resolve(found, enabled, bundledIds)` produces the plan, which holds:
  - the ordered enabled mods;
  - for each mod, a state: on, off, new, or error with a reason;
  - the reasons as report lines.

  The rules follow design 5.4:
  - an api major other than `1`, or `game` other than `GOQEAF`, is an error;
  - an id that repeats or is not `[a-z0-9-]` is an error;
  - an id that equals a bundled mod's id or a reserved word (`runtime`, `platform`, `bundled`, `vanilla`, `opga`) is
    an error;
  - a missing or unsatisfied dependency, or a dependency that is off, disables the mod (transitively);
  - a declared `[conflicts]` pair that are both enabled keeps both off;
  - the sort is a stable topological sort: dependencies first, then `after` / `before`, then the user order. A cycle
    disables every mod on it.

  `mods::SetHash(plan)` implements D4.
- `runtime/tests/mod_loader_tests.cpp`: one test per rule above, using temp folders made by the test.

Check: ctest `mod_loader_tests`.

As built (`runtime/src/mods/version.cpp`, `manifest.cpp`, `loader.cpp`; design 17.5 items 3-12):
- States: error (the manifest or a per-mod rule), new (good, not in `[mods] enabled`), off (enabled, turned off by a
  rule, with the reason) and on.
- The id, folder, reserved, bundled, duplicate, `api` and `game` rules run in `Resolve`, not in the parse, so a
  manifest that parses stays in the plan for the Mods page. `api` is a string or an integer; only its major counts.
- Conflicts are judged on the enabled set before the dependency rule prunes it. A dependency on a bundled id turns the
  dependent off.
- Dependency and `after` / `before` edges both form cycles (Tarjan); a self-dependency is a cycle, a self
  `after` / `before` a warning. The sort is Kahn's, taking the earliest mod in the user order among those ready.
- Versions accept `+build` (ignored in comparisons) and reject leading zeros; `=1.2` means `=1.2.0`; the upper bound
  of `^` / `~` is numeric only.
- `SetHash` hashes strings with a length prefix and numbers as 8 bytes little-endian, files sorted by path, only mods
  that are on.

### Step 2: boot, report, cache, `--mods-check`

- `RuntimeConfigFile`: `EnabledMods()` (`[mods] enabled`) and `ModsRoot()` (`[paths] mods_root`, D1). Add both to the
  commented default `Config.toml` (`EnsureConfigFile`) and to the launcher's defaults if it writes `[mods]`
  (`RuntimeConfiguration.EnsureFeatureDefaults`). Never write `enabled` unasked.
- `mods::Boot` runs discovery and resolve before the bundled mods subscribe. It registers a `Tier::User` owner for
  every enabled user mod, in order, before `HookHub::Freeze`.
- `mods::BootReport()` keeps the plan for the Mods page and for steps 3 and 4.
- The runtime writes `Logs/mods-report.md`, which holds:
  - the mods root and the set hash;
  - the bundled mods on and off;
  - the user mods with their state, version and reason;
  - the load order;
  - the file overrides, which step 3 adds;
  - the errors and warnings.
- Cache: `Cache/mods/<set-hash>/set.toml` records the ordered ids and versions. On boot, sets other than the current
  one and the two most recently used are deleted. With no user mod enabled there is no set and no folder.
- `--mods-check` on the command line: boot the mod system and write the report without starting aurora, the game or
  a window. It prints the report path and exits with 0 when every enabled mod loaded and 1 otherwise.
  `tools/cli-check.mjs` gains cases for it.
- Fixtures in `runtime/tests/mods/`, one folder per case: a good minimal mod, a bad manifest, a wrong api, a missing
  dependency, a cycle pair, a conflict pair, an id mismatch, an `.opgamod` file.
- `tools/mods-check.mjs` copies the fixtures into a temporary mods root and runs `--mods-check` with a temporary
  `Config.toml`. It uses the portable layout under a temp folder and never `build/native/UserData`. It then checks
  the report and the exit codes.

Check: `node tools/mods-check.mjs`, `node tools/cli-check.mjs`, ctest.

As built (`runtime/src/mods/report.cpp`, `boot.cpp`, `main.cpp`, `runtime_config.h`; design 17.5 items 1, 4, 13-16):
- `--mods-check` implies `--headless` and returns after `mods::Boot`, before `SystemBridge::Initialize`; its exit 1
  leaves the runtime exit code unset (no popup, no fatal log).
- A user id in `[mods] disabled` (or `--disable-mod`) is a report warning and ignored.
- Cache pruning only touches folders named by 16 hex digits and keeps the current set plus the two newest by
  `set.toml` time. `SetHash` marks a size or time it cannot read.
- A folder beats an `.opgamod` of the same name (the archive is ignored with a warning).
- The report has no time stamp and ends with a Notes section.
- The launcher did not change: it writes no `[mods] enabled` and no `mods_root`.
- `OPGA_TEST_USER_DATA_DIR` (test runs only) replaces `ApplicationDataDirectory`, so the checks never touch
  `build/native/UserData`. `tools/mods-check.mjs` had 14 cases, `tools/cli-check.mjs` gained five.

### Step 3: whole-file `files/` and texture layers

- DVD layer (`runtime/src/hle/storage/dvd.cpp` `DVDInit`): after the vanilla `files/` and `sys/` scans, it runs
  `ScanDirectory(<mod>/files, "/")` for every enabled mod in load order, so later mods win. It skips archive
  directories (D6), takes the layers from `mods::BootReport()`, and logs once per mod file on its first open
  (`[mods] /path from <id>`).
- The loader adds the overrides to the report: a mod file over a vanilla file, a mod file over an earlier mod's file,
  and a new file. It compares paths case-folded, the way the DVD lookup does.
- Textures: after `aurora_initialize`, each enabled mod's `textures/` is loaded with D5's priority. The registered
  groups are kept and released at shutdown. The report lists the texture count per mod.
- Fixtures:
  - a mod that replaces a plain disc file the boot always reads, such as `opening.bnr`, or a file whose read the log
    shows;
  - a texture mod that paints a known title-screen texture one solid colour, from vault references/title-logo-textures
    and references/button-prompt-textures.
- `tools/mods-check.mjs` gains game runs: `tools/run.ps1` with `-ConfigExtra` that sets `[paths] mods_root` and
  `[mods] enabled`, plus a screenshot. It checks that the file override is served (log line) and that the colour is on
  screen, then runs again with the mods off and checks that both are gone. Card state: these runs use the
  `QuickStart`-free boot to the title screen and must not need or touch the memory card.

Check: `node tools/mods-check.mjs all`, `node tools/credits-check.mjs` (a regression check that runs the game), ctest.

As built (`runtime/src/mods/file_layers.cpp`, `runtime/src/mods/texture_layers.cpp`, `hle/storage/dvd.cpp`):
- A mod cannot add to or replace `/sys/`: a top-level `files/sys` (folder or file, any case) is skipped with a report
  error. `files/` maps to `/`, so `files/sys/main.dol` would otherwise replace a system file the runtime places at
  boot.bin's system-area offsets (the recompiled code never comes from it).
- Besides D6's archive folders (a note), a folder where the disc or an earlier mod has a file, and a file where the
  disc or an earlier mod has a folder, are skipped with a warning: the FST cannot hold both, and `BuildImage` would
  stop the game.
- The log line comes at the first read that starts in the file (`ReadDisc`), since `DVDOpen` and
  `DVDConvertPathToEntrynum` run translated; a read's tail rounded past the end into the next file does not count.
- The report lists every mod file with what it replaced at the time: a path two mods serve has two rows (the later
  one over the earlier mod), in load order. `--mods-check` starts no DVD layer, so its report has no file overrides.
- Texture layers are only loaded for a mod that has a `textures/` folder (aurora's `load_replacement_directory` would
  create a missing one). aurora's source-key lookup did not need a change: it consults every registration while
  `s_sourceEntryCount` is not 0, whatever `allowTextureReplacements` says.
- The game runs start the executable directly with `OPGA_TEST_USER_DATA_DIR` (not `tools/run.ps1`, which writes
  `build/native/UserData`), answer the boot's card question with `OPGA_PAD_SCRIPT` and capture the window with
  `tools/capture-window.ps1`.

### Step 4: the Mods page (F10)

- A new top-bar menu "Mods" in `runtime/src/settings_overlay.cpp` (its own file
  `runtime/src/mods_page.cpp` if the overlay grows past reason). It shows:
  - "Restart to apply changes", shown once anything changed;
  - **Bundled**: one row per bundled mod, with a checkbox that writes `[mods] disabled` and its options (D7). The
    model-outline switch stays on the Graphics page too, and both write the same key;
  - **Installed**: one row per discovered user mod, with name, version, authors and state. An enabled checkbox writes
    `[mods] enabled`, Up and Down buttons reorder it, and an error row shows its reason;
  - the mods root with an "Open folder" button (`SDL_OpenURL` with a `file://` URL), the set hash, and a link to the
    report file.
- Writes go through `RuntimeConfigFile::WriteSetting`. A change applies on the next start.
- Test items (`MarkTestItem`, `OPGA_INPUT_SCRIPT`) for the menu and the first rows, so a scripted run can open the
  page. The check, a mode of `tools/mods-check.mjs`, opens F10 > Mods, toggles a fixture mod, exits, and confirms
  that `Config.toml` changed as expected.

Check: `node tools/mods-check.mjs page`, `node tools/controls-check.mjs` (the overlay regression check), ctest.

As built (`runtime/src/mods_page.cpp`, `mods/bundled.h`, `settings_overlay.cpp`; design 17.5 items 19-21):
- `BundledModOption` has an optional `current` / `apply` pair; only model-outline's switch uses it, so it is live and
  stays in step with F10 > Graphics. The other options apply at the next start.
- The page reads `Config.toml` once, at its first draw (`FindModOption`), then keeps its own copies of the lists
  (repeats in `[mods] enabled` collapsed). Every write is logged as `[mods] Mods page: ...`.
- Installed rows: the enabled mods in their order, then the others by folder name; an enabled id without a folder is
  a "missing" row; a mod in error has its checkbox disabled.
- Restart cues per row, "Restart to apply changes" on the page, and the menu label `Mods*`
  (`"Mods*###ModsMenu"`, so ImGui keeps the popup id).
- "Open folder" creates the folder first. `SDL_OpenURL` with a percent-encoded `file://` URL is not verified for a
  path with a space or non-ASCII characters.
- `tools/mods-check.mjs all` passed 18/18 with the page case; controls-check 3837/3885 (the 48 stale prompt lines of
  the baseline).

### Step 5: docs

- `docs/mod-system-design.md`: a new section 17.5, "Phase 1 as built", lists D1-D7 and anything that changed while
  building. Sections 5.1 and 5.4 point to it.
- `README.md`, `STATUS.md` and `CONTRIBUTING.md` get the new check and the `[mods] enabled` / `mods_root` keys.
- Shared vault `E:\reverse_engineering\recompilations`: `projects/opga.md` gets a Phase 1 entry, plus any aurora
  texture-priority fact in its aurora page. Sync with `--vault @recomp`.

The user-facing authoring guide for AI agents and modders is [`mods/README.md`](../mods/README.md) (written after
phase 9, ledger P133).
