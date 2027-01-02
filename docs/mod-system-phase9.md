# Mod system phase 9: status effects and items

Status: built (2027-01-02; as built in design 17.11, the phase tier in step 17). Plan of 2027-01-01, written after phase 6 (design `docs/mod-system-design.md` 18.1, plan
`docs/mod-system-phase6.md`); phases 7 (Grand Adventure) and 8 (modes and extras) are deferred by the user, so phase 9
follows phase 6 directly. The decisions below are taken (the user asked that the phases run back to back); see
"Decisions taken". Each step gets an "As built" note when it is committed.

Phase 9 of `docs/mod-system-design.md` 18.1 adds the following on branch `feature/mod-system`, one commit per verified
step, on top of phase 6:

- **four registries** (8.1, 12.8 item 1): `status` (the 16 status slots of the game and the read-only states dizzy and
  invincibility), `item_effect` (the 10 item-effect slots), `item` (the battle item types 0x1000-0x102C) and `hazard`
  (the objects items create, 0x1100-0x1109), with their vanilla entries checked against `main.dol`, content files,
  extended ids and edits / hides of vanilla entries;
- **side blocks** (12.8 item 2, A.17 `status.route` / `item_effect.route`): the slots of extended statuses and item
  effects kept per fighter in mod RAM and run by the same code paths as the vanilla slots (set, clear, query, timer,
  tick, order, mirror bits);
- **extended hit types** (12.8 item 2): attack word 2 values that name a mod status, for moves, items, hazards and
  supports;
- **appended item and hazard types** (12.8 item 4, A.11 `item.types` / `item.find_hit_type`): type records and
  hit-type rows behind the vanilla ones in the relocated copies, ids 0x1300-0x1FFF, models in every composed stage
  pack, and a `base` whose type-keyed code they share;
- **the A.10 and A.11 hook points** that Grand Battle play reaches (Versus, Training and the other battle types that
  run the same code): status queries, actions, filters, vetoes, events, providers and the runtime HUD layer for
  status and item-effect icons; item spawning, appear lists, containers, pick-up, release, held use, touch, break,
  damage, AI and hazards;
- **extended supports**, moved here from phase 6 (phase 6 I14, decision 11): a support with its own id and object
  type, its `.spd` written by `tools/spd.mjs`, the `support_actor` flag, the character select support pages and the
  chart icon;
- **test switches and probes** for all of it (first wave): forced statuses, hit types, item effects, item spawns,
  pick-ups and releases, and the status and item probes.

Phases 4-6 built what this phase stands on (design 17.8, 17.9; `docs/mod-system-phase4.md` to `-phase6.md`):

- the registry machinery (`runtime/include/mods/registry.h`: six kinds, embedded vanilla tables
  `runtime/src/mods/registries/*.toml` checked by `opga_registry_tests`, extended ids in `USA/ModSaves/ids.toml`,
  `[flags]` edits, hidden entries, the report);
- the relocation map `projects/opga/tables.toml` with the rows of this phase already in it (section "statuses, item
  effects, battle items" and R5l): the relocated copies `item.type_records` (`0x80307DE8`, 117 x 0xD0, capacity 512,
  site `80126070`) and `item.hit_types` (`0x80340120`, 225 x 0x8C, capacity 1024, twelve sites, end site
  `801260A0`), the `[[bound]]` rows `80126040` (`addi r29,r28,0x75`, key `item`) and `80124800` (`GetTypeCount`, key
  `hit_type`), the `[[unmapped]]` rows `status.tick` (`80092338`), `status.route` (`80092200`), `item_effect.route`
  (`8009276C`) and `item.find_hit_type` (`80124918`), the `support.object_type` copy (`0x8030E6B8`) and the eight
  `object_type` / `support_actor` tree quirks of R10e (kept as code so far, 17.8 item 24);
- the bound and end words that the runtime writes from a registry's size (`registry::PlanWords` /
  `WriteWords`, `runtime/src/mods/registry.cpp`): a key with a registry widens, a key without one stays vanilla;
- the Hook Hub, wraps and the thunk pool (`projects/opga/sites.toml`, 4096 thunks at `0x81FFC000`), mod RAM, the
  Luau host, the sound service (cues), the text service, the ImGui overlay of the runtime pages
  (`stage_pages_overlay.cpp`), pack entry edits and the composed `oga2.apf` with derived packs;
- phase 5 and 6 patterns reused here: a base as the template of an extended entry (H1, I1), canonical names (H2, I2),
  thunks in a relocated table instead of a wrap (H7, I12), base-keyed code through rows the translator rewrites (H6,
  I4), offline codecs in `tools/` whose output a mod ships (I15: `tools/chara-status.mjs`, `tools/objreg.mjs`), direct
  test entries and probes (H14, I16), identity cases that compare a run with and without the fixture (P189).

Memory rule (user decision; phase 3 F15). This is a PC recompilation with no memory limit. Nothing in this phase
measures, budgets or fits memory: side blocks, appended records, attack sets, remap tables, thunks and icons take what
they need.

Scope rule (user, standing). Only Grand Battle play is in scope. What only Grand Adventure reaches goes to "Deferred
with phase 7", special games and the other extras to "Deferred with phase 8". Every game check enters its case
directly (set the state, force the outcome, docs/test-entry.md), never by a menu replay.

## Facts this plan rests on (Ghidra project `opga`, read-only, 2027-01-01)

Read for this plan through the ghidra-mcp agent (read-only: nothing renamed, commented or saved). "Code" = read from
code, "inferred" = concluded from what was read; nothing below was seen in a run yet. Each step files its facts in
the vault (entities/status-effects, entities/battle-items, entities/support-data).

- **RQ1. `StageObjType::FindInfo` `801248EC` cannot reach appended hit-type rows (code).** `FindInfo(type, n)`
  compares word 0 of each 0x8C-byte row with the type (`cmpw`). Pass 1 (`80124918`-`80124A18`) forms `0x80340120`
  itself and scans exactly 225 rows (`li r0,0x2D` / `mtctr`, five rows per turn). Passes 2-5 are inlined levels of
  `FindInfo(type, 0)` that run only when pass 1 saw a match but `n` ran out (pass 2 starts with n = 0, so 3-5 never
  run). Only the innermost level (`80124EB4`) uses `GetTable` `80124808` and `GetTypeCount` `80124800` (`bl 80124800`
  / `cmplw r28,r3` / `blt` at `80124F0C`-`80124F14`). A miss prints `0x8030E868` ("[StageObj]id=%d StageObjHitType
  not found") through `800792D0` and returns row 224 (`0x80340120 + 0x7A80`), not null. So a miss in pass 1 returns
  before any count-bounded loop: widening `GetTypeCount` finds nothing new, the provider `item.find_hit_type` is
  needed. Callers: `StageObj::CreateHit` `800CAF7C` (at `800CB18C`), `StageObj::SetHitType` `800CAA98`, itself. Both
  callers skip `FindInfo` when object +0x198 already holds a record whose `StageObjHitType::IsAllocated` `800F5B4C`
  (word 1 bit 31) is set (`800CB134`-`800CB150`) (code) - not used by this plan.
- **RQ2. The type table is count-bounded everywhere (code).** `LoadStageTable` `80126014`: r28 = the stage's record
  count, `addi r29,r28,0x75` (`80126040`), allocates r29 x 0xD0, copies r28 x 0xD0 stage records (memcpy `80126060`)
  and then `(r29 - r28) x 0xD0` bytes from `0x80307DE8` (`subf` `8012606C`, memcpy `8012607C`): the built-in copy is
  sized by the same 0x75, no `mtctr`. Then `RebaseResourceIndices` `8012629C(table, count)` (types >= 0x1000: model +
  0x176, motion + 0x174 unless record +0x14 has 0x400000). The hit-type setup loop ends at `cmplw r5,r6` `80126270`
  with r6 = `0x80340120 + 0x7B0C` (the end site `801260A0`); it counts up to four non-zero words into +0x20 / +0x34 /
  +0x48 / +0x5C and stores +0x78 = `0x800F8820` (`StageObjHit::Init`). Table and count are r13-0x7678 / r13-0x7674;
  their readers `CloneToList` `80125050`, `SetCallbacks` `801252F0`, `Find` `801254A4`, `FindNext` (`801256DC`),
  `SetupSupportEntries` (`801258EC`, `80125A8C`, `80125C34`), `FreeStageTable` `80125EDC` are plain `mtctr count`
  loops over the stage table, the common table (r13-0x7680 / -0x767C) and the shared table (r13-0x7688 / -0x7684),
  matching record +8 (type) and +0x68 (variant, -1 any); the first match wins and stage records come first;
  `ResetTables` `80125E44` zeroes them. So appended records in the relocated copy plus a widened `80126040` count and
  end word `801260A0` are all the type table needs (inferred).
- **RQ3. An object holds a copy of its record (code).** `StageObj::Create` `800D1F70` calls `StageObjType::CloneToList
  (obj+0x10, type, desc+0x72, desc[0x25])`, which copies 0xC8 bytes from record +8 to object +0x18 and links the node
  to record +4: object +0x18 type id (`StageObj::GetType` `800C9260` returns `*(obj+0x10+8)`), +0x1C category, +0x60
  init, +0x64 exit, +0x68 update, +0x6C draw (desc words 0x1D / 0x1E / 0x1F / 0x23 override them). `StageObj::Setup`
  `800D1330` (called at `800D2ACC`) runs the category switch (case 3 `InitPickupItemTimer`) and then `init(obj,
  desc)`; a 0 return prints "user not initialize" and destroys the object. The hit type: `CreateHit(obj, *(u16*)
  (desc+0x90))` when obj +0x24 & 0x8000 and not obj +0x20 & 8, storing `FindInfo(obj+0x18, n)` at obj +0x198 (hit at
  +0x194, hit +0x440 = info +0x18, hit +0x380 = n; info +0x78 called with (obj, info +0x7C) when set). So thunks in an
  appended record's +0x50-+0x5C reach every object of the type (inferred).
- **RQ4. Type-keyed code (census preview, code).** Compares of an object's type with 0x1000-0x110A and switches on
  `type - base`:
  - `CharaDamage::ApplyItemEffect` `8003BD20`: the effect is a **switch on the type id** (`subi 0x1010` `8003BD9C`,
    `cmplwi 0x13`, table `0x80327194`; cases 0x1010, 0x1013, 0x1016, 0x1017, 0x1018, 0x101F, 0x1020, 0x1023, the rest
    nothing), HUD icon clears at `8003BD44` / `8003BD50` / `8003BD5C`. Callers pass `GetType(owner)`
    (`OnHitReceived` `8003C3C0`, `OnAttackContact` `8003DA7C`); `TryAbsorbObject` passes `RollContentsForType(0x101A)`
    and switches on `type - 0x1005` (`cmplwi 0x21`, table `0x80327250`).
  - `InitPickupItemTimer` `800C5D40` (`800C5D5C`) and `UpdatePickupItem` (`800C5B20`): `subi 0x1010` / `cmplwi 0x13`,
    tables `0x8033DBF0` / `0x8033DBA0` (life timer, bank 0x6D glow for 0x1010, 0x1013, 0x1016-0x1018, 0x1023; default
    returns 1).
  - `PickWeightedDrop` `800C6728`: the CanSpawn switch (`subi 0x1005` `800C67BC`, `cmplwi 0x21`, `0x8033DCDC`: 0x1005,
    0x100C, 0x100F, 0x1019, 0x1022, 0x1026) and, with flag 0x20, the whitelist switch (`subi 0x1000` `800C683C`,
    `cmplwi 0x26`, `0x8033DC40`: 21 ids) - any other type gets weight 0, so a new type is **never** rolled as
    contents without a change.
  - `StageObj::Setup` tree `800D1E5C`-`800D1EE8` (hit +0x164 |= 0x200 and event 0xD for 0x1005, 0x1006, 0x100C,
    0x100F, 0x1011, 0x1014, 0x1019, 0x1021-0x1024, 0x1026, 0x1105, 0x2025), 0x1106 at `800D1780`; `Create`:
    0x1023 -> 0x1017 in battle types 0xB / 0x11 (`800D1FB4`), 0x1108 (`800D22A4`, `800D2648`).
  - `AiItem::Register` `8001A378` (0x1025 `8001A3BC`, 0x1016 / 0x1013 / 0x1019 `8001A78C`-`8001A7A0`, 0x100F
    `8001A9EC`, 0x1109 / 0x102C `8001ADB0`-`8001AE10`), `HeldItemUseMain` `8002AFC8` (0x1022, 0x1021, 0x1007, 0x1000 at
    `8002B174`-`8002B25C`), `HeldItemUseCheck` `8002B3F4` (0x100F `8002B494`), `OnHitReceived` (0x1107 / 0x1102 /
    0x1100 `8003C448`-`8003C45C`), `MapItemToQueueCode` (`8003D45C`-`8003D514`, 12 ids), `ResolveInteraction`
    (`800F7A74`-`800F817C`), `GetCpuInterestValue` (`80117748`-`8011776C`), `FindNearestByType` (`80019A2C`-`80019A44`),
    `ThrowVictim` (`800B4E90` / `800B4E9C`), `SetupThrowHits` / `Release` (`800C8094`-`800C85A4`, 0x1022), `OnCarry*`
    (`800C8B44`-`800C8C2C`, 0x100F), `Break` (`800CE804`, 0x101A), `DrawBlobShadow` (`800CED80` / `800CED88`).
  - About 60 compares inside the item modules (`0x800F8000`-`0x80105000`), nearly all testing the **other** object in
    `OnContact` / `OnHit` (seven-id blocks 0x1102, 0x1011, 0x1006, 0x1100, 0x1107, 0x1104, 0x1109 at `800F8E5C`,
    `800F9694`, `800F98A8`, `800FA4A4`, `800FA704`, `801038BC`, `80103B74`; five-id blocks at `80102A68`, `80102BC8`,
    `80102D44`, `80102F3C`; `subi 0x1006` switches at `800FDA04`, `800FDBC4`, `800FDD88`, `800FDF40`, `800FE454`; and
    single tests `800FAA28`, `800FE090`, `800FE510`, `80101DA4`, `80103EB8`, `801050C8`).
  - `OnAttackContact` has no type immediates: it switches on the contact class (hit +8); `PickUpItem` `8002EEA8` and
    `ReleaseHeldItem` `8002E2DC` have none.
  So a new type that copies a vanilla record and callbacks misses its base's case in each of these (inferred).
- **RQ5. The AI kind comes from the category first (code).** `AiItem::Register` switches on the category (info +0xC,
  table at `8001A3F0`): category 5 gives kind 2 (flags |= 4 | 0x800100; +0x20000000 for 0x100F) unless the type is
  0x1201-0x120E, so a new carried type gets kind 2 unchanged; category 3 then tests the type (0x1016-0x1018 kind 1 flag
  0x40, 0x1013 kind 4 flag 0x88, else kind 3); 4 -> kind 4, 6 / 7 -> 7 / 6, 9 -> 8.
- **RQ6. Appear lists (code).** Stage data r13-0x7660 (current entry index r13-0x7664); `GetAppearEntry(n)` = data
  +0x40 + 0x100 n, entry count u16 at data +0x22 (checked by `SetAppearIndex` `80129A44`). List A: count +2, pairs
  +0x60; B: +4, +0x80; C: +6, +0xC0; a pair is 8 bytes {s32 type, f32 weight}; +8 / +9 the coin bytes. `SpawnItem`
  walks list A by the count alone (cumulative weight against a random number; type 0 or 0xFFFF = no spawn);
  `PickWeightedDrop` walks by its count argument (+4 for 0x1000 / 0x1007, +6 for 0x101A, flag 0x20), with a local
  enable array of `int[10]` (`MemClear 0x28`), so more than 10 pairs would overrun the stack (inferred). The working
  entry 3 is written by `UpdateItemOdds` `800BC150` through `GetBlock340` (data +0x340) with the constant capacities
  A 4, B 8, C 8; for each i it keeps entry 1's pair only when entry 0 has the same type (lerped weight) and counts the
  matches, so an item must be in entries 0 **and** 1 to reach the blended list (a non-match leaves a gap, inferred).
- **RQ7. Spawning an object (code).** `SpawnItem` `800BCD80`: `StageObjDesc::Clear` `8010F318` (0x588-byte desc on the
  stack, type 0xFFFF, -1 defaults), `StageObjDesc::SetType` `8010F148(desc, type, -1, -1, -1)` (desc +0; a negative
  type becomes 0x1200), `StageObjDesc::SetPosition` `8010EE34(desc, &vec3)` (desc +0xA0-+0xA8, desc +4 |= 2, +0xC |=
  0x40), `GetRotationForWrite` `8010ED34` (returns desc +0xAC; the yaw goes to +0xB0), `StageObj::Create`
  `800D1F70(desc)` (returns `*(task+0x14)` = the object, or 0). `PickSpawnPoint` gives table + 0x10 i + 0x10 with the
  yaw at +0x1C. A touch item (contact class 5 / 9) applies from either path: its hit touching the fighter
  (`OnHitReceived` -> `ApplyItemEffect(f, owner, GetType(owner))`, then `Destroy`) or the fighter's own contact
  (`OnAttackContact` case 5 / 9, `8003E124`-`8003E150`); which fires first when a fighter walks over it is not known
  (inferred; step 1 logs the caller).
- **RQ8. Hit types above 0x12 already mean "no status" (code).** `ApplyStatusEffect` `8003B178` switches with `cmplwi
  r28,0x12` / `bgt 8003B34C` at `8003B240` (table `0x80327058`, 0x13 entries); out-of-range values and the cases 0, 4,
  5, 0xB join at `8003B34C` with r31 = -1, and `CharaStatus::Set` returns at `800921F8` (`cmpwi r4,0` / `bltlr`).
  Caveat: with fighter +0x234 & 0x20000000 set, r31 is already 0 (burning, 300 frames) before the switch. `Set`
  accepts 0-0x13; `GetActive` `8009215C` has **no bound**; the only non-constant caller is `CmdBranch` condition 0x1A
  (`80024324` / `80024328`: `GetActive(cp of self or opponent by cmd +0x10, *(cmd+0xC))`, the status number of a move
  script).
- **RQ9. CHARAPARAM lifetime (code).** `CharaParam::Create` `800936B4` is called only from `UpdateLoad` `80022EE8`
  (`80023348`); `CharaParam::Reset` `8009333C` from `ResetForRound` `800221FC` (`800222D4`, each round) and
  `SetupFighter` `80035F48` (`80036018`). Both clear 0x138 bytes (the order bytes too) and then the 10 item slots and
  the 0x13 status slots (the `cmpwi 0x13` loops `80093438`, `800937C4`). `UpdateTimedEffects` `800922DC` is called only
  at the tail of `CharaParam::Update` `80093460` (`80093674`, no early exit), which `UpdatePreAction` `80034E4C` calls
  at `80035740`, once per fighter per frame (inferred).
- **RQ10. No free particle bank (code).** `BattleEffect::Init` `800A0D5C` allocates a 0x140-byte header and n x 0xE0
  of pool from +0x140; bank i = number - 100 at +0x1C + 0x14 i (+0x1C flags, +0x20 ptc, +0x24 data, +0x28 timer,
  +0x2C camera). The work holds **14 banks** (`DrawParticleGroupsLate` `8009F090` loops `< 0xE`, `UpdateGroupTimers`
  `8009FD18` 7 x 2; bank 13 ends at +0x134). `CreateParticle`, `SetGroup` `800A0F84` and `SetGroupDrawMode` test only
  number >= 100 (a null data word +0x24 makes `CreateParticle` return 0). All 14 are bound: 0x64, 0x65, 0x6E, 0x6F
  (`Battle::Setup` `80051934`...), the fighter banks (`UpdateLoad` `8002328C`), 0x6A-0x6D (`80062E44`...), **0x70**
  (`800B0C10`) and **0x71** (`8009AEC0`). So the design's "free bank numbers above 0x6F" (12.8 item 3) does not hold: a
  bank 14 would overlap the pool and be neither drawn nor timed.
- **RQ11. HUD icons (code, one point to confirm).** `SetItemEffectIcon` `800B0520` writes a u16 at BtlWndMan + 0x90 p
  + 8 + 0x34 + 2 slot (pictures 0x27-0x2A); callers `ApplyItemEffect`, `ResetForRound` `80022604`, `CharaStateFx::
  Update` (`800852D0`), `ReleaseAll` (`80082988`). `SetPlayerIconActive` `800B0648(p, icon, on)`: `ReactionDizzy`
  (`8003A200`, `8003A4C0`), `DamageExit` (`8003E8D8`) and 13 sites in `CharaStateFx::Update` (icon 1 `800830EC` /
  `800832AC`; 2 `80083578`, `80083614`, `800836F4`; 5 `800837E4` / `800838B0`; 3 `80083944`, `800839F8`, `80084048`,
  `80084110`; 4 `80084328`, `80084484`). `BtlWndChrMan::Draw` `800AF9C4` loops over a u16 list at the player entry
  +0x3C (while > 0, skipping 0x1F) at X = 0.4 + 0.03 i (P1) or 0.6 - 0.03 i (P2), Y = 0.15 (`0x803FA2C4`-`0x803FA2D4`).
  If that entry is the HUD block without its +8, the list is the item-effect icons `SetItemEffectIcon` writes, and the
  game **does** draw item-effect icons, against the vault (entities/status-effects: "nothing draws them") (inferred; a
  cleared slot 0xFFFF would end the loop, so icons after a gap are not drawn). Step 14 settles it in a run.

## Decisions (where this plan narrows or fixes the design)

- **L1. Ids.** `status`: vanilla ids 0-0x12 (the 16 used slots; 8, 0xA, 0xB are no entries), read-only entries
  `vanilla:dizzy` and `vanilla:invincible` without a slot, extended ids **0x20-0xFF** (runtime only: the game sees
  them only through the wrapped entries of L2). `hit_type` is a field of a status: vanilla values 0-0x12 as the game
  maps them (RQ8), an extended status gets an extended hit type from **0x20-0xFF** unless its content names a vanilla
  one; 0x13-0x1F stay unassigned. `item_effect`: vanilla slots 0-9, extended **0x10-0x3F**. `item` and `hazard` share
  **0x1300-0x1FFF** (R11). All four are assigned in load order and recorded by string id in `USA/ModSaves/ids.toml`
  like the other kinds. Why: RQ8 makes every hit type above 0x12 "no status" in the vanilla code, so an extended hit
  type on a move, item or support is harmless when its mod is off; a gap below the extended ids keeps a vanilla
  value from ever meaning a mod status.
- **L2. The status side block.** Per CHARAPARAM (any number of fighters), created on `CharaParam::Create` and cleared
  on `CharaParam::Reset` (RQ9), in mod RAM: for each extended status active / duration / elapsed / order, plus the
  per-frame data the ticks need. Wraps (internal `status.route`): `CharaStatus::Set` `800921F0` (ids 0-0x12 the base
  body, others the side block; a hidden vanilla id or a `blocks` hit refuses), `Clear` `800921D4`, `GetActive`
  `8009215C` (ids above 0x12: the side block, so `CmdBranch` 0x1A of a mod move reads it; RQ8: no bound), `GetOrder`
  `80092048`, `UpdateTimedEffects` `800922DC` (after the base body: elapsed, end and the data tick of each extended
  slot; the tick's damage through `CharaParam::ChangeHp` `80092F88` with flag 2 unless `can_ko`, so `battle.damage`
  sees it), `ApplyStatusEffect` `8003B178` (an extended hit type gives its status and frames, scaled by
  `GetDamageStatFactor(defender, 6)` `80094750` when `scaled_by_stat`; vanilla hit types run the base body).
  **One order across both arrays:** after any set the wrap gives the newest slot (vanilla byte or side slot) the
  highest order + 1, so the tint and `status.get` see which status came last whichever array holds it. Why: the
  vanilla slots are fixed fields of a 0x138-byte object and a jump table (8.3 "Status and item-effect slots stay
  fixed").
- **L3. The item-effect side block and `acts_as`.** The same pattern for slots 0x10-0x3F on `SetStatusForDuration`
  `8009276C`, `SetStatusDefaultDuration` `80092824`, `ClearStatus` `80092748`, `GetStatusValue` `80092728`,
  `GetStatusTimer` `80092708`, with the countdown after `CharaParam::Update` `80093460`. An extended slot may **act as**
  vanilla slots: `GetStatusValue(cp, n)` answers 1 for a vanilla slot n while an active extended slot lists it, and its
  `mirror` bits are ORed into fighter +0x230 after `CharaStateFx::Update` `80082BE4`. Its exclusive group (`group =
  "item"`, the 0-3 / 9 group) clears and is cleared with the vanilla group. Why: what a vanilla item effect does sits
  in readers of fixed slot numbers (speed, guard refusal, jewel) and of the mirror word (the hit code and the CPU,
  R10); an effect that reuses them is data. What no vanilla reader does is a filter (step 11).
- **L4. A vanilla status's tick can be replaced.** `status.tick` for a vanilla id (and the data tick of an `edit` of a
  vanilla status): the wrap hides that slot's active word across the base body of `UpdateTimedEffects` (its case and
  elapsed do not run), counts elapsed itself and calls the provider; `vanilla()` runs the base body with only that slot
  active (the other 18 active words and CHARAPARAM +0x118 saved, hidden and restored). No vanilla status is touched
  while no mod names it. Why: the cases are labels inside one function (jump table `0x8033C2B8`), not callable.
