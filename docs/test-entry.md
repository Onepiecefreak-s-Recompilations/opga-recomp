# Direct test entry

Game checks (`tools/mods-check.mjs`, the verifiers' own runs) start at the scene they test instead of walking the menus
with a pad route, and end a battle as soon as they have seen what they need. Two environment switches of the runtime
do it (`runtime/include/mods/test_entry.h`, `runtime/src/mods/test_entry.cpp`); without them nothing subscribes and the
game runs as it always does. Every entry goes through the game's own code: the scene router, the menus' settings block,
the game's damage call.

## The switches

`OPGA_TEST_ENTER=<scene>[:key=value,...]`: when the first menu scene ends (the autoload; with the bundled quick start's
`auto_load_save = true` a fresh card gets its new save first, so there is no card question), the runtime-tier owner
`runtime:test-entry` turns that end into the scene:

| Scene | What happens | Anchor (`+s` pad presses count from) |
|--|--|--|
| `versus` | the Versus settings block is written to root work +0x8BC and the router gets result 6: `SetupMenuBattle` 8007143C and `BuildBattleParam` 80070BB0 build the battle as after the Grand Battle menu | the first `battle.tick` with the round running (parameter +0x180 bit 1) |
| `fighter_select` | the same block, then the Versus character select (3, 8) through the root's ring | the scene change to (3, 8) |
| `stage_select` | the same as `fighter_select`; once the character select has idled for 30 frame points with its first cursor on the grid, the runtime ends the picks the way `KSCharSelectCursor::HandleDecide` 801B59AC does (each cursor +0x18 = 5, +0x1C = 3, +8 = 1, +0x108 = 0; work +0xE8 = the picks, the state +0x39F74 = `StateMoveCursorsOut` 801BF16C) and the game runs its own exit: the lists drop, the faces fade and `StateFinishAndExit` 801BEC3C calls `OnCharSelectDecided` 801AE330, which opens `KSStageSelect` with the block. The cursor starts where the block says (`stage_mode` 2, the default: RANDOM). Each Grand Battle result 6 afterwards logs the block's stage and mode | the stage select's input state 801C9CCC (`menu.update`, screen StageSelect), about 5 s after the first PADRead |
| `training` | the Training block `KSBattleMenu::ApplyExitSettings` 801ADA80 leaves for request 10 (801ADE90-801ADEBC: +0 = 10, +0xCC = 1, +0xD0 = 1 win, +0xD4 = 3 no time limit, +0x74 = 1 the CPU's level, +0xE4 = 0xC, +0xE8 = 0) with the stage the filter `training.stage` answers (phase 5 step 10), written to root work +0x8BC and +0x9C0 (`ReportBattleResult` 80072138 case 10 falls into case 0xB), and router result 10: the case of 6, where `SetupMenuBattle` makes series type 3 and `BuildBattleParam` battle type 0 | as `versus`; it also logs `[test-entry] training: type .. stage .. wins .. time .. p1 .. p2 .. flags ..` (battle parameter +4, +0x10, +0x18, +0x54, +0x7C, +0x80, +0x180) |
| `main_menu` | router result 0xC: the main menu (3, 6) | the scene change to (3, 6) |
| `captain_select` | the main menu; the anchor is set when the top menu takes input, so `+0.3:A:0.2` opens the captain select by the game's own input. With `reset=1` the runtime then decides on RESET (KSCapSel work +0x53C = 5 and the latched A) once the list stopped | the main menu taking input |
| `dump` | nothing changes; each Grand Battle result (6-10) logs the settings block: record what the menus write before adding a new entry | none |

Keys of `versus`, `fighter_select` and `stage_select`: `p1`, `p2` (character ids), `p1cpu`, `p2cpu` (0 human, 1-4), `p1support`,
`p2support` (a support id, or since phase 9 step 9 a string id of the support registry: `p1support=support-add:hotpearl`,
`vanilla:prl`), `p1costume`, `p2costume`, `wins` (1-3), `time` (60, 99, 0 none, 10, 30), `stage` (an id, decimal or `0x..`; the stage
mode becomes 0, fixed; for `fighter_select` and `stage_select` a vanilla stage the save has locked, state 2 or more from
`GetStageState` 801936BC, is refused: the stage select lists no cell for it and its `StateSetupCursor` 801C9FE4 would
put the cursor on item -1 (P196; its first reader, `StateWaitFirstCursor` 801C9E4C, would pass that item's float to
801936BC at 801C9F88 when the cursor first arrives, before any A), so the stage mode becomes 2 and the log says `<scene>: stage 0x.. has state .. on this
save ...`; a new save locks 1, 2, 5, 6, 9, 0xA, 0xD-0x11 and 0x13), `stage_mode` (0 fixed, 2 random, 3 random each round), `items`, `gauge`. `training` takes the keys of the fighters (`p1`, `p2`, `p1cpu`, `p2cpu`, the supports and costumes); wins, time and stage are
Training's own. A Training round has no end: a deadly hit leaves 1 HP (`ko:p2` gives `hp taken 0 -> max - 1`). The defaults are the block the menus
wrote on the old battle route (recorded with `dump`): Luffy against the CPU's Crocodile (level 1, support 0x12), one win,
60 s, random stage.

`stage` takes any id the registry knows, the extended ones too: `versus:stage=0x40` plays the first hidden stage of a
fresh id map. Since phase 5 step 2 it also takes a string id of the stage registry, `versus:stage=<mod>:<name>` (or
`vanilla:<code>`), resolved through the live registries when the settings block is written (`[test-entry] stage
<mod>:<name> = 0x40`); a name that is no entry logs a line and stage 0 is used. `PrjRoot::PickStage` 80071848 returns the settings block's +0xE4 unchanged for stage mode 0 (no range
check, no mask: `lwz r3,0x7CC(r4)` 80071860), so the id reaches the battle parameter (+0x10) and StageMan (+4) as it
is; the registry fills its table rows, hook record and quirk flags from its base (docs/mod-system-phase5.md step 1).

`p1` / `p2` take a string id of the character registry too (phase 6 step 1): `versus:p1=<mod>:<name>` (or
`vanilla:<code>`), resolved when the settings block is written (`[test-entry] p1 chara-base:luf = 0x20`); a name that is
no entry logs a line and the key's default is used. The side's +0x18 (the value `KSTopMenu::SetSecretAttackValues`
801CF758 leaves: 1 Gum Gum Cannon) is 1 for Luffy and for a fighter with the `gum_gum_storm` flag, else 0. The settings
block's character word reaches the fighter's +0xC unchecked, and the registry fills the fighter's table rows and quirk
flags from its base (docs/mod-system-phase6.md step 1). Since phase 6 step 2 the fighter's code rows hold its canonical
code `x<id>`, so it loads `chara/x20_1p_c.pac` and every other code-formed file under that code (`mods/chara_content.h`:
its own files by role, the base's bytes under the canonical name otherwise).

`p1costume` / `p2costume` take a string id of the costume registry too (phase 6 step 4, docs/mod-system-phase6.md I16):
`versus:p1=0,p1costume=costume-add:sun-vest` writes the costume's index (6) into the side's costume word
(`[test-entry] p1costume costume-add:sun-vest = index 6, model number 7`); it must be a costume of the side's fighter
(`p1=costume-add:red,p1costume=costume-add:red-two`), else costume 0 is used with a line. A costume past the five slots
reaches the fighter's +0x10 unchecked and the row readers' wraps answer for it (`mods/costume_battle.h`).

`OPGA_TEST_FORCE=<action>@<condition>[;...]`: `ko:p1` / `ko:p2` calls `CharaParam::ChangeHp` 80092F88(cp, -max HP, 0, 0,
0) for that fighter, so `battle.damage` sees the hit, `BattleMain::CheckKnockout` 800A2958 ends the round and
`battle.ko` / `battle.end` fire as after any lethal hit. Conditions, from the fight anchor: `frames=N`, `p1hits=N`,
`p2hits=N` (damage calls with a negative amount). N is one whole number (decimal or `0x` hex); text after it (`frames=60:120`, `frames=60x`) refuses the entry with `[test-entry] force: <entry>: the condition value '60x' is not one whole number (text after the number is refused) (ignored)` (P224), and an entry without `@<condition>=<value>` logs `no @<condition>=<value> (ignored)`. The first entry whose condition holds acts, once per round and player. Its `[test-entry] force: ko ..` line ends with the
stage the battle runs (`stage` battle parameter +0x10, `StageMan` +4; phase 5 step 10, so a VARIOUS round change shows).

`esoteric:p1` / `esoteric:p2` (P192) starts that side's Secret Attack once a run, the way a landed Secret hit does
(`CharaDamage::OnAttackContact` 8003DA7C at 8003E0D8-8003E110): `CharaParam::AddSkillCharges` 800928F8(cp, 3) fills the
gauge (+0x12A, capped by the side's stat), then `Battle::StartSecretAttack` 8004D1F8(fighter +8). No grab is held, so
the two `HitContMan::ReleaseGrab` 80052810 calls of the hit are left out. StartSecretAttack acts only with battle work
`*(0x803F8590)` +0x3D4 set (the EsotericDataload object), battle flag 1 and none of 0x100 / 8 / 4 / 0x10; it sets the
sequence state +0x404 to 1 and the attacker +0x400, and `Battle::UpdateSecretAttackSequence` 8004C834 plays the scene
(Luffy's: 13 cuts, over before fight frame 1500 when started at 120). The line: `[test-entry] force: esoteric P1 (frames 120, fight frame 120): skill charges 2 -> 3;
StartSecretAttack(0): dataload 0x80392960, flags 0x11, state 0x0 -> 0x1, attacker 0x0`. The fight frames go on counting
during the scene, so a `ko:` after it needs a later frame (`esoteric:p1@frames=120;ko:p2@frames=1500`).

Phase 9 step 1 (`mods/test_forces.h`, docs/mod-system-phase9.md L12) adds actions that force a status, a hit type, an item
effect, an item spawn, a pick-up and a release through the game's own calls. Each acts once per round, with the conditions
above; `test_entry.cpp` hands them to `mods/test_forces.cpp`, whose actions of a tick run before its knock-outs:

| Action | Call |
|--|--|
| `status:<id>:p<n>[:<frames>]` | `CharaStatus::Set` 800921F0(cp, id, frames), frames 300 by default (0: no time limit); an id above 0x12 is refused with a line (P224: `Set` takes up to 0x13 at 80092200, but the slots are 0-0x12 and 0x13 writes over the order bytes at +0x104), except an added status 0x20-0xFF of the side block (phase 9 step 4, `mods/status_side.h`), whose side slot the `Set` wrap sets |
| `hit:<hit type>:p<n>` | `CharaDamage::ApplyStatusEffect` 8003B178(fighter, hit type): an attack's word 2 with its stat scaling (`GetDamageStatFactor`(player, 6)) |
| `item_effect:<slot>:p<n>[:<frames>]` | `SetStatusForDuration` 8009276C(cp, slot, frames); without frames `SetStatusDefaultDuration` 80092824 (900) |
| `hp:p<n>:<amount>` | P211: `CharaParam::ChangeHp` 80092F88(cp, -amount, 0, 0, 0) (amount 1-9999), as `ko` does, logs `hp taken <before> -> <after>` |
| `seed:<n>` | P240: MSL `srand` 80226D4C(n) (no player; `stw r3,-0x7918(r13)`): `rand` 80226D54 steps that word (`next * 0x41C64E6D + 0x3039`, returns bits 16-30), so the random choices after the force (a support's condition-2 transitions, a container's contents, the drops) no longer depend on how long the loading before the fight took; logs `srand(<n>): rand state <r13 - 0x7918> <before> -> <n>` |
| `handler:remove:<event>:<handler>`, `handler:set:<event>:<handler>:<nth>`, `handler:dispatch:<event>` | P211: `StageObjEvent::RemoveHandler` 80117EDC / `SetHandler` 80117F7C / `Dispatch` 801180E0(obj, event, -1, -1) on the last forced object through their wraps; the line lists the event's nodes before and after (`*` a one-shot node) |
| `item:<type>[:p<n>[:<dx>]]` | the `SpawnItem` 800BCD80 sequence (`StageObjDesc::Clear` 8010F318, `SetType` 8010F148(desc, type, -1, -1, -1), `SetPosition` 8010EE34, `GetRotationForWrite` 8010ED34 with yaw 0, `StageObj::Create` 800D1F70) at the fighter's body position (Chara +0x200 -> Hit +0x178) plus dx along x; P1 and dx 0 by default (on the fighter: a touch item is touched); the object is kept for the next two actions. A type with a record whose flags (+0x14) have 0x200000 is refused with a line (P224): `StageObj::Create` would keep the stack desc at obj +0x4D4 (800D29CC) and read it later; none of the 117 built-in records has it, a stage file's record can. The line ends with `flags +0x24 <obj +0x24> (record <record +0x14>)` |
| `pickup:p<n>` | `CharaAction::PickUpItem` 8002EEA8(fighter, *(obj +0x194) +0x2E8, *(obj +0x194) +0x10) with the last forced object: the object's hit-container entry and its Hit, as `OnEffectCommand` passes them (80029148) |
| `release:p<n>:<mode>` | `CharaAction::ReleaseHeldItem` 8002E2DC(fighter, mode), modes 0-6 (its switch, `cmplwi r29,6` at 8002E62C; entities/battle-items "Use") |
| `support:p<n>` | phase 9 step 9: `CharaScene::SpawnSupportActor` 80041A3C(fighter, 0) and `UpdateSupportCameraMode` 800419D8(fighter), as the Den Den Mushi calls them (`ApplyItemEffect` case 0x1023, 8003C37C / 8003C384; its voice and sound are left out): the fighter's own support (fighter +0x14). Skipped with a line while one is out (fighter +0x6450, the support's handle). The line names the support id, the handle and both fighters' body positions; the item probe's `create:` and `support:` lines name the object and its type |
| `contact:p<n>` | P240: arms a contact (line `armed: the next object a support spawns goes onto P<n>'s body`); the next object `StageObj::Create` 800D1F70 returns with an allocated hit type carrying attack records (obj +0x198 the hit row, row +4 bits 0x80001000, +0x18 the records: what `Support::SpawnActionObject` 8011BDAC creates) is placed on fighter n's body position: the Hit `*(obj +0x194) +0x10` at +0x178 / +0x17C / +0x180 (where `Hit::SetPosition` 8006C5EC writes, keeping the velocity; P254: `StageObj::Update` 800CF630 copies it to obj +0x104 on each update except while obj +0 mask 0x20000 is set or on the `StageObjMotion::UpdateFlaggedBody` path, and back into obj +0xE0 only when obj +0x24 & 0x8000000; obj +0 mask 0x2 with mask 0x1 clear pushes obj +0xE0 into the Hit once through `SetBodyTransform` / `Hit::WarpTo` 8006C638, zeroing the velocity, and is then cleared; the force sets no mask) and obj +0xE0 with it. The flight's velocity stays, so the game's own hit test brings the object's attack record to that fighter on its next frames. Logs `object <obj> type 0x1108 (desc type 0x1108) hit type 0x3 placed from (x, y, z) on P2's body (x, y, z)`; through the item spawning's create observers (`mods/item_appear.h` `AddCreateObserver`, the item probe's is the other) |

The frames, dx and mode go before the `@`: `item_effect:0:p2:120@frames=60`. `<id>`, `<hit type>`, `<slot>` and
`<type>` take a number or a string id of the registries `status`, `item_effect`, `item` / `hazard` (a hit type by its
status's string id: its planned hit type, an added status's own id or free vanilla value, or the vanilla entry's
`hit_type` value; `hit:vanilla:poison:p2` is `ApplyStatusEffect`(fighter, 2)), resolved when the action first acts. A
string id that is no entry logs `force: status:<id>:p2: '<id>' is no entry of the status registry; skipped` and the
action never acts. An added status's hit type (0x20-0xFF, or the free vanilla value it claimed) gives its status through
the side block's `ApplyStatusEffect` wrap since phase 9 step 4 (the base body first, which sends it to the "no status" exit
at 8003B240; then `CharaStatus::Set` with the status's duration, scaled when `scaled_by_stat`). The status lists of the
action lines end with the side slots (`statuses none -> status-add:soaked (0x20) dur 300 elapsed 0 order 2`). Each action logs one line, for example `[test-entry] force: status:0:p2 P2 (frames 60,
fight frame 60, round 0): CharaStatus::Set(cp 0x809E7060, 0x0, 300): statuses 0x0 dur 300 elapsed 0 order 2`, `force:
item:0x1000:p1:1.5 P1 (...) at (x, y, z): object <obj> type 0x1000 category 0x2 hit <obj +0x194> hit row <obj +0x198>`,
`force: pickup:p1 P1 (...): PickUpItem(...) object <obj> type 0x1000 = 1; held 0x0 -> <entry>`, `force: release:p1:1 P1
(...): ReleaseHeldItem(<fighter>, 1) = 1; held <entry> -> <entry>` (the game clears +0x10D4 a frame later, in
`UpdatePreAction`).

`OPGA_PAD_SCRIPT` presses written `+seconds:BUTTON:duration` count from the anchor (`hle/opga/pad_script.h`); plain times
still count from the first PADRead. `OPGA_INPUT_SCRIPT` (host keyboard and mouse events, `hle/opga/pad.cpp`) takes `+seconds`
the same way (phase 5 step 9); the keyboard and mouse reach the game only without `OPGA_PAD_ISOLATE=1`, which the game cases
set by default. Each entry logs `[test-entry] ...` lines a check can wait for; `PAD: script anchor at
<s> s (PADRead <n>)` marks the anchor.

Since P247 a time of either script may end in `f`: it counts game frames (PADReads; the game polls once a frame) instead
of seconds, and so does the item's duration (its `f` may be left out; an `OPGA_INPUT_SCRIPT` frame item lasts 6 frames
without one). `+120f:KEY_E:360f` holds E from the 120th PADRead after the anchor for 360 of them; `120f` without the `+`
counts from the first PADRead. On the fight anchor (`versus`) PADRead frames run with the fight frames of `@frames=`:
a key timed in seconds meets another fight frame on a loaded machine, where the game runs slower than the host clock,
so the fight cases that meet a forced action with a key (status-speed, status-input, status-behaviour-identity,
effect-filters) use frame times. A seconds item with a frame duration is refused with a log line. Each scripted input
logs `PAD: input script <input> at <s> s` and `PAD: input script <input> begins at game frame <n> of the anchor (PADRead
<n>)`; `OPGA_PAD_SCRIPT` logs `PAD: script buttons <bits> at game frame <n> of the anchor (PADRead <n>)` beside its seconds
line.

The keyboard and mouse reach the game only while nothing holds the input (`InputBindings::InputBlocked`: the F10 bar, the
exit prompt, the controller mapping wizard, a rebind, or the startup screen); `PAD: input blocked (...)` and `PAD: input
free (...)` log each change with its reasons. The startup screen stays up until the boot pipeline list has compiled (at
most three minutes), which on a loaded machine outlasted a whole direct-entry fight, so before P247 a keyboard script
reached the game in one headless run and not in the next (`OPGA_PAD_SCRIPT` is OR'd in after the block and never saw it).
Since P247 the startup screen does not hold the input of a `--headless` run (`settings_overlay::SetHeadless`); a
windowed run keeps it, and its captures wait for the screen anyway.

`OPGA_TEST_STAGE_PROBE=<frames>` (`mods/stage_probe.h`, phase 5 H14) logs `[stage-probe] ...` lines: from the start each
request of the stage file loader (StageMan +0x14: the id and slot it asked `StageFileLoader::Request` 800C0E3C for, the
path handed to LibFile and the `stage.files` copy's slot), and once, at the fight anchor + `<frames>` battle ticks with
the round running (the same anchor as `versus`): battle parameter +0x10, StageMan +4, the 19 words at StageMan +0x1C (the
hook record), the vanilla records with the same 18 slots, the five `stage.files` slots of the id, the light colour
(`Battle::GetStageLightColor` 8004BEA8), `StageObjType::GetSideValue` 80124774(4), the words `HitStage::SetSetupTable`
80131BE0 and `SetFaceHitCallback` 80131BD0 stored (0x80347E58 / 0x80347E60) and the stage quirk flags set for the id.

`OPGA_TEST_CHARA_PROBE=<frames>` (`mods/chara_probe.h`, phase 6 I16) logs `[chara-probe] ...` lines: from the start each
pack request of the two fighters (`pack request: P<n> slot <s> letter <l> id <+0xC> costume <+0x10> "<path>"`: the slot
handles at Chara +0x94 that `CharaLoad::RequestCharaPac` 80040000 fills, the path at request +0xC; letter d shares slot 1),
and once, at the fight anchor + `<frames>` battle ticks (the `versus` anchor), per fighter: +0xC, +0x10, +0x1C, the code
`GetCharaCode` 80073784 answers, `GetModelVariant` 80098678(id, costume), `GetCharaSoundIdOffset` 800AD41C(id, variant),
`GetCharaTableEntry` 800AD438(id, variant), the id's rows of `character.code`, `model_number`, `special_hooks`,
`table_entry`, `sound_id_offset`, `head_offset_y` and `attributes`, for every relocated character table filled by id the
vanilla ids whose DOL row equals the id's row (`rows equal vanilla: code=0x0 ...`), and the character quirk flags set for
the id. Each voice pick (phase 6 step 9, `fighter.voice`) is a line `voice: P<n> id <+0xC> <kind> [<slot> <name> via
<caller>] opponent <id>: <source> <id as played> (...)`: the kinds intro / win (what `PlayVoiceStream` 800A7154 plays)
and slot (`PickVoiceId` 80091F68, with its answer and the caller's `GetCharaSoundIdOffset`), the source `set` (the
fighter's `[voices]`), `script`, `game` or `game (as its base)`. The AI picks come with step 10.

The AI lines (phase 6 step 10, `mods/points/ai.h`): `ai pick: P<n> select_attack|select_chase_attack fighter <AI_MAN +8>
attack <+0x20> step <+0x34> at update <n> call <k>` for each pick of `CpuAI::SelectAttack` 80010390 / `SelectChaseAttack`
80010F4C that returns 1 (k numbers every picker call of the player as it enters), `ai mode: P<n> <old> -> <new> at update
<n>` for each change of AI_MAN +0x192 across a `CpuAI::Update` 800177A0, `ai target: P<n> call <k> plan <0|1> returned
1` for each `AiPlan::ChooseTarget` / `ChooseTargetAndAttack` call that returned 1 (k: the target call's number), and at
`battle.ko` per player `ai P<n>: updates <CpuAI::Update calls> picks <n> command answers <n> target calls <n> target swaps
<n> target handled <n> mode answers <n> mode <+0x192> picker calls <n>` (the runtime-tier handlers of the probe on the
three sites, the target trace of the AI points and their counters). The call numbers (P189) let `ai-identity` compare
the `ai-vanilla` providers' `vanilla()` results with what the game did, call by call.

With the chara probe set, phase 6 step 11 (`mods/chara_special.h`) also logs at each `battle.ko` one `[chara-special] ko:
<fighter> (<id>): init c/v/w, release c/v/w, update c/v/w (calls / vanilla / game word)` line per fighter with a special
slot thunk: the thunk's calls, how many ran `vanilla()`, and how many of those called a non-zero word of the row.

`OPGA_TEST_GIMMICK_PROBE=<type>[,<type>...]` (`mods/stage_gimmicks.h`, phase 5 step 5) logs, at fight frame 60 (the
`versus` anchor), one `[gimmick-probe] stage <id> type <t>: row <address> (list <n>) init .. exit .. update .. draw ..`
line per type: the row `StageObjType::SetCallbacks` 801252F4 would write (the first row with the id in its three lists)
and its four callback words, or `no row`.
`OPGA_TEST_FIGHTER_PROBE=<frames>[,<frames>...]` (the same file, phase 5 step 4) logs `[stage-probe] fighters at fight frame
N: P1 x y z, P2 x y z` at each of the fight frames (the same anchor): the world position of fighter 1 and 2's body
(Chara `*(0x803F7E18 + 4i)`, body `*(Chara +0x1F0 +0x10)`, position +0x178 / +0x17C / +0x180). Either switch alone
subscribes only its own part.

`OPGA_TEST_STATUS_PROBE=<frames>[,...]` (`mods/status_probe.h`, phase 9 step 1) logs `[status-probe] ...` lines from the
fight anchor: per fighter `fighter: P1 <Chara> cp <cp> hp <taken>/<max>` and a line for each change since the last tick of
the 19 status slots (`status: P2 set 0 dur 300 order 2 elapsed 1 at 61`, `status: P2 end 0 dur 300 elapsed 300 at
361`), the order bytes +0x104 (`order: P2 0:2 at 61`), the 10 item-effect slots (`effect: P1 slot 2 on 899 at 61`,
`effect: P1 slot 2 off at 960`), the mirror words +0x228 / +0x22C / +0x230 (`mirror: P2 +0x22C 0x20000000 -> 0x22000000
at 61`) and HP taken (`hp: P2 taken 0 -> 13 at 80`), a `snapshot at <n>: ...` line per fighter at each listed frame, and
`reset: P<n> create|reset cp <cp>` for each `fighter.param_reset` (`CharaParam::Create` 800936B4 / `Reset` 8009333C). The
probe reads at the start of each battle tick, before that tick's forces (`mods::Boot` arms it before the test entry): a
force at fight frame N shows at N + 1, and the game has already run one frame of it (elapsed 1, an item effect's 900
frames read as 899). `status_probe::AddExtra` lets phase 9 steps 4 and 5 add their side slots to the same lines. Step 4's
side block adds `status: P2 set status-add:soaked (0x20) dur 300 order 2 elapsed 1 at 61` / `status: P2 end status-add:soaked
(0x20) dur 300 elapsed 300 at 361`, `order: P2 side 20:2` (the active side orders), `status: P2 refused 0 (blocked by
status-add:soaked) at 121` (or `(hidden)`), `status: P2 group cleared ...`, `status: P2 ends_on ended ...`, `status: P2
side cleared by reset: ...` and `side status-add:soaked (0x20) dur 300 elapsed 239 order 2` on the snapshot (nothing when no
side slot is on).

Phase 9 step 5 (`mods/item_effects.h`) adds the extended item effects of the side block: `effect: P1 effect-add:haste
(0x10) on 599 at 61`, `effect: P1 effect-add:haste (0x10) off at 660` (" (again)" for a re-set), an `acts: P1
effect-add:haste (0x10) answers slot 2 for GetMoveSpeedRate (0x8002FFA4) at 93` line the first time an `acts_as` answer of
`GetStatusValue` reaches a (slot, caller) since the slot was set, `acts: P1 effect-add:haste (0x10) answered slot 2:
GetMoveSpeedRate 97, JumpMain 2 at 843` (the counts) before its off line, and `; side effects 0x10 left 360 (acts slot 2:
GetMoveSpeedRate 66)` at the end of the snapshot line. The force line's `effects` text names the side slots too
(`effects 0x10 effect-add:haste left 600`): `item_effect:<string id>` of an extended effect calls the same setters, which
the side block answers.

Phase 9 step 10 (`mods/status_behaviour.h`) adds the behaviour lines: `speed: P1 rate 1.0000 -> 0.5000 (factor 0.5000) at 124`
(when the factor GetMoveSpeedRate's rate gets changes; `speed: P1 rate vanilla again` when it is gone), `input: P1
status-behaviour:dizzy_spin rotates the stick by -1.5708 at 61` (the angle written to fighter +0x6060) and `input: ...
shuffles the buttons: 0x20000 ...`, `contact: P1 passed <id> to P2 (class 0x9 result 0)`, `water: P1 ended <id> (y ..., water
...)`, `cleanse: P1 cleared <id> (counter n)`, and, from the first frame a status with `input` / `ai` bits is on for a
fighter, `ai: P2 +0xF0 0xC04 +0x140 1 at 77` as the fighter's AI block (*(fighter +0x1D8)) changes.

Phase 9 step 11 (`mods/points/item_effect.h`) adds `armor: P1 absorbed (class 0xC reaction 0x0) at 218` (each hit
`TryArmorAbsorb` takes; ", armour from item_effect.armor" when the point gave it), `guard: P1 in GuardMain at 125` (the
first frame of each guard), `can_guard: P1 denied (command|guard)`, `guard_break: P2 on P1 breaks yes shielded no result 1`
(when the point changed either), `free_skill: P1 moves 0x15-0x15 free (move ...)` and `free_skill: P1 kept the slot after
move ...`.

Phase 9 step 13 (`mods/status_look.h`) adds the look lines: `look: P2 status-look:glow on (1 particle(s), 2 model(s)) at 31`
(the frame a status or item effect with a look turns on), `look: P2 status-look:glow particle 0x64/0x19 on part 0x10 created`
and `look: ... model 0xD on part 0x10 created` (the first CreateParticle / each CreateModelDefault; "not created" when the
game returned 0, "not composed" for a mod model battle.pac did not take), `look: P2 status-look:glow off after 300 frames (3
creates)`, `tint: P2 mode ext status-look:glow (80, 140, 255) fade 30 over game mode 0` (a look tint sent with
FadeFighterTint) and `tint: P2 mode game 0 again (status-look:glow off)`, and `sound.play: P2 status-look:glow start
status-look:glint playing slot 2` ("busy", "failed", "not found") for the start and end cues.

`OPGA_TEST_ITEM_PROBE=<frames>[,...]` (`mods/item_probe.h`) logs `[item-probe] ...` lines: at the anchor the type table
(r13-0x7678, count r13-0x7674), the region words of the bounds 80126040 / 80124800 and the end site 801260A0, and the
relocated copies `item.type_records` / `item.hit_types`, the vanilla supports' rows where the game reads them (P240: `support
rows: support.entry rows 0-53 <FNV-1a>, support.object_type 54 vanilla ids <h>, support.enemy_health 54 vanilla ids <h>,
object_type.support_actor 60 vanilla type(s) <h>`: support.entry's rows 0-0x35, the record the searches find for each
vanilla id, the set types of the bit table without 0x203F-0x20FE) and each fighter's support (`support row: P1 support
0x1D code 'prl' group <+4> flags <+8>; object type 0x201D; enemy health <h>; support_actor 1`); each tick the held object of each fighter (`held: P1 object
<obj> type 0x1000 (entry <e>) at 521`: fighter +0x10D4 is the object's hit-container entry, the object its +0x60) and the
coins (+0x64B8); and the events of two runtime-tier wraps: `StageObj::Create` 800D1F70 (`create: type 0x1000 category 0x2
at (x, y, z) object <obj> hit row <obj +0x198> (row 0 of item.hit_types) desc type 0x1000 at 500`) and
`CharaDamage::ApplyItemEffect` 8003BD20 (`touch: P1 type 0x1013 object <obj> via OnHitReceived at 301`; the caller from
the return address: OnHitReceived 8003C4D4, OnAttackContact 8003E14C, TryAbsorbObject 8003D9C0). Steps 12 and 15 put the
item points on the same two sites. Phase 9 step 6: at the anchor one line per appended type of `mods/item_types.h`
(`item type: 0x1302 item-add:firepot record <copy row> in the type table <heap record> category 0x5 hit rows 2 from (row
228 of item.hit_types) model key 0x29 slot 0x19F registered (model <p>)`): the slot is the rebased record +0x1C, read in
DataBank bank 0 (the static block 0x803E2F48: its word 0 points at the model slots of 0x14 bytes; +8 the model, +0 = 0
unless the slot waits in the release queue). Phase 9 step 8: a third wrap, `StageObj::Destroy` 800CE3B4 (r3 = the
object), logs `destroy: type 0x1301 object <obj> at 1220` for every item or hazard type 0x1000-0x1FFF, for example
when a pick-up item's life timer (`InitPickupItemTimer`, 14.98 s) ends. Phase 9 step 9 adds a fourth wrap, `Support::Update` 8011DA6C (r3 the support object):
`support: object <obj> type 0x203F first update (spd <obj +0x3A0> id 0x1D attacks <copy +0x196C>) at 60` once per
object (the .spd copy's header +0x02, the id its readers see, and its attack records), and at each listed frame `support
updates at 300: 0x203F 241` (the calls per object type so far). A `create:` line whose hit row is an allocated hit type
with attack records (word 1 bits 31 and 0x1000, `StageObjHitType::SetExtraData` 800F5B78) adds `attacks <n> at
<records> hit type <record +8>`: the objects a support's steps spawn (`Support::SpawnActionObject` 8011BDAC) carry the
.spd's record of the step's attack index. Phase 9 step 12: `ApplyItemEffect` is the
always-attached wrap of `item.touch` (`mods/item_behaviour_guest.cpp`), whose observer prints the `touch:` line; with the
switch the item behaviour wraps add `behaviour: ...` lines (`touch P1 item-add:tonic 0x1301 by data: heal 0.2 (520),
status 0x20 300 frames (item.touch); extra gauge 100 coins 0`, `pickup P2 item-add:crate object <obj> denied
(item.pickup)`, `release P1 item-add:crate mode 3 -> 3 speed 2.000000 (1 velocity vector(s) scaled) = 1`, `break
item-add:crate object <obj> mode 0 kind 1 no_contents false contents -1`, `damage ...`, `ai ...`), each only when its point
has a subscriber or the entry has data. Phase 9 step 15 (`mods/item_appear_guest.cpp`): `StageObj::Create` is the
always-attached wrap of `item.spawning` and its observer prints the `create:` line; at the anchor, after the item types, the
loaded stage appear table (`appear: table <addr> stage vanilla:mrj_a entries 3 index 0`, then `appear: entry 0 A 0x101A
0.30 0x1007 0.35 0x1000 0.35` for entries 0-3, lists A, B, C; the index is read before the round start, so it is still
StageTable::Reset's 0); and with the switch `appear: edit stage <id> entry <e> <L>: <before> -> <after>` (the content's
rows at `StageTable::SetData`), `drop level: battle type 0 setting 0 entry 2 -> 0 ([training] items of item-appear) (index
now 0) limit 3 -> 3 interval 5.000` (each round start; without a mod or subscriber `drop level: battle type 1 setting 0
entry 0 limit 3 interval 5.000`), `odds blend: battle type 1 wait 45.000 blend 45.000`, `spawner: drop 0x1300 item-add:crate
at (x, y, z) point 2 pair -1 object <obj> = 1` (every `StageItemDrop::SpawnItem`; `denied (item.spawning)`, or `spawner:
no drop (pair -1) = 0`), `contents: ...`, `can spawn: ...` (a denial) and `spawn: ...` (the actions `item.spawn` /
`hazard.spawn`).

`OPGA_TEST_HUD_PROBE=1` (`mods/points/hud.h`, phase 9 step 14) logs the runtime HUD layer's placements from its
`battle.tick` reader (the game thread, so also headless; nothing is read while no icon is planned and no
`status.icon` / `item_effect.icon` provider holds a key): `[status-hud] shown: P1 1 -> 0 at 184` when a fighter
window's word (HUD block `*(0x803F8590) + 0x1F4 + 8 + 0x90 p` + 0x44, set by SlideBars 800B079C: 0 in pause; unchanged from
the KO to `battle.end`, P228) changes, and `[status-hud] icon: P2 status-add:soaked (0x20) order 2 at (0.870, 0.205) size 0.035
picture icons/drop.png at 31` (centre and side as fractions of the game's picture; a content icon named from its folder)
or `[status-hud] icons: P2 none at 184` when a fighter's placed icons change. The frame count is the fight frames of
the status probe (ticks with battle parameter +0x180 bit 0).

## What mods-check uses

| Case | Entry | Before (pad route) | After |
|--|--|--|--|
| battle, sound-battle, table-relocated (run 2) | `versus`, `ko:p2@p1hits=5;ko:p2@frames=3000`, headless | the whole route and a 60 s fight | about 30-40 s a run |
| pause-item, quirk-chart | `versus` and the pause presses from `+2` s, windowed | START at 128 s | about 25-40 s a run |
| hidden-select | `fighter_select`, captures 4 and 4.6 s after the scene change | Proceed! at 78 s | about 8 s a run |
| record-crew | `captain_select:reset=1`, `+0.3:A:0.2`, headless | card question, title, RIGHT x5 | about 5 s |
| stage-select-entry | `stage_select`, `+0.5:A:0.2` (A on RANDOM), `ko:p2@frames=300`, headless | (new in phase 5 step 8) | about 38 s |
| stage-select-decide | `fighter_select:stage=0xB` and `fighter_select:stage=0xA` (the locked stage: RANDOM), without a mod and with the fixture `stage-pages`, the picks and A on the stage select by the pad (`+5.5` to `+10.7`, `+14`), `ko:p2@frames=300`, `OPGA_TEST_STAGE_PROBE=180`, headless; the locked 0xA gives a vanilla stage without a mod and, with the fixture, the stage the `stage.random_pool` line draws (a vanilla stage or the fixture's open 0x40, P218) | (new for P196) | about 40 s a run, four runs |
| stage-select-list | `stage_select` (three runs with the fixture `stage-select-list`, one without), a capture 1 s after the anchor, windowed | (new in phase 5 step 8) | about 7 s a run |
| stage-pages, stage-pages-pick, stage-pages-locked | `stage_select:stage=0` (the cursor on cell 0) with the fixture `stage-pages`: `+0.5:R:0.1` opens the runtime page, `+5:L:0.1` the vanilla page again, captures 0.5 s after the game logs page 1 and page 0 (P191; a run whose L was logged before its page-1 capture ended runs once more; P217: cells 0-3, which the animated arms of the cursor ring reach, compared without the arms: the angles where arm-coloured pixels lie outside the ring are masked in both captures, the rest by the plain mean; every cell at most 5, at least 15 % of a cell compared; page 1 of the three runs compared cell by cell too), the no-mod run captured at 6 s, windowed; one pointer run with `OPGA_PAD_ISOLATE=0` and `OPGA_INPUT_SCRIPT=+1:MOVE_1216_874;+1.4:MOUSE_LEFT:0.15` (the indicator's "> R"); headless `+1.5:A:0.2` on cell 0 (`ko:p2@frames=300`, `OPGA_TEST_STAGE_PROBE`) and `+1:DOWN:0.1;+1.8:A:0.2` on the locked cell 1 | (new in phase 5 step 9) | about 9 s a windowed run, 38 s / 13 s headless |
| stage-base, stage-base-drm | `versus:stage=0x40` / `0xA` / `0x41`, `ko:p2@frames=600`, `OPGA_TEST_STAGE_PROBE=180`, headless | (new in phase 5) | about 38 s a run |
| voice-set, voice-identity | `versus:p1=voice-set:v,p1cpu=0,p2=9` (fixture `voice-set`, P1 on the pad: Y, the jump, at `+1` .. `+5` s; `item:0x1103:p1@frames=480;item:0x1103:p1@frames=600;ko:p2@frames=900`: the bomb blast on P1 gives the hurt line, P230) and `versus:p1=0,p1cpu=1,p2=0` (no mod, `ko:p2@frames=600`), `OPGA_TEST_CHARA_PROBE=180` (its voice lines), headless, 8 s after `battle.end` for the win line | (new in phase 6 step 9) | about 43 s a run |
| chara-base, chara-base-cpu | `versus:p1=chara-base:luf,p2=0` (and `,p1costume=1`), `versus:p1=0,p2=chara-base:uso,p2cpu=1`, `ko:p2@frames=600`, `OPGA_TEST_CHARA_PROBE=180`, headless | (new in phase 6 step 1) | about 36 s a run |
| ai-script, ai-identity, ai-extended | `versus:p1=0,p2=0,p2cpu=4` with the fixture `ai-script` (mod `ai-script`; no mod and mod `ai-vanilla` for ai-identity), `versus:p1=0,p2=chara-base:uso,p2cpu=4` with `chara-base`; `ko:p2@frames=600`, `OPGA_TEST_CHARA_PROBE=600`, `OPGA_TRACE_AI=1`, headless | (new in phase 6 step 10) | about 36 s a run |
| chara-stage-sfx | `versus:p1=chara-base:luf,p2=0,stage=0x12`, `ko:p2@frames=600`, `OPGA_TEST_CHARA_PROBE=180`, headless: the lines `[mods] stage texture 9:6` / `9:7 loaded with character 0x20 as luf`, no unmapped touch | (new for P190) | about 37 s |
| chara-stage-flag | `versus:p1=chara-flag:flag,p2=1,p2cpu=0,stage=0x12` (three runs), `versus:p1=chara-flag:plain,...` and `versus:p1=0,...` with the fixture `chara-flag`, `ko:p2@frames=1200`, a capture 3 s after `versus: the round is running`, windowed: the 1P flag box (x 22-45 %, y 20-44 % of the window) holds the mod's magenta on the three runs and Luffy's poster on the other two; `[mods] stage flag 9:6 (P1) of chara-flag:flag` | (new for P194) | about 16 s a run |
| chara-esoteric, esoteric-identity | `versus:p1=chara-base:luf,p2=0,stage=0xA` (three runs) and `versus:p1=0,p2=0,stage=0xA` without a mod, `esoteric:p1@frames=120;ko:p2@frames=1500`, `OPGA_TEST_CHARA_PROBE=180`, headless: the `[chara-probe] esoteric object / effect / particle` lines of the runs equal vanilla Luffy's, `[mods] secret attack scene: character 0x20 as luf`, no unmapped touch | (new for P192) | about 50 s a run |
| chara-select-list, chara-select-pick | `fighter_select:p1=20` with the fixture `chara-select-list` (three runs, one without), a capture 4 s after the scene change, windowed; headless `fighter_select` with `+4.5:LEFT:0.1`, A at +5.5 / 6.5 / 7.5 (Zolo, costume, support), +8.7 / 9.7 / 10.7 (the CPU's Crocodile), +14 (RANDOM on the stage select), `ko:p2@frames=300`, `OPGA_TEST_CHARA_PROBE=60` | (new in phase 6 step 6) | about 7 s a windowed run, 46 s headless |
| chara-pages, chara-pages-pick, chara-pages-locked | `fighter_select` with the fixture `chara-pages`: windowed (three runs, one pointer run, one without the mod) `+4.5:Z:0.1` (the runtime page), UP at +5.2 / 5.6 (the 1P cursor onto cell 0), `+8:Z:0.1` (the vanilla page), captures 7 and 9.5 s after the scene change; the pointer run moves to the indicator at +5 and clicks at +5.4; headless Z at +4.5, UP at +5 / 5.4, A at +6 (0x20), DOWN at +7.2, A at +7.8 / 8.8 (costume, support), Z at +10 (back to the vanilla page for the CPU), A at +11 .. 14 (the CPU's Crocodile), +17 / 18 (RANDOM on the stage select), `ko:p2@frames=300`, `OPGA_TEST_CHARA_PROBE=60`; headless Z, UP at +5.2, A at +6.2 on the locked 0x21, 4 s after the A line | (new in phase 6 step 7) | about 11 s a windowed run, 49 s / 13 s headless |
| chara-pages-costumes | `fighter_select` with the fixture `chara-pages` (`chara-pages` and `chara-costumes` on): windowed (three runs) Z at +4.5, UP at +5.2 / 5.6, A at +6.2 (`chara-pages:one`'s list of seven), DOWN at +8.5 .. 16 every 1.5 s (six), UP at +17.5, captures 1.2 s after each step from 8.2 to 18.7 s after the scene change | (new with P219) | about 21 s a windowed run |
| chara-files | `versus:p1=chara-files:red,p2=0`, `ko:p2@frames=600`, `OPGA_TEST_CHARA_PROBE=180`, headless; then the same entry with `DIRECT_CHART_PAD` (`+2:START:0.2;+4.5:A:0.2`) until `battle/pause/cmd_x20.pac_eng` is read | (new in phase 6 step 2) | about 37 s and 18 s |
| costume-battle, costume-extended | `versus:p1=0,p1costume=costume-add:sun-vest,p2=1,stage=0xA` (and `p1costume=1`), `versus:p1=costume-add:red,p1costume=costume-add:red-two,stage=0xA`, `ko:p2@frames=600`, `OPGA_TEST_CHARA_PROBE=180`, headless | (new in phase 6 step 4) | about 37 s a run |
| costume-picker, costume-pick, costume-random | `fighter_select` with the fixtures `costume-add` and `costume-picker`: windowed (three runs, and a fourth without `costume-pick:green`'s `label_picture`) `+5.5:A:0.15` on Luffy, DOWN x6 from +6.3 (0.4 s apart) and UP at +13.5, a capture 2 s after the game logs `rows 3-7 of 8` and five 1.5-2.3 s after the game reads UP (game input 0x1), the labels compared on their per-pixel darkest (P231: under load the game runs behind the clock, and a glow flickers behind the labels); headless `+5.5` A, DOWN at +6.3 / 6.7, A at +7.5 / 8.5 (sun-vest, support), +9.7 / 10.7 / 11.7 / 12.7 (the CPU's picks), +15 / 16 (RANDOM on the stage select), `ko:p2@frames=300`, `OPGA_TEST_CHARA_PROBE=60`; headless Y at +5 / 6.5 / 8 / 9.5 / 11 until 25 random picks. `fighter_select:stage=0xA` ends in unmapped touches in `PrjRecord::GetStageState` after the stage select's A, with or without mods, so the pick route keeps RANDOM | (new in phase 6 step 5) | about 18 s a windowed run, 48 s / 16 s headless |
| costume-look | `versus:p1=0,p1costume=costume-add:sun-vest,p2=1,p2cpu=0,stage=0xA` (three runs) and `p1costume=0`, a capture 2 s after the round runs, windowed | (new in phase 6 step 4) | about 15 s a run |
| chara-look | `versus:p1=chara-files:red,p2=1,p2cpu=0,stage=0xA` (three runs) and `versus:p1=0,...`, a capture 2 s after the round runs, windowed | (new in phase 6 step 2) | about 15 s a run |
| chart-own | `versus:p1=chart-own:own,p2=1,p2cpu=0,stage=0xA` (three runs), then `p1=0`, `p1=chart-own:pack`, `p1=1`, with `DIRECT_CHART_PAD`, a capture 4.5 s after the pause opens, windowed | (new in phase 6 step 8) | about 20 s a run |
| chart-base | `versus:p1=chart-own:plain,p2=1,p2cpu=0,stage=0xA` with `DIRECT_CHART_PAD` until the chart's first name lookup, headless | (new in phase 6 step 8) | about 21 s |
| effect-side, effect-identity | `versus:p1=0,p2=0,p2cpu=0,stage=0xA` with the fixture `effect-add`: `item_effect:effect-add:haste:p1@frames=60;item_effect:effect-add:edge:p2@frames=60;item_effect:1:p2@frames=200;item_effect:effect-add:edge:p2@frames=400;item_effect:effect-add:wall:p1@frames=700;ko:p2@frames=800`, and a second run `versus:p1=0,p1cpu=4,p2=0,p2cpu=0,stage=0xA` (`item_effect:effect-add:haste:p1@frames=60;item_effect:0:p1:600@frames=60;ko:p2@frames=700`) for the acts_as answers of a moving fighter; effect-identity `item_effect:2:p1@frames=60;item_effect:0:p2@frames=60;item_effect:3:p1@frames=800;ko:p2@frames=1000` with `effect-add` and without a mod; `OPGA_TEST_STATUS_PROBE`, headless | (new in phase 9 step 5) | about 38-43 s a run |
| force-status, force-effect, force-item | `versus:p1=0,p2=0,p2cpu=0,stage=0xA` (no mod; force-status also with `status-add` for the string ids, and the P224 refusals `status:0x13`, `release:p1:7`, `frames=60:120`, `frames=60x`) with `status:0:p2@frames=60;hit:2:p1@frames=60`, `item_effect:2:p1@frames=60;item_effect:0:p2:120@frames=60` and the meat / sword / barrel spawns with `pickup:p1` and `release:p1:1`, `OPGA_TEST_STATUS_PROBE` (and `OPGA_TEST_ITEM_PROBE`), headless | (new in phase 9 step 1) | about 38-45 s a run |
| item-type, item-types-identity | `versus:p1=0,p2=0,p2cpu=0,stage=0xC` (Eden Rock day: no tornado; P240) with the fixtures `item-add` + `status-add` (the firepot model written from the disc), two runs: `seed:1@frames=1;item:item-add:firepot:p1:1.5@frames=60;pickup:p1@frames=80;release:p1:3@frames=120;ko:p2@frames=600`, then the same with `item-add:crate` (each thrown at an untouched P2), `OPGA_TEST_STATUS_PROBE=300`, `OPGA_TEST_ITEM_PROBE=100`; identity: `versus:p1=0,p2=0,p1cpu=0,p2cpu=0,stage=0xA`, `ko:p2@frames=1500`, with `item-add` and without; headless | (new in phase 9 step 6) | 37 s a run; 52 s a run |
| item-behaviour, item-behaviour-identity | `versus:p1=0,p2=0,p2cpu=0,stage=0xC` (Eden Rock day: no tornado; P211) with `item-add` + `item-script` + `status-add`: `hp:p1:600@frames=250`, `item:item-add:tonic:p1@frames=280` (touched: its data and the script's gauge), `item:item-add:crate:p2:1.5@frames=200;pickup:p2@frames=220` (denied), `item:item-add:crate:p1:1.5@frames=300;pickup:p1@frames=320;release:p1:3@frames=360` (double speed, the break), `item:item-add:firepot:p2:-2@frames=400` (its update and events through the thunks), `item:vanilla:bomb:p2:-4@frames=700` with `handler:remove:0xB:0x801009AC`, `handler:set:7:0:1`, `handler:dispatch:0xB` (the kept handlers follow the game's edits), `ko:p2@frames=900`; identity: force-item's spawns after `hp:p1:600@frames=250` on 0xC with `item-vanilla` and without, compared object by object; both probes, headless | (new in phase 9 step 12) | 42 s; 41 s a run |
| item-appear, item-training, item-appear-identity | `versus:p1=0,p2=0,p1cpu=0,p2cpu=0,stage=0xC,items=1` (Eden Rock day, Item Drop Lots) with `item-add` + `item-appear` + `status-add`: `item:item-add:crate:p1:1.5@frames=300;pickup:p1@frames=320;release:p1:3@frames=360` (the crate breaks into its list-B contents), `ko:p2@frames=1200`, both probes; `training` with the same fixtures and without a mod, `ko:p2@frames=900` (until the KO line); identity: item-types-identity's entry (`stage=0xA`, `ko:p2@frames=1500`, `OPGA_TEST_ITEM_PROBE=1500`) with `item-appear-none` and without; headless | (new in phase 9 step 15) | 47 s; 27 s a run; 52 s a run |
| item-based | `versus:p1=0,p2=0,p2cpu=0,stage=0xA` with `item-add` + `status-add`: `status:0:p1@frames=1` (P1 burns), `item:item-add:tonic:p1@frames=300` (touched: the meat case through the remap), `item:item-add:tonic:p1:-2@frames=320` and `item:0x1013:p1:-3.5@frames=320` (untouched: the meat's pick-up timer), `ko:p2@frames=1500`, `OPGA_TEST_STATUS_PROBE=600`, `OPGA_TEST_ITEM_PROBE=1300` (the destroy lines); headless | (new in phase 9 step 8) | 52 s |
| status-side | `versus:p1=0,p2=0,p2cpu=0,stage=0xA` with `status-add`: `status:status-add:soaked:p2@frames=60;hit:status-add:venom:p1@frames=60;status:0:p2@frames=120;ko:p2@frames=700`, then `...,wins=2` with `status:status-add:soaked:p2:0@frames=60;ko:p2@frames=200`, `OPGA_TEST_STATUS_PROBE`, `OPGA_TEST_BATTLE_PROBE=1`, headless | (new in phase 9 step 4) | about 38 s and 44 s |
| status-icons-lines, status-icons | `versus:p1=0,p2=0,p2cpu=0,stage=0xA` (status-icons `p2=1`) with the fixtures `status-add`, `effect-add` and `hud-icons` (its PNGs written by the check): `status:status-add:soaked:p2@frames=30;item_effect:effect-add:haste:p1@frames=30`, status-icons-lines also `status:1:p2@frames=60;item_effect:0:p1:300@frames=90;ko:p2@frames=700` with the pad script `+3:START:0.2;+6:START:0.2` (pause and back), `OPGA_TEST_HUD_PROBE=1`; status-icons-lines headless, status-icons windowed (three runs and one without forces, a capture 1.5 s after the round runs) | (new in phase 9 step 14) | about 39 s; about 15 s a run |
| status-speed, status-input, status-ai, status-behaviour-identity | `versus:p1=0,p2=0,p2cpu=0,stage=0xA` (status-ai `p2cpu=4`) with `status-add` (status-speed: `status:status-add:slow:p1@frames=60;ko:p2@frames=400`) or `status-behaviour` (`status:status-behaviour:dizzy_spin:p1@frames=60`, `status:status-behaviour:spin_ai:p2@frames=60`), status-speed and status-input each against a run without the status, status-behaviour-identity `item_effect:2:p1@frames=60` with `status-behaviour` and without a mod; `OPGA_INPUT_SCRIPT=+2:KEY_A:2` (the stick's left for 2 s from the round anchor) with `OPGA_PAD_ISOLATE=0`, `OPGA_TEST_FIGHTER_PROBE` every 10 fight frames, `OPGA_TEST_STATUS_PROBE`, headless | (new in phase 9 step 10) | about 33-35 s a run |
| effect-filters, effect-filters-identity | `versus:p1=0,p2=0,p2cpu=4,stage=0xA` with `effect-add` and `effect-script`: `item_effect:effect-add:wall:p1:1800@frames=60;ko:p2@frames=1900` (1800 frames since P248), `OPGA_TEST_CHARA_PROBE=1000` (the CPU's `ai pick` lines; `effect-script`'s `ai.choose_command` turns the CPU's grab pick, AI attack 7, into attack 0 step 0xB, so no pick of attack 7 is seen: a CPU that grabbed landed no hit the armour takes, P248); then `p2cpu=0` with `item_effect:effect-add:haste:p1:900@frames=60;ko:p2@frames=600` and `OPGA_INPUT_SCRIPT=+2:KEY_E:6` (the guard: the analog R; `OPGA_PAD_SCRIPT`'s R does not guard) with `effect-script` and with `effect-vanilla`; effect-filters-identity `item_effect:1:p1@frames=60;item_effect:0:p2@frames=60;ko:p2@frames=1000` (`p2cpu=0`) with `effect-vanilla` and without a mod; `OPGA_TEST_STATUS_PROBE`, headless | (new in phase 9 step 11) | about 37-44 s a run |
| status-look-lines, status-look-fade, status-look, status-look-identity | `versus:p1=0,p2=1,p2cpu=0,stage=0xA` with `status-look` (its `glint.wav` and `models/shell.gmf`, a copy of the disc's `com_e_ice.gmf`, written by the check): status-look-lines `status:status-look:glow:p2@frames=30;status:status-look:shell:p1@frames=30;item_effect:status-look:shine:p1@frames=30;ko:p2@frames=800` with `OPGA_TEST_STATUS_PROBE`, headless; status-look-fade (P212) `versus:p1=0,p1cpu=4,p2=1,p2cpu=4,stage=0xA` with `status:status-look:glow:p1:45@frames=30+90k` and `...:p2:45@frames=50+90k` (k = 0-24), `ko:p2@frames=2400`, status probe, headless; status-look `status:status-look:glow:p2@frames=30` three times and once without the force, windowed, a capture 2 s after the round runs, and (P212) `status:status-look:glow:p2:60@frames=30` with captures at 2.5, 3.5, 5 and 7 s against the run without the force; status-look-identity `hit:1:p2@frames=30` with `status-look` and without a mod, windowed, captures at 1.5, 2 and 2.5 s | (new in phase 9 step 13) | about 42 s headless (status-look-fade about 67 s), 15-17 s a windowed run |
| status-identity | `versus:p1=0,p2=0,p2cpu=0,stage=0xA`, `hit:1:p2@frames=60;hit:2:p1@frames=60;hit:6:p2@frames=400;ko:p2@frames=1000` with `status-add` and with no mod, equal status probe lines (addresses aside, mirror words on their status bits), headless | (new in phase 9 step 4) | about 43 s a run |
| support-add, support-identity | `versus:p1=0,p2=0,p2cpu=0,stage=0xC` (both idle on Eden Rock day; P240) with `p1support=support-add:hotpearl` (fixture `support-add`, hotpearl.spd written by `tools/spd.mjs` at test time) or `p1support=0x1D` (with `support-add` and without a mod), `seed:1@frames=1;support:p1@frames=60;contact:p2@frames=300;ko:p2@frames=900`, `OPGA_TEST_STATUS_PROBE=300,600`, `OPGA_TEST_ITEM_PROBE=120,300,600`, headless; the contact places the first object of the 303 burst on P2 (spun by hotpearl, burned by Pearl, at 305); whether a later burst reaches P2 is chance and is not checked (P240) | (new in phase 9 step 9) | about 41 s a run |
| support-select-list, support-select-pick, support-names | `fighter_select` with the fixture `support-add` (hotpearl `visible = true`, `[unlock] default = "open"`, its white `icon.png` and hotpearl.spd written at test time): A on Luffy at +5.5, A (costume) +6.5, DOWN +7.3 onto "All Support", A +7.8 (the list opens), Z +9.5 (runtime list 1, page 1); support-select-list windowed, three runs and one without a mod, captures 9.2 and 11.2 s after the scene change; support-select-pick headless with A +11 on hotpearl, the CPU's picks +12.2 .. +15.2, the stage select's A +18 / 19, `support:p1@frames=60;ko:p2@frames=300`, `OPGA_TEST_ITEM_PROBE=120`, `OPGA_TEST_BATTLE_PROBE=1`; support-names (P223) windowed, three runs, fixture `support-names` with `USA/ModSaves/ids.toml` giving `support-names:far` id 0x50: Z +4.5, UP +5.2 / 5.6 (cell 0, support-names:zoro), A +6.2, A +8.5 (the own list), captures 7.5 and 10.5 s | (new in phase 9 step 16) | 56 s (four runs), 51 s, 40 s (three runs) |
| chart-support-icon | `versus:p1=0,p1support=support-add:hotpearl,p2=1,p2cpu=0,stage=0xA` with `support-add`, the pad `+2:START:0.2;+4.5:A:0.2` (the pause menu's Command Chart), until the `[mods] support.icon:` line; headless | (new in phase 9 step 16) | 20 s |
| stage-reskin | `versus:stage=stage-reskin:docks`, `ko:p2@frames=600`, `OPGA_TEST_STAGE_PROBE=180`, headless | (new in phase 5) | about 38 s |
| stage-reskin-look | `versus:stage=stage-reskin:docks,p2cpu=0` (three runs) and `versus:stage=0xA,p2cpu=0`, captures 1, 1.5 and 2 s after the round runs (before arb_a's tornado, which spawns 3-9 s into the round; P186), windowed | (new in phase 5) | about 17 s a run |
| stage-random, stage-various, stage-training, stage-pool-identity | `versus:stage_mode=2` / `versus:stage_mode=3,wins=2` (fixture `stage-random`), `training` (fixture `stage-training`) and both without a mod, `ko:p2@frames=300` (Training: until the KO line), `OPGA_TEST_STAGE_PROBE=180`, headless | (new in phase 5 step 10) | 33 s, 46 s, 19 s, 50 s |
| stage-hazard | `versus:stage=0` (no mod) and `versus:stage=0x40` (fixture `stage-hazard`, base fsm_a), both with `p2cpu=0` (two idle players), `ko:p2@frames=400`, `OPGA_TEST_FIGHTER_PROBE=1,120,300`, `MKW_PERF_STATS=1`; the mod run ends at the script's exit line; headless | (new in phase 5 step 4) | about 35 s a run |
| stage-collision | `versus:stage=0xA,p2cpu=0` and `versus:stage=0x40,p2cpu=0` (fixture `stage-collision`, base arb_a, a collision built by `tools/hsdc.mjs`), `ko:p2@frames=600`, `OPGA_TEST_FIGHTER_PROBE` every 20 fight frames, `OPGA_TEST_STAGE_PROBE=180`, headless | (new in phase 5 step 7) | about 37 s a run |
| stage-script, stage-script-vanilla, stage-slots-identity | `versus:stage=0x40` with `ko:p2@frames=600` until the stage's Exit (`[stage-slots] exit of ...`, which follows `battle.end` without a pad press); `versus:stage=0` / `1` with `ko:p2@frames=120`; the identity run ends at the `OPGA_TEST_TABLE_PROBE=rows:stage.hooks:0-0x22` lines after the DOL load; headless | (new in phase 5 step 3) | 38 s, 29 s a run, 0.4 s |
| stage-gimmick | `versus:stage=0x40` (base brt_a) with `ko:p2@frames=600` until the stage's Exit, `OPGA_TEST_GIMMICK_PROBE=0x114,0x101`; then no mod on `versus:stage=2` until the probe lines; headless | (new in phase 5 step 5) | 38 s, 16 s |
| stage-gimmick-new | `versus:stage=0x40` (base brt_a, setup files written by `tools/objreg.mjs`) with `ko:p2@frames=600` until the stage's Exit, `OPGA_TEST_GIMMICK_PROBE=0xF80`; headless | (new in phase 5 step 6) | about 38 s |

The guard cases (`guard-registry`, `guard-battle`) keep the full route on purpose: they look for table reads the map
missed, and the menus on the way are part of what they read.

## Adding an entry

1. Find the scene and what the menus leave behind in Ghidra (project `opga`, read-only): the router case that starts
   it (`8006D934` menu branch, jump table 0x8033B9D4, results 0-0xE; battle branch 0x20 for what follows a battle), the
   opener of its ring entry (`8016CC40(3, n)` for menus, `80077510` for battles, `800775D0` for the Tournament), and
   the blocks the opener reads (root +0x8BC Grand Battle, +0x9C0 / +0xBE0 Grand Adventure, +0xD54 Tournament;
   `80072138(3, result, block)` shows which result copies which block).
2. Record the real data once: run the old pad route with `OPGA_TEST_ENTER=dump` (or a new dump case for another
   block) and make the entry's defaults equal it.
3. Add a target in `test_entry.cpp`: in `BeforeResult` either pass the router a result whose case builds the scene
   (as `versus` does with 6 and `main_menu` with 0xC), or queue the ring entry yourself with `QueueScene` and give the
   router a result above 0xE (it then queues nothing and `OnSceneEnd` starts the entry). Set the anchor where the scene
   takes input.
4. For an action inside a scene, prefer the game's own input (a `+s` pad press after the anchor); write a work field
   only when the input path needs many presses, and then set exactly what the input handler reads (as the RESET decide
   does), with the facts and addresses in the source comment.
5. `stage_select` (phase 5 step 8) is the pattern for an entry behind a menu screen: the scene the screen belongs to
   comes from the router (`fighter_select`), and the screen's own decide state is written once the screen idles (the
   words its decide handler writes), so the game's exit path opens the next screen. B on the stage select returns to the
   character select with the last picker's support list open, as after a real support pick (`ResumeSelections`
   801C063C); no check presses it.
6. Candidates for later phases: Grand Adventure (results 0xB captain chosen and 0xD adventure battle: `800711C4`
   reads root +0xBE0 / +0x9C0), the Arena (result 7, `8006FD9C`), the Tournament (result 8, (4, ...)), the special games
   (result 9 with the special-game block at +0xEC of the settings), the Grand Battle list and
   its sub-screens ((3, 7)-(3, 0xD) through `QueueScene`), Options / Treasure / Card Collection (from the main menu
   entry), time-up (the clock float at round controller +0xC, `battle.clock`) and a round end by pause (BattlePause work
   +0 request bits 0x20 / 0x40 / 0x80).
