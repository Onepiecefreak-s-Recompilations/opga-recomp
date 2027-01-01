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
| `main_menu` | router result 0xC: the main menu (3, 6) | the scene change to (3, 6) |
| `captain_select` | the main menu; the anchor is set when the top menu takes input, so `+0.3:A:0.2` opens the captain select by the game's own input. With `reset=1` the runtime then decides on RESET (KSCapSel work +0x53C = 5 and the latched A) once the list stopped | the main menu taking input |
| `dump` | nothing changes; each Grand Battle result (6-10) logs the settings block: record what the menus write before adding a new entry | none |

Keys of `versus` and `fighter_select`: `p1`, `p2` (character ids), `p1cpu`, `p2cpu` (0 human, 1-4), `p1support`,
`p2support`, `p1costume`, `p2costume`, `wins` (1-3), `time` (60, 99, 0 none, 10, 30), `stage` (an id; the stage mode becomes
0, fixed), `stage_mode` (0 fixed, 2 random, 3 random each round), `items`, `gauge`. The defaults are the block the menus
wrote on the old battle route (recorded with `dump`): Luffy against the CPU's Crocodile (level 1, support 0x12), one win,
60 s, random stage.

`OPGA_TEST_FORCE=<action>@<condition>[;...]`: `ko:p1` / `ko:p2` calls `CharaParam::ChangeHp` 80092F88(cp, -max HP, 0, 0,
0) for that fighter, so `battle.damage` sees the hit, `BattleMain::CheckKnockout` 800A2958 ends the round and
`battle.ko` / `battle.end` fire as after any lethal hit. Conditions, from the fight anchor: `frames=N`, `p1hits=N`,
`p2hits=N` (damage calls with a negative amount). The first entry whose condition holds acts, once per round and player.

`OPGA_PAD_SCRIPT` presses written `+seconds:BUTTON:duration` count from the anchor (`hle/opga/pad_script.h`); plain times
still count from the first PADRead. Each entry logs `[test-entry] ...` lines a check can wait for; `PAD: script anchor at
<s> s` marks the anchor.

## What mods-check uses

| Case | Entry | Before (pad route) | After |
|--|--|--|--|
| battle, sound-battle, table-relocated (run 2) | `versus`, `ko:p2@p1hits=5;ko:p2@frames=3000`, headless | the whole route and a 60 s fight | about 30-40 s a run |
| pause-item, quirk-chart | `versus` and the pause presses from `+2` s, windowed | START at 128 s | about 25-40 s a run |
| hidden-select | `fighter_select`, captures 4 and 4.6 s after the scene change | Proceed! at 78 s | about 8 s a run |
| record-crew | `captain_select:reset=1`, `+0.3:A:0.2`, headless | card question, title, RIGHT x5 | about 5 s |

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
5. Candidates for later phases: Grand Adventure (results 0xB captain chosen and 0xD adventure battle: `800711C4`
   reads root +0xBE0 / +0x9C0), the Arena (result 7, `8006FD9C`), the Tournament (result 8, (4, ...)), the special games
   (result 9 with the special-game block at +0xEC of the settings), the Training (result 10), the Grand Battle list and
   its sub-screens ((3, 7)-(3, 0xD) through `QueueScene`), Options / Treasure / Card Collection (from the main menu
   entry), time-up (the clock float at round controller +0xC, `battle.clock`) and a round end by pause (BattlePause work
   +0 request bits 0x20 / 0x40 / 0x80).
