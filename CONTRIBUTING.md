# Contributing to One Piece: Grand Recompilation

Thanks for wanting to help. A few ground rules.

## The short version

- Code is judged on quality, not on where it came from.
- You must understand and be able to explain every line you submit.
- PR descriptions and replies are written by you, not generated.
- Accuracy is the bar for anything that touches game behaviour.

## Code quality

What counts is whether a change meets or improves the project's patterns, and the only way to measure that is by
reading it. Low-quality code is not merged, whatever its origin.

Project rules that every change follows:

- Never edit `generated/`. Change the function map, the rebind overrides, the runtime or the translator instead.
- Every game address in runtime code comes from `projects/opga/MAP.txt` or `projects/opga/rebind_overrides.tsv`,
  never typed in by hand without a note saying where it was read.
- Read the game's code (Ghidra) before guessing at runtime behaviour, and compare against Dolphin when the two disagree.
- Run `node tools/check-sites.mjs` after touching an HLE provider or a hook site: every `OPGA_PLATFORM` line and Hook
  Hub binding needs its row in `projects/opga/sites.toml`, and every row its code (`docs/mod-system-phase0.md`
  section C).
- Run `node tools/mods-check.mjs` (the headless cases) and the game cases of what you touched after touching the mod
  loader, the report, `[mods]` / `[paths] mods_root` handling, the mod `files/` or texture layers or the F10 Mods page
  (`runtime/src/mods/`, `runtime/src/mods_page.cpp`, `hle/storage/dvd.cpp`; `docs/mod-system-design.md` 17.5), and
  after touching the archive, pack, bank, table or menu
  code of the mod system (`composed_file`, `fsm_writer`, `archive_compose`, `afs_writer`, `pack_edit`, `cache_file`,
  `bank_compose`, `tables` and `runtime/src/mods/schemas/`, `content_remove`, `hidden_content`,
  `runtime/src/mods/points/menu.cpp`; design 17.6), and after touching the scripts and services of phase 3 (design
  17.7): mod RAM and the thunk pool (`mod_ram`, `thunks`), the Luau host and API (`script_host`, `script_api`,
  `script_bindings`, `script_sound`, the point groups' script bindings in `runtime/src/mods/points/`), `options`,
  `text_service` / `text_points`, `adx_encoder`, `sound_service` / `sound_play` and `hle/opga/sound_pop.cpp`. It runs
  `--mods-check` and the game on temporary user data folders (`OPGA_TEST_USER_DATA_DIR`); never point a check at your
  own `UserData`. `OPGA_MODS_CHECK_ONLY=<case>` runs one game case while you work (the script cases are `scripts-title`,
  `scripts-api`, `scripts-menu`, `battle`, `pause-item`, `sound-menu` and `sound-battle`); `all` runs with the full
  tier (below). A new or moved hook site also needs `node tools/check-sites.mjs`.
- The same holds for the ids and saves of phase 4 (design 17.8): `projects/opga/tables.toml`, the translator's
  `Translator.Core/Tables/`, the registries (`registry`, `runtime/src/mods/registries/`), the relocated tables
  (`tables_relocation`, `tables_layout`), the extended record, the mod save store and the sanitiser
  (`extended_record`, `save_store`, `sanitiser`, the card bridge's file observer). A change to `tables.toml` or the
  translator also needs `node tools/check-tables.mjs` and `dotnet test`; a change to what reaches the memory card needs
  the `card-dropin` and `fresh-save` cases (the golden fresh save must not move) and `node tools/gci-check.mjs` on the
  GCI it writes. A game check enters the scene it tests directly (`OPGA_TEST_ENTER`, `OPGA_TEST_FORCE`,
  `docs/test-entry.md`) instead of walking the menus, and the unit tests write to a temp folder of their own per run
  (`runtime/tests/test_temp_dir.h`).
- The stages of phase 5 (design 17.9): the stage content and composition (`stage_content`, step 3d of
  `archive_compose`), the stage hook slots (`stage_slots`), gimmicks (`stage_gimmicks`), the stage select pages
  (`stage_pages`, `stage_pages_overlay`, the `select.stages` adapter in `points/menu.cpp`), the pools and Training
  (`stage_pool`, `points/stage.cpp`) and the probes (`stage_probe`). Their game cases are the `stage-*` cases of
  `tools/mods-check.mjs` (`OPGA_MODS_CHECK_ONLY=stage-reskin` and so on); each enters the battle or the stage select
  directly (`versus:stage=<id>` or `<mod>:<name>`, `stage_select`, `training`) with a probe (`OPGA_TEST_STAGE_PROBE`,
  `OPGA_TEST_FIGHTER_PROBE`, `OPGA_TEST_GIMMICK_PROBE`; `docs/test-entry.md`). A change to `tools/hsdc.mjs`,
  `tools/objreg.mjs` or `tools/fsm.mjs` runs the headless `hsdc` and `objreg` cases (every vanilla file rebuilt byte
  for byte, and their `--selftest`). A new stage quirk row also needs check-tables and the translate stage; a change
  to which tables the game reads runs `mods-check guard` (with `guard-stage`).
- The characters of phase 6 (design 17.10): the character content and its files (`chara_content`, step 3e of
  `archive_compose`, the fighter files of `hle/storage/dvd.cpp`), the code swaps and the stage flag (`chara_stage`,
  `chara_esoteric`, `chara_stage_flag`), costumes (`costumes`, `costume_battle`, `costume_picker`, `points/costume`,
  `script_costume`), the character select (`select.characters` in `points/menu.cpp`, `chara_pages`,
  `chara_pages_overlay`), the shared `TexMan::Get` runtime tier (`texman_runtime`: a change runs the cases of all four
  modules, `stage-pages` included), the Command Chart (`command_chart`), voices (`chara_voices`, `points/fighter`), AI
  (`points/ai`), special slots and switches (`chara_special`, `chara_switches`) and the probe (`chara_probe`). Their
  game cases are the `chara-*`, `costume-*`, `voice-*`, `ai-*`, `chart-*`, `special-identity` and
  `esoteric-identity` cases of `tools/mods-check.mjs`; each enters the battle or the character select directly
  (`versus:p1=<mod>:<name>`, `p1costume=<costume id>`, `fighter_select` with `+s` presses, `esoteric:p1@frames=N`) with
  `OPGA_TEST_CHARA_PROBE` (`docs/test-entry.md`). A change to `tools/chara-status.mjs` runs the headless
  `chara-status-tool` case. A new character quirk row or table also needs check-tables and the translate stage, and
  runs `mods-check guard` (with `guard-chara`).
- The statuses, items and supports of phase 9 (design 17.11): the registries and content (`status_content`,
  `item_content`, `support_content`, `runtime/src/mods/registries/{status,item_effect,item,hazard}.toml`), the side
  blocks (`status_side*`, `item_effects*`), status behaviour and look (`status_behaviour*`, `status_look*`), the HUD
  layer (`status_hud*`, `points/hud`), item types, remap, behaviour and spawning (`item_types*`, `object_remap`,
  `item_behaviour*`, `item_appear*`), the support pages (`support_pages*`), their points (`points/status`,
  `points/item_effect`, `points/item`, `points/item_spawn`, `script_status`, `script_item`) and the forces and probes
  (`test_forces`, `status_probe`, `item_probe`). Their game cases are the `force-*`, `status-*`, `effect-*`, `item-*`,
  `support-*` and `chart-support-icon` cases; each enters `versus` or `training` directly with the forces of
  `docs/test-entry.md` (`status:`, `hit:`, `item_effect:`, `item:`, `pickup:`, `release:`, `support:`, `seed:`, `hp:`)
  and `OPGA_TEST_STATUS_PROBE` / `OPGA_TEST_ITEM_PROBE`, and an identity case compares a run with the fixture loaded and
  one without. A change to `tools/spd.mjs` runs the headless `spd-tool` case. A new remap or `support_actor` row, or a
  change to which table rows the game reads, needs check-tables (the remap census), the translate stage,
  `dotnet test` for translator changes and `mods-check guard` (with `guard-items`).
- Checks come in tiers. Each change runs the fast tier: build, ctest, `dotnet test` when the translator changed,
  check-tables, check-sites, `node tools/m1-gate.mjs`, the headless `mods-check` cases and the game cases on what it
  touches. A finished phase of the mod system runs the phase tier once: the fast tier, every game case the phase
  added, the existing cases of the areas it touched and `mods-check guard` (after `tools/build.ps1 -TableGuard` with
  explicit stages, `-Stage translate`, then `configure` and `compile`: without `-Stage` it also runs map and rebind and
  rewrites committed files). A release, and the end of the mod system work, runs the full tier once: also
  `mods-check all`, `credits-check`, `cli-check`, `controls-check` and the m3 / m10 gates.
- A change to what scripts can see or do (a new binding, API call, capability, or a new rule of the sandbox or the
  budget) comes with a fixture in `runtime/tests/mods/` and its row in `runtime/tests/mods/README.md` (what the check
  expects), a case in `tools/mods-check.mjs`, and a test in `runtime/tests/script_api_tests.cpp` or
  `script_host_tests.cpp`. Fixtures contain no game files; a sound fixture's WAV files are written by the check, not
  committed.

## If you use AI tools

That's fine, with two rules:

1. **You must be able to explain your changes.** If a reviewer asks why a line exists and you can't answer, the PR is
   closed. "The AI wrote it" is not an explanation.
2. **Write your own PR description**: what you changed and why, in your words.

## Pull requests

- Keep PRs focused, ideally one change per PR.
- Explain **what** and **why**, and reference the issue if there is one.
- For anything that affects game behaviour, identical behaviour to the original game is the goal. Show that your change
  does not diverge from it (Dolphin comparison, logs, screenshots, whatever fits).

## Bug reports

Use the issue forms and attach the run log. See the FAQ in the [README](README.md).

## Legal

- Never include game code, assets, translated output (`generated/`), disc files or save data in a PR, an issue or
  anywhere else in this project. No exceptions.
- By contributing you agree that your contributions are licensed under [GPL v3.0](LICENSE), like the rest of the project.
