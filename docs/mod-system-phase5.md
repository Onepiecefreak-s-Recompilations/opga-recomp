# Mod system phase 5: stages

Status: complete (2027-01-01); as built in design `docs/mod-system-design.md` 17.9. Started after phase 4 completed
(design 17.8). Commits: plan `4da1284`; the phase-tier rule `2a12d07` and the 17.8 count fix `3b82a0b`; the test fixes
`7c18f44` / `01a02ae`; step 1 `e49c437` (merged in `c863eb8` with the test fixes), step 2 `59b2d15`, step 3 `3d7723f`
(merge `ae7d271`), step 4 `d34df71` (merge `c89ba5b`), step 5 `bb693d3`, step 6 `0a037ad` (merge `a5e53ff`), step 7
`b88c97d` (merge `7519a37`), step 8 `2da9a34`, step 9 `c1f578d`, step 10 `43e2631` (merge `4704211`), step 11 the
docs commit "Docs: mod system phase 5 as built; design 17.9" and the phase tier (ledger P170). The decisions below
were taken (the user asked that the phases run back to back); see "Decisions taken". Each step has its "As built"
note.

Phase 5 of `docs/mod-system-design.md` 18.1 adds the following on branch `feature/mod-system`, one commit per verified
step, on top of phase 4:

- **reskinned stages** (12.3 level 1): a stage entry of the `stage` registry with its own id (0x40-0x7F), its own
  files, preview, name, icon and music, running its base's 18 hook functions and its base's single-stage tests;
- **scripted stage slots** (12.3 level 2, A.13 `stage.<slot>`): any of the 18 slots of a stage's hook record replaced
  by a thunk that calls a `stage.<slot>` provider, with `vanilla()` the base's function;
- **gimmicks** (12.3 level 3, A.13 `stage.gimmick`): object types whose init / exit / update / draw are mod code,
  registered through `StageObjType::SetCallbacks` `801252F4`, placed by the stage's setup data;
- **stage select pages** (12.1 item 5, A.4 `select.stages`): the vanilla page as it is, L / R to runtime pages of
  visible extended stages, and the RANDOM / VARIOUS pools (`stage.random_pool`, `stage.round_drawn`);
- the collision and setup-file tools the design names for new stages (12.3 "Collision and setup data"): `hsdc` and the
  `.obj_reg` / `.obj_typ` writer as durable tools, with the two runtime checks 18.2 left for implementation (R4b, R4d).

Phase 4 built what this phase stands on (design 17.8; `docs/mod-system-phase4.md`):

- the `stage` registry (42 vanilla entries, extended ids 0x40-0x7F, `USA/ModSaves/ids.toml`), content files
  `content/stages/<name>/stage.toml` (`base`, `save_fallback`, `visible`, `[flags]`), entries hidden until this phase;
- the relocated stage tables, filled from the base for an extended id (item 11): `stage.files` `0x8030E948`,
  `stage.code` `0x802EF790`, `stage.music` `0x802EE1B0`, `stage.start_position`, `stage.camera_params`,
  `stage.shadow_a` / `_b`, `stage.demo_position`, `stage.camera_offset`, `stage.sound_score` / `_acx`,
  `stage.enemy_spawn_points` `0x80339940`, and `stage.hooks` `0x8032A0F0` (`fill = "searched"`: a record per entry
  behind the 34 vanilla records, word 0 = the id, the base's 18 slots);
- the widened hook-record searches (`li r0,0x22` at `80064190` / `8006454C`, now the record count) and the clamp
  `800626DC` kept vanilla (it covers the 34 stages with spawn points);
- the quirk flags `as:<id>` of every stage `eq` / `tree` / `arith` row of `tables.toml`, copied from the base;
- the extended record for stages (`GetStageState` / `SetStageState` routed for ids from 0x40), table patches on
  registry ids (`stage.music` by `"<mod>:<name>"`), the sanitiser;
- the direct test entry (`docs/test-entry.md`): `OPGA_TEST_ENTER=versus:stage=<id>` writes the id with stage mode 0,
  and `OPGA_TEST_FORCE=ko:p2@...` ends the round.

Memory rule (user decision; phase 3 F15). This is a PC recompilation with no memory limit. Nothing in this phase
measures, budgets or fits memory: stage packs, thunks, runtime pictures and pages take what they need.

## Facts this plan rests on (Ghidra project `opga`, read-only, 2027-01-01)

Read for this plan; new ones are listed for the vault at the end of the step that files them (step 1).

- `PrjRoot::PickStage` `80071848`: mode 0 (fixed) returns entry +0x7CC unchanged (`lwz r3,0x7CC(r4)` at `80071860`,
  `cmpwi r0,0` / `beq 0x80071C54` at `80071870`; modes below 0 or from 4 also return it); no range check, no mask. Modes
  1-3 (`8007188C`, `800719C8`, `80071B10`) draw only ids 0-0x13 (loops `cmpwi 0x14` at `800718BC`, `800719F4`,
  `80071B3C`). So `versus:stage=0x40` reaches the battle with the extended id as it is.
- `stage.files` rows are five inline, NUL-padded 0x20-byte strings (row 10 at `0x8030EF88`: slot 0
  `stage/arb_a_0.pac`, slot 3 `stage/arb_a_9.pac`, slots 1, 2, 4 empty). `StageFileLoader::SelectFirstFile` `800C0F60`
  sets n = 0 (`Stage::Init` `80064394`, `PrepareStageFiles` `8005E684`), `SelectVariantFile` `800C0F08` n = 3
  (`ReloadStageFiles` `8005E61C`); `Request` `800C0E3C` calls `GetPacPath(id, n)` at `800C0E68` and hands the string to
  `LibFile::ReadFileAsyncToHandle` `8029AD24` (strcpy into a 0x40-byte field) at `800C0E7C`; `IsSequenceEnd`
  `800C0D6C` stops at the first empty slot; a chain past slot 0 runs only for battle type 8 (StageMan flag 0x10000).
  The `_9.pac` of every stage holds only its sound bank (vault references/stage-collision, references/musyx-banks).
  Stage packs live inside `oga2.apf` (the disc has no `stage/` folder).
- `PrjRoot::GetStageCode` `80073710` (id x 9 + `0x802EF790`) has two callers, both in the stage select's preview task:
  `KSStageSelectGraph::StateDelayedLoad` `801C90C0` and `StateLoadNextFrame` `801C9180`, which format
  `"BUFF/stage/%s.pac"` (`0x803183B0`) and load it with an ext-type callback 0x21. No battle code reads the code.
- The hook record is searched in `stage.hooks` only by `Stage::ChangeStage` `80064154` and `Stage::Init` `80064394`
  (four base-forming instructions, the only references to `0x8032A0F0`), copied to StageMan `*(0x803F85B0)` +0x1C,
  and every slot is called from that copy: slot 0 Load (StageMan, unpack work) and slot 2 (StageMan, 1) in state 9 of
  `Stage::Update` `80062ABC`, slot 1 Init in state 0xA, slot 4 Update in state 0xB, slot 5 Draw from `DrawStageHook`
  `80060A44` (`lwz r12,0x34(r3)` / `mtctr` / `bctrl` at `80060AC0`), slots 6-10 and 17 into HitStage in state 9. So a
  thunk in the relocated record reaches every call.
- **Stage-id tests the R5b / R5k audit missed** (they read StageMan +4 through the function's own `this`, not the
  global pointer; none is a row of `tables.toml`):
  - `Stage::Update` `80062ABC` state 3: `lwz r0,4(r31)` `80062BD4`, `cmpwi r0,5` `80062BD8`, `bne` `80062BDC`:
    `HitStage::SetSetupTable` `80131BE0`(1) for id 5, else (0) (`eq`, `as:0x5`);
  - the same state: a compare tree `80062BF4`-`80062C28` (`cmpwi` 0xE, 0xB, 8, 0x12, 0x10): ids 8-0xA, 0xC, 0xD,
    0x10, 0x11 call `HitStage::SetFaceHitCallback` `80131BD0`(1), every other id (0x40+ included) (0) (`tree`);
  - state 9: `cmpwi r0,0x27` `80062F8C` / `beq` skips the item model blocks 0x101F / 0x1020 for `db5`; state 0xB:
    `cmpwi r0,0x27` `800633C0` adds a second `Battle::CallSoundReset` `800502F4` with `0x80325A64` for `db5`;
  - `StageBrt::Load` `8006636C`: `lwz r0,4(r30)` `80066470`, `cmpwi r0,3` `80066474`: `Stage::AddStripEffect`
    `8005A9AC` only for `brt_b` (id 3).
  A reskin based on Drum, Alabasta B, Eden Rock, Maxim or `arp_b` would lose its face-hit callback or setup table, and
  one based on `brt_b` its strip effect, unless these become quirk rows (step 1).
- `StageObjType::SetCallbacks` `801252F4`(type, init, exit, update, draw): type 0xFFFF returns, a null callback is not
  written; rows of 0xD0 bytes, type id at +8, callbacks at +0x50 / +0x54 / +0x58 / +0x5C; the type is searched by id
  in three lists (`0x803F8728` / count `0x803F872C`, then `0x803F8720`, then `0x803F8718` if set). `0x80307DE8` holds
  the 0x75 built-in rows that `StageObjType::LoadStageTable` `80126070` appends behind the pack's `.obj_typ` rows into a
  heap block at `0x803F8728`. 99 calls in about 13 registration functions, each run from its stage's slot 0 Load (for
  example `StageBrt::Load` `8006636C` calls `StageObjBrt::RegisterObjectTypes` `800E3610` last), after the pack is
  unpacked and before the `StageObj::Create` loop of state 9.
- `KSBattleMenu` opens the stage select in `OnCharSelectDecided` `801AE330`(menu task): menu +0x7F4 0 or 2 (Versus,
  Tournament) -> `KSStageSelect::Create` `801CA8C8`, `KSMenuObj::SetChildTask(menu + 0x820, task, 2)` `801C4E74`,
  `stw` to menu +0x834, `KSStageSelect::SetSettingsBlock(task, menu work)` `801CA8A4` (stage-select work +0x2308 /
  +0x230C). A `801CA8C8` call alone leaves +0x2308 null. `KSStageSelect::HandleInput` `801C9904` writes the choice
  (+0xE4 = cell value, +0xE8 = 0; cell 0x14 -> +0xE8 = 2, 0x15 -> 3; cell -1 refused), then `StateExitDecide`
  `801C9C78` -> `OnStageSelectDecided` `801AE298` -> `UpdateLeave` `801AEDD4` -> `ApplyExitSettings` `801ADA80`.
- Training: `ApplyExitSettings` writes `li r5,0xC` `801ADE9C` / `stw r5,0xE4(r30)` `801ADEB8`, +0xE8 = 0
  (`801ADEBC`) and reports result 10 (`ReportBattleResult(3, 10, block, 0, 0)` at `801ADED8`). `ReportBattleResult`
  `80072138` case 10 copies 0x104 bytes to root +0x8BC and falls into case 0xB, which copies 0x220 bytes of the same
  block to root +0x9C0.

## Decisions (where this plan narrows or fixes the design)

- **H1. A reskin is its base's stage under a new id.** Phase 4 already fills every stage table row and the hook
  record of an extended id from its base. Phase 5 adds the stage's own files, names and music over those rows and
  makes the base's behaviour complete for the new id (H5, H6). A `base` is one of the 34 stages with a hook record
  (ids 0-0x21); `db0`-`db7` (0x22-0x29) are refused as a base (no record, no files). A stage without a `base` is
  refused until a stage can bring all 18 slots of its own (it would need a Load that allocates a stage work, which no
  mod can write today); the report names the missing key.
- **H2. Canonical file names.** The runtime writes the extended stage's rows itself, with names derived from the id:
  `stage.files` slot 0 `stage/x<id>_0.pac` and slot 3 `stage/x<id>_9.pac` (hex id, `x40`; at most 17 bytes of the 31
  a slot holds), `stage.code` `x<id>` (the preview `BUFF/stage/x<id>.pac`; at most 8 bytes). No vanilla code starts
  with `x`. The composed `oga2.apf` (phase 2, 6.2) adds those names and serves the mod's files under them. A key the
  stage does not set keeps the base's name, so a stage that ships only a preview still loads its base's packs. Why:
  the slots are fixed 0x20-byte strings, the code 9 bytes, and a mod's own path could collide with another mod's or a
  vanilla name. The mod's `files` paths are free.
