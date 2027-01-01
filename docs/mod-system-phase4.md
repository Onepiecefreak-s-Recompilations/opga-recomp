# Mod system phase 4: saves and ids

Status: complete (2027-01-01). Commits: `0354c9f` (plan), `a2a34ef` (step 1, `tables.toml` as translator input and
check-tables), `70e1763` (step 2, table relocation), `7cbac3f` + `510145a` (step 3, registries and the id map; G11
as built), `e03fd3a` + `4bf0ebe` (step 4, widened bounds and quirk flags), `d3a60b9` + `04ea610` (step 5, the
extended record and the mod save store), `449f512` (step 6, sanitising, load repair and gci-check), `0a8bd31` (step
7, table patches on registry ids), `0673fa2` merged in `04182fc` (the direct test entry, P157), `71b7448` (per-run
temp folders for the unit tests, P158), then the step 8 docs commit. As built: design `docs/mod-system-design.md`
17.8; each step's "As built" note below. Started after phase 3 completed (design 17.7). The open questions at the end
are settled with their recommendations (the user asked that the phases run back to back); see "Decisions taken".

Phase 4 of `docs/mod-system-design.md` 18.1 adds the following on branch `feature/mod-system`, one commit per verified
step, on top of phase 3:

- `projects/opga/tables.toml` as a real translator input, with a check of the map against the code (design 8.3
  "Matching rule");
- table relocation: the instructions that form a table address point at a copy in mod RAM (8.3 "The relocation map",
  "Address forms", "Emitted code");
- registries with namespaced string ids and extended numeric ids, and a persisted id map (8.1, 8.2);
- widened bounds and quirk flags (8.3 "widens each bound", "turns each quirk into data");
- the extended record, i.e. the `record.route` and `record.mirror` wraps (8.3 "The save record is the exception",
  A.17);
- the mod save store under `USA/ModSaves`, with extended costumes' owned state as store fields (13, 12.2.8 "Saves");
- sanitising and load-time repair, so the memory card stays a valid vanilla card (13);
- phase 2 table patches on registry ids.

R5 is settled (18.2). Nothing in phase 4 makes new content playable. Fighters, stages, supports and costumes become
playable through the `[[unmapped]]` hooks of phases 5-9. Phase 4 builds the id machinery under them and proves it with
hidden test entries.

Memory rule (user decision; phase 3 F15). This is a PC recompilation with no memory limit. Copies live in mod RAM only
because translated code must be able to address them. There are no budgets, no fitting and no headroom checks. The
copies take about 0.95 MiB of the 8 MiB (sum of `capacity x stride` over the 67 relocated tables); that figure is for
information only.

## Decisions (where this plan narrows or fixes the design)

- **G1. The map is opt-in per build, and inert without it.** `recomp.yml` gets `runtime.tables:
  projects/opga/tables.toml`.
  - Without that key, or with `--no-tables`, the translator emits byte-identical code to the step-1 tree. That is the
    check that the codegen change does nothing on its own.
  - With the key, codegen differs at every site. So identity with no mods is proven by behaviour (G12), not by bytes.
- **G2. Format frozen in step 1.** `tables.toml` grew fields beyond the 8.3 example: `anchors`, `relocate` / `readers`,
  `[[limit]]`, `[[record_field]]`, the quirk tests `range` / `split` / `encoding` / `arith`, `ranges`, `branch`,
  `span`, `lo` / `hi`, `step_bytes` / `row_bytes`, `form`, `over` / `body`.
  - The header comment becomes the format spec, and the "DRAFT / not read by the translator" lines go.
  - An unknown key, or a key that is not valid for the row kind, fails the build.
  - The header gets `[format] version = 1`.
- **G3. A new `fill` field on `[[table]]`** (the map has no field for this yet; 14 rows say "searched" only in
  comments). Values:
  - `id` (default): rows by id, gap rules of 8.3 R5m;
  - `searched`: vanilla rows, then extended rows, then the terminator moved behind them (hook records `0x8032A0F0`,
    enemy-health pairs, own supports `0x802EF140`, `0x8030E6B8`);
  - `order`: dense; extended entries are appended by their system hook, so phase 4 copies the vanilla rows only;
  - `zero`: a BSS table the game clears itself (`texman.slots`).
- **G4. One tables region at a fixed base.** The translator lays out every copy, and the registry words and flag
  tables (G7, G8), from `0x81800000`, 32-byte aligned. It writes `generated/.../tables_layout.{h,cpp}` with the base,
  size, copy addresses, flag and word indexes, and the vanilla flag sets.
  - The runtime arena (`mods::modram`) reserves that range under the owner `runtime:tables` before any `Allocate`, so
    the bundled blocks move up. They are reached through `BlockBase()`; only the phase-3 check expectations change.
  - `check-tables` compares the region with `mod_ram.h` (inside the arena, clear of the thunk pool), the way
    `check-sites` checks `[thunks]`.
- **G5. Relocation happens in the emitter, keyed by the guest address of the completing instruction.** The fold of
  `BuildKnownUIntConstants` gives the value `v`. A site whose value does not fold, or folds outside its table's
  `[address, address + rows * stride)`, fails the build. The forms:
  - `addi` / `subi` / `ori` sites emit `rD = copy + (v - address)`;
  - D-form loads and stores take that constant as their effective address;
  - SDA sites: `v` = `sda_base` / `sda2_base` + offset, since r13 / r2 do not fold;
  - `addic` / `addic.`: CA comes from the original operands and is unchanged; the result and CR0 come from the new
    value;
  - `end_sites` become `copy + limit * stride`, with the limit read from the key's word.
  - The `lis` is never touched (8.3).

  Inlined copies of a leaf are rewritten wherever they land, if the lifted IR keeps the origin address (TQ1).
- **G6. Fill before the patches.** `SystemBridge::Initialize` runs, in this order:
  1. `InitializeDataSections`;
  2. `mods::tables::FillCopies()`: vanilla rows, gap rows, extended rows and terminators, plus `data_refs` (none
     today, built and tested anyway);
  3. `ApplyTablePatches()`;
  4. the static constructors.

  A schema whose `location` lies inside a relocated table resolves to the copy (patches and `OPGA_TEST_TABLE_PROBE`).
  The vanilla table stays in place and unchanged.
- **G7. One limit word per `[[bound]]` row, not per key.** The runtime writes each word before the first guest
  instruction:
  - `ids` / `read`, `entries` / `order`, `entries` / `read`: highest id + 1, or the entry count (R5m, R5r);
  - `entries` / `write`, `ids` / `write`: the vanilla value until the side-block hook of that row's phase lands; that
    phase then flips the row's word without retranslating;
  - `fixed`: never rewritten (left as the immediate);
  - `split`: a quirk (G8);
  - `texman.slots` `step_bytes` (`802CC454`): widens with the copy (11 steps, 264 words, R5w).
- **G8. Flags are byte tables in the tables region, read inline.**
  - `flag(id)` emits `id < 256 ? mem8[flags + f * 256 + id] : 0`. That gives 0 for the AI-status argument of
    `part_bit_query` (8.1). A value flag (`duck_race_mount:4`) is its own row.
  - `mask` quirks emit `mask_bits(id)`: `1 << id` for ids below 0x20 (unchanged), and the per-`at` OR word for
    extended ids. So **a mask flag of a vanilla entry cannot be edited** (`default_hidden`, `default_locked`,
    `variant_e_*`, `no_treasure_unlock_3`); an edit is a report warning.
  - `encoding` rows are never rewritten.
- **G9. The translator proves each quirk before it rewrites it.** For each kind, it checks:
  - `eq`: the immediate is `vanilla_id` and the CR field feeds only `beq` / `bne` (else the build fails, 8.3);
  - `tree` / `split` / `range` / `arith`: it simulates the compare-and-branch span for ids 0-0xFF, takes the two exits
    as the true and false targets, and requires the true set to equal `vanilla_id` (or `ranges` / `lo`-`hi`);
  - `mask`: `at` is an `slw` of 1.

  No hand-written branch targets are needed.
- **G10. Registries in phase 4.** Each registry gets its vanilla entries:
  - `character` (24, the codes of `0x802EF490`), `stage` (42, `0x802EF790`), `support` (54, `0x802EF508` codes),
    `special_game`, `belonging`, `enemy_group` (99, numeric names);
  - from embedded TOML under `runtime/src/mods/registries/`, which replaces `schemas/ids.toml` as the one namespace
    source (step 7), checked against `main.dol` by the tests as phase 2 did.

  Mods may **add** to `character`, `stage` and `support` (the ids of 8.2), and **edit** any vanilla entry's flags.
  - Added entries are forced `visible = false`, with a report note, until their system's phase.
  - Any field other than `id`, `base`, `save_fallback`, `visible` and `[flags]` is a warning naming the phase that
    reads it.
  - Files: `content/characters/<name>/character.toml` (`[character]`), `content/characters/<name>.toml` with
    `edit = "vanilla:<code>"` (8.1, 12.2), and the same for `stages/` and `supports/`.