- **L5. Looks use vanilla particle banks in phase 9.** A status or item effect names particles as vanilla bank /
  index pairs (100, 0x65, 0x6E, 0x6F, the fighter's own bank 0x66, the stage and item banks 0x6A-0x6D), attached
  models as common model numbers, mod models bound to the unused common model numbers 4, 8, 9, 0x2D, 0x2E (type
  0x21 / 0x22 entries composed into `battle/battle.pac`, key 2 = the number), tints with colour / flicker / fade /
  priority, and start / end sounds as sound-service cues. **Mod particle files are not built:** RQ10 shows the
  BattleEffect work holds 14 banks, all bound; a larger work (header size, pool offset +0x140, the two bank loops) and a
  `.ptc` writer are a later piece. Why: the design's binding of mod files above 0x6F would land on 0x70 / 0x71 or past
  the work.
- **L6. The runtime HUD layer.** Status and item-effect icons are drawn by the runtime in an ImGui foreground layer
  (the pattern of `stage_pages_overlay.cpp`) beside each fighter window, from the content's `look.icon` PNG, through
  the providers `status.icon` / `item_effect.icon`; vanilla statuses have no icon until a mod gives one. If step 14's
  run shows that the game draws the item-effect pictures 0x27-0x2A (RQ11), vanilla slots 0-3 keep the game's icons and
  the layer draws only statuses and extended slots.
- **L7. Appended types go into the relocated copies; no `LoadStageTable` hook.** RQ2 shows the built-in copy, the
  type-table readers and the hit-row setup are bounded by `80126040`, their count and the end word `801260A0`. So the
  runtime writes appended type records behind the 117 rows of the `item.type_records` copy (the record of the base with
  +8 the new id, +0xC category, +0x1C model key, +0x3C motion key, callbacks per L9) and appended rows behind the 225 of
  the `item.hit_types` copy (the base's rows with word 0 the new id and their attack sets copied to mod RAM with the
  content's damage, attack type and hit type), before the first guest instruction; `PlanWords` widens the two counts
  through count spaces for the keys `item` (117 + appended records, items and hazards) and `hit_type` (225 + appended
  rows) (TQ1); `item.find_hit_type` on `FindInfo` `801248EC` answers an id 0x1300-0x1FFF from the appended rows
  (RQ1), `vanilla()` the base body. This replaces the design's `item.types` action on `LoadStageTable` (A.11): the
  records are data, not a hook. The `searched` fill of `item.type_records` (word 0 = id) does not fit a type record
  (id at +8), so the item step fills that copy itself.
- **L8. An item has a base; type-keyed code runs as the base through a translator remap.** Every added item or hazard
  names a `base` (a vanilla item or hazard; the default is the template of its category: container `vanilla:box`,
  carried `vanilla:bat`, touch `vanilla:meat`, coin `vanilla:coin_00`, hazard `vanilla:fire_patch`). RQ4 found about a
  hundred single-type tests and seven jump tables keyed by the type. A new `[[quirk]]` test **`remap`** (key
  `object_type`): the compare or the `subi` before a jump table at `at` reads `base_of(reg)` instead of the register
  (a 0x10000-halfword table in mod RAM, identity for every id without a base), so a based item takes its base's case
  in every switch and its base's side of every "what touched me" test. Why: phase 5's `as:<id>` flags need one flag
  per vanilla type and cannot serve a jump table; a per-site wrap would be a hundred wraps. The census (step 8) lists
  every row or a `kept` line with its reason (for example `TryAbsorbObject`'s constant 0x101A).
- **L9. Item behaviour is data first, providers second.** Category, model, attack sets, contents, use modes, life,
  touch effect (heal, gauge, item effect, status, support call, coins), AI kind and appear weights are content fields;
  the A.11 points serve what data cannot say. An appended record's callbacks are the base's words; a type with an
  `item.callback.<init|exit|update|draw>` provider gets a thunk in that record field instead (the H7 / I12 pattern:
  RQ3 copies the record into each object, so no wrap is needed), `vanilla()` calls the base's word.
- **L10. Appear lists are edited in the loaded stage data.** After the stage's `obj_reg` is relocated
  (`Stage::RelocateObjectRecords` `8005FC14` -> `StageTable::SetData`) and before the first blend, the runtime applies
  the content's `appear` rows to entries 0-2 of the data at r13-0x7660 (not entry 3, which `UpdateItemOdds` rebuilds):
  an add goes into entries 0 **and** 1 (RQ6: the blend keeps matches only), within the capacities A 4, B 8, C 8; a full
  list refuses the add with a report line naming the stage and list, a remove frees its pair. The point `item.appear`
  (a list) sees the result. Why: the game reads the lists from the loaded file; a composed `obj_reg` per stage pack
  would repeat every item's weights in 64 packs and lose the "all stages" form.
- **L11. Extended supports.** The `support` registry takes adds (ids 0x40-0x7F, phase 4) with an object `type` from
  0x203F (R10e; 0x203C-0x203E, 0x2025 and the holes 0x2002, 0x2022, 0x2023, 0x2029 are never handed out); the
  `object_type` flag table gets `support_actor` for every registry type and the eight R10e trees are rewritten to read
  it (TQ2: 17.8 item 24 kept them as code); `support.object_type` gets the `{id, type}` rows. The support's files are
  under its canonical code `s<id>` (`support/s40.pac`; vanilla codes are three letters, so no collision; the I2
  pattern): a whole pack or a derived pack of its base with the `.spd` the mod built with `tools/spd.mjs` (no runtime
  compile, as I15). Attack records may carry extended hit types (L1). Pages: runtime pages of the character select's
  support list and the All Support list (`select.supports`), the chart icon (`support.icon`). A support with two bodies
  like `kjg` is not offered (R10e).
- **L12. Test switches and probes first** (docs/test-entry.md "Adding an entry"): `OPGA_TEST_FORCE` gains `status:`,
  `hit:`, `item_effect:`, `item:`, `pickup:`, `release:` (step 1) and `support:` (step 9), each taking numbers or
  string ids of its registry; `OPGA_TEST_STATUS_PROBE` and `OPGA_TEST_ITEM_PROBE` log every change the checks assert.
  Each force entry acts once per round (the `ko` rule "first entry whose condition holds" stays for `ko`).
- **L13. Scope.** Only Grand Battle play: the battle code is shared, so a mod status or item works in Versus,
  Training, Tournament and Arena alike, but the checks enter through `versus` and `training` (the entries that exist).
  What only Grand Adventure or a special game reaches is listed below and not built.

## Deferred with phase 7 (Grand Adventure)

- The adventure battle record's item rules: Item Drop +0x12C, conditions 31-34 (item damage) and 44-58 (item effects)
  of entities/adventure-battles-and-rewards, and a mod condition that names a mod status or item.
- Belongings and the ITM stat (kind 5, stat-effect rows 7-10 that scale item damage and status durations) for
  extended belongings; vanilla ITM scaling applies to mod statuses through L2 unchanged.
- `adventure.party_supports` (`KSAdvPartySel::SetupSupportList` `8017D754`) for extended supports, and extended
  supports as adventure rewards or joins.
- Adventure-only status sources, if any (none found: every status source of RQ8 is battle code).

## Deferred with phase 8 (modes and extras)

- `item.box_rain` (Box Crusher: `DropLayoutBox` `800BCBE8`, `DropBoxes` `800BC590`, the layout `0x8033D6E0`, the
  refill types `0x80302FB8`).
- The special-game drop entry 2 (Snake Battle bombs on `sky_a`, Snow Shovel on `drm_b`), the Battle Bowl ball and
  capsule 0x102A, `special_game.*` item rules; Training's entry 2 is in scope (step 15).
- The Treasure viewer's support models (`TreasureCharDataSupport::LoadModelCallback` `801EDFB8`) and support pictures
  in Treasure / Card screens for extended supports.
- Direct entries for the Tournament and the Arena (docs/test-entry.md candidates); their battles run the same item and
  status code, so nothing in them needs a phase 9 change.

## Not built in phase 9 (no phase yet)

- Mod particle files (L5, RQ10): a BattleEffect work with more banks and a `.ptc` / `.tpl` particle writer.
- More than 7 new item models per stage pack: the loader assigns model keys 0x29-0x2F and motion keys 9-0x1F (12.8
  item 4); an eighth item model is refused with a report line. A larger item model bank needs the DataBank config
  `0x8033BF78` and the release loop of `ReleaseStageData` `8012BA74` widened (open question 1).
- A runtime compiler of `support.toml` (L11: the mod ships the `.spd` built by `tools/spd.mjs`).
- Status sources in rule words and adventure conditions beyond what the `status` registry's `edit` reaches.

## Steps

Each step ends with the **fast tier** (as phase 6):

- the translate stage only when codegen changes (`tables.toml` rows, a new `sites.toml` wrap, a translator change);
  `dotnet test` only when the translator changed;
- `node tools/check-tables.mjs`, `node tools/check-sites.mjs`;
- `tools/build.ps1` build, `ctest -R '^opga_'` through `build/all.ps1`;
- `node tools/mods-check.mjs headless`;
- the m1 gate;
- only the game cases the step adds and those whose route it touches (named in the step, `OPGA_MODS_CHECK_ONLY` per
  case);
- one commit; one ledger point, verified by opga-verifier.

No whole-suite run in this phase. Step 17 runs the **phase tier** once.

Game cases enter directly: `OPGA_TEST_ENTER=versus:...` (or `training`) with the forces of L12 and
`OPGA_TEST_FORCE=ko:p2@frames=N` to end the battle, `p1cpu` / `p2cpu` 0 when the check needs idle fighters; never a
menu replay. Headless cases (probe lines, report rows, unit tests) are preferred over screenshots; a screenshot case
runs 3 times and compares a region, never the whole frame. Roots are under `build/mods-check-tmp/` with fresh test
cards; nothing reads or writes `build/native/UserData` or the user's card. Ghidra is read-only in project `opga`
(through the ghidra-mcp agent). RQ = Ghidra question, TQ = runtime or translator question; each is small and filed in
the vault by its step. An **identity case** runs the same forced entry with the step's fixture loaded (and nothing of
it used) and with no mod, and asserts equal probe lines: the step changed nothing vanilla.

Steps are sized for one worker of about 30-60 minutes. **Parallel groups**: the steps of one wave touch disjoint
files except additive hunks in `mods/boot.cpp`, `projects/opga/sites.toml`, `projects/opga/tables.toml` (own
sections), `tools/mods-check.mjs`, `docs/test-entry.md` and `runtime/tests/mods/README.md`, which the orchestrator
merges by hand; each runs in its own worktree. A wave starts when the waves it depends on are merged.

| Wave | Steps (parallel) | Depends on |
|---|---|---|
| W1 | 1, 2, 3 | phase 6 |
| W2 | 4, 5, 6 | W1 (4, 5, 6: steps 1 + 2) |
| W3 | 7, 8, 9 | W2 (7: 4; 8: 6; 9: 1 + 2 + 3, scheduled here for review load) |
| W4 | 10, 11, 12 | W3 (10: 7 + 5; 11: 5 + 7; 12: 8) |
| W5 | 13, 14, 15, 16 | W4 (13: 10; 14: 4 + 5; 15: 12; 16: 9) |
| W6 | 17 | all |

Files per step (what makes a wave parallel): 1 `mods/test_entry.cpp`, `mods/status_probe.*`, `mods/item_probe.*`,
`mods/points/fighter_param.*`; 2 `registries/{status,item_effect,item,hazard}.toml`, `registry.{h,cpp}` (kinds),
`mods/status_content.*`, `mods/item_content.*`; 3 `tools/spd.mjs`; 4 `mods/status_side.*`; 5 `mods/item_effects.*`;
6 `mods/item_types.*`, `registry.cpp` (`PlanWords` count spaces), `mods/archive_compose.cpp`; 7 `mods/points/status.*`,
`mods/script_status.cpp`; 8 the translator (`Tables*`), `mods/object_remap.*`; 9 `mods/support_content.*`,
`mods/test_entry.cpp` (the `support:` force, `p1support=` string ids); 10 `mods/status_behaviour.*`,
`mods/points/status.*`; 11 `mods/points/item_effect.*`; 12 `mods/points/item.*`, `mods/item_behaviour.*`; 13
`mods/status_look.*`; 14 `mods/status_hud_overlay.cpp`, `mods/points/hud.*`; 15 `mods/item_appear.*` (its points in
their own `mods/points/item_spawn.*`); 16 `mods/support_pages.*`, `mods/support_pages_overlay.cpp`.

### Step 1: test switches and probes

Goal: every later check can force a status, a hit type, an item effect, an item spawn, a pick-up and a release in a
running Versus or Training round, and read what happened from probe lines.

- `OPGA_TEST_FORCE` actions (`mods/test_entry.cpp`), conditions as today (`frames=N`, `p1hits=N`, `p2hits=N`), each
  entry once per round:
  - `status:<id>:p<n>[:<frames>]`: `CharaStatus::Set` `800921F0(cp, id, frames)` (frames default 300);
  - `hit:<hit type>:p<n>`: `CharaDamage::ApplyStatusEffect` `8003B178(fighter, type)`, the path of an attack's word
    2 with its stat scaling (RQ8);
  - `item_effect:<slot>:p<n>[:<frames>]`: `SetStatusForDuration` `8009276C(cp, slot, frames)`, without frames
    `SetStatusDefaultDuration` `80092824` (900 frames);
  - `item:<type>[:p<n>[:<dx>]]`: the `SpawnItem` sequence of RQ7 (`StageObjDesc::Clear` `8010F318`, `SetType`
    `8010F148`, `SetPosition` `8010EE34`, `GetRotationForWrite` `8010ED34`, `StageObj::Create` `800D1F70`) at the
    fighter's body position (Chara +0x1F0 -> +0x10, +0x178 / +0x17C / +0x180) plus `dx` along x (default 0: on the
    fighter, so a touch item is touched); logs `force: item <type> at (x, y, z): object <addr> type <+0x18> category
    <+0x1C>` and keeps the object for the next two actions;
  - `pickup:p<n>`: `CharaAction::PickUpItem` `8002EEA8` with the last forced object (RQ1a: its arguments, from the
    call in `OnAttackContact` `8003DA7C`);
  - `release:p<n>:<mode>`: `CharaAction::ReleaseHeldItem` `8002E2DC(fighter, mode)`, modes 0-6 (P224: its switch, `cmplwi r29,6` at `8002E62C`; the table of
    entities/battle-items "Use").
  `<id>`, `<hit type>`, `<slot>` and `<type>` take a number, or a string id resolved through
  `registry::KindFromName("status" | "item_effect" | "item" | "hazard")` in the live registries (a hit type by its
  status's string id); until step 2 only numbers resolve, and a string logs a line and skips the entry.
- `OPGA_TEST_STATUS_PROBE=<frames>[,...]` (`mods/status_probe.{h,cpp}`, armed in `mods/boot.cpp` beside the chara
  probe): from the fight anchor each frame, per fighter, a line on every change of the 19 status slots (+0x6C, set /
  end with duration, elapsed and order), the order bytes +0x104, the 10 item-effect slots (+0x1C), the mirror words
  +0x228 / +0x22C / +0x230 and HP taken +0x122 (`status: P2 set 0 dur 300 order 1 at 61`, `hp: P2 taken 0 -> 13 at
  81`, `effect: P1 slot 2 on 900 at 61`, `mirror: P1 +0x230 0x0 -> 0x4 at 61`), and a snapshot of all of them at each
  listed frame. A `status_probe::Extra` callback lets steps 4 and 5 add their side slots to the same lines.
- `OPGA_TEST_ITEM_PROBE=<frames>[,...]` (`mods/item_probe.{h,cpp}`): at the anchor the type table (r13-0x7678,
  count r13-0x7674), the words of the bounds `80126040` / `80124800` and of the end `801260A0`; each frame the held
  object of each fighter (+0x10D4, its type) and the coins (+0x64B8); events from runtime-tier observers on two new
  wraps: `StageObj::Create` `800D1F70` (`create: type <t> category <c> at (x, y, z) object <addr> hit row <+0x198>`,
  desc +0 / +0xA0) and `CharaDamage::ApplyItemEffect` `8003BD20` (`touch: P<n> type <t> via <caller>`, the caller
  answering RQ7's open point). Both wraps carry the hook points of steps 12 and 15 later.
- Internal event `fighter.param_reset` (`mods/points/fighter_param.{h,cpp}`) on `CharaParam::Create` `800936B4` and
  `CharaParam::Reset` `8009333C` (after the base body; context the CHARAPARAM and the fighter): the side blocks of
  steps 4 and 5 live by it (RQ9).
- `docs/test-entry.md`: the actions and the two probes; `runtime/tests/mods/README.md` unchanged (no fixture).
- Checks (no mod; `versus:p1=0,p2=0,p2cpu=0,stage=0xA` unless noted):
  - game `force-status`: `status:0:p2@frames=60;hit:2:p1@frames=60;ko:p2@frames=700`, status probe: P2 status 0 set
    at 61 with duration 300, 0.5 % of max HP every 20 frames (13 HP for Luffy's 2600), no tick takes the last HP, the
    slot ends at 361 and mirror +0x22C bit 0x2000000 follows it; P1 status 1 set with duration 600 (ITM 5 against 5:
    x 1.0); `battle.end`;
  - game `force-effect`: `item_effect:2:p1@frames=60;item_effect:0:p2@frames=60:120;ko:p2@frames=1100`: P1 slot 2 900
    frames, +0x230 bit 4 from the next frame, cleared at 961; P2 slot 0 for 120 frames, bit 1, then cleared;
  - game `force-item` (`items` at its default): `status:0:p1@frames=1;item:0x1013:p1@frames=300;item:0x1018:p1@frames
    =400;item:0x1000:p1:1.5@frames=500;pickup:p1@frames=520;release:p1:1@frames=560;ko:p2@frames=900`, both probes:
    the meat's `create` and `touch: P1 type 0x1013` lines and HP taken down by 5 % of max HP, the sword's touch and
    slot 0 900 frames, the barrel's `create` (category 2), P1's held object = the barrel from 521, 0 after the
    release, the barrel's hit row an address inside the `item.hit_types` copy;
  - `fresh-save`, `battle` (the route of every force).
- Fast tier with translate (two new wraps); game cases `force-status`, `force-effect`, `force-item`, `battle`,
  `fresh-save`.

As built (2027-01-01, branch `mod-p9-s1`):

- The six actions live in `mods/test_forces.{h,cpp}` (not in `test_entry.cpp`): `test_entry.cpp` hands each action it
  does not know to `test_forces::Parse` and runs `test_forces::Tick` from its `battle.tick` handler before the knock-outs
  (three small hunks), so step 9's `support:` and the phase 6 work in `test_entry.cpp` stay apart. The frames, dx and
  mode go before the `@` (`item_effect:0:p2:120@frames=60`); the plan's `item_effect:0:p2@frames=60:120` was a typo (the
  condition's number is read with `strtoll`, so `:120` there is dropped). The player token `p1` / `p2` splits a string id
  with colons from the rest. Without the step 2 kinds a string id logs `... is a string id and the registries have no
  status kind yet (phase 9 step 2); skipped` and never acts; a hit type by string id reads the status entry's
  `hit_type` field (step 2 names it so or changes `Resolve`).
- RQ1a: `PickUpItem` 8002EEA8 is `(fighter, entry, hit)`. `OnAttackContact` passes the contact's target hit-container
  entry (+0x14) and its Hit (+0x18) at 8003E17C; `OnEffectCommand` (80029148) passes `StageObj::GetStatusArea2E8` 800CD014
  (obj +0x194 -> +0x2E8) and `GetHitObject` 800CD030 (obj +0x194 -> +0x10); the force uses the latter form. Fighter
  +0x10D4 is that **entry**, not the object (the object is entry +0x60); obj +0x194 is the hit block, +0x198 the
  `FindInfo` row. `ReleaseHeldItem` returns 0 without a grab link of kind 3 and does not clear +0x10D4 (seen: `held
  <entry> -> <entry>`, the item probe shows `none` one frame later).
- RQ7 (seen in a run): a touch item spawned on an idle fighter applies through `OnHitReceived` (`touch: P1 type 0x1013 ...
  via OnHitReceived at 301`, the same for the sword): the item's hit touching the fighter; `OnAttackContact` needs the
  fighter's own attack.
- The probes are armed in `mods::Boot` before the test entry, so their `battle.tick` reads come before the forces of the
  same tick: a force at fight frame N shows `at N + 1`, after one game frame of it (`set ... elapsed 1`, an item effect's
  900 frames read as 899, its end at 60 + 900 = 960). `fighter.param_reset` (`mods/points/fighter_param.{h,cpp}`, in
  `points::BindAll`, test sites 80 / 81 of `mod_points_harness.h`, unit check `FighterParam` in `opga_mod_points_tests`)
  has the status probe as its only subscriber in this step (`reset: P1 create|reset cp ...`). The item probe's two wraps
  are runtime-tier handlers (`HookHub::AttachRuntime`, `runtime:item-probe`) attached only with the switch.
- Seen in the runs (no mod, `versus:p1=0,p2=0,p2cpu=0,stage=0xA`): `status:0:p2@frames=60` burns P2 from 61 to 361 (end
  elapsed 300), 15 ticks of 13 HP (max 2600) at 80, 100, ..., 360, mirror +0x22C 0x2000000 on at 61 and off at 361;
  `hit:2:p1` gives status 1 for 600 frames (61-661); the first status set on a fresh CHARAPARAM gets order byte 2, not 1;
  `item_effect:2:p1` 900 frames (61-960, +0x230 bit 4 with it), `item_effect:0:p2:120` 61-180 (bit 1); the meat 0x1013 heals
  195 -> 65 (5 % of 2600), the sword sets slot 0 for 900 frames, the barrel 0x1000 (category 2) has hit row 0 of the
  relocated `item.hit_types` copy, is held from 521 and dropped at 561. Both fighters' +0x22C carry 0x20000000 from fight
  frame 1.
- Checks: translate (four new wraps), check-tables (0 bad), check-sites (381 ok), build, `ctest -R '^opga_'` (51 passed),
  headless mods-check (47/47), the m1 gate; game cases `force-status` (39 s), `force-effect` (45 s), `force-item` (41
  s), `battle` (70 s), `fresh-save` (11 s). `force-status` also forces `status:nomod:none:p2` and asserts the skip line.
- P224 (the step's verifier's follow-ups, after the step 2 merge): a hit type by string id reads the status's planned
  hit type (`statuses::Live().HitTypeOf`: an added status's own id or free vanilla value), else the vanilla entry's
  `Entry::values` `hit_type`, no longer `Entry::flags` (seen: `hit:vanilla:poison:p2` -> hit type 0x2, P2 status 1 for
  600 frames; `hit:status-add:soaked:p2` -> 0x20, `statuses none -> none`, since `ApplyStatusEffect`'s `cmplwi
  r28,0x12` 8003B240 / `bgt` sends it to the "no status" exit until step 4). `status:<id>` refuses ids above 0x12, a
  number when parsed, a string id when resolved (`status:status-add:soaked` 0x20: skipped). `release:` takes modes 0-6
  (`cmplwi r29,6` 8002E62C, 7 words at 0x80326AF0). A condition value must be one whole number (`ko:p2@frames=60:120`
  and `frames=60x` are refused with a line; every OPGA_TEST_FORCE string of the checks is a plain number). `item:`
  refuses a type any of whose type records (the three `StageObjType::CloneToList` tables, r13-0x7678 / -0x7680 /
  -0x7688) has flags +0x14 bit 0x200000, and a desc +0xC with that bit: `StageObj::Create` would keep the stack desc at
  obj +0x4D4 (800D29CC) and read it later (Respawn 800CEC74, Exit 800D0F20); none of the 117 built-in records has the
  bit, a stage file's own record (first in the lookup) can. Refusing was chosen over a desc in mod RAM (no built-in
  needs it); should the pointer still be the stack desc after Create, the force clears it and says so. The item line
  ends with `flags +0x24 <obj> (record <record +0x14>)` (seen: meat 0x1013 0xE8008048 / record 0xA8008048, sword 0x1018
  0xE800804A / 0xA800804A, barrel 0x1000 0xC0008049 / 0x80008049: Create adds 0x40000000). `force-status` gains these
  refusals, the string-id hit and a second run with `status-add`; `force-item` checks the flags.

### Step 2: the four registries and their content files

Goal: mods can add, edit and hide statuses, item effects, items and hazards; the registries exist with checked
vanilla entries and extended ids, before anything runs them.

- `runtime/src/mods/registries/status.toml` (ids 0-7, 9, 0xC-0x12 named `burning`, `poison`, `spin`, `frozen`, `oil`,
  `bind`, `strong_poison`, `spin_model`, `frozen_hold`, `script_timer`, `shock_mark`, `confusion`, `forced_combo`,
  `status_10`, `overlay`, `carried`; read-only `dizzy`, `invincible`; each with its `hit_type` from the table of
  entities/status-effects "Hit types"), `item_effect.toml` (`sword`, `shield`, `shoes`, `jewel`, `stance`, `level_1` -
  `level_3`, `speed`, `free_support`), `item.toml` (the item types of categories 2-5 by their model names: `barrel`,
  `box`, `treasure`, `bomb`, `beehive`, `toadstool`, `kagari`, `oil`, `gaimon`, `bat`, `bblade`, `goldi_env`, `mdial`,
  `meat`, `sword`, `shield`, `shoes`, `denden`, `jewel`, `etp`, `coin_00`, `coin_01`, `capsule`), `hazard.toml`
  (0x1100-0x1109: `blast`, `blast_2`, `oil_puddle`, `bomb_blast`, `bomb_blast_2`, `bee_swarm`, `spore_cloud`,
  `fire_patch`, `hazard_1108`, `hazard_1109`); names are settled in this step from the records and the vault.
- `registry::Kind` gains `Status`, `ItemEffect`, `Item`, `Hazard` (`kKindCount` 10), `EmbeddedRegistries.cmake` the
  files; `opga_registry_tests` checks the item and hazard ids and categories against the 117 records at `0x80307DE8`
  (+8, +0xC), the status ids against the 0x13 slots and the jump table of `ApplyStatusEffect` (`0x80327058`, the hit
  types that give each status), the slots against `SetStatusForDuration`'s tree.
- Content: `content/statuses/*.toml` and `content/item_effects/*.toml` (`mods/status_content.{h,cpp}`),
  `content/items/*.toml` and `content/hazards/*.toml` (`mods/item_content.{h,cpp}`): `[status]` / `[item_effect]` /
  `[item]` / `[hazard]` with `id`, `edit = "vanilla:<name>"` or `hidden = true`, and the keys of 12.8 items 3-4 and
  L3 / L8 (`acts_as`, `mirror`, `group`, `base`). Each plan keeps what later steps read; a key no step reads yet is
  kept and reported "read in step N". Ids by L1; an extended status gets its hit type at the same time.
- Report: a "Statuses and items" section (string id, id, hit type, base, fields given, refusals).
- Fixtures: `status-add` (statuses `status-add:soaked` duration 300, `tick = { percent = 1.0, interval = 30 }`,
  `blocks = ["vanilla:burning"]`; `status-add:venom` duration 240, `scaled_by_stat = true`, `tick = { percent = 2.0,
  interval = 20, can_ko = true }`; `status-add:slow` duration 600, `speed = 0.5`), `effect-add` (`effect-add:haste`
  600 frames, `acts_as = ["vanilla:shoes"]`, `mirror = 4`; `effect-add:edge` 600 frames, `acts_as = ["vanilla:sword"]`,
  `mirror = 1`, `group = "item"`; `effect-add:wall`, `acts_as = ["vanilla:shield"]`, `mirror = 2`), `item-add`
  (`item-add:crate` container, base `vanilla:box`, `model = "vanilla:box"`; `item-add:tonic` touch, base
  `vanilla:meat`, `touch = { heal = 0.2, status = "status-add:soaked" }`; `item-add:firepot` carried, base
  `vanilla:kagari`, `model = "models/firepot.gmf"` (the brazier's bytes), `attacks = [{ set = 0, damage = 120, status = "status-add:venom" }]`), `status-bad` (a status
  without duration, a hit type that is a vanilla one of another status, an `acts_as` that is no slot, an item whose
  base is a support type).
- Checks: `opga_registry_tests` (vanilla entries against `main.dol`, id ranges, hit-type assignment); headless
  `registries-status` (`--mods-check` with the fixtures: report ids `status-add:soaked` 0x20 with hit type 0x20,
  `effect-add:haste` 0x10, `item-add:crate` 0x1300 ...; `status-bad` refused with one line each); `registry-probe`,
  `fresh-save` (`ids.toml` gains the four kinds), `table-registry`.
- Fast tier, no translate; game cases `registry-probe`, `fresh-save`.

As built (`runtime/src/mods/registries/{status,item_effect,item,hazard}.toml`; `registry::Kind` `Status`, `ItemEffect`,
`Item`, `Hazard` (`kKindCount` 10), `KindInfo::ownContent`, `SharesIds`, `Entry::values` / `Value` and the sparse
loader in `runtime/{include,src}/mods/registry.*`; `kRegistryNamespaces` in `mods/tables.h`;
`runtime/{include,src}/mods/status_content.*` and `item_content.*` (new); `PlanRegistries` in `mods/boot.cpp`; the
report's "Statuses and items" section (`StatusItemRow`); `opga_registry_tests`; fixtures `runtime/tests/mods/status-add`,
`effect-add`, `item-add`, `status-bad`; the headless case `registries-status` and run 1 of the game case
`registry-probe` in `tools/mods-check.mjs`):

- **Registries as built.** `status` 18 entries: the slots 0-7, 9, 0xC-0x12 named as planned (`burning` ... `carried`),
  each with the values `hit_type`, `duration`, `scaled_by_stat` (and `exclusive` for 0xE-0x10) of
  `ApplyStatusEffect`'s cases; `frozen` (3) has no hit type (damage reaction 19); the read-only `vanilla:dizzy` and
  `vanilla:invincible` got the ids **0x1E / 0x1F** (below the extended ids, above every slot; `Set` refuses ids above
  0x13), `read_only = true`. `item_effect` 10: slots 0-9 with `mirror`, `exclusive` (0-3, 9) and `timed` (0-3, 9).
  `item` 23: every type below 0x1100 of categories 2-5 except 0x102B (the Maxim gondola container, no item source), by
  model name, with `category`; `hazard` 10: 0x1100-0x1109 with `category` (7, but 5 for the bee swarm 0x1105).
  Ranges: status 0x20-0xFF, item_effect 0x10-0x3F, item and hazard one block 0x1300-0x1FFF (`SharesIds`: a candidate id is
  free only when neither registry nor the map holds it; one id in both `[item]` and `[hazard]` of ids.toml refuses the
  map). The four files say `sparse = true` (ids need not be 0 .. n - 1) and hold inline tables `{ id = ..., <key> =
  <integer or boolean> }`; every base / fallback / flag lookup of the registry code is by id now (`FindId`), not by
  position.
- **Nothing runs them yet.** `RegistryOf` gives `PlanWords` / `WriteWords` no registry for the four kinds, so the `item`
  count `80126040` (`addi r29,r28,0x75`) stays 0x75 with added items (step 6 adds its count space), and
  `ExtendedEntries` gives `FillCopies` no rows for them (`item.type_records` keeps its id at +8, L7). The added entries
  are visible (`entry.visible`); `hidden = true` in an edit sets a vanilla or mod entry's `visible = false`
  (`[mods] registry status 0x01 = vanilla:poison hidden by <mod>`).
- **Content.** `content/statuses/*.toml`, `content/item_effects/*.toml`, `content/items/*.toml`,
  `content/hazards/*.toml`: flat files for adds and edits, `[status]` or an array `[[status]]` (file order: the
  fixtures use arrays so their ids follow the plan's order, soaked 0x20, venom 0x21, slow 0x22), `id` (default the
  stem; required in an array), `edit`, `hidden` (an edit's only). Keys and the step that reads them (kept now, listed
  in the report): status `duration`, `scaled_by_stat`, `tick`, `blocks`, `ends_on`, `group` (4), `hit_type` (now),
  `speed`, `input`, `contact`, `cleansed`, `ai` (10), `look`, `sound` (13); item effect `duration`, `acts_as`,
  `mirror`, `group` (5), `speed` (10), `look`, `sound` (13); item `category`, `base`, `model`, `attacks` (6),
  `touch`, `use`, `life`, `uses`, `contents`, `ai` (12), `look` (13), `appear` (15); hazard `category`, `base`,
  `model`, `attacks` (6), `life` (12), `look` (13). An item's `model` is a path relative to the mod folder (it must
  exist and stay inside) or `vanilla:<item>`. `mods::Boot` collects them after the registry's own content, screens
  them in load order against the vanilla registries (`Screen`: before any id is handed out, so a refused entry never
  takes an id), hands `registry::Build` plain declarations, then plans the fields over the live registries
  (`statuses::Live()`, `items::Live()`: an added status's hit type, `blocks` / `ends_on` / `acts_as` / `touch` /
  `attacks[].status` resolved to ids, an item's base by L8's defaults).
- **Hit types** (L1): an added status's hit type is its own id; `hit_type` may name only a free vanilla value 4, 5 or 0xB,
  once (the second claim is refused); 0, 0x13-0x1F, above 0xFF, a vanilla status's value and an explicit 0x20-0xFF are
  refused; an edit's `hit_type` is a warning.
- **Refusals** (one report error each, no id): an added status without `duration`; a hit type as above; an `acts_as`
  that is no vanilla slot; an edit of `vanilla:dizzy` / `vanilla:invincible`; an item base that is no vanilla item or
  hazard (the message names the registry it is in, "a support entry"); an unknown category; an item with neither
  category nor base (a hazard without either takes `vanilla:fire_patch`). A missing model file is an error that drops
  the key (the base's model stays); an unknown status or item effect in `blocks`, `ends_on`, `touch`, `attacks` a
  warning.
- **Report.** "## Statuses and items": entry, registry, id, hit type, base, the keys given with their values and steps
  ("duration 300 (step 4); tick 1% every 30 (step 4); blocks vanilla:burning (step 4)"), state ("added", "edited by
  `m`", "hidden by `m`"), mod; stderr `[mods] status 0x20 status-add:soaked: added, hit type 0x20`. The Registries
  section lists the four new rows (`status` 18 / size 0x20, `item_effect` 10, `item` 23 / 0x102B, `hazard` 10 /
  0x110A) and the Entries and Id map tables their mod entries.
- **Tests.** `opga_registry_tests`: the four registries against main.dol (the 117 type records' ids and categories; the
  15 status cases of the jump table 0x80327058 (tables: vanilla), each `li r31` / `li r30` / `li r29` equal to
  status.toml, the "no status" exit for 0, 4, 5, 0xB; `CharaStatus::Set`'s `cmpwi 0x13` and the group stores +0xDC /
  +0xE4 / +0xEC; the mirror masks at 0x80300B58 + 0x50 (tables: vanilla); both item-effect setters' `cmpwi 9 / 4 / 0` and
  the group clears of slots 0-3, 9), the content rules and refusals on a temp tree of the four fixtures, the shared
  block with a hazard id in the map, the refused map, the `item` word and FillCopies rows left vanilla.
- **Checks** (2027-01-01, in `programs/Recomp-p9b`; times of this worktree): translate 27 s (setup only, no codegen
  change); build 187 s (first, fresh tree) / 60 s (with this step); check-tables 482/482 (1 s); check-sites 377/377
  (1 s); m1 gate FINISHED (1 s); ctest `^opga_` 51/51 (5 s); `mods-check` headless 48/48 (7 s; `registries-status` new,
  0.1 s); game `fresh-save` (12 s: the golden `ed95981b...` both runs, no USA/ModSaves) and `registry-probe` (10 s: run 1
  now also with `status-add`, `effect-add`, `item-add`: their ids in ids.toml under `[status]`, `[item_effect]`,
  `[item]`, the golden fresh save, the copies that differ still only `character.own_supports` row 24).
- **Not run** (user's speed rule): `table-registry` and the other cases of the phase tier.

### Step 3: `tools/spd.mjs`

Goal: a modder writes a support's `.spd` as text (L11), as `tools/chara-status.mjs` does for `_status.bin`.

- `tools/spd.mjs` (`--check [--dir]`, `--to-toml <source> [<out>]`, `--from-toml <in> <out.spd>`, `--selftest`): a
  Node port of `programs/ModResearch/r10d/spd.py` (vault entities/support-data): the 0x40-byte header, the eight
  0x320-byte states (flags, four transitions with their conditions, eight steps, six effect and six cue commands), the
  speed floats +0x1940, node names, effect records, cues, attack records (the item layout; hit type by number, a
  status string id refused with a pointer to step 9, as chara-status refuses cue ids) and launch vectors. Sources: a
  `.spd`, a `support/<code>.pac` (type 0x28 entry) or `vanilla:<code>`, read from `oga2.apf` through `tools/fsm.mjs`.
  `support.toml` with `from = "<source>"` lists only what it changes; the layout limits (8 states, 4 transitions, 8
  steps, 6 + 6 commands, 8 effects, 8 cues) are refusals; fields with no reader are copied from `from`.
- Checks: headless `spd-tool` (no fixture): the 56 vanilla files identical through `--check` and through TOML; the
  selftest changes exactly the bytes of each field edit, an added attack record and an added state; spd.py's own census
  equal.
- Fast tier, no translate, no game case (an offline tool).

As built (2027-01-01, branch `mod-p9-s3`):

- `tools/spd.mjs` (`--check [--dir]`, `--to-toml <source> [<out>]`, `--from-toml <in> <out.spd>`, `--dump <source>`,
  `--selftest`; `--apf` as chara-status): spd.py's layout tables, parser and canonical writer (the +0x1958 offsets
  recomputed, one 0x20-byte name slot per effect node name, a longer name the next multiple of 0x20); the model is
  spd.py's, and `--dump` (added) prints spd.py `--dump`'s JSON with the same keys and values, so the two can be
  compared.
  Sources: a `.spd`, a `.pac` (its type 0x28 entry), `support/<code>.pac` or `vanilla:<code>` (the support registry's
  codes, which are the pack stems: `vanilla:xck` is `chk.spd`), `#<entry>` for a pack of two (`vanilla:kjg#kjg1`; plain
  `vanilla:kjg` is refused with the two names); read from `oga2.apf` through `tools/fsm.mjs`, TOML through
  `tools/objreg.mjs`'s `parseToml`.
- The TOML table is `[spd]`, not `[support]`: the file is the modder's source (the plan's "`support.toml`", any name),
  and `[support]` is already the registry content file `content/supports/<id>/support.toml` (`base = ...`) that the
  runtime reads; a `.spd` TOML can never be taken for one. Rows `[[state]]` (with the arrays `transitions`, `steps`,
  `reactions`, `effect_cmds`, `cue_cmds` of inline tables), `[[effect]]` (`node` = the name, `""` none), `[[cue]]`,
  `[[attack]]`, `[[launch]]`; names are spd.py's but for the attack records, which take design 12.2.3 hits.toml's
  (`class`, `reaction`, `hit_type`, `flags`, `power`, `hit_stun`, `guard_stun`, `knockback`, `contact_effect`,
  `attack_no`, `parts` (a short list is filled with -1), `ext_flags`, `unused_44`, `reaction_time`, `flags2`) instead of
  spd.py's `cls` / `w0c` / `damage` / 62-byte `rest`.
- The `from` form: a row is `row = <n>` (default the row before + 1) and may start `from = <n>` (a copy of row n); a
  state array element i is slot i and `{}` keeps a slot; with `from = "<source>"` in `[spd]` every field, row and slot
  not given is the base's, so the unread fields are copied (L11's rule holds for every field, read or not). Without
  `from` the visible `[spd]` fields are required and rows start from zeros; a new state row's `b0e` is its
  `step_count` (as in all 176 vanilla blocks). Counts not given are the base's raised to the rows and slots written
  (an added state raises `state_count`, a third step `step_count`); `attack_records` / `launch_entries` set the open
  lists' lengths, otherwise the base's raised by an added row at the end (a gap is refused); `launch_count` (+0x08) is
  the number of `[[launch]]` rows, so the key is refused. Refusals: the layout limits (8 states, 4 transitions, 8 steps
  and reactions, 6 + 6 commands, 8 effect records, 8 cues, node names of 0x20 bytes or more; also a count past them), a
  `node` on an effect whose anchor is not 2 / 4 / 5 or whose row is past `effect_count`, a string as `hit_type` (with
  the pointer to step 9) or as a sound id, unknown keys and tables, a row given twice, out-of-range values.
- The form writes `rt_*` (run time, 0 in every file) and the reserved bytes (the pads, `b0a`, `b0b`, `b11`,
  `pad18`, transition `b0`, effect `rt_links` / `f14` / `pad2e` / `pad54`, cue `rt_links` / `pad10` / `pad28` /
  `pad2e`) only when they are not zero (none in the 56 files; lossless instead of refusing), and rows and slots past a
  count only when not zero (none either). Field notes (offset, reader) are on the first row of each kind.
- Checks: headless `spd-tool` (new, no fixture): `--check` 56 entries identical, 56 through TOML, spd.py's line
  (`identical 56 different 0`) and the vault census (54 distinct files: 176 states, 69 effect records, 230 cues, 96
  attack records; 56 entries: 184 / 71 / 242 / 100); `--selftest` 1,819 field edits in the `from` form (every field,
  list element, slot field and name of the synthetic file, states 0 and 7 of it, and of `vanilla:prl` / `vanilla:abt`)
  each change exactly their bytes, 398 of them (the header, the nodes and row / slot 0 of each kind) also through the
  whole TOML form, an added attack record / state / launch entry equal to the expected insertion, an added node with
  a 37-character effect node name (spd.py's own test), `from` alone identical, 21 refusals; without the disc it runs
  on the synthetic file (961 edits). When `programs/ModResearch/r10d/spd.py` and `py` are there, the case runs spd.py
  once: its parse of the 56 entries and of the selftest's 6 written files equals the port's (the `--dump` model) and it
  writes those files back byte for byte. The cross-check that spd.py's output equals the port's on the game's files is
  this run (56 / 56 entries, 6 / 6 written files); no game bytes are committed.
- Times: `--check` 0.2 s, `--selftest` 1.7 s, the `spd-tool` case 2.7 s (with the spd.py run); translate 7.6 s
  (the worktree's build predated phase 6, so it was rebuilt: build 68.6 s; no runtime, table or site file changed),
  check-tables 1.1 s, check-sites 0.9 s (377 / 377), `ctest -R '^opga_'` 4.6 s (51 / 51), `mods-check` headless 9.0 s
  (48 / 48), m1 gate 0.9 s (FINISHED).

- Damaged files (P202 verifier): a `.spd` cut between 0x1974 bytes and its launch block is refused with "the file is N bytes ... the .spd is truncated", and an offset table at 0x1958 that does not match the layout with its own message; every cut inside the node-name block after the launch entries is refused as truncated too (the file must reach the end of its last name slot, and a name that starts or runs past the end says so); the selftest cuts vanilla:prl and vanilla:abt (which has names) at 33 lengths and breaks the offset table once, and a cut at every length of all 56 vanilla files (439,200 cuts) is refused, each with a message that says the .spd is truncated.

### Step 4: the status side block and extended hit types

Goal: an extended status is set, ticks, ends and blocks like a vanilla one, from a force and from an extended hit
type; vanilla statuses run unchanged.

- `mods/status_side.{h,cpp}` with the guest side in `mods/status_side_guest.cpp`: the side block of L2 on
  `fighter.param_reset`; eight wraps (internal `status.route`, `[[site]]` rows, `users = ["runtime:status"]`):
  `CharaStatus::Set` `800921F0`, `Clear` `800921D4`, `GetActive` `8009215C`, `GetOrder` `80092048`,
  `CharaParam::UpdateTimedEffects` `800922DC`, `CharaDamage::ApplyStatusEffect` `8003B178`; the data fields
  `duration`, `scaled_by_stat`, `tick` (percent, interval, `can_ko`), `blocks`, `ends_on` (another status being set),
  `group` (exclusive set, as 0xE-0x10), `hidden` of a vanilla entry (its `Set` refused, so hit type, rule word and
  contact all stop).
- One order (L2): after the base body of `Set` the newest slot gets max + 1 over both arrays; when the byte would pass
  0xF0 every order is renumbered in sequence.
- `tables.toml`: the `status.route` row's `no_mod` stays true (vanilla ids keep the base body); the `[[unmapped]]`
  rows of GetActive and GetOrder are added if check-tables asks for them (RQ4a: any inline reader of +0x6C + 8 x id
  with a non-constant id besides the five loops).
- Status probe `Extra`: side slots as `status: P2 set status-add:soaked (0x20) dur 300 order 2 at 61`.
- Unit `opga_status_tests` (side block, order renumbering, blocks, groups, ends_on, the tick arithmetic).
- Checks (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, status probe):
  - game `status-side` (fixture `status-add`): `status:status-add:soaked:p2@frames=60;hit:status-add:venom:p1@frames=
    60;status:0:p2@frames=120;ko:p2@frames=700`: P2 soaked 300 frames from 61, 26 HP every 30 frames, not below 1 HP,
    ends at 361; burning on P2 at 120 refused (`blocks`, no set line); P1 venom from its hit type 0x21 with duration 240
    x 1.0 (ITM 5), 52 HP every 20 frames through `ChangeHp` flag 0 (`can_ko`), a `battle.damage` line per tick; a
    second run `wins=2` with `ko:p2@frames=200`: no side slot at the round 2 anchor (`Reset`);
  - game `status-identity` (identity): `hit:1:p2@frames=60;hit:2:p1@frames=60;hit:6:p2@frames=400;ko:p2@frames=1000`
    with `status-add` loaded and without: equal status probe lines;
  - `battle`, `table-relocated-battle`.
- Fast tier with translate; game cases `status-side`, `status-identity`, `battle`, `table-relocated-battle`.

As built (2027-01-01, branch `mod-p9-s4`):

- **Files.** `runtime/{include,src}/mods/status_side.*` (the rules of the live plan and the slot arithmetic over any
  `tables::GuestMemory`), `mods/status_side_guest.cpp` (the wraps, mod RAM, guest calls, the probe's `Extra`); in
  `mods/boot.cpp` `status_side::Attach()` after the phase 6 attaches and `status_side::Plan(statuses::Live())` right after
  `statuses::BuildPlan`; `mods/test_forces.cpp` (`status:<id>` takes an added status the side block holds; the status
  lists of the action lines end with the side slots); `projects/opga/sites.toml` (six rows, `users =
  ["runtime:status"]`, and `runtime:status` added to the users of `CharaParam::Create` / `Reset`); the unit test
  `opga_status_tests` (`runtime/tests/status_side_tests.cpp`); the game cases `status-side` and `status-identity` in
  `tools/mods-check.mjs`. No `tables.toml` row: check-tables asked for none (482 / 482), so `status.route` keeps `no_mod`.
- **Six wraps, not eight.** `CharaStatus::Set`, `Clear`, `GetActive`, `GetOrder`, `CharaParam::UpdateTimedEffects` and
  `CharaDamage::ApplyStatusEffect` as runtime-tier handlers (`HookHub::AttachRuntime`, owner `runtime:status`); the
  block's lifetime is a `fighter.param_reset` subscriber on the two step 1 sites. The plan is made after the freeze
  (`PlanRegistries` runs after `HookHub::Freeze`), so the wraps are always attached and each is the base body alone
  while `Rules::live` is false (no added status, no hidden vanilla status, no vanilla edit with `blocks`, `ends_on` or
  `group`); `status-identity` and the unchanged `force-status`, `battle` and `table-relocated-battle` show that.
- **Set** (`cp`, `id`, `frames`): ids 0-0x12 run `Refusal` (the entry hidden, or an active status whose `blocks` lists
  it), the group clear (every active member of the entry's `group`: vanilla ones by their active halfword, as `Clear`),
  the base body, then the vanilla byte is raised to 1 + the highest active side order (only while a side slot is on),
  then `ends_on`; an added id does the same with its side slot instead of the base body; 0x13 and ids with no entry keep
  the base body. A refusal returns without calling the base, so a hidden vanilla status's hit type, rule word and
  contact all stop (they all reach `Set`).
- **One order.** Read in Ghidra for this step: the base's loop starts its running max at **1** and zeroes the byte of
  each inactive slot before reading it, so `order[id] = 1 + max(1, active bytes incl. its own)`, which is why the first
  status on a fresh CHARAPARAM gets 2 (step 1's run). A side set uses the same rule over both arrays (inactive side
  orders zeroed first); past 0xF0 every active order of both arrays is renumbered from 2 in its old sequence (ties:
  vanilla first). With no side slot active nothing changes a vanilla byte (the base itself wraps a re-set status past
  0xFF, as rule words 8 / 9 do every frame).
- **Tick** (after the base body of `UpdateTimedEffects`): elapsed + 1, the end when a positive duration is passed (no
  tick that pass), else a tick when `elapsed % interval == 0` (interval 20 when `tick` gives only `percent`), amount
  `-(trunc(float(percent) x float(max HP)) / 100)` as the base's case 0 computes 0.5 %, through a guest call of
  `ChangeHp(cp, amount, 2 or 0 with can_ko, 0, 1)` (the base's own arguments at 8009242C), so `battle.damage` sees each
  tick. **ApplyStatusEffect** runs the base body for every type (its burning-contact, status 9 and oil parts run for
  all types before the bound at 8003B240), then a hit type an added visible status owns sets it through a guest call of
  `CharaStatus::Set` (this wrap) with `duration`, `x GetDamageStatFactor(fighter +8, 6)` read from f1 and truncated
  (fctiwz) when `scaled_by_stat`. **GetActive** / **GetOrder** / **Clear** of an added id read / clear its side slot
  (`Clear` leaves duration, elapsed and order, as the base; `GetOrder` answers 0 for an inactive slot, as the base).
- **Side block.** 8 bytes per added status in registry order (`s16 active, s16 duration, s16 elapsed, u8 order, u8 0`),
  one block per CHARAPARAM address in mod RAM (`modram::AllocateQuiet`, owner `runtime:status`), allocated on
  `CharaParam::Create` (or on the first side set) and reused when the address recurs; `Create` and `Reset` zero it.
- **Probe.** `status_probe::AddExtra`: `status: P2 set status-add:soaked (0x20) dur 300 order 2 elapsed 1 at 61`, `end`,
  `(again, ...)`, `dur ...`, `order: P2 side 20:2`, the events `refused <id> (hidden | blocked by <string id>)`, `group
  cleared`, `ends_on ended`, `side cleared by reset|create: ...`, and `side ...` on the snapshot; nothing when no side
  slot is on (the identity case compares the lines).
- **Not run in step 4:** a vanilla entry's edited `duration`, `scaled_by_stat` and `tick` (the base's constants at
  `ApplyStatusEffect`'s cases and the cases of `UpdateTimedEffects` stay; `tick` of a vanilla status is step 7's L4), and
  `ends_on = ["water"]` (step 10). The report still names them "(step 4)" for an edit.
- **Seen in the runs** (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, `status-add`): soaked on P2 61-361 (end elapsed 300), ten
  ticks of 26 HP (max 2600) at 90, 120, ..., 360, each a `battle.damage` line; burning forced at 120 refused (`refused 0
  (blocked by status-add:soaked) at 121`, no set line); venom on P1 from hit type 0x21, 240 frames (ITM 5 against 5:
  factor 1.0) 61-301, twelve ticks of 52 HP at 80, 100, ..., 300; both side sets got order 2 on a fresh CHARAPARAM, and
  `hit:status-add:soaked` then `status:status-add:soaked` on the same frame gave orders 2 and 3. With `wins=2`, an
  unlimited soaked (`status:status-add:soaked:p2:0`) was cleared by the round 2 `CharaParam::Reset` (`side cleared by
  reset`, no end line) and the round 2 force set it again with order 2. The first `status-identity` run failed on the
  mirror words alone: with no mod at all, the idle CPU's motion bits (+0x228 0x2, +0x22C 0x40 / 1 / 4, at about 484 and
  951 / 952) differ from run to run; the case compares the mirror words on their status bits (+0x230 whole) and then
  passes with 42 / 42 equal lines.
- **Checks** (times of this worktree): translate 9.1 s (six new wraps); build 79.2 s; check-tables 482 / 482 (1.5 s);
  check-sites 387 / 387 (0.9 s); m1 gate FINISHED (0.9 s); `ctest -R '^opga_'` 52 / 52 (5.7 s, `opga_status_tests` new,
  0.06 s); `mods-check` headless 49 / 49 (9.7 s); game `status-side` (83.7 s: 38.5 s + 43.9 s), `status-identity` (86.6 s
  after the mirror-mask fix; the first run 86.5 s failed as above), `force-status` (68.1 s; run 2's soaked assertions now
  expect the side slot, since `status:status-add:soaked` no longer skips), `battle` (71.0 s), `table-relocated-battle`
  (37.6 s). No `dotnet test` (no translator change), no windowed case.

### Step 5: the item-effect side block, `acts_as` and mirror bits

Goal: an extended item effect is set, counts down and acts as the vanilla slots it names; vanilla item effects run
unchanged.

- `mods/item_effects.{h,cpp}`: the side block of L3 on `fighter.param_reset`; wraps (internal `item_effect.route`):
  `SetStatusForDuration` `8009276C`, `SetStatusDefaultDuration` `80092824`, `ClearStatus` `80092748`,
  `GetStatusValue` `80092728` (an extended slot's value, and 1 for a vanilla slot an active extended slot acts as),
  `GetStatusTimer` `80092708`, `CharaParam::Update` `80093460` (countdown after the base body), `CharaStateFx::Update`
  `80082BE4` (after the base body: the extended slots' `mirror` bits into fighter +0x230; a runtime-tier event
  `status.fx_after` for steps 10 and 13, context the fighter). Exclusive group "item": setting a vanilla 0-3 / 9 slot
  clears the extended slots of the group (after the base body), setting one of them clears the vanilla group
  (`ClearStatus` 0-3, 9 through the guest).
- Status probe `Extra`: extended slots (`effect: P1 effect-add:haste (0x10) on 600 at 61`) and the answers of
  `GetStatusValue` for acted slots (a counter per slot and caller).
- Unit `opga_item_effect_tests`.
- Checks (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, status probe):
  - game `effect-side` (fixture `effect-add`): `item_effect:effect-add:haste:p1@frames=60;item_effect:effect-add:edge:
    p2@frames=60;item_effect:1:p2@frames=200;ko:p2@frames=800`: P1 haste 600 frames, +0x230 bit 4 from 61 to 661,
    `GetStatusValue(cp, 2)` answered 1 by `GetMoveSpeedRate` `8002FE40` and the jump / dash callers while it is on;
    P2 edge with bit 1, cleared at 200 when the shield (slot 1) is set (group), slot 1 900 frames;
  - game `effect-identity` (identity): `item_effect:2:p1@frames=60;item_effect:0:p2@frames=60;item_effect:3:p1@frames=
    800;ko:p2@frames=1000` with `effect-add` and without: equal lines;
  - `battle`, `force-effect`.
- Fast tier with translate; game cases `effect-side`, `effect-identity`, `battle`, `force-effect`.

As built (2027-01-01, branch `mod-p9-s5`):

- **Files.** `runtime/include/mods/item_effects.h`, `runtime/src/mods/item_effects.cpp` (definitions, side blocks, the
  operations; no hub, so the unit test links it alone) and `runtime/src/mods/item_effects_guest.cpp` (seven runtime-tier
  handlers, `fighter.param_reset`, `status.fx_after`, the status probe's lines); seven `[[site]]` rows in their own block of
  `projects/opga/sites.toml` (`users = ["runtime:item-effects"]`); `item_effects::Attach()` in `mods::Boot` before the
  probes and `Configure(FromPlan(statuses::Live()))` right after `PlanRegistries` (`[mods] item effect 0x10
  effect-add:haste: side slot, 600 frames, acts as 0x4, mirror 0x4`); `test_forces`' effects text appends the side
  slots; `opga_item_effect_tests` (`runtime/tests/item_effect_tests.cpp`); game cases `effect-side`, `effect-identity`.
  `tables.toml` is unchanged (the `item_effect.route` row's `no_mod` holds: slots 0-9 keep the base body).
- **Handlers, not adapters.** The hub freezes before `PlanRegistries`, so the handlers are attached always
  (`HookHub::AttachRuntime`) and run the game's code alone while the plan has no extended item effect
  (`item_effects::Active()`); no side block is made then. An id is routed to the side block only when the plan has an
  entry for it; every other id, 0x10-0x3F without an entry included, runs the game's code (its unbounded read stays).
- **RQ (Ghidra opga, read-only, this step).** The setters' group clear zeroes both words of slots 0-3 and 9 (stw / sth at
  800927A8-800927FC, 80092860-800928B4); slots 4-8 get active 1 and frames 0 and the frames argument is not read
  (80092810, 800928CC); none of GetStatusTimer / GetStatusValue / ClearStatus bounds the slot. CharaParam::Update counts
  the slots down at 8009356C-8009363C (frames 0 skipped; frames - 1, at <= 0 active 0), before UpdateTimedEffects; it runs
  at 80035740 and CharaStateFx::Update(fighter = r3, `mr r31,r3` 80082C04) at 80035A9C of UpdatePreAction, so the
  countdown comes first in a frame. CharaStateFx::Update ORs a slot's mask into +0x230 every frame while
  GetStatusValue (return 80085184) is non-zero and runs the end path (ClearHitFlags 800855A4, SetItemEffectIcon, andc)
  once, while the slot is 0 and the bit still set: the bit is its only "was active" state. The 27 callers of
  GetStatusValue with their slots are `CallerName`'s table (GetMoveSpeedRate 8002FFA0 / 8002FFB4 / 8002FFF4 for 2 / 8 /
  1, JumpMain 8002F5C0 / 8002F5D4, AirJumpMain 8002F258 / 8002F26C, DashMain 80031644 / 800316E4 / 800316F8, ...);
  GetStatusTimer's only caller is 80085220. A scan of main.dol for loads and stores at the slot offsets found no inline
  reader; the stores are the two setters, ClearStatus, the countdown and CharaParam::Reset 8009333C (MemClear of each
  slot, 80093400-80093418).
- **Decisions.** An item effect without `duration` (`effect-add:wall`) gets **900 frames** from SetStatusDefaultDuration,
  the game's default of the timed slots (800928BC); `duration = 0` is an untimed effect, set with frames 0 by both
  setters as slots 4-8 are; SetStatusForDuration gives a timed effect the call's frames. `acts_as` answers every caller
  of GetStatusValue except CharaStateFx::Update's loop (return 80085184): the vanilla slot's particle, HUD icon, warning
  and end path stay the vanilla slot's, and the extended effect's own bits come from `mirror` (the look is step 13's).
  ClearStatus of a vanilla slot also clears the active extended slots that act as it (the KO, AttackExit, DamageMain
  clears end what stands for the slot); a vanilla group set (0-3, 9) clears the extended group slots after the game's
  code; an extended group set clears slots 0-3 and 9 as the game's own group clear does (direct stores of both words,
  not ClearStatus calls, so the extended slots acting as them are not touched) and the other extended group slots.
  Mirror bits: after the game's CharaStateFx::Update the active slots' bits are ORed in and the ones the game had not set
  are remembered; just before the next call they are taken out, so the loop never runs its end path for a bit it did not
  set (otherwise it would clear icons and hit flags every frame). A bit the game sets itself between the two calls
  (AttackMain's 0x80 / 0x800) and that an extended `mirror` also names would be taken out once; no vanilla mask is 0x80
  or 0x800. A side block is 0x30 x 8 bytes in mod RAM (`runtime:item-effects`), made on Create, zeroed on Reset, and the
  block of a player's earlier CHARAPARAM is freed when Create makes a new one for that player.
- **`status.fx_after`** is an `EventPoint` defined in `item_effects_guest.cpp`, fired from the CharaStateFx::Update
  handler after the mirror bits when it has a subscriber (none in this step); steps 10 and 13 subscribe with a runtime
  owner. It is not in `mods/points/points.h`'s catalogue (step 7's `mods/points/status.*` may move it there).
- **Probe.** Side slots on the status probe's lines (docs/test-entry.md): `effect: P1 effect-add:haste (0x10) on 599 at
  61`, `... off at 660`, `acts: P1 effect-add:haste (0x10) answers slot 2 for GetMoveSpeedRate (0x8002FFA4) at 93` once per
  (slot, caller) and set, `acts: ... answered slot 2: GetMoveSpeedRate 97, JumpMain 2` before the off line, `; side effects
  0x10 left 360 (acts ...)` on the snapshot.
- **Seen in the runs** (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, `effect-add`): haste on 599 at 61, off at 660, +0x230 bit 4
  61-660, the vanilla slot 2 never on; P2 edge 61-201 with bit 1, cleared at 201 when the shield is set (slot 1 on 899,
  bit 2 201-401), set again at 401, which clears the shield (slot 1 off at 401); wall (no duration) on 899 at 701 with bit
  2. An idle fighter asks GetStatusValue(cp, 0) from CheckCommand (80034664) once a frame (edge answered it 140 times in
  140 frames) and never slot 2; with P1 a level 4 CPU, haste answered slot 2 for GetMoveSpeedRate (first at 93) and
  JumpMain (at 304), never for CharaStateFx::Update. In that run the vanilla sword (slot 0, 600 frames) and haste, both
  set at fight frame 60, ended together at 847, not 660: a fighting fighter's CharaParam::Update does not run on every
  battle frame (inferred: hit stop). In the identity run the jewel (slot 3) set at 800 cleared the shoes (slot 2 off at
  801, the group). Two runs of the same forced entry differ outside the item effects: both idle fighters' +0x22C bit 4
  turned on at 348 in one run and 349 in the other, and one run had an unforced +0x228 0x2 / +0x22C 0x40 event on P2 at
  782; so `effect-identity` compares the effect lines, the +0x230 mirror lines and the snapshots' effects and +0x230
  word (13 lines, equal), not the whole probe.
- **Checks** (2027-01-01, in `programs/Recomp-p9b`): translate 7.7 s (seven new wraps); build 43.6 s (the worktree's build
  predated step 1) plus a relink of the unit test (1.5 s; it needed memory.cpp's link stubs as `registry_tests.cpp`);
  check-tables 482/482 (1.1 s); check-sites 388/388 (0.9 s); m1 gate FINISHED (1.0 s); `ctest -R '^opga_'` 52/52 (4.9 s,
  `opga_item_effect_tests` new, 0.1 s); `mods-check` headless 49/49 (9.1 s); game `effect-side` 78.2 s (two runs: 40.0
  s and the CPU run 38.2 s), `effect-identity` 86.6 s (43.2 s with the mod, 43.4 s without), `force-effect` 44.8 s,
  `battle` 69.7 s; all pass.

### Step 6: appended item and hazard types

Goal: an added item or hazard exists in every battle's type table with its own hit-type rows and its model, can be
spawned, picked up, thrown and broken as its base.

- `mods/item_types.{h,cpp}`: L7. Before the first guest instruction the appended type records (one per item and hazard
  in id order) behind the 117 rows of the `item.type_records` copy, and the appended hit-type rows (the base's rows,
  word 0 the new id, attack-data pointers into copies in mod RAM with the content's `attacks`: `set`, `damage`, attack
  `type`, `status` as its hit type, `reaction`) behind the 225 rows of `item.hit_types`; model keys 0x29-0x2F and motion
  keys 9-0x1F assigned in id order to items that bring a model file (an eighth model refused, "Not built"; `model = "vanilla:<name>"` keeps the base's key and adds no entry); record +0x1C / +0x3C hold them, +0x14 bit
  0x400000 clear (RQ2: `RebaseResourceIndices` adds the item bases).
- TQ1: count spaces in `registry::PlanWords` for the keys `item` (117 + appended records) and `hit_type` (225 +
  appended rows), so the bound `80126040`, `GetTypeCount` `80124800` and the end word `801260A0` widen; the `searched`
  fill of `item.type_records` skips extended entries (the step fills the rows), the hit-type copy's appended rows are
  this step's too.
- `item.find_hit_type` (provider, `[[site]]` on `FindInfo` `801248EC`, internal in this step; the design's A.11 row):
  for 0x1300-0x1FFF the n-th appended row of the type (a miss: row 224 as vanilla), `vanilla()` the base body.
- Models: `ComposeApf` (`mods/archive_compose.cpp`) adds to every stage pack that carries the vanilla item set (12.8
  item 4: the 38 lettered packs, the 16 old packs, the special-game packs; not `dbg5_0`, not `db5_a`) a type 0x21 entry
  per item with a model file (key 2 = its model key, key 3 = its type id) and an optional 0x22 motion entry, written
  after the pack's `obj_typ`.
- Report "Items": id, base, category, model key and source, rows.
- Item probe: `item type: 0x1300 record <addr> hit rows <n> model key 0x29` per appended type at the anchor, the
  widened words.
- Checks (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, both probes; fixtures `item-add` and `status-add`):
  - game `item-type`: `item:item-add:crate:p1:1.5@frames=60;pickup:p1@frames=80;release:p1:1@frames=120;item:item-add:
    firepot:p1:1.5@frames=300;pickup:p1@frames=320;release:p1:1@frames=360;ko:p2@frames=900`: the count word `80126040` = 0x75 + 3 and
    the end word `801260A0` = 225 + the appended rows, `create: type 0x1300 category 2` with a hit row inside the
    appended rows, held by P1 from 81, thrown at 120, a `create` of a list-B type when it breaks (its contents); the
    firepot `create` (0x1302, category 5), its model key 0x29 registered (RQ6a: how to read a DataBank model slot,
    `DataBank::Register` `802C2F9C`; else the entry's unpack line), and when it hits P2 the venom set (status probe,
    hit type 0x21);
  - game `item-types-identity` (identity): `versus:...,p1cpu=0,p2cpu=0` with items at the default for 1500 frames,
    `ko:p2@frames=1500`, with `item-add` and without: equal `create` lines (types, positions) and equal type-table
    words except the widened counts;
  - `archive`, `archive-many`, `pack` (the composer), `stage-base`, `stage-reskin` (stage packs), `registry-probe`.
- Fast tier, no translate (the bound and end words exist); game cases `item-type`, `item-types-identity`, `archive`,
  `archive-many`, `pack`, `stage-base`, `stage-reskin`, `registry-probe`.

As built (2027-01-01, branch `mod-p9-s6`):

- **`mods/item_types.{h,cpp}`** (pure: plan, keys, records, rows, attacks on byte buffers; unit-tested) and
  **`mods/item_types_guest.cpp`** (the provider). `BuildPlan` (in `PlanRegistries`, after `items::Live()`) takes every
  added item and hazard in id order; model keys 0x29-0x2F go to items with a model file of their own, motion keys 9-0x1F
  to those with a motion file (an eighth model / 24th motion is a report error, the item keeps its base's; a motion
  without an own model is a warning). `model = "vanilla:<item>"` copies that type's record +0x18 / +0x1C / +0x3C. An
  edit of a vanilla entry's `model`, `motion` or `attacks` is a warning: this step appends added types only.
- **Content `motion`** (`item_content`, key read in step 6): a `.gaf` of the mod, the stage packs' 0x22 entry. With an own
  model and no motion file, record +0x3C is set to -1 (a new model does not play its base's motion).
- **Records** (`Write`, in `FillTableCopies` after `FillCopies` and before the words): the base's record from the
  copy's rows 0-116 (first match of +8), +0/+4 cleared, +8 the id, +0xC the category, +0x1C / +0x3C the keys, +0x14 bit
  0x400000 cleared; at copy rows 117, 118, ... . **Hit rows**: every row of the base (word 0 = base id, table order) at
  225, 226, ... with word 0 the new id; with `attacks`, the row's attack array (+0x14 count x 0x50 from +0x18) copied to
  mod RAM (`runtime:item-types`), record `set` given `type` (word 0), `reaction` (word 1), the hit type (word 2) and
  `damage` (s16 +0x10), +0x18 repointed; `set` past the count is a warning. Stderr `[mods] item type 0x1302
  item-add:firepot: record ... (row 119 of item.type_records), base vanilla:kagari, category 5, hit rows 228, 229,
  attacks in mod RAM, model key 0x29`.
- **TQ1 count spaces** (`registry::CountSpace`, `PlanWords` / `WriteWords` take `CountSpaces`): for a key no registry
  sizes, an entries row (order or read; not write, step_bytes or an order-table walk) = vanilla + added, an end word =
  rows + added. `item` = the appended records (at boot: every planned type), `hit_type` = the appended rows, known only
  after `Write` read the base's rows from guest memory: `--mods-check` and the boot report list `0x80126040 item 0x75 ->
  0x78` and the Items rows "at the game's start"; `FillTableCopies` rewrites the report's bound words and Items rows.
  Seen: `80126040 0x78 80124800 0xE6 801260A0 0xE6` with item-add (3 records; crate 2 rows, tonic 1, firepot 2).
- **`item.find_hit_type`** (`[[site]]` `game.StageObjType::FindInfo` 801248EC, runtime tier `runtime:item-types`, attached
  in `mods::Boot` before the freeze, so it is there without mods and runs the base body): for 0x1300-0x1FFF a type of
  the plan with rows gets its n-th row (n from 0; n past the rows: the first, as the game's pass 2), any other type the
  base body (a planned type without rows too: the game's miss, row 224 of the copy). RQ1 confirmed (Ghidra, read-only):
  pass 1 decrements n on each match (`8012494C`) and returns the match with n == 0 (`80124934`-`80124944`); only
  FindInfo calls GetTable / GetTypeCount (`80124EBC`, `80124F50` / `80124F0C`, `80124F44`).
- **Models** (`ComposeApf` 3f, `ApfSource::itemModels` from `item_types::ArchiveModels` in `dvd.cpp`): after every other
  layer, each `stage/<name>_0.pac` whose pack has a 0x21 entry with key 3 = 0x1000 (62 of 64: not `db5_a`, `dbg5_0`) is
  rebuilt with one entry per model / motion (`x1302.gmf`, keys [0x21, key, id, 0]; `x1302_00.gaf`, [0x22, ...]) after its
  last file entry (so after `obj_typ`, always the pack's first entry), through `BuildPack`'s add rows, cached as
  `Cache/mods/<set>/packs/items/<pack>`; an extended stage's derived pack (3d) gets them too (it is a `stage/x40_0.pac`
  key by then). One report note (`oga2.apf: 1 item model entry (item-add:firepot) added to 62 stage pack(s); 2 without
  the vanilla item set left as they are`), no per-pack entry rows.
- **RQ6a** (Ghidra, read-only): DataBank is a static block at `0x803E2F48` (Initialize `802C3568`); word b points at
  bank b's slots (0x14 bytes: +0 / +4 release-queue links, +8 the data, +0xC the release callback; bank 0 models, 1
  motions; `802C3628`-`802C3644`); `Register` `802C2F9C` stores the data at +8 (`802C3008`) and clears the links;
  `Release` `802C2E18` queues bank 0 / 1 / 5 / 9 slots (+0 != 0) and `UpdateReleaseQueue` `802C3174` frees them later.
  UnpackStageModel calls `DataBank::UnpacModel` `802C39AC`(entry, &slot), which calls Register(model, 0, slot,
  `0x802C3978`). The item probe reads it: `item type: 0x1302 item-add:firepot record ... category 0x5 hit rows 2 from
  (row 228 of item.hit_types) model key 0x29 slot 0x19F registered (model 0x8135E880)` (seen).
- **Report** "## Items" (`ItemTypeRow`): entry, registry, id, base, category, model (``0x29 `models/firepot.gmf` as
  x1302.gmf`` / `the key of vanilla:box`), hit rows (`2 (the base's), attacks edited`), mod.
- **Seen in `item-type`** (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, item-add + status-add): the crate 0x1300 (category 2)
  uses row 225, is held from 81; swung at P2 with release mode 3 at 120 it hits P2 (100 HP at 144) and breaks into its
  base's contents (three coins 0x101F and a toadstool 0x1019 at 142: the box's break flags and list B). The firepot
  0x1302 (category 5) uses row 228, model slot 0x19F registered, held from 321; swung at 360 it hits P2 for exactly 120
  (the content's damage on attack set 0; Item rule x 1.0), then breaks into its base's blast 0x1100 at 436 (P2 burns from 453, inferred from the blast; a spore cloud of the crate's toadstool poisons P2 at 440);
  its hit type 0x21 gives no status before step 4 (RQ8). Release mode 1 (the plan's "thrown") dropped both items without
  a hit in this entry, so the case uses mode 3 (the strong swing of `ItemAttackStrongMain`).
- **P240: `item-type` throws each item in its own run on Eden Rock day** (`stage=0xC`, no tornado): with the crate first
  its random contents (a bat 0x1021 among them) lay where P2 stood and the firepot thrown after them missed P2, so the
  case read the KO's 2500 instead of the 120. On 0xC (P1 at (-3, -2), P2 at (3, -2) in x / z) a second throw misses
  as well: the firepot's hit moves P2 to (3.784, -2.616) and venom ticks 52 every 20 frames until 384 (seen). Each run
  now spawns its item at 60, P1 holds it from 81 and throws it at 120: the firepot hits P2 for 120 at 144, the crate
  hits P2 at 144 and breaks at 142 into its contents (three coins 0x101F and a bat 0x1021 or a bomb 0x1006 in the
  runs seen); the break is read from the crate's destroy line. Both runs start with `seed:1@frames=1` (below), so the
  contents are the same in every run.
- **`item-types-identity` changed from the plan**: the fight's drops are random between runs (two runs without a mod
  spawned a barrel and a box, then a chest 0x101A and a box, at other spawn points), so equal create lines cannot be
  asserted. The case asserts equal setup create lines (31 stage objects: types, positions, hit rows), as many fight-time
  creates, all of vanilla types with one hit row per type below 225, the words vanilla without the mod and 0x78 / 0xE6
  / 0xE6 with it, and a type table of 3 more records (156 / 159).
- **Tests**: `opga_registry_tests` (`item_types.cpp` added): the count spaces widen 80126040 / 80124800 / 801260A0 (an
  empty one nothing), the plan's order and keys, the records, rows, attack copies and `FindRow` on a buffer, the Items
  rows; headless `registries-status` now expects the bound row `0x80126040 item 0x75 -> 0x78` and the firepot's Items row
  (rows "at the game's start"), no end word.
- **Checks** (2027-01-01, worktree `programs/Recomp-bug`): translate 10 s (one new site); build 72 s (the new files) /
  101 s (the branch's first); check-tables 482/482 (1.3 s); check-sites 382/382 (0.9 s); ctest `^opga_` 51/51 (4.4 s); m1
  gate FINISHED (1.0 s); `mods-check` headless 49/49 (10 s); game `item-type` 42 s, `item-types-identity` 103 s (two
  runs), `archive` 30 s, `archive-many` 17 s, `pack` 45 s (windowed, under the build lock), `stage-base` 77 s, `stage-reskin` 39 s, `registry-probe` 10 s
  (run 1 has item-add: the composed packs and the golden fresh save). No `dotnet test` (no translator or table-tooling
  change).
- **Not built**: a model / motion edit of a vanilla item (warning); an item model bank past key 0x2F ("Not built"); the
  type-keyed code still sees the new id (step 8's `remap`), so a based item misses its base's cases (the crate is not
  rolled as contents, the firepot's brazier update runs through its copied callbacks only).

### Step 7: the `status` hook points for mods and scripts

Goal: scripts and C++ mods query, set, veto, watch and replace statuses (A.10 `status.*` without the look and
behaviour rows).

- `mods/points/status.{h,cpp}` on the wraps of step 4: `status.get` (query: active, duration, elapsed, order, for
  vanilla and extended ids), `status.set` / `status.clear` (actions), `status.from_hit` (phased filter on
  `ApplyStatusEffect`: hit type, status, frames, scaled; writable), `status.applying` (veto keyed by status on `Set`),
  `status.applied` / `status.ended` (events: set, time out, clear; with the cause), `status.tick` (provider keyed by
  status, L4, `vanilla()` the game's case or the data tick).
- `edit = "vanilla:<name>"` with `duration`, `tick`, `scaled_by_stat`, `blocks`, `ends_on` runs through the same
  points (the default provider reads the edit); `hidden` stays step 4's refusal.
- Luau: `opga.status.get(player, id)`, `.set(player, id, frames)`, `.clear(player, id)` and the points above
  (`mods/script_status.cpp`, bound like the battle points of 17.7 item 18); capability `status`.
- TQ3 (L4): the hide-and-run of `vanilla()` across `UpdateTimedEffects`, proven by the identity case.
- Fixtures `status-script` (Luau: `status.applying` denies burning on P1; a `status.tick` provider for
  `vanilla:poison` that heals 10 HP every 60 frames instead; events logged) and `status-vanilla` (providers that return
  `vanilla()` for every vanilla status, a `from_hit` filter that passes through), `status-edit` (`edit =
  "vanilla:burning"`, `duration = 600`, `tick = { percent = 1.0, interval = 20 }`).
- Checks (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, status probe):
  - game `status-script`: `hit:1:p1@frames=60;hit:2:p2@frames=60;ko:p2@frames=800`: P1 no burning (`applying` denied
    line), P2 poison set and HP taken going down by 10 every 60 frames, `vanilla()` count 0, `applied` / `ended` lines;
  - game `status-edit`: `hit:1:p2@frames=60`: burning 600 frames, 26 HP every 20 frames;
  - game `status-script-identity` (identity): the inputs of `status-identity` with `status-vanilla`: lines equal to the
    no-mod run;
  - headless `scripts-api`, `scripts-capability` (the new namespace and capability).
- Fast tier, no translate; game cases `status-script`, `status-edit`, `status-script-identity`, `status-identity`.

As built (2027-01-02, branch `mod-p9-s7`):

- **Files.** `runtime/src/mods/points/status.{h,cpp}` (the five points, the query `Get` and the actions `Set` / `Clear`,
  the script bindings `points::BindStatus`), `runtime/src/mods/script_status.cpp` (`opga.status`,
  `api::InstallStatusApi`); in `mods/status_side.*` the hit-type answers (`GameCase`, `Rules::FromHit`), the vanilla
  edit flags, `DataTick`, the hide-and-run helpers `Hide` / `Restore` / `Isolate`, `Block::Vanilla` / `WriteVanilla`,
  `TickResult::running`, `Read`, `Active`; the wraps in `mods/status_side_guest.cpp` fire the points; `mods/boot.cpp`
  (`points::BindStatus()` after `status_side::Attach()`, `InstallStatusApi()` after the costume API); the capability
  `status` (`manifest.{h,cpp}`, `script_host.{h,cpp}`, `mods_page.cpp`, `opga.api.has`); fixtures `status-script`,
  `status-vanilla`, `status-edit`, `scripts-api/script-status`, `scripts-capability/script-capability-status`; the game
  cases `status-script`, `status-edit`, `status-script-identity` in `tools/mods-check.mjs`. No `sites.toml` or
  `tables.toml` row (the six wraps of step 4 carry everything), so no translate.
- **No adapters, no `BindAll` entry.** The points have no site of their own: the always-attached runtime wraps of step 4
  fire them, so they see vanilla and added statuses alike. Their bindings are registered by `points::BindStatus` from
  `mods::Boot`, not from `BindAll`, because the group reads the status plan, which the hub's unit tests do not link. The
  wraps act when `status_side::Active()`: a live rule (now also a vanilla edit of `duration`, `scaled_by_stat` or
  `tick`), a vanilla data tick, a `status.tick` provider or a subscriber of the five points; otherwise each is the base
  body alone (`status-identity` unchanged).
- **`status.from_hit`** (phased, on `ApplyStatusEffect`): the context starts as the plan's answer (`Rules::FromHit`: an
  added visible status's hit type; a vanilla case with an edit's `duration` / `scaled_by_stat`; else the game's case,
  `GameCase`, the 0x13 cases of `0x80327058`). Writable `hit_type`, `status` (-1 none), `frames`, `scaled`; a changed
  `hit_type` with the rest unchanged takes the new type's answer; a status without a slot becomes none with a hub note.
  The base body always runs with the (new) hit type. When the answer differs from the game's case the game's
  `Set` at `8003B398` is intercepted (the Set wrap sees LR `8003B39C` and the same CHARAPARAM) and gets the answer's id
  and frames (or is skipped for -1); a type without a case gets a `Set` after the base body (step 4's path). Scaled
  frames are `fctiwz(frames x GetDamageStatFactor(player, 6))` from a guest call, only when they differ from the game's.
  With no change the game's own `Set` runs untouched.
- **`status.applying`** (veto) in the Set wrap after the rule refusals; "keyed by status" is the context's `status` /
  `status_id` (the veto kind has no key); re-sets of an active slot are asked too (rule words 8 / 9 every frame). A
  denial returns without the base; the probe event `refused <id> (denied by status.applying)`.
- **`status.applied` / `status.ended`** (events) with a cause. Applied (an inactive slot went on): `hit` (LR `8003B39C`
  or inside the ApplyStatusEffect wrap), `contact` (`8003B1F0`), `rule` (`80034F20` / `80034F40`), `reaction`
  (`80039A88` / `80039CCC`), `set` (any other caller: forces, `opga.status.set`); the six callers of `Set` were read in
  Ghidra. Ended: `time` (UpdateTimedEffects: the vanilla slots compared around the base, the side block's and the
  taken-over slots' own ends), `clear` (Clear wrap), `group`, `ends_on` (the Set wrap compares the active set before and
  after). Not fired: inline writes of an active halfword outside the wrapped functions and the round reset
  (`CharaParam::Reset` clears the block as a whole).
- **`status.tick`** (provider, key = string id, result an HP amount -32768..32767 given to `ChangeHp(cp, amount,
  can_ko ? 0 : 2, 0, 1)` when non-zero; writable `can_ko`). Asked every pass after elapsed + 1, not on the ending pass.
  `vanilla()`: an added status's or an edited vanilla status's data tick (its amount, applied by the caller), else the
  game's case (applies its own damage, returns 0). A provider key that names no status with a slot is a hub note.
- **TQ3, the hide-and-run of L4** (read in Ghidra for this step: `UpdateTimedEffects` loads the active word at
  `800922FC` and branches to the loop tail `800926C8` when it is 0, so an inactive slot is not touched; after the loop
  it clears `+0x118 & 0x36000` at `800926DC`-`800926F0`): the vanilla ids with a data tick or a provider are hidden
  (active word 0) across the base body, then each counts elapsed and its end itself and asks `status.tick`; the game's
  case runs alone in a second base body (`Isolate`: the other active words 0, its elapsed - 1, the frame flags the first
  body cleared ORed back, so the poison tick flag 0x2000 and the shake flags are seen; the words restored after). The
  `+0x118` word is not restored wholesale, because `ChangeHp` sets 0x1000 / 2 there. **Proven** by
  `status-script-identity`: with `status-vanilla` every one of the 16 vanilla ticks ran through `vanilla()` (1689 calls)
  and the 42 status probe lines and the HP-changing damage equal a run with no mod.
- **`opga.status`** (`get(player, status)`, `set(player, status[, frames])`, `clear(player, status)`; players 0-1 as
  the points' `player`; a status by id or string id, a bare name of the script's mod). `set` / `clear` call the game's
  `CharaStatus::Set` / `Clear` at once through the wraps on the caller's guest context (`TryGetCpuContext`), not
  queued to the frame point: the points' handlers run on the game fiber inside battle code. `get` returns nil without a
  fighter and for the read-only states. **Capability `status`** guards `set` and `clear` (the check comes before the
  load check, so a top-level call without it is "capability status not declared"); `get` and the points need none.
  `opga.api.has`: `status`, `status.get`, and `status.set` / `status.clear` only with the capability.
- **ChangeHp** (read in Ghidra for this step, `80092F88`): HP taken is clamped to 0..max, so a heal of an undamaged
  fighter does nothing; a positive amount with fx 1 spawns particle 0x65/0x45. So `status-script` burns P2 from fight
  frame 30 (`hit:1:p2@frames=30`, beyond the plan's inputs) to give the poison heals something to take back.
- **Seen in the runs** (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`): `status-script`: P1's burning refused (`applying
  denied: P1 vanilla:burning (300 frames, cause hit)`, no set line); P2 burning 31-331, poison 61 (600 frames), ten
  heals of 10 at 120, 180, ..., 660 (each a `battle.damage` line of +10), oil set at 181 by `opga.status.set` (cause
  `set`) and cleared at 301 by `opga.status.clear` (cause `clear`), burning ended with cause `time` at elapsed 301, HP
  taken 95 at the KO, `vanilla()` never called. `status-edit`: burning 61-661 (600 frames, factor 1.0), 30 ticks of 26
  (max 2600) at 80, 100, ..., 660, no 13-HP tick. The idle CPU's 0-damage hits on P2 (and `ApplyStatusEffect` calls: 6
  and 9 in two runs of `status-vanilla`) vary from run to run, so the identity case compares the damage with a
  non-zero amount.
- **Checks** (times of this worktree): build 75.6 s (no translate: no site or table row changed); check-tables
  482 / 482 (1.5 s); check-sites 387 / 387 (1.2 s); m1 gate FINISHED (1.3 s); `ctest -R '^opga_'` 52 / 52 (5.8 s,
  `opga_status_tests` with the step 7 checks 0.13 s); `mods-check` headless 49 / 49 (12.8 s; `scripts-api` with
  `script-status` and `scripts-capability` with `script-capability-status` 0.1 s each); game `status-script` (40.4 s),
  `status-edit` (39.9 s; its first run 40.0 s failed only on the check itself, which counted the KO force's -2600 as a
  burning tick), `status-script-identity` (86.3 s; the first run 86.4 s failed only on the idle CPU's 0-damage hits, see
  above), `status-identity` (86.4 s). No `dotnet test` (no translator change), no windowed case.

### Step 8: based items, the type-test census and the `remap` quirk

Goal: an item with a base takes its base's case in every type switch and type test of the game (L8).

- RQ4 in full (offline with the R5j decoder `programs/ModResearch/r5j/ppc.py`, or the ghidra-mcp agent): every compare
  of a register that holds an object type (a `GetType` `800C9260` result, a load of object +0x18 or record +8, an
  argument traced from them) with an immediate 0x1000-0x12FF, and every `subi` / `addi` that feeds a jump table on
  one, in the whole text; each a `[[quirk]]` row `test = "remap"` (key `object_type`), or a `kept` line with its
  reason (a constant type passed as an argument such as `RollContentsForType(0x101A)`, a container's own type in
  `SpawnContents` stays a row: a based container acts as its base).
- Translator (`TablesManifest.cs`, `TablesRewrites.cs`, `TablesChecker.cs`): the `remap` test (the proof: `at` is a
  `cmpwi` / `cmplwi` / `subi` / `addi` of the register with an immediate in the key's range; the rewrite reads
  `base_of(reg)` from a halfword table at a tables-region word for that instruction only); tests
  `TablesRemapTests`.
- Runtime `mods/object_remap.{h,cpp}`: the 0x10000-halfword table in mod RAM, identity, filled with each item's and
  hazard's base before the first guest instruction.
- Checks: `dotnet test`; check-tables (the new rows proven, 0 unlisted); translate;
  - game `item-based` (fixture `item-add`, `versus:p1=0,p2=0,p2cpu=0,stage=0xA`, both probes):
    `status:0:p1@frames=1;item:item-add:tonic:p1@frames=300;ko:p2@frames=700`: `touch: P1 type 0x1301` reaches the meat
    case (HP taken down by 5 % of max HP), the pick-up timer of the meat (`InitPickupItemTimer` case) runs (the object
    blinks and vanishes after its life; probe `destroy` line at the base's time); an unmodified build of the same entry
    shows no HP change (recorded once, not a case);
  - game `item-types-identity` again (the remap rows with no base = identity);
  - `battle`, `table-relocated-battle`, `quirk-edit`, `stage-gimmick` (object-type quirks), `chara-base`.
- Fast tier with translate and `dotnet test`; game cases `item-based`, `item-types-identity`, `battle`,
  `table-relocated-battle`, `quirk-edit`, `stage-gimmick`, `chara-base`.

As built (2027-01-02, branch `mod-p9-s8`):

- **The `remap` quirk** (translator `Tables*`; tables.toml header): `test = "remap"`, key `object_type` (the only key of
  `TablesManifest.RemapKeys`: immediates 0x1000-0x12FF, a table of 0x10000 halfwords), `flag = "base"`. `at` is a
  `cmpwi` / `cmplwi` of a register with an immediate in the range or an `addi rD, rA, -imm` (a subi); with `span` the row
  selects every such compare / subi of `at`'s register in the span (`TableCodePlan.RemapSelection`), and `vanilla_id`
  lists their immediates in address order (repeats allowed). The proof (check-tables and the translation): the selected
  immediates equal `vanilla_id`, and every selected subi feeds a `cmplwi rD` right after it (a switch bound or a range
  test). The rewrite (`TableCodeForm.Remap`, `SynthesizeRemap`) replaces the one read of the register in the compare or
  the add by `s = h != 0 ? h : id` with `h = id < 0x10000 ? table[id] : 0` (a big-endian halfword, zero-extended, read
  inline; no call): the table is a block of the tables region itself (after the mask tables, `TablesWords.RemapTables`,
  `kOpgaRemapTables` and `Words::remaps` / `remapCount` of `mods/tables_layout.h`), not a pointer word, so the address is
  an immediate. **Entry 0 is the identity** (decision): an unwritten table, or a product whose runtime has no remap
  table, runs every rewritten instruction on the vanilla id; the runtime writes the identity anyway. `kept = "<reason>"`
  makes a row a census line, proved the same way and never rewritten (`TablesWords.Kept`, "remap census: ...").
- **The census rule** (check-tables, `TablesChecker.RemapCensus`): for every key with a remap row, every instruction of
  the text that compares a register with an immediate in the range, or subtracts one (`addi rD, rA, -imm`, rA not r1 /
  r2 / r13, and rA not written by a `lis` / `addis` in the 32 straight-line instructions before it: the low half of an
  address), must be selected by exactly one remap row of the key, rewritten or kept; a new test fails check-tables with
  its address, disassembly and function. The summary JSON gains `remap_tables` and `remap_census`; the translate log
  prints "231 remap into 1 remap table(s)".
- **The range** (decision, narrower than the plan's "every compare with 0x1000-0x12FF and the trees around them"): a
  compare with a stage type below 0x1000 or a support type from 0x2000 gives an added type 0x1300-0x1FFF and its base
  (0x1000-0x1109) the same outcome, so such compares need no row even inside a tree whose other compares are rows (the
  binary trees of `AiItem::Register` 8001A3A4 (0x9AF, 0x900), `MapItemToQueueCode` (0x313, 0x38F, 0x59F, 0x5A2) and the
  0x2025 compare of the `StageObj::Setup` tree 800D1EDC stay code and still send the based id down its base's path). A
  compare with a stage effect type 0x1200-0x12FF does need the remap (0x1300 > 0x1234 but a base < 0x1200), so those are
  rows too (`HitContMan`, `IsDamageIgnoredByStage`, the stage gimmicks).
- **The census** (offline, the R5j decoder over `data/extract/sys/main.dol` plus the disassembly of every site; Ghidra not
  needed): 283 instructions in the text test the range; **89 rows** in tables.toml section "phase 9 step 8: the
  type-test census": **71 rewritten** (231 instructions: 215 compares and 16 subi switches) and **18 kept** (52
  instructions). The plan's "seven jump tables" are 16 switches: `ApplyItemEffect` 8003BD9C, `TryAbsorbObject`
  8003D9C0, `UpdatePickupItem` 800C5B20, `InitPickupItemTimer` 800C5D5C, `PickWeightedDrop` 800C67BC / 800C683C, five
  in `StageObjCapsule` (800FDA04, 800FDBC4, 800FDD88, 800FDF40, 800FE454) and five in the Maxim gondola (`StageObjMxm`
  8010C26C, 8010C508, 8010C558, 8010C90C, 8010D048). `StageObj::Create` 800D1FB4 (0x1023 -> 0x1017 in Rumble Battle) is
  a row: a based Den Den Mushi becomes the shoes there as its base does. Check-tables after the step: 571 / 571 rows
  (84 tables, 282 quirks), 243 quirk rows rewritten and 39 kept, 521 instructions, region words 0x818EECC0-0x819145A0
  with the remap table at 0x818F45A0 (+0x20000). Merged with step 9 (P226): the remap table stays at 0x818F45A0-0x819145A0
  and step 9's support_actor bit table follows it at 0x819145A0 (+0x2000); the words are 0x818EECC0-0x819165A0, 251 quirk
  rows rewritten and 31 kept, 537 instructions (the generated layout's `kOpgaRemapTables` / `kOpgaBitTables`).
- **Runtime `mods/object_remap.{h,cpp}`**: `Entries(plan)` = each added item's and hazard's id and vanilla base (a base
  that is itself an added type is followed; a loop or an id past the table is a report error), `Write` writes the
  identity and the bases into the table, `WriteLinked` uses `tables::FindRemapTable("object_type")`; called in
  `mods::FillTableCopies` after the words (boot.cpp, one block), log `[mods] object remap: 3 based type(s) in the
  object_type table 0x818F45A0 (0x10000 halfwords): 0x1300 -> 0x1007, 0x1301 -> 0x1013, 0x1302 -> 0x1011` (seen with
  item-add). Unit test in `opga_registry_tests` (the four fixture bases, the identity, a chain, a loop).
- **Item probe**: a third runtime wrap `StageObj::Destroy` 800CE3B4 (sites.toml, check-sites 382 -> 383): `destroy: type
  <t> object <obj> at <n>` for types 0x1000-0x1FFF.
- **Seen in `item-based`** (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, item-add + status-add): the tonic 0x1301 spawned on
  burning P1 at 300 is touched at 301 via `OnHitReceived` and takes the meat case: P1's HP taken 195 -> 65 (5 % of 2600);
  a second tonic and a vanilla meat 0x1013 spawned at 320 beside P1 both vanish at 1220 (the meat's life timer, 14.98 s
  at 0x803FA780, 900 frames). **The unmodified build** (161a5ce, the same entry, recorded once): no touch line at all and
  no HP change, the tonic lies there for the whole fight (its base's touch attack is never armed, inferred: the
  `UpdatePickupItem` case that calls `StageObj::RestartAttack` 800CAA44 at 800C5B70 is not reached for an unknown type).
- **Checks** (2027-01-02, worktree `programs/Recomp-p9c`): `dotnet test` TablesRemapTests 6/6 (0.2 s; 5 s with the
  build) and the whole translator suite 927/927 (2 s); translate 7.2 s; build 53 s (the rewritten shards and the runtime, in two runs;
  first build of the worktree 168 s); check-tables 571/571 (1.1 s); check-sites 383/383 (0.9 s); ctest `^opga_` 51/51
  (4.4 s); m1 gate FINISHED (0.9 s); `mods-check` headless 49/49 (9.6 s); game `item-based` 52 s (twice), `battle` 64 s,
  `table-relocated-battle` 38 s, `quirk-edit` 11 s, `stage-gimmick` 54 s, `chara-base` 73 s, `item-types-identity` 104 s
  (failed once: the no-mod run's chest at (-4.6, 0, -2.5) broke at fight frame 1277 into a shield and coins with both
  fighters idle, 9 against 2 fight-time creates, a random event of the fight; passed on the next run, 104 s: equal setup
  lines, 2 / 2 fight-time creates, words vanilla / widened, 156 / 159 records). All game cases headless (no build lock).
- **Not built**: step 12's touch content (the tonic's `heal = 0.2` and status), so the based tonic heals the meat's 5 %;
  remap keys other than `object_type` (the quirk takes any key of `RemapKeys`; one is defined). Step 12's `vanilla()` of
  the item points runs the base's case through the same table.

The census (key `object_type`, `flag = "base"`; a row with a span covers every compare / subi of its register there):

| At (span end) | Function | Reg | Tests (immediates in order; `-` = subi before a switch) | Register source, what it decides |
|---|---|---|---|---|
| `80019A2C` (`80019A48`) | `AiItem::FindNearestByType` 800199C0 | r0 | 0x1016, 0x1013, 0x1023 | r0 = the candidate object's record type (lwz 0x8 of GetInfo, 80019A24): shield 0x1016, meat 0x1013 and Den Den Mushi 0x1023 are the pick-up targets |
| `8001A3BC` (`8001A83C`) | `AiItem::Register` 8001A378 | r4 | 0x1025, 0x120F, 0x1201 | r4 = the record type (8001A3A0): 0x1025 shatter pieces are not registered (8001A3BC); in the category 5 case (jump table 0x80326324) the types 0x1201-0x120E are not kind 2 (8001A830 / 8001A838) |
| `8001A78C` (`8001A9F0`) | `AiItem::Register` 8001A378 | r0 | 0x1016, 0x1013, 0x1019, 0x100F | r0 = the record type (lwz 0x8(r29)): category 3 kind (0x1016-0x1018 power-up kind 1 flag 0x40, 0x1013 recovery kind 4 flag 0x88, else kind 3; 8001A78C-8001A7A0); Gaimon 0x100F flag 0x20000000 (8001A9EC) |
| `8001ADB0` (`8001AE14`) | `AiItem::Register` 8001A378 | r3 | 0x1109, 0x102C, 0x1109, 0x102C | r3 = GetType: the fire patch 0x1109 and the oil splash 0x102C have no danger class (-1) for the AI |
| `8001BB68` | `AiItem::Refresh` 8001BA00 | r3 | 0x1006 | r3 = GetType: the bomb 0x1006's fuse for the AI |
| `8002B174` (`8002B260`) | `CharaAction::HeldItemUseMain` 8002AFC8 | r0 | 0x1022, 0x1021, 0x1007, 0x1000 | r0 = the held object's record type (lwz 0x8(r28)): the blade 0x1022 / bat 0x1021 swing effect and scale (8002B174 / 8002B180); after the swing a barrel 0x1000 or box 0x1007 picks up the nearest container (8002B254 / 8002B25C) |
| `8002B494` | `CharaAction::HeldItemUseCheck` 8002B3F4 | r3 | 0x100F | r3 = GetType of the held object: no held use for Gaimon 0x100F |
| `8003BD44` (`8003BDA0`) | `CharaDamage::ApplyItemEffect` 8003BD20 | r29 | 0x1016, 0x1010, 0x1019, -0x1010 | r29 = the type argument (GetType(owner) from OnHitReceived / OnAttackContact, the rolled content from TryAbsorbObject): the HUD item-effect icons are cleared for 0x1010 and 0x1016-0x1018 (8003BD44-8003BD5C), and the effect switch subi 0x1010 / cmplwi 0x13 (table 0x80327194) |
| `8003C448` (`8003C460`) | `CharaDamage::OnHitReceived` 8003C3C0 | r3 | 0x1107, 0x1102, 0x1100 | r3 = GetType(owner) of the hit: the fire patch 0x1107, oil puddle 0x1102 and blast 0x1100 cases |
| `8003D45C` (`8003D518`) | `CharaDamage::MapItemToQueueCode` 8003D454 | r3 | 0x1011, 0x1000, 0x1006, 0x1005, 0x1008, 0x1021, 0x1019, 0x1014, 0x101B, 0x1025, 0x1023, 0x1027 | r3 = the type argument (GetType(owner) at 8003D784, RollContentsForType(0x1007) at 8003D8D4): the queue code of an absorbed object (12 ids, a compare tree with the stage types 0x313 / 0x38F / 0x59F / 0x5A2 that needs no row) |
| `8003D9C0` | `CharaDamage::TryAbsorbObject` 8003D5B0 | r30 | -0x1005 | r30 = RollContentsForType(0x101A) (the rolled chest content): the switch subi 0x1005 / cmplwi 0x21 (table 0x80327250) |
| `800543F4` (`8005446C`) | `HitContMan::ResolveHitResult` 800543A0 | r3 | 0x1225, 0x1234, 0x121F, 0x1223, 0x1225, 0x1234, 0x121F, 0x1223 | r3 = GetType of the hit's owner: the stage effect types 0x121F-0x1223 and 0x1225-0x1234 are not hit results (two trees) |
| `80057FE0` (`80057FFC`) | `HitContMan::CollectContacts` 80057F34 | r3 | 0x1225, 0x1234, 0x121F, 0x1223 | r3 = GetType of the contact's owner: the stage effect types 0x121F-0x1223 and 0x1225-0x1234 are not contacts |
| `800B4E90` (`800B4EA0`) | `StageArb::ThrowVictim` 800B4DA4 | r3 | 0x1011, 0x1006 | r3 = GetType of the thrown object: the brazier 0x1011 and the bomb 0x1006 (Arlong Park tornado) |
| `800BAA5C` (`800BAA98`) | `StageDrm::OnObjectHit` 800BA998 | r3 | 0x1103, 0x1100, 0x1102, 0x1107, 0x1105 | r3 = GetType of the hitting object: the Drum stage object's reaction to 0x1103, 0x1100, 0x1102, 0x1107, 0x1105 |
| `800BD560` | `StageItemDrop::Update` 800BD348 | r3 | 0x100F | r3 = GetType: every live item but Gaimon 0x100F counts against the drop limit |
| `800C5B20` | `StageObj::UpdatePickupItem` 800C5AF8 | r3 | -0x1010 | r3 = the record type (obj +0x10 +8): the pick-up update switch subi 0x1010 / cmplwi 0x13 (table 0x8033DBA0: glow, blink, the touch attack restart) |
| `800C5D5C` | `StageObj::InitPickupItemTimer` 800C5D34 | r3 | -0x1010 | r3 = the record type: the life timer switch subi 0x1010 / cmplwi 0x13 (table 0x8033DBF0; 14.98 s at 0x803FA780) |
| `800C5F54` (`800C6348`) | `StageObj::SpawnContents` 800C5EF4 | r26 | 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A | r26 = the container's type argument (GetType / record +8 from Break 800CE8D8, UpdateThrownContainer 800C6A08, ResolveInteraction 800F7AAC / 800F7D50): box 0x1007 / barrel 0x1000 use history B and list B, the chest 0x101A history A and list C; a based container acts as its base |
| `800C6514` (`800C6534`) | `StageObj::PeekPreviousContents` 800C650C | r3 | 0x1007, 0x1000, 0x101A | r3 = the container's type (GetType at 800F7A6C): history B (0x1000, 0x1007) or A (0x101A) |
| `800C67BC` (`800C6840`) | `StageObj::PickWeightedDrop` 800C6728 | r3 | -0x1005, -0x1000 | r3 = the candidate pair's type (lwz 0x0): the CanSpawn switch subi 0x1005 / cmplwi 0x21 (table 0x8033DCDC, 800C67BC) and with flag 0x20 the whitelist switch subi 0x1000 / cmplwi 0x26 (table 0x8033DC40, 800C683C); any other type weighs 0 |
| `800C8094` (`800C811C`) | `StageObj::SetupThrowHits` 800C7FF4 | r0 | 0x1022, 0x1022 | r0 = the record type: the blade 0x1022's throw hits |
| `800C8468` (`800C85A8`) | `StageObj::Release` 800C81BC | r0 | 0x1022, 0x1022, 0x1022 | r0 = the record type: the blade 0x1022's release (three tests) |
| `800C8B44` | `StageObj::OnCarryRequest` 800C8B00 | r0 | 0x100F | r0 = the carrier's record type: Gaimon 0x100F |
| `800C8BD8` (`800C8C30`) | `StageObj::OnCarryQuery` 800C8B88 | r0 | 0x100F, 0x100F | r0 = the carrier's record type: Gaimon 0x100F (two tests) |
| `800CE804` | `StageObj::Break` 800CE658 | r0 | 0x101A | r0 = the record type: the chest 0x101A break |
| `800CED80` (`800CED8C`) | `StageObj::DrawBlobShadow` 800CECF8 | r0 | 0x1021, 0x101F | r0 = the record type: no blob shadow for the bat 0x1021 and the coin 0x101F |
| `800D1780` (`800D1EEC`) | `StageObj::Setup` 800D1330 | r0 | 0x1106, 0x1019, 0x100F, 0x100C, 0x1007, 0x1005, 0x1014, 0x1011, 0x1026, 0x1023, 0x1021, 0x1025, 0x1105 | r0 = the record type: the spore cloud 0x1106 (800D1780); the tree 800D1E5C-800D1EE8 (hit +0x164 |= 0x200 and event 0xD for 0x1005, 0x1006, 0x100C, 0x100F, 0x1011, 0x1014, 0x1019, 0x1021-0x1024, 0x1026, 0x1105; its 0x2025 compare needs no row) |
| `800D1FB4` (`800D264C`) | `StageObj::Create` 800D1F70 | r0 | 0x1023, 0x1108, 0x1108 | r0 = the desc type (desc +0): 0x1023 becomes 0x1017 in battle types 0xB / 0x11 (Rumble Battle, 800D1FB4), 0x1108 takes desc +0x80 (800D22A4); the record type, category 7: 0x1108 asks IsTinyObj (800D2648) |
| `800D8238` (`800D8254`) | `StageObjArpHanger::OnHit` 800D818C | r3 | 0x1103, 0x1006, 0x121D | r3 = GetType of the hitting object: the Arlong Park hanger reacts to 0x1103, 0x1006, 0x121D |
| `800E19C0` (`800E19E8`) | `StageObjBrtSwing::OnHit` 800E1910 | r3 | 0x1103, 0x1006, 0x1210, 0x120F | r3 = GetType of the hitting object: the Baratie swing reacts to 0x1103, 0x1006, 0x1210, 0x120F |
| `800EED30` | `StageObjFsmACow::OnHit` 800EEBC8 | r3 | 0x1105 | r3 = GetType of the hitting object: the cow reacts to the bee swarm 0x1105 |
| `800F086C` | `StageObjFsmSignaller::OnContact` 800F07E0 | r3 | 0x100F | r3 = GetType of the other object: Gaimon 0x100F |
| `800F22F8` | `StageObjFsmGrasses::OnSphereTouched` 800F2260 | r3 | 0x1105 | r3 = GetType of the other object: the bee swarm 0x1105 |
| `800F2410` | `StageObjFsmGrasses::OnSphereTouched` 800F2260 | r0 | 0x1103 | r0 = the other object's record type: the bomb blast 0x1103 |
| `800F2758` | `StageObjFsmGrasses::OnSphereStruck` 800F26C8 | r3 | 0x1105 | r3 = GetType of the other object: the bee swarm 0x1105 |
| `800F3DA0` | `StageObjFsmSpinner::OnContact` 800F3C0C | r3 | 0x1105 | r3 = GetType of the other object: the bee swarm 0x1105 |
| `800F7368` (`800F7374`) | `StageObjHit::OnDamageContact` 800F70F4 | r3 | 0x1107, 0x1105 | r3 = GetType of the other object: the fire patch 0x1107 and the bee swarm 0x1105 |
| `800F7A74` (`800F8180`) | `StageObjHit::ResolveInteraction` 800F7834 | r3 | 0x1013, 0x1010, 0x1019, 0x1016, 0x1022, 0x1019, 0x1022 | r3 = PeekPreviousContents(GetType(container)) (800F7A74-800F7A94: the queued content 0x1010, 0x1013, 0x1016-0x1018), then GetType of the other object: the blade 0x1022 and the toadstool 0x1019 (800F7F58 / 800F7F64, 800F817C) |
| `800F8378` (`800F8410`) | `StageObjHit::IsDamageIgnoredByStage` 800F8280 | r3 | 0x120F, 0x1201, 0x121E | r3 = GetType of the hit object: stage effect types 0x1201-0x120E (stage 2) and 0x121E (stage 0xB) |
| `800F8570` (`800F857C`) | `StageObjHit::IsAttackIgnoredByStage` 800F849C | r3 | 0x120F, 0x1201 | r3 = GetType: stage effect types 0x1201-0x120E |
| `800F8E5C` (`800F8ECC`) | `StageObjBbladeAB::OnContact` 800F8DC8 | r3 | 0x1107, 0x1014, 0x1006, 0x1103, 0x1107 | r3 = GetType of the other object (the blade's contact): 0x1107, 0x1014, 0x1006, 0x1103 |
| `800F9694` (`800F96A4`) | `StageObjBomblet::OnHit` 800F95E8 | r3 | 0x1103, 0x1006 | r3 = GetType of the other object: 0x1103, 0x1006 |
| `800F98A8` (`800F98B8`) | `StageObjBomblet::OnContact` 800F97FC | r3 | 0x1103, 0x1006 | r3 = GetType of the other object: 0x1103, 0x1006 |
| `800FA4A4` (`800FA4F0`) | `StageObjMine::OnContact` 800FA394 | r3 | 0x1102, 0x1011, 0x1006, 0x1100, 0x1107, 0x1104, 0x1109 | r3 = GetType of the other object (the oil puddle): 0x1102, 0x1011, 0x1006, 0x1100, 0x1107, 0x1104, 0x1109 |
| `800FA704` (`800FA750`) | `StageObjMine::OnHit` 800FA5F4 | r3 | 0x1102, 0x1011, 0x1006, 0x1100, 0x1107, 0x1104, 0x1109 | r3 = GetType of the other object (the oil puddle): the same seven ids |
| `800FAA28` | `StageObjShortBlast::Init` 800FAA08 | r3 | 0x1104 | r3 = GetType: the bomb blast 0x1104 (the broken bomb's second row) |
| `800FDA04` | `StageObjCapsule::OnEvent9` 800FD93C | r3 | -0x1006 | r3 = GetType of the other object: switch subi 0x1006 (the capsule / item 0x100C family) |
| `800FDBC4` | `StageObjCapsule::OnEvent14` 800FDB04 | r3 | -0x1006 | r3 = GetType of the other object: switch subi 0x1006 |
| `800FDD88` (`800FDF44`) | `StageObjCapsule::OnHit` 800FDCC0 | r3 | -0x1006, -0x1006 | r3 = GetType of the other object: two switches subi 0x1006 |
| `800FE090` | `StageObjCapsule::Update` 800FE03C | r3 | 0x100F | r3 = GetType: Gaimon 0x100F |
| `800FE454` | `StageObjCapsule::Wrap` 800FE3B4 | r3 | -0x1006 | r3 = GetType of the other object: switch subi 0x1006 |
| `800FE510` | `StageItem100c::HasFlag8` 800FE4F8 | r3 | 0x100C | r3 = GetType: 0x100C |
| `80101DA4` | `StageObjBall::IsBallContactIgnored` 80101D70 | r3 | 0x100F | r3 = GetType of the other object: Gaimon 0x100F |
| `80102A68` (`80102AD8`) | `StageObjBlast::OnOtherContact` 801029DC | r3 | 0x1107, 0x1014, 0x1006, 0x1103, 0x1107 | r3 = GetType of the other object (the blast): 0x1107, 0x1014, 0x1006, 0x1103 |
| `80102BC8` (`80102C38`) | `StageObjBlast::OnOtherHit` 80102B3C | r3 | 0x1107, 0x1014, 0x1006, 0x1103, 0x1107 | r3 = GetType of the other object (the blast): 0x1107, 0x1014, 0x1006, 0x1103 |
| `80102D44` (`80102DB8`) | `StageObjClusterBomb::OnContact` 80102C9C | r3 | 0x1107, 0x1014, 0x1006, 0x1103, 0x1107 | r3 = GetType of the other object (the brazier): 0x1107, 0x1014, 0x1006, 0x1103 |
| `80102F3C` (`80102FB0`) | `StageObjClusterBomb::OnHit` 80102E70 | r3 | 0x1107, 0x1014, 0x1006, 0x1103, 0x1107 | r3 = GetType of the other object (the brazier): 0x1107, 0x1014, 0x1006, 0x1103 |
| `801038BC` (`80103908`) | `StageObjMineLauncher::OnContact` 801037B4 | r3 | 0x1102, 0x1011, 0x1006, 0x1100, 0x1107, 0x1104, 0x1109 | r3 = GetType of the other object (the oil jar): the seven ids of the puddle |
| `80103B74` (`80103BC0`) | `StageObjMineLauncher::OnHit` 80103A38 | r3 | 0x1102, 0x1011, 0x1006, 0x1100, 0x1107, 0x1104, 0x1109 | r3 = GetType of the other object (the oil jar): the seven ids of the puddle |
| `80103EB8` (`80103EC8`) | `StageObjCoin::GetValue` 80103E84 | r3 | 0x1020, 0x101F | r3 = GetType: +5 coin 0x1020, +1 coin 0x101F |
| `801050C8` (`801050D8`) | `StageObjCoin::SpawnBurst` 80104D18 | r3 | 0x1020, 0x101F | r3 = GetType of the spawned coin: 0x1020, 0x101F |
| `8010C26C` | `StageObjMxm::ReleaseGondolaCargo` 8010C1C8 | r3 | -0x1006 | r3 = the cargo type (gondola work +0xA4): switch subi 0x1006 / cmplwi 0x1E (Maxim stage) |
| `8010C508` | `StageObjMxm::LoadGondolaCargo` 8010C370 | r3 | -0x1000 | r3 = the cargo record type (lwz 0x8(r29)): switch subi 0x1000 / cmplwi 0x24 (desc flags of the cargo) |
| `8010C558` | `StageObjMxm::LoadGondolaCargo` 8010C370 | r4 | -0x1006 | r4 = the cargo record type: switch subi 0x1006 / cmplwi 0x1E (the cargo's loop effect) |
| `8010C90C` | `StageObjMxm::UpdateGondola` 8010C5D0 | r3 | -0x1010 | r3 = the cargo type (work +0xA4): switch subi 0x1010 / cmplwi 0x13 |
| `8010CE44` (`8010D04C`) | `StageObjMxm::ApplyImpactToGondolas` 8010CD14 | r3 | 0x102B, -0x1010 | r3 = GetType of the hitting object (0x102B, the gondola's container type) and of the partner (switch subi 0x1010 / cmplwi 0x13, 8010D048) |
| `80117748` (`80117770`) | `StageObj::GetCpuInterestValue` 80117728 | r3 | 0x1013, 0x100C, 0x1020, 0x101F | r3 = GetType: the object value of the meat 0x1013, 0x100C and the coins 0x1020 / 0x101F (skill gauge and the AI's interest) |
| `8011CBDC` | `Support::OnObjectEvent` 8011C7BC | r3 | 0x1021 | r3 = GetType(owner) of the hit on a support: the bat 0x1021 |
| `801D4B64` | `StageObj::IsType102bOrSpecial` 801D4B44 | r3 | 0x102B | r3 = GetType: 0x102B |
| `801E239C` | `SubGameSnake::OnContactSwallow` 801E2310 | r3 | 0x1006 | r3 = GetType of the swallowed object: the bomb 0x1006 (Snake Battle, phase 8) |

Kept (census lines, `kept = "..."`, checked and never rewritten):

| At (span end) | Function | Reg | Immediates | Kept because |
|---|---|---|---|---|
| `800A68B8` (`800A6DA4`) | `BattleSound::GetSoundCategory` 800A6594 | r3 | 0x1039, 0x1030, 0x1032, 0x1284, 0x1203, 0x1185, 0x1183, 0x1282, 0x1205, 0x1099, 0x1097, 0x1094, 0x10A8 | BattleSound::GetSoundCategory 800A6610 compares a sound number (its argument), not an object type |
| `800C63EC` (`800C649C`) | `StageObj::RollContentsForType` 800C63B4 | r31 | 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A | RollContentsForType 800C63B4 is only called with the constants 0x1007 and 0x101A (TryAbsorbObject 8003D8D0 / 8003D9A0): never a based type |
| `800C6574` (`800C66B4`) | `StageObj::RollContents` 800C656C | r3 | 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A, 0x1007, 0x1000, 0x101A | RollContents 800C656C is only called with the constants 0x1000 and 0x101A (StageItemDrop::Update 800BD394 / 800BD3A0): never a based type |
| `80115AFC` (`80115B0C`) | `StageObjSky::BreakBallContents` 80115A68 | r0 | 0x1103, 0x1100 | a random entry of the constant list 0x80304A80 (copied to the stack at 80115A94): never a based type |
| `801262B8` | `StageObjType::RebaseResourceIndices` 8012629C | r0 | 0x1000 | the resource bank (type < 0x1000 stage bank): every type 0x1000-0x1FFF takes the item bank, based or not, and the record keeps its own model keys |
| `8012AAA4` | `StageUnpac::UnpackStageEffectAnime` 8012AA68 | r0 | 0x1000 | the resource bank of a stage-pack entry (type < 0x1000 stage bank): the same outcome for every type 0x1000-0x1FFF, and the entry is the item's own |
| `8012AE7C` | `StageUnpac::UnpackStageAnime` 8012ADF4 | r0 | 0x1000 | the resource bank of a stage-pack entry (type < 0x1000 stage bank): the same outcome for every type 0x1000-0x1FFF, and the entry is the item's own |
| `8012B03C` | `StageUnpac::UnpackStageModel` 8012AFB4 | r0 | 0x1000 | the resource bank of a stage-pack entry (type < 0x1000 stage bank): the same outcome for every type 0x1000-0x1FFF, and the entry is the item's own |
| `801BE64C` | `KSCharSelect::StateUnlockTrainingCpu` 801BE55C | r30 | 0x1194 | a frame count of the unlock animation, not a type |
| `801FAFF0` | `Reset::SpinStage` 801FAFE4 | r7 | 0x1124 | a byte length (subf r7,r5,r6), not a type |
| `801FFFE8` | `CategorizeError` 801FFF5C | r0 | 0x1100 | an SDK DVD error code (addis r0,r4,-3), not a type |
| `802001A8` | `cbForStateGettingError` 80200010 | r0 | 0x1100 | an SDK DVD error code (addis r0,r3,-3), not a type |
| `8021A730` (`8021A744`) | `0x8021a554` 8021A554 | r3 | 0x1000, 0x1100, 0x1200 | an SDK exception vector number (0x1000 / 0x1100 / 0x1200), not a type |
| `8025C660` | `SFX_MakeCnvInf` 8025C5A0 | r0 | 0x1001 | a CRI Sofdec value, not a type |
| `8025CA94` | `sfxcnv_ExecCnvFrmByCbFunc` 8025C9E8 | r26 | 0x1001 | a CRI Sofdec value, not a type |
| `8029E2FC` | `ADXB_DecodeHeaderAiff` 8029E2F4 | r5 | 0x1000 | a CRI ADX header value, not a type |
| `802B6D54` | `gcrna_ExecHndl` 802B6A34 | r0 | 0x1000 | a CRI audio value, not a type |
| `802E051C` | `PtcParticle::Spawn` 802E0050 | r0 | 0x1000 | particle flag bits (rlwinm 0x3000), not a type |

### Step 9: extended supports in battle

Goal: a support with its own id, type and `.spd` is called in a Versus battle and its attacks apply their statuses.

- `mods/support_content.{h,cpp}`: `supports/<name>/support.toml` (`base`, `code`, `files` = a whole
  `support/<code>.pac` or `{ from = "vanilla:<code>", edits = "<file>.pack.toml" }` with the `.spd` built by
  `tools/spd.mjs`), the registry `type` from 0x203F (L11), rows of `support.object_type` and the relocated support
  table (canonical code `s<id>`), the composed pack under that code; a fighter's `supports` (phase 6 I13) may name it.
- TQ2: the `object_type` flag table (one bit per type id, 8 KB, filled before the first guest instruction) and the
  rewrite of the eight R10e `support_actor` trees (17.8 item 24 kept them as code); check-tables proves them.
- Test entry: `p1support=<mod>:<name>` / `p2support=` string ids; `OPGA_TEST_FORCE` `support:p<n>`:
  `CharaScene::SpawnSupportActor` `80041A3C` as the Den Den Mushi calls it (RQ9a: its arguments, from
  `ApplyItemEffect` case 0x1023).
- Fixture `support-add`: `support-add:hotpearl` base `vanilla:prl` (Pearl), its `.spd` with attack record 0's hit type
  3 (spin) instead of 1, built by `tools/spd.mjs` into the fixture's derived pack.
- Checks (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, both probes):
  - game `support-add`: `p1support=support-add:hotpearl`, `support:p1@frames=60;ko:p2@frames=900`: `create: type
    0x203F`, the support's update runs (the `support_actor` flag: no "not a support" path, probe counts its update
    calls), the file log reads `support/s40.pac`; when its hit lands, P2 status 2 set (spin);
  - game `support-identity` (identity): `p1support=0x1D` (Pearl) with the same force, with `support-add` loaded and
    without: equal lines;
  - `chara-base`, `chara-files` (supports of fighters), `stage-base`.
- Fast tier with translate; game cases `support-add`, `support-identity`, `chara-base`, `chara-files`, `stage-base`.

As built (2027-01-02, branch `mod-p9-s9`; `runtime/{include,src}/mods/support_content.*` (new), `runtime/tests/support_tests.cpp`
(`opga_support_tests`, new), the translator's `TablesWords` / `TablesRewrites` / `TablesLayout`, `tables::Words::bitTables`,
`ApfStageFile::supportType` in `mods/archive_compose.*`, `hle/storage/dvd.cpp`, `mods/boot.*`, `mods/test_forces.*`,
`mods/test_entry.cpp`, `mods/item_probe.cpp` and its `sites.toml` row, fixture `runtime/tests/mods/support-add`, the game
cases `support-add` and `support-identity` of `tools/mods-check.mjs`):

- **Content.** `content/supports/<name>/support.toml` `[support]` `base` (required; `vanilla:kjg` is refused: its second
  body's type is the constant 0x2001 at 80125C20; a support without a base is refused too), `code` (report only),
  `files` = a whole pack, or `{ from = "vanilla:<code>" | "<pack>", edits = "<file>.pack.toml" }`; without `files` a plain
  copy of the base's pack. A bad `files` is an error and leaves the plain copy. `registry.cpp` no longer warns on `code`
  / `files` of a support, and a fighter's `supports` (phase 6 I13) may name an extended support (the message is now
  "is no entry of the support registry").
- **Object type and code.** The type is a function of the id, **0x203F + (id - 0x40)** (`supports::ObjectType`; no
  ids.toml row: the support ids are stable there, so the types are), the canonical code `s<id>` ("s40"). `WriteRows`
  (after FillCopies, whose searched record for the id is the base's {id, type}) writes the code into the support.entry
  row (+0, four bytes) and the type into word 1 of the support.object_type record; `ConfirmFiles` (DVDInit) writes the
  base's code and type back when the pack was not composed, so the support then plays as its base with the base's pack.
  The .spd keeps its base's header +0x02 (0x1D for Pearl): GetResourceId, GetModelIndex, GetMotionIndex and
  SpawnActionObject see the base.
- **The pack.** `supports::ArchiveFiles` gives the composition `support/s40.pac` (an `ApfStageFile` with `supportType`
  0x203F) in the mod's layer after its fighter and costume files; `archive_compose.cpp` applies the edits and then
  rewrites key word 3 of every file node whose key 3 is a vanilla support type 0x2000-0x203B (a whole pack is rebuilt for
  it; a pack with no such entry is refused). `support/prl.pac`'s 11 entries all carry 0x201D, so the derived pack has 12
  operations (the replace and the 11 retypes).
- **support_actor (TQ2).** The eight R10e trees are rewritten (check-tables: 180 quirk rows rewritten, 13 kept, was 172 /
  21): a `tree` row of key `object_type` gets a **bit table** (`TablesWords.BitTables`, 0x2000 bytes after the mask
  tables, bit id & 7 of byte id >> 3; `kOpgaBitTables` in the generated layout, `tables::Words::bitTables`), and
  `TableCodePlan.PlanBitTree` proves the span: compares of r3, branches, the getter's second call (the `bl` right before
  the span, `GetObjType` 800C9260) and its one-instruction argument (`mr r3,rX`); the exits of the vanilla ids and of
  the ids around them (0x1F00-0x213B) through `GuestProofs.Run` with the getter reload; the CR fields dead at both exits.
  Both compares of a block read `s = bit ? 0x2000 : 0x1F00` (ids from 0x10000 as they are). The table lies at
  0x819145A0, after step 8's object_type remap table 0x818F45A0-0x819145A0 (the words 0x818EECC0-0x819165A0, +0x278E0;
  P226: on the step 9 branch alone, without the remap table, it was 0x818F45A0 and the words ended at 0x818F65A0).
  `supports::FillActorFlags` writes it after WriteWords, with or
  without mods: tables.toml's 60 vanilla types and `ObjectType` of every support entry (`[mods] bit tables:
  object_type.support_actor at 0x819145A0: 60 vanilla type(s), 1 extended support type(s)`).
- **Test entry.** `p1support=` / `p2support=` take string ids of the support registry; `support:p<n>` lives in
  `mods/test_forces.cpp` with the other phase 9 actions (not in `test_entry.cpp`). RQ9a (Ghidra, read from code): the
  Den Den Mushi's case 0x1023 of `ApplyItemEffect` calls `PlayVoice` 80097834, then, when fighter +0x6450 is 0,
  `SpawnSupportActor`(fighter, 0) (8003C37C) and `UpdateSupportCameraMode`(fighter) (8003C384), else
  `Support::RecallAll` 80119A34 (code: 8003C35C-8003C384); `SpawnSupportActor` 80041A3C(fighter, manual) calls `Support::Spawn`(fighter +0x14 the
  support id, +8 the player, fighter +0x280, its position, an offset through the matrix +0x3A0, its rotation) and keeps
  the result at +0x6450, a **handle, not the StageObj** (the object of the run was created separately, type 0x203F).
  The force makes the two calls (no voice, no sound) and is skipped while +0x6450 is set.
- **Probe.** The item probe wraps `Support::Update` **8011DA6C** (the function entry; entities/support-data's 8011DAD4 is
  its class dispatch inside it): `support: object ... type 0x203F first update (spd ... id 0x1D) at 60` and `support
  updates at <frame>: 0x203F <calls>`. The create line of an object whose hit row is an allocated hit type with attack
  records (`Support::SpawnActionObject` 8011BDAC: `StageObjHitType::Create`, `SetExtraData`(info, spd +0x196C + attack
  index x 0x50, 1) 800F5B78 (+0x18 records, +0x14 count, word 1 |= 0x1000), `StageObjDesc::SetField88`, then
  `StageObj::Create`) names the first record's hit type, so the case checks the .spd's hit type on every object the
  support throws, hit or not.
- **Seen in the runs** (versus:p1=0,p2=0,p2cpu=1,stage=0xA, P1 at x 3, P2 at x -3): hotpearl's object type 0x203F
  category 6 is created at fight frame 60 and `Support::Update` runs once a frame (61 calls by 120, 241 by 300, 541 by
  600), so the rewritten blocks take it as a support; Pearl stands at x 2 and throws bursts of six objects of type 0x1108
  (category 7, `vanilla:hazard_1108`) two frames apart every about 126 frames (303-313, 430-440, 556-566 ...), whose hit
  rows are allocated hit types, not rows of `item.hit_types`, each with one attack record of hotpearl.spd: hit type
  **0x3** (30 objects in the last run, the first at 251); when the CPU P2 walks into them P2 gets status 2 for 300 frames
  (spin) and never status 0; with `p1support=0x1D` (Pearl, type 0x201D) the objects carry hit type 0x1 and P2 burns
  (status 0, 300 frames) with or without `support-add`. The file log names `[mods] oga2.apf:/support/s40.pac from support-add`; the composed pack is 98,071
  bytes (prl.pac 90,199 plus the stored .spd). Not deterministic between runs: the CPU's moves, Pearl's random
  transitions (condition 2), the order of the two item drops at frame 1, a Den Den Mushi from a box calling its
  toucher's support, the CPU P2 calling its own support (0x12, type 0x2012); an update count can be one frame apart
  (a hit stop); in 3 of 7 support-add runs the CPU P2 did not reach the fire within 1800 frames. So the cases check the
  hit type on the attack records of every object the called support throws (the records inside its copy's +0x196C
  list), require P2's statuses to be only 2 (hotpearl) or only 0 (Pearl), and `support-add` runs once more when P2 was not
  hit (a miss after that is a note, not a failure); `support-identity` compares the support lines (the create line and
  first update at 60, the anchor's words and copies, the fighter lines at 1) exactly and the update counts at 120 within
  5.
- **P240: both cases run with both fighters idle on Eden Rock day** (`versus:p1=0,p2=0,p2cpu=0,stage=0xC`,
  `ko:p2@frames=900`): Pearl's and hotpearl's fire reach the idle P2 in every run seen (the first spawned object at 303,
  P2's status at 467, 48 objects of type 0x1108), so `support-add` has no second run and requires P2 spun (status 2),
  and `support-identity` requires P2 to burn as often in both runs, the first burn within 5 frames. Pearl's transitions
  are condition 2 (`rand()` against a threshold), and `rand`'s state at the fight depends on the loading before it: in
  one run under load the mod run of `support-identity` threw every burst from where Pearl appeared and P2 never burned
  (seen). The new force `seed:<n>` (`mods/test_forces.cpp`) calls MSL `srand` 80226D4C (`stw r3,-0x7918(r13)`;
  `rand` 80226D54: `next = next * 0x41C64E6D + 0x3039`, returns `(next >> 16) & 0x7FFF`, read from main.dol), and both
  cases start with `seed:1@frames=1`.
- **P240 rework (verifier FAIL at 006a6e1: support-identity 3/5 under load).** The seed does not make the bursts
  repeat: the motion phases still drift under load. Seen: both fighters' long idle motion (fighter +0x22C bit 4) at 346
  in one run and 364 in another, and Pearl's first burst at 303 in one run and 304 (from the positions of the later
  bursts) in another, with 241 `Support::Update` calls by 300 in both; after that the bursts reach P2 in some runs only.
  Read in Ghidra (opga, read-only): bit 4 is set and cleared only in `CharaAction::StandMain` 80030C78 (800311D4 /
  800312C8: 300 counted idle frames at fighter +0x68F4, then the wait motion's next loop, motion 2 and voice 0x10);
  the motion step `LibObj::GetFrameStep` 802C74F4 is the constant 1.0 (0x803F8548), but `Main::RunGameLoop` 8007F1C0
  runs one extra update tick before the draw when `VideoSys::GetRetraceDelta` 8025A0A4 (retraces since the last swap,
  0x803A9580, written by `VideoSys::SwapBuffers` 80259B88 from `VIGetRetraceCount`) is above 1, and draw-side time
  (0x8036340C, milliseconds times `Main::GetFrameStepCount` 8007F688) feeds effects and particles. ^[inferred: the drift
  comes from that wall-clock path: the catch-up tick or something timed per draw, not from rand; not traced further]. So
  the cases no longer count random hits:
  - New force `contact:p<n>` (`mods/test_forces.cpp`): the next object a support spawns (an allocated hit type with attack
    records) is placed on fighter n's body through the item spawning's create observers (`item_appear::AddCreateObserver`,
    was one observer): the Hit `*(obj +0x194) +0x10` +0x178 and obj +0xE0 (Ghidra: `StageObj::Update` 800CF630 copies the
    Hit's position to obj +0x104 on each update, except while obj +0 mask 0x20000 is set or on the
    `StageObjMotion::UpdateFlaggedBody` path, and back into +0xE0 only when obj +0x24 & 0x8000000; obj +0 mask 0x2 with
    mask 0x1 clear pushes +0xE0 into the Hit once through `SetBodyTransform` / `Hit::WarpTo`, zeroing the velocity, and is
    then cleared (P254); `Support::SpawnActionObject` writes no position after `Create`; the flight velocity from
    `StageObj::InitFlightMotion` 800C52C4 stays). Both cases use
    `contact:p2@frames=300`: the first object of the burst at 303 hits P2 at 305 (spun by hotpearl, burned by Pearl).
  - The item probe prints `support rows:` (FNV-1a of support.entry rows 0-0x35, of the records the searches of
    support.object_type and support.enemy_health find for each vanilla id, of the support_actor bit table's set types
    without 0x203F-0x20FE) and `support row: P<n> ...` (code, group, flags, type, enemy health, support_actor bit).
  - `support-add`: every spawned object hit type 3 (the hit row), the placed object spins P2 within 5 frames, never
    burning, the support row 0x40 `s40` / 0x203F with its bit.
  - `support-identity`: equal row lines, the same support and fighter lines through the first burst (in order; object
    addresses and positions masked, frames within 3; the +0x22C bit-4 lines left out), the same make-up of the first three
    bursts (type, category, hit type, attack record; starts within 5), the contact burns P2 as many frames after the
    placed object's creation in both runs, only status 0.
  - Scratch defects (uncommitted, reverted, rebuilt): the registration also writing 0x80000000 into Pearl's support.entry
    flag word -> support-identity FAIL (`vanilla support rows differ`: support.entry 0x467A8944 / 0xC9F571C4; both runs
    ran to the KO, bursts and lines equal); Pearl's support_actor bit cleared -> support-identity FAIL (`support_actor 0`
    in both runs; Pearl still updated once a frame and threw the same bursts: seen); the pack edits dropped
    (`file.edits` empty) -> support-add FAIL (hit 0x1 on every object, the placed object burned P2 at 305, no
    `s40.pac composed (12 operation(s))` line).
  - Checks (worktree `programs/Recomp-verify`, branch `mod-p240b` from 3c56f5b): translate 21 s, build 67 s (first) /
    23 s; headless, no retries, one case at a time: support-identity 5/5 (84, 114 s idle; 149, 125, 112 s with a CPU
    burn of 24 workers), support-add 5/5 (42, 41 s idle; 47, 56, 49 s with the burn); in every run the placed object was
    created at 303 (304 in one loaded identity run, whose bursts came at 304 / 430 / 556 against 303 / 429 / 555) and
    P2's status came two frames later; check-tables 571 ok (1.1 s), check-sites 431/431 (0.9 s), ctest `^opga_` 57/57
    (6.1 s), `mods-check` headless 51/51 (11 s), m1 gate FINISHED (1.0 s). The last edit after the runs was a comment
    (`tables: vanilla` on the probe's DOL fallbacks, for check-tables).
- **For later.** The widened `CommandList DrawRow` bound 80162A58 (0x36 -> 0x41) lets the chart ask for icon 0x40 +
  0x86 = 0xC6, which `cmpwi 0xBD` at 80162A3C turns into 0xBC (step 16's `support.icon`). P223: the select names at group 5
  index 0x85 + id reach the chara pages' faces 0xD5-0xF4 from id 0x50; step 9 hands out 0x40 first, so a mod's first 16
  supports stay below it. Step 16 decides the rest.
- **Checks** (this worktree, `programs/Recomp-p5`): translate 7.8 s / 7.6 s (the wrap and the rewritten trees; again
  after a tables.toml comment), build 95 s (first) / 12-18 s, check-tables 482/482 (1.0 s), check-sites 382/382 (0.9 s),
  m1 gate FINISHED (0.9 s), ctest `^opga_` 52/52 (4.5 s, `opga_support_tests` new), `dotnet test` 922/922 (4.7 s),
  `mods-check` headless 49/49 (9.1 s); game cases `support-add` (57.5 s, one run: P2 spun at 941), `support-identity`
  (113 s, two runs), `chara-base` (72.7 s), `chara-files` (54.2 s), `stage-base` (77.5 s; these three on the build
  before the item probe's last two lines, which only an armed item probe prints). Not run (speed rule): the phase tier,
  guard, `table-registry`, `force-item` (its create lines gained the attacks text only for allocated hit types).

### Step 10: status behaviour: speed, input, contact, environment, cleanse, AI

Goal: the behaviour fields of 12.8 item 3 that are not the tick.

- `mods/status_behaviour.{h,cpp}` and the points in `mods/points/status.cpp`:
  - `status.speed` (filter on a new wrap of `GetMoveSpeedRate` `8002FE40`: the product of the active extended
    statuses' and item effects' `speed`, then the filter);
  - `status.input` (phased filter on `CharaAction::RemapInput` `8003487C`: `input = { rotate = true }` uses the game's
    rotation angle fighter +0x6060 chosen at set time, `shuffle = true` the table +0x6064-+0x6070; RQ10a: whether
    setting the mirror bit 4 / 0x80 alone makes the base body do it, in which case the field is the mirror bit);
  - `status.contact` (phased filter, a runtime-tier handler of `battle.hit_result` `800543A0`: `contact = true` passes
    the status on by a melee hit of classes 9 / 10 and clears it on the attacker, as burning);
  - `status.environment` (filter on `UpdatePreAction` `80034E4C`, after the base body: `ends_on = ["water"]` with
    `Stage::HasWater` / `GetWaterHeight`, RQ10b: their addresses);
  - `status.cleanse` (list, on `status.fx_after`: while fighter +0x64D8 is not 0, the vanilla list 1, 6, 2, 0xE, 0xF,
    0x10 plus the statuses with `cleansed = true`);
  - the AI (`ai = { mirror = <bits> }`, ORed into +0x228 / +0x22C on `status.fx_after`; `AiStatus::Update` `800073B4`
    copies them to the CPU; the bits also drive the game's own readers, so the field documents them as "acts as").
- Fixture `status-add` gains `status-add:dizzy_spin` (`input = { rotate = true }`), `status-add:spark` (`contact =
  true`) and `status-add:spin_ai` (`ai = { mirror = 4 }`, duration 300).
- Checks (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, status probe, `OPGA_TEST_FIGHTER_PROBE`, `OPGA_PAD_SCRIPT` holding
  RIGHT for P1):
  - game `status-speed`: `status:status-add:slow:p1@frames=60`: P1's x distance over 120 frames of RIGHT is 0.5 +-
    0.05 of the distance in the same run without the status (frames 300-420 after it ended);
  - game `status-input`: `status:status-add:dizzy_spin:p1@frames=60`: while it is on, RIGHT does not move P1 right
    (rotated by -90, +90 or 180 degrees), after it ends it does;
  - game `status-ai`: `p2cpu=4`, `status:status-add:spin_ai:p2@frames=60` (`ai.mirror = 4`): the AI block +0xF0
    carries bit 4 (chara probe AI lines) and the CPU's mash flag +0x140 toggles;
  - game `status-behaviour-identity` (identity): `item_effect:2:p1@frames=60` with the same pad script, with the
    fixture and without: equal positions;
  - unit tests for contact, water and cleanse (no direct entry reaches water or Chopper's cleanse without a menu
    route; listed in "Uncertainties");
  - `ai-identity`, `battle`.
- Fast tier with translate; game cases `status-speed`, `status-input`, `status-ai`, `status-behaviour-identity`,
  `ai-identity`, `battle`.

As built (2027-01-02, branch `mod-p9-s10`, on the merge of steps 4 / 7 and 5):

- **Files.** `runtime/include/mods/status_behaviour.h`, `runtime/src/mods/status_behaviour.cpp` (the rules of the plan and
  the arithmetic over `tables::GuestMemory`; the unit test links it alone), `runtime/src/mods/status_behaviour_guest.cpp`
  (the wraps, handlers and probe lines); the five points in `mods/points/status.{h,cpp}` (C++ and script bindings);
  `mods/status_content.*` reads `input = { rotate, shuffle }`, `contact`, `cleansed`, `ai = { mirror, mirror_22c }`;
  `mods/item_effects.*` gain `status.fx_before` and `FxAfter::cleanseBefore` (fighter +0x64D8 when the game's code
  began); `mods/boot.cpp` (`status_behaviour::Attach()` after `item_effects::Attach()`, `status_behaviour::Plan` after
  `status_side::Plan`); two `[[site]]` rows (`GetMoveSpeedRate` 8002FE40, `RemapInput` 80034844) and
  `runtime:status-behaviour` in the users of `ResolveHitResult`; `opga_status_behaviour_tests`; the fixture
  `status-behaviour`; the game cases `status-speed`, `status-input`, `status-ai`, `status-behaviour-identity`.
- **A fixture of its own.** `dizzy_spin`, `spark` and `spin_ai` are in the new fixture `status-behaviour` (ids 0x20-0x22
  there), not in `status-add`: adding them to `status-add` would renumber nothing but would change the rows that
  `registries-status`, `registry-probe` and `status-side` assert (three statuses, the ids.toml section).
- **RemapInput begins at 80034844** (MAP.txt; 8003487C, the plan's and the vault's address, is inside it).
- **RQ10a (Ghidra opga, read-only).** `RemapInput(fighter, &x, &z, &buttons)` does nothing while fighter +0x24 & 1 (the
  CPU's mash frame); with +0x228 & 0x84 it turns (x, 0, z) by `RotY(+0x6060)`, with & 0x80 it maps the four face buttons
  through +0x6064-+0x6070. So the mirror bit alone makes the base body act, but with whatever angle +0x6060 holds: its only
  writers are in `CharaStateFx::Update` (status 2 8008398C, 0xE 80083A98 and the table 80083ABC-80083B84, 7 80084090), on
  the frame the status's particle is created, `(rand 80226D54 & 0x7FFF) % 3` into the floats 0x803F9CF8 / 9CFC / 9D00.
  The bits are set and cleared one by one (4: 80085398 / 800853BC; 0x80: 80083BB0 / 80083BEC) with no end path. So
  `input.rotate` is bit 4 plus the angle, written by the runtime on the first frame the status is on while no vanilla 2 /
  7 / 0xE is (a runtime counter picks -pi/2, +pi/2, pi in turn: the game's rand sequence stays untouched); `shuffle` is
  bit 0x80 plus a table built as the game builds it (8 swaps, the fixed order when the first three stay).
- **RQ10b.** `Stage::HasWater` 8005FE34() -> r3 and `Stage::GetWaterHeight` 8005FE00() -> f1 use the stage manager
  word at r13-0x77F0 only as a null check. The height comes from `StageTable::GetFloat08` 8012999C (`lwz r3,-0x7660(r13)`;
  `lfs f1,0x8(r3)`: the float at +8 of the record `StageTable::SetData` 80129AA8 stored, 0.0 without one). HasWater
  returns a bool, height != -10000.0 (0x803F98F4; 0 without the stage manager); GetWaterHeight returns 0.0 (0x803F98EC)
  without the stage manager. `UpdatePreAction` tests them at 80035060 / 8003506C with `Hit::GetPosition`
  8006C6C8(fighter +0x280) +4 as y (`fcmpo` 80035080) and clears burning at 80035094, steam
  `CreateParticle(fighter +0x2F40, 0x65, 0x3A)` 800350CC. The runtime asks the same three functions.
- **Where each field runs.** Speed: a runtime-tier handler of `GetMoveSpeedRate` (the product, then `status.speed`).
  Input: the mirror bits on `status.fx_after`; `status.input` is an adapter of its own site (linked only with a
  subscriber). Contact: the runtime-tier handler of `ResolveHitResult` (after the game's body and its `battle.hit_result`
  adapter): results 0, 1, 5, 6 with class 9 / 10 from a fighter to a fighter pass each active `contact` status
  (`CharaStatus::Set` with its duration on the defender, `Clear` on the attacker). Those four always reach the game's
  burning tail 80054994; results 2 and 3 reach it too when the hitter hit object's type (+8) is 6-8 and its +0x34 &
  0x800000 is clear (r27 = 0 at 80054574, the tail branch at 80054918; a type 5 hitter returns at 80054544 before any
  result). A fighter's hit object has type 1, so from a fighter only 0, 1, 5, 6 reach it, which is what the runtime
  passes. Water, cleanse and ai: on
  `status.fx_after` (inside `UpdatePreAction` at 80035A9C, after the game's water test), not a wrap of `UpdatePreAction`
  as the plan said, which saves a site; the bits added there come out on `status.fx_before`, so the game never meets a
  bit it did not set (as step 5's item-effect bits). Step 11 runs `item_effect.guard_break` in the same
  `ResolveHitResult` handler (`SetHitAround`, one handler per site).
- **Speed is a factor of the rate, not of the distance.** `speed` multiplies what `GetMoveSpeedRate` returns, as the
  game's own factors do (the shoes' 1.5, the shield's 0.8), after the game's clamp to 0.75-1.5. The game's facing and
  distance factors apply only when `BattleParam::GetFighterCount` 800599A0 answers 2 (8002FE70), both measured towards
  the other slot's fighter (`GetOriginPosition` 800974A4 of 1 - fighter +0x8): the angle off it x0.95 past 1.178 rad,
  x0.9 past 1.963 (both branches past 1.963, up to 2.749 and above it, load 0.9 from 0x803F9444), the distance x0.9
  within 2.0 and a ramp to 1.0 at 5.0; then x1.5, x0.8, x fighter +0x64C4 x +0x1FD0, the clamp. The distance does not
  follow the rate: `HitMove::IntegrateVelocity` 8006A4D8 drags the velocity and zeroes a small one. Seen (Luffy walking
  away from an idle P2 on arb_a, the game's rate 0.9 there): a factor 0.8 gave 0.55 of the distance, 0.6 gave 0.10, 0.5
  none. So `status-speed` checks the rate on every call (x 0.5 while the status is on) and that the slowed P1 covers
  less than half the distance; the plan's 0.5 +- 0.05 of the distance cannot hold for a rate factor.
- **The mash flag** (`status-ai`, seen): with AI +0xF0 bit 4 set the level 4 CPU's +0x140 went on 15 frames later (the
  game's 15 + rand % ((8 - level) x 6)) and stayed on until the bit went off: after the first on `AiStatus::Update`
  compares its counter with the off period +0x138 again (equal: on, counter 0), so its toggle branch is not reached. A
  fighting CPU's status outlived 300 frames (bit 4 61-424 in one run, 61-361 in another): hit stop, as step 5 saw.
  Ghidra agrees (P232): `AiStatus::Update` tests +0xF0 & 4 or & 0x80 (80007520-80007548); with neither it zeroes the
  counter +0x134, writes +0x138 = 0xF + rand % ((8 - level) x 6) and +0x140 = 0 (800075FC-8000762C); with either, a
  counter equal to +0x138 sets +0x140 = 1 and the counter to 0 (8000754C-80007590), a smaller one counts up. The toggle
  at 8000759C-800075B8 needs a counter above +0x138, and +0x138 is written only where the counter is zeroed, so it is
  never reached: the header's earlier "toggled at 80007520-800075B8" was wrong.
- **The cleanse counter** (Ghidra, P232): `CharaStateFx::Update`'s test of fighter +0x64D8 is a per-frame if, not a loop.
  On each frame the counter is non-zero (`beq` on 0 at 80082E30, so a negative counter clears too) the game clears 1, 6,
  2, 0xE, 0xF, 0x10 (80082FF4-80083030) and then counts the counter down by 1 only while it is above 0 (`ble` 8008303C,
  `subi` / `sth` 80083040-80083044). The runtime's list runs on the same frames (`cleanseBefore` != 0).
- **Seen in the runs** (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`): the keyboard reaches the game headless with
  `OPGA_PAD_ISOLATE=0`; KEY_A (the stick's left) moves P1 to +x on arb_a's camera (3.0 to 9.3, the wall, in 85 frames);
  the stick moves relative to the camera (`MoveByStick` 80040B38 turns it by `BattleCamera::GetViewYaw`). dizzy_spin
  wrote -1.5708 and P1's first 30 frames turned by 100.6 degrees against the run without it; bit 4 on 61-361. The idle
  P2 jumped by itself at 385 in one run and not in the other (no mod involved), so the identity case compares P1.
- **Checks** (this worktree): translate 9.6 s (two new wraps); build 27-35 s; check-tables 482/482 (1.3 s); check-sites
  396/396 (0.9 s); m1 gate FINISHED (1.0 s); `ctest -R '^opga_'` 54/54 (5.3 s, `opga_status_behaviour_tests` new, 0.12 s:
  contact, water and cleanse have no direct entry); `mods-check` headless 49/49 (12.0 s); the merge confirmed with
  `status-side` (84.1 s) and `effect-side` (78.7 s); game `status-speed` 70.0 s (its first run failed on the plan's
  distance ratio, see above), `status-input` 67.5 s (the first form, "left after the status", failed: the camera had
  turned), `status-ai` 35.1 s (the first form expected toggles and a 361 end), `status-behaviour-identity` 68.9 s (the
  first form compared P2 too), `ai-identity` 73.6 s, `battle` 72.8 s. No `dotnet test`, no windowed run.

### Step 11: item-effect filters

Goal: the A.10 `item_effect.*` rows for what `acts_as` cannot say.

- `mods/points/item_effect.{h,cpp}`: `item_effect.get` (query), `item_effect.set` / `.clear` (actions, Luau
  `opga.status.effect_*`), `item_effect.applying` (veto / filter: may it be set, for how long; on the step 5 wraps),
  `item_effect.mirror` (filter: bit, particle, part and end puff of an active slot; particle and part used by step 13),
  `item_effect.guard_break` (phased, a handler of `battle.hit_result` `800543A0`: the hitter mask 0x481 against the
  defender's shield bit), `item_effect.armor` (phased filter on a new wrap of `CharaDamage::TryArmorAbsorb`
  `8003E220`), `item_effect.free_skill` (filter keyed by move on `CharaAction::AttackCheck` `80033E4C` and the use-up
  in `AttackExit` `80032278`), `item_effect.can_guard` (veto on `CharaAction::CheckCommand` `800343DC` command 0x25 and
  `GuardMain` `80031E30`).
- Fixture `effect-script` (Luau: `armor` answers true while `effect-add:wall` is on and the attack class is below
  0x18; `can_guard` denies guarding while `effect-add:edge` is on; `free_skill` true for the support call while
  `effect-add:haste` is on) and `effect-vanilla` (every filter passes through, `vanilla()` providers).
- Checks (`versus:p1=0,p2=0,p2cpu=4,stage=0xA`, status probe, chara probe):
  - game `effect-filters`: `item_effect:effect-add:wall:p1@frames=60:900;ko:p2@frames=1000`: at least one CPU hit on P1
    answered by `armor` (probe line `armor: P1 absorbed`), no reaction state for those hits; the second run with
    `effect-add:edge` on P1 and a pad script pressing guard: `can_guard` denied lines, P1 never in the guard action;
  - game `effect-filters-identity` (identity): `item_effect:1:p1@frames=60;item_effect:0:p2@frames=60` with
    `effect-vanilla` and without: equal lines (the CPU's picks are deterministic, P189);
  - `battle`, `ai-identity`.
- Fast tier with translate; game cases `effect-filters`, `effect-filters-identity`, `battle`, `ai-identity`.

As built (2027-01-02, branch `mod-p9-s10`, after step 10):

- **Files.** `runtime/src/mods/points/item_effect.{h,cpp}` (the six points, their handlers, `Get` / `Set` / `Clear`, the
  bindings, the status probe's `armor:` / `guard:` / `can_guard:` / `guard_break:` / `free_skill:` lines);
  `mods/item_effects*` (step 5's files): `item_effect.applying` in the two setter handlers, `SetMirrorFilter`,
  `ForceValue` / `HideValue` (one game call's answer of `GetStatusValue` for a vanilla slot); `mods/script_status.cpp`
  (`opga.status.effect_get` / `effect_set` / `effect_clear`) and `script_api.cpp` (`opga.api.has`); `mods/boot.cpp`
  (`points::BindItemEffect()` after `status_behaviour::Attach()`); five `[[site]]` rows (users
  `runtime:item-effect-filters`); the fixture folder `effect-script` (`effect-script`, `effect-vanilla`); the game cases
  `effect-filters` and `effect-filters-identity`.
- **Entries.** `AttackCheck` begins at **80033CAC** and `GuardMain` at **80031C20** (MAP.txt; the plan's 80033E4C and
  80031E30 are inside them). `GuardMain` is reached only through the action table (data word 802E8C94); the wrap sees
  those calls.
- **How each point acts** (read in Ghidra for this step, addresses in `mods/points/item_effect.cpp`): `armor` gives or
  hides the game's own armour for one `TryArmorAbsorb` call (fighter +0x28 bit 0x40000000 set, or that bit cleared and
  `GetStatusValue(cp, 1)` answering 0, acts_as included), so the game's exclusions (classes 0x18-0x1B, reactions 7, 8,
  0x10-0x13, 0x15), its damage and its model stay the game's; `guard_break` sets or clears hitter +0x40 bit 1 / 0x481 and
  +0x3C 0x1000000, defender +0x40 bit 2 and +0x34 0x400000 for one `ResolveHitResult` call (inside step 10's handler);
  `free_skill` sets or hides +0x230 0x100 / 0x1000 for one `AttackCheck` call and, at `AttackExit`, takes 0x80 / 0x800 out
  before the game's code so it clears neither slot; `can_guard` makes `CheckCommand(0x25)` answer 0 and runs `GuardMain`
  with `GetStatusValue(cp, 0)` forced to 1 (the game's own sword exit 80031E4C); `applying` skips the setter (allow) or
  changes its frames (a vanilla `SetStatusDefaultDuration` of a timed slot gets its frames word written after the game's
  code); `mirror` filters an extended slot's bits and takes 0x80 / 0x800 out with a hub note (P225). No adapter: every
  point is fired by an always-attached runtime handler, which is the game's code alone without a subscriber.
- **`can_guard` with haste, not edge.** `effect-add:edge` acts as the sword, whose guard refusal the game makes itself
  (`CheckCommand` 80034664 reads `GetStatusValue(cp, 0)`, answered 1 by acts_as), so the veto is never asked while edge
  is on; the fixture denies guarding while `effect-add:haste` is on.
- **The guard is the analog R.** `OPGA_PAD_SCRIPT`'s `R` sets the digital bit only, and `CheckCommand(0x25)` answered 0
  on every call with it (seen, 1565 calls in one run); the keyboard's E (`InputMapping`: R with the trigger at 255)
  guards. So the guard cases hold `OPGA_INPUT_SCRIPT=+2:KEY_E:6` with `OPGA_PAD_ISOLATE=0`.
- **Seen in the runs** (`versus:p1=0,p2=0,p2cpu=4,stage=0xA`, effect-add + effect-script, wall on P1 for 900 frames):
  the script's armour before half ran 899 times (TryArmorAbsorb is called every frame of the pending-hit check), 11 hits
  absorbed, 8 of them in the probe's window (attack class 0xC, the first at 218). Guard run (`p2cpu=0`, haste on P1, E
  held from 2 s): one denied episode, P1 never in GuardMain; the same input with `effect-vanilla` entered GuardMain at
  fight frame 125. `effect-filters-identity` (`p2cpu=0`: two runs of a fighting CPU do not pick alike, see ai-identity):
  10 / 10 lines equal with 5132 pass-through calls of the six points.
- **P225** (after the step, its own commit): an added item effect whose `mirror` names 0x80 or 0x800 is refused when the
  plan is built (`statuses::Screen`, a report error, no id): those are `AttackMain`'s own +0x230 bits (0x80 800328BC /
  80032960 / 800329F4, 0x800 800328FC), which `AttackExit` clears with `ClearStatus(3)` / `ClearStatus(9)` (80032390 /
  800323B0); an extended mirror naming one would let step 5's `MirrorBefore` take AttackMain's bit out, so the untimed
  slot 3 would stay on. `item_effect.mirror` takes them out of a filter's answer with a hub note. `status-bad` gains
  `marker80` (0x80) and `marker800` (0x804), each one error in the headless `registries-status`.
- **P239** (after the step, two commits): the question was whether `can_guard` also denies a grab, because
  `CheckCommand` can run a 0x25 query as command 0x30. Ghidra: `CheckCommand` answers a bool; with fighter +0x28 & 0x40
  (set by `ItemThrowMain` 8002E154 at 8002E254 when an airborne release finds a target) any query that reaches 80034474
  calls `FindTargetExcept` 80093E50(fighter, 0) (800344A4) and, with a target, runs as command 0x30 (r29 = 0x30 at
  800344B4, the caller's r4 unchanged) and sets +0x28 |= 0x80 (800344C0, the mark `GrabMain` 8002D8B8 reads at
  8002D9B8); 0x40 and +0x10E4 are cleared either way (800344E0-800344E8). The callers are action-table entries only
  (`BattleApi::UpdateJobs` 80045684, 80045804; entries of 0x20 bytes: command, check, main, exit): entry 6 802E8BE8
  (0x30, main `GrabMain` at 802E8BF4), entry 10 802E8C68 (0x33, `ItemThrowMain`), entry 11 802E8C88 (0x25, main
  `GuardMain` 80031C20 at 802E8C94). A 0x25 query meets 0x40 only after an `ItemThrowMain` release frame whose throw
  motion 0x23 / 0x24 has already looped: 0x40 is set only in state 4, and that frame returns 0 only if `HasMotionLooped`;
  otherwise the throw goes on, UpdateJobs skips entry 11 and the next pass's entry 6 `CheckCommand(0x30)` uses 0x40 up.
  On that route a true answer starts entry 11's main, `GuardMain` (guard motion 0x1F, +0x22C |= 2 on entry, +0x28 never
  read), not `GrabMain`. So no reachable grab answer is denied: a `can_guard` veto on it stops a guard, which is its
  job. The first commit (51bb82c) passed that answer and the `GuardMain` run it starts, which let a vetoed guard run
  and gave no grab (verifier); the rework takes the pass-through out, so the veto denies every true 0x25 answer and
  every `GuardMain` run as before, and keeps `CheckCommand(0x30)` unvetoed with the probe line `grab: P1 granted
  (command 0x30)`. The game case `effect-filters-grab` stays as the check that a veto does not stop a real grab (haste
  on P1, E held from 2 s for 1.5 s, D from 3.8 s for 1 s to the idle P2, B at 5.1-6.6 s): denied, no `GuardMain`, the
  grab granted and P2 takes the grab's damage. The 0x25-as-0x30 answer was not seen in a run.
- **Not seen in a run:** `free_skill` (no forced support call; the haste run's script freed nothing), `guard_break`,
  `mirror` and `applying` beyond the pass-through of `effect-vanilla`, the Luau `effect_set` / `effect_clear`.
- **Checks** (this worktree): translate 14.0 s (five new wraps); build 46 s; check-tables 482/482 (1.4 s); check-sites
  401/401; m1 gate FINISHED (1.2 s); `ctest -R '^opga_'` 54/54 (10.5 s); `mods-check` headless 49/49 (11.9 s); game
  `effect-filters` 117.9 s (three runs: 43.9 s, 36.6 s, 36.6 s; its first form with `OPGA_PAD_SCRIPT` R failed, see
  above), `effect-filters-identity` 86.9 s, `battle` 65.3 s, `ai-identity` 72.7 s. No `dotnet test`, no windowed run.

### Step 12: item behaviour: callbacks, events, touch, use, pick-up, release, damage, break, AI

Goal: the A.11 rows that act on one item once it exists.

- `mods/points/item.{h,cpp}`, `mods/item_behaviour.{h,cpp}`:
  - `item.callback.<init|exit|update|draw>` (providers keyed by type; thunks in the appended record's +0x50-+0x5C,
    L9; `vanilla()` the base's word);
  - `item.event` (provider keyed by type and event 7 / 0xB / 0xF / 0x12 / 0x19; RQ12a: the form of
    `StageObjEvent::AddHandler` `80117E20` and where the handler list lives, so a thunk handler is added after the
    init callback);
  - `item.touch` (provider keyed by type on the step 1 wrap of `ApplyItemEffect` `8003BD20`: the default answers an
    extended type's `touch` data, heal (fraction of max HP, `AddHp`), gauge (`fighter.add_gauge`), `item_effect`,
    `status`, `support` (call), `coins`; `vanilla()` the base's case through the remap);
  - `item.use` (provider keyed by type on `HeldItemUseCheck` `8002B3F4` / `HeldItemUseMain` `8002AFC8`);
  - `item.pickup` (veto + event on `PickUpItem` `8002EEA8`), `item.release` (phased filter on `ReleaseHeldItem`
    `8002E2DC`: mode and velocity);
  - `item.damage` (phased filter on `OnHitReceived` `8003C3C0`: RQ12b the call sites of `GetItemDamageScale`
    `80059D8C` / `GetItemDamageBonus` `80059D08`; item damage and coins knocked out);
  - `item.break` (event + filter on `StageObj::Break` `800CE658`: contents flags, debris, sound);
  - `item.ai` (filter keyed by type on `AiItem::Register` `8001A378`: kind and flags; default the content's `ai`).
- Luau `opga.item` (the points above, `get(object)`); capability `item`.
- Fixtures `item-script` (Luau: `item.pickup` denies `item-add:crate` to P2; `item.release` doubles the throw speed;
  `item.touch` for `item-add:tonic` adds 100 gauge; `item.break` logs) and `item-vanilla` (every provider `vanilla()`,
  every filter passes).
- Checks (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, both probes):
  - game `item-behaviour` (fixtures `item-add`, `item-script`, `status-add`): `item:item-add:tonic:p1@frames=60` ->
    touch answered by the data (20 % heal) and the script (gauge +100), soaked set on P1; `item:item-add:crate:p2:1.5@
    frames=200;pickup:p2@frames=220` -> refused (P2 holds nothing); the same for P1 and `release:p1:1` -> the break event
    line, contents created;
  - game `item-behaviour-identity` (identity): `force-item`'s inputs with `item-vanilla` and without: equal lines;
  - headless `scripts-api` (the namespace), `force-item`.
- Fast tier with translate; game cases `item-behaviour`, `item-behaviour-identity`, `force-item`.

As built (2027-01-02, branch `mod-p9-s12`, on step 8 `35a3648`):

- **Files.** `runtime/src/mods/points/item.{h,cpp}` (the points and `points::BindItem`), `runtime/{include,src}/mods/
  item_behaviour.{h,cpp}` (the plan, pure: `BuildPlan` over `items::Live()` / `statuses::Live()`, `HealAmount`,
  `Describe`; in `opga_registry_tests`), `runtime/src/mods/item_behaviour_guest.cpp` (twelve always-attached runtime wraps,
  the thunks, the data defaults), `runtime/src/mods/script_item.cpp` (`opga.item`); `item_content` reads `ai`; the
  capability `item` (`manifest.{h,cpp}`, `script_host.{h,cpp}`, `mods_page.cpp`, `opga.api.has`); `mods/boot.cpp` (plan
  after the item types, `Attach` + `BindItem` before the freeze, `InstallItemApi`, `Install` in `FillTableCopies` after
  the remap); `sites.toml` 11 new wrap rows (check-sites 383 -> 394) and `ApplyItemEffect` moved from the item probe to
  item behaviour (the probe observes it through `item_behaviour::SetTouchObserver`); fixtures `item-script`,
  `item-vanilla`, `scripts-api/script-item`, `scripts-capability/script-capability-item`; game cases `item-behaviour`,
  `item-behaviour-identity`.
- **No adapters** (as step 7): the plan comes after the hub freezes, so the points are fired by runtime wraps that are
  always attached and run the base body while no entry has data and no point a subscriber. Provider keys are the
  entries' string ids (vanilla, edited and added items and hazards); a type without an entry has no key.
- **Points as built** (names in `mods/points/item.h`): `item.callback.init|exit|update|draw`, `item.event`, `item.touch`,
  `item.use` (providers; `use` with `phase` "check" / "main" on `HeldItemUseCheck` / `HeldItemUseMain`), `item.pickup`
  (veto) and `item.picked_up` (event) for the plan's "veto + event", `item.release` (phased: writable `mode` 0-6 and
  `speed`, a factor applied to the vector in r4 of `HitMove::SetHeldVelocity` 80069F98 / `SetVelocity` 8006A164 while
  the release runs, scaled in place and restored), `item.damage` (phased on `OnHitReceived`: only hits of an item attack
  type 3-6, 8, 0xE, 0x1C or an item / hazard owner; the result is what the hit added to the s16 at fighter +0x2028, the
  damage `DamageMain` 8003EA30 takes off later; writable `coins_max` clamps the counts of
  `StageObjCoin::SpawnBurstDefault` 80105174 inside it, 0 makes no burst), `item.break` (one phased point for the plan's
  "event + filter": before may set `no_contents` (flags bit 0) and `contents`, the flags of `SpawnContents` 800C5EF4
  inside it; the event itself is `item.event` 0x19), `item.ai` (filter: the kind after the content's `ai`, writable
  `flags`).
- **RQ12a** (Ghidra, read-only): `AddHandler` 80117E20(obj, event, handler) takes a node of one shared 128-node pool
  (`CreateObjectPool` 8005D1C8) and links it at the tail of the list at obj +0x33C (node +4 next, +8 event, +0xC one-shot,
  +0x10 handler); `Dispatch` 801180E0(obj, event, a, b) calls every matching node in order with (obj, a, b), ignores the
  result; `RemoveHandler` 80117EDC; `ClearHandlers` 80119808 from `Deactivate`. Handlers are registered inside the type's
  init (record +0x50; category 2 containers get two event 7 handlers in `StageObj::Setup` before it); `Setup` calls the init
  only when the word is not 0. So the **init thunk** goes into the type's row of the relocated `item.type_records` copy
  (vanilla rows and appended rows alike; a stage file's own record of the type is not changed), for every type an
  `item.callback.*` or `item.event` provider holds: it runs `item.callback.init` (vanilla(): the record's word, 1 for a 0
  word), then takes over the object's exit / update / draw words that are not 0 (kept per object; retaken after each
  call, so a game `SetUpdateCallback` is followed) and, for `item.event`, removes the non-one-shot handlers of 7, 0xB, 0xF,
  0x12, 0x19 and adds one event thunk per event (`vanilla()` calls the removed ones in order). Nine thunks in all.
- **RQ12b** (Ghidra, read-only): `GetItemDamageScale` 80059D8C (float: rule 1 x8, 2 x4, 3 x0.5, 4 x0, else 1) and
  `GetItemDamageBonus` 80059D08 (10 for rules 1 / 2) are called in `OnHitReceived` (8003C560 / 8003C598 / 8003C5CC, a preview
  in r26 for the lethal test and the armour path) and in `ApplyHit` 8003B3F0 (8003B4F8 / 8003B534 / 8003B570: the real
  value into fighter +0x2028); the coins come from the skill gauge (`ceil((points + stocks x 100) / 17)`, capped 5 / 1 / 3 /
  1 by attack flags) through `SpawnBurstDefault` and `AddSkillGauge(cp, -made)`.
- **Data defaults.** `touch` (vanilla(), or the whole answer without a provider): heal `AddHp` 80093318(cp, (int)(heal x
  max HP), 0, 0), gauge `AddSkillGauge` 80092A2C, `item_effect` `SetStatusDefaultDuration` (slots 0-9) or
  `SetStatusForDuration` with its duration (extended), `status` `CharaStatus::Set` with the status's duration, coins
  fighter +0x64B8, `support` the game's Den Den Mushi case (the base body with type 0x1023). The data replaces the base's
  case (the tonic heals 20 %, not the meat's 5 % as well). An extended status or item effect goes to the game's setters,
  which refuse ids above 0x13 / 9 until steps 4 / 5 (not on this branch) route them, so the tonic's soaked is not set
  here. `ai = { kind = 0-8, flags = <mask> }` (new content key) sets the AI entry before `item.ai`. **Not built**: `use`,
  `life`, `uses`, `contents` (kept and listed, no step number: no reader), debris and the break sound (they come from the
  type record +0x5C / +0x60 sound list, not from `Break` itself), `item.ai` for `SeekRecoveryItem`.
- **`opga.item`**: `get(object)` ({ object, type, id, category, base, added, x, y, z }), `held(player)`,
  `release(player, mode)` (through the wrap, so `item.release` sees it; needs **capability `item`**).
- **Seen in `item-behaviour`** (`versus:p1=0,p2=0,p2cpu=0,stage=0xA`, item-add + item-script + status-add): the tonic
  touched at 281 via `OnHitReceived` by its data (`heal 0.2 (520), status 0x20 300 frames (item.touch); extra gauge 100`),
  HP taken 182 -> 0; P2's crate pick-up denied (`PickUpItem ... = 0; held 0x0 -> 0x0`); P1's crate held from 321, released
  in mode 3 at speed 2 (1 vector scaled), broken at 371 (mode 0, kind 1) into three coins and a list-B item; the
  firepot's record (init 0x80103408, update 0x80103130) took the init thunk and its update provider ran 120 times through
  the thunk with `vanilla()`. **`item-behaviour-identity`**: with item-vanilla (touch 2, init 3, event 1, use 41, pickup 1,
  release 1, ai 5 calls) the 26 probe lines of the forced objects equal the no-mod run; the meat, sword and barrel records
  hold 0 in all four callback words.
- **Checks** (2027-01-02, worktree `programs/Recomp-p5`, translator rebuilt from step 8 first, `dotnet build` 15 s;
  translate log "231 remap into 1 remap table(s)"): translate 10.5 s; check-tables 571 / 571 (1.2 s, census 283); check-sites
  394 / 394 (1.1 s); build 97 s (first) / 7 s (the test change); `ctest -R '^opga_'` 51 / 51 (6.1 s); `mods-check` headless
  49 / 49 (10.0 s; `scripts-api` with `script-item`, `scripts-capability` with `script-capability-item`); m1 gate FINISHED
  (3.2 s); game `item-behaviour` 41.6 s (earlier runs failed on the case's own CR handling and a heal check that could not
  tell 20 % from 5 %, both fixed), `item-behaviour-identity` 82.6 s (two runs), `force-item` 41.3 s; all headless, no build
  lock. No `dotnet test` (no translator change).
- **P211 fixes** (the step's verifier, 2027-01-02):
  - `opga.item.get` read its address with `luaL_checkinteger`, which Luau casts through `int`, so every object address
    (0x80000000 and above) was lost and `get` returned nil; it now takes the address as `opga.mem` does (`lua_tonumber`,
    a whole number 0 to 2^32 - 1). The other integer arguments of `opga.item` are players and modes. `item-script`
    logs `opga.item.get(opga.item.held(p))` at `item.picked_up` (seen: `held item: P1 object 0x80EC3CE0 type 0x1300 id
    item-add:crate category 2 base 0x1007 added true`).
  - **The game's own handler edits are mirrored** (two more runtime wraps, check-sites 394 -> 396):
    `StageObjEvent::RemoveHandler` 80117EDC and `SetHandler` 80117F7C act on the logical list of a taken event, the
    kept handlers (where the thunk stands) and then the nodes behind it. A kept handler that is removed leaves the kept
    list (the game's call would find no node: `UpdateTurretCannon` 80110648 removes a spawned bomb's `OnContact`
    801009AC and adds its own 0xB handler 8011022C); `SetHandler` with nth inside the kept list edits it, past it goes
    to the game as nth - kept + 1 (`ThrowVictim` 800B5050 sets the tornado's victim's first 0xF handler to 800B5084,
    `UpdateTornado` 800B3988 / 800B39A0 calls it for events 0x12 and 0xB on the word at r31 +0x194, not checked as an
    item; read in Ghidra, read-only). The event thunk logs
    its kept handlers with the item probe. New test forces `handler:remove|set|dispatch:...` on the last forced object
    (`mods/test_forces.h`). Seen in `item-behaviour`: the bomb (record init 0x80101154, exit 0x80101110, update
    0x80100CD8, draw 0x80100CD4) `RemoveHandler(bomb, 0xB, 0x801009AC)` -> `dropped from the event thunk's handlers, now
    []`, `SetHandler(bomb, 7, 0, 1)` -> `now [0x80100BBC]` (its second event 7 handler 800C6BA8 gone), and a `Dispatch`
    of 0xB reached the provider with 0 kept handlers; the object's own list still holds only the thunks.
  - **Reproducible cases.** Stage 0xA's tornado (`StageArb::OnTornadoAttack` 800B4BAC) threw and broke items of the case
    (the refused crate at 299) and knocked P1 around, and its drops vary; both cases now run on **Eden Rock day (0xC)**,
    "no traps". Its water puts burning out at once (`status:0:p1` left no set line), so P1's HP is taken by a new test
    force `hp:p<n>:<amount>` (`ChangeHp(cp, -amount, 0, 0, 0)`, 600 at frame 250): the tonic's 20 % (520) is exact
    (600 -> 80), the meat's 5 % would be 130. P1's crate is matched by its object address, its break by its destroy line
    at any frame after the release, its contents as the creates of that frame. The identity case compares, object by
    object, only what the points touch (the three forced creates, each forced touch and what it did: the heal after
    the meat, slot 0 after the sword; the barrel's pick-up and drop), not the probe's whole output; the item-vanilla
    touch count is at least 2.
  - The touch line said "item.touch without vanilla()" for a provider that called `vanilla()` on a type without data.
  - Checks (the same build for all; translator still step 8's): translate 8.1 s; build 26 s; check-tables 571 / 571
    (1.2 s); check-sites 396 / 396 (0.9 s); `ctest -R '^opga_'` 51 / 51 (4.4 s); `mods-check` headless 49 / 49 (9.8 s,
    `scripts-api` 0.1 s); m1 gate FINISHED (0.9 s); game `item-behaviour` 3 / 3 (42.1 s, 43.7 s, 41.7 s: the crate broke at
    371 each time), `item-behaviour-identity` 3 / 3 (82.3 s, 82.6 s, 82.7 s; 8 compared lines equal), `force-item` 41.2 s.

### Step 13: the look of statuses and item effects

Goal: a status or item effect shows its tint, particles, attached model and sounds (12.8 item 3, L5).

- `mods/status_look.{h,cpp}`: `status.tint` (phased filter on a new wrap of `CharaStateFx::UpdateTint` `800822DC`:
  extended tints by `priority` against the vanilla modes of the table in entities/status-effects, flicker / fade;
  RQ13a: `Battle::FadeFighterTint` `8004B9A8`'s arguments and where the mode and colour live, so the handler applies
  an extended tint the game's way), `status.look` (provider keyed by status on `status.fx_after`: particles through
  `BattleEffect::CreateParticle` `8009E124` on the named parts with vanilla bank / index pairs, an attached model
  through `BattleEffect::CreateModel` `8009D5EC` with a common model number, the part lists of the vanilla frozen
  shell as a form), `item_effect.mirror`'s particle and part for extended slots, start / end sounds through the sound
  service (`sound.play`).
- Mod models: `look.model = "models/<file>.gmf"` composed into `battle/battle.pac` as type 0x21 (and 0x22) entries at
  the free common numbers 4, 8, 9, 0x2D, 0x2E in load order (a sixth refused).
- Fixture `status-look` (`status-look:glow`: tint (80, 140, 255), fade 30, priority above poison; particle 100 / 0x19
  on part 0x10; model `vanilla:com_e_ice` (0xD) on parts 0x10, 0x11; start sound a fixture cue).
- Checks (`versus:p1=0,p2=1,p2cpu=0,stage=0xA`):
  - windowed `status-look` (3 runs and one without the force): `status:status-look:glow:p2@frames=30`, a capture 1 s
    later, the region of P2 bluer than the no-status run by a set margin;
  - headless `status-look-lines`: the same force, status probe: `tint: P2 mode ext`, the particle and model create
    lines, the `sound.play` line;
  - headless `status-look-fade` (P212): two level 4 CPUs, the glow set and ended about 50 times: every return of the
    tint has UpdateTint's own frame count;
  - windowed `status-look-identity` (identity): `hit:1:p2@frames=30` with the fixture and without: equal regions (the
    vanilla burning flicker at the same frame);
  - `sound-battle`, `chara-look`.
- Fast tier with translate; game cases `status-look`, `status-look-lines`, `status-look-fade`, `status-look-identity`, `sound-battle`,
  `chara-look`.

As built (2027-01-02, branch `mod-p9-s13`, on `mod-p9-s10` 83e4418: steps 4, 5, 7, 10, 11 and P225):

- **Files.** `runtime/include/mods/status_look.h`, `runtime/src/mods/status_look.cpp` (the rules, the tint priority, the
  model parts, the mod models' numbers and battle.pac rows; `opga_status_look_tests` links it alone),
  `runtime/src/mods/status_look_guest.cpp` (the UpdateTint handler, the `status.fx_after` and `fighter.param_reset`
  subscribers, the slot records, the probe lines, the points `status.tint` / `status.look`); in `mods/status_content.*`
  the `look` / `sound` parsing (`Look`, `LookTint`, `LookParticle`, `CommonModelNumber` / `Name`, `LookText`; an edit's
  parts replace the entry's part by part), `mods/boot.cpp` (`status_look::Attach()` after `points::BindItemEffect()`,
  `status_look::Plan` right after `status_behaviour::Plan`, before the report rows), `mods/archive_compose.*`
  (`ApfSource::packEdits`: rows the runtime makes for a mod, applied after its `packs/oga2.apf/` edits),
  `hle/storage/dvd.cpp` (the look models' rows and `ConfirmComposed`), one `[[site]]` row (UpdateTint 800822DC, users
  `runtime:status-look`), the fixture folder `status-look` (`status-look`, `status-look-bad`), the headless case
  `status-look-report` and the game cases `status-look-lines`, `status-look`, `status-look-identity`; the registry
  test's `slow` now has a valid look (`tint = { colour = [1, 2, 3] }`; the step 2 form `tint = [1, 2, 3]` is refused).
- **Content.** `look = { tint = { colour, fade, flicker, flicker_frames, priority }, particles = [{ bank, index, part }],
  model, motion, model_parts, icon }` and `sound = { start, end }` on `[status]` and `[item_effect]`, adds and edits
  (`mods/status_content.h`). Banks are the vanilla ones of L5 (100, 0x65, 0x66 = the fighter's own, 0x6A-0x6D, 0x6E,
  0x6F), parts 0-0x4F, a model `vanilla:<name>` / its number / a `.gmf` in the mod folder, `model_parts` a list of up to
  20 parts or `"frozen"`. A bad part is one report error and that part is dropped; `look.icon` is accepted and left to
  step 14's own reader (the report says `look icon`). The report row shows the look (`look tint (80, 140, 255) fade 30
  priority order particle 0x64/0x19 on part 0x10 model 0x0D com_e_ice on parts 0x10 0x11 (step 13)`).
- **RQ13a (Ghidra `opga`, read-only, this step; facts in `mods/status_look.h`).** UpdatePreAction calls
  `CharaStateFx::Update` at 80035A9C and `UpdateTint` at 80035AA4 every frame. UpdateTint keeps its mode in fighter
  +0x64DD (counter +0x64DA, hit-flash latch +0x64DC) and calls `Battle::FadeFighterTint(player = *(fighter +8), u8 rgba[4]*,
  int frames)` at 80082650 only when the mode changed; the colour, steps, frames left, TevMode and an enabled byte live per
  player in the Battle work *(0x803F8590) +0x7E4 / +0x7EC / +0x7FC / +0x7B4 / +0x804; Battle::UpdateMain steps the fade.
  BattleEffect slots are 0xDC-byte records the caller owns; CreateParticle 8009E124(slot, bank, index, pos, 0, 0),
  CreateModelDefault 8009DB3C(slot, model, -1, pos, rot, scale), IsActive 8009C73C, SetSrt 8009C4A8(slot, pos, 0, 0),
  SetPaused 8009C620, Release 8009C8CC, GetPartPosition 8009440C(fighter, part, pos); nothing is attached (the game moves
  its slots every frame); BattleEffect::ReleaseAll 8009EA58 / Destroy 800A0BCC release every linked slot at the battle's
  end, caller-owned ones included.
- **The tint** is a runtime-tier handler of UpdateTint, not a phased filter: the game picks its mode inside the body, so a
  before half has nothing to act on. After the game's body the active looks' tints compete with the game's mode by
  priority (`none` < `order` < `burning` < `burst` < `flash`, ranks 0-4; the game's modes 0 / 5-7 / 3-4 / 2 / 1; a tie keeps
  the game's tint except at rank 0 and a newer order byte at rank 1); the winner goes through FadeFighterTint with its fade
  when it starts and with frames 0 for a flicker step or right after the game sent its own colour. When it ends on a
  frame the game sent its own mode (+0x64DD changed, or the hit flash's first frames, which send mode 1 every frame), the
  game's colour and fade stand. Otherwise +0x64DD becomes a status mode the game did not pick (`ResendMode`: the first of
  7, 6, 5 that is not the game's mode and whose status is off; never 3 / 4, which alternate by themselves), so UpdateTint
  sends its mode on the next frame by its own path with a defined frame count (`GameFade`): 30 back to the stage light
  (`li r29,0x1e` at 80082628 after a previous mode 3-7), 30 to modes 5-7, 0 to modes 1-4. If the game picks that very mode,
  another one is written the frame after. `status.tint` is a filter of the chosen tint (apply, colour, fade, string id;
  context the player, the game's mode and its order). With no look on and nothing held the handler is the game's body alone.
- **P212 (verifier FAIL, fixed).** The first form wrote 0xFF and said "30 frames back to the stage light: 0xFF is not 1,
  2 or 8". That was wrong: a previous mode above 8 takes `bge 80082634` at 80082624 and skips both `li r29,0x1e`
  (80082628) and `li r29,0` (80082630), so FadeFighterTint got whatever r29 held from CharaAction::UpdatePreAction
  (`li r29,0` at 80034E94 or the current action's flags word, `lwz r29,0x10(r3)` at 80034EA8): the verifier saw 0 in 49
  of 52 ends and 0x8000 / 0x10000 in 3 (FadeFighterTint's step (colour - target) / frames is then 0 and the colour is set
  at once; a flags word of 2-255 would have given a fade of that length). Chosen: a written status mode, not a
  FadeFighterTint call of the runtime's own, because the colour and the frame count stay the game's (no copy of
  UpdateTint's colour table or of GetStageLightColor's result) and the one frame +0x64DD is not 0 is the same as with
  0xFF (IsField64ddClear 800937F4, which gates ResetFighterTint, SetAliveFighterTint and ShowFighterHudPopup, sees a
  tint as during any status). The probe line `tint: P2 game mode 0 sent after mode 7, fade 30 (UpdateTint's 30)` reads
  FadeFighterTint's frames left (Battle work +0x7FC + 4p) right after the game's send. Checks: `status-look-lines` (the
  stage light sent on the frame after the end with fade 30), `status-look-fade` (new, headless: two level 4 CPUs, the glow
  set 25 times on each for 45 frames; 48 ends, every one sent by the game on the next frame after mode 7 with frames
  left 30; an earlier run with the glow on for the whole fight ended it 5 times on a hit flash or burning, each sent by
  the game on the same frame with its own 0), `status-look` (a 60-frame glow: the P2 box at 2.5, 3.5, 5 and 7 s as in the
  run without the force, the stage light sent with fade 30).
- **Particles and models** run on `status.fx_after`, as the game runs its own: made when the slot is not in use, moved to
  the part with SetSrt otherwise (not while fighter +0x3C bit 0 for particles), paused with SetPaused as the game pauses
  (fighter +0x28 & 0x600, +0x2C without 0x4000000, +0x22C & 0x200000; inferred from the three forms the game uses),
  released when the status goes off. Slot records are in mod RAM per fighter and look (zeroed when `CharaParam::Create`
  makes a new battle's fighter; the game's ReleaseAll / Destroy have released them by then). A model's rotation comes from
  the runtime's own sequence (the game's rand 80226D54 is untouched), scale 1; `"frozen"` skips the character's parts at
  *(cp) +0x2C as the game does. `status.look` (provider keyed by string id) is asked once per activation; `vanilla()` is
  the content's look. The points have no Luau binding (step 14's icons neither; step 17 lists both).
- **Sounds.** The start cue on the first frame a look is on, the end cue on the frame it goes off, through the sound
  service (`sound::Registry::Play`, the cue named from the mod that gave the sound) on the game fiber.
- **Mod models.** `look.model = "models/<file>.gmf"` takes the free common numbers 4, 8, 9, 0x2D, 0x2E in the plan's order
  (one number per file of a mod; a sixth file is a report error and its look has no model). The runtime gives the
  composer rows `add mod_e_<nn>.gmf`, type 0x21, key words `[0x21, nn, 0, 0]` (and `mod_em_<nn>.gaf`, type 0x22) for
  `battle/battle.pac` (the disc's entries carry key words `[0x21, number, 0, 0]`, read with `tools/fsm.mjs`); a mod model is
  made only after the composition reported its entry added.
- **`item_effect.mirror`'s particle and part** (the plan's words) are the extended slot's `look.particles`: the filter stays
  a filter of the bits (step 11), the look is data and `status.look`. Step 5's decision stands: the vanilla slot an extended
  effect acts as shows no particle, icon or end puff; the extended effect shows its own look.
- **Seen in the runs** (`versus:p1=0,p2=1,p2cpu=0,stage=0xA`, `status-look`): the glow forced on P2 at fight frame 30
  (the force's 300 frames) went on at 31 with the poison particle 0x64/0x19 on part 0x10, `com_e_ice` on parts 0x10 and
  0x11 (3 creates in 300 frames: the particle loops, nothing was made again), the start cue `status-look:glint` on LsStream
  slot 2, the tint over the game's mode 0 with fade 30, and at 331 the release and the game's tint again; P1's shell made the
  mod model 4 (`mod_e_04.gmf`, added to `battle/battle.pac` by the composer) on part 0x12 and played the end cue at 331;
  P1's shine (an item effect) made 0x65/0x2F. Windowed, Zolo under the glow is blue with the purple particles and the ice
  shells (3,486-3,703 blue pixels in his box on six runs, 0 without the force; mean b - r -52 to -54 against -75).
  Burning captures of two direct runs differ by up to 5.3 in the box's mean b - r (one run alone moves by 9 between its
  captures: the flames are animated and modes 3 / 4 alternate every 2 frames), so the identity case compares within 10 and
  asserts no blue pixel and no look line.
- **Checks** (this worktree; the translator had to be rebuilt first: `build.ps1` builds it only when missing, and the
  worktree's binary came from d14ea48 with step 8's remap, 15 s): translate 7-9 s (one new wrap); build 25-89 s;
  check-tables 482 / 482 (1 s); check-sites 402 / 402 (1 s); m1 gate FINISHED (1 s); `ctest -R '^opga_'` 55 / 55 (4.6 s,
  `opga_status_look_tests` new); `mods-check` headless 50 / 50 (10 s, `status-look-report` new); game `status-look-lines`
  41 s (its first run 41 s expected the glow's 600 frames, not the force's 300), `sound-battle` 37 s, windowed
  `status-look` 62 s (four runs of 15-17 s; the first form over the P2 half of the fighter box failed: too diluted),
  `status-look-identity` 34 s (the margins 1.5 and 5 failed on the flames, see above), `chara-look` 68 s. No `dotnet test`
  (no translator change), no other game case.

### Step 14: the runtime HUD layer for icons

Goal: status and item-effect icons beside the fighter windows (L6).

- RQ11 in a run first: `item_effect:0:p1@frames=30` with no mod, a capture of P1's window: does the game draw picture
  0x27 at X 0.4, Y 0.15? The answer fixes which icons the layer draws and goes to the vault.
- `mods/status_hud_overlay.cpp` (ImGui foreground list, the `stage_pages_overlay.cpp` pattern, drawn only while a
  battle round runs and the HUD shows), `mods/points/hud.{h,cpp}`: `status.icon` / `item_effect.icon` (providers
  keyed by status / slot: a picture from the content's `look.icon` PNG, or none), the order left to right by order
  (L2), positions relative to the fighter window (RQ11's constants), hidden while the pause menu is open.
- TQ4: loading a PNG into an ImGui texture through the aurora ImGui backend (the overlay of `settings_overlay.cpp`).
- Fixture `status-look` gains `look.icon = "icons/glow.png"`; `effect-add:haste` gains an icon.
- Checks (`versus:p1=0,p2=1,p2cpu=0,stage=0xA`):
  - windowed `status-icons` (3 runs): `status:status-look:glow:p2@frames=30;item_effect:effect-add:haste:p1@frames=
    30`, a capture 1 s later: the two icons at their places (region compare with a reference from the first run and
    against a run without the forces);
  - headless `status-icons-lines`: the overlay's `icon: P2 status-look:glow at (x, y)` lines;
  - `pause-item` (the overlay and the pause menu), `stage-pages` (the shared overlay).
- Fast tier, no translate; game cases `status-icons`, `status-icons-lines`, `pause-item`, `stage-pages`.

As built (2027-01-02, branch `mod-p9-s14`, on step 5 with step 4 merged):

- **RQ11 settled: the game draws no status and no item-effect icon.** Ghidra `opga` (read-only): `BtlWndChrMan::Draw`
  `800AF9C4` reads the player's HUD block through work +0x1718 (800AFBE8; `BtlWndChrMan::Create` 800AFFBC stores the
  block pointer `hud + 8 + 0x90 p` there, a pointer, not a copy), and its loop 800AFC0C-800AFC74 (`lha r5,0x3c(r30)`
  800AFC6C, `cmpwi r5,0x1f` / `beq` skip 800AFC14, `SpriteDef::SetupFlat` group 0xC 800AFC4C) draws the **win marks**:
  the list at block +0x3C that `BtlWndMan::SetWinMark` 800B05A8 fills with pictures 0x1F-0x26 (0x1F the empty slot, not
  drawn; `Create` fills `GetWinsNeeded` slots with 0x1F), at X 0.4 + 0.03 i / 0.6 - 0.03 i, Y 0.15 (0x803FA2C4-
  0x803FA2D4, tables: vanilla). `SetItemEffectIcon` 800B0520 writes block +0x34 + 2 slot (0x27-0x2A on, 0xFFFF off): the
  four halfwords end right before the win marks and no draw or update function (`BtlWndChrMan::Update` / `Draw`,
  `BtlWndFace`) reads +0x24-+0x3B; only the BtlWndMan setters `SetPlayerIconActive` 800B0648 / `ClearPlayerBlinkFlag`
  800B0624 read-modify-write the masks at +0x28 / +0x2C (P228; the only halfword loads at those offsets in
  800AE000-800B3500 are 800AFC6C and SetItemEffectIcon's own 800B0590). The four "item anchors"
  (sub-parts 14-17 of the chr work, anchor 1 at (40, 424) visible / (40, 464) hidden, 0x803FA230 / 0x803FA238, tables:
  vanilla) move every frame but no draw uses their matrices. Seen in a windowed run (no mod,
  `versus:p1=0,p2=1,p2cpu=0,stage=0xA`, `item_effect:0:p1`, `:2:p2` at fight frame 30, `:1:p1`, `:3:p2` at 150, captures
  1.5 s and 3.5 s after the round runs, `build/logs/mods-check/rq11_items_*.png` against `rq11_none_*.png`): the
  fighters show the item particles (the shield's green ring, the jewel's glow) and the HUD is pixel for pixel the run
  without forces except the animated background dust; nothing new in the bottom band (42 of 54,400 sampled pixels differ
  at 3.5 s, background). So L6's "keep the game's icons" case does not arise: the layer draws every icon a mod gives,
  vanilla slots and statuses included, and the vault's contested note is settled for "draws none".
- **Files.** `runtime/include/mods/status_hud.h`, `runtime/src/mods/status_hud.cpp` (pure: `look.icon` of the content
  files, the icon plan, the layout; unit `opga_status_hud_tests`, `runtime/tests/status_hud_tests.cpp`, PNGs written by
  the test), `runtime/src/mods/points/hud.{h,cpp}` (the providers `status.icon` / `item_effect.icon`, the battle.tick
  reader owned by `runtime:status-hud`, the published frame, `OPGA_TEST_HUD_PROBE`),
  `runtime/src/mods/status_hud_overlay.cpp` (the drawing), `mods::Boot` (collect the icons beside the status content,
  `points::hud::Configure` after `statuses::BuildPlan`, `points::hud::Attach` before the freeze), `settings_overlay.cpp`
  Draw (one call after the stage pages' indicator), `status_side::ActiveSide(cp)` (a read-only accessor in step 4's
  files), fixture `hud-icons`, three mods-check cases, `docs/test-entry.md`, `runtime/tests/mods/README.md`. No site, no
  table row, no translate.
- **Content.** `look = { icon = "<png>" }` on a `[status]` / `[item_effect]` table (adds and edits; the path is relative
  to the mod's folder and may not leave it; a missing file or a non-PNG is one report error and no icon; a later mod's
  icon for the same entry wins, with a note). `status_hud.cpp` reads the key itself from the same files, so step 13's
  parsing of the other `look` keys in `status_content.cpp` is untouched; the report's row still lists `look (step 13)`
  and each icon adds a note `status icon status-add:soaked: icons/drop.png (look.icon, the runtime HUD layer, phase 9
  step 14)`.
- **Providers.** `status.icon` / `item_effect.icon` (`ProviderPoint<std::string, IconCtx, std::string>`, keyed by string
  id, context player / id / string id, the answer a PNG path, empty for none; default the planned `look.icon`). They are
  hub points for runtime and bundled owners; the Luau binding is not built (scripts cannot give icons yet; step 17 lists
  it).
- **Reader and visibility.** Each battle.tick, while the round runs (battle parameter +0x180 bit 0) and a fighter's
  window shows (the word at HUD block + 0x44, HUD = `*(0x803F8590) + 0x1F4`: `SlideBars` 800B079C stores its argument at
  hud + 0x4C / + 0xDC for P1 / P2, so it is 0 from the moment the bars start to slide out in pause, and 1 from the moment
  they start back), the active statuses (vanilla slots with their order bytes, side slots)
  and item effects (vanilla slots 0-9, extended side slots) with a picture are placed and published; the overlay draws
  the last frame while it is at most 200 ms old and the F10 bar or a prompt is not open. The icons do not follow the 500
  ms slide (they go and come at its start). At the end of a round the icons follow the game's HUD: they vanish with it at
  the WIN screen (P228: the word at +0x44 did not change from the KO to `battle.end`). With no icon planned and no
  provider key nothing is read.
- **Layout.** A row under the skill gauges, right of the support portrait: centre y 0.205, x 0.13 + 0.04 i (P1) / 0.87 -
  0.04 i (P2, the game mirrors P2's window), side 0.035 of the picture's height; statuses by order byte (L2, ties by
  id), then item effects by id. RQ11's constants are the win marks' and are not used.
- **Step 5's decision 2** (the HUD icon of a vanilla slot an extended effect acts as): not drawn. An extended effect
  shows its own `look.icon`; the vanilla slot it acts as stays off in memory, so the layer shows no icon for it.
- **TQ4.** A PNG becomes an ImGui texture through `aurora::gfx::png::load_png_file` and `aurora_imgui_add_texture` on
  the drawing thread, made on first use and cached by path (a file that does not load as RGBA is said once and skipped);
  drawn with `AddImage` into the foreground list over the present viewport, as `stage_pages_overlay.cpp` places its
  indicator. Game-side sprites were not needed.
- **Fixture.** `hud-icons` (instead of step 13's `status-look`, which is not on this branch): edits with only
  `look.icon` of `status-add:soaked`, `vanilla:poison`, `effect-add:haste` and `vanilla:sword`; `tools/mods-check.mjs`
  writes the four 32 x 32 PNGs (blue, yellow, magenta, green) when it copies the fixture.
- **Seen in the runs** (`status-icons-lines`, headless, `versus:p1=0,p2=0,p2cpu=0,stage=0xA`): soaked on P2 at (0.870,
  0.205) order 2 and haste on P1 at (0.130, 0.205) from 31; poison on P2 at 61 with order 3 at 0.830; the sword on P1 at
  91 at 0.130 with haste moved to 0.170; START at +3 s: both windows `shown 1 -> 0` at 184 and no icons, back at 372
  with the same four icons; soaked gone at 519 (poison moves to 0.870), P2's poison at 549, the sword at 578, the last
  P1 icon with the round's end at 938. Windowed `status-icons`: the drop and haste boxes full (441 / 441 pixels) on
  three runs, identical (mean difference 0.0), none in the run without forces.
- **Checks** (2027-01-02, `programs/Recomp-p9b`): merge of step 4: translate 8.8 s, build 29.7 s, `status-side` 83.5 s,
  `effect-side` 78.9 s (both pass); step 14: build 27.7 s (incremental 7-20 s), `ctest -R '^opga_'` 54 / 54 (4.6 s,
  `opga_status_hud_tests` new), check-tables 482 / 482 (1.1 s), check-sites 394 / 394 (0.9 s), m1 gate FINISHED (0.9 s),
  `mods-check` headless 50 / 50 (12.5 s, `hud-icons` new); game `status-icons-lines` 39.2 s, windowed `status-icons` 61
  s (four runs of 15-16 s), windowed `pause-item` 74 s and `stage-pages` 52 s (both pass); the RQ11 runs 18.2 s and 17.6
  s. No translate for step 14 (no site), no `dotnet test`.

### Step 15: spawning and appear lists

Goal: mods put items into the stages' lists, change when and what the spawner drops and spawn items and hazards from
scripts (A.11 spawning rows).

- `mods/item_appear.{h,cpp}` and `mods/points/item_spawn.{h,cpp}`:
  - L10 on the loaded stage data (RQ15a: the `StageTable::SetData` call in `Stage::RelocateObjectRecords` `8005FC14`
    and the first `UpdateItemOdds` after it); content `appear = [{ list = "A" | "B" | "C", stages = "all" | [...],
    weight = 0.08 }]` in an item, `content/items/appear.toml` with `[[remove]] item = "vanilla:toadstool"` rows;
    `item.appear` (list keyed by stage, entry, list);
  - `item.drop_level` (filter on `SetDropLevel` `800BC40C`; a content key `[training] items = "entry0"` lets Training use
    entry 0), `item.odds_blend` (filter on `UpdateItemOdds` `800BC150`: wait and blend time);
  - `item.spawning` (veto + event on `SpawnItem` `800BCD80`), `item.spawn` (action: RQ7's sequence, Luau
    `opga.item.spawn(type, x, y, z)`), `item.contents` (filter on `SpawnContents` `800C5EF4`), `item.can_spawn` (veto
    keyed by type inside `PickWeightedDrop` `800C6728`'s CanSpawn switch; based items already take the base's check
    through step 8), `hazard.spawn` (action: the same create path with a hazard type, or `StageObjFirePatch::Spawn`
    `80103724` for the fire patch).
- Item probe: at the anchor the lists A / B / C of entries 0-3 (`appear: entry 0 A 0x101A 0.30 ...`), each spawner
  drop and its point.
- Fixtures `item-appear` (list A only `item-add:crate` weight 1.0 on every stage, list B only `item-add:tonic`, list C
  toadstool removed) and `item-appear-none` (an `appear.toml` with no rows).
- Checks (both probes):
  - game `item-appear`: `versus:p1=0,p2=0,p1cpu=0,p2cpu=0,stage=0xA` with the highest Item Drop for 1200 frames: the
    entry dumps show the lists, every spawner `create` is 0x1300, a crate thrown with `pickup` / `release` gives 0x1301,
    no 0x1019 in any list;
  - game `item-training`: `training` with the fixture's `[training] items = "entry0"`: a spawner `create` line (entry
    2 is empty in vanilla Training, RQ6 / entities/battle-items);
  - game `item-appear-identity` (identity): `item-types-identity`'s inputs with `item-appear-none` and without: equal
    dumps and lines;
  - `stage-random`, `stage-training`, `stage-hazard`.
- Fast tier with translate; game cases `item-appear`, `item-training`, `item-appear-identity`, `stage-random`,
  `stage-training`, `stage-hazard`.

As built (2027-01-02, branch `mod-p9-s15`, on step 12 `55686a9`):

- **Files.** `runtime/{include,src}/mods/item_appear.{h,cpp}` (pure: the plan over `items::Live()` and the stage
  registry, `appear.toml`, the table edit on a byte buffer; in `opga_registry_tests`, `TestItemAppear`),
  `runtime/src/mods/item_appear_guest.cpp` (six always-attached runtime wraps, `runtime:item-spawn`, the actions, the
  probe's dump), `runtime/src/mods/points/item_spawn.{h,cpp}` (the points, `points::BindItemSpawn`); `item_content` reads
  `appear` (`AppearRow`, kept per entry with every mod's rows) and skips `content/items/appear.toml`; `opga.item.spawn` /
  `opga.item.spawn_hazard` in `script_item.cpp` (capability `item`); `item_behaviour::SetContentsHook` (its SpawnContents
  wrap calls it first); `mods/boot.cpp` (plan after item behaviour, `Attach` + `BindItemSpawn` before the freeze, the
  report sink); `sites.toml` 5 new wrap rows (check-sites 396 -> 401) and `StageObj::Create` moved from the item probe to
  item spawning (the probe observes it through `item_appear::SetCreateObserver`, as step 12 did for ApplyItemEffect);
  fixtures `item-appear`, `item-appear-none`; game cases `item-appear`, `item-training`, `item-appear-identity`.
- **RQ15a** (Ghidra, read-only): `StageTable::SetData` 80129AA8 is `stw r3,-0x7660(r13); blr`; its only call is at
  8005FC3C in `Stage::RelocateObjectRecords` (r3 = .obj_reg + 0x120), from `UnpackStageSetupData` 8012B224, once per stage
  load; `StageTable::Reset` 80129A94 (ChangeStage 80064180, Stage Init 8006453C) zeroes r13-0x7660 / -0x7664 / -0x7668.
  The index r13-0x7664 is written only by `SetAppearIndex` 80129A44 (all five calls inside `SetDropLevel`: 800BC4BC,
  800BC4C8, 800BC504 index 2, 800BC4F8, 800BC510 index 0), `SelectAppearIndex3` 80129A24 (from UpdateItemOdds 800BC1B4) and
  Reset. `StageItemDrop::Update` 800BD348's round-start block (work +4 bit 1, armed by 800BC0FC from ResetForNextRound
  8005E2DC / ResetItemSpawner 8005D99C) runs SetDropLevel (800BD390), `RollContents(0x1000, 0)` / `(0x101A, 0)` (800BD39C /
  800BD3A8), clears bit 8 and drops min(limit, points) items; `UpdateItemOdds` is called every frame (800BD7AC) and returns
  at once outside battle types 1-4. So the first blend is at least 45 s after the round start, long after SetData.
- **The loader thread** (seen in a run): `SetData` runs on the stage loader's guest thread, not the game fiber; the first
  build ran `item.appear` there and the script host stopped the game ("item.appear was called off the game fiber"). So
  the content's rows are applied in the SetData wrap (data only, no script), and `item.appear` and the report lines of
  that load run once at the next `SetDropLevel` (the first round start, game fiber, before RollContents and the drops).
- **L10 as built.** Removes (`[[remove]] item`, optional `list`, `stages`; every hidden item entry) from entries 0-2;
  adds into entries 0 and 1 (a type already there gets the weight; a full list a report error "stage <id> entry <n> list
  <L> is full (<cap> pairs): <item> (<mod>) not added"); `item.appear` per entry 0-2 and list; in an edited list of entry
  1 the types also in entry 0 first (UpdateItemOdds writes its matches at entry 1's slot index: a hole otherwise) and the
  slots past the count zeroed (the blend reads entry 1 to the capacity, not the count). The edit is idempotent (a second
  SetData of the same table changes nothing). Stages are stage string ids (`"vanilla:arb_a"` or `"arb_a"`, extended ones
  by id), matched against battle parameter +0x10. `[training] items = "entry0" | "entry1" | "entry2"` is a key of
  `appear.toml` (the plan's "content key"; the last mod's wins, with a warning).
- **Points as built** (`mods/points/item_spawn.h`): `item.appear` (list, entries = weights, adds by item string id);
  `item.drop_level` (filter, the entry 0-2 after SetDropLevel's base, writable `limit` +0x10 and `interval` +0x84; a
  changed entry goes through `SetAppearIndex` so its bound check holds); `item.odds_blend` (filter on the blend length
  +0x90, writable `wait` +0x88, on the first UpdateItemOdds call after each SetDropLevel); `item.spawning` (veto) and
  `item.spawned` (event) at the `StageObj::Create` inside `SpawnItem` (the rolled type and position; a denial creates
  nothing and SpawnItem returns 0, whose own `li r3,1` at 800BCEE0 ignores Create's result); `item.contents` (filter: the
  queued type in the container's history ring, rewritten before the base; a chest, or a type based on it, ring A at Stage
  +0x8AC / +0x8B0, any other ring B +0x8A0 / +0x8A4; Stage = *(0x803F85B0); Get(-1) = data[(index + 1) & 1]);
  `item.can_spawn` (veto per pair of a `PickWeightedDrop` roll: a denied pair's type reads as the `previous` argument for
  the call, which the game disables, and a denied result becomes 0xFFFF; the spawner's list-A roll in SpawnItem has no
  CanSpawn step, so `item.spawning` is its veto). `item.spawn` / `hazard.spawn` are C++ functions (`Spawn`, `SpawnHazard`)
  and Luau `opga.item.spawn(type, x, y, z[, yaw])` / `opga.item.spawn_hazard(type, x, y, z)` (type a number or a string
  id): RQ7's desc sequence on a scratch stack below the caller's r1, a type whose record keeps its desc (flags 0x200000,
  P224) refused; the vanilla fire patch 0x1107 through `StageObjFirePatch::Spawn` 80103724(pos).
- **Checks changed from the plan.** `item-appear` runs on Eden Rock day (0xC) instead of 0xA (step 12's reason: 0xA's
  tornado throws and breaks items) with `items=1` (Lots); "list C toadstool removed" became the toadstool out of every list
  (it is a list-B type; the case asserts no 0x1019 in entries 0-2); list A / B "only" the crate / tonic are `[[remove]]`
  rows of the vanilla types. `item-training` also runs Training without a mod and asserts the game's entry 2. The identity
  case compares the appear dumps, drop-level lines and setup creates and the kind of each drop (drops are random).
- **Seen in the runs.** `item-appear` (mrj_a, 3 entries): entries 0 and 1 A `0x1300 1.00`, B `0x1301 1.00`, C vanilla
  (entry 0 meat 0.30, sword 0.30, shoes 0.15, shield 0.15, Den Den Mushi 0.10; entry 1 0.10 / 0.50 / 0.20 / 0.10 / 0.10);
  Lots: `drop level: battle type 1 setting 1 entry 0 -> 0 limit 4 interval 3.333`, four crates at fight frame 1 at points
  0-3, `odds blend: battle type 1 wait 45.000 blend 45.000`; P1's crate broke at 371 into a tonic 0x1301 (`contents: ...
  flags 0x1 queued 0x1301`); the script's fire patch (through StageObjFirePatch::Spawn) and tonic were created.
  `item-training`: without a mod Training selects entry 2 (`drop level: battle type 0 setting 0 entry 2`; mrj_a's entry 2
  A = chest 0.60, box 0.20, barrel 0.20, so items do drop in vanilla Training on Eden Rock: chest, box, barrel seen), with
  `[training] items = "entry0"` entry 2 -> 0 and crates. The anchor's dump comes before the round start (index still 0).
- **Checks** (2027-01-02, worktree `programs/Recomp-verify`, translator already at step 8's remap; all game cases headless,
  no build lock): translate 7.9 s (5 new sites); build 105 s (the branch's first in this worktree) / 26 s (the fiber fix);
  check-tables 571 / 571 (1.1 s); check-sites 401 / 401 (0.9 s); `ctest -R '^opga_'` 51 / 51 (4.5 s); `mods-check` headless
  49 / 49 (9.2 s); m1 gate FINISHED (0.9 s); game `item-appear` 47.5 s and 46.7 s (the first run, before the fiber fix,
  stopped at the off-fiber `item.appear` in 3.5 s), `item-training` 53.9 s / 53.6 s (two runs each), `item-appear-identity`
  103.0 s (two runs), `stage-random` 34.7 s, `stage-training` 20.8 s, `stage-hazard` 69.8 s. No `dotnet test` (no
  translator change).
- **Not built**: adds into entry 2 (the special-game entry, phase 8; Training's entry 2 stays vanilla unless a mod moves
  Training to entry 0 or 1); the appear lists of a stage file loaded without `SetData` (none found); `item.appear` for a
  table loaded between two round starts of one battle (the hook runs at the first round start after each load).

### Step 16: support pages and the chart icon

Goal: a visible extended support is picked in the character select and shown in the Command Chart.

- `mods/support_pages.{h,cpp}`, `mods/support_pages_overlay.cpp`: `select.supports` (A.4): the support cells of the
  character select (`UpdateAllSupportList` `801B8208` and the other loops to 0x36 over 0xB4-byte cells) and the All
  Support list (`KSSupportList::BuildTypePages` `801BB834`, ids 0-0x32 into 6 pages x 28 cells of 0x2C): the vanilla
  pages unchanged, extended supports on runtime pages (the I10 pattern: Z switches, an indicator, a mouse-menus view);
  RQ16a: free picture indexes of the support icon group for runtime-owned pictures (as phase 6 RQ8), served by the
  runtime-tier `TexMan::Get` handler. `support.icon` (provider on `CommandList` `DrawRow` `8016202C`: icon id + 0x86,
  `cmpwi 0xBD` at `80162A3C`).
- Fixture `support-add` gains `visible = true` and an icon PNG.
- Checks:
  - windowed `support-select-list` (3 runs and one without the fixture): `fighter_select` with presses to the support
    list and Z, a capture: the runtime page with the support's icon;
  - headless `support-select-pick`: `fighter_select` with presses choosing the extended support, `stage_select`'s exit,
    `ko:p2@frames=300`, the item probe's `create: type 0x203F` after a `support:p1` force;
  - headless `chart-support-icon`: `versus:p1=0,p1support=support-add:hotpearl` with `DIRECT_CHART_PAD` until the chart
    row draws: the provider's answer line;
  - `chara-select-list`, `chara-select-pick`, `chart-base`.
- Fast tier with translate; game cases `support-select-list`, `support-select-pick`, `chart-support-icon`,
  `chara-select-list`, `chara-select-pick`, `chart-base`.

As built (2027-01-02, branch `mod-p9-s16`, with P223; `runtime/include/mods/support_pages.h`, `runtime/src/mods/support_pages.cpp`
(four runtime-tier handlers, a module of the `TexMan::Get` runtime tier and the provider `support.icon`, owner
`runtime:support-pages`), `runtime/src/mods/support_pages_layout.cpp` (the runtime lists: pure), `runtime/src/mods/support_pages_overlay.cpp`
(the indicator) and its call in `settings_overlay.cpp`; `texman_runtime::CurrentCpu` (the register file of the lookup a module
answers); `[support]` `icon` and `[unlock] default` in `mods/support_content.*`; a support's `visible = true` honoured in
`mods/registry.cpp`; the support rows of the extended record from `[unlock] default` (`extended_record.cpp`,
`extended_record_sites.cpp`); `mods::Boot`; four `wrap` rows in `projects/opga/sites.toml`; `opga_support_pages_tests` (new),
`opga_support_tests` (icon, unlock); fixture `support-add` (visible, icon, open) and the new fixture `support-names`; the headless
case `support-pages` and the game cases `support-select-list`, `support-select-pick`, `chart-support-icon`, `support-names` of
`tools/mods-check.mjs`; `docs/test-entry.md`, `runtime/tests/mods/README.md`):

- **RQ16a** (Ghidra `opga`, read-only, 2027-01-02, through the ghidra-mcp agent; all read from code). Sprite k of the select is
  work +0x228 + 0xB4 k (word 0 bit 0 hides it; `KSSprite::Draw` draws a picture only when +8 == 1).
  - **The own list** (state 3): `BuildOwnSupportItems` 801BBAD0(work, side, fighter) reads `GetOwnSupports` 800737CC (rows of
    0x20 at 0x802EF140), lists an id when `KSRecordQuery::GetSupportOwnerState` 80193844 (record +0x11EC + 0x10 id) is open
    (`IsStateOpen` 80076F0C: 0 or 1) and writes per row s of side p: item +0 value (work +0x32C5C + 0x948 p + 0x2C s; +8 = 1;
    0x36 the "All Support" row, whose name is 0xBC), the portrait sprite k = 0x52 + 0x36 p + s (group 7, +0x10 = id, 801BBC34),
    the type label k = 0xBE + 0x36 p + s (group 5, `GetSupportGroup` 80073758 + 0x71) and the name k = 0x131 + 0x36 p + s (group
    5, id + 0x85, 801BBC38 / 801BBC40). The state-3 decide writes the settings block side +0xC at 801B670C with no record query.
    The eight loops to 0x36 over 0xB4-byte sprites (801B4904 ...) walk these rows by slot, not by id. Group 7 is read only at a
    support id (0-0x32) and 0; no code reads its indexes above 0x32.
  - **The All Support list** (state 4): KSSupportList L = work +0x33EEC + 0x22F4 p: +0 its KSMenuCursor (data +0x14; +0xC & 8 the
    cursor moves), +8 the page (0-5 = the type; written only by `ScrollToPage` 801BAD60, at 801BB028), +0xC / +0x10 the five-line
    window, +0x14 + 4 g the counts, cells +0x2C + 0x4D0 g + 0x2C i (28 a page: +0 id, 0x37 closed; +8 1 open / 3 closed;
    +0x1C / +0x20 the cursor point), names k = 0x2ED + 0xA8 p + 0x1C g + i (index 0x85 + id, 0xBB "????"), type icons k = 0x19D
    + 0xA8 p + 0x1C g + i (0x78 + g), tabs 0x449 / 0x43D + 6 p + g. `KSSupportList::Init` 801BBF20 is called by HandleDecide case
    3 at 801B6540 on every open with r3 L, r4-r7 the tab, second tab, name and icon sprite bases, r8 5, r9 0x7E, r10 0x71 and on
    the caller's stack 0x85, 0x78, 0xBB, side, fighter; it allocates nothing, never touches L+0, L+8 or the tween handles, runs
    `BuildTypePages` 801BB834(L, side, fighter) (ids 0-0x32 by `GetSupportGroup`, open first, closed as 0x37; 0x23 / 0x1E / 0x14
    / 0x22 only for fighters 0x11 / 0xE / 0xA / 0x10) and sets up the sprites of each page's cells. Then `OpenPage`
    801BB404(work, side, -1, 0) and the cursor's state function `WaitListTransition` 801B7C4C, which hands the page's cells to the
    cursor. `UpdateAllSupportList` 801B8208(cursor): left / right `ScrollToPage` (sound 0x29), A (trigger 0x8000) on a cell with
    +8 == 1 writes settings +0xC = the cell's id (801B8728) and commits the entrant, else sound 6; B back to state 3. The pad is
    port 0 with one human picker, else the side; Z (0x80000) is read by no code of the select (801B0000-801C9000). The selected
    line's name is tinted 7F,00,00, the others 7F,60,00 (flag 0x20 modulates the picture); no code hides the lines past +0x10.
  - **The chart's support row**: `CommandList::DrawRow` 8016202C, row type 0x1F, support = `GetPlayerSupport` 8005A43C(this
    +0x18) = *(*(0x803F85A0) + 0x6C + 4 player); `addi r0,r3,0x86` / `cmpwi r0,0xBD` (80162A38 / 80162A3C): an id from 0x37 draws
    TexMan::Get(0xB, 0xBC) at 80162A4C (return 80162A50), otherwise (0xB, id + 0x86) at 80162A68; `cmpwi r3,0x36` at 80162A58
    only skips the "All Support" id. `KSSprite::DrawPicture` 801C8488 keeps the sprite in r29 (801C84B0) and reads +0xC / +0x10
    right before TexMan::Get at 801C84C4 (return 801C84C8). `GetSupportGroup` reads support.entry +4 through its table site
    80073760, so an extended id gets its base's type.
- **P223: no group 5 index is taken.** The runtime writes the base's picture indexes into an extended row's sprites (the own
  list's portrait = the base's id, name = 0x85 + base; a runtime list's names = 0x85 + base) and keys the name sprite: the
  pictures module answers a `DrawPicture` lookup (return 801C84C8) of a keyed sprite (r29) whose +0x10 is still the written
  index with the support's icon, a record of its PNG fitted to the base's name picture (group 5, 0x85 + base), else the base's
  name shows. An id of 0x40-0x4F no longer draws a Tournament face (0xC5-0xD4), one from 0x50 no longer a character page face
  (0xD5-0xEE), and the chara pages, the costume picker's labels and the Tournament faces keep their indexes. Keys are dropped
  when the row or list is built again and answered only while the select's state function is KSCharSelect code.
- **Runtime lists** (the I10 pattern on the game's own pages): the visible extended supports (`visible = true`, honoured for
  supports now) fill the six typed pages of a runtime list (their base's type; open ones first, closed ones as 0x37 "????";
  list k holds the supports (k - 1) x 28 .. of each type; `ListCount` = the most of one type over 28, rounded up). Z while the
  list rests (its state function runs and the cursor's move flag is clear) steps the side's ring (vanilla, 1 .. n): Init again
  with 801B6540's arguments, `OpenPage`(work, side, -1, 0), cursor +0x18 = 4, +0x108 = `WaitListTransition`, sound 0x29; the
  wrap of BuildTypePages writes the runtime list's cells and counts after the game's body (and moves L+8 to the first filled
  page); the wrap of Init keys the names after its body. The game's own Init (every open from the own list) resets the side to
  the vanilla list. A on a runtime cell is the game's pick. The open state is the extended record's row word +8 (the All
  Support word, record +0x11F0) of the current record (*(0x803F85F0)); a new `[unlock] default = "open" | "locked" | "hidden"`
  writes both state words (+4 the own list, +8 All Support) of a visible support's default row (0, 2, 3), as a fighter's does.
  Indicator "Z  Supports k / n" above the side's list (0.02-0.30 or 0.70-0.98 x 0.150-0.190 of the picture) while the list took
  input in the last 0.2 s.
- **`support.icon`** (`ProviderPoint<std::string, IconCtx, std::string>`, keyed by the support's string id, context player / id /
  stringId, the answer a PNG path, empty for none, default `[support] icon`; a hub point for runtime and bundled owners, no Luau
  binding): used for the select's names and the chart's support row. The chart module answers TexMan::Get(0xB, 0xBC) from
  80162A50 when the row's player (r30 +0x18) has an extended support, with the PNG at the size of the "Cannot be called."
  picture (seen: 136 x 23). Logged once per answer: `[mods] support.icon: P1 support-add:hotpearl (0x40): icon.png (chart row,
  group 0xB index 0xBC from 0x80162A50; record 0x8194A420)`.
- **Seen in the runs.** Support-select-list: the All Support list opens on page 0 (Dash Type, every vanilla line "????" on a
  fresh card); Z gives `P1 list 1 of 1: page 1; 1:0x40/1` and the Gun Type page with hotpearl's white icon as a solid red block
  on line 0 (the cursor's line; 3,914 of 4,264 pixels of the box red, 334 without the mod), the same on three runs (difference
  0.0); without the fixture Z does nothing and the list equals the fixture's before Z (0.0). Support-select-pick: `A on page 1
  line 0 (0x40 support-add:hotpearl, state 1)`, `P1 picks support-add:hotpearl (0x40) on runtime list 1`, the battle's
  `support:p1` force calls support 0x40 and the object of type 0x203F is created at fight frame 60, `support/s40.pac` read.
  Support-names (P223): `own list row 0: support-names:far (0x50) as vanilla:prl's pictures (name 0xD5 -> 0xA2, portrait 0x50
  -> 0x1D)`; the own list shows Pearl's portrait and the icon as a red block (4,733 of 4,830 pixels red, 0 magenta), cell 0's
  magenta face is unchanged by the open list (5,102 of 5,112 magenta before and with it, difference 0.0), three runs.
- **Not built / not reached:** the mouse-menus view of the support lists (Z has no pointer item); a support portrait of its own
  (group 7: the base's); the Luau binding of `support.icon`; a second human picker's list (side 1) and the Tournament (OpenPage
  forces sel -1 there) were not run; after B from a runtime list the next open starts on the vanilla list; the Treasure and
  adventure pictures stay deferred (phases 7 / 8).
- **Checks** (2027-01-02, `programs/Recomp-p5c` on `mod-p9-s16` from f35e077): translate 22.6 s (the translator rebuilt, stale)
  and 7.6 s (the four wrap rows); build 105 s (first) / 13-22 s; check-tables 571/571, 0 open runtime literals (1.2 s);
  check-sites 410/410 (0.8 s); m1 gate FINISHED (0.9 s); ctest `^opga_` 57/57 (4.6 s; `opga_support_pages_tests` new);
  `mods-check` headless 52/52 (9.6 s; `support-pages` new); game `chart-support-icon` 20 s, `support-select-pick` 51 s,
  `chara-select-pick` 46 s, `chart-base` 21 s (headless); windowed under the build lock `support-select-list` 56 s (three runs
  and one without the mod), `support-names` 40 s (three runs), `chara-select-list` 35 s, `chara-pages` 63 s. No `dotnet test`
  (the translator did not change).
- **P245 (2027-01-02): the pixel half of `support-names`, the capture of `chara-select-list`.**
  - `support-names`: row 0 of the own list is the cursor's line, whose tint 7F,00,00 turns the white icon and the
    magenta face alike into a solid red block, so "0 magenta" held with the P223 defect too (the own-list name index
    rewrite in `BuildOwnSupportItemsEntry` commented out: 4,420 of 4,830 pixels red, 0 magenta) and only the log line
    caught it. The case now follows the red block of row 0 (`redBlob`: the largest 4-connected block of R >= 230, G and
    B <= 30 with a pixel in the row-0 box, within 0-0.35 x 0.35-0.65 of the picture) and measures its long / short axes
    from its second moments (the list is drawn tilted; the cannon covers the block's lower edge in both builds): the
    fixed build's icon is a bar of 127 x 56 px (aspect 2.28, short axis 0.056 of the picture's height, 7,070 px), the
    defect's face 0xD5 a square of 119 x 98 px (aspect 1.21, short axis 0.098, 11,641 px). A block under aspect 1.8 or
    over 0.075 of the height fails. The scratch defect failed the pixel half on its own (three "red block is not the
    icon's thin bar" problems beside the three "keyed name sprite did not draw the icon" ones, 41 s), reverted
    afterwards.
  - `chara-select-list`: the P215 verifier's failure (cells 1 / 7 / 9 / 15 off the no-mod page, 20.1 on cell 15) is the
    1P cursor on cell 8 (Vivi, `p1=20`): its crossed bones turn about 1.5 s, then rest about 0.6 s in the same pose
    (rest to rest about 2.1 s), and turning they sweep over the cores of its four neighbours 1, 7, 9 and 15 (up to 43
    over a core between captures 0.5-0.8 s apart, up to 89 over a tenth of it); the page never settles. The one capture
    4 s after the scene change agreed across runs only while every run drew the same frame then. Also seen: with another
    process busy on 24 threads, the boot shaders compile past the scene change and the startup screen ("Compiling
    shaders, please hold on: 1841 remaining") covered the select until 12-16 s after it (8 threads: gone by 4 s; once,
    in three of four runs, also past 6 s without a burner while other work ran on the machine); the game runs on below
    it. With another worker's 24-thread burner and four headless games running as well, the queue drained at about 8
    pipelines a second and the screen stayed for minutes. The case now takes a burst of 24 captures 0.15 s apart from 4
    to 7.45 s (a whole rest falls in it) and compares, per run, the first capture of its quietest pair of successive
    captures (every face within 2 of the next: the cursor at rest; seen 0.6-0.7, the rest pose equal across runs, 0.48
    at most), leaves out captures of the startup screen (face cores' mean under 12: 0.6 on the screen, 69-70 on the
    page) and starts the burst once the select is queued and the runtime's new line `[runtime] startup screen gone
    (presented frame N)` (`settings_overlay::Draw`, once per boot) is out; a run waits up to 150 s for both (90 s
    before), else the case reports that it "did not reach the select queued and the startup screen gone". Thresholds
    unchanged: at rest, run 1 against the page without the mod 66.2 / 11.5 / 59.4 at cells 2 / 7 / 9, 0.5 at most
    elsewhere.
  - Checks (2027-01-02, `programs/Recomp-p5c` on `mod-p9-s16` from 5a18127; the runtime gained one log line): translate
    17 s; build 21 s; check-tables 571/571 (1 s); check-sites 410/410 (1 s); ctest `^opga_` 57/57 (7 s); `mods-check`
    headless 52/52 (10 s, 22 s again at the end); m1 gate FINISHED (1 s). Windowed under the build lock: `support-names`
    5/5 (40-42 s each; row 0 a 127 x 56 px bar, aspect 2.27-2.28, in all 15 runs); `chara-select-list` 5/5 (251 s and 85
    s on a loaded machine, another worker's 24-thread burner seen during the second, 74 s beside this worker's 16-thread
    burner, 41 s and 41 s; the pages chosen between 4.6 and 7.3 s, the three runs within 1.3 of each other, against the
    page without the mod 66.1-66.5 / 11.5 / 59.4 at cells 2 / 7 / 9 and at most 1.3 elsewhere).

### Step 17: docs

- `docs/mod-system-design.md`:
  - 17.11 "Phase 9 as built": L1-L13 and what changed while building;
  - pointers from 8.1 (the `status`, `item_effect`, `item`, `hazard` and `support` rows), 8.2 (the new id ranges),
    8.3 ("Status and item-effect slots stay fixed", the item counts, R10e), 12.2.7 (extended supports), 12.8 items 1-5
    (the particle-bank correction of L5, the appended records of L7 in place of the `LoadStageTable` hook, the `remap`
    of L8, the appear lists of L10), A.10, A.11, A.17 (`status.route`, `item_effect.route`, `status.effect_banks`,
    `item.types`, `item.find_hit_type`) and A.4 (`select.supports`);
  - 18.1: the phase 9 row marked done with a pointer to 17.11; 18.2 "Checks left for implementation": contact, water
    and cleanse without a direct entry (step 10), R10f (a written support with an added state);
  - the "Not built" list and the deferred lists of this plan.
- README, STATUS and CONTRIBUTING: status, item effect, item, hazard and support content (keys, ids, bases,
  `acts_as`, appear lists), the new points, `tools/spd.mjs`, the forces and probes of L12.
- Shared vault `@recomp`: a phase 9 entry on `projects/opga.md`; the `remap` quirk (a jump table keyed by an id
  served for derived ids by remapping the switch input) and the side-block pattern for fixed object fields on their
  concept pages; `obsidian-wiki memory sync --vault @recomp`.
- OPGA vault: RQ1-RQ11 and the step RQs filed by their steps (entities/status-effects, entities/battle-items,
  entities/support-data); this step checks that `index.md`, `log.md` and `hot.md` were synced.
- **The phase tier**, once: build, `ctest -R '^opga_'`, `dotnet test`, check-tables, check-sites, the m1 gate,
  `mods-check headless`, every game case phase 9 added, plus the cases of the areas it touches: battle and tables
  (`battle`, `table-relocated-battle`, `quirk-edit`, `registry-probe`, `table-registry`, the `registries*` headless
  cases, `fresh-save`), files (`archive`, `archive-many`, `pack`), stages (`stage-base`, `stage-reskin`, `stage-hazard`,
  `stage-random`, `stage-training`, `stage-gimmick`), fighters and supports (`chara-base`, `chara-files`,
  `chara-select-pick`, `chart-base`), AI (`ai-identity`), sound (`sound-battle`), scripts (`scripts-api`,
  `scripts-capability`), the overlay (`pause-item`, `stage-pages`), and `mods-check guard` with a `guard-items` case
  (the guard build with `item-add`, `status-add` and `support-add` on the `item-type` and `support-add` entries, 0
  misses), because the item steps change which rows of the relocated tables the game reads. Credits, cli, controls, m3
  and m10 only if a step changed what they cover (none planned).

As built (2027-01-02, branch `mod-p9-s17` from `5ac7a42`, worktree `programs/Recomp-p5`; ledger P216 and P241):

- **Docs.** Design 17.11 "Phase 9 as built" (one item per step with its commits and merges, the fix points, what is
  not built, and the "Supersedes" item of P241: 17.10 item 4, 17.8 items 13 / 24, 17.7 item 20, each checked against
  `mods/chara_content.{h,cpp}`, `projects/opga/tables.toml` R10e and `projects/opga/sites.toml`), the design's status
  line, 18.1 (phase 9 done, phases 7 and 8 deferred by the user, "Open after phase 9", P223 settled) and 18.2 (R10f's
  writer, the status behaviour checks without a direct entry); `README.md` (the phase 9 content, points, tools and test
  switches), `STATUS.md` (the I8 row, the phase 9 section, "Next"), `CONTRIBUTING.md` (the phase 9 files and their
  checks). The body pointers the plan lists for 8.1-8.3, 12.2.7, 12.8, A.4, A.10, A.11 and A.17 are 17.11's opening
  sentence ("where the result differs ... this list wins"), as 17.10 did for phase 6. The shared and OPGA vaults are
  not edited by this step (the orchestrator files them from the report).
- **`guard-items`** (`tools/mods-check.mjs`, guard mode): one root with `item-add`, `status-add` and `support-add`, the
  guard build runs `item-type`'s firepot and crate entries (spawned on P1, picked up, thrown at P2 on Eden Rock day) and
  `support-add`'s hotpearl call; each run asserts its create / held / support lines and 0 guard misses.
- **`item-based` updated.** The case still expected the meat's 5 % heal from the tonic (step 8, before step 12); since
  step 12's data defaults the tonic's own `touch = { heal = 0.2 }` answers the touch in place of the meat's case, so the
  merged tree heals 20 % (seen: 195 -> 0 of 2600, clamped to the HP taken). The remap proof is the touch itself (the
  unmodified build has no touch line) and the shared pick-up timer; the heal check now expects the tonic's 20 %. Step
  8's "Not built" line about the 5 % is out of date since step 12.
- **The phase tier** (the user's rule: the fast tier, every phase 9 game case and `guard-items`, no whole suite). Not
  run: `dotnet test` (no translator change since step 9's, which ran it), `mods-check all`, credits, cli, controls, m3,
  m10, cheats-check, mouse-menus-check, adventure-save-check, m6-m9, i5-check, the other guard cases and the phase 6
  area cases of the plan's list beyond those named below. Times are wall times of one `mods-check` process per case
  (`OPGA_MODS_CHECK_ONLY`), one at a time; the first six headless cases ran beside the guard compile and every case beside
  other workers' runs (CPU at 80-100 %), so times are above the steps' own.

| Check | What | Result | Time |
|--|--|--|--|
| translate, build | `tools/build.ps1 -Stage translate` (translator rebuilt, stale), `build/all.ps1 build` | exit 0 | 25 s + 106 s |
| check-tables | `node tools/check-tables.mjs` | 571/571 (84 tables, 71 relocated, 282 quirks: 251 rewritten, 31 kept; 537 instructions; remap census 283), 0 unlisted, runtime literals 21 (0 open), region `0x81800000` +0x1165A0 | 1.5 s |
| check-sites, m1 gate | `node tools/check-sites.mjs`, `node tools/m1-gate.mjs` | 436/436 (226 platform, 210 wrap); FINISHED | 1.1 s, 1.0 s |
| ctest | `ctest --test-dir build/native -R '^opga_'` | 59/59 | 14 s |
| `mods-check` headless | every headless case | 53/53 (before and after the step's edits) | 70 s / 37 s |
| game cases phase 9 added (headless) | `force-status` 112.3, `force-effect` 75.0, `force-item` 71.1, `status-side` 83.1, `status-identity` 87.1, `status-script` 41.2, `status-edit` 40.0, `status-script-identity` 86.9, `effect-side` 77.8, `effect-identity` 86.5, `status-icons-lines` 38.6, `item-type` 84.1, `item-types-identity` 126.3, `item-based` 79.5 / 66.1, `support-add` 64.7, `support-identity` 112.2 / 83.2, `status-speed` 82.3 / 67.3, `status-input` 67.1, `status-ai` 53.7, `status-behaviour-identity` 99.2, `effect-filters` 116.8, `effect-filters-identity` 86.6, `item-behaviour` 41.7, `item-behaviour-identity` 82.5, `item-appear` 46.9, `item-training` 53.8, `item-appear-identity` 122.7, `support-select-pick` 52.6, `chart-support-icon` 19.7, `status-look-lines` 57.1, `status-look-fade` 94.4 | 31/31 pass after one rerun each of three: **`item-based`** failed on its stale 5 % expectation (above) and passed with the update; **`support-identity`** failed once (P2 burned 0 times without the mod, once at 467 with it; the known P240 case, being reworked) and passed on the rerun; **`status-speed`** failed once (no `speed: P1 rate` line in the slowed run, so P1 never asked `GetMoveSpeedRate`: the keyboard script had no effect there, the P247 symptom) and passed on the rerun (rate 1 -> 0.5 at 124, dx 0 against 6.079) | 2,560 s (2,344 s and 217 s of reruns) |
| cases of the touched areas (headless) | `stage-hazard` 106.4, `stage-random` 50.9, `stage-training` 30.9, `registry-probe` 45.8, `sound-battle` 51.9 | 5/5 pass | 286 s |
| game cases phase 9 added and `chara-look` (windowed, under the lock) | first batch (CPU at 100 % from other workers): `status-icons` 124.9, `status-look` 137.6, `status-look-identity` 59.3, `support-select-list` 121.6, `support-names` 71.7, `chara-look` 122.4; rerun (CPU at 15-33 %): 60.5, 87.2, 33.1, 56.9, 40.1, 61.5 | 6/6 pass on the rerun. In the first batch all six failed on black captures: the windows still showed the runtime's "Compiling shaders, please hold on" screen (939-1497 pipelines remaining) at 1.5-2 s after the round ran, in some runs and not others (status-icons run 1 drew both icons, runs 2 and 3 nothing; chara-look 10188, 9875, 0 magenta pixels): a load flake of the capture timing, not of the cases. Rerun: status-icons 441 / 441 in both boxes on three runs (difference 0.0), status-look P2 b - r -55.2 / -53.4 / -54.0 against -75.1, the 60-frame glow's tint back at 2.5-7 s, status-look-identity within 1.7, chara-look 9971 / 9969 / 9969 magenta and 0 for vanilla | 977 s (638 s and 339 s) |
| the guard build | `tools/build.ps1 -TableGuard -Stage translate` / `configure` / `compile` | exit 0 | 31.7 s + 134.9 s + 693.6 s (a fresh guard tree) |
| `mods-check guard` | **`guard-items`** (new; headless): firepot 0x1302 row 228 held at 81, crate 0x1300 row 225 held at 81, hotpearl 0x203F created at 60 with 241 updates by 300 | pass, 0 guard misses in all three runs; `build/guard/native/UserData` untouched | 119 s |

The developer's memory card (`programs/Recomp/build/native/UserData/USA`, main checkout) was not used: every run had its
own user data folder under `programs/Recomp-p5/build/mods-check-tmp/`.

## Uncertainties

- The census of step 8 may find type tests whose register is not traceable to a type (a value loaded from another
  object's field); each becomes a `kept` line, and a based item then behaves as "no special case" there.
- `vanilla()` of a replaced vanilla tick (L4) relies on the base body of `UpdateTimedEffects` doing nothing for a slot
  whose active word is 0 besides what the save / restore covers; the identity case of step 7 is the proof.
- Contact passing, water and the cleanse (step 10) have no direct entry (no stage with water is in the checks'
  entries, and the cleanse is Chopper's command 0x17): they are unit-tested and listed in 18.2; a `training` entry on a
  water stage (Stage::HasWater) could cover water if RQ10b finds one.
- RQ11: if the game draws the item-effect icons, the runtime layer must not draw over them; step 14 decides from a
  run.
- An item's particles stay vanilla banks (L5); an item whose base has particles in `item_efc` / `item2_efc` (banks 8 /
  9 of the stage pack, 0x6C / 0x6D) shows its base's.
- Extended supports: the `object_type` rewrite (TQ2) is the first translator use of a 16-bit key; if a tree's proof
  fails, that block stays code and an extended support type is not a support there (its update would not run).

## Decisions taken (2027-01-01)

Taken by the planning worker because the design, phases 4-6 or the standing rules point the way (phases run back to
back without asking). Any can be reopened.

1. **Extended ids above a gap** (L1): hit types 0x20-0xFF because RQ8 makes every value above 0x12 "no status" in the
   vanilla code; statuses from 0x20 to match.
2. **One order across both status arrays** (L2): the tint and the queries must see the newest status wherever it is.
3. **`acts_as` and mirror bits for item effects** (L3): the game's readers of slots 0-9 and of +0x230 already do what
   most new effects want.
4. **Vanilla ticks replaceable by hide-and-run** (L4): the only way to run one case of a jump table alone.
5. **Vanilla particle banks only** (L5): RQ10 leaves no bank; the design's "above 0x6F" is corrected, not built around.
6. **Icons in a runtime layer** (L6): as the design says; the run of step 14 keeps the game's own icons if it draws
   them.
7. **Records into the relocated copies** (L7): RQ2 shows the count and the end word are all the type table needs, so
   the design's `LoadStageTable` hook is not built; `FindInfo` keeps its provider (RQ1).
8. **Based items through a `remap` quirk** (L8): one translator rule serves about a hundred tests and seven jump
   tables, where `as:<id>` flags would need one flag per type and cannot serve the tables.
9. **Appear lists in the loaded data** (L10): one edit covers every stage; the capacities come from the game (RQ6).
10. **Extended supports in this phase** (L11), as phase 6 decision 11 moved them; the runtime takes the mod's `.spd`
    (the I15 rule), the `.spd` tool comes first.
11. **Test switches first** (L12), as the user's standing rule asks.
12. **Steps split and waved**: 17 steps in 6 waves, at most four at a time.

## Open questions (with recommendations)

1. **More than 7 new item models per stage pack.** Recommendation: leave it "Not built" until a mod needs an eighth;
   the change (DataBank config `0x8033BF78`, the release loop of `ReleaseStageData` `8012BA74`) is small but touches
   every stage load.
2. **Mod particle files.** Recommendation: a later piece with a `.ptc` writer; growing the BattleEffect work alone
   gives banks with nothing to put in them.

Neither blocks a step.