- **H3. Three ways to give a stage file.** `files.main` / `files.sound` / `files.preview` in `stage.toml` each take a
  path in the mod (a whole pack), or a table `{ from = "vanilla:<code>" | "<path>", edits = "<file>.pack.toml" }`: a
  copy of a vanilla or mod pack with phase 2 pack entry edits (7.1) applied, composed under the canonical name. The
  derived pack is the common reskin (a new texture bank or model over the base's collision and setup). Design 12.3's
  `extra` is named `sound` (it is the `_9.pac` sound bank).
- **H4. `music`, `name`, `icon`, `help`.** `music` is a stream id, a cue id (phase 3 sound service) or `vanilla:<bgm>`
  written into the `stage.music` copy row (the phase 4 step 7 table patch path, so no new hook). `name` and `help`
  are text-service ids (`@lang:`), `icon` a PNG; both are drawn only by the runtime pages (step 8), which also read the
  preview. `visible = true` is honoured for stages from step 8 on (the pages exist); until then it stays a note.
- **H5. The missed stage-id tests become quirk rows.** Step 1 adds `[[quirk]]` rows for `80062BD8` (`eq`, `as:0x5`),
  the tree `80062BF4`-`80062C28` (flag `face_hit`, the ids 8-0xA, 0xC, 0xD, 0x10, 0x11) and `80066474` (`eq`,
  `as:0x3`), proven by check-tables and copied from the base by the phase 4 flag fill. The two `0x27` tests stay code
  and are listed as `kept` (`db5` can be no base, H1). Step 1 first finishes the census that found them (RQ1), so the
  rows cover every `this`-relative read of StageMan +4 in the stage code.
- **H6. Base-keyed providers for the stage switches.** `stage.light_color` (`8004BEA8`, jump table on ids 0-0x20) and
  `stage.damage_ignore` (`800F8280`) are providers keyed by stage whose vanilla answer for an extended stage is the
  base's case: the wrap runs the base body with the battle parameter's stage word (+0x10) set to the base id for the
  length of the call and restores it (both read the id once through `BattleParam::GetStageId` `8005A67C`; RQ3
  confirms no callee reads it again). A provider may answer instead. With no extended stage in the battle the wrap
  is the base body.
- **H7. Slot thunks live in the relocated record.** For each (stage, slot) that has a provider, the runtime takes one
  thunk (owner `runtime:stage-slots`) and writes its address into that slot of the stage's record in the
  `stage.hooks` copy, after `FillTableCopies` and before the first guest instruction. `ChangeStage` / `Init` copy it
  into StageMan with the rest, so no wrap site and no codegen change is needed. A slot without a provider keeps its
  word, so a battle with no stage provider runs byte-identical records. `vanilla()` calls the word the record held
  (the base's function) through `guest_call.h`; for a slot that was 0 it is the default the game uses for a null slot
  (slots 6-10 and 17: leave the part's default, so `vanilla()` calls `GroundTestRecursive` `801370C4`,
  `LineTestRecursive` `801325A0`, `GetAttributeRecursive` `80136CB0` or does nothing; slots 11-16: no call, so
  `vanilla()` returns 0; RQ4 confirms each). Providers may key vanilla stages too (a scripted Fusha Village): their
  record in the copy gets the thunk; exclusive per (stage, slot), conflicts are report errors (9.3).
- **H8. Which slots scripts see.** All 18 slots are C++ providers. Scripts bind 0-5 and 9-17 with the contracts of
  12.3 / A.13: `stage.load`, `stage.init`, `stage.exit` must call `vanilla()` (the base's Load allocates the stage
  work; a provider that returns without it is stopped with a script error and the base runs); `stage.handle_event`
  gets the event number; `stage.update` / `stage.draw` get the frame; `stage.ground_query` / `line_query` return a
  table `{ height, kind, material }` / `{ hit, x, y, z }` after `vanilla()`; the contact, push, fighter-late,
  over-floor and material slots take and return numbers. Slots 6-8 (the collision part's allocator, destroy and
  line-filter callbacks) are C++ only: they manage HitStage's own memory and have no use for a script.
- **H9. Gimmicks are registered types with script handlers, placed by data.** `content/stages/<name>/gimmicks.toml`
  (or any mod's `content/gimmicks/*.toml` with `stages = [...]`) declares `[[gimmick]] type = 0x....`, `script =
  "<module>"` and the callbacks it has. The runtime registers them with `SetCallbacks` and four thunks per type right
  after the stage's slot 0 Load returns (inside the slot 0 thunk of H7, which every stage with gimmicks gets), so the
  types exist before the `StageObj::Create` loop. The type record must be in the loaded pack's `.obj_typ` (or be a
  vanilla type, whose callbacks a gimmick may replace, reported as an override); objects come from the `.obj_reg`
  records. Type ids of new types come from a free range settled by RQ7. A script gets the object (guest address,
  type, position, state word) and may call `vanilla()` for a replaced vanilla type. **Not in phase 5:** spawning an
  object from a script (it needs `StageObj::Create` `800D1F70` with a runtime-built 0x588-byte record; the design's
  "or by script" stays design, listed in the docs step).
- **H10. Tools are Node scripts beside the others.** `tools/hsdc.mjs` (collision: `_hit.hsd` read, write, OBJ export
  and OBJ import with a material and kind per face) and `tools/objreg.mjs` (`.obj_reg` / `.obj_typ` to TOML and back)
  are ports of `programs/ModResearch/r4/hsd.py` and `programs/ModResearch/r4a/objreg.py`, each checked byte for byte
  on every vanilla file (34 + 13 collision files, 128 setup files). They are offline modder tools: the runtime
  composes packs, it does not run them. `tools/` has no Python today, so Node avoids a new dependency.
- **H11. Pages.** The vanilla stage select page is unchanged. `select.stages` (a list over `BuildStageList`
  `801C95CC`) can hide vanilla cells (value -1 with the dark icon cleared, the layout kept: 12.1 item 5) and move
  them within the page. Extended visible stages fill runtime pages of the same 11 x 2 grid, in registry order, RANDOM
  and VARIOUS at places 10 / 11 on every page; L / R switch pages (the page reads no L / R today: RQ9), and a page
  indicator is drawn by the runtime. A cell of a runtime page writes +0xE4 = its extended id, +0xE8 = 0 through the
  game's own `HandleInput` path. Pictures: the game's indexes 0x1A + id and 0x2F + id of group 8 collide for
  extended ids (icon of 0x55 = name of 0x40), so the runtime page gives its sprites texture records of its own
  (a runtime texture group or the `menu.texture` provider on runtime-owned indexes; RQ10 picks one) built from
  `icon`, `name` and the preview pack. Locked stages (extended record state 2-4) show dark like vanilla.
- **H12. Pools.** `stage.random_pool` (a list over the RANDOM / VARIOUS bags of `PickStage` and the series stage
  masks of `StartNextSeriesGame` `80070308`): the vanilla bags stay one word each; visible, open extended stages are
  drawn from a runtime bag next to them with the same no-repeat rule, the draw between the two weighted by their
  counts; a list may also remove vanilla stages. `stage.round_drawn` (internal wrap of `Battle::PickNextStage`
  `800524B0`) sets battle flag 0x800 for an extended id as for 0-0x13. With no visible extended stage and no list
  edit, both are the base bodies.
- **H13. Training stage, not special games.** `training.stage` (filter after the base body of `battle_menu.exit_settings`
  `801ADA80`, which writes stage 0xC) is in this phase, with a `training` test entry. `special_game.stage`
  (`Battle::Setup` literals, Rumble levels, Usopp Duel) and `stage.enemy_groups` / `enemy_group` content belong to
  phase 8 (modes), because no battle runs the enemy spawner on a chosen stage without a special game. Phase 5 writes
  a stage's `[stage.spawn_points]` into its `stage.enemy_spawn_points` row, so phase 8 finds them.
- **H14. Test entry extensions** (docs/test-entry.md "Adding an entry"), each added by the step that needs it:
  `stage=<mod>:<name>` (a string id resolved through the registry, step 2), `stage_select` (step 8), `training`
  (step 10), and `OPGA_TEST_STAGE_PROBE` (step 1): at the fight anchor + N frames it logs battle parameter +0x10,
  StageMan +4, the 19 words at StageMan +0x1C, the stage files the loader requested, the light colour and the quirk
  flag bytes of the stage.

## Steps

Each step ends with the **fast tier**:

- the translate stage only when codegen changes (`tables.toml` quirk rows, a new `sites.toml` wrap); `dotnet test`
  only when the translator changed;
- `node tools/check-tables.mjs`, `node tools/check-sites.mjs`;
- `tools/build.ps1` build, ctest through `build/all.ps1`;
- `node tools/mods-check.mjs headless`;
- the m1 gate;
- only the game cases the step adds, and those whose route it touches (named in the step);
- one commit; one ledger point, verified by opga-verifier.

No whole-suite run in this phase (user, 2027-01-01: checks of game areas phase 5 does not touch, such as the title-screen file replacement, are not rerun). Step 11 runs the **phase tier** once: every case phase 5 added plus the cases of the areas it touches (stage, battle, the stage select menus, tables/registries, files/`oga2.apf`, scripts), and `mods-check guard` with `guard-stage`, because the stage steps change which tables the game reads.

Game cases go straight to their test point: every stage case is `OPGA_TEST_ENTER=versus:stage=<id>[,...]` with a probe
or capture a few seconds after the round runs (the entry's anchor) and `OPGA_TEST_FORCE=ko:p2@frames=N` where the case
needs the round to end; never a menu replay. Headless cases (`--mods-check`, report rows, unit tests) are preferred over
game runs, probes over screenshots; a screenshot case runs 3 times and compares a region, never the whole frame. Roots
are under `build/mods-check-tmp/` with fresh test cards; nothing reads or writes `build/native/UserData` or the user's
card. Ghidra is read-only in project `opga` (through the ghidra-mcp agent); RQ = Ghidra question, TQ = runtime or
translator question. Each RQ is a small lookup for its step, filed in the vault by that step.

Steps are sized for one worker of about 30-60 minutes.

### Step 1: the extended stage plays as its base

Goal: `versus:stage=0x40` with a hidden stage based on `vanilla:arb_a` runs a full round exactly as `arb_a` does, and
the stage code tests of H5 hold for the new id.

- RQ1 (census): every `lwz rX,4(rY)` in the stage code (`Stage` `8005A92C`-`80066664`, the `Stage<X>` and
  `StageObj<X>` modules of vault entities/function-map) whose `rY` is the function's StageMan (`this` or a copy of
  `*(0x803F85B0)`) and whose result reaches a `cmpwi` / `cmplwi` / `subfic` with an immediate 0-0x29 before it is
  overwritten; the same for battle parameter +0x10 read through a non-global register. Use the R5k decoder
  (`programs/ModResearch/r5k`) or an inline GhidraScript. Each hit becomes a `[[quirk]]` row (eq / tree / arith), or a
  listed `kept` row with its reason. Expected: the five tests above plus few others.
- `projects/opga/tables.toml`: the rows of H5 and RQ1 with their vault citations; the `face_hit` flag as a new
  registry field (`runtime/src/mods/registries/stage.toml` field list; the 34 vanilla values from the tree).
- `OPGA_TEST_STAGE_PROBE=<frames>` (H14) in `mods/test_entry.cpp` or its own file (`mods/stage_probe.cpp`).
- Checks:
  - check-tables: the new rows proven (G9), rewrite counts up by the new rows, 0 unlisted;
  - unit: `TablesFlagsTests` sees `face_hit`; `opga_registry_tests` the flag copied from the base;
  - game `stage-base` (fixture `registry-probe`, headless): `versus:stage=0x40`, probe at +3 s: parameter +0x10 and
    StageMan +4 = 0x40, StageMan +0x20..+0x64 = arb_a's 18 words, the loader asked for `stage/arb_a_0.pac`; then
    `ko:p2@frames=600` and `battle.end` logged; a second run with `stage=0xA` gives the same record words, file and
    flag bytes (`as:0xA`, `face_hit` 1);
  - game `stage-base-drm` (a second hidden entry based on `drm_a`, same run): `face_hit` 1 and `SetFaceHitCallback(1)`
    reached for 0x41 (the probe logs the call's argument, or a table probe of the flag byte when the call is not
    observable).
- Fast tier with translate (codegen changes); game cases: `stage-base`, and `hidden-select` / `fresh-save` (their
  route reads the stage flags).

As built (`projects/opga/tables.toml` section "stages: StageMan +4 tests read through this (RQ1, phase 5 step 1)";
`runtime/include/mods/stage_probe.h`, `runtime/src/mods/stage_probe.cpp`, armed in `mods/boot.cpp` beside the test
entry; fixture `runtime/tests/mods/stage-base`; the game cases `stage-base` and `stage-base-drm` of
`tools/mods-check.mjs`; tests `TablesFlagsTests`, `TablesManifestTests`, `opga_registry_tests` `TestWords`;
`docs/test-entry.md`):

- **RQ1 census.** Done offline on `main.dol` with the R5k decoder (`programs/ModResearch/r5k/ppc.py`; Ghidra was not
  needed): every `lwz rX,4(rY)` in the Stage module and every function named `Stage*` / `HitStage*` whose `rY` is the
  function's `this` (or a copy), `*(0x803F85B0)` or the result of `Stage::GetInstance` 80064758, followed to a
  `cmpwi` / `cmplwi` / `subfic` with an immediate 0-0x29; each base register traced by hand (task +0x14 in
  `Stage::Update` and `Stage::DrawObjectShadows`, r3 of a slot function, `GetInstance` in the Drum / Sky Islands / Sfx
  helpers). Battle parameter +0x10 through a non-global register: no hit (`BattleParam::GetSupportAttackScale`
  80059F44 reads +0x10 of a player block). The expectation "the five tests plus few others" did not hold: the stage
  modules test their own ids in their slot functions (the a / b pair of a stage shares one module), so a reskin of
  Alabasta A lost `StageArb::Init` / `Update`'s branches and one of Drum A `StageDrm::Load`'s. **40 rows** were added,
  all proven by check-tables and the translation on the first run: 17 `eq` (`as:<id>`, among them the plan's
  `80062BD8` as:0x5 and `80066474` as:0x3), 22 `tree` (the plan's `face_hit` tree at `80062BF8`, span to `80062C28`;
  the compare, not the `lwz` at `80062BF4`, starts a span because the load writes the id register; trees such as
  `800BA264` `as:0x9|as:0x8`, and `as:0x8|as:0x9` where both ids share an exit) and one `split` at `801247A4`.
- **`StageObjType::GetSideValue` 80124774** (found by the census, missed first because its `GetInstance` result is
  tested for null before the load): `cmplwi 0x13` / `bgt` skips a switch through the 20 words at `0x80347C54` and keeps
  the caller's r31 as the side, so `StageDrm::Load` (`800BB97C`, type 4) on an extended Drum stage read a word far
  outside memory (the first `stage-base-drm` run: `[memory] unmapped guest touch` at `0x84E83ACC`). The rows: the
  switch words as a relocated table `stage.side_cases` (fill id, site `801247B4`; the translated switch reads its word
  from guest memory, so the copy's row of an extended id, its base's, picks the case) and a `split` quirk
  `side_case` with ranges `[[0, 0x14], [0x40, -1]]`, branch `le`. The side is 0 for the even ids 0-0x12 and 1 for
  the odd ones; the answer is `0x80347C2C[type * 8 + side * 4]`.
- **Kept as code** (listed in the section, no row): the three `cmpwi 0x27` tests (`80062F8C`, `800633C0`, and
  `800602CC` in `Stage::DrawObjectShadows`, new), db5 being no base; `SurfaceFx::PlaySurfaceEvent` `80127664` (ids
  from 0x17 are set to 0 by `li r21,0` before a second tree, so no span covers it and a row over the first compare
  would need every id 0x17-0xFF in its vanilla set: an extended stage gets fsm_a's surface answer, 1, where a base
  among 6-0x12 answers 0); `StageArp::OnCollisionHit` `800B6054` (slot 11 of arp_a / arp_b tests +4 of its fifth
  argument r7, which is not shown to be StageMan: RQ4, step 3). Not stage ids: `StageObj*` / hit records / stage works
  (`StageArp::Update` `800B6580`, `StageRac::BuildCourse` `801E4C0C`), stack copies (`StageBrt::Load` `800663E8`,
  `StageFsm::Load` `80066A34`), spawner entries, `HitStage`.
- **Translation.** check-tables 466/466 (81 tables, 68 relocated, 180 quirks), rewrites 159 quirk rows / 21 kept
  (119 before), 271 instructions (208), 65 flag tables (58; new: `face_hit`, `as:0x6`, `as:0xD`, `as:0x10`,
  `as:0x11`, `as:0x17`, `as:0x1D`), 9 split tables (8; new: `side_case`); the region grew to `0x81800000` +0xF33A0 (+0xC00), so the words start at `0x818EDCC0` and the bundled blocks moved up
  (only log-derived expectations, as before).
- **`face_hit`** is a registry field like the `as:` ones: the translator derives its vanilla ids from the tree
  (8-0xA, 0xC, 0xD, 0x10, 0x11); `runtime/src/mods/registries/stage.toml` has no field list to extend, so it only
  names the fields in its header comment. An added stage copies it from its base; a content file may set it in
  `[flags]`.
- **`OPGA_TEST_STAGE_PROBE=<frames>`** (H14) in its own file: every request of the stage file loader (StageMan +0x14;
  the id and slot `StageFileLoader::Request` 800C0E3C was given, the path in the LibFile request +0xC and the
  `stage.files` copy's slot), then once at the fight anchor + N: parameter +0x10, StageMan +4, the 19 words at StageMan
  +0x1C, the vanilla records with the same 18 slots, the five slots, the light colour (guest call of 8004BEA8), the
  side value (`GetSideValue(4)`), the words `SetSetupTable` / `SetFaceHitCallback` stored (`0x80347E58` /
  `0x80347E60`: the calls' arguments, so the call is observable) and the stage flags set for the id. A Versus battle
  asks the loader for slot 0 and then slot 3 (the `_9.pac` sound bank), not slot 0 alone.
- **Fixture.** `stage-base` (new, not `registry-probe`: a second stage there would take 0x41, which `registry-probe`'s
  run 2 gives `registry-other`): `stage-base:arena` 0x40 (base arb_a), `stage-base:drum` 0x41 (base drm_a).
- **Checks** (2027-01-01, in `programs/Recomp-p5`; times of this worktree):
  - `dotnet test` 921/921 (12 s); check-tables 466/466, 0 unlisted, runtime literals 6 / 0 open (1 s); check-sites
    335/335 (1 s); m1 gate FINISHED (1 s); translate 6 s; build 20-30 s incremental; ctest 41/41 (4-5 s; this
    worktree's offline configure leaves aurora's gtest suite out, no aurora change); `mods-check` headless 39/39 (4 s).
  - game `stage-base` (77 s, two headless runs of about 38 s): `versus:stage=0x40`, probe at fight frame 180: parameter
    +0x10 and StageMan +4 0x40, record word 0 0x40 and the 18 slots of the 0xA run (the vanilla records 0xA / 0xB hold
    them), loader requests `0x40 0 stage/arb_a_0.pac` and `0x40 3 stage/arb_a_9.pac`, flags `as:0xA=1 face_hit=1`,
    setup table 0 / face-hit 1, side 0xC, light 255 255 255 255, all equal to the 0xA run; `ko:p2@frames=600` and
    `battle.end`. The light colour of arb_a is the getter's default too, so this equality proves little until H6
    (step 2).
  - game `stage-base-drm` (39 s): 0x41 holds drm_a's slots (records 8 / 9) and files, `as:0x8=1 face_hit=1`, the
    face-hit word 1 (`SetFaceHitCallback(1)`), side 0xC, no fault, the round ended.
  - routes this step touches: `fresh-save` 11 s (golden hash, no `USA/ModSaves`), `registry-probe` 10 s, `quirk-edit`
    12 s (0 flag bytes off the vanilla sets without mods, 2 with). `hidden-select` not run: no bound row changed (50
    words, the same widened rows).

### Step 2: reskin content (files, music, names) and the base-keyed switches

Goal: a mod stage with its own derived pack and music plays on its own files; the light colour and damage-ignore
cases are the base's.

- `content/stages/<name>/stage.toml` keys of H2-H4 (`name`, `help`, `icon`, `music`, `files.main` / `sound` /
  `preview`, `[stage.spawn_points]`); the phase 4 warnings for these keys go; unknown keys stay warnings.
- The registry writes the canonical rows (H2) into the `stage.files` and `stage.code` copies after the fill; the
  composer (`archive_compose`) adds `stage/x<id>_0.pac`, `_9.pac`, `buff/stage/x<id>.pac` to `oga2.apf` from a whole
  file or a derived pack (H3: `pack_edit` applied to a copy of the source pack). `music` goes through the table patch
  path of phase 4 step 7. `spawn_points` (up to 10, `pos`, `yaw`, `groups`) into the `stage.enemy_spawn_points` row.
- Wrap sites `stage.light_color` (`8004BEA8`) and `stage.damage_ignore` (`800F8280`), providers keyed by stage, with
  the base-id default of H6; script bindings (light colour as `{ r, g, b, a }`, damage-ignore as a boolean).
- `stage=<mod>:<name>` in the test entry (H14).
- RQ2: `LoadStagePack` `8012C080` finds the pack's entries by type only (a renamed pack loads), and `oga2.apf`'s lookup
  serves `stage/x40_0.pac` added by the composer (phase 2 `archive-many` shows added names are found; confirm the
  stage job uses the same lookup, `LibFile` device of `ReadFileAsyncToHandle` `8029AD24`).
- RQ3: `Battle::GetStageLightColor` and `StageObjHit::IsDamageIgnoredByStage` read the stage only once and call
  nothing that reads it again.
- Report: a "Stages" section (string id, id, base, files with their source, music, spawn points, providers).
- Checks:
  - headless `stages` (fixture `stage-reskin`): report rows, canonical names, refusals (no base, `db0` as base, a
    missing file, a pack edit on a missing entry, more than 10 spawn points);
  - unit (`opga_stage_tests`, new): row writing for every key, derived pack composition on a small fake pack, the
    canonical names;
  - game `stage-reskin` (headless, `versus:stage=stage-reskin:docks`): the loader requests `stage/x40_0.pac`, served
    from the composed archive (file log); the derived pack's replaced texture is in the texture layer log (or its
    entry hash in the pack log); slot 0 plays the stage's music cue (AX trace); the light colour probe equals arb_a's;
    `ko:p2@frames=600`;
  - game `stage-reskin-look` (windowed, 3 runs): a region of the floor at +3 s differs from a run with the base stage
    by more than the fixture's colour change and agrees between the three runs.
- Fast tier with translate (two wrap sites); game cases: `stage-reskin`, `stage-reskin-look`, `stage-base`.

As built (`runtime/include/mods/stage_content.h`, `runtime/src/mods/stage_content.cpp`; `ApfStageFile` /
`ApfStageResult` and step 3d of `ComposeApf` in `mods/archive_compose.{h,cpp}`; `PlanStages`, the music rows of
`PlanTablePatches`, `stages::WriteRows` in `FillTableCopies` and `ConfirmStageFiles` in `mods/boot.cpp`; the stage files
of `ComposeModArchives` in `hle/storage/dvd.cpp`; `stage.light_color` / `stage.damage_ignore` in `mods/points/stage.{h,cpp}`
and two `wrap` rows of `projects/opga/sites.toml`; the stage rules of `registry::Build` / `ParseDeclaration`; the
report's "Stages" section; `stage=<mod>:<name>` in `mods/test_entry.cpp`; tests `opga_stage_tests` (new),
`opga_pack_edit_tests` `StageFiles`, `opga_mod_points_tests` `StageSwitches`, `opga_registry_tests`; fixtures
`runtime/tests/mods/stage-reskin`, `stage-bad`; the headless case `stages` and the game cases `stage-reskin`,
`stage-reskin-look` of `tools/mods-check.mjs`; `docs/test-entry.md`):

- **RQ2** (offline on `main.dol` with the R5k decoder, like step 1's census; Ghidra was not needed).
  `StageUnpac::LoadStagePack` `8012C080` registers thirteen ext-type callbacks through
  `FsmArchive::SetExtTypeCallback` `80252638` (types 0x2B, 0x2E, 0x2A, 0x21, 0x22, 0x23, 0x25, 0x24, 0x27, 0x2C, 0x2D,
  0x2F, 0x26), starts one whole-pack job (`LibFile::CreateJob` `80253E9C`) and clears the thirteen callbacks again: the
  entries are found by type, and nothing reads the pack's own name, so a renamed pack loads. `LibFile::
  ReadFileAsyncToHandle` `8029AD24` only allocates the request and copies the path (`strcpy` at `8029AD88`); the game
  run shows the open goes through the composed `oga2.apf` lookup: the loader asks for `stage/x40_0.pac` and
  `stage/x40_9.pac` and the DVD layer logs the first read of each from the mod's range.
- **RQ3** (same decoder). `Battle::GetStageLightColor` `8004BEA8` reads the id once (`bl BattleParam::GetStageId`
  `8005A67C` at `8004BEBC`: battle parameter `*(0x803F85A0)` +0x10), switches through `0x80329C3C` and calls nothing
  else (every case stores four bytes and branches to the epilogue `8004C24C`). `StageObjHit::IsDamageIgnoredByStage`
  `800F8280` does **not** read the battle parameter: it reads `Stage::GetStageId` `80060078` (StageMan `*(0x803F85B0)`
  +4) once at `800F82A0`; its callees (`StageObj::GetInfo` `800CB2A8`, `HitContMan::GetObjectOwner` `800587E8`,
  `StageObj::GetType` `800C9260`, `BattleParam::GetBattleType` `8005A6B4`, `StageObj::GetAttackIndex` `800CA5FC`) read
  no stage id. So H6's wrap swaps battle parameter +0x10 for the light colour and StageMan +4 for the damage-ignore
  case, each for the length of the base call. Non-white light colours (r g b a): fsm_b 1 and sp_twn_b 0x1C 255 174 100;
  lgt_b 7 and sfx_b 0x13 144 164 174; drm_a 8 195 147 199; arb_b 0xB 240 170 150; sky_b 0xF, mxm_a 0x10, sp_det_b
  0x18, sp_shp_b 0x1A, sp_mry_b 0x1E and sp_mrf_b 0x20 114 131 149 (alpha 255); every other id white.
- **Keys of stage.toml** (H2-H4) are read by the stage plan (`stages::ParseContent`), not the registry: `name` / `help`
  (text ids; a plain text warns, an `@lang:` key missing from the mod's `lang/` files warns), `icon` (a PNG next to
  stage.toml), `music` (a number, `"vanilla:<bgm>"` or a cue id), `files.main` / `files.sound` / `files.preview` (a
  pack path, or `{ from, edits }`) and `[stage.spawn_points] points`. A path is relative to stage.toml's folder and
  must stay in the mod; a whole pack and a `from` path must carry the `FSM_v1.2` header. `vanilla:<code>` as `from`
  names that stage's slot 0 / slot 3 pack (`kVanillaFiles`: the 34 rows of `0x8030E948`, checked against `main.dol`
  by `opga_stage_tests`; the sp stages' packs are not named after their codes: `sp_sou` -> `stage/sp_sou_a_0.pac`,
  `sp_rac` -> `stage/sp_rac_c_0.pac`) or `buff/stage/<code>.pac` (ids 0-0x13 only: the sp stages have no preview). The
  edits file is parsed at boot too, so `--mods-check` reports its row errors; a key whose edits file has no valid row
  is dropped. Other keys of `[stage]` are warnings ("not a key of [stage]"), other tables ("not read yet"). The phase 4
  warnings for these keys are gone.
- **Refusals** (H1). `registry::Build` refuses a stage without a base and one whose base is db0-db7 (0x22-0x29): no
  id, a report error naming the missing key. `opga_registry_tests` fixtures that added stages without a base
  (`registry-other:field`, the map test's `a:y`) now give one. A refused key keeps the base's name, a refused
  `spawn_points` (more than 10, a short `pos`, a group outside 0-5) the base's row.
- **Canonical rows** (H2). `FillTableCopies` writes, after the fill and the words, `stage/x<id>_0.pac` into slot 0 and
  `stage/x<id>_9.pac` into slot 3 of the `stage.files` copy and `x<id>` (lower-case hex) into `stage.code`, each only
  for a key the stage sets, and its spawn points into `stage.enemy_spawn_points` (ten 0x14-byte points: x, y, z, yaw
  as f32, the group mask; unused points zero). Logged `[mods] stage 0x40 stage-reskin:docks: stage.files slot 0 =
  stage/x40_0.pac`. The clamp `800626DC` still keeps extended ids out of the spawner (phase 8).
- **Composition** (H3). `ComposeApf` step 3d, after the files/, packs/ and bank layers: a whole pack is served from
  the mod's file; a derived pack is read from the archive path as the layers above left it (or from a mod file),
  `BuildPack` applies the edits file's rows, and the bytes go to `Cache/mods/<set>/packs/stage/x40_0.pac` with a
  stamp; no edits is a plain copy. Each canonical path is a new archive entry (a mod's `files/oga2.apf/` file of the
  same path is replaced, warning). A file whose edits do not all apply, or whose source is missing, is not added
  (report error). At the end of `ComposeModArchives` `ConfirmStageFiles` writes the row of every file the composition
  did not serve back to the base's bytes (copied from the vanilla table at the base's row), before any stage loads, and
  logs each served file with its size, FNV-1a 64 and entry operations. Stage files alone make `oga2.apf` composed.
- **Music** (H4) is a `stage.music` row keyed `"<mod>:<name>"`, parsed by `tables::ParsePatchFile` from
  `stages::PatchText` before the mod's own `patches/` (they win a cell), with blank lines in front so its messages
  cite the music's line of stage.toml. File cues wait for `oga_bgm.afs` like any cue cell.
- **Switches** (H6). `stage.light_color` (`ProviderPoint<std::string, LightColor, uint32_t>`, 0xRRGGBBAA) and
  `stage.damage_ignore` (`ProviderPoint<std::string, DamageIgnore, bool>`) are keyed by string id ("vanilla:arb_a",
  "<mod>:<name>"), because the registries are planned after the hub freezes. Both sites are runtime-tier handlers
  (`HookHub::AttachRuntime`, "runtime:stage-base", always attached; check-sites 335 -> 337); a router set by
  `PlanStages` (`stages::RouteFor` over the live registries) gives each id its key (its own provider, else its base's)
  and its base id, cached per id on the first call. A vanilla id without a provider runs `HookHub::Next` as it is.
  Script bindings: light colour `{ r, g, b, a }`, damage-ignore a boolean; fields `stage`, `base`, `stage_id` (and
  `object`, `hit`); a key without `<mod>:` is a stage of the script's own mod. The report's Stages rows list the
  providers keyed by each stage. Not checked: a script provider in a game run (no fixture binds one).
- **Test entry** (H14): `versus:stage=<mod>:<name>` resolves through the live registries (`[test-entry] stage
  stage-reskin:docks = 0x40`).
- **Fixtures.** `stage-reskin`: `docks` (0x40; base arb_a; files.main a copy of `stage/arb_a_0.pac` whose
  `arb_field.gmf` and `arb_fieldshadow.gmf` CMPR textures are painted RGB565 0xF81F by two patch rows; files.sound and
  files.preview plain copies; bgm_tours; two spawn points; name / help in `lang/en.toml`; `icon.png` written by
  mods-check) and `zbroken` (0x41; base fsm_a; a patch of an entry fsm_a's pack lacks). `arb_fieldshadow.gmf` holds the
  floor the battle camera shows; `arb_field.gmf`'s textures alone painted only a small patch. `stage-bad`: the
  refusals. The "pack edit on a missing entry" refusal needs the DVD layer, so it is checked by `opga_pack_edit_tests`
  and the game case `stage-reskin`, not by the headless case.
- **Checks** (2027-01-01, main checkout; no translator change, so no `dotnet test`):
  - translate 14.6 s (two wrap sites); build 18-20 s incremental (105 s for the first, CMake and the unity files
    rebuilt); ctest 317 passed plus the 14 NOT_BUILT placeholders (4.7 s; `opga_stage_tests` new, `StageFiles`,
    `StageSwitches` added); check-tables 466/466, 0 unlisted, runtime literals 9 (8 vanilla, 1 moved, 0 open) 1.1 s;
    check-sites 337/337 0.9 s; m1 gate FINISHED 0.9 s; `mods-check` headless 40/40 4.7 s (`stages` new).
  - game `stage-reskin` (38.6 s, headless): `[test-entry] stage stage-reskin:docks = 0x40`, the four row lines, the
    loader requests `0x40 0 stage/x40_0.pac` and `0x40 3 stage/x40_9.pac`, `[mods] oga2.apf:/stage/x40_0.pac from
    stage-reskin` and the same for `x40_9.pac`, the derived pack 1,260,215 bytes (FNV-1a 64 C847C87A79CA27FE;
    arb_a_0.pac 1,213,047) with 2 entry operations, 0x41's file refused with its row back at `stage/fsm_a_0.pac`,
    stage.music track 0x80BF and AX slot 0 playing 0x80BF (never arb_a's 0x808F), light 255 255 255 255 (arb_a's), the
    hook slots arb_a's, `ko:p2@frames=600` and `battle.end`.
  - game `stage-reskin-look` (70.3 s, windowed, four runs of 17-18 s; `p2cpu=0`, both fighters idle): magenta pixels in
    the floor box (x 10-90 %, y 55-95 % of the capture) 3 s after the round runs: 326,277, 323,812 and 325,183 of
    416,238 on the three reskin runs (within 0.8 %), 0 on arb_a (0xA). A first try with only `arb_field.gmf` painted
    gave 13 / 0 / 0, and one with the CPU fighting gave 278,971 / 128,710 / 249,196 (the fight occludes the floor).
  - routes this step touches: `stage-base` 75.1 s, `stage-base-drm` 38.4 s (now also light 195 147 199 255, drm_a's,
    not white: H6), `table-registry` 1.7 s, `archive` 29.8 s, `archive-many` 16.2 s, `fresh-save` 11.2 s (the golden
    hash, no `USA/ModSaves`), and windowed `pack` 44.2 s and `bank` 81.7 s (the layers before step 3d).

### Step 3: stage slot providers 0-5

Goal: a script on a stage's Update and HandleEvent runs for every frame and event of that stage and nowhere else, with
`vanilla()` the base's function.

- `mods/stage_slots.{h,cpp}`: the H7 writer (per (stage, slot) a thunk, the record word in the `stage.hooks` copy),
  `ProviderPoint`s `stage.load` ... `stage.draw` keyed by stage string id, `vanilla()` through `guest_call.h` with the
  saved word; report rows (stage, slot, provider, thunk).
- Script bindings of H8 for slots 0-5; the `vanilla()` rule of `stage.load` / `init` / `exit`.
- RQ4 (part 1): the arguments of slots 1, 3, 4, 5 (slot 0 is (StageMan, unpack work), slot 2 (StageMan, event)); any
  of the 34 records with a null slot among 0-5, and what the caller does then.
- Checks:
  - unit: thunk writing on a fake copy, exclusivity and conflicts, `vanilla()` on a saved word and on a null word;
  - game `stage-script` (headless, fixture `stage-script` on the step 2 stage): `stage.update` counts frames and
    `stage.handle_event` logs events; at `ko:p2@frames=600` the log shows event 5 (round start) once, Update about 600
    times, Draw as many, Exit once; `vanilla()` ran each time (the stage's objects still move: a probe of one stage
    object's state word changes);
  - game `stage-script-vanilla` (same fixture, a provider keyed `vanilla:fsm_a`, `versus:stage=0`): its update runs;
    a battle on stage 1 logs none (the key holds);
  - identity: with no stage provider the `stage.hooks` copy equals phase 4's (probe `rows:stage.hooks:0-0x22`).
- Fast tier, no translate; game cases: `stage-script`, `stage-script-vanilla`, `stage-reskin`.

As built (`runtime/include/mods/stage_slots.h`, `runtime/src/mods/stage_slots.cpp`, `stage_slots_guest.cpp`; wired in
`mods/boot.cpp`: `stage_slots::Bind` after `points::BindAll`, `PlanStageSlots` after the registries, the writer at the end
of `FillTableCopies`; `ProviderPoint::Keys` in `mods/hook_hub.h`; `Binding::vanillaRequired` and `Vm::OutsideBudget` in
the script host; fixture `runtime/tests/mods/stage-script`; game cases `stage-script`, `stage-script-vanilla`,
`stage-slots-identity` of `tools/mods-check.mjs`; tests `opga_stage_slots_tests` (new), `opga_script_api_tests`
`RequiredVanilla`):

- **RQ4 (Ghidra `opga`, read-only).** All six calls are unconditional `lwz r12` / `mtctr` / `bctrl` from StageMan's copy
  and no caller uses a result. Slot 0 Load (StageMan, StageMan +0x18 the unpack work) and slot 2 HandleEvent (StageMan,
  1) in `Stage::Update` 80062ABC state 9; slot 1 Init (StageMan) in state 0xA, once (StageMan +8 flag 0x40000); slot 4
  Update (StageMan) in state 0xB every frame, after the objects and effects; slot 3 Exit (StageMan) in
  `Stage::UnloadContents` 80063948 while StageMan +8 flag 0x400000 is set, called from `Stage::Destroy` (8006390C) and
  `Stage::Update` state 7 (80062D34); slot 5 Draw (StageMan = task +0x14) in `DrawStageHook` 80060A44 at 80060AC0 in the
  states its jump table 0x8033B74C allows (r4 is not an argument). None of the 34 records has a null word among slots
  0-5 (the table read whole), and no caller tests the word for 0, so `vanilla()` of a null word does nothing (only a
  unit-test case). `Stage::BeginRound` 8005D9B4 sends event 5 only while flag 0x40000 is clear, that is before Init.
- **Writer (H7).** `stage_slots::Install` runs at the end of `FillTableCopies`, before the table patches and the first
  guest instruction: for every key a provider holds (the hub frozen), the stage's id from the live stage registry, its
  record in the `stage.hooks` copy (first record whose word 0 is the id, the search stopping at a negative word 0), one
  thunk per provided slot (owner `runtime:stage-slots`, named `stage.<slot> <stage> (<mod>; record <id> slot <n>, was
  <word>)`, so the report's Mod RAM thunk rows are the report rows of the plan) written over the slot, the old word kept
  for `vanilla()`. Boot logs `[mods] stage slot: ...` per slot and `[mods] stage slots: <n> thunk(s) written into the
  stage.hooks copy`. A key that names no stage is a report warning from Boot (also under `--mods-check`), a stage
  without a record a warning of the fill. No new report section (the step 2 "Stages" section is built beside it).
- **Thunk.** The handler copies the call's registers, fills the context (stage, id, StageMan from r3, work or event
  from r4, frame = the stage's Update calls since its Init) and runs the point's chain; `vanilla()` runs the saved word
  through `guest_call.h` with those registers (`stage_slots_guest.cpp`, so the unit test links a fake) and returns its
  r3. Each Exit logs `[stage-slots] exit of <stage> (<id>): <slot> <calls>/<vanilla> ...`.
- **Points and bindings (H8).** `stage.load` ... `stage.draw` are `ProviderPoint<std::string, Call, void>`, keyed by the
  stage's full string id (`"vanilla:fsm_a"`, `"<mod>:<name>"`); exclusive per (stage, slot) through the hub (a second
  provider without `override` is a HookError, with it the later mod wins with a report note). Script fields: `stage`,
  `id`, `stage_man`, and `work` (load), `event` (handle_event), `frame` (update, draw). `stage.load` / `init` / `exit`
  set the new `Binding::vanillaRequired`: a script that returns without `vanilla()` raises "<point>: the provider
  returned without calling vanilla() (the stage's own function must run)", its mod's scripts stop and the game's
  function runs once.
- **Script budget (TQ, a script host fix).** The first game run stopped the script with "stage.update ran longer than
  100 ms (the per-call limit)": the per-call and per-frame limits counted the game's own Update inside `vanilla()`.
  `Vm::OutsideBudget` now runs `vanilla()` outside the running call's budget (the call's start moves by the time the
  game took, the Calls rows count the script's own time, a script the game calls inside it is an outer call with its
  own budget). This holds for every provider point.
- **Not as planned.** The fixture's stage is a step 1 style hidden stage (base arb_a, id 0x40), not the step 2 reskin
  (step 2 is built in parallel), so `stage-reskin` is not among this step's cases. Event 5 is not sent in a Versus
  round: the events were 1, 2 (load), 3, 6 (round start), 7, 4 (after the KO), each once. Update ran about 1,670 times
  and Draw about 1,790 (from the load to the unload, not only the 600 fight frames). Exit comes by itself shortly after
  `battle.end` (the result screen unloads the stage), so no pad press is needed. `vanilla()` is proven by the runtime's
  call / vanilla counts per slot (equal for all six) instead of a stage object's state word.
- **Checks** (2027-01-01, in `programs/Recomp-p5`; no translate needed, run once after the merge: 11 s):
  - check-tables 466/466, 0 unlisted, runtime literals 6 / 0 open (1-2 s); check-sites 335/335 (1 s); m1 gate FINISHED
    (1 s); build 17-42 s; ctest 42/42 (5-11 s; `opga_stage_slots_tests` new); `mods-check` headless 39/39 (5 s).
  - game `stage-script` (38 s): 7 thunks (six in record 0x40, one in record 0), load / init / exit once, events
    1 2 3 6 7 4, update 1667/1667 and draw 1788/1788 calls / vanilla, the script's counts equal the runtime's, the frame
    field equals the script's own count, exit after `battle.end`, no `fsm_a` line; the copy after the DOL load: rows
    1-0x21 equal the DOL's, row 0 the DOL's but slot 4, row 0x22 word 0 0x40, the thunks in slots 0-5 and arb_a's slots
    6-17.
  - game `stage-script-vanilla` (59 s, two runs of 29 s with `ko:p2@frames=120`): on stage 0 `fsm_a update 1 (vanilla:fsm_a
    id 0x0 frame 1)` and every 300 frames; on stage 1 none; no arena provider ran in either.
  - game `stage-slots-identity` (0.4 s): no mod, `0 thunk(s) written`, rows 0-0x21 of the copy equal the DOL's.
  - routes this step touches: `stage-base` 77 s, `stage-base-drm` 38 s, `fresh-save` 11 s (golden `ed95981b...`, two
    runs agree); the phase 3 script cases of the host: `scripts-title` 15 s, `scripts-api` 23 s, `scripts-menu` 98 s,
    `battle` 68 s.

### Step 4: stage slot providers 6-17

Goal: the collision, contact and push slots are providers with the 12.3 contracts; a script can change where a
fighter stands and how it is pushed.

- `stage_slots` for 6-17; the null-slot defaults of H7; script bindings of H8 for 9-17 (6-8 C++ only).
- RQ4 (part 2): for each of slots 6-17, the default the game uses when the slot is 0 (part +0xC8 ... +0xE4 defaults of
  `HitStage`, the no-call paths of `ProcessAttackCallbacks` `80056500`, `ApplyForcesHook` `80060094`, `CallHook58`
  `8005D8D4`, `IsPositionOverFloor` `8005FE80`), and the layout of the query result (ground: +0x1A kind, +0x1C
  material; line: hit position) the bindings expose.
- Checks:
  - unit: each slot's thunk with a fake context, the null defaults;
  - game `stage-hazard` (headless, fixture `stage-hazard`, `versus:stage=<the mod stage>`, P1 idle): `stage.push`
    adds a constant x force: the probe's P1 x at +5 s differs from the no-mod run by the expected sign and at least
    the fixture's minimum; `stage.ground_query` raises the floor by 1.0 in a box around P1's start: P1's y at +2 s is
    1.0 higher (within 0.05); `stage.over_floor` false everywhere does not crash the spawner-free battle;
    `ko:p2@frames=400`;
  - game `stage-script` again (slot 0-5 paths unchanged).
- Fast tier, no translate; game cases: `stage-hazard`, `stage-script`.

As built (`runtime/include/mods/stage_slots.h`, `runtime/src/mods/stage_slots.cpp`, `stage_slots_guest.cpp`; the fighter
probe in `mods/stage_probe.{h,cpp}`; fixture `runtime/tests/mods/stage-hazard`; game case `stage-hazard` of `tools/mods-check.mjs`; `opga_stage_slots_tests` extended):

- **RQ4 part 2 (Ghidra `opga`, read-only).** Stage::Update state 9 (80062D50-80062DF4) installs slots 6-10 and 17 into
  the root part only when the word is not 0 (and only when *(*(StageMan +0x18) +0xB0C) is set); a null word leaves the
  part's default. Per slot (StageMan word; args as passed; result; what the game does with a null word):
  - 6 (+0x38) `HitStage::SetAllocCallback` 80132048: once, (part, `HitStage::AllocCallback` 8013B000, which takes a size
    and calls Mem::Alloc "HitStage Alloc"); no result; null: never installed. 7 (+0x3C) (part, FreeCallback 8013AFE0)
    from `HitStage::Destroy` 8013A7D8, skipped when null. 8 (+0x40) (root part) from `HitStage::Update` 8013A4CC every
    frame, skipped when null: it is the part's update callback, not a line filter (the vault's and design 12.3's reading
    of +0xD0 was wrong), so the point is `stage.collision_update`.
  - 9 (+0x44) ground query (part, query, result) -> f1 the floor y (also stored at result +4; -FLT_MAX 0xFF7FFFFF at
    803FB7B8 when there is no floor); `SetGroundQueryFunc` 80132000 writes `GroundTestRecursive` 801370C4 for a null word. Query:
    +0 u16 flags, +4 x y z, +0x10 delta, +0x20 test kind, +0x24 select mode. Result (0x40 bytes): +0 hit x y z, +0xC
    normal, +0x18 u16 flags, +0x1A u16 kind, +0x1C u16 material (0x16 none), +0x20 part, +0x24 platform record.
    Callers: `GroundQuery` 80136F50, `GetGroundHeight` 801361C0, `GetAttributeRecursive` 80136CB0, `LineTestGrid` 801329CC.
  - 10 (+0x48) line query (part, query, result) -> r3 0 / 1; null: `LineTestRecursive` 801325A0; query +4 start, +0x10 delta;
    result +0 hit position, +0x1C material. Public entry `HitStage::LineQuery` 80132438 (801324E4).
  - 11 (+0x4C) `SetContactCallback(cm, 1, fn, StageMan)` 80058B00 from `Battle::SetupStageAndOptions` 8004FF00 (no null test;
    also `StepRebuildStage` 8004DE7C): `ProcessAttackCallbacks` 80056500 tests it (80056588) and calls it at 800565C0 with
    (node, body, hit part, attack data, StageMan, previous result); r3 is stored to the contact +0x1C and passed back as
    r8 next time. **r7 is StageMan** (`StageArp::OnCollisionHit` 800B6034 reads r7 +4, the stage id). Null: the call is skipped,
    so the stored value stays (`vanilla()` returns r8). 12 (+0x50): index 0, called at 80056564 with (node, body, 0, 0,
    StageMan, 0), result ignored, skipped when null.
  - 13 (+0x54) `Stage::ApplyForcesHook` 80060094 (test 800600C8, call 800600D4): (node, body, StageMan), ignored, then
    `ApplyPushForces` 8005AB20 always; the hook is a node callback (node +0x1C, StageMan at +0x20) run by
    `HitContMan::UpdateObjects` 80058E64 (task priority 0x1B; `Hit::Update` with HitMove::Update is 0x1C). A push is HitMove
    (body +0x20) +0xB8 / +0xBC / +0xC0 (`SetPushVelocity` 80069BC0); ApplyPushForces overwrites it only for a fighter with a
    queued `AddPushForce` entry.
  - 14 (+0x58) `Stage::CallHook58` 8005D8D4 from `Chara::LateUpdate` 80022AE0: (Chara +0x1F0 node, StageMan) -> r3 an item
    node the fighter picks up (`PickUpItem` 8002EEA8) or 0; null or no stage: 0. (The vault's "no arguments" was wrong.)
  - 15 (+0x5C) `Stage::IsPositionOverFloor` 8005FE80(position): no StageMan -> 0; slot (StageMan, position) at 8005FEE4; null:
    `GetGroundAttribute` 80136F2C(`Hit::GetStageCollision` 80067104(), f1 x, f2 z) != 0x16.
  - 16 (+0x60): no reader in main.dol (209 loads of +0x60 checked); lgt 800C0464 and sp_sou 80129308 return 0.0.
  - 17 (+0x64) material (part, mode; f1 x, f2 z) -> r3 u16 through `DispatchAttributeQuery` 80136EE4 (part 0 or null slot:
    `GetAttributeRecursive` 80136CB0); `SetAttributeQueryFunc` 80131FB0 writes the default for a null word.
  - Fighters: `*(0x803F7E18 + 4i)` is the Chara; its node Chara +0x1F0, body *(node +0x10), world position body +0x178.
- **Points and results.** The twelve points keep the step 3 writer, plan and report rows unchanged; a point's result type
  follows the slot: `ProviderPoint<std::string, Call, R>` with R void (6-8, 12, 13), double (9, 16), bool (10, 15), u32 (11,
  14, 17); `Point()` / `NumberSlot()` / `BooleanSlot()` / `IntegerSlot()` give them by slot. The thunk reads the context from
  the registers and blocks, runs the chain with `vanilla()` = the word or the null default above, and writes the result
  (r3 or f1). Ground query: the fields `kind` / `material` are refreshed after `vanilla()` and written back to result
  +0x1A / +0x1C, a changed height to result +4; a provider that does not call `vanilla()` gets the hit under the point, the
  normal up and the part written (as `StageSpSou` 80129410 does). Line query: `hit_x/y/z`, `material` written back when it
  hits. Push: `push_x/y/z` are added to HitMove +0xB8 after the chain. Material: masked to 16 bits.
- **Not as planned.** H8's `{ height, kind, material }` / `{ hit, x, y, z }` tables are a number / boolean result with writable
  fields (a script Record holds integers only); slot 8 is `stage.collision_update`, slot 16 `stage.slot16` (bound, never
  called); `stage.fighter_late` accepts 0 or an address in guest RAM, `stage.material_at` 0..0xFFFF. Slot 11's null
  `vanilla()` returns the previous value (H7 said 0; the game keeps the stored value when it skips the call). The fixture's
  stage is based on fsm_a (slots 9, 10, 13, 15, 16, 17 null there, so the game run goes through the null defaults), both
  players idle (`p2cpu=0`), and the push starts at event 6 (the round runs) so P1 does not drift during the intro.
- **Step 3 machinery changes.** `detail::CallGame` returns r3 and f1 (`GameResult`; it was r3) and is built on
  `OpgaGuest::MakeCallContext`; new `detail::ReadWord` / `WriteWord` / `ReadHalf` / `WriteHalf` (memory.h in the game, a
  buffer in the test); `kSlotCount` 18; Exit logs the slots 0-5 line as before plus a second line
  `[stage-slots] exit of <stage> (<id>), slots 6-17: ...` for the slots 6-17 that were called. Install, Plan and Boot are
  unchanged. New test switch `OPGA_TEST_FIGHTER_PROBE` (docs/test-entry.md).
- **Checks** (2027-01-01, in `programs/Recomp-p5`; no translate, no codegen change): check-tables 466/466, 0 unlisted,
  runtime literals 6 / 0 open (1 s); check-sites 335/335 (1 s); m1 gate FINISHED (1 s); build 18-19 s incremental; ctest
  42/42 (5 s; `opga_stage_slots_tests` with the null defaults of 6-17, the contexts and results on saved words, the
  bindings of 9-17 and none for 6-8); `mods-check` headless 39/39 (5 s).
  - game `stage-hazard` (69 s, two runs of 35 s): P1 starts at 0.000 1.858 3.000 on fsm_a and 0.000 2.858 3.000 on 0x40;
    at fight frame 120 P1's y is +0.987 against the no-mod run, at frame 300 its x +1.465 (at least +0.5); 11 thunks (slots
    2, 3, 9-17; the words of 9, 10, 13, 15, 16, 17 were 0); runtime calls / vanilla: ground_query 4796/4796, line_query
    4798/4798, attack_contact 1488/1488, body_contact 4630/4630, push 1654/1654, fighter_late 2313/2313, over_floor 12/0,
    material_at 1654/1654, slot16 never called; the script's counts equal the runtime's; the round ends by the forced KO.
    Busy ms/frame (avg / median / p95, last window): no mod 1.966 / 1.882 / 2.467, stage-hazard 2.010 / 1.928 / 2.413.
  - routes this step touches: `stage-script` 38 s (update 1672/1672, draw 1793/1793, slots 6-17 of 0x40 still arb_a's),
    `stage-script-vanilla` 59 s, `stage-slots-identity` 0.4 s (34 of 34 rows equal the DOL), `stage-base` 77 s,
    `fresh-save` 11 s (golden `ed95981b...`, two runs agree). No windowed run.

### Step 5: gimmick types on loaded stages

Goal: a mod registers callbacks for a type the stage pack carries, and its script runs for each object of that type.

- `mods/stage_gimmicks.{h,cpp}`: the H9 registration after slot 0 Load (in the slot 0 thunk), four thunks per type,
  `vanilla()` for replaced vanilla callbacks; `gimmicks.toml` parse; report rows (stage, type, source: pack or
  vanilla, mod); the `stage.gimmick` API point of A.13 for C++ owners.
- Script binding: `gimmick.init` / `update` / `draw` / `exit` with the object table of H9.
- RQ5: the callback signatures (object pointer and what else), the object's position and state fields (vault
  references/stage-setup-files "Object records", `StageObj::Create` `800D1F70` / `Setup` `800D1330`).
- RQ6: which vanilla types each stage registers (the 99 `SetCallbacks` calls), so the test picks a type with objects
  created at round start (flag 0x80000 records, `Stage::BeginRound` `8005D9B4`).
- Checks:
  - unit: registration order (after the base's own calls, so a mod's callbacks win and the report says so);
  - game `stage-gimmick` (headless, fixture `stage-gimmick`: a replaced update of one `arb_a` object type that calls
    `vanilla()` and counts): the count equals frames x objects of that type within one frame; `exit` at the battle
    end; without the mod the type's callbacks are the vanilla words (probe of the type row +0x50..+0x5C).
- Fast tier, no translate; game cases: `stage-gimmick`, `stage-script`.

As built (`runtime/include/mods/stage_gimmicks.h`, `runtime/src/mods/stage_gimmicks.cpp`, `stage_gimmicks_guest.cpp`;
a slot 0 listener in `mods/stage_slots.{h,cpp}` (`SetLoadListener`, a few lines in `Plan`, `Dispatch` and
`ResetForTests`, so the step 4 merge meets them there); wired in `mods/boot.cpp`: `stage_gimmicks::Bind` after
`stage_slots::Bind`, `ArmProbe` and the report sink before the freeze, `PlanGimmicks` after `PlanStageSlots`,
`Install` in `FillTableCopies` before `stage_slots::Install`; fixture `runtime/tests/mods/stage-gimmick`; game case
`stage-gimmick`, and `stage-slots-identity` now also asserts that no gimmick thunk is taken; test
`opga_stage_gimmicks_tests` (new); `OPGA_TEST_GIMMICK_PROBE` in `docs/test-entry.md`):

- **RQ5 (Ghidra `opga`, read-only).** `SetCallbacks` 801252F4(r3 type, r4 init, r5 exit, r6 update, r7 draw) returns
  for 0xFFFF (801252F4-801252FC). It searches three arrays of 0xD0-byte rows, each a pointer and a count (r13
  0x803FFDA0): `0x803F8728` / `0x803F872C`, then `0x803F8720` / `0x803F8724`, then `0x803F8718` / `0x803F871C`. Only the
  third pointer is tested for null (801253EC). It takes the first row whose +0x08 equals the type (`lwz r0,8(r10)` /
  `cmplw` at 80125340 / 801253B4 / 80125430), with no variant test, and skips the later lists once one has the type.
  It writes each non-null argument (`stw` 80125478 / 80125484 / 80125490 / 8012549C). `CloneToList` 8012504C matches
  the id and the variant (+0x68) and copies row +8..+0xCF to object +0x18, so a variant that is not the first row of
  its id never gets callbacks from `SetCallbacks`. An object copies its callbacks once, in `Create`: a registration
  after an object exists does not reach it. Record overrides +0x74 / +0x78 / +0x7C / +0x8C and a category entry
  (record +0x6C, `GetCategoryEntry` 801248A4) replace them. The callbacks, at object +0x60 / +0x64 / +0x68 / +0x6C:
  - init(obj, record) in `StageObj::Setup` 800D1330 (bctrl 800D1D04). A null word is skipped. A result of 0 prints
    "user not initialize", destroys the object and makes Setup return 0.
  - exit(obj) in `StageObj::Deactivate` 800D0FB4 (bctrl 800D10E4). It runs once per Setup (the set-up bit 0x40000000 of
    obj +0 is cleared first), from `StageObj::Exit` 800D0CCC and `DeactivateIfRespawnable` 800CEB9C.
  - update(obj) in `StageObj::Update` 800CF630 (bctrl 800CFF50, or 800D05A0 when obj +0x24 & 0x20000). It is skipped
    for a destroyed object (obj +0 bit 31) and when obj +0 has 0x20000 or 0x800.
  - draw(obj) in `StageObj::Draw` 800CF090 (bctrl 800CF308).
  - None of the four uses a result except init.
  - Object fields the context reads: +0x00 flags, +0x18 the type id (Setup 800D1E58), +0xE0 / +0xE4 / +0xE8 the
    position (Setup `stfs` 800D1488 from record +0xA0; valid while obj +0x194 is 0), and +0x350 the state word.
- **RQ6.** Eleven functions register types, each called from its stage's slot 0 Load. No call anywhere passes a draw:
  - fsm `800F450C` (init only);
  - brt `800E3610` (0x114 init 800E1D10 / exit 800E1C94 / update 800E13B8; 0x117 init);
  - arp `800DE638`, lgt `80109D8C`, drm `800EA5F8`, mrj `8010BE48` (its first three calls pass 0xFFFF and do nothing),
    sky `80116B14`, mxm `8010E91C`, sfx `801130DC`, sp_dnt `800E6624` (exit only), sp_rac `801E2734`.
  - **arb_a / arb_b register nothing**: their Load 800B57C4 calls only the lone `blr` 800D72FC. So the fixture's stage
    is based on brt_a, not arb_a as planned: 0x114 has callbacks of the game to replace, and 0x101 is a pack type
    without any.
  - No record of the 34 stage-table `.obj_reg` files has flag 0x80000 (a census of the 64 extracted packs). The objects
    of a battle come from the stage's own code at load (in the run, one object each of 0x114 and 0x101, set up at stage
    frame 0, before the round).
- **Files.** `content/stages/<name>/gimmicks.toml` (the stage `<mod>:<name>`) or `content/gimmicks/*.toml` with
  `stages = [...]`, `[[gimmick]] name` / `type`. The key is `"<mod>:<name>"`. A callback gets a thunk only when a
  provider holds the key on that point, so H9's "the callbacks it has" are the providers and the file has no
  `callbacks` or `script` key; an unknown key is a warning. The report gets warnings from `Check` after the freeze for:
  - a stage that no registry entry names;
  - two gimmicks with one type on one stage (the later is dropped there);
  - a gimmick without a provider;
  - a provider whose key no gimmick declares.
  The C++ API of A.13 `stage.gimmick` is `Declare` plus providers on `InitHook()` / `CallHook()`.
- **Registration.** Every stage with a usable gimmick gets the slot 0 thunk (owner `runtime:stage-gimmicks` in the
  slot's Plan row when no `stage.load` provider holds the stage). After the game's Load returned, the runtime does
  what `SetCallbacks` does: it takes the first row by id in the three lists, saves the stage's words and writes the
  thunks of the provided callbacks. It logs `[gimmicks] <stage> (<id>): <key> type .. row .. (list n): <cb> thunk ..
  (replaces the stage's 0x..| the type had none)` at each Load. The first registration of each (gimmick, stage,
  callback) is a report note through `RecordRuntimeLine`; a type without a row is a warning.
- **Thunks.** One thunk per (gimmick, provided callback), named `gimmick.<cb> <key> (type ..; <owner>)`. `vanilla()`
  runs the saved word with the game's registers (`guest_call.h`). A null word does nothing (init: 1, as Setup goes on).
  init returns the provider's integer or vanilla's answer. If StageMan +4 is not the id the gimmick was registered for
  (a row of lists 2 / 3 keeps its words across loads), the thunk runs only the saved word. Each exit logs
  `[gimmicks] exit of <key> object ..: init a/b, exit .., update .., draw .. (calls / vanilla), n object(s) updated`.
  Script fields: `gimmick`, `stage`, `type`, `object`, `flags`, `x`, `y`, `z`, `state`, and `record` (init).
- **Checks** (2027-01-01, in `programs/Recomp`; no translate needed):
  - check-tables 466/466, 0 runtime literals open (1 s; the header first named the relocated `item.type_records` address
    and was reworded); check-sites 337/337 (1 s); m1 gate FINISHED (1 s).
  - build 21-24 s. ctest: the 44 `opga_` tests pass (5 s; `opga_stage_gimmicks_tests` new). The whole ctest list
    shows 319/333, and the other 14 are `*_NOT_BUILT` GoogleTest placeholders of targets outside the default build
    (wpad, io, input, gx cache, ...), which this step does not touch.
  - `mods-check` headless 40/40 (5 s).
  - game `stage-gimmick` (54 s, headless, two runs):
    - slot 0 thunk of `runtime:stage-gimmicks` in record 0x40 (was brt_a's Load 8006636C);
    - seven registrations in list 1: 0x114 init / exit / update replace 800E1D10 / 800E1C94 / 800E13B8 and its draw is
      added; 0x101 init / exit / update are added;
    - the probe at fight frame 60 shows the thunks in both rows;
    - wheel: 1 object, 1,677 updates over 1,675 object-frames, 1,402 draws, init 1/1 (the game's answer 1), exit 1/1,
      update 1677/1677 calls / vanilla; lamp: the same counts without draw;
    - the exits run after `battle.end`, before the stage's Exit;
    - no mod on `versus:stage=2` (16 s): 0x114 holds 800E1D10 / 800E1C94 / 800E13B8 / 0, 0x101 all 0, and no gimmick
      thunk is taken.
  - The updates exceed the object-frames by 2 because the first updates run before the stage's Init, while its
    Update count is still 0. So "frames x objects within one frame" is checked as within two frames per object.
  - routes this step touches: `stage-script` 38 s, `stage-slots-identity` 0.4 s (with the new no-gimmick assertion),
    `stage-base` 77 s, `fresh-save` 12 s (golden `ed95981b...`, two runs agree).

### Step 6: setup files (`objreg.mjs`) and a new gimmick type (R4d)

Goal: a composed `.obj_reg` / `.obj_typ` with an added type record and object loads, and the new type's mod callbacks
run: the R4d check of 18.2.

- `tools/objreg.mjs`: port of `programs/ModResearch/r4a/objreg.py` (read, write, TOML form); `--check <pack>` rebuilds
  every entry and compares. The derived pack of H3 takes an `.obj_reg` / `.obj_typ` entry from a TOML file through it
  (the runtime's pack edit gets a file produced by the tool; the mod ships the produced entry, not the TOML).
- RQ7: a type-id range for new gimmick types that no built-in row (`0x80307DE8`), no pack `.obj_typ` and no tested
  constant uses; items take 0x1300-0x1FFF in phase 9 (vault entities/battle-items "Free range"), so prefer a range
  below 0x1000 if the R11 census shows one, else 0x1300-0x17FF for gimmicks and the rest for items (noted for phase 9).
- Checks:
  - `node tools/objreg.mjs --check` on every stage pack of `oga2.apf`: 128 files byte for byte (the Python result);
  - unit (tool): an added record and type round trip;
  - game `stage-gimmick-new` (headless, fixture `stage-gimmick-new` on the step 2 stage: one added type record in the
    range of RQ7 and one added object with flag 0x80000, built from a base record): `StageObj::Create` runs for it at
    round start, its mod `init` and `update` run, the round ends by `ko:p2@frames=600` without a fault; fields with
    no traced reader are the base record's (R4c leftovers).
- Fast tier, no translate; game cases: `stage-gimmick-new`, `stage-gimmick`.

As built (`tools/objreg.mjs` (new, +x), `tools/fsm.mjs` (the FSM_v1.2 read side; byte-identical to step 7's file at
b88c97d, so the two branches merge cleanly); `runtime/include/mods/stage_gimmicks.h` / `stage_gimmicks.cpp` (the RQ7
block `kNewTypeFirst` / `kNewTypeLast` / `IsNewType`, named in the registration log and report); fixture
`runtime/tests/mods/stage-gimmick-new`; headless case `objreg` and game case `stage-gimmick-new` in
`tools/mods-check.mjs`; `NewTypeRange` in `opga_stage_gimmicks_tests`; no translate change):

- **`tools/objreg.mjs`** ports `objreg.py` function for function (`parseReg` / `writeReg` with the canonical tail,
  `parseTyp` / `writeTyp`, `--dump`, `--typ`) and adds the TOML form (`--to-toml` / `--from-toml`: named fields over a
  `raw` record, `from = <n>` to copy an earlier record or type, tail blocks as `block24` / `camera` / `hook` /
  `node_names`), `--check [<pack>...]` over the stage packs of `oga2.apf` (through `fsm.mjs`, entries by name, the later
  of two equal names winning, as `extract.py` writes them), `addType` / `addRecord` for generated test files and
  `--selftest`. It reads no extract tree and needs no Python.
- **RQ7: new gimmick types take 0xF80-0xFFF.** The census of `--check` finds 1,105 type ids in the 64 packs, the highest
  stage id 0xF24 and none in 0xF80-0xFFF; the built-in rows (`item.type_records`, 117 rows) hold 0x1000-0x1245, the
  common list (`LoadCommonTable` 80125FBC, 4 rows from 0x8030DCF8) 0x203C / 0x203D and the shared list
  (`LoadSharedTable` 80125F64, 8 rows from 0x8030E038) 0x203E; the hit-type table (225 rows of 0x8C at 0x80340120, id
  at +0) and the `CanRegisterObjectKind` rows (0x802EE320) have no id in the block. A scan of every `cmpwi` / `cmplwi`
  / `li` / `subi` immediate 0xF25-0xFFF in main.dol's text found 37 hits, none a type id (Ghidra opga, read-only:
  sound-id bounds 0xF82 / 0xF84 in `BattleSound::GetSoundCategory` 800A6594, the 0xFFF model / motion placeholder of
  `Support::OnCreate` 801243F0 (support sub-entry +0x10 / +0x12), a CRI AHX sync mask at 802AAE74, timers 0xFA0, sizes
  and `lis` / `subi` address builds). Below 0x1000 is needed, not only free: `RebaseResourceIndices` 8012629C (`cmplwi
  0x1000` at 801262B8) gives an id below 0x1000 the stage banks (models +0x116, motions +0x134) and from 0x1000 the
  item banks (+0x176 / +0x174), so a copy of a stage type keeps its models only below 0x1000. Items keep 0x1300-0x1FFF
  for phase 9 unchanged. The runtime does not enforce the block; it logs `(a new type of the pack)` for it.
- **Correction to this step's plan and the vault (flag 0x80000).** `Stage::Update` state 9 creates every file record
  without flag **0x10000** (`HasFlagBit16` 8010F24C at 80062F5C, `StageObj::Create` at 80062F70), 0x80000 or not, and
  `Create` clears 0x80000 on a file record (`Stage::IsObjectRecord` 8005ADD4 at 800D29D4). `BeginRound` 8005D9B4
  (loop 8005DA04-8005DA34, `HasFlagBit19` 8010F240) creates the records that still have 0x80000, that is 0x10000 |
  0x80000, and returns at once while Stage +8 has 0x40000 (set by state 10, cleared only by `ResetAfterRoundTask`
  8005E170), so it creates nothing in round 1. The added object (flag 0x12 | 0x80000) is therefore created at stage
  load, not at round start; the check asserts exactly that.
- **What else a new type needs** (Ghidra opga, read-only): the `.obj_typ` count raised (`LoadStageTable` copies only
  `count` rows, `addType` / the writer do it); a record whose id, nth +0x72 and variant +0x94 find a row, because
  `CloneToList` 8012504C has no not-found path (r26 = 0 at 80125274, then a read through it at 80125284 and a 200-byte
  copy); category init +0x6E needs a row too (`Find` then `CallCategoryInit` 801248B8 without a null check). A type
  without a hit-type row gets the default row 0x80347BA0 (id 0x1200) from `FindInfo` 801248EC, no fault.
  `CanRegisterObjectKind` lets an unlisted id through.
- **Fixture.** `stage-gimmick-new:yard` (0x40, base `vanilla:brt_a`): `files.main` is brt_a's pack with `brt_a.obj_typ`
  and `brt_a.obj_reg` replaced (`setup.pack.toml`, `op = "replace"`) by files the case writes before the run: type
  0x101 copied as 0xF80 (6,880 -> 7,088 bytes), and record 24 (the first 0x101 record, flags 0x12, a camera-hit block)
  copied as record 33 of 0xF80 with flag 0x80000, effect 0's anchor mode 2 and the node name `beacon_node` (49,220 ->
  50,720 bytes; the record has no effects, so the name is only relocated). Every other byte of record 33 is record 24's
  (the R4c leftovers). No game bytes are committed. `gimmicks.toml` declares `beacon`, type 0xF80; the script gives it
  init / update / exit that call `vanilla()`.
- **Checks** (2027-01-01, in `programs/Recomp-p5`, branch `mod-p5-s6`):
  - translate 10 s (no codegen change; run once after the branch switch); build 53 s after the switch, 20 s after the
    header edit; check-tables 466/466, 0 runtime literals open (1.3 s; the header first named `item.type_records`'
    address and was reworded); check-sites 337/337 (0.8 s); m1 gate FINISHED (0.8 s).
  - ctest `-R '^opga_'`: 44/44 (4.3 s), `opga_stage_gimmicks_tests` with `NewTypeRange`.
  - `mods-check` headless 41/41 (4.9 s), the new `objreg` case 0.2 s: 64 packs, 128 files identical, 128 identical
    through TOML, 0 pack types in 0xF80-0xFFF; `--selftest` 0 problems (brt_a: type 0xF80 from 0x101, record 33 from
    record 24 with a camera-hit block and a 34-byte name in two slots, 11 tail offsets moved by 0x588 / 0x5BC).
    `objreg.py --check <tree> --all` on the same 128 files: identical 128.
  - game `stage-gimmick-new` 38.4 s: the composed `x40_0.pac` with 2 entry operations; the registration of 0xF80 in
    list 1 (row 0x8156F670) writes init / exit / update thunks "(a new type of the pack)", the probe at fight frame 60
    shows them (draw 0); one init of type 0xF80 (object 0x80EB8CA8, record 0x8156D368, stage frame 0, the game's answer
    1); 1,675 updates over 1,673 object-frames (the two early updates of step 5); runtime init 1/1, exit 1/1, update
    1675/1675, 1 object; the exit after `battle.end`; `ko:p2@frames=600` ended the round; no fault.
  - routes this step touches: `stage-gimmick` 54.4 s (registration wording unchanged for pack and vanilla types),
    `stage-reskin` 38.3 s, `stage-base` 76.7 s, `fresh-save` 11.1 s (golden `ed95981b...`, two runs agree).

### Step 7: collision tool (`hsdc.mjs`) and a generated collision (R4b)

Goal: a stage whose `_hit.hsd` was produced by `hsdc` from a mesh collides like the vanilla file: the R4b check.

- `tools/hsdc.mjs`: port of `programs/ModResearch/r4/hsd.py` (read and write in the layout order of vault
  references/stage-collision), `--export <pack> <obj>` (vertices, faces, material and kind per face as OBJ groups),
  `--build <obj> <hsd>` (normals, centroids, grid default 48 x 48 of 1.0 from -24, per-cell floor and wall lists,
  corner heights, method 4 / 5, +0x104 = 0), `--check` (the 34 + 13 files byte for byte). Fields R4 did not trace are
  copied from a `--like <vanilla hsd>` file.
- Checks:
  - `node tools/hsdc.mjs --check`: 47 files byte for byte;
  - unit (tool): export then build of `arb_a` gives a file whose floor queries (a grid of sample points through the
    tool's own query) equal the vanilla file's within 0.001;
  - game `stage-collision` (headless, fixture `stage-collision`: the step 2 stage with `arb_a`'s collision exported,
    its floor raised by 2.0 and rebuilt): P1's y at +2 s is 2.0 above the base stage's (probe), P1 falls off past the
    mesh edge where the base stage has floor (a forced move by `OPGA_PAD_SCRIPT` from the anchor, then the ring-out
    logged), `ko:p2@frames=600`.
- Fast tier, no translate; game case: `stage-collision`.

As built (`tools/hsdc.mjs`, new, executable; `tools/fsm.mjs`, new: the FSM_v1.2 read side, a port of
`programs/ApfTools/fsm.py` / `pac.py` for the listing of `oga2.apf`, the pack entries and the chunk methods 0 / 3 / 7;
fixture `runtime/tests/mods/stage-collision`; the headless case `hsdc` and the game case `stage-collision` of
`tools/mods-check.mjs`; `OPGA_TEST_FIGHTER_PROBE` in `mods/stage_probe.{h,cpp}`, the same code as step 4's commit
`d34df71` (this step was built beside step 4 and needs the positions; on merge the two hunks are identical);
`docs/test-entry.md`). No runtime format code, no translation change, no Ghidra work.

- **Port.** `read` / `write` follow `hsd.py` line for line (the same part dictionary: header, vertices, normals, faces,
  heights, cells with their two lists, the 0x4C records, the six node arrays, per-vertex records, cell map, dome block
  and its lists, sub-part table). One change: an empty cell list's offset is written as the current position instead
  of being kept from the read cell; all 47 files still rebuild byte for byte, so that is the vanilla rule (the builder
  needs it). `--check` reads every `stage/*.pac` of `oga2.apf` itself (no extracted tree): identical 47, different 0,
  older layout 17 (refused as `hsd.py` refuses them), the same result as `hsd.py` on the tree of
  `programs/ModResearch/r4/extract.py`. Sources may be a `.hsd`, a `.pac`, an archive path or `vanilla:<pack stem>`.
- **OBJ.** `--export` writes `o part<n>` per part (root, then sub-parts depth first), `g k<kind>_m<material>` groups
  in face order and `# hsdc part <n> parent <p> kind <k>` / `# hsdc like <source>` comments; `--build` takes any OBJ of
  triangles and quads (a face outside a group is kind 1, material 0).
- **Build rules, from the 47 files** (checked by rebuilding each from its own export): list A holds the floor faces
  (kinds 1, 4) and list B the walls (2, 5) whose xz footprint meets the cell grown by **5 % of the cell size** on each
  side (exact for every (cell, face) pair of arb_a; in all 47 files the largest margin a listed face needs is below
  and the smallest an unlisted one would need is above 0.05 x the cell size, db6_a's cells of 3.33 included); header
  +0x40 / +0x44 are the highest / lowest corner height that is not -FLT_MAX (all 137 parts; -FLT_MAX / FLT_MAX for a
  part without one); corner heights are -FLT_MAX where no floor is. Rebuilt from their own export, the 47 files give
  equal list A in 43,719 of 43,809 cells and equal list B in all; the corner heights agree in 87 % (the vanilla
  heights leave out some upper floors and extend some edges: their rule is not derived). The builder sets method 4
  (faces) in cells with a floor and 5 without, so the corner heights do not decide a fighter's ground. Per cell +0x02
  = 1 with a floor, flags 1 | 2 with walls | 0x14 without a floor at each corner (vanilla also sets 0x8 in some cells:
  not traced), +0x08 / +0x0C the highest / lowest y of the list's faces clipped to the cell. From the `--like` file
  (same part index): the grid, the part kind +0x82, +0x9C and +0xA0; header fields R4 did not trace have no per-cell
  counterpart to copy, so the plan's "copied from the like file" holds for the header only. No model-node bindings,
  0x4C records or dome indexes are built (only arp_a / arp_b have them).
- **`--selftest`** (the unit check of the plan, run by the headless case): arb_a exported, built back like arb_a and
  queried by the tool's method-4 query (list A, then list B, of the point's cell in every part; the highest face whose
  triangle fan from vertex 0 holds the point) on a 0.25 grid over the root grid: 4,425 of 36,864 points over a floor,
  every one equal (worst 0.000000, kind and material equal), and every one 2.0 higher after raising the vertices by
  2.0. The same test passes for all 47 files (a scratch loop, 14 s).
- **Game check, not as planned.** `OPGA_PAD_SCRIPT` presses buttons only (no stick) and the D-pad does not walk a
  fighter (a run holding RIGHT for 6 s left P1 at x 3.000), so nobody is moved: P1 starts at (3, 0) and P2 at (-3, 0)
  on arb_a (the probe), and the generated collision is arb_a's mesh raised by 2.0 with every face whose centroid lies
  at x below -1.0 dropped, so the mesh ends between the two. P1 gives the height, P2 the ring-out past the edge.
- **R4b settled.** A stage pack whose `_hit.hsd` was built by `hsdc` from an OBJ (through a `files.main` pack edit
  `op = "replace"` with the built file) loads and collides as the vanilla file does: fighters stand on its floor at
  its height and fall where it has none, with the ring-out of the stage's own `.obj_reg` (height -6) and 300 damage.
- **Checks** (2027-01-01, in `programs/Recomp-p5c`; no translate, no translator change):
  - check-tables 466/466, 0 unlisted, runtime literals 9 (8 vanilla, 1 moved, 0 open) 1.0 s; check-sites 337/337
    0.8 s; m1 gate FINISHED 0.8 s; build 19.6 s incremental (162 s for the worktree's first); ctest 43/43 5.2 s;
    `mods-check` headless 41/41 5.3 s (`hsdc` new: 0.4 s); `hsdc --check` 0.2 s, `--selftest` 0.2 s (`hsd.py` 0.6 s).
  - game `stage-collision` (74.2 s, two headless runs of 38.0 / 36.2 s): the derived `x40_0.pac` composed with 1
    entry operation and served from the composed archive, the loader asked for `stage/x40_0.pac`, arb_a's hook slots;
    P1 at fight frame 120 at y 1.951 on 0x40 and -0.049 on arb_a (+2.000), the same x / z, never lower on 0x40; P2
    stands at y -0.125 on arb_a through the round, on 0x40 falls to -6.090 and rings out six times (-300 each) before
    `ko:p2@frames=600`, P1 none; the built file 123,200 bytes (801 faces, 326 cells; arb_a 163,440).
  - routes this step touches (the stage probe's arming, the stage pack edit path): `stage-base` 76.7 s,
    `stage-reskin` 38.4 s, `fresh-save` 11.1 s (golden `ed95981b...`, two runs agree).

### Step 8: `stage_select` entry and `select.stages` on the vanilla page

Goal: a direct entry into the stage select, and the `select.stages` list over the vanilla page.

- Test entry `stage_select` (H14): the Versus block, then the Versus character select ((3, 8) as `fighter_select`);
  once its task runs, the entry ends the character select the way `KSCharSelect::StateFinishAndExit` `801BECA4` does
  and calls `OnCharSelectDecided` `801AE330`(menu task) with menu +0x7F4 = 0 (RQ8 settles the minimal state: +0x830
  and `SuspendForStageSelect`); anchor = the stage select's input state `801C9CCC`.
- Wrap `select.stages` on `BuildStageList` `801C95CC` (a list of the 22 items: hide = value -1 with the dark icon
  cleared, move within the page, RANDOM and VARIOUS fixed at 10 / 11); script binding as the phase 3 menu lists.
- Checks:
  - game `stage-select-entry` (headless): the anchor is reached within 10 s of the first PADRead; `+0.5:A:0.2` on the
    start cell (RANDOM) starts a battle with stage mode 2 (log), `ko:p2@frames=300`;
  - game `stage-select-list` (windowed, 3 runs, fixture `stage-select-list`: hide `vanilla:fsm_a`, swap two cells):
    the capture of the icon band (y 0.55-0.80) at anchor + 1 s differs from the no-mod band at the two moved cells and
    the hidden cell only, and agrees between runs; `menu.targets` (mouse-menus adapter) lists the hidden cell as not
    selectable (headless log).
- Fast tier with translate (wrap site); game cases: `stage-select-entry`, `stage-select-list`, `mouse-menus` cases
  that open the stage select (their route is the Versus menu: run the stage-select ones only).

As built (`stage_select` in `mods/test_entry.{h,cpp}` and `docs/test-entry.md`; `select.stages` in `mods/points/menu.{h,cpp}`
(`BuildStageListAdapter`, `StagePage`, the script binding) and one `wrap` row of `projects/opga/sites.toml`; test
`opga_mod_points_tests` `StageList` (the harness's site 60); fixture `runtime/tests/mods/stage-select-list`; the game cases
`stage-select-entry` and `stage-select-list` of `tools/mods-check.mjs`):

- **RQ8** (Ghidra `opga`, read-only, through the ghidra-mcp agent). `KSCharSelect::StateFinishAndExit` starts at
  `801BEC3C` (`801BECA4` is its `bl 801AE330`); it passes `*(work +0x39F68) +0x824`, the menu work's own task, and writes
  nothing itself. The picks end in `KSCharSelectCursor::HandleDecide` `801B59AC`: cursor +0x18 = 5, +0x1C = 2 or 3, +8 = 1,
  work +0xE8 + 1, and when max(+0xE0, +0xE4) == +0xE8 the state word +0x39F74 = `StateMoveCursorsOut` `801BF16C` and cursor
  +0x108 = 0 (`801B6038`, `801B6AEC`); the exit runs `801BF16C` > `801BEF7C` > `801BEE74` > `801BECBC` > `801BEC3C`.
  `OnCharSelectDecided` `801AE330` reads only menu +0x830, +0x7F4 and +0xB9C: +0x830 (KSMenuObj child slot 1 of
  `SetChildTask` `801C4E74`, which stores obj +0xC + 4 slot; slot 0 +0x82C, slot 2 +0x834) is the character select, always
  suspended first (`SuspendForStageSelect` `801C1218`: processes removed, state 0; the task stays); modes 0 / 2 create the
  stage select, whose settings block is the menu work itself (`or r4,r31,r31` at `801AE3BC`). Nothing after it reads what
  only the picks write: the battle uses the block words +4 / +8 / +0xC and +0x68 / +0x6C / +0x70, which the entry's block
  holds. **The minimal state is therefore the Versus block, the scene (3, 8), and HandleDecide's words**: the entry waits
  until the select idles (`StateIdle` `801BEC38`, the first cursor's +0x108 = `KSCharSelectCursor::UpdateActiveGrid`
  `801B8B18` with sub-state 0, for 30 frame points), writes those words for every cursor (+0x1C = 3, the support step) and
  lets the game run its exit, so the lists drop and the faces fade as after real picks (a direct call of `801AE330` would
  leave the two draws `801B9EE0` / `801B9F8C`, whose handles `801C13B4` never stores, drawing the grid). The agent named
  `801B8B24` as the grid state; the game run showed `801B8B18` (MAP.txt `UpdateActiveGrid`). Task classes: KSBattleMenu
  0x41 (`801B04F4`), KSCharSelect 0x46 (`801C13FC`, 0x39F78 bytes), KSStageSelect 0x47 (`801CA908`, 0x2314 bytes). B on
  the stage select (`801C9C24` > `OnStageSelectCancel` `801AE2C4` > `ResumeSelections` `801C063C`) reopens the last
  picker's support list (`ResumeFromTask` `801B8CC4` unless +0x1C is 4), as after a real support pick; no check presses it.
- **RQ9** (the same session). `KSStageSelect::HandleInput` `801C96C0` reads B 0x10000 from the held word (`801C9760`), A
  0x8000 from the trigger word (`801C97E0`), up 0x81 / down 0x102 / left 0x204 / right 0x408 from the repeat word
  (`801C9910`-`801C9928`, then `ListHandleInput` `801C320C`); nothing reads L or R. The menu bit table `0x80356820` maps
  PAD L 0x40 to menu bit 0x100000 and R 0x20 to 0x200000 (`PadInput::Decode` `802578D8` adds analog L / R above 8 as PAD
  0x10 / 0x20). So step 9's L / R page switch shadows no game action.
- **The page and its list** (same session). `BuildStageList` `801C95CC` writes only items +0 / +4 / +8 (open: value = id,
  state 1; state 2: value -1, +4 = id; other: value -1, state 3, +4 unwritten); its one caller `StatePlaceIcons`
  `801CA2BC` (`bl` at `801CA2DC`) then sets each icon's texture from those words (RANDOM 0x18, VARIOUS 0x19, "?" 0x17 for
  -1 with state 3, dark `0x1A + (+4)` for -1, else `0x1A + value`) and its position from the index only. Nothing writes an
  icon sprite's whole flag word afterwards (`StateIconsAppear` `801CA220` flips bit 0 only), and `KSSprite::Draw`
  `801C5CE4` skips a sprite with 0x2000000. `ListMoveVertical` `801C35F8` stays in the column and steps over state 0;
  `ListMoveHorizontal` `801C3B58` wraps by `CountActiveItems` `801C4BBC` (items with +8 != 0), so **a state-0 cell in the
  middle shifts the left / right wrap** (item 0 hidden: right from 20 lands on 1, from 21 on 2). `StateSetupCursor`
  `801C9FE4` stores `FindItemByValue` `801C4BEC`'s -1 unchecked (`801CA0A0`, `801CA1B4`, `801CA1C8`) when the start value
  is missing.
- **`select.stages`** (list, `mods/points/menu.h`). Entries are the 20 stage cells in place order (places 0-9 and 12-21,
  from `stage.select_order` as the game reads it, through `mods::tables::Resolve`), ids `vanilla:<code>`, entry = the id;
  RANDOM and VARIOUS are not entries and stay at places 10 / 11. After the base the adapter lays the page out
  (`StagePage`): a removed stage leaves its own cell empty (value -1, +4 its id, **state 4**, icon flag 0x2000000), the
  stages left fill the other cells in the list's order with their own three words (a locked one stays locked), so a
  removal shifts nothing else and a move swaps cells. State 4 instead of 0 keeps the grid's wrap exact (the cell is
  counted) and the pointer adapter steps over it (mouse-menus treats 0 and 4 as no target); the D-pad cursor can rest on
  it, where A gives sound 6 as on a locked stage (value -1) and no name shows. When the block asks for a fixed stage that
  left the page, the block's +0xE8 becomes 2 so the cursor starts on RANDOM (a hub note). Adds (extended stages) are
  refused with a note; they come on step 9's pages. With no subscriber the adapter returns after the base (no read, no
  write). Scripts get the list with `ids`, `contains`, `remove`, `move`; `add` returns false with "extended stages come
  on runtime pages". Logged once per page: `[mods] select.stages: 19 of 20 stages shown (hidden: vanilla:fsm_a); cells
  0:- 1:0x1 ...`.
- **Checks** (2027-01-01, main checkout):
  - translate 8.5 s (one wrap site); build incremental 20-25 s (the first after the new site 22.6 s up to a test link
    error, fixed by the harness's site 60 and `tables_relocation.cpp` / `mod_ram.cpp` in `opga_mod_points_tests`);
    ctest `-R '^opga_'` 44/44 (4.9 s); check-tables 466/466, 0 unlisted, runtime literals 10 (9 vanilla, 1 moved, 0
    open) 1.0 s; check-sites 338/338 0.9 s; m1 gate FINISHED 0.9 s; `mods-check` headless 41/41 5.4 s. No translator
    change, so no `dotnet test`.
  - game `stage-select-entry` (headless, 37.6 s): `stage_select: result 0 -> (3, 8)`, the decide line (2 picks), the
    anchor at 5.51 s of the script clock, the cursor on item 10 value 0x14 (RANDOM), A at +0.5 s, `stage_select: result 6,
    stage 0x0 mode 2`, the round ran and `ko:p2@frames=300` ended it (`battle.end`); no `select.stages` line without a
    mod.
  - game `stage-select-list` (windowed, four runs of about 7 s, 30.0 s): the page line shows cell 0 `-1/4`, cell 4 `0x7/1`,
    cell 6 `0x4/1`, the other cells as without the mod; per-cell mean difference of the icon band against the no-mod run:
    cells 0 / 4 / 6 118.1 / 77.5 / 78.5, every other cell 0.0 (a first run showed 4.1 and 3.3 at cells 8 and 11, next to
    the cursor on RANDOM, the same between two mod runs, so the thresholds are 30 / 10); the three mod runs within 2.1 of
    each other; the pointer adapter's `CellListView` line lists cells 1-21 (not 0).
  - routes this step touches: `hidden-select` 14.6 s (windowed; the fighter_select route), `stage-reskin` 38.4 s,
    `fresh-save` 11.0 s (golden `ed95981b...`, two runs agree). The mouse-menus stage select cases of
    `tools/mouse-menus-check.mjs` were not run: they walk the menus with the pointer on a copy of the developer's card
    (menu replay, and the card is not to be touched); `stage-select-list` checks the same adapter's targets on the
    direct entry instead.

### Step 9: runtime pages of extended stages

Goal: visible extended stages are picked on runtime pages of the stage select.

- `mods/stage_pages.{h,cpp}`: the H11 pages (registry order, 11 x 2, RANDOM / VARIOUS kept), L / R switch with the
  page's own cursor sounds, a runtime page indicator, the item values (extended id, -1 locked from the extended
  record), the name and help line on the cursor, the preview from `BUFF/stage/x<id>.pac` through the game's preview
  task (it loads by code, which is the canonical `x<id>` of H2); `visible = true` honoured for stages (H4).
- Pictures of H11 from `icon` (PNG through the texture layer) and `name` (a PNG the mod ships, or a picture the text
  service renders if RQ10 finds that path cheap; the help line goes through the text service), RQ10 picking the
  texture path.
- The mouse-menus stage select adapter (`mods/bundled/mouse-menus.cpp`) follows the page: `menu.targets` of a
  runtime page, a click on the page indicator switches pages.
- RQ9: the stage select reads L / R nowhere (`801C96C0`), so the switch cannot shadow a game action.
- RQ10: the sprite texture records of the 22 cells (`+0x77C + 0xB4 i`) and the name sprite: whether a page can
  rewrite them after `801CA2BC` / `801C9CCC` set them, or the `menu.texture` provider can serve runtime indexes.
- Checks:
  - headless `stage-pages` (unit `opga_stage_pages_tests`): page layout for 0, 1, 20, 21 and 41 visible entries;
  - game `stage-pages` (windowed, 3 runs, fixture `stage-pages`: two visible stages on the step 2 stage pattern):
    `stage_select` entry, `+0.5:R:0.1`; the capture of the first two icon cells at anchor + 1.5 s matches the fixture's
    icons (region mean difference under the threshold against the PNG scaled) and agrees between runs; the vanilla
    page after `+2:L:0.1` equals the no-mod band;
  - game `stage-pages-pick` (headless): `+0.5:R:0.1`, `+1:A:0.2` on the first cell: the battle starts with
    parameter +0x10 = 0x40 (probe), `ko:p2@frames=300`;
  - game `stage-pages-locked` (headless): the fixture's second stage has state 2 in the extended record (set by the
    record probe): A gives sound 6 and no battle.
- Fast tier (translate only if a wrap site was needed for RQ10); game cases: the three above and
  `stage-select-list`.

As built (`runtime/include/mods/stage_pages.h`, `runtime/src/mods/stage_pages.cpp` (the handlers), `stage_pages_layout.cpp`
(the pure layout and texels), `runtime/src/stage_pages_overlay.cpp` (the indicator) and its call in `settings_overlay.cpp`;
`stage_pages::Attach` / `Configure` in `mods/boot.cpp`; one `wrap` row of `projects/opga/sites.toml` (`KSMenuObj::HelpSetText`
801C4C90) and `runtime:stage-pages` in the users of 801C95CC, 801C9CCC and 802CC200; `visible` and `name_picture` in
`mods/registry.cpp` and `mods/stage_content.{h,cpp}`; the stage select adapter of `mods/bundled/mouse-menus.cpp`; anchored
`OPGA_INPUT_SCRIPT` times and the anchor clock fix in `hle/opga/pad.cpp`; test `opga_stage_pages_tests` (new); fixture
`runtime/tests/mods/stage-pages`; the headless case `stage-pages` and the game cases `stage-pages`, `stage-pages-pick`,
`stage-pages-locked` of `tools/mods-check.mjs`; `docs/test-entry.md`):

- **RQ10** (Ghidra `opga`, read-only, through the ghidra-mcp agent). The 22 icon cells are flat sprites (kind 1): `StatePlaceIcons`
  801CA2BC only calls `KSSprite::SetTextureIndex` 801C5320 (sprite +0x10 = index; no group argument, +0xC stays 8 from
  `SpriteDef::SetupFlat` 80193B80(group 8, index 0x17, flags 0x10821) in `Create`) and stores the colour bytes +0x34..+0x36 (0x7F
  normal, 0x19 locked; alpha +0x37 0). `KSSprite::Draw` 801C5CE4 checks bit 0 and 0x2000000, `TexMan::IsOpened`(group) (801C5D30)
  and 0 <= index < 0xFF (801C5D40 / 801C5D48), then `DrawPicture` 801C8488 calls `TexMan::Get`(+0xC, +0x10) every frame (801C84C4):
  nothing is cached, so a page can re-texture a cell at any time. `DrawPicture` reads the record's width / height (+0x10 / +0x12) and
  `DrawPrim::SetupState` 802DDE70 its image entry (+0: TPL image header, palette; a palette selects `InitGXTexObjCI`) and tag +0x14;
  the format word +0xC is not read; a zeroed record faults. `KSSprite::SetNodeTexture` 801C515C is for model sprites only (kind 2:
  `TexMan::Get`, then `LibObj::SetModelFlag8Data` 802C1308 stores the record pointer). Group 8 is opened by `TexMan::Open(8, 0xFF)`
  in `Create` 801CA95C (zeroed records; the sheet fills 0-0x42), so indexes 0x43-0xFE are free and drawable, and no game code asks
  group 8 for them (the only `Get(8, ..)` callers are the sprite helpers with the sprite's own index and `HelpCreate` 801C4D6C for
  0-0x16). The name sprite (work +0x6C8, `SetupFlat(8, 0x2F, 0x10041)`) is shown on arrival with +0x10 = value + 0x2F
  (`addi r0,r30,0x2F` / `stw r0,0x6D8(r31)` at 801C9DE4 / 801C9DF0; no range check, only compares with 0x14, -1, 0x16) and hidden
  with bit 0 for -1 / 0x14 / 0x15 (801C9D54-801C9D64). The help line is `KSMenuObj::HelpSetText` 801C4C90(work +0x1E7C, n):
  n = -1 / 0x14 / 0x15 as they are (801C9D7C), else `KSRecordQuery::GetStageState` 801936BC(v) (the better of records 0 and 1
  through `PrjRecord::GetStageState` 800758FC) and `PrjRecord::IsStateOpen` 80076F0C: open n = v (801C9E20), not open n = 0x16
  (the blank entry, 801C9E30). The table (work +0x1E80, 0x17 entries of 0x14, `HelpCreate` in `StateLoad` 801CA6CC) has no room
  for an extended id: n = 0x40 reads past the 0x2314-byte work. The preview handoff in `HandleInput` 801C96C0 is gated only by
  work +0xC (set at 801C9954 on a direction, checked at 801C9960, cleared at 801C9C0C with work +0x14 = the value at 801C9C08):
  graph +0 = v (801C9B10) and `GetStageCode`(v) without a range check. `KSMenuCursor::ListUpdate` 801C3344 returns and clears
  list +0x10 (801C35D8), which the move curves set when they finish; `StateInput` then changes the name and help. Move sound:
  `Sound::Play` 80231A20(0, 2) in `ListHandleInput` 801C320C (801C3264 / 801C3284 / 801C32AC / 801C32D4); A (0, 1) 801C9908,
  refused (0, 6) 801C9808, B (0, 0) 801C97D8. A writes settings +0xE4 = v, +0xE8 = 0 (801C98E0) with no range check; a pending
  preview load (graph +0x4C) ignores A silently (801C9828). SnPad words: work `*(*(0x803F8780) + 0x14)`, held +0x10, trigger
  +0x20, repeat +0x30 (+4 per pad; `80152384` read back). **Picked path: runtime-owned indexes of group 8 served by a runtime-tier
  handler on `TexMan::Get`**, not a texture group of its own: the cells keep group 8, and the name needs no handling of its own
  because the game already writes 0x2F + value.
- **The pages** (H11). `Configure` (after the stage plan) takes the registry's added stages with `visible = true` in registry
  order; `PageCount` = ceil(n / 20). `BuildStageList` (runtime-tier, after the layer under it, so after `select.stages`) records the
  select's work and group 8 base, asks `KSRecordQuery::GetStageState` for each stage (a guest call) and logs `[mods] stage pages:
  stage select 0x80F9FA80, 1 runtime page(s); 0x40 state 0, 0x41 state 2`. `StateInput` (runtime-tier, before the layer under it):
  L / R (menu bits 0x100000 / 0x200000 of the trigger word, pad 1 ORed when settings +0x804 > 1, as `HandleInput` does) while the
  list is idle (+0xC, +0x30, +0x50 zero) and no A switch the ring vanilla -> 1 .. n -> vanilla: the vanilla page's item words, sprite
  flags, index and colour are saved at the first switch and put back for page 0; a runtime cell gets value = id (open) or -1
  (state 2 locked, 3 "?"), +4 = id, +8 = 1 / 2 / 3, index `0xAF + (id - 0x40)` (0x17 for "?"), colour 0x7F / 0x19; an empty cell
  value -1, state 4 and flag 0x2000000 (as select.stages' hidden cell). Then work +0xC = 1 and list +0x10 = 1 (the game's own
  refresh of name, help and preview for the cell under the cursor, which keeps its index) and `Sound::Play(0, 2)`. `TexMan::Get`
  (runtime-tier, only while a live select has pages: state word in KSStageSelect's code and the same group 8 base): group 8 index
  0xAF-0xEE = the icon of 0x40-0x7F, 0x6F-0xAE = the name (0x2F + id); other keys run the layer under it (the `menu.texture`
  adapter). `HelpSetText` (the new wrap): n >= 0x17 on the live select's help object becomes 0x16. A fixed extended stage in the
  block (+0xE8 = 0, +0xE4 from 0x40) sets +0xE8 = 2 (cursor on RANDOM), logged. With no visible extended stage every handler runs
  the layer under it (the route cases below show the game unchanged).
- **Pictures.** `icon` (PNG through aurora's `png::load_png_file`, box-filtered to 48 x 56, GX RGBA8 format 6, the record layout
  of the text service with no palette, in mod RAM owner `runtime:stage-pages`), else the base's icon record (group 8, 0x1A + base);
  `name_picture` (new key, a PNG at its own size up to 512 x 128), else the text service picture of `name` (only while the pause font
  of group 0xB is in guest RAM, retried once per select), else a transparent 4 x 4 record. **Not built:** the help line of an
  extended stage is the blank line (a help picture would need the telop's cached record table, `HelpCreate` 801C4D6C, not traced);
  the text service cannot draw `name` at the stage select on the direct entry (the pause font is not loaded there).
- **Indicator.** `L <  Stages k / n  > R` (the vanilla page counts as 1) in a dark box at x 0.70-0.98, y 0.885-0.935 of the
  picture, drawn over the game's picture into the ImGui foreground list while a select with pages took input in the last 0.2 s
  (hidden with the F10 bar). `stage_pages::Current()` publishes it; mouse-menus' stage select view adds the two arrows as items 22
  / 23 (press-only: L / R), so a click switches pages through the same handler.
- **`visible`** (H4): a stage's `visible = true` is honoured (`registry::Build`; the log says `visible`; the extended record gives
  a visible stage its base's default state, so a stage on fsm_b starts locked). Characters and supports keep the phase note.
- **Test tooling.** `OPGA_INPUT_SCRIPT` takes `+seconds` counted from the script anchor like `OPGA_PAD_SCRIPT`. `OpgaPad::
  SetScriptAnchor` read the clock before starting it when no pad script ran, which gave an anchor of -0.00 s (unset), so anchored
  inputs never ran; it now starts the clock first. The pointer case needs `OPGA_PAD_ISOLATE=0`: under isolation `PAD__Read_HLE`
  skips `InputMapping::Apply` and `input.pad_read`, so mouse-menus' frame count stays 1 and it drives a menu once only.
- **Checks** (2027-01-01, main checkout):
  - translate 7.1 s (one wrap site); build 26.6 s (the first, with the new files and the reconfigure), 12.5 s incremental;
    ctest `-R '^opga_'` 45/45 4.1 s (`opga_stage_pages_tests` new); check-tables 466/466, 0 unlisted, runtime literals 10 1.0 s;
    check-sites 339/339 0.8 s; m1 gate FINISHED 0.9 s; `mods-check` headless 43/43 5.0 s (`stage-pages` new). No translator change,
    so no `dotnet test`.
  - game `stage-pages` (windowed, 47.0 s: three runs with R at +0.5 s / L at +2 s, one pointer run, one without the mod): page 1
    cells `0:0x40/1 1:-1/2`, the rest `-1/4`; captures at +1.5 s: cell 0 mean 253/0/253 (the magenta icon), cell 1 0/49/0 (the green
    icon darkened, locked); the runs within 0.6 of each other; after L every cell of the icon band within 2.7 of the no-mod run; the
    pointer run's click on item 23 (`mouse: CellListView 80FA1CD0 click on item 23`) opens page 1 (cell 0 253/0/253); the indicator
    box differs from the no-mod capture by 53.3.
  - game `stage-pages-pick` (headless, 38.3 s): `A on cell 0 (0x40) of page 1`, `stage_select: result 6, stage 0x40 mode 0`,
    battle parameter +0x10 and StageMan +4 0x40, the loader asks for the base's `stage/fsm_a_0.pac`, `ko:p2@frames=300`.
  - game `stage-pages-locked` (headless, 12.6 s): `A on cell 1 (-1, refused, locked 0x41) of page 1`, no result 6 and no round in
    the 4 s after. Sound 6 is the game's own refusal path (801C9808); the case does not trace it.
  - routes this step touches: `stage-select-entry` 38.2 s, `stage-select-list` 29.9 s (windowed; per-cell 118.1 / 77.5 / 78.5 at
    cells 0 / 4 / 6, others at most 2.1), `hidden-select` 14.6 s (windowed), `stage-reskin` 38.3 s, `fresh-save` 11.1 s (golden
    `ed95981b...`, two runs agree).

### Step 10: random pools, round draws and the Training stage

Goal: RANDOM and VARIOUS draw extended stages, a VARIOUS round change works on them, and Training can be moved to a
mod stage.

- Wraps `stage.random_pool` (`PickStage` `80071848`, `StartNextSeriesGame` `80070308`) and `stage.round_drawn`
  (`800524B0`) of H12; script binding of the pool list.
- `training.stage` filter after `battle_menu.exit_settings` (`801ADA80`; the internal wrap is built here if phase 4
  did not) and the test entry `training` (H14: the Training block of `ApplyExitSettings` written as the settings
  block, result 10, so both root copies are right).
- RQ11: the bag rule of `PickStage` (refill, removal) to mirror in the runtime bag; whether the Tournament's VARIOUS
  path (battle type 1 skipped) reads the same bag.
- Checks:
  - unit: the runtime bag (no repeat until empty, weight with the vanilla bag, a pool list that removes every vanilla
    stage);
  - game `stage-random` (headless, fixture `stage-random`: a pool list keeping only the mod stage):
    `versus:stage_mode=2` plays 0x40 (probe), `ko:p2@frames=300`;
  - game `stage-various` (headless, the same fixture with a second mod stage): `versus:stage_mode=3,wins=2` with
    `ko:p2@frames=300` twice: the second round runs on the other mod stage (probe after the stage change of label 8),
    battle flag 0x800 set;
  - game `stage-training` (headless, fixture `stage-training`: `training.stage` answers the mod stage): `training`
    entry, the probe shows 0x40, Training's CPU and no time limit (parameter words), then the round ended by
    `ko:p2@frames=300` with Training's reset (label 7) logged;
  - identity: without a mod the `training` entry plays stage 0xC and `versus:stage_mode=2` draws only ids below 0x14.
- Fast tier with translate (wrap sites); game cases: the four above, `battle` (Versus route through `PickStage`).

As built (`stage.random_pool`, `stage.round_drawn` and `training.stage` in `mods/points/stage.{h,cpp}` with three `wrap`
rows of `projects/opga/sites.toml` (`PrjRoot::PickStage` 80071848, `Battle::PickNextStage` 800524B0,
`KSBattleMenu::ApplyExitSettings` 801ADA80; check-sites 338 -> 341); the draw in `mods/stage_pool.{h,cpp}`; the stage
catalogue set by `PlanStages` in `mods/boot.cpp`; the `training` entry in `mods/test_entry.{h,cpp}` and
`docs/test-entry.md`; tests `opga_stage_pool_tests` (new) and `opga_mod_points_tests` `StagePool` (harness sites 61-63);
fixtures `runtime/tests/mods/stage-random` (two mods) and `stage-training`; the game cases `stage-random`,
`stage-various`, `stage-training` and `stage-pool-identity` of `tools/mods-check.mjs`):

- **RQ11** (Ghidra `opga`, read-only, through the ghidra-mcp agent). `PickStage` modes 2 and 3 run the same code on
  root +0x1990 (RANDOM) / +0x1998 (VARIOUS): build the open set of ids 0-0x13 (`PrjRecord::GetStageState` 800758FC,
  open = state 0 or 1, `PrjRecord::IsStateOpen` 80076F0C), AND the bag with it and store it (`800719FC`-`80071A04` /
  `80071B44`-`80071B4C`), refill an empty bag with the open set (`80071A14` / `80071B5C`), n = ((rand() >> 3) & 0xFFF) %
  count (`bl 80226D54` at `80071A80` / `80071BC8`, `rlwinm r3,r3,29,20,31`, `divw` / `mullw` / `subf`), take the n-th
  set bit from bit 0 and clear it (`andc` / `stw` `80071B04`-`80071B08`, `80071C40`-`80071C50`). Nothing keeps the last
  stage from coming again right after a refill, and no open stage at all divides by zero. rand 80226D54 is the game's
  one LCG (seed word `0x803F8488` = r13-0x7918, seed * 0x41C64E6D + 0x3039, returns (seed >> 16) & 0x7FFF), shared by
  about 200 callers. `PickStage` has two callers: `BuildBattleParam` 80070BB0 (`bl` at `80070BD0`, entry root +0x70,
  result at entry +0x810; reached from the router's results 6 / 9 / 10 `8006E7EC`, the Adventure `8006EA5C`, the
  Tournament's match child `8006EC08`, the Arena `8006FC68` and `StartNextSeriesGame` `800708D4`) and `PickRoundStage`
  80070B04 (`80070B90`, only when root +0x840 == 3, else 0x14). `Battle::PickNextStage` has one caller, `800A368C` in
  the round task's update 800A2EBC, behind `cmpwi r3,1` (`BattleParam::GetBattleType`, `800A3648`): **the Tournament
  (battle type 4) never draws between rounds; its VARIOUS takes one stage per match from the same bag +0x1998 of the
  same root** (`SetupTournamentBattle` 80070FBC copies block +0x660 / +0x664 to entry +0x7CC / +0x7D0), and the bags
  survive every mode (both setups clear only root +0x70..+0x8B8). The Arena's fights draw RANDOM (ApplyExitSettings
  writes +0xE4 = 0, +0xE8 = 2 for it).
- **The pool** (H12). `stage.random_pool` is `ListPoint<Pool, uint32_t>` (context `mode`, `root`) on a runtime-tier
  handler (`runtime:stage-pool`, always attached: the registries are planned after the freeze). For modes 2 / 3 with a
  subscriber or a visible added stage it builds the list (the open vanilla stages, then the visible open added ones),
  runs the subscribers, resolves every item by its string id (`list:add(id, any)`: an add carries no id of its own;
  any stage with a hook record may be added, hidden ones too; other ids are dropped with a note) and draws with
  `stage_pool::DrawStage`: the game's rule over the game's word and a runtime bag of added ids, refilled together when
  both are empty, n over both (vanilla bits first, then added ids in pool order), one rand() call. Without added stages
  the draw is the game's bit for bit (the unit test runs a copy of the game's code on the same rand sequence: the same
  300 stages and bag words). An empty pool runs the game's own draw (a note). Logged `[mods] stage.random_pool: mode 2
  draws 0x40 (n 0 of 1; pool 0 vanilla 0x00000, 1 added; bag left 0x00000)`. On this branch added stages are still
  hidden (`visible = true` comes with step 9), so a pool holds an added stage only when a script adds it.
- **Not wrapped: `StartNextSeriesGame` 80070308** (H12 named it): its only caller `8006DEC0` (router, series type 5)
  runs it only when root +0x8B4 bit 7 is clear, and `SetupMenuBattle` sets that bit for series types 4 and 5, so no menu
  reaches it (the Boat Race series leftover, vault entities/special-games "Leftovers"). Its `[[unmapped]]` row keeps
  `hook = "stage.random_pool"` as the point a later wrap would serve.
- **`stage.round_drawn`**: after `PickNextStage`'s base the handler sets flag 0x800 of `*(0x803F8590)` +0 when +0x7AC
  holds an id 0x40-0x7F (logged `[mods] stage.round_drawn: 0x41, battle flag 0x800 set`); vanilla ids and 0x14 ("none")
  stay the game's. The round change (label 8) then loads the added stage like any other (`stage-various`).
- **`training.stage`** (H13): `FilterPoint<Training, uint32_t>` (field `vanilla`, 0xC); the handler on
  `ApplyExitSettings` runs after the base only for request 10 with +0xE4 = 0xC and a subscriber, writes the answer into
  the block and into both root copies (+0x8BC, +0x9C0; the root found by `Task::FindByPriority(0x10)` 802587C8 +0x14,
  each copy written only if it holds request 10 and 0xC). An answer with no hook record (not 0-0x21 and no added
  stage) keeps 0xC (a note). Scripts return an id or a string id (a bare name is a stage of the script's mod). Training
  is battle type 0 (series type 3, `BuildBattleParam`'s table `0x8033BA48`); its block (`801ADE90`-`801ADEBC`): +0xCC 1,
  +0xD4 3 (no time limit), +0xD0 1 win, +0x74 1 (P2's CPU level), +0xE4 0xC, +0xE8 0, selected by `cmpwi r31,0xA` at
  `801ADB84` (r31 = `KSTopMenu::GetResult`, stored at block +0).
- **The `training` entry** (H14) writes that block with `TrainingStage(0xC)` (the filter with the handler's check), copies
  it to +0x8BC and +0x9C0 and gives the router result 10. The handler on `ApplyExitSettings` itself runs only on the
  menu route, so it is checked by `opga_mod_points_tests` `StagePool` (request 10 and 6, both root copies, an answer
  without a record), not by a game case. Training's "reset (label 7)" after a KO is not checked: a Training round has
  no end (a deadly hit leaves 1 HP; vault entities/training-mode), so `stage-training` checks `hp taken 0 -> 2399 of
  2400` and no `battle.end` instead.
- **Test entry** (`mods/test_entry.cpp`): the force line ends with `; stage <parameter +0x10> StageMan <+4>`, so the
  second round's stage shows; the Training anchor logs the battle parameter words. The VARIOUS run shows a third draw
  after the deciding round (the game draws a stage no round uses).
- **Checks** (2027-01-01, `programs/Recomp-p5c`, branch `mod-p5-s10` from 2da9a34; no translator change, so no `dotnet
  test`):
  - translate 6.7 s (three wrap sites); build 21.7 s (the first, after two compile errors in a 12.6 s try), then 4-17 s
    incremental; ctest `-R '^opga_'` 45/45 4.5 s (`opga_stage_pool_tests` new, `StagePool` in `opga_mod_points_tests`);
    check-tables 466/466, 0 unlisted 1.2 s; check-sites 341/341 0.8 s; m1 gate FINISHED 0.9 s; `mods-check` headless
    41/41 5.1 s.
  - game `stage-random` 33.3 s: one mode 2 draw `0x40 (n 0 of 1)`, the script's line, StageMan +4 and parameter +0x10
    0x40, the loader asks for `stage/arb_a_0.pac` with 0x40, `battle.end`.
  - game `stage-various` 46.2 s: draws `0x40 (0/2)`, `0x41 (0/1)` (and `0x40 (0/2)` after the deciding round), round
    draw 0x41 with flag 0x800, the KOs on 0x40 / 0x40 in round 0 and 0x41 / 0x41 in round 1, `battle.end`. A first run
    (47.1 s) failed only on the check's count of exactly two draws.
  - game `stage-training` 19.3 s: `training.stage = 0x40`, the block +0xE4=0x40, `type 0x0 stage 0x40 wins 0x1 time 0x0
    p1 0x0 p2 0x1 flags 0x68000001` (no time limit 0x8000000, the refills 0x20000000 / 0x40000000), StageMan +4 0x40,
    the KO leaves 1 HP, no `battle.end`. A first run (19.1 s) read P2's word at +0x7C (P1's).
  - game `stage-pool-identity` 49.9 s (no mod): RANDOM played 0x12 by the game's code (no pool line), Training 0xC.
  - routes this step touches: `stage-select-entry` 37.3 s, `stage-reskin` 38.3 s, `fresh-save` 11.2 s (golden hash).
    `battle` was not run (the speed rule of 2027-01-01 names these three routes; `stage-pool-identity` covers the
    Versus RANDOM draw without a mod).

### Step 11: docs

- `docs/mod-system-design.md`:
  - 17.9 "Phase 5 as built": H1-H14 and what changed while building;
  - pointers from 12.3, 12.1 item 5, A.4 `select.stages`, A.13 and 18.1 (the phase 5 row marked done, with a pointer
    to 17.9);
  - 18.2 "Checks left for implementation": R4b and R4d settled by steps 7 and 6;
  - the "Not built" list: script-spawned gimmicks (H9), stages without a base (H1), `special_game.stage`,
    `stage.enemy_groups` and `enemy_group` content (phase 8, H13).
- README, STATUS and CONTRIBUTING: stage content (`stage.toml` keys, files and derived packs, pages), the tools
  `hsdc.mjs` / `objreg.mjs`, the new test entries and `OPGA_TEST_STAGE_PROBE`.
- Shared vault `@recomp`: a phase 5 entry on `projects/opga.md`; the slot-thunk pattern (callback words of a
  relocated searched table pointing at the thunk pool, no codegen) on its concept page; `obsidian-wiki memory sync
  --vault @recomp`.
- OPGA vault: RQ1-RQ11 filed by their steps; this step checks `index.md`, `log.md` and `hot.md` were synced.
- **The phase tier**, once: build, ctest, `dotnet test` (if the translator changed), check-tables, check-sites, the m1
  gate, every game case phase 5 added plus the stage / battle / stage-select / tables / files / scripts cases it touches
  (`OPGA_MODS_CHECK_ONLY` per case; not `mods-check all`), and `mods-check guard` (plus `guard-stage`: the guard build
  with the step 2 and step 3 fixtures on `versus:stage=0x40`, 0 misses). Credits, cli, controls, m3 and m10 only if a
  step changed what they cover. The whole suite runs once at the end of the mod system work, not per phase.

As built (design `docs/mod-system-design.md` 17.9, the new section, and the fixes of the body the steps contradicted:
12.3's example `stage.toml` (a required `base`, `files.sound` for `extra`, no `[logic]` table), its slot table (slot 8
`stage.collision_update`, the arguments of slots 11-15 and 17 with StageMan in r7 / the last argument, `stage.slot16`),
the `.obj_reg` creation rule (objects are created at stage load; flag 0x80000 does not mean "at round start"), the R4b /
R4d text, A.4 `select.stages`, A.13 (`stage.collision_update`, `stage.gimmick`'s providers, the two switches' swaps:
battle parameter +0x10 for the light colour, StageMan +4 for the damage-ignore case), 12.1 item 5, 18.1 (phase 5 done)
and 18.2 (R4b and R4d settled); `README.md` (the stage content, the tools, the test switches and entries, the tiers),
`STATUS.md` (the phase 5 section, "Next: phase 6"), `CONTRIBUTING.md` (the stage code and its checks, the phase tier);
`tools/mods-check.mjs` gets the `guard-stage` case):

- **Not in this step:** the shared vault's phase 5 entry on `projects/opga.md` and the slot-thunk pattern are filed by
  the orchestrator, not by this step's worker; the OPGA vault pages of RQ1-RQ11 were filed by their steps.
- **The phase tier** (2027-01-01, main checkout, after the docs commit; the user's rule: no whole-suite run per phase,
  only what phase 5 touched). Not run: credits, cli, controls, m3 and m10 (phase 5 changed nothing they cover) and
  `mods-check all`.

| Check | What | Result | Time |
|--|--|--|--|
| `dotnet test translator/Translator.sln` | the translator tests phase 5 touched (`TablesFlagsTests`, `TablesManifestTests`) | 921/921 | 22.2 s |
| translate, build | `tools/build.ps1 -Stage translate`, `build/all.ps1 build` | exit 0; ninja: no work to do (the tree's generated code and build were current) | 8.6 s + 0.3 s |
| ctest | `ctest --test-dir build/native -R '^opga_'` | 46/46 | 4.1 s |
| check-tables | `node tools/check-tables.mjs` | 466/466 (81 tables, 68 relocated, 180 quirks), 0 unlisted, runtime literals 10 (9 vanilla, 1 moved, 0 open), region +0xF33A0 | 1.0 s |
| check-sites, m1 gate | `node tools/check-sites.mjs`, `node tools/m1-gate.mjs` | 342/342 (226 platform, 116 wrap); FINISHED | 0.9 s, 0.9 s |
| `mods-check` headless | every headless case (`stages`, `hsdc`, `objreg`, `stage-pages` among them) | 43/43 | 5.1 s |
| game cases phase 5 added (headless) | `stage-base` 76.7, `stage-base-drm` 38.3, `stage-reskin` 38.5, `stage-collision` 74.5, `stage-script` 38.4, `stage-script-vanilla` 59.0, `stage-slots-identity` 0.5, `stage-hazard` 69.4, `stage-gimmick` 54.4, `stage-gimmick-new` 38.4, `stage-random` 33.4, `stage-various` 47.3, `stage-training` 19.3, `stage-pool-identity` 50.0, `stage-select-entry` 37.5, `stage-pages-pick` 39.0, `stage-pages-locked` 12.9 | 17/17 pass | 728 s |
| game cases phase 5 added (windowed, under the lock) | `stage-reskin-look` 71.2 / 70.3, `stage-select-list` 40.1, `stage-pages` 52.6 | 3/3 pass; `stage-reskin-look` failed once (magenta 245,336 / 248,813 / 327,817: arb_a's sand swirl crossed the floor box at the capture in two runs; the reskin drew in all three) and passed on the rerun (323,953 / 327,151 / 325,677, 0 on 0xA): a capture-timing flake, not a regression | 234 s |
| cases of the areas phase 5 touched | headless: `battle` 68.6, `table-relocated` 5.7, `table-relocated-battle` 44.3, `table-registry` 1.7, `registry-probe` 9.0, `quirk-edit` 11.3, `archive` 29.9, `fresh-save` 11.4 (the golden hash), `record-crew` 6.9, `scripts-api` 22.9; windowed: `hidden-select` 15.9, `quirk-chart` 44.9, `pause-item` 73.9, `pack` 44.0, `scripts-menu` 98.1 | 15/15 pass | 489 s |
| the guard build | `tools/build.ps1 -TableGuard -Stage translate` / `configure` / `compile` | exit 0 | 7.9 s + 2.0 s + 97.6 s |
| `mods-check guard` (windowed, under the lock) | `guard-fresh-save` 10.1, `guard-registry` 229.0, `guard-battle` 242.2, `guard-stage` 68.2 (docks 0x40 with `stage/x40_0.pac`, arena 0x42 with 7 slot thunks) | 5/5 pass, 0 guard misses in every run; `build/guard/native/UserData` untouched | 550 s |

The developer's memory card (`build/native/UserData/USA/Card A`, 24,640 bytes, sha256 `ffdfb4d8...`) is unchanged.

## Uncertainties

- RQ1 may find more `this`-relative stage tests than the five known; each is one quirk row, but a test inside a
  stage's own slot function that compares against its own id (as `StageBrt::Load` does) is only reached when that
  stage is a base, so the rows cover bases, not new behaviour.
- A derived pack depends on phase 2's pack entry edits reaching every entry type of a stage pack (models, textures,
  `.obj_reg`, `.obj_typ`, `_hit.hsd`, `_reac.bin`). An entry type the pack editor cannot write falls back to a whole
  pack, built offline.
- The preview loads by code through the game's own task; if `BUFF/stage/x40.pac` does not resolve case-insensitively
  through the composed archive, the canonical name is written in the case the game uses.
- Slot providers run per frame (Update, Draw) and per query (ground, line: several per body per frame). A script on
  a query slot is slower than C++; no budget is set (memory and speed on PC are not limits), but the `stage-hazard`
  case logs the frame time for the record.
- R4b / R4d may show fields R4 / R4a did not trace that matter at run time. The tools then copy more from the base
  file and the vault page lists the field.

## Decisions taken (2027-01-01)

Taken by the planning worker because the design or phase 4 already points the way (standing rule: phases run back to
back without asking). Any can be reopened.

1. **Canonical names for extended stage files** (H2), over writing the mod's own paths into the rows: the slots are
   fixed 0x20-byte strings and the code 9 bytes, so a free path could not fit or could collide; the design's
   `files` keys stay free paths in the mod.
2. **A base is required** (H1): the 18 slots of a base are the only working Load / Init a stage can have today; a
   stage with all-new logic needs a stage-work allocator in mod code, not in this phase's scope.
3. **Missed stage tests as quirk rows** (H5), the same mechanism phase 4 proved, rather than wraps of
   `Stage::Update`: it keeps the no-mod code path byte-identical in behaviour and needs no new hook.
4. **Base-id scope for `stage.light_color` / `stage.damage_ignore`** (H6): the design's `no_mod` text ("an extended
   stage takes the provider of its base stage") asks for exactly that.
5. **Slot thunks in the relocated record** (H7), not a wrap of the copy into StageMan: the record is already a
   runtime-filled copy (phase 4), and every slot call reads StageMan's copy of it (fact above), so no site is needed.
6. **Slots 6-8 not bound for scripts** (H8): they are HitStage's allocator and destroy callbacks; a script has nothing
   to decide there, and a wrong answer corrupts collision memory.
7. **Gimmicks placed by data only** (H9): script spawning needs a runtime-built object record and `StageObj::Create`
   traced further than R4a did; it stays design, listed in 17.9.
8. **`extra` renamed `sound`** (H3): the `_9.pac` is the stage's sound bank only.
9. **Node tools** (H10): `tools/` is Node only; ports are checked byte for byte against the Python results.
10. **`special_game.stage` and `stage.enemy_groups` to phase 8** (H13): they need special-game battles to be tested;
    phase 5 stores the spawn points they will read.
11. **`training.stage` in phase 5** (H13): it is a stage hook of A.13 and needs only a direct entry.
12. **Steps split** to fit one worker each: the design's one "stages" phase becomes 11 steps, the tools and their R4b /
    R4d checks in steps of their own.

## Open questions (with recommendations)

None that needs the user. The choices above follow the design, phase 4 and the standing rules; each has its reason in
"Decisions taken" and can be reopened.