- **G11. Id allocation and the id map.**
  - Ids are fixed at boot, before `FillCopies`. The authoritative map is installation-wide: `USA/ModSaves/ids.toml`
    (`"<mod>:<name>" = 0x20`). Ids cannot be per save file, because the tables are filled before the card is read.
  - A known string id keeps its id. A new one takes the lowest free id of its range in load order (characters
    0x20-0x3F, then 0x60-0x7F; stages and supports 0x40-0x7F).
  - A removed mod's ids stay reserved (tombstones), so re-adding it restores them.
  - Ids are never reused (as built in step 3, narrower than the first draft's "oldest tombstone reused"): when a
    range is exhausted, the new entry is refused with an error that counts the reserved ids. Deleting a line from
    `ids.toml` frees that id.
  - `--mods-check` plans ids without writing the map.
- **G12. Behaviour identity is checked against a golden fresh save.** Step 1 records, with the pre-relocation build,
  the hash of the record bytes of the save that quick-start creates on a fresh test card: GCI offset `0x2090`, 0x23F0
  bytes, with play time +0x21A8 masked. Every later no-mod run must give the same hash (vault entities/save-record "On
  the memory card", entities/memory-card-dialogs: quick start's "no file" path creates and writes the save at boot).
  Only the hash is committed, never game bytes. A field found to vary between runs is masked and named.
- **G13. The extended record is the base body on a rebased pointer.** For an extended index, a `record.route` wrap:
  1. stores into `*(r13-0x77B0)` a base `B` such that `B + off + stride * id` is the extended row of that array;
  2. runs the base body;
  3. restores the word.

  Details:
  - The blocks are one per guest record plus its compare copy (8.3), picked by comparing the word with root
    +0x1A28 / +0x1A2C.
  - Accessors that touch two arrays (`CopyCharaTreasureData` `80075C8C`) or hand out pointers (`GetCharaSlot`,
    `GetAdventureSave`, `GetRankingTable`) get C++ handlers. Which ones is settled by RQ2 / RQ3.
  - The 21 `record.route` entries of `tables.toml` name ranges. Step 5 enumerates one wrap per accessor function from
    `MAP.txt`.
- **G14. The store.**
  - Files:
    - `USA/ModSaves/Card A/<gci stem>/` (the stem from aurora `gci_filename`, e.g. `AF-GOQE-ONE PIECE_GRAND ADVENTURE`);
    - `store.toml` (format 1, the card stamp: GANB sum and size word of the card copy it belongs to);
    - `ids.toml` (a snapshot of the map at writing);
    - one `<mod-id>.toml` per mod: extended record rows by string id, sanitised fields with their real value, costume
      owned bits by costume string id, the mod's own `opga.save` keys (Q5).
  - Nothing is written into `Card A/`, which stays a plain GCI folder that Dolphin and real hardware tools read.
  - TOML, not the design's JSON (Q1).
  - Atomic writes: `.tmp` then rename, `store.toml` last.
  - A snapshot is taken when the sanitiser runs (the moment the card copy is made) and committed when that task's
    `CARDWrite` succeeds. A failed task drops it.
  - `Card B` is read-only: slot B is never saved (vault entities/memory-card-dialogs "Slot B: there are no save
    texts"; RQ5).
- **G15. Sanitising follows design 13 exactly.**
  - A post hook on `CreateSaveBuffer` `80076554` rewrites the five `[[record_field]]` rows in the buffer only. An
    extended value becomes the entry's `save_fallback` (vanilla), or the field's empty value (`0x19` crew, `0x37`
    supports).
  - `record.loaded` (`8007621C`, `800763B8`) writes the real value back where the field still holds the fallback the
    store expects.
  - Load repair: a record field holding a value outside the vanilla range, from a hand-edited or foreign card, becomes
    the field's empty value or `vanilla:luf` for fields without one, and is logged as repaired.
  - If the store's card stamp does not match the loaded card, the card was written elsewhere: the per-field rule
    still applies, the extended record still loads, and the report notes it.
- **G16. No extended notices yet.** `OnUnlock` `80076F2C` gets a guard wrap: an extended id queues no bit (n = id + base
  is unbounded and would set another notice's bit, R5q) and logs once. The provider `record.unlock_notice` comes with
  phase 6.
- **G17. The developer guard is a build variant.** The translator option `--table-guard`, set by
  `build/all.ps1 -TableGuard` into `build/guard`, emits the 8.3 range tests on every load and store that does not
  fold. A hit logs once with the instruction and target address; a hit in a `writable` table, or in a gap row of a
  table whose neighbour is mutable, is fatal. Release builds stay unguarded. Only the `guard` check runs this variant
  (Q2).

## Steps

Each step ends with:

- `build/all.ps1 build`;
- ctest through `build/all.ps1`;
- `dotnet test` when the translator changed;
- its own check;
- the regression set (check-sites, mods-check all, credits, cli-check, m1/m3/m10 gates);
- one commit;
- one ledger point (`node .claude/hooks/opga-loop.mjs done`), verified by opga-verifier.

Game runs use `OPGA_TEST_USER_DATA_DIR` roots under `build/mods-check-tmp/` with fresh test cards, never
`build/native/UserData`. Routes go into `tools/mods-check.mjs`. Nothing moves, renames, reads into a test or writes
the user's dev memory card. Card writes happen only inside the test root.

Ghidra work is read-only in project `opga` (through the ghidra-mcp agent); answers are filed in the vault by the step
that asks. RQ = Ghidra question, TQ = a question about the translator's or runtime's own code. These are small per-step
lookups, not a restart of the closed research loop.

### Step 1: `tables.toml` as translator input and `check-tables`

- `Translator.Core/Tables/TablesManifest.cs` parses the frozen format (G2, G3) and adds `fill`. `TablesChecker.cs`
  holds the checks, and `tools/check-tables.mjs` (with `check-tables` in `Translator.Cli`) prints a JSON summary like
  `check-sites`.
- The checks:
  - rows: each `at` / site / anchor is an instruction inside a `MAP.txt` function, and each `[[unmapped]]` `entry` is a
    function start;
  - instructions: each `[[bound]]` holds its `vanilla` immediate in a `cmpwi` / `cmplwi` / `li` / `addi`; each
    `[[limit]]` holds its immediate;
  - quirks: proven per G9;
  - the matching rule (8.3): every folded constant and effective address inside a mapped table's range at an
    instruction outside `sites` / `anchors` / `readers` fails, and one equal to a table end is a warning;
  - `--table-audit` prints those as rows ready for `tables.toml`.
- Runtime source scan: hex literals inside a mapped range in `runtime/src` (HLE that reads a game table directly) are
  listed. Each must move to `mods::tables::Address(name, row)` in step 2 or be marked as reading vanilla on purpose.
- The golden fresh save of G12, recorded with this build. New game case `fresh-save` in `tools/mods-check.mjs`, also
  used by steps 2-6.
- Unit tests (`TablesManifestTests`, `TablesCheckerTests`):
  - every row kind and field, bad keys and kinds;
  - fold matching on small synthetic functions (pair, D-form, SDA r2 and r13, `addic.`, shared `lis`, anchor, end
    constant);
  - G9 on a synthetic tree, split, range and arith span, and a mismatch.
- Check: `node tools/check-tables.mjs` exits 0. It prints the counts: 80 tables (67 relocated, 13 `relocate = false`),
  65 bounds, 138 quirks, 118 unmapped, 15 limits, 5 record fields, the site total, and 0 unlisted constants.
  - Any row the check refuses is re-read in Ghidra (RQ1). The fix goes into `tables.toml` and its vault page.
  - The rows R5ab could not fold (`801260A0`, `8015DF68`, `8016CEDC`) are settled here.
- RQ1: each refused or non-folding row (expected few: R5j's `audit_sites.py` already ran the same scan) is
  classified as site, anchor, `[[unmapped]]` or not an id site. Results go to references/character-ids,
  entities/stage-select and the other pages the row cites.

As built (`translator/src/Translator.Core/Tables/TablesManifest.cs`, `GuestCode.cs`, `GuestWords.cs`, `GuestProofs.cs`,
`TablesChecker.cs`; `FunctionTranslator.BuildLinearIrForAnalysis`; `check-tables` in `Translator.Cli`;
`tools/check-tables.mjs`; tests `TablesManifestTests`, `TablesCheckerTests`; `recomp.yml` `runtime.tables`; the
`fresh-save` case of `tools/mods-check.mjs`):

- **Format 1.** The header of `projects/opga/tables.toml` is the format reference; `[format] version = 1`. The parser
  reuses the strict TOML subset reader of `sites.toml` and refuses an unknown key, a key the row kind or the quirk's
  test does not take, a wrong type or value, a missing field, a duplicate table / record field name or bound address,
  with the line. `translate-recursive` parses the file when `runtime.tables` is set (a bad row fails the translation)
  and emits nothing from it: the generated tree is unchanged. `Serialize` writes a canonical text that parses back to
  the same rows.
- **Fields added while freezing.** `fill` (G3). `[[limit]] word`: Password::Decode `8007CB78` compares two registers,
  the limit being a stack copy of the data word `0x802F051C`; the check reads the word from the DOL. A tree's `flag`
  may be `a|b` (one flag per exit). The `fill` values given: `searched` for `character.own_supports`, `stage.hooks`,
  `support.enemy_health`, `support.object_type` (G3's four) and `item.type_records` (records looked up by their type
  field, copied by count); `order` for the two select grids, `character.treasure_order`, `stage.select_order`,
  `special_game.order`, `character.unread_order`, `character.roster_order`; `zero` for `texman.slots`; every other
  relocated table `id`.
- **The fold.** `GuestFoldIndex` lifts every `MAP.txt` function (9,599) with the translator's own front end (no leaf
  inlining), converts it to SSA and folds like `BuildKnownUIntConstants`, with two differences: r13 / r2 used before
  any write are the SDA bases, and a call ends r0 and r3-r12 (the emitter's fold carries them across calls, because
  the lifted `IrCall` defines no register; a fold that survives here also folds there, with the same value). Each
  guest instruction's IR precedes its `IrTracePpc`, so a fold belongs to the next trace. A value is a `Value` (add /
  sub / or into a GPR) or an `EffectiveAddress` (load / store); `lis` / `li` results are not listed (the `lis` is never
  touched). The whole check takes about a second.
- **The matching rule.** A fold inside a table is accepted when the table lists the instruction (site, anchor, end
  site), when it is a load or store inside a `reader` function of a `relocate = false` table, or when it steps from a
  register that already points into the table or up to 0x10 below it (a site's register, the base - 4 of an `lwzu`
  loop). Everything else is `unlisted` and fails. A value equal to a table's end, in no table, at an instruction that
  is not an end site, is an `end_constants` warning (54: the start of the next object or string, reviewed in R5).
- **The proofs (G9).** `eq`: the compare holds `vanilla_id` and a path walk from it finds only `beq` / `bne` readers
  of its CR field until the field is written again (a call ends a volatile field's paths). `tree`: a small Gekko
  interpreter runs the span for ids 0-0xFF (and around the ids above 0xFF, the `object_type` trees); an exit that is
  an unconditional `b` is its target; the ids outside `vanilla_id` must share one exit and the others must be exactly
  `vanilla_id`; a single flag needs a single true exit. A call inside the span is refused, except a second call of the
  getter that produced the id right before the span (the eight `support_actor` trees call `GetObjType` `800C9260`
  before each compare). `split` / `range`: the same run from the compare to its first branch on its field. `arith`:
  the straight line after the `subfic` must leave a register that is 1 exactly for `vanilla_id` (or for every other
  id). `mask`: an `slw` of a known 1, and an `and.` / `andi.` / `andis.` / `rlwinm` of its result with `mask` in the
  next 16 instructions (the `and` operand's value from the fold), `mask` = the bits of `vanilla_id`.
- **Rows fixed (RQ1, Ghidra project `opga` read-only).** Nothing was reclassified as `[[unmapped]]`; every change is a
  row shape:
  - `[[limit]]` `0x203C` held three values: split into `0x203C` (`801258D0`), `0x203D` (`801258D8`) and `0x203E` (the
    four `li r4`).
  - The `eq` rows `800992A4` / `800997FC` (`vanilla_id = [8, 9]`) are two compares, each after its own `GetStageId`
    call: four `eq` rows, `800992B0` and `80099808` the compares with 9.
  - Tree `8011DD18`: only 0x28 takes its own path (`8011DD30`); the compare with 0x21 branches to the default, so the
    row is `as:0x28`, `vanilla_id = [0x28]`. Tree `800B6530`: 5 leaves like every other id, so `vanilla_id = [4]`.
  - Tree spans that stopped before their last branch: `8004FDE4` (to `8004FE08`), `80006BF4` (to `80006C08`),
    `8001EAFC` (to `8001EB10`). Tree `801E2930` has two true exits: flag `as:0x1D-0x1E|as:0x1F-0x20`.
  - Sites and anchors that fold outside their table: the 13 base anchors (`0x80314670`) of `captain.area_order` and
    `801799C8` of `captain.joins` are `character.unread_order`'s; the `address - 4` bases of the `lwzu` copies
    (`80179EE0` in `captain.joins`, `80177BCC`, `80177C20`, `801764A0` / `801764AC`) are not sites of their in-place
    tables (their steps are relative); `80161BB4` (`0x80311980`) is in no table.
  - The rows R5ab could not fold fold in the translator's SSA: `801260A0` (the `item.hit_types` end site, through
    `or r5,r4,r4`), `8015DF68` (`addi r3,r31,0`, a step from the anchor `8015DF5C`) and `8016CEDC`.
  - A `[[table]] no_mod` key became a comment.
- **Result.** `node tools/check-tables.mjs`: 80 tables (67 relocated, 13 in place), 65 bounds, 140 quirks, 118
  unmapped, 17 limits, 5 record fields, 294 sites, 36 anchors, 1 end site; 425 rows ok, 0 bad, 0 unlisted; 69 warnings
  (54 end constants, 14 quirk rows that share an instruction with another, the site `80178310` listed by both
  `stage.unlock_events` and the in-place `campaign.stage_unlocks`).
- **Runtime literals.** Eight hex literals in `runtime/src` lie inside a mapped table: `0x803E3248` (`texman.slots`)
  in `hle/opga/menu_pictures.cpp`, `mods/bundled/adventure-autosave.cpp`, `mods/bundled/mouse-menus.cpp`,
  `mods/points/menu.h`; `0x803FD1F8` (`card.set_count`) in `mods/bundled/mouse-menus.cpp`; `0x802EE1B0`
  (`stage.music`) in `mods/points/stage.h`; `0x80344090` in `hle/gx/gx_internal.h` and `0x803434E0` in
  `hle/storage/dvd.cpp` fall inside `item.hit_types` by value only (upstream constants, not game-table reads)
  ^[inferred]. Step 2 moves each to `mods::tables::Address` or marks its line `tables: vanilla`.
- **Not in step 1.** The region check against `mod_ram.h` (G4) needs the layout, which step 2 emits. The fold does not
  see leaf-inlined copies (TQ1, step 2).
- **The golden fresh save (G12).** `node tools/mods-check.mjs game` with `OPGA_MODS_CHECK_ONLY=fresh-save` (also in
  `all`): two runs, each on a root of its own under `build/mods-check-tmp` with no card, no mods, quick-start's
  `auto_load_save` on, headless, ending 3 s after "quick start: new save written". The record bytes (GCI `0x2090`,
  0x23F0 bytes) with +0x21A8 (total play time) zeroed hash to
  `ed95981b933286532646574838bad2c12269d4838b7890a445e2497d54fcc802` (`FRESH_SAVE_GOLDEN` in `tools/mods-check.mjs`,
  used by steps 2-6 through `freshSaveHash`). Two pairs of runs wrote the same record, play time 0 in all four; between
  two runs only the GCI header's modification time (file `0x28`-`0x2B`; seen `0x2A`-`0x2B` and `0x2B`) and the seconds
  of comment 2's date (`0x71`-`0x72`) differed, both outside the record. The mask stays for a slower save.

### Step 2: table relocation

- Translator: the G5 rewrite in `CxxLinearCodeGenerator.EmitInstruction.cs` (per site address), the tables layout
  emitter (G4), and `--no-tables` / `--table-guard` (G1, G17).
- Runtime:
  - `mods/tables_layout` (generated): addresses;
  - `mods::tables::FillCopies` (G3, G6);
  - `Address(name, row)`;
  - the region reservation in `mod_ram`;
  - schema locations and `OPGA_TEST_TABLE_PROBE` on copies. Probe syntax grows: `table:<name>[:<row>]` reads a copy,
    `vanilla:<name>[:<row>]` the original.

  The literals found by step 1's source scan move to `Address`.
- Report: a "Tables" section with name, copy address, rows, capacity, fill and owner; the region's size.
- TQ1: inlined candidates (`FunctionTranslator.cs:532`) keep `Origin.Address`. If they do not, the rewrite moves to
  IR collection (`FunctionTranslator.cs:300-304`), as design 8.3 "Emitted code" says.
- Unit tests:
  - translator emission per form, a stale-map refusal, `--no-tables` emitting no difference;
  - runtime (`opga_tables_relocation_tests`): fill per `fill` kind with gap rules (rows 0x18-0x1F = vanilla past-end
    bytes; between id blocks = row 0; searched terminator moved); a `data_refs` rewrite on a fake DOL; a schema
    resolving to its copy.
- Checks:
  - **Inert:** translating with `--no-tables` gives a generated tree byte-identical to step 1's (the sites digest file
    excepted). With tables, the changed files are only those holding a site's function or one of its inlined copies,
    and the count is printed.
  - **Identity** (`fresh-save`, no mods): the golden hash matches; the title capture matches; `OPGA_TEST_TABLE_PROBE`
    shows every copy's rows 0..rows-1 equal to the vanilla table.
  - **Live** (`table-relocated`): phase 2's `character.start_stats` fixture patches Luffy's level. The quick-start
    save's GCI holds the patched level at `0x2090 + 0xD08 + 0xC`, so `InitDefaults` read the copy through site
    `80076648`, while the `vanilla:` probe still shows the vanilla byte. The stage-music patch plays on the phase-3
    battle route (AX trace, file `0x80BF`).
  - **Guard** (`guard`, `build/guard`): boot, title, a Versus battle and a pause menu log 0 missed sites. Any hit is
    fixed in `tables.toml` before the commit.

As built (`translator/src/Translator.Core/Tables/TablesLayout.cs`; `TranslationOptions.TableRelocation` / `TableGuard`
and `FunctionTranslator.BuildLinearIr`; `CxxLinearCodeGenerator` guard emission; `translate-recursive --no-tables /
--table-guard`, `emit-build-shards --tables-layout`; `runtime/include/mods/tables_layout.h`,
`runtime/src/mods/tables_relocation.cpp`, `runtime/include/guest_abi/table_guard.h`; `mods::FillTableCopies`;
`modram::ReserveTables`; `tools/build.ps1 -NoTables / -TableGuard`; the `table-relocated` and `guard` cases of
`tools/mods-check.mjs`; tests `TableRelocationTests`, `opga_tables_relocation_tests`):

- **Where the rewrite lives (TQ1).** Not in the emitter: where `BuildLinearIr` collects the lifted instructions by
  address (design 8.3 "Emitted code"). Leaf-inline candidates are decoded by the same `BuildLinearIr`, so an inlined
  copy is rewritten wherever it lands, and discovery, boundary repairs and the canonical graph the emission lowers all
  see the same instruction. The option is set by `WithProjectFrontEndPolicy`; `check-tables`' fold (its own translator,
  no relocation) still sees the vanilla code.
- **The value of a site** comes from `GuestFoldIndex` over the `MAP.txt` functions that hold a site or end site (the fold
  `check-tables` uses; a fold that survives it survives the emitter's). A site that does not fold, folds outside its
  table or folds to two values fails the translation with the list. Forms: the last write of the folded register in the
  instruction becomes `rD = copy + (v - address)` (`addi` / `subi` / `ori` / `add` / `mr` / `addic`: `addic`'s carry
  is a separate call on the original operands, so it stays; a record form's CR0 reads the new value); a load or store
  reads a temporary `<reg>_ea` that holds the constant (the lifter's own `r0`-base pattern); an end site becomes
  `copy + rows * stride` (the vanilla limit: the key's word comes with step 4). The `lis` stays. Every rewritten
  instruction leads with a comment `// tables: <table> <reg|ea|end> 0x<v> -> 0x<new>`; a stale rewrite (the instruction
  does not write the register, or has not exactly one access) throws.
- **Layout (G4).** `TablesLayout.Build`: the 67 relocated tables in `tables.toml` order from `0x81800000`, 32-byte
  aligned, `capacity x stride`, widened to whole copy steps of a `[[bound]]` with `step_bytes` on the table's key
  (`texman.slots`: 11 x 0x60 = 264 words). Region `0x81800000`-`0x818ED8C0` (+0xED8C0, information only).
  `translate-recursive` writes `generated/tables/tables_layout.{h,cpp}` (next to the base metadata; the `.cpp` holds the
  rows and a `LayoutRegistrar`, the `.h` `OPGA_TABLES_*` and one `constexpr` copy address per table) and removes the
  folder when it does not relocate; `emit-build-shards` compiles the `.cpp` as a registration source when it exists. So
  a `--no-tables` product links no layout and keeps every table in place at run time too.
- **Inert (G1).** `--no-tables` into a scratch root: `base_translation_sources.bin` and `base_translation_output.json`
  byte-identical to the step-1 tree, every `build_shards` file identical (`shards.cmake` up to its root path; with the
  frozen `base_common_shard_map.json`). With tables: 267 instructions rewritten (261 value, 5 effective address, 1
  end; the 294 `sites` entries less those of the 13 in-place tables, `80178310` counted once), 221 of 9,644 translated
  functions changed: 220 hold a `// tables:` site (their own or an inlined copy), and `func_800B051C` (an empty stub)
  gained a state-free variant because a caller's ABI changed (4 guest-ABI comments and 3 direct-call lists differ; the
  rewritten instructions no longer read their base register).
- **Runtime.** The generated registrar reserves the region as the runtime arena's first block at static
  initialisation (`modram::ReserveTables`, owner `runtime:tables`, kept across `ResetForTests`; logged by
  `InitializeGuest`), so the bundled blocks move up: adventure-autosave `0x818ED8C0`, cheats-menu `0x818EE8C0` (only
  the modram expectations changed, now derived from the logged region). `SystemBridge::Initialize`: `InitializeDataSections`,
  `mods::FillTableCopies` ("[tables] 67 of 67 copies filled at 0x81800000 +0xED8C0 (54 id, 5 searched, 7 order, 1
  zero; 0 data ref(s)); 267 site(s) point at them"), `ApplyTablePatches` through `tables::RelocatedView` (a schema's
  rows in a relocated table are its copy's; an access across a table's end is refused), then the constructors. Fill
  per G3 with the 8.3 gap rules (`FirstExtendedId`: character 0x20, stage / support 0x40, other keys the capacity; a
  past-end byte that cannot be read is zero). `Resolve(vanilla)`, `Address(name, row)`, `TexManSlot(group)`. The probe
  takes `table:` / `vanilla:` prefixes and `copies`. The report has a "Tables" section (table, key, vanilla, copy,
  rows, capacity, size, fill, owner) when a layout is linked.
- **Runtime literals.** `0x803E3248` (menu pictures, adventure-autosave, mouse-menus, text service `GameRecord`) goes
  through `tables::TexManSlot`, `0x803FD1F8` through `tables::Resolve`; `kTexManSlots`, `text::kMessageGroups` (unit
  tests), the `tables.h` schema example and the two upstream MKWii constants are marked `tables: vanilla`; the
  comments in `points/stage.h` and `points/menu.h` name the table instead. The scan now covers `runtime/include` and
  fails on an open literal of a relocated table (6 literals: 5 vanilla, 1 moved, 0 open).
- **check-tables** adds `region`: the layout against `mods/mod_ram.h` (`kTablesBase` = `kBase`, below
  `kThunkPoolBase`). 425/425, region ok.
- **Guard (G17).** `--table-guard` emits `MKW_TABLE_GUARD(ea, pc)` before every `IrLoad` / `IrStore` whose address
  neither folds nor is a stack slot, and before every range-lowered access (`IrResolvedLoad` / `Store`); the function
  includes `guest_abi/table_guard.h` (release output is unchanged and `guest_abi.h` is untouched). The guard tests one
  span (lowest vanilla table to highest end) inline and calls `mods::tables::GuardHit`, which logs once per instruction
  and table and aborts on a writable table (`OPGA_TABLE_GUARD_FATAL=0` keeps running, the guard cases set it to list
  everything). `tools/build.ps1 -TableGuard` translates into `build/guard/generated` (data init and `RuntimeConfig.h`
  stay `generated/`'s), configures `build/guard/native` with `MKW_TRANSLATED_SHARD_MANIFEST` and the release tree's
  `FETCHCONTENT_SOURCE_DIR_*` (no download); `node tools/mods-check.mjs guard` runs only the `guard-*` cases on it.
  The first guard run found one class of hit: the SDK's `__fill_mem` (`80005498`-`800054B8`) zeroing `texman.slots`
  rows 0-7 of the DOL's table before main, the start-up's `.bss` clear (`__start` / `__init_data`), after
  `FillCopies` zeroed the copy. It is logged as "clears ... before main ... not a miss" (memset / `__fill_mem` /
  memcpy `8000540C`-`80005543`, until the `main` milestone) and no longer counts.
  With that, the guard cases pass with 0 misses: `guard-fresh-save` (boot, title, the quick-start save) and
  `guard-battle` (the Versus route and its pause menu, 242 s). The guard build has 2,057 guards in the first
  `base_common` shard alone; its compile and run cost do not matter (developer only).
- **Checks.** fresh-save: golden hash `ed95981b...` on both runs with the relocated build, "copies: 67 of 67 equal to
  the vanilla rows" after the DOL load. table-relocated: Luffy level 9 at record `+0xD14` of the quick-start save, the
  copy's row 0 level 9 and the DOL's table row 0 level 1 after the DOL load and at the first frame, only
  `character.start_stats` and `stage.music` copies differ from their tables; the battle route's stage track `0x80BF`
  from the copy on slot 0.
- **Regressions.** `dotnet test` 906/906; ctest 313/327 (the new `opga_tables_relocation_tests`; the 14 NOT_BUILT
  placeholders as before); check-tables 425/425 + region; check-sites 297/297; m1 / m3 / m10 gates FINISHED;
  `mods-check all` 55/55 (the new `table-relocated`; `pause-item` counted its text blocks by a `0x8180` address prefix,
  now any mod RAM address); `mods-check guard` 3/3; credits 25/25; cli 9/9; controls 3837/3885 (the 48 prompt lines).

### Step 3: registries and extended ids

- `mods/registry.{h,cpp}`:
  - registries of G10, with vanilla entries from `runtime/src/mods/registries/*.toml` (embedded like the schemas);
  - entries (string id, numeric id, base, `save_fallback`, visible, flags), lookups both ways, `Size(key)` = highest
    id + 1, `Limit(row)` (G7);
  - content parse of G10, edit merging in load order (later wins, conflicts are report rows as in 7.2);
  - allocation and the map of G11.
- `FillCopies` takes the extended rows from the base's rows (8.3 "A `base` is only default data"). An entry without a
  base gets zero rows, except a pointer column, which gets row 0. Searched tables get a record per extended entry
  (stage hooks need one, 8.3 "Stages").
- Flag tables: vanilla bytes from the `vanilla_id` sets of `tables.toml` (via the layout); an edit or a new entry sets
  its own; the base's flags are copied. Mask OR words per G8. `support_actor` for the support registry's `type` is
  phase 6's (12.2.7); phase 4 keeps 0x2000-0x203B.
- Report: a "Registries" section with each entry (string id, id, base, fallback, visible, mod) and each flag that
  differs from vanilla with its mod; `ids.toml` changes (assigned, kept, tombstoned, reused).
- Unit tests (`opga_registry_tests`):
  - vanilla entries against `main.dol` (codes);
  - add, edit, unknown base, a non-vanilla `save_fallback`, a mask-flag edit warning;
  - allocation order, the 65th character refused, tombstone keep and reuse, a re-added mod keeping its id;
  - an id range skipping 0x40-0x5F;
  - fill from base;
  - the map round trip, and a corrupt map (refused and rebuilt with a report error; old file kept as `.bad`).
- Checks:
  - headless `registries` cases (fixtures `runtime/tests/mods/registry-*`): ids, warnings and errors in the report;
    `--mods-check` writes no `ids.toml`;
  - game `registry-probe`: the hidden character `registry-probe:probe` (base `vanilla:luf`) and stage
    `registry-probe:arena` (base `vanilla:arb_a`);
    - the log and `ids.toml` show 0x20 and 0x40;
    - probes: `character.attributes` row 0x20 = Luffy's row, rows 0x18-0x1F = the vanilla past-end bytes, the
      `stage.hooks` copy holds a 35th record with word 0 = 0x40;
    - a second run with another fixture loaded before it keeps both ids;
    - the golden hash still matches (hidden entries change no vanilla result).

As built (`runtime/include/mods/registry.h`, `runtime/src/mods/registry.cpp`, `runtime/src/mods/registries/*.toml`,
`runtime/cmake/EmbeddedRegistries.cmake`; `tables::FlagSet` / `MaskRow` / `FlagsRegistrar`, `tables::ExtendedEntry`
and `PointerColumns` in `mods/tables_layout.h`; `PlanRegistries` and the `rows:` probe in `mods/boot.cpp`,
`BootOptions::planOnly`; the report's "Registries" section; the Mods page's id lines; translator
`Tables/TablesFlags.cs` and the flag rows of `TablesLayoutEmitter`; tests `opga_registry_tests`, `TablesFlagsTests`;
fixtures `runtime/tests/mods/registry-{probe,other,third,bad}`; the headless `registries*` cases and the game case
`registry-probe` of `tools/mods-check.mjs`):

- **Registries.** Six, each an embedded TOML file (`[registry]` kind, page, source, `extended` ranges and, for
  numeric names, `numeric = <n>`; else `[entries]` `<name> = <id>`): `character` 24 (the codes of `character.code`), `stage` 42 (`stage.code`),
  `support` 54 (word 0 of the 12-byte rows of `support.entry`), `special_game` 8 (named after the games' titles:
  `duck_race` 0 ... `snow_shovel` 7, vault entities/special-games), `belonging` 124 and `enemy_group` 99 (numeric
  names: the belonging records' own names repeat, "dummy"). `opga_registry_tests` checks the codes against `main.dol`,
  the belonging end mark (record 124, +0x3C = -1), and that `schemas/ids.toml`'s `character` / `stage` namespaces name
  the same ids (step 7 removes `ids.toml`). A vanilla entry is visible, its own `save_fallback`, and carries the quirk
  fields of its id. `Size()` = highest id + 1, `Count()` = every entry (hidden ones too: a searched table has a record
  for each), `Limit(registry, over, body, vanilla, delta)` gives G7's word (ids / read: `Size() + delta`; entries /
  order and entries / read: `Count() + delta`; write, fixed and split: the vanilla immediate). Step 4 writes the
  words; whether an `entries` row over an `order` table counts hidden entries is step 4's to settle, since phase 4's
  hidden entries are never appended to an order table.
- **Quirk fields come from the translator (G8, "via the layout").** `TablesFlags.Build` derives each field's vanilla id
  set from the `eq` / `tree` / `mask` / `arith` quirks (`split`, `range` and `encoding` are encodings and give no
  field): `as:<id>` / `as:<a>-<b>` from the name (checked against `vanilla_id`), a single flag from the row's
  `vanilla_id`, one of `a|b` from the id at its position (the two non-`as:` multi-flag trees,
  `ai_attack8_motion_gate|ai_attack1_motion_gate` `[0xE, 1]` and `ai_low_hp_target_mode_2|ai_item_8000_seeker`
  `[9, 3]`, agree with their `eq` rows and design 8.1), a value flag `name:v` as field `name` with value `v`; the union
  over a field's rows. A map that leaves a flag without ids or gives an id two values of a field fails the translation.
  `tables_layout.cpp` gets `kOpgaFlagSets` and `kOpgaMaskRows` with their own `FlagsRegistrar` (the `Layout` struct is
  unchanged; a `--no-tables` product has no flags, and content flags are then taken unchecked with a note). The
  registries read only their own keys (`object_type`'s `support_actor` is phase 6's). `MaskBits(at, id)` = `1 << id`
  below 0x20, else the OR of the mask rows at `at` whose field the entry sets (0 for an id no entry has). The flag byte
  tables in mod RAM come with step 4.
- **Content (G10).** `content/<characters|stages|supports>/<name>/<kind>.toml` adds `<mod>:<name>` (`[<kind>] id`
  overrides the folder name, with a note); `content/<folder>/<name>.toml` with `[<kind>] edit = "vanilla:<code>"` (or
  an entry of a mod that is on) edits `[flags]`. Names are `[a-z0-9][a-z0-9_-]*`, at most 48. Refused with an error: a
  file that is not TOML, an add as a flat file, an edit in a folder, a bad name, a second entry of one name, a base that
  is not a vanilla entry of the registry (a mod entry is no base), an add to a registry that takes no content in phase
  4, a used-up range. An error that keeps the entry: a `save_fallback` that is not vanilla (the field's empty value
  instead). Warnings: every other key or table, naming the phase that reads it (stages 5, characters and supports 6),
  an unknown field, a field written as the wrong kind (a value field needs a number), a mask field of a vanilla entry
  (G8; not applied). `visible = true` is a note and stays false. An added entry copies its base's fields, then its
  own; edits apply after all adds, in load order, the later value winning. Each value set is a report row with what it
  replaces (the vanilla value, the base's, or the earlier mod's).
- **The id map (G11).** `<user data>/USA/ModSaves/ids.toml`: `[format] version = 1` and one table per registry
  (`"<mod>:<name>" = 0x20`, written in hex). A string id the map holds keeps its id; a new one takes the lowest id of
  its ranges that the map does not hold, in load order. **Ids are never reused** (the rule given for this step,
  narrower than G11's "oldest tombstone reused when a range is exhausted"): an entry whose mod is off or removed keeps
  its line, the report lists it as reserved with a note, and a used-up range refuses a new entry with an error that
  counts the reserved ids and says that deleting a line of the map frees its id. A map that does not parse, lacks
  `[format]`, has a newer format, an unknown table, a bad string id, an id outside the registry's ranges or an id twice
  is refused whole: a report error, a new map (every entry gets a new id), the old file renamed to `ids.toml.bad` when
  the new one is written. The map is written only when an id was assigned or the map was refused, atomically (`.tmp`,
  then a rename); the report says `written`, `unchanged`, `none yet` or, under `--mods-check`
  (`BootOptions::planOnly`), `planned: --mods-check writes no map`.
- **Rows (8.3 "A base is only default data").** `FillCopies(layout, memory, extended)`: in an `id` table an extended
  entry's row is its base's row; without a base it is zero except the pointer columns, which hold row 0's word
  (`PointerColumns`: the 4-aligned words at which every vanilla row holds `0x80003100`-`0x817FFFFF` ^[inferred]). Ids
  without an entry keep step 2's copy of row 0. In a `searched` table the entry gets a record after the vanilla
  records (its base's record, found by word 0 = the base id, else the default record) with word 0 = its id, and a
  terminator (a last vanilla row whose word 0 is negative) moves behind the new records. The rule "word 0 is the id"
  holds for the four registry-keyed searched tables of `main.dol` (checked by the test: `character.own_supports` ids
  0-0x17 then -1, `stage.hooks` 0-0x21, `support.enemy_health` each of 0-0x35 once then -1, `support.object_type` each
  of 0-0x35 once). `order` and `zero` tables get nothing. The fill line adds "; <n> row(s) of extended entries".
- **Report and page.** "Registries": one row per registry (vanilla, added, size, extended ids), "Entries" (string id,
  registry, id, base, save fallback, visible, mod, file), "Flags", and "Id map" (file and state, one row per map line:
  assigned, kept, reserved). Boot logs `[mods] registry <kind> 0x<id> = <mod>:<name> (<state>[, base ...], hidden)` and
  `[mods] ids: <file> <state> (<n> assigned, <n> kept, <n> reserved, <n> refused)`. The F10 Mods page shows each mod's
  ids under its row (also for a mod that is off) and, in the footer, the map with the ids reserved for mods no longer
  in the folder. `OPGA_TEST_TABLE_PROBE` takes `rows:<table>:<first>[-<last>]` (a copy's bytes beside the bytes at the
  vanilla row's address).
- **Checks.** `opga_registry_tests` pass (vanilla entries against `main.dol`, content files, adds and edits with every
  refusal, flags, allocation, the 65th character, reserved ids, the map round trip and refusals, the fill of extended
  rows, `Limit`, `MaskBits`); `TablesFlagsTests` (4, with the project's map). Headless: `registries`,
  `registries-map`, `registries-bad`, `registries-capacity`, `registries-corrupt` (no `USA/ModSaves` written by
  `--mods-check`). Game `registry-probe` (roots under `build/mods-check-tmp`): run 1 assigns 0x20 / 0x40 and writes
  `ids.toml`; `character.attributes` row 0x20 = Luffy's row (`0500`), rows 0x18-0x1F = the bytes past the DOL's table;
  `stage.hooks` row 0x22 = word 0 0x40 and arb_a's 18 hooks; `character.own_supports` row 24 = 0x20 with Luffy's
  supports, the terminator at row 25, the only copy row that differs from the DOL's tables; the quick-start save's
  record hash is the golden `ed95981b...`. Run 2 (registry-other loaded first): the probe keeps 0x20 / 0x40, the other
  takes 0x21 / 0x41; run 3 (probe removed, registry-third added): 0x20 / 0x40 reserved in the report, the new entry
  0x22; run 4 (probe back): 0x20 / 0x40 kept, `ids.toml` unchanged. The translation adds the flag rows to
  `generated/tables/tables_layout.cpp` (67 flag sets, 4 mask rows). The Mods page's id lines are built but were not
  looked at in a screenshot (no page case opens a mod with entries).
- **Regressions.** `dotnet test` 910/910; ctest 314/328 (the new `opga_registry_tests`; the 14 NOT_BUILT placeholders
  as before); check-tables 425/425 + region (runtime literals 6: 5 vanilla, 1 moved, 0 open); check-sites 297/297;
  m1 / m3 / m10 gates FINISHED; `mods-check all` 61/61 (5 headless and 1 game case new); credits 25/25; cli 9/9;
  controls 3837/3885 (the 48 prompt lines).

### Step 4: widened bounds and quirk flags

- Translator: bounds as a word compare or load (`cmpwi` / `cmplwi` immediate, `li` count, the `addi` count form
  `80126040`, `step_bytes` copy counts), at the G7 row words; quirks per G8 / G9 (`eq` flag test, `tree` replaced by
  one test and the two exits, `split` / `range` two-range tests, `arith` at the `subfic`, `mask` via `mask_bits`).
  `[[limit]]` and `encoding` rows are checked only.
- Runtime: writes the row words and flag tables before the first guest instruction; the report's "Registries" section
  gains the row words that differ from vanilla.
- Unit tests:
  - translator emission per kind;
  - refusal of an `eq` whose CR field has another reader;
  - a tree whose exits do not match;
  - runtime words for no entries (all vanilla), for hidden entries (`ids` / `read` = 0x21, `write` rows unchanged),
    and for the texman step count (11).
- Checks:
  - **Identity** (no mods): golden hash; the phase-3 Versus route with the same `[AI] P2 cpu level` and clock lines;
    title capture; `guard` 0 hits.
  - **Eq quirk** (`quirk-edit`, a vanilla edit): an `eq` quirk whose effect is never saved (a battle- or menu-only
    flag, chosen from `tables.toml` by the step's worker and named in the as-built note), toggled for one vanilla fighter
    and observed through a test probe or log line in a run on a fresh test card. Not `default_costume3` (`80076710`):
    new-save records stay vanilla (design 8.1, 12.2.8 "Counts"), so no quirk check may change the fresh save's GCI.
  - **Tree quirk:** the same fixture sets `third_super = false` for Luffy (`80162E98`). The phase-3 step-9 pause route
    opens the Command Chart, and the screenshot lacks the third Super row that the no-mod screenshot shows. If that
    route cannot reach the chart, the check falls back to a probe of the flag byte and a unit test, and the as-built
    note says so.
  - **Hidden entries** (`registry-probe`): `[mods] bounds:` logs the widened rows (character `ids` / `read` = 0x21); the
    Versus select screenshot equals the no-mod one (hidden entries draw nothing: their select lists are phase-6
    hooks); `guard` 0 hits over the same route.

As built (`translator/src/Translator.Core/Tables/TablesWords.cs`, `TablesRewrites.cs`, `TablesFlags.RowFlags`,
`TablesChecker.ProveQuirk` and the check's `rewrites` summary, the words part of `TablesLayoutEmitter`; `BoundWord` /
`EndWord` / `FlagTable` / `SplitTable` / `MaskTable` / `Words` / `WordsRegistrar` in `runtime/include/mods/tables_layout.h`;
`registry::PlanWords` / `WriteWords` and the new `Limit` in `mods/registry.{h,cpp}`; `FillTableCopies` and the probe's
`words` / `flag:` items in `mods/boot.cpp`; the report's "Bounds" subsection; `OPGA_TEST_QUIRK_PROBE` in
`hle/opga/milestones.cpp`; fixture `runtime/tests/mods/quirk-edit`; the game cases `quirk-edit`, `quirk-chart`,
`hidden-select` and `guard-registry` of `tools/mods-check.mjs`; tests `TableCodeTests`, `opga_registry_tests` `TestWords`):

- **Layout.** `TablesWords.Build` lays out, after the 67 copies and from the map alone, the words and tables each block
  32-byte aligned: 50 bound words and 1 end word, 58 registry-field byte tables (256 bytes, byte id = the field's
  value), 8 split tables (256 bytes, byte id = 1: forced), 3 mask tables (256 words). They take `0x818ED8C0`-`0x818F27A0`
  (+0x4EE0); the region is now `0x81800000` +0xF27A0, so the bundled blocks moved up again (adventure-autosave
  `0x818F27A0`; only expectations derived from the logged region, none hard-coded).
- **Which rows.** Every `[[bound]]` gets a word but the 3 `fixed` rows and the 12 `over = "split"` rows (the quirk rows
  at 8 of those instructions rewrite them; `801F463C` and the three event-byte rows stay as code). Of the 140 quirks 119
  are rewritten and 21 kept as code, decided from the rows alone: the 3 `encoding` rows; the 8 `object_type` trees
  (ids 0x2000-: no byte table; phase 6); and 10 **paired tests**, rows whose field holds more ids than the row tests
  (`ride_sound_owner`, 6 rows: character 2 / 0x11 / 0x14 each with its own support 4 / 0x23 / 0x28 at `80042E28`-
  `80042E84`; `all_support_owner_only`, 4 rows: support 0x23 / 0x1E / 0x14 / 0x22 each listed for its own character at
  `801BB938`-`801BB968`). Rewriting one of those to "the field is set" would let character 0x11 with Waver play Nami's
  ride sound, a vanilla change; a flag cannot say which partner, so those rows wait for their phase's hook. A value
  field is matched per value (`duck_race_mount:4` = {2}, `:0x23` = {0x11}), so it is not paired.
- **The proofs.** The translation runs check-tables' G9 proof of every rewritten quirk (`TablesChecker.ProveQuirk`, the
  fold index now also covers the bound and quirk functions) and `TableCodePlan` adds its own: a bound instruction holds
  its immediate as a compare, `li`, `addi` or the `li` of an `mtctr`; a tree's span only compares the id and branches
  (an instruction before its first branch may be anything that writes neither the id register nor a CR field: the
  scheduled stores of `8005DF20`), each flag's ids take one exit of their own, the ids outside `vanilla_id` one default
  exit, and the CR fields the span writes are read nowhere after any exit before they are written again (path walk,
  calls end the volatile fields). A refusal fails the translation and is a check-tables problem; `check-tables` prints
  every bound and quirk row with "rewritten: ..." or "kept: <reason>" and a `rewrites` summary.
- **The rewrite forms** (at the same IR collection point as step 2, so leaf-inlined copies are rewritten too; every
  rewritten instruction leads with `// tables: <row> ...`; temporaries use the lifter's block-local
  `addr_..._loc` form, so SSA gives them no phi):
  - bound compare: `cmpwi` / `cmplwi rA, imm` compares with the word (33); `li rD, imm` loads it (16, the three
    `mtctr` counts included); `addi rD, rA, imm` adds it (`80126040`);
  - end site: `rD = copy + word * stride` (`801260A0`, `item.hit_types`);
  - quirks read a synthetic id `s` in place of the id register, built inline from flag bytes (`id < 0x100 ?
    table[id] : 0`, branch-free: `cntlzw(id >> 8) >> 5`, a multiply as select): `eq` and `arith` use an exact form, `s
    = id` wherever the flag agrees with vanilla (so every register, CR bit and carry is the vanilla one), else
    `vanilla_id` (set) or `vanilla_id ^ 1` (clear) — 76 eq compares, and 23 chain instructions of the 6 `arith` rows
    (every instruction of the straight line up to the proven result that reads the id before it is overwritten: the
    `!=` form reads it in its `subfic` and its `addi`); a `tree` compares the representative of the exit its first set
    flag names (the smallest id of the flag, or of the default exit), for ids below 0x100, in every compare of the span
    (only the exit is observable, proved above); a `split` / `range` compare reads `s = forced ? compare - 1 : id` from
    its split table (ids above 0xFF: forced when a range row is there, else vanilla): 132 compares in all;
  - `mask`: after the `slw`, `rD = id < 0x100 ? word[id] : slw(rS, id)` (3).
  208 instructions in all; 319 translated functions hold a rewritten instruction (220 in step 2).
- **The words (runtime, G7 as built).** `registry::WriteWords` runs in `FillTableCopies` after the fill, before the
  first guest instruction; `PlanWords` gives the same values to the report at boot (also under `--mods-check`).
  `ids` rows: `Size() + delta`, but an `ids` row whose immediate is not the vanilla entry count + delta covers fewer ids
  than the registry and stays vanilla (`800626DC`: `cmplwi 0x21` over the 34 stages with spawn points of the 42; with
  `Size() + delta` it read 0x29 even without mods, found by the first `quirk-edit` run). `entries` rows: the vanilla
  immediate + the added entries (each gets a row or a searched record; the immediate already counts a terminator),
  which is `Count() + delta` for characters and supports and corrects the stage hook searches (0x22 records of 42
  stages); an `entries` row that walks an `order` table keeps the vanilla immediate: step 4 settles step 3's question
  that way (phase 4 appends nothing to an order table; the system's hook appends the visible entries and raises the
  word). The walked table is the key's table with a site in the bound's function (`TableBoundWalk`, generated as the
  row's `walk`). `write` / `fixed` / `split`: vanilla. Keys without a registry keep the vanilla value, except a
  `step_bytes` row of a key with one copy: `texman.slots` counts the copy's whole steps, 3 -> 11 (G7, R5w) in every
  relocated build. End words: `max(Size(), rows)` for a registry key, else `rows` (225). Flag bytes: the live entry's
  field value (hidden entries have their base's), 0 where no entry; split bytes: the split's extended ranges
  (`[0x20, Size())`) and, with a range row, every id from `hi`; mask words: `1 << id` below 0x20, `MaskBits` for an
  entry's id, else the vanilla `slw` (`1 << (id & 31)`, 0 when `id & 0x20`). Boot logs `[mods] bounds: <n> bound word(s),
  <n> end word(s) at <base>; <n> widened: <at> <key> <row> <vanilla> -> <word>; ...` and `[mods] quirk flags: <n> flag
  table(s), ...; <n> byte(s) / word(s) differ from the vanilla sets`; the report's Registries section has "Bounds" (the
  words that differ). `OPGA_TEST_TABLE_PROBE` takes `words` and `flag:<key>:<field>:<first>[-<last>]`.
- **Inert.** No new switch: without `runtime.tables` or with `--no-tables` there is no layout, no plan and no words
  (the rewrite is reached only through `TableRelocation`), as in step 2.
- **Known limits, for later steps.** The widened character `ids` / `read` loops call record getters for the gap and
  extended ids (`80191990` loops `HasJoinedCrew` 0..0x20 with a hidden entry, reading the save record past its 24
  crew rows) until step 5 routes extended ids to the extended record ^[inferred]; a `range` rewrite sends every id from
  `hi` to the `<` exit, so an id 0x1C-0x1F or past the registry at the six grid compares takes the character path (no
  such cell exists in phase 4).
- **Checks.**
  - **Eq quirk** (`quirk-edit`, fixture `quirk-edit`: `edit = "vanilla:luf"`, `flag_200 = true`): `flag_200` (`eq` at
    `80093A14`, `CharaParam::IsChara12Flag200` `80093A04`, a battle-only fighter test, never saved) was chosen because
    the function is a leaf that reads only +0xC, +0x28 and +0x2C of its argument: `OPGA_TEST_QUIRK_PROBE=flag_200`
    calls it through `guest_call.h` at the first frame for ids 0-0x3F on a scratch block in the caller's stack gap.
    With the mod it answers 1 for {0x0, 0xC}, without it for {0xC}; the flag bytes show the edit (2 bytes differ from
    the vanilla sets with it, 0 without); both fresh saves hash to the golden `ed95981b...`.
  - **Tree quirk** (`quirk-chart`, the same fixture's `third_super = false`): the battle route, START at 128 s, A on
    Command Chart; the chart with the mod has no Gum Gum Hammer row (the third Super row of the tree at `80162E98`):
    the row's box against the second row's differs by 69.3 (the stage behind it) with the mod and 4.5 without, the
    control (row 2 against row 1) 3.1 in both, on both captures of each run. The screenshot route reaches the chart, so
    no fallback was needed.
  - **Hidden entries** (`hidden-select`, `registry-probe`): `[mods] bounds:` widens the character `ids` / `read` rows
    (`8018F740`, `80174C14`, `80187140`, `80191990`, `801932A4`, `80149840`, `80149864`) to 0x21 and the two stage hook
    searches (`80064190`, `8006454C`) to 0x23, no write or order-table row; the report's Bounds rows; the Versus fighter
    select's character grid (`SELECT_GRID`: x 0.32-0.68, y 0.15-0.85 of the capture, the portraits and DATA1-4)
    3 and 3.6 s after Proceed! equals the no-mod one: mean difference 0.11 at 3 s and 0.00-0.12 at 3.6 s in three runs,
    no grid row over 3 (the case allows at most 1 and no row over 3). The whole frame is not compared: the animated fire
    at the sides and the scrolling help line (band 22) make two runs differ by timing alone (mean 2.36, which failed the
    P150 verification; the first as-built figure, 0.00 for the whole frame, did not repeat). `guard-registry`: the
    guard build with `registry-probe` over the battle route, 0 misses.
  - **Identity** (no mods): `fresh-save` golden hash on both runs; every bound word the vanilla immediate but texman's
    steps; the phase-3 `battle` case in `mods-check all` (the Versus route: the game's own CPU level and stage track
    without the script, the script's with it; the AI and clock lines were not compared with a pre-step-4 log); `guard` 3/3 with 0 misses (`guard-fresh-save`, `guard-registry`, `guard-battle`).
  - **Unit tests**: `TableCodeTests` (11: the words layout and the kept rows, every bound form, the end word, eq, the
    eq refusal of a CR field read by a `blt`, a tree's flags and representatives, the tree refusals for exits that do
    not match and a CR field read after an exit, the arith chain, split + range and mask, a stale instruction, the
    generated rows); `opga_registry_tests` `TestWords` (no entries: all vanilla, texman 11; hidden entries: `ids` /
    `read` 0x21, write rows and an order-table row unchanged, a searched count + 1, an `ids` row over fewer ids than its
    registry unchanged, the flag, split and mask tables).
- **Regressions.** `dotnet test` 921/921; ctest 314/328 (the 14 NOT_BUILT placeholders as before); check-tables 425/425
  + region, rewrites 50 bound words / 15 kept, 1 end word, 119 quirks / 21 kept, 208 instructions, 0 problems;
  check-sites 297/297; m1 / m3 / m10 gates FINISHED; `mods-check` headless 37/37 (the new `summary match`), `mods-check
  all` 65/65 (the new `quirk-edit`, `quirk-chart`, `hidden-select`); `mods-check guard` 3/3; credits 25/25; cli 9/9;
  controls 3837/3885 (the 48 prompt lines). The game cases' `[mods] user mods in` summary is now matched anywhere in a
  line (P155: stdout and stderr interleave mid-line), with a headless self-test.

### Step 5: the extended record and the mod save store

- Sites: one `wrap` row per record accessor in the 21 `record.route` ranges (enumerated from `MAP.txt`), the
  `record.mirror` functions (`SnapshotRecord`, `RestoreAdventureSlots`, `HasUnsavedChanges`, `RefreshCompareCopy`,
  `LoadSave`, `LoadSaveKeepSound`, `InitDefaults`), `record.sanitise` (`80076554`, used in step 6), `record.loaded`
  (A.6) and the G16 guard (`80076F2C`). Users are `runtime:extended-record`, and `check-sites` grows by that count.
- `mods/extended_record.{h,cpp}`:
  - blocks per guest record plus compare copies, in the arena, rows for extended ids only;
  - the rebase routing of G13 and the C++ handlers RQ2 asks for;
  - mirrors, so a change only in the extended record also counts as unsaved (`HasUnsavedChanges`, 8.3);
  - `InitDefaults` for extended rows: the base's defaults, state 3 hidden while `visible = false`;
  - "hidden" (state 3) for an id no entry has (8.3 R5m);
  - costume owned bits by costume string id: the API only; the costume registry is phase 6's.
- `mods/save_store.{h,cpp}` (G14): layout, versioning (a newer `format` is refused read-only with a report error),
  snapshot and commit on `CARDWrite` success (in `card_bridge`, matched to the game's file name), and the read after
  `record.loaded`.
- `opga.save` (Q5): `get` / `set` / `keys` of bool, number and string values for the calling mod, behind the `save`
  capability (phase 3 F8). It is persisted with the next card write.
- RQ2: for each routed accessor, the record arrays it reads or writes through the pointer, and whether it calls out
  (or reloads `-0x77B0(r13)`) between its loads. This decides rebase or handler, per function. Filed in
  entities/save-record ("Id sites (R5e)").
- RQ3: the thread each routed accessor and whole-record function runs on (game fiber, card task, unpack thread);
  a rebase on a non-game thread needs a lock or a handler. Filed in entities/save-record.
- Test switch `OPGA_TEST_RECORD_PROBE=1` (test only): at the first scene change, through `guest_call.h`, it calls
  `SetCharaState(0x20, 0)`, `SetExperience(0x20, 1234)`, `SetStageState(0x40, 0)` and reads them back with the
  getters, logging the values and the block addresses.
- Unit tests (`opga_extended_record_tests`, a fake record in guest memory):
  - each routed accessor with a vanilla id (base body, record bytes changed) and an extended id (only the extended
    row changed, record bytes equal);
  - the record 0 / 1 choice;
  - each mirror;
  - defaults;
  - the store round trip, an atomic write interrupted (the old files stay), a newer format, a missing mod (its file
    is kept and not loaded);
  - a snapshot dropped on a failed write.
- Checks (`record-store`, fixture `registry-probe`, fresh test card):
  - run 1: the probe logs 0 / 1234 / 0 read back; the quick-start save writes
    `USA/ModSaves/Card A/<stem>/registry-probe.toml` with `"registry-probe:probe"` experience 1234; the GCI's record
    hash equals the golden (an extended write never reaches the card);
  - run 2 (same root, probe off): after the boot load, a getter probe logs 1234 for 0x20;
  - run 3 (mod off): the card loads with texts 2 / 5 only, the store file is unchanged, and the report notes the
    unloaded mod file;
  - `Card A/` holds only the GCI.

As built (`runtime/include/mods/extended_record.h`, `runtime/src/mods/extended_record.cpp` (blocks, routing, mirrors),
`runtime/src/mods/extended_record_sites.cpp` (the 38 sites, the boot glue, the probe); `runtime/include/mods/save_store.h`,
`runtime/src/mods/save_store.cpp`; the card bridge's `FileEvent` / `SetFileObserver` and `OPGA_TEST_CARD_WRITE_FAIL` in
`hle/card_bridge.h`; `opga.save` in `mods/script_api.cpp`; `extended_record::Attach` / `ConfigureForBoot` in
`mods/boot.cpp`; 38 rows of `projects/opga/sites.toml`; tests `opga_extended_record_tests`; the game cases
`record-store`, `record-fail`, `record-crew` and the no-ModSaves check of `fresh-save` in `tools/mods-check.mjs`):

- **Sites (38, users `runtime:extended-record`, check-sites 297 -> 335).** 30 `record.route` accessors, one wrap each,
  enumerated from `MAP.txt` in the routed ranges of the character, support and stage keys: `UnlockTreasurePage`
  `80073FF8`, `SetBelonging` / `GetBelongingState`, `MarkCostumeArtSeen` / `GetCostumeArtState`, the eight results
  accessors `80074B54`-`80074EF8`, `CountCharasWithTime` `80074D1C`, `SetStageState` / `GetStageState`, the four support
  accessors `8007592C`-`80075AA8`, the nine progress accessors `80075ABC`-`80075DBC` and `CopyCharaTreasureData`
  `80075C8C`; 6 `record.mirror` functions (`SnapshotRecord`, `HasUnsavedChanges`, `RefreshCompareCopy`, `LoadSave` and
  `LoadSaveKeepSound`, which are also `record.loaded`, `InitDefaults`); `record.sanitise` (`CreateSaveBuffer` `80076554`,
  the snapshot for now; step 6 adds the field sanitiser); the G16 guard (`OnUnlock` `80076F2C`). All are runtime-tier
  handlers (`HookHub::AttachRuntime` in `extended_record_sites.cpp`, attached at every start). Translated again, no
  caller inlines or calls one of the 38 directly any more: every call is `InvokeDirectCpu` through its site (the four
  inlined copies of `HasJoinedCrew` included).
- **Not wrapped, and why.** The special-game, captain, battle-type, damage-bonus and ranking-table accessors
  (`80075730`-`8007585C`, `80075300` / `800753E4`, `800750F4`, `800751D4`-`800751FC`, `80075E88` / `80075ED8`,
  `80075F4C` / `80075F9C`, `80075218` / `80075248`, `80074F58`), `GetCharaSlot` (password slots, bounded < 4),
  `UpdateSaveConfirm` `801A138C` and `RestoreAdventureSlots` `80076010` (captain slots only): phase 4 adds no entry to
  those keys, so nothing there can be routed, and a wrap that only passes through would be untested code. They come with
  the registries that add such entries (special games, captains: phases 8-9).
- **RQ2 (from the translated bodies in `generated/build_shards`, which are the guest instructions one to one).** Every
  routed accessor loads `-0x77B0(r13)`, then reads or writes one array at pointer + offset + stride x id; none reloads
  the pointer between its accesses in a way that matters, and the only calls are `OnUnlock` (`SetCharaState` kind 0,
  `SetCostumeOwned` 1, `SetSupportOwnerState` 2, `CountSupportBattle` 3, `SetStageState` 4, `UnlockTreasurePage` 0xF /
  0x10 / 0x12 / 0x14, `UpdateBestTime` 6 and `SetAllTechniquesUsed` 5 with the character id, which `OnUnlock` ignores) and `UnlockTreasurePage`
  (`SetBelonging`). So 27 accessors rebase (G13). The three handlers: `CountCharasWithTime` (the unrolled 24-row
  count, plus the added characters whose results +0x35 is set), `CopyCharaTreasureData` (two arrays: its base body runs
  on a shadow record in mod RAM holding the id's results and progress rows at their record offsets, ids below 0x80),
  and `UnlockTreasurePage` kind 4 (it also opens the Treasure menu's Gallery entry at record +0x20BC, which a rebased
  pointer cannot reach: C++ on the real record's entry and the extended row; kinds 0-3 rebase, kind 5 and the rest do
  not use the id and run the base body). A wrap reached inside a rebase takes the real record from it (nested
  `SetBelonging` -> `UnlockTreasurePage`), and a wrap that is not routed runs its base body on the real pointer, then
  puts the rebase back (`OnUnlock` of kinds 5 / 6 from a routed `SetAllTechniquesUsed` / `UpdateBestTime`).
- **Routed ids.** Only while the key's registry has an added entry: characters from 0x18 (the 24 rows; the gap ids
  0x18-0x1F get hidden rows), supports from 0x36, stages from 0x40 (0x14-0x3F stay the base body: `GetStageState`
  answers 0x2B-0x2D itself and no phase-4 loop reaches the rest), up to 0xFF. With no added entry nothing is routed and
  every handler is its base body alone, so a game without mod content runs as before (fresh-save golden hash, no
  block allocated).
- **RQ3.** The routed calls of the checks ran on the game fiber (the handlers log any call from another guest thread or
  host thread once per function; none was logged): the accessors are called by scenes and tasks of the game loop, and
  the card task (`MemoryCard::UpdateFlow`) runs there too, with the CARD bridge completing each operation at once. A
  rebase therefore needs no lock ^[inferred from the runs and the callers].
- **Blocks.** One region in mod RAM (owner `runtime:extended-record`, 0x26800 bytes, allocated at boot only when a key is
  routed): two blocks, one per guest record, taken by record address the first time a record is seen (`InitDefaults`
  at `PrjRoot::Create` gives record 0, then record 1), each a live and a compare copy of 0x9000 bytes (results 0x48,
  progress 0x34, support 0x10 and stage 4 bytes for ids 0-0xFF in the record's row layout), then the shadow record.
  A third record pointer gets no block (base body, counted).
- **Defaults.** `InitDefaults(record)`: an added entry gets its base's rows of the vanilla defaults (taken from the first
  `InitDefaults`, record 0 at boot), its own id in the id words and state 3 (hidden) while it is not visible; an id no
  entry has gets zero rows with the states 3, the Treasure pages 4 and an Arena rank of 99. Reset on every
  `InitDefaults` and before every load.
- **Mirrors.** `SnapshotRecord`: record 0's live block to record 1's. `HasUnsavedChanges`: 1 also when an entry's rows
  differ between record 0's live and compare copies. `RefreshCompareCopy`: record 0's live block to its compare copy.
  `LoadSave` / `LoadSaveKeepSound`: when the base body accepted the buffer (size word 0x2218), the current record's
  live rows are reset to the defaults and the store's image applied (entries of the mods that are on, by string id;
  the id words become this installation's ids).
- **The store (G14, `mods/save_store.h`).** `USA/ModSaves/Card A/<gci stem>/` with `store.toml` (`[format] version = 1`,
  `[card] sum` / `size`: the written data's "GANB" checksum word (data +0x2044, GCI 0x2084) and the record's size word,
  `[mods] files`), `ids.toml` (a copy of the installation's map) and one `<mod>.toml` per mod (`[card] sum`,
  `[entries."<mod>:<name>"]` with `registry` and the rows in hex, `[costumes]`, `[save]`). The GCI stem comes from the
  card bridge (`aurora_card_gci_filename`). Snapshot at `CreateSaveBuffer`; the card bridge's file observer commits it on
  a successful write of slot A (every mod file as `.tmp`, then the renames, `store.toml` last) and drops it on a failed
  one; a write of slot B is never kept. A commit writes only when a mod that is on has data. Files of a mod that is off
  or missing are kept byte for byte, listed in `store.toml`, not loaded, and noted in the report once per folder; an
  entry a mod no longer declares keeps its section. A store or mod file of a newer format or one that does not parse
  makes the folder read-only (a report error; loaded as far as it can be, never written). A mod file written with
  another card copy than the one loaded is loaded with a note. The image of the slot of the last card read or write is
  what `record.loaded` applies (the boot load reads it from disk, a save's copy-back gets the commit).
- **`opga.save` (Q5).** `opga.save.get(key)`, `set(key, value)` (nil removes), `keys()` for the calling mod, behind
  `capabilities.save` (`opga.api.has("save")` true only with it): booleans, finite numbers, strings up to 4096 bytes,
  keys of 1-64 of `A-Z a-z 0-9 _ . -`; kept with the next commit in `[save]`, replaced by a slot A load. Costume owned
  bits by costume string id: `Store::CostumeOwned` / `SetCostumeOwned`, the API only (phase 6 fills it).
- **The probe (`OPGA_TEST_RECORD_PROBE`).** The first scene change comes only after quick start's new save, so `1` runs
  before the boot load's card copy (its `CreateSaveBuffer`). The setters take an "open" flag, not the state: 1 gives
  state 0, 0 gives 4 (`SetCharaState` `80075BFC` and `SetStageState` `80075870`: `li r0,4` / `beq` / `li r0,0`), so the
  probe calls `SetCharaState(0x20, 1)` and `SetStageState(0x40, 1)` for the plan's read-back 0. `read` logs the getters
  after the first `record.loaded`. `OPGA_TRACE_RECORD=1` logs every routed (accessor, caller, id) once; without it the
  first routed call from each caller is logged. Test switch `OPGA_TEST_CARD_WRITE_FAIL=1` (card bridge): every write
  of slot A fails with IOERROR and writes nothing.
- **Checks.**
  - `record-store` (fixture `registry-probe`, fresh test card): run 1 logs `character 0x20 state 0 experience 1234,
    stage 0x40 state 0`, HasJoinedCrew 0x17-0x21 all 0, 13 routed calls, 0 on an unknown record; the quick-start save
    writes `registry-probe.toml` (progress row id 0x20, state 0, experience 1234; the arena's stage word 0), `ids.toml`
    and `store.toml` (sum = the GCI's checksum word); the GCI's record hash is the golden `ed95981b...`; `Card A/` holds
    only the GCI. Run 2 (same root, probe `read`): 0 / 1234 / 0 after the boot load ("2 entries from the mod save store
    Card A/<stem>"). Run 3 (mod off): the card loads without a card window, the report notes `registry-probe.toml kept,
    not loaded`, the store folder is byte-identical. Run 4 (GCI deleted, `registry-other` on): the new save commits
    `registry-other.toml` and `store.toml` (listing both) and leaves `registry-probe.toml` byte for byte; the record hash
    is the golden one. Run 5 (`registry-probe` back): 1234 again.
  - `record-fail` (the same route with `OPGA_TEST_CARD_WRITE_FAIL=1`): the write fails with -5, the snapshot is dropped
    ("the store is unchanged"), no `USA/ModSaves/Card A` folder.
  - `record-crew` (`registry-probe`, the captain select's RESET item: A there runs the loop `80191978`-`80191994`):
    `HasJoinedCrew` is routed from `0x80191980` for ids 0x18-0x20, each to a row inside the extended record's region:
    the widened loop no longer reads the record past its 24 crew rows (step 4's known limit). No record function ran off
    the game fiber.
  - Identity: `fresh-save` (no mods) gives the golden hash on both runs and writes no `USA/ModSaves`.
  - Unit tests `opga_extended_record_tests` (fake records in guest memory, fake base bodies doing what the translated
    accessors do): every rebased accessor with a vanilla id (record bytes change, the blocks do not) and an extended id
    (only the extended row, record bytes equal, the pointer word restored); `UnlockTreasurePage` kinds 0-3 / 4 / 5 and a
    vanilla id; `CountCharasWithTime`; `CopyCharaTreasureData`; a nested call; the `OnUnlock` guard; the record 0 / 1
    choice and a third record; every mirror and the defaults; the store's text round trip, a commit and its read, an
    interrupted commit (the old files stay), a newer format (nothing written, a report error), a missing mod (kept, noted,
    not loaded), a snapshot dropped on a failed write, a write of slot B, no mods (nothing written) and the round trip
    through `LoadSave` (and a refused buffer, a mod that is off).
- **Regressions.** Fast tier only (the workflow change of 2027-01-01: the full game suite runs once per phase, in step 8):
  the translate stage (the 38 sites change the callers' code; translator untouched, so no `dotnet test`); check-tables
  425/425 + region; check-sites 335/335; `build/all.ps1 build`; ctest 315/329 (the new `opga_extended_record_tests`; the
  14 NOT_BUILT placeholders as before); `mods-check` headless 37/37; m1 gate FINISHED. Game cases on the routes step 5
  touches: `fresh-save`, `registry-probe`, `quirk-edit`, `table-relocated` and the new `record-store`, `record-fail`,
  `record-crew`, each passed; `hidden-select` 3/3 (with the P150 fix, on this runtime). Not run in this step: `mods-check
  all` (stopped at 42/42 passed), `guard`, credits, cli, controls, m3 and m10 (phase end). `record-crew` still reaches
  the captain select through the menus (about 30 s): a direct-entry switch for that scene is left to the direct-entry
  work of the battle routes (P157).

### Step 6: sanitising, load repair and the drop-in card check

- `record.sanitise` and `record.loaded` restore and repair (G15), with the rows from the layout's
  `[[record_field]]` table; report "Saves": sanitised fields (field, row, real value, fallback, mod), restores and
  repairs.
- `tools/gci-check.mjs <file>` checks a GCI against the vault rules (entities/save-record "On the memory card"):
  - size `0x6040`, `GOQEAF`, file name, banner and icon formats;
  - "GANB" and the sum (13 x the byte sum of 0x23F0 bytes);
  - size word `0x2218`;
  - each `[[record_field]]` value in its vanilla range or empty;
  - costume owned bits 0-4 only, and every state word 0-4.

  It writes nothing.
- RQ4 (the 18.2 costume check, save part): does any record field, or the adventure state (0x210 bytes,
  entities/grand-adventure "Adventure state", which lists no costume field ^[inferred]), hold a chosen costume
  (accessors `80073C14`-`80076F0C`, `UpdateSaveConfirm` `801A138C`, the party select's costume word)? If one does, it
  becomes a `[[record_field]]` with the costume's `save_fallback`. If none does, the store fields of G14 are all
  phase 6 needs. Filed in entities/save-record.
- RQ5: confirm no path writes record 1 or a slot-B card (mode 4 / 5 step functions, entities/memory-card-dialogs), so
  `Card B` store files stay read-only.
- Test switch `OPGA_TEST_RECORD_INJECT=1` (test only): before quick start's save, it writes extended ids into each
  field kind:
  - ranking table 0 entry 0 = 0x20 (count byte 1);
  - captain 0 crew slot 1 = 0x20;
  - captain 0 support slot 0 = 0x40 (support `registry-probe:helper`, `save_fallback` unset → empty `0x37`);
  - password slot 0 = 0x20.
- Unit tests (`opga_sanitiser_tests`):
  - each field kind with a fallback and with empty;
  - a vanilla value untouched;
  - restore only where the fallback is still present;
  - repair of a foreign value;
  - the card-stamp mismatch;
  - the buffer sanitised while the live record is unchanged.
- Checks (`card-dropin`):
  - run 1 (inject): `gci-check` passes on the written GCI; its fields hold the fallbacks (`0x00` / `0x19` per field,
    `0x37`); the store lists the four real values; after the save's copy-back, `record.loaded` restores the live
    record (a probe logs 0x20 / 0x40 again);
  - run 2: the same after the boot load;
  - **vanilla runtime:** the GCI copied into a fresh root and booted with `[mods] enabled = false` loads with texts 2
    / 5, no error text, and its record equals the sanitised bytes;
  - **foreign card:** the check builds a GCI from run 1's with one crew byte set to `0x25` and the sum fixed (in the
    test root). It loads with mods on, the crew byte is repaired to `0x19`, and one repair line is logged;
  - **vanilla card, mods on:** a no-mod fresh save loaded with `registry-probe` on and no store loads and changes
    nothing (golden hash after a re-save).

  Real hardware and Dolphin read only `Card A/*.gci`, which `gci-check` validates (Q8).

As built (`runtime/include/mods/sanitiser.h`, `runtime/src/mods/sanitiser.cpp`; the hooks in `mods/extended_record.cpp`
(`RunCreateSaveBuffer`, `RunLoadSave`); `[[sanitised]]` and `Store::LoadedSum` in `mods/save_store.{h,cpp}`; the report's
"Saves" (`SaveRow`, `RecordSaveRow`); the test switches in `mods/extended_record_sites.cpp`; `tools/gci-check.mjs`; tests
`opga_sanitiser_tests`; the fixture `registry-helper`; the headless case `gci-check` and the game case `card-dropin` in
`tools/mods-check.mjs`):

- **Fields.** The runtime holds the five `[[record_field]]` rows as a constant table (`sanitiser::kFields`);
  `opga_sanitiser_tests` parses `projects/opga/tables.toml` and fails when the two differ, and `gci-check` reads the rows
  from `tables.toml` itself. No codegen change, so the translator, `tables_layout` and the translate stage are untouched.
  Vanilla values (Ghidra `opga`, RQ6 below): characters 0-0x17, supports 0-0x35 and the field's empty value; the
  high-score character also 0x19 and -1. `adventure.position` (key `area`) has no registry and no proven bound: it is
  neither sanitised, repaired nor checked (gci-check prints "not checked").
- **Sanitise** (`record.sanitise`, after `CreateSaveBuffer`'s base body, on its r3 buffer only): a field holding an added
  entry's id gets the entry's `save_fallback` (a vanilla id of its registry; `EntryInfo::saveFallback`, from the registry),
  else the field's empty value, else `vanilla:luf`; each is an item of the entry's mod (`[[sanitised]]` in
  `<mod>.toml`: `field`, `row`, `index`, `value` = string id, `fallback`), taken into the pending snapshot and committed
  with it (format 1: the key is new within phase 4, before any release). Any other non-vanilla value in the copy is
  repaired there ("repaired on save", no item), so nothing outside the vanilla range reaches a card this runtime writes.
  It runs with or without mods and store; with no extended id and no foreign value it changes nothing (fresh-save's
  golden hash).
- **Load** (`record.loaded`, every buffer `LoadSave` / `LoadSaveKeepSound` accepted): repair first (with or without mods),
  then the extended record's image, then restore (mods that are on, entries registered in this start and owned by the
  file's mod, only where the field still holds the stored fallback; otherwise "not restored" with the reason). A mod
  file whose `[card] sum` is not the loaded card's is restored by the same rule and flagged ("the card was written
  elsewhere"), besides step 5's note. Repairs and restores are mirrored into the record's compare copy (+0x2218) where it
  holds the same value: both load functions refresh it inside their body, so a load alone is no unsaved change for
  `HasUnsavedChanges`.
- **The record a load goes to.** `LoadSaveKeepSound` `800763B8` ends with `SelectRecord(0)` (`li r3,0` / `bl 8006EEF8` at
  `800764F4`) and then copies record 0 to its compare copy, so after the boot load's second call (slot A's data into
  record 1, `UpdateFlow` `8007BE34`-`8007BE44`) record 0 is current again. `RunLoadSave` now takes the record current at
  entry. Step 5 read it after the body, so it applied the store's image to record 0 twice and left record 1's extended
  rows at the defaults; fixed here (record 1 gets the image, its repairs and restores). The `loaded` callback gets that
  record.
- **Report "Saves".** One row per (action, field row [index], value, written, mod, note), counted (`Times`): sanitised,
  repaired on save, restored, not restored, repaired. Each also logs a `[mods] sanitiser: ...` line.
- **RQ4 (Ghidra `opga`, read-only).** No record field and no byte of the 0x210-byte adventure state holds a chosen
  costume (the state is fully mapped: position, crew, supports, ship, open areas, loot, done and bonus bits, name). The
  chosen costume lives outside the record: the Versus / Arena select's menu block +8 (`KSCharSelectCursor::HandleDecide`
  `801B59AC`), the party select's work +0x187D0 (`GetChosenCostume` `80181F38`) copied to map work +0x3B08C by
  `BuildBattleRequest` (`8019DFD0`, past the state's end +0x3B025), and BattleParam +0x74 in battle. So no new
  `[[record_field]]`: the store fields of G14 are all phase 6 needs.
- **RQ5.** No card task writes slot B: `MemoryCard::UpdateSetup` `8007BEE0` sets channel 1 only for modes 4 / 5
  (`li r0,1` / `stw` `8007BF94`/`8007BF98`), channel 0 otherwise (`8007C0D4`/`8007C0D8`); modes 4 and 5 run `StepBootLoad`
  `802E4DF8`, which mounts, reads, formats or deletes (after a yes) but never writes; `RequestWrite` `802E4498` has two
  callers, `StepAskedSave` (mode 1) and `StepAutoSave` (mode 3). Record 1 is only loaded into. `Card B` stays read-only.
- **RQ6 (the vanilla ranges).** The password fighter's character is < 24 (`Decode` `cmplw` `8007CB78` against
  `0x802F051C` = 24); crew bytes get 0-0x17 or 0x19 (all writers and the four join tables `0x80314864`-`0x80314E04`
  read); supports get 0-0x32, 0x37 or the constants 0x1E / 0x2B / 0x2C / 5 (0x33-0x36 are never stored); the high-score
  character is a fighter id on every traced path, but player 1 of a one-player special game carries 0x19
  (`ApplyExitSettings` `801ADA80`) and `GetPlayerCharacter` answers -1 without a BattleParam, so both are accepted. The
  menu block to BattleParam +0x64 path is not traced.
- **gci-check** (`node tools/gci-check.mjs <file> [--json]`, exit 0 / 1 / 2, writes nothing; importable: `checkGci`,
  `readRecordFields`): 17 checks: size 0x6040; "GOQEAF"; file name "ONE PIECE:GRAND ADVENTURE"; banner format 2 at image
  offset 0x40; icon formats 0x0002 with speed 0x0003 (one RGB5A3 icon); 3 blocks, comments at 0; the two comments (name,
  "MM/DD/YYYY hh:mm:ss" + LF); "GANB", the sum 13 x the byte sum, two zero words; the size word 0x2218; zeros from 0x4480;
  the five fields (position "not checked"); costumes owned bits 0-4; 329 state words 0-4 (character state and Treasure
  pages, support owner and list states, stages, Special Games, the main menu, Grand Battle, captain and Treasure lists,
  the damage bonus conditions).
- **Test switches (tests only).** `OPGA_TEST_RECORD_INJECT=1`: at the first `CreateSaveBuffer` (before quick start's new
  save on a fresh card), the first added character's id into high-score table 0 entry 0 (count byte +0x73D = 1), password
  slot 0 (+0xC94) and captain 0's crew slot 1 (+0x1660), the first added support's id into captain 0's support slot 0
  (+0x1667); any value logs `[mods] record inject (loaded): ...` (those fields and crew slots 0 / 2) after every accepted
  load. `OPGA_TEST_RECORD_DUMP=<file>`: after the first accepted load, the 0x23F0 bytes a save of that record would put on
  the card (the record through the sanitiser, quietly, on a copy) go to `<file>`: the "re-save" of the checks without a
  route to a save.
- **Decisions.** The helper support is its own fixture `registry-helper` (`registry-helper:helper`, base `vanilla:kjg`, no
  `save_fallback`: 0x40), not a third entry of `registry-probe`, so the step 3-5 cases keep their expectations; the
  probe's `save_fallback` `vanilla:luf` gives 0 in all character fields, so the card holds 0 / 0 / 0 / 0x37 (plan:
  "0x00 / 0x19 per field"; 0x19 is what a crew field of an entry without a fallback gets, covered by the unit tests).
  "Golden after a re-save" (the vanilla card with mods on) is checked on the record's 0x2218 bytes: the card copy's last
  0x1D8 bytes are the compare copy's start, zero in quick start's new save and the record's own start after any load
  (vanilla behaviour, measured); the dump's tail is checked to be exactly that.
- **Checks.**
  - `card-dropin` (headless game runs, 25 s): run A (no mods, fresh card): the golden hash, gci-check 17/17. Run B (both
    fixtures, inject): the inject writes 0x20 / 0x20 / 0x20 / 0x40; "4 fields given a vanilla value"; the GCI passes
    gci-check and holds ranking 0, password 0, crew 0, support 0x37; `registry-probe.toml` lists the three character
    items, `registry-helper.toml` the support item (fallback 0x37); the copy-back restores 4 of 4 (the inject log reads
    0x20 / 0x20 / 0x20 / 0x40); the report's Saves lists them. Run C (same root): after the boot load both records read
    the real values. Run D (B's GCI alone, no mods): loads without a card window, no repair or restore, the fields read
    the card's values and the record a re-save would write equals the GCI's record (play time masked). Run E (B's GCI
    with crew byte 2 = 0x25, sum fixed, both mods, no store): one repair line per loaded record (0x25 -> 0x19, records 0
    and 1) and one report row (Times 2). Run F (A's GCI, `registry-probe` on, no store): no sanitiser line, the record a
    re-save would write equals the golden save's 0x2218 record bytes, its tail is the record's start, no store folder.
  - `gci-check` (headless): a synthetic GCI (no game bytes) passes; nine damaged copies (size, name, checksum, size word,
    crew 0x25, support 0x36, high score 0x20, costume bit 5, a state 5) each fail exactly their check; the sentinels 0x19
    / -1 pass; the CLI exits 0 / 1 and leaves its folder as it was.
  - `opga_sanitiser_tests`: the rows against `tables.toml`; every field kind with a fallback, with the empty value and
    with `vanilla:luf`; another mod's entry; vanilla values and the sentinels untouched; `adventure.position` untouched; a
    foreign value repaired in the copy without an item; the live record unchanged; restore only where the fallback is
    there (changed since, an entry that is gone, an unknown field, a mod that is off, another mod's file); the compare
    copy mirrored; the load repair; the stamp mismatch; `[[sanitised]]` through `RenderMod` / `ParseMod`.
  - Identity: `fresh-save` gives the golden hash `ed95981b...` (both runs); `record-store`, `record-fail` and
    `registry-probe` pass unchanged.
- **Regressions (fast tier).** No translate stage (no codegen or translator change; `sites.toml` unchanged, check-sites
  335/335); check-tables 425/425 + region; `build/all.ps1 build`; ctest 316/330 (the new `opga_sanitiser_tests`; the 14
  NOT_BUILT placeholders as before); `mods-check` headless 38/38; m1 gate FINISHED; game cases `card-dropin`,
  `fresh-save`, `record-store`, `record-fail`, `registry-probe`. Not run in this step (phase end, step 8): `mods-check
  all`, `guard`, credits, cli, controls, m3, m10. A manual Dolphin load of a `card-dropin` GCI (Q8) was not done.

### Step 7: table patches on registry ids

- `mods/tables`:
  - keys and id-column values accept `<mod>:<name>` of a registry entry (phase 2 refused them with "registry ids come
    in phase 4"), for schemas keyed by a registry (`character`, `stage`);
  - a schema on a relocated table extends its row range to the copy's capacity, so an extended entry's row can be
    patched;
  - the namespaces of `schemas/ids.toml` become the registries' vanilla entries (G10), and `ids.toml` is removed.
  - `bgm` values may name a phase-3 music cue (`content/sounds`), resolved to its stream id.
- Patches apply after `FillCopies` (G6): an extended row patched by a mod overrides its base defaults.
- Unit tests: a registry key, a registry value, an unknown `<mod>:<name>`, a key of a mod that is off, an extended row
  of a non-relocated schema refused, a cue value.
- Checks:
  - headless `tables` cases extended;
  - game `table-registry`: `registry-probe` with `character.start_stats` key `"registry-probe:probe"` level 9. The
    probe shows copy row 0x20 level 9, Luffy's row unchanged; the step-2 vanilla-key patch still reaches the GCI.

As built (`runtime/include/mods/tables.h` "Ids", `IdAnswer` / `IdResolver`, `Schema::capacity` / `extendedFrom` /
`copy`, `PatchCell::cue` / `Cell::cue`; `runtime/src/mods/tables.cpp`; `tables::RelocateSchemas` in
`mods/tables_layout.h` / `tables_relocation.cpp`; `registry::PatchIds` in `mods/registry.h` / `registry.cpp`; `BootIds`,
`LiveCatalog`, the cue cells and the probe's extended rows in `mods/boot.cpp`; `runtime/src/mods/schemas/bgm.toml`, with
`schemas/ids.toml` removed; tests `opga_tables_tests`, `opga_registry_tests`; fixtures `runtime/tests/mods/table-ids`,
`runtime/tests/mods/game-table-registry`; the headless case `tables-registry` and the game cases `table-registry` and
`table-relocated-battle` of `tools/mods-check.mjs`):

- **One id source.** `schemas/ids.toml` is gone. Its `character` and `stage` namespaces are the registries' vanilla
  entries (G10); its `bgm` names moved unchanged to `schemas/bgm.toml`, the schemas' one namespace (it is no registry:
  stream ids, checked against `oga_bgm.afs` as before). The catalog lists the six registry names
  (`kRegistryNamespaces`, checked against `registry::KindName` by `opga_registry_tests`) as namespaces whose ids an
  `IdResolver` gives; a schema file that defines a namespace with a registry's name is refused with a schema error.
- **Keys and id values on registry ids.** In a registry's namespace a key or an id column value is a string id:
  `"vanilla:<code>"`, or `"<mod>:<name>"` of an entry a mod that is on adds (hidden entries included), resolved by
  `registry::PatchIds` over the live set to its id. Boot now plans the registries before the patches
  (`PlanRegistries`, then `PlanTablePatches`), so `--mods-check` resolves the same ids the game gets. Refused with a
  report error (the row, or for a value the cell, is skipped): a vanilla code that is no entry; `<mod>:<name>` of a mod
  that is on but adds no such entry (the error lists its entries of that registry); `<mod>:<name>` of a mod that is
  off or absent (the error adds "its id 0x.. stays reserved in the id map" when the map holds it); a name without a
  prefix. The report's Table patches rows show a named row as the row with its string id (32 and
  `registry-probe:probe`) and a named value as the string id with its number.
- **Numbers (the phase 2 form).** In a registry's namespace a number that is a vanilla entry's id is taken with a
  warning that names the entry (`key 1 is a number, the phase 2 form; "vanilla:zor" names this entry (taken)`). Any
  other number is refused: an added entry's extended id (it differs between installations; the error names its string
  id) or no entry at all. `row = <n>` stays a row index of the vanilla rows only (an extended row is reached by name).
  Numbers in the `bgm` namespace and in columns without a namespace are taken as written, as in phase 2.
- **Extended rows.** `RelocateSchemas(catalog, layout)` gives a schema that is a whole relocated id table (the table's
  address, row size and row count, keyed by the table's registry, fill `id`; today `character.start_stats`,
  `character.start_exp` and `stage.music`) the copy's rows from the registry's first extended id (character 0x20, stage
  0x40) up to the copy's capacity (256): `HasRow`, and `RowAddress` of such a row is the copy's row itself (a vanilla
  row still goes through `RelocatedView`). Gap rows stay refused (`vanilla:db0` = 0x22 on `stage.music`: "past the 34
  rows"). `arena.ladder` is not relocated and has no key; its `character` column takes `<mod>:<name>` but an extended
  id is outside its 5-bit range 0-23 and refused as out of range. Without a layout (a `--no-tables` product, the
  embedded catalog of the tests) a key of an extended entry is refused: "an extended id; <schema> is not relocated in
  this runtime". Boot uses the embedded catalog relocated by the linked layout (`LiveCatalog`) for planning, applying
  and the probe. Patches still apply after `FillCopies` (G6), so a patched extended row keeps its base's other bytes.
- **Music cues in `bgm`.** `"<mod>:<cue>"` names a cue of `content/sounds` (the full id, also for the mod's own cue).
  A stream cue gives its stream id at parse time; an effect, voice or game-sound cue is refused. A file cue's stream id
  exists only once the DVD layer has composed `oga_bgm.afs` (at `DVDInit`, after `ApplyTablePatches`): the cell keeps
  the cue (`Cell::cue`, the report value "`<cue>` (music cue; its stream id when its archive is composed)"),
  `ApplyTablePatches` holds it back (a cue without an ADX is an error then), and `RecordArchiveEntries` writes it with
  the cue's stream id, logs "[mods] table ... (<mod>) (music cue)", rewrites the report value with the number and
  probes "after the music cues". A later mod's plain value for the same cell drops the cue.
- **Probe.** `OPGA_TEST_TABLE_PROBE` takes an extended row of a relocated schema (`character.start_stats:0x20`).
- **Checks** (fast tier; the translator and codegen are unchanged, so no translation and no `dotnet test`). Build
  (incremental) 27 s; ctest 316/330 (the 14 NOT_BUILT placeholders as before) 5 s; check-tables 425/425 + region 1 s;
  check-sites 335/335 1 s; m1 gate FINISHED 1 s; headless `mods-check` 39/39 (one new) 5 s; game cases, one at a time:
  `table-registry` 5 s, `table` 5 s, `table-relocated` (run 1 only) 5 s, `registry-probe` 9 s, `fresh-save` 12 s (both
  runs `ed95981b...`, the golden hash). `opga_tables_tests` (a stand-in resolver for the registry namespaces: cue cells,
  the registry-named namespace refused, the new bgm-only catalog) and `opga_registry_tests` (`TestTablePatches`: a
  registry key and value, a relocated test layout with the copy written and the DOL's table untouched, the readback
  and report texts, the numeric warning, and the refusals: unknown `<mod>:<name>`, a mod that is off with its reserved
  id, an unknown vanilla code, an extended row of a schema that is not relocated, an extended id as a number, a number
  that is no entry, a gap row, an extended id in `arena.ladder`, a bare name, `row = 0x21`, a `<mod>:` value in `bgm`
  without a cue, no resolver). Headless `tables-registry` (fixtures `table-ids`, `registry-probe`, `registry-other` off):
  the five report rows (rows 32 and 64 by name, the stream cue 0x80BF, the waiting file cue, `key = 1`), the warning and
  the four errors, no `USA/ModSaves`. Game `table-registry` (fixtures `game-table-registry` + `registry-probe`,
  headless, ends at the first-frame probe): after the DOL load the copy's row 0x20 holds level 9 and 4321 experience
  with Luffy's hp 1 from the base, Luffy's row 0 holds 1 / 300, and no copy's vanilla rows differ from the DOL's but
  `character.own_supports`' moved terminator row 24; after the music cues and at the first frame `stage.music` row 64 is
  the file cue's stream id 0x836E (`oga_bgm.afs` entry 878; before the compose the row held 0x808F, arb_a's track
  from the base), and the report row shows it. `table-relocated` keeps its
  run 1 (the fresh save: the step-2 vanilla-key patch still reaches the GCI, Luffy level 9) and now also probes the
  `stage.music` copy's row 0 (0x80BF) at the first frame; its battle run, about 200 s, is the new case
  `table-relocated-battle`, left to the phase-end run (step 8).

### Step 8: docs

- `docs/mod-system-design.md`:
  - 17.8 "Phase 4 as built": G1-G17 and what changed while building;
  - pointers from 8.1-8.3, 12.2.8 "Saves", 13, 18.1;
  - the "Not built" list: the `[[unmapped]]` hooks by phase, `record.unlock_notice`, visible extended entries;
  - the `tables.toml` format moved from 8.3's example to a reference to the frozen header.
- README, STATUS and CONTRIBUTING:
  - content registries;
  - `USA/ModSaves` and what to copy when moving saves (the GCI alone is a complete vanilla save; the store adds mod
    progress);
  - `check-tables`, `gci-check`, `-TableGuard`;
  - the new test switches.
- A modder note in `docs/modding-scripts.md` for `opga.save`, if Q5 is taken.
- Shared vault `@recomp`:
  - a phase 4 entry on `projects/opga.md`;
  - the translator's table relocation (map-driven site rewrite after constant folding, quirk proof by span
    simulation) and its guard variant as translator patterns on their pages;
  - then `obsidian-wiki memory sync --vault @recomp`.
- OPGA vault: RQ1-RQ5 filed by their steps; this step checks that `index.md`, `log.md` and `hot.md` were synced.

As built (`docs/mod-system-design.md` 17.8, the status line and the 8.1, 8.2, 8.3, 12.2.8 "Saves" and 13 pointers, the
18.1 row; `README.md`, `STATUS.md`, `CONTRIBUTING.md`; `runtime/tests/test_temp_dir.h`):

- **Design.** 17.8 lists the build in 24 items (G1-G17 and what changed while building: G11's "ids never reused", the
  rewrite at IR collection instead of the emitter, the words and flag tables instead of a `flag(id)` call, the 21
  quirks kept as code, the accessors left unwrapped, TOML instead of JSON for the store, the test entry and the check
  tiers, the "Not built" list). 8.3's `tables.toml` example is now a reference to the frozen header of
  `projects/opga/tables.toml`; 13's store file names and Appendix B's example are `.toml`.
- **README, STATUS, CONTRIBUTING.** Content registries, `USA/ModSaves` and what to copy when moving saves, `opga.save`,
  check-tables, gci-check, `-TableGuard` and `mods-check guard`, the phase-4 test switches and the direct entry, the two
  check tiers. `docs/modding-scripts.md` does not exist; `opga.save` is described in the README and 17.8 item 17.
- **P158** (`71b7448`): the 15 unit tests that used a fixed folder under the temp directory (or an unseeded
  `std::rand()` suffix, `opga_mod_options_tests`) take `test::RunTempDir(stem)`: `<stem>-<pid>-<clock>`, the same for
  every call in one process, removed at exit, so two checkouts can run ctest at the same time.
- **Vaults.** Filed by the orchestrating session (the `@recomp` `projects/opga.md` phase 4 entry); not by this step.
- **The full tier** (once, main checkout, on `71b7448`; the docs commit changes only Markdown): every check passed first time, no rerun:

  | Check | Result | Time |
  |---|---|---|
  | `dotnet test translator/Translator.sln` | 921/921 | 21 s |
  | `node tools/check-tables.mjs` | 425/425, 0 unlisted, region ok, 69 warnings (as before) | 1 s |
  | `node tools/check-sites.mjs` | 335/335 | 1 s |
  | `node tools/m1-gate.mjs` | FINISHED | 1 s |
  | `build/all.ps1 build` | ok (nothing to do after the P158 build, 9 s) | 0 s |
  | ctest through `build/all.ps1` | 316/330 (the 14 aurora `NOT_BUILT` placeholders) | 5 s |
  | `node tools/mods-check.mjs all` | 73/73 (the game cases on the direct entry) | 1,055 s |
  | `tools/build.ps1 -TableGuard` (translate, compile) | ok | 9 s + 55 s |
  | `node tools/mods-check.mjs guard` | 4/4, 0 guard misses | 445 s |
  | `node tools/credits-check.mjs` | 25/25 | 111 s |
  | `node tools/cli-check.mjs` | 9/9 | 1 s |
  | `node tools/controls-check.mjs` | 3837/3885 (the 48 prompt lines of the baseline: 16 default, 32 remapped) | 229 s |
  | `node tools/m3-gate.mjs`, `node tools/m10-gate.mjs` | FINISHED, FINISHED | 1 s each |

  About 33 minutes in all, 18 of them `mods-check all`. `build/native/UserData/USA` was not touched (the GCI still 24,640
  bytes, sha256 `ffdfb4d8...f2f20`).

## Uncertainties

- TQ1 (inlined copies keep their origin address) decides where the rewrite lives. Both places are named; neither
  changes the map.
- Gap rows copy vanilla bytes past each table at fill time. A neighbour the game writes later would differ in the
  copy. No vanilla read past a table has been seen except the sentinel ids. The guard variant logs gap-row reads.
- The rebase scheme (G13) depends on RQ2 / RQ3. Worst case, every accessor gets a C++ handler. That is more code, but
  it is the same hook rows.
- The golden save assumes the quick-start save is deterministic apart from play time. Step 1 measures this with two
  runs.
- The Command Chart screenshot in step 4 needs phase 3's pause route to reach the chart.

## Decisions taken (2027-01-01)

The draft's open questions below are settled with their recommendations; any of them can be reopened later.

## Open questions (with recommendations)

1. **Store file format.** The design says JSON (`<mod-id>.json`, `ids.json`), but the runtime has no JSON library;
   toml11 reads and writes. Recommend TOML (`.toml` names), with design 13 updated in step 8.
2. **Developer guard.** Recommend a separate build variant (`-TableGuard`, `build/guard`) used only by the `guard`
   check, over guard code in every build behind a runtime switch, which would cost a branch on every non-constant
   load.
3. **Where the id map lives.** Recommend the installation-wide `USA/ModSaves/ids.toml` as the authority, with a
   snapshot per save folder. Ids must be known before the card is read.
4. **Visible extended entries in phase 4.** Recommend forcing `visible = false` until each system's phase. The
   pickers, file roles and side blocks they need are `[[unmapped]]` hooks of phases 5-9.
5. **`opga.save` in phase 4.** Recommend including the small `get` / `set` / `keys` binding. The store and the `save`
   capability exist, and phase 3 F8 deferred the API to "later phases". If time presses, drop it: the store format
   already has a section for it.
6. **Tables region placement.** Recommend a fixed base at `0x81800000`, reserved before the arena (the bundled blocks
   move up; only check expectations change), over the top of mod RAM, where the base would move whenever a capacity
   changes.
7. **`write` bounds.** Recommend per-row words kept at the vanilla value until their side-block hooks land (G7), so
   later phases enable rows without retranslating. The alternative is leaving them as immediates and retranslating
   then.
8. **A Dolphin run.** Recommend none in the automated checks: `gci-check` plus the vanilla-runtime cross-load. If the
   user has Dolphin, one manual load of a `card-dropin` GCI is a nice-to-have, listed in the as-built note.
9. **Vanilla mask-flag edits** (G8). Recommend refusing them with a warning. Making `mask_bits` honour vanilla edits
   would change `1 << id` for vanilla ids at shifts that feed several tests (`8007665C`). That is a risk to identity
   for little gain, since the affected fields are new-save defaults and variant sets.
