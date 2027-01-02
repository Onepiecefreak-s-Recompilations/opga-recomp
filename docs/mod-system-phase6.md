# Mod system phase 6: characters

Status: complete (2027-01-01); as built in design `docs/mod-system-design.md` 17.10, what it left in 18.1. Started after
phase 5 (design 17.9, plan `docs/mod-system-phase5.md`). Commits: plan `2d9a8b4`; step 1 `20e143e` (merge `14ec85c`),
step 2 `a4fa8ae` (merge `34cf0c6`), step 3 `9638f4d` (merge `fd26f88`), step 4 `755cb27` (merge `e67f3a0`), step 5
`9f85d4d` (with the step 6 note `2da32b5`), step 6 `b3eac9e`, step 7 `73106b2` (steps 5 and 7 with P198 `aab204a` and
P219 `deac1ff` merged in `303995b`), step 8 `0318851` (merge `d7c8930`), step 9 `a910ec4` (merge `759ac32`), step 10
`b86827f`, step 11 `439eea2`, step 12 `28c4468` (merge `34c6de9`); the fixes P190 `f97bb33` (merge `8d97d6c`), P192
`2614b38` (merge `f98b1d9`), P194 `7d7d4d7` (merge `cdc78a7`), P196 `5651124`, P218 `8497b91`, the cleanup merge
`c0da750` and `2106105`; step 13 the docs commit "Docs: mod system phase 6 as built (design 17.10, 18.1)", the
`guard-chara` case and the phase tier (ledger P185). The decisions below were taken (the user asked that the phases
run back to back); see "Decisions taken". Each step has its "As built" note.

Phase 6 of `docs/mod-system-design.md` 18.1 adds the following on branch `feature/mod-system`, one commit per verified
step, on top of phase 5:

- **fighters with their own ids** (12.2, 12.2.1): a `character` registry entry with its id (0x20-0x3F, then
  0x60-0x7F), an optional `base`, its own code in the tables and every file the game forms from that code, its stats,
  own supports and default state, playable in every Grand Battle mode through the character select;
- **file roles** (12.2 `[files]`, 12.2.1 `[files.menu]`): the battle packs `a` / `b` / `c` / `d`, the select portraits,
  the Grand Battle portraits, the versus picture, the Command Chart names and the Secret Attack model, each a whole
  file, a derived pack (a vanilla or mod pack with pack entry edits) or the base's file;
- **costumes as their own content** (12.2.8): the `costume` registry, `content/costumes/*.toml` for any fighter,
  vanilla or extended, the `costume.*` hook points, the five-slot row readers (`fighter.model`,
  `fighter.head_offset`, `fighter.part_records`, `fighter.costume_branch`) and the scrolling costume picker of the
  character select;
- **voice sets** (12.2.5): event kinds mapped to sound cues through `fighter.voice`;
- **AI providers** (12.2.6, A.12): `ai.tick`, `ai.choose_command`, `ai.select_mode`, `ai.choose_target`;
- **the Command Chart** of a new fighter (12.2.3 "Command Chart"): its 27 name pictures from a file or from `lang/`;
- **character select pages** (12.1 item 5, A.4 `select.characters`): the vanilla page as it is, Z to runtime pages of
  visible extended fighters;
- the base-keyed switches and special slots that make a based fighter behave as its base (`fighter.special.*`,
  `character.support_class`, `character.flag_set`, `character.entrant_masks`, the voice and AI switches);
- `tools/chara-status.mjs`: `_status.bin` as `status.toml` and back (12.2.3 level 1, the first of the moveset codecs).

Phases 4 and 5 built what this phase stands on (design 17.8; `docs/mod-system-phase4.md`, `docs/mod-system-phase5.md`):

- the `character` registry (24 vanilla entries, extended ids 0x20-0x3F / 0x60-0x7F in `USA/ModSaves/ids.toml`),
  `content/characters/<name>/character.toml` (`base`, `save_fallback`, `visible`, `[flags]`), entries hidden until this
  phase; `visible = true` honoured for stages since phase 5 step 9, still a note for characters;
- the 27 relocated character tables filled from the base (17.8 item 11): `character.code` `0x802EF490` and
  `character.code_copy` `0x80317D18`, `character.attributes` `0x802EF460`, `character.model_number` `0x80300DF0`,
  `character.part_visibility` `0x802E97F4`, `character.head_offset_y` `0x803025F8`, `character.special_hooks`
  `0x803009D8`, `character.table_entry` `0x80302448` (the voice bank word), `character.sound_id_offset`
  `0x80302568`, `character.secret_attack_files` `0x80348020`, `character.own_supports` `0x802EF140` (searched),
  `character.start_stats` / `start_exp`, the select grids `0x803180A8` / `0x80318108`, the BattleData body tables and
  `texman.slots` (256 slots; `texture_slot`: extended index i to slot 0x48 + i in the select);
- the widened bounds, the quirk flags of every character `eq` / `tree` / `mask` / `split` row (copied from the base),
  the `data_slot` split quirks that keep 0x18-0x1B the DATA cells with extended ids from 0x20;
- the extended record (character results, progress, costume art, states routed from 0x18), the mod save store with the
  costume owned bits by costume string id (`Store::CostumeOwned` / `SetCostumeOwned`), the sanitiser (`save_fallback`
  of an added fighter in the five `[[record_field]]` rows);
- table patches on registry ids (`character.start_stats` by `"<mod>:<name>"`);
- phase 5's patterns, reused here: a base as the template of an extended entry (H1), canonical file names composed into
  `oga2.apf` (H2, H3), thunks written into a relocated table instead of a wrap (H7), base-keyed providers that run the
  base body with the id swapped for the call (H6), runtime-owned texture indexes served by a runtime-tier handler on
  `TexMan::Get` `802CC200` (phase 5 step 9 RQ10), runtime select pages with an indicator and a mouse-menus view (H11),
  direct test entries and probes (H14);
- phase 3's text service (pictures of group 0xB keys 0x110-0x1FF) and sound service (cues: streams in `oga_bgm.afs`
  0x8000 + i and in `eventeng.afs` 0xA000 + i, `game_sound` ids below 0x4000).

Memory rule (user decision; phase 3 F15). This is a PC recompilation with no memory limit. Nothing in this phase
measures, budgets or fits memory: packs, costume records, pictures, thunks and side blocks take what they need.

## Facts this plan rests on (Ghidra project `opga`, read-only, 2027-01-01)

Read for this plan through the ghidra-mcp agent and one disassembly; step 1 files the new ones in the vault.

- **File names from the code.** Every per-character file but three is formed from `PrjRoot::GetCharaCode` `80073784`
  (`0x802EF490 + 4 x id`, no range check), so the relocated code row names them:

  | File | Function | Format | `GetCharaCode` call |
  |---|---|---|---|
  | `chara/%s%s%s_%s%dp_%s.pac` | `MakeCharaPacPathVariant` `8003FD64`, `MakeCharaPacPath` `8003FE64`, `CharaLoad::RequestCharaPac` `80040000` | `0x802EDF80` | `8003FE14`, `8003FEE8`, `800400E8` |
  | `battle/pause/cmd_%s.pac_%s` | `CommandListLoad::Update` `80161D70` (second `%s` the language) | `0x8031210C` | `80161DCC` |
  | `battle/vs/eng_%s_%dp.pac` | `VSCall::StartLoad` `8007B09C` | `0x802F0728` | `8007B170`, `8007B214`, `8007B2BC` |
  | `BUFF/char/char_sel_%s.pac` | `KSCharSelect::LoadCostumePac` `801BA25C` | `0x803181B8` | `801BA3D4` |
  | `BUFF/char/%s/sp_%s.pac` | `KSBattleMenu` `LoadPortraits` (`801B08B0`), `OpenPortraits` (`801B1694`) | `0x80318008` | `801B0898` / `801B08A4`, `801B167C` / `801B1688` |
  | `BUFF/char/char_sel_%s.pac` | party select `StateSelectFighter` `801810FC`, `OpenDetailPanel` `8018F7A0` | `0x8031794C` | `801810F0`, `8018F794` |
  | `BUFF/nskill/%s_nskill.pac` | `LoadStateNewSkillPac` (`801875F4`, level-up) | `0x80317A0C` | `801875E8` |

  Not from the code: `secret_msg/char%02d.pac` (`SecretMsg::Init` `801F44C8`, `0x8031B460`: the first notice index
  0-0x17 that `IsNoticeQueued` reports), the Secret Attack files (`EsotericDataload::RequestSecretFiles` `80148604`:
  name pointers `0x80348020` + 0xC x id, a second table `0x80348140` + 8 x id and a sound table `0x80348200`, the last
  two not rows of `tables.toml`) and `support/%s.pac` (`RequestSupportPac` `8003FCF0`, name from `GetSupportEntry`).
  No loader of `battle/window/<chr>_1p.pac` exists: `BtlWndLoad::Update` `800B0D20` loads only `btl_wnd.pac` and no
  `_1p` string is in `main.dol` (the vault's HUD line, entities/battle-flow-and-hud, is not backed by code).
- **Battle load.** `Chara::UpdateLoad` `80023228` (step machine on fighter +0x90) requests `RequestCharaPac(fighter
  +0x94, slot, +0xC id, +0x10 costume, flags)` for slot 2 (`c`), slot 0 (`a`), then slot 1 (`b`) or slot 3 (`d`), then
  the support pack unless fighter +0x14 is 0x37. Flags 1 / 2 from `BattleParam::GetPlayerFieldB4` (`_w` / `s`), 4 from
  `GetPlayerFieldA4` (`_e`).
- **A missed id test in the path builders.** `MakeCharaPacPath` `8003FE64` sets n = model variant + 1
  (`bl 80098678` `8003FE90`, `addi r29,r3,1` `8003FE98`), then for letter 1 (`b`) runs a compare tree on the character
  id r28 (`8003FEB4`-`8003FED4`: `cmpwi 2`, `cmpwi 0`, `cmpwi 5`) that keeps n for ids 0, 1, 3, 4 and writes n = 1
  (`8003FED8`) for every other id, and n = 1 for letter 2 (`c`, `8003FEE0`). No `tables.toml` row covers it (the R5j
  sweep followed fighter +0xC, not a path builder's argument); `MakeCharaPacPathVariant` and `RequestCharaPac`
  (`cmpwi r23,1` `8004007C`) carry the same test. An extended fighter therefore always loads `_1p_b`.
- **CharaSpecial.** `CharaSpecial::Init` `8008229C`, `Release` `80082258`, `Update` `80082214` are `void f(Fighter*)`,
  load `0x803009D8 + 0xC x fighter[+0xC]` +0 / +4 / +8, test the word for 0 before `bctrl` (Init at `800822BC` /
  `800822C0`) and check no bound. Callers: `SetupFighter` `800365FC`, `ReleaseFighter` `80035C04`, `UpdatePreAction`
  `80035AAC`.
- **Voices.** `CharaParam::PlayVoice(fighter, slot)` `80097834`: id = `PickVoiceId(fighter +0x1E8, slot)` `80091F68`
  (`80097860`; `_status.bin` +0x40 + 4 x slot, one of two ids), return on 0xFFFF, then **always** + `GetCharaSoundIdOffset
  (+0xC, +0x1C)` (`8009787C`, u16 `0x80302568 + 6 x id + 2 x variant`), a 4-slot 60-frame repeat guard,
  `BattleSound::PlayPositionalWithOption` `80097940` -> `PlayPositional` `800A6264` (category `GetSoundCategory`
  `800A6594`). A stream id such as 0xA581 falls to category 0 (`id >> 7` = 0x14B hits the default), so `BattleSound::
  Update` `800A7CDC` plays it with `Sound::PlayWithVolPan` `80231928`, which tries `LsStream::Play(id, 1, -1)`
  first: a cue stream id reaches the stream player on this path, shifted by the fighter's offset. The intro and win
  lines: `SetPhase` `800217B8` calls `PickWinVoice` `80099468` (`80021B84`) and `PickIntroVoice` `80098F8C`
  (`80021C50`, `80021D78`) and the adventure pickers `80098764` / `8009891C` / `80098B44` / `80098CE0`, and plays each
  result with `BattleSound::PlayVoiceStream(fighter +0x6878, id)` `800A7154` (`80021B90`, `80021C5C`, `80021D84`):
  a type-3 entry, `LsStream::Play(id, 1, -1)` with no offset. For an id above 0x17 the switches take their default: a
  random line of `_status.bin` +0xE0 (8) or +0xF0 (3, both fighters with +0x118 bit 0) for the intro, +0xA0 (6) or
  +0xAC (4) for the win, -1 for an empty list.
- **AI.** `AISystem::SetAiMode(mode)` `8002000C` writes the globals `0x803F7DF0` / `0x803F7DF4` / `0x803F7DF8` = mode
  and `0x803F7DFC` / `0x803F7E00` = 1 (not a per-fighter field; callers `SetupFighter` `8003633C`-`8003639C` (9 calls),
  `SetCpuBehavior` `800A9448`-`800A9498`, `HandleArmorDamage`, `Init` `800AC62C`). Per frame: the Chara task update
  `80022E80` -> `UpdatePreAction` `80034E4C` (`80035748`) -> `AISystem::UpdateAiMan` `80020564` (AI_MAN fighter
  +0x1D8; only while the round is in play and AI +0x18 != 0; applies a pending mode) -> `CpuAI::Update` `800177A0`
  (`800205E4`) -> `UpdateActionStep` `80008BB0` (`80018368`, `80018480`). `CpuAI::SelectAttack(ai, opp, mode)`
  `80010390` and `SelectChaseAttack(ai, opp)` `80010F4C` return 1 / 0 and on success write the u16 AI attack id at ai
  +0x20, the next step at ai +0x34 (0xB, 0xE or 0x12) and 0 at ai +0x14, checking `CharaParam::HasActionEntry(ai +0x9C,
  action)`; the pairs come from `0x803F7DA4`-`0x803F7DE0`. Callers: `UpdateAttackDecision` (4), `DecideNormal`
  `80014F2C`, `UpdateActionStep` (6); `UpdateChase` `8000BB5C`. The AI's tests of the **opponent's** id (AI status
  +0xAA: 22 calls of `AiPlan::IsExemptAttack` `8001F52C`, `SelectAttack` `800105E0` / `8001071C`, `SelectChaseAttack`
  `80010FBC` / `800110B4` / `80011178`, `IsChasePreferred` `8001C9A8` ...) have no rows (vault:
  references/character-ids "Signed fields and the AI's character tests").
- **Character select.** Pad record `0x80392430 + 0x34 x port` (held +4, trigger +8, repeat +0x10). The grid
  (`KSCharSelectCursor::UpdateGrid` `801B6E40`, state 0) reads trigger A 0x8000 (`801B6FE0`), Y 0x40000 (`801B709C`), X
  0x20000 (`801B70C8`), B 0x10000 (`801B754C`), held 0x10 (analog L, the hidden L) with A (`801B6FF4`) and the
  directions; no `rlwinm.` test of Z 0x80000, digital L 0x100000 or digital R 0x200000 is in `801B2D98`-`801C1218`.
  Cells: 0x2C bytes at select work +0x31F88 (+0 value, +4 picture id, +8 state); `BuildCellList` `801BD518` takes
  every value from 0x18 up without a record check. Faces: index id + 0x38 (`StatePlaceCells` `801BF9A0`; locked: picture
  id + 0x38 `801BF92C`; DATA id + 0x39 `801BF964`; "?" 0x55). Name: `KSCharSelectCHGraph::SetCharacter` `801B2D98`
  sprite +0x10 = id + 0x56 (`801B2E5C`, `801B2FC8`); portrait graph +0x44 = 6, +0x4C = id (`801B2F34`); in the costume
  state `UpdateGrid` sets +0x44 = id + 0xD (`801B741C`, `801B7454`) and the name id + 0x56 (`801B74E8`).
  `LoadCostumePac` `801BA25C`: `TexMan::Open(0xD + id, 5)` (`801BA2C4`), closes the other groups 0xD + i of ids
  0-0x17, no range check. An extended id at these sites reads another picture (face 0x38 + 0x20 = 0x58 is a vanilla
  name) or another texture group.

## Decisions (where this plan narrows or fixes the design)

- **I1. A based fighter is its base under a new id; a base is optional.** Phase 4 fills every character table row, the
  quirk flags and the extended record of an added fighter from its base. Phase 6 adds the fighter's own code, files,
  names, stats, supports, voices and costumes over those rows (I2-I9) and makes the base's behaviour complete for the
  new id (I11, I12). A fighter **without** a `base` takes the body rows (height, offsets, BattleData words, the part
  records) of the documented template `vanilla:luf`, no quirk flag, no CharaSpecial word, support class 0 and attribute
  count 0 (its costumes fill the slots, I5); it must give the file roles `a`, `b`, `c` and at least one costume, or it
  is refused with a report error naming the missing key. The report lists every row a base-less fighter took from the
  template.
- **I2. Canonical code.** The runtime writes `x<id>` (lower-case hex, `x20`) into the fighter's rows of
  `character.code` and `character.code_copy`, so every code-formed name of the facts table is canonical: `chara/x20_
  <n>p_<lod>.pac`, `battle/pause/cmd_x20.pac_eng`, `battle/vs/eng_x20_<n>p.pac`, `buff/char/char_sel_x20.pac`,
  `buff/char/x20/sp_x20.pac`. No vanilla code starts with `x`; three characters and a zero fit the 4-byte row. The
  content's `code` key is an authoring name shown in the report, never written. Why: as H2, a mod's own letters could
  collide with another mod's and would change every file name of the fighter.
- **I3. File roles, each always served.** `[files]` `a` / `b` / `c` / `d` and `[files.menu]` `select_portrait`,
  `menu_portrait` (`sp_`), `vs`, `command_chart`, `secret_model` each take a path in the mod (a whole file), a table `{
  from = "vanilla:<code>" | "<path>", edits = "<file>.pack.toml" }` (a derived pack, phase 2 pack entry edits) or
  nothing. A role left out is served under the canonical name with the base's bytes (the composer adds the name as a
  second entry over the base's data), so code-formed names never miss. Per costume the roles that carry n (`a`, `d`,
  `b` for a fighter with `pack_b_per_costume`, `vs`, `secret_model`) come from the costume (I5). `new_skill`
  (`nskill`, Grand Adventure level-up), the party select portrait and the unlock notice are phase 7 roles; the content
  may name them, they are kept and reported as "read in phase 7".
- **I4. The missed path-builder tests become quirk rows.** Step 1 adds a `tree` row for `8003FEB4`-`8003FED4` and the
  equal trees of `MakeCharaPacPathVariant` and `RequestCharaPac`, flag `pack_b_per_costume` (vanilla 0, 1, 3, 4),
  copied from the base and settable in `[flags]`, after a census (RQ1) of the character-id compares the R5j sweep could
  not see: ids passed as arguments (path builders, BattleData getters, the voice pickers' default lists, the select's
  `801B70F0`-style `>= 0x18` tests that are not DATA tests) and per-id tables outside the map (`0x80348140`,
  `0x80348200`). Each hit becomes a row, or a `kept` line with its reason.
- **I5. Costumes as in 12.2.8, in full for the character select and the battle.** `content/costumes/<id>.toml` (or
  under the fighter's folder) with the keys of 12.2.8; the `costume` registry (vanilla `vanilla:<code>/<index>`); an
  extended fighter's costumes fill its slots 0-4 in list order (rows of its relocated model-number, part-visibility and
  head-offset tables; attribute count = slots filled), further costumes and every mod costume of a vanilla fighter
  take index 5 up (model number index + 1); hook points `costume.list`, `owned`, `model`, `files`, `label`, `logic`,
  `unlock`; wraps `fighter.model` `80098678`, `fighter.head_offset` `800AD3F0`, `fighter.part_records` (five inline
  readers, `InitShapeTable` `80036B48` with the one-shot for `SetShapeVisibility` `8003643C`), `fighter.costume_branch`
  (`CmdBranch` `80023E50`, condition 0x21). Owned bits of extended costumes are store fields (phase 4 API). Files are
  served as `chara/<code>_<n>p_<lod>.pac`, `battle/vs/eng_<code>_<n>p.pac`, `esoteric/<name>_<n>p.pac`.
- **I6. Pickers in this phase: the character select, its random pick and the Tournament roll.** `select.costume_list`
  on `OpenCostumeList` `801B3F68` (five rows, the window scrolls, labels from `costume.label`), the random pick
  `801B7850` and the Tournament CPU roll `801BE6BC` read `costume.list` / `costume.owned`; `select.costume_pac` on
  `LoadCostumePac` `801BA25C` loads an extended fighter's portrait pack into slot 0x48 + i (`texture_slot`) and a
  costume's own select picture. `adventure.party_costumes` (party select) is phase 7, the Treasure viewer's Z and the
  Arena / Costume Art pictures phase 8: there an extended costume is not offered, a vanilla costume works as before.
- **I7. Voice sets are cues.** `[voices]` in `character.toml` maps event kinds (`intro`, `intro.<opponent>`, `win`,
  `win.<opponent>`, `continue`, and the 24 `_status.bin` slots by name: `attack1` ... `hurt`, `ko`, `super`,
  `secret`, `taunt`, from the R2b slot names) to cue ids of the phase 3 sound service (a stream cue, a `game_sound` id
  of a loaded bank, or `vanilla:<name>`). `fighter.voice` is a provider keyed by fighter with two parts: the **line
  pickers** (`PickIntroVoice` `80098F8C`, `PickWinVoice` `80099468`; their answer goes to `PlayVoiceStream` as it is)
  and the **slot pick** (a wrap of `PickVoiceId` `80091F68`, context the slot; an answered stream id has the
  fighter's `GetCharaSoundIdOffset` subtracted, so the add at `8009787C` gives the cue's own id). `vanilla()` is the
  game's body. The default provider reads the voice set; with none the game runs. The four adventure pickers are
  wrapped with the same point but only reached in Grand Adventure (phase 7 checks them). **Not in phase 6:** the MusyX
  mod bank writer (a fighter keeps its base's `c` bank or ships a whole `c` pack it built itself; a new bank needs a
  free group 0x5F-0x7F, vault references/musyx-banks "Writing a new sound") and `treasure.voice_group` (phase 8).
- **I8. AI providers on the traced entries, a profile later.** `ai.tick` (event after the base body of
  `AISystem::UpdateAiMan` `80020564`, per CPU fighter, read-only view of AI_MAN), `ai.choose_command` (provider keyed
  by the AI's fighter on `SelectAttack` `80010390` / `SelectChaseAttack` `80010F4C`: answer an AI attack id and next
  step from the pairs table, or `vanilla()`; an answer the fighter has no action entry for is refused with a script
  error and the game's pick runs), `ai.select_mode` (provider keyed by fighter where the pending mode is applied per
  AI_MAN inside `UpdateAiMan`, RQ6; `SetAiMode` itself writes globals, so it is not the key), `ai.choose_target`
  (provider keyed by fighter on `ChooseTarget` `8001E4C4` / `ChooseTargetAndAttack` `8001EC98`, whose default is the
  base's case by the I12 swap). The data **AI profile** of 12.2.6 (mode weights per level, preferred commands) is not
  built: a script provider is the profile until the data format is designed on real providers (listed in 17.10).
- **I9. Command Chart.** Role `command_chart` (a whole `cmd_x20.pac_eng`, a derived pack, or nothing); when the mod
  gives `lang/` keys `chart.<fighter>.0` ... `.24` instead, a runtime-tier handler on `TexMan::Get` answers the chart's
  group (the free group `CommandList_Load_Init` opened, pause work +0xD4) with text-service pictures for indexes 0-24
  (25 / 26 stay the file's or the base's "Cannot be used." / "? ? ?"); group 0xB (the pause font) is loaded in the
  battle pause, so the service can draw. The command ids of the support, Super and Secret rows are the fighter's
  `_status.bin` (+0x12-+0x19); `third_super` is the phase 4 flag copied from the base.
- **I10. Character select pages.** The vanilla page is unchanged. `select.characters` (list over `BuildCellList`
  `801BD518`, after the base body) can hide vanilla cells (value -1, state 4, face flag 0x2000000 as `select.stages`)
  and move them; the DATA row stays. Visible extended fighters fill runtime pages of the same 4 x 6 grid in registry
  order; **Z** (menu bit 0x80000, read nowhere in the select) switches vanilla -> 1 .. n -> vanilla while every cursor
  is in state 0 and idle; an indicator is drawn by the runtime and mouse-menus' character select view gets the page
  arrows. A runtime cell holds value = id (open) or -1 (locked), +4 = id, state from the extended record. Pictures: the
  face, name and portrait of an extended id get runtime-owned indexes of their groups (RQ8 settles the free range of
  group 5 and of the portrait group) served by a runtime-tier `TexMan::Get` handler, the name index of `SetCharacter`
  `801B2D98` and of `UpdateGrid` `801B74E8` moved to them by a wrap (the game's id + 0x56 would show a vanilla
  picture). Sources: `[files.menu]` PNGs `face`, `name`, or the base's pictures, or a text-service name picture.
- **I11. Base-keyed character switches** (the H6 pattern). `PickIntroVoice` / `PickWinVoice` (jump tables on the
  id), `ChooseTarget` / `ChooseTargetAndAttack` (AI_MAN +8) run their base's case for an extended fighter: the wrap
  writes the base id into the id word for the length of the base body and restores it (RQ9 confirms no callee keeps
  or writes it). `character.support_class` answers the registry field (copied from the base), `character.flag_set` the
  `pirate` field, `character.entrant_masks` the mask fields. Without an extended fighter in the battle every wrap is its
  base body.
- **I12. Special slots are thunks in the relocated table** (the H7 pattern). `fighter.special.init` / `release` /
  `update` are providers keyed by fighter; for each (fighter, slot) with a provider the runtime writes a thunk into the
  fighter's row of the `character.special_hooks` copy before the first guest instruction; `vanilla()` runs the word
  the row held (the base's function) or nothing for 0 (the game tests 0 itself). No wrap, no codegen change.
- **I13. Stats, supports, default state.** `[stats]` writes the fighter's `character.start_stats` / `start_exp` rows
  (the phase 4 table patch path); `supports = ["vanilla:<support>", ...]` writes its `character.own_supports` record
  (searched, up to the vanilla row length); `[unlock] default = "open" | "locked" | "hidden"` sets the extended
  record's default state. Adventure conditions (`adventure.level:...`), unlock events and the extended notice
  (`record.unlock_notice`) are phase 7: unlocking happens in Grand Adventure; a script may call `opga.record` only
  from phase 7. `visible = true` is honoured for characters from step 7 on (the pages exist).
- **I14. Supports stay vanilla in phase 6.** A fighter names vanilla supports (I13). Extended supports (`support.toml`
  written as `.spd`, the `object_type` flag `support_actor`, `select.supports` pages, `support.icon`) move to phase 9
  with the statuses and items their attacks use (R10d-f). Phase 4 17.8 item 24 named phase 6 for the `object_type`
  registry; this plan moves it (Decisions taken 11).
- **I15. Moveset text: `status.toml` first, offline.** `tools/chara-status.mjs` is a Node port of
  `programs/ModResearch/r2/r2st.py` (`_status.bin` <-> `status.toml`, the 79 vanilla files byte for byte). A mod ships
  the `.bin` it built into a derived `a` pack (`edits`), as phase 5's tools did. `moves.toml`, `hits.toml`,
  `firearm.toml`, `hurt.toml` and their runtime compile stay design (17.10 "Not built"), as do the rule filters
  `fighter.command_*`, `fighter.action` and `fighter.variant`: they serve new moves, not new fighters, and the raw
  entries of a derived pack already carry any moveset.
- **I16. Test entry and probe** (docs/test-entry.md "Adding an entry"), each added by the step that needs it:
  `p1=<mod>:<name>` / `p2=...` string ids (step 1), `p1costume=<costume id>` (step 4), `OPGA_TEST_CHARA_PROBE=<frames>`
  (step 1): the pack requests of `RequestCharaPac` (slot, letter, path, served from), then at the fight anchor + N per
  fighter: +0xC, +0x10, the code row, `GetModelVariant`, `GetCharaHeadOffsetY`, the part record words, the three
  CharaSpecial words, the `table_entry` word, `sound_id_offset`, the quirk flags set for the id; and each voice played
  (`PlayVoice` slot and id, `PlayVoiceStream` id) and each AI pick (`SelectAttack` results) as they happen. The
  Command Chart is reached with the existing `DIRECT_CHART_PAD` presses after the `versus` anchor; the costume list
  with a `+s:A` press on `fighter_select`.

## Steps

Each step ends with the **fast tier**:

- the translate stage only when codegen changes (`tables.toml` rows, a new `sites.toml` wrap); `dotnet test` only when
  the translator changed;
- `node tools/check-tables.mjs`, `node tools/check-sites.mjs`;
- `tools/build.ps1` build, `ctest -R '^opga_'` through `build/all.ps1`;
- `node tools/mods-check.mjs headless`;
- the m1 gate;
- only the game cases the step adds, and those whose route it touches (named in the step, `OPGA_MODS_CHECK_ONLY` per
  case);
- one commit; one ledger point, verified by opga-verifier.

No whole-suite run in this phase (user, 2027-01-01: areas phase 6 does not touch, such as the title-screen file
replacement, are not rerun). Step 13 runs the **phase tier** once.

Game cases go straight to their test point: `OPGA_TEST_ENTER=versus:p1=<mod>:<name>,...` with
`OPGA_TEST_CHARA_PROBE` and `OPGA_TEST_FORCE=ko:p2@frames=N`, `fighter_select` with `+s` presses for the select and
costume cases, `stage_select` where the route passes the select, the `DIRECT_CHART_PAD` presses for the chart; never a
menu replay. Headless cases (`--mods-check`, report rows, unit tests, probes) are preferred over screenshots; a
screenshot case runs 3 times and compares a region, never the whole frame. Roots are under `build/mods-check-tmp/`
with fresh test cards; nothing reads or writes `build/native/UserData` or the user's card. Ghidra is read-only in
project `opga` (through the ghidra-mcp agent); RQ = Ghidra question, TQ = runtime or translator question. Each RQ is
a small lookup for its step, filed in the vault by that step.

Steps are sized for one worker of about 30-60 minutes. **Parallel groups**: the steps of one wave touch disjoint
files except additive hunks in `mods/boot.cpp`, `projects/opga/sites.toml`, `tools/mods-check.mjs`,
`docs/test-entry.md` and `runtime/tests/mods/README.md`, which the orchestrator merges by hand; each runs in its own
worktree. A wave starts when the waves it depends on are merged.

| Wave | Steps (parallel) | Depends on |
|---|---|---|
| W1 | 1, 12 | phase 5 |
| W2 | 2, 3 | W1 (step 1) |
| W3 | 4, 6 | W2 (4: 2 + 3; 6: 1) |
| W4 | 5, 8 | W3 (5: 4; 8: 2) |
| W5 | 7, 9 | W4 (7: 5 + 6; 9: 1) |
| W6 | 10, 11 | W1 (both only need step 1; scheduled last for review load) |
| W7 | 13 | all |

### Step 1: the extended fighter plays as its base

Goal: `versus:p1=<mod>:<name>` with a hidden fighter based on `vanilla:luf` runs a round as Luffy does, and the
path-builder tests of I4 hold for the new id.

- RQ1 (census, offline with the R5k / R5j decoders or the ghidra-mcp agent): every compare with an immediate 0-0x17
  or 0x18 / 0x1C of a register that holds a character id passed as an argument or loaded from a non-fighter object in
  `CharaLoad` `8003FBF4`-`80040000`, `BattleData` `800AD3B4`-`800AD450`, `VSCall`, `BattleTitle`, `EsotericDataload`,
  the voice pickers `80098764`-`800994E4`, `CharaStateFx` and `KSCharSelect`; every per-id table a function indexes
  with the id (`mulli` / `rlwinm` + `add`) outside the map, starting with `0x80348140` and `0x80348200` of
  `RequestSecretFiles` `80148604`. Each hit is a `[[quirk]]` / `[[table]]` row or a `kept` line.
- `projects/opga/tables.toml`: the rows of I4 and RQ1; `pack_b_per_costume` as a registry field (named in
  `runtime/src/mods/registries/character.toml`'s header, derived by the translator from the tree).
- `versus:p1=` / `p2=` string ids (`mods/test_entry.cpp`), `OPGA_TEST_CHARA_PROBE` (`mods/chara_probe.{h,cpp}`, armed
  in `mods/boot.cpp` beside the stage probe).
- Checks:
  - check-tables: the new rows proven, 0 unlisted; unit `TablesFlagsTests` sees `pack_b_per_costume`,
    `opga_registry_tests` copies it from the base;
  - game `chara-base` (fixture `chara-base`: `chara-base:luf` 0x20 base luf, `chara-base:uso` 0x21 base uso; headless):
    `versus:p1=chara-base:luf`, probe at fight frame 180: P1 +0xC 0x20, the code row `luf`, requests `chara/luf_1p_c.pac`,
    `_1p_a`, `_1p_b` (costume 0) in that order, the CharaSpecial words and body rows equal id 0's, the flags of id 0;
    `ko:p2@frames=600`, `battle.end`; a second run `p1costume=1` asks for `luf_2p_b.pac` (the new row: it asked for
    `_1p_b` before);
  - game `chara-base-cpu` (same fixture): `p2=chara-base:uso` as the CPU, the round runs 600 frames without a fault,
    Usopp's `firearm_own_slot` flag set for 0x21, `ko:p2`.
- Fast tier with translate; game cases `chara-base`, `chara-base-cpu`, `fresh-save`, `registry-probe`,
  `hidden-select` (its route reads the select's character rows).

As built (`projects/opga/tables.toml` section "characters: argument-borne id tests (RQ1, phase 6 step 1)";
`runtime/include/mods/chara_probe.h`, `runtime/src/mods/chara_probe.cpp`, armed in `mods/boot.cpp` beside the stage
probe; `p1=` / `p2=` string ids in `mods/test_entry.cpp`; fixture `runtime/tests/mods/chara-base`; the game cases
`chara-base` and `chara-base-cpu` of `tools/mods-check.mjs`; tests `TablesFlagsTests`, `TablesManifestTests`,
`opga_registry_tests` `TestWords`; `docs/test-entry.md`):

- **RQ1 census.** Done offline on `main.dol` with the R5j decoder (`programs/ModResearch/r5j/ppc.py`; Ghidra was not
  needed): every `cmpwi` / `cmplwi` with an immediate 0-0x1C in `CharaLoad` 8003FBF4-80040158, the BattleData character
  getters, `VSCall`, `BattleTitle`, `EsotericDataload`, the voice pickers and `PickVoiceId`, `CharaStateFx` and
  `KSCharSelect*` (1482 compares), each register traced to its definition (argument, load, call result), and every
  `lwzx` / `add` of a lis-formed data address with an index register in the same functions, outside the map (28 hits).
  **16 rows**: the three trees of I4 (`pack_b_per_costume`, vanilla 0, 1, 3, 4: `8003FEB4` span to `8003FED8`,
  `8003FDE0` to `8003FE04`, `8004009C` to `800400C0`), ten `eq` rows `gum_gum_storm` (vanilla 0) and three tables. Kept
  lines are listed in the section (the voice pickers are the existing [[unmapped]] hooks of step 9; every CharaStateFx
  id compare already was a row; VSCall +0x54 is the call type; the select's cell values reach only the 0x18 split rows,
  the two 0-compares that are the lower end of 0-0x17, `StatePlaceCells` 801BF958 (only 0x18-0x1F reach it) and
  `StateCreateCursors` 801BF3D4 / 801BF454 (0 and 0x19 are markers; an extended start fighter is searched in the cells,
  step 6 RQ5)).
- **Gum Gum Storm** (not in the plan; found by following `UpdateGrid` 801B7050's cell-0 test to its reader):
  `KSTopMenu::SetSecretAttackValues` 801CF758 turns a side's +0x18 into 0 (Storm, after L+A) or 1 (Cannon) only for a
  side whose fighter is 0, nine tests over the result cases (jump table `0x8034939C`); `RequestSecretFiles` then picks
  `luf` / `lufa` by it. Without the rows a Luffy-based fighter (which has `secret_variant_self`) kept 0 and always got
  Gum Gum Storm. The test entry writes the side's +0x18 from the flag (`StormWord`): 1 for Luffy and a fighter with
  `gum_gum_storm`.
- **Secret Attack tables** (the plan's `0x80348140` / `0x80348200`, and a third): `character.secret_effect_files`
  `0x80348140` (8 per id: `esoteric/<code>_efc.pac` for variants 0 / 1, `lufa_efc`, `snjm` / `snjw`), `character.
  secret_sound_files` `0x80348200` (4 per id: `esoteric/sfx<code>.pac`, loaded for the opponent of a Luffy with the
  variant word set) and `character.secret_scene_entries` `0x803482B0` (4 per id: the scene pool entries
  `EsotericDataload::BeginSceneLoad` 80149528 allocates 0x18 bytes each, 0x24BC for Luffy; row 0x18 up are jump-table
  words `0x80149E54`..., which an extended id read as a count). The ids come from the secret attack work
  `*(r13-0x7628)` +8 / +0xC, not the battle parameter.
- **Translation.** check-tables 482/482, 0 unlisted, runtime literals 12 / 0 open (84 tables, 71 relocated, 193
  quirks); rewrites 172 quirk rows / 21 kept (159 before), 290 instructions (271), 67 flag tables (65; new
  `pack_b_per_costume`, `gum_gum_storm`); the region is `0x81800000` +0xF45A0 (+0x1200: three copies of 256 rows), the
  words at `0x818EECC0`.
- **`pack_b_per_costume`** and **`gum_gum_storm`** are registry fields like `face_hit`: the translator derives their
  vanilla ids; `runtime/src/mods/registries/character.toml` names them in its header. An added fighter copies them
  from its base; `[flags] pack_b_per_costume = false` works (fixture fighter `chara-base:zflat`).
- **`OPGA_TEST_CHARA_PROBE=<frames>`** in its own file: the pack requests (polled at Chara +0x94 each frame: the slot
  handles `RequestCharaPac` stores; the path at request +0xC; letter d is kept in slot 1, so the letter is read from the
  path), then at the fight anchor + N per fighter +0xC / +0x10 / +0x1C, `GetCharaCode`, `GetModelVariant`,
  `GetCharaSoundIdOffset(id, variant)`, `GetCharaTableEntry(id, variant)` (two arguments: `0x80302448[0xC id + 4
  variant]`, variant 0 when that word is -1), seven named rows, for each of the 31 id-filled character tables the
  vanilla rows equal to the id's row, and the character flags. "Served from" is the file log's (step 2 adds mod files);
  the voice and AI lines of I16 come with the wraps of steps 9 and 10.
- **Fixture.** `chara-base`: `chara-base:luf` 0x20 (base luf), `chara-base:uso` 0x21 (base uso), `chara-base:zflat`
  0x22 (base luf, `pack_b_per_costume = false`).
- **Checks** (2027-01-01, in `programs/Recomp-p5`; times of this worktree):
  - translate 7 s; `dotnet test` 921/921 (5 s, after `TablesManifestTests`' table count 81 -> 84); check-tables
    482/482 (1 s); check-sites 342/342 (1 s); m1 gate FINISHED (1 s); build 50 s (reconfigure) / 18-19 s incremental;
    ctest `^opga_` 46/46 (4 s); `mods-check` headless 43/43 (6 s).
  - game `chara-base` (72 s, two headless runs of 36 s): `versus:p1=chara-base:luf,p2=0`, probe at fight frame 180:
    P1 +0xC 0x20, code `luf`, requests `chara/luf_1p_c.pac`, `_1p_a`, `_1p_b` in that order; model variant, sound
    offset, table entry, the seven rows and the flags (`ai_item_4000_stop gum_gum_storm pack_b_per_costume
    secret_variant_self third_super variant_e_self`) equal P2's (id 0), every id-filled table's row equals vanilla
    row 0; `ko:p2@frames=600`, `battle.end`. Second run `p1costume=1`: `luf_1p_c`, `luf_2p_a`, `luf_2p_b`; its P2
    `chara-base:zflat` with `p2costume=1` asks `luf_2p_a` but `luf_1p_b` (the flag drives the rewritten tree).
  - game `chara-base-cpu` (36 s): `versus:p1=0,p2=chara-base:uso,p2cpu=1`: P2 0x21 `uso`, `uso_1p_c` / `_a` / `_b`,
    `firearm_own_slot=1` and `pack_b_per_costume=1`, no `gum_gum_storm`, rows equal vanilla 3; 600 fight frames, no
    fault, `ko:p2`.
  - routes: `fresh-save` 12 s (golden hash), `registry-probe` 9 s, `quirk-edit` 12 s (headless); `hidden-select` 16 s
    and `quirk-chart` 46 s (windowed, under the build lock).

### Step 2: canonical code and file roles

Goal: a mod fighter with its own `a` / `b` / `c` packs and menu files plays on its own files; a fighter without a
base is accepted with every role given and refused without.

- `character.toml` keys of I1-I3 and I13 (`name`, `code`, `[files]`, `[files.menu]`, `[stats]`, `supports`,
  `[unlock] default`) parsed by a character plan (`mods/chara_content.{h,cpp}`, as `stage_content`); the phase 4
  warnings for these keys go.
- `FillTableCopies`: the canonical code into `character.code` / `character.code_copy`, the template rows for a
  base-less fighter, stats, own supports; `secret_model` as a runtime string pointer in the `character.secret_attack_
  files` row (plus the RQ1 table rows, if any).
- `ComposeApf` step 3e: `chara/x<id>_<n>p_<lod>.pac` for every costume slot the fighter has (n from I5; step 2 uses
  the base's slots), `battle/pause/cmd_x<id>.pac_eng`, `battle/vs/eng_x<id>_<n>p.pac`, `buff/char/char_sel_x<id>.pac`,
  `buff/char/x<id>/sp_x<id>.pac`, `esoteric/x<id>_<n>p.pac`: mod file, derived pack, or the base's bytes (I3).
- RQ2: the battle unpackers (`CharaUnpac::UnpackUserBin` `800438CC`, `UnpackUserHit` `80043834`, `UnpackSoundWave`
  `80043AB4`, the model and motion callbacks) find entries by type and key only, so a pack named `x20` with entries
  named `luf_*` loads; the same for the portrait and chart packs.
- Report: a "Characters" section (string id, id, code, base or template, roles with source, stats, supports).
- Checks:
  - headless `characters` (fixture `chara-files`, plus `chara-bad`): report rows, canonical names, refusals (no base
    and no `a`, a path outside the mod, a pack edit on a missing entry, a costume-less base-less fighter);
  - unit `opga_chara_tests` (new): row writing per key, the template fill, canonical names, role resolution;
  - game `chara-files` (headless, `versus:p1=chara-files:red`): requests `chara/x20_1p_c.pac`, `_a`, `_b`, the file log
    serves them from the mod (derived `a` with one texture painted), `cmd_x20.pac_eng` served with the base's bytes
    on pause (`DIRECT_CHART_PAD`), `ko:p2@frames=600`;
  - game `chara-look` (windowed, 3 runs + one base run): the fighter's painted texture covers a region of the capture
    2 s after the round runs (`p2cpu=0`), agreeing between the runs and absent on the base run.
- Fast tier, no translate (unless RQ1 added a table); game cases `chara-files`, `chara-look`, `chara-base`, `archive`,
  `archive-many`, `fresh-save`.

As built (`runtime/include/mods/chara_content.h`, `runtime/src/mods/chara_content.cpp`; `PlanCharacters`, the stats rows of
`PlanTablePatches`, `characters::FillEntries` / `WriteRows` in `FillTableCopies` and `ConfirmCharacterFiles` in `mods/boot.cpp`;
the fighter files of `ComposeModArchives` in `hle/storage/dvd.cpp`; `ApfSource::charaFiles` / `aliases`, `ApfAliasRule` and step
3e of `ComposeApf` in `mods/archive_compose.{h,cpp}`; the character rules of `registry::ParseDeclaration` / `CollectContent` /
`Build` (`Declaration::roles` / `costumes`); `EntryInfo::defaultState` in `mods/extended_record*`; the report's "Characters"
section; tests `opga_chara_tests` (new), `opga_registry_tests`; fixtures `runtime/tests/mods/chara-files`, `chara-bad`; the
headless case `characters` and the game cases `chara-files`, `chara-look` of `tools/mods-check.mjs`; `docs/test-entry.md`):

- **RQ2** (Ghidra `opga`, read-only, decompiled 2027-01-01). `CharaUnpac::UnpackUserBin` 800438CC and `UnpackUserHit`
  80043834 load the entry (`FsmArchive::LoadEntryData`) and store it by the entry's key word (+0x10: 0-4 to fighter
  +0x150-+0x160, 0-0xB to +0x164 + 4 x key); `UnpackSoundWave` 80043AB4 (corrected in step 4: 80043AE8 is its `bl
  SoundRes::UnpackWave`) takes the bank from `GetCharaTableEntry(fighter
  +0x88, key)`. None reads an entry's or the pack's name. Seen in runs: packs named `x20_*` whose entries are named
  `luf_*` load and play (chara-files, chara-base), the chart pack `cmd_x20.pac_eng` opens, the versus picture
  `eng_x20_1p.pac` loads.
- **Canonical code** (I2). `WriteRows` writes `x<id>` into the fighter's `character.code` and `character.code_copy` rows
  after the fill, for every added fighter (`[mods] character 0x20 chara-files:red: character.code = character.code_copy =
  x20`). The content's `code` is shown in the report only.
- **Roles, each always served** (I3). `[files]` `a` / `b` / `c` / `d` name costume 0's packs (`chara/x20_1p_<lod>.pac`;
  costume 0's model number is 1 for every vanilla fighter, checked against main.dol), `[files.menu]` `select_portrait`,
  `menu_portrait`, `vs` (`battle/vs/eng_x20_1p.pac`), `command_chart`, `secret_model` (`esoteric/x20_1p.pac`); each a
  whole pack, `{ from, edits }` or nothing; `vanilla:<code>` as `from` names that fighter's file of the role.
  `new_skill`, `party_portrait`, `unlock_notice` are kept with a note ("read in phase 7"). Everything else the base has
  under a code-formed name is served under the canonical name by **alias rules** (`ApfAliasRule`, step 3e after the
  stage and fighter files): `chara/<base>(_w|s|_e)?_<n>p_<lod>.pac`, `battle/vs/eng_<base>_<n>p.pac`,
  `battle/pause/cmd_<base>.pac_*`, `buff/char/char_sel_<base>.pac`, `buff/char/<base>/sp_<base>.pac`,
  `buff/nskill/<base>_nskill.pac` (and with `secret_model` `esoteric/<secret name>(_<n>p)?.pac`). An alias is a new entry
  whose range reads the archive's own data (no copy; or the same host file or rebuilt bytes when a layer above changed
  the source); its first read is logged as the mod's. A role that is a plain copy of an archive file (`from` without
  `edits`) is an alias too, ordered before the base's rules so it wins the name. A role whose composition fails
  (zbroken's pack edit on a missing entry) is served by the base's alias with a report error; when oga2.apf is not
  composed at all, `ConfirmFiles` writes the base's code back into both code rows before any fighter loads.
  Luffy's 39 code-formed files (32 chara packs with the `_e` set, 5 versus pictures, chart, select portraits, menu
  portrait, nskill; less the roles) are served under `x20` for chara-files:red.
- **secret_model**: the nonzero words of the fighter's `character.secret_attack_files` row point at a runtime string
  `esoteric/x20` (mod RAM, owner `runtime:characters`); the variants of the base (Storm / Cannon) then share one name.
  Without the role the row keeps the base's pointers. No fixture sets it in a game run (no route reaches a Secret Attack).
- **No base** (I1). `registry::Build` refuses a fighter without a base that lacks `files.a` / `b` / `c` or a costume
  file (`content/costumes/*.toml` with `character` naming it, or `content/characters/<name>/costumes/*.toml`; step 3's
  registry reads them, step 2 only counts them). A taken one is filled from the template `vanilla:luf`
  (`FillEntries` gives FillCopies the template as base), then `character.attributes` 0 0, `character.special_hooks` 0 0 0
  and an empty own-support record; no quirk flag (the registry gives it none). The report lists the 27 template rows;
  roles left out are the template's files (aliases). The phase 4 fixtures that added fighters without a base
  (`registry-third`, the generated `registry-many`) now name `base = "vanilla:luf"`; `opga_registry_tests` gives its
  base-less adds the three roles and a costume.
- **Stats, supports, default state** (I13). `[stats]` (`level`, `hp`, `atk`, `def`, `spr`, `spt`, `itm`, `exp`) become
  `character.start_stats` / `start_exp` patch rows keyed by the string id (`PatchText`, before the mod's `patches/`, as
  stage music); `supports` (at most 6 vanilla supports) rewrite the fighter's record of `character.own_supports` (id,
  ids, -1); `[unlock] default` (`open` 0, `locked` 2, `hidden` 3) is `EntryInfo::defaultState`, applied to the progress
  row while the fighter is visible (characters stay hidden until step 7). `[unlock] condition` is kept with a note.
- **Fixtures.** `chara-files`: `red` 0x20 (base luf; a derived with `luf_1p.gmf`'s nine textures painted magenta:
  CMPR 0x18200-0x26A80 and 0x2AA80-0x2B480, RGB5A3 0x26A80-0x2AA80; b `red_b.pac` written by mods-check from the disc;
  c a plain copy; stats, supports `vanilla:kjg` / `vanilla:jon`, default `locked`), `tmpl` 0x21 (no base; a / b / c from
  zor; one costume file), `zbroken` 0x22 (a pack edit on a missing entry). `chara-bad`: the refusals and problems. A first
  try painted 0x200 bytes past texture 8 (0x2B480-0x2B680) and `LMHier::LoadModelPack` read 0xF81FF81F as a pointer.
- **Checks** (2027-01-01, in `programs/Recomp-p5`; no codegen or translator change, so no translate in the loop and no
  `dotnet test`; translate 8 s once after the branch switch):
  - build 52 s (first, CMake reconfigured) / 4-30 s incremental; ctest `^opga_` 47/47 (5 s; `opga_chara_tests` new);
    check-tables 482/482, 0 unlisted, 0 open runtime literals (1.4 s, with phase 6's 186bbb3 marker fix); check-sites
    342/342 (1.0 s); m1 gate FINISHED (1.1 s); `mods-check` headless 44/44 (6 s; `characters` new).
  - game `chara-files` (54 s: 36 s + 18 s, headless): P1 +0xC 0x20, code `x20`, requests `chara/x20_1p_c.pac`, `_a`, `_b`,
    each logged `[mods] oga2.apf:/chara/x20_1p_*.pac from chara-files`; a 713,612 bytes (luf_1p_a.pac 480,140 packed;
    FNV-1a 64 A29D68DBE3F67034, 1 entry operation), b 552,039 bytes, c an alias of luf_1p_c.pac; 39 aliases; zbroken's a
    served with luf_1p_a.pac's bytes; `ko:p2@frames=600`, `battle.end`; the chart run reads
    `battle/pause/cmd_x20.pac_eng`.
  - game `chara-look` (62 s, windowed, four runs of 15-16 s, under the build lock): 9,887 / 9,967 / 9,967 magenta pixels
    in the fighter box on the three runs, 0 with vanilla:luf.
  - routes: `chara-base` 73 s (now `x20_1p_c` / `_a` / `_b`, `x20_2p_a` / `_2p_b` with costume 1, `x22_1p_b` for zflat;
    every row but the two code rows equals Luffy's), `chara-base-cpu` 36 s, `archive` 30 s, `archive-many` 17 s,
    `fresh-save` 11 s (golden hash).
- **Fix P190: a code matched against chunk names.** Not every reader of the code forms a file name.
  `StageUnpac::UnpackStageTextures` 8012ACCC, the handler of stage pack entries of type 0x23, loads a per-character
  chunk (key word 2 = 1) into stage texture group 9 slot 6 + player when `strstr(chunk name, GetCharaCode(player's id))`
  finds the code (`GetPlayerCharacter` 8012AD58, `GetCharaCode` 8012AD5C, `strstr` 8012AD6C). Only `stage/sfx_a_0.pac`
  has such chunks: `stg_sfx<code>.tpl`, 24 of them, the 1P / 2P pirate flags. No chunk names `x20`, so for an extended
  fighter the slot stayed a zeroed TexMan record. `StageObjSfx::InitFlags` 80110B7C put that record on `sfx_flag1pShape` /
  `sfx_flag2pShape` (`TexMan::Get` 802CC200 has no "loaded" test). `LMDisp::LoadTexture` 802D1A98 then read a texture
  header at guest address 0 (802D1BC0), which was the unmapped touch inside `Battle::DrawPrimaryLists` on stage 0x12.
  The fix is a runtime-tier wrap on 8012ACCC (`mods/chara_stage.{h,cpp}`, `characters::StageCodeSwap`). For the length
  of the handler's body, each added fighter whose `character.code` row holds its canonical code holds its base's code
  instead (the template's without a base). The flag is then the base's. The handler forms no file name. Checks: the new
  unit case in `opga_chara_tests` and the game case `chara-stage-sfx`.
- **Fix P192: Secret Attack scenes match the code against scene names** (Ghidra `opga`, read-only, 2027-01-01). Three
  functions of EsotericScnplay read `GetCharaCode` of the secret work's ids (`*(0x803F8778)` +8 / +0xC; the scene
  object's +0xC is the attacker):
  - `InitAnimScheduler` 8014F5E0 maps each scene object (data +0x44, 0x124 bytes, name at +0): `com` is the opponent's
    fighter, the attacker's code (GetCharaCode call at 8014F75C, strcmp at 8014F764) the attacker's fighter, any other
    name an index of the scene's model list (work +0x1CC, 0x20 bytes, count +0xC8); a name found nowhere stays
    0xFFFFFFFF, whose 0xF0000000 bits the later loops read as a fighter (work +0xACC + 4 x 0x0FFFFFFF). Only the
    attacker's code is read.
  - `UpdateEffectModels` 8014DA34 (effect models, data +0x4C, 0x118 bytes) and `UpdateParticles` 8014E340 (emitters,
    data +0x48, 0xD8 bytes) look for the attacker's code, then the opponent's (then `oug_` for effects) in the names
    and take the side's model, motion or particle group from the match and the side word work +4.
  Seen in a run without the fix: the object `luf` of each of the 13 cuts of Luffy's scene stayed 0xFFFFFFFF for 0x20 and
  29 unmapped guest touches followed in `LibObjMan::PlayMotion` under `InitAnimScheduler` +0x8BC (8014FE9C). The fix
  (`mods/chara_esoteric.{h,cpp}`, site rows `game.EsotericScnplay::InitAnimScheduler` / `UpdateEffectModels` /
  `UpdateParticles`) is three runtime-tier wraps that hold `characters::StageCodeSwap` for the length of each body, so the
  rows of both fighters hold their bases' codes: the swap, not a file role, because the names live in the base's scene
  data (aliases of its packs) and `InitAnimScheduler` also forms motion names from the object names (`%s_%s`), which a
  renamed pack would have to follow. None of the three forms a file name, and none reaches `SelectThread` 801FC7C4 or
  `OSSleepThread` 801FD29C (static call graph; the heap allocator runs under `OSDisableScheduler`), so no other guest
  thread sees a swapped row. A fighter without a base holds the template's code (as P190). Log: `[mods] secret attack
  scene: character 0x20 as luf` once per cut.
  Test entry: `OPGA_TEST_FORCE=esoteric:p1@frames=N` (`mods/test_entry.cpp`, docs/test-entry.md): `AddSkillCharges`
  800928F8(cp, 3), then `Battle::StartSecretAttack` 8004D1F8(fighter +8), as `CharaDamage::OnAttackContact` does after a
  Secret hit (8003E0D8-8003E110). With `OPGA_TEST_CHARA_PROBE` the wraps print `[chara-probe] esoteric object / effect /
  particle` lines. Game cases `chara-esoteric` (three runs of `versus:p1=chara-base:luf,p2=0,stage=0xA` with
  `esoteric:p1@frames=120;ko:p2@frames=1500`, each 31 object and 9 particle lines equal to a vanilla Luffy run without a
  mod; Luffy's scene has no effect models) and `esoteric-identity` (no mod: no row swapped, `luf` on the attacker's
  fighter). Also: `chara-stage-sfx` now checks the stage at settings +0xE4 (what `PickStage` 80071848 returns), not +0x70
  (0x12 in every run).
- **P194: a fighter's own pirate flag on stage 0x12** (`[files] stage_flag`; `mods/chara_stage_flag.{h,cpp}` (pure), the
  wrap of P190 in `mods/chara_stage.cpp`, `Content::stageFlag` in `mods/chara_content.{h,cpp}`; Ghidra `opga`, read-only,
  2027-01-01). The 24 `stg_sfx<code>.tpl` of `stage/sfx_a_0.pac` are one image each, 256 x 256 CMPR (14), no palette, wrap
  clamp / clamp, filter linear / linear, LOD 0 0 0 (read from the disc's oga2.apf). On screen they are the two WANTED
  posters behind the ring (the left one 1P, the right one 2P; seen in runs). `TexMan::LoadGroup` 802CCE24 writes the record:
  +0 the entry (`TexObj::AttachHeader`), +4 the chunk's block (image 0 only), +0xC format, +0x10 / +0x12 width / height.
  `StageObjSfx::InitFlags` 80110B7C gives the record pointer to `LMDisp::SetTexReplaceObject` (material +0x6C), and
  `LMDisp::LoadTexture` 802D1A98 reads record word 0 on every draw. The override branch takes `TexObj::InitGXTexObj`
  802CCBD4 when the entry's palette word (+4) is 0 (a plain RGBA8 entry draws), else `InitGXTexObjCI` 802CCAD4 (palette header
  +0 count, +4 format, +8 data). `TexMan::Close` 802CC228 calls `TexObj::Destroy` 802CCA74 on a record whose +4 is nonzero: it
  frees +4 and clears the record, never word 0. So the role is served after the game's body ran: when the call filled slot
  6 + player (P190's test) and that player's fighter (`BattleParam::GetPlayerCharacter` 8005A460, the game's own call at
  8012AD58) has `stage_flag`, the record's word 0 points at the fighter's entry in mod RAM (owner `runtime:characters`, read
  once per fighter) and +0xC / +0x10 / +0x12 say its format and size. +4 keeps the base's chunk, which `TexMan::Close` frees as
  before. The slot is computed as the game computes it (player x entry +0x18 + 6; +0x18 is 1 in all 24 chunks).
  - The role takes a PNG (box-filtered to 256 x 256 with `stage_pages::Fit`, GX RGBA8, clamp, linear: 0x40060 bytes of mod
    RAM) or a GX TPL (image 0 as written, any format the flag can draw, a palette for C4 / C8 / C14X2). The parse refuses a
    path outside the mod, a missing file, a file that is neither a PNG nor a TPL and a value that is not a string (report
    errors, the base's flag stays); a TPL or PNG that cannot be decoded at the load is logged once and the base's flag
    stays. The report's Characters row lists it (``stage_flag `flag.png` (the pirate flag of stage 0x12, 9:6 / 9:7)``).
    Without the role nothing changes (P190's base flag).
  - Not a `TexMan::Get` handler (step 8's multiplexer): `InitFlags` asks for the record once, and the draw reads the record
    itself, so a handler would have to answer `InitFlags` alone; the record is the game's and lives as long as the stage.
  - Log: `[mods] stage flag 9:6 (P1) of chara-flag:flag: flag.png, 256 x 256 format 6, entry 0x8191BEA0`.
  - Checks (2027-01-01, in `programs/Recomp-p5c` on `mod-p194` from 2614b38): unit `opga_chara_tests` (`TestStageFlag`: the
    role parsed and refused, the report row, texture sizes, a PNG's texture, TPL image 0 with and without a palette and five
    refused TPLs, the block layout, the record written with +4 kept); game `chara-stage-flag` (windowed, fixture `chara-flag`
    with `flag.png` written by `tools/mods-check.mjs`, five runs: three of `chara-flag:flag`, one of `chara-flag:plain`, one of
    vanilla Luffy, `versus:...,p2=1,p2cpu=0,stage=0x12`, a capture 3 s after the round runs): 56,208 of 72,059 pixels magenta in
    the 1P flag box on each of the three runs, a mean difference of 58.3 to Luffy's poster; `plain` 0 magenta and 1.7 to
    Luffy's. Times: translate 10.3 s after the branch switch (8.1 s at the end; no site row added); build 24.5 s (CMake
    reconfigured for the new file); ctest `^opga_` 48/48 4.3 s; check-tables 482/482, 0 unlisted, 0 open runtime literals
    1.1 s; check-sites 359/359 0.9 s; m1 gate FINISHED 1.0 s; `mods-check` headless 46/46 7.0 s; `chara-stage-flag` 82 s (five
    windowed runs of about 16 s under the build lock); `chara-stage-sfx` 37 s, `chara-files` 54 s, `chara-base` 73 s
    (headless), each passing as before.
- **P244: pictures in packs (`op = "pictures"`)** (`mods/gx_texture.{h,cpp}` (pure), `mods/pack_edit.{h,cpp}`;
  `tools/gxtex.mjs`, `tools/tpl.mjs`; 2027-01-02). A mod ships PNGs for the pictures that live inside packs (the select
  standing pictures, the versus picture and name, the Grand Battle menu portrait, the Command Chart names) and the
  runtime encodes them into the pack's GX TPL entry when it composes `oga2.apf`:

  ```toml
  # packs/oga2.apf/buff/char/char_sel_nam.pac/pack.toml, or the edits file of a role: select_portrait = { from = "vanilla:nam", edits = "sel.pack.toml" }
  [[entry]]
  name = "char_sel_nam.tpl"
  op = "pictures"
  pictures = [ { image = 0, file = "select0.png" },                        # in the image's own format and palette format
               { image = 3, file = "sailor.png", format = "c8", fit = true } ] # fit: to the image's size ([w, h]: that size)
  ```

  - **Why in the runtime's composer, not a build tool.** The mod system already composes packs at load time: phase 2's
    `pack.toml` rows and the fighter roles' `{ from, edits }` (I3) are applied by `BuildPack` over the pack as the disc
    (or an earlier mod) has it. A pictures row is one more row kind there, so a mod ships only its own pictures, never a
    pack built from the game's bytes (the other images of the TPL, the other entries of the pack stay the disc's), two
    mods can replace different images of one TPL, and a role's derived pack takes pictures the same way as a vanilla
    pack. The Node tools are the offline side: `tools/tpl.mjs info | decode` shows an entry's images and writes them as
    PNGs (the sizes and the transparency to match), `encode | replace` writes a TPL for an `op = "replace"` row or the
    `stage_flag` role (a TPL there is drawn as written), `selftest` is the round-trip check. `tools/gxtex.mjs` is a library
    without dependencies (PNG, TPL, every GX format) that other tools can share (a `.gmf` converter's `.tpl2` is a TPL).
  - **The row** (`ParsePackToml`): `pictures` is a non-empty array of `{ image, file, format, palette, fit }`; `image` the
    index in the TPL (the count appends one image, C8 with an RGB5A3 palette unless given); `file` a `.png` next to
    `pack.toml` (or the edits file) or below it; `format` one of i4 i8 ia4 ia8 rgb565 rgb5a3 rgba8 c4 c8 c14x2 cmpr (default
    the image's own); `palette` rgb5a3 rgb565 ia8 (default the image's own); `fit = true` fits the picture to the image's
    size (area average of premultiplied pixels), `fit = [w, h]` to that size; without `fit` the PNG's own size is written
    (the report says "(was w x h)"). A pictures row takes no `file`, `type`, `keys` or `patch`. Refused at the build (report
    error, row skipped, the entry as before): a PNG that cannot be read (not a PNG, interlaced, cut), an entry that is no
    GX TPL, an image index past the count, a picture over 1024 texels a side. The entry's keys stay; its chunk becomes a
    stored chunk (method 0) as for a patch, and earlier patches of the entry are dropped with a warning.
  - **Encoding** (`gx::Encode`, the same in `tools/gxtex.mjs`): C4 / C8 take the picture's colours as palette colours
    exactly when there are at most 16 / 256 of them after conversion to the palette format, else median cut and eight
    k-means rounds on premultiplied RGBA, one fully transparent entry kept for fully transparent pixels; the palette is
    written with 16 / 256 entries. RGB5A3 picks the RGB555 form for 3-bit alpha 7 unless the A3RGB444 form is nearer
    (a colour that came from that form comes back as it was). I4 / I8 / IA4 / IA8 intensity (77 R + 150 G + 29 B + 128) >> 8.
    CMPR per 4 x 4 block: the principal-axis and bounding-box endpoint pairs, refined by least squares, both modes tried
    (the 3-colour mode alone when a texel has alpha < 128); padding texels repeat the edge. The decoder is aurora's
    (`texture_convert.cpp`: S3TC blends (3 a + 5 b) / 8, the transparent index the midpoint with alpha 0), which is what the
    recompilation draws. Time: a 424 x 437 picture of many colours in 18 ms (C8) and 11 ms (CMPR).
  - **TPL layout written** (`gx::WriteTpl`; read from the disc's menu TPLs): header, descriptor table at 0xC, the palette
    headers, the palette data from a 32-byte boundary (that gap only when there are palettes), the image headers, the image
    data from a 32-byte boundary, each image on one. Every TPL entry of the eleven sample packs below is written again
    byte-identical by both writers.
  - **Which picture the game shows** (seen in the runs of `tpl-pictures`): under the grid cursor the character select
    shows picture `<character id>` of `buff/char/char_sel_cos_def.pac` `char_sel_cos_def.tpl` (24 images, C8; Nami's is
    image 2, 208 x 428, byte-identical to `char_sel_nam.tpl` image 0 on the disc); once the fighter is picked, the costume
    list shows `char_sel_<c>.tpl` image k for costume k, image 0 included. So a vanilla fighter's "select standing picture,
    costume 0" is two images: `char_sel_cos_def.tpl` image id (grid) and `char_sel_<c>.tpl` image 0 (costume list). What
    an extended fighter shows under the grid cursor (it has no `char_sel_cos_def` image) is the runtime pages' business
    (step 7) and was not run here. The versus screen draws `eng_<c>_1p.pac` `<c>_1p.tpl` image 0 (portrait) at once and
    image 1 (name) about 2.5 s after the pack is read; the Grand Battle menu draws `sp_<c>.pac` when the fighter is one of
    its six random picks.
  - Pack sizes grow with the stored chunk (`char_sel_cos_def.pac` 801,118 -> 2,441,248 bytes, `char_sel_nam.pac` 99,351 ->
    545,024, `eng_nam_1p.pac` 33,188 -> 112,288, `sp_nam.pac` 14,363 -> 70,080); the game loaded and drew each.
  - Checks (2027-01-02, `programs/Recomp-verify-b` on `mod-tpl-writer` from f35e077): unit `opga_gx_texture_tests` (new:
    the 65,536 RGB5A3 values, a gradient in every format, palettes of 16 / 20 / 7,617 colours, CMPR, the 424 x 437 timing,
    the TPL layout and refusals, `ReplacePictures` (fit, append, refusal), PNG colour types 6 / 3 with tRNS at 4 bits / 0 at
    1 bit / 4 / 2 at 16 bits and the refusals, ten refused rows, a pictures row of two mods on a synthetic pack with three
    refused rows; on the disc: 51 TPL entries of 11 packs written again byte-identical, decode -> encode -> decode exact for
    C4 (27 images), C8 (16), IA4 (1), RGB5A3 (127), CMPR (47) worst mean 0.217 / max 7, and a pictures row over
    `char_sel_nam.pac` keeping images 1-4 byte for byte); headless `tpl-tool` (new: `tools/tpl.mjs selftest`, the same
    disc figures, and the unit test); game `tpl-pictures` (new, windowed; fixture `tpl-pictures`, its PNGs written by
    `tools/mods-check.mjs`): five windowed runs under the build lock; on `fighter_select:p1=2` 233,393 red pixels under the
    cursor at 4 s and, after A, DOWN and UP in the costume list, 216,303 magenta at 8.5 s; on `versus:p1=2` 298,927 cyan
    (portrait) and 40,743 orange (name); on `captain_select` with DOWN, A and B / A every 8 s, 1.5 s after the first read of
    `sp_nam.pac`, 153,775 green; the same runs without the mod 0 of each colour. The report lists one `pictures` row per
    pack. Times: translate 17.4 s; build 85.7 s (new files, CMake reconfigured); ctest `^opga_` 57/57 4.8-7.6 s
    (`opga_gx_texture_tests` 0.2 s); check-tables 571 ok, 0 bad 1.3 s; check-sites 406/406 0.8 s; m1 gate FINISHED 1.0 s;
    `mods-check` headless 52/52 11.2 s; `tools/tpl.mjs selftest` 0.6 s; `tpl-pictures` 56.0 s and 56.5 s (two passing runs).
- **P249: replaced pause-menu pictures** (`mods/text_service.{h,cpp}`, `bundled/cheats-menu.cpp`; 2027-01-02). A mod that
  changed a picture of `battle/pause/str_pause.pac_eng` `eng_str_pausemenu.tpl` (pictures row or `op = "replace"`)
  crashed the battle pause menu (`0xC0000005`, active target `g_PauseMenu__BuildItemList`, the cheats labels never
  made). The cause was the runtime's, not the game's: the text service cuts the cheats menu's letters from the pause
  menu's pre-rendered words in guest RAM (group 0xB, messages 0x23 + image, 0x59 / 0x5A), the first time the menu is
  built (`menu.pause`, inside the adapter of `PauseMenu::BuildItemList` 8015F70C). Its builder split the widest part of
  a word until the count of parts fitted the word's letters, and a picture with no part (a plain colour: every texel
  below the 0.3 ink threshold) indexed an empty list. A picture that happens to split into the right count gave wrong
  letters without a crash (a marker block split twelve ways). The game itself draws a replaced word at any size.
  - **The fix.** Only the game's pictures are letter sources: each of the 28 source words carries the FNV-1a 64
    fingerprint of its disc picture (`font::Fingerprint`: u16 width, the 33-row C4 indices, the 16 palette words;
    computed from `data/extract` with `tools/gxtex.mjs`), and a loaded word that is no C4 picture 33 px high or whose
    fingerprint differs is left out and named: `[mods] text: the game's menu font read from 26 of 28 words of message
    group 0xB; left out, their pictures are not the game's (a mod changed them): 0x23 "Command Chart", 0x26 "Fighter
    Select"`. The letters then come from the other words (every letter of the cheats labels is in more than one word,
    except `P`, only in "Set CPU", which `B` is drawn from); a label whose letters all went is not drawn and the Cheats
    item stays out, as for a font without a letter. The builder also gives up on a word it cannot split (no part, a part
    too thin, a cut with no column right of it) and checks the boxes of the letters it synthesises, so no input reads
    past its rows; the cheats menu asks `text::EnsureFont()` (not the word count) whether the font was read, so a font
    with no word the game's ends its retries. Nothing is refused at the build: the row is applied and the game draws it.
  - The Versus pause menu tints its words by row (seen in the runs; P253 corrected this line): the cursor row's word red,
    the other rows' yellow (the game's own words, with a dark outline). A plain green picture draws black only in the
    cursor row; white and magenta draw red there; in another row magenta draws red and white yellow.
  - Checks (2027-01-02, `programs/Recomp-verify-b` on `mod-tpl-writer`): unit `opga_text_service_tests` (new cases: 28
    different fingerprints; five pictures that are not their word - blank, one block, thin stripes, a marker, dots -
    left out by the builder with the cheats labels still drawn from the other words; a font of only such a picture or of
    no word draws nothing; in guest memory a word with changed texels and one 40 px high left out, 26 read; the game's
    fingerprints against the synthetic font: read, no letter, the label marked failed); game `tpl-pause` (new, windowed;
    fixture `tpl-pause`, its PNGs written by `tools/mods-check.mjs`: image 0 plain green 184 x 33, image 3 magenta 200 x
    40): the pack rebuilt with one pictures row, the pause menu opens, about 15,900 of 19,825 pixels of the Command Chart
    row black and 16,756 of the Fighter Select row red, the font line above and `cheats_menu: 11 labels made from 26
    words`; without the mod 28 of 28 words (the fingerprints are the RAM words'), about 2,100 black (the outline) and no
    red. Before the fix a headless run of the same mod crashed at the first pause menu.
- **P253: tpl-pictures waits for each screen** (`tools/mods-check.mjs`; 2027-01-02). The case's select capture (4 s
  after the scene line) raced its A press (+4.3 s from the entry's pad anchor, set at the same scene change): in some
  windowed runs the costume list was already open ("select red: 168 pixels", the grid picture dimmed). Every capture of
  the case is now a burst (`captureBurst`: `shots` and `cues` take a `stop` function called on each capture as it is
  written; the burst ends at the capture it accepts) started by the log line of its screen and ended by the picture it
  waits for, with the pixel thresholds unchanged:
  - select: a run with no pad input (nothing moves the cursor off Nami); from the grid taking input (the mouse
    adapter's first `mouse: menu CellListView` line after `[test-entry] scene (3, 0x8) queued`, about 1.2 s after it) to
    the first capture with 50,000 red pixels; without the mod eight captures of the game's screen, each at most 2,000;
  - costume list: a run of its own with A, DOWN, UP; from UP's release (`PAD: script buttons 0x0008` then `0x0000`) to
    the first capture with 50,000 magenta; the case checks that the A came after the grid line;
  - versus: from the read of `eng_nam_1p.pac` (with the mod the `[mods] ... from tpl-pictures` line; without it the
    game's `[opga] dvd read #n /oga2.apf off=0x562800`, the pack's offset taken from the disc's listing) until both the
    portrait (50,000 cyan) and the name (8,000 orange) were seen, never past the battle's music (the first
    `-> music (stream:` line after the read: the versus screen has gone by then);
  - Grand Battle menu: from 0.5 s after the first read of `sp_nam.pac` to the first capture with 15,000 green.
  A capture of the runtime's startup screen (mean brightness below 12) does not count; the versus runs start under it
  (3-6 captures of 0.2 s). This branch has no `[runtime] startup screen gone` line (P245, commit 3be81da on
  `mod-p9-s16`, not taken here); after the merge the first burst of each run can wait for it too. The seven runs'
  outputs are written to the case's root (`output-<run>.txt`, kept when the case fails).
  - P253 also corrected the P249 tint line above (the Versus pause menu tints by row) and the tpl-pause comments.
  - Checks (2027-01-02, `programs/Recomp-verify-b` on `mod-tpl-writer` from 9f1cbcb, windowed runs under the build
    lock): `tpl-pictures` passed 4 of 4 without load (58-154 s; select red about 233,300 on the first capture, costume
    list magenta about 217,300 on the first, versus cyan about 338,000 and orange 40,741, menu green 60,282-130,381;
    every no-mod capture 0-1 pixels) and 5 of 6 beside a CPU burner (24 busy node workers on 24 logical CPUs; 149-199
    s). The failing burner run had every capture in range; one of its seven game runs lacked the `[mods] user mods in`
    summary in the captured output (not seen which run or why: presumably interleaved console lines, as in P155; its outputs were removed by the next
    run's stale-root cleanup, not reproduced in the next four burner runs). A scratch defect (R and B swapped in
    `PaletteEncode`, reverted) fails the case: select red 0 of 40 captures, versus cyan 10,397, orange 1. `tpl-pause`
    passes (row 0 black 15,886, row 1 red 16,756; without the mod 2,110 black, 0 red; 41 s). check-tables 571 ok 1.1 s,
    check-sites 406/406 0.8 s, ctest `^opga_` 57/57 4.3 s, `mods-check` headless 52/52 9.5 s, m1 gate FINISHED 0.9 s.

### Step 3: the costume registry and its list points

Goal: costumes of any fighter are registry entries with indexes, owned state and labels, readable by scripts;
nothing draws them yet.

- `runtime/src/mods/registries/costume.toml` (the vanilla costumes: 5 for ids 0-5 and 0xA, 2 for the others, checked
  against `0x802EF460` by `opga_registry_tests`), `content/costumes/*.toml` and `content/characters/<name>/costumes/
  *.toml` (keys of 12.2.8), the index rule of I5 (slots 0-4 of an extended fighter, then 5 up; `order` anchors, tier
  then load order), the attribute count byte of an extended fighter.
- Points `costume.list` (list, key fighter), `costume.owned` (filter; vanilla: the `GetCostumeFlags` bits, extended:
  the store), `costume.label` (provider), `costume.unlock` (action; `80075B5C` or the store), script bindings.
- Report: a "Costumes" section (fighter, index, model number, base, files, label, unlock).
- Checks:
  - headless `costumes` (fixtures `costume-add`: two mods adding to `vanilla:luf`, one to `vanilla:zor`, one extended
    fighter with three; `costume-bad`): indexes and numbers, order anchors, conflicts (same id; two `costume.model`
    replacements of one vanilla costume), refusals (index past 255, unknown fighter);
  - unit `opga_costume_tests` (new): index assignment, owned bits through the store, `save_fallback`;
  - game `fresh-save` (the golden hash: no costume reaches the card).
- Fast tier, no translate; game case `fresh-save`, `record-store`.

As built (`runtime/include/mods/costumes.h`, `runtime/src/mods/costumes.cpp`, `runtime/src/mods/registries/costume.toml`;
the points `runtime/src/mods/points/costume.{h,cpp}` with the guest backend `points/costume_guest.cpp`; `opga.costume` in
`runtime/src/mods/script_costume.cpp`; `PlanCostumes` and the attribute byte in `mods/boot.cpp`; the report's
"Costumes" section; fixtures `costume-add`, `costume-bad`; the headless case `costumes` and the game case
`costume-store` of `tools/mods-check.mjs`; `opga_costume_tests`):

- **Registry.** `registries/costume.toml` (`[registry] kind = "costume"`, `[counts]` by code) is embedded with the
  other registries; `registry::Build` skips that kind, `costumes::LoadVanilla` reads it. 69 vanilla costumes
  `vanilla:<code>/<index>`; `opga_costume_tests` checks every count against byte 0 of `0x802EF460 + 2 x id` and every
  vanilla costume's model number (`0x80300DF0 + 5 x id + index`) = index + 1 against `main.dol` (the plan named
  `opga_registry_tests`; the check sits in the new test so the registry tests stay step 2's).
- **Content.** `content/costumes/*.toml` and `content/characters/<name>/costumes/*.toml` (the fighter defaults to
  `<mod>:<name>`); keys as in the header of `mods/costumes.h` (12.2.8's, plus `id`, `[unlock] condition = "owned" |
  "locked"`, and `[costume] edit = "vanilla:<code>/<i>"` with label / `[model]` / `[files]` to change a vanilla
  costume). File roles are checked (inside the mod, present) and kept for step 4; `[model]` keys (`default_hide`,
  `hide`, `show`, `parts`, `head_offset_y`) likewise. Any other `[unlock]` condition is phase 7's: a warning, the costume
  stays locked. `base` defaults to costume 0 of the fighter (of its base for an extended one); `save_fallback` to the base
  when it is the fighter's (the base's), else costume 0; it must be a vanilla costume of the fighter or its base.
- **Indexes (I5).** The list is the vanilla costumes, then each mod costume at its `order` anchor (`first`, `last`,
  `after:<id>`, `before:<id>`; a missing anchor appends with a warning) in load order; then the added costumes of a
  vanilla fighter take 5, 6, ... in list order (so an anchor `first` still gets 5), an extended fighter's fill slots 0-4
  first. An extended fighter without costumes of its own has its base's slots as `"<fighter>/<k>"` (rows "the base's
  slot"); one without base and costumes has none (a warning). Index 254 (model number 255) is the last: the 251st added
  costume of a fighter is refused.
- **Counts and owned bytes.** `WriteRows` (in `FillTableCopies`, after the stage rows) writes byte 0 of an extended
  fighter's `character.attributes` copy row = its slots filled (`[mods] costumes <id> (0x20): character.attributes count
  3 (was 5), ...`). `GetCostumeCount` keeps the vanilla count for 0-0x17, so `InitDefaults` and the card are unchanged.
  The extended record's default progress row of such a fighter gets byte +4 = the slots whose condition is `owned`
  (`EntryInfo::costumesOwned`, set by `ConfigureForBoot` from `Plan::DefaultOwnedByte`); the row goes to the mod save
  store with the entry, never to the GCI.
- **Points** (group costume, no site in this step; `points::BindCostume` from `mods::Boot`): `costume.list` (list,
  context `fighter` / `character`, items the costume string ids; script adds resolve by id, another fighter's costume is
  dropped with a note), `costume.owned` (filter, context `fighter` / `character` / `costume` / `index`; default: a slot is
  its bit of `KSRecordQuery::GetCostumeFlags` `80193574`, both records, through the guest; past the slots
  `Store::CostumeOwned` of the costume's mod, else the condition), `costume.label` (provider keyed by the costume's
  string id; default the label as written, else `vanilla:<index>` = `eng_str.tpl` <index> for a slot, else `<n>P`),
  `costume.unlock` (action: `SetCostumeOwned` `80075B5C(c, index, 1)` for a slot, routed to the extended row for an
  extended fighter; the store for the rest). The guest backend answers nothing while `*(0x803F85F0)` is 0 (no record).
- **Scripts.** `opga.costume.list(fighter)`, `.get(costume)`, `.owned(costume)`, `.label(costume)`,
  `.unlock(costume)` (queued to the frame point); a bare name is of the script's mod. Registered by `mods::Boot`
  (`scripts::api::InstallCostumeApi`) after `Install`, so the script API's own tests do not link the costume registry.
- **Report.** "Costumes": every costume of a mod, every base's slot of an extended fighter, every edited vanilla
  costume (fighter, index, model number, base, save fallback, files and model keys, label, unlock, providers, mod, note).
  Two mods changing the model or the same file role of one vanilla costume: a warning `conflict: vanilla:luf/1 model: a,
  then b (b wins)`; a second costume with a taken id, an unknown fighter, an edit of no vanilla costume and a bad base or
  fallback are errors that refuse the costume.
- **Checks** (2027-01-01, in `programs/Recomp-p5c`; no translate: no table or site changed; times of this worktree):
  translate 8 s (only to refresh the worktree's older build), build 45-50 s (reconfigure for the new files), ctest
  `^opga_` 47/47 (5 s; `opga_costume_tests` new, 0.13 s), check-tables 482/482, 0 open runtime literals (1.1-1.4 s),
  check-sites 342/342 (0.9 s), m1 gate FINISHED (0.9 s), `mods-check` headless 44/44 (6-7 s; `costumes` new, 0.2 s);
  game cases (headless): `fresh-save` 12 s (golden hash), `record-store` 25 s, `card-dropin` 25 s (the extended record
  changed), `costume-store` 6 s (new: on frame 1 the fixture script reads `vanilla:luf/0=true vanilla:luf/1=false
  vanilla:luf/4=true vanilla:zor/1=false sun-vest=true robe=false red-zero=true red-one=true red-two=false`, the lists and
  labels, unlocks `robe` and `red-two`, both read true on the next frame; the GCI keeps the golden hash; `costume-add.toml`
  holds `costume-add:red`'s progress row with byte +4 = 0x07 and `"costume-add:robe" = true`).

### Step 4: the five-slot row readers and costume files in battle

Goal: an extended costume of a vanilla fighter and the costumes of an extended fighter load their own model files,
part records and head offset in a battle.

- Wraps `fighter.model` (`GetModelVariant` `80098678`), `fighter.head_offset` (`800AD3F0`), `fighter.part_records`
  (`80095AE0`, `800982F8`, `800983D0`, `800984EC`, `800985B8`, `InitShapeTable` `80036B48` + the one-shot at
  `SetShapeVisibility` `80036894`), `fighter.costume_branch` (`CmdBranch` `80023E50`); providers `costume.model`,
  `costume.files` (served through step 2's composer under n), `costume.logic`; costume records in mod RAM.
- `versus:p1costume=<costume id>` (I16).
- RQ3: which vanilla motion scripts use branch condition 0x21 and which variants they test (18.2 "Costumes"), to set
  the `costume.logic` default; the Secret Attack favourite `8014A470` and the same-fighter mark `8007143C` read the
  costume word only as a number (no per-costume array).
- Checks:
  - unit `opga_costume_tests`: each reader's answer for indexes 0-4 (the relocated row) and 5 up (the record);
  - game `costume-battle` (headless, fixture `costume-add`): `versus:p1=0,p1costume=costume-add:sun-vest`: probe
    `GetModelVariant` 5, requests `chara/luf_6p_a.pac` / `_6p_b.pac` served from the mod, part record words and head
    offset of the content, the round ends by `ko:p2`; a run with `p1costume=1` shows the vanilla path unchanged
    (`luf_2p_*`, the table's record);
  - game `costume-extended` (same fixture): the extended fighter's third costume (slot 2) loads `chara/x20_3p_a.pac`;
  - game `costume-look` (windowed, 3 runs): the new costume's painted texture in a region, absent with costume 0.
- Fast tier with translate (wraps); game cases `costume-battle`, `costume-extended`, `costume-look`, `chara-base`,
  `quirk-chart` (its route draws the chart with `third_super`), `battle`.

As built (`runtime/include/mods/costume_battle.h`, `runtime/src/mods/costume_battle.cpp` (the ten runtime-tier wraps),
`WriteBattleRows` / `ModelVariant` / `HeadOffset` / `PartRecord` / `VariantOf` / `CostumeArchiveFiles` in `mods/costumes.{h,cpp}`,
the point `costume.logic` in `mods/points/costume.{h,cpp}`, `FillTableCopies` / `ConfirmCostumeFiles` in `mods/boot.cpp`, the
costume files of `ComposeModArchives` in `hle/storage/dvd.cpp`, `p1costume=<costume id>` in `mods/test_entry.cpp`, the costume
line of `mods/chara_probe.cpp`; ten `wrap` rows of `projects/opga/sites.toml`; test `opga_costume_tests` `TestBattleRows`;
fixture `costume-add` (sun-vest's pack a); the game cases `costume-battle`, `costume-extended`, `costume-look` of
`tools/mods-check.mjs`; `docs/test-entry.md`):

- **RQ3** (offline, 2027-01-01: every class-7 event of the `_ap.bin` files of the 69 plain-set `chara/*_a.pac` of the
  disc's oga2.apf, one per vanilla costume, event sizes from the class table `0x803266F0`, where class 0xB is 0x20 bytes,
  which the vault's list lacks; the disc has 79 `chara/*_a.pac`: the other 10 are the `luf_e_*` / `snj_w_*` sets, which
  hold the same events): 3014 branch events, **55 with condition 0x21** over the 69 plain-set packs (85 over all 79), all
  compare kind 0 (equal), in four fighters and the same in each costume's pack:
  Luffy action 24 (command 0x12B) operand 1; Zolo action 24 operands 1 and 2; Usopp action 24 operands 0, 1, 4; Sanji
  action 24 operands 0, 4, 3 and action 22 (command 0x117) operands 0 and 4. So the default of `costume.logic` is the
  costume's base (a costume based on costume 0 branches as costume 0). **CmdBranch** (R5j decoder and Ghidra, read-only):
  `CmdBranch(ctx r3, command r4)`, the fighter is `*(ctx + 0x2C)` (`80023E9C`), the condition byte command +1 (`80023E88`,
  jump table `0x8032679C`, entry 0x21 -> `8002483C`); the kind table is `0x8032675C` (not `0x8031675C` as the design and
  the vault had it; design 12.2.8 corrected): 0 ==, 1 !=, 2 <, 3 <=, 4 >, 5 >= of the operand against the variant
  (`cmplw`, unsigned), 6 never, 7 always. **Costume word only as a number**: `EsotericDmgWin::GetCharaAttribute` `8014A470`
  reads the costume (`lwz r29,0x10(r4)` `8014A49C`) and compares it in its id switch (table `0x80347348`) with ranges
  (id 0: == 1, < 0, >= 5; id 1: == 1, == 4, 2-3, >= 5; id 3: == 4, > 4, 2-3, 0-1): costumes past 4 fall to the
  "other" result, no per-costume array; `PrjRoot::SetupMenuBattle` `8007143C` compares the two entrants' words for
  equality (`800715B4`-`800715F4`). Neither needs a wrap in this step.
- **Five-slot rows** (`WriteBattleRows`, after the costume count bytes). A costume gets rows when it is an extended
  fighter's own slot, a costume past the slots, or an edited vanilla costume with `[model]`. Defaults come from its base
  costume (a base-less fighter: its own slot): the model number byte, the 0x90-byte part record (+0 setup show mask, +4
  default hide, +8 hide, +0xC show, +0x10 32 name pointers; layout read in Ghidra, `ResetModelState` 80095AE0 to
  `ApplyDefaultPartVisibility` 800985B8, `InitShapeTable` 80036B48, `SetShapeVisibility` 80036894) and the head offset, then
  `[model]`: `default_hide` -> +4, `hide` -> +8, `show` -> +0xC, `parts` -> strings in mod RAM, `head_offset_y`. An extended
  fighter's slot k is written into its relocated rows with model number k + 1 (its files `chara/x20_<k+1>p_<lod>.pac`); a
  costume past the slots gets a record in mod RAM (owner `runtime:costumes`); logged `[mods] costume rows <id>: ...`.
- **The wraps** (runtime tier, `HookHub::AttachRuntime`, attached always; every handler is a pass-through for costumes
  0-4 without rows): `fighter.model` answers model number - 1 past the slots (a costume word past the slots that the
  plan does not know reads costume 0, one note); `fighter.head_offset` answers the costume's offset (negative: the base
  body with index 0); `fighter.part_records`: the five readers run their base body with the costume word (or argument)
  0 and slot 0 of the fighter's relocated model-number / part rows holding model number 1 and the costume's record,
  restored after the body (a swap instead of five reimplemented bodies: `ResetModelState` also calls the pending-shape
  tests and the model's anime / camera / event setters, which stay the game's); `InitShapeTable` takes the record's
  names and arms the one-shot for `SetupFighter`'s `SetShapeVisibility` call (`8003643C`; Ghidra: no call between
  `8003640C` and `8003643C`); `fighter.costume_branch` runs `CmdBranch` for condition 0x21 with `fighter.model` answering
  the `costume.logic` costume's variant. `Chara::GetByPlayer` 80023B6C is `*(r13 - 0x7F88 + 4 x player)`;
  `ResetModelState` picks the record from `GetByPlayer(*(A + 8))`.
- **`costume.logic`** is a filter (context fighter, character, costume, index; value a costume string id; default the
  base; an answer that is no costume of the fighter or its base is dropped with a note), script-bindable.
  **`costume.model` and `costume.files` are the content's keys in this step**, not hook points: the part record and the
  files are built before any script runs (FillTableCopies, the oga2.apf composition at DVDInit), and a record-valued
  provider answer needs a script value type with floats (the bindings' `Record` holds integers). Kept for a later step.
- **Costume files** (`CostumeArchiveFiles`, composed by step 2's path): a role of `[files]` is a file of the costume's mod
  under its model number (`chara/luf_7p_a.pac`, `battle/vs/eng_luf_7p.pac`, `esoteric/luf_7p.pac`; `pack_b` only where b
  follows the costume); pack roles, `vs_picture` and `secret_model` may now be derived packs `{ from = "vanilla:<code>/<i>" |
  "<path>", edits = "<file>.pack.toml" }` (a `.pack.toml` beside the costume files is not read as a costume). Every other
  file of the base costume is an alias rule under n: `chara/<base>(_w|s|_e)?_<bn>p_[abd]`, the versus picture, and for a
  vanilla fighter the Secret Attack models `esoteric/<base>[a-z]?_<bn>p.pac`. An extended fighter's slot rules go into
  the fighter's mod layer before its own rules, so `x20_3p_a` is red-two's base (uso_1p_a), not step 2's alias of
  uso_3p_a. Logged `[mods] costume <id>: /chara/... composed ...` / `an alias of /...`. A given role serves only the plain
  set: against Crocodile the game asks for `chara/luf_e_7p_a.pac` (the `_e` set; seen in a run), which stays the base
  costume's alias (the same holds for step 2's fighter roles).
- **`p1costume=<costume id>`** (I16): a costume of the side's fighter, its index in the side's costume word; the probe
  adds `P1 costume 0x6: part record 0x8191BF30: +0 ... +4 0x18 ..., 5 part(s); head offset 0.5` (through the wraps).
- **Fixture.** `costume-add`: `sun-vest` (index 6, model 7; straw-coat takes 5) has `files.pack_a = { from =
  "vanilla:luf/0", edits = "sunvest.pack.toml" }` (luf_1p.gmf's textures painted magenta, as chara-files' red); step 3's
  placeholder `chara/sunvest_a.pac` is gone. The plan's `luf_6p_*` became `luf_7p_*` because of that index.
- **Step 3 merge note.** Step 2's registry refuses a base-less fighter without packs a / b / c and a counted costume
  file, so `opga_costume_tests` gives its `ext:none` those (the costume registry's own warning stays tested).
- **Checks** (2027-01-01, in `programs/Recomp-p5` on `mod-p6-int`; translator unchanged, so no `dotnet test`):
  - translate 7 s (ten wrap rows); check-tables 482/482, 0 unlisted, 0 open runtime literals (1.0 s); check-sites 355/355
    (0.9 s); build 25 s incremental; ctest `^opga_` 48/48 (4.9 s; `TestBattleRows` new); `mods-check` headless 46/46
    (7.1 s); m1 gate FINISHED (1.0 s).
  - game `costume-battle` (74 s, two headless runs, stage 0xA against Zolo): P1 0x0 costume 0x6 model variant 0x6,
    requests `chara/luf_1p_c.pac`, `luf_7p_a.pac`, `luf_7p_b.pac`; `luf_7p_a.pac` read from costume-add (derived, one entry
    operation), `_7p_b` and `eng_luf_7p` aliases of costume 0's; part record 0x8191BF30 (mod RAM) +4 0x18, 5 parts, head
    offset 0.5; the InitShapeTable line; `ko:p2`. Costume 1: `luf_2p_a` / `_2p_b`, model 0x1, the relocated row
    0x818033B0, no wrap line.
  - game `costume-extended` (38 s): P1 0x20 `x20` costume 0x2 model 0x2, requests `x20_1p_c`, `x20_3p_a`, `x20_3p_b`, the
    two aliases of `uso_1p_a` / `uso_1p_b`, the relocated record 0x81808E40.
  - game `costume-look` (62 s, windowed, four runs of about 15 s): 9,969 / 9,993 / 9,990 magenta pixels in the fighter
    box, 0 with costume 0.
  - routes: `chara-base` 73 s (pass; two more runs failed with an unmapped touch in `LMDisp::LoadTexture` under
    `Battle::DrawPrimaryLists` whenever the random stage was 0x12 `sfx_a`: an extended Luffy-based fighter on 0x12 does it
    with the step 4 wraps detached too, and vanilla Luffy does not, so it predates this step; the costume cases fix stage
    0xA), `quirk-chart` 45 s (windowed), `battle` 68 s, `costume-store` 6 s.
  - Not reached in a run: a condition-0x21 branch of a costume with rows (commands 0x12B / 0x117 need inputs the
    direct entry does not give); the five part readers' swap (their callers are the Secret Attack, intro and win
    scenes).

### Step 5: the scrolling costume picker, random pick and Tournament roll

Goal: the character select lists every costume of a fighter, five rows at a time, and the pick reaches the battle.

Note from step 6 (b3eac9e): step 6 already wraps `UpdateRandomPick` `801B7850` (the Y random pick) to advance the rand seed past draws that would land on a hidden open fighter, and leaves the Tournament CPU roll `StateRandomFillCpu` `801BE6BC` unwrapped. Step 5 must fold its own changes into that existing wrap (one wrap per site; keep the seed skip) and wrap `801BE6BC` so it also skips hidden fighters.

- `select.costume_list` on `OpenCostumeList` `801B3F68` (five items at work +0x32730 + 0xDC x player, five label
  sprites; window moved by the runtime, labels from `costume.label`: `eng_str.tpl` 0-4 or the costume's picture or a
  text-service label); the random pick `801B7850` and the Tournament roll `801BE6BC` over `costume.list` /
  `costume.owned`; `select.costume_pac` (`LoadCostumePac` `801BA25C`: the portrait of an extended costume from its
  `select_picture`; an extended id's pack in slot 0x48 + i and its loaded flag in a side block).
- RQ4 (18.2 "Costumes"): the arrays sized by five in `801B7850`, `801BE6BC` and `LoadCostumePac`, and how the portrait
  of costume k is picked from group 0xD + id (index per costume), so an extended costume's portrait gets a runtime index.
- Checks:
  - game `costume-picker` (windowed, 3 runs, fixture `costume-add`): `fighter_select` with `+1:A:0.2` on Luffy's cell
    and DOWN x6: the label band shows rows 2-6 (the window scrolled), the portrait region shows the costume's picture;
  - game `costume-pick` (headless): the same presses, then A: `stage_select` route, `+0.5:A:0.2`, the battle's probe
    shows +0x10 = 5 and `luf_6p_a.pac`;
  - game `costume-random` (headless): Y on the grid with a fixture whose only owned Luffy costumes are 0 and 5: the
    random pick's costume is logged 0 or 5 over 10 tries (the roll's list).
- Fast tier with translate (wraps); game cases the three above, `hidden-select`, `stage-select-entry`.

As built (`runtime/include/mods/costume_picker.h`, `runtime/src/mods/costume_picker.cpp` (seven runtime-tier handlers, owner
`runtime:costume-picker`), `runtime/src/mods/costume_picker_layout.cpp` (the window, the draw, the portrait index: pure);
`select.characters`' Tournament roll adapter in `mods/points/menu.{h,cpp}`; `WritePictureRecord` / `ReadPng` in
`mods/stage_pages.{h,cpp}`; the picker's pictures a module of the `TexMan::Get` runtime tier (`mods/texman_runtime.h`; at the merge of step 8 this
replaced a `SetPictureFallback` in `stage_pages`, which is a plain module of that tier again); six new
`wrap` rows and the runtime user of `801B7850` in `projects/opga/sites.toml`; `opga_costume_tests` `TestPicker`,
`opga_mod_points_tests` (the harness's site 67, P187's two draws, the roll); fixture `runtime/tests/mods/costume-picker`; the
game cases `costume-picker`, `costume-pick`, `costume-random` of `tools/mods-check.mjs`; `docs/test-entry.md`):

- **RQ4** (Ghidra `opga`, read-only, 2027-01-01, through the ghidra-mcp agent).
  - **The list is five items, item k = costume k.** `ChooseCharacter` 801B58E4 writes block +8 = 0 (801B5930), block +4 = id,
    calls `LoadCostumePac`, sets cursor +0x18 = 2, then `ShowCostumeList` 801BE158(work, side) and `OpenCostumeList`
    801B3F68(work, cursor, 1). `ShowCostumeList` ignores its id argument (reads block +4 + 0x64 side), calls
    `GetCostumeFlags` (801BE1B0) and never `GetCostumeCount`, writes item +8 = owned for k = 0-4 and packs the owned rows
    upward (label y 801BE28C, item +0x20 801BE298); `UpdateItemFadeIn` 801C4250 shows only rows with item +8 != 0.
    `HideCostumeList` 801BDD34 does the same (its call 801BDD94). `OpenCostumeList` sets the count cursor +0xC0 =
    `GetCostumeCount` (801B3FC0 / 801B4054), the items cursor +0x70 = work +0x32730 + 0xDC side, the labels cursor +0x6C, and
    the selected item cursor +0xB4 = block +8 (801B4110 / 801B413C); it fills no item. `ListMoveVertical` 801C35F8 wraps with
    cursor +0xC0 and skips items with +8 == 0. The label sprites are flat (`SpriteDef::SetupFlat` 80193B80: +0xC group, +0x10
    index, no record pointer): group 5, index k + 1; `KSSprite::DrawPicture` 801C8488 calls `TexMan::Get` (801C84C4) on every
    draw, and `KSSprite::Draw` 801C5CE4 takes an index 0-0xFE only. `TexMan::Get` 802CC200 has no bound.
  - **Decide.** `HandleDecide` case 2 writes block +8 = cursor +0xB4 (801B5D74), then `HideCostumeList` (801B5D94) and opens
    the support list (which resets cursor +0xB4) or, without supports (work +0xC != 0), sets state 5. It never calls
    `CommitEntrant` 801B56B0 (callers 801B6860, 801B8788, 801B8CB0). Reopens read block +8 as the start item: `HandleCancel`
    (801B54E0 / 801B54F0), `ReopenPreviousStep` (801B4B70 / 801B4B80, 801B440C).
  - **Portrait of costume k.** In state 2 `UpdateGrid` 801B6E40 (after `ListHandleInput` 801B73B4 with the pad repeat word
    +0x10 of port cursor +0x2C, or port 0 when work +0xE4 is 1, port 1's word ORed in the Tournament) writes graph +0x3C = id,
    +0x44 = 0xD + id, +0x4C = cursor +0xB4 (801B7450-801B7464), gated on `TexMan::IsOpened(0xD + id)` and the pack's pending
    flag work +0x32718 + 4 side; graph = `*(*(work +0xF8 + 4 side) + 0x14)`; `KSCharSelectCHGraph::Update` 801B3128 copies
    +0x44 / +0x4C into its second sprite every frame, `UpdateCrossFade` 801B2B20 swaps the pairs at its end. So the picture of
    costume k is index k of group 0xD + id (every costume, 0 too; the grid's hover shows group 6 = `char_sel_cos_def.pac`).
  - **The random pick and the roll: no array of five besides the flags.** `UpdateRandomPick` 801B7850: rand at 801B79E8 (id =
    rand % 24 until open), `GetCostumeFlags(sp +0xC, id)` 801B7A20 and rand at 801B7A30 (k = rand % 5 until flags[k]), then
    `GetOwnSupports` 800737CC and rand at 801B7A6C; writes block +4 / +8 / +0xC + 0x64 side (801B7A9C-801B7AA8); it does not
    open the list, and the next A's `ChooseCharacter` sets block +8 = 0 again (the random costume does not reach a battle in
    the game either). `StateRandomFillCpu` 801BE6BC loops work +0xE8 .. block +0x808 with the same three draws (rand 801BE6F8,
    `GetCostumeFlags` 801BE730 / rand 801BE734, rand 801BE770), writes block +4 / +8 / +0xC (side 0) and calls
    `CommitEntrantFromTask`: `CommitEntrant` copies 100 bytes to block +0x108 + 0x64 n (Tournament, block +0x7F4 = 2) and sets
    the entrant's face index id + 0xBD (+ (n + 0xD) x 0xB4 + 0x238). `LoadCostumePac` 801BA25C has no array of five either:
    `TexMan::Open(0xD + id, 5)` (5 = the group's capacity), the loaded flag work +0x18 + 4 id, the close loop over ids 0-0x17,
    `OnCostumePacLoaded` 801BA120 loads into group (entry attribute +0x10) + 0xD and sets work +0x78 + 4 id.
- **The picker** (`select.costume_list`, runtime tier, attached always). A fighter is taken when its offered list
  (`costume.list` filtered by `costume.owned`, list order) differs from the game's (the owned slots in index order); for any
  other fighter each handler runs the layer under it. Then the items are rows: `ShowCostumeList` places a window of
  min(5, n) rows (`Place`: the one that shows block +8's costume, kept on a reopen), its `GetCostumeFlags` call (lr
  801BE1B4; `HideCostumeList`'s 801BDD98) answers rows 0 .. rows - 1, so the game lays them out; each label sprite gets its
  row's label (a vanilla costume c: 5 / c + 1; another: `costume.label` as a text service picture at group 5 index 0xF5 + 5
  side + row, served by the `TexMan::Get` fallback, else its base's label). `OpenCostumeList` runs with block +8 = the row,
  then block +8 = the costume and cursor +0xC0 = the rows. In `UpdateGrid` (state 2) an up / down past the window's edge
  takes the press from the pad word for the frame and scrolls (labels, the portrait written as the game writes it, sound 2
  through `Sound::Play` 80231A20); a wrap moves the window to the list's start or end; after a move the portrait index the
  game wrote becomes the costume's picture (a vanilla costume c: c; an added costume with `files.select_picture`: 0x10 +
  index - 5 of group 0xD + id, a record of the PNG fitted to the pack's picture size, served by the fallback; else its base's
  index); after A block +8 = the row's costume index (`[mods] select.costume_list: P1 picks costume-add:sun-vest (index 6,
  model number 7)`). Logged `[mods] select.costume_list: P1 vanilla:luf rows 3-7 of 8: ...`.
- **Random pick and Tournament roll.** `GetCostumeFlags` answers 1 0 0 0 0 to the random pick (lr 801B7A24) and the roll
  (lr 801BE734) of a taken fighter, so the game's costume loop ends at once; `UpdateRandomPick`'s handler (outside step 6's
  seed skip, one wrap row) writes block +8 = a costume of the offered list on a frame that drew, drawn with the game's rand
  (seed 0x803F8488); `StateRandomFillCpu`'s handler does so for each entrant the roll committed (block +0x108 + 0x64 n +4).
  Under it, `select.characters`' adapter (`StateRandomFillCpuAdapter`, BindSite) draws each entrant the roll committed as a
  hidden open fighter again among the open fighters shown (costume 0, its support kept, its face index), so the Tournament
  CPU roll never names a fighter without a cell (`[mods] select.characters: the Tournament roll drew N hidden fighter(s)
  again`). The owned defaults call `GetCostumeFlags` through the guest with the caller's context (lr included), so the
  handler takes a nested call as the game's (a first build recursed until the host stack overflowed).
- **`select.costume_pac`.** `LoadCostumePac` for an id from 0x18 loads nothing (one note): the pack of an extended fighter
  (slot 0x48 + i, a loaded flag in a side block; its entries name their group by attribute +0x10) comes with the runtime
  pages of step 7, the first route that brings an extended id to the select. Not reached in a run.
- **Labels.** The character select does not load group 0xB, so the text service has no font there (`the font is not read`)
  and the game's menu font has no digits: `costume.label` texts ("Sun Vest (7P)", "Green", "6P") show their base's "nP"
  picture. A label picture (a PNG path in `label`) is not read yet. The portrait works (`select_picture`).
- **P187.** `opga_mod_points_tests`: a draw frame with nothing hidden and a draw whose first pick is shown keep the seed and the
  game's pick.
- **Checks** (2027-01-01, `programs/Recomp-p5` on `mod-p6-int`; translator unchanged, so no `dotnet test`): translate 9.2 s (six
  wrap rows); build 22.6 s (30.5 s the first time: a reconfigure for the new files); ctest `^opga_` 48/48 4.2 s; check-tables
  482/482, 0 unlisted, runtime literals 19 (18 vanilla, 1 moved, 0 open) 1.4 s; check-sites 361/361 0.9 s; m1 gate FINISHED 0.9 s;
  `mods-check` headless 46/46 6.4 s.
  - game `costume-pick` (headless, 48 s): rows `costume-add:straw-coat vanilla:luf/0 vanilla:luf/4 costume-add:sun-vest` (a
    fresh save owns 0 and 4), the pick line, the probe P1 +0xC 0x0 costume 0x6 model 0x6, requests `chara/luf_e_1p_c.pac`,
    `luf_e_7p_a.pac`, `luf_e_7p_b.pac` (the `_e` set against Crocodile), `ko:p2`. The route ends on RANDOM:
    `fighter_select:stage=0xA` runs into unmapped touches in `PrjRecord::GetStageState` 800758FC (lr 801936E4, r3 a float's
    bits) after the stage select's A also with no mod, so it is not this step's (kept out of the case).
  - game `costume-random` (headless, 14-16 s): 25 random picks, index 0 x12 and 5 x13, 2 offered each, fighter 0x0 each (the
    page of one fighter: the seed skip skipped 49 draws on the first).
  - game `costume-picker` (windowed, three runs of about 13 s, 39 s): the rows lines 0-4, 1-5, 2-6, 3-7 of 8; the last
    `vanilla:luf/2 vanilla:luf/3 vanilla:luf/4 costume-add:sun-vest costume-pick:green`; 228,703 / 228,706 / 228,703 green pixels
    in the portrait box; label band mean difference 0.2 / 0.0 (a second batch 0.2 / 0.2) between the runs.
  - routes: `hidden-select` 16 s (windowed), `stage-select-entry` 38 s, `chara-select-pick` 46 s, `costume-battle` 73 s (headless, two runs).
  - Not reached in a run: the Tournament roll (no direct entry for the Tournament; its hidden-fighter redraw is unit-tested,
    the costume draw shares the random pick's code), a reopen of the list after B from the supports, `LoadCostumePac` with an
    extended id.

Note (P198, 2027-01-01): **label pictures.** The select still loads no text-service font, so the costume file gets a picture
role instead: `[files] label_picture = "<png>"` (`costumes::kRoles`; checked like the other roles, served by no archive
path). `LabelOf` asks it first for every costume of a taken list: the PNG becomes a record of its own in mod RAM (owner
`runtime:costume-picker`, once per costume) drawn the game's label height high (record +0x12 of group 5 index 1, 29 in
`char_sel_main.pac`; the "1P"-"5P" are 32 x 29), its width scaled with it and at most 104 px (`LabelSize`, pure, in
`costume_picker_layout.cpp`), at the row's index 0xF5 + 5 side + row of the pictures module; without the role (or an
unreadable PNG) the label is the text service's when the font is read, else the base's "nP" picture as before. A vanilla
costume's label is unchanged (1-5). Logged: `select.costume_list: costume-pick:green label_picture 64 x 58 drawn 32 x 29`
and, with each rows line, `select.costume_list: P1 labels 0x3 0x4 0x5 0x1 0xF9` (the rows' sprite indexes).
- **Seen in the run:** the game draws a list label in its own tint (the "3P" glyph's brightest pixels 240 / 182 / 0 off the
  cursor's row, red on it), so a label picture's colour is multiplied by it: a solid blue label drew black, a solid white
  one a solid yellow block. A label picture should be white or grey letters on transparency (inferred: vertex or
  konst colour modulation of the texture; the TEV setup was not read).
- **Checks** (2027-01-01, `programs/Recomp-p5` on `mod-p6-int`; no translate, sites unchanged): build 24.5 s; ctest `^opga_`
  50/50 4.9 s (`opga_costume_tests`: `LabelSize`); check-tables 482/482, 0 unlisted, 0 open runtime literals 1.0 s;
  check-sites 366/366 0.8 s; m1 gate FINISHED 0.9 s; `mods-check` headless 47/47 7.1 s.
  - game `costume-picker` (windowed, 60 s: three runs with `costume-pick:green`'s white `label_picture` and UP at +10.6
    after DOWN x6, one run without it): labels `0x3 0x4 0x5 0x1 0xF9` on the three runs, `0x3 0x4 0x5 0x1 0x3` without (row 4
    the base `vanilla:luf/2`'s "3P"); row 4's label box 3311 of 3311 pixels in the label tint (277 without), 102.8 from the
    run without on each run; the vanilla rows 0-2 within 1.2 of it; the earlier checks unchanged (rows 3-7 of 8, about
    227,000 green portrait pixels, label band 0.2 / 0.2 between runs). A first try with a solid blue picture drew a black
    block (the tint above) and failed its colour test.
  - routes: `costume-pick` 48.7 s, `chara-pages-pick` 50.0 s, `chara-select-pick` 46.8 s (headless), `chara-pages` 63.3 s
    (windowed).

### Step 6: `select.characters` on the vanilla page

Goal: mods hide and move vanilla fighters on the select grid.

- Wrap `select.characters` on `BuildCellList` `801BD518` (list of the 24 fighter cells in grid order, ids
  `vanilla:<code>`; the DATA row is not an entry): hide = value -1, state 4, face flag 0x2000000 (the layout kept),
  move within the page; adds refused with a note ("extended fighters come on runtime pages", step 7); script binding
  as `select.stages`.
- RQ5: how `ListMoveVertical` `801C35F8` / `ListMoveHorizontal` `801C3B58` and the cursor's start cell (the last
  battle's fighters, `StateSetupCursor`-like code of the select) treat a state-4 cell and a start fighter that left
  the page; which button bits `UpdateGrid` tests with `andi.` (the Q1 search covered `rlwinm.` only): Z must stay free.
- Checks:
  - unit `opga_mod_points_tests` `CharacterList` (harness site);
  - game `chara-select-list` (windowed, 3 runs + no-mod run, fixture `chara-select-list`: hide `vanilla:syn`, swap
    `vanilla:luf` / `vanilla:zor`): the face band per cell differs from the no-mod run at the three cells only and
    agrees between runs; mouse-menus' `CellListView` lists the hidden cell as no target (headless log);
  - game `chara-select-pick` (headless): `fighter_select` with the cursor moved onto the swapped cell, A, A (costume),
    A (support): the block's fighter is Zolo.
- Fast tier with translate (wrap); game cases the two above, `hidden-select`, `stage-select-entry`.

As built (`select.characters` in `mods/points/menu.{h,cpp}` (`BuildCellListAdapter`, `StatePlaceCellsAdapter`,
`UpdateRandomPickAdapter`, `CharacterPage`, the script binding) and three `wrap` rows of `projects/opga/sites.toml`; test
`opga_mod_points_tests` `CharacterList` (the harness's sites 64-66); fixture `runtime/tests/mods/chara-select-list`; the game
cases `chara-select-list` and `chara-select-pick` of `tools/mods-check.mjs`; `docs/test-entry.md`):

- **RQ5** (Ghidra `opga`, read-only, and the R5j decoder on `main.dol`, 2027-01-01).
  - **Buttons.** Every `andi.` / `andis.` / `rlwinm` / `rlwinm.` with shift 0 in `801B2D98`-`801C1218`, and every `and` /
    `andc` and `lis` of 0x8 / 0x10 / 0x20 there: the pad words are tested only for A 0x8000 (`801B6FE0`), Y 0x40000
    (`801B709C`), X 0x20000 (`801B70C8`), B 0x10000 (`801B3464`, `801B754C`, `801B8558`), held 0x10 (`801B6FF4`) and the
    directions 0x81 / 0x102 / 0x204 / 0x408 (`801B70F8`-`801B7110`, `801B7280`-`801B7298`, `801B75AC`-`801B75C4`,
    `801B82F8`-`801B8454`). **Z 0x80000 and digital L / R are read nowhere on the screen**, so step 7's Z stays free.
  - **Moves over an empty cell.** The grid uses the same list functions as the stage select (phase 5 step 8 RQ8):
    `ListMoveVertical` 801C35F8 steps over state 0 only, `ListMoveHorizontal` 801C3B58 wraps by the count of non-zero
    states, so state 4 keeps the wrap and the cursor may rest on the cell. Resting there: `ShowCellCharacter` 801B419C
    hides the recruit mark for value -1; `UpdateHoverInfo` 801BE3E8 calls `KSCharSelectCHGraph::RequestCharacter` 801B3044
    with +4 and +8, and `SetCharacter` 801B2D98 shows the **full portrait and name of any id >= 0** (only state 2 darkens
    it; -1 gives picture 0x6F, the "?", and no name). So an empty cell's +4 is -1, not the fighter's id (the plan said
    only value -1 / state 4). A on it: `HandleDecide` 801B59AC case 0 plays sound 6 for value -1; X needs state 1
    (`801B7144`). `StatePlaceCells` 801BF874 sets no texture for value -1 with state 4 (only states 2 and 3).
  - **Start cells.** `StateCreateCursors` 801BF388: side i's block fighter (`*(work +0x39F6C)` +4 / +0x68) is searched
    with `FindItemByValue` 801C4BEC (value words only), unless it is 0 or 0x19, which search the default first; -1 falls
    back to the default `*(work +0x39F70)` + 0 / 0xC (`SetSettingsBlock` 801C0608: the menu work +0x7AC); a second -1 is
    stored unchecked (cursor +0x30 / +0xB4). A moved start fighter is found in its new cell; a hidden one falls to the
    default, and the adapter rewrites the default only when that is hidden too.
  - **Y.** `UpdateRandomPick` 801B7850 (`rand` 80226D54: seed `0x803F8488` = seed x 0x41C64E6D + 0x3039, returns
    (seed >> 16) & 0x7FFF) draws id = rand() % 24 until `IsStateOpen(GetCharaState(id))` on every fifth frame below the
    float at `0x803FC880`, then `FindItemByValue(cells, 0x1E, id)` and uses the index unchecked (cursor position, face
    scale, `UpdateHoverInfo` with cell -1's words). The Tournament roll `StateRandomFillCpu` 801BE6BC draws the same way
    but writes the block only (no cell lookup), so a hidden fighter can still be a CPU entrant there (kept; step 5 wraps
    that roll).
  - **Restart.** `BuildCellList` has one caller (`StateLoad` 801C013C). `Restart` 801C0E80 (callers `OpenCharSelect`
    801AE750, `UpdateOpenTrainingSelect` 801AF188, `UpdateWaitGameSelect` 801AF55C, `OpenAtSubMode` 801AFD94) runs
    `SetupSprites` 801B92F4, whose loop `801B95D8`-`801B960C` calls `SpriteDef::SetupFlat` 80193B80(face, 5, 0x55, ...) for
    sprites 0x2D-0x48 (rewriting each face's flag word), then `StatePanelsIn` > `StatePlaceCells` from the cell words that
    are still there. `ResumeSelections` 801C063C only ORs 0x40 into the face flags.
- **`select.characters`** (list, `mods/points/menu.h`). Entries are the 24 fighter cells in cell order (the grid runs down
  each column; the Versus grid's DATA cells 0x18-0x1B are not entries and keep their cells), read from the grid copy the
  base read (`character.select_grid` or `_versus` through `mods::tables::Resolve`), ids `vanilla:<code>`, entry = the
  id. After the base the page is laid out by `CharacterPage` as `StagePage` does: a removed fighter leaves its cell empty
  (value -1, +4 -1, **state 4**, face flag 0x2000000), the others fill the remaining fighter cells with their own three
  words (a locked fighter stays locked). Three sites: the list on `BuildCellList` 801BD518; `StatePlaceCells` 801BF874
  flags the empty cells again after the game placed them (the Restart path); `UpdateRandomPick` 801B7850 advances the rand
  seed past every draw whose first open id is a hidden open fighter, before a frame that draws (frame + 1 below the limit
  and a multiple of 5), so Y never picks a fighter without a cell (logged `[mods] select.characters: the random pick
  skipped N draw(s) of hidden fighters`). When a side's start fighter and its default are both off the page, the default
  word becomes the first open fighter shown (a hub note). A page without an open fighter is refused: one warning, the
  game's page stays (both the start search and Y need one). Adds are refused with a note; they come on step 7's pages.
  With no subscriber the three adapters run the base only (no read, no write); a subscriber that changes nothing leaves
  every word. Logged once per page: `[mods] select.characters: 23 of 24 fighters shown (hidden: vanilla:syn); cells 0:0x16
  ... 7:- ...`. Scripts: `ids`, `contains`, `remove`, `move`; `add` returns false ("extended fighters come on runtime
  pages"). The pointer adapter needed no change (mouse-menus' `CellListView` already treats states 0 and 4 as no target).
- **Checks** (2027-01-01, main checkout; times of this checkout):
  - translate 8.2 s (three wrap sites); build 50.5 s (a reconfigure: the glob picked up step 1's `chara_probe.cpp`) and
    6.4 s incremental; ctest `-R '^opga_'` 46/46 5.3 s (a first run failed on a wrong cell index in the new test itself,
    fixed); check-tables 482/482, 0 unlisted, runtime literals 14 (13 vanilla, 1 moved, 0 open) 1.1 s; check-sites 345/345
    0.9 s; m1 gate FINISHED 1.0 s; `mods-check` headless 44/44 6.3 s. No translator change, so no `dotnet test`.
  - game `chara-select-pick` (headless, 46.3 s): the page line as above, the chara probe P1 +0xC 0x1 `zor`, P2 0x9 `crc`,
    `ko:p2@frames=300`, `battle.end`.
  - game `chara-select-list` (windowed, four runs of about 7 s, 26.5 s): the page line (cell 7 `-`, 2 `0x1`, 9 `0x0`, the
    rest as the grid), the script line (`removed true, moved true true, added false`), no page line without the mod; per-
    cell mean difference of the face middles against the no-mod run: cells 2 / 9 / 7 66.1 / 33.6 / 10.2, every other cell
    0.0-2.9; the three mod runs within 7.5 of each other; the pointer adapter lists 27 cells (not 7) with the mod, 28
    without. A first run with the default start fighter failed at cells 3, 8, 10 and 16 (17-51): the 1P cursor model
    stood on Luffy's cell (9 with the mod, 2 without) and covered its neighbours; `fighter_select:p1=20` starts both pages
    on Vivi (cell 8, which stays). Shanks is darkened in a new record, so his emptied cell differs by only about 10
    (threshold 6 for that cell).
  - routes: `hidden-select` 14.8 s (windowed), `stage-select-entry` 37.3 s, `fresh-save` 11.3 s (golden `ed95981b...`,
    two runs agree). The Y skip is proven by the unit test only: in a new record the hidden Shanks is not open, so the
    game's draw never reaches him on the fixture's page.

### Step 7: runtime pages of extended fighters

Goal: visible extended fighters are picked on runtime pages of the character select and play.

- `mods/chara_pages.{h,cpp}` (+ a pure layout file and the indicator in the overlay): the pages of I10, Z switch (all
  cursors in state 0, lists idle), indicator, runtime cells (value, +4, state from the extended record), the runtime
  indexes of face / name / portrait served by a runtime-tier `TexMan::Get` handler; a wrap of
  `KSCharSelectCHGraph::SetCharacter` `801B2D98` (and the costume-state name at `801B74E8`) that moves an extended
  id's name index; `visible = true` honoured for characters; mouse-menus' character select view follows the page.
- RQ8: the groups and sizes behind the faces (id + 0x38), names (id + 0x56) and portraits (graph +0x44 / +0x4C, group
  0xD + id): which group each sprite draws from, its `TexMan::Open` count, the highest vanilla index, so the runtime
  indexes are free and drawable (phase 5 RQ10 did the same for group 8).
- Pictures: `[files.menu]` `face` (40 x 47), `name` (PNG), else the base's pictures, else a text-service name picture.
- Checks:
  - headless `chara-pages` (unit `opga_chara_pages_tests`): layout for 0, 1, 24, 25, 64 visible fighters;
  - game `chara-pages` (windowed, 3 runs + no-mod, fixture `chara-pages`: two visible fighters on the step 2
    pattern): `fighter_select`, `+0.5:Z:0.1`; the two face cells show the fixture's faces (region mean against the
    PNG), the name sprite the fixture's name; after `+2:Z:0.1` the vanilla page equals the no-mod band; one pointer run
    clicks the indicator;
  - game `chara-pages-pick` (headless): Z, A on the first cell, A, A: the battle's probe shows P1 +0xC 0x20 and the
    canonical packs; `ko:p2@frames=300`;
  - game `chara-pages-locked` (headless): the second fighter has state 2 in the extended record: A gives sound 6, no
    pick.
- Fast tier with translate (wraps); game cases the four above, `chara-select-list`, `hidden-select`.

As built (`runtime/include/mods/chara_pages.h`, `runtime/src/mods/chara_pages.cpp` (six runtime-tier handlers and a module of
the `TexMan::Get` runtime tier, owner `runtime:chara-pages`), `runtime/src/mods/chara_pages_layout.cpp` (pages, ring, grid
cells, pack groups: pure), `runtime/src/chara_pages_overlay.cpp` (the indicator) and its call in `settings_overlay.cpp`;
`LoadCostumePac` / `UpdateGrid` of `mods/costume_picker.cpp` hand extended ids to the pages; `[files.menu] face` / `name`
in `mods/chara_content.{h,cpp}`; a character's `visible = true` honoured in `mods/registry.cpp`; mouse-menus' grid view;
three new `wrap` rows and the pages as a user of three more in `projects/opga/sites.toml`; test `opga_chara_pages_tests`
(new), `opga_registry_tests` (visible honoured); fixture `runtime/tests/mods/chara-pages`; the headless case `chara-pages`
and the game cases `chara-pages`, `chara-pages-pick`, `chara-pages-locked` of `tools/mods-check.mjs` (and `registry-bad`'s
row now `yes`); `docs/test-entry.md`):

- **RQ8** (Ghidra `opga`, read-only, 2027-01-01, through the ghidra-mcp agent).
  - **Group 5** is opened by `KSCharSelect::Create` 801C13B4 with `TexMan::Open(5, 0xFF)` (801C1478; 6 at 801C1484, 7 at
    801C1490, 0xD + i for i < 0x18 at 801C14A4, all 0xFF) and filled by `BUFF/char_sel_main.pac` (`StateLoad` 801C0060,
    `TexMan::LoadGroup(entry, 0)` 802CCE24 with the pack's group and start attributes). Indexes the select asks for: 0 label,
    1-5 costume labels (`SetupSprites` 801B92F4), 1-0x20 Tournament tags (801BA590 / 801BA59C), 0x20-0x2A the level label and
    digits (`ShowLevelStats` 801BD0FC), 0x2B-0x2D the DATA menu (`OpenDataSlotMenu` 801B3AF0), 0x30-0x31 progress data
    (`OpenProgressDataMenu` 801B378C), 0x38-0x4F faces, 0x51-0x54 DATA, 0x55 "?", 0x56-0x6D names, 0x6E, 0x6F the empty
    portrait, 0x71-0x83 support tabs and list (`KSSupportList::Init` 801BBF20), 0x84 the empty entrant, 0x85-0xBB support
    names (`BuildOwnSupportItems` 801BBAD0), 0xBC All Support, 0xBD-0xD4 the Tournament faces (801BA548). So 0xD5-0xF4 is
    free (no store to a sprite's index was scanned exhaustively: inferred from the setup callers); the pages take 0xD5-0xEE,
    the picker already has 0xF5-0xFE. An extended id at the game's formulas collides: id + 0x38 is a name, id + 0x56 a
    support tab, id + 0xBD inside the free range (the Tournament's entrant face of an extended fighter: not handled).
  - **Group 6** (801C1484, 0xFF) holds `char_sel_cos_def.pac` (`LoadDefaultCostumePictures` 801BA208, FSM type 0x20,
    `LoadGroup(entry, 6)`): picture id of each vanilla fighter. The graph sprites are work +0x228 + (2 side + 6) x 0xB4 (flat,
    `StateCreateCursors` 801BF72C-801BF738); `KSCharSelectCHGraph::Update` 801B3128 copies +0x40 / +0x48 into sprite 0 and
    +0x44 / +0x4C into sprite 1; they draw through `KSSprite::Draw` 801C5CE4 > `DrawPicture` (801C5D54) > `TexMan::Get` at
    801C84C4. No `TexMan::Get` call lies in 801B2D98-801C1218; KSSprite's are `SetNodeTexture` 801C518C, `DrawQuad` 801C82F0,
    `DrawPicture` 801C84C4 (and `GetPictureHeight` 801C8960, `GetPictureWidth` 801C89C4, `GetTextureWidth` 801C89FC).
  - **`SetCharacter` 801B2D98**(graph r3, id r4, state r5): id -1 gives +0x3C -1, +0x44 5, +0x4C 0x6F, +0x10 1 (no name);
    state 2 sets bit 0x20 of sprite +0xB4, colour 0x14 and +0x10 1; else colour 0x7F, +0x10 0; then +0x3C = id, +0x44 = 6,
    +0x4C = id (801B2F30-801B2F44). The name plate is work +0x31E18 + 0xB4 side (work = graph +0x24, side = graph +0x18),
    index id + 0x56 while +0x10 is 0 (801B2E5C / 801B2FC8). Callers: `RequestCharacter` 801B3108 (ids >= 0x18 are DATA slots
    at 801B307C, the split quirk keeps 0x20 up a fighter) and `RefreshCharacter` 801B2D78; `RequestCharacter`'s callers
    `UpdateHoverInfo` 801BE424 (cell +4 / +8), `HandleDecide` 801B6E18, `StateDecodePassword` 801BEB2C.
  - **`UpdateGrid` in the costume state** (801B73C8-801B7548): state 2, id = block +4 + 0x64 side (801B7400), graph, then
    `TexMan::IsOpened(id + 0xD)` (801B7424) and the side's pending flag 0 (801B7444) gate the writes +0x3C id, +0x44 id + 0xD
    (801B7460), +0x4C cursor +0xB4 (801B7464) and the name id + 0x56 (801B74E8).
  - **The costume pack.** `LoadCostumePac` 801BA25C(work, id, side) returns at once when the side's pending flag (+0x32718 +
    4 side, 801BA284) or the id's loaded flag (+0x18 + 4 id) is set; `Open(id + 0xD, 5)` (801BA2C4) runs only for a closed
    slot; the close loop over 0-0x17 keeps the id, both sides' block fighters and the other cursor's cell and closes /
    reopens the rest (801BA3A8 / 801BA3B4); then `GetCharaCode` (801BA3D4), the path from 0x803181B8,
    `FsmArchive::SetExtTypeCallback(0x21, 801BA120, work)` (80252638, at 801BA400) and `SnFileLoad::Load(path, 1)` (801555D0,
    at 801BA40C; returns the task handle, kept at +0x32720 + 4 side); pending and loaded = 1. `KSCharSelect::Update` clears
    handle and pending when `SnFileLoad::IsDone` (80154D24, at 801C04D0) reports done. `OnCostumePacLoaded` 801BA120(entry,
    work) (called by `FsmArchive::ProcessAll` 80252704, void): attr = entry +0x10 (the FSM directory entry's second attribute
    word), group = attr + 0xD (801BA14C), `IsOpened` (801BA158) or return, `LoadGroup(entry, &word)` (801BA16C; low half the
    group, high half the first index), done flag work +0x78 + 4 attr (801BA188-801BA194). So for an id from 0x20 the flags
    land on other fields (id 0x20's loaded flag +0x98 is id 8's done flag; attr 0x20's done flag would be +0xF8, the side-0
    graph task), which is why the pages load the pack themselves. `ReleaseResources` 801B9984 (from `Destroy` 801B9E90 at
    801B9EB8) closes 5, 6, 7 and the open groups 0xD-0x24 (bound 801B99DC) only.
  - **TexMan.** `IsOpened` 802CC16C (slot != 0), `Open(g, n)` 802CC2B4 (g < 0 takes a free slot of 0x30-0x3F; no
    already-open check: it replaces the pointer), `Close` 802CC228 (destroys each record's TexObj, frees the block, clears
    the slot; a closed slot is a no-op), `LoadGroup(entry, word*)` 802CCE24 (null word: the entry's own group / start).
- **The pages** (I10, runtime tier, attached always; `Configure` after `PlanCharacters`). The visible extended fighters of the
  character registry (a character's `visible = true` is honoured now: no "stays hidden" note) fill pages of 24 fighter cells
  in cell order (the Versus grid's DATA row stays); each cell from `KSRecordQuery::GetCharaState` 80193908 at
  `BuildCellList`: 0 / 1 value = +4 = id, state 1; 2 value -1, +4 id, state 2 (darkened face); 3 / 4 value -1, +4 -1, state 3
  ("?" face 0x55); no fighter: value -1, +4 -1, state 4 and the face's no-draw flag. **Z** (pad trigger bit 0x80000 of port 0,
  and port 1 with two humans or in the Tournament) is taken on the first cursor's update (`KSCharSelectCursor::Update`
  801B8FD4) while no cursor is in a list (states 0 and 5 only) and every grid cursor rests; the vanilla words are saved at
  the first switch and put back on the vanilla page; each resting cursor's list gets its arrival flag so the game refreshes
  the big picture and name; sound 2. On a runtime page Y is dropped from the trigger word (UpdateRandomPick would store a -1
  cell index). A Restart (`StatePlaceCells` from the words still there) gets the page's faces back.
- **Pictures.** Faces: index 0xD5 + cell, answered by the pages' module of the TexMan::Get runtime tier (lookups from TexMan's
  own code 802CBF4C-802CD400 are not answered) with a record of `[files.menu] face` fitted to 40 x 47 (owner
  `runtime:chara-pages`), else the base's face record. `SetCharacter`'s wrap turns an extended id's portrait index (group 6)
  into its base's and its name plate into 0xED + side (a record of `[files.menu] name`, else the text service's `name`, else
  the base's name 0x56 + base). The handler reads guest memory only (no guest call), so it needs no reentrancy guard.
- **The costume pack** of an extended fighter: `LoadCostumePac` (the picker's handler asks the pages first) opens group
  `PackGroup(id)` = 0x48 + i (`texman.slots` has 256 rows) with 0xFF records and starts the game's own load of
  `BUFF/char/char_sel_x20.pac` (the path from `GetCharaCode`, the canonical code; step 2 serves it with the base's bytes or the
  `select_portrait` role) with the side's pending flag and handle, so `KSCharSelect::Update` ends it as its own. The wrap of
  `OnCostumePacLoaded` sends an entry to that group with `LoadGroup(entry, &word)` when a runtime load is in flight and no
  game load of the entry's attribute is (the picker's handler notes every game load after its body); the game's body runs
  otherwise. After `UpdateGrid` in the costume state the portrait graph gets (group, cursor +0xB4) with the game's cross
  fade once per change and the name plate its picture. `ReleaseResources`' wrap closes the pages' groups first.
  Logged: `[mods] chara pages: P1 loads the costume pack of 0x20 chara-pages:one: BUFF/char/char_sel_x20.pac into group
  0x48 (handle ...)`, `the costume pack of 0x20 (entry attribute 0x1) is loaded into group 0x48` (seen: the canonical file
  with Zolo's bytes carries attribute 1, Zolo's id), `the costume list of chara-pages:one shows group 0x48`.
- **Indicator and pointer.** "Z  Fighters 2 / 2" in a dark box (0.42-0.68 x 0.075-0.115 of the picture, above the grid right of the title; a first box at 0.105-0.15 covered the top row's faces) while a
  select with runtime pages took input in the last 0.2 s; mouse-menus adds it as item 28 (24 / 28 cells first) that presses Z.
- **Not handled** (noted for later steps): the Tournament's entrant faces of an extended fighter (id + 0xBD), the party
  select (phase 7), a costume picker-taken extended fighter's portrait index (the pages show costume k's picture k).
- **Checks** (2027-01-01, `programs/Recomp-p5` on `mod-p6-int` after the step 8 merge 0a547a7; translator unchanged, so no
  `dotnet test`): translate 8.3 s (three wrap rows); build 41 s (new files, CMake glob) / 18-23 s incremental; ctest `^opga_`
  50/50 5.5 s (`opga_chara_pages_tests` new; a first run of the merge had `opga_host_file_recovery_tests` fail once under
  `-j 12` and pass alone and on the rerun); check-tables 482/482, 0 unlisted, 0 open runtime literals 1.3-1.6 s; check-sites
  366/366 1.1 s; m1 gate FINISHED 1.9 s; `mods-check` headless 47/47 6.3 s (`chara-pages` new; `registry-bad`'s row now
  `yes`).
  - game `chara-pages` (windowed, 64 s: three runs, one pointer run, one without the mod): page 1 cells `0:0x20/1 1:-1/2`,
    the rest `-1/4`; cell 0 mean 230/2/224 (magenta), cell 1 about 2000 of 3843 pixels dark green (mean 45/26/12); 20,362 cyan
    pixels of the name picture (0 without the mod; `name plate lookup 0xED from 0x801C84C8`, `KSSprite::DrawPicture`); 158
    white pixels of the indicator text (0); the runs agree within 1.4; after the second Z every cell within 1.3 of the no-mod
    page; the pointer run clicks item 28 and opens page 1. First tries: the name plate address was wrong (the plate is work
    +0x31E18 + 0xB4 side; 0x31E98 reads an unused sprite) and the first indicator box covered the top row's faces (cells 7 /
    14 differed by 13).
  - game `chara-pages-pick` (headless, 49 s): `A on cell 0 (0x20) of page 1`, the pack `BUFF/char/char_sel_x20.pac` into group
    0x48 (entry attribute 0x1), the costume list on group 0x48; P1 +0xC 0x20 costume 0x4 code x20 model 0x4, requests
    `chara/x20_1p_c.pac`, `x20_5p_a.pac`, `x20_5p_b.pac`; P2 0x9 crc; `ko:p2`. A first try stalled: the CPU's cursor stood
    on an empty runtime cell (Crocodile's cell 23), so the case presses Z back to the vanilla page after P1's pick.
  - game `chara-pages-locked` (headless, 13 s): `A on cell 1 (-1, refused, locked 0x21) of page 1`, no pack load, no list.
  - routes: `chara-select-pick` 46 s, `costume-pick` 48 s, `stage-select-entry` 38 s (headless); `chara-select-list` 36 s,
    `hidden-select` 16 s, `costume-picker` 39 s (windowed). P196 (`fighter_select:stage=0xA`) not touched: the pick route
    keeps RANDOM.
  - Not reached in a run: a page switch with two human pickers, the Tournament (its entrant faces), a Restart back from the
    stage select onto a runtime page, a second extended fighter's pack in the same select; the `ReleaseResources` close line
    is not checked by a case (the character select is always suspended, not destroyed, when the stage select opens:
    801AE330 calls `SuspendForStageSelect` 801C1218; whether the pages' groups 0x48 + i are closed or kept across that
    suspend is open).

Note (P219, 2027-01-01): **the portrait follows the picked costume.** When the costume picker takes an extended fighter's
list (more or other costumes than its owned slots), the cursor's item +0xB4 is a row of the picker's window, so
`AfterUpdateGrid`'s "picture = item" showed picture 4 on every row past the fifth. `AfterUpdateGrid` now asks
`costume_picker::RowPicture(work, side, id, row)`, which answers the picture of the costume on that row of a taken list
(nullopt otherwise: the row is the costume): costume k < 5 picture k of the pack, an added costume with
`files.select_picture` 0x10 + index - 5 of the fighter's pack group (`PortraitOf` now fits and serves that record in
group 0x48 + i too: `PortraitGroup`, the pictures module maps the pack group back to the fighter), else its base's slot.
The picker's own portrait writes stay for vanilla fighters only. Logged on each change: `[mods] chara pages: P1 portrait of
chara-costumes:c5 (row 4): group 0x48 picture 0x10`. Also (the P179 verifier's finding): `PadTrigger` reads the
Tournament mode through the settings block copy at work +0x39F68, as the game does (`SetSettingsBlock` 801C0608 stores the
same pointer at +0x39F68 and +0x39F6C, so behaviour is unchanged; not re-read in Ghidra by this change).
- **Fixture** `chara-costumes` (in `runtime/tests/mods/chara-pages`, enabled only by the new case): c0-c4 slots 0-4 of
  `chara-pages:one` (bases `vanilla:zor/0`-`4`), c5 / c6 indexes 5 / 6 with solid yellow / blue select pictures written
  at test time.
- **Checks** (2027-01-01, `programs/Recomp-p5` on `mod-p6-int`; no translate, sites unchanged): build 21.5 s (20.7 s the
  rebuild); ctest `^opga_` 50/50 4.7 s; check-tables 482/482, 0 unlisted, 0 open runtime literals 1.0 s; check-sites 366/366
  0.8 s; m1 gate FINISHED 0.9 s; `mods-check` headless 47/47 6.5 s.
  - game `chara-pages-costumes` (windowed, 72.5 s: three runs of about 21 s): rows 0-4, 1-5, 2-6 of 7; portraits c0 0x0, c1
    0x1, c2 0x2, c3 0x3, c4 0x4, c5 0x10, c6 0x11, c5 0x10 on each run; the portrait box 110,395 of 115,563 pixels yellow at
    c5 (both times), 110,364 blue at c6, none elsewhere; step differences 36-241; runs within 2.3. A first try captured
    0.8 s after each press and caught one run's cross fade half way (27,021 yellow); the case now waits 1.2 s. Each run
    logs c0 twice (the first picture written again after the game's own graph write): the case drops repeats.
  - touched: `chara-pages` 63.8 s, `costume-picker` 60.0 s (windowed); `chara-pages-pick` 49.6 s, `costume-pick` 48.3 s,
    `chara-select-pick` 46.7 s (headless).

### Step 8: the Command Chart of a new fighter

Goal: the chart of an extended fighter shows its own names and command rows.

- Role `command_chart` (step 2 serves it); the text-service path of I9 (`lang/` keys `chart.<name>.0`-`.24`) through a
  runtime-tier `TexMan::Get` handler on the chart's group while the chart's load task for an extended fighter ran
  (`CommandListLoad::Update` `80161D70` opened it; the group at pause work +0xD4).
- RQ7: the chart's group opening (`TexMan::Open(-1, 0x1B)` in `80161F6C`), whether the draw `80162E50` reads the
  record per frame (as `KSSprite::Draw` does) and what `8016202C` indexes for the support row (support id in group
  0xB, `eng_str_cmd_support.tpl` 0x86 + id) so a fighter's own support rows stay vanilla supports (I14).
- Checks:
  - game `chart-own` (windowed, 3 runs, fixture `chart-own`: a fighter with `lang/` chart names, one with a shipped
    `cmd` pack): `versus:p1=...` and `DIRECT_CHART_PAD`; the name column region differs from the base's chart and
    agrees between runs; the pack fighter's region equals a run of its pack's source;
  - game `chart-base` (headless): an extended fighter without the role: the file log serves `cmd_x20.pac_eng` with the
    base's bytes, the chart opens (`CommandList_Init` logged), no fault.
- Fast tier, no translate; game cases `chart-own`, `chart-base`, `quirk-chart`, `pause-item`.

As built (`runtime/include/mods/command_chart.h`, `runtime/src/mods/command_chart.cpp`, `command_chart_names.cpp`;
`runtime/include/mods/texman_runtime.h`, `runtime/src/mods/texman_runtime.cpp`; `PlanCharacters` and `Boot` in
`mods/boot.cpp`; the two wrap rows `game.PauseMenu::Destroy` 80160B7C and `game.CommandListLoad::Init` 80161F6C of
`projects/opga/sites.toml`; the TexMan::Get handler of `mods/stage_pages.cpp` moved into the shared runtime tier; test
`opga_command_chart_tests` (new); fixture `runtime/tests/mods/chart-own`; the game cases `chart-own`, `chart-base` of
`tools/mods-check.mjs`; `docs/test-entry.md`):

- **RQ7** (Ghidra `opga`, read-only, decompiled 2027-01-01). The group is opened by `PauseMenu::Init` 80160CC0, not by
  80161F6C: `TexMan::Open(-1, 0x1B)` after the item list, stored at pause work +0xD4 and passed with
  `BattleParam::GetPlayerCharacter(player)` to `CommandListLoad::Init` 80161F6C(fighter id, group) at 80160FF8 (load
  work +0 group s16, +4 fighter id; `CommandListLoad::Update` 80161D70 names the file with `GetCharaCode` of that id);
  `PauseMenu::Destroy` 80160B7C closes it (`TexMan::Close` of work +0xD4). `CommandList::DrawRow` 8016202C calls
  `TexMan::Get(group, index)` for every name each time it draws a row (no record is kept); the support row's name is
  `TexMan::Get(0xB, 0x86 + support)` (0xB:0xBC "Cannot be called."), never the chart's group, so a fighter's support row
  shows the vanilla support names (I14). The file's own lookups: `TexMan::LoadGroup` 802CCE24 (the unpack) gets every
  record of the group and writes the image header into it (+0, +0xC, +0x10, +0x12, +4 = the TPL block for image 0).
- **Two sources, combined** (I9). The role `command_chart` is step 2's (a whole pack, a derived pack, or the base's file
  under `cmd_x<id>.pac_eng`). `lang/` keys `chart.<name>.0`-`.24` (`<name>` the registry name) replace single names:
  `Configure` (after `PlanCharacters`) makes a text service picture of each key (owner the mod); a key whose text the
  pause font cannot draw is a report warning and that index keeps the file's name; 25 and 26 stay the file's. Boot line
  `[mods] command chart 0x20 chart-own:own: 24 name(s) from lang/ (0-2, 4-24), the others from the base's file` and a
  report note; with the role set the note says the names are drawn over the file's.
- **The runtime tier of TexMan::Get** (`mods/texman_runtime.h`). The hub allows one runtime-tier handler per site and
  `stage_pages` held it, so `texman_runtime` is now that handler: it asks each module's answer in order (the stage
  pages, then the chart, then the costume picker's pictures since the merge into the integration branch; first nonzero
  record wins, else menu.texture and the game). A handler also gets the guest
  return address. Step 7's face, name and portrait indexes can join it the same way.
- **Answer only the draw.** The chart's handler answers a lookup of the live chart group only when the return address
  lies in `DrawRow` (8016202C-80162B7C): the unpack's lookups (seen in runs: the first is index 0 from 0x802CCED0, inside
  `TexMan::LoadGroup`) must reach the game's records, else `AttachHeader` would write the file's header and the TPL
  block pointer into a runtime record. The answer is a record of its own in mod RAM (owner `runtime:command-chart`, 0x18
  bytes a picture): the text picture's image entry and format with the size scaled to the chart's 23-px names
  (`ChartSize`: a 33-px label of width w draws round(w x 23 / 33) x 23; the file's names are C4, 23 px high, read from
  `cmd_luf.pac_eng` / `cmd_zor.pac_eng`). While the pause font is not read the file's record is used. The live chart is
  set by `CommandListLoad::Init` for an added fighter (any of them, so a fighter without names logs its load and first
  draw too) and cleared by `PauseMenu::Destroy`.
- **Seen in runs** (chart-own): the chart of `chart-own:own` (Luffy-based) opens on page 2 with "Magenta Storm", "Magenta
  Fury", "Magenta Hammer" in the three Super rows (the third shown: `third_super` copied from Luffy), "Grand Magenta
  Finish" and "Magenta Comet" (index 24: the fighter takes Luffy's Secret variant 1, as Luffy does); the support row
  still shows the vanilla "Kung Fu Jugon"; `chart-own:pack`'s chart equals Zolo's in the name column.
- **Checks** (2027-01-01, in `programs/Recomp-p5c`; the translator did not change, so no `dotnet test`):
  - translate 10 s after the branch switch, 8 s with the two wrap rows; build 67 s (first, CMake reconfigured) / 21 s
    incremental; ctest 49/49 (4.5 s; `opga_command_chart_tests` new); check-tables 482/482, 0 unlisted, 0 open runtime
    literals (1.0 s); check-sites 347/347 (0.8 s); m1 gate FINISHED (0.9 s); `mods-check` headless 46/46 (6.7 s).
  - game `chart-own` (120 s, windowed, six runs of about 20 s under the build lock): the name column (Super rows /
    Secret row) differs from vanilla:luf's by 18.5 / 30.7-30.9 on the three runs, the runs agree within 0.1 / 0.3,
    `chart-own:pack` against vanilla:zor 0.0 / 0.0 and against vanilla:luf 14.6 / 21.9; names 19-22 and 24 served from
    lang/, the warning for `chart.own.3` ("Tornado Dash": no 'T'). A first try had `chart.own.16` "Air Dive" (no 'v' in
    the font: refused, as designed) and one capture of only the window frame (160 x 28 px), which the case now takes
    again once.
  - game `chart-base` (21 s, headless): `cmd_x22.pac_eng` read from the composed oga2.apf, loaded into group 0x32 with
    0 lang names, the first DrawRow lookup index 25, no lang picture, no fault.
  - routes: `quirk-chart` 45 s, `pause-item` 74 s (windowed), `chara-files` 54 s (headless), and `stage-pages` 51 s
    (windowed), whose TexMan::Get handler moved into the shared runtime tier.

### Step 9: voice sets

Goal: a fighter's intro, win and in-battle lines come from its voice set.

- `fighter.voice` (provider keyed by fighter): wraps of `PickIntroVoice` `80098F8C`, `PickWinVoice` `80099468` (and
  the four adventure pickers, not exercised), and `PickVoiceId` `80091F68` with the offset compensation of I7; the
  default provider reading `[voices]`; the base-keyed swap of I11 for the two pickers; script bindings (context:
  fighter, opponent, slot or kind; answer a cue id or `vanilla()`).
- RQ9: `PickVoiceId`'s callers besides `PlayVoice` (a second caller would see the compensation); no callee of the two
  pickers writes or keeps fighter +0xC (the swap); `GetCharaSoundIdOffset` has no other caller that plays a voice.
- Checks:
  - unit `opga_voice_tests` (new): kind names, cue resolution, the offset compensation for a Luffy-based fighter
    (offset 0x780 on variant 2);
  - game `voice-set` (headless, fixture `voice-set`: stream cues for intro, win and `hurt`): `versus:p1=voice-set:v`,
    the probe logs the intro `PlayVoiceStream` id = the cue's stream id and its LsStream slot, the `hurt` slot's cue
    id from `PlayVoice` when the CPU's first hit lands, then `ko:p2@frames=600` and the win cue after the KO;
  - game `voice-identity` (headless, no mod): the same route logs the game's own ids (Luffy's intro from its switch).
- Fast tier with translate (wraps); game cases `voice-set`, `voice-identity`, `sound-battle`, `battle`.

As built (`runtime/include/mods/chara_voices.h`, `runtime/src/mods/chara_voices.cpp`; `fighter.voice` in
`runtime/src/mods/points/fighter.{h,cpp}`, seven `projects/opga/sites.toml` rows; `PlanVoices` in `mods/boot.cpp`; the
`[voices]` skip in `registry.cpp`; the probe's voice lines; fixture `runtime/tests/mods/voice-set`; unit
`opga_voice_tests`; headless `voices`, game cases `voice-set` and `voice-identity`; `docs/test-entry.md`):

- **RQ9** (Ghidra `opga`, read-only, 2027-01-01). `PickVoiceId` 80091F68 has **four** callers: `PlayVoice` (bl 80097860),
  `PlayVoiceWithOption` 800976F8 (bl 8009771C, adds the offset at 80097738), `CharaDamage::DamageMain` (bl 8003F64C,
  adds it at 8003F668 and plays through `BattleSound::PlayAt` 800A7574 at 8003F684) and `PlayVoiceEntry5` 80095EA0 (bl
  80095EF0, slot 5 when fighter +0x28 has the KO flag 0x04000000; no offset, no 0xFFFF test; callers `SetupSimple`
  80042224 / 80042250). So the compensation is per caller: the wrap knows the caller by its return address (`cpu->lr`,
  which the translated `bl` sets) and subtracts `GetCharaSoundIdOffset(+0xC, +0x1C)` only for the three that add it.
  `GetCharaSoundIdOffset` has one more caller, `OnSoundCommand` 800292AC (8002934C / 8002936C): a motion script's sound
  id above 0x2C gets the offset; that is a sound command, not a voice slot, and is left alone. The two pickers read
  their own fighter's +0xC once (`PickIntroVoice` 80098FC4, `PickWinVoice` 800994E0, the jump tables `0x8033C590` /
  `0x8033C648`); every other +0xC load is the opponent's (`GetByPlayer(1 - fighter +8)`, 80098FA8 / 80099488); their
  callees (`GetByPlayer` 80023B6C, `GetPlayerFieldA4` 8005A31C, `GetStageId` 8005A67C, `GetValue` 80082044,
  `IsCharaInFlagSet` 800736E0, `rand`) only load; the only stores are to the stack. The swap of I11 is safe.
  `SetPhase` passes the fighter to every picker and the result to `PlayVoiceStream(fighter +0x6878, id)` with no 0xFFFF
  test; `PlayVoiceStream` queues a type-3 entry with the id unchanged.
- **Slot names** (the plan's `attack1 ... taunt` had no source): the 24 slots are named after the code that plays them
  (`chara_voices.h`): 0 `hurt`, 1 `hurt_0a`, 2 `hurt_0d`, 6 `hurt_10` (`DamageMain` from the attack record's reaction +4
  and flag +0xC 0x10), 3 / 4 `ringout` / `ringout_water`, 5 `ko`, 7 `attack` (`AttackMain` 80032708, action 12 of
  `0x802E8B28`, at 800333F8 for move codes 2, 3, 7, 8 with fighter +0x234 bit 0x200, once per attack), 8 `dash`, 9
  `grab`, 10 `item_release`, 11 / 12 / 18 `item_effect_0b` / `_0c` / `_12`, 13 `blown_away`, 14 `jump`, 16 `idle`, 17
  `item_use`, 19 `support`, 20 `support_ride`; 15, 21-23 have no constant call site (`slot<n>`). No call site plays 0xF
  or 0x15-0x17. `[voices.intro]` / `[voices.win]` tables hold the lines against an opponent (the TOML form of
  `intro.<opponent>`; the general line is then `any`); an opponent based on a listed fighter matches it. `continue`
  (`PickContinueVoice` 80098EBC) is a warning: no wrap in this phase. Every problem is a warning; the key is dropped.
- **The chain**: script providers of the fighter's key (else its base's), then the voice set, then the game's code
  (with the base id in +0xC for the pickers of a based fighter). The voice set is not registered as a hub provider:
  the registries are planned after the freeze, so it sits below the script chain as the content owner's answer. A
  list picks with the game's `rand()`. Cue ids resolve on the first line played (file cues get their stream id when
  eventeng.afs is composed); a cue that does not resolve is a runtime warning and the game's line plays.
- **Side effect of the id swap** (RQ9 asked): none seen; a based fighter's pickers take their base's case against
  every opponent. A vanilla fighter without provider or set runs each wrapped function as it is (one table lookup).
- **Checks** (2027-01-01, in `programs/Recomp-p5c`): translate 8 s; check-tables 482/482, 0 unlisted (1.4 s);
  check-sites 349/349 (1.2 s); m1 gate FINISHED (1.3 s); build 22 s + 26 s + 10 s incremental (two link fixes);
  ctest `^opga_` 47/47 (5 s, new `opga_voice_tests`: Luffy's variant-2 offset 0x780 read from main.dol);
  `mods-check` headless 45/45 (6 s, new `voices`); no `dotnet test` (the translator did not change).
  - game `voice-set` (50 s, headless): `versus:p1=voice-set:v,p1cpu=1,p2=9`, `ko:p2@frames=900`: P1 0x20 (base luf)
    against Crocodile loads Luffy's `_e` packs, sound variant 2: intro `set 0xA581` (eventeng.afs #1409), jump (slot
    14, `PlayVoice`) `set 0xA583` with PickVoiceId answering 0x9E03 = 0xA583 - 0x780, hurt (slots 0 / 1, `DamageMain`)
    `set 0xA584` (0x9E04 + 0x780), win `set 0xA582` after the KO; each stream is read from the composed eventeng.afs
    and an AX voice plays it (category voices); P2's lines are the game's. Slot 7 (`AttackMain`) did not come up in
    900 frames (nor in a 2,400-frame run): the CPU's moves of codes 2 / 3 / 7 / 8 with +0x234 bit 0x200 are rare, so
    `attack` and the `PlayVoiceWithOption` caller are covered by the unit test only. An earlier run with `p2=0`
    (variant 0, offset 0) played hurt 0xA584 with PickVoiceId answering 0xA584.
  - game `voice-identity` (43 s, headless, no mod): `versus:p1=0,p1cpu=1,p2=0`: every line `game`, P1's intro 0x82DC
    plays on an AX voice, every slot pick's answer + offset equals the id logged, a win line after the KO.
  - routes: `sound-battle` 46 s, `battle` 70 s (mod on and off), `chara-base` 73 s (two runs), all headless and passing;
    `voice-identity` again 43 s in the same batch.

### Step 10: AI providers

Goal: a script can pick a CPU fighter's attacks and mode and watch its AI, keyed by fighter.

- `ai.tick` (after `UpdateAiMan` `80020564`), `ai.choose_command` (`SelectAttack` `80010390`, `SelectChaseAttack`
  `80010F4C`), `ai.select_mode` (RQ6's entry), `ai.choose_target` (`8001E4C4`, `8001EC98`, with the base-keyed default
  of I11) in `mods/points/ai.{h,cpp}`; script bindings (AI_MAN fields named from the vault: attack id +0x20, step
  +0x34, level, mode).
- RQ6: where the per-fighter AI mode lives in AI_MAN and where `UpdateAiMan` applies a pending mode (AI +0x18 and the
  globals `0x803F7DF0`-`0x803F7E00` of `SetAiMode` `8002000C`); the reader of ai +0x20 (what turns the AI attack id
  into a command), so a provider's answer is one the state machine runs.
- Checks:
  - unit `opga_mod_points_tests` `Ai` (harness sites);
  - game `ai-script` (headless, fixture `ai-script`: `ai.choose_command` answers attack 1 for the CPU
    `vanilla:luf` only, `ai.tick` counts): `versus:p2cpu=4`, 600 fight frames: the probe's AI picks are all attack 1
    for P2 and the tick count equals the CPU's updates; P1 (human, idle) gets no tick; `ko:p2`;
  - game `ai-identity` (headless, no mod): the same route logs the game's own picks (more than one attack id);
  - game `ai-extended` (headless, fixture `chara-base`): the CPU `chara-base:uso` runs Usopp's `ChooseTarget` case
    (the swap logged) for 600 frames without a fault.
- Fast tier with translate (wraps); game cases the three above, `battle`.

As built (`runtime/src/mods/points/ai.{h,cpp}`; six wrap rows in `projects/opga/sites.toml`; the router in
`mods/boot.cpp`; the AI lines of `mods/chara_probe.{h,cpp}`; record results in `mods/script_api.cpp`; fixture
`runtime/tests/mods/ai-script` (mods `ai-script`, `ai-vanilla`); unit `opga_mod_points_tests` `Ai` with six harness sites;
game cases `ai-script`, `ai-identity`, `ai-extended` of `tools/mods-check.mjs`; `docs/test-entry.md`):

- **RQ6** (main.dol, R5j decoder, 2027-01-01; Ghidra was not needed). AI_MAN is the pointer at fighter +0x1D8, not the
  field: `UpdateAiMan` 80020564 loads it (`lwz r31,0x1d8(r3)` 8002057C). The mode lives per AI_MAN at **+0x190**
  (requested) and **+0x192** (current, halfwords). `SetAiMode` 8002000C writes the global 0x803F7DF0, the per-slot
  pending words 0x803F7DF4 / 0x803F7DF8 = mode for both slots and the flags 0x803F7DFC / 0x803F7E00 = 1. `UpdateAiMan`
  runs `AiStatus::Update` 800073B4, then only while `BattleParam::IsRoundInPlay` 8005977C, AI_MAN != 0 and AI_MAN +0x18
  (halfword, "is a CPU") != 0: for its slot's set flag `CpuAI::SetPendingMode` 80019998 (`sth r4,0x190(r3)`, the
  pending word; call 800205C8) and the flag cleared (800205DC), `CpuAI::Update` 800177A0 (800205E4),
  `AiStatus::ApplyMashEscape` 80006B1C. `CpuAI::Update` copies +0x190 into +0x192 at 80017C48-80017C58 before its switch
  on +0x30 (0-0x1C, table 0x8032627C); every mode test reads +0x192 (30 `lha 0x192` in 80008BFC-800195D8, none elsewhere in 80006000-802C0000).
  `InitAiMan` 8001FB68 sets both to 2 (AI work +0x44 = 0) or 0 with `CpuAI::SetMode` 800199A0 and clears the slot's
  flag; `SetupFighter` then asks `SetAiMode` for 1, 3-10 by `BattleParam::GetAiMode` 8005A3D0 (switch 80036318, table
  0x80326CB4). Versus runs mode 0 (seen in the runs); mode 4 makes the Versus CPU make no pick and no ChooseTarget call
  (seen: 788 updates, 0 picks). Other AI_MAN fields InitAiMan writes: +4 slot, +8 id, +0x18 CPU flag, +0x1A the level
  word (`sth` 8001FC50), +0x9C fighter, +0xA0 AI work, +0x152 id halfword, +0x180 / +0x184 / +0x186 / +0x1A8 = -1,
  +0x19E the sub-game (battle types 0xF-0x12 -> 1-4).
- **The reader of +0x20** (RQ6): `UpdateActionStep` 80008BB0 switches on +0x34 (0-0x1A, table 0x8032610C). Step 0xB
  (8000A214) turns attack 0-8 into the AI pad word +0xC once +0x14 bit 0 is set (8000A234, table 0x803260E8: 0x8000,
  0x8000, 0x20000, 0x28000, 0x20000, 0x28000, 0x20020, 0x8020, 0x28020), step 0xE (8000A2E8) attacks 0-4, step 0x12
  (8000A518) its own cases; another attack id gives up (step 0x16). The pickers' pairs (action, attack id, step) are 21,
  unique per (attack id, step): `kPairs` in ai.cpp (immediates 0x11/2, 0x12/5, 0x10/1 and the byte lists r13-0x7FFC ..
  -0x7FC0). `HasActionEntry` 800941A0 is `CharaParam` (fighter +0x1DC) `80027300`. Every pick of the no-mod runs was one
  of the pairs (ai-identity).
- **Points.** `ai.tick` (event, fired after `UpdateAiMan` when its `CpuAI::Update` ran), `ai.select_mode` (provider at
  the entry of `CpuAI::Update`: the pending mode is applied by then and +0x192 is not yet copied; vanilla() is the
  game's requested mode, kept per slot so a written answer is not taken for the game's; answer 0-10 to +0x190),
  `ai.choose_command` (provider on both pickers; answer `{ attack, step }` or `{ attack = -1 }`; vanilla() runs the
  picker; an answer that is no pair or whose action `HasActionEntry` denies is the script's error through the binding's
  check, a C++ provider's is a hub note, and the game's pick runs), `ai.choose_target` (provider on `ChooseTarget` /
  `ChooseTargetAndAttack`, runtime-tier "runtime:chara-base", always attached; answer 0 / 1). Keys are string ids; an
  extended fighter takes its own provider, else its base's (as the stage switches, H6). No wrap on `SetAiMode` (it writes
  globals for both slots).
- **I11 swap.** `ChooseTarget` and `ChooseTargetAndAttack` run for an extended fighter with a base with AI_MAN +8 = the
  base's id and restore it. Neither stores to +8 (no `stw` to 0x8(r31) in 8001E4C4-8001F52C); its callees are the
  AiPlan target setters, AiStatus queries, `CharaParam::IsChara9PartBit2Visible` / `CanUse*ChargeSkill`, `AiItem`
  searches, `IsLoading` and `rand` (named from MAP.txt, not read through). The quirk rows inside these functions
  (`ai_low_hp_target_mode_2`, `ai_item_8000_seeker` at 8001EAFC / 8001F064) read the base's flag byte during the swap:
  a mod that changes those flags for its fighter does not reach them there (the base's value holds, the default copy).
- **Script records.** `ApiReadValue` read no record, so no script could return one (`stage.light_color`'s `{ r, g, b,
  a }` included). It now reads a table of named integers (booleans 0 / 1), sorted by name.
- **Changed from the plan.** `ai-identity` does not compare two runs pick by pick: two headless direct-entry runs are not
  frame-alike (the first pick came at AI update 196 in one run and 215 in another, also with rand's state 0x803F8488
  set at the first AI update), so the case checks that the no-mod picks are pairs of the table with more than one
  attack id, no mode change, and that with `ai-vanilla` (every provider returns vanilla()) the adapters replace no pick
  and no mode while select_mode and the tick run once per update and choose_target once per call. The `ai-script`
  answers of `select_mode` (mode 4, 120 updates) and `choose_target` (0, 100 calls) are windows: held for the whole
  round, mode 4 or a skipped plan leaves the CPU without a pick. The probe's AI pick lines are the chara probe's
  (runtime-tier handlers on the pickers and `CpuAI::Update`), printed with the counts at `battle.ko`.
- **Checks** (2027-01-01, main checkout): translate 11 s (sites changed; `dotnet test` not run, the translator is
  unchanged); check-tables 482/482, 0 unlisted, runtime literals 0 open (1.1 s); check-sites 351/351 (0.8 s); build
  27 s (incremental, 19-24 s after later edits); ctest `^opga_` 46/46 (4.7 s; `opga_mod_points_tests` `Ai`: the swap and
  its restore, the answers, no-pair and no-entry refusals, the pending mode as vanilla(), no tick for a human); m1 gate
  FINISHED (0.9 s); `mods-check` headless 44/44 (5.7 s).
  - game `ai-script` (37.2 s): P2 788 updates = 788 ticks, P1 0; 13 picks, all attack 1 / step 0xB, 13 answers; mode
    0x0 -> 0x4 at update 1, 0x4 -> 0x0 at update 121 (120 answers); 110 ChooseTarget calls, 10 returned 1 (the script
    saw 10 ones after its 100 zeros); `ko:p2`.
  - game `ai-identity` (72.6 s, two runs of 36 s): no mod 26 picks (0x7/0xB, 0x2/0xB, 0x1/0x12), `ai-vanilla` 22 picks
    (0x7/0xB, 0x0/0x12, 0x5/0x12, 0x8/0xB, 0x4/0xB), all pairs of the table, 0 command and 0 mode answers.
  - game `ai-extended` (34.8 s): `chara-base:uso` 0x21 as the CPU, 134 target calls all swapped to 3, picks name 0x21,
    746 updates, no fault.
  - routes: `battle` 75.2 s, `chara-base-cpu` 36.1 s.

### Step 11: special slots and the base-keyed character switches

Goal: a based fighter keeps its base's special code, support class and flag sets; a script can add special logic.

- `fighter.special.init` / `release` / `update` (I12) in `mods/chara_special.{h,cpp}`: thunks in the
  `character.special_hooks` copy, `vanilla()` the saved word; report rows.
- Wraps `character.support_class` (`Support::Init` `80123AC4`), `character.flag_set` (`IsCharaInFlagSet` `800736E0`),
  `character.entrant_masks` (`CollectEntrantMasks` `80070988`) answering the registry fields.
- Checks:
  - unit `opga_chara_special_tests` (new): thunk writing on a fake copy, null words, exclusivity;
  - game `chara-special` (headless, fixture `chara-special`: a fighter based on Kuro (0xC) with an `update` provider
    that counts and calls `vanilla()`): the count equals the fighter's updates, the base's word ran each time, the
    copy's other rows equal the DOL's;
  - game `support-class` (headless, fixture `chara-base`): `versus:p1=chara-base:luf,p1support=<Luffy's support>`, the
    support called once (pad press): the logged class is Luffy's 1, not the default 0;
  - game `special-identity` (no mod): `0 thunk(s) written`, the table probe of `character.special_hooks` equals the DOL.
- Fast tier with translate (wraps); game cases the three above, `chara-base`.

As built (`runtime/include/mods/chara_special.h`, `runtime/src/mods/chara_special.cpp`, `chara_special_guest.cpp`;
`runtime/include/mods/chara_switches.h`, `runtime/src/mods/chara_switches.cpp`, `chara_switches_sites.cpp`; three `wrap`
rows in `projects/opga/sites.toml`; the hook fields `support_class` and `pirate` in `mods/registry.{h,cpp}`
(`HookFieldFlags`); wired in `mods/boot.cpp` (Bind / Attach beside the stage slots, the switch router and the special plan
after the AI router, the writer at the end of `FillTableCopies`); fixture `runtime/tests/mods/chara-special`; unit
`opga_chara_special_tests` (new) and `opga_registry_tests` `TestHookFields`, `TestAgainstDol`; game cases
`chara-special`, `chara-switches`, `special-identity` of `tools/mods-check.mjs`; `docs/test-entry.md`):

- **CharaSpecial** (Ghidra `opga`, read-only). `Init` 8008229C reads fighter +0xC, `mulli 0xC`, `lwzx r12` from the table
  (r4 = the table), `Release` 80082258 / `Update` 80082214 set r4 = the row and read +4 / +8; each tests r12 for 0,
  `bctrl`s with r3 = the fighter and uses no result. Only three fighters have words (main.dol): Usopp (3) Init 8008208C /
  Update 80082088, Crocodile (9) Init 800821D0 / Update 80082098, Mihawk (0xE) Init 8008207C / Update 8008204C; every
  Release word is 0. **Kuro (0xC) has none**, so the fixture's fighter is based on Crocodile, not Kuro.
- **Writer (I12, the H7 pattern).** `chara_special::Install` at the end of `FillTableCopies` (after the fill, so an
  extended row holds its base's words): per provided (fighter, slot) a thunk (owner `runtime:chara-special`) in row
  `copy + id * 0xC`, the old word kept. Logged `[mods] fighter special: <point> <fighter> (<id>) word <n> by <mod>: thunk
  ... (was ...)` and `[mods] fighter specials: <n> thunk(s) written into the character.special_hooks copy`; a key that
  names no fighter is a report warning from Boot (also under `--mods-check`). A key writes its own row only: a provider
  keyed `vanilla:crc` does not reach a fighter based on Crocodile (unlike step 10's AI keys, which fall back to the base's
  provider). `vanilla()` runs the saved word through `guest_call.h` with the game's registers, nothing for 0. Points
  `fighter.special.init` / `release` / `update` (`ProviderPoint<std::string, Call, void>`); script fields `fighter`,
  `id`, `player` (fighter +8), `work` (the fighter), `frame` (update: calls since the fighter's Init); init and release
  set `vanillaRequired`. With the chara probe set, `[chara-special] ko: <fighter> (<id>): init c/v/w, release c/v/w,
  update c/v/w` at each `battle.ko` (calls / vanilla() / non-zero words run).
- **`character.support_class` is not reachable in Versus** (Ghidra, read-only): `Support::Init` 80123AC4 computes the
  class (work +0x458) only when `BattleParam::GetBattleType` 8005A6B4 is 0x10 (the Duck Race, 80123F34) and the support
  data byte +3 is 5 (80123F40); otherwise it branches to 80124270 and never reads the owner's id. The class is
  `CharaParam::GetCharaId` 80097360(`StageObj::GetOwner` 800C7E20) at 80123FA4 through the jump table 0x8033FDA0, r3 used
  for nothing else; it scales the support's fields by the row at 0x8033FA84 + 0x14 * class. So the handler is a
  runtime-tier wrap of `GetCharaId` that answers only the call whose return address is 80123FA8: an id whose
  `support_class` field differs from the class the game would give gets a vanilla id of that class (2, 0, 6, 0xD for
  0-3), a field above 3 is taken as 0. The plan's Versus case `support-class` cannot be built (no direct entry to the
  Duck Race yet); the answer is covered by the unit test, and the game case `chara-switches` checks the other switch.
- **`character.flag_set`**: a wrap of `IsCharaInFlagSet` 800736E0 (a leaf: `cmplwi 0x17`, table 0x8033BB8C, 1 at 80073700,
  0 at 80073708) answering the `pirate` field of a known id when it differs from the game's answer.
  **`character.entrant_masks`**: a wrap of `CollectEntrantMasks` 80070988; after the game's body it reads the work
  (`Task::FindByPriority` 802587C8(0x10) +0x14, entrant ids at +0x7C + 0x7C * order, order bytes +0x838, count +0x74,
  winner +0x870) and matches an extended entrant by its base's bit (the body's `slw` gives 0 for 0x20-0x3F and
  0x60-0x7F), setting result / won / other / pirate; male stays the body's. No game case reaches it (the one announcer set
  has mask 0); unit-tested.
- **Hook fields.** `support_class` (a value field: 1, 2, 3) and `pirate` are character fields no quirk row names; Build
  adds their vanilla sets (the two jump tables, checked against main.dol by `opga_registry_tests`) to the known fields and
  the vanilla entries when it has tables.toml's flags. An added fighter copies its base's; `[flags] support_class = 2` /
  `pirate = false` work, also on a vanilla fighter. Without an extended fighter or an edited field every handler leaves
  the game's answer (each handler compares with the game's and logs only what it changed, `[chara-base] ...`).
- **RQ9 not needed**: the switches of this step answer after the game's body (flag_set, entrant_masks) or replace one
  return value (support_class); no id word is swapped, so no callee can see or keep a swapped id.
- **Checks** (2027-01-01, main checkout; the translator unchanged, so no `dotnet test`): translate 7.1 s (three wrap
  sites); check-tables 482/482, 0 unlisted, runtime literals 0 open (1.1-1.4 s); check-sites 354/354 (0.9 s); build 27 s
  (new files; 19 s after the registry comment); ctest `^opga_` 47/47 (4.6 s; `opga_chara_special_tests` new: no write
  without a provider, only the provided words, unknown key and a row past the copy, exclusivity, vanilla() on a saved and
  a 0 word, the frame count, the count line, the bindings, the support class ids and the entrant masks;
  `opga_registry_tests` the hook fields against the DOL's jump tables, copied, set, typed); m1 gate FINISHED (0.9 s);
  `mods-check` headless 44/44 (5.8-6.3 s).
  - game `chara-special` (37 s, headless): `versus:p1=chara-special:sand,p2=0`: three thunks in row 0x20 (saved words
    0x800821D0, 0, 0x80082098), at `battle.ko` init 1/1/1, update 788/788/788, release 0/0/0 (`ReleaseFighter` did not run
    before the case ends, 1.5 s after `battle.end`: Release is checked by the unit test only), the script's counts equal, its frame field equal to its
    own count; rows 0-0x17 of the copy equal the DOL's, row 0x20 the three thunks.
  - game `chara-switches` (37 s, headless, fixture `chara-base`): `versus:p1=17,p2=chara-base:luf`: Ace's intro line
    asks `IsCharaInFlagSet` for 0x20 once: `[chara-base] flag_set: 0x20 (chara-base:luf) pirate 1 (the game's 0), base
    0x0`, no other answer, 0 special thunks, `battle.end`.
  - game `special-identity` (0.4 s, no mod): `0 thunk(s) written`, no `runtime:chara-special` thunk, no switch answer,
    rows 0-0x17 of the copy equal the DOL's.
  - routes: `chara-base` 72.6 s, `chara-base-cpu` 36.7 s, `battle` 71.0 s (all headless).

### Step 12: `tools/chara-status.mjs`

Goal: a modder writes a fighter's `_status.bin` as text.

- `tools/chara-status.mjs`: read (`.bin` or a pack entry) to `status.toml` with the names of 12.2.3 and back; a port of
  `programs/ModResearch/r2/r2st.py`; sound ids written as numbers or cue ids (resolved by the mod's `[voices]` only at
  run time, so the tool keeps the number).
- Checks: headless `chara-status-tool`: all 79 vanilla `_status.bin` of `oga2.apf` round-trip byte for byte, a field
  edit changes exactly its bytes, the unused fields are copied; unit-free (Node).
- Fast tier, no translate, no game case (an offline tool).

As built (2027-01-01, branch `mod-p6-s12`):

- `tools/chara-status.mjs` (`--check [--dir]`, `--to-toml <source> [<out>]`, `--from-toml <in> <out.bin>`, `--selftest`):
  r2st.py's layout, every byte a field, with the 12.2.3 names (the header lists the r2st.py name of each);
  r2st.py's `unread_2C` + `b32` are one field, `frozen_shell_skip_parts` (8 bytes). Sources: a `.bin`, a `.pac` (its
  type 0x28 slot 0 entry), `chara/<set>_a.pac` or `vanilla:<set>`, read from `oga2.apf` with no extract tree
  (`tools/fsm.mjs`); the TOML reader is `tools/objreg.mjs`'s `parseToml`.
- `status.toml`: one `[status]` table; `from = "<source>"` takes every field not given (a mod lists only what it
  changes), without it every field is required; short lists are filled (sound ids 0xFFFF, voice pairs
  `[0xFFFF, 0xFFFF]`, Super commands -1, frozen parts 0; a number in `voices` is `[n, 0]`); `flags` / `crew_flags` take
  an integer or bit names (`no_damage_from_flag_1000` 0x2, `no_water_ringout_loss` 0x10, `body_flag_200000` 0x100;
  `crew_voice_pairing` 0x1, `ringout_ends_mode_timer` 0x20). Sound ids are numbers: a string (a cue id) is refused with a
  pointer to `character.toml` `[voices]` (step 9). The reserved ranges are not exposed, but a file whose reserved bytes
  are not zero keeps them as `zero_<offset> = "<hex>"` (lossless instead of refusing the file).
- Changed while building: 12.2.3's "bit 2" of +0x06 is mask 0x2 (Ghidra, read-only: `ApplyHit` `lhz` 8003B47C +
  `rlwinm. 30,30`; `RingOutMain` 8002C13C mask 0x10; `SetupFighter` 80036184 mask 0x100). Four more readers of +0x06
  have no name and stay numbers: 0x200 (`PlayHitEffects` 80053E2C, 80053F20), 0x20 (`HasBaseFlag20` 80097154), 0x1 and
  0x8 (`UpdateTimedEffects` 8009237C, 800925F0); vanilla 0x40 has no reader found.
- Checks: headless `chara-status-tool` (new, no fixture): `--check` 79 files identical, 79 through TOML, and r2st.py's
  non-zero census of the same files equal to r2st.py's own run (`status ok 79 bad 0`); `--selftest` 296 field edits
  (every scalar, list element and pair half, on a synthetic file and `vanilla:luf_1p`) each change exactly their bytes,
  unused fields and non-zero reserved bytes copied, `from`, short lists, flag names, 8 refusals; it runs without the
  disc on the synthetic file. Times: `--check` + `--selftest` 0.1 s, `mods-check` headless 5.4 s (43 / 44: `stage-pages`
  fails only because the worktree's build predates phase 5 step 9, `opga_stage_pages_tests.exe` missing; no runtime
  file changed, so no build), m1 gate 0.9 s (FINISHED, check-sites 342 / 342).

### Step 13: docs

- `docs/mod-system-design.md`:
  - 17.10 "Phase 6 as built": I1-I16 and what changed while building;
  - pointers from 8.1 (the `character` and `costume` rows), 8.3, 12.1 item 5, 12.2 / 12.2.1-12.2.8, A.4
    `select.characters`, A.9, A.12, A.17 and 18.1 (the phase 6 row marked done, with a pointer to 17.10);
  - 18.2 "Checks left for implementation": the costume reads (steps 4-5) and the MusyX pop fix with a mod fighter bank
    (still open: no mod bank, I7);
  - the "Not built" list: the AI profile data (I8), the MusyX bank writer (I7), the moveset compilers and rule filters
    (I15), extended supports (I14, phase 9), the party select costumes, nskill, notices, unlock conditions and the GA
    voice pickers (phase 7), the Treasure, pause record and Arena rows (phase 8).
- README, STATUS and CONTRIBUTING: character content (`character.toml` keys, roles, canonical names, pages, Z),
  costume content, voice sets, the new points, `tools/chara-status.mjs`, the test entry keys and
  `OPGA_TEST_CHARA_PROBE`.
- Shared vault `@recomp`: a phase 6 entry on `projects/opga.md`; the canonical-code pattern (a relocated code table
  renames every code-formed file) and the stream-id offset compensation on their concept pages; `obsidian-wiki memory
  sync --vault @recomp`.
- OPGA vault: RQ1-RQ9 filed by their steps; this step checks `index.md`, `log.md` and `hot.md` were synced.
- **The phase tier**, once: build, `ctest -R '^opga_'`, `dotnet test` (if the translator changed), check-tables,
  check-sites, the m1 gate, `mods-check headless`, every game case phase 6 added, plus the cases of the areas it
  touches: fighter and battle (`battle`, `table-relocated-battle`, `quirk-chart`, `pause-item`), AI (`battle` with
  its `ai.level` lines), character and stage select (`hidden-select`, `stage-select-entry`, `stage-pages-pick`),
  sound / voice (`sound-battle`), tables / registries (`registry-probe`, `quirk-edit`, `table-registry`, the
  `registries*` headless cases), saves (`fresh-save`, `record-store`, `card-dropin`, `gci-check`: the costume store),
  files (`archive`, `archive-many`, `pack`), and `mods-check guard` with a `guard-chara` case (the guard build with the
  step 1 and step 2 fixtures on `versus:p1=<fighter>`, 0 misses), because the character steps change which tables the
  game reads. Credits, cli, controls, m3 and m10 only if a step changed what they cover (none planned: Z is a game
  pad bit, not a prompt).

As built (design `docs/mod-system-design.md` 17.10, the new section, and the body's pointers to it: the status line,
8.1 (`character`, `costume`), 12.1 item 5, 12.2's example `character.toml` (the canonical code, roles, `[files.menu]`,
`[unlock] default`, `[voices]`), 12.2.7 (the modder's `.spd` source is a TOML with an `[spd]` table, any file name;
`content/supports/<id>/support.toml` is the registry content file; the P202 verifier's note), 12.2.8, A.4
`select.characters`, A.9, A.12, the A.17 rows `select.costume_list` / `select.costume_pac`, Appendix B, 18.1 (phase 6
done; "Open after phase 6": P220, P221, P193, P223, the Duck Race support class, `ReleaseFighter` timing,
`SuspendForStageSelect`) and 18.2 (the costume reads settled, the MusyX pop fix still open without a mod bank);
`README.md` (the character content, costumes, voices, the AI, chart and select points, `tools/chara-status.mjs`, the
test switches), `STATUS.md` (the I8 row, the phase 6 section, "Next"), `CONTRIBUTING.md` (the character code and its
checks); the step 4 RQ3 wording (79 `chara/*_a.pac` on the disc, 55 condition-0x21 events over the 69 plain-set packs,
85 over all 79); `mods/texman_runtime.{h,cpp}` name the character pages as the fourth module; `tools/mods-check.mjs`
gets the `guard-chara` case):

- **Not in this step:** the shared vault's phase 6 entry on `projects/opga.md` is filed by the orchestrator from this
  step's report; the OPGA vault pages of the RQs were filed by their steps.
- **The phase tier** (2027-01-02, main checkout on `feature/mod-system` from `2106105`, before the docs commit; the
  user's rule: the phase's cases, the touched areas' cases and the guard, no whole suite). Not run: `dotnet test` (the
  translator did not change in phase 6), credits, cli, controls, m3 and m10 (no phase 6 step changed what they cover:
  Z is a game pad bit, not a prompt) and `mods-check all`. Times are wall times of one `mods-check game` process per
  case (`OPGA_MODS_CHECK_ONLY`), one at a time; windowed cases under the build lock.

| Check | What | Result | Time |
|--|--|--|--|
| translate, build | `tools/build.ps1 -Stage translate`, `build/all.ps1 build` | exit 0 | 7.6 s + 24.8 s |
| ctest | `ctest --test-dir build/native -R '^opga_'` | 52/52 | 5.1 s |
| check-tables | `node tools/check-tables.mjs` | 482/482 (84 tables, 71 relocated, 193 quirks), 0 unlisted, runtime literals 21 (20 vanilla, 1 moved, 0 open), region +0xF45A0 | 1.1 s |
| check-sites, m1 gate | `node tools/check-sites.mjs`, `node tools/m1-gate.mjs` | 390/390 (226 platform, 164 wrap); FINISHED | 0.9 s, 1.0 s |
| `mods-check` headless | every headless case (`characters`, `costumes`, `chara-pages`, `voices`, `chara-status-tool` among them) | 50/50 | 10.3 s |
| game cases phase 6 added (headless) | `chara-base` 75.6, `chara-base-cpu` 34.7, `chara-files` 53.8, `chara-stage-sfx` 36.5, `chara-esoteric` 206.0 (three runs and the vanilla run), `esoteric-identity` 51.5, `chara-select-pick` 46.6, `chara-pages-pick` 49.7, `chara-pages-locked` 13.5, `chara-special` 37.7, `chara-switches` 37.0, `special-identity` 0.5, `costume-store` 5.9, `costume-battle` 73.0, `costume-extended` 38.7, `costume-pick` 48.7, `costume-random` 15.4, `voice-identity` 42.9, `ai-script` 36.5, `ai-identity` 73.0, `ai-extended` 39.7, `chart-base` 21.3, `stage-select-decide` 186.6, `voice-set` 50.0 / 49.4 | 23/24 pass; **`voice-set` failed twice**, each time for a line the CPU's round did not produce: run 1 no hurt line (P1 was never hit; jump `set 0xA583` x6, intro 0xA581, win 0xA582), run 2 no jump line (hurt `set 0xA584` x3 through `DamageMain`, intro, win). Every line of the set played from the set in one of the two runs, and no line came from the game; the case needs one 900-frame CPU round to both jump and be hit, which it does not always do: a case-design flake (an open point for the case), not a regression | 1,324 s |
| game cases phase 6 added (windowed, under the lock) | `chara-look` 62.0, `chara-stage-flag` 82.0, `chara-select-list` 34.7, `chara-pages` 63.5, `chara-pages-costumes` 70.5, `costume-look` 62.0, `costume-picker` 60.5 / 61.2, `chart-own` 120.8, `hidden-select` 15.9, `quirk-chart` 45.1, `pause-item` 74.2 | 11/11 pass; `costume-picker` failed once (a vanilla row's label differed from the run without `label_picture` by 10.2 / 11.2 on two runs, threshold below that; rows 3-7 of 8, about 227,000 green portrait pixels and the runs' label bands within 0.6 as before) and passed on the rerun: a capture flake | 752 s |
| cases of the areas phase 6 touched (headless) | `battle` 74.9, `fresh-save` 11.6 (the golden hash), `card-dropin` 26.0, `record-store` 25.1, `stage-base` 76.8, `stage-select-entry` 37.7; windowed `stage-pages` 67.2 (the shared `TexMan::Get` tier) | 7/7 pass | 319 s |
| the guard build | `tools/build.ps1 -TableGuard -Stage translate` / `configure` / `compile` | exit 0 | 9.2 s + 2.9 s + 140.8 s |
| `mods-check guard` (windowed, under the lock) | `guard-fresh-save` 9.6, `guard-registry` 227.1, `guard-battle` 242.8, `guard-stage` 67.9, **`guard-chara`** 75.9 (new: `chara-base:luf` 0x20 against the CPU `chara-base:uso` 0x21, then `chara-files:red` 0x23 with `chara/x23_1p_c` / `_a` / `_b` from the mod) | 5/5 pass, 0 guard misses in every run; `build/guard/native/UserData` untouched | 624 s |

The developer's memory card (`build/native/UserData/USA/Card A`, 24,640 bytes, sha256 `ffdfb4d8...`) is unchanged.

## Uncertainties

- RQ1 may find more argument-borne id tests than the three path-builder trees; each is a row, and tests inside a
  base's own code are reached only when that fighter is a base (as phase 5 step 1 found for stages).
- The AI's tests of the opponent's id (AI status +0xAA) have no rows: a CPU facing an extended fighter treats it as
  "no special case" in those 30-odd branches, not as its base. I11 does not cover them; if a game run shows a
  visible difference, the rows come from the census method of RQ1 (kept as a risk, not a step).
- A derived `a` pack depends on phase 2's pack editor reaching every entry type of a fighter pack (the six moveset
  entries, models, motions, particles); an entry it cannot write falls back to a whole pack built offline.
- Base-less fighters rest on the template rows: BattleData floats of Luffy may not suit a very different body, and the
  content's `[model]` keys only cover the rows 12.2.2 names.
- The runtime pages need free, drawable indexes in the select's groups (RQ8); if a group is full, the pages use a
  texture group of their own and the sprites' group word is rewritten (phase 5 RQ10's rejected option).
- A Secret Attack of a based fighter loads its base's scene data by the relocated name pointers; the heap-5 swap
  (phase 3, R6d) is unchanged, but no step runs a Secret Attack (no scripted route reaches one, phase 3 item 26).

## Decisions taken (2027-01-01)

Taken by the planning worker because the design, phases 4-5 or the standing rules point the way (phases run back to
back without asking). Any can be reopened.

1. **Canonical code `x<id>`** (I2), over the content's own letters: the code names six files and a collision between
   mods would rename them; phase 5 H2 took the same choice for stage files.
2. **Base optional with a documented template** (I1): 18.1 asks for "optional bases"; a template for the body rows
   and required file roles make a base-less fighter well defined instead of zero rows.
3. **Every code-formed role is always served** (I3): a missing name would fail a load the vanilla code does not
   expect to fail; serving the base's bytes keeps a role optional.
4. **Path-builder tests as quirk rows** (I4), the mechanism phases 4-5 proved, rather than a wrap of three path
   builders.
5. **Costumes in full for the select and battle, other pickers with their phases** (I5, I6): 12.2.8 names the party
   select (Grand Adventure, phase 7) and the Treasure viewer (phase 8); they cannot be tested before their direct
   entries exist.
6. **Voices through cues, with the offset compensated** (I7): the sound service already composes streams, and the
   ADX path reaches `LsStream` (fact above); a MusyX bank writer is a separate project (DSP-ADPCM encoder, id ranges)
   no fighter needs to have lines of its own.
7. **AI providers without a data profile** (I8): the providers are the hook; a profile format designed before any
   provider runs would be guessed.
8. **Z for the page switch** (I10): the only button the grid reads nowhere besides digital L / R, and digital L also
   raises the analog-L bit the hidden L reads.
9. **Base-keyed switches and thunks in the special table** (I11, I12): phase 5 H6 and H7 patterns; no codegen change
   for the special slots, base behaviour by default.
10. **Unlocks and notices to phase 7** (I13): every unlock source of the game is Grand Adventure; phase 4 G16 keeps
    the notice guard until then.
11. **Extended supports to phase 9** (I14), although 17.8 item 24 named phase 6 for the `object_type` registry: 18.1
    lists no supports for phase 6, and a new support's attacks, statuses and hit types are phase 9's registries.
12. **Only `status.toml` as a tool** (I15): it is the entry that holds a fighter's voices and command ids (what phase
    6 content needs); the other codecs are ports of the same kind and can follow without a phase.
13. **Steps split and waved** to fit one worker each, two at a time: the design's one "characters" phase becomes 13
    steps in 7 waves.

## Open questions (with recommendations)

None that needs the user. The scope moves (decisions 5, 6, 7, 10, 11, 12) follow 18.1's row and the test points that
exist; each can be reopened.
