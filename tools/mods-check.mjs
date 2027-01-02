#!/usr/bin/env node
// Mod loader check (mod system phase 1 steps 2, 3 and 4, docs/mod-system-phase1.md; phase 2 steps 1 to 6,
// docs/mod-system-phase2.md; phase 3 steps 1, 2 and 4 to 8, docs/mod-system-phase3.md).
//
//   node tools/mods-check.mjs [all | game | page | modram | guard] [exe]   (default build/native/opga-recomp.exe; guard: build/guard/native)
//
// Without a mode: the headless cases. The runtime runs with --mods-check on the fixtures of runtime/tests/mods; the
// check reads the exit code, Logs/mods-report.md and the set cache Cache/mods/<hash>. Every case gets its own
// portable-style root under the temp directory (<root>/portable.txt, <root>/UserData with a Config.toml that sets
// [paths] mods_root = "../mods" and [mods] enabled, <root>/mods with copies of the fixtures). The runtime is pointed at
// that UserData with OPGA_TEST_USER_DATA_DIR (runtime_config.h), since the portable marker is searched from the
// executable's folder: build/native/UserData (the dev memory card) is never touched. --mods-check starts neither aurora
// nor the game, so a case must end within 30 s, print the report path and write no crash artifacts.
//
// `all` adds the game cases (step 3), `game` runs only them. They start the game itself, one instance at a time, each
// on a root of its own under build/mods-check-tmp/<pid>-<start time> (the repo's drive, so the 111 MB movie is a hard
// link, not a copy; each mods-check process has a folder of its own there, so two of them in one worktree never clear
// each other's roots, P197; a folder whose process is gone is removed at the next start):
// UserData/Config.toml with [paths] dvd_root = the repo's data/extract and mods_root, [mods] enabled, [mods.quick-start]
// auto_load_save = false, and the shader caches copied from build/native/UserData/Cache. The boot's memory-card question
// (no save on the fresh card: "cancel load?", then "Cancelled") is answered by OPGA_PAD_SCRIPT (LEFT, A, A from 8 s
// after the first PADRead), with OPGA_PAD_ISOLATE so no real pad interferes; the card is the temp root's and nothing is
// saved. A run is killed after 45 s at the latest (a slow first start); one that never reached its point is tried once
// more. The cases:
//   - files: runtime/tests/mods/game-files (movie-swap) gets files/movie/oga2op.sfd as a hard link to the disc's
//     movie/e3demo.sfd; logos skipped, the opening movie kept. With the mod on, the log must say
//     "[mods] /movie/oga2op.sfd from movie-swap" and the report list the file over the disc's; with it off, the movie is
//     read ([opga] dvd read ... /movie/oga2op.sfd) and there is no such line.
//   - textures: runtime/tests/mods/game-textures (logo-paint) gets textures/tex1_256x128_3bfcee483ef6be60_5.png, the
//     title logo (vault references/title-logo-textures), written here in solid magenta; logos and movie skipped. The
//     window (not headless) is captured with tools/capture-window.ps1 at 3, 5, 7 and 9 s after the title starts; with
//     the mod on, a good share of the logo area (upper centre) must be magenta, with it off almost none. The pixel
//     counts are printed. Screenshots: build/logs/mods-check/<case>_<second>.png.
//   - archive (phase 2 step 1): runtime/tests/mods/game-archive (archive-swap) gets
//     files/oga2.apf/MEMORYCARD/Memorycard_Eng.pac: the disc's memorycard/memorycard_eng.pac (its bytes at 0xD0BF000 of
//     oga2.apf, 6,417; Memorycard_Init 8007C488 reads it at every boot and only copies its banner and icon into the save
//     buffer, and nothing is saved here) with 0x800 bytes of 0xA5 after it, in other case than the archive's. With the
//     mod on, oga2.apf must be composed ("[dvd] oga2.apf composed ... 1 replaced, 0 added"), the game must read the stored
//     table (/oga2.apf off=0x800 len=0xB000) and the entry from the mod's range at block 0x31741 (off=0x18BAC000
//     len=0x2111), log "[mods] oga2.apf:/memorycard/memorycard_eng.pac from archive-swap" once, list the entry in the
//     report, write Cache/mods/<hash>/oga2.apf.head and .stamp, and reach the title: the read of buff/top_main.pac
//     (KSTopMenu, vault entities/top-menu) at its vanilla offset 0x34A1800 moved by the new data area. A second start
//     reuses the cached head. With the mod off there is no range map: no composed line, the method 3 table read
//     (off=0x800 len=0x5000), the entry at 0xD0BF000 and the title pack at 0x34A1800.
//   - archive-many: runtime/tests/mods/game-archive-many (archive-many) gets 2,000 files of 16 bytes under
//     files/oga2.apf/zz_mods_check/; oga2.apf must be composed with 3,362 files and the game must reach the title
//     (the boot headroom of design 6.2: each file costs 0x4C bytes of heap 1).
//   - afs (phase 2 step 2): runtime/tests/mods/game-afs (title-music) gets files/oga_bgm.afs/0189.adx: the bytes of the
//     disc's oga_bgm.afs entry 191 (bgm_tours.adx, 0x3EC000 bytes), over entry 189 (bgm_title.adx, 0x3D3000 bytes, stream
//     0x80BD), which the title plays on stream slot 0 (vault entities/boot-and-title, entities/top-menu; a vanilla run
//     reads it at 0x11479800 as the title starts). With the mod on, oga_bgm.afs must be composed ("[dvd] oga_bgm.afs
//     composed ... 1 replaced, 0 appended, 878 entries ... 688 moved"), the log say "[mods] oga_bgm.afs:#189 bgm_title.adx
//     (stream 0x80BD) from title-music" once, the AX log show slot 0 playing file 0x80BD, the report list the entry with
//     its index and stream id, and Cache/mods/<hash>/oga_bgm.afs.head and .stamp exist; bgm_titlefx (190, stream 0x80BE),
//     which the title starts about 18 s later, must be read at its moved offset 0x11865800 (ADXF's rule over the written
//     header), not at the vanilla 0x1184C800. This run may take 75 s. With the mod off there is no range map: no
//     composed line, the title music read at 0x11479800.
//   - pack (phase 2 step 3): runtime/tests/mods/game-pack (pack-logo) has packs/oga2.apf/buff/top_main.pac/pack.toml, a
//     patch of logo.gmf (entry 19 of buff/top_main.pac, type 1, method 7) that sets 0x2000 bytes from 0x23020 of the
//     unpacked entry to 0xFF: the first four tile rows (16 texel rows) of the title logo texture
//     tex1_256x128_3bfcee483ef6be60_5 (RGB5A3; texture 4 of the .tpl at 0x1D00, image data at +0x21320) in opaque
//     white. Captured like the textures case. With the mod on, the log must say the pack was rebuilt (1 entry operation,
//     written to the set's cache) and "[mods] oga2.apf:/buff/top_main.pac from pack-logo", the report list the pack
//     edit and the rebuilt pack, Cache/mods/<hash>/packs/buff/top_main.pac and .stamp exist, and at least 10 % of the
//     logo area's top band (x 25-75 %, y 5-15 % of the window) must be white (each channel >= 248); with it off, at
//     most 1 %. The white counts are printed.
//   - bank (phase 2 step 4): runtime/tests/mods/game-bank (face-swap) gets files/oga2.apf/buff/eventface.nxd/3.pac: slot 6
//     of the disc's buff/eventface.nxd (icon01_zor_normal.tpl; 137 slots of 0x1800 at 0x1E61800 of oga2.apf), its
//     trailing zeros cut so the rest of the slot is the range map's zero fill, over slot 3 (icon00_luf_smile.tpl). The
//     pad script goes on from the card question to a new Grand Adventure with Luffy (START, then A every 3 s up to 30 s);
//     its first scene (script #0 of buff/nex_pac_list.nxd) reads eventface slots 3 and 0 and waits on its first page. The
//     window is captured 6 and 9 s after the last press. With the mod on, the log must say the bank was composed (1
//     replaced, 137 slots) and "[mods] oga2.apf:/buff/eventface.nxd#3 from face-swap" once, and the report list the slot;
//     with it off, nothing is composed. The face box left of the dialogue must differ between the two runs (mean channel
//     difference >= 20) and the text box beside it must not (<= 8). Screenshots: build/logs/mods-check/bank_*.png.
//   - table (phase 2 step 5): runtime/tests/mods/game-table (table-music) has patches/music.patch.toml: stage.music
//     (0x802EE1B0, vault entities/battle-flow-and-hud) row fsm_a (0) = vanilla:bgm_tours (0x80BF) and row 11 (arb_b) =
//     0x80BD. OPGA_TEST_TABLE_PROBE=stage.music:0,stage.music:11 logs both rows from guest RAM after the DOL load and at
//     the first frame. With the mod on, the log must show "[mods] table stage.music row 0 track = 0x80BF (table-music)"
//     and the row 11 line (read back from guest RAM) before the game's first milestone, the summary "2 cell(s) of 1
//     schema(s)", both probes with the new values and the report rows with the game's values 0x80A1 and 0x8090; with it
//     off, no cell is written and both probes show 0x80A1 and 0x8090.
//   - hidden (phase 2 step 6): runtime/tests/mods/game-hidden (hide-entries) has content/remove.toml hiding
//     top.card_collection and grand_battle.training (vault entities/top-menu, entities/grand-battle-menu).
//     OPGA_TEST_MENU_PROBE=1 logs the slot, entry id, state and help word each time the cursor of either list stands on
//     another slot, with the record's entry lists (+0x15D8, +0x1600). The route: START at 20 s, DOWN through the main
//     menu, A on Grand Battle, DOWN through its list, B back to the main menu (which selects slot 1 again). With the mod
//     on the main menu cursor goes grand_adventure, grand_battle, treasure, options and wraps, the Grand Battle cursor
//     skips training, no probe line names a hidden entry or state 0, every help word is the slot's id + 1, the record
//     holds the fresh card's pairs in every line, and the log has "[mods] menu.top: 4 of 5 entries shown ..." and
//     "[mods] menu.grand_battle: 5 of 6 ..."; with it off, all entries and the same record. The main menu screenshot
//     (2.5 s after the first probe line, cursor on slot 0) differs from the run without the mod in the bottom slot
//     (Options there without the mod, empty with it; mean difference >= 12) and not in the first two (<= 8).
//     Screenshots: build/logs/mods-check/hidden_{on,off}_{2.5,14,27}.png (main menu, Grand Battle, main menu again).
//
//   - scripts-title (phase 3 step 4): runtime/tests/mods/scripts-good (script-good) on, logos and movie skipped,
//     headless. Boot makes its Luau VM and runs its entry chunk (two modules); the log must have the script's print line
//     "[mod:script-good] script-good loaded: Hello, Luffy, 42" and "[scripts] script-good: scripts/main.luau loaded (3
//     modules, ...)", no VM may stop, the game must reach the title and the report must show the VM running.
//   - scripts-api (phase 3 step 5): runtime/tests/mods/scripts-api (script-scenes, script-broken, script-slow,
//     script-options) on, logos and movie skipped, headless, a fresh card; OPGA_INPUT_SCRIPT opens F10 > Mods at 3 s and
//     turns script-options' "fast" on. The run ends 1.5 s after the title, the input script and script-scenes' 1200th
//     frame. script-scenes: its load line, the action queued at load run at frame 1, scene.change lines numbered in order
//     with from = the last to (the first one "?"), no count mismatch with the point's number, and its frame count against
//     the status lines' GXCopyDisp count (ratio 0.85-1.15: once per loop pass). script-broken: three frame calls, the
//     stop at its third with a traceback, no fourth, the report error and a stopped row, script-scenes logging after it.
//     script-slow: stopped at the 100 ms per-call limit through its own pcall. script-options: the values at load, the
//     page write, "options changed at frame N: fast=true ..." and a scene.change line. The first frame point must be on
//     the game fiber; its host stack headroom and each first call's are printed.
//   - scripts-menu (phase 3 step 7): runtime/tests/mods/scripts-menu (script-menu-order, script-menu-add,
//     script-menu-hide-all) on in that order, the route and probe of the hidden case. script-menu-order moves
//     top.options before top.treasure and removes top.card_collection; script-menu-add adds an entry to menu.top
//     (refused: false and a "[scripts] ... adding '...' refused: adding entries comes with mod screens ..." line), logs
//     menu.top.mode and its later menu.grand_battle call (still running); script-menu-hide-all removes every Grand
//     Battle entry. With the mods on the main menu cursor goes grand_adventure, grand_battle, options, treasure and wraps
//     (never Card Collection or state 0), the Grand Battle list is the game's (six entries, no "[mods]
//     menu.grand_battle:" line) with the warning "menu.grand_battle: its subscribers (...) left no entry to show ..." on
//     stderr and in the report, every help word is id + 1, the record's entry lists are the fresh card's in every line
//     and the three Scripts rows run with their subscriptions. With them off: the vanilla lists and no script line. The
//     main menu screenshots (cursor on slot 0) differ in slots 2-3 and the bottom slot, not in the first two.
//     Screenshots: build/logs/mods-check/scripts_menu_{on,off}_{2.5,14,27}.png.
//   - battle (phase 3 step 8): runtime/tests/mods/battle-script (battle-script) on a fresh card with the bundled
//     quick-start off ([mods] disabled), windowed, OPGA_TEST_BATTLE_PROBE=1 (mods/points/battle.h), OPGA_TRACE_AI=1
//     (the AI log, hle/opga/ai_log.cpp) and OPGA_TRACE_BATTLE=1. The route is m9-check's Versus route (# of Wins 1,
//     Time Limit 60, Luffy against the CPU's pick, random stage; the fight from about 122 s, player 1 idle); the run
//     ends 3 s after the probe's battle.end. With the mod on: every hit on player 1 reaches the game halved
//     (-((-amount) // 2)), "[AI] P2 cpu level 3", the script's stage.music call and an AX voice of slot 0 playing file
//     0x80BF, battle.start / battle.end once (round_start at least once, the first round 0; ko at most once a round),
//     battle-script's lines once each, its Scripts row running. Off: no script line, no hit changed, the game's CPU
//     level (not 3) and stage track (not 0x80BF, played). Since P157 on the direct Versus entry (below), headless.
//   - pause-item (phase 3 step 9): runtime/tests/mods/pause-item (pause-item) on the battle route (since P157 the direct
//     Versus entry, the presses below from 2 s after the round runs: DIRECT_PAUSE_PAD), windowed,
//     OPGA_TEST_BATTLE_PROBE=1, OPGA_TRACE_BATTLE=1 and OPGA_TEST_TEXT_DUMP=<root>/text-dump-<on|off>.txt. START at 128 s
//     opens the pause menu (Versus: Command Chart, Fighter Select, Main Menu, Cheats, then the script's Mod item); UP at
//     130.5 s puts the cursor on the last row (Mod item; Cheats without the mod), A at 132 s selects it, UP at 134 s goes
//     to Cheats (the selector without the mod), A at 135.5 s opens the Cheats selector (selects in it without the mod),
//     A at 137 s turns Infinite HP on, B at 138.5 s goes back, START at 140 s closes the pause menu. The window is captured
//     1.5, 3.5, 13 and 20 s after the cheats menu made its labels (the first pause menu); the run ends after the last
//     capture. With the mod on: the menu.pause line "scripted item 'pause-item.mod_item' in slot 4 of 5", the script's
//     list line, its selection once ("[mods] menu.pause: 'pause-item.mod_item' selected" and "Mod item selected (1): slow
//     clock on"), "cheats_menu: Infinite HP on" after it, the slow clock's first tick after the pause menu closed; the
//     capture with the cursor on Mod item differs from the one with the cursor on the first row in the Mod item row
//     (the highlight colour on a drawn label) and in the first row. Off: no script line, no scripted item, the cheats
//     menu's labels made. In both runs opga_text_service_tests <dump> must find the 11 cheats-menu labels (and Mod item)
//     byte-identical to the cheats-menu builder of fa636e8. Screenshots: build/logs/mods-check/pause_{on,off}_*.png.
//   - sound-menu (phase 3 step 10): runtime/tests/mods/sound-script (sound-script) with its two WAV files written by
//     this script (writeSoundWavs: a 1 s mono chime at 22,050 Hz, a 4 s stereo theme at 44,100 Hz), headless, logos and
//     movie skipped. Three seconds after the title scene the script plays its chime cue (opga.sound.play, queued to the
//     frame point). With the mod on: eventeng.afs and oga_bgm.afs each composed with 1 appended entry (1410 / 879),
//     the play line (stream 0xA581, queued), "[mods] sound sound-script:chime (stream 0xA581) from sound-script:
//     playing, slot n", the handle's "(playing, slot n)", the read line "[mods] eventeng.afs:#1409 chime.adx (stream
//     0xA581) from sound-script", an AX voice of that slot playing file 0xA581 in the effects category, the report's
//     Sounds rows with 1409 / 0xA581 and 878 / 0x836E. Off: no script line, nothing composed, no 0xA581, the title
//     music 0x80BD on slot 0.
//   - sound-battle (phase 3 step 10): sound-script on the battle route (since P157 the direct Versus entry, headless;
//     OPGA_TEST_BATTLE_PROBE=1, OPGA_TRACE_BATTLE=1, OPGA_TRACE_SOUND_GROUPS=1; the run ends 8 s after battle.end):
//     the script's stage.music returns its theme cue: the line "... -> theme (0x836E)", an AX voice of slot 0 playing
//     file 0x836E (oga_bgm.afs entry 878), the read line "[mods] oga_bgm.afs:#878 theme.adx (stream 0x836E) from
//     sound-script"; every PopGroup drain ("[sound] pop ...") cleared what it drained. The run with the mod off is the
//     battle case's.
//
// The headless script cases (phase 3 step 4) run the fixtures runtime/tests/mods/scripts-*: script-good loads (exit 0,
// a Scripts row "running"); script-syntax, script-error, script-loop (the 2 s load limit), script-capability (opga.mem
// without memory_raw) and the four of scripts-sandbox (io, os.execute, loadstring, require outside scripts/) stop with
// their file:line message: exit 1, the mod still on, a report error "scripts stopped: ...", a "### `<id>`: scripts
// stopped" block and the stderr line; script-nocap ([scripts] without capabilities.scripts) is a mod in error with no
// VM; script-error beside script-good stops alone.
// Phase 3 step 5 adds script-hook-unknown (a subscription to battle.hit_result, not bound for scripts: it stops) and the
// headless scripts-api case: the four fixtures of runtime/tests/mods/scripts-api load and run with their subscriptions
// in the report, script-scenes logs its load line (api 1.0, has scene.change / frame, not battle.hit_result) and
// script-options reads its options at top level.
// Phase 3 step 7 adds the headless scripts-menu case: the three fixtures of runtime/tests/mods/scripts-menu load and run
// with their list subscriptions (menu.top, menu.grand_battle) and script-menu-add's menu.top.mode (event).
// Phase 3 step 8 adds the headless battle-script case: the fixture loads with its seven subscriptions and its load line.
// Phase 3 step 9 adds the headless pause-item case: the fixture loads with its two subscriptions, its load line (its
// picture after the cheats menu's eleven) and the report note of its lang/en.toml.
// Phase 3 step 10 adds the headless sound-script case: the fixture (its WAV files written by this script) loads with its
// three subscriptions and its load line, the report's Sounds section lists its three cues (chime and theme encoded and
// not composed, tours stream 0x80BF entry 191), the set cache holds chime.adx (mono) and theme.adx (stereo) with their
// stamps, and a second start reuses both.
//
// `page` (in `all` too) runs the Mods page case (step 4) the way of a game case: a root under build/mods-check-tmp with
// runtime/tests/mods/page (page-first enabled, page-second new) and bad-manifest (broken-mod, in error), and a
// Config.toml with comments, an unknown id in [mods] disabled and keys of other sections. OPGA_INPUT_SCRIPT opens
// F10 > Mods and clicks its test items (runtime/include/mods_page.h): page-second's checkbox (appended to [mods]
// enabled), its Up button (now first), broken-mod's checkbox (disabled: nothing), the bundled credits-skip (off: into
// [mods] disabled) and quick-start's skip_logos (true to false); then F10 closes the bar. The run ends 2 s after the
// script finished. Config.toml must then hold enabled = ["page-second", "page-first"], disabled =
// ["no-such-bundled-mod", "credits-skip"], skip_logos = false, and every other line as written. A second run,
// --mods-check on the same root, must report page-second before page-first in the load order and credits-skip off.
//
// `options` (phase 3 step 6; a page case, so in `page` and `all`): runtime/tests/mods/options (opts-mod: one option of
// each type) on a root whose Config.toml enables opts-mod and sets its level = 5 by hand. OPGA_INPUT_SCRIPT opens
// F10 > Mods and clicks opts-mod's "Fast menus" checkbox (mods.user.opts-mod.option.fast), its "Mode" combo and the
// "Hard" entry (mods.user.opts-mod.option.mode.hard). The page must log exactly those two writes, [mods.opts-mod] must
// then hold level = 5, fast = true, mode = "hard", Config.toml must keep every line and gain only those two, and a
// --mods-check run on the root must report the four options with their values and sources (title still the default).
// The headless case `options` runs both fixture mods (bad-opts: every row but one dropped with a warning, the mod on)
// with stored values out of range and not a choice (warnings, the defaults).
//
// `modram` (in `all` and `game` too) runs the mod RAM cases (phase 3 steps 1 and 2):
//   - modram: a root without mods, logos and movie skipped, run to the title twice and captured 6 and 9 s after it
//     starts. With OPGA_TEST_MODRAM=1 every disc read, ARQ / AR transfer and AI DMA block passes through a staging block of
//     the runtime arena (written through the cached window, compared through all three) and CMPR / C4 / C8 textures are
//     read from copies in mod RAM through the physical window; the last "[mods] mod RAM test: staged ..." line must show
//     at least 20 disc reads, 100 ARQ transfers, 100 AI blocks and 10 moved textures with 0 mismatches. Both runs must log
//     the layout line (4096 trap words read back), the two bundled blocks (adventure-autosave +0x1000, the "Saving"
//     texture; cheats-menu +0x100 after it: flags and selector table, its labels being text service blocks since step 9)
//     right behind the tables region of phase 4 step 2 (runtime:tables at 0x81800000, whose size the run logs), ArenaLo
//     at the vanilla 0x8040E4A0 and the report's "Mod RAM" rows. The two titles must match: mean difference per channel <= 4 over the picture, <= 8 over the logo area.
//     Screenshots: build/logs/mods-check/modram_{on,off}_{6,9}.png.
//   - modram-autosave: tools/adventure-save-check.mjs "credits" on a root with a copy of the dev card (read, never
//     written): OPGA_TEST_CREDITS=2, the quick start loading the save, a click skipping the credits; the main menu's
//     auto-save test then saves with the hidden window and the "Saving" hint cut into and drawn from its block in mod
//     RAM (>= 30 frames, OPGA_TRACE_ADVENTURE_SAVE=1), and the root's card copy changes. The cheats menu's labels are
//     made at the first battle pause menu: the pause-item case (step 9) runs that route.
//   - modram-thunks (step 2): a root without mods, logos and movie skipped, OPGA_TEST_THUNKS=1, headless. Boot takes thunk 0
//     (0x81FFC000) for runtime:thunk-test; at the first scene.change it goes into the task-update hook word 0x80399570,
//     which Task::RunUpdates 80258F6C calls with bctrl (80258FDC) before each update node. The run ends after the 1000th
//     call; the first must have r3 = a task in MEM1 and LR 0x80258FE0. The log must show the pool frozen with 1 thunk
//     taken, the word set (was 0) and a second thunk taken after the boot; the report (rewritten by mods::RecordModRam)
//     must list both thunks and 2 for the owner. The modram case checks that without the switch no thunk is taken.
//
// `fresh-save` (phase 4 step 1, docs/mod-system-phase4.md G12; in `all` and `game`): the golden fresh save. Two runs,
// each on a fresh root of its own (no card file), no mods, the bundled quick-start with auto_load_save, skip_logos and
// skip_opening_movie on, headless: the boot load finds no save and quick-start lets the game write a new one (the
// record's defaults, vault entities/memory-card-dialogs). Each run ends 3 s after "quick start: new save written". The
// GCI (USA/Card A/AF-GOQE-ONE PIECE_GRAND ADVENTURE.gci, 0x6040 bytes) must exist; the record bytes (file offset 0x2090,
// 0x23F0 bytes, CreateSaveBuffer's copy, vault entities/save-record "On the memory card") with the masked fields of
// FRESH_SAVE_MASKS set to zero are hashed (SHA-256). Both runs must give the same hash, no record byte outside the masks
// may differ between them, and the hash must equal FRESH_SAVE_GOLDEN, recorded with the pre-relocation build (phase 4
// step 1). The bytes of the whole file that differ between the two runs are printed as ranges. Steps 2-6 of phase 4
// compare their no-mod saves with the same function (freshSaveHash). Since phase 4 step 2 both runs also probe the
// relocated tables (OPGA_TEST_TABLE_PROBE=copies): after the DOL load every copy's vanilla rows must equal the DOL's
// table ("copies: <n> of <n> equal"), and the tables must be relocated ("[tables] <n> of <n> copies filled").
//
// `table-relocated` (phase 4 step 2; in `all` and `game`): fixture game-table-relocated (table-relocated:
// character.start_stats Luffy level 9, every stage.music row bgm_tours 0x80BF; both tables relocated). Run 1 is the
// fresh-save route: the quick-start save's record holds 9 at +0xD08 + 0xC (InitDefaults 80076610 read the copy through
// site 80076648), the probe shows the copy's row 0 level 9 and the DOL's table (vanilla:) level 1 at both moments, the
// stage.music copy's row 0 0x80BF at the first frame, and the report's Tables section lists both copies. Since phase 4
// step 7 the battle route with the fixture (slot 0 plays 0x80BF) is its own case, `table-relocated-battle` (a Versus
// battle through the direct entry since P157, about 45 s), which the phase-end runs take; the table assertions come from the probe.
//
// `guard` (phase 4 step 2, docs/mod-system-phase4.md G17; only in the guard mode, exe build/guard/native by default,
// tools/build.ps1 -TableGuard): the guard build over the fresh-save route (boot, title, the quick-start save) and the
// battle route with the pause menu. Every "[tables] guard: <pc> reaches <ea> in <table> ..." line is a miss the map
// missed; the case lists them and fails on any. `node tools/mods-check.mjs guard`.
// Phase 5 step 11 adds guard-stage: the guard build on the direct entry versus:stage=0x40 (stage-reskin:docks) and
// versus:stage=stage-script:arena (its slot thunks), both fixtures on, 0 misses.
// Phase 6 step 13 adds guard-chara: the guard build with the chara-base and chara-files fixtures on, a battle of
// chara-base:luf against the CPU chara-base:uso and one of chara-files:red (its own packs), 0 misses.
// Phase 9 step 17 adds guard-items: the guard build with item-add, status-add and support-add on, item-type's firepot
// and crate throws and support-add's hotpearl call, 0 misses.
//
// `registry-probe` (phase 4 step 3, docs/mod-system-phase4.md G10 / G11; in `all` and `game`): fixture registry-probe (a
// hidden character registry-probe:probe based on vanilla:luf, a hidden stage registry-probe:arena based on vanilla:arb_a).
// Run 1 is the fresh-save route: the log assigns 0x20 and 0x40, USA/ModSaves/ids.toml holds both, the probe
// (OPGA_TEST_TABLE_PROBE rows:...) shows character.attributes row 0x20 = Luffy's row and rows 0x18-0x1F = the bytes
// past the DOL's table, stage.hooks a 35th record (row 0x22) with word 0 = 0x40 and arb_a's hooks, character.own_supports
// a record for 0x20 at row 24 with its terminator moved to row 25 (the only copy row that differs from the DOL's tables),
// and the record hash is the golden one. Runs 2-4 end when the tables are filled, on the same root: registry-other
// loaded before registry-probe keeps 0x20 / 0x40 for the probe and takes 0x21 / 0x41; with registry-probe removed and
// registry-third added, the probe's ids are reserved (report) and the new entry gets 0x22; with registry-probe back, its
// ids are kept and ids.toml is unchanged.
//
// The headless registries cases (phase 4 step 3): registries (the report's Registries section: six registries, the two
// entries of registry-probe hidden with 0x20 / 0x40, the map "planned", no USA/ModSaves written; a no-mod run lists the
// vanilla registries only), registries-map (a given ids.toml: kept ids, an unloaded mod's id reserved and not handed
// out, the file untouched), registries-bad (fixture registry-bad: every refusal and warning of G10), registries-capacity
// (65 generated characters: 0x20-0x3F, 0x60-0x7F, the 65th refused) and registries-corrupt (a map that does not parse:
// a report error, new ids, the file neither renamed nor rewritten by --mods-check).
//
// Phase 4 step 4 (docs/mod-system-phase4.md G7-G9; in `all` and `game`):
//   - quirk-edit: fixture quirk-edit (an edit of vanilla:luf: flag_200 = true, third_super = false) on the fresh-save
//     route with OPGA_TEST_QUIRK_PROBE=flag_200 (hle/opga/milestones.cpp: CharaParam::IsChara12Flag200 80093A04 called
//     for ids 0-0x3F on a scratch block at the first frame) and OPGA_TEST_TABLE_PROBE flag:... / words: the function
//     answers 1 for {0x0, 0xC} (the eq quirk at 80093A14 reads Luffy's flag byte), the flag bytes show the edit, every
//     bound word is the vanilla immediate but texman's steps (3 -> 11), and the record hash is the golden one; a no-mod
//     run answers {0xC} with every table vanilla.
//   - quirk-chart: the battle route to the pause menu (since P157 the direct Versus entry, DIRECT_CHART_PAD), A on Command Chart, captured 4.5 and 5.5 s after the first pause
//     menu, with quirk-edit and without. Each capture on its own (the random stage differs between the runs): the box
//     of Luffy's third Super row (Gum Gum Hammer, the tree at 80162E98) looks like the second row's without the mod
//     and like the background with it; the second row against the first is the control.
//   - hidden-select: registry-probe on the direct fighter_select entry (captured 4 and 4.6 s after the scene change)
//     and without: the "[mods] bounds:" line widens the character ids / read rows to 0x21 and the stage hooks search
//     to 0x23, no write or order-table row; the report's Bounds rows; the character grid (SELECT_GRID) equals the
//     no-mod one at both captures (mean difference at most 1, no grid row over 3). The fire and the scrolling help line
//     around it are not compared: they differ between two runs by timing alone.
//   - guard-registry (guard mode): the guard build with registry-probe over the battle route, 0 misses.
//
// Phase 4 step 5 (docs/mod-system-phase4.md G13, G14, G16; in `all` and `game`; fixtures registry-probe, registry-other):
//   - record-store: run 1 is the fresh-save route with registry-probe and OPGA_TEST_RECORD_PROBE=1 (before the boot
//     load's card copy: SetCharaState(0x20, 1), SetExperience(0x20, 1234), SetStageState(0x40, 1) through the game's
//     dispatcher, the setters' "open" flag; then the getters and HasJoinedCrew 0x17-0x21): the probe reads 0 / 1234 / 0
//     back (state 0 = open), the gap ids read 0,
//     the quick-start save writes USA/ModSaves/Card A/<stem>/{registry-probe.toml, ids.toml, store.toml} (the probe's
//     experience 1234 at progress +0x14, the arena's stage word 0; store.toml's sum = the GCI's checksum word at file
//     0x2084), the GCI's record hash is the golden one and Card A holds only the GCI. Run 2 (same root, probe "read"):
//     after the boot load the getters read 1234 again. Run 3 (registry-probe off): the card loads without a card window,
//     the report notes registry-probe.toml as kept and not loaded, the store folder is unchanged. Run 4 (the GCI
//     deleted, registry-other on, registry-probe off): the new save commits registry-other.toml and store.toml and
//     leaves registry-probe.toml byte for byte. Run 5 (registry-probe on again, probe "read"): 1234 again.
//   - record-fail: the fresh-save route with registry-probe, the probe and OPGA_TEST_CARD_WRITE_FAIL=1 (every write
//     of slot A fails with IOERROR): the snapshot is dropped and no USA/ModSaves/Card A folder is written.
//   - record-crew: registry-probe on the direct captain_select entry (A on Grand Adventure, then the runtime's decide on
//     RESET, KSCapSel::HandleInput 801915CC), headless, with
//     OPGA_TRACE_RECORD=1: HasJoinedCrew's routed calls from HandleInput (return address 0x80191980) cover ids 0x18-0x20,
//     each on a row of the extended record (the widened loop at 80191990 no longer reads the record past its 24 crew
//     rows), and no record function runs off the game fiber.
//   - The no-mod fresh-save case above is the identity check: the golden hash and no USA/ModSaves folder.
//
// Phase 4 step 6 (docs/mod-system-phase4.md G15; tools/gci-check.mjs):
//   - gci-check (headless): a synthetic GCI (header, comments, zero record with the size word, the sum) passes every
//     check of tools/gci-check.mjs; each damaged copy (size, name, checksum, size word, a crew byte 0x25, a support 0x36,
//     a high-score 0x20, a costume bit 5, a state 5) fails exactly its check; the CLI exits 0 / 1 and writes nothing.
//   - card-dropin (game, fixtures registry-probe + registry-helper): run A is a no-mod fresh save (the golden hash,
//     gci-check passes). Run B (a fresh card, both mods, OPGA_TEST_RECORD_INJECT=1 before quick start's save: 0x20 in
//     high-score table 0 entry 0, password slot 0 and captain 0's crew slot 1, the helper 0x40 in captain 0's support
//     slot 0): gci-check passes on the written GCI, whose fields hold the fallbacks (0 / 0 / 0 / 0x37); the store
//     lists the real values ([[sanitised]], 3 in registry-probe.toml, 1 in registry-helper.toml); after the save's
//     copy-back record.loaded restores them (the inject log reads 0x20 / 0x20 / 0x20 / 0x40). Run C (same root): the
//     same after the boot load. Run D (vanilla runtime: B's GCI alone in a new root, no mods): it loads without a card
//     window and without a repair, and the record a re-save would write (OPGA_TEST_RECORD_DUMP) equals the GCI's. Run
//     E (foreign card: B's GCI with crew byte 2 = 0x25 and the sum fixed, a new root, both mods on): 0x25 -> 0x19, one
//     repair line per loaded record (the boot load fills record 0 and record 1) and one report row. Run F (A's vanilla GCI, a new root, registry-probe on, no store): no repair, nothing restored, and
//     the record a re-save would write equals the golden fresh save's 0x2218 record bytes (play time masked; the
//     card copy's 0x1D8-byte compare-copy tail is the record's start after a load, zero in a new save: vanilla).
// Phase 4 step 7 (docs/mod-system-phase4.md step 7: table patches on registry ids):
//   - tables-registry (headless; fixtures table-ids, registry-probe, registry-other off; the check writes table-ids'
//     theme.wav): the report's Table patches rows name registry-probe's entries (character.start_stats / start_exp row
//     32 `registry-probe:probe`, stage.music row 64 `registry-probe:arena` = the stream cue `table-ids:tours` 0x80BF),
//     a file cue waiting for oga_bgm.afs, `key = 1` taken with a warning naming vanilla:zor; errors for an entry the mod
//     does not add, an entry of a mod that is off, an extended id as a number and a cue that is not music.
//   - table-registry (game; fixtures game-table-registry + registry-probe, headless, ends at the first frame): the probe
//     shows copy row 0x20 of character.start_stats level 9 and of start_exp 4321 after the DOL load, Luffy's row 0 at 1 /
//     300, the copies' vanilla rows equal to the DOL's (only own_supports' moved terminator differs), and "after the music
//     cues" stage.music row 64 = the file cue's stream id (0x836E, oga_bgm.afs entry 878).
// Direct test entry (P157, docs/test-entry.md): battle, pause-item, sound-battle, table-relocated-battle, quirk-chart,
// hidden-select and record-crew no longer walk the menus. writeDirectConfig turns the bundled quick start on (a new save
// on the fresh card: no card question; logos and movie skipped) and OPGA_TEST_ENTER (mods/test_entry.h) turns the
// autoload's end into the case's scene through the game's scene router: versus (the old route's settings block, which
// the menus wrote; recorded with OPGA_TEST_ENTER=dump), fighter_select, captain_select. DIRECT_VERSUS adds
// OPGA_TEST_FORCE=ko:p2@p1hits=5;ko:p2@frames=3000: player 2 is knocked out through CharaParam::ChangeHp once player 1
// took five hits, so battle.ko / battle.end fire as after a lethal hit. Pad presses "+s" count from the moment the
// scene is up (versus: the round runs). The guard cases keep BATTLE_ROUTE: the menus are part of what they read.
//
// Phase 5 step 1 (docs/mod-system-phase5.md H5, H14; in `all` and `game`; fixture stage-base: stage-base:arena 0x40,
// base vanilla:arb_a, and stage-base:drum 0x41, base vanilla:drm_a), headless on the direct entry versus:stage=<id>
// with OPGA_TEST_STAGE_PROBE=180 and ko:p2@frames=600:
//   - stage-base: 0x40 against a run on 0xA (same fixture): StageMan +4 and parameter +0x10 are the id, word 0 of
//     StageMan +0x1C the id and the 18 slots the 0xA run's (and arb_a's vanilla record), the loader asks for
//     stage/arb_a_0.pac with the extended id, the stage.files slots, flags (as:0xA, face_hit), side value, light colour
//     and the HitStage words equal, the round ends by the forced KO;
//   - stage-base-drm: 0x41 has drm_a's slots and files, face_hit and as:0x8, the face-hit word 1
//     (SetFaceHitCallback(1)) and GetSideValue(4) = 0xC (drm_a's side; without the split at 801247A4 the game read
//     far outside memory); since step 2 also the light colour of drm_a (195 147 199 255), the base's case of H6.
//
// Phase 5 step 2 (docs/mod-system-phase5.md H1-H6, H14; fixtures stage-reskin, stage-bad):
//   - headless stages: the report's Stages rows (canonical names, sources, music, names, spawn points), the stage music
//     as a stage.music table patch row, and the refusals (no base, db0 as a base, a missing pack, an edits file without
//     a valid row, a preview of a stage without one, an unknown track, eleven spawn points, an unknown key);
//   - stage-reskin (headless, versus:stage=stage-reskin:docks): the loader asks for stage/x40_0.pac and stage/x40_9.pac,
//     the composed oga2.apf serves both (first-read log lines; the derived pack's size and FNV-1a 64 logged), stage
//     0x41's pack edit on a missing entry is refused and its row keeps stage/fsm_a_0.pac, the stage's track bgm_tours
//     0x80BF plays on slot 0 (AX trace) instead of arb_a's 0x808F, the light colour is arb_a's, the round ends;
//   - stage-reskin-look (windowed, three runs and one on 0xA; p2cpu=0, so both fighters stand still): magenta floor
//     pixels in the lower middle of the captures 1, 1.5 and 2 s after the round runs (a pixel counts when it is magenta
//     in any of them; arb_a's tornado spawns 3-9 s into the round and covers the floor, P186), many on each reskin run (their counts within 2 %),
//     none on arb_a.
//
// Phase 6 step 3 (docs/mod-system-phase6.md I5, step 3; fixtures costume-add, costume-bad):
//   - headless costumes: the report's Costumes rows (indexes and model numbers after the order anchors, an extended
//     fighter's slots 0-2, file roles and model keys, the script's costume.label provider, the edited vanilla:luf/1),
//     the "[mods] costume ..." lines, the bindings (opga.api.has from the fixture's script); with costume-bad the
//     refusals, warnings, the model conflict, and index 254 / model 255 as the last of 250 added costumes of a fighter.
//   - costume-store (in `game`; headless, the fresh-save route with costume-add / costume-more): the fixture script's
//     opga.costume owned / list / label / get through the game's record (GetCostumeFlags 80193574, the extended row of
//     costume-add:red), its unlocks (robe into the store, red-two through SetCostumeOwned 80075B5C), the golden GCI and
//     the store file costume-add.toml (red's owned byte 0x07, robe = true).
// Phase 6 step 4 (docs/mod-system-phase6.md I5, step 4; fixture costume-add; p1costume=<costume id>, docs/test-entry.md):
//   - costume-battle (headless, versus:p1=0,p1costume=costume-add:sun-vest against Zolo): model variant 6, requests
//     chara/luf_1p_c / luf_7p_a / luf_7p_b, a the derived pack of costume-add (one entry operation), b, the versus
//     picture an alias of costume 0's, the part record in mod RAM (+4 0x18) and head offset 0.5 through the wraps, the
//     InitShapeTable one-shot; a second run with p1costume=1 keeps luf_2p_a / _2p_b and the relocated row;
//   - costume-extended (headless, versus:p1=costume-add:red,p1costume=costume-add:red-two): slot 2 of the extended
//     fighter: model variant 2, chara/x20_3p_a / _3p_b as aliases of uso_1p_a / _1p_b (red-two's base vanilla:uso/0),
//     its rows in the relocated copies;
//   - costume-look (windowed, three runs and one with costume 0; stage 0xA, p2cpu=0): the sun vest's magenta body 2 s
//     after the round runs, none with costume 0.
// Phase 5 step 7 (docs/mod-system-phase5.md H10, step 7; design 18.2 R4b; tools/hsdc.mjs, fixture stage-collision):
//   - headless hsdc: --check on the disc's oga2.apf (47 collision files identical, 17 of the older layout refused) and
//     --selftest (arb_a exported and built back answers every floor query of a 0.25 grid as the vanilla file; raised by
//     2.0, 2.0 higher); skipped without data/extract;
//   - stage-collision (headless, versus:stage=0x40 and 0xA with p2cpu=0, OPGA_TEST_FIGHTER_PROBE every 20 fight
//     frames): the case writes arb_a_hit.hsd built by hsdc (arb_a raised by 2.0, faces at x below -1 dropped); P1 stands
//     2.0 higher than on arb_a at fight frame 120, P2 (start x -3, floor on arb_a) falls below -5 and rings out (-300).
//
// Phase 5 step 8 (docs/mod-system-phase5.md step 8, H11, H14; docs/test-entry.md stage_select):
//   - stage-select-entry (headless, no mod): OPGA_TEST_ENTER=stage_select goes through the Versus character select (3, 8),
//     the runtime ends the picks as KSCharSelectCursor::HandleDecide does, the game's own exit opens the stage select;
//     the anchor (its input state 801C9CCC) within 10 s of the first PADRead, the cursor on RANDOM (item 10, 0x14); A at
//     +0.5 s starts a battle with stage mode 2 (the result 6 line), ended by ko:p2@frames=300;
//   - stage-select-list (windowed; fixture stage-select-list: select.stages hides vanilla:fsm_a and swaps arp_a / lgt_b):
//     the entry's item line shows the page (cell 0 empty, state 4; cells 4 / 6 swapped); the icon band (y 0.55-0.80)
//     1 s after the anchor, per cell, differs from a no-mod run at cells 0, 4 and 6 only and agrees between the three mod
//     runs; the pointer adapter (mouse-menus) lists the cells it can point at without cell 0.
//   - stage-select-decide (P196; headless, no mod and fixture stage-pages): fighter_select:stage=0xB / 0xA, the picks by
//     the pad, A on the stage select: 0xB (unlocked on a new save) gives result 6 stage 0xB mode 0 and the battle on 0xB;
//     0xA (locked on a new save) is refused by the entry (its log line; stage mode 2, RANDOM) and A starts a battle on a
//     vanilla stage; no unmapped guest touch in any of the four runs.
//
// Phase 5 step 9 (docs/mod-system-phase5.md H11, step 9; fixture stage-pages: 0x40 open, base fsm_a, and 0x41 locked,
// base fsm_b, both visible; their PNGs written by the case):
//   - headless stage-pages: the report's note (2 stages on 1 runtime page), the Stages row's name picture, and
//     opga_stage_pages_tests (layouts for 0, 1, 20, 21, 41 stages, the ring, the indexes, the RGBA8 tiles);
//   - stage-pages (windowed, three runs and one without the mod; stage_select:stage=0): R at +0.5 s opens page 1 (cell 0
//     magenta, cell 1 dark green, the rest empty; the runs agree), L at +5 s the vanilla page (equal to the no-mod band;
//     P191: each capture 0.5 s after the game logs the page, cells 0-2 by robust measures: the animated cursor ring),
//     and a pointer run (OPGA_PAD_ISOLATE=0, the keyboard and mouse let in): a click on the indicator's "> R"
//     (OPGA_INPUT_SCRIPT, anchored) opens page 1 through mouse-menus (items 22 / 23 of its list);
//   - stage-pages-pick (headless): R, then A on cell 0: result 6 with stage 0x40 mode 0, parameter +0x10 and StageMan +4
//     0x40, the base's stage/fsm_a_0.pac, ko:p2@frames=300;
//   - stage-pages-locked (headless): R, DOWN, A on cell 1 (the locked 0x41): refused, no battle within 4 s.
//
// Phase 6 step 2 (docs/mod-system-phase6.md I1-I3, I13; fixtures chara-files, chara-bad):
//   - headless characters: the Characters rows (canonical code x20, roles with their sources, the template of a fighter
//     without a base, stats, supports, default state), the stats as character.start_stats / start_exp patch rows, the
//     refusals (no base and no pack a, no base and no costume) and the errors of chara-bad;
//   - chara-files (headless, versus:p1=chara-files:red): the code x20, requests chara/x20_1p_c / _a / _b read from the
//     composed oga2.apf as chara-files', a derived, b whole, c an alias of luf_1p_c, zbroken's a served with Luffy's
//     bytes; a second run opens the Command Chart (DIRECT_CHART_PAD) and reads battle/pause/cmd_x20.pac_eng;
//   - chara-look (windowed, three runs and one with vanilla:luf): the magenta body 2 s after the round runs.
// chara-base / chara-base-cpu (step 1) now expect the canonical code and names (chara/x20_1p_c.pac, ...).
// Phase 6 step 8 (docs/mod-system-phase6.md I9; fixture chart-own): chart-own (windowed: the lang/ names of chart-own:own
// on the Command Chart against its base's, the pack fighter's names equal Zolo's) and chart-base (headless: a fighter
// without the role or names opens its base's chart), described where they are defined.
// P190: chara-stage-sfx (headless, versus:p1=chara-base:luf,p2=0,stage=0x12): the per-character pirate flags of
// stage/sfx_a_0.pac (stg_sfx<code>.tpl) load for 0x20 as its base's (mods/chara_stage.h), no unmapped touch.
// P194: chara-stage-flag (windowed, fixture chara-flag with flag.png written at test time; three runs of
// versus:p1=chara-flag:flag,p2=1,p2cpu=0,stage=0x12, one of chara-flag:plain and one of vanilla Luffy): the 1P flag (the
// left WANTED poster) holds the mod's magenta on the three runs (agreeing) and differs from Luffy's; plain's equals
// Luffy's; the [mods] stage flag line, the Characters row.
// P192: chara-esoteric (headless, versus:p1=chara-base:luf,p2=0,stage=0xA with OPGA_TEST_FORCE esoteric:p1, three runs and
// a vanilla Luffy run without a mod): the Secret Attack scene's objects, effect models and particle emitters match as
// vanilla Luffy's (mods/chara_esoteric.h, the [chara-probe] esoteric lines); esoteric-identity: the same without a mod, no
// row swapped, no object unmatched.
// Phase 9 step 1 (docs/mod-system-phase9.md; no fixture): force-status, force-effect, force-item (headless,
// versus:p1=0,p2=0,p2cpu=0,stage=0xA with the OPGA_TEST_FORCE actions status: / hit: / item_effect: / item: / pickup: /
// release: and the status and item probes), described where they are defined.
// Phase 9 step 5 (docs/mod-system-phase9.md L3; fixture effect-add): effect-side and effect-identity (headless, the same
// entry with item_effect: forces of the side slots and the status probe), described where they are defined.
// Phase 9 step 14 (docs/mod-system-phase9.md L6; fixtures status-add, effect-add, hud-icons, whose PNGs this script
// writes): the headless hud-icons case (the report's icon notes), the game cases status-icons-lines (headless,
// OPGA_TEST_HUD_PROBE) and status-icons (windowed, captures of the icons), described where they are defined.
// Phase 9 step 7 (docs/mod-system-phase9.md step 7, mods/points/status.h): status-script (fixture status-script: the veto,
// a status.tick provider of vanilla:poison, opga.status.get / set / clear, the events), status-edit (fixture status-edit:
// an edited vanilla:burning's duration and data tick, L4) and status-script-identity (fixture status-vanilla: every
// vanilla tick through vanilla(), the probe lines of a run with no mod), on the forced entry of step 1.
// Phase 9 step 9 (docs/mod-system-phase9.md L11, step 9; fixture support-add with hotpearl.spd written at test time by
// tools/spd.mjs): support-add and support-identity (headless, versus:p1=0,p2=0,p2cpu=0,stage=0xC with support:p1 and contact:p2),
// described where they are defined.
// Phase 9 step 13 (docs/mod-system-phase9.md L5, step 13, mods/status_look.h; fixture status-look): status-look-lines
// (headless: the look, tint and sound.play lines), status-look-fade (headless, P212: the frame count of every return of
// the tint), status-look and status-look-identity (windowed: P2 blue under the glow and back after it; burning looks the
// same with the fixture loaded and unused), described where they are defined; the headless
// status-look-report (the rows, the mod model's number, status-look-bad's refusals).
//
// P244 (docs/mod-system-phase6.md "P244: pictures in packs"; tools/tpl.mjs, tools/gxtex.mjs, fixture tpl-pictures whose
// PNGs this script writes): tpl-tool (headless: tools/tpl.mjs selftest on synthetic pictures and the disc's TPLs, and
// opga_gx_texture_tests) and tpl-pictures (windowed: Nami's select, costume-list, versus and Grand Battle menu pictures
// re-encoded from PNGs by pack.toml op = "pictures", captured on fighter_select:p1=2, versus:p1=2 and captain_select with
// the menu opened until Nami is drawn; without the mod none of the colours; P253: each capture a burst started by the
// log line of its screen and ended by its picture, see TPL_SELECT_TIMES).
//
// P249 (docs/mod-system-phase6.md "P249"; fixture tpl-pause whose PNGs this script writes): tpl-pause (windowed, versus
// and START: two words of the battle pause menu replaced by pack.toml op = "pictures", a plain picture at the word's size
// and one at another size; the pause menu opens, both rows show the pictures, the text service leaves the two words out
// of the cheats font and the Cheats item is made; without the mod the game's rows and all 28 words).
//
// OPGA_MODS_CHECK_ONLY=<case> (for example pack) runs only the game case of that name.
//
// The game cases also check that build/native/UserData did not change. Temp roots are deleted at the end unless a case
// failed.
//
// Phase 5 step 6 (docs/mod-system-phase5.md H10, step 6; design 18.2 R4d; tools/objreg.mjs, fixture stage-gimmick-new):
//   - headless objreg: --check on the disc's oga2.apf (the 128 .obj_reg / .obj_typ of the 64 stage packs identical when
//     written back and through the TOML form; no pack type in 0xF80-0xFFF) and --selftest (an added type and object
//     record round trip); skipped without data/extract;
//   - stage-gimmick-new (headless, versus:stage=0x40, ko:p2@frames=600, OPGA_TEST_GIMMICK_PROBE=0xF80): the case writes
//     brt_a.obj_typ with type 0x101 copied as 0xF80 and brt_a.obj_reg with the first 0x101 record copied as a record of
//     0xF80 (flag 0x80000, a node name on effect 0); the object is created (init once, the game's answer 1), updated
//     once a frame and exited after battle.end; the registration names it a new type of the pack.
//
// Phase 6 step 12 (docs/mod-system-phase6.md I15, step 12; tools/chara-status.mjs, no fixture):
//   - headless chara-status-tool: --check on the disc's oga2.apf (the 79 _status.bin of the chara packs identical when
//     written back and through the TOML form; r2st.py's census) and --selftest (every field edit changes exactly its
//     bytes, unused and reserved bytes copied, the refusals); skipped without data/extract.
//
// Phase 9 step 3 (docs/mod-system-phase9.md L11, step 3; tools/spd.mjs, no fixture):
//   - headless spd-tool: --check on the disc's oga2.apf (the 56 .spd entries of the support packs identical when written
//     back and through the TOML form; spd.py --check-apf's "identical 56 different 0" and the vault's census: 54 distinct
//     files with 176 states, 69 effect records, 230 cues, 96 attack records) and --selftest (every field edit in the
//     `from` form changes exactly its bytes, a sample through the whole TOML form, an added attack record, state,
//     launch entry, node and 37-character name, the layout limits and other refusals); when programs/ModResearch/r10d/
//     spd.py and `py` are there, spd.py's parse of the 56 entries and of the selftest's written files equals the port's
//     (--dump JSON) and spd.py writes those files back byte for byte. Skipped without data/extract.
//
// Ledger P243 (docs/mod-system-design.md 12.2.2; tools/gmf.mjs, tools/gmf-compose.mjs, no fixture):
//   - headless gmf-tool: gmf.mjs --check on the chara packs of the disc's oga2.apf (1,307 .gmf: parsed, written in the
//     canonical layout, parsed again to the same content, a fixed point; every display list decoded with its indices in
//     range, every skin group inside its limits and of at least two vertices) and --selftest; gmf-compose.mjs --check
//     (the 24 vanilla fighter bodies decoded to the composer's input, composed, decoded again to the same nodes and
//     triangle corners; the CMPR / RGB5A3 re-encode error bound) and --selftest (a synthetic rig: group splits, the
//     two-largest weights, links and user lists, PNG and codecs; vanilla:nam's round trip). Skipped without data/extract.
//
// Phase 6 step 6 (docs/mod-system-phase6.md I10, step 6; fixture chara-select-list: select.characters hides vanilla:syn
// and swaps vanilla:luf / vanilla:zor):
//   - chara-select-list (windowed, three runs and one without the mod; fighter_select:p1=20, so both pages start the 1P
//     cursor on Vivi, whose cell stays): the page line (cell 7 empty, cells 2 / 9 Zolo / Luffy, the DATA row not in
//     it), the script's edit line (the add refused); each face's middle, on a capture with the cursor at rest (P245:
//     a burst from 4 s after the scene change and the startup screen's end, its quietest pair of captures), differs
//     from the no-mod page at cells 2 and 9 (over 30) and 7 (over 6: Shanks is darkened in a new record) only (10 at
//     most elsewhere) and agrees between the three runs; the pointer adapter (mouse-menus) lists 27 cells, not 7;
//   - chara-select-pick (headless): LEFT from Luffy's new cell onto Zolo, A A A, the CPU's Crocodile A A A, the stage
//     select's A on RANDOM: the chara probe shows P1 Zolo (0x1 "zor") and P2 Crocodile (0x9 "crc"), ko:p2@frames=300.
//
// Phase 6 step 5 (docs/mod-system-phase6.md I6, step 5; fixtures costume-add and costume-picker):
//   - costume-picker (windowed, three runs; costume-add + costume-pick: every Luffy costume owned, eight in his list,
//     costume-pick:green with a solid green select_picture): fighter_select, A on Luffy, DOWN x6: the picker's rows line
//     "rows 3-7 of 8", the green portrait in the portrait box, the label band alike on the three runs; P198: green's
//     files.label_picture (solid white, drawn in the game's label tint, a solid yellow block) on row 4 after UP (labels
//     line 0x3 0x4 0x5 0x1 0xF9), which differs from a fourth run without the picture, where row 4 shows its base's "3P"
//     (index 0x3); the vanilla rows 0-2 alike in both. P231: the captures follow the game, not the clock (2 s after the
//     "rows 3-7" line, 1.5-2.3 s after the game reads UP), and the label checks use the darkest of those five frames
//     per pixel, which drops the glow that flickers behind the labels; the vanilla rows compare their label-yellow pixels;
//   - costume-pick (headless, costume-add on a fresh save: Luffy offers straw-coat, 0, 4, sun-vest): A, DOWN x2, A on
//     sun-vest, the support, the CPU's picks, A on the stage select's RANDOM (fighter_select:stage=0xA ends in unmapped
//     touches in PrjRecord::GetStageState after the stage select's A without any mod, so the route keeps RANDOM): the pick line and the battle's probe P1 costume
//     0x6 with chara/luf(_e)_7p_a.pac;
//   - costume-random (headless, costume-add + costume-random: only Luffy on the page, only his costumes 0 and
//     costume-add:straw-coat (5) owned): five Y presses on the grid: every random pick's costume is 0 or 5 (never a locked
//     one), at least one is 5. The Tournament roll has no direct entry; its handlers are covered by opga_mod_points_tests
//     (the hidden-fighter redraw) and the draw by opga_costume_tests.
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import * as objreg from './objreg.mjs';
import path from 'node:path';
import zlib from 'node:zlib';
import { spawn, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { checkGci, readRecordFields, RECORD, CARD_COPY } from './gci-check.mjs';
import * as hsdc from './hsdc.mjs';
import * as charaStatus from './chara-status.mjs';
import * as spdTool from './spd.mjs';
import * as gmfTool from './gmf.mjs';
import * as gmfCompose from './gmf-compose.mjs';
import * as tplTool from './tpl.mjs';
import * as gxTool from './gxtex.mjs';
import * as fsm from './fsm.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const ARGS = process.argv.slice(2);
const MODES = ['all', 'game', 'page', 'modram', 'guard'];
const MODE = MODES.find((m) => ARGS.includes(m)) ?? 'headless';
const EXE = path.resolve(ARGS.find((a) => !MODES.includes(a)) ??
  path.join(ROOT, 'build', ...(MODE === 'guard' ? ['guard', 'native'] : ['native']), 'opga-recomp.exe'));
const FIXTURES = path.join(ROOT, 'runtime', 'tests', 'mods');
const BASE = fs.mkdtempSync(path.join(os.tmpdir(), 'opga-mods-check-'));
// Tree removal with retries (P246): a file that a scanner still holds open makes one rmSync fail (EBUSY, EPERM,
// ENOTEMPTY) and leave an opga-mods-check-* folder in %TEMP%. Node waits 20 ms longer on each of the 10 tries.
const RM_TREE = { recursive: true, force: true, maxRetries: 10, retryDelay: 20 };
const FORBID = [/Structured exception/, /crash artifacts written/, /DUMPING CPU STATE/, /terminate called/,
  /graphics backend:/, /\[aurora/, /SystemBridge/];
const HASH = /^[0-9a-f]{16}$/;

if (!fs.existsSync(EXE)) {
  console.error(`mods-check: ${EXE} does not exist (build first: build/all.ps1 build)`);
  process.exit(2);
}

// A temp root with the fixture cases copied into its mods folder and a Config.toml with `enabled` (null: no key).
function makeRoot(name, cases, enabled, extraToml = '') {
  const root = path.join(BASE, name);
  const userData = path.join(root, 'UserData');
  const mods = path.join(root, 'mods');
  fs.mkdirSync(userData, { recursive: true });
  fs.mkdirSync(mods, { recursive: true });
  fs.writeFileSync(path.join(root, 'portable.txt'), 'One Piece: Grand Recompilation portable root (tools/mods-check.mjs)\n');
  for (const c of cases) fs.cpSync(path.join(FIXTURES, c), mods, { recursive: true });
  setEnabled(userData, enabled, extraToml);
  return { root, userData, mods };
}

function setEnabled(userData, enabled, extraToml = '') {
  const list = enabled === null ? '' : `enabled = [${enabled.map((id) => JSON.stringify(id)).join(', ')}]\n`;
  fs.writeFileSync(path.join(userData, 'Config.toml'),
    `[mods]\ndisabled = []\n${list}\n[paths]\nmods_root = "../mods"\n${extraToml}`);
}

function run(userData, args = []) {
  const logs = path.join(userData, 'Logs');
  const before = new Set(fs.existsSync(logs) ? fs.readdirSync(logs) : []);
  const started = Date.now();
  const r = spawnSync(EXE, ['--mods-check', ...args], {
    cwd: path.dirname(EXE), encoding: 'utf8', timeout: 30000, killSignal: 'SIGKILL',
    env: { ...process.env, OPGA_TEST_USER_DATA_DIR: userData },
  });
  const output = `${r.stdout ?? ''}${r.stderr ?? ''}`;
  const reportPath = path.join(logs, 'mods-report.md');
  const report = fs.existsSync(reportPath) ? fs.readFileSync(reportPath, 'utf8') : '';
  const freshRuns = (fs.existsSync(logs) ? fs.readdirSync(logs) : []).filter((n) => n.startsWith('run_') && !before.has(n));
  return { r, output, report, reportPath, freshRuns, logs, seconds: (Date.now() - started) / 1000 };
}

const setFolders = (userData) => {
  const cache = path.join(userData, 'Cache', 'mods');
  return fs.existsSync(cache) ? fs.readdirSync(cache).filter((n) => HASH.test(n)).sort() : null;
};
const setHashOf = (report) => (report.match(/^- Set hash: `([0-9a-f]{16})`$/m) ?? [])[1];

// The checks every --mods-check run must pass.
function common(res, expectStatus, problems) {
  if (res.r.error && res.r.error.code === 'ETIMEDOUT') problems.push('still running after 30 s (killed)');
  else if (res.r.status !== expectStatus) problems.push(`exit code ${res.r.status ?? res.r.signal}, expected ${expectStatus}`);
  const printed = res.output.match(/^mods-check: report (.+)$/m);
  if (!printed) problems.push('no "mods-check: report <path>" line');
  else if (path.resolve(printed[1].trim()) !== path.resolve(res.reportPath)) problems.push(`printed report path ${printed[1]} is not ${res.reportPath}`);
  if (!res.report.startsWith('# Mod report\n')) problems.push('Logs/mods-report.md missing or without its title');
  for (const section of ['## Bundled mods', '## User mods', '## Load order', '## File overrides', '## Errors and warnings', '## Notes']) {
    if (!res.report.includes(`\n${section}\n`)) problems.push(`report has no "${section}"`);
  }
  if (!hasModsSummary(res.output)) problems.push('no [mods] summary on stderr');
  for (const f of FORBID) if (f.test(res.output)) problems.push(`output has ${f}`);
  for (const runDir of res.freshRuns) {
    const extra = fs.readdirSync(path.join(res.logs, runDir)).filter((n) => n !== 'console.log');
    if (extra.length) problems.push(`crash artifacts in ${runDir}: ${extra.join(', ')}`);
  }
}

const expectRow = (report, id, state, problems, reason) => {
  const row = report.split('\n').find((l) => l.startsWith(`| \`${id}\` |`));
  if (!row) { problems.push(`no report row for ${id}`); return; }
  const cells = row.split(' | ');
  if (cells[3] !== state) problems.push(`${id} is "${cells[3]}", expected ${state}`);
  if (reason && !reason.test(row)) problems.push(`${id}'s row has no ${reason}: ${row}`);
};

const CASES = [];
const test = (name, fn) => CASES.push({ name, fn });

// The "[mods] user mods in <root>: ..." summary (mods/report.cpp), anywhere in a line: the game's stdout and stderr share
// the console, so another writer's partial line can come before it ("...(4096[mods] user mods in ...", P155).
const MODS_SUMMARY = /\[mods\] user mods in \S/;
function hasModsSummary(output) { return MODS_SUMMARY.test(output); }

test('summary match: the [mods] summary is found at a line start and after an interleaved partial line, not without it', () => {
  const p = [];
  const clean = '[runtime] Initializing\n[mods] user mods in ../mods: 1 on, 0 off\n';
  const interleaved = 'texture cache: 12 entries (4096[mods] user mods in ../mods: 1 on, 0 off\n[runtime] Initializing...\n';
  const split = '[mods] user mods in ../mods: 1 on[runtime] Initializing\n, 0 off\n';
  if (!hasModsSummary(clean)) p.push('a clean log has no summary');
  if (!hasModsSummary(interleaved)) p.push('an interleaved log has no summary');
  if (!hasModsSummary(split)) p.push('a summary cut by another writer has no summary');
  if (hasModsSummary('[runtime] Initializing\n[mods] user mods\n') || hasModsSummary('')) p.push('a log without the summary matches');
  return [p, { r: { status: 0 }, seconds: 0, output: '' }];
});

// ---- phase 4 step 6: gci-check on synthetic files ----

// A GCI of the game with a zero record (the size word only) and the right sum; no game bytes.
function syntheticGci() {
  const gci = Buffer.alloc(0x6040);
  gci.write('GOQEAF', 0, 'latin1');
  gci[0x07] = 2;
  gci.write('ONE PIECE:GRAND ADVENTURE', 0x08, 'latin1');
  gci.writeUInt32BE(0x40, 0x2C);
  gci.writeUInt16BE(0x0002, 0x30);
  gci.writeUInt16BE(0x0003, 0x32);
  gci[0x34] = 4;
  gci.writeUInt16BE(5, 0x36);
  gci.writeUInt16BE(3, 0x38);
  gci.write('ONE PIECE:GRAND ADVENTURE', 0x40, 'latin1');
  gci.write('01/01/2027 12:00:00\n', 0x60, 'latin1');
  gci.write('GANB', 0x2080, 'latin1');
  gci.writeUInt32BE(0x2218, RECORD);
  fixGciSum(gci);
  return gci;
}
function fixGciSum(gci) {
  let sum = 0;
  for (let i = RECORD; i < RECORD + CARD_COPY; i++) sum += gci[i];
  gci.writeUInt32BE((13 * sum) >>> 0, 0x2084);
}

test('gci-check (phase 4 step 6): a synthetic save passes; each damaged copy fails exactly its check; the CLI exits 0 / 1 and writes nothing', () => {
  const p = [];
  const fields = readRecordFields();
  if (fields.map((f) => f.name).join(' ') !== 'ranking.character password_fighter.character adventure.crew adventure.supports adventure.position') p.push(`tables.toml record fields: ${fields.map((f) => f.name).join(', ')}`);
  const good = syntheticGci();
  const failing = (gci) => checkGci(gci, fields).filter((r) => !r.ok).map((r) => r.name);
  if (failing(good).length) p.push(`the synthetic save fails: ${failing(good).join(', ')}`);
  const damage = [
    ['size', (g) => g.subarray(0, 0x6000)],
    ['file name', (g) => { g.write('X', 0x08, 'latin1'); return g; }],
    ['checksum', (g) => { g.writeUInt32BE(g.readUInt32BE(0x2084) + 13, 0x2084); return g; }],
    ['size word', (g) => { g.writeUInt32BE(0x2219, RECORD); fixGciSum(g); return g; }],
    ['field adventure.crew', (g) => { g[RECORD + 0x165F + 2] = 0x25; fixGciSum(g); return g; }],
    ['field adventure.supports', (g) => { g[RECORD + 0x1667 + 0x214] = 0x36; fixGciSum(g); return g; }],
    ['field ranking.character', (g) => { g.writeUInt32BE(0x20, RECORD + 0x740); fixGciSum(g); return g; }],
    ['costumes', (g) => { g[RECORD + 0xD08 + 0x34 * 3 + 4] = 0x20; fixGciSum(g); return g; }],
    ['states', (g) => { g.writeUInt32BE(5, RECORD + 0x1548 + 4); fixGciSum(g); return g; }],
  ];
  for (const [name, fn] of damage) {
    const bad = failing(fn(Buffer.from(good)));
    const want = name === 'size' ? ['size'] : [name];
    if (bad.join('|') !== want.join('|')) p.push(`damaged ${name}: fails ${bad.join(', ') || 'nothing'}`);
  }
  // The vanilla sentinels of the high-score character pass.
  const sentinel = Buffer.from(good);
  sentinel.writeUInt32BE(0x19, RECORD + 0x740);
  sentinel.writeUInt32BE(0xFFFFFFFF, RECORD + 0x744);
  fixGciSum(sentinel);
  if (failing(sentinel).length) p.push(`the high-score sentinels 0x19 / -1 fail: ${failing(sentinel).join(', ')}`);
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'opga-gci-check-'));
  const okFile = path.join(dir, 'good.gci'), badFile = path.join(dir, 'bad.gci');
  fs.writeFileSync(okFile, good);
  fs.writeFileSync(badFile, damage[4][1](Buffer.from(good)));
  const before = JSON.stringify(fs.readdirSync(dir).map((n) => [n, fs.statSync(path.join(dir, n)).mtimeMs]));
  const cli = (file) => spawnSync(process.execPath, [path.join(ROOT, 'tools', 'gci-check.mjs'), file], { encoding: 'utf8' });
  const a = cli(okFile), b = cli(badFile);
  if (a.status !== 0 || !/gci-check: 17\/17 pass/.test(a.stdout)) p.push(`CLI on the good file: exit ${a.status}, ${a.stdout.split('\n').at(-2)}`);
  if (b.status !== 1 || !/FAIL  field adventure\.crew: row 0 \[2\] = 0x25/.test(b.stdout)) p.push(`CLI on the bad file: exit ${b.status}`);
  if (JSON.stringify(fs.readdirSync(dir).map((n) => [n, fs.statSync(path.join(dir, n)).mtimeMs])) !== before) p.push('the CLI changed the folder');
  fs.rmSync(dir, RM_TREE);
  return [p, { r: { status: a.status }, seconds: 0, output: a.stdout }];
});

test('nothing enabled: exit 0, the mod is new, no set and no cache folder', () => {
  const p = [];
  const { userData } = makeRoot('nothing', ['good'], null);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'good-mod', 'new', p);
  if (!res.report.includes('- Set hash: none (no user mod is on)')) p.push('a set hash without a mod on');
  if (!res.report.includes('- Result: no user mod is enabled')) p.push('no "no user mod is enabled" result');
  if (setFolders(userData) !== null) p.push('Cache/mods was created');
  return [p, res];
});

test('good mod: exit 0, on, set hash, Cache/mods/<hash>/set.toml', () => {
  const p = [];
  const { userData, mods } = makeRoot('good', ['good'], ['good-mod']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'good-mod', 'on', p);
  const hash = setHashOf(res.report);
  if (!hash) p.push('no set hash in the report');
  else {
    const setToml = path.join(userData, 'Cache', 'mods', hash, 'set.toml');
    if (!fs.existsSync(setToml)) p.push(`no ${setToml}`);
    else if (!/id = "good-mod"\nversion = "1\.0\.0"/.test(fs.readFileSync(setToml, 'utf8'))) p.push('set.toml has no good-mod 1.0.0');
  }
  if (!res.report.includes(`- Mods root: \`${path.resolve(mods)}\``)) p.push('the mods root is not [paths] mods_root resolved against Config.toml');
  if (!/^1\. `good-mod` 1\.0\.0 - /m.test(res.report)) p.push('load order is not good-mod');
  if (!/\| `cheats-menu` \| [^|]+ \| on \|/.test(res.report)) p.push('bundled cheats-menu not listed on');
  return [p, res];
});

test('dependent pair: exit 0, the dependency loads first', () => {
  const p = [];
  const { userData } = makeRoot('pair', ['dependent-pair'], ['addon-mod', 'base-lib']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'addon-mod', 'on', p);
  expectRow(res.report, 'base-lib', 'on', p);
  if (!/^1\. `base-lib` 1\.2\.0 - .*\n2\. `addon-mod` 0\.3\.0 - /m.test(res.report)) p.push('load order is not base-lib, addon-mod');
  return [p, res];
});

for (const [fixture, ids, state, reason] of [
  ['bad-manifest', ['broken-mod'], 'error', /mod\.toml/],
  ['wrong-api', ['future-mod'], 'error', /needs mod API 2/],
  ['missing-dependency', ['needy-mod'], 'off', /missing dependency 'absent-mod'/],
  ['cycle', ['cycle-a', 'cycle-b'], 'off', /load-order cycle/],
  ['conflict', ['conflict-a', 'conflict-b'], 'off', /conflicts with/],
  ['id-mismatch', ['folder-name'], 'error', /is not named after mod\.id 'other-id'/],
  ['archive', ['packed-mod'], 'error', /archive mods are not supported yet/],
]) {
  test(`${fixture}: exit 1, ${ids.join(' and ')} ${state}`, () => {
    const p = [];
    const { userData } = makeRoot(fixture, [fixture], ids);
    const res = run(userData);
    common(res, 1, p);
    for (const id of ids) expectRow(res.report, id, state, p, reason);
    if (!/- \*\*error\*\* /.test(res.report)) p.push('no error line in the report');
    if (!res.report.includes('- Set hash: none')) p.push('a set hash although no mod is on');
    if (setFolders(userData) !== null) p.push('Cache/mods was created without a set');
    return [p, res];
  });
}

test('every fixture in one folder, only good ones enabled: exit 0', () => {
  const p = [];
  const all = fs.readdirSync(FIXTURES).filter((n) => fs.statSync(path.join(FIXTURES, n)).isDirectory());
  const { userData } = makeRoot('all', all, ['good-mod', 'base-lib', 'addon-mod']);
  const res = run(userData);
  common(res, 0, p);
  for (const id of ['good-mod', 'base-lib', 'addon-mod']) expectRow(res.report, id, 'on', p);
  expectRow(res.report, 'broken-mod', 'error', p);
  expectRow(res.report, 'conflict-a', 'new', p);
  return [p, res];
});

test('an enabled id with no folder: exit 1', () => {
  const p = [];
  const { userData } = makeRoot('gone', ['good'], ['good-mod', 'gone-mod']);
  const res = run(userData);
  common(res, 1, p);
  if (!res.report.includes('Enabled, but not in the mods folder: `gone-mod`.')) p.push('gone-mod not listed as missing');
  return [p, res];
});

test('--disable-mod: bundled off, a user mod id ignored with a warning', () => {
  const p = [];
  const { userData } = makeRoot('disable', ['good'], ['good-mod']);
  const res = run(userData, ['--disable-mod', 'cheats-menu', '--disable-mod=good-mod']);
  common(res, 0, p);
  if (!/\| `cheats-menu` \| [^|]+ \| off \|/.test(res.report)) p.push('cheats-menu is not off');
  expectRow(res.report, 'good-mod', 'on', p);
  if (!/- \*\*warning\*\* `good-mod`: \[mods\] disabled \/ --disable-mod names the user mod 'good-mod'/.test(res.report)) p.push('no warning for the user mod id');
  return [p, res];
});

test('set cache: the current set and the two most recent others are kept', () => {
  const p = [];
  const { userData } = makeRoot('cache', ['good', 'dependent-pair'], null);
  const keep = path.join(userData, 'Cache', 'mods', 'not-a-set');
  fs.mkdirSync(keep, { recursive: true });
  const sets = [['good-mod'], ['base-lib'], ['base-lib', 'addon-mod'], ['good-mod', 'base-lib']];
  const hashes = [];
  let res;
  for (const enabled of sets) {
    setEnabled(userData, enabled);
    res = run(userData);
    common(res, 0, p);
    const hash = setHashOf(res.report);
    if (!hash) { p.push(`no set hash for ${enabled}`); return [p, res]; }
    hashes.push(hash);
  }
  if (new Set(hashes).size !== hashes.length) p.push(`set hashes repeat: ${hashes}`);
  const expected = hashes.slice(1).sort();
  const found = setFolders(userData);
  if (JSON.stringify(found) !== JSON.stringify(expected)) p.push(`set folders ${found}, expected ${expected} (the first set pruned)`);
  if (!fs.existsSync(keep)) p.push('a folder not named like a set hash was deleted');
  // Back to the pruned first set: it is made again, and the least recently used of the others (set 2) goes.
  setEnabled(userData, sets[0]);
  res = run(userData);
  common(res, 0, p);
  if (setHashOf(res.report) !== hashes[0]) p.push(`set 1 again has hash ${setHashOf(res.report)}, expected ${hashes[0]}`);
  const again = setFolders(userData);
  const expectedAgain = [hashes[0], hashes[2], hashes[3]].sort();
  if (JSON.stringify(again) !== JSON.stringify(expectedAgain)) p.push(`after set 1 again: ${again}, expected ${expectedAgain}`);
  // Nothing enabled: no set and no new folder; the two most recently used sets stay.
  setEnabled(userData, []);
  res = run(userData);
  common(res, 0, p);
  const none = setFolders(userData);
  const expectedNone = [hashes[0], hashes[3]].sort();
  if (JSON.stringify(none) !== JSON.stringify(expectedNone)) p.push(`nothing enabled: ${none}, expected ${expectedNone}`);
  return [p, res];
});

test('table patches (phase 2 step 5): planned at boot, the later mod wins a cell, errors skip a row or a cell', () => {
  const p = [];
  const { userData } = makeRoot('tables', ['tables'], ['table-a', 'table-b']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'table-a', 'on', p);
  expectRow(res.report, 'table-b', 'on', p);
  if (!res.report.includes('\n## Table patches\n')) p.push('report has no "## Table patches"');
  for (const row of [
    '| `stage.music` | 0 (`vanilla:fsm_a`) | `track` | `vanilla:bgm_tours` (0x80BF) | `table-a` | the game\'s value |',
    '| `arena.ladder` | 37 | `character` | `vanilla:krk` (13) | `table-a` | the game\'s value |',
    '| `arena.ladder` | 37 | `level` | 60 | `table-a` | the game\'s value |',
    '| `stage.music` | 0 | `track` | 0x80BD | `table-b` | `table-a` |',
  ]) if (!res.report.includes(`\n${row}\n`)) p.push(`report has no row ${row}`);
  if ((res.report.match(/^\| `(stage\.music|arena\.ladder)` \|/gm) ?? []).length !== 4) p.push('the report does not list exactly 4 table values');
  if (!/- \*\*error\*\* `table-a`: patches\/music\.patch\.toml:\d+: no schema 'stage\.sounds' \(this runtime has arena\.ladder, character\.start_exp, character\.start_stats, stage\.music\); row skipped/.test(res.report)) p.push('no error for the unknown schema');
  if (!/- \*\*error\*\* `table-b`: patches\/override\.patch\.toml:\d+: stage\.music track = 0x7000 is out of range 0x8000 to 0x9FFF; cell skipped/.test(res.report)) p.push('no error for the track out of range');
  return [p, res];
});

// Phase 4 step 7: a music cue's WAV for a fixture (the file is not in the repository).
function writeThemeWav(file) {
  const tau = 2 * Math.PI, notes = [261.63, 329.63, 392.0, 523.25];
  fs.writeFileSync(file, soundWav(44100, 2, 4.0, (t, c) => {
    const n = notes[Math.min(3, Math.floor(t))], local = t - Math.floor(t);
    return 0.35 * Math.exp(-1.5 * local) * Math.sin(tau * n * t + c * 0.5) + 0.1 * Math.sin(tau * (n / 2) * t);
  }));
}

test('tables-registry (phase 4 step 7): patches name registry entries and music cues; numbers of vanilla entries warn, unknown names and extended numbers are errors', () => {
  const p = [];
  const { userData, mods } = makeRoot('tables-registry', ['table-ids', 'registry-probe', 'registry-other'], ['registry-probe', 'table-ids']);
  writeThemeWav(path.join(mods, 'table-ids', 'content', 'sounds', 'theme.wav'));
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'table-ids', 'on', p);
  for (const row of [
    '| `character.start_stats` | 32 (`registry-probe:probe`) | `level` | 9 | `table-ids` | the game\'s value |',
    '| `character.start_exp` | 32 (`registry-probe:probe`) | `exp` | 4321 | `table-ids` | the game\'s value |',
    '| `stage.music` | 64 (`registry-probe:arena`) | `track` | `table-ids:tours` (0x80BF) | `table-ids` | the game\'s value |',
    '| `stage.music` | 10 (`vanilla:arb_a`) | `track` | `table-ids:theme` (music cue; its stream id when its archive is composed) | `table-ids` | the game\'s value |',
    '| `character.start_stats` | 1 | `hp` | 2 | `table-ids` | the game\'s value |',
  ]) if (!res.report.includes(`\n${row}\n`)) p.push(`report has no row ${row}`);
  if ((res.report.match(/^\| `(stage\.music|character\.start_\w+|arena\.ladder)` \|/gm) ?? []).length !== 5) p.push('the report does not list exactly 5 table values');
  const line = (level, text) => new RegExp(`^- \\*\\*${level}\\*\\* \`table-ids\`: patches/ids\\.patch\\.toml:\\d+: ${text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}`, 'm');
  for (const [level, text] of [
    ['warning', 'character.start_stats key 1 is a number, the phase 2 form; "vanilla:zor" names this entry (taken)'],
    ['error', "character.start_stats key 'registry-probe:nobody': mod 'registry-probe' adds no character 'nobody' (its character entries: registry-probe:probe)"],
    ['error', "character.start_stats key 'registry-other:other': no mod 'registry-other' is on, so the character registry has no such entry"],
    ['error', "character.start_stats key 32 (0x20) is the extended id of 'registry-probe:probe' in this installation only"],
    ['error', "stage.music track 'table-ids:bell' is a cue of kind effect (stream), not a music stream"],
  ]) if (!line(level, text).test(res.report)) p.push(`report has no ${level} "${text}"`);
  if (fs.existsSync(path.join(userData, 'USA', 'ModSaves'))) p.push('--mods-check wrote USA/ModSaves');
  return [p, res];
});

test('hidden content (phase 2 step 6): content/remove.toml, the union, an unknown id, a list that would lose every entry', () => {
  const p = [];
  const { userData } = makeRoot('hidden', ['hidden'], ['hide-a', 'hide-b']);
  let res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'hide-a', 'on', p);
  expectRow(res.report, 'hide-b', 'on', p);
  for (const row of ['| `menu.top` | `top.card_collection` | `hide-a`, `hide-b` |',
    '| `menu.grand_battle` | `grand_battle.training` | `hide-a` |']) {
    if (!res.report.includes(`\n${row}\n`)) p.push(`report has no row ${row}`);
  }
  if ((res.report.match(/^\| `menu\.(top|grand_battle)` \|/gm) ?? []).length !== 2) p.push('the report does not list exactly 2 hidden entries');
  if (!/- \*\*error\*\* `hide-a`: content\/remove\.toml:1: 'top\.nope' names no menu entry \(skipped\); the entries are top\.grand_adventure, /.test(res.report)) p.push('no error for the unknown id top.nope');
  if (!/- \*\*warning\*\* `hide-a`: content\/remove\.toml:2: 'stages': hiding these comes with their registries in a later phase \(ignored\)/.test(res.report)) p.push('no warning for stages');
  if (!/^\[mods\] hidden content: 2 menu entries \(top\.card_collection, grand_battle\.training\)$/m.test(res.output)) p.push('no "[mods] hidden content: 2 menu entries" summary line');
  // hide-rest with hide-a would hide all five main menu entries: refused, the Grand Battle entry still hidden.
  setEnabled(userData, ['hide-a', 'hide-rest']);
  res = run(userData);
  common(res, 0, p);
  if (!/- \*\*error\*\*: menu\.top: the mods that are on \(hide-a, hide-rest\) hide every entry; the list needs one, so none of its entries is hidden/.test(res.report)) p.push('no error for the main menu without entries');
  if ((res.report.match(/^\| `menu\.(top|grand_battle)` \|/gm) ?? []).length !== 1 || !res.report.includes('\n| `menu.grand_battle` | `grand_battle.training` | `hide-a` |\n')) p.push('with hide-rest: not exactly the Grand Battle row');
  return [p, res];
});

// The rows of one mod's table in the report's "Options" section: { key: [type, value, source] }.
function optionRows(report, mod) {
  const section = report.split('\n## Options\n')[1]?.split('\n## ')[0] ?? '';
  const body = section.split(`### \`${mod}\`\n`)[1]?.split('\n### ')[0] ?? '';
  const rows = {};
  for (const m of body.matchAll(/^\| `([^`]+)` \| (\w+) \| `(.*)` \| (\w+) \|$/gm)) rows[m[1]] = [m[2], m[3], m[4]];
  return rows;
}

const expectOptions = (report, mod, want, problems) => {
  const rows = optionRows(report, mod);
  if (JSON.stringify(rows) !== JSON.stringify(want)) problems.push(`${mod}'s options are ${JSON.stringify(rows)}, expected ${JSON.stringify(want)}`);
};

test('options (phase 3 step 6): options.toml of every type, a bad one (rows dropped, the mod on), stored values checked', () => {
  const p = [];
  const { userData } = makeRoot('options', ['options'], ['opts-mod', 'bad-opts'],
    '\n[mods.opts-mod]\nlevel = 11\nmode = "nope"\ntitle = "Nami"\n');
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'opts-mod', 'on', p);
  expectRow(res.report, 'bad-opts', 'on', p);
  expectOptions(res.report, 'opts-mod', {
    fast: ['bool', 'false', 'default'], level: ['int', '3', 'default'], mode: ['choice', '"easy"', 'default'],
    title: ['string', '"Nami"', 'config'],
  }, p);
  expectOptions(res.report, 'bad-opts', { kept: ['bool', 'true', 'default'] }, p);
  const warnings = [
    "`opts-mod`: Config.toml [mods.opts-mod] level = 11: out of the range 1 to 9; the default 3 is used",
    '`opts-mod`: Config.toml [mods.opts-mod] mode = "nope": not one of the choices (easy, hard, custom); the default "easy" is used',
    "`bad-opts`: options.toml:2: unknown key 'colour' (ignored; options are [[option]] rows)",
    '`bad-opts`: options.toml:4: an option needs a key (row dropped)',
    "`bad-opts`: options.toml:9: option 'shape': type must be bool, int, choice or string (row dropped)",
    "`bad-opts`: options.toml:15: option 'range': min 10 is above max 1 (row dropped)",
    '`bad-opts`: options.toml:21: option \'pick\': default "c": not one of the choices (a, b) (row dropped)',
    '`bad-opts`: options.toml:27: option \'name\': default "too long": 8 characters, more than max_length 4 (row dropped)',
    "`bad-opts`: options.toml:33: option 'kept': 'min' is not a field of a bool option (ignored)",
    "`bad-opts`: options.toml:34: option 'kept': unknown field 'colour' (ignored)",
    "`bad-opts`: options.toml:37: option 'kept': a second option with this key (row dropped)",
  ];
  for (const w of warnings) if (!res.report.includes(`\n- **warning** ${w}\n`)) p.push(`report has no warning ${w}`);
  const count = (res.report.match(/^- \*\*warning\*\* `(opts-mod|bad-opts)`/gm) ?? []).length;
  if (count !== warnings.length) p.push(`${count} option warnings in the report, expected ${warnings.length}`);
  if (/^- \*\*error\*\*/m.test(res.report)) p.push('the report has an error');
  return [p, res];
});

// ---- game cases (step 3) ----

// ---- scripts (phase 3 step 4): the Luau script host on the fixtures runtime/tests/mods/scripts-* ----

// The Scripts row of a mod: [mod, entry, modules, memory, subscriptions, state] or null.
function scriptRow(report, mod) {
  const section = report.split('\n## Scripts\n')[1]?.split('\n## ')[0] ?? '';
  const row = section.split('\n').find((l) => l.startsWith(`| \`${mod}\` |`));
  return row ? row.split(' | ').map((c) => c.replace(/^\| /, '').replace(/ \|$/, '')) : null;
}

test('scripts-good: exit 0, the VM runs its entry and two modules, the Scripts row', () => {
  const p = [];
  const { userData } = makeRoot('scripts-good', ['scripts-good'], ['script-good']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'script-good', 'on', p);
  if (!res.report.includes('\n## Scripts\n')) p.push('report has no "## Scripts"');
  const row = scriptRow(res.report, 'script-good');
  if (!row) p.push('no Scripts row for script-good');
  else {
    if (row[1] !== '`scripts/main.luau`') p.push(`entry cell ${row[1]}`);
    if (!/^3 \(`scripts\/main\.luau`, `scripts\/util\.luau`, `scripts\/lib\/helper\.luau`\)$/.test(row[2])) p.push(`modules cell ${row[2]}`);
    if (!/^\d+ KiB$/.test(row[3])) p.push(`memory cell ${row[3]}`);
    if (row[5] !== 'running') p.push(`state ${row[5]}`);
  }
  if (!/^\[mod:script-good\] script-good loaded: Hello, Luffy, 42$/m.test(res.output)) p.push('no print line of the script');
  if (!/^\[scripts\] script-good: scripts\/main\.luau loaded \(3 modules, \d+ KiB\) in [\d.]+ ms$/m.test(res.output)) p.push('no load line');
  if (!/- Result: every enabled user mod loaded \(1 of 1\)\n/.test(res.report)) p.push('the result line is not "every enabled user mod loaded"');
  return [p, res];
});

for (const [fixture, ids, needles] of [
  ['scripts-syntax', ['script-syntax'], ["scripts/main.luau:3: Expected identifier when parsing expression, got '='"]],
  ['scripts-error', ['script-error'], ["scripts/main.luau:3: attempt to index nil with 'missing'"]],
  ['scripts-loop', ['script-loop'], ['scripts/main.luau:3: the entry chunk ran longer than 2000 ms (the load limit)']],
  ['scripts-capability', ['script-capability', 'script-capability-status', 'script-capability-item'],
    ['scripts/main.luau:2: capability memory_raw not declared', 'scripts/main.luau:2: capability status not declared',
      'scripts/main.luau:2: capability item not declared']],  // phase 9 step 7: status; step 12: item
  ['scripts-hook', ['script-hook-unknown'], ["scripts/main.luau:3: opga.hook.filter: there is no hook point 'battle.hit_result' for scripts"]],
  ['scripts-sandbox', ['script-io', 'script-os', 'script-loadstring', 'script-require-out'],
    ["scripts/main.luau:2: attempt to index nil with 'open'", 'scripts/main.luau:2: attempt to call a nil value',
      'scripts/main.luau:2: attempt to call a nil value',
      "scripts/main.luau:2: require: '../mod' is outside the mod's scripts folder"]],
]) {
  test(`${fixture}: exit 1, ${ids.join(', ')} on with ${ids.length > 1 ? 'their' : 'its'} scripts stopped`, () => {
    const p = [];
    const { userData } = makeRoot(fixture, [fixture], ids);
    const res = run(userData);
    common(res, 1, p);
    ids.forEach((id, i) => {
      expectRow(res.report, id, 'on', p);
      const row = scriptRow(res.report, id);
      if (!row) p.push(`no Scripts row for ${id}`);
      else if (row[5] !== 'stopped') p.push(`${id}: state ${row[5]}`);
      const quoted = needles[i].replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
      if (!new RegExp(`^- \\*\\*error\\*\\* \`${id}\`: scripts stopped: ${quoted}`, 'm').test(res.report)) p.push(`${id}: no report error "scripts stopped: ${needles[i]}"`);
      if (!new RegExp(`^### \`${id}\`: scripts stopped\\n\\n- Error: \`${quoted}`, 'm').test(res.report)) p.push(`${id}: no "### \`${id}\`: scripts stopped" block`);
      if (!new RegExp(`^\\[scripts\\] ${id}: scripts stopped: ${quoted}`, 'm').test(res.output)) p.push(`${id}: no stderr line`);
    });
    if (!/^mods-check: every enabled user mod loaded, but the scripts of \d+ mods? stopped$/m.test(res.output)) p.push('no "but the scripts of ... stopped" line');
    if (!/- Result: every enabled user mod loaded \(\d+ of \d+\); the scripts of \d+ stopped\n/.test(res.report)) p.push('the result line does not say the scripts stopped');
    if (fixture === 'scripts-loop' && res.seconds > 15) p.push(`the load limit took ${res.seconds} s`);
    return [p, res];
  });
}

test('scripts-nocap: exit 1, [scripts] entry without capabilities.scripts is an error, no VM', () => {
  const p = [];
  const { userData } = makeRoot('scripts-nocap', ['scripts-nocap'], ['script-nocap']);
  const res = run(userData);
  common(res, 1, p);
  expectRow(res.report, 'script-nocap', 'error', p, /scripts\.entry needs capabilities\.scripts = true/);
  if (scriptRow(res.report, 'script-nocap')) p.push('a Scripts row for a mod in error');
  if (/script-nocap ran/.test(res.output)) p.push('the script ran');
  return [p, res];
});

test('scripts isolated: script-error stops, script-good in the same set runs', () => {
  const p = [];
  const { userData } = makeRoot('scripts-two', ['scripts-good', 'scripts-error'], ['script-error', 'script-good']);
  const res = run(userData);
  common(res, 1, p);
  const good = scriptRow(res.report, 'script-good');
  const bad = scriptRow(res.report, 'script-error');
  if (!good || good[5] !== 'running') p.push('script-good is not running');
  if (!bad || bad[5] !== 'stopped') p.push('script-error is not stopped');
  if (!/^\[mod:script-good\] script-good loaded/m.test(res.output)) p.push('script-good did not run');
  return [p, res];
});

// Phase 3 step 5: the script API core at load (no game: no hook fires).
test('scripts-api: exit 0, the six API fixtures load with their subscriptions; opga.log and opga.options.get at top level', () => {
  const p = [];
  // script-status (phase 9 step 7): the five status points and opga.status at load.
  const ids = ['script-scenes', 'script-broken', 'script-slow', 'script-options', 'script-status'];
  ids.push('script-item');  // phase 9 step 12: the item points and opga.item
  const { userData } = makeRoot('scripts-api', ['scripts-api'], ids);
  const res = run(userData);
  common(res, 0, p);
  const want = {
    'script-scenes': '2 (`scene.change (event)`, `frame (event)`)',
    'script-broken': '2 (`frame (event)`, `scene.change (event)`)',
    'script-slow': '1 (`frame (event)`)',
    'script-options': '2 (`scene.change (event)`, `frame (event)`)',
    'script-status': '5 (`status.from_hit (phased filter)`, `status.applying (veto)`, `status.applied (event)`, ' +
      '`status.ended (event)`, `status.tick (provider, key "vanilla:poison")`)',
  };
  want['script-item'] = '5 (`item.touch (provider, key "vanilla:meat")`, `item.callback.update (provider, key "vanilla:bat")`, `item.pickup (veto)`, `item.release (phased filter)`, `item.ai (filter)`)';
  for (const id of ids) {
    expectRow(res.report, id, 'on', p);
    const row = scriptRow(res.report, id);
    if (!row) { p.push(`no Scripts row for ${id}`); continue; }
    if (row[5] !== 'running') p.push(`${id}: state ${row[5]}`);
    if (row[4] !== want[id]) p.push(`${id}: subscriptions ${row[4]}, expected ${want[id]}`);
  }
  if (!/^\[mod:script-scenes\] loaded: api 1\.0, scene\.change true, frame true, battle\.hit_result false$/m.test(res.output)) p.push('no load line of script-scenes');
  if (!/^\[mod:script-options\] options at load: fast=false level=3 mode=easy missing=nil$/m.test(res.output)) p.push('no options line of script-options');
  if (!/^\[mod:script-status\] loaded: status\.from_hit true, status\.applying true, status\.applied true, status\.ended true, status\.tick true, opga\.status true, get function, set function, clear function$/m.test(res.output)) p.push('no load line of script-status');
  // Phase 9 step 12: every item point is bound, opga.item.release is there with capabilities.item.
  if (!/^\[mod:script-item\] loaded: item\.touch true, item\.event true, item\.callback\.update true, item\.use true, item\.pickup true, item\.picked_up true, item\.release true, item\.damage true, item\.break true, item\.ai true, opga\.item true, release true, get function, held function$/m.test(res.output)) p.push('no load line of script-item');
  return [p, res];
});

// Phase 3 step 7: the menu lists for scripts at load (no menu opens headless).
const SCRIPTS_MENU_IDS = ['script-menu-order', 'script-menu-add', 'script-menu-hide-all'];
const SCRIPTS_MENU_SUBSCRIPTIONS = {
  'script-menu-order': '1 (`menu.top (list)`)',
  'script-menu-add': '3 (`menu.top (list)`, `menu.top.mode (event)`, `menu.grand_battle (list)`)',
  'script-menu-hide-all': '1 (`menu.grand_battle (list)`)',
};
function expectMenuScriptRows(report, p, label = '') {
  for (const id of SCRIPTS_MENU_IDS) {
    expectRow(report, id, 'on', p);
    const row = scriptRow(report, id);
    if (!row) { p.push(`${label}no Scripts row for ${id}`); continue; }
    if (row[5] !== 'running') p.push(`${label}${id}: state ${row[5]}`);
    if (row[4] !== SCRIPTS_MENU_SUBSCRIPTIONS[id]) p.push(`${label}${id}: subscriptions ${row[4]}, expected ${SCRIPTS_MENU_SUBSCRIPTIONS[id]}`);
  }
}
test('scripts-menu: exit 0, the three menu list fixtures load with their list subscriptions and menu.top.mode', () => {
  const p = [];
  const { userData } = makeRoot('scripts-menu', ['scripts-menu'], SCRIPTS_MENU_IDS);
  const res = run(userData);
  common(res, 0, p);
  expectMenuScriptRows(res.report, p);
  if (!/^\[mod:script-menu-order\] loaded: menu\.top true, menu\.grand_battle true, menu\.top\.mode true$/m.test(res.output)) p.push('no load line of script-menu-order');
  return [p, res];
});

// Phase 3 step 8: battle-script's subscriptions (the battle, AI level and stage music bindings).
const BATTLE_SCRIPT_SUBSCRIPTIONS = '7 (`battle.damage (phased filter)`, `ai.level (filter)`, `stage.music (filter)`, ' +
  '`battle.start (event)`, `battle.round_start (event)`, `battle.ko (event)`, `battle.end (event)`)';
test('battle-script: exit 0, the battle fixture loads with its seven subscriptions', () => {
  const p = [];
  const { userData } = makeRoot('battle-script', ['battle-script'], ['battle-script']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'battle-script', 'on', p);
  const row = scriptRow(res.report, 'battle-script');
  if (!row) p.push('no Scripts row for battle-script');
  else {
    if (row[5] !== 'running') p.push(`battle-script: state ${row[5]}`);
    if (row[4] !== BATTLE_SCRIPT_SUBSCRIPTIONS) p.push(`battle-script: subscriptions ${row[4]}`);
  }
  if (!/^\[mod:battle-script\] loaded: battle\.damage true, ai\.level true, stage\.music true, battle\.start true$/m.test(res.output)) p.push('no load line of battle-script');
  return [p, res];
});

// Phase 3 step 9: pause-item's subscriptions, its load line (its picture comes after the cheats menu's eleven, 0x110 to
// 0x11A, which the bundled mod asks for when it subscribes) and the lang note.
const PAUSE_ITEM_SUBSCRIPTIONS = '2 (`menu.pause (list)`, `battle.clock (phased filter)`)';
const PAUSE_ITEM_LOADED = /^\[mod:pause-item\] loaded: picture 0xB:0x11B "Mod item", text Mod item, menu\.pause true, battle\.clock true$/m;
test('pause-item: exit 0, the pause item fixture loads with its two subscriptions, its picture and its lang file', () => {
  const p = [];
  const { userData } = makeRoot('pause-item', ['pause-item'], ['pause-item']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'pause-item', 'on', p);
  const row = scriptRow(res.report, 'pause-item');
  if (!row) p.push('no Scripts row for pause-item');
  else {
    if (row[5] !== 'running') p.push(`pause-item: state ${row[5]}`);
    if (row[4] !== PAUSE_ITEM_SUBSCRIPTIONS) p.push(`pause-item: subscriptions ${row[4]}`);
  }
  if (!PAUSE_ITEM_LOADED.test(res.output)) p.push(`no load line of pause-item (${res.output.match(/^\[mod:pause-item\].*$/m)?.[0] ?? 'none'})`);
  if (!res.report.includes('lang/en.toml: 1 strings')) p.push('the report has no note "lang/en.toml: 1 strings"');
  return [p, res];
});

// Phase 3 step 10: the sound service's fixture. Its two WAV files are written here, not kept in the repository: a 1 s
// mono chime at 22,050 Hz (resampled to 48,000 Hz by the loader) and a 4 s stereo theme at 44,100 Hz.
function soundWav(rate, channels, seconds, sample) {
  const frames = Math.round(rate * seconds);
  const data = Buffer.alloc(frames * channels * 2);
  for (let f = 0; f < frames; f++) {
    for (let c = 0; c < channels; c++) {
      const v = Math.max(-1, Math.min(1, sample(f / rate, c)));
      data.writeInt16LE(Math.round(v * 32767), 2 * (f * channels + c));
    }
  }
  const head = Buffer.alloc(44);
  head.write('RIFF', 0, 'ascii'); head.writeUInt32LE(36 + data.length, 4); head.write('WAVEfmt ', 8, 'ascii');
  head.writeUInt32LE(16, 16); head.writeUInt16LE(1, 20); head.writeUInt16LE(channels, 22); head.writeUInt32LE(rate, 24);
  head.writeUInt32LE(rate * channels * 2, 28); head.writeUInt16LE(channels * 2, 32); head.writeUInt16LE(16, 34);
  head.write('data', 36, 'ascii'); head.writeUInt32LE(data.length, 40);
  return Buffer.concat([head, data]);
}
function writeSoundWavs(mods) {
  const dir = path.join(mods, 'sound-script', 'content', 'sounds');
  const tau = 2 * Math.PI;
  fs.writeFileSync(path.join(dir, 'chime.wav'), soundWav(22050, 1, 1.0, (t) =>
    Math.exp(-3 * t) * (0.5 * Math.sin(tau * 880 * t) + 0.3 * Math.sin(tau * 1320 * t))));
  const notes = [261.63, 329.63, 392.0, 523.25];
  fs.writeFileSync(path.join(dir, 'theme.wav'), soundWav(44100, 2, 4.0, (t, c) => {
    const n = notes[Math.min(3, Math.floor(t))], local = t - Math.floor(t);
    return 0.35 * Math.exp(-1.5 * local) * Math.sin(tau * n * t + c * 0.5) + 0.1 * Math.sin(tau * (n / 2) * t);
  }));
}
const SOUND_SCRIPT_SUBSCRIPTIONS = '3 (`scene.change (event)`, `frame (event)`, `stage.music (filter)`)';
const SOUND_SCRIPT_LOADED = /^\[mod:sound-script\] loaded: opga\.sound true, chime sound-script:chime effect file, theme sound-script:theme music file, tours sound-script:tours music stream$/m;
const soundRows = (report) => (report.split('\n## Sounds\n')[1]?.split('\n## ')[0] ?? '').split('\n')
  .filter((l) => l.startsWith('| `')).map((l) => l.split(' | ').map((c) => c.replace(/^\| /, '').replace(/ \|$/, '')));
test('sound-script: exit 0, the sound fixture loads, its cues are encoded to the set cache (then reused) and listed', () => {
  const p = [];
  const { userData, mods } = makeRoot('sound-script', ['sound-script'], ['sound-script']);
  writeSoundWavs(mods);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'sound-script', 'on', p);
  const row = scriptRow(res.report, 'sound-script');
  if (!row) p.push('no Scripts row for sound-script');
  else {
    if (row[5] !== 'running') p.push(`sound-script: state ${row[5]}`);
    if (row[4] !== SOUND_SCRIPT_SUBSCRIPTIONS) p.push(`sound-script: subscriptions ${row[4]}`);
  }
  if (!SOUND_SCRIPT_LOADED.test(res.output)) p.push(`no load line of sound-script (${res.output.match(/^\[mod:sound-script\].*$/m)?.[0] ?? 'none'})`);
  const rows = soundRows(res.report);
  const byCue = Object.fromEntries(rows.map((r) => [r[0], r]));
  const chime = byCue['`sound-script:chime`'], theme = byCue['`sound-script:theme`'], tours = byCue['`sound-script:tours`'];
  if (rows.length !== 3) p.push(`the Sounds section has ${rows.length} rows`);
  if (!chime || chime[1] !== 'effect' || !/^content\/sounds\/sounds\.toml: chime\.wav \(1\.00 s, \d+ bytes of ADX, encoded\)$/.test(chime[2]) || chime[3] !== '`eventeng.afs`' || chime[4] !== 'not composed') p.push(`Sounds row chime: ${chime?.join(' | ')}`);
  if (!theme || theme[1] !== 'music' || !/^content\/sounds\/sounds\.toml: theme\.wav \(4\.00 s, \d+ bytes of ADX, encoded, loops\)$/.test(theme[2]) || theme[3] !== '`oga_bgm.afs`') p.push(`Sounds row theme: ${theme?.join(' | ')}`);
  if (!tours || tours[2] !== 'content/sounds/sounds.toml: stream 0x80BF' || tours[4] !== '191' || tours[5] !== '0x80BF') p.push(`Sounds row tours: ${tours?.join(' | ')}`);
  const hash = setHashOf(res.report);
  const dir = hash ? path.join(userData, 'Cache', 'mods', hash, 'sounds', 'sound-script') : null;
  for (const [name, channels] of [['chime', 1], ['theme', 2]]) {
    const file = dir && path.join(dir, `${name}.adx`);
    if (!file || !fs.existsSync(file) || !fs.existsSync(path.join(dir, `${name}.stamp`))) { p.push(`no ${name}.adx and .stamp in the set cache`); continue; }
    const adx = fs.readFileSync(file);
    if (adx.readUInt16BE(0) !== 0x8000 || adx[4] !== 3 || adx[7] !== channels || adx.readUInt32BE(8) !== 48000 || adx[0x12] !== 4) p.push(`${name}.adx: header ${adx.subarray(0, 0x14).toString('hex')}`);
  }
  const again = run(userData);
  common(again, 0, p);
  const cached = soundRows(again.report).filter((r) => r[2].includes(', cached'));
  if (cached.length !== 2) p.push(`second start: ${cached.length} cues reused from the cache, not 2`);
  return [p, res];
});


// ---- phase 4 step 3: registries and the installation id map ----

const ID_MAP = path.join('USA', 'ModSaves', 'ids.toml');
// A report row of the Registries section's Entries table.
const entryRow = (report, stringId) => report.split('\n').find((l) => l.startsWith(`| \`${stringId}\` | `));
// The Id map table's rows: registry, entry, id, state.
const idRows = (report) => {
  const at = report.indexOf('\n### Id map\n');
  if (at < 0) return null;
  const end = report.indexOf('\n## ', at + 1);
  return report.slice(at, end < 0 ? undefined : end).split('\n').filter((l) => /^\| `[a-z_]+` \| `/.test(l))
    .map((l) => l.split(' | ').map((c) => c.replace(/^\| /, '').replace(/ \|$/, '').replaceAll('`', '')));
};
const reportLine = (report, level, mod, part) => report.split('\n').some((l) => l.startsWith(`- **${level}** \`${mod}\`: `) && l.includes(part));
const noteLine = (report, part) => report.split('\n').some((l) => l.startsWith('- ') && !l.startsWith('- **') && l.includes(part));

test('registries (phase 4 step 3): a hidden character and stage get 0x20 and 0x40, --mods-check plans the ids and writes no map', () => {
  const p = [];
  const { userData } = makeRoot('registries', ['registry-probe'], ['registry-probe']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'registry-probe', 'on', p);
  if (!res.report.includes('\n## Registries\n')) p.push('report has no "## Registries"');
  for (const row of ['| `character` | 24 | 1 | 0x21 | 0x20-0x3F, 0x60-0x7F |', '| `stage` | 42 | 1 | 0x41 | 0x40-0x7F |',
    '| `support` | 54 | 0 | 0x36 | 0x40-0x7F |', '| `special_game` | 8 | 0 | 0x8 | none |', '| `belonging` | 124 | 0 | 0x7C | none |',
    '| `enemy_group` | 99 | 0 | 0x63 | none |']) if (!res.report.includes(`\n${row}\n`)) p.push(`report has no registry row ${row}`);
  const probe = entryRow(res.report, 'registry-probe:probe'), arena = entryRow(res.report, 'registry-probe:arena');
  if (probe !== '| `registry-probe:probe` | `character` | `0x20` | `vanilla:luf` | `vanilla:luf` | no (hidden) | `registry-probe` | `content/characters/probe/character.toml` |') p.push(`entry row: ${probe}`);
  if (arena !== '| `registry-probe:arena` | `stage` | `0x40` | `vanilla:arb_a` | empty value | no (hidden) | `registry-probe` | `content/stages/arena/stage.toml` |') p.push(`entry row: ${arena}`);
  const ids = idRows(res.report);
  if (!ids || ids.map((r) => r.join(' ')).join('; ') !== 'character registry-probe:probe 0x20 assigned; stage registry-probe:arena 0x40 assigned') p.push(`id map rows: ${JSON.stringify(ids)}`);
  if (!res.report.includes('- File: `USA/ModSaves/ids.toml` (planned: --mods-check writes no map)')) p.push('the id map is not "planned: --mods-check writes no map"');
  if (fs.existsSync(path.join(userData, ID_MAP)) || fs.existsSync(path.join(userData, 'USA'))) p.push('--mods-check wrote USA/ModSaves');
  for (const line of ['[mods] registry character 0x20 = registry-probe:probe (assigned, base vanilla:luf, hidden)',
    '[mods] registry stage 0x40 = registry-probe:arena (assigned, base vanilla:arb_a, hidden)',
    '[mods] ids: USA/ModSaves/ids.toml planned: --mods-check writes no map (2 assigned, 0 kept, 0 reserved, 0 refused)']) {
    if (!res.output.split(/\r?\n/).includes(line)) p.push(`no stderr line "${line}"`);
  }
  if (/\*\*(error|warning)\*\*/.test(res.report)) p.push('report has errors or warnings');
  // Without a mod the section still lists the vanilla registries, no entries and no map.
  const none = run(makeRoot('registries-none', [], null).userData);
  common(none, 0, p);
  if (!none.report.includes('\n| `character` | 24 | 0 | 0x18 | 0x20-0x3F, 0x60-0x7F |\n') || !none.report.includes('\n### Entries\n\nNo mod entries.\n') ||
    !none.report.includes('- File: `USA/ModSaves/ids.toml` (none yet)')) p.push('the no-mod report has no vanilla Registries section with "No mod entries." and "none yet"');
  return [p, res];
});

test('registries-map: the id map keeps ids, reports an unloaded mod\'s ids as reserved and does not hand them out; --mods-check leaves the map as it is', () => {
  const p = [];
  const { userData } = makeRoot('registries-map', ['registry-probe', 'registry-third'], ['registry-third', 'registry-probe']);
  const map = '[format]\nversion = 1\n\n[character]\n"gone-mod:old" = 0x20\n"registry-probe:probe" = 0x22\n\n[stage]\n"registry-probe:arena" = 0x45\n';
  fs.mkdirSync(path.join(userData, 'USA', 'ModSaves'), { recursive: true });
  fs.writeFileSync(path.join(userData, ID_MAP), map);
  const res = run(userData);
  common(res, 0, p);
  const ids = idRows(res.report)?.map((r) => r.join(' ')).join('; ');
  // registry-third loads first: the lowest id the map does not hold is 0x21 (0x20 stays gone-mod's).
  if (ids !== 'character gone-mod:old 0x20 reserved; character registry-third:third 0x21 assigned; character registry-probe:probe 0x22 kept; stage registry-probe:arena 0x45 kept') p.push(`id map rows: ${ids}`);
  if (!noteLine(res.report, 'character id 0x20 stays reserved for gone-mod:old, which is not loaded')) p.push('no note for the reserved id');
  if (fs.readFileSync(path.join(userData, ID_MAP), 'utf8') !== map) p.push('--mods-check changed ids.toml');
  if (fs.readdirSync(path.join(userData, 'USA', 'ModSaves')).length !== 1) p.push('--mods-check wrote beside ids.toml');
  return [p, res];
});

test('registries-bad: refused and warned declarations (unknown base, non-vanilla fallback, bad name, a name twice, a flat add, a mask-flag edit, an unknown edit, later-phase keys)', () => {
  const p = [];
  const { userData } = makeRoot('registries-bad', ['registry-bad'], ['registry-bad']);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'registry-bad', 'on', p);
  const mod = 'registry-bad';
  for (const [level, part] of [
    ['error', "registry-bad:nobase refused: base 'vanilla:xyz' is not a vanilla character"],
    ['error', "save_fallback 'registry-bad:nobase' of registry-bad:fallback is not a vanilla character"],
    ['error', "'Bad Name' is not a name"],
    ['error', 'registry-bad:fallback refused: a second character of that name in the mod'],
    ['error', 'a new character is content/characters/<name>/character.toml; this file needs edit'],
    ['error', "edit 'vanilla:ghost' names no character entry"],
    ['warning', "'default_hidden' of vanilla:enl cannot be edited: the game tests it as 1 << id"],
    ['warning', "'no_such_flag' is not a character flag of tables.toml (ignored)"],
    ['warning', "'duck_race_mount' is a value field (a number) (ignored)"],
    // Phase 6 step 2 reads code and [files] (mods/chara_content.h): the fixture's pack a is not in the mod.
    ['error', "files.a: 'chara/fbk_a.pac' is missing (ignored; the base's file stays)"],
    ['warning', "'type' is read by phase 6 (ignored in phase 4)"],
  ]) if (!reportLine(res.report, level, mod, part)) p.push(`no ${level} "${part}"`);
  // Phase 6 step 7: a character's visible = true is honoured (the character select's runtime pages), so no note.
  if (noteLine(res.report, 'registry-bad:fallback stays hidden (visible = false)')) p.push('visible = true of a character is still noted as hidden');
  const fallback = entryRow(res.report, 'registry-bad:fallback'), helper = entryRow(res.report, 'registry-bad:helper');
  if (!fallback?.startsWith('| `registry-bad:fallback` | `character` | `0x20` | `vanilla:crc` | empty value | yes |')) p.push(`entry row: ${fallback}`);
  if (!helper?.startsWith('| `registry-bad:helper` | `support` | `0x40` | `vanilla:kjg` | empty value | no (hidden) |')) p.push(`entry row: ${helper}`);
  if (entryRow(res.report, 'registry-bad:nobase')) p.push('the refused entry has a row');
  for (const row of ['| `registry-bad:fallback` | `third_super` | true | the base\'s value false | `registry-bad` |',
    '| `vanilla:enl` | `third_super` | true | the vanilla value false | `registry-bad` |']) {
    if (!res.report.includes(`\n${row}\n`)) p.push(`report has no flag row ${row}`);
  }
  if (res.report.includes('| `vanilla:enl` | `default_hidden` |')) p.push('the refused mask-flag edit has a flag row');
  return [p, res];
});

test('registries-capacity: the 65th character is refused, ids skip 0x40-0x5F', () => {
  const p = [];
  const { userData, mods } = makeRoot('registries-capacity', [], ['registry-many']);
  const dir = path.join(mods, 'registry-many');
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(path.join(dir, 'mod.toml'), '[mod]\nid = "registry-many"\nname = "Registry many"\nversion = "1.0.0"\napi = "1"\n');
  for (let i = 0; i < 65; i++) {
    const name = `c${String(i).padStart(2, '0')}`;
    fs.mkdirSync(path.join(dir, 'content', 'characters', name), { recursive: true });
    // Phase 6 step 2: a fighter without a base needs its own packs and a costume, so these have one.
    fs.writeFileSync(path.join(dir, 'content', 'characters', name, 'character.toml'), '[character]\nbase = "vanilla:luf"\n');
  }
  const res = run(userData);
  common(res, 0, p);
  const ids = idRows(res.report) ?? [];
  if (ids.length !== 64) p.push(`${ids.length} ids, not 64`);
  if (ids[0]?.[2] !== '0x20' || ids[31]?.[2] !== '0x3F' || ids[32]?.[2] !== '0x60' || ids[63]?.[2] !== '0x7F') p.push(`ids ${ids[0]?.[2]} ${ids[31]?.[2]} ${ids[32]?.[2]} ${ids[63]?.[2]}`);
  if (ids.some((r) => { const n = parseInt(r[2], 16); return n >= 0x40 && n < 0x60; })) p.push('an id in 0x40-0x5F');
  if (!reportLine(res.report, 'error', 'registry-many', 'registry-many:c64 refused: no free character id (0x20-0x3F, 0x60-0x7F: 64 ids, 0 reserved')) p.push('no error for the 65th character');
  if (!res.report.includes('\n| `character` | 24 | 64 | 0x80 | 0x20-0x3F, 0x60-0x7F |\n')) p.push('the character registry row is not 24 + 64, size 0x80');
  return [p, res];
});

test('registries-corrupt: a map that does not parse is refused with an error; --mods-check neither renames nor rewrites it', () => {
  const p = [];
  const { userData } = makeRoot('registries-corrupt', ['registry-probe'], ['registry-probe']);
  fs.mkdirSync(path.join(userData, 'USA', 'ModSaves'), { recursive: true });
  fs.writeFileSync(path.join(userData, ID_MAP), '[format\nversion = 1\n');
  const res = run(userData);
  common(res, 0, p);
  if (!/- \*\*error\*\*: the id map is refused: USA\/ModSaves\/ids\.toml:\d+: not valid TOML: .*; it is kept as USA\/ModSaves\/ids\.toml\.bad and a new map is made/.test(res.report)) p.push('no error for the refused map');
  const ids = idRows(res.report)?.map((r) => r.join(' ')).join('; ');
  if (ids !== 'character registry-probe:probe 0x20 assigned; stage registry-probe:arena 0x40 assigned') p.push(`id map rows: ${ids}`);
  if (fs.readFileSync(path.join(userData, ID_MAP), 'utf8') !== '[format\nversion = 1\n' || fs.existsSync(path.join(userData, `${ID_MAP}.bad`))) p.push('--mods-check touched the refused map');
  return [p, res];
});

// ---- phase 9 step 2: the status, item_effect, item and hazard registries (docs/mod-system-phase9.md step 2; fixtures
// status-add, effect-add, item-add, status-bad) ----

// item-add:firepot's model: the brazier's kagari.gmf from stage/arb_a_0.pac of the disc (no game bytes in the fixture).
function writeItemAddModel(mods) {
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const pack = fsm.readApfFile(apf, 'stage/arb_a_0.pac');
  const entry = pack && fsm.pacEntries(pack).find((e) => e.name === 'kagari.gmf');
  if (!entry) throw new Error('no kagari.gmf in stage/arb_a_0.pac of the disc');
  const out = path.join(mods, 'item-add', 'models', 'firepot.gmf');
  fs.mkdirSync(path.dirname(out), { recursive: true });
  fs.writeFileSync(out, fsm.entryData(pack, entry));
}
// A row of the report's "Statuses and items" table.
const statusItemRow = (report, stringId) => {
  const at = report.indexOf('\n## Statuses and items\n');
  if (at < 0) return null;
  return report.slice(at).split('\n').find((l) => l.startsWith(`| \`${stringId}\` | `)) ?? null;
};

test('registries-status (phase 9 step 2): statuses 0x20-0x22 with their hit types, item effects 0x10-0x12, items 0x1300-0x1302; status-bad refused with one error each; the item count (80126040) counts the 3 appended records (0x75 -> 0x78, phase 9 step 6)', () => {
  const p = [];
  const enabled = ['status-add', 'effect-add', 'item-add', 'status-bad'];
  const { userData, mods } = makeRoot('registries-status', enabled, enabled);
  writeItemAddModel(mods);
  const res = run(userData);
  common(res, 0, p);
  for (const id of enabled) expectRow(res.report, id, 'on', p);
  for (const row of ['| `status` | 18 | 3 | 0x23 | 0x20-0xFF |', '| `item_effect` | 10 | 3 | 0x13 | 0x10-0x3F |',
    '| `item` | 23 | 3 | 0x1303 | 0x1300-0x1FFF |', '| `hazard` | 10 | 0 | 0x110A | 0x1300-0x1FFF |']) {
    if (!res.report.includes(`\n${row}\n`)) p.push(`report has no registry row ${row}`);
  }
  if (!res.report.includes('\n## Statuses and items\n')) p.push('report has no "## Statuses and items"');
  for (const [sid, row] of [
    ['status-add:soaked', '| `status-add:soaked` | `status` | `0x20` | `0x20` | - | duration 300 (step 4); tick 1% every 30 (step 4); blocks vanilla:burning (step 4) | added | `status-add` |'],
    ['status-add:venom', '| `status-add:venom` | `status` | `0x21` | `0x21` | - | duration 240 (step 4); scaled_by_stat true (step 4); tick 2% every 20, can_ko (step 4) | added | `status-add` |'],
    ['status-add:slow', '| `status-add:slow` | `status` | `0x22` | `0x22` | - | duration 600 (step 4); speed 0.5 (step 10) | added | `status-add` |'],
    ['effect-add:haste', '| `effect-add:haste` | `item_effect` | `0x10` | - | - | duration 600 (step 5); acts_as vanilla:shoes (step 5); mirror 0x04 (step 5) | added | `effect-add` |'],
    ['effect-add:edge', '| `effect-add:edge` | `item_effect` | `0x11` | - | - | duration 600 (step 5); acts_as vanilla:sword (step 5); mirror 0x01 (step 5); group item (step 5) | added | `effect-add` |'],
    ['effect-add:wall', '| `effect-add:wall` | `item_effect` | `0x12` | - | - | acts_as vanilla:shield (step 5); mirror 0x02 (step 5) | added | `effect-add` |'],
    ['item-add:crate', '| `item-add:crate` | `item` | `0x1300` | - | `vanilla:box` | category container (step 6); model vanilla:box (step 6) | added | `item-add` |'],
    ['item-add:tonic', '| `item-add:tonic` | `item` | `0x1301` | - | `vanilla:meat` | category touch (step 6); touch heal 0.2, status status-add:soaked (step 12) | added | `item-add` |'],
    ['item-add:firepot', '| `item-add:firepot` | `item` | `0x1302` | - | `vanilla:kagari` | category carried (step 6); model models/firepot.gmf (step 6); attacks set 0 damage 120 hit type 0x21 (status-add:venom) (step 6) | added | `item-add` |'],
  ]) {
    const got = statusItemRow(res.report, sid);
    if (got !== row) p.push(`row of ${sid}: ${got ?? 'missing'}`);
  }
  const mod = 'status-bad';
  const refusals = [
    ['error', 'status-bad:nodur refused: an added status needs duration = <frames> (0: no time limit)'],
    ['error', 'status-bad:stolen refused: hit type 0x01 gives vanilla:burning'],
    ['error', "status-bad:noslot refused: acts_as 'vanilla:cape' is no vanilla item-effect slot"],
    // P225: AttackMain's own +0x230 bits.
    ['error', "status-bad:marker80 refused: mirror 0x80 names 0x80, AttackMain's own bits of fighter +0x230 (0x80 the jewel's move, 0x800 slot 9's; AttackExit clears them with slots 3 / 9 at 80032390 / 800323B0)"],
    ['error', "status-bad:marker800 refused: mirror 0x804 names 0x800, AttackMain's own bits of fighter +0x230 (0x80 the jewel's move, 0x800 slot 9's; AttackExit clears them with slots 3 / 9 at 80032390 / 800323B0)"],
    ['error', "status-bad:helper refused: base 'vanilla:kjg' is a support entry, not a vanilla item or hazard"],
  ];
  for (const [level, part] of refusals) if (!reportLine(res.report, level, mod, part)) p.push(`no ${level} "${part}"`);
  const lines = res.report.split('\n');
  const badLines = lines.filter((l) => /^- \*\*(error|warning)\*\* `status-bad`: /.test(l));
  if (badLines.length !== refusals.length) p.push(`status-bad has ${badLines.length} error / warning line(s), not ${refusals.length}: ${badLines.join(' / ')}`);
  const others = lines.filter((l) => /^- \*\*(error|warning)\*\* /.test(l) && !l.includes('`status-bad`'));
  if (others.length) p.push(`errors or warnings of the other mods: ${others.join(' / ')}`);
  for (const sid of ['status-bad:nodur', 'status-bad:stolen', 'status-bad:noslot', 'status-bad:helper', 'status-bad:marker80', 'status-bad:marker800']) {
    if (statusItemRow(res.report, sid) || entryRow(res.report, sid)) p.push(`the refused ${sid} has a row`);
  }
  const ids = idRows(res.report)?.map((r) => r.join(' ')).join('; ');
  const expected = ['status status-add:soaked 0x20 assigned', 'status status-add:venom 0x21 assigned', 'status status-add:slow 0x22 assigned',
    'item_effect effect-add:haste 0x10 assigned', 'item_effect effect-add:edge 0x11 assigned', 'item_effect effect-add:wall 0x12 assigned',
    'item item-add:crate 0x1300 assigned', 'item item-add:tonic 0x1301 assigned', 'item item-add:firepot 0x1302 assigned'].join('; ');
  if (ids !== expected) p.push(`id map rows: ${ids}`);
  for (const line of ['[mods] registry status 0x20 = status-add:soaked (assigned, visible)',
    '[mods] registry item 0x1302 = item-add:firepot (assigned, visible)',
    '[mods] status 0x20 status-add:soaked: added, hit type 0x20', '[mods] item 0x1300 item-add:crate: added, base vanilla:box',
    '[mods] ids: USA/ModSaves/ids.toml planned: --mods-check writes no map (9 assigned, 0 kept, 0 reserved, 0 refused)']) {
    if (!res.output.split(/\r?\n/).includes(line)) p.push(`no stderr line "${line}"`);
  }
  // Phase 9 step 6: the item count (80126040) counts the 3 appended records; the hit-type words are counted when the game
  // starts (FillTableCopies reads the base's rows), so --mods-check lists only the count.
  if (!res.report.includes('\n| `0x80126040` | `item` | entries/read | 0x75 | 0x78 |\n')) p.push('the report has no bound word row 0x80126040 item 0x75 -> 0x78');
  if (/\| `0x801260A0` \|/.test(res.report)) p.push('the report lists the end word 801260A0 under --mods-check');
  if (!res.report.includes('| `item-add:firepot` | `item` | `0x1302` | `vanilla:kagari` | carried | 0x29 `models/firepot.gmf` as x1302.gmf | at the game\'s start | `item-add` |')) p.push('the report has no Items row of the firepot (model key 0x29, rows at the game\'s start)');
  if (fs.existsSync(path.join(userData, 'USA'))) p.push('--mods-check wrote USA/ModSaves');
  return [p, res];
});

// ---- phase 9 step 14: the runtime HUD layer's icons (mods/status_hud.h, mods/points/hud.h; fixture hud-icons) ----

// The icons of the fixture hud-icons, written when it is copied (no picture in the repository): 32 x 32 solid colours
// that a capture finds in the HUD (haste magenta, drop blue, poison yellow, sword green).
const HUD_ICONS = { 'drop.png': [0, 90, 255, 255], 'haste.png': [255, 0, 255, 255], 'poison.png': [255, 230, 0, 255], 'sword.png': [0, 230, 60, 255] };
function writeHudIcons(mods) {
  const dir = path.join(mods, 'hud-icons', 'icons');
  fs.mkdirSync(dir, { recursive: true });
  for (const [name, rgba] of Object.entries(HUD_ICONS)) fs.writeFileSync(path.join(dir, name), solidPng(32, 32, rgba));
}

test('hud-icons (phase 9 step 14): look.icon of status-add:soaked, effect-add:haste, vanilla:poison and vanilla:sword (fixture hud-icons, its PNGs written here) planned with a note each and no error; without the PNGs each icon is refused with one error', () => {
  const p = [];
  const enabled = ['status-add', 'effect-add', 'hud-icons'];
  const { userData, mods } = makeRoot('hud-icons', enabled, enabled);
  writeHudIcons(mods);
  const res = run(userData);
  common(res, 0, p);
  for (const id of enabled) expectRow(res.report, id, 'on', p);
  for (const part of ['status icon status-add:soaked: icons/drop.png (look.icon, the runtime HUD layer, phase 9 step 14)',
    'status icon vanilla:poison: icons/poison.png (look.icon', 'item_effect icon effect-add:haste: icons/haste.png (look.icon',
    'item_effect icon vanilla:sword: icons/sword.png (look.icon']) {
    if (!reportLine(res.report, 'note', 'hud-icons', part) && !res.report.includes(part)) p.push(`no note "${part}"`);
  }
  const bad = res.report.split('\n').filter((l) => /^- \*\*(error|warning)\*\* /.test(l));
  if (bad.length) p.push(`errors or warnings: ${bad.join(' / ')}`);
  // Without the PNGs: one error per icon, the mod still on.
  const missing = makeRoot('hud-icons-missing', enabled, enabled);
  const r2 = run(missing.userData);
  common(r2, 0, p);
  for (const sid of ['status-add:soaked', 'vanilla:poison', 'effect-add:haste', 'vanilla:sword']) {
    if (!reportLine(r2.report, 'error', 'hud-icons', `look.icon of ${sid}: 'icons/`)) p.push(`missing PNGs: no error for ${sid}`);
  }
  expectRow(r2.report, 'hud-icons', 'on', p);
  res.seconds += r2.seconds;
  return [p, res];
});

// ---- phase 5 step 7: tools/hsdc.mjs on the disc's collision files (docs/mod-system-phase5.md step 7) ----
test('hsdc (phase 5 step 7): --check rebuilds the 47 collision files of the stage packs byte for byte (17 older-layout files refused); --selftest: export and build of arb_a answer every floor query as the vanilla file, raised by 2.0 2.0 higher', () => {
  const p = [];
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const started = Date.now();
  if (!fs.existsSync(apf)) return [p, { r: { status: 0 }, seconds: 0, output: `no ${apf}: skipped` }];
  const lines = [];
  const r = hsdc.check(apf, (l) => lines.push(l));
  if (r.ok !== 47 || r.bad !== 0 || r.older !== 17) p.push(`--check: identical ${r.ok}, different ${r.bad}, older layout ${r.older} (47 / 0 / 17 expected)`);
  for (const l of lines.filter((x) => x.startsWith('DIFF'))) p.push(l);
  p.push(...hsdc.selftest(apf, (l) => lines.push(l)));
  console.log(`      ${lines.filter((l) => l.startsWith('hsdc')).join('; ')}`);
  return [p, { r: { status: 0 }, seconds: (Date.now() - started) / 1000, output: lines.join('\n') }];
});


// build/mods-check-tmp holds one folder per mods-check process (P197): <pid>-<start ms>. This process's is created
// when its game cases start and removed when they pass; the folders of processes that are gone (a failed run's roots,
// a killed run) and the roots of the layout before P197 (case folders directly under build/mods-check-tmp) are removed
// then too. A folder whose process still runs is never touched.
const GAME_TMP = path.join(ROOT, 'build', 'mods-check-tmp');
const GAME_BASE = path.join(GAME_TMP, `${process.pid}-${Date.now()}`);
const processAlive = (pid) => {
  try { process.kill(pid, 0); return true; } catch (error) { return error.code === 'EPERM'; }
};
function clearStaleGameRoots() {
  if (!fs.existsSync(GAME_TMP)) return;
  for (const name of fs.readdirSync(GAME_TMP)) {
    const owner = name.match(/^(\d+)-\d+$/);
    if (owner && (Number(owner[1]) === process.pid || processAlive(Number(owner[1])))) continue;
    try { fs.rmSync(path.join(GAME_TMP, name), { recursive: true, force: true }); } catch (error) {
      console.log(`mods-check: could not remove the stale root ${name} (${error.code ?? error})`);
    }
  }
}
const SHOTS = path.join(ROOT, 'build', 'logs', 'mods-check');
const DISC = path.join(ROOT, 'data', 'extract');
const DEV_USER_DATA = path.join(path.dirname(EXE), 'UserData');
const GAME_KILL_MS = 45000;
// The boot's card question on a fresh card: 0xF "no game data, cancel load?" (cursor on NO: LEFT, A), then 5 "Cancelled" (A).
const CARD_ROUTE = '8:LEFT:0.2;9:A:0.2;11:A:0.2';
const LOGO_TEXTURE = 'tex1_256x128_3bfcee483ef6be60_5.png';
const GAME_FORBID = [/Structured exception/, /crash artifacts written/, /DUMPING CPU STATE/, /terminate called/];
// ---- phase 5 step 2: reskinned stages ----

// A row of the report's Stages section by string id, as its cells.
const stageRow = (report, stringId) => {
  const at = report.indexOf('\n## Stages\n');
  if (at < 0) return null;
  const end = report.indexOf('\n## ', at + 1);
  const line = report.slice(at, end < 0 ? undefined : end).split('\n').find((l) => l.startsWith(`| \`${stringId}\` | `));
  return line ? line.slice(2, -2).split(' | ') : null;
};

test('stages (phase 5 step 2): the Stages rows with canonical names, the music as a stage.music patch row, and the refusals of stage-bad', () => {
  const p = [];
  const { userData, mods } = makeRoot('stages', ['stage-reskin', 'stage-bad'], ['stage-reskin', 'stage-bad']);
  fs.writeFileSync(path.join(mods, 'stage-reskin', 'content', 'stages', 'docks', 'icon.png'), solidPng(8, 8, [255, 0, 255, 255]));
  const res = run(userData);
  common(res, 0, p);
  if (!res.report.includes('\n## Stages\n')) p.push('report has no "## Stages"');
  const docks = stageRow(res.report, 'stage-reskin:docks');
  const id = docks?.[1]?.replaceAll('`', '');
  const code = id ? `x${id.slice(2).toLowerCase()}` : 'x??';
  if (!docks) p.push('no Stages row of stage-reskin:docks');
  else {
    const want = [`\`stage/${code}_0.pac\` from \`vanilla:arb_a\` + \`floor.pack.toml\`, planned`, `\`stage/${code}_9.pac\` from \`vanilla:arb_a\`, planned`,
      `\`buff/stage/${code}.pac\` from \`vanilla:arb_a\`, planned`, '`vanilla:bgm_tours`',
      'name `@lang:stage.docks`, help `@lang:stage.docks_help`, icon `icon.png`', '2'];
    const got = [docks[3], docks[4], docks[5], docks[6], docks[7], docks[8]];
    for (let i = 0; i < want.length; i++) if (got[i] !== want[i]) p.push(`docks cell ${i + 3}: "${got[i]}", expected "${want[i]}"`);
    if (docks[2] !== '`vanilla:arb_a`') p.push(`docks base ${docks[2]}`);
  }
  const line = res.output.split(/\r?\n/).find((l) => l.startsWith(`[mods] stage ${id} stage-reskin:docks: `));
  if (line !== `[mods] stage ${id} stage-reskin:docks: files main stage/${code}_0.pac, sound stage/${code}_9.pac, preview ${code}; music vanilla:bgm_tours; spawn points 2`) p.push(`stderr line: ${line}`);
  // The music is a stage.music row keyed by the stage's string id (the Table patches section).
  if (!res.report.split('\n').some((l) => l.startsWith('| `stage.music` |') && l.includes('stage-reskin:docks') && l.includes('0x80BF'))) p.push('no stage.music table patch row for stage-reskin:docks (0x80BF)');
  const missing = stageRow(res.report, 'stage-bad:missing');
  if (!missing || missing[3] !== "the base's `stage/arb_b_0.pac`" || missing[4] !== "the base's `stage/arb_b_9.pac`" || missing[5] !== "the base's `arb_b`") p.push(`stage-bad:missing row ${missing?.join(' | ')}`);
  const crowd = stageRow(res.report, 'stage-bad:crowd');
  if (!crowd || crowd[8] !== "the base's") p.push(`stage-bad:crowd spawn points ${crowd?.[8]}`);
  for (const [level, part] of [['error', 'stage-bad:nobase refused: no base'], ['error', "stage-bad:db refused: base 'vanilla:db0' has no hook record"],
    ['error', "files.main: 'gone_0.pac' is missing"], ['error', "files.sound.edits: 'broken.pack.toml' has no entry edit"],
    ['error', 'files.preview: vanilla:sp_sou has no preview pack'], ['error', "'vanilla:no_such_track' is not a name of bgm"],
    ['error', '11 spawn points, more than the 10'], ['warning', "'weather' is not a key of [stage]"]]) {
    if (!reportLine(res.report, level, 'stage-bad', part)) p.push(`no ${level} of stage-bad: ${part}`);
  }
  if (/\*\*(error|warning)\*\* `stage-reskin`/.test(res.report)) p.push('stage-reskin has errors or warnings');
  if (fs.existsSync(path.join(userData, 'USA'))) p.push('--mods-check wrote USA/');
  return [p, res];
});

// ---- phase 6 step 9: voice sets (docs/mod-system-phase6.md I7, step 9; mods/chara_voices.h) ----
// The four voice cues of the voice-set fixture: short mono tones at 22,050 Hz, written here (no game bytes).
const VOICE_TONES = { intro: 440, win: 660, attack: 550, hurt: 330 };
function writeVoiceWavs(mods) {
  const dir = path.join(mods, 'voice-set', 'content', 'sounds');
  const tau = 2 * Math.PI;
  for (const [name, hz] of Object.entries(VOICE_TONES)) {
    fs.writeFileSync(path.join(dir, `${name}.wav`), soundWav(22050, 1, 0.6, (t) => 0.45 * Math.exp(-3 * t) * Math.sin(tau * hz * t)));
  }
}
test('voices (phase 6 step 9): the voice plan of voice-set:v (six lines on four cues) and the dropped keys of voice-set:w', () => {
  const p = [];
  const { userData, mods } = makeRoot('voices', ['voice-set'], ['voice-set']);
  writeVoiceWavs(mods);
  const res = run(userData);
  common(res, 0, p);
  expectRow(res.report, 'voice-set', 'on', p);
  const out = res.output.split(/\r?\n/);
  for (const text of ['[mods] voices voice-set:v (0x20): 6 line(s): intro intro, win win, hurt hurt, hurt_0a hurt, attack attack, jump attack',
    '[mods] voices voice-set:w (0x21): 1 line(s): jump 0xC']) {
    if (!out.includes(text)) p.push(`no line "${text}" (${out.filter((l) => l.startsWith('[mods] voices ')).join(' / ') || 'none'})`);
  }
  for (const part of ["[voices] 'taunt' is no event kind", '[voices] continue: no picker of phase 6 plays it',
    '[voices] dash: a cue id', "[voices] intro.usopp: 'usopp' is no fighter"]) {
    if (!reportLine(res.report, 'warning', 'voice-set', part)) p.push(`no warning of voice-set: ${part}`);
  }
  if (/voices' is read by phase 6/.test(res.report)) p.push('the registry still warns that [voices] is read by phase 6');
  if (reportLine(res.report, 'warning', 'voice-set', 'content/characters/v/')) p.push('voice-set:v has a warning');
  const cues = soundRows(res.report).filter((r) => r[0].startsWith('`voice-set:'));
  if (cues.length !== 4 || cues.some((r) => r[1] !== 'voice' || r[3] !== '`eventeng.afs`')) p.push(`Sounds rows of voice-set: ${cues.map((r) => r.join(' | ')).join(' / ')}`);
  return [p, res];
});

// ---- phase 6 step 2: canonical code and file roles (docs/mod-system-phase6.md I1-I3, I13; fixtures chara-files,
// chara-bad) ----
// chara-files:red (0x20, base luf): a derived pack a, a whole pack b (red_b.pac, written here from the disc's
// chara/luf_1p_b.pac), c a plain copy, stats, own supports, default state; chara-files:tmpl (0x21, no base, a / b / c
// from zor, one costume file); chara-files:zbroken (0x22, a pack edit on a missing entry: the DVD layer refuses it, so
// the game case checks it). chara-bad: the refusals and problems.
function writeCharaFiles(mods) {
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const listing = fsm.apfListing(apf);
  fs.writeFileSync(path.join(mods, 'chara-files', 'content', 'characters', 'red', 'red_b.pac'), fsm.readApfFile(apf, 'chara/luf_1p_b.pac', listing));
}
const characterRow = (report, stringId) => {
  const at = report.indexOf('\n## Characters\n');
  if (at < 0) return null;
  const end = report.indexOf('\n## ', at + 1);
  const line = report.slice(at, end < 0 ? undefined : end).split('\n').find((l) => l.startsWith(`| \`${stringId}\` | `));
  return line ? line.slice(2, -2).split(' | ') : null;
};

test('characters (phase 6 step 2): the Characters rows with the canonical code and roles, the stats as table patch rows, and the refusals of chara-bad', () => {
  const p = [];
  const { userData, mods } = makeRoot('characters', ['chara-files', 'chara-bad'], ['chara-files', 'chara-bad']);
  writeCharaFiles(mods);
  const res = run(userData);
  common(res, 0, p);
  const red = characterRow(res.report, 'chara-files:red');
  const tmpl = characterRow(res.report, 'chara-files:tmpl');
  if (!red) p.push('no Characters row of chara-files:red');
  else {
    if (red[1] !== '`0x20`' || red[2] !== 'x20 (written `red`)' || red[3] !== '`vanilla:luf`' || red[4] !== '`@lang:char.red`') p.push(`red cells 1-4: ${red.slice(1, 5).join(' | ')}`);
    for (const part of ['a `chara/x20_1p_a.pac` from `vanilla:luf` + `red.pack.toml`, planned', 'b `chara/x20_1p_b.pac` from `red_b.pac`, planned',
      'c `chara/x20_1p_c.pac` from `vanilla:luf`, planned', "d `chara/x20_1p_d.pac` the base's"]) if (!red[5].includes(part)) p.push(`red files: no "${part}" in ${red[5]}`);
    for (const part of ["command_chart `battle/pause/cmd_x20.pac_eng` the base's", "select_portrait `buff/char/char_sel_x20.pac` the base's",
      "menu_portrait `buff/char/x20/sp_x20.pac` the base's", "vs `battle/vs/eng_x20_1p.pac` the base's", 'new_skill (read in phase 7)']) if (!red[6].includes(part)) p.push(`red menu: no "${part}" in ${red[6]}`);
    if (red[7] !== 'atk 4, exp 1234, hp 3, level 7' || red[8] !== 'vanilla:kjg, vanilla:jon' || red[9] !== '`locked`') p.push(`red stats / supports / unlock: ${red.slice(7, 10).join(' | ')}`);
  }
  if (!tmpl || tmpl[1] !== '`0x21`' || !tmpl[3].startsWith('template `vanilla:luf`') || !tmpl[5].includes('a `chara/x21_1p_a.pac` from `vanilla:zor`, planned') ||
    !tmpl[5].includes("d `chara/x21_1p_d.pac` the template's") || tmpl[8] !== 'none') p.push(`tmpl row: ${tmpl?.join(' | ')}`);
  const line = res.output.split(/\r?\n/).find((l) => l.startsWith('[mods] character 0x20 chara-files:red: '));
  if (line !== '[mods] character 0x20 chara-files:red: code x20; base vanilla:luf; files a chara/x20_1p_a.pac, b chara/x20_1p_b.pac, c chara/x20_1p_c.pac') p.push(`stderr line: ${line}`);
  for (const [column, value] of [['level', '7'], ['hp', '3'], ['atk', '4']]) {
    if (!res.report.split('\n').some((l) => l.startsWith('| `character.start_stats` |') && l.includes('chara-files:red') && l.includes(`| \`${column}\` | ${value} |`))) p.push(`no character.start_stats ${column} = ${value} row`);
  }
  if (!res.report.split('\n').some((l) => l.startsWith('| `character.start_exp` |') && l.includes('chara-files:red') && l.includes('| 1234 |'))) p.push('no character.start_exp row 1234');
  for (const [level, part] of [['error', 'chara-bad:nofiles refused: no base and no files.a'], ['error', 'chara-bad:nocostume refused: no base and no costume'],
    ['error', "files.a: '../../../../outside.pac' leaves the mod's folder"], ['error', "'vanilla:no_such_support' is no entry of the support registry"],
    ['warning', 'files.e is not a file role'], ['error', "files.menu.vs: 'vanilla:nobody' is no vanilla fighter"], ['warning', 'stats.speed is not a stat'],
    ['error', 'unlock.default must be']]) {
    if (!reportLine(res.report, level, 'chara-bad', part)) p.push(`no ${level} of chara-bad: ${part}`);
  }
  if (characterRow(res.report, 'chara-bad:nofiles') || characterRow(res.report, 'chara-bad:nocostume')) p.push('a refused fighter has a Characters row');
  if (/\*\*(error|warning)\*\* `chara-files`/.test(res.report)) p.push('chara-files has errors or warnings');
  if (fs.existsSync(path.join(userData, 'USA'))) p.push('--mods-check wrote USA/');
  return [p, res];
});

// ---- phase 6 step 3: the costume registry (docs/mod-system-phase6.md I5, step 3) ----

// A row of the report's Costumes section by costume string id, as its cells.
const costumeRow = (report, stringId) => {
  const at = report.indexOf('\n## Costumes\n');
  if (at < 0) return null;
  const end = report.indexOf('\n## ', at + 1);
  const line = report.slice(at, end < 0 ? undefined : end).split('\n').find((l) => l.startsWith('| ') && l.split(' | ')[1] === `\`${stringId}\``);
  return line ? line.slice(2, -2).split(' | ') : null;
};

test('costumes (phase 6 step 3): indexes, model numbers and anchors of costume-add / costume-more, an extended fighter\'s slots, the label provider, and the refusals and conflict of costume-bad', () => {
  const p = [];
  const { userData, mods } = makeRoot('costumes', ['costume-add'], ['costume-add', 'costume-more']);
  const res = run(userData);
  common(res, 0, p);
  if (!res.report.includes('\n## Costumes\n')) p.push('report has no "## Costumes"');
  // [fighter, costume, index, model, base, fallback, files, label, unlock, providers, mod, note]
  const want = {
    'costume-add:straw-coat': ['`vanilla:luf`', null, '5', '6', '`vanilla:luf/1`', '`vanilla:luf/1`', '-', 'the default', 'owned', '-', '`costume-add`', 'extended index, order first'],
    'costume-add:sun-vest': ['`vanilla:luf`', null, '6', '7', '`vanilla:luf/0`', '`vanilla:luf/0`', 'pack_a `vanilla:luf/0 + sunvest.pack.toml`; model: default_hide 0x18, head_offset_y 0.5', '`Sun Vest`', 'owned', 'costume.label (costume-add)', '`costume-add`', 'extended index'],
    'costume-more:beach': ['`vanilla:luf`', null, '7', '8', '`vanilla:luf/0`', '`vanilla:luf/0`', '-', 'the default', 'owned', '-', '`costume-more`', 'extended index, order after:costume-add:sun-vest'],
    'costume-add:robe': ['`vanilla:zor`', null, '5', '6', '`vanilla:zor/0`', '`vanilla:zor/4`', '-', 'the default', 'locked', '-', '`costume-add`', 'extended index'],
    'costume-add:red-zero': ['`costume-add:red`', null, '0', '1', '`vanilla:uso/0`', '`vanilla:uso/0`', '-', 'the default', 'owned', '-', '`costume-add`', 'slot 0, order before:costume-add:red-one'],
    'costume-add:red-one': ['`costume-add:red`', null, '1', '2', '`vanilla:uso/0`', '`vanilla:uso/0`', '-', 'the default', 'owned', '-', '`costume-add`', 'slot 1'],
    'costume-add:red-two': ['`costume-add:red`', null, '2', '3', '`vanilla:uso/0`', '`vanilla:uso/0`', '-', 'the default', 'locked', '-', '`costume-add`', 'slot 2'],
    'vanilla:luf/1': ['`vanilla:luf`', null, '1', '2', '-', '-', 'model: default_hide 0x10', '`Coat`', 'the record', '-', '`costume-more`', 'vanilla costume, edited by costume-more'],
  };
  for (const [id, cells] of Object.entries(want)) {
    const row = costumeRow(res.report, id);
    if (!row) { p.push(`no Costumes row of ${id}`); continue; }
    cells.forEach((cell, i) => { if (cell !== null && row[i] !== cell) p.push(`${id} cell ${i}: "${row[i]}", expected "${cell}"`); });
  }
  for (const line of ['[mods] costume costume-add:straw-coat: vanilla:luf (0x00) index 5, model 6, extended index',
    '[mods] costume costume-add:red-two: costume-add:red (0x20) index 2, model 3',
    '[mods] costumes: 69 vanilla, 7 added, 1 edited vanilla costume(s), 0 conflict(s)',
    '[mod:costume-add] costume points: list true, owned true, label true, api true']) {
    if (!res.output.split(/\r?\n/).some((l) => l.includes(line))) p.push(`no stderr line "${line}"`);
  }
  if (/\*\*(error|warning)\*\* `costume-(add|more)`/.test(res.report)) p.push('costume-add / costume-more have errors or warnings');

  // costume-bad: the refusals, the warnings, the conflict, and the 250 extended indexes of one fighter.
  const bad = makeRoot('costumes-bad', ['costume-add', 'costume-bad'], ['costume-add', 'costume-more', 'costume-bad']);
  for (let i = 0; i < 249; i++) {
    fs.writeFileSync(path.join(bad.mods, 'costume-bad', 'content', 'costumes', `many-${String(i).padStart(3, '0')}.toml`),
      '[costume]\ncharacter = "vanilla:nam"\n');
  }
  const two = run(bad.userData);
  common(two, 0, p);
  for (const [level, part] of [['error', 'costume costume-bad:dup refused: the id is already a costume'],
    ['error', "costume costume-bad:nobody refused: character 'vanilla:xyz' is no fighter"],
    ['error', "edit 'vanilla:luf/7' refused: it is no vanilla costume"],
    ['error', "costume costume-bad:bad-base refused: base 'vanilla:smk/3' is no vanilla costume"],
    ['error', "costume costume-bad:bad-fallback refused: save_fallback 'vanilla:zor/0' is no vanilla costume of vanilla:luf"],
    ['error', "files.pack_a: 'gone_a.pac' is missing"],
    ['error', 'costume costume-bad:missing refused: vanilla:nam has no index left'],
    ['warning', "'colour' is not a key of [costume]"], ['warning', "'hat' is not a file role of a costume"],
    ['warning', "unlock.condition 'adventure.level:10' is read in phase 7"]]) {
    if (!reportLine(two.report, level, 'costume-bad', part)) p.push(`no ${level} of costume-bad: ${part}`);
  }
  if (!/conflict: vanilla:luf\/1 model: (costume-more, then costume-bad \(costume-bad wins\)|costume-bad, then costume-more \(costume-more wins\))/.test(two.report)) p.push('no model conflict on vanilla:luf/1');
  const last = costumeRow(two.report, 'costume-bad:many-248');
  if (!last || last[2] !== '254' || last[3] !== '255') p.push(`costume-bad:many-248 is ${last?.slice(2, 4).join(' / ')}, expected index 254 / model 255`);
  if (fs.existsSync(path.join(userData, 'USA')) || fs.existsSync(path.join(bad.userData, 'USA'))) p.push('--mods-check wrote USA/');
  return [p, two];
});

// ---- phase 5 step 9: the stage select's runtime pages (docs/mod-system-phase5.md H11, step 9) ----
const STAGE_PAGES_ICONS = { dock: [255, 0, 255, 255], loft: [0, 255, 0, 255] };
function writeStagePagesPictures(mods) {
  const stages = path.join(mods, 'stage-pages', 'content', 'stages');
  fs.writeFileSync(path.join(stages, 'dock', 'icon.png'), solidPng(24, 28, STAGE_PAGES_ICONS.dock));
  fs.writeFileSync(path.join(stages, 'dock', 'name.png'), solidPng(96, 24, [0, 255, 255, 255]));
  fs.writeFileSync(path.join(stages, 'loft', 'icon.png'), solidPng(24, 28, STAGE_PAGES_ICONS.loft));
}
test('stage-pages (phase 5 step 9): visible = true gives the fixture\'s two stages a runtime page (the report note), the Stages rows name the icon and name picture; opga_stage_pages_tests (page layouts for 0, 1, 20, 21, 41 stages) passes', () => {
  const p = [];
  const { userData, mods } = makeRoot('stage-pages', ['stage-pages'], ['stage-pages']);
  writeStagePagesPictures(mods);
  const res = run(userData);
  common(res, 0, p);
  const note = res.report.split('\n').find((l) => l.includes('stage pages: 2 visible extended stage(s) on 1 runtime page(s) of the stage select (L / R): '));
  if (!note) p.push('no "stage pages: 2 visible extended stage(s) on 1 runtime page(s)" note');
  else if (!/stage-pages:dock 0x40, stage-pages:loft 0x41/.test(note)) p.push(`the note lists ${note}`);
  const dock = stageRow(res.report, 'stage-pages:dock');
  if (!dock || dock[7] !== 'name `@lang:stage.dock`, help `@lang:stage.dock_help`, icon `icon.png`, name picture `name.png`') p.push(`dock names: ${dock?.[7]}`);
  if (/stays hidden \(visible = false\)/.test(res.report)) p.push('a stage is still noted as hidden');
  if (/\*\*(error|warning)\*\* `stage-pages`/.test(res.report)) p.push('stage-pages has errors or warnings');
  // The layouts (unit test, built with the runtime).
  const unit = path.join(path.dirname(EXE), 'opga_stage_pages_tests.exe');
  if (!fs.existsSync(unit)) p.push(`${unit} is missing (build the tests)`);
  else {
    const u = spawnSync(unit, [], { encoding: 'utf8', timeout: 30000 });
    if (u.status !== 0 || !/opga_stage_pages_tests: pass/.test(u.stdout)) p.push(`opga_stage_pages_tests: ${(u.stdout + u.stderr).trim().split('\n').slice(-3).join(' / ')}`);
  }
  return [p, res];
});

// P219 (game case chara-pages-costumes, windowed, three runs): chara-costumes gives chara-pages:one seven costumes, so the
// costume picker takes its list; DOWN x6 and UP: the "chara pages: P1 portrait of" lines c0-c4 pictures 0-4, c5 0x10,
// c6 0x11, c5 0x10, and the captures' portrait box (clear of labels and cursor) yellow / blue for c5 / c6 only, changing at
// every step and alike on the three runs.
// Phase 6 step 7 (docs/mod-system-phase6.md I10): the character select's runtime pages (fixture chara-pages; its PNGs
// are written by the case: solid faces 40 x 47, a solid name picture).
const CHARA_PAGES_FACES = { one: [255, 0, 255, 255], two: [0, 255, 0, 255] };
function writeCharaPagesPictures(mods) {
  const fighters = path.join(mods, 'chara-pages', 'content', 'characters');
  for (const [name, colour] of Object.entries(CHARA_PAGES_FACES)) {
    fs.mkdirSync(path.join(fighters, name, 'menu'), { recursive: true });
    fs.writeFileSync(path.join(fighters, name, 'menu', 'face.png'), solidPng(40, 47, colour));
  }
  fs.writeFileSync(path.join(fighters, 'one', 'menu', 'name.png'), solidPng(160, 24, [0, 255, 255, 255]));
}
test('chara-pages (phase 6 step 7): visible = true gives the fixture\'s two fighters a runtime page of the character select (the report note), no error or warning; opga_chara_pages_tests (page layouts for 0, 1, 24, 25, 64 fighters, the grids, the groups) passes', () => {
  const p = [];
  const { userData, mods } = makeRoot('chara-pages', ['chara-pages'], ['chara-pages']);
  writeCharaPagesPictures(mods);
  const res = run(userData);
  common(res, 0, p);
  const note = res.report.split('\n').find((l) => l.includes('chara pages: 2 visible extended fighter(s) on 1 runtime page(s) of the character select (Z): '));
  if (!note) p.push('no "chara pages: 2 visible extended fighter(s) on 1 runtime page(s)" note');
  else if (!/chara-pages:one 0x20, chara-pages:two 0x21/.test(note)) p.push(`the note lists ${note}`);
  if (/stays hidden \(visible = false\)/.test(res.report)) p.push('a character is still noted as hidden');
  if (/\*\*(error|warning)\*\* `chara-pages`/.test(res.report)) p.push('chara-pages has errors or warnings');
  const unit = path.join(path.dirname(EXE), 'opga_chara_pages_tests.exe');
  if (!fs.existsSync(unit)) p.push(`${unit} is missing (build the tests)`);
  else {
    const u = spawnSync(unit, [], { encoding: 'utf8', timeout: 30000 });
    if (u.status !== 0 || !/opga_chara_pages_tests: pass/.test(u.stdout)) p.push(`opga_chara_pages_tests: ${(u.stdout + u.stderr).trim().split('\n').slice(-3).join(' / ')}`);
  }
  return [p, res];
});

test('support-pages (phase 9 step 16): visible = true, icon and [unlock] of support-add and support-names are read without an error or warning (the report note lists the two visible supports, support-names:far with its given id 0x50); opga_support_pages_tests (the runtime lists) passes', () => {
  const p = [];
  const { userData, mods } = makeRoot('support-pages', ['support-add', 'support-names'], ['support-add', 'support-names']);
  writeSupportAdd(mods);
  writeSupportIcons(mods);
  fs.mkdirSync(path.join(userData, 'USA', 'ModSaves'), { recursive: true });
  fs.writeFileSync(path.join(userData, ID_MAP), '[format]\nversion = 1\n\n[support]\n"support-names:far" = 0x50\n');
  const res = run(userData);
  common(res, 0, p);
  const note = res.report.split('\n').find((l) => l.includes("support pages: 2 visible extended support(s) on the All Support list's runtime lists (Z): "));
  if (!note) p.push('no "support pages: 2 visible extended support(s)" note');
  else if (!/support-add:hotpearl 0x40 \(icon icon\.png\), support-names:far 0x50 \(icon icon\.png\)/.test(note)) p.push(`the note lists ${note}`);
  if (/stays hidden \(visible = false\)/.test(res.report)) p.push('a support is still noted as hidden');
  if (/\*\*(error|warning)\*\* `support-(add|names)`/.test(res.report)) p.push('support-add or support-names has errors or warnings');
  const unit = path.join(path.dirname(EXE), 'opga_support_pages_tests.exe');
  if (!fs.existsSync(unit)) p.push(`${unit} is missing (build the tests)`);
  else {
    const u = spawnSync(unit, [], { encoding: 'utf8', timeout: 30000 });
    if (u.status !== 0 || !/opga_support_pages_tests: pass/.test(u.stdout)) p.push(`opga_support_pages_tests: ${(u.stdout + u.stderr).trim().split('\n').slice(-3).join(' / ')}`);
  }
  return [p, res];
});

// ---- phase 5 step 6: tools/objreg.mjs on the disc's setup files (docs/mod-system-phase5.md step 6) ----
test('objreg (phase 5 step 6): --check rebuilds the 128 .obj_reg / .obj_typ of the 64 stage packs byte for byte, also through the TOML form, and no pack type is in 0xF80-0xFFF; --selftest: an added type and object record round trip', () => {
  const p = [];
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const started = Date.now();
  if (!fs.existsSync(apf)) return [p, { r: { status: 0 }, seconds: 0, output: `no ${apf}: skipped` }];
  const lines = [];
  const r = objreg.check(apf, (l) => lines.push(l));
  if (r.packs !== 64 || r.ok !== 128 || r.bad !== 0 || r.tomlOk !== 128 || r.tomlBad !== 0) p.push(`--check: ${r.packs} packs, identical ${r.ok}, different ${r.bad}, TOML ${r.tomlOk} / ${r.tomlBad} (64, 128 / 0, 128 / 0 expected)`);
  if (r.inNewRange !== 0) p.push(`${r.inNewRange} pack type(s) in the new-type block 0xF80-0xFFF`);
  for (const l of lines.filter((x) => /^(TOML )?(DIFF|FAIL)/.test(x))) p.push(l);
  p.push(...objreg.selftest(apf, (l) => lines.push(l)));
  console.log(`      ${lines.filter((l) => l.startsWith('objreg')).join('; ')}`);
  return [p, { r: { status: 0 }, seconds: (Date.now() - started) / 1000, output: lines.join('\n') }];
});

// ---- phase 6 step 12: tools/chara-status.mjs on the disc's status files (docs/mod-system-phase6.md step 12) ----
test('chara-status-tool (phase 6 step 12): --check rebuilds the 79 _status.bin of the chara packs byte for byte, also through the TOML form, with r2st.py\'s census; --selftest: every field edit changes exactly its bytes, unused and reserved bytes are copied', () => {
  const p = [];
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const started = Date.now();
  if (!fs.existsSync(apf)) return [p, { r: { status: 0 }, seconds: 0, output: `no ${apf}: skipped` }];
  const lines = [];
  const r = charaStatus.check(apf, (l) => lines.push(l));
  if (r.files !== 79 || r.ok !== 79 || r.bad !== 0 || r.tomlOk !== 79 || r.tomlBad !== 0) p.push(`--check: ${r.files} files, identical ${r.ok}, different ${r.bad}, TOML ${r.tomlOk} / ${r.tomlBad} (79, 79 / 0, 79 / 0 expected)`);
  // r2st.py's census of the same 79 files (py -3 -I programs/ModResearch/r2/r2st.py <folder>, 2027-01-01).
  const r2st = { b09: 79, b0A: 79, b0B: 79, b0C: 66, branch_0E: 34, b11: 62, unread_B4: 79, unread_F6: 79, b0F: 16, b10: 65, unread_2C: 2 };
  const text = (c) => Object.entries(c).sort().map(([k, v]) => `${k}:${v}`).join(' ');
  if (text(r.census) !== text(r2st)) p.push(`census ${text(r.census)}, r2st.py ${text(r2st)}`);
  for (const l of lines.filter((x) => /^(TOML )?(DIFF|FAIL)/.test(x))) p.push(l);
  p.push(...charaStatus.selftest(apf, (l) => lines.push(l)));
  console.log(`      ${lines.filter((l) => l.startsWith('chara-status')).join('; ')}`);
  return [p, { r: { status: 0 }, seconds: (Date.now() - started) / 1000, output: lines.join('\n') }];
});

// ---- phase 9 step 3: tools/spd.mjs on the disc's support files (docs/mod-system-phase9.md step 3) ----
// spd.py's parse of each entry and file as JSON, and whether it writes each file back (one py run).
const SPD_PY = `import sys, os, json
sys.path.insert(0, sys.argv[1])
import spd
out = {'entries': {}, 'files': {}, 'same': {}}
for n, d in spd.apf_items(sys.argv[2]): out['entries'][n.lower()] = spd.parse(d)
for f in sys.argv[3:]:
    d = open(f, 'rb').read(); s = spd.parse(d); k = os.path.basename(f)
    out['files'][k] = s; out['same'][k] = spd.write(s) == d and spd.write(json.loads(json.dumps(s))) == d
print(json.dumps(out))
`;
// ---- ledger P243: tools/gmf.mjs and tools/gmf-compose.mjs on the disc's fighter models ----
test('gmf-tool (P243): gmf.mjs --check rebuilds the 1,307 .gmf of the chara packs in the canonical layout (same content, fixed point, display lists and skin groups valid); gmf-compose.mjs --check composes the 24 vanilla fighter bodies again to the same nodes and triangles; both --selftest pass', () => {
  const p = [];
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const started = Date.now();
  if (!fs.existsSync(apf)) return [p, { r: { status: 0 }, seconds: 0, output: `no ${apf}: skipped` }];
  const lines = [], log = (l) => lines.push(l);
  const r = gmfTool.check(apf, false, log);
  if (r.files !== 1307 || r.failed !== 0) p.push(`gmf --check: ${r.files} files, ${r.failed} failed (1307, 0 expected)`);
  if (r.stats.gpl2_canonical_identical !== 1727 || r.stats.tpl2_canonical_differs !== 1) p.push(`gmf --check census: .gpl2 identical ${r.stats.gpl2_canonical_identical}, .tpl2 differing ${r.stats.tpl2_canonical_differs} (1727, 1 expected)`);
  p.push(...gmfTool.selftest(apf, log).map((x) => `gmf --selftest: ${x}`));
  const c = gmfCompose.check(apf, log);
  if (c.files !== 24 || c.failed !== 0) p.push(`gmf-compose --check: ${c.files} bodies, ${c.failed} failed (24, 0 expected)`);
  p.push(...gmfCompose.selftest({ apf, log }).map((x) => `gmf-compose --selftest: ${x}`));
  for (const l of lines.filter((x) => /^FAIL/.test(x))) p.push(l);
  console.log(`      ${lines.filter((l) => /^gmf/.test(l)).join('; ')}`);
  return [p, { r: { status: 0 }, seconds: (Date.now() - started) / 1000, output: lines.join('\n') }];
});

test('spd-tool (phase 9 step 3): --check rebuilds the 56 .spd of the support packs byte for byte, also through the TOML form, with spd.py\'s line and the vault census; --selftest: every field edit changes exactly its bytes, added records and the layout limits; spd.py parses the same model', () => {
  const p = [];
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const started = Date.now();
  if (!fs.existsSync(apf)) return [p, { r: { status: 0 }, seconds: 0, output: `no ${apf}: skipped` }];
  const lines = [];
  const r = spdTool.check(apf, (l) => lines.push(l));
  if (r.files !== 56 || r.ok !== 56 || r.bad !== 0 || r.tomlOk !== 56 || r.tomlBad !== 0) p.push(`--check: ${r.files} files, identical ${r.ok}, different ${r.bad}, TOML ${r.tomlOk} / ${r.tomlBad} (56, 56 / 0, 56 / 0 expected)`);
  // The census of the vault page entities/support-data (spd.py, 2026-12-30): 54 distinct files; with kjg0.spd twice, 56.
  const want = { entries: { files: 56, states: 184, effects: 71, cues: 242, attacks: 100 }, distinct: { files: 54, states: 176, effects: 69, cues: 230, attacks: 96 } };
  if (JSON.stringify(r.census) !== JSON.stringify(want)) p.push(`census ${JSON.stringify(r.census)}, expected ${JSON.stringify(want)}`);
  for (const l of lines.filter((x) => /^(TOML )?(DIFF|FAIL|REJECT)/.test(x))) p.push(l);
  const kept = [];
  p.push(...spdTool.selftest(apf, (l) => lines.push(l), kept));
  // spd.py itself, when the research tree and Python are there.
  const spdPy = path.join(ROOT, '..', 'ModResearch', 'r10d', 'spd.py');
  let pyNote = 'spd.py comparison skipped (no programs/ModResearch/r10d/spd.py)';
  if (fs.existsSync(spdPy)) {
    const dir = path.join(BASE, 'spd-tool');
    fs.mkdirSync(dir, { recursive: true });
    const names = kept.map(([n, d]) => { fs.writeFileSync(path.join(dir, n), d); return path.join(dir, n); });
    const py = spawnSync('py', ['-3', '-I', '-B', '-c', SPD_PY, path.dirname(spdPy), apf, ...names], { encoding: 'utf8', maxBuffer: 256 * 1024 * 1024 });
    if (py.error || py.status !== 0) pyNote = `spd.py comparison skipped (py: ${py.error?.code ?? py.stderr.trim().split('\n').pop()})`;
    else {
      const got = JSON.parse(py.stdout);
      const same = (a, b) => JSON.stringify(a) === JSON.stringify(b);
      let entries = 0, files = 0;
      for (const f of spdTool.vanillaSpdFiles(apf)) {
        const k = `${f.pack}:${f.name}`.toLowerCase();
        if (!got.entries[k]) p.push(`spd.py has no entry ${k}`);
        else if (!same(got.entries[k], spdTool.parse(f.data))) p.push(`spd.py's parse of ${k} differs from the port's`);
        else entries++;
      }
      if (Object.keys(got.entries).length !== 56) p.push(`spd.py read ${Object.keys(got.entries).length} entries, not 56`);
      for (const [n, d] of kept) {
        if (!same(got.files[n], spdTool.parse(d))) p.push(`spd.py's parse of the written ${n} differs from the port's`);
        else if (!got.same[n]) p.push(`spd.py does not write ${n} back byte for byte`);
        else files++;
      }
      pyNote = `spd.py: ${entries} / 56 entries and ${files} / ${kept.length} written files parsed as the port does, written back identical`;
    }
  }
  lines.push(pyNote);
  console.log(`      ${lines.filter((l) => /^spd/.test(l)).join('; ')}`);
  return [p, { r: { status: 0 }, seconds: (Date.now() - started) / 1000, output: lines.join('\n') }];
});

// ---- P244: tools/tpl.mjs (GX TPL pictures; docs/mod-system-phase6.md "P244: pictures in packs") ----
test('tpl-tool (P244): tools/tpl.mjs selftest: every format\'s colours, palettes from few and many colours, CMPR, the TPL layout, PNG; on the disc the TPLs of eleven packs written again byte-identical and each image decoded, encoded and decoded again (C4, C8, IA4, RGB5A3 exact, CMPR within mean 1.0); opga_gx_texture_tests passes', () => {
  const started = Date.now();
  const lines = [];
  const p = tplTool.selftest(path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf'), (l) => lines.push(l));
  const unit = path.join(path.dirname(EXE), 'opga_gx_texture_tests.exe');
  if (!fs.existsSync(unit)) p.push(`${unit} is missing (build the tests)`);
  else {
    const u = spawnSync(unit, [], { encoding: 'utf8', timeout: 60000 });
    if (u.status !== 0 || !/gx texture: all checks passed/.test(u.stdout)) p.push(`opga_gx_texture_tests: ${(u.stdout + u.stderr).trim().split('\n').slice(-3).join(' / ')}`);
  }
  console.log(`      ${lines.filter((l) => /disc: \d+ TPL|CMPR:/.test(l)).join('; ')}`);
  return [p, { r: { status: 0 }, seconds: (Date.now() - started) / 1000, output: lines.join('\n') }];
});

const GAME_CASES = [];
const gameTest = (name, fn, page = false) => GAME_CASES.push({ name, fn, page });

// A game root: <root>/UserData/Config.toml, <root>/mods with the fixture case copied, the shader caches.
function makeGameRoot(name, fixture, enabled, quickStart) {
  const root = path.join(GAME_BASE, name);
  fs.rmSync(root, RM_TREE);
  const userData = path.join(root, 'UserData');
  const mods = path.join(root, 'mods');
  fs.mkdirSync(path.join(userData, 'Cache'), { recursive: true });
  fs.mkdirSync(mods, { recursive: true });
  if (fixture) fs.cpSync(path.join(FIXTURES, fixture), mods, { recursive: true });
  const devCache = path.join(DEV_USER_DATA, 'Cache');
  if (fs.existsSync(devCache)) {
    for (const f of fs.readdirSync(devCache)) if (/\.db/.test(f)) fs.copyFileSync(path.join(devCache, f), path.join(userData, 'Cache', f));
  }
  writeGameConfig(userData, enabled, quickStart);
  return { root, userData, mods };
}

function writeGameConfig(userData, enabled, quickStart) {
  fs.writeFileSync(path.join(userData, 'Config.toml'),
    `# Written by tools/mods-check.mjs\n[paths]\ndvd_root = "${DISC.replaceAll('\\', '/')}"\nmods_root = "../mods"\n\n` +
    `[mods]\ndisabled = []\nenabled = [${enabled.map((id) => JSON.stringify(id)).join(', ')}]\n\n` +
    `[mods.quick-start]\nauto_load_save = false\nskip_logos = ${quickStart.skipLogos}\nskip_opening_movie = ${quickStart.skipMovie}\n\n` +
    '[video]\nwindow_width = 1280\nwindow_height = 960\n');
}

// Every file under `dir` with its size and time (the dev UserData must not change).
function snapshot(dir) {
  const files = {};
  const walk = (d) => {
    for (const e of fs.readdirSync(d, { withFileTypes: true })) {
      const p = path.join(d, e.name);
      if (e.isDirectory()) walk(p);
      else { const s = fs.statSync(p); files[path.relative(dir, p)] = `${s.size}:${s.mtimeMs}`; }
    }
  };
  if (fs.existsSync(dir)) walk(dir);
  return files;
}

let liveGame = null;
process.on('exit', () => { if (liveGame && liveGame.exitCode === null) liveGame.kill(); });

// Captures the window of process `pid` at `times` (seconds after the capture script starts) as <prefix><t>.png. With
// `stop` (P253: a burst that ends at the picture it waits for) each capture is handed to stop(file) in time order once
// it is written (a later capture exists or the script ended); true ends the burst there, the later captures are not
// taken. done(files): the captures taken, in time order, up to the one stop accepted.
function captureBurst(pid, prefix, times, stop, done) {
  fs.mkdirSync(SHOTS, { recursive: true });
  const sorted = [...times].sort((a, b) => a - b);
  const files = sorted.map((t) => path.join(SHOTS, `${prefix}${t}.png`));
  for (const f of files) fs.rmSync(f, { force: true });
  const cap = spawn('powershell', ['-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', path.join(ROOT, 'tools', 'capture-window.ps1'),
    '-Id', String(pid), '-Times', sorted.join(','), '-Prefix', path.join(SHOTS, prefix)], { stdio: 'ignore', windowsHide: true });
  const taken = [];
  let next = 0, ended = false, exited = false;
  const judge = () => {
    let last = -1;
    for (let k = files.length - 1; k >= next && !exited; k--) if (fs.existsSync(files[k])) { last = k; break; }
    const upto = exited ? files.length : last;
    while (!ended && next < upto) {
      const f = files[next++];
      if (!fs.existsSync(f)) continue;
      taken.push(f);
      let accept = false;
      try { accept = stop ? stop(f) : false; } catch (error) { console.log(`      ${path.basename(f)}: ${error.message ?? error}`); }
      if (accept) { ended = true; cap.kill(); }
    }
  };
  const poll = stop ? setInterval(judge, 100) : null;
  cap.on('exit', () => { if (poll) clearInterval(poll); exited = true; judge(); done(taken); });
}

// One game run: ends `afterMs` after `until` (a RegExp, or a function of the output so far) shows in the output (and
// after the captures, if any), or at `killMs` (GAME_KILL_MS). `pad` is the OPGA_PAD_SCRIPT (default CARD_ROUTE);
// `extraEnv` adds environment variables (the table case's OPGA_TEST_TABLE_PROBE). `shots` { prefix, times, stop }:
// captures from `until` on (captureBurst; with `stop` the burst ends at the capture it accepts).
// `cues` (P191): captures started by the log instead of a fixed time after `until`: each { name, when (a function of the
// output so far), delay (s), prefix } captures <prefix><delay>.png `delay` seconds after `when` first holds; P253: with
// `times` (and `stop`) instead of `delay` a cue takes a burst (captureBurst). With cues
// the run ends once `until` was seen and every cue's capture is done (or `cueMs` after `until`). The result's `cues` has
// per cue its file (the last capture taken: for a burst with `stop` the accepted one; with `delays` the first; null if it
// did not fire or capture), `files` (every capture taken) and `doneAt`, the output length when its capture ended (a
// line at a lower index was logged before the capture). `stop` functions get (file, output so far). A cue with `delays`
// (a list of seconds, P231) captures at each of them in one capture process (a burst without `stop`).
function runGame(userData, { headless, until, afterMs = 1500, shots = null, input = null, killMs = GAME_KILL_MS, pad = CARD_ROUTE, extraEnv = {}, cues = null, cueMs = 30000 }) {
  return new Promise((resolve) => {
    const started = Date.now();
    const args = headless ? ['--headless'] : [];
    const env = { ...process.env, OPGA_TEST_USER_DATA_DIR: userData, OPGA_PAD_SCRIPT: pad, OPGA_PAD_ISOLATE: '1', ...extraEnv };
    delete env.OPGA_INPUT_SCRIPT;
    if (input) env.OPGA_INPUT_SCRIPT = input;
    const child = spawn(EXE, args, { cwd: path.dirname(EXE), env, windowsHide: headless });
    liveGame = child;
    // `out` is stdout and stderr in the order their chunks came; `err` is stderr by itself (P257: see gameCommon).
    let out = '', err = '', seen = false, done = false;
    const captured = [];
    const stop = () => { if (!done) { done = true; child.kill(); } };
    const timer = setTimeout(stop, killMs);
    const cueState = (cues ?? []).map((c) => ({ name: c.name, fired: false, finished: false, file: null, files: [], doneAt: null }));
    const cuesDone = () => cueState.every((c) => c.finished);
    const fireCues = () => {
      for (const [i, c] of (cues ?? []).entries()) {
        const st = cueState[i];
        if (st.fired || !c.when(out)) continue;
        st.fired = true;
        captureBurst(child.pid, c.prefix, c.times ?? c.delays ?? [c.delay], c.stop ? (f) => c.stop(f, out) : null, (taken) => {
          st.finished = true;
          st.doneAt = out.length;
          st.files = taken;
          st.file = (c.delays ? taken[0] : taken.at(-1)) ?? null;
          captured.push(...taken);
          if (seen && cuesDone()) stop();
        });
      }
    };
    const read = (b) => {
      out += b;
      if (cues && !done) fireCues();
      if (seen || !(typeof until === 'function' ? until(out) : until.test(out))) return;
      seen = true;
      if (cues) { if (cuesDone()) stop(); else setTimeout(stop, cueMs); return; }
      if (!shots) { setTimeout(stop, afterMs); return; }
      captureBurst(child.pid, shots.prefix, shots.times, shots.stop ? (f) => shots.stop(f, out) : null, (taken) => {
        captured.push(...taken);
        stop();
      });
    };
    // Decoded by a string decoder per stream, so a UTF-8 character cut by a chunk edge stays whole.
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    child.stdout.on('data', read);
    child.stderr.on('data', (b) => { err += b; read(b); });
    // The result waits for the exit and for both pipes to close (their last chunks can come after 'exit'), at most 5 s
    // after the exit.
    let status = null, exited = false, closed = 0, late = false, resolved = false, lateTimer = null;
    const finish = () => {
      if (resolved || !exited || (closed < 2 && !late)) return;
      resolved = true;
      clearTimeout(lateTimer);
      resolve({ r: { status }, output: out, stderr: err, seen, captured, cues: cueState, seconds: (Date.now() - started) / 1000,
        report: fs.existsSync(path.join(userData, 'Logs', 'mods-report.md')) ? fs.readFileSync(path.join(userData, 'Logs', 'mods-report.md'), 'utf8') : '' });
    };
    child.stdout.on('close', () => { closed++; finish(); });
    child.stderr.on('close', () => { closed++; finish(); });
    child.on('exit', (code, signal) => {
      clearTimeout(timer);
      liveGame = null;
      status = code ?? signal;
      exited = true;
      finish();
      if (!resolved) lateTimer = setTimeout(() => { late = true; finish(); }, 5000);
    });
  });
}

// A run that did not reach its point (a slow start; the scripted card answers missed) is tried once more.
async function runGameTwice(userData, options) {
  const first = await runGame(userData, options);
  if (first.seen) return first;
  const point = typeof options.until === 'function' ? options.until.description ?? 'its point' : options.until;
  console.log(`      did not reach ${point} in ${first.seconds.toFixed(1)} s; once more`);
  return runGame(userData, options);
}

// The summary is looked for in stderr by itself (runGame's `stderr`; `output` for a result made without it). P257: the
// runtime writes a line to its unbuffered stderr a few characters at a time (the CRT's printf on a pipe) and its two tee
// threads (main.cpp PumpTranscriptPipe) forward stdout and stderr independently, so in `output`, the two pipes merged in
// the order their chunks came, a stdout chunk can land inside the summary (as console.log showed for other lines).
function gameCommon(res, problems) {
  for (const f of GAME_FORBID) if (f.test(res.output)) problems.push(`output has ${f}`);
  if (!hasModsSummary(res.stderr ?? res.output)) problems.push('no [mods] summary on stderr');
}

// ---- PNG: the solid texture and the screenshots ----

const CRC_TABLE = Array.from({ length: 256 }, (_, n) => {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
  return c >>> 0;
});
const crc32 = (buf) => { let c = 0xFFFFFFFF; for (const b of buf) c = CRC_TABLE[(c ^ b) & 0xFF] ^ (c >>> 8); return (c ^ 0xFFFFFFFF) >>> 0; };

function solidPng(width, height, [r, g, b, a]) {
  const chunk = (type, data) => {
    const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
    const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(body));
    return Buffer.concat([len, body, crc]);
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0); ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8; ihdr[9] = 6;  // 8-bit RGBA
  const row = Buffer.alloc(1 + width * 4);
  for (let x = 0; x < width; x++) row.set([r, g, b, a], 1 + x * 4);
  const raw = Buffer.concat(Array.from({ length: height }, () => row));
  return Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]), chunk('IHDR', ihdr),
    chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}

// 8-bit RGB or RGBA, not interlaced (what System.Drawing writes): { width, height, channels, pixels }.
function readPng(file) {
  const buf = fs.readFileSync(file);
  let at = 8, width = 0, height = 0, type = 0;
  const idat = [];
  while (at < buf.length) {
    const len = buf.readUInt32BE(at), kind = buf.toString('ascii', at + 4, at + 8), data = buf.subarray(at + 8, at + 8 + len);
    if (kind === 'IHDR') {
      width = data.readUInt32BE(0); height = data.readUInt32BE(4); type = data[9];
      if (data[8] !== 8 || (type !== 2 && type !== 6) || data[12] !== 0) throw new Error(`${file}: unsupported PNG (depth ${data[8]}, type ${type})`);
    } else if (kind === 'IDAT') idat.push(data);
    at += 12 + len;
  }
  const channels = type === 6 ? 4 : 3, stride = width * channels;
  const raw = zlib.inflateSync(Buffer.concat(idat));
  const pixels = Buffer.alloc(height * stride);
  for (let y = 0; y < height; y++) {
    const filter = raw[y * (stride + 1)], line = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1));
    for (let i = 0; i < stride; i++) {
      const left = i >= channels ? pixels[y * stride + i - channels] : 0;
      const up = y > 0 ? pixels[(y - 1) * stride + i] : 0;
      const upLeft = y > 0 && i >= channels ? pixels[(y - 1) * stride + i - channels] : 0;
      let v = line[i];
      if (filter === 1) v += left;
      else if (filter === 2) v += up;
      else if (filter === 3) v += (left + up) >> 1;
      else if (filter === 4) {
        const p = left + up - upLeft, pa = Math.abs(p - left), pb = Math.abs(p - up), pc = Math.abs(p - upLeft);
        v += pa <= pb && pa <= pc ? left : pb <= pc ? up : upLeft;
      }
      pixels[y * stride + i] = v & 0xFF;
    }
  }
  return { width, height, channels, pixels };
}

// Magenta pixels: in the whole picture and in the logo area (upper centre: x 25-75 %, y 5-50 % of the window).
function magentaCounts(file) {
  const { width, height, channels, pixels } = readPng(file);
  const x0 = Math.floor(width * 0.25), x1 = Math.ceil(width * 0.75), y0 = Math.floor(height * 0.05), y1 = Math.ceil(height * 0.5);
  let all = 0, area = 0;
  for (let y = 0; y < height; y++) {
    for (let x = 0; x < width; x++) {
      const i = (y * width + x) * channels, r = pixels[i], g = pixels[i + 1], b = pixels[i + 2];
      if (r >= 160 && b >= 160 && g <= 0.35 * Math.min(r, b)) {
        all++;
        if (x >= x0 && x < x1 && y >= y0 && y < y1) area++;
      }
    }
  }
  return { all, area, areaSize: (x1 - x0) * (y1 - y0), width, height };
}

gameTest('files: movie-swap serves /movie/oga2op.sfd (the disc\'s e3demo.sfd) over the disc; off: the disc\'s', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('files', 'game-files', ['movie-swap'], { skipLogos: true, skipMovie: false });
  const target = path.join(mods, 'movie-swap', 'files', 'movie', 'oga2op.sfd');
  fs.mkdirSync(path.dirname(target), { recursive: true });
  const source = path.join(DISC, 'files', 'movie', 'e3demo.sfd');
  try { fs.linkSync(source, target); } catch (error) {
    console.log(`      no hard link (${error.code}); copying ${source}`);
    fs.copyFileSync(source, target);
  }
  const res = await runGameTwice(userData, { headless: true, until: /^\[mods\] \/movie\/oga2op\.sfd from movie-swap$/m });
  gameCommon(res, p);
  if (!res.seen) p.push('no "[mods] /movie/oga2op.sfd from movie-swap" line');
  if ((res.output.match(/^\[mods\] \/movie\/oga2op\.sfd from /gm) ?? []).length > 1) p.push('the [mods] line was logged more than once');
  if (!/\| `\/movie\/oga2op\.sfd` \| `movie-swap` \| the disc's file \|/.test(res.report)) p.push('the report does not list /movie/oga2op.sfd over the disc\'s file');
  if (!/^\[dvd\] user mods: 1 file\(s\) from the files\/ of 1 enabled mod\(s\)$/m.test(res.output)) p.push('no [dvd] user mods line');
  const line = res.output.match(/^\[mods\] \/movie\/oga2op\.sfd from .*$/m), row = res.report.match(/^\| `\/movie\/oga2op\.sfd` .*$/m);
  console.log(`      mod on: ${line ? line[0] : 'no [mods] line'}; report: ${row ? row[0] : 'no row'}`);

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: false });
  const off = await runGameTwice(userData, { headless: true, until: /^\[opga\] dvd read #\d+ \/movie\/oga2op\.sfd /m });
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: the opening movie was not read');
  if (/^\[mods\] \/movie\//m.test(off.output)) p.push('mod off: a [mods] file line');
  if (/^\[dvd\] user mods:/m.test(off.output)) p.push('mod off: the files/ layers ran');
  if (!off.report.includes('## File overrides\n\nNone.\n')) p.push('mod off: the report lists file overrides');
  return [p, { ...res, seconds: res.seconds + off.seconds }];
});

gameTest('textures: logo-paint paints the title logo magenta; off: not', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('textures', 'game-textures', ['logo-paint'], { skipLogos: true, skipMovie: true });
  const textures = path.join(mods, 'logo-paint', 'textures');
  fs.mkdirSync(textures, { recursive: true });
  fs.writeFileSync(path.join(textures, LOGO_TEXTURE), solidPng(256, 128, [255, 0, 255, 255]));
  const shots = (prefix) => ({ prefix, times: [3, 5, 7, 9] });
  const title = /quick start: logos skipped, opening movie skipped/;
  const counts = (res) => res.captured.map((f) => ({ file: path.basename(f), ...magentaCounts(f) }));
  const describe = (list) => list.map((c) => `${c.file} ${c.area}/${c.areaSize} in the logo area, ${c.all} in all`).join('; ');

  const on = await runGameTwice(userData, { headless: false, until: title, shots: shots('on_') });
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: the title did not start');
  if (!/^\[gx\] user mod logo-paint: 1 replacement texture\(s\), priority -1000$/m.test(on.output)) p.push('no "[gx] user mod logo-paint: 1 replacement texture(s)" line');
  if (!/\| `logo-paint` \| `[^`]+` \| -1000 \| 1 \|/.test(on.report)) p.push('the report does not list logo-paint with 1 texture at -1000');
  const onCounts = counts(on);
  const best = onCounts.reduce((a, c) => (c.area > (a?.area ?? -1) ? c : a), null);
  console.log(`      mod on: ${describe(onCounts) || 'no screenshot'}`);
  if (!best) p.push('mod on: no screenshot');
  else if (best.area < 0.02 * best.areaSize) p.push(`mod on: only ${best.area} magenta pixels in the logo area (want >= 2 % of ${best.areaSize})`);

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const off = await runGameTwice(userData, { headless: false, until: title, shots: shots('off_') });
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: the title did not start');
  if (/user mod logo-paint/.test(off.output)) p.push('mod off: the texture layer was loaded');
  if (!off.report.includes('## Texture layers\n\nNone.\n')) p.push('mod off: the report lists texture layers');
  const offCounts = counts(off);
  console.log(`      mod off: ${describe(offCounts) || 'no screenshot'}`);
  if (!offCounts.length) p.push('mod off: no screenshot');
  for (const c of offCounts) if (c.area > 0.002 * c.areaSize) p.push(`mod off: ${c.area} magenta pixels in the logo area of ${c.file}`);
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// ---- composed oga2.apf (phase 2 step 1) ----

const APF = path.join(DISC, 'files', 'oga2.apf');
const VANILLA_DATA = 0x5800;          // the data area of the disc's oga2.apf
const TITLE_PACK = 0x34A1800;         // buff/top_main.pac, the title's pack (KSTopMenu 801CF608)
const MEMORYCARD_PACK = 0xD0BF000;    // memorycard/memorycard_eng.pac, 6,417 bytes, read by Memorycard_Init 8007C488
const MEMORYCARD_SIZE = 6417;
const hex = (n) => `0x${n.toString(16).toUpperCase()}`;
const composedData = (out) => {
  const m = out.match(/^\[dvd\] oga2\.apf composed .* data area 0x([0-9A-F]+) /m);
  return m ? parseInt(m[1], 16) : null;
};
const archiveRead = (offset, length = null) =>
  new RegExp(`^\\[opga\\] dvd read #\\d+ /oga2\\.apf off=${hex(offset)} len=${length === null ? '0x[0-9A-F]+' : hex(length)}$`, 'm');
// The title is reached when the game reads buff/top_main.pac: at its vanilla offset, moved by the composed data area.
function titleReached(composed) {
  const until = (out) => {
    const data = composed ? composedData(out) : VANILLA_DATA;
    return data !== null && archiveRead(TITLE_PACK - VANILLA_DATA + data).test(out);
  };
  until.description = 'the title (the read of buff/top_main.pac)';
  return until;
}

gameTest('archive: archive-swap replaces memorycard/memorycard_eng.pac inside oga2.apf; again: the cached head; off: no range map', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('archive', 'game-archive', ['archive-swap'], { skipLogos: true, skipMovie: true });
  const fd = fs.openSync(APF, 'r');
  const entry = Buffer.alloc(MEMORYCARD_SIZE);
  fs.readSync(fd, entry, 0, MEMORYCARD_SIZE, MEMORYCARD_PACK);
  fs.closeSync(fd);
  if (entry.toString('latin1', 8, 16) !== 'FSM_v1.2') p.push(`no FSM pack at ${hex(MEMORYCARD_PACK)} of ${APF}`);
  const marked = Buffer.concat([entry, Buffer.alloc(0x800, 0xA5)]);
  const target = path.join(mods, 'archive-swap', 'files', 'oga2.apf', 'MEMORYCARD', 'Memorycard_Eng.pac');
  fs.mkdirSync(path.dirname(target), { recursive: true });
  fs.writeFileSync(target, marked);
  const modLine = /^\[mods\] oga2\.apf:\/memorycard\/memorycard_eng\.pac from archive-swap$/m;
  const modRead = archiveRead(0xB800 + 0x31741 * 0x800, marked.length);

  const on = await runGameTwice(userData, { headless: true, until: titleReached(true), afterMs: 2000 });
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: the title was not reached');
  const composedLine = on.output.match(/^\[dvd\] oga2\.apf composed .*$/m);
  if (!composedLine) p.push('mod on: no "[dvd] oga2.apf composed" line');
  else {
    if (!/: 1 replaced, 0 added, 1362 files, 56 directories, data area 0xB800 \(was 0x5800\)/.test(composedLine[0])) p.push(`mod on: ${composedLine[0]}`);
    if (!/head written to the set's cache$/.test(composedLine[0])) p.push('mod on: the head was not written to the cache');
  }
  if (!modLine.test(on.output)) p.push('mod on: no "[mods] oga2.apf:/memorycard/memorycard_eng.pac from archive-swap" line');
  if ((on.output.match(/^\[mods\] oga2\.apf:/gm) ?? []).length !== 1) p.push('mod on: not exactly one [mods] oga2.apf line');
  if (!archiveRead(0x800, 0xB000).test(on.output)) p.push('mod on: the stored node table (off=0x800 len=0xB000) was not read');
  if (!modRead.test(on.output)) p.push(`mod on: the entry was not read from the mod's range (off=${hex(0xB800 + 0x31741 * 0x800)} len=${hex(marked.length)})`);
  if (archiveRead(MEMORYCARD_PACK).test(on.output)) p.push('mod on: the vanilla entry offset was read');
  if (!/\| `oga2\.apf` \| `\/memorycard\/memorycard_eng\.pac` \| `archive-swap` \| the archive's entry \|/.test(on.report)) p.push('mod on: the report has no archive entry row');
  const hash = setHashOf(on.report);
  const setDir = hash ? path.join(userData, 'Cache', 'mods', hash) : null;
  if (!setDir || !fs.existsSync(path.join(setDir, 'oga2.apf.head')) || !fs.existsSync(path.join(setDir, 'oga2.apf.stamp'))) p.push('mod on: no oga2.apf.head and .stamp in the set folder');
  else if (fs.statSync(path.join(setDir, 'oga2.apf.head')).size !== 0xB800) p.push('mod on: the cached head is not 0xB800 bytes');
  const lines = (res) => [res.output.match(/^\[dvd\] oga2\.apf composed .*$/m)?.[0], res.output.match(modLine)?.[0],
    res.output.match(modRead)?.[0]].filter(Boolean).join(' | ');
  console.log(`      mod on: ${lines(on) || 'no composed lines'}`);

  const again = await runGameTwice(userData, { headless: true, until: modLine, afterMs: 500 });
  gameCommon(again, p);
  if (!again.seen) p.push('again: the entry was not read from the mod');
  if (!/^\[dvd\] oga2\.apf composed .*head reused from the set's cache$/m.test(again.output)) p.push('again: the cached head was not reused');

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const off = await runGameTwice(userData, { headless: true, until: titleReached(false), afterMs: 1000 });
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: the title was not reached');
  if (/^\[dvd\] oga2\.apf composed/m.test(off.output)) p.push('mod off: oga2.apf was composed');
  if (/^\[mods\] oga2\.apf:/m.test(off.output)) p.push('mod off: a [mods] oga2.apf line');
  if (!archiveRead(0x800, 0x5000).test(off.output)) p.push('mod off: the disc\'s node table (off=0x800 len=0x5000) was not read');
  if (!archiveRead(MEMORYCARD_PACK).test(off.output)) p.push(`mod off: the entry was not read at ${hex(MEMORYCARD_PACK)}`);
  if (!off.report.includes('## Archive entries\n\nNone.\n')) p.push('mod off: the report lists archive entries');
  console.log(`      mod off: ${off.output.match(archiveRead(MEMORYCARD_PACK))?.[0] ?? 'no vanilla entry read'}`);
  return [p, { ...on, seconds: on.seconds + again.seconds + off.seconds }];
});

gameTest('archive-many: archive-many adds 2,000 files to oga2.apf; the game still reaches the title', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('archive-many', 'game-archive-many', ['archive-many'], { skipLogos: true, skipMovie: true });
  const folder = path.join(mods, 'archive-many', 'files', 'oga2.apf', 'zz_mods_check');
  fs.mkdirSync(folder, { recursive: true });
  for (let i = 0; i < 2000; i++) {
    const n = String(i).padStart(4, '0');
    fs.writeFileSync(path.join(folder, `f${n}.bin`), `mods-check ${n}\n`);
  }
  const res = await runGameTwice(userData, { headless: true, until: titleReached(true), afterMs: 3000 });
  gameCommon(res, p);
  if (!res.seen) p.push('the title was not reached');
  const composedLine = res.output.match(/^\[dvd\] oga2\.apf composed .*$/m);
  if (!composedLine) p.push('no "[dvd] oga2.apf composed" line');
  else if (!/: 0 replaced, 2000 added, 3362 files, 57 directories, /.test(composedLine[0])) p.push(`composed: ${composedLine[0]}`);
  if (/oga2\.apf is not composed/.test(res.output)) p.push('the composition was refused');
  const rows = (res.report.match(/^\| `oga2\.apf` \| `\/zz_mods_check\/f\d{4}\.bin` \| `archive-many` \| nothing \(a new entry\) \|$/gm) ?? []).length;
  if (rows !== 2000) p.push(`the report lists ${rows} added entries, expected 2000`);
  console.log(`      ${composedLine ? composedLine[0] : 'not composed'}; title ${res.seen ? 'reached' : 'not reached'}`);
  return [p, res];
});

// ---- composed AFS (phase 2 step 2) ----

const BGM = path.join(DISC, 'files', 'oga_bgm.afs');
const TITLE_BGM = { index: 189, name: 'bgm_title.adx', offset: 0x11479800 };   // the title music, stream 0x80BD, slot 0
const TITLEFX = { index: 190, name: 'bgm_titlefx.adx', offset: 0x1184C800 };  // stream 0x80BE, slot 1, ~18 s later
const TOURS = { index: 191, name: 'bgm_tours.adx' };                          // the replacement's bytes
const BGM_SIZE = 0x1542F800;
const bgmRead = (offset) => new RegExp(`^\\[opga\\] dvd read #\\d+ /oga_bgm\\.afs off=${hex(offset)} len=0x[0-9A-F]+$`, 'm');
// An entry of an AFS file on disk: its offset, size, name-table name and bytes (vault references/afs "Layout").
function afsEntry(file, index) {
  const fd = fs.openSync(file, 'r');
  const head = Buffer.alloc(8);
  fs.readSync(fd, head, 0, 8, 0);
  const count = head.readUInt32LE(4);
  const table = Buffer.alloc(8 * (count + 1));
  fs.readSync(fd, table, 0, table.length, 8);
  const record = Buffer.alloc(0x30);
  fs.readSync(fd, record, 0, 0x30, table.readUInt32LE(8 * count) + index * 0x30);
  const entry = { offset: table.readUInt32LE(8 * index), size: table.readUInt32LE(8 * index + 4),
    name: record.toString('latin1', 0, record.indexOf(0)) };
  entry.bytes = Buffer.alloc(entry.size);
  fs.readSync(fd, entry.bytes, 0, entry.size, entry.offset);
  fs.closeSync(fd);
  return entry;
}

gameTest('afs: title-music replaces oga_bgm.afs entry 189 (bgm_title, the title music) with bgm_tours; off: no range map', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('afs', 'game-afs', ['title-music'], { skipLogos: true, skipMovie: true });
  const title = afsEntry(BGM, TITLE_BGM.index);
  const titlefx = afsEntry(BGM, TITLEFX.index);
  const tours = afsEntry(BGM, TOURS.index);
  if (title.name !== TITLE_BGM.name || title.offset !== TITLE_BGM.offset) p.push(`oga_bgm.afs entry 189 is ${title.name} at ${hex(title.offset)}`);
  if (titlefx.name !== TITLEFX.name || titlefx.offset !== TITLEFX.offset || tours.name !== TOURS.name) p.push('oga_bgm.afs entries 190 / 191 are not bgm_titlefx / bgm_tours');
  if (tours.bytes.readUInt16BE(0) !== 0x8000) p.push('entry 191 is not an ADX');
  const target = path.join(mods, 'title-music', 'files', 'oga_bgm.afs', '0189.adx');
  fs.mkdirSync(path.dirname(target), { recursive: true });
  fs.writeFileSync(target, tours.bytes);
  const shift = (Math.ceil(tours.size / 0x800) - Math.ceil(title.size / 0x800)) * 0x800;
  const movedFx = titlefx.offset + shift;
  const modLine = /^\[mods\] oga_bgm\.afs:#189 bgm_title\.adx \(stream 0x80BD\) from title-music$/m;
  const slot0 = /^\[audio\] AX\(GC\): voice pb 0x[0-9A-F]+ -> music \(stream: slot 0 file 0x80BD\)$/m;
  const until = (out) => modLine.test(out) && bgmRead(movedFx).test(out);
  until.description = `the title music from the mod and bgm_titlefx at ${hex(movedFx)}`;

  const on = await runGameTwice(userData, { headless: true, until, afterMs: 1500, killMs: 75000 });
  gameCommon(on, p);
  const composedLine = on.output.match(/^\[dvd\] oga_bgm\.afs composed .*$/m);
  if (!composedLine) p.push('mod on: no "[dvd] oga_bgm.afs composed" line');
  else {
    if (!/: 1 replaced, 0 appended, 878 entries \(878 before\), entry 0 at 0x2000 \(was 0x2000\), 688 moved, /.test(composedLine[0])) p.push(`mod on: ${composedLine[0]}`);
    if (!composedLine[0].includes(`, ${BGM_SIZE + shift} bytes, `)) p.push(`mod on: the composed size is not ${hex(BGM_SIZE + shift)}`);
    if (!/head written to the set's cache$/.test(composedLine[0])) p.push('mod on: the head was not written to the cache');
  }
  if (!modLine.test(on.output)) p.push('mod on: no "[mods] oga_bgm.afs:#189 bgm_title.adx (stream 0x80BD) from title-music" line');
  if ((on.output.match(/^\[mods\] oga_bgm\.afs:/gm) ?? []).length !== 1) p.push('mod on: not exactly one [mods] oga_bgm.afs line');
  if (!bgmRead(TITLE_BGM.offset).test(on.output)) p.push(`mod on: entry 189 was not read at ${hex(TITLE_BGM.offset)}`);
  if (!slot0.test(on.output)) p.push('mod on: no AX voice of slot 0 playing file 0x80BD');
  if (!bgmRead(movedFx).test(on.output)) p.push(`mod on: bgm_titlefx was not read at its moved offset ${hex(movedFx)}`);
  if (bgmRead(titlefx.offset).test(on.output)) p.push(`mod on: bgm_titlefx was read at its vanilla offset ${hex(titlefx.offset)}`);
  if (/oga_bgm\.afs is not composed/.test(on.output)) p.push('mod on: the composition was refused');
  if (!/\| `oga_bgm\.afs` \| 189 \| `0x80BD` \| `bgm_title\.adx` \| `title-music` \| the archive's entry \|/.test(on.report)) p.push('mod on: the report has no AFS entry row');
  const hash = setHashOf(on.report);
  const setDir = hash ? path.join(userData, 'Cache', 'mods', hash) : null;
  if (!setDir || !fs.existsSync(path.join(setDir, 'oga_bgm.afs.head')) || !fs.existsSync(path.join(setDir, 'oga_bgm.afs.stamp'))) p.push('mod on: no oga_bgm.afs.head and .stamp in the set folder');
  else if (fs.statSync(path.join(setDir, 'oga_bgm.afs.head')).size !== 0x2000 + 878 * 0x30) p.push('mod on: the cached head is not 0x2000 + 878 * 0x30 bytes');
  const lines = (res) => [res.output.match(/^\[dvd\] oga_bgm\.afs composed .*$/m)?.[0], res.output.match(modLine)?.[0],
    res.output.match(slot0)?.[0], res.output.match(bgmRead(movedFx))?.[0]].filter(Boolean).join(' | ');
  console.log(`      mod on: ${lines(on) || 'no composed lines'}`);

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const off = await runGameTwice(userData, { headless: true, until: bgmRead(TITLE_BGM.offset), afterMs: 1500 });
  gameCommon(off, p);
  if (!off.seen) p.push(`mod off: the title music was not read at ${hex(TITLE_BGM.offset)}`);
  if (/^\[dvd\] oga_bgm\.afs composed/m.test(off.output)) p.push('mod off: oga_bgm.afs was composed');
  if (/^\[mods\] oga_bgm\.afs:/m.test(off.output)) p.push('mod off: a [mods] oga_bgm.afs line');
  if (!off.report.includes('## Archive entries\n\nNone.\n')) p.push('mod off: the report lists archive entries');
  console.log(`      mod off: ${off.output.match(bgmRead(TITLE_BGM.offset))?.[0] ?? 'no title music read'}`);
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// ---- pack entry edits (phase 2 step 3) ----

// Opaque white pixels (each channel >= 248): in the logo area of magentaCounts (x 25-75 %, y 5-50 % of the window) and
// in its top band (y 5-15 %), where the logo's top 16 texel rows are drawn (the logo quad starts near y 6 %).
function whiteCounts(file) {
  const { width, height, channels, pixels } = readPng(file);
  const x0 = Math.floor(width * 0.25), x1 = Math.ceil(width * 0.75), y0 = Math.floor(height * 0.05), y1 = Math.ceil(height * 0.5);
  const yb = Math.ceil(height * 0.15);
  let area = 0, band = 0;
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const i = (y * width + x) * channels;
      if (pixels[i] >= 248 && pixels[i + 1] >= 248 && pixels[i + 2] >= 248) {
        area++;
        if (y < yb) band++;
      }
    }
  }
  return { area, band, areaSize: (x1 - x0) * (y1 - y0), bandSize: (x1 - x0) * (yb - y0) };
}

gameTest('pack: pack-logo patches logo.gmf inside buff/top_main.pac (the title logo\'s top rows white); off: not', async () => {
  const p = [];
  const { userData } = makeGameRoot('pack', 'game-pack', ['pack-logo'], { skipLogos: true, skipMovie: true });
  const shots = (prefix) => ({ prefix, times: [3, 5, 7, 9] });
  const title = /quick start: logos skipped, opening movie skipped/;
  const counts = (res) => res.captured.map((f) => ({ file: path.basename(f), ...whiteCounts(f) }));
  const describe = (list) => list.map((c) => `${c.file} ${c.area}/${c.areaSize} white in the logo area, ${c.band}/${c.bandSize} in its top band`).join('; ');
  const rebuilt = /^\[dvd\] oga2\.apf: pack \/buff\/top_main\.pac rebuilt from the pack\.toml of pack-logo: 1 entry operation\(s\), (\d+) bytes \(was 1634126\), (.*)$/m;
  const modLine = /^\[mods\] oga2\.apf:\/buff\/top_main\.pac from pack-logo$/m;

  const on = await runGameTwice(userData, { headless: false, until: title, shots: shots('pack_on_') });
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: the title did not start');
  const pack = on.output.match(rebuilt);
  if (!pack) p.push('mod on: no "[dvd] oga2.apf: pack /buff/top_main.pac rebuilt from the pack.toml of pack-logo: 1 entry operation(s)" line');
  else if (pack[2] !== "written to the set's cache") p.push(`mod on: the rebuilt pack was ${pack[2]}`);
  const composedLine = on.output.match(/^\[dvd\] oga2\.apf composed .*$/m);
  if (!composedLine || !/: 1 replaced, 0 added, 1362 files, 56 directories, data area 0xB800 \(was 0x5800\)/.test(composedLine[0])) p.push(`mod on: ${composedLine ? composedLine[0] : 'no "[dvd] oga2.apf composed" line'}`);
  if (!modLine.test(on.output)) p.push('mod on: no "[mods] oga2.apf:/buff/top_main.pac from pack-logo" line');
  if ((on.output.match(/^\[mods\] oga2\.apf:/gm) ?? []).length !== 1) p.push('mod on: not exactly one [mods] oga2.apf line');
  if (!/^\| `oga2\.apf` \| `\/buff\/top_main\.pac` \| `logo\.gmf` \| 19 \| patch \| `pack-logo` \| 0x23020-0x2501F of 0x[0-9A-F]+ bytes, stored \(was method 7\) \|$/m.test(on.report)) p.push('mod on: the report has no Pack edits row for logo.gmf (19, patch 0x23020-0x2501F)');
  if (!/\| `oga2\.apf` \| `\/buff\/top_main\.pac` \| `pack-logo` \| the archive's entry \|/.test(on.report)) p.push('mod on: the report has no archive entry row for the rebuilt pack');
  const hash = setHashOf(on.report);
  const cached = hash ? path.join(userData, 'Cache', 'mods', hash, 'packs', 'buff', 'top_main.pac') : null;
  if (!cached || !fs.existsSync(cached) || !fs.existsSync(`${cached}.stamp`)) p.push('mod on: no packs/buff/top_main.pac and .stamp in the set folder');
  else if (pack && fs.statSync(cached).size !== Number(pack[1])) p.push('mod on: the cached pack does not have the logged size');
  const onCounts = counts(on);
  const best = onCounts.reduce((a, c) => (c.band > (a?.band ?? -1) ? c : a), null);
  console.log(`      mod on: ${[pack?.[0], on.output.match(modLine)?.[0]].filter(Boolean).join(' | ') || 'no pack lines'}`);
  console.log(`      mod on: ${describe(onCounts) || 'no screenshot'}`);
  if (!best) p.push('mod on: no screenshot');
  else if (best.band < 0.1 * best.bandSize) p.push(`mod on: only ${best.band} white pixels in the logo's top band (want >= 10 % of ${best.bandSize})`);

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const off = await runGameTwice(userData, { headless: false, until: title, shots: shots('pack_off_') });
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: the title did not start');
  if (/^\[dvd\] oga2\.apf(:| composed)/m.test(off.output)) p.push('mod off: oga2.apf was composed or a pack rebuilt');
  if (!off.report.includes('## Pack edits\n\nNone.\n')) p.push('mod off: the report lists pack edits');
  const offCounts = counts(off);
  console.log(`      mod off: ${describe(offCounts) || 'no screenshot'}`);
  if (!offCounts.length) p.push('mod off: no screenshot');
  for (const c of offCounts) if (c.band > 0.01 * c.bandSize) p.push(`mod off: ${c.band} white pixels in the logo's top band of ${c.file}`);
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// ---- .nxd bank slots (phase 2 step 4) ----

const EVENTFACE = 0x1E61800;  // buff/eventface.nxd in the disc's oga2.apf: 137 slots of 0x1800 (vault references/fsm)
const FACE_SLOT = 0x1800;
// A new Grand Adventure on the fresh card: after the card question, START on the title, A on Grand Adventure (slot 0 of
// the main menu), A on Luffy, A through the intro; the first scene (A Fusha Village arrival, script #0 of
// buff/nex_pac_list.nxd) then reads eventface slots 3 (icon00_luf_smile) and 0 and waits on its first page.
const ADVENTURE_ROUTE = `${CARD_ROUTE};15:START:0.2;18:A:0.2;21:A:0.2;24:A:0.2;27:A:0.2;30:A:0.2`;
const ROUTE_DONE = /PAD: script buttons 0x0000 at 30\.\d+ s/;

// Mean R, G, B of a box of a capture (the chara-pages case; stage-pages measures with boxDifference since P217).
function boxMean(file, [fx0, fy0, fx1, fy1]) {
  const png = readPng(file);
  const x0 = Math.floor(png.width * fx0), x1 = Math.ceil(png.width * fx1), y0 = Math.floor(png.height * fy0), y1 = Math.ceil(png.height * fy1);
  const sum = [0, 0, 0];
  let n = 0;
  for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) {
    const i = (y * png.width + x) * png.channels;
    for (let c = 0; c < 3; c++) sum[c] += png.pixels[i + c];
    n++;
  }
  return sum.map((v) => v / n);
}
// Mean absolute difference of two screenshots over a box (fractions of the picture), per channel.
function boxDifference(a, b, [fx0, fy0, fx1, fy1]) {
  const pa = readPng(a), pb = readPng(b);
  if (pa.width !== pb.width || pa.height !== pb.height) return null;
  const x0 = Math.floor(pa.width * fx0), x1 = Math.ceil(pa.width * fx1), y0 = Math.floor(pa.height * fy0), y1 = Math.ceil(pa.height * fy1);
  let sum = 0, n = 0;
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const ia = (y * pa.width + x) * pa.channels, ib = (y * pb.width + x) * pb.channels;
      for (let c = 0; c < 3; c++) sum += Math.abs(pa.pixels[ia + c] - pb.pixels[ib + c]);
      n += 3;
    }
  }
  return sum / n;
}

gameTest('bank: face-swap replaces slot 3 of buff/eventface.nxd with slot 6 (Zolo beside Luffy\'s first line); off: Luffy', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('bank', 'game-bank', ['face-swap'], { skipLogos: true, skipMovie: true });
  const fd = fs.openSync(APF, 'r');
  const slot = Buffer.alloc(FACE_SLOT);
  fs.readSync(fd, slot, 0, FACE_SLOT, EVENTFACE + 6 * FACE_SLOT);
  fs.closeSync(fd);
  if (slot.toString('latin1', 8, 16) !== 'FSM_v1.2') p.push(`no pack at slot 6 of buff/eventface.nxd (${hex(EVENTFACE + 6 * FACE_SLOT)} of ${APF})`);
  let end = slot.length;
  while (end > 0 && slot[end - 1] === 0) end--;
  const target = path.join(mods, 'face-swap', 'files', 'oga2.apf', 'buff', 'eventface.nxd', '3.pac');
  fs.mkdirSync(path.dirname(target), { recursive: true });
  fs.writeFileSync(target, slot.subarray(0, end));  // shorter than the slot: the rest reads as zeros
  const shots = (prefix) => ({ prefix, times: [6, 9] });
  const modLine = /^\[mods\] oga2\.apf:\/buff\/eventface\.nxd#3 from face-swap$/m;
  const bankLine = /^\[dvd\] oga2\.apf: bank \/buff\/eventface\.nxd slots from face-swap: 1 replaced, 0 appended, 0 rebuilt; 137 slots of 0x1800 \(was 137\), 841728 bytes$/m;

  const on = await runGameTwice(userData, { headless: false, until: ROUTE_DONE, shots: shots('bank_on_'), pad: ADVENTURE_ROUTE, killMs: 60000 });
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: the route did not run through');
  if (!bankLine.test(on.output)) p.push('mod on: no "[dvd] oga2.apf: bank /buff/eventface.nxd slots from face-swap: 1 replaced ..." line');
  const composedLine = on.output.match(/^\[dvd\] oga2\.apf composed .*$/m);
  if (!composedLine || !/: 1 replaced, 0 added, 1362 files, 56 directories, data area 0xB800 \(was 0x5800\)/.test(composedLine[0])) p.push(`mod on: ${composedLine ? composedLine[0] : 'no "[dvd] oga2.apf composed" line'}`);
  if (!modLine.test(on.output)) p.push('mod on: no "[mods] oga2.apf:/buff/eventface.nxd#3 from face-swap" line');
  if ((on.output.match(/^\[mods\] oga2\.apf:/gm) ?? []).length !== 1) p.push('mod on: not exactly one [mods] oga2.apf line');
  if (!/^\| `oga2\.apf` \| `\/buff\/eventface\.nxd` \| 3 \| `3\.pac` \| `face-swap` \| the archive's slot \|$/m.test(on.report)) p.push('mod on: the report has no bank slot row for slot 3');
  console.log(`      mod on: ${[on.output.match(bankLine)?.[0], on.output.match(modLine)?.[0]].filter(Boolean).join(' | ') || 'no bank lines'}`);

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const off = await runGameTwice(userData, { headless: false, until: ROUTE_DONE, shots: shots('bank_off_'), pad: ADVENTURE_ROUTE, killMs: 60000 });
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: the route did not run through');
  if (/^\[dvd\] oga2\.apf(:| composed)/m.test(off.output)) p.push('mod off: oga2.apf was composed');
  if (/^\[mods\] oga2\.apf:/m.test(off.output)) p.push('mod off: a [mods] oga2.apf line');
  if (!off.report.includes('## Archive entries\n\nNone.\n')) p.push('mod off: the report lists archive entries');

  // The face (left of the dialogue box) differs, the line of text beside it does not.
  const FACE = [0.046, 0.76, 0.177, 0.9], TEXT = [0.2, 0.77, 0.7, 0.85];
  const pairs = on.captured.map((f) => [f, off.captured.find((g) => path.basename(g).replace('off', 'on') === path.basename(f))]).filter(([, g]) => g);
  if (!pairs.length) p.push('no pair of screenshots');
  for (const [f, g] of pairs) {
    const face = boxDifference(f, g, FACE), text = boxDifference(f, g, TEXT);
    console.log(`      ${path.basename(f)} vs ${path.basename(g)}: face box ${face?.toFixed(1)}, text box ${text?.toFixed(1)} (mean difference per channel)`);
    if (face === null || face < 20) p.push(`${path.basename(f)}: the face box differs by only ${face?.toFixed(1)} from the run without the mod`);
    if (text === null || text > 8) p.push(`${path.basename(f)}: the text box differs by ${text?.toFixed(1)} (not the same page as the run without the mod)`);
  }
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// ---- table patches (phase 2 step 5) ----

// OPGA_TEST_TABLE_PROBE (mods/boot.h) logs the probed rows from guest RAM after the DOL load and at the first frame.
const TABLE_PROBE = 'stage.music:0,stage.music:11';
const probeLine = (moment, row, value) => new RegExp(`^\\[mods\\] table probe \\(${moment}\\) stage\\.music row ${row} track = ${value}$`, 'm');

gameTest('table: table-music sets stage.music for fsm_a and row 11 in guest RAM; off: the game\'s values', async () => {
  const p = [];
  const { userData } = makeGameRoot('table', 'game-table', ['table-music'], { skipLogos: true, skipMovie: true });
  const firstFrame = (out) => /^\[mods\] table probe \(first frame\) stage\.music row 11 /m.test(out);
  firstFrame.description = 'the first-frame probe of stage.music';
  const expect = (res, label, row0, row11) => {
    for (const [moment, row, value] of [['after the DOL load', 0, row0], ['after the DOL load', 11, row11],
      ['first frame', 0, row0], ['first frame', 11, row11]]) {
      if (!probeLine(moment, row, value).test(res.output)) p.push(`${label}: no "table probe (${moment}) stage.music row ${row} track = ${value}"`);
    }
  };
  const on = await runGameTwice(userData, { headless: true, until: firstFrame, afterMs: 1500, extraEnv: { OPGA_TEST_TABLE_PROBE: TABLE_PROBE } });
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: no first-frame probe');
  for (const line of ['[mods] table stage.music row 0 track = 0x80BF (table-music)',
    '[mods] table stage.music row 11 track = 0x80BD (table-music)',
    '[mods] tables: 2 cell(s) of 1 schema(s) written after the DOL load']) {
    if (!on.output.split(/\r?\n/).includes(line)) p.push(`mod on: no "${line}"`);
  }
  // The readback lines come after the DOL load and before the game's first line ("[opga] milestone main").
  const readback = on.output.indexOf('[mods] table stage.music row 0 ');
  const main = on.output.indexOf('[opga] milestone main');
  if (readback < 0 || main < 0 || readback > main) p.push('mod on: the readback is not before the game starts');
  expect(on, 'mod on', '0x80BF', '0x80BD');
  for (const row of ['| `stage.music` | 0 (`vanilla:fsm_a`) | `track` | `vanilla:bgm_tours` (0x80BF) | `table-music` | the game\'s value (0x80A1) |',
    '| `stage.music` | 11 | `track` | 0x80BD | `table-music` | the game\'s value (0x8090) |']) {
    if (!on.report.includes(`\n${row}\n`)) p.push(`mod on: the report has no row ${row}`);
  }
  const shown = (res) => (res.output.match(/^\[mods\] table (stage\.music row|probe \(first frame\)).*$/gm) ?? []).join(' | ');
  console.log(`      mod on: ${shown(on) || 'no table lines'}`);

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const off = await runGameTwice(userData, { headless: true, until: firstFrame, afterMs: 1000, extraEnv: { OPGA_TEST_TABLE_PROBE: TABLE_PROBE } });
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: no first-frame probe');
  if (/^\[mods\] table stage\.music row /m.test(off.output) || /^\[mods\] tables: /m.test(off.output)) p.push('mod off: table cells were written');
  expect(off, 'mod off', '0x80A1', '0x8090');
  if (!off.report.includes('## Table patches\n\nNone.\n')) p.push('mod off: the report lists table patches');
  console.log(`      mod off: ${shown(off) || 'no probe lines'}`);
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// ---- hidden menu entries (phase 2 step 6) ----

// The fresh card's record (InitDefaults 80076B04 / 80076610; vault entities/top-menu, entities/grand-battle-menu): the
// five {id, state} words at +0x15D8 (Card Collection, id 3, locked) and the six at +0x1600 (Special Game, id 5, locked).
const pairsHex = (states) => states.map((s, id) => id.toString(16).padStart(8, '0') + s.toString(16).padStart(8, '0')).join('').toUpperCase();
const RECORD_TOP = pairsHex([0, 0, 0, 2, 0]);
const RECORD_BATTLE = pairsHex([0, 0, 0, 0, 0, 2]);
// After the card question: START on the title at 20 s (the title takes START from about 18 s on this route), then `top`
// presses of DOWN on the main menu one second apart from 24 s, A on Grand Battle at 31 s, and `battle` presses of DOWN
// in the Grand Battle list one second apart from 38 s; B at 45 s goes back to the main menu (ReactivateMainMenu 801CD9BC),
// which selects slot 1 again.
const hiddenRoute = (top, battle) => {
  const downs = (from, n) => Array.from({ length: n }, (_, i) => `${from + i}:DOWN:0.2`);
  return [CARD_ROUTE, '20:START:0.2', ...downs(24, top), '31:A:0.2', ...downs(38, battle), '45:B:0.2'].join(';');
};
const probeRows = (out, point) => [...out.matchAll(new RegExp(`^\\[mods\\] menu probe ${point.replace('.', '\\.')} slot (\\d+) id (\\S+) state (\\d+) help (\\d+) record (.*)$`, 'gm'))]
  .map((m) => ({ slot: Number(m[1]), id: m[2], state: Number(m[3]), help: Number(m[4]), record: m[5] }));

gameTest('hidden: hide-entries hides top.card_collection and grand_battle.training; the cursor never stands on them, the record is untouched; off: all entries', async () => {
  const p = [];
  const { userData } = makeGameRoot('hidden', 'game-hidden', ['hide-entries'], { skipLogos: true, skipMovie: true });
  const menuUp = /^\[mods\] menu probe menu\.top slot 0 /m;
  const shots = (prefix) => ({ prefix, times: [2.5, 14, 27] });
  const env = { OPGA_TEST_MENU_PROBE: '1' };
  const expectRecord = (rows, label) => {
    const want = `+0x15D8 ${RECORD_TOP} +0x1600 ${RECORD_BATTLE}`;
    const bad = rows.filter((r) => r.record !== want);
    if (!rows.length || bad.length) p.push(`${label}: record +0x15D8 / +0x1600 is not the fresh card's (${bad[0]?.record ?? 'no probe line'})`);
  };
  // Each slot's help text entry shows its entry's help: word 0 = the game's id + 1 (KSMenuObj::HelpCreate 801C4D14).
  const expectHelp = (rows, list, label) => {
    const bad = rows.filter((r) => r.help !== list.indexOf(r.id.replace(/^(top|grand_battle)\./, '')) + 1);
    if (bad.length) p.push(`${label}: slot ${bad[0].slot} (${bad[0].id}) has help word ${bad[0].help}`);
  };
  const TOP_IDS = ['grand_adventure', 'grand_battle', 'treasure', 'card_collection', 'options'];
  const BATTLE_IDS = ['versus', 'arena', 'tournament', 'training', 'records', 'special_game'];
  const walk = (rows) => rows.map((r) => `${r.slot}:${r.id.replace(/^(top|grand_battle)\./, '')}`).join(' ');

  const on = await runGameTwice(userData, { headless: false, until: menuUp, shots: shots('hidden_on_'), pad: hiddenRoute(5, 5), killMs: 75000, extraEnv: env });
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: the main menu never took input');
  const onTop = probeRows(on.output, 'menu.top'), onBattle = probeRows(on.output, 'menu.grand_battle');
  console.log(`      mod on: main menu ${walk(onTop)} | Grand Battle ${walk(onBattle)}`);
  const wantTop = ['grand_adventure', 'grand_battle', 'treasure', 'options', 'grand_adventure', 'grand_battle', 'grand_battle'];
  if (walk(onTop) !== wantTop.map((id, i) => `${[0, 1, 2, 3, 0, 1, 1][i]}:${id}`).join(' ')) p.push(`mod on: the main menu cursor went ${walk(onTop)}`);
  const wantBattle = ['versus', 'arena', 'tournament', 'records', 'special_game', 'versus'];
  if (walk(onBattle) !== wantBattle.map((id, i) => `${[0, 1, 2, 3, 4, 0][i]}:${id}`).join(' ')) p.push(`mod on: the Grand Battle cursor went ${walk(onBattle)}`);
  if ([...onTop, ...onBattle].some((r) => r.id === 'top.card_collection' || r.id === 'grand_battle.training' || r.state === 0)) p.push('mod on: the cursor stood on a hidden entry');
  expectRecord([...onTop, ...onBattle], 'mod on');
  expectHelp(onTop, TOP_IDS, 'mod on, main menu');
  expectHelp(onBattle, BATTLE_IDS, 'mod on, Grand Battle');
  for (const line of ['[mods] menu.top: 4 of 5 entries shown (hidden: top.card_collection)',
    '[mods] menu.grand_battle: 5 of 6 entries shown (hidden: grand_battle.training)',
    '[mods] hidden content: 2 menu entries (top.card_collection, grand_battle.training)']) {
    if (!on.output.split(/\r?\n/).includes(line)) p.push(`mod on: no "${line}"`);
  }
  for (const row of ['| `menu.top` | `top.card_collection` | `hide-entries` |', '| `menu.grand_battle` | `grand_battle.training` | `hide-entries` |']) {
    if (!on.report.includes(`\n${row}\n`)) p.push(`mod on: the report has no row ${row}`);
  }

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const off = await runGameTwice(userData, { headless: false, until: menuUp, shots: shots('hidden_off_'), pad: hiddenRoute(6, 6), killMs: 75000, extraEnv: env });
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: the main menu never took input');
  const offTop = probeRows(off.output, 'menu.top'), offBattle = probeRows(off.output, 'menu.grand_battle');
  console.log(`      mod off: main menu ${walk(offTop)} | Grand Battle ${walk(offBattle)}`);
  if (walk(offTop) !== '0:grand_adventure 1:grand_battle 2:treasure 3:card_collection 4:options 0:grand_adventure 1:grand_battle 1:grand_battle') p.push(`mod off: the main menu cursor went ${walk(offTop)}`);
  if (walk(offBattle) !== '0:versus 1:arena 2:tournament 3:training 4:records 5:special_game 0:versus') p.push(`mod off: the Grand Battle cursor went ${walk(offBattle)}`);
  expectRecord([...offTop, ...offBattle], 'mod off');
  expectHelp(offTop, TOP_IDS, 'mod off, main menu');
  expectHelp(offBattle, BATTLE_IDS, 'mod off, Grand Battle');
  if (/^\[mods\] menu\.(top|grand_battle): /m.test(off.output)) p.push('mod off: a list was arranged');
  if (!off.report.includes('## Hidden content\n\nNone.\n')) p.push('mod off: the report lists hidden content');

  // The main menu with the cursor on slot 0: the bottom slot (Options without the mod, empty with it) differs, the
  // first two slots do not.
  const pair = (t) => [on.captured.find((f) => f.endsWith(`hidden_on_${t}.png`)), off.captured.find((f) => f.endsWith(`hidden_off_${t}.png`))];
  const [mainOn, mainOff] = pair(2.5);
  if (!mainOn || !mainOff) p.push('no pair of main menu screenshots');
  else {
    const bottom = boxDifference(mainOn, mainOff, HIDDEN_BOTTOM_SLOT), top = boxDifference(mainOn, mainOff, HIDDEN_TOP_SLOTS);
    console.log(`      main menu: bottom slot ${bottom?.toFixed(1)}, first slots ${top?.toFixed(1)} (mean difference per channel)`);
    if (bottom === null || bottom < 12) p.push(`main menu: the bottom slot differs by only ${bottom?.toFixed(1)} from the run without the mod`);
    if (top === null || top > 8) p.push(`main menu: the first slots differ by ${top?.toFixed(1)}`);
  }
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});
// Boxes on the main menu screenshot (fractions of the window): the label of slot 4 and the labels of slots 0-1.
const HIDDEN_BOTTOM_SLOT = [0.02, 0.72, 0.45, 0.8];
const HIDDEN_TOP_SLOTS = [0.02, 0.2, 0.45, 0.4];

// ---- mod RAM (phase 3 step 1) ----

// The layout line mods::modram::InitializeGuest logs, the arena blocks the bundled mods take at boot, and the low-memory
// line with the arena (ArenaLo is the vanilla 0x8040E4A0: the blocks no longer sit under it).
const MODRAM_LAYOUT = /^\[mods\] mod RAM: 8 MiB at 0x81800000 \(physical 0x01800000, uncached 0xC1800000\): arena 0x81800000-0x81FFBFFF, thunk pool 0x81FFC000-0x81FFFFFF \(4096 trap words\)$/m;
// Phase 4 step 2: the tables region is the arena's first block (runtime:tables at 0x81800000), and the bundled blocks
// follow it: adventure-autosave right behind it, cheats-menu 0x1000 after that.
const TABLES_BLOCK = /^\[mods\] mod RAM: 0x81800000 \+0x([0-9A-F]+) for runtime:tables \((\d+) table copies\)$/m;
const arenaAfterTables = (out) => {
  const m = out.match(TABLES_BLOCK);
  return m ? 0x81800000 + parseInt(m[1], 16) : 0x81800000;
};
const hex8 = (n) => `0x${n.toString(16).toUpperCase().padStart(8, '0')}`;
const CHEATS_BLOCK = { test: (out) => new RegExp(`^\\[mods\\] mod RAM: ${hex8(arenaAfterTables(out) + 0x1000)} \\+0x100 for cheats-menu \\(flags, selector table\\)$`, 'm').test(out) };
const SAVING_BLOCK = { test: (out) => new RegExp(`^\\[mods\\] mod RAM: ${hex8(arenaAfterTables(out))} \\+0x1000 for adventure-autosave \\("Saving" texture\\)$`, 'm').test(out) };
const ARENA_LO = /^\[runtime\] GameCube low memory: MEM1 24 MB, arena 0x8040E4A0 - 0x817F0000, /m;
const modramSummary = (out) => {
  const lines = [...out.matchAll(/^\[mods\] mod RAM test: staged dvd (\d+) \(0x([0-9A-F]+) bytes\), arq (\d+) \(0x[0-9A-F]+ bytes\), ai (\d+) \(0x[0-9A-F]+ bytes\); textures (\d+) moved \(0x([0-9A-F]+) bytes, (\d+) reused, (\d+) refreshed, (\d+) skipped\); (\d+) mismatch\(es\)$/gm)];
  const m = lines.at(-1);
  return m ? { line: m[0], dvd: +m[1], arq: +m[3], ai: +m[4], textures: +m[5], reused: +m[7], refreshed: +m[8], skipped: +m[9], mismatches: +m[10] } : null;
};
// The report's arena rows for the two bundled blocks (behind the tables region, whose own row leads).
const MODRAM_ROWS = (out) => [`| \`${hex8(arenaAfterTables(out))}\` | 0x1000 | \`adventure-autosave\` | "Saving" texture |`,
  `| \`${hex8(arenaAfterTables(out) + 0x1000)}\` | 0x100 | \`cheats-menu\` | flags, selector table |`];

gameTest('modram: OPGA_TEST_MODRAM=1 stages disc reads, ARQ, AI DMA and CMPR / C4 / C8 textures in mod RAM; the title matches a run without it; ArenaLo is vanilla', async () => {
  const p = [];
  const { userData } = makeGameRoot('modram', null, [], { skipLogos: true, skipMovie: true });
  const title = /quick start: logos skipped, opening movie skipped/;
  const shots = (prefix) => ({ prefix, times: [6, 9] });
  const common = (res, label) => {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the title did not start`);
    if (!MODRAM_LAYOUT.test(res.output)) p.push(`${label}: no mod RAM layout line with the 4096 trap words read back`);
    if (!TABLES_BLOCK.test(res.output)) p.push(`${label}: no "[mods] mod RAM: 0x81800000 +0x... for runtime:tables" line (the tables region)`);
    if (!CHEATS_BLOCK.test(res.output)) p.push(`${label}: no "[mods] mod RAM: ${hex8(arenaAfterTables(res.output) + 0x1000)} +0x100 for cheats-menu" line`);
    if (!SAVING_BLOCK.test(res.output)) p.push(`${label}: no "[mods] mod RAM: ${hex8(arenaAfterTables(res.output))} +0x1000 for adventure-autosave" line (the "Saving" texture block)`);
    if (!ARENA_LO.test(res.output)) p.push(`${label}: ArenaLo is not the vanilla 0x8040E4A0 (${res.output.match(/^\[runtime\] GameCube low memory: .*$/m)?.[0] ?? 'no low-memory line'})`);
    for (const row of MODRAM_ROWS(res.output)) if (!res.report.includes(`\n${row}\n`)) p.push(`${label}: the report has no mod RAM row ${row}`);
    if (/^\[mods\] mod RAM arena: .* asked for /m.test(res.output)) p.push(`${label}: an arena request failed`);
    // Without OPGA_TEST_THUNKS nobody takes a thunk (phase 3 step 2): the pool registers its entries, the report lists none.
    if (!THUNK_FROZEN(0).test(res.output)) p.push(`${label}: no "[thunks] frozen: 4096 entries ..., 0 taken" line`);
    if (/thunk test/.test(res.output) || res.report.includes("### Thunks")) p.push(`${label}: a thunk was taken without the test switch`);
  };

  const on = await runGameTwice(userData, { headless: false, until: title, shots: shots('modram_on_'), extraEnv: { OPGA_TEST_MODRAM: '1' } });
  common(on, 'test on');
  const summary = modramSummary(on.output);
  console.log(`      test on: ${summary?.line ?? 'no summary line'}`);
  if (!/^\[mods\] mod RAM test: on \(dvd 0x81[89A-F][0-9A-F]{5}, arq 0x81[89A-F][0-9A-F]{5}, ai 0x81[89A-F][0-9A-F]{5}, textures 0x81[89A-F][0-9A-F]{5}\)$/m.test(on.output)) p.push('test on: no "[mods] mod RAM test: on (...)" line with four arena blocks');
  if (!summary) p.push('test on: no "[mods] mod RAM test: staged ..." line');
  else {
    if (summary.mismatches !== 0 || /MISMATCH/.test(on.output)) p.push(`test on: ${summary.mismatches} mismatch(es)`);
    if (summary.dvd < 20) p.push(`test on: only ${summary.dvd} disc reads staged`);
    if (summary.arq < 100) p.push(`test on: only ${summary.arq} ARQ / AR transfers staged`);
    if (summary.ai < 100) p.push(`test on: only ${summary.ai} AI DMA blocks staged`);
    if (summary.textures < 10) p.push(`test on: only ${summary.textures} textures moved`);
  }
  const moved = on.output.match(/^\[mods\] mod RAM test: first texture \(format (\d+), (\d+)x(\d+), 0x[0-9A-F]+ bytes\) moved from 0x8[01][0-9A-F]{6} to (0x01[89A-F][0-9A-F]{5})$/m);
  if (!moved) p.push('test on: no "first texture ... moved ... to 0x018xxxxx" line (the physical window)');

  const off = await runGameTwice(userData, { headless: false, until: title, shots: shots('modram_off_') });
  common(off, 'test off');
  if (/mod RAM test/.test(off.output)) p.push('test off: a mod RAM test line');

  // The title with the copies in mod RAM is the title without them (mean difference per channel over the whole picture;
  // the texture cases' "no change" bound is 8).
  const pairs = on.captured.map((f) => [f, off.captured.find((g) => path.basename(g).replace('off', 'on') === path.basename(f))]).filter(([, g]) => g);
  if (!pairs.length) p.push('no pair of title screenshots');
  for (const [f, g] of pairs) {
    const all = boxDifference(f, g, [0, 0, 1, 1]), logo = boxDifference(f, g, [0.25, 0.05, 0.75, 0.5]);
    console.log(`      ${path.basename(f)} vs ${path.basename(g)}: whole picture ${all?.toFixed(2)}, logo area ${logo?.toFixed(2)} (mean difference per channel)`);
    if (all === null || all > 4) p.push(`${path.basename(f)}: the picture differs by ${all?.toFixed(2)} from the run without the test`);
    if (logo === null || logo > 8) p.push(`${path.basename(f)}: the logo area differs by ${logo?.toFixed(2)}`);
  }
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// The thunk pool (phase 3 step 2, runtime/include/mods/thunks.h): the game calls a thunk through its own function-pointer
// word. OPGA_TEST_THUNKS=1 takes thunk 0 at boot and stores it in the task-update hook word 0x80399570 at the first
// scene.change;
// Task::RunUpdates 80258F6C calls it (bctrl at 80258FDC, so LR 0x80258FE0) before each update node with r3 = the task.
const THUNK_TAKEN = /^\[mods\] thunk 0 0x81FFC000 for runtime:thunk-test \(task-update hook 0x80399570, game thread\)$/m;
const THUNK_FROZEN = (taken) => new RegExp(`^\\[thunks\\] frozen: 4096 entries at 0x81FFC000-0x81FFFFFF, ${taken} taken$`, 'm');
const THUNK_STORED = /^\[mods\] thunk test: task-update hook 0x80399570 = 0x81FFC000 \(was 0x00000000\) at scene.change \(result \d+\); thunk 0x81FFC004 taken after the boot; 4094 of 4096 thunks free$/m;
const thunkCall = (n) => new RegExp(`^\\[mods\\] thunk test: call ${n} of thunk 0x81FFC000 from the task-update hook: r3 0x([0-9A-F]{8}) r4 0x([0-9A-F]{8}) lr 0x([0-9A-F]{8})$`, 'm');
const THUNK_ROWS = ['| 0 | `0x81FFC000` | `runtime:thunk-test` | task-update hook 0x80399570 | game |',
  '| 1 | `0x81FFC004` | `runtime:thunk-test` | after the boot (report check) | game |'];

gameTest('modram-thunks: OPGA_TEST_THUNKS=1 puts a thunk in the task-update hook word 0x80399570; Task::RunUpdates calls it through its bctrl', async () => {
  const p = [];
  const { userData } = makeGameRoot('modram-thunks', null, [], { skipLogos: true, skipMovie: true });
  const res = await runGameTwice(userData, { headless: true, until: thunkCall(1000), afterMs: 1500, extraEnv: { OPGA_TEST_THUNKS: '1' } });
  gameCommon(res, p);
  if (!res.seen) p.push('the thunk was not called 1000 times');
  if (!THUNK_TAKEN.test(res.output)) p.push('no "[mods] thunk 0 0x81FFC000 for runtime:thunk-test" line');
  if (!THUNK_FROZEN(1).test(res.output)) p.push('no "[thunks] frozen: 4096 entries ..., 1 taken" line');
  const stored = res.output.match(/^\[mods\] thunk test: task-update hook .*$/m);
  if (!THUNK_STORED.test(res.output)) p.push(`the hook word was not set as expected (${stored?.[0] ?? 'no line'})`);
  const first = res.output.match(thunkCall(1));
  console.log(`      ${first?.[0] ?? 'no first call'}`);
  if (!first) p.push('no first call line');
  else {
    const task = parseInt(first[1], 16);
    if (task < 0x80000000 || task >= 0x81800000) p.push(`first call: r3 0x${first[1]} is not a task in MEM1`);
    if (first[3] !== '80258FE0') p.push(`first call: LR 0x${first[3]}, not 0x80258FE0 (after the bctrl at 80258FDC)`);
  }
  for (const row of THUNK_ROWS) if (!res.report.includes(`\n${row}\n`)) p.push(`the report has no thunk row ${row}`);
  if (!res.report.includes('\n| `runtime:thunk-test` | 2 |\n') || !res.report.includes('\n2 of 4096 thunks taken.\n')) p.push('the report has no thunk count per owner');
  if (/^\[mods\] thunk pool: .* asked for a thunk/m.test(res.output)) p.push('a thunk allocation failed');
  return [p, res];
});

// The adventure auto save with its "Saving" block in mod RAM: tools/adventure-save-check.mjs "credits" on a test root.
// The dev card is copied into the root (it is only read), so the quick start loads its save. OPGA_TEST_CREDITS=2 opens
// the credits in place of the first top menu and leaves an unlock notice in the record; a click skips the scroll, and the
// main menu after the credits runs the game's auto-save test, which the mod answers with the hidden card window and the
// "Saving" hint cut into its block. OPGA_TRACE_ADVENTURE_SAVE=1 counts the frames the hint was drawn. The save writes the
// root's copy of the card. (The "save" case's sea-map route needs a card without Luffy's adventure; the dev card has one.)
const SAVE_W = 1280, SAVE_H = 720;
const SAVE_ROUTE = ['20:MOUSE_LEFT:0.1', '23:MOUSE_LEFT:0.1', `23.3:MOVE_${Math.round(SAVE_W * 0.98)}_${Math.round(SAVE_H * 0.02)}:0.1`].join(';');
const SAVE_GCI = path.join('USA', 'Card A', 'AF-GOQE-ONE PIECE_GRAND ADVENTURE.gci');

gameTest('modram-autosave: the adventure auto save draws its "Saving" hint from its block in mod RAM and saves (adventure-save-check "credits" on a copy of the dev card)', async () => {
  const p = [];
  const devCard = path.join(DEV_USER_DATA, SAVE_GCI);
  if (!fs.existsSync(devCard)) return [[`no dev card at ${devCard} to copy (the route needs a save to load)`], null];
  const { userData } = makeGameRoot('modram-autosave', null, [], { skipLogos: true, skipMovie: true });
  fs.cpSync(path.join(DEV_USER_DATA, 'USA'), path.join(userData, 'USA'), { recursive: true });
  fs.writeFileSync(path.join(userData, 'Config.toml'),
    `# Written by tools/mods-check.mjs (modram-autosave)\n[paths]\ndvd_root = "${DISC.replaceAll('\\', '/')}"\nmods_root = "../mods"\n\n` +
    '[mods]\ndisabled = []\nenabled = []\n\n[mods.quick-start]\nauto_load_save = true\nskip_logos = true\nskip_opening_movie = true\n\n' +
    `[mods.adventure-autosave]\nadventure_auto_save = true\n\n[video]\nwindow_width = ${SAVE_W}\nwindow_height = ${SAVE_H}\nforce_aspect = false\n`);
  const card = path.join(userData, SAVE_GCI);
  const before = fs.readFileSync(card);
  const res = await runGameTwice(userData, { headless: false, until: /^\[opga\] credits: main menu$/m, afterMs: 1500, input: SAVE_ROUTE, pad: '',
    killMs: 50000, extraEnv: { OPGA_PAD_ISOLATE: '', OPGA_TEST_CREDITS: '2', OPGA_TEST_ADVENTURE_SAVE: '', OPGA_TRACE_ADVENTURE_SAVE: '1' } });
  gameCommon(res, p);
  if (!res.seen) p.push('the main menu after the credits was not reached');
  if (!SAVING_BLOCK.test(res.output)) p.push(`no "[mods] mod RAM: ${hex8(arenaAfterTables(res.output))} +0x1000 for adventure-autosave" line`);
  if (!ARENA_LO.test(res.output)) p.push('ArenaLo is not the vanilla 0x8040E4A0');
  const lines = res.output.split(/\r?\n/);
  let from = 0;
  for (const re of [/credits: started/, /adventure save: the credits are over/, /adventure save: "Saving" hint cut from message picture 45/,
    /adventure save: saved after the credits/, /credits: main menu/]) {
    const i = lines.findIndex((l, k) => k >= from && re.test(l));
    if (i < 0) p.push(`missing ${re}`);
    else from = i + 1;
  }
  if (/memory-card window shown/.test(res.output)) p.push('the memory-card window was shown');
  const frames = Math.max(0, ...[...res.output.matchAll(/ hint 1 frames (\d+)$/gm)].map((m) => +m[1]));
  if (frames < 30) p.push(`the "Saving" hint was drawn ${frames} frame(s) (want >= 30)`);
  const after = fs.existsSync(card) ? fs.readFileSync(card) : null;
  if (!after || after.equals(before)) p.push("the root's card was not written");
  console.log(`      "Saving" hint drawn ${frames} frames; ${lines.filter((l) => /adventure save: ("Saving" hint|saved after)/.test(l)).join(' | ') || 'no save lines'}`);
  return [p, res];
});

// ---- the Mods page (step 4) ----

// The page case's Config.toml: comments, an unknown id in [mods] disabled, the options and keys of other sections.
function pageConfig() {
  return '# Written by tools/mods-check.mjs (page)\n' +
    `[paths]\n# Where the disc is\ndvd_root = "${DISC.replaceAll('\\', '/')}"\nmods_root = "../mods"\n\n` +
    '[mods]\n# An id that names no bundled mod: the page keeps it\ndisabled = ["no-such-bundled-mod"]\n' +
    '# The user mods that are on\nenabled = ["page-first"]\n\n' +
    '[mods.quick-start]\nauto_load_save = false\nskip_logos = true\nskip_opening_movie = false\n\n' +
    '[mods.adventure-autosave]\nadventure_auto_save = false\n\n' +
    '[video]\nwindow_width = 1280\nwindow_height = 960\nshow_fps = false\n\n' +
    '[audio]\n# Half volume\nvolume = 0.5\n\n' +
    '[controller]\nrumble = false\n';
}

// The clicks: F10, Mods, enable page-second, Up, broken-mod (disabled), credits-skip off, skip_logos off, F10.
function pageScript() {
  const steps = [];
  let now = 3;
  const add = (what, seconds, gap) => { steps.push(`${now}:${what}:${seconds}`); now = Math.round((now + seconds + gap) * 100) / 100; };
  const click = (item) => add(`CLICK_${item}`, 0.3, 0.15);
  add('KEY_F10', 0.08, 0.3);
  click('menu.mods');
  click('mods.user.page-second.enabled');
  click('mods.user.page-second.up');
  click('mods.user.broken-mod.enabled');
  click('mods.bundled.credits-skip');
  click('mods.bundled.quick-start.skip_logos');
  add('KEY_F10', 0.08, 0.2);
  return steps.join(';');
}

// The lines of Config.toml the page changes; every other line must stay as written.
const PAGE_CHANGED = /^(enabled|disabled|skip_logos) = /;

// The body of [name] in a TOML text (up to the next table header).
function tomlSection(text, name) {
  let inside = false;
  const body = [];
  for (const line of text.split('\n')) {
    if (line.startsWith('[')) inside = line.trim() === `[${name}]`;
    else if (inside) body.push(line);
  }
  return body.join('\n');
}

gameTest('page: F10 > Mods enables a new mod, moves it up, turns a bundled mod and an option off; the next start loads that order', async () => {
  const p = [];
  const { root, userData, mods } = makeGameRoot('page', 'page', [], { skipLogos: true, skipMovie: false });
  fs.cpSync(path.join(FIXTURES, 'bad-manifest'), mods, { recursive: true });
  const configPath = path.join(userData, 'Config.toml');
  const before = pageConfig();
  let res = null;
  for (let attempt = 0; attempt < 2 && !(res && res.seen && /^\[mods\] Mods page: /m.test(res.output)); ++attempt) {
    if (attempt) console.log(`      the script did not run through in ${res.seconds.toFixed(1)} s; once more`);
    fs.writeFileSync(configPath, before);
    res = await runGame(userData, { headless: true, until: /PAD: input script finished/, afterMs: 2000, input: pageScript() });
  }
  gameCommon(res, p);
  if (!res.seen) p.push('the input script did not finish');
  for (const missing of res.output.match(/PAD: input script: no item .*$/gm) ?? []) p.push(missing.replace(/^PAD: /, ''));
  const writes = res.output.match(/^\[mods\] Mods page: .*$/gm) ?? [];
  console.log(`      ${writes.length} page writes: ${writes.map((l) => l.replace('[mods] Mods page: ', '')).join('; ') || 'none'}`);
  const after = fs.readFileSync(configPath, 'utf8').replace(/\r\n/g, '\n');
  fs.writeFileSync(path.join(root, 'Config.after.toml'), after);
  const value = (name, key) => (tomlSection(after, name).match(new RegExp(`^${key} = (.*)$`, 'm')) ?? [])[1];
  const expect = (name, key, want) => {
    const got = value(name, key);
    if (got !== want) p.push(`[${name}] ${key} is ${got ?? 'missing'}, expected ${want}`);
  };
  expect('mods', 'enabled', '["page-second", "page-first"]');
  expect('mods', 'disabled', '["no-such-bundled-mod", "credits-skip"]');
  expect('mods.quick-start', 'skip_logos', 'false');
  const kept = after.split('\n');
  for (const line of before.split('\n')) {
    if (!line.trim() || PAGE_CHANGED.test(line)) continue;
    if (!kept.includes(line)) p.push(`Config.toml lost the line "${line}"`);
  }
  console.log(`      Config.toml: enabled = ${value('mods', 'enabled')}, disabled = ${value('mods', 'disabled')}, ` +
    `skip_logos = ${value('mods.quick-start', 'skip_logos')}`);

  const next = run(userData);
  common(next, 0, p);
  const order = [...next.report.matchAll(/^\d+\. `([a-z0-9-]+)` /gm)].map((m) => m[1]);
  if (JSON.stringify(order) !== JSON.stringify(['page-second', 'page-first'])) {
    p.push(`the next start's load order is ${order.join(', ') || 'empty'}, expected page-second, page-first`);
  }
  if (!/\| `credits-skip` \| [^|]+ \| off \|/.test(next.report)) p.push('the next start does not list credits-skip off');
  expectRow(next.report, 'broken-mod', 'error', p);
  console.log(`      next start: load order ${order.join(', ') || 'empty'}`);
  return [p, { ...res, seconds: res.seconds + next.seconds }];
}, true);

// ---- user mod options on the Mods page (phase 3 step 6) ----

// The options case's Config.toml: opts-mod on, one of its options set by hand, comments and other sections.
function optionsConfig() {
  return '# Written by tools/mods-check.mjs (options)\n' +
    `[paths]\ndvd_root = "${DISC.replaceAll('\\', '/')}"\nmods_root = "../mods"\n\n` +
    '[mods]\ndisabled = []\nenabled = ["opts-mod"]\n\n' +
    '[mods.quick-start]\nauto_load_save = false\nskip_logos = true\nskip_opening_movie = true\n\n' +
    '[mods.opts-mod]\n# Set by hand\nlevel = 5\n\n' +
    '[video]\nwindow_width = 1280\nwindow_height = 960\n';
}

// The clicks: F10, Mods, opts-mod's "Fast menus" checkbox (false to true), its "Mode" combo and the "Hard" entry, F10.
function optionsScript() {
  const steps = [];
  let now = 3;
  const add = (what, seconds, gap) => { steps.push(`${now}:${what}:${seconds}`); now = Math.round((now + seconds + gap) * 100) / 100; };
  const click = (item) => add(`CLICK_${item}`, 0.3, 0.15);
  add('KEY_F10', 0.08, 0.3);
  click('menu.mods');
  click('mods.user.opts-mod.option.fast');
  click('mods.user.opts-mod.option.mode');
  click('mods.user.opts-mod.option.mode.hard');
  add('KEY_F10', 0.08, 0.2);
  return steps.join(';');
}

gameTest('options: F10 > Mods toggles a user mod\'s bool and picks a choice; Config.toml [mods.opts-mod] holds them and nothing else changed; the next start reports them', async () => {
  const p = [];
  const { root, userData } = makeGameRoot('options', 'options', ['opts-mod'], { skipLogos: true, skipMovie: true });
  const configPath = path.join(userData, 'Config.toml');
  const before = optionsConfig();
  let res = null;
  for (let attempt = 0; attempt < 2 && !(res && res.seen && /^\[mods\] Mods page: \[mods\.opts-mod\] mode/m.test(res.output)); ++attempt) {
    if (attempt) console.log(`      the script did not run through in ${res.seconds.toFixed(1)} s; once more`);
    fs.writeFileSync(configPath, before);
    res = await runGame(userData, { headless: true, until: /PAD: input script finished/, afterMs: 2000, input: optionsScript() });
  }
  gameCommon(res, p);
  if (!res.seen) p.push('the input script did not finish');
  for (const missing of res.output.match(/PAD: input script: no item .*$/gm) ?? []) p.push(missing.replace(/^PAD: /, ''));
  const writes = res.output.match(/^\[mods\] Mods page: .*$/gm) ?? [];
  console.log(`      ${writes.length} page writes: ${writes.map((l) => l.replace('[mods] Mods page: ', '')).join('; ') || 'none'}`);
  const wantWrites = ['[mods] Mods page: [mods.opts-mod] fast = true', '[mods] Mods page: [mods.opts-mod] mode = "hard"'];
  if (JSON.stringify(writes) !== JSON.stringify(wantWrites)) p.push(`the page wrote ${JSON.stringify(writes)}, expected ${JSON.stringify(wantWrites)}`);
  // The options of the start, in the report the game run wrote: level from Config.toml, the rest defaults.
  expectOptions(res.report, 'opts-mod', {
    fast: ['bool', 'false', 'default'], level: ['int', '5', 'config'], mode: ['choice', '"easy"', 'default'],
    title: ['string', '"Straw Hat"', 'default'],
  }, p);

  const after = fs.readFileSync(configPath, 'utf8').replace(/\r\n/g, '\n');
  fs.writeFileSync(path.join(root, 'Config.after.toml'), after);
  const body = tomlSection(after, 'mods.opts-mod').split('\n').filter((l) => l.trim() && !l.startsWith('#'));
  if (JSON.stringify(body) !== JSON.stringify(['level = 5', 'fast = true', 'mode = "hard"'])) {
    p.push(`[mods.opts-mod] holds ${JSON.stringify(body)}, expected level = 5, fast = true, mode = "hard"`);
  }
  const beforeLines = before.split('\n').filter((l) => l.trim());
  const afterLines = after.split('\n').filter((l) => l.trim());
  for (const line of beforeLines) if (!afterLines.includes(line)) p.push(`Config.toml lost the line "${line}"`);
  const added = afterLines.filter((l) => !beforeLines.includes(l));
  if (JSON.stringify(added) !== JSON.stringify(['fast = true', 'mode = "hard"'])) p.push(`Config.toml gained ${JSON.stringify(added)}, expected fast = true and mode = "hard" only`);
  console.log(`      [mods.opts-mod]: ${body.join(', ')}`);

  const next = run(userData);
  common(next, 0, p);
  expectRow(next.report, 'opts-mod', 'on', p);
  expectOptions(next.report, 'opts-mod', {
    fast: ['bool', 'true', 'config'], level: ['int', '5', 'config'], mode: ['choice', '"hard"', 'config'],
    title: ['string', '"Straw Hat"', 'default'],
  }, p);
  if (/^- \*\*(warning|error)\*\* `opts-mod`/m.test(next.report)) p.push('the next start reports a warning or an error for opts-mod');
  const rows = optionRows(next.report, 'opts-mod');
  console.log(`      next start: ${Object.entries(rows).map(([k, [, v, s]]) => `${k} = ${v} (${s})`).join(', ')}`);
  return [p, { ...res, seconds: res.seconds + next.seconds }];
}, true);

// ---- run ----

// The game run (in `all` and `game`): the good fixture's VM is made at the boot and the game reaches the title.
gameTest('scripts-title: script-good loads at the boot; the game reaches the title with the VM alive', async () => {
  const p = [];
  const { userData } = makeGameRoot('scripts-title', 'scripts-good', ['script-good'], { skipLogos: true, skipMovie: true });
  const res = await runGameTwice(userData, { headless: true, until: titleReached(false), afterMs: 2000 });
  gameCommon(res, p);
  if (!res.seen) p.push('the title was not reached');
  if (!/^\[mod:script-good\] script-good loaded: Hello, Luffy, 42$/m.test(res.output)) p.push('no print line of the script');
  const load = res.output.match(/^\[scripts\] script-good: scripts\/main\.luau loaded \(3 modules, \d+ KiB\) in [\d.]+ ms$/m);
  if (!load) p.push('no load line');
  if (/^\[scripts\] .*scripts stopped/m.test(res.output)) p.push('a VM stopped');
  const row = scriptRow(res.report, 'script-good');
  if (!row || row[5] !== 'running') p.push('the report has no running Scripts row');
  console.log(`      ${load ? load[0] : 'no load line'}; title ${res.seen ? 'reached' : 'not reached'}`);
  return [p, res];
});

// Phase 3 step 5: the script API core in the game. The four fixtures of runtime/tests/mods/scripts-api on a fresh card,
// logos and movie skipped, headless, to the title and on for a few seconds; F10 > Mods turns script-options' "fast" on
// during the run (OPGA_INPUT_SCRIPT, as the options case).
function scriptsApiInput() {
  const steps = [];
  let now = 3;
  const add = (what, seconds, gap) => { steps.push(`${now}:${what}:${seconds}`); now = Math.round((now + seconds + gap) * 100) / 100; };
  add('KEY_F10', 0.08, 0.3);
  add('CLICK_menu.mods', 0.3, 0.15);
  add('CLICK_mods.user.script-options.option.fast', 0.3, 0.15);
  add('KEY_F10', 0.08, 0.2);
  return steps.join(';');
}

gameTest('scripts-api: opga.log, scene.change, frame and opga.options in the game; a broken and a slow handler stop only their mod', async () => {
  const p = [];
  const ids = ['script-scenes', 'script-broken', 'script-slow', 'script-options'];
  const { userData } = makeGameRoot('scripts-api', 'scripts-api', ids, { skipLogos: true, skipMovie: true });
  const title = titleReached(false);
  const until = (out) => title(out) && /PAD: input script finished/.test(out) && /^\[mod:script-scenes\] frame 1200$/m.test(out);
  until.description = 'the title, the input script and 1200 frames of script-scenes';
  const res = await runGameTwice(userData, { headless: true, until, afterMs: 1500, input: scriptsApiInput(), killMs: 60000 });
  gameCommon(res, p);
  if (!res.seen) p.push(`did not reach ${until.description}`);
  for (const missing of res.output.match(/PAD: input script: no item .*$/gm) ?? []) p.push(missing.replace(/^PAD: /, ''));
  const lines = res.output.split(/\r?\n/);
  const at = (re) => lines.findIndex((l) => re.test(l));

  // script-scenes: its load line, the action queued at load, then scene changes and frames in order.
  const loadAt = at(/^\[mod:script-scenes\] loaded: api 1\.0, scene\.change true, frame true, battle\.hit_result false$/);
  if (loadAt < 0) p.push('no load line of script-scenes');
  if (at(/^\[mod:script-scenes\] action ping 'load' queued in frame 0, ran in frame 1$/) < 0) p.push('the ping queued at load did not run at frame 1');
  const changes = lines.map((l) => l.match(/^\[mod:script-scenes\] scene\.change (\d+): from (\S+|\(\d+, \d+, \d+\)) to (\(\d+, \d+, \d+\)), branch 0x([0-9A-F]{2}), result (\d+)$/)).filter(Boolean);
  if (changes.length < 1) p.push('no scene.change line');
  changes.forEach((m, i) => {
    if (Number(m[1]) !== i + 1) p.push(`scene.change line ${i + 1} is numbered ${m[1]}`);
    if (i === 0 && m[2] !== '?') p.push(`the first scene.change has from ${m[2]}`);
    if (i > 0 && m[2] !== changes[i - 1][3]) p.push(`scene.change ${i + 1} from ${m[2]} is not the last to ${changes[i - 1][3]}`);
  });
  if (changes.length && loadAt > lines.indexOf(changes[0].input)) p.push('a scene.change line before the load line');
  if (at(/^\[mod:script-scenes\] error: frame count/) >= 0) p.push('script-scenes counted another number of frames than the point');
  // Once per frame: script-scenes' count against the GXCopyDisp count of the status lines (one copy per loop pass).
  let lastFrame = null;
  const samples = [];
  for (const l of lines) {
    const f = l.match(/^\[mod:script-scenes\] frame (\d+)$/);
    if (f) lastFrame = Number(f[1]);
    const s = l.match(/^\[opga\] status t=\d+s copies=(\d+) /);
    if (s && lastFrame !== null) samples.push([lastFrame, Number(s[1])]);
  }
  let ratio = null;
  if (samples.length >= 2) {
    const [f0, c0] = samples[0], [f1, c1] = samples[samples.length - 1];
    ratio = (f1 - f0) / Math.max(1, c1 - c0);
    if (f1 - f0 < 600 || ratio < 0.85 || ratio > 1.15) p.push(`frames ${f0}..${f1} against copies ${c0}..${c1}: ratio ${ratio.toFixed(3)}`);
  } else p.push('too few status lines with a frame count');

  // script-broken: three calls, the error with its traceback, then silence; the report says so.
  const brokenStop = at(/^\[scripts\] script-broken: scripts stopped: scripts\/main\.luau:9: attempt to index nil with 'field'$/);
  if (brokenStop < 0) p.push('script-broken did not stop at its third frame call');
  if (at(/^\[mod:script-broken\] frame call 3$/) < 0) p.push('no third frame call of script-broken');
  if (at(/^\[mod:script-broken\] frame call 4$/) >= 0) p.push('script-broken ran after its error');
  if (brokenStop >= 0 && !/^\[scripts\]     /.test(lines[brokenStop + 1] ?? '')) p.push('no traceback after the stop of script-broken');
  if (!/^- \*\*error\*\* `script-broken`: scripts stopped: scripts\/main\.luau:9: attempt to index nil with 'field'/m.test(res.report)) p.push('no report error for script-broken');
  const brokenRow = scriptRow(res.report, 'script-broken');
  if (!brokenRow || brokenRow[5] !== 'stopped') p.push('the Scripts row of script-broken is not stopped');
  const laterFrame = lines.findIndex((l, i) => i > brokenStop && /^\[mod:script-scenes\] frame \d+$/.test(l));
  if (brokenStop >= 0 && laterFrame < 0) p.push('script-scenes stopped logging after script-broken stopped');

  // script-slow: frame 30 busy-loops and is stopped at the per-call limit, through its own pcall.
  if (at(/^\[mod:script-slow\] frame 30: busy$/) < 0) p.push('script-slow did not start its loop');
  if (at(/^\[scripts\] script-slow: scripts stopped: scripts\/main\.luau:\d+: frame ran longer than 100 ms \(the per-call limit\)$/) < 0) p.push('script-slow was not stopped at the per-call limit');
  if (at(/^\[mod:script-slow\] error: still running/) >= 0) p.push('script-slow ran on after the limit');
  const slowRow = scriptRow(res.report, 'script-slow');
  if (!slowRow || slowRow[5] !== 'stopped') p.push('the Scripts row of script-slow is not stopped');

  // script-options: the value at load, the page's write, the change seen at the next frame and at a scene.change.
  const optLoad = at(/^\[mod:script-options\] options at load: fast=false level=3 mode=easy missing=nil$/);
  const pageWrite = at(/^\[mods\] Mods page: \[mods\.script-options\] fast = true$/);
  const optChanged = at(/^\[mod:script-options\] options changed at frame \d+: fast=true level=3 mode=easy missing=nil$/);
  if (optLoad < 0) p.push('no options line at load');
  if (pageWrite < 0) p.push('the page did not write fast = true');
  if (optChanged < 0) p.push('script-options did not see the change');
  if (at(/^\[mod:script-options\] options at scene\.change: fast=(true|false) level=3 mode=easy missing=nil$/) < 0) p.push('no options line at a scene.change');
  for (const id of ['script-scenes', 'script-options']) {
    const row = scriptRow(res.report, id);
    if (!row || row[5] !== 'running') p.push(`the Scripts row of ${id} is not running`);
  }
  const fiber = res.output.match(/^\[scripts\] first frame point: (.*), (\d+) KiB of host stack left \(a call keeps 256 KiB in reserve\)$/m);
  if (!fiber || fiber[1] !== 'on the game fiber') p.push(`the first frame point: ${fiber ? fiber[1] : 'no line'}`);
  const stacks = [...res.output.matchAll(/^\[scripts\] (\S+): first (\S+) call: (\d+) KiB of host stack left$/gm)].map((m) => `${m[1]} ${m[2]} ${m[3]} KiB`);
  console.log(`      ${changes.length} scene changes (${changes.map((m) => `${m[2]}->${m[3]}`).join(', ')}); frames/copies ${ratio?.toFixed(3) ?? '-'}; ` +
    `first frame point ${fiber ? `${fiber[2]} KiB of host stack` : '-'}; first calls: ${stacks.join(', ') || 'none'}`);
  return [p, res];
});

// ---- menu lists for scripts (phase 3 step 7) ----

// The route of the hidden case (hiddenRoute): DOWNs on the main menu, A on slot 1 (Grand Battle), DOWNs in its list,
// B back. With the scripts the main menu has four entries (five DOWNs end on slot 1), without them five (six DOWNs).
gameTest('scripts-menu: a script moves Options above Treasure and removes Card Collection, an add is refused, a list left empty stays the game\'s; off: vanilla', async () => {
  const p = [];
  const { userData } = makeGameRoot('scripts-menu', 'scripts-menu', SCRIPTS_MENU_IDS, { skipLogos: true, skipMovie: true });
  const menuUp = /^\[mods\] menu probe menu\.top slot 0 /m;
  const shots = (prefix) => ({ prefix, times: [2.5, 14, 27] });
  const env = { OPGA_TEST_MENU_PROBE: '1' };
  const want = `+0x15D8 ${RECORD_TOP} +0x1600 ${RECORD_BATTLE}`;
  const TOP_IDS = ['grand_adventure', 'grand_battle', 'treasure', 'card_collection', 'options'];
  const BATTLE_IDS = ['versus', 'arena', 'tournament', 'training', 'records', 'special_game'];
  const name = (r) => r.id.replace(/^(top|grand_battle)\./, '');
  const walk = (rows) => rows.map((r) => `${r.slot}:${name(r)}`).join(' ');
  const expectRows = (rows, list, label) => {
    const badRecord = rows.filter((r) => r.record !== want);
    if (!rows.length || badRecord.length) p.push(`${label}: record +0x15D8 / +0x1600 is not the fresh card's (${badRecord[0]?.record ?? 'no probe line'})`);
    const badHelp = rows.filter((r) => r.help !== list.indexOf(name(r)) + 1);
    if (badHelp.length) p.push(`${label}: slot ${badHelp[0].slot} (${badHelp[0].id}) has help word ${badHelp[0].help}`);
  };
  const BATTLE_WALK = '0:versus 1:arena 2:tournament 3:training 4:records 5:special_game';

  const on = await runGameTwice(userData, { headless: false, until: menuUp, shots: shots('scripts_menu_on_'), pad: hiddenRoute(5, 5), killMs: 75000, extraEnv: env });
  gameCommon(on, p);
  if (!on.seen) p.push('mods on: the main menu never took input');
  const onTop = probeRows(on.output, 'menu.top'), onBattle = probeRows(on.output, 'menu.grand_battle');
  console.log(`      mods on: main menu ${walk(onTop)} | Grand Battle ${walk(onBattle)}`);
  if (walk(onTop) !== '0:grand_adventure 1:grand_battle 2:options 3:treasure 0:grand_adventure 1:grand_battle 1:grand_battle') p.push(`mods on: the main menu cursor went ${walk(onTop)}`);
  if (onTop.some((r) => r.id === 'top.card_collection' || r.state === 0)) p.push('mods on: the cursor stood on the removed entry');
  if (walk(onBattle) !== BATTLE_WALK) p.push(`mods on: the Grand Battle cursor went ${walk(onBattle)} (the game's list was expected)`);
  expectRows(onTop, TOP_IDS, 'mods on, main menu');
  expectRows(onBattle, BATTLE_IDS, 'mods on, Grand Battle');
  const lines = on.output.split(/\r?\n/);
  const refusal = "adding entries comes with mod screens; scripts may remove and move the game's entries";
  const gbIds = BATTLE_IDS.map((id) => `grand_battle.${id}`).join(',');
  const warning = "menu.grand_battle: its subscribers (script-menu-add, script-menu-hide-all) left no entry to show; the list needs one, so the game's list is kept";
  for (const line of ['[mods] menu.top: 4 of 5 entries shown (hidden: top.card_collection)',
    '[mod:script-menu-order] menu.top: top.grand_adventure,top.grand_battle,top.treasure,top.card_collection,top.options -> top.grand_adventure,top.grand_battle,top.options,top.treasure (moved true, removed true)',
    `[scripts] script-menu-add: menu.top: adding 'script-menu-add:gallery' refused: ${refusal}`,
    '[mod:script-menu-add] menu.top: add returned false, the list is top.grand_adventure,top.grand_battle,top.options,top.treasure',
    `[mod:script-menu-add] still running: menu.grand_battle is ${gbIds}`,
    '[mod:script-menu-hide-all] menu.grand_battle: removed 6 entries, 0 left',
    `[mods] warning: ${warning}`]) {
    if (!lines.includes(line)) p.push(`mods on: no "${line}"`);
  }
  const modes = [...on.output.matchAll(/^\[mod:script-menu-add\] menu\.top\.mode: the top menu opens in mode (\d+)$/gm)].map((m) => Number(m[1]));
  if (!modes.length) p.push('mods on: script-menu-add never saw menu.top.mode');
  if (/^\[mods\] menu\.grand_battle: /m.test(on.output)) p.push('mods on: the Grand Battle list was arranged');
  if (!on.report.includes(`\n- **warning**: ${warning}\n`)) p.push('mods on: the report has no warning for the Grand Battle list');
  expectMenuScriptRows(on.report, p, 'mods on: ');
  if (/scripts stopped/.test(on.report)) p.push('mods on: a script stopped');

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const off = await runGameTwice(userData, { headless: false, until: menuUp, shots: shots('scripts_menu_off_'), pad: hiddenRoute(6, 5), killMs: 75000, extraEnv: env });
  gameCommon(off, p);
  if (!off.seen) p.push('mods off: the main menu never took input');
  const offTop = probeRows(off.output, 'menu.top'), offBattle = probeRows(off.output, 'menu.grand_battle');
  console.log(`      mods off: main menu ${walk(offTop)} | Grand Battle ${walk(offBattle)}`);
  if (walk(offTop) !== '0:grand_adventure 1:grand_battle 2:treasure 3:card_collection 4:options 0:grand_adventure 1:grand_battle 1:grand_battle') p.push(`mods off: the main menu cursor went ${walk(offTop)}`);
  if (walk(offBattle) !== BATTLE_WALK) p.push(`mods off: the Grand Battle cursor went ${walk(offBattle)}`);
  expectRows(offTop, TOP_IDS, 'mods off, main menu');
  expectRows(offBattle, BATTLE_IDS, 'mods off, Grand Battle');
  if (/^\[mods\] menu\.(top|grand_battle): /m.test(off.output)) p.push('mods off: a list was arranged');
  if (/^\[mod:script-menu-/m.test(off.output) || /\[mods\] warning: menu\./.test(off.output)) p.push('mods off: a menu script ran or warned');

  // The main menu with the cursor on slot 0: slots 2 and 3 (Options and Treasure with the scripts, Treasure and Card
  // Collection without) and the bottom slot (empty, Options) differ, the first two slots do not.
  const pair = (t) => [on.captured.find((f) => f.endsWith(`scripts_menu_on_${t}.png`)), off.captured.find((f) => f.endsWith(`scripts_menu_off_${t}.png`))];
  const [mainOn, mainOff] = pair(2.5);
  if (!mainOn || !mainOff) p.push('no pair of main menu screenshots');
  else {
    const middle = boxDifference(mainOn, mainOff, SCRIPTS_MENU_MIDDLE_SLOTS), bottom = boxDifference(mainOn, mainOff, HIDDEN_BOTTOM_SLOT);
    const top = boxDifference(mainOn, mainOff, HIDDEN_TOP_SLOTS);
    console.log(`      main menu: slots 2-3 ${middle?.toFixed(1)}, bottom slot ${bottom?.toFixed(1)}, first slots ${top?.toFixed(1)} (mean difference per channel)`);
    if (middle === null || middle < 12) p.push(`main menu: slots 2-3 differ by only ${middle?.toFixed(1)} from the run without the mods`);
    if (bottom === null || bottom < 12) p.push(`main menu: the bottom slot differs by only ${bottom?.toFixed(1)}`);
    if (top === null || top > 8) p.push(`main menu: the first slots differ by ${top?.toFixed(1)}`);
  }
  console.log(`      menu.top.mode seen by script-menu-add: ${modes.join(', ') || 'none'}`);
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});
// The labels of slots 2 and 3 on the main menu screenshot (fractions of the window), between HIDDEN_TOP_SLOTS and
// HIDDEN_BOTTOM_SLOT.
const SCRIPTS_MENU_MIDDLE_SLOTS = [0.02, 0.42, 0.45, 0.7];

// ---- phase 3 step 8: a battle route and the battle, AI level and stage music points ----

// The Versus route of tools/m9-check.mjs "battle" (and cheats-check's ROUTE) on a fresh test card, with the bundled
// quick-start off (in [mods] disabled), so the logos, the opening movie and the title run as in m9-check's dev setup:
// the card question (LEFT, A), START / A / START through the logos, the movie and the title, the main menu's Grand
// Battle, Versus > Single Player, # of Wins 1, Time Limit 60, Proceed!, Luffy against the CPU's pick, random stage. The
// fight starts at about 122 s; player 1 stands still and the CPU attacks until the round ends (KO or time up), then the
// game goes back to the character select (Battle::SetBattleOver from BattleJob::Update). Times count from the game's
// first PADRead.
const BATTLE_ROUTE = ['8:LEFT:0.2', '9:A:0.2', '16:START:0.2', '20:A:0.2', '30:START:0.2', '34:A:0.2', '44:START:0.2',
  '47:DOWN:0.15', '48:A:0.2',                                                       // main menu -> Grand Battle
  '52:A:0.2', '55:DOWN:0.15', '56:A:0.2',                                            // Versus -> Single Player
  '60:DOWN:0.15', '61.5:DOWN:0.15', '63:A:0.15', '64.5:DOWN:0.15', '66:A:0.15',      // # of Wins -> 1
  '67.5:DOWN:0.15', '69:A:0.15', '70.5:DOWN:0.15', '72:A:0.15',                      // Time Limit -> 60
  '73.5:UP:0.15', '75:UP:0.15', '76.5:UP:0.15', '78:A:0.2',                          // Proceed!
  '82:A:0.2', '86:A:0.2', '90:A:0.2', '94:A:0.2', '98:START:0.2', '102:A:0.2',       // fighters, supports
  '106:A:0.2', '110:A:0.2', '114:A:0.2'].join(';');                                  // stage (random), go

function writeBattleConfig(userData, enabled) {
  fs.writeFileSync(path.join(userData, 'Config.toml'),
    `# Written by tools/mods-check.mjs (the battle route: quick-start off)\n[paths]\ndvd_root = "${DISC.replaceAll('\\', '/')}"\nmods_root = "../mods"\n\n` +
    `[mods]\ndisabled = ["quick-start"]\nenabled = [${enabled.map((id) => JSON.stringify(id)).join(', ')}]\n\n` +
    '[video]\nwindow_width = 1280\nwindow_height = 960\n');
}

// The direct test entry (docs/test-entry.md, mods/test_entry.h) in place of the pad route: the bundled quick start
// writes the fresh card's save (no card question; logos and movie skipped), OPGA_TEST_ENTER turns the autoload's end
// into the scene of the case through the game's scene router (versus: the route's settings, Luffy against the CPU's
// Crocodile at CPU level 1, one win, 60 s, random stage), and pad presses written "+seconds" count from the moment the
// scene is up (versus: the round runs). DIRECT_VERSUS also knocks player 2 out through CharaParam::ChangeHp after five
// hits on player 1 (or 3000 fight frames), so battle.ko and battle.end fire as after a lethal hit.
const DIRECT_VERSUS = { OPGA_TEST_ENTER: 'versus', OPGA_TEST_FORCE: 'ko:p2@p1hits=5;ko:p2@frames=3000' };
function writeDirectConfig(userData, enabled) {
  fs.writeFileSync(path.join(userData, 'Config.toml'),
    `# Written by tools/mods-check.mjs (direct test entry: quick start on, a new save)\n[paths]\ndvd_root = "${DISC.replaceAll('\\', '/')}"\nmods_root = "../mods"\n\n` +
    `[mods]\ndisabled = []\nenabled = [${enabled.map((id) => JSON.stringify(id)).join(', ')}]\n\n` +
    '[mods.quick-start]\nauto_load_save = true\nskip_logos = true\nskip_opening_movie = true\n\n[video]\nwindow_width = 1280\nwindow_height = 960\n');
}

// The probe's lines (OPGA_TEST_BATTLE_PROBE, mods/points/battle.h) and the game's own.
const probeDamage = (out) => [...out.matchAll(/^\[mods\] battle probe damage P(\d) amount (-?\d+) applied (-?\d+) hp_taken (-?\d+)\/(-?\d+)$/gm)]
  .map((m) => ({ player: Number(m[1]), amount: Number(m[2]), applied: Number(m[3]), taken: Number(m[4]), max: Number(m[5]) }));
const probeEvents = (out, name) => [...out.matchAll(new RegExp(`^\\[mods\\] battle probe ${name.replace('.', '\\.')} (.*)$`, 'gm'))].map((m) => m[1]);
const cpuLevels = (out) => [...out.matchAll(/^\[AI\] P(\d) cpu level (\d+)/gm)].map((m) => `P${m[1]} ${m[2]}`);
const streamSlots = (out) => [...out.matchAll(/^\[audio\] AX\(GC\): voice pb 0x[0-9A-F]+ -> music \(stream: slot (\d+) file (0x[0-9A-F]+)\)$/gm)]
  .map((m) => ({ slot: Number(m[1]), file: m[2] }));
const BATTLE_OVER = /^\[mods\] battle probe battle\.end /m;

gameTest('battle: battle-script halves P1\'s damage, sets the CPU level to 3 and plays bgm_tours; battle events once each; off: vanilla', async () => {
  const p = [];
  const { userData } = makeGameRoot('battle', 'battle-script', ['battle-script'], { skipLogos: false, skipMovie: false });
  writeDirectConfig(userData, ['battle-script']);
  const env = { OPGA_TEST_BATTLE_PROBE: '1', OPGA_TRACE_BATTLE: '1', OPGA_TRACE_AI: '1', ...DIRECT_VERSUS };
  const options = { headless: true, until: BATTLE_OVER, afterMs: 3000, pad: '', killMs: 120000, extraEnv: env };
  const lines = (out) => out.split(/\r?\n/);

  // A battle summary of one run.
  const summarize = (label, res) => {
    const start = probeEvents(res.output, 'battle.start'), rounds = probeEvents(res.output, 'battle.round_start');
    const kos = probeEvents(res.output, 'battle.ko'), ends = probeEvents(res.output, 'battle.end');
    const damage = probeDamage(res.output).filter((d) => d.player === 1 && d.amount < 0);
    const levels = cpuLevels(res.output), slots = streamSlots(res.output);
    const traces = [...res.output.matchAll(/^\[opga\] battle t=(\d+)s retraces=\d+ start=([\d.-]+) remaining=([\d.-]+)/gm)];
    const firstTrace = traces.find((m) => Number(m[2]) > 0);
    console.log(`      ${label}: start ${start.join(' / ') || '-'}; rounds ${rounds.join(' / ') || '-'}; ko ${kos.join(' / ') || '-'}; end ${ends.join(' / ') || '-'}`);
    console.log(`      ${label}: ${damage.length} hits on P1, amounts ${damage.slice(0, 8).map((d) => `${d.amount}->${d.applied}`).join(' ')}, ` +
      `last hp taken ${damage.at(-1)?.taken ?? '-'}/${damage.at(-1)?.max ?? '-'}; cpu ${levels.join(', ') || '-'}; ` +
      `music ${slots.map((s) => `slot ${s.slot} ${s.file}`).join(', ') || '-'}; fight from ${firstTrace ? `${firstTrace[1]} s` : '-'}; ${res.seconds.toFixed(1)} s`);
    return { start, rounds, kos, ends, damage, levels, slots };
  };
  const once = (label, s) => {
    if (s.start.length !== 1) p.push(`${label}: battle.start fired ${s.start.length} times`);
    if (s.rounds.length < 1) p.push(`${label}: no battle.round_start`);
    if (s.kos.length > s.rounds.length) p.push(`${label}: ${s.kos.length} battle.ko for ${s.rounds.length} rounds`);
    if (s.ends.length !== 1) p.push(`${label}: battle.end fired ${s.ends.length} times`);
    if (s.rounds.length && !/^round 0 /.test(s.rounds[0])) p.push(`${label}: the first round is ${s.rounds[0]}`);
    if (s.ends.length && !/^reason finished /.test(s.ends[0])) p.push(`${label}: battle.end ${s.ends[0]}`);
  };

  const on = await runGameTwice(userData, options);
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: the battle did not end (no battle.end)');
  const sOn = summarize('mod on', on);
  once('mod on', sOn);
  const out = lines(on.output);
  const has = (re) => out.some((l) => re.test(l));
  if (!has(/^\[mod:battle-script\] loaded: battle\.damage true, ai\.level true, stage\.music true, battle\.start true$/)) p.push('mod on: no load line of battle-script');
  for (const name of ['battle.start', 'battle.round_start', 'battle.end']) {
    const n = out.filter((l) => l.startsWith(`[mod:battle-script] ${name}: `)).length;
    if (n !== 1) p.push(`mod on: battle-script logged ${name} ${n} times`);
  }
  if (sOn.kos.length && out.filter((l) => l.startsWith('[mod:battle-script] battle.ko: ')).length !== 1) p.push('mod on: battle-script did not log battle.ko once');
  // Halved: every hit on P1 reached the game as -((-amount) // 2).
  if (sOn.damage.length < 3) p.push(`mod on: only ${sOn.damage.length} hits on P1`);
  const notHalved = sOn.damage.filter((d) => d.applied !== -Math.floor(-d.amount / 2));
  if (notHalved.length) p.push(`mod on: ${notHalved.length} hits on P1 not halved (${notHalved[0].amount} -> ${notHalved[0].applied})`);
  if (!sOn.levels.includes('P2 3')) p.push(`mod on: no "[AI] P2 cpu level 3" (${sOn.levels.join(', ')})`);
  if (sOn.levels.some((l) => l.startsWith('P1 ') && l !== 'P1 0')) p.push(`mod on: the human P1 got ${sOn.levels.join(', ')}`);
  const music = has(/^\[mod:battle-script\] stage\.music: type \d+ stage \d+ track 0x[0-9A-F]+ -> 0x80BF$/);
  if (!music) p.push('mod on: stage.music was not called');
  if (!sOn.slots.some((s) => s.slot === 0 && s.file === '0x80BF')) p.push('mod on: no AX voice of slot 0 playing file 0x80BF');
  const row = scriptRow(on.report, 'battle-script');
  if (!row || row[5] !== 'running') p.push('mod on: the Scripts row of battle-script is not running');

  // Off: the same entry without the script; the probe's own values are the game's.
  writeDirectConfig(userData, []);
  const off = await runGameTwice(userData, options);
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: the battle did not end (no battle.end)');
  const sOff = summarize('mod off', off);
  once('mod off', sOff);
  if (/^\[mod:battle-script\]/m.test(off.output)) p.push('mod off: battle-script ran');
  if (sOff.damage.length < 1) p.push('mod off: no hit on P1');
  if (sOff.damage.some((d) => d.applied !== d.amount)) p.push('mod off: a hit on P1 was changed');
  const vanillaLevel = sOff.levels.find((l) => l.startsWith('P2 '));
  if (!vanillaLevel) p.push('mod off: no "[AI] P2 cpu level" line');
  else if (vanillaLevel === 'P2 3') p.push('mod off: the vanilla CPU level is already 3, the check proves nothing');
  const vanillaTrack = (off.output.match(/^\[mods\] battle probe stage\.music track (0x[0-9A-F]+)/m) ?? [])[1];
  if (!vanillaTrack) p.push('mod off: the probe did not see the stage music');
  else if (!sOff.slots.some((s) => s.file === vanillaTrack)) p.push(`mod off: no AX voice playing the vanilla track ${vanillaTrack}`);
  if (vanillaTrack === '0x80BF') p.push('mod off: the vanilla stage music is already bgm_tours');
  if (sOff.slots.some((s) => s.file === '0x80BF')) p.push('mod off: bgm_tours played');
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// ---- phase 3 step 9: the text service and a scripted pause item ----

// The battle route to the fight, then the pause menu (times from the first PADRead; the header's pause-item item).
const PAUSE_ROUTE = [BATTLE_ROUTE, '128:START:0.2', '130.5:UP:0.15', '132:A:0.2', '134:UP:0.15', '135.5:A:0.2',
  '137:A:0.2', '138.5:B:0.2', '140:START:0.2'].join(';');
// The same presses on the direct entry, counted from the moment the round runs (the route's fight starts about 122 s).
const DIRECT_PAUSE_PAD = '+2:START:0.2;+4.5:UP:0.15;+6:A:0.2;+8:UP:0.15;+9.5:A:0.2;+11:A:0.2;+12.5:B:0.2;+14:START:0.2';
const CHEATS_READY = /cheats_menu: \d+ labels made from \d+ words/m;
// The rows of the pause list on the 1280x960 capture (fractions): row i of n has its centre at
// y = 0.5 + 0.0814 (i + 1) - 0.0407 (n + 1) and starts at x = 0.3 (vault entities/battle-pause-menu-and-cheats).
const pauseRow = (i, n) => {
  const y = 0.5 + 0.08143 * (i + 1) - 0.5 * 0.08143 * (n + 1);
  return [0.3, y - 0.03, 0.55, y + 0.03];
};
const TEXT_TESTS = path.join(path.dirname(EXE), process.platform === 'win32' ? 'opga_text_service_tests.exe' : 'opga_text_service_tests');

gameTest('pause-item: the scripted pause item shows under the game\'s items and Cheats, A runs its on_select, the cheats still toggle, the labels are the old builder\'s bytes; off: the game\'s items and Cheats', async () => {
  const p = [];
  const { root, userData } = makeGameRoot('pause-item', 'pause-item', ['pause-item'], { skipLogos: false, skipMovie: false });
  writeDirectConfig(userData, ['pause-item']);
  const shots = (prefix) => ({ prefix, times: [1.5, 3.5, 13, 20] });
  const dumpOn = path.join(root, 'text-dump-on.txt'), dumpOff = path.join(root, 'text-dump-off.txt');
  for (const f of [dumpOn, dumpOff]) fs.rmSync(f, { force: true });
  const options = (dump, prefix) => ({ headless: false, until: CHEATS_READY, shots: shots(prefix), pad: DIRECT_PAUSE_PAD, killMs: 120000,
    extraEnv: { OPGA_TEST_BATTLE_PROBE: '1', OPGA_TRACE_BATTLE: '1', OPGA_TEST_TEXT_DUMP: dump, OPGA_TEST_ENTER: 'versus' } });
  const lines = (out) => out.split(/\r?\n/);
  const compareDump = (label, dump) => {
    if (!fs.existsSync(TEXT_TESTS)) { p.push(`${label}: ${TEXT_TESTS} does not exist`); return; }
    if (!fs.existsSync(dump)) { p.push(`${label}: no text dump`); return; }
    const r = spawnSync(TEXT_TESTS, [dump], { encoding: 'utf8', timeout: 60000 });
    const out = `${r.stdout ?? ''}${r.stderr ?? ''}`;
    const summary = out.match(/^(\d+) of (\d+) labels of the game run are byte-identical .*$/m);
    console.log(`      ${label}: ${summary ? summary[0] : out.trim().split(/\r?\n/).slice(-3).join(' / ')}`);
    if (r.status !== 0 || !summary || summary[1] !== summary[2]) p.push(`${label}: the game's labels are not the old builder's bytes (${summary ? summary[0] : `exit ${r.status}`})`);
    return out;
  };

  const on = await runGameTwice(userData, options(dumpOn, 'pause_on_'));
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: no pause menu (no "cheats_menu: ... labels made")');
  const out = lines(on.output);
  const at = (re) => out.findIndex((l) => re.test(l));
  const count = (re) => out.filter((l) => re.test(l)).length;
  const slotLine = at(/^\[mods\] menu\.pause: scripted item 'pause-item\.mod_item' in slot 4 of 5$/);
  if (slotLine < 0) p.push(`mod on: no "scripted item 'pause-item.mod_item' in slot 4 of 5" (${out.find((l) => l.startsWith('[mods] menu.pause:')) ?? 'none'})`);
  if (at(/^\[mod:pause-item\] pause menu \(mode 1\): item\.3, item\.1, item\.0, cheats-menu\.cheats, pause-item\.mod_item; added true$/) < 0) {
    p.push(`mod on: no list line of pause-item (${out.find((l) => l.startsWith('[mod:pause-item] pause menu')) ?? 'none'})`);
  }
  const selected = at(/^\[mods\] menu\.pause: 'pause-item\.mod_item' selected$/);
  if (count(/^\[mods\] menu\.pause: 'pause-item\.mod_item' selected$/) !== 1) p.push(`mod on: the item was selected ${count(/^\[mods\] menu\.pause: 'pause-item\.mod_item' selected$/)} times`);
  if (count(/^\[mod:pause-item\] Mod item selected \(1\): slow clock on$/) !== 1 || count(/^\[mod:pause-item\] Mod item selected/) !== 1) p.push('mod on: the on_select line did not come once');
  const hpOn = at(/cheats_menu: Infinite HP on$/);
  if (hpOn < 0) p.push('mod on: the Cheats selector did not turn Infinite HP on');
  else if (selected >= 0 && hpOn < selected) p.push('mod on: Infinite HP came before the item\'s selection');
  const tick = at(/^\[mod:pause-item\] slow clock: tick 1, clock /);
  if (tick < 0) p.push('mod on: the slow clock never ticked after the pause menu closed');
  else if (hpOn >= 0 && tick < hpOn) p.push('mod on: the slow clock ticked while the pause menu was open');
  // The time limit's rate after the pause menu closed (OPGA_TRACE_BATTLE, about one line a second): half of 66.7 a
  // second with the slow clock on.
  const traces = [...on.output.matchAll(/^\[opga\] battle t=(\d+)s retraces=\d+ start=([\d.-]+) remaining=([\d.-]+)/gm)]
    .map((m) => ({ t: Number(m[1]), remaining: Number(m[3]) }));
  const tail = traces.slice(-6);
  const rate = tail.length >= 3 ? (tail[0].remaining - tail.at(-1).remaining) / (tail.at(-1).t - tail[0].t) : null;
  console.log(`      mod on: the time limit fell ${rate?.toFixed(1) ?? '-'} a second over the last ${tail.length} traces (66.7 without the slow clock)`);
  if (rate === null || rate < 20 || rate > 45) p.push(`mod on: the slow clock did not halve the time limit's rate (${rate?.toFixed(1)} a second)`);
  const row = scriptRow(on.report, 'pause-item');
  if (!row || row[5] !== 'running') p.push('mod on: the Scripts row of pause-item is not running');
  const textBlocks = [...on.report.matchAll(/^\| `0x81[89A-F][0-9A-F]{5}` \| 0x[0-9A-F]+ \| `(cheats-menu|pause-item|runtime:text)` \| (text palette|text: )/gm)];
  if (textBlocks.length < 13) p.push(`mod on: the report lists ${textBlocks.length} text blocks (11 cheats labels, Mod item, the palette)`);
  const zeroed = probeDamage(on.output).filter((d) => d.player === 1 && d.amount < 0 && d.applied === 0).length;
  console.log(`      mod on: slot line ${slotLine >= 0}, selected at line ${selected}, Infinite HP on at line ${hpOn}, slow clock tick at line ${tick}; ${zeroed} P1 hits set to 0 by Infinite HP; ${textBlocks.length} text blocks`);
  // The captures: cursor on the first row (1.5 s) and on Mod item (3.5 s).
  const shot = (res, prefix, t) => res.captured.find((f) => f.endsWith(`${prefix}${t}.png`));
  const first = shot(on, 'pause_on_', 1.5), onItem = shot(on, 'pause_on_', 3.5);
  if (!first || !onItem) p.push('mod on: no pair of pause menu captures');
  else {
    const itemRow = boxDifference(first, onItem, pauseRow(4, 5)), firstRow = boxDifference(first, onItem, pauseRow(0, 5));
    const middle = boxDifference(first, onItem, pauseRow(2, 5));
    console.log(`      mod on: cursor first row -> Mod item: Mod item row ${itemRow?.toFixed(1)}, first row ${firstRow?.toFixed(1)}, middle row ${middle?.toFixed(1)}`);
    if (itemRow === null || itemRow < 4) p.push(`mod on: the Mod item row changed by only ${itemRow?.toFixed(1)} when the cursor came on it`);
    if (firstRow === null || firstRow < 4) p.push(`mod on: the first row changed by only ${firstRow?.toFixed(1)} when the cursor left it`);
  }
  compareDump('mod on', dumpOn);

  writeDirectConfig(userData, []);
  const off = await runGameTwice(userData, options(dumpOff, 'pause_off_'));
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: no pause menu');
  if (/^\[mod:pause-item\]/m.test(off.output)) p.push('mod off: pause-item ran');
  if (/^\[mods\] menu\.pause: /m.test(off.output)) p.push('mod off: a scripted item was built or selected');
  const offFirst = shot(off, 'pause_off_', 1.5);
  if (first && offFirst) {
    const bottom = boxDifference(first, offFirst, pauseRow(4, 5));
    console.log(`      mod on vs off, cursor on the first row: the Mod item row differs by ${bottom?.toFixed(1)}`);
  }
  compareDump('mod off', dumpOff);
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// ---- phase 3 step 10: the sound service ----

// The first appended entries: eventeng.afs 1,409 (stream 0xA581) for the chime, oga_bgm.afs 878 (0x836E) for the theme.
const CHIME_STREAM = '0xA581', THEME_STREAM = '0x836E';
const voiceOf = (out, file) => [...out.matchAll(/^\[audio\] AX\(GC\): voice pb 0x[0-9A-F]+ -> (\w+) \(stream: slot (\d+) file (0x[0-9A-F]+)\)$/gm)]
  .filter((m) => m[3] === file).map((m) => ({ category: m[1], slot: Number(m[2]) }));
const soundComposed = (out, name, before) => new RegExp(`^\\[dvd\\] ${name.replace('.', '\\.')} composed from the files/${name.replace('.', '\\.')}/ of 1 mod\\(s\\): 0 replaced, 1 appended, ${before + 1} entries \\(${before} before\\), `, 'm').test(out);

gameTest('sound-menu: sound-script\'s chime cue (eventeng.afs entry 1409) plays at the title through opga.sound.play; off: vanilla', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('sound-menu', 'sound-script', ['sound-script'], { skipLogos: true, skipMovie: true });
  writeSoundWavs(mods);
  const reported = /^\[mod:sound-script\] chime: /m;
  const on = await runGameTwice(userData, { headless: true, until: reported, afterMs: 2500, killMs: 75000 });
  gameCommon(on, p);
  if (!on.seen) p.push('mod on: no "[mod:sound-script] chime: " line');
  if (!SOUND_SCRIPT_LOADED.test(on.output)) p.push('mod on: no load line of sound-script');
  if (!soundComposed(on.output, 'eventeng.afs', 1409)) p.push(`mod on: ${on.output.match(/^\[dvd\] eventeng\.afs .*$/m)?.[0] ?? 'no eventeng.afs composed line'}`);
  if (!soundComposed(on.output, 'oga_bgm.afs', 878)) p.push(`mod on: ${on.output.match(/^\[dvd\] oga_bgm\.afs .*$/m)?.[0] ?? 'no oga_bgm.afs composed line'}`);
  const queued = on.output.match(/^\[mod:sound-script\] play chime \(stream 0xA581\) at frame (\d+): sound sound-script:chime \(queued\)$/m);
  if (!queued) p.push(`mod on: no play line (${on.output.match(/^\[mod:sound-script\] play .*$/m)?.[0] ?? 'none'})`);
  const playing = on.output.match(/^\[mods\] sound sound-script:chime \(stream 0xA581\) from sound-script: playing, slot (\d+)$/m);
  if (!playing) p.push(`mod on: no "[mods] sound sound-script:chime ... playing" line (${on.output.match(/^\[mods\] sound .*$/m)?.[0] ?? 'none'})`);
  const handle = on.output.match(/^\[mod:sound-script\] chime: sound sound-script:chime \((\w+)(?:, slot (\d+))?\)/m);
  if (!handle || handle[1] !== 'playing') p.push(`mod on: the handle says ${handle?.[0] ?? 'nothing'}`);
  if (!/^\[mods\] eventeng\.afs:#1409 chime\.adx \(stream 0xA581\) from sound-script$/m.test(on.output)) p.push('mod on: no "[mods] eventeng.afs:#1409 chime.adx (stream 0xA581) from sound-script" line');
  const voices = voiceOf(on.output, CHIME_STREAM);
  if (!voices.length) p.push('mod on: no AX voice playing file 0xA581');
  else {
    if (playing && !voices.some((v) => v.slot === Number(playing[1]))) p.push(`mod on: the AX voice of 0xA581 is on slot ${voices[0].slot}, not ${playing[1]}`);
    if (!voices.every((v) => v.category === 'effects')) p.push(`mod on: the chime's AX category is ${voices[0].category}, not effects`);
  }
  const rows = Object.fromEntries(soundRows(on.report).map((r) => [r[0], r]));
  if (rows['`sound-script:chime`']?.[4] !== '1409' || rows['`sound-script:chime`']?.[5] !== CHIME_STREAM) p.push(`mod on: Sounds row chime ${rows['`sound-script:chime`']?.join(' | ')}`);
  if (rows['`sound-script:theme`']?.[4] !== '878' || rows['`sound-script:theme`']?.[5] !== THEME_STREAM) p.push(`mod on: Sounds row theme ${rows['`sound-script:theme`']?.join(' | ')}`);
  console.log(`      mod on: ${[queued?.[0], playing?.[0], handle?.[0], voices.map((v) => `AX ${v.category} slot ${v.slot}`).join(', ')].filter(Boolean).join(' | ')}`);

  writeGameConfig(userData, [], { skipLogos: true, skipMovie: true });
  const title = titleReached(false);
  const off = await runGameTwice(userData, { headless: true, until: title, afterMs: 6000, killMs: 60000 });
  gameCommon(off, p);
  if (!off.seen) p.push('mod off: the title was not reached');
  if (/^\[mod:sound-script\]|^\[mods\] sound /m.test(off.output)) p.push('mod off: sound-script ran');
  if (/^\[dvd\] (eventeng|oga_bgm)\.afs composed/m.test(off.output)) p.push('mod off: an AFS was composed');
  if (voiceOf(off.output, CHIME_STREAM).length) p.push('mod off: file 0xA581 played');
  if (!voiceOf(off.output, '0x80BD').some((v) => v.slot === 0)) p.push('mod off: the title music 0x80BD did not play on slot 0');
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

gameTest('sound-battle: stage.music returns sound-script\'s theme cue and oga_bgm.afs entry 878 plays on slot 0; PopGroup traced', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('sound-battle', 'sound-script', ['sound-script'], { skipLogos: false, skipMovie: false });
  writeSoundWavs(mods);
  writeDirectConfig(userData, ['sound-script']);
  const env = { OPGA_TEST_BATTLE_PROBE: '1', OPGA_TRACE_BATTLE: '1', OPGA_TRACE_SOUND_GROUPS: '1', ...DIRECT_VERSUS };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 8000, pad: '', killMs: 120000, extraEnv: env });
  gameCommon(res, p);
  if (!res.seen) p.push('the battle did not end (no battle.end)');
  const music = res.output.match(/^\[mod:sound-script\] stage\.music: type \d+ stage \d+ track (0x[0-9A-F]+) -> theme \(0x836E\)$/m);
  if (!music) p.push(`no stage.music line of sound-script (${res.output.match(/^\[mod:sound-script\] stage\.music.*$/m)?.[0] ?? 'none'})`);
  const game = res.output.match(/^\[mods\] battle probe stage\.music track (0x[0-9A-F]+)/m)?.[1];
  if (music && game && music[1] !== game) p.push(`the script saw track ${music[1]}, the probe ${game}`);
  const slots = streamSlots(res.output);
  if (!slots.some((s) => s.slot === 0 && s.file === THEME_STREAM)) p.push(`no AX voice of slot 0 playing file ${THEME_STREAM} (${slots.map((s) => `${s.slot}:${s.file}`).join(', ')})`);
  if (game && slots.some((s) => s.slot === 0 && s.file === game)) p.push(`the game's own track ${game} played on slot 0`);
  if (!/^\[mods\] oga_bgm\.afs:#878 theme\.adx \(stream 0x836E\) from sound-script$/m.test(res.output)) p.push('no "[mods] oga_bgm.afs:#878 theme.adx (stream 0x836E) from sound-script" line');
  const pops = [...res.output.matchAll(/^\[sound\] pop (0x[0-9A-F]{8}): (popped|deferred), .* drained \[([^\]]*)\] cleared \[([^\]]*)\]/gm)];
  const deferred = pops.filter((m) => m[2] === 'deferred'), drained = pops.filter((m) => m[3] !== '');
  const unfixed = drained.filter((m) => m[3] !== m[4]);
  if (unfixed.length) p.push(`a drain left an FX base: ${unfixed[0][0]}`);
  console.log(`      stage.music ${music?.[0] ?? '-'}; game track ${game ?? '-'}; music ${slots.map((s) => `slot ${s.slot} ${s.file}`).join(', ') || '-'}; ` +
    `PopGroup: ${pops.length} calls, ${deferred.length} deferred, ${drained.length} drains; ${res.seconds.toFixed(1)} s`);
  for (const m of res.output.match(/^\[sound\] pop .*$/gm) ?? []) console.log(`      ${m}`);
  // The theme loops (4 s): its entry starts where the disc's name table was (0x15425000); the stream reads it again and
  // again from the loop start's sector while the fight lasts.
  const themeReads = [...res.output.matchAll(/^\[opga\] dvd read #\d+ \/oga_bgm\.afs off=(0x[0-9A-F]+) len=(0x[0-9A-F]+)$/gm)]
    .filter((m) => parseInt(m[1], 16) >= 0x15425000).map((m) => `${m[1]}+${m[2]}`);
  const distinct = new Set(themeReads);
  console.log(`      theme entry reads: ${themeReads.length}, ${distinct.size} distinct (${[...distinct].slice(0, 6).join(', ')}); ` +
    `${themeReads.length > distinct.size ? 'read again: it loops' : 'never read again'}`);
  if (!themeReads.length) p.push('the theme entry was never read');
  return [p, res];
});

// ---- phase 4 step 1: the golden fresh save (G12) ----

// The hash of the fresh save's record bytes with the masked fields zeroed, recorded with the pre-relocation build of
// phase 4 step 1 (2027-01-01: two pairs of runs gave the same record bytes, play time 0 in all four; between two runs
// only the GCI header's modification time (file 0x28-0x2B, seen 0x2A-0x2B and 0x2B) and the seconds of comment 2's
// date (0x71-0x72) differed, both outside the record).
// Only the hash is kept, never game bytes. A later no-mod run must give the same.
const FRESH_SAVE_GOLDEN = 'ed95981b933286532646574838bad2c12269d4838b7890a445e2497d54fcc802';
const FRESH_SAVE_GCI = path.join('USA', 'Card A', 'AF-GOQE-ONE PIECE_GRAND ADVENTURE.gci');
const FRESH_RECORD_OFFSET = 0x2090;
const FRESH_RECORD_SIZE = 0x23F0;
// Record fields that vary between runs: [record offset, bytes, name]. Total play time in seconds (+0x21A8), brought up
// to date by CreateSaveBuffer 80076554 when the save is made (vault entities/save-record).
const FRESH_SAVE_MASKS = [[0x21A8, 4, 'total play time']];

// The record bytes of a save file with the masks zeroed, and their SHA-256.
function freshSaveHash(gci) {
  const record = Buffer.from(gci.subarray(FRESH_RECORD_OFFSET, FRESH_RECORD_OFFSET + FRESH_RECORD_SIZE));
  for (const [offset, size] of FRESH_SAVE_MASKS) record.fill(0, offset, offset + size);
  return { record, sha256: crypto.createHash('sha256').update(record).digest('hex') };
}

// Byte ranges where two buffers differ: "0x40-0x52" style, with the record offset when inside the record.
function differingRanges(a, b, inFile = true) {
  const ranges = [];
  for (let i = 0; i < Math.max(a.length, b.length); i++) {
    if (a[i] === b[i]) continue;
    const last = ranges.at(-1);
    if (last && last[1] >= i - 1) last[1] = i; else ranges.push([i, i]);
  }
  return ranges.map(([from, to]) => {
    const inRecord = inFile && from >= FRESH_RECORD_OFFSET && from < FRESH_RECORD_OFFSET + FRESH_RECORD_SIZE;
    return `0x${from.toString(16).toUpperCase()}-0x${to.toString(16).toUpperCase()}${inRecord ? ` (record +0x${(from - FRESH_RECORD_OFFSET).toString(16).toUpperCase()})` : ''}`;
  });
}

const NEW_SAVE_WRITTEN = /quick start: new save written/;
// FillTableCopies (mods/boot.h, phase 4 step 2): "[tables] <n> of <n> copies filled at 0x81800000 +0x<size> (...)".
const TABLES_FILLED = /^\[tables\] (\d+) of (\d+) copies filled at 0x81800000 \+0x[0-9A-F]+ .*$/m;

// One fresh-card run: a root without a card, quick start creating the save; returns the run and the GCI bytes (or null).
// more: further fixture cases copied into the mods folder; prepare(mods): writes what a fixture does not commit.
async function freshSaveRun(name, { fixture = null, more = [], prepare = null, enabled = [], extraEnv = {} } = {}) {
  const { userData, mods } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  for (const c of more) fs.cpSync(path.join(FIXTURES, c), mods, { recursive: true });
  if (prepare) prepare(mods);
  fs.writeFileSync(path.join(userData, 'Config.toml'),
    `# Written by tools/mods-check.mjs (${name}: the fresh save)\n[paths]\ndvd_root = "${DISC.replaceAll('\\', '/')}"\nmods_root = "../mods"\n\n` +
    `[mods]\ndisabled = []\nenabled = [${enabled.map((id) => JSON.stringify(id)).join(', ')}]\n\n[mods.quick-start]\nauto_load_save = true\nskip_logos = true\nskip_opening_movie = true\n\n` +
    '[video]\nwindow_width = 1280\nwindow_height = 960\n');
  const card = path.join(userData, FRESH_SAVE_GCI);
  if (fs.existsSync(card)) throw new Error(`${card} exists before the run`);
  const res = await runGameTwice(userData, { headless: true, until: NEW_SAVE_WRITTEN, afterMs: 3000, pad: '', killMs: 60000, extraEnv });
  return { res, gci: fs.existsSync(card) ? fs.readFileSync(card) : null };
}

gameTest('fresh-save: quick start\'s new save on a fresh card has the golden record hash (two runs agree)', async () => {
  const p = [];
  const probe = { extraEnv: { OPGA_TEST_TABLE_PROBE: 'copies' } };
  const runs = [await freshSaveRun('fresh-save-1', probe), await freshSaveRun('fresh-save-2', probe)];
  const hashes = [];
  runs.forEach(({ res, gci }, i) => {
    gameCommon(res, p);
    // Phase 4 step 2: the game reads the relocated tables' copies, filled equal to the DOL's tables.
    const filled = res.output.match(TABLES_FILLED);
    if (!filled) p.push(`run ${i + 1}: no "[tables] <n> of <n> copies filled" line (the tables are not relocated)`);
    else if (filled[1] !== filled[2]) p.push(`run ${i + 1}: ${filled[0]}`);
    const equal = res.output.match(/^\[mods\] table probe \(after the DOL load\) copies: (\d+) of (\d+) equal to the vanilla rows$/m);
    if (!equal || equal[1] !== equal[2] || (filled && equal[2] !== filled[2])) p.push(`run ${i + 1}: ${equal?.[0] ?? 'no copies probe after the DOL load'}`);
    if (i === 0 && filled) console.log(`      run 1: ${filled[0]}; ${equal?.[0] ?? '-'}`);
    for (const line of res.output.match(/^\[(tables|mods)\] .*(?:not readable|not writable|outside the table|could not be reserved).*$/gm) ?? []) p.push(`run ${i + 1}: ${line}`);
    if (!res.seen) p.push(`run ${i + 1}: no "quick start: new save written"`);
    if (!gci) { p.push(`run ${i + 1}: no ${FRESH_SAVE_GCI}`); return; }
    if (gci.length !== 0x6040) p.push(`run ${i + 1}: the GCI is 0x${gci.length.toString(16)} bytes, not 0x6040`);
    // Phase 4 step 5: with no mods the mod save store writes nothing.
    if (fs.existsSync(path.join(GAME_BASE, `fresh-save-${i + 1}`, 'UserData', 'USA', 'ModSaves'))) p.push(`run ${i + 1}: USA/ModSaves exists without mods`);
    if (gci.subarray(0, 6).toString('latin1') !== 'GOQEAF') p.push(`run ${i + 1}: the GCI is not GOQEAF`);
    if (gci.subarray(0x2080, 0x2084).toString('latin1') !== 'GANB') p.push(`run ${i + 1}: no "GANB" at 0x2080`);
    if (gci.readUInt32BE(FRESH_RECORD_OFFSET) !== 0x2218) p.push(`run ${i + 1}: the record's first word is not 0x2218`);
    const playTime = gci.readUInt32BE(FRESH_RECORD_OFFSET + 0x21A8);
    const { sha256 } = freshSaveHash(gci);
    hashes.push(sha256);
    console.log(`      run ${i + 1}: record sha256 ${sha256}, play time ${playTime} s (masked), ${res.seconds.toFixed(1)} s`);
  });
  if (runs.every((r) => r.gci)) {
    const [a, b] = runs.map((r) => r.gci);
    const whole = differingRanges(a, b);
    console.log(`      bytes that differ between the two runs: ${whole.join(', ') || 'none'}`);
    const recordA = freshSaveHash(a).record, recordB = freshSaveHash(b).record;
    const unmasked = differingRanges(recordA, recordB, false);
    if (unmasked.length) p.push(`record bytes outside the masks differ between the runs (record offsets ${unmasked.join(', ')})`);
    if (hashes[0] !== hashes[1]) p.push('the two runs give different record hashes');
    if (FRESH_SAVE_GOLDEN === 'PENDING') p.push(`no golden hash recorded yet (measured ${hashes[0]})`);
    else if (hashes[0] !== FRESH_SAVE_GOLDEN) p.push(`record hash ${hashes[0]} is not the golden ${FRESH_SAVE_GOLDEN}`);
  }
  return [p, { ...runs[1].res, seconds: runs[0].res.seconds + runs[1].res.seconds }];
});

// ---- phase 4 step 2: table relocation ----

// Luffy's level in the record (CharaSlot 0 at +0xD08, level +0xC: vault entities/save-record), file offset 0x2090 + it.
const RECORD_LUFFY_LEVEL = 0xD08 + 0xC;
const probeLevel = (out, moment, item) => (out.match(new RegExp(`^\\[mods\\] table probe \\(${moment}\\) ${item.replace('.', '\\.')} row 0 level = (\\d+)$`, 'm')) ?? [])[1];

gameTest('table-relocated: table-relocated patches the copies of character.start_stats (the fresh save holds Luffy at level 9, the DOL\'s table keeps 1) and stage.music (the copy\'s row 0 is 0x80BF at the first frame)', async () => {
  const p = [];
  const probe = 'character.start_stats:0,vanilla:character.start_stats:0,stage.music:0,copies';
  const { res, gci } = await freshSaveRun('table-relocated', { fixture: 'game-table-relocated', enabled: ['table-relocated'],
    extraEnv: { OPGA_TEST_TABLE_PROBE: probe } });
  gameCommon(res, p);
  if (!res.seen) p.push('run 1: no "quick start: new save written"');
  if (!TABLES_FILLED.test(res.output)) p.push('run 1: the tables are not relocated');
  if (!res.output.split(/\r?\n/).includes('[mods] table character.start_stats row 0 level = 9 (table-relocated)')) p.push('run 1: no readback "[mods] table character.start_stats row 0 level = 9 (table-relocated)"');
  for (const moment of ['after the DOL load', 'first frame']) {
    const copy = probeLevel(res.output, moment, 'character.start_stats'), vanilla = probeLevel(res.output, moment, 'vanilla:character.start_stats');
    console.log(`      run 1 (${moment}): copy row 0 level ${copy ?? '-'}, the DOL's table row 0 level ${vanilla ?? '-'}`);
    if (copy !== '9') p.push(`run 1 (${moment}): the copy's row 0 level is ${copy ?? 'not probed'}, not 9`);
    if (vanilla !== '1') p.push(`run 1 (${moment}): the DOL's table row 0 level is ${vanilla ?? 'not probed'}, not the vanilla 1`);
  }
  // The two patched copies differ from their tables; every other copy equals its table after the DOL load.
  const differ = [...res.output.matchAll(/^\[mods\] table probe \(after the DOL load\) copy (\S+) differs/gm)].map((m) => m[1]).sort();
  if (differ.join(',') !== 'character.start_stats,stage.music') p.push(`run 1: the copies that differ after the DOL load are ${differ.join(', ') || 'none'}`);
  if (!gci) p.push(`run 1: no ${FRESH_SAVE_GCI}`);
  else {
    const level = gci[FRESH_RECORD_OFFSET + RECORD_LUFFY_LEVEL];
    console.log(`      run 1: the fresh save's record +0x${RECORD_LUFFY_LEVEL.toString(16).toUpperCase()} (Luffy's level) = ${level}`);
    if (level !== 9) p.push(`run 1: the fresh save's Luffy level (record +0x${RECORD_LUFFY_LEVEL.toString(16).toUpperCase()}) is ${level}, not 9`);
    if (freshSaveHash(gci).sha256 === FRESH_SAVE_GOLDEN) p.push('run 1: the patched save has the golden hash (the patch changed nothing)');
  }
  for (const row of ['| `character.start_stats` | `character` | `0x802F0214` |', '| `stage.music` | `stage` | `0x802EE1B0` |']) {
    if (!res.report.includes(`\n${row}`)) p.push(`run 1: the report's Tables section has no row starting ${row}`);
  }
  // Phase 4 step 7: the stage music the battle reads, from the copy at the first frame (the battle itself: table-relocated-battle).
  const music = (res.output.match(/^\[mods\] table probe \(first frame\) stage\.music row 0 track = (0x[0-9A-F]+)$/m) ?? [])[1];
  console.log(`      run 1: stage.music copy row 0 at the first frame ${music ?? '-'}`);
  if (music !== '0x80BF') p.push(`run 1: the stage.music copy's row 0 is ${music ?? 'not probed'} at the first frame, not 0x80BF`);
  return [p, res];
});

gameTest('table-relocated-battle: with table-relocated the battle\'s stage music comes from the relocated stage.music copy (slot 0 plays 0x80BF)', async () => {
  const p = [];
  // A Versus battle (the direct entry); the stage's music comes from the relocated stage.music copy.
  const { userData } = makeGameRoot('table-relocated-battle', 'game-table-relocated', ['table-relocated'], { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, ['table-relocated']);
  const battle = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 3000, pad: '', killMs: 120000,
    extraEnv: { OPGA_TEST_BATTLE_PROBE: '1', OPGA_TRACE_BATTLE: '1', ...DIRECT_VERSUS } });
  gameCommon(battle, p);
  if (!battle.seen) p.push('run 2: the battle did not end (no battle.end)');
  const track = (battle.output.match(/^\[mods\] battle probe stage\.music track (0x[0-9A-F]+)/m) ?? [])[1];
  const slots = streamSlots(battle.output);
  console.log(`      run 2: stage.music track ${track ?? '-'}; music ${slots.map((s) => `slot ${s.slot} ${s.file}`).join(', ') || '-'}; ${battle.seconds.toFixed(1)} s`);
  if (track !== '0x80BF') p.push(`run 2: the stage's track is ${track ?? 'not probed'}, not 0x80BF from the copy`);
  if (!slots.some((s) => s.slot === 0 && s.file === '0x80BF')) p.push('run 2: no AX voice of slot 0 playing file 0x80BF');
  return [p, battle];
});

// ---- phase 4 step 3: registries and the installation id map ----

// "[mods] table probe (<moment>) rows <table> row 0x<r> copy <hex> dol <hex>" (mods/boot.h ProbeTables rows:).
const copyRows = (out, moment, table) => {
  const rows = {};
  for (const m of out.matchAll(new RegExp(`^\\[mods\\] table probe \\(${moment}\\) rows ${table.replace('.', '\\.')} row 0x([0-9A-F]+) copy ([0-9A-F]+|unreadable) dol ([0-9A-F]+|unreadable)$`, 'gm'))) {
    rows[parseInt(m[1], 16)] = { copy: m[2], dol: m[3] };
  }
  return rows;
};
const registryLine = (kind, id, stringId, state) => new RegExp(`^\\[mods\\] registry ${kind} ${id} = ${stringId.replace(/[.-]/g, '\\$&')} \\(${state}[,)]`, 'm');
const idMapOf = (userData) => { const f = path.join(userData, 'USA', 'ModSaves', 'ids.toml'); return fs.existsSync(f) ? fs.readFileSync(f, 'utf8') : null; };
const REGISTRY_PROBE = ['rows:character.attributes:0x00', 'rows:character.attributes:0x18-0x20', 'rows:stage.hooks:0x0A',
  'rows:stage.hooks:0x21-0x23', 'rows:character.own_supports:0x00', 'rows:character.own_supports:0x17-0x19', 'copies'].join(',');

gameTest('registry-probe: a hidden character and stage get 0x20 / 0x40 through USA/ModSaves/ids.toml, their rows from their bases, the golden fresh save; the ids stay across starts, a removed mod\'s ids stay reserved, re-adding it gives them back', async () => {
  const p = [];
  // Run 1: the fresh-save route with registry-probe; since phase 9 step 2 also status-add, effect-add and item-add (the
  // status, item_effect and item registries: their ids in ids.toml, no table row and no record byte of their own).
  const { res, gci } = await freshSaveRun('registry-probe', { fixture: 'registry-probe', more: ['status-add', 'effect-add', 'item-add'],
    prepare: writeItemAddModel, enabled: ['registry-probe', 'status-add', 'effect-add', 'item-add'], extraEnv: { OPGA_TEST_TABLE_PROBE: REGISTRY_PROBE } });
  const userData = path.join(GAME_BASE, 'registry-probe', 'UserData');
  const mods = path.join(GAME_BASE, 'registry-probe', 'mods');
  gameCommon(res, p);
  if (!res.seen) p.push('run 1: no "quick start: new save written"');
  for (const [kind, id, sid] of [['character', '0x20', 'registry-probe:probe'], ['stage', '0x40', 'registry-probe:arena']]) {
    if (!registryLine(kind, id, sid, 'assigned').test(res.output)) p.push(`run 1: no "[mods] registry ${kind} ${id} = ${sid} (assigned ..." line`);
  }
  const filled = res.output.match(TABLES_FILLED)?.[0] ?? '';
  if (!/; \d+ row\(s\) of extended entries$/.test(filled)) p.push(`run 1: the fill line names no rows of extended entries: ${filled || '-'}`);
  const map1 = idMapOf(userData);
  if (!map1 || !map1.includes('\n[character]\n"registry-probe:probe" = 0x20\n') || !map1.includes('\n[stage]\n"registry-probe:arena" = 0x40\n')) p.push(`run 1: ids.toml is ${map1 === null ? 'missing' : JSON.stringify(map1)}`);
  // Phase 9 step 2: the four kinds in the map (hazards: none added).
  for (const section of ['\n[status]\n"status-add:soaked" = 0x20\n"status-add:venom" = 0x21\n"status-add:slow" = 0x22\n',
    '\n[item_effect]\n"effect-add:haste" = 0x10\n"effect-add:edge" = 0x11\n"effect-add:wall" = 0x12\n',
    '\n[item]\n"item-add:crate" = 0x1300\n"item-add:tonic" = 0x1301\n"item-add:firepot" = 0x1302\n']) {
    if (!map1?.includes(section)) p.push(`run 1: ids.toml has no ${JSON.stringify(section)}`);
  }
  for (const [kind, id, sid] of [['status', '0x20', 'status-add:soaked'], ['item_effect', '0x10', 'effect-add:haste'], ['item', '0x1300', 'item-add:crate']]) {
    if (!registryLine(kind, id, sid, 'assigned').test(res.output)) p.push(`run 1: no "[mods] registry ${kind} ${id} = ${sid} (assigned ..." line`);
  }
  const attributes = copyRows(res.output, 'after the DOL load', 'character.attributes');
  const hooks = copyRows(res.output, 'after the DOL load', 'stage.hooks');
  const own = copyRows(res.output, 'after the DOL load', 'character.own_supports');
  console.log(`      run 1: attributes row 0 ${attributes[0]?.copy ?? '-'}, row 0x20 ${attributes[0x20]?.copy ?? '-'}; hooks row 0x22 ${(hooks[0x22]?.copy ?? '-').slice(0, 24)}...; own_supports row 0x18 ${(own[0x18]?.copy ?? '-').slice(0, 16)}..., row 0x19 ${(own[0x19]?.copy ?? '-').slice(0, 8)}`);
  if (!attributes[0] || attributes[0x20]?.copy !== attributes[0].copy) p.push('run 1: character.attributes row 0x20 is not Luffy\'s row');
  for (let r = 0x18; r < 0x20; r++) if (!attributes[r] || attributes[r].copy !== attributes[r].dol) p.push(`run 1: character.attributes row 0x${r.toString(16)} is not the bytes past the table (${attributes[r]?.copy} / ${attributes[r]?.dol})`);
  if (!hooks[0x0A] || !hooks[0x22] || !hooks[0x22].copy.startsWith('00000040') || hooks[0x22].copy.slice(8) !== hooks[0x0A].copy.slice(8)) p.push('run 1: stage.hooks has no 35th record with word 0 = 0x40 and arb_a\'s hooks');
  if (!hooks[0x21] || hooks[0x21].copy !== hooks[0x21].dol) p.push('run 1: stage.hooks row 0x21 is not the vanilla record');
  if (!hooks[0x23] || !/^0+$/.test(hooks[0x23].copy)) p.push('run 1: stage.hooks row 0x23 is not empty');
  if (!own[0] || !own[0x18] || !own[0x18].copy.startsWith('00000020') || own[0x18].copy.slice(8) !== own[0].copy.slice(8)) p.push('run 1: character.own_supports has no record for 0x20 with Luffy\'s supports at row 24');
  if (!own[0x19] || !own[0x19].copy.startsWith('FFFFFFFF') || own[0x19].copy !== own[0x18]?.dol) p.push('run 1: character.own_supports\' terminator did not move to row 25');
  if (!own[0x17] || own[0x17].copy !== own[0x17].dol) p.push('run 1: character.own_supports row 23 changed');
  // Only own_supports' row 24 (its terminator row) differs from the DOL's tables.
  const differ = [...res.output.matchAll(/^\[mods\] table probe \(after the DOL load\) copy (\S+) differs from the vanilla table in (\d+) row\(s\): (.*)$/gm)].map((m) => `${m[1]}:${m[3]}`);
  if (differ.join(' ') !== 'character.own_supports:24') p.push(`run 1: the copies that differ from their tables: ${differ.join(', ') || 'none'}`);
  if (!gci) p.push(`run 1: no ${FRESH_SAVE_GCI}`);
  else {
    const { sha256 } = freshSaveHash(gci);
    console.log(`      run 1: record sha256 ${sha256}`);
    if (sha256 !== FRESH_SAVE_GOLDEN) p.push(`run 1: record hash ${sha256} is not the golden ${FRESH_SAVE_GOLDEN} (hidden entries must change no vanilla result)`);
  }
  if (!res.report.includes('\n| `registry-probe:probe` | `character` | `0x20` | `vanilla:luf` | `vanilla:luf` | no (hidden) |')) p.push('run 1: the report has no entry row for registry-probe:probe');
  if (!res.report.includes('- File: `USA/ModSaves/ids.toml` (written)')) p.push('run 1: the report does not say the map was written');

  const short = (label, enabled) => {
    writeGameConfig(userData, enabled, { skipLogos: true, skipMovie: true });
    return runGameTwice(userData, { headless: true, until: TABLES_FILLED, afterMs: 1000, pad: '', killMs: 60000 });
  };
  // Run 2: registry-other loads before registry-probe; the probe keeps its ids, the other takes the next ones.
  fs.cpSync(path.join(FIXTURES, 'registry-other'), mods, { recursive: true });
  const two = await short('run 2', ['registry-other', 'registry-probe']);
  gameCommon(two, p);
  if (!two.seen) p.push('run 2: the tables were not filled');
  for (const [kind, id, sid, state] of [['character', '0x20', 'registry-probe:probe', 'kept'], ['stage', '0x40', 'registry-probe:arena', 'kept'],
    ['character', '0x21', 'registry-other:other', 'assigned'], ['stage', '0x41', 'registry-other:field', 'assigned']]) {
    if (!registryLine(kind, id, sid, state).test(two.output)) p.push(`run 2: no "[mods] registry ${kind} ${id} = ${sid} (${state}" line`);
  }
  // Run 3: registry-probe removed, registry-third added: the probe's ids stay reserved, the new entry gets 0x22.
  fs.rmSync(path.join(mods, 'registry-probe'), RM_TREE);
  fs.cpSync(path.join(FIXTURES, 'registry-third'), mods, { recursive: true });
  const three = await short('run 3', ['registry-other', 'registry-third']);
  gameCommon(three, p);
  if (!three.seen) p.push('run 3: the tables were not filled');
  if (!registryLine('character', '0x22', 'registry-third:third', 'assigned').test(three.output)) p.push('run 3: registry-third:third did not get 0x22');
  for (const row of ['| `character` | `registry-probe:probe` | `0x20` | reserved |', '| `stage` | `registry-probe:arena` | `0x40` | reserved |']) {
    if (!three.report.includes(`\n${row}\n`)) p.push(`run 3: the report has no id map row ${row}`);
  }
  const map3 = idMapOf(userData);
  console.log(`      run 3: ids.toml ${map3 ? map3.split('\n').filter((l) => l.startsWith('"')).join(', ') : '-'}`);
  if (!map3 || !map3.includes('"registry-probe:probe" = 0x20') || !map3.includes('"registry-third:third" = 0x22')) p.push('run 3: ids.toml lost the reserved ids or lacks the new one');
  // Run 4: registry-probe back: its ids again, the map unchanged.
  fs.cpSync(path.join(FIXTURES, 'registry-probe'), mods, { recursive: true });
  const four = await short('run 4', ['registry-probe', 'registry-other', 'registry-third']);
  gameCommon(four, p);
  if (!four.seen) p.push('run 4: the tables were not filled');
  for (const [kind, id, sid] of [['character', '0x20', 'registry-probe:probe'], ['stage', '0x40', 'registry-probe:arena'], ['character', '0x22', 'registry-third:third']]) {
    if (!registryLine(kind, id, sid, 'kept').test(four.output)) p.push(`run 4: no "[mods] registry ${kind} ${id} = ${sid} (kept" line`);
  }
  if (idMapOf(userData) !== map3) p.push('run 4: ids.toml changed');
  if (!four.report.includes('- File: `USA/ModSaves/ids.toml` (unchanged)')) p.push('run 4: the report does not say the map is unchanged');
  return [p, { ...res, seconds: res.seconds + two.seconds + three.seconds + four.seconds }];
});

// ---- phase 4 step 7: table patches on registry ids ----

const TABLE_REGISTRY_PROBE = ['character.start_stats:0', 'character.start_stats:0x20', 'character.start_exp:0',
  'character.start_exp:0x20', 'stage.music:0x40', 'copies'].join(',');
const probeField = (out, moment, schema, row, column) => (out.match(new RegExp(`^\\[mods\\] table probe \\(${moment}\\) ${schema.replace('.', '\\.')} row ${row} ${column} = (\\S+)$`, 'm')) ?? [])[1];

gameTest('table-registry: table-registry patches the copy rows of registry-probe\'s entries by name (0x20 level 9 / 4321, Luffy unchanged) and stage 0x40\'s music with a file cue once oga_bgm.afs is composed', async () => {
  const p = [];
  const { userData, mods } = makeGameRoot('table-registry', 'game-table-registry', ['registry-probe', 'table-registry'], { skipLogos: true, skipMovie: true });
  fs.cpSync(path.join(FIXTURES, 'registry-probe'), mods, { recursive: true });
  writeThemeWav(path.join(mods, 'table-registry', 'content', 'sounds', 'theme.wav'));
  const until = (out) => /^\[mods\] table probe \(first frame\) stage\.music row 64 /m.test(out);
  until.description = 'the first-frame probe';
  const res = await runGameTwice(userData, { headless: true, until, afterMs: 500, pad: '', killMs: 60000,
    extraEnv: { OPGA_TEST_TABLE_PROBE: TABLE_REGISTRY_PROBE } });
  gameCommon(res, p);
  if (!res.seen) p.push('no first-frame probe');
  for (const [kind, id, sid] of [['character', '0x20', 'registry-probe:probe'], ['stage', '0x40', 'registry-probe:arena']]) {
    if (!registryLine(kind, id, sid, 'assigned').test(res.output)) p.push(`no "[mods] registry ${kind} ${id} = ${sid} (assigned" line`);
  }
  const lines = res.output.split(/\r?\n/);
  for (const line of ['[mods] table character.start_stats row 32 level = 9 (table-registry)', '[mods] table character.start_exp row 32 exp = 4321 (table-registry)']) {
    if (!lines.includes(line)) p.push(`no readback "${line}"`);
  }
  const at = 'after the DOL load';
  const seen = {
    level32: probeField(res.output, at, 'character.start_stats', 32, 'level'), level0: probeField(res.output, at, 'character.start_stats', 0, 'level'),
    exp32: probeField(res.output, at, 'character.start_exp', 32, 'exp'), exp0: probeField(res.output, at, 'character.start_exp', 0, 'exp'),
    hp32: probeField(res.output, at, 'character.start_stats', 32, 'hp'),
    musicBefore: probeField(res.output, at, 'stage.music', 64, 'track'),
    musicAfter: probeField(res.output, 'after the music cues', 'stage.music', 64, 'track'),
    musicFirst: probeField(res.output, 'first frame', 'stage.music', 64, 'track'),
  };
  console.log(`      copy row 0x20 level ${seen.level32 ?? '-'} hp ${seen.hp32 ?? '-'} exp ${seen.exp32 ?? '-'}; Luffy level ${seen.level0 ?? '-'} exp ${seen.exp0 ?? '-'}; stage.music row 0x40 ${seen.musicBefore ?? '-'} -> ${seen.musicAfter ?? '-'} (first frame ${seen.musicFirst ?? '-'})`);
  if (seen.level32 !== '9' || seen.exp32 !== '4321') p.push(`copy row 0x20: level ${seen.level32}, exp ${seen.exp32} (expected 9, 4321)`);
  if (seen.hp32 !== '1') p.push(`copy row 0x20 hp ${seen.hp32}, not Luffy's 1 (the base's row under the patch)`);
  if (seen.level0 !== '1' || seen.exp0 !== '300') p.push(`Luffy's row: level ${seen.level0}, exp ${seen.exp0} (expected the vanilla 1, 300)`);
  if (seen.musicAfter !== '0x836E' || seen.musicFirst !== '0x836E') p.push(`stage.music row 0x40: ${seen.musicAfter ?? 'no probe after the music cues'} / first frame ${seen.musicFirst ?? '-'}, not the cue's 0x836E`);
  if (!lines.includes('[mods] table stage.music row 64 track = 0x836E (table-registry) (music cue)')) p.push('no readback "[mods] table stage.music row 64 track = 0x836E (table-registry) (music cue)"');
  const differ = [...res.output.matchAll(/^\[mods\] table probe \(after the DOL load\) copy (\S+) differs from the vanilla table in (\d+) row\(s\): (.*)$/gm)].map((m) => `${m[1]}:${m[3]}`);
  if (differ.join(' ') !== 'character.own_supports:24') p.push(`the copies whose vanilla rows differ: ${differ.join(', ') || 'none'} (only own_supports' terminator row may)`);
  if (!res.report.includes('\n| `stage.music` | 64 (`registry-probe:arena`) | `track` | `table-registry:theme` (0x836E) | `table-registry` |')) p.push('the report\'s Table patches row of stage.music 64 does not show the cue\'s stream id');
  return [p, res];
});

// ---- phase 4 step 4: widened bounds and quirk flags ----

// "[mods] quirk probe flag_200 (...): <n> id(s) return 1: {0x0, 0xC}" (OPGA_TEST_QUIRK_PROBE, hle/opga/milestones.cpp).
const quirkIds = (out) => (out.match(/^\[mods\] quirk probe flag_200 \(IsChara12Flag200 80093A04, ids 0x0-0x3F\): \d+ id\(s\) return 1: \{([^}]*)\}$/m) ?? [])[1];
// "[mods] table probe (<moment>) flag <key>.<field> id 0x<id> = <v>" (ProbeTables flag:).
const flagBytes = (out, moment, field) => {
  const bytes = {};
  const escaped = field.replace(/[.:]/g, (c) => `\\${c}`);
  for (const m of out.matchAll(new RegExp(`^\\[mods\\] table probe \\(${moment}\\) flag ${escaped} id 0x([0-9A-F]+) = (\\d+)$`, 'gm'))) bytes[parseInt(m[1], 16)] = Number(m[2]);
  return bytes;
};
const BOUNDS_LINE = /^\[mods\] bounds: (\d+) bound word\(s\), (\d+) end word\(s\) at 0x([0-9A-F]{8}); (\d+) widened(.*)$/m;
const QUIRK_FLAGS_LINE = /^\[mods\] quirk flags: (\d+) flag table\(s\), (\d+) split table\(s\), (\d+) mask table\(s\); (\d+) quirk row\(s\) read them \((\d+) kept as code\), (\d+) instruction\(s\) rewritten; (\d+) byte\(s\) \/ word\(s\) differ from the vanilla sets$/m;
const QUIRK_PROBE = ['flag:character:flag_200:0x0-0x17', 'flag:character:third_super:0x0-0x17', 'words'].join(',');
// The texman step count (802CC454) widens with its copy in every relocated build: 3 -> 11 (G7, R5w).
const TEXMAN_WIDENED = '0x802CC454 texman_slot entries/write (copy steps) 0x3 -> 0xB';

gameTest('quirk-edit: quirk-edit sets flag_200 for Luffy (IsChara12Flag200 answers for 0x0 and 0xC, the eq quirk at 80093A14) and clears his third_super byte, with the golden fresh save; off: 0xC only, every word and table vanilla', async () => {
  const p = [];
  const extraEnv = { OPGA_TEST_QUIRK_PROBE: 'flag_200', OPGA_TEST_TABLE_PROBE: QUIRK_PROBE };
  const on = await freshSaveRun('quirk-edit', { fixture: 'quirk-edit', enabled: ['quirk-edit'], extraEnv });
  const off = await freshSaveRun('quirk-edit-off', { extraEnv });
  for (const [label, { res, gci }, ids, luffy] of [['mod on', on, '0x0, 0xC', 1], ['mod off', off, '0xC', 0]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: no "quick start: new save written"`);
    const found = quirkIds(res.output);
    const bounds = res.output.match(BOUNDS_LINE), flags = res.output.match(QUIRK_FLAGS_LINE);
    console.log(`      ${label}: IsChara12Flag200 returns 1 for {${found ?? '-'}}; ${bounds?.[0] ?? 'no bounds line'}; ${flags?.[0] ?? 'no quirk flags line'}`);
    if (found !== ids) p.push(`${label}: IsChara12Flag200 returns 1 for {${found ?? 'not probed'}}, not {${ids}}`);
    if (!bounds) p.push(`${label}: no "[mods] bounds:" line`);
    else if (bounds[4] !== '1' || bounds[5] !== `: ${TEXMAN_WIDENED}`) p.push(`${label}: the widened words are ${bounds[5] || 'none'} (only texman's steps without entries)`);
    if (!flags) p.push(`${label}: no "[mods] quirk flags:" line`);
    else if (label === 'mod off' && flags[7] !== '0') p.push(`mod off: ${flags[7]} flag byte(s) differ from the vanilla sets`);
    else if (label === 'mod on' && flags[7] !== '2') p.push(`mod on: ${flags[7]} flag byte(s) differ from the vanilla sets, not 2 (flag_200 and third_super of Luffy)`);
    const f200 = flagBytes(res.output, 'first frame', 'character.flag_200'), third = flagBytes(res.output, 'first frame', 'character.third_super');
    if (f200[0] !== luffy || f200[0xC] !== 1 || f200[1] !== 0) p.push(`${label}: flag_200 bytes 0 / 1 / 0xC = ${f200[0]} / ${f200[1]} / ${f200[0xC]}`);
    if (third[0] !== 1 - luffy || third[1] !== 1 || third[0xA] !== 1 || third[6] !== 0) p.push(`${label}: third_super bytes 0 / 1 / 6 / 0xA = ${third[0]} / ${third[1]} / ${third[6]} / ${third[0xA]}`);
    const words = [...res.output.matchAll(/^\[mods\] table probe \(first frame\) word (0x[0-9A-F]{8}) (\S+) (\S+) vanilla (0x[0-9A-F]+) = (0x[0-9A-F]+)$/gm)];
    const changed = words.filter((m) => m[4] !== m[5]).map((m) => `${m[1]} ${m[4]} -> ${m[5]}`);
    if (words.length < 40) p.push(`${label}: the words probe listed ${words.length} word(s)`);
    if (changed.join() !== '0x802CC454 0x3 -> 0xB') p.push(`${label}: words that differ from vanilla: ${changed.join(', ') || 'none'}`);
    if (!gci) p.push(`${label}: no ${FRESH_SAVE_GCI}`);
    else if (freshSaveHash(gci).sha256 !== FRESH_SAVE_GOLDEN) p.push(`${label}: the fresh save's record hash is not the golden one (a quirk flag reached the card)`);
  }
  if (!on.res.report.includes('| `vanilla:luf` | `flag_200` | true | the vanilla value false | `quirk-edit` |')) p.push('mod on: the report has no Flags row for flag_200');
  return [p, { ...on.res, seconds: on.res.seconds + off.res.seconds }];
});

// The battle route's pause presses (START at 128 s, A on its first row, Command Chart, at 130.5 s) on the direct entry,
// counted from the moment the round runs.
const DIRECT_CHART_PAD = '+2:START:0.2;+4.5:A:0.2';
// Mean absolute difference between two boxes of one capture (box b = box a moved by the offset of b's corner).
function boxPairDifference(file, a, b) {
  const p = readPng(file);
  const x0 = Math.floor(p.width * a[0]), x1 = Math.ceil(p.width * a[2]), y0 = Math.floor(p.height * a[1]), y1 = Math.ceil(p.height * a[3]);
  const dx = Math.round(p.width * (b[0] - a[0])), dy = Math.round(p.height * (b[1] - a[1]));
  let sum = 0, n = 0;
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const i = (y * p.width + x) * p.channels, j = ((y + dy) * p.width + x + dx) * p.channels;
      for (let c = 0; c < 3; c++) sum += Math.abs(p.pixels[i + c] - p.pixels[j + c]);
      n += 3;
    }
  }
  return sum / n;
}
// The left end of the Command Chart's button boxes on the 1280x960 capture (fractions): the Super Attack rows 1-3 (the
// third is Luffy's Gum Gum Hammer, drawn only when third_super is set). A drawn row's box looks like the row above it.
const CHART_SUPER_ROWS = [[0.04, 0.385, 0.095, 0.428], [0.04, 0.452, 0.095, 0.495], [0.04, 0.52, 0.095, 0.563]];

// Horizontal bands of a capture (fractions of the height) whose mean difference is at least `min`.
const differingBands = (a, b, bands = 25, min = 4) => {
  const out = [];
  for (let i = 0; i < bands; i++) {
    const d = boxDifference(a, b, [0, i / bands, 1, (i + 1) / bands]);
    if (d !== null && d >= min) out.push([i, d]);
  }
  return out;
};

gameTest('quirk-chart: with quirk-edit (third_super = false for Luffy) the Command Chart lacks the third Super row the vanilla chart shows (the tree at 80162E98)', async () => {
  const p = [];
  const { userData } = makeGameRoot('quirk-chart', 'quirk-edit', ['quirk-edit'], { skipLogos: false, skipMovie: false });
  const options = (prefix) => ({ headless: false, until: CHEATS_READY, shots: { prefix, times: [4.5, 5.5] }, pad: DIRECT_CHART_PAD, killMs: 120000,
    extraEnv: { OPGA_TEST_TABLE_PROBE: 'flag:character:third_super:0x0-0x0', OPGA_TEST_ENTER: 'versus' } });
  writeDirectConfig(userData, ['quirk-edit']);
  const on = await runGameTwice(userData, options('chart_on_'));
  writeDirectConfig(userData, []);
  const off = await runGameTwice(userData, options('chart_off_'));
  const shot = (res, prefix, t) => res.captured.find((f) => f.endsWith(`${prefix}${t}.png`));
  for (const [label, res, luffy] of [['mod on', on, 0], ['mod off', off, 1]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: no pause menu (no "cheats_menu: ... labels made")`);
    const third = flagBytes(res.output, 'first frame', 'character.third_super');
    if (third[0] !== luffy) p.push(`${label}: Luffy's third_super byte is ${third[0]}, not ${luffy}`);
  }
  // The stage (random) differs between the runs, so each capture is judged on its own: the third Super row's box
  // against the second's (a drawn row: a few units; the background: far more), the second against the first as the control.
  for (const [label, res, prefix, third] of [['mod on', on, 'chart_on_', false], ['mod off', off, 'chart_off_', true]]) {
    for (const t of [4.5, 5.5]) {
      const file = shot(res, prefix, t);
      if (!file) { p.push(`${label}: no Command Chart capture at ${t} s`); continue; }
      const row3 = boxPairDifference(file, CHART_SUPER_ROWS[1], CHART_SUPER_ROWS[2]), row2 = boxPairDifference(file, CHART_SUPER_ROWS[0], CHART_SUPER_ROWS[1]);
      console.log(`      ${label} (${t} s): Super row 3 against row 2 ${row3.toFixed(1)}, row 2 against row 1 ${row2.toFixed(1)}; ${file}`);
      if (row2 > 8) p.push(`${label} (${t} s): the Super rows 1 and 2 differ by ${row2.toFixed(1)} (not the Command Chart?)`);
      if (third && row3 > 12) p.push(`${label} (${t} s): no third Super row (row 3 against row 2 ${row3.toFixed(1)})`);
      if (!third && row3 < 15) p.push(`${label} (${t} s): a third Super row is drawn (row 3 against row 2 ${row3.toFixed(1)})`);
    }
  }
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// The direct entry (in place of the battle route to Proceed!): the autoload's end queues the Versus character select
// (3, 8) with the route's settings block; the select is up about 3 s after the scene change.
const SELECT_TIMES = [4, 4.6];
const DIRECT_SELECT = /^\[test-entry\] scene \(3, 0x8\) queued$/m;

// The Versus fighter select's character grid (the six rows of portraits and DATA1-4 between the two strips), as a fraction
// of the capture: everything around it animates (the fire) or scrolls (the help line).
const SELECT_GRID = [0.32, 0.15, 0.68, 0.85];

gameTest('hidden-select: registry-probe\'s hidden fighter and stage draw nothing: the Versus fighter select equals the no-mod one; the bounds log the widened rows (character ids / read 0x21)', async () => {
  const p = [];
  const { userData } = makeGameRoot('hidden-select', 'registry-probe', ['registry-probe'], { skipLogos: false, skipMovie: false });
  const options = (prefix) => ({ headless: false, until: DIRECT_SELECT, shots: { prefix, times: SELECT_TIMES }, pad: '', killMs: 90000,
    extraEnv: { OPGA_TEST_ENTER: 'fighter_select' } });
  writeDirectConfig(userData, ['registry-probe']);
  const on = await runGameTwice(userData, options('select_on_'));
  writeDirectConfig(userData, []);
  const off = await runGameTwice(userData, options('select_off_'));
  for (const [label, res] of [['mod on', on], ['mod off', off]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the route did not reach Proceed!`);
  }
  const bounds = on.output.match(BOUNDS_LINE);
  console.log(`      mod on: ${bounds?.[0] ?? 'no bounds line'}`);
  if (!bounds) p.push('mod on: no "[mods] bounds:" line');
  else {
    for (const at of ['0x8018F740', '0x80174C14', '0x80191990', '0x801932A4']) {
      if (!bounds[5].includes(`${at} character ids/read 0x18 -> 0x21`)) p.push(`mod on: the bounds line does not widen ${at} to 0x21`);
    }
    if (!bounds[5].includes('0x80064190 stage entries/order 0x22 -> 0x23')) p.push('mod on: the stage hooks search does not count the hidden stage\'s record (0x22 -> 0x23)');
    if (/0x801BA3C8|0x801C14AC|0x801DF208/.test(bounds[5])) p.push('mod on: a write or order-table row was widened');
  }
  const offBounds = off.output.match(BOUNDS_LINE);
  if (!offBounds || offBounds[4] !== '1') p.push(`mod off: ${offBounds?.[0] ?? 'no bounds line'} (only texman's steps widen)`);
  if (!on.report.includes('\n### Bounds\n\n') || !on.report.includes('| `0x8018F740` | `character` | ids/read | 0x18 | 0x21 |')) p.push('mod on: the report has no Bounds row for 0x8018F740');
  const shot = (res, prefix, t) => res.captured.find((f) => f.endsWith(`${prefix}${t}.png`));
  const [t1, t2] = SELECT_TIMES;
  const a = shot(on, 'select_on_', t1), b = shot(off, 'select_off_', t1), a2 = shot(on, 'select_on_', t2), b2 = shot(off, 'select_off_', t2);
  if (!a || !b || !a2 || !b2) p.push('no pair of fighter select captures');
  else {
    // Only the character grid is compared: the fire at the sides animates and the help line at the bottom scrolls, so
    // the whole frame differs between two runs by their timing alone (P150: mean 2.36, band 22 the help line).
    const grid = boxDifference(a, b, SELECT_GRID), grid2 = boxDifference(a2, b2, SELECT_GRID);
    const whole = boxDifference(a, b, [0, 0, 1, 1]);
    const [gx0, gy0, gx1, gy1] = SELECT_GRID;
    const rows = [];
    for (let i = 0; i < 14; i++) {
      const d = boxDifference(a, b, [gx0, gy0 + (gy1 - gy0) * i / 14, gx1, gy0 + (gy1 - gy0) * (i + 1) / 14]);
      if (d !== null && d >= 3) rows.push([i, d]);
    }
    console.log(`      fighter select on / off, character grid: mean difference ${grid?.toFixed(2)} at ${t1} s, ${grid2?.toFixed(2)} at ${t2} s; grid rows over 3: ${rows.map(([i, d]) => `${i} (${d.toFixed(1)})`).join(', ') || 'none'} (whole frame ${whole?.toFixed(2)}, not compared); ${a}, ${b}`);
    if (grid === null || grid2 === null || grid > 1 || grid2 > 1 || rows.length) p.push(`the character grid with registry-probe differs from the no-mod one (${grid?.toFixed(2)} / ${grid2?.toFixed(2)}, ${rows.length} row(s) over 3)`);
  }
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

// The guard build (G17): every "[tables] guard: ..." line is a read or write of an original table the map missed.
const guardMisses = (out) => [...out.matchAll(/^\[tables\] guard: (0x[0-9A-F]{8}) reaches (0x[0-9A-F]{8}) in (\S+) \(row (\d+) \+0x([0-9A-F]+)\)(.*)$/gm)]
  .map((m) => ({ pc: m[1], ea: m[2], table: m[3], row: Number(m[4]), offset: m[5], fatal: /FATAL/.test(m[6]) }));
const guardSummary = (label, res, p) => {
  if (!/^\[tables\] \d+ of \d+ copies filled .*; table guard on(;|$)/m.test(res.output)) p.push(`${label}: not a guard build (no "... table guard on" fill line)`);
  const misses = guardMisses(res.output);
  console.log(`      ${label}: ${misses.length} guard miss(es)${misses.length ? ': ' + misses.slice(0, 12).map((m) => `${m.pc} -> ${m.ea} ${m.table} row ${m.row}${m.fatal ? ' FATAL' : ''}`).join('; ') : ''}`);
  for (const m of misses) p.push(`${label}: guard miss at ${m.pc}: ${m.ea} in ${m.table} row ${m.row} +0x${m.offset}${m.fatal ? ' (writable, fatal)' : ''}`);
};

// Phase 5 step 1 (docs/mod-system-phase5.md H5, H14; fixture stage-base: registry stages stage-base:arena 0x40, base
// vanilla:arb_a, and stage-base:drum 0x41, base vanilla:drm_a). Direct entry versus:stage=<id>, OPGA_TEST_STAGE_PROBE
// (mods/stage_probe.h) at fight frame 180 (about 3 s after the round runs), the round ended by ko:p2@frames=600.
const STAGE_PROBE_FRAMES = 180;
function stageProbe(out) {
  const head = out.match(/^\[stage-probe\] fight frame (\d+): parameter \+0x10 (0x[0-9A-F]+), StageMan \+4 (0x[0-9A-F]+)/m);
  const hit = out.match(/^\[stage-probe\] hit stage: setup table (0x[0-9A-F]+), face-hit callback (0x[0-9A-F]+)$/m);
  return {
    frame: head ? Number(head[1]) : null, param: head?.[2] ?? null, stage: head?.[3] ?? null,
    record: out.match(/^\[stage-probe\] StageMan \+0x1C record: (.*)$/m)?.[1].split(' ') ?? null,
    same: out.match(/^\[stage-probe\] slots equal the vanilla record of: (.*)$/m)?.[1].split(' ') ?? null,
    files: out.match(/^\[stage-probe\] stage\.files 0x[0-9A-F]+: (.*)$/m)?.[1] ?? null,
    light: out.match(/^\[stage-probe\] light colour: (.*)$/m)?.[1] ?? null,
    side: out.match(/^\[stage-probe\] side value \(type 4\): (0x[0-9A-F]+)$/m)?.[1] ?? null,
    setup: hit?.[1] ?? null, faceHit: hit?.[2] ?? null,
    flags: out.match(/^\[stage-probe\] flags 0x[0-9A-F]+ \(\d+ stage flag tables\): (.*)$/m)?.[1] ?? null,
    requests: [...out.matchAll(/^\[stage-probe\] loader request: stage (0x[0-9A-F]+) slot (\d+) "([^"]*)"/gm)].map((m) => `${m[1]} ${m[2]} ${m[3]}`),
  };
}
async function stageRun(name, stage) {
  const { userData } = makeGameRoot(name, 'stage-base', ['stage-base'], { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, ['stage-base']);
  const env = { OPGA_TEST_ENTER: `versus:stage=${stage}`, OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_STAGE_PROBE: String(STAGE_PROBE_FRAMES),
    OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 120000, extraEnv: env });
  const probe = stageProbe(res.output);
  console.log(`      ${name}: stage ${probe.stage ?? '-'} (parameter ${probe.param ?? '-'}) at fight frame ${probe.frame ?? '-'}; slots of ${probe.same?.join(' ') ?? '-'}; ` +
    `requests ${probe.requests.join(', ') || '-'}; flags ${probe.flags ?? '-'}; setup ${probe.setup ?? '-'} face-hit ${probe.faceHit ?? '-'}; side ${probe.side ?? '-'}; light ${probe.light ?? '-'}; ${res.seconds.toFixed(1)} s`);
  return { res, probe };
}
function stageCommon(label, { res, probe }, id, p) {
  gameCommon(res, p);
  if (!res.seen) p.push(`${label}: no battle.end (ko:p2@frames=600)`);
  if (probe.stage !== id || probe.param !== id) p.push(`${label}: StageMan +4 ${probe.stage} / parameter +0x10 ${probe.param}, not ${id}`);
  if (probe.frame !== STAGE_PROBE_FRAMES) p.push(`${label}: the probe reported at fight frame ${probe.frame}`);
  if (!probe.record || probe.record.length !== 19 || probe.record[0] !== id) p.push(`${label}: StageMan +0x1C record ${probe.record?.join(' ') ?? 'missing'} (word 0 not ${id})`);
  if (!/ko P2 \(frames 600/.test(res.output)) p.push(`${label}: no "[test-entry] force: ko P2 (frames 600" line`);
}

gameTest('stage-base: versus:stage=0x40 (stage-base:arena, base arb_a) runs arb_a\'s hook record, files and quirk flags, as a run on 0xA does; the round ends by ko:p2@frames=600', async () => {
  const p = [];
  const ext = await stageRun('stage-base', '0x40');
  const base = await stageRun('stage-base-0a', '0xA');
  stageCommon('0x40', ext, '0x40', p);
  stageCommon('0xA', base, '0xA', p);
  if (!registryLine('stage', '0x40', 'stage-base:arena', 'assigned').test(ext.res.output)) p.push('0x40: no "[mods] registry stage 0x40 = stage-base:arena (assigned" line');
  const a = ext.probe, b = base.probe;
  if (!a.record || !b.record || a.record.slice(1).join(' ') !== b.record.slice(1).join(' ')) p.push('0x40: StageMan +0x20..+0x64 are not the 18 words of the 0xA run');
  if (!a.same?.includes('0xA')) p.push(`0x40: the slots equal the vanilla record(s) ${a.same?.join(' ') ?? '-'}, not arb_a's`);
  if (!a.files || a.files !== b.files || !a.files.startsWith('0 "stage/arb_a_0.pac"') || !a.files.includes('3 "stage/arb_a_9.pac"')) p.push(`0x40: stage.files ${a.files} (0xA: ${b.files})`);
  if (!a.requests.includes('0x40 0 stage/arb_a_0.pac')) p.push(`0x40: the loader did not ask for stage/arb_a_0.pac with 0x40 (${a.requests.join(', ') || 'no request'})`);
  if (!b.requests.includes('0xA 0 stage/arb_a_0.pac')) p.push(`0xA: the loader did not ask for stage/arb_a_0.pac (${b.requests.join(', ') || 'no request'})`);
  if (!a.flags || a.flags !== b.flags || !a.flags.split(' ').includes('as:0xA=1') || !a.flags.split(' ').includes('face_hit=1')) p.push(`0x40: flags ${a.flags} (0xA: ${b.flags}; as:0xA=1 and face_hit=1 expected)`);
  if (a.side === null || a.side !== b.side) p.push(`0x40: side value ${a.side} (0xA: ${b.side})`);
  if (a.light === null || a.light !== b.light) p.push(`0x40: light colour ${a.light} (0xA: ${b.light})`);
  if (a.setup !== b.setup || a.faceHit !== b.faceHit || a.faceHit !== '0x1' || a.setup !== '0x0') p.push(`0x40: setup table ${a.setup} / face-hit ${a.faceHit} (0xA: ${b.setup} / ${b.faceHit}; 0x0 / 0x1 expected)`);
  return [p, { ...ext.res, seconds: ext.res.seconds + base.res.seconds }];
});

gameTest('stage-base-drm: versus:stage=0x41 (stage-base:drum, base drm_a) has face_hit 1 and reaches HitStage::SetFaceHitCallback(1), with drm_a\'s record and files', async () => {
  const p = [];
  const drm = await stageRun('stage-base-drm', '0x41');
  stageCommon('0x41', drm, '0x41', p);
  const a = drm.probe;
  if (!registryLine('stage', '0x41', 'stage-base:drum', 'assigned').test(drm.res.output)) p.push('0x41: no "[mods] registry stage 0x41 = stage-base:drum (assigned" line');
  if (!a.same?.includes('0x8')) p.push(`0x41: the slots equal the vanilla record(s) ${a.same?.join(' ') ?? '-'}, not drm_a's`);
  if (!a.requests.includes('0x41 0 stage/drm_a_0.pac')) p.push(`0x41: the loader did not ask for stage/drm_a_0.pac with 0x41 (${a.requests.join(', ') || 'no request'})`);
  const flags = a.flags?.split(' ') ?? [];
  if (!flags.includes('face_hit=1') || !flags.includes('as:0x8=1') || flags.includes('as:0xA=1')) p.push(`0x41: flags ${a.flags} (face_hit=1 and as:0x8=1, no as:0xA)`);
  // StageObjType::GetSideValue(4): drm_a is side 0 of type 4 (0x80347C2C[8] = 0xC); without the split it read the caller's r31.
  if (a.side !== '0xC') p.push(`0x41: side value (type 4) ${a.side}, not drm_a's 0xC`);
  if (a.faceHit !== '0x1') p.push(`0x41: the face-hit callback word is ${a.faceHit}, not 0x1 (SetFaceHitCallback(1) for drm_a's face_hit)`);
  // Phase 5 step 2 (H6): GetStageLightColor answers the base's case (drm_a: 195 147 199 255, not the default white).
  if (a.light !== '195 147 199 255') p.push(`0x41: light colour ${a.light}, not drm_a's 195 147 199 255`);
  return [p, drm.res];
});

// ---- phase 6 step 1: the extended fighter plays as its base ----
// docs/mod-system-phase6.md I4, I16, step 1 (fixture chara-base: chara-base:luf 0x20, base vanilla:luf, and
// chara-base:uso 0x21, base vanilla:uso). Direct entry versus:p1=<string id>, OPGA_TEST_CHARA_PROBE (mods/chara_probe.h)
// at fight frame 180, the round ended by ko:p2@frames=600, headless.
//   - chara-base: P1 chara-base:luf against the CPU vanilla:luf (p2=0): P1 +0xC 0x20, code "x20" (step 2: the canonical
//     code; before it "luf"), the pack requests chara/x20_1p_c.pac, _1p_a, _1p_b in that order, model variant, sound offset, table entry, the rows of the
//     relocated tables and the character flags equal P2's (id 0) and every id-filled table's row equals vanilla row 0;
//     a second run with p1costume=1 asks for chara/luf_2p_b.pac (the pack_b_per_costume rows: 0x20 asked _1p_b before),
//     and its P2 chara-base:zflat (0x22, base luf, [flags] pack_b_per_costume = false) with p2costume=1 asks for
//     luf_2p_a.pac but luf_1p_b.pac (the flag drives the rewritten tree);
//   - chara-base-cpu: P2 chara-base:uso as the CPU (level 1): the round runs 600 frames without a fault, P2 +0xC 0x21,
//     code "uso", uso_1p_c / _a / _b, firearm_own_slot and pack_b_per_costume set for 0x21.
const CHARA_PROBE_FRAMES = 180;
// Phase 6 step 2 (I2): the code rows hold the canonical x<id>, not the base's code.
const CANONICAL_CODE_ROWS = ['code', 'code_copy'];
function charaProbe(out) {
  const fighter = (n) => {
    const head = out.match(new RegExp(`^\\[chara-probe\\] P${n}: \\+0xC (0x[0-9A-F]+) \\+0x10 (0x[0-9A-F]+) \\+0x1C (0x[0-9A-F]+) code "([^"]*)" model variant (0x[0-9A-F]+) sound offset (0x[0-9A-F]+) table entry (0x[0-9A-F]+)$`, 'm'));
    const rows = {};
    for (const m of out.matchAll(new RegExp(`^\\[chara-probe\\] P${n} row (character\\.[a-z_0-9]+): (.*)$`, 'gm'))) rows[m[1]] = m[2];
    const same = {};
    for (const part of (out.match(new RegExp(`^\\[chara-probe\\] P${n} rows equal vanilla: (.*)$`, 'm'))?.[1] ?? '').split(' ')) {
      const eq = part.indexOf('=');
      if (eq > 0) same[part.slice(0, eq)] = part.slice(eq + 1).split('|');
    }
    return {
      id: head?.[1] ?? null, costume: head?.[2] ?? null, variant: head?.[3] ?? null, code: head?.[4] ?? null,
      model: head?.[5] ?? null, sound: head?.[6] ?? null, entry: head?.[7] ?? null, rows, same,
      flags: out.match(new RegExp(`^\\[chara-probe\\] P${n} flags 0x[0-9A-F]+ \\(\\d+ character flag tables\\): (.*)$`, 'm'))?.[1] ?? null,
      requests: [...out.matchAll(new RegExp(`^\\[chara-probe\\] pack request: P${n} slot \\d letter ([a-d?]) id (0x[0-9A-F]+) costume 0x[0-9A-F]+ "([^"]*)"$`, 'gm'))].map((m) => `${m[2]} ${m[3]}`),
    };
  };
  const frame = out.match(/^\[chara-probe\] fight frame (\d+)$/m);
  return { frame: frame ? Number(frame[1]) : null, p1: fighter(1), p2: fighter(2) };
}
async function charaRun(name, enter) {
  const { userData } = makeGameRoot(name, 'chara-base', ['chara-base'], { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, ['chara-base']);
  const env = { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_CHARA_PROBE: String(CHARA_PROBE_FRAMES),
    OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 120000, extraEnv: env });
  const probe = charaProbe(res.output);
  const show = (f) => `${f.id ?? '-'} "${f.code ?? '-'}" costume ${f.costume ?? '-'} model ${f.model ?? '-'}; requests ${f.requests.join(', ') || '-'}; flags ${f.flags ?? '-'}`;
  console.log(`      ${name}: fight frame ${probe.frame ?? '-'}; P1 ${show(probe.p1)}; P2 ${show(probe.p2)}; ${res.seconds.toFixed(1)} s`);
  return { res, probe };
}
function charaCommon(label, { res, probe }, p) {
  gameCommon(res, p);
  if (!res.seen) p.push(`${label}: no battle.end (ko:p2@frames=600)`);
  if (probe.frame !== CHARA_PROBE_FRAMES) p.push(`${label}: the probe reported at fight frame ${probe.frame}`);
  if (!/ko P2 \(frames 600/.test(res.output)) p.push(`${label}: no "[test-entry] force: ko P2 (frames 600" line`);
}
// The fighter plays as its base: the getters, the named rows and the flags equal the base's (here: the other fighter
// of the same run, or a vanilla row), and every id-filled character table's row equals vanilla row `base`.
function charaAsBase(label, f, base, baseId, p) {
  for (const k of ['model', 'sound', 'entry']) if (f[k] === null || f[k] !== base[k]) p.push(`${label}: ${k} ${f[k]} (base ${base[k]})`);
  for (const [name, row] of Object.entries(base.rows)) if (name !== 'character.code' && f.rows[name] !== row) p.push(`${label}: row ${name} ${f.rows[name]} (base ${row})`);
  if (!Object.keys(f.rows).length) p.push(`${label}: no row lines`);
  if (f.flags === null || f.flags !== base.flags) p.push(`${label}: flags ${f.flags} (base ${base.flags})`);
  const tables = Object.keys(f.same);
  if (tables.length < 20) p.push(`${label}: ${tables.length} id-filled character tables in the probe`);
  const off = tables.filter((t) => !CANONICAL_CODE_ROWS.includes(t) && !f.same[t].includes(baseId));
  if (off.length) p.push(`${label}: rows not equal to vanilla ${baseId}: ${off.map((t) => `${t}=${f.same[t].join('|')}`).join(' ')}`);
}

gameTest('chara-base: versus:p1=chara-base:luf (0x20, base luf) loads x20_1p_c / _a / _b (Luffy\'s bytes under the canonical code) and holds Luffy\'s rows and flags; with p1costume=1 it asks for x20_2p_b.pac (pack_b_per_costume)', async () => {
  const p = [];
  const run = await charaRun('chara-base', 'versus:p1=chara-base:luf,p2=0');
  charaCommon('costume 0', run, p);
  const a = run.probe.p1, b = run.probe.p2;
  if (!registryLine('character', '0x20', 'chara-base:luf', 'assigned').test(run.res.output)) p.push('no "[mods] registry character 0x20 = chara-base:luf (assigned" line');
  if (!/^\[test-entry\] p1 chara-base:luf = 0x20$/m.test(run.res.output)) p.push('no "[test-entry] p1 chara-base:luf = 0x20" line');
  if (a.id !== '0x20' || a.code !== 'x20' || b.id !== '0x0') p.push(`P1 +0xC ${a.id} code ${a.code}, P2 +0xC ${b.id} (0x20 "x20" / 0x0 expected)`);
  const want = ['0x20 chara/x20_1p_c.pac', '0x20 chara/x20_1p_a.pac', '0x20 chara/x20_1p_b.pac'];
  if (a.requests.slice(0, 3).join(', ') !== want.join(', ')) p.push(`P1 requests ${a.requests.join(', ') || 'none'} (${want.join(', ')} expected, in that order)`);
  charaAsBase('P1 0x20', a, b, '0x0', p);
  const flags = (a.flags ?? '').split(' ');
  for (const f of ['pack_b_per_costume=1', 'gum_gum_storm=1', 'third_super=1', 'variant_e_self=1']) if (!flags.includes(f)) p.push(`P1 flags ${a.flags}: no ${f}`);
  const two = await charaRun('chara-base-c1', 'versus:p1=chara-base:luf,p1costume=1,p2=chara-base:zflat,p2costume=1');
  charaCommon('costume 1', two, p);
  const c = two.probe.p1;
  if (c.id !== '0x20' || c.costume !== '0x1') p.push(`costume 1: P1 +0xC ${c.id} +0x10 ${c.costume}`);
  const want1 = ['0x20 chara/x20_1p_c.pac', '0x20 chara/x20_2p_a.pac', '0x20 chara/x20_2p_b.pac'];
  if (c.requests.slice(0, 3).join(', ') !== want1.join(', ')) p.push(`costume 1: P1 requests ${c.requests.join(', ') || 'none'} (${want1.join(', ')} expected)`);
  const z = two.probe.p2;
  const wantZ = ['0x22 chara/x22_1p_c.pac', '0x22 chara/x22_2p_a.pac', '0x22 chara/x22_1p_b.pac'];
  if (z.id !== '0x22' || z.requests.slice(0, 3).join(', ') !== wantZ.join(', ')) p.push(`costume 1: P2 (zflat) +0xC ${z.id} requests ${z.requests.join(', ') || 'none'} (${wantZ.join(', ')} expected)`);
  if ((z.flags ?? '').split(' ').includes('pack_b_per_costume=1')) p.push(`P2 (zflat) flags ${z.flags}: pack_b_per_costume not cleared`);
  return [p, { ...run.res, seconds: run.res.seconds + two.res.seconds }];
});

gameTest('chara-base-cpu: versus:p2=chara-base:uso (0x21, base uso) as the CPU runs 600 fight frames without a fault, with Usopp\'s packs, rows and firearm_own_slot', async () => {
  const p = [];
  const run = await charaRun('chara-base-cpu', 'versus:p1=0,p2=chara-base:uso,p2cpu=1');
  charaCommon('chara-base-cpu', run, p);
  const u = run.probe.p2;
  if (!registryLine('character', '0x21', 'chara-base:uso', 'assigned').test(run.res.output)) p.push('no "[mods] registry character 0x21 = chara-base:uso (assigned" line');
  if (u.id !== '0x21' || u.code !== 'x21') p.push(`P2 +0xC ${u.id} code ${u.code} (0x21 "x21" expected)`);
  const want = ['0x21 chara/x21_1p_c.pac', '0x21 chara/x21_1p_a.pac', '0x21 chara/x21_1p_b.pac'];
  if (u.requests.slice(0, 3).join(', ') !== want.join(', ')) p.push(`P2 requests ${u.requests.join(', ') || 'none'} (${want.join(', ')} expected)`);
  const flags = (u.flags ?? '').split(' ');
  for (const f of ['firearm_own_slot=1', 'pack_b_per_costume=1']) if (!flags.includes(f)) p.push(`P2 flags ${u.flags}: no ${f}`);
  if (flags.includes('gum_gum_storm=1')) p.push(`P2 flags ${u.flags}: gum_gum_storm set for Usopp's fighter`);
  const off = Object.keys(u.same).filter((t) => !CANONICAL_CODE_ROWS.includes(t) && !u.same[t].includes('0x3'));
  if (Object.keys(u.same).length < 20 || off.length) p.push(`P2 rows not equal to vanilla 0x3: ${off.join(' ') || `(${Object.keys(u.same).length} tables)`}`);
  return [p, run.res];
});

// ---- phase 6 step 10: AI providers (fixture ai-script: ai-script and ai-vanilla; fixture chara-base) ----
// docs/mod-system-phase6.md I8, I11, step 10. Direct entry versus with the CPU as P2 (level 4) and P1 human and idle,
// OPGA_TEST_CHARA_PROBE (its AI lines: each pick of SelectAttack / SelectChaseAttack as it returns 1, the counts at
// battle.ko, each change of the mode), OPGA_TRACE_AI, ko:p2@frames=600, headless.
//   - ai-script: ai.choose_command answers attack 1 / step 0xB for vanilla:luf: every pick of P2 is attack 1 step 0xB and
//     the answers count equals the picks; ai.tick counts P2's CpuAI::Update calls exactly and none for P1; ai.select_mode
//     answers mode 4 for the first 120 updates (AI_MAN +0x192 0 -> 4 at update 1, 4 -> 0 at update 121, the game's
//     Versus mode 0 after); ai.choose_target answers 0 for P2's first 100 ChooseTarget calls (the plan does not run), then
//     the game's answer: the calls equal the probe's, the 1s the script saw equal the calls that returned 1;
//   - ai-identity: without a mod the CPU's picks are the game's own (more than one attack id, every one a pair of the
//     table of mods/points/ai.cpp, no mode change); with ai-vanilla (every provider returns vanilla()) the adapters
//     replace no pick and no mode (0 answers) while every provider runs (select_mode and the tick once per update,
//     choose_target once per call), and the picks again are pairs of the table with more than one attack id. Since P189
//     the run is also compared call by call: each provider logs what its vanilla() returned (numbered as the calls
//     enter) and runs it exactly once per call; every choose_command call's vanilla() pick equals the probe's pick line
//     of the same call number (no line for "no attack"), every choose_target call whose vanilla() returned 1 is a probe
//     "ai target" line of the same number and plan and the other way round, the vanilla() mode changes are the probe's
//     mode lines and the last vanilla() mode is the mode at the KO. Two runs do not pick alike (the first pick came at AI update 215 in one run and 196 in another, with rand's state set at
//     the first update), so the runs are not compared pick by pick;
//   - ai-extended: P2 chara-base:uso (0x21, base uso) as the CPU: ChooseTarget / ChooseTargetAndAttack run with Usopp's
//     id (target swaps = target calls), 600 fight frames without a fault.
// The pairs (attack id/step) of CpuAI::SelectAttack and SelectChaseAttack (kPairs of mods/points/ai.cpp).
const AI_PAIRS = new Set(['0x2/0xB', '0x5/0xB', '0x1/0xB', '0x4/0xB', '0x6/0xB', '0x7/0xB', '0x0/0xB', '0x3/0xB', '0x8/0xB',
  '0x0/0x12', '0x1/0x12', '0x2/0x12', '0x7/0x12', '0x4/0x12', '0x5/0x12', '0x3/0xE', '0x4/0xE', '0x0/0xE', '0x1/0xE', '0x2/0xE', '0x7/0xE']);
function aiProbe(out) {
  const picks = (n) => [...out.matchAll(new RegExp(`^\\[chara-probe\\] ai pick: P${n} (select_attack|select_chase_attack) fighter (0x[0-9A-F]+) attack (0x[0-9A-F]+) step (0x[0-9A-F]+) at update (\\d+) call (\\d+)$`, 'gm'))]
    .map((m) => ({ kind: m[1], fighter: m[2], attack: m[3], step: m[4], update: Number(m[5]), call: Number(m[6]) }));
  const counts = (n) => {
    const m = out.match(new RegExp(`^\\[chara-probe\\] ai P${n}: updates (\\d+) picks (\\d+) command answers (\\d+) target calls (\\d+) target swaps (\\d+) target handled (\\d+) mode answers (\\d+) mode (0x[0-9A-F]+|-) picker calls (\\d+)$`, 'm'));
    return m ? { updates: Number(m[1]), picks: Number(m[2]), answers: Number(m[3]), targets: Number(m[4]), swaps: Number(m[5]),
      handled: Number(m[6]), modeAnswers: Number(m[7]), mode: m[8], pickerCalls: Number(m[9]) } : null;
  };
  const modes = (n) => [...out.matchAll(new RegExp(`^\\[chara-probe\\] ai mode: P${n} (0x[0-9A-F]+ -> 0x[0-9A-F]+ at update \\d+)$`, 'gm'))].map((m) => m[1]);
  const targets = (n) => [...out.matchAll(new RegExp(`^\\[chara-probe\\] ai target: P${n} call (\\d+) plan (\\d) returned 1$`, 'gm'))].map((m) => `${m[1]} plan ${m[2]}`);
  return { p1: picks(1), p2: picks(2), c1: counts(1), c2: counts(2), m2: modes(2), t2: targets(2) };
}
async function aiRun(name, fixture, enabled, enter) {
  const { userData } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_CHARA_PROBE: '600',
    OPGA_TEST_BATTLE_PROBE: '1', OPGA_TRACE_AI: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 120000, extraEnv: env });
  const ai = aiProbe(res.output);
  const ids = [...new Set(ai.p2.map((k) => `${k.attack}/${k.step}`))];
  const show = (c) => (c ? `updates ${c.updates} picks ${c.picks} answers ${c.answers} targets ${c.targets} (${c.handled} handled) swaps ${c.swaps} mode ${c.mode} (${c.modeAnswers} answers)` : '-');
  console.log(`      ${name}: P1 ${show(ai.c1)}; P2 ${show(ai.c2)}; P2 picks (attack/step) ${ids.join(' ') || '-'}; ${res.seconds.toFixed(1)} s`);
  return { res, ai };
}
function aiCommon(label, { res, ai }, p) {
  gameCommon(res, p);
  if (!res.seen) p.push(`${label}: no battle.end (ko:p2@frames=600)`);
  if (!/ko P2 \(frames 600/.test(res.output)) p.push(`${label}: no "[test-entry] force: ko P2 (frames 600" line`);
  if (!ai.c1 || !ai.c2) p.push(`${label}: no "ai P1:" / "ai P2:" count lines at battle.ko`);
  if (ai.c1 && (ai.c1.updates !== 0 || ai.p1.length)) p.push(`${label}: the human P1 had ${ai.c1.updates} AI updates and ${ai.p1.length} picks`);
  if (ai.c2 && ai.c2.updates < 500) p.push(`${label}: P2 (CPU) had ${ai.c2.updates} AI updates in 600 fight frames`);
  if (/^\[scripts\] .*scripts stopped/m.test(res.output)) p.push(`${label}: a VM stopped`);
}
const AI_VERSUS = 'versus:p1=0,p2=0,p2cpu=4';

gameTest('ai-script: script providers make the CPU vanilla:luf pick attack 1 / step 0xB every time, change its mode and skip its own plan; ai.tick counts its updates, none for the human P1', async () => {
  const p = [];
  const run = await aiRun('ai-script', 'ai-script', ['ai-script'], AI_VERSUS);
  aiCommon('ai-script', run, p);
  const { ai, res } = run;
  if (!/^\[mod:ai-script\] loaded: ai\.tick true, ai\.choose_command true, ai\.select_mode true, ai\.choose_target true$/m.test(res.output)) p.push('no load line of ai-script');
  const line = res.output.match(/^\[mod:ai-script\] ai-script: ticks P1 (\d+) P2 (\d+); choose_command (\d+) select_mode (\d+) \(mode (-?\d+)\) choose_target (\d+) \(1 answered (\d+)\)$/m);
  if (!line) p.push('no count line of ai-script at battle.ko');
  if (!ai.p2.length) p.push('P2 made no pick');
  const off = ai.p2.filter((k) => k.attack !== '0x1' || k.step !== '0xB');
  if (off.length) p.push(`P2 picks not attack 0x1 step 0xB: ${off.slice(0, 5).map((k) => `${k.kind} ${k.attack}/${k.step}`).join(', ')} (${off.length} of ${ai.p2.length})`);
  if (line && ai.c2) {
    const [ticks1, ticks2, commands, modes, mode, targets, ones] = line.slice(1).map(Number);
    if (ticks1 !== 0) p.push(`ai.tick fired ${ticks1} times for the human P1`);
    if (ticks2 !== ai.c2.updates) p.push(`ai.tick fired ${ticks2} times for P2, CpuAI::Update ran ${ai.c2.updates} times`);
    if (commands !== ai.c2.picks || ai.c2.answers !== ai.c2.picks) p.push(`choose_command ${commands} calls / ${ai.c2.answers} answers for ${ai.c2.picks} picks (at battle.ko)`);
    if (modes !== ai.c2.updates) p.push(`select_mode ${modes} calls for ${ai.c2.updates} updates`);
    const wantModes = [`0x0 -> 0x${mode.toString(16).toUpperCase()} at update 1`, `0x${mode.toString(16).toUpperCase()} -> 0x0 at update 121`];
    if (mode !== 4 || modes < 121 || ai.c2.modeAnswers !== 120 || ai.c2.mode !== '0x0' || ai.m2.join(', ') !== wantModes.join(', ')) {
      p.push(`P2 mode changes ${ai.m2.join(', ') || 'none'} (${wantModes.join(', ')} expected), ${ai.c2.modeAnswers} mode answers, mode ${ai.c2.mode} at the KO; the script answered ${mode} in ${modes} calls`);
    }
    if (targets <= 100 || targets !== ai.c2.targets) p.push(`choose_target ${targets} calls, the probe counted ${ai.c2.targets} ChooseTarget calls of P2`);
    if (ones !== ai.c2.handled) p.push(`choose_target: the script answered 1 ${ones} times, ${ai.c2.handled} calls returned 1`);
  }
  return [p, res];
});

gameTest('ai-identity: without a mod the CPU vanilla:luf makes the game\'s own picks (pairs of the table, more than one attack id); with providers that return vanilla() no pick or mode is replaced', async () => {
  const p = [];
  const bare = await aiRun('ai-identity', null, [], AI_VERSUS);
  aiCommon('no mod', bare, p);
  const pass = await aiRun('ai-identity-vanilla', 'ai-script', ['ai-vanilla'], AI_VERSUS);
  aiCommon('ai-vanilla', pass, p);
  for (const [label, r] of [['no mod', bare], ['ai-vanilla', pass]]) {
    const ids = new Set(r.ai.p2.map((k) => k.attack));
    if (r.ai.p2.length < 5 || ids.size < 2) p.push(`${label}: ${r.ai.p2.length} picks of P2 with ${ids.size} attack id(s) (${[...ids].join(' ')})`);
    const off = r.ai.p2.filter((k) => !AI_PAIRS.has(`${k.attack}/${k.step}`) || k.fighter !== '0x0');
    if (off.length) p.push(`${label}: picks that are no pair of the table: ${off.slice(0, 5).map((k) => `${k.fighter} ${k.attack}/${k.step}`).join(', ')}`);
  }
  if (bare.ai.m2.length || pass.ai.m2.length) p.push(`mode changes: ${bare.ai.m2.join(', ') || '-'} / ${pass.ai.m2.join(', ') || '-'}`);
  if (pass.ai.c2 && (pass.ai.c2.answers !== 0 || pass.ai.c2.modeAnswers !== 0)) p.push(`ai-vanilla: ${pass.ai.c2.answers} command answers, ${pass.ai.c2.modeAnswers} mode answers (none expected)`);
  const calls = pass.res.output.match(/^\[mod:ai-vanilla\] ai-vanilla: choose_command (\d+) select_mode (\d+) choose_target (\d+) tick (\d+); vanilla\(\) calls (\d+) (\d+) (\d+); last mode P2 (0x[0-9A-F]+|-)$/m);
  if (!calls) p.push('no count line of ai-vanilla at battle.ko');
  else if (pass.ai.c2) {
    const [command, mode, target, tick, ranCommand, ranMode, ranTarget] = calls.slice(1, 8).map(Number);
    if (mode !== pass.ai.c2.updates || tick !== pass.ai.c2.updates || target !== pass.ai.c2.targets || command !== pass.ai.c2.pickerCalls) {
      p.push(`ai-vanilla calls ${calls.slice(1, 5).join(' / ')} for ${pass.ai.c2.pickerCalls} picker calls, ${pass.ai.c2.updates} updates and ${pass.ai.c2.targets} target calls`);
    }
    // P189: every provider call ran the game's code once.
    if (ranCommand !== command || ranMode !== mode || ranTarget !== target) p.push(`ai-vanilla: vanilla() ran ${ranCommand} / ${ranMode} / ${ranTarget} times for ${command} / ${mode} / ${target} provider calls`);
    if (calls[8] !== pass.ai.c2.mode) p.push(`ai-vanilla: the last vanilla() mode of P2 is ${calls[8]}, the probe's mode at the KO ${pass.ai.c2.mode}`);
  }
  // P189: call by call, what vanilla() returned against what the game then did (the probe's lines of the same call).
  const out = pass.res.output;
  const said = (re) => [...out.matchAll(re)];
  const vPicks = new Map(said(/^\[mod:ai-vanilla\] ai-vanilla: command (\d+) P2 vanilla (0x[0-9A-F]+\/0x[0-9A-F]+)$/gm).map((m) => [Number(m[1]), m[2]]));
  const gPicks = new Map(pass.ai.p2.map((k) => [k.call, `${k.attack}/${k.step}`]));
  const pickOff = [...new Set([...vPicks.keys(), ...gPicks.keys()])].sort((a, b) => a - b).filter((n) => vPicks.get(n) !== gPicks.get(n));
  if (!vPicks.size || pickOff.length) {
    p.push(`ai-vanilla: ${vPicks.size} vanilla() picks; calls where the game's pick differs: ${pickOff.slice(0, 5).map((n) => `${n} vanilla ${vPicks.get(n) ?? 'none'} game ${gPicks.get(n) ?? 'none'}`).join(', ') || '-'}`);
  }
  const vTargets = said(/^\[mod:ai-vanilla\] ai-vanilla: target (\d+) P2 plan (\d) vanilla 1$/gm).map((m) => `${m[1]} plan ${m[2]}`);
  const targetOff = [...vTargets.filter((x) => !pass.ai.t2.includes(x)).map((x) => `${x} vanilla 1 game 0`), ...pass.ai.t2.filter((x) => !vTargets.includes(x)).map((x) => `${x} vanilla 0 game 1`)];
  // The probe's target lines up to its count line at battle.ko are its handled calls (the run goes on after the KO).
  const koAt = out.search(/^\[chara-probe\] ai P2: /m);
  const targetsBeforeKo = koAt < 0 ? -1 : aiProbe(out.slice(0, koAt)).t2.length;
  if (pass.ai.c2 && targetsBeforeKo !== pass.ai.c2.handled) p.push(`the probe's target lines before battle.ko (${targetsBeforeKo}) are not its ${pass.ai.c2.handled} handled calls`);
  if (targetOff.length) p.push(`ai-vanilla: target calls where the game's answer differs: ${targetOff.slice(0, 5).join(', ')}`);
  const vModes = said(/^\[mod:ai-vanilla\] ai-vanilla: mode P2 (0x[0-9A-F]+ -> 0x[0-9A-F]+ at update \d+)$/gm).map((m) => m[1]);
  if (vModes.join(', ') !== pass.ai.m2.join(', ')) p.push(`ai-vanilla: vanilla() mode changes ${vModes.join(', ') || 'none'}, the probe's ${pass.ai.m2.join(', ') || 'none'}`);
  console.log(`      ai-identity: ai-vanilla ${vPicks.size} vanilla() picks = ${gPicks.size} probe picks of ${pass.ai.c2?.pickerCalls ?? '-'} picker calls, ${vTargets.length} vanilla() targets = ${pass.ai.t2.length} probe targets, mode changes ${vModes.length} / ${pass.ai.m2.length}`);
  const seq = (r) => r.ai.p2.map((k) => `${k.attack}/${k.step}@${k.update}`).join(' ');
  console.log(`      ai-identity: no mod ${seq(bare)}`);
  console.log(`      ai-identity: ai-vanilla ${seq(pass)}`);
  return [p, { ...bare.res, seconds: bare.res.seconds + pass.res.seconds }];
});

gameTest('ai-extended: the CPU chara-base:uso (0x21, base uso) runs Usopp\'s ChooseTarget case (AI_MAN +8 swapped to 3) for 600 fight frames without a fault', async () => {
  const p = [];
  const run = await aiRun('ai-extended', 'chara-base', ['chara-base'], 'versus:p1=0,p2=chara-base:uso,p2cpu=4');
  aiCommon('ai-extended', run, p);
  const c = run.ai.c2;
  if (!/^\[test-entry\] p2 chara-base:uso = 0x21$/m.test(run.res.output)) p.push('no "[test-entry] p2 chara-base:uso = 0x21" line');
  if (c && (c.targets < 1 || c.swaps !== c.targets)) p.push(`P2: ${c.swaps} swaps for ${c.targets} target calls (every call swapped expected)`);
  if (run.ai.p2.some((k) => k.fighter !== '0x21')) p.push('a pick of P2 names another fighter than 0x21 (the swap leaked out of ChooseTarget)');
  if (!run.ai.p2.length) p.push('P2 made no pick');
  return [p, run.res];
});

// ---- phase 6 step 11: special slots and the base-keyed character switches (fixtures chara-special, chara-base) ----
// docs/mod-system-phase6.md I11, I12, step 11; mods/chara_special.h, mods/chara_switches.h. Direct entry versus, headless.
//   - chara-special: P1 chara-special:sand (0x20, base vanilla:crc) with script providers on its CharaSpecial Init,
//     Update and Release that call vanilla(): three thunks in row 0x20 of the character.special_hooks copy (the saved
//     words Crocodile's Init 800821D0, Release 0, Update 80082098); at battle.ko the runtime's counts: Init once, Update
//     at least 600 times, every call ran vanilla() and (for Init and Update) Crocodile's word; the script's counts equal
//     them and its frame field equals its own count; rows 0-0x17 of the copy equal the DOL's;
//   - chara-switches: P1 Ace (0x11) against chara-base:luf (0x20, base luf): Ace's intro line (PickIntroVoice 800991AC)
//     asks IsCharaInFlagSet for 0x20, which the game answers 0 (no case above 0x17); the handler answers Luffy's pirate 1.
//     (The plan's support-class case is not reachable in Versus: Support::Init computes the class only in the Duck Race,
//     battle type 0x10, for a support whose byte +3 is 5, and there is no direct entry to the Duck Race yet; the unit test
//     covers the answer.)
//   - special-identity: no mod: 0 thunks written, no switch answered, rows 0-0x17 of the copy equal the DOL's.
const SPECIAL_PROBE = 'rows:character.special_hooks:0-0x20';
function specialRows(out) {
  const rows = {};
  for (const m of out.matchAll(/^\[mods\] table probe \(after the DOL load\) rows character\.special_hooks row (0x[0-9A-F]+) copy ([0-9A-F]+|unreadable) dol ([0-9A-F]+|unreadable)$/gm)) {
    rows[Number(m[1])] = { copy: m[2], dol: m[3] };
  }
  return rows;
}
function specialRowsEqualDol(rows, p, label) {
  const differ = [];
  for (let r = 0; r <= 0x17; r++) if (!rows[r] || rows[r].copy !== rows[r].dol) differ.push(`0x${r.toString(16)}`);
  if (differ.length) p.push(`${label}: character.special_hooks rows ${differ.join(' ')} differ from the DOL (or are missing)`);
  return differ;
}
async function specialRun(name, fixture, enabled, enter, { until = BATTLE_OVER, frames = 600, afterMs = 1500 } = {}) {
  const { userData } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: `ko:p2@frames=${frames}`, OPGA_TEST_CHARA_PROBE: '180',
    OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_TABLE_PROBE: SPECIAL_PROBE };
  return runGameTwice(userData, { headless: true, until, afterMs, pad: '', killMs: 120000, extraEnv: env });
}

gameTest('chara-special: the script providers of chara-special:sand (0x20, base crc) run for every CharaSpecial Init / Update / Release call and call vanilla() (Crocodile\'s words) each time; row 0x20 of the copy holds the thunks, rows 0-0x17 the DOL\'s', async () => {
  const p = [];
  const res = await specialRun('chara-special', 'chara-special', ['chara-special'], 'versus:p1=chara-special:sand,p2=0');
  gameCommon(res, p);
  const out = res.output;
  if (!/^\[mod:chara-special\] loaded: fighter\.special\.init true, fighter\.special\.release true, fighter\.special\.update true$/m.test(out)) p.push('no load line of chara-special');
  if (!/^\[test-entry\] p1 chara-special:sand = 0x20$/m.test(out)) p.push('no "[test-entry] p1 chara-special:sand = 0x20" line');
  if (!res.seen) p.push('no battle.end (ko:p2@frames=600)');
  const installed = [...out.matchAll(/^\[mods\] fighter special: (fighter\.special\.\w+) chara-special:sand \(0x20\) word (\d) by chara-special: thunk (0x[0-9A-F]{8}) in row 0x[0-9A-F]{8} \(was (0x[0-9A-F]{8})\)$/gm)]
    .map((m) => ({ point: m[1], slot: Number(m[2]), thunk: m[3], was: m[4] }));
  const was = Object.fromEntries(installed.map((i) => [i.slot, i.was]));
  if (installed.length !== 3 || !/^\[mods\] fighter specials: 3 thunk\(s\) written into the character\.special_hooks copy$/m.test(out)) p.push(`${installed.length} fighter special lines (3 expected)`);
  if (was[0] !== '0x800821D0' || was[1] !== '0x00000000' || was[2] !== '0x80082098') p.push(`saved words ${JSON.stringify(was)} (Crocodile's Init 0x800821D0, Release 0, Update 0x80082098 expected)`);
  const runtime = out.match(/^\[chara-special\] ko: chara-special:sand \(0x20\): init (\d+)\/(\d+)\/(\d+), release (\d+)\/(\d+)\/(\d+), update (\d+)\/(\d+)\/(\d+) \(calls \/ vanilla \/ game word\)$/m);
  const script = out.match(/^\[mod:chara-special\] chara-special: init (\d+) update (\d+) release (\d+)$/m);
  console.log(`      runtime: ${runtime?.[0].replace(/^\[chara-special\] ko: /, '') ?? 'no ko line'}; script: ${script?.[0].replace(/^\[mod:chara-special\] /, '') ?? 'no ko line'}; ${res.seconds.toFixed(1)} s`);
  if (!runtime) p.push('no "[chara-special] ko: chara-special:sand" line');
  if (!script) p.push('no count line of the script at battle.ko');
  if (runtime) {
    const [ic, iv, iw, rc, rv, rw, uc, uv, uw] = runtime.slice(1).map(Number);
    if (ic !== 1 || iv !== 1 || iw !== 1) p.push(`init ${ic}/${iv}/${iw} (1/1/1: once, vanilla(), Crocodile's Init)`);
    if (uc < 600 || uv !== uc || uw !== uc) p.push(`update ${uc}/${uv}/${uw} (at least 600, every call vanilla() and Crocodile's Update)`);
    if (rv !== rc || rw !== 0) p.push(`release ${rc}/${rv}/${rw} (vanilla() each call, no game word)`);
    if (script && (Number(script[1]) !== ic || Number(script[2]) !== uc || Number(script[3]) !== rc)) p.push('the script\'s counts differ from the runtime\'s');
  }
  if (/^\[mod:chara-special\] update: frame /m.test(out)) p.push('the frame field differed from the script\'s count');
  if (/^\[scripts\] .*scripts stopped/m.test(out)) p.push('a VM stopped');
  const rows = specialRows(out);
  specialRowsEqualDol(rows, p, 'chara-special');
  const thunkOf = (slot) => installed.find((i) => i.slot === slot)?.thunk.slice(2);
  const want = [0, 1, 2].map(thunkOf).join('');
  if (!rows[0x20] || rows[0x20].copy !== want) p.push(`row 0x20 of the copy is ${rows[0x20]?.copy ?? 'missing'} (the three thunks ${want} expected)`);
  return [p, res];
});

gameTest('chara-switches: Ace\'s intro line against chara-base:luf (0x20, base luf) asks IsCharaInFlagSet for 0x20, which answers Luffy\'s pirate 1, not the game\'s default 0', async () => {
  const p = [];
  const res = await specialRun('chara-switches', 'chara-base', ['chara-base'], 'versus:p1=17,p2=chara-base:luf');
  gameCommon(res, p);
  const out = res.output;
  if (!/^\[test-entry\] p2 chara-base:luf = 0x20$/m.test(out)) p.push('no "[test-entry] p2 chara-base:luf = 0x20" line');
  if (!res.seen) p.push('no battle.end (ko:p2@frames=600)');
  const answers = [...out.matchAll(/^\[chara-base\] (support_class|flag_set|entrant_masks): (.*)$/gm)].map((m) => `${m[1]}: ${m[2]}`);
  console.log(`      answers: ${answers.join('; ') || 'none'}; ${res.seconds.toFixed(1)} s`);
  if (!answers.includes('flag_set: 0x20 (chara-base:luf) pirate 1 (the game\'s 0), base 0x0')) p.push('no "[chara-base] flag_set: 0x20 (chara-base:luf) pirate 1 (the game\'s 0), base 0x0" line');
  if (answers.some((a) => !a.startsWith('flag_set: 0x20 '))) p.push(`other answers: ${answers.filter((a) => !a.startsWith('flag_set: 0x20 ')).join('; ')}`);
  if (!/^\[mods\] fighter specials: 0 thunk\(s\) written into the character\.special_hooks copy$/m.test(out)) p.push('no "[mods] fighter specials: 0 thunk(s) written" line');
  return [p, res];
});

gameTest('special-identity: with no mod no fighter special thunk is written, no switch answers, and rows 0-0x17 of the character.special_hooks copy equal the DOL\'s', async () => {
  const p = [];
  const res = await specialRun('special-identity', null, [], 'versus:p1=0,p2=9', { until: /^\[mods\] table probe \(after the DOL load\) rows character\.special_hooks row 0x20 /m, afterMs: 300 });
  gameCommon(res, p);
  if (!/^\[mods\] fighter specials: 0 thunk\(s\) written into the character\.special_hooks copy$/m.test(res.output)) p.push('no "[mods] fighter specials: 0 thunk(s) written" line');
  if (/ for runtime:chara-special /.test(res.output)) p.push('a thunk of runtime:chara-special was taken');
  if (/^\[chara-base\] /m.test(res.output)) p.push('a character switch answered without a mod');
  const differ = specialRowsEqualDol(specialRows(res.output), p, 'special-identity');
  console.log(`      rows 0-0x17: ${0x18 - differ.length} of 24 equal the DOL; ${res.seconds.toFixed(1)} s`);
  return [p, res];
});

// P190 (mods/chara_stage.h): stage 0x12 (sfx_a) loads a pirate flag per player from stage/sfx_a_0.pac, the chunk whose
// name holds the fighter's code (StageUnpac::UnpackStageTextures 8012ACCC: strstr with GetCharaCode at 8012AD6C) into
// stage texture group 9 slot 6 + player; no chunk names x20, so the slot stayed a zeroed record and StageObjSfx::InitFlags
// 80110B7C drew it (LMDisp::LoadTexture 802D1A98 read a texture at guest address 0: an unmapped touch in
// Battle::DrawPrimaryLists). While the handler runs the code row holds the base's code: stg_sfxluf.tpl fills slots 6 / 7.
gameTest('chara-stage-sfx: versus:p1=chara-base:luf,p2=0,stage=0x12 loads the base\'s pirate flag (stage texture 9:6 with character 0x20 as luf) and fights 600 frames without an unmapped touch', async () => {
  const p = [];
  const run = await charaRun('chara-stage-sfx', 'versus:p1=chara-base:luf,p2=0,stage=0x12');
  charaCommon('stage 0x12', run, p);
  const out = run.res.output;
  if (run.probe.p1.id !== '0x20' || run.probe.p1.code !== 'x20') p.push(`P1 +0xC ${run.probe.p1.id} code ${run.probe.p1.code} (0x20 "x20" expected)`);
  // The stage id is +0xE4 (PrjRoot::PickStage 80071848 returns it for stage mode 0); +0x70 is 0x12 in every run.
  if (!/^\[test-entry\] versus: result .* settings .*\+0xE4=0x12( |$)/m.test(out)) p.push('the versus settings do not hold stage 0x12 (+0xE4)');
  for (const slot of [6, 7]) {
    if (!new RegExp(`^\\[mods\\] stage texture 9:${slot} loaded with (.*, )?character 0x20 as luf(, |$)`, 'm').test(out)) p.push(`no "[mods] stage texture 9:${slot} loaded with character 0x20 as luf" line`);
  }
  for (const bad of [/unmapped guest touch/, /GXInitTexObjCI zero size/, /GXLoadTexObj rejected/]) if (bad.test(out)) p.push(`output has ${bad}`);
  return [p, run.res];
});

// ---- P194: a mod fighter's own pirate flag on stage 0x12 (files.stage_flag, mods/chara_stage_flag.h) ----

// The 1P flag of stage 0x12 is the left WANTED poster behind the ring (sfx_flag1pShape; read from a vanilla capture of
// versus:p1=0,p2=1,p2cpu=0,stage=0x12 at 1296 x 999: the poster spans about x 265-605, y 175-470, the VS sign from x 600).
const FLAG_BOX = [0.22, 0.2, 0.45, 0.44];
const FLAG_SHOT = 3;
// flag.png (64 x 64): magenta with a green band (rows 28-35), written into the fixture at test time.
function flagPng() {
  const width = 64, height = 64;
  const chunk = (type, data) => {
    const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
    const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(body));
    return Buffer.concat([len, body, crc]);
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0); ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8; ihdr[9] = 6;
  const rows = [];
  for (let y = 0; y < height; y++) {
    const row = Buffer.alloc(1 + width * 4);
    for (let x = 0; x < width; x++) row.set(y >= 28 && y < 36 ? [0, 255, 0, 255] : [255, 0, 255, 255], 1 + x * 4);
    rows.push(row);
  }
  return Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]), chunk('IHDR', ihdr),
    chunk('IDAT', zlib.deflateSync(Buffer.concat(rows))), chunk('IEND', Buffer.alloc(0))]);
}
function charaFlagRoot(name) {
  const root = makeGameRoot(name, 'chara-flag', ['chara-flag'], { skipLogos: true, skipMovie: true });
  fs.writeFileSync(path.join(root.mods, 'chara-flag', 'content', 'characters', 'flag', 'flag.png'), flagPng());
  writeDirectConfig(root.userData, ['chara-flag']);
  return root;
}

gameTest('chara-stage-flag: chara-flag:flag shows its own stage_flag on stage 0x12\'s 1P flag (three runs), chara-flag:plain shows Luffy\'s as vanilla Luffy does', async () => {
  const p = [];
  const { userData } = charaFlagRoot('chara-stage-flag');
  // Both fighters idle (p2cpu=0); the knock-out comes after the capture (the run ends on it).
  const options = (prefix, p1) => ({ headless: false, until: ROUND_RUNS, shots: { prefix, times: [FLAG_SHOT] }, pad: '', killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: `versus:p1=${p1},p2=1,p2cpu=0,stage=0x12`, OPGA_TEST_FORCE: 'ko:p2@frames=1200' } });
  const runs = [];
  for (const [label, p1, prefix] of [['run 1', 'chara-flag:flag', 'chara_flag_1_'], ['run 2', 'chara-flag:flag', 'chara_flag_2_'],
    ['run 3', 'chara-flag:flag', 'chara_flag_3_'], ['plain', 'chara-flag:plain', 'chara_flag_plain_'], ['vanilla:luf', '0', 'chara_flag_luf_']]) {
    const res = await runGameTwice(userData, options(prefix, p1));
    gameCommon(res, p);
    for (const bad of [/unmapped guest touch/, /GXInitTexObjCI zero size/, /GXLoadTexObj rejected/]) if (bad.test(res.output)) p.push(`${label}: output has ${bad}`);
    const file = res.captured.find((f) => f.endsWith(`${prefix}${FLAG_SHOT}.png`)) ?? null;
    if (!res.seen || !file) p.push(`${label}: no capture ${FLAG_SHOT} s after the round runs`);
    runs.push({ label, p1, res, file, magenta: file ? boxMagenta(file, FLAG_BOX) : null });
  }
  const [r1, r2, r3, plain, luf] = runs;
  const own = [r1, r2, r3];
  const ownLine = /^\[mods\] stage flag 9:6 \(P1\) of chara-flag:flag: flag\.png, 256 x 256 format 6, entry 0x8[0-9A-F]{7}$/m;
  for (const run of own) {
    if (!ownLine.test(run.res.output)) p.push(`${run.label}: no "[mods] stage flag 9:6 (P1) of chara-flag:flag: flag.png, 256 x 256 format 6" line`);
    if (/^\[mods\] stage flag 9:7 /m.test(run.res.output)) p.push(`${run.label}: the 2P flag (Zolo's) was replaced`);
  }
  if (!/^\[mods\] stage texture 9:6 loaded with (.*, )?character 0x21 as luf(, |$)/m.test(plain.res.output)) p.push('plain: no "[mods] stage texture 9:6 loaded with ... character 0x21 as luf" line');
  for (const run of [plain, luf]) if (/^\[mods\] stage flag /m.test(run.res.output)) p.push(`${run.label}: a "[mods] stage flag" line`);
  if (!/^\[test-entry\] versus: result .* settings .*\+0xE4=0x12( |$)/m.test(r1.res.output)) p.push('run 1: the versus settings do not hold stage 0x12 (+0xE4)');
  const row = characterRow(r1.res.report, 'chara-flag:flag');
  if (!row || !row.join(' | ').includes('stage_flag `flag.png` (the pirate flag of stage 0x12, 9:6 / 9:7)')) p.push('the Characters row of chara-flag:flag does not name stage_flag');
  // The flag region: the mod's colour on the three runs (agreeing), none on plain and vanilla Luffy; plain equals Luffy.
  for (const run of runs) {
    if (!run.file) continue;
    const diff = luf.file ? boxDifference(run.file, luf.file, FLAG_BOX) : null;
    run.diff = diff;
    console.log(`      ${run.label} (${run.p1}): ${run.magenta.magenta} magenta of ${run.magenta.size} pixels in the 1P flag box, ` +
      `difference to vanilla:luf ${diff === null ? '-' : diff.toFixed(1)}; ${run.file}; ${run.res.seconds.toFixed(1)} s`);
  }
  for (const run of own) {
    if (!run.magenta) continue;
    if (run.magenta.magenta < 0.5 * run.magenta.size) p.push(`${run.label}: only ${run.magenta.magenta} of ${run.magenta.size} pixels of the flag box are magenta`);
    if (run.diff !== undefined && run.diff !== null && run.diff < 40) p.push(`${run.label}: the flag box differs from vanilla:luf's by ${run.diff.toFixed(1)} only`);
  }
  for (const run of [plain, luf]) if (run.magenta && run.magenta.magenta > 0.01 * run.magenta.size) p.push(`${run.label}: ${run.magenta.magenta} magenta pixels in the flag box`);
  if (plain.diff !== undefined && plain.diff !== null && plain.diff > 8) p.push(`plain: the flag box differs from vanilla:luf's by ${plain.diff.toFixed(1)}`);
  const counts = own.filter((r) => r.magenta).map((r) => r.magenta.magenta);
  if (counts.length === 3 && Math.max(...counts) - Math.min(...counts) > 0.1 * Math.max(...counts)) p.push(`the three runs disagree: ${counts.join(', ')} magenta pixels`);
  return [p, { ...r1.res, seconds: runs.reduce((s, r) => s + r.res.seconds, 0) }];
});

// ---- P192: Secret Attack scenes of extended fighters (mods/chara_esoteric.h) ----

// The Secret Attack starts at fight frame ESOTERIC_FRAME (OPGA_TEST_FORCE esoteric:p1, mods/test_entry.cpp); the knock-out
// comes after the scene.
const ESOTERIC_FRAME = 120, ESOTERIC_KO = 1500;
const ESOTERIC_ENTRY = /^\[chara-probe\] esoteric ((?:object|effect|particle) .*)$/gm;
const ESOTERIC_SCENE = /^\[chara-probe\] esoteric scene: attacker P1 (0x[0-9A-F]+) code '([^']*)', opponent P2 (0x[0-9A-F]+) code '([^']*)'/m;
async function esotericRun(name, fixture, enter) {
  const { userData } = makeGameRoot(name, fixture, fixture ? [fixture] : [], { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, fixture ? [fixture] : []);
  const env = { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: `esoteric:p1@frames=${ESOTERIC_FRAME};ko:p2@frames=${ESOTERIC_KO}`,
    OPGA_TEST_CHARA_PROBE: String(CHARA_PROBE_FRAMES), OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 150000, extraEnv: env });
  fs.writeFileSync(path.join(GAME_BASE, name, 'output.txt'), res.output);
  const scene = res.output.match(ESOTERIC_SCENE);
  const entries = [...res.output.matchAll(ESOTERIC_ENTRY)].map((m) => m[1]);
  const count = (kind) => entries.filter((e) => e.startsWith(kind)).length;
  console.log(`      ${name}: scene ${scene ? `${scene[1]} '${scene[2]}' vs ${scene[3]} '${scene[4]}'` : '-'}; ${count('object')} objects, ` +
    `${count('effect')} effects, ${count('particle')} particles; ${res.seconds.toFixed(1)} s`);
  return { res, scene, entries };
}
function esotericCommon(label, { res, scene, entries }, p) {
  gameCommon(res, p);
  if (!res.seen) p.push(`${label}: no battle.end (ko:p2@frames=${ESOTERIC_KO})`);
  if (!/^\[test-entry\] force: esoteric P1 \(frames \d+, fight frame \d+\): .* state 0x0 -> 0x1, attacker 0x0$/m.test(res.output)) p.push(`${label}: no "force: esoteric P1 ... state 0x0 -> 0x1, attacker 0x0" line`);
  if (!scene) p.push(`${label}: no "[chara-probe] esoteric scene" line (InitAnimScheduler did not run)`);
  // Luffy's scene (esoteric/luf.pac) has no effect models (data +0x34 is 0 in every cut); objects and particles it has.
  for (const kind of ['object', 'particle']) if (!entries.some((e) => e.startsWith(kind))) p.push(`${label}: no ${kind} lines`);
  for (const e of entries) if (/^object .*: none/.test(e) || /^effect .*: model none/.test(e)) p.push(`${label}: unmatched ${e}`);
  if (!/ko P2 \(frames \d+/.test(res.output)) p.push(`${label}: no "[test-entry] force: ko P2" line`);
  for (const bad of [/unmapped guest touch/, /GXInitTexObjCI zero size/, /GXLoadTexObj rejected/]) if (bad.test(res.output)) p.push(`${label}: output has ${bad}`);
}

gameTest('chara-esoteric: versus:p1=chara-base:luf,p2=0,stage=0xA with a forced Secret Attack: the scene objects, effect models and particle emitters match as vanilla Luffy\'s in the same entry (three runs), no fault', async () => {
  const p = [];
  const enter = 'versus:p1=chara-base:luf,p2=0,stage=0xA';
  const vanilla = await esotericRun('chara-esoteric-vanilla', null, 'versus:p1=0,p2=0,stage=0xA');
  esotericCommon('vanilla Luffy', vanilla, p);
  if (vanilla.scene && (vanilla.scene[1] !== '0x0' || vanilla.scene[2] !== 'luf')) p.push(`vanilla: attacker ${vanilla.scene[1]} '${vanilla.scene[2]}' (0x0 'luf' expected)`);
  let last = null;
  for (let i = 1; i <= 3; i++) {
    const run = await esotericRun(`chara-esoteric-${i}`, 'chara-base', enter);
    esotericCommon(`run ${i}`, run, p);
    if (run.scene && (run.scene[1] !== '0x20' || run.scene[2] !== 'luf' || run.scene[4] !== 'luf')) p.push(`run ${i}: attacker ${run.scene[1]} '${run.scene[2]}', opponent '${run.scene[4]}' (0x20 'luf' / 'luf' expected while the row holds the base's code)`);
    if (!/^\[mods\] secret attack scene: (.*, )?character 0x20 as luf(, |$)/m.test(run.res.output)) p.push(`run ${i}: no "[mods] secret attack scene: character 0x20 as luf" line`);
    if (run.entries.join('\n') !== vanilla.entries.join('\n')) {
      const diff = run.entries.filter((e, k) => e !== vanilla.entries[k]).slice(0, 3);
      p.push(`run ${i}: ${run.entries.length} entry lines differ from vanilla Luffy's ${vanilla.entries.length} (first: ${diff.join(' | ') || '-'})`);
    }
    last = run;
  }
  return [p, last.res];
});

gameTest('esoteric-identity: without a mod, vanilla Luffy\'s forced Secret Attack (versus:p1=0,p2=0,stage=0xA): no row swapped, every scene object and effect model matched by the game\'s own test', async () => {
  const p = [];
  const run = await esotericRun('esoteric-identity', null, 'versus:p1=0,p2=0,stage=0xA');
  esotericCommon('no mod', run, p);
  if (run.scene && (run.scene[1] !== '0x0' || run.scene[2] !== 'luf' || run.scene[3] !== '0x0' || run.scene[4] !== 'luf')) p.push(`attacker ${run.scene[1]} '${run.scene[2]}' vs ${run.scene[3]} '${run.scene[4]}' (0x0 'luf' both expected)`);
  if (/^\[mods\] secret attack scene:/m.test(run.res.output)) p.push('a "[mods] secret attack scene" line without an added fighter');
  if (/\(character 0x/.test(run.scene?.[0] ?? '')) p.push('the scene line names a swapped row');
  const fighters = run.entries.filter((e) => /^object \d+ '([^']*)': (attacker|opponent) fighter/.test(e));
  if (!fighters.some((e) => /^object \d+ 'luf': attacker fighter P1$/.test(e))) p.push('no object \'luf\' on the attacker\'s fighter');
  return [p, run.res];
});

// ---- phase 9 step 1: forced statuses, item effects and items (mods/test_forces.h, mods/status_probe.h, mods/item_probe.h) ----

// No mod; two idle Luffys on arb_a. The probes read at the start of each battle.tick, before the forces of that tick, so
// a force at fight frame N shows "at N + 1" (docs/test-entry.md).
const FORCE_ENTER = 'versus:p1=0,p2=0,p2cpu=0,stage=0xA';
// Phase 9 step 6: `extra` = { fixtures: more fixture folders (enabled after `fixture`), prepare(mods), enter }.
async function forceRun(name, force, probes, fixture = null, extra = {}) {
  const enabled = fixture ? [fixture, ...(extra.fixtures ?? [])] : [];
  const { userData, mods } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  for (const more of extra.fixtures ?? []) fs.cpSync(path.join(FIXTURES, more), mods, { recursive: true });
  if (extra.prepare) extra.prepare(mods);
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: extra.enter ?? FORCE_ENTER, OPGA_TEST_FORCE: force, OPGA_TEST_BATTLE_PROBE: '1', ...probes };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 150000, extraEnv: env });
  fs.writeFileSync(path.join(GAME_BASE, name, 'output.txt'), res.output);
  console.log(`      ${name}: ${res.seconds.toFixed(1)} s`);
  for (const m of res.output.matchAll(/^\[test-entry\] (force: .*)$/gm)) console.log(`        ${m[1]}`);
  return res;
}
// The probe lines of one kind, parsed: [{who, ..., at}].
const probeLines = (out, re) => [...out.matchAll(re)].map((m) => ({ ...m.groups, at: Number(m.groups.at) }));
const STATUS_SET = /^\[status-probe\] status: (?<who>P\d) set (?<id>[0-9A-F]+) dur (?<dur>-?\d+) order (?<order>\d+)[^\n]* at (?<at>\d+)$/gm;
const STATUS_END = /^\[status-probe\] status: (?<who>P\d) end (?<id>[0-9A-F]+) dur (?<dur>-?\d+) elapsed (?<elapsed>-?\d+) at (?<at>\d+)$/gm;
const HP_LINE = /^\[status-probe\] hp: (?<who>P\d) taken (?<from>-?\d+) -> (?<to>-?\d+) at (?<at>\d+)$/gm;
const MIRROR_LINE = /^\[status-probe\] mirror: (?<who>P\d) \+(?<word>0x[0-9A-F]+) (?<from>0x[0-9A-F]+) -> (?<to>0x[0-9A-F]+) at (?<at>\d+)$/gm;
const EFFECT_LINE = /^\[status-probe\] effect: (?<who>P\d) slot (?<slot>\d+) (?<what>on|off)(?: (?<left>-?\d+))?[^\n]* at (?<at>\d+)$/gm;
const FIGHTER_LINE = /^\[status-probe\] fighter: (?<who>P\d) 0x[0-9A-F]+ cp 0x[0-9A-F]+ hp (?<taken>-?\d+)\/(?<max>\d+)/gm;
// The frames a mirror bit turned on and off for a fighter.
function mirrorBit(out, who, word, bit) {
  const on = [], off = [];
  for (const m of probeLines(out, MIRROR_LINE)) {
    if (m.who !== who || m.word !== word) continue;
    const a = (parseInt(m.from, 16) & bit) !== 0, b = (parseInt(m.to, 16) & bit) !== 0;
    if (!a && b) on.push(m.at);
    if (a && !b) off.push(m.at);
  }
  return { on, off };
}
const near = (a, b, slack = 2) => a != null && b != null && Math.abs(a - b) <= slack;
// `expected`: the OPGA_TEST_FORCE entries (as written) the case forces to be refused or skipped.
function forceCommon(label, res, p, expected = []) {
  gameCommon(res, p);
  if (!res.seen) p.push(`${label}: no battle.end`);
  const refused = [...res.output.matchAll(/^\[test-entry\] (unknown action.*|force: .*(?:\(ignored\)|skipped))$/gm)].map((m) => m[1])
    .filter((line) => !expected.some((e) => line.startsWith(`force: ${e}:`) || line.startsWith(`force: ${e} `)));
  if (refused.length) p.push(`${label}: a force was refused or skipped (${refused[0]})`);
  if (!/^\[status-probe\] anchor: the round is running$/m.test(res.output)) p.push(`${label}: no status probe anchor`);
}

// P224: refused entries of force-status (a status id above 0x12, a release mode above 6, conditions with text after the
// number, which would otherwise knock P2 out at fight frame 60).
const FORCE_STATUS_REFUSED = ['status:nomod:none:p2', 'status:0x13:p2', 'release:p1:7', 'ko:p2@frames=60:120', 'ko:p2@frames=60x'];
gameTest('force-status: status:0:p2 and hit:2:p1 at fight frame 60 (versus:p1=0,p2=0,p2cpu=0,stage=0xA, no mod): P2 burns 300 frames for 0.5 % of max HP every 20 frames with mirror +0x22C 0x2000000, P1 poisoned for 600 frames (ITM 5 against 5); hit:vanilla:poison:p2 poisons P2 at 400; status ids above 0x12, release mode 7 and conditions with trailing text are refused; with status-add the string ids resolve (soaked: hit type 0x20, and since phase 9 step 4 both hit:status-add:soaked and status:status-add:soaked set its side slot)', async () => {
  const p = [];
  const res = await forceRun('force-status', 'status:nomod:none:p2@frames=30;status:0x13:p2@frames=30;release:p1:7@frames=30;ko:p2@frames=60:120;ko:p2@frames=60x;' +
    'status:0:p2@frames=60;hit:2:p1@frames=60;hit:vanilla:poison:p2@frames=400;release:p1:6@frames=650;ko:p2@frames=700', { OPGA_TEST_STATUS_PROBE: '120,300' });
  forceCommon('force-status', res, p, FORCE_STATUS_REFUSED);
  const out = res.output;
  // P224 refusals, each with its line; none acted.
  const refusals = [
    [/^\[test-entry\] force: status:0x13:p2: status 0x13 is above 0x12: the slots are 0-0x12 \(CharaStatus::Set 800921F0 takes up to 0x13 at 80092200, and 0x13 writes over the order bytes at \+0x104\) \(ignored\)$/m, 'status:0x13:p2 refused (above 0x12)'],
    [/^\[test-entry\] force: release:p1:7: release needs a mode 0-6 \(ignored\)$/m, 'release:p1:7 refused (mode 0-6)'],
    [/^\[test-entry\] force: ko:p2@frames=60:120: the condition value '60:120' is not one whole number \(text after the number is refused\) \(ignored\)$/m, 'ko:p2@frames=60:120 refused'],
    [/^\[test-entry\] force: ko:p2@frames=60x: the condition value '60x' is not one whole number \(text after the number is refused\) \(ignored\)$/m, 'ko:p2@frames=60x refused'],
  ];
  for (const [re, what] of refusals) if (!re.test(out)) p.push(`no line: ${what}`);
  if (/^\[test-entry\] force: status:0x13:p2 P2/m.test(out)) p.push('status:0x13:p2 acted');
  if (/^\[test-entry\] force: ko P2 \(frames (?!700)/m.test(out)) p.push('a knock-out fired before frame 700 (a condition with trailing text acted)');
  if (!/^\[test-entry\] force: hit:vanilla:poison:p2: vanilla:poison hit type 0x2$/m.test(out)) p.push('no "force: hit:vanilla:poison:p2: vanilla:poison hit type 0x2" line');
  if (!/^\[test-entry\] force: hit:vanilla:poison:p2 P2 \(frames 400, fight frame 400, round 0\): ApplyStatusEffect\(0x[0-9A-F]+, 0x2\): statuses none -> 0x1 dur 600 elapsed 0 order \d+$/m.test(out)) p.push('no "force: hit:vanilla:poison:p2 ... statuses none -> 0x1 dur 600" line');
  if (!/^\[test-entry\] force: release:p1:6 P1 \([^)]*\): ReleaseHeldItem\(0x[0-9A-F]+, 6\) = \d+;/m.test(out)) p.push('no "force: release:p1:6 ... ReleaseHeldItem(..., 6)" line');
  // With status-add (soaked 0x20, venom 0x21, slow 0x22): the string ids resolve through the live plan.
  const mod = await forceRun('force-status-mod', 'hit:status-add:soaked:p2@frames=60;status:status-add:soaked:p2@frames=60;status:vanilla:poison:p1@frames=60;ko:p2@frames=200',
    { OPGA_TEST_STATUS_PROBE: '120' }, 'status-add');
  forceCommon('force-status-mod', mod, p);
  const mout = mod.output;
  if (!/^\[test-entry\] force: hit:status-add:soaked:p2: status-add:soaked hit type 0x20$/m.test(mout)) p.push('mod run: no "force: hit:status-add:soaked:p2: status-add:soaked hit type 0x20" line');
  // Phase 9 step 4: the side block gives the extended hit type its status (order 2 on a fresh CHARAPARAM), and the
  // status:<id> force of the same frame sets it again (order 3).
  if (!/^\[test-entry\] force: hit:status-add:soaked:p2 P2 \(frames 60, fight frame 60, round 0\): ApplyStatusEffect\(0x[0-9A-F]+, 0x20\): statuses none -> status-add:soaked \(0x20\) dur 300 elapsed 0 order 2$/m.test(mout)) p.push('mod run: no "ApplyStatusEffect(..., 0x20): statuses none -> status-add:soaked (0x20) dur 300 elapsed 0 order 2" line');
  if (!/^\[test-entry\] force: status:status-add:soaked:p2 P2 \(frames 60, fight frame 60, round 0\): CharaStatus::Set\(cp 0x[0-9A-F]+, 0x20, 300\): statuses status-add:soaked \(0x20\) dur 300 elapsed 0 order 3$/m.test(mout)) p.push('mod run: no "force: status:status-add:soaked:p2 ... CharaStatus::Set(..., 0x20, 300): statuses status-add:soaked (0x20) dur 300 elapsed 0 order 3" line');
  if (!/^\[test-entry\] force: status:vanilla:poison:p1 P1 \(frames 60, fight frame 60, round 0\): CharaStatus::Set\(cp 0x[0-9A-F]+, 0x1, 300\): statuses 0x1 dur 300 elapsed 0 order \d+$/m.test(mout)) p.push('mod run: no "force: status:vanilla:poison:p1 ... CharaStatus::Set(..., 0x1, 300)" line');
  res.seconds += mod.seconds;
  if (!/^\[test-entry\] force: status:0:p2 P2 \(frames 60, fight frame 60, round 0\): CharaStatus::Set\(cp 0x[0-9A-F]+, 0x0, 300\): statuses 0x0 dur 300 elapsed 0 order \d+$/m.test(out)) p.push('no "force: status:0:p2 ... statuses 0x0 dur 300 elapsed 0" line');
  if (!/^\[test-entry\] force: hit:2:p1 P1 \(frames 60, fight frame 60, round 0\): ApplyStatusEffect\(0x[0-9A-F]+, 0x2\): statuses none -> 0x1 dur 600 elapsed 0 order \d+$/m.test(out)) p.push('no "force: hit:2:p1 ... statuses none -> 0x1 dur 600" line');
  // A string id resolves through the live registries (the status kind comes with phase 9 step 2): no entry, no call.
  if (!/^\[test-entry\] force: status:nomod:none:p2: 'nomod:none' is no entry of the status registry; skipped$/m.test(out)) p.push('no "force: status:nomod:none:p2: ... skipped" line');
  if (/^\[test-entry\] force: status:nomod:none:p2 P2/m.test(out)) p.push('status:nomod:none:p2 acted');
  const sets = probeLines(out, STATUS_SET), ends = probeLines(out, STATUS_END);
  const burn = sets.find((s) => s.who === 'P2' && s.id === '0');
  const burnEnd = ends.find((s) => s.who === 'P2' && s.id === '0');
  const poison = sets.find((s) => s.who === 'P1' && s.id === '1');
  if (!burn || burn.dur !== '300' || burn.at !== 61) p.push(`P2 status 0: ${burn ? `dur ${burn.dur} at ${burn.at}` : 'no set line'} (dur 300 at 61 expected)`);
  if (!burnEnd || !near(burnEnd.at, 361, 1)) p.push(`P2 status 0 end: ${burnEnd ? `at ${burnEnd.at} elapsed ${burnEnd.elapsed}` : 'no end line'} (at 361 expected)`);
  if (!poison || poison.dur !== '600' || poison.at !== 61) p.push(`P1 status 1: ${poison ? `dur ${poison.dur} at ${poison.at}` : 'no set line'} (dur 600 at 61 expected)`);
  const max = Number(probeLines(out, FIGHTER_LINE).find((f) => f.who === 'P2')?.max ?? 0);
  const tick = Math.trunc(max * 0.5 / 100);
  const hp = probeLines(out, HP_LINE).filter((h) => h.who === 'P2' && burn && h.at > burn.at && h.at <= (burnEnd?.at ?? 700));
  if (!max) p.push('no P2 fighter line with max HP');
  if (hp.length < 14) p.push(`P2: ${hp.length} HP lines while burning (15 expected)`);
  for (const h of hp) if (Number(h.to) - Number(h.from) !== tick) p.push(`P2 hp ${h.from} -> ${h.to} at ${h.at} (a ${tick} HP tick expected)`);
  for (let i = 1; i < hp.length; i++) if (hp[i].at - hp[i - 1].at !== 20) p.push(`P2 hp ticks at ${hp[i - 1].at} and ${hp[i].at} (20 frames apart expected)`);
  if (hp.some((h) => Number(h.to) >= max)) p.push('a burning tick took the last HP');
  const bit = mirrorBit(out, 'P2', '0x22C', 0x2000000);
  if (!near(bit.on[0], burn?.at) || !near(bit.off[0], burnEnd?.at)) p.push(`P2 mirror +0x22C 0x2000000 on ${bit.on.join(',') || '-'} off ${bit.off.join(',') || '-'} (with status 0 at ${burn?.at} / ${burnEnd?.at})`);
  console.log(`      P2 burning ${burn?.at}-${burnEnd?.at}, ${hp.length} ticks of ${tick} HP (max ${max}); P1 poison dur ${poison?.dur}; mirror ${bit.on}/${bit.off}`);
  return [p, res];
});

// Phase 9 step 4 (docs/mod-system-phase9.md L2, mods/status_side.h): the status side block with the fixture status-add.
const SIDE_SET = /^\[status-probe\] status: (?<who>P\d) set (?<name>[^ ]+) \((?<id>0x[0-9A-F]+)\) dur (?<dur>-?\d+) order (?<order>\d+)(?<rest>[^\n]*) at (?<at>\d+)$/gm;
const SIDE_END = /^\[status-probe\] status: (?<who>P\d) end (?<name>[^ ]+) \((?<id>0x[0-9A-F]+)\) dur (?<dur>-?\d+) elapsed (?<elapsed>-?\d+) at (?<at>\d+)$/gm;
gameTest('status-side: with status-add, status:status-add:soaked:p2 and hit:status-add:venom:p1 at fight frame 60 (versus:p1=0,p2=0,p2cpu=0,stage=0xA): P2 soaked 300 frames from 61 with 1 % of max HP every 30 frames (flag 2), burning on P2 at 120 refused (blocks), P1 venom from hit type 0x21 for 240 frames (ITM 5 against 5) with 2 % every 20 frames through ChangeHp flag 0 and a battle.damage line per tick; with wins=2 the round 2 reset clears the side slot', async () => {
  const p = [];
  const res = await forceRun('status-side', 'status:status-add:soaked:p2@frames=60;hit:status-add:venom:p1@frames=60;status:0:p2@frames=120;ko:p2@frames=700',
    { OPGA_TEST_STATUS_PROBE: '200' }, 'status-add');
  forceCommon('status-side', res, p);
  const out = res.output;
  if (!/^\[mods\] status side block: 3 extended status\(es\): status-add:soaked 0x20 hit 0x20, status-add:venom 0x21 hit 0x21, status-add:slow 0x22 hit 0x22$/m.test(out)) p.push('no "[mods] status side block: 3 extended status(es): ..." line');
  const sets = probeLines(out, SIDE_SET), ends = probeLines(out, SIDE_END);
  const soaked = sets.find((s) => s.who === 'P2' && s.name === 'status-add:soaked');
  const soakedEnd = ends.find((s) => s.who === 'P2' && s.name === 'status-add:soaked');
  const venom = sets.find((s) => s.who === 'P1' && s.name === 'status-add:venom');
  const venomEnd = ends.find((s) => s.who === 'P1' && s.name === 'status-add:venom');
  if (!soaked || soaked.id !== '0x20' || soaked.dur !== '300' || soaked.order !== '2' || soaked.at !== 61) p.push(`P2 soaked: ${soaked ? `${soaked.id} dur ${soaked.dur} order ${soaked.order} at ${soaked.at}` : 'no set line'} (0x20 dur 300 order 2 at 61 expected)`);
  if (!soakedEnd || soakedEnd.at !== 361 || soakedEnd.elapsed !== '300') p.push(`P2 soaked end: ${soakedEnd ? `at ${soakedEnd.at} elapsed ${soakedEnd.elapsed}` : 'no end line'} (at 361, elapsed 300 expected)`);
  if (!venom || venom.id !== '0x21' || venom.dur !== '240' || venom.at !== 61) p.push(`P1 venom: ${venom ? `${venom.id} dur ${venom.dur} at ${venom.at}` : 'no set line'} (0x21 dur 240 at 61 expected)`);
  if (!venomEnd || venomEnd.at !== 301 || venomEnd.elapsed !== '240') p.push(`P1 venom end: ${venomEnd ? `at ${venomEnd.at} elapsed ${venomEnd.elapsed}` : 'no end line'} (at 301, elapsed 240 expected)`);
  if (!/^\[test-entry\] force: hit:status-add:venom:p1: status-add:venom hit type 0x21$/m.test(out)) p.push('no "force: hit:status-add:venom:p1: status-add:venom hit type 0x21" line');
  // Burning at 120: blocked by soaked, so no set line for status 0 and the refusal on the probe.
  if (probeLines(out, STATUS_SET).some((s) => s.who === 'P2' && s.id === '0')) p.push('P2 burning was set while soaked (blocks vanilla:burning)');
  if (!/^\[status-probe\] status: P2 refused 0 \(blocked by status-add:soaked\) at 121$/m.test(out)) p.push('no "status: P2 refused 0 (blocked by status-add:soaked) at 121" line');
  const maxOf = (who) => Number(probeLines(out, FIGHTER_LINE).find((f) => f.who === who)?.max ?? 0);
  const max2 = maxOf('P2'), max1 = maxOf('P1');
  const soakedTick = Math.trunc(max2 * 1.0) / 100 | 0, venomTick = Math.trunc(max1 * 2.0) / 100 | 0;
  const hp2 = probeLines(out, HP_LINE).filter((h) => h.who === 'P2' && h.at > 61 && h.at <= 361);
  if (hp2.length !== 10) p.push(`P2: ${hp2.length} HP lines while soaked (10 expected)`);
  hp2.forEach((h, i) => {
    if (Number(h.to) - Number(h.from) !== soakedTick) p.push(`P2 hp ${h.from} -> ${h.to} at ${h.at} (a ${soakedTick} HP tick expected)`);
    if (h.at !== 90 + 30 * i) p.push(`P2 soaked tick ${i + 1} at ${h.at} (${90 + 30 * i} expected)`);
  });
  if (hp2.some((h) => Number(h.to) >= max2)) p.push('a soaked tick took the last HP');
  const hp1 = probeLines(out, HP_LINE).filter((h) => h.who === 'P1' && h.at > 61 && h.at <= 301);
  if (hp1.length !== 12) p.push(`P1: ${hp1.length} HP lines while venomed (12 expected)`);
  hp1.forEach((h, i) => {
    if (Number(h.to) - Number(h.from) !== venomTick) p.push(`P1 hp ${h.from} -> ${h.to} at ${h.at} (a ${venomTick} HP tick expected)`);
    if (h.at !== 80 + 20 * i) p.push(`P1 venom tick ${i + 1} at ${h.at} (${80 + 20 * i} expected)`);
  });
  const damage1 = probeDamage(out).filter((d) => d.player === 1 && d.amount === -venomTick);
  if (damage1.length !== 12) p.push(`P1: ${damage1.length} battle.damage lines of ${-venomTick} (12 venom ticks through ChangeHp expected)`);
  const damage2 = probeDamage(out).filter((d) => d.player === 2 && d.amount === -soakedTick);
  if (damage2.length !== 10) p.push(`P2: ${damage2.length} battle.damage lines of ${-soakedTick} (10 soaked ticks expected)`);
  console.log(`      P2 soaked ${soaked?.at}-${soakedEnd?.at} ${hp2.length} ticks of ${soakedTick}; P1 venom ${venom?.at}-${venomEnd?.at} ${hp1.length} ticks of ${venomTick}, ${damage1.length} damage lines`);
  // Run 2: two rounds; the round 2 reset (CharaParam::Reset from ResetForRound) clears the side slot set in round 1 (frames
  // 0: no time limit, so it is still on when the round ends).
  const two = await forceRun('status-side-rounds', 'status:status-add:soaked:p2:0@frames=60;ko:p2@frames=200',
    { OPGA_TEST_STATUS_PROBE: '100', OPGA_TEST_ENTER: `${FORCE_ENTER},wins=2` }, 'status-add');
  forceCommon('status-side-rounds', two, p);
  const tout = two.output;
  const cleared = tout.search(/^\[status-probe\] status: P2 side cleared by reset: status-add:soaked \(0x20\) at \d+$/m);
  if (cleared < 0) p.push('rounds run: no "status: P2 side cleared by reset: status-add:soaked (0x20)" line');
  if (probeLines(tout, SIDE_END).some((s) => s.who === 'P2')) p.push('rounds run: the soaked slot ended instead of being cleared by the reset');
  const round2 = probeLines(tout.slice(Math.max(cleared, 0)), SIDE_SET).filter((s) => s.who === 'P2');
  if (round2.some((s) => /again/.test(s.rest))) p.push('rounds run: a round 2 set of soaked reads as a re-set (the slot survived the reset)');
  res.seconds += two.seconds;
  return [p, res];
});

// The identity case of step 4: vanilla hit types with status-add loaded (and nothing of it used) and without a mod give
// the same status probe lines (addresses aside). The mirror words are compared on their status bits only (vault
// entities/status-effects "Storage"; +0x230 whole): the idle CPU's motion bits (+0x228 0x2, +0x22C 0x40 / 1 / 4) differ
// from run to run with no mod at all (seen in the first runs of this case).
const STATUS_MIRROR_MASKS = { '0x228': 0x1 | 0x4 | 0x10 | 0x40 | 0x80 | 0x100 | 0x2000 | 0x10000 | 0x20000 | 0x80000,
  '0x22C': 0x2000000 | 0x2000, '0x230': 0xFFFFFFFF };
function statusProbeIdentityLines(out) {
  const hex = (v) => `0x${(v >>> 0).toString(16).toUpperCase()}`;
  const lines = [];
  for (const m of out.matchAll(/^\[status-probe\] (?!armed)(.*)$/gm)) {
    let line = m[1];
    const mirror = /^mirror: (P\d) \+(0x[0-9A-F]+) (0x[0-9A-F]+) -> (0x[0-9A-F]+) at (\d+)$/.exec(line);
    if (mirror) {
      const mask = STATUS_MIRROR_MASKS[mirror[2]] ?? 0xFFFFFFFF;
      const a = parseInt(mirror[3], 16) & mask, b = parseInt(mirror[4], 16) & mask;
      if (a === b) continue;
      line = `mirror: ${mirror[1]} +${mirror[2]} ${hex(a)} -> ${hex(b)} at ${mirror[5]}`;
    }
    line = line.replace(/; mirror (0x[0-9A-F]+) (0x[0-9A-F]+) (0x[0-9A-F]+);/, (_, a, b, c) =>
      `; mirror ${hex(parseInt(a, 16) & STATUS_MIRROR_MASKS['0x228'])} ${hex(parseInt(b, 16) & STATUS_MIRROR_MASKS['0x22C'])} ${c};`);
    lines.push(line.replace(/0x[0-9A-F]{8}/g, '<addr>'));
  }
  return lines;
}
gameTest('status-identity: hit:1:p2, hit:2:p1 at 60 and hit:6:p2 at 400 (versus:p1=0,p2=0,p2cpu=0,stage=0xA) with status-add loaded and with no mod: equal status probe lines', async () => {
  const p = [];
  const force = 'hit:1:p2@frames=60;hit:2:p1@frames=60;hit:6:p2@frames=400;ko:p2@frames=1000';
  const mod = await forceRun('status-identity-mod', force, { OPGA_TEST_STATUS_PROBE: '300,600' }, 'status-add');
  const none = await forceRun('status-identity-none', force, { OPGA_TEST_STATUS_PROBE: '300,600' });
  forceCommon('status-identity-mod', mod, p);
  forceCommon('status-identity-none', none, p);
  if (!/^\[mods\] status side block: 3 extended status/m.test(mod.output)) p.push('mod run: no side block line (status-add not loaded?)');
  if (/^\[mods\] status side block/m.test(none.output)) p.push('no-mod run: a side block line');
  const a = statusProbeIdentityLines(mod.output), b = statusProbeIdentityLines(none.output);
  const first = a.findIndex((l, i) => l !== b[i]);
  if (a.length !== b.length || first >= 0) p.push(`status probe lines differ (${a.length} with status-add, ${b.length} without; first at ${first}: '${a[first] ?? '-'}' / '${b[first] ?? '-'}')`);
  if (a.some((l) => /side|status-add/.test(l))) p.push('mod run: a side slot on the probe');
  const sets = probeLines(none.output, STATUS_SET);
  for (const [who, id] of [['P2', '0'], ['P1', '1'], ['P2', '4']]) if (!sets.some((s) => s.who === who && s.id === id)) p.push(`no-mod run: no set line for ${who} status ${id}`);
  console.log(`      ${a.length} / ${b.length} probe lines`);
  mod.seconds += none.seconds;
  return [p, mod];
});

// ---- phase 9 step 7: the status hook points and opga.status (mods/points/status.h, mods/script_status.cpp) ----

const statusModLine = (out, mod, re) => new RegExp(`^\\[mod:${mod}\\] ${re}$`, 'm').test(out);
gameTest('status-script: with status-script, hit:1:p2 at 30, hit:1:p1 and hit:2:p2 at 60 (versus:p1=0,p2=0,p2cpu=0,stage=0xA): status.applying denies P1\'s burning; P2\'s poison heals 10 HP every 60 frames through a status.tick provider (vanilla() never called); opga.status.set / clear put oil on and off; status.applied / status.ended with their causes', async () => {
  const p = [];
  const res = await forceRun('status-script', 'hit:1:p2@frames=30;hit:1:p1@frames=60;hit:2:p2@frames=60;ko:p2@frames=800',
    { OPGA_TEST_STATUS_PROBE: '300' }, 'status-script');
  forceCommon('status-script', res, p);
  const out = res.output;
  if (!statusModLine(out, 'status-script', 'loaded: status\\.applying true, status\\.tick true, status\\.set true, status\\.get true')) p.push('no load line of status-script');
  if (!/^\[mods\] status ticks taken over \(L4\): vanilla:poison$/m.test(out)) p.push('no "[mods] status ticks taken over (L4): vanilla:poison" line');
  const sets = probeLines(out, STATUS_SET), ends = probeLines(out, STATUS_END);
  // P1: burning denied by the veto (no set line, the probe's refusal, the script's line).
  if (sets.some((s) => s.who === 'P1' && s.id === '0')) p.push('P1 burning was set (status.applying denies it)');
  if (!/^\[status-probe\] status: P1 refused 0 \(denied by status\.applying\) at \d+$/m.test(out)) p.push('no "status: P1 refused 0 (denied by status.applying)" line');
  if (!statusModLine(out, 'status-script', 'applying denied: P1 vanilla:burning \\(300 frames, cause hit\\)')) p.push('no "applying denied: P1 vanilla:burning (300 frames, cause hit)" line');
  // P2: burning from 31 (allowed, damage to heal), poison from 61.
  const burn = sets.find((s) => s.who === 'P2' && s.id === '0');
  const poison = sets.find((s) => s.who === 'P2' && s.id === '1');
  if (!burn || burn.dur !== '300' || burn.at !== 31) p.push(`P2 burning: ${burn ? `dur ${burn.dur} at ${burn.at}` : 'no set line'} (dur 300 at 31 expected)`);
  if (!poison || poison.dur !== '600' || poison.at !== 61) p.push(`P2 poison: ${poison ? `dur ${poison.dur} at ${poison.at}` : 'no set line'} (dur 600 at 61 expected)`);
  // The provider's heals: HP taken down by 10 at poison elapsed 60, 120, ..., 600 (fight frames 120 ... 660).
  const heals = probeLines(out, HP_LINE).filter((h) => h.who === 'P2' && Number(h.to) - Number(h.from) === -10);
  if (heals.length !== 10) p.push(`P2: ${heals.length} heals of 10 (10 expected: poison elapsed 60 ... 600)`);
  heals.forEach((h, i) => { if (!near(h.at, 120 + 60 * i, 1)) p.push(`P2 heal ${i + 1} at ${h.at} (${120 + 60 * i} expected)`); });
  const healCalls = probeDamage(out).filter((d) => d.player === 2 && d.amount === 10);
  if (healCalls.length !== 10) p.push(`P2: ${healCalls.length} battle.damage lines of +10 (10 ChangeHp heals expected)`);
  // opga.status.set / clear of oil at poison elapsed 120 / 240.
  const oil = sets.find((s) => s.who === 'P2' && s.id === '4');
  const oilEnd = ends.find((s) => s.who === 'P2' && s.id === '4');
  if (!oil || oil.dur !== '0' || !near(oil.at, 181, 1)) p.push(`P2 oil: ${oil ? `dur ${oil.dur} at ${oil.at}` : 'no set line'} (dur 0 at 181 expected)`);
  if (!oilEnd || !near(oilEnd.at, 301, 1)) p.push(`P2 oil end: ${oilEnd ? `at ${oilEnd.at}` : 'no end line'} (at 301 expected)`);
  for (const [re, what] of [
    ['set oil: true', 'set oil: true'],
    ['clear oil: true \\(vanilla:oil active false dur 0 elapsed \\d+ order 0\\)', 'clear oil: true (... active false ...)'],
    ['tick: P2 vanilla:poison elapsed 60: heal 10 \\(vanilla:poison active true dur 600 elapsed 60 order \\d+\\)', 'the first tick line with opga.status.get'],
    ['applied: P2 vanilla:burning \\(0\\) dur 300 cause hit', 'applied burning cause hit'],
    ['applied: P2 vanilla:poison \\(1\\) dur 600 cause hit', 'applied poison cause hit'],
    ['applied: P2 vanilla:oil \\(4\\) dur 0 cause set', 'applied oil cause set'],
    ['ended: P2 vanilla:oil \\(4\\) elapsed \\d+ cause clear', 'ended oil cause clear'],
    ['ended: P2 vanilla:burning \\(0\\) elapsed 301 cause time', 'ended burning cause time'],
    ['battle\\.end: 10 heals, vanilla\\(\\) called 0 times', 'battle.end: 10 heals, vanilla() called 0 times'],
  ]) if (!statusModLine(out, 'status-script', re)) p.push(`no "${what}" line of status-script`);
  if (statusModLine(out, 'status-script', 'applied: P1 vanilla:burning.*')) p.push('an applied event for P1\'s denied burning');
  console.log(`      P2 burning ${burn?.at}, poison ${poison?.at}, ${heals.length} heals at ${heals.map((h) => h.at).join(',')}; oil ${oil?.at}-${oilEnd?.at}`);
  return [p, res];
});

gameTest('status-edit: with status-edit (edit = "vanilla:burning", duration 600, tick 1 % every 20), hit:1:p2 at 60 (versus:p1=0,p2=0,p2cpu=0,stage=0xA): burning 600 frames (ITM 5 against 5) with 26 HP every 20 frames instead of the game\'s 13', async () => {
  const p = [];
  const res = await forceRun('status-edit', 'hit:1:p2@frames=60;ko:p2@frames=800', { OPGA_TEST_STATUS_PROBE: '300' }, 'status-edit');
  forceCommon('status-edit', res, p);
  const out = res.output;
  if (!/^\[mods\] status ticks taken over \(L4\): vanilla:burning$/m.test(out)) p.push('no "[mods] status ticks taken over (L4): vanilla:burning" line');
  const burn = probeLines(out, STATUS_SET).find((s) => s.who === 'P2' && s.id === '0');
  const end = probeLines(out, STATUS_END).find((s) => s.who === 'P2' && s.id === '0');
  if (!burn || burn.dur !== '600' || burn.at !== 61) p.push(`P2 burning: ${burn ? `dur ${burn.dur} at ${burn.at}` : 'no set line'} (dur 600 at 61 expected)`);
  if (!end || end.at !== 661 || end.elapsed !== '600') p.push(`P2 burning end: ${end ? `at ${end.at} elapsed ${end.elapsed}` : 'no end line'} (at 661, elapsed 600 expected)`);
  const max = Number(probeLines(out, FIGHTER_LINE).find((f) => f.who === 'P2')?.max ?? 0);
  const tick = Math.trunc(Math.trunc(max * 1.0) / 100);
  const hp = probeLines(out, HP_LINE).filter((h) => h.who === 'P2' && h.at > 61 && h.at <= 661);
  if (hp.length !== 30) p.push(`P2: ${hp.length} HP lines while burning (30 expected: elapsed 20 ... 600)`);
  hp.forEach((h, i) => {
    if (Number(h.to) - Number(h.from) !== tick) p.push(`P2 hp ${h.from} -> ${h.to} at ${h.at} (a ${tick} HP tick expected)`);
    if (h.at !== 80 + 20 * i) p.push(`P2 burning tick ${i + 1} at ${h.at} (${80 + 20 * i} expected)`);
  });
  // The force ko:p2 deals -max at 800; every other damage of P2 is a burning tick.
  const damage = probeDamage(out).filter((d) => d.player === 2 && d.amount < 0 && d.amount !== -d.max);
  if (damage.length !== 30) p.push(`P2: ${damage.length} battle.damage lines of burning (30 expected)`);
  if (damage.some((d) => d.amount !== -tick)) p.push(`P2: a battle.damage line other than ${-tick} (the game's 0.5 % case ran?)`);
  console.log(`      P2 burning ${burn?.at}-${end?.at}, ${hp.length} ticks of ${tick} (max ${max})`);
  return [p, res];
});

gameTest('status-script-identity: the inputs of status-identity with status-vanilla (every vanilla tick through a provider that returns vanilla(), pass-through from_hit and applying) and with no mod: equal status probe lines and damage', async () => {
  const p = [];
  const force = 'hit:1:p2@frames=60;hit:2:p1@frames=60;hit:6:p2@frames=400;ko:p2@frames=1000';
  const mod = await forceRun('status-script-identity-mod', force, { OPGA_TEST_STATUS_PROBE: '300,600' }, 'status-vanilla');
  const none = await forceRun('status-script-identity-none', force, { OPGA_TEST_STATUS_PROBE: '300,600' });
  forceCommon('status-script-identity-mod', mod, p);
  forceCommon('status-script-identity-none', none, p);
  if (!/^\[mods\] status ticks taken over \(L4\): vanilla:burning, vanilla:poison, (.*, )?vanilla:carried$/m.test(mod.output)) p.push('mod run: no "[mods] status ticks taken over (L4): vanilla:burning, ..." line');
  const taken = (mod.output.match(/^\[mods\] status ticks taken over \(L4\): (.*)$/m)?.[1] ?? '').split(', ').filter(Boolean);
  if (taken.length !== 16) p.push(`mod run: ${taken.length} vanilla ticks taken over (16 expected)`);
  const endLine = mod.output.match(/^\[mod:status-vanilla\] battle\.end: (\d+) tick calls through vanilla\(\), (\d+) hits, (\d+) applied, (\d+) ended$/m);
  if (!endLine) p.push('mod run: no battle.end line of status-vanilla');
  else if (Number(endLine[1]) < 1000 || Number(endLine[2]) < 3 || Number(endLine[3]) < 3 || Number(endLine[4]) < 2) p.push(`mod run: ${endLine[0]} (>= 1000 tick calls, >= 3 hits, >= 3 applied, >= 2 ended expected)`);
  const a = statusProbeIdentityLines(mod.output), b = statusProbeIdentityLines(none.output);
  const first = a.findIndex((l, i) => l !== b[i]);
  if (a.length !== b.length || first >= 0) p.push(`status probe lines differ (${a.length} with status-vanilla, ${b.length} without; first at ${first}: '${a[first] ?? '-'}' / '${b[first] ?? '-'}')`);
  // The damage that changed HP (the idle CPU's 0-damage hits vary from run to run with no mod at all, as its motion bits).
  for (const player of [1, 2]) {
    const da = probeDamage(mod.output).filter((d) => d.player === player && d.amount !== 0).map((d) => `${d.amount}/${d.applied}/${d.taken}`).join(' ');
    const db = probeDamage(none.output).filter((d) => d.player === player && d.amount !== 0).map((d) => `${d.amount}/${d.applied}/${d.taken}`).join(' ');
    if (da !== db) p.push(`P${player}: battle.damage lines differ with status-vanilla`);
  }
  const sets = probeLines(none.output, STATUS_SET);
  for (const [who, id] of [['P2', '0'], ['P1', '1'], ['P2', '4']]) if (!sets.some((s) => s.who === who && s.id === id)) p.push(`no-mod run: no set line for ${who} status ${id}`);
  console.log(`      ${a.length} / ${b.length} probe lines; ${endLine?.[0] ?? '-'}`);
  mod.seconds += none.seconds;
  return [p, mod];
});

gameTest('force-effect: item_effect:2:p1 (900 frames by default) and item_effect:0:p2:120 at fight frame 60 (no mod): the slots count down and end, mirror +0x230 bits 4 and 1 follow them', async () => {
  const p = [];
  const res = await forceRun('force-effect', 'item_effect:2:p1@frames=60;item_effect:0:p2:120@frames=60;ko:p2@frames=1100', { OPGA_TEST_STATUS_PROBE: '300' });
  forceCommon('force-effect', res, p);
  const out = res.output;
  const lines = probeLines(out, EFFECT_LINE);
  const check = (who, slot, left, bit) => {
    const on = lines.find((l) => l.who === who && l.slot === String(slot) && l.what === 'on');
    const off = lines.find((l) => l.who === who && l.slot === String(slot) && l.what === 'off');
    // CharaParam::Update counted the slot down once before the probe's read at 61; it ends after ${left} updates.
    if (!on || on.left !== String(left - 1) || on.at !== 61) p.push(`${who} slot ${slot}: ${on ? `on ${on.left} at ${on.at}` : 'no on line'} (on ${left - 1} at 61 expected)`);
    if (!off || !near(off.at, 60 + left, 1)) p.push(`${who} slot ${slot}: ${off ? `off at ${off.at}` : 'no off line'} (at ${60 + left} expected)`);
    const m = mirrorBit(out, who, '0x230', bit);
    if (!near(m.on[0], on?.at) || !near(m.off[0], off?.at)) p.push(`${who} mirror +0x230 ${bit} on ${m.on.join(',') || '-'} off ${m.off.join(',') || '-'} (with slot ${slot} at ${on?.at} / ${off?.at})`);
    console.log(`      ${who} slot ${slot} ${on?.at}-${off?.at}, mirror bit ${bit} ${m.on}/${m.off}`);
  };
  if (!/^\[test-entry\] force: item_effect:2:p1 P1 \(frames 60, fight frame 60, round 0\): SetStatusDefaultDuration\(cp 0x[0-9A-F]+, 0x2\): effects 2 left 900$/m.test(out)) p.push('no "force: item_effect:2:p1 ... SetStatusDefaultDuration ... effects 2 left 900" line');
  if (!/^\[test-entry\] force: item_effect:0:p2:120 P2 \(frames 60, fight frame 60, round 0\): SetStatusForDuration\(cp 0x[0-9A-F]+, 0x0, 120\): effects 0 left 120$/m.test(out)) p.push('no "force: item_effect:0:p2:120 ... SetStatusForDuration ... effects 0 left 120" line');
  check('P1', 2, 900, 4);
  check('P2', 0, 120, 1);
  return [p, res];
});

gameTest('force-item: meat, sword and barrel spawned on P1 (no mod, items at the default): the meat\'s touch heals 5 % of max HP, the sword\'s sets slot 0 for 900 frames, the barrel is picked up and thrown, its hit row in the item.hit_types copy', async () => {
  const p = [];
  const force = 'status:0:p1@frames=1;item:0x1013:p1@frames=300;item:0x1018:p1@frames=400;item:0x1000:p1:1.5@frames=500;' +
    'pickup:p1@frames=520;release:p1:1@frames=560;ko:p2@frames=900';
  const res = await forceRun('force-item', force, { OPGA_TEST_STATUS_PROBE: '600', OPGA_TEST_ITEM_PROBE: '510,540,600' });
  forceCommon('force-item', res, p);
  const out = res.output;
  const CREATE = /^\[item-probe\] create: type (?<type>0x[0-9A-F]+) category (?<cat>0x[0-9A-F]+) at \([^)]*\) object (?<obj>0x[0-9A-F]+) hit row (?<row>0x[0-9A-F]+)(?<copy> \(row \d+ of item\.hit_types\))?[^\n]* at (?<at>\d+)$/gm;
  const TOUCH = /^\[item-probe\] touch: (?<who>P\d) type (?<type>0x[0-9A-F]+) object (?<obj>0x[0-9A-F]+) via (?<via>\S+) at (?<at>\d+)$/gm;
  const HELD = /^\[item-probe\] held: (?<who>P\d) (?<what>none|object (?<obj>0x[0-9A-F]+) type (?<type>0x[0-9A-F]+)[^\n]*) at (?<at>\d+)$/gm;
  const creates = probeLines(out, CREATE), touches = probeLines(out, TOUCH), held = probeLines(out, HELD);
  const meat = creates.find((c) => c.type === '0x1013' && c.at === 300);
  const sword = creates.find((c) => c.type === '0x1018' && c.at === 400);
  const barrel = creates.find((c) => c.type === '0x1000' && c.at === 500);
  if (!meat) p.push('no create line of the meat 0x1013 at 300');
  if (!sword) p.push('no create line of the sword 0x1018 at 400');
  if (!barrel || barrel.cat !== '0x2') p.push(`barrel: ${barrel ? `category ${barrel.cat}` : 'no create line of 0x1000 at 500'} (category 0x2 expected)`);
  if (barrel && !barrel.copy) p.push(`barrel hit row ${barrel.row} is not inside the item.hit_types copy`);
  const meatTouch = touches.find((t) => t.who === 'P1' && t.type === '0x1013');
  const swordTouch = touches.find((t) => t.who === 'P1' && t.type === '0x1018');
  if (!meatTouch) p.push('no "touch: P1 type 0x1013" line');
  if (!swordTouch) p.push('no "touch: P1 type 0x1018" line');
  const max = Number(probeLines(out, FIGHTER_LINE).find((f) => f.who === 'P1')?.max ?? 0);
  const heal = probeLines(out, HP_LINE).find((h) => h.who === 'P1' && meatTouch && h.at > meatTouch.at && h.at <= meatTouch.at + 2 && Number(h.to) < Number(h.from));
  if (!heal || Number(heal.from) - Number(heal.to) !== Math.min(Number(heal.from), Math.trunc(max * 0.05))) p.push(`P1 heal after the meat: ${heal ? `${heal.from} -> ${heal.to}` : 'no hp line'} (5 % of ${max} expected)`);
  const slot0 = probeLines(out, EFFECT_LINE).find((l) => l.who === 'P1' && l.slot === '0' && l.what === 'on');
  if (!slot0 || slot0.left !== '900' || !swordTouch || !near(slot0.at, swordTouch.at + 1, 1)) p.push(`P1 slot 0 after the sword: ${slot0 ? `on ${slot0.left} at ${slot0.at}` : 'no on line'} (900 after the touch at ${swordTouch?.at} expected)`);
  const pick = held.find((h) => h.who === 'P1' && h.obj && barrel && h.obj === barrel.obj);
  if (!pick || !near(pick.at, 521, 1)) p.push(`P1 held the barrel: ${pick ? `at ${pick.at}` : 'no held line'} (at 521 expected)`);
  if (!/^\[test-entry\] force: pickup:p1 P1 \([^)]*\): PickUpItem\([^)]*\) object 0x[0-9A-F]+ type 0x1000 = 1; held 0x0 -> 0x[0-9A-F]+$/m.test(out)) p.push('no "force: pickup:p1 ... type 0x1000 = 1" line');
  if (!/^\[test-entry\] force: release:p1:1 P1 \([^)]*\): ReleaseHeldItem\(0x[0-9A-F]+, 1\) = 1;/m.test(out)) p.push('no "force: release:p1:1 ... = 1" line');
  const drop = held.find((h) => h.who === 'P1' && h.what === 'none' && h.at > 560);
  if (!drop) p.push('P1 still holds the barrel after the release');
  // P224: the type records' flags (+0x14 -> obj +0x24): no spawned type keeps its (stack) desc at obj +0x4D4.
  const flagLines = [...out.matchAll(/^\[test-entry\] force: (item:\S+) P1 .* type (0x[0-9A-F]+) .* flags \+0x24 (0x[0-9A-F]+) \(record (0x[0-9A-F]+|none)\)(.*)$/gm)];
  if (flagLines.length !== 3) p.push(`${flagLines.length} item lines with "flags +0x24 ... (record ...)" (3 expected)`);
  for (const m of flagLines) {
    if ((parseInt(m[3], 16) & 0x200000) !== 0 || m[4] === 'none' || (parseInt(m[4], 16) & 0x200000) !== 0) p.push(`${m[1]}: flags +0x24 ${m[3]} record ${m[4]} (no 0x200000 expected)`);
    if (m[5]) p.push(`${m[1]}: ${m[5].trim()}`);
  }
  console.log(`      type records: ${flagLines.map((m) => `${m[2]} obj +0x24 ${m[3]} record ${m[4]}`).join('; ')}`);
  console.log(`      meat touch ${meatTouch?.via} at ${meatTouch?.at}, heal ${heal?.from}->${heal?.to}; sword touch ${swordTouch?.via} at ${swordTouch?.at}; ` +
    `barrel ${barrel?.obj} row ${barrel?.row}${barrel?.copy ?? ''}, held ${pick?.at}-${drop?.at}`);
  return [p, res];
});

// ---- phase 9 step 5: the item-effect side block, acts_as and mirror bits (mods/item_effects.h, fixture effect-add) ----

const SIDE_EFFECT = /^\[status-probe\] effect: (?<who>P\d) (?<name>[\w-]+:[\w-]+) \((?<id>0x[0-9A-F]+)\) (?<what>on|off)(?: (?<left>-?\d+))?(?<again> \(again\))?[^\n]* at (?<at>\d+)$/gm;
const SIDE_ACTS = /^\[status-probe\] acts: (?<who>P\d) (?<name>[\w-]+:[\w-]+) \((?<id>0x[0-9A-F]+)\) answers slot (?<slot>\d+) for (?<caller>\S+) \((?<lr>0x[0-9A-F]+)\) at (?<at>\d+)$/gm;
gameTest('effect-side: effect-add\'s haste on P1 and edge on P2 at fight frame 60 (versus:p1=0,p2=0,p2cpu=0,stage=0xA): the side slots count 600 frames, haste\'s mirror bit 4 follows it and GetStatusValue(cp, 2) answers 1 while the vanilla slot 2 stays off; edge (group item, bit 1) is cleared when the shield (slot 1) is set at 200 and clears the shield when set again at 400; wall without duration gets 900 frames', async () => {
  const p = [];
  const force = 'item_effect:effect-add:haste:p1@frames=60;item_effect:effect-add:edge:p2@frames=60;item_effect:1:p2@frames=200;' +
    'item_effect:effect-add:edge:p2@frames=400;item_effect:effect-add:wall:p1@frames=700;ko:p2@frames=800';
  const res = await forceRun('effect-side', force, { OPGA_TEST_STATUS_PROBE: '300,500' }, 'effect-add');
  forceCommon('effect-side', res, p);
  const out = res.output;
  for (const [id, text] of [['0x10 effect-add:haste', '600 frames, acts as 0x4, mirror 0x4'], ['0x11 effect-add:edge', '600 frames, acts as 0x1, mirror 0x1, group item'],
    ['0x12 effect-add:wall', '900 frames (default), acts as 0x2, mirror 0x2']]) {
    if (!out.split(/\r?\n/).includes(`[mods] item effect ${id}: side slot, ${text}`)) p.push(`no "[mods] item effect ${id}: side slot, ${text}" line`);
  }
  if (!/^\[test-entry\] force: item_effect:effect-add:haste:p1 P1 \(frames 60, fight frame 60, round 0\): SetStatusDefaultDuration\(cp 0x[0-9A-F]+, 0x10\): effects 0x10 effect-add:haste left 600$/m.test(out)) p.push('no "force: item_effect:effect-add:haste:p1 ... effects 0x10 effect-add:haste left 600" line');
  const side = probeLines(out, SIDE_EFFECT), vanilla = probeLines(out, EFFECT_LINE), acts = probeLines(out, SIDE_ACTS);
  const find = (list, who, key, what, from = 0) => list.find((l) => l.who === who && (l.name === key || l.slot === key) && l.what === what && l.at >= from);
  // P1 haste: on 599 at 61, off at 660 (600 countdowns from fight frame 60), bit 4 with it, the vanilla slot 2 never on.
  const hOn = find(side, 'P1', 'effect-add:haste', 'on'), hOff = find(side, 'P1', 'effect-add:haste', 'off');
  if (!hOn || hOn.left !== '599' || hOn.at !== 61) p.push(`P1 haste: ${hOn ? `on ${hOn.left} at ${hOn.at}` : 'no on line'} (on 599 at 61 expected)`);
  if (!hOff || !near(hOff.at, 660, 1)) p.push(`P1 haste: ${hOff ? `off at ${hOff.at}` : 'no off line'} (at 660 expected)`);
  const b4 = mirrorBit(out, 'P1', '0x230', 4);
  if (!near(b4.on[0], hOn?.at, 0) || !near(b4.off[0], hOff?.at, 0)) p.push(`P1 +0x230 bit 4 on ${b4.on.join(',') || '-'} off ${b4.off.join(',') || '-'} (with haste at ${hOn?.at} / ${hOff?.at})`);
  if (vanilla.some((l) => l.who === 'P1' && l.slot === '2')) p.push('P1 vanilla slot 2 changed (haste only acts as it)');
  // The idle P1 never moves, so the acts_as answers are read from a second run with P1 a level 4 CPU (it walks, dashes
  // and jumps): GetStatusValue(cp, 2) answers 1 for the movement callers while haste is on, never for CharaStateFx::Update.
  // The vanilla sword (slot 0) is set for the same 600 frames: a fighting fighter's CharaParam::Update does not run every
  // frame (hit stop), and the side slot must end with the vanilla slot.
  if (acts.some((a) => a.who === 'P1' && a.name === 'effect-add:haste' && a.caller === 'CharaStateFx::Update')) p.push('haste answered CharaStateFx::Update\'s loop');
  const moving = await forceRun('effect-side-cpu', 'item_effect:effect-add:haste:p1@frames=60;item_effect:0:p1:600@frames=60;ko:p2@frames=700', { OPGA_TEST_STATUS_PROBE: '300' }, 'effect-add',
    { enter: 'versus:p1=0,p1cpu=4,p2=0,p2cpu=0,stage=0xA' });
  forceCommon('effect-side-cpu', moving, p);
  res.seconds += moving.seconds;
  const answered = probeLines(moving.output, SIDE_ACTS).filter((a) => a.who === 'P1' && a.name === 'effect-add:haste');
  const MOVERS = ['GetMoveSpeedRate', 'JumpMain', 'AirJumpMain', 'DashMain'];
  if (!answered.some((a) => a.slot === '2' && MOVERS.includes(a.caller))) p.push('cpu run: no "acts: P1 effect-add:haste (0x10) answers slot 2 for GetMoveSpeedRate / JumpMain / DashMain" line');
  if (answered.some((a) => a.slot !== '2')) p.push(`cpu run: haste answered another slot (${answered.find((a) => a.slot !== '2').slot})`);
  if (answered.some((a) => a.caller === 'CharaStateFx::Update')) p.push('cpu run: haste answered CharaStateFx::Update\'s loop');
  const total = moving.output.match(/^\[status-probe\] acts: P1 effect-add:haste \(0x10\) answered (slot 2: [^\n]*) at (\d+)\r?$/m);
  if (!total) p.push('cpu run: no "acts: P1 effect-add:haste (0x10) answered slot 2: ..." total at its end');
  const mOff = probeLines(moving.output, SIDE_EFFECT).find((l) => l.who === 'P1' && l.name === 'effect-add:haste' && l.what === 'off');
  const swordOff = probeLines(moving.output, EFFECT_LINE).find((l) => l.who === 'P1' && l.slot === '0' && l.what === 'off');
  if (!mOff || !swordOff || mOff.at !== swordOff.at) p.push(`cpu run: haste ${mOff ? `off at ${mOff.at}` : 'no off line'}, the sword (slot 0, 600 frames) ${swordOff ? `off at ${swordOff.at}` : 'no off line'} (the same frame expected)`);
  console.log(`      cpu run: haste off at ${mOff?.at}, sword off at ${swordOff?.at}`);
  // P2 edge (group item): on at 61, off at 201 with the shield on 899, on again at 401 with the shield off.
  const eOn = find(side, 'P2', 'effect-add:edge', 'on'), eOff = find(side, 'P2', 'effect-add:edge', 'off');
  const eOn2 = find(side, 'P2', 'effect-add:edge', 'on', 300);
  const sOn = find(vanilla, 'P2', '1', 'on'), sOff = find(vanilla, 'P2', '1', 'off');
  if (!eOn || eOn.left !== '599' || eOn.at !== 61) p.push(`P2 edge: ${eOn ? `on ${eOn.left} at ${eOn.at}` : 'no on line'} (on 599 at 61 expected)`);
  if (!eOff || eOff.at !== 201) p.push(`P2 edge: ${eOff ? `off at ${eOff.at}` : 'no off line'} (at 201, the shield's set, expected)`);
  if (!sOn || sOn.left !== '899' || sOn.at !== 201) p.push(`P2 slot 1: ${sOn ? `on ${sOn.left} at ${sOn.at}` : 'no on line'} (on 899 at 201 expected)`);
  if (!eOn2 || eOn2.left !== '599' || eOn2.at !== 401) p.push(`P2 edge again: ${eOn2 ? `on ${eOn2.left} at ${eOn2.at}` : 'no on line'} (on 599 at 401 expected)`);
  if (!sOff || sOff.at !== 401) p.push(`P2 slot 1: ${sOff ? `off at ${sOff.at}` : 'no off line'} (at 401, edge's group clear, expected)`);
  const b1 = mirrorBit(out, 'P2', '0x230', 1), b2 = mirrorBit(out, 'P2', '0x230', 2);
  if (b1.on[0] !== 61 || b1.off[0] !== 201 || b1.on[1] !== 401) p.push(`P2 +0x230 bit 1 on ${b1.on.join(',') || '-'} off ${b1.off.join(',') || '-'} (on 61, off 201, on 401 expected)`);
  if (b2.on[0] !== 201 || b2.off[0] !== 401) p.push(`P2 +0x230 bit 2 on ${b2.on.join(',') || '-'} off ${b2.off.join(',') || '-'} (the shield 201-401 expected)`);
  // P1 wall: no duration, the 900-frame default.
  const wOn = find(side, 'P1', 'effect-add:wall', 'on');
  if (!wOn || wOn.left !== '899' || wOn.at !== 701) p.push(`P1 wall: ${wOn ? `on ${wOn.left} at ${wOn.at}` : 'no on line'} (on 899 at 701 expected)`);
  const w2 = mirrorBit(out, 'P1', '0x230', 2);
  if (w2.on[0] !== 701) p.push(`P1 +0x230 bit 2 on ${w2.on.join(',') || '-'} (701 expected)`);
  if (!/^\[status-probe\] snapshot at 300: P1 [^\n]*; side effects 0x10 left 360/m.test(out)) p.push('no "snapshot at 300: P1 ... side effects 0x10 left 360" line');
  console.log(`      P1 haste ${hOn?.at}-${hOff?.at} (bit 4 ${b4.on}/${b4.off}), answered ${[...new Set(answered.map((a) => a.caller))].join(', ') || '-'}; ${total?.[1] ?? ''}`);
  console.log(`      P2 edge ${eOn?.at}-${eOff?.at}, ${eOn2?.at}-; shield ${sOn?.at}-${sOff?.at}; P1 wall ${wOn?.at} left ${wOn?.left}`);
  return [p, res];
});

// The status probe's lines of what the item-effect routes touch: the effect lines, the +0x230 mirror lines and the
// snapshots' effects and +0x230 word. The +0x228 / +0x22C words and HP carry other game state that two runs of the same
// entry need not share (seen: +0x22C bit 4 of both idle fighters one frame apart, an unforced +0x228 event in one run).
const identityLines = (out) => [...out.matchAll(/^\[status-probe\] (.*?)\r?$/gm)].map((m) => m[1]).flatMap((l) => {
  if (/^(effect|acts): /.test(l) || /^mirror: P\d \+0x230 /.test(l)) return [l];
  const snap = l.match(/^(snapshot at \d+: P\d) .*; (effects [^;]*); mirror \S+ \S+ (\S+);.*?((?:; side effects .*)?)$/);
  return snap ? [`${snap[1]} ${snap[2]}; +0x230 ${snap[3]}${snap[4]}`] : [];
});
gameTest('effect-identity: item_effect:2:p1 and :0:p2 at fight frame 60, :3:p1 at 800 (versus:p1=0,p2=0,p2cpu=0,stage=0xA) with effect-add loaded and unused and without a mod: equal effect lines, +0x230 mirror lines and snapshot effects', async () => {
  const p = [];
  const force = 'item_effect:2:p1@frames=60;item_effect:0:p2@frames=60;item_effect:3:p1@frames=800;ko:p2@frames=1000';
  const withMod = await forceRun('effect-identity-mod', force, { OPGA_TEST_STATUS_PROBE: '300,900' }, 'effect-add');
  forceCommon('effect-identity (effect-add)', withMod, p);
  const without = await forceRun('effect-identity', force, { OPGA_TEST_STATUS_PROBE: '300,900' });
  forceCommon('effect-identity (no mod)', without, p);
  if (!withMod.output.includes('[mods] item effect 0x10 effect-add:haste: side slot')) p.push('effect-add run: no "[mods] item effect 0x10" line (the mod was not loaded)');
  const a = identityLines(withMod.output), b = identityLines(without.output);
  if (a.length < 8) p.push(`only ${a.length} effect / +0x230 / snapshot lines`);
  const n = Math.max(a.length, b.length);
  for (let i = 0; i < n; i++) {
    if (a[i] !== b[i]) {
      p.push(`line ${i + 1} differs: with effect-add "${a[i] ?? '(none)'}", without "${b[i] ?? '(none)'}"`);
      break;
    }
  }
  if (/acts: |effect: P\d [\w-]+:/.test(a.join('\n'))) p.push('a side-slot line in the effect-add run');
  console.log(`      ${a.length} / ${b.length} effect / +0x230 / snapshot lines${a.length === b.length && a.every((l, i) => l === b[i]) ? ', equal' : ''}`);
  withMod.seconds += without.seconds;
  return [p, withMod];
});

// ---- phase 9 step 14: the runtime HUD layer for icons (mods/points/hud.h; fixtures status-add, effect-add, hud-icons) ----

// A direct Versus root with the three fixtures and the icons written.
function hudRoot(name) {
  const enabled = ['status-add', 'effect-add', 'hud-icons'];
  const { userData, mods } = makeGameRoot(name, null, enabled, { skipLogos: true, skipMovie: true });
  for (const f of enabled) fs.cpSync(path.join(FIXTURES, f), mods, { recursive: true });
  writeHudIcons(mods);
  writeDirectConfig(userData, enabled);
  return { userData, mods };
}
const HUD_ICON_LINE = /^\[status-hud\] icon: (?<who>P\d) (?<name>[\w-]+:[\w-]+) \((?<id>0x[0-9A-F]+)\)(?: order (?<order>\d+))? at \((?<x>[0-9.]+), (?<y>[0-9.]+)\) size (?<size>[0-9.]+) picture (?<picture>\S+) at (?<at>\d+)$/gm;
const HUD_NONE = /^\[status-hud\] icons: (?<who>P\d) none at (?<at>\d+)$/gm;
const HUD_SHOWN = /^\[status-hud\] shown: (?<who>P\d) (?<from>\d+) -> (?<to>\d+) at (?<at>\d+)$/gm;

gameTest('status-icons-lines: with status-add, effect-add and hud-icons (versus:p1=0,p2=0,p2cpu=0,stage=0xA, headless, OPGA_TEST_HUD_PROBE): soaked on P2 and haste on P1 at fight frame 30 are placed at (0.870, 0.205) and (0.130, 0.205); vanilla poison on P2 at 60 follows soaked by order (0.830); the vanilla sword on P1 at 90 comes before haste (by id); the pause slides the windows out (shown 1 -> 0, no icons) and back; the KO ends them', async () => {
  const p = [];
  const { userData } = hudRoot('status-icons-lines');
  const force = 'status:status-add:soaked:p2@frames=30;item_effect:effect-add:haste:p1@frames=30;status:1:p2@frames=60;item_effect:0:p1:300@frames=90;ko:p2@frames=700';
  const env = { OPGA_TEST_ENTER: FORCE_ENTER, OPGA_TEST_FORCE: force, OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_HUD_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '+3:START:0.2;+6:START:0.2', killMs: 150000, extraEnv: env });
  fs.writeFileSync(path.join(GAME_BASE, 'status-icons-lines', 'output.txt'), res.output);
  forceLinesCommon(res, p);
  const out = res.output;
  const icons = probeLines(out, HUD_ICON_LINE), none = probeLines(out, HUD_NONE), shown = probeLines(out, HUD_SHOWN);
  for (const l of [...icons, ...none, ...shown].sort((a, b) => a.at - b.at)) console.log(`        ${l.who} ${l.name ?? (l.from !== undefined ? `shown ${l.from}->${l.to}` : 'none')} ${l.x ?? ''} ${l.picture ?? ''} at ${l.at}`);
  const first = (who, name, from = 0) => icons.find((l) => l.who === who && l.name === name && l.at >= from);
  const soaked = first('P2', 'status-add:soaked'), haste = first('P1', 'effect-add:haste');
  if (!soaked || soaked.x !== '0.870' || soaked.y !== '0.205' || soaked.size !== '0.035' || soaked.picture !== 'icons/drop.png' || soaked.order !== '2' || !near(soaked.at, 31, 1)) {
    p.push(`P2 soaked: ${soaked ? `order ${soaked.order} at (${soaked.x}, ${soaked.y}) size ${soaked.size} ${soaked.picture} at ${soaked.at}` : 'no icon line'} (order 2 at (0.870, 0.205) size 0.035 icons/drop.png at 31 expected)`);
  }
  if (!haste || haste.x !== '0.130' || haste.picture !== 'icons/haste.png' || haste.id !== '0x10' || !near(haste.at, 31, 1)) {
    p.push(`P1 haste: ${haste ? `(${haste.x}, ${haste.y}) ${haste.picture} at ${haste.at}` : 'no icon line'} ((0.130, 0.205) icons/haste.png at 31 expected)`);
  }
  const poison = first('P2', 'vanilla:poison');
  if (!poison || poison.x !== '0.830' || poison.order !== '3' || poison.picture !== 'icons/poison.png' || !near(poison.at, 61, 1)) {
    p.push(`P2 poison: ${poison ? `order ${poison.order} at ${poison.x} at ${poison.at}` : 'no icon line'} (order 3 at 0.830 at 61: after soaked by order)`);
  }
  const sword = first('P1', 'vanilla:sword');
  const haste2 = sword && icons.find((l) => l.who === 'P1' && l.name === 'effect-add:haste' && l.at === sword.at);
  if (!sword || sword.x !== '0.130' || sword.picture !== 'icons/sword.png' || !near(sword.at, 91, 1) || !haste2 || haste2.x !== '0.170') {
    p.push(`P1 sword / haste at the sword's set: ${sword ? `sword ${sword.x} at ${sword.at}, haste ${haste2?.x}` : 'no sword line'} (sword 0.130, haste 0.170 at 91 expected)`);
  }
  // Pause (START at +3 s) slides both windows out; the second START slides them back and the icons come back.
  const out1 = shown.find((l) => l.who === 'P1' && l.from === '1' && l.to === '0'), out2 = shown.find((l) => l.who === 'P2' && l.from === '1' && l.to === '0');
  if (!out1 || !out2) p.push('no "shown: P1 1 -> 0" / "shown: P2 1 -> 0" line (the pause)');
  else {
    const gone = none.find((l) => l.who === 'P1' && l.at >= out1.at);
    if (!gone || gone.at !== out1.at) p.push(`P1 icons ${gone ? `gone at ${gone.at}` : 'not gone'} (with the window at ${out1.at})`);
    const back = shown.find((l) => l.who === 'P1' && l.from === '0' && l.to === '1' && l.at >= out1.at);
    const again = back && icons.find((l) => l.who === 'P1' && l.at >= back.at);
    if (!back || !again) p.push(`P1 window ${back ? `back at ${back.at}` : 'not back'}, icons ${again ? `again at ${again.at}` : 'not again'}`);
  }
  // The KO: the windows slide out at the end of the round and no icon is left.
  const lastNone = (who) => none.filter((l) => l.who === who).pop();
  const lastIcon = (who) => icons.filter((l) => l.who === who).pop();
  for (const who of ['P1', 'P2']) {
    if (!lastNone(who) || (lastIcon(who) && lastIcon(who).at > lastNone(who).at)) p.push(`${who}: icons still placed at the end`);
  }
  if (/\[status-hud\] the icon .* does not load/.test(out)) p.push('an icon did not load');
  return [p, res];
});
function forceLinesCommon(res, p) {
  gameCommon(res, p);
  if (!res.seen) p.push('no battle.end');
  if (!/^\[status-hud\] armed: OPGA_TEST_HUD_PROBE=1$/m.test(res.output)) p.push('no "[status-hud] armed" line');
  const refused = [...res.output.matchAll(/^\[test-entry\] (unknown action.*|force: .*(?:\(ignored\)|skipped))$/gm)].map((m) => m[1]);
  if (refused.length) p.push(`a force was refused or skipped (${refused[0]})`);
}

// The icon boxes of the 1280 x 960 capture: the window's client area (the game's picture, 4:3, no bars) sits at the
// bottom centre of the captured window rectangle (8 px side and bottom frame); centre and half side in pixels.
function hudIconBox(file, fx, fy) {
  const png = readPng(file);
  const left = (png.width - 1280) / 2, top = png.height - 960 - left;
  return { png, cx: Math.round(left + fx * 1280), cy: Math.round(top + fy * 960), half: 10 };
}
// Pixels near a colour in the inner box of an icon (each channel within 60).
function hudIconCount(file, fx, fy, [r, g, b]) {
  const { png, cx, cy, half } = hudIconBox(file, fx, fy);
  let n = 0;
  for (let y = cy - half; y <= cy + half; y++) {
    for (let x = cx - half; x <= cx + half; x++) {
      const i = (y * png.width + x) * png.channels;
      if (Math.abs(png.pixels[i] - r) <= 60 && Math.abs(png.pixels[i + 1] - g) <= 60 && Math.abs(png.pixels[i + 2] - b) <= 60) n++;
    }
  }
  return n;
}
// The mean channel difference of two captures in an icon box.
function hudIconDiff(a, b, fx, fy) {
  const A = hudIconBox(a, fx, fy), B = readPng(b);
  if (A.png.width !== B.width || A.png.height !== B.height) return null;
  let sum = 0, n = 0;
  for (let y = A.cy - A.half; y <= A.cy + A.half; y++) {
    for (let x = A.cx - A.half; x <= A.cx + A.half; x++) {
      const i = (y * B.width + x) * B.channels;
      for (let c = 0; c < 3; c++) { sum += Math.abs(A.png.pixels[i + c] - B.pixels[i + c]); n++; }
    }
  }
  return sum / n;
}

gameTest('status-icons: soaked on P2 and haste on P1 at fight frame 30 (status-add, effect-add, hud-icons; versus:p1=0,p2=1,p2cpu=0,stage=0xA, windowed): 1.5 s after the round runs the blue drop is at (0.870, 0.205) and the magenta haste at (0.130, 0.205) on three runs that agree; a run without the forces has neither', async () => {
  const p = [];
  const { userData } = hudRoot('status-icons');
  const enter = 'versus:p1=0,p2=1,p2cpu=0,stage=0xA';
  const options = (prefix, force) => ({ headless: false, until: ROUND_RUNS, shots: { prefix, times: [1.5] }, pad: '', killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: enter, OPGA_TEST_HUD_PROBE: '1', ...(force ? { OPGA_TEST_FORCE: force } : {}) } });
  const force = 'status:status-add:soaked:p2@frames=30;item_effect:effect-add:haste:p1@frames=30';
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push([`run ${i + 1}`, await runGameTwice(userData, options(`status_icons_${i}_`, force)), `status_icons_${i}_`]);
  runs.push(['no forces', await runGameTwice(userData, options('status_icons_base_', '')), 'status_icons_base_']);
  const DROP = [0, 90, 255], HASTE = [255, 0, 255], SIDE = 21 * 21;
  const files = [];
  for (const [label, res, prefix] of runs) {
    gameCommon(res, p);
    const file = res.captured.find((f) => f.endsWith(`${prefix}1.5.png`));
    files.push(file);
    if (!res.seen || !file) { p.push(`${label}: no capture 1.5 s after the round runs`); continue; }
    const drop = hudIconCount(file, 0.87, 0.205, DROP), haste = hudIconCount(file, 0.13, 0.205, HASTE);
    console.log(`      ${label}: drop ${drop} / ${SIDE}, haste ${haste} / ${SIDE} pixels in the icon boxes; ${file}; ${res.seconds.toFixed(1)} s`);
    if (label === 'no forces') {
      if (drop > 20 || haste > 20) p.push(`no forces: ${drop} drop / ${haste} haste pixels in the icon boxes`);
      if (/^\[status-hud\] icon: /m.test(res.output)) p.push('no forces: an icon line');
    } else {
      if (drop < 0.8 * SIDE) p.push(`${label}: only ${drop} drop pixels at (0.870, 0.205)`);
      if (haste < 0.8 * SIDE) p.push(`${label}: only ${haste} haste pixels at (0.130, 0.205)`);
      if (/\[status-hud\] the icon .* does not load/.test(res.output)) p.push(`${label}: an icon did not load`);
    }
  }
  // The region compare: runs 2 and 3 against run 1 in both boxes.
  if (files[0]) {
    for (const k of [1, 2]) {
      if (!files[k]) continue;
      for (const [fx, what] of [[0.87, 'drop'], [0.13, 'haste']]) {
        const d = hudIconDiff(files[0], files[k], fx, 0.205);
        console.log(`      run ${k + 1} vs run 1, ${what} box: ${d?.toFixed(1)}`);
        if (d === null || d > 12) p.push(`run ${k + 1} differs from run 1 in the ${what} box (${d?.toFixed(1)})`);
      }
    }
  }
  return [p, { ...runs[0][1], seconds: runs.reduce((t, r) => t + r[1].seconds, 0) }];
});

// ---- phase 9 step 6: appended item and hazard types (fixtures item-add + status-add; docs/mod-system-phase9.md step 6) ----

const ITEM_CREATE = /^\[item-probe\] create: type (?<type>0x[0-9A-F]+) category (?<cat>0x[0-9A-F]+) at (?<pos>\([^)]*\)) object (?<obj>0x[0-9A-F]+) hit row (?<row>0x[0-9A-F]+)(?: \(row (?<rowIndex>\d+) of item\.hit_types\))?[^\n]* at (?<at>\d+|setup)$/gm;
const ITEM_HELD = /^\[item-probe\] held: (?<who>P\d) (?<what>none|object (?<obj>0x[0-9A-F]+) type (?<type>0x[0-9A-F]+)[^\n]*) at (?<at>\d+)$/gm;
const ITEM_TYPE = /^\[item-probe\] item type: (?<id>0x[0-9A-F]+) (?<sid>\S+) record (?<record>0x[0-9A-F]+) in the type table (?<inTable>0x[0-9A-F]+|missing) category (?<cat>0x[0-9A-F]+) hit rows (?<rows>\d+)(?: from \(row (?<first>\d+) of item\.hit_types\))? model key (?<key>0x[0-9A-F]+|the base's)(?: slot (?<slot>0x[0-9A-F]+) (?<state>registered \(model 0x[0-9A-F]+\)|queued for release|empty))?$/gm;
const ITEM_WORDS = /^\[item-probe\] words: 80126040 (?<count>\S+) 80124800 (?<typeCount>\S+) 801260A0 (?<end>\S+)$/m;

// P240: each item is thrown in its own run on Eden Rock day (0xC, mrj_a: no traps, no tornado), at a P2 nothing has
// touched. On arb_a with the crate first and the firepot after it, the crate's random contents (a bat 0x1021 among
// them) lay where P2 stood and the firepot missed P2, so the first P2 hp line after its throw was the KO's; arb_a's
// tornado (3-9 s into the round) could carry P2 or the items away. On 0xC a second throw misses too: the firepot's hit
// moves P2 off the throw line (seen in a run: (3.000, -2.000) -> (3.784, -2.616) in x / z, P1 throwing along z -2).
// Each run seeds rand at fight frame 1 (seed:1, so the crate's contents are the same in every run), spawns the item at
// 60, P1 picks it up at 80 and throws it at 120 (release mode 3).
const ITEM_TYPE_ENTER = 'versus:p1=0,p2=0,p2cpu=0,stage=0xC';
const itemTypeForce = (item) => `seed:1@frames=1;item:${item}:p1:1.5@frames=60;pickup:p1@frames=80;release:p1:3@frames=120;ko:p2@frames=600`;
gameTest('item-type: item-add:firepot (the brazier with its own model key 0x29 and a venom attack of 120) and item-add:crate (a container on the box), each in its own run spawned on P1, picked up and thrown at P2 (release mode 3; fixtures item-add + status-add; Eden Rock day 0xC): the count 80126040 = 0x75 + 3, the hit-type words 225 + 5, each type in the heap type table with its hit rows behind the 225, the firepot model registered in DataBank slot 0x19F; the firepot hits for 120, the crate hits P2 and breaks into its contents', async () => {
  const p = [];
  const options = { fixtures: ['status-add'], prepare: writeItemAddModel, enter: ITEM_TYPE_ENTER };
  const res = await forceRun('item-type', itemTypeForce('item-add:firepot'), { OPGA_TEST_STATUS_PROBE: '300', OPGA_TEST_ITEM_PROBE: '100' }, 'item-add', options);
  const crateRun = await forceRun('item-type-crate', itemTypeForce('item-add:crate'), { OPGA_TEST_STATUS_PROBE: '300', OPGA_TEST_ITEM_PROBE: '100' }, 'item-add', options);
  forceCommon('item-type', res, p);
  forceCommon('item-type-crate', crateRun, p);
  res.seconds += crateRun.seconds;
  const out = res.output;
  const words = out.match(ITEM_WORDS)?.groups;
  if (!words || words.count !== '0x78' || words.typeCount !== '0xE6' || words.end !== '0xE6') p.push(`words: ${words ? `80126040 ${words.count} 80124800 ${words.typeCount} 801260A0 ${words.end}` : 'no words line'} (0x78, 0xE6, 0xE6 expected)`);
  const types = probeLines(out, ITEM_TYPE);
  const typeOf = (id) => types.find((t) => t.id === id);
  const crate = typeOf('0x1300'), tonic = typeOf('0x1301'), firepot = typeOf('0x1302');
  if (!crate || crate.inTable === 'missing' || crate.cat !== '0x2' || crate.rows !== '2' || crate.first !== '225') p.push(`crate type line: ${crate ? JSON.stringify(crate) : 'none'} (in the table, category 0x2, 2 rows from row 225 expected)`);
  if (!tonic || tonic.inTable === 'missing' || tonic.cat !== '0x3' || tonic.rows !== '1' || tonic.first !== '227') p.push(`tonic type line: ${tonic ? JSON.stringify(tonic) : 'none'} (category 0x3, 1 row from 227 expected)`);
  if (!firepot || firepot.inTable === 'missing' || firepot.cat !== '0x5' || firepot.rows !== '2' || firepot.first !== '228' || firepot.key !== '0x29' ||
    firepot.slot !== '0x19F' || !/^registered/.test(firepot.state ?? '')) p.push(`firepot type line: ${firepot ? JSON.stringify(firepot) : 'none'} (category 0x5, 2 rows from 228, model key 0x29, slot 0x19F registered expected)`);
  if (!/^\[mods\] item type 0x1302 item-add:firepot: record 0x[0-9A-F]+ \(row 119 of item\.type_records\), base vanilla:kagari, category 5, hit rows 228, 229, attacks in mod RAM, model key 0x29$/m.test(out)) p.push('no "[mods] item type 0x1302 item-add:firepot: ... row 119 ... hit rows 228, 229, attacks in mod RAM, model key 0x29" line');
  if (!/^\[mods\] bounds: .*0x80126040 item entries\/read 0x75 -> 0x78/m.test(out)) p.push('no bounds line with 0x80126040 item 0x75 -> 0x78');
  {
    const report = res.report ?? '';
    if (!/1 item model entry \(item-add:firepot\) added to 62 stage pack\(s\); 2 without the vanilla item set left as they are/.test(report)) p.push('the report has no "1 item model entry (item-add:firepot) added to 62 stage pack(s)" note');
    if (!report.includes('\n## Items\n')) p.push('the report has no "## Items" section');
    for (const row of ['| `item-add:crate` | `item` | `0x1300` | `vanilla:box` | container | the key of vanilla:box | 2 (the base\'s) | `item-add` |',
      '| `item-add:firepot` | `item` | `0x1302` | `vanilla:kagari` | carried | 0x29 `models/firepot.gmf` as x1302.gmf | 2 (the base\'s), attacks edited | `item-add` |']) {
      if (!report.includes(`\n${row}\n`)) p.push(`the report has no Items row ${row}`);
    }
  }
  const thrown = (run, type) => {
    const creates = probeLines(run.output, ITEM_CREATE), held = probeLines(run.output, ITEM_HELD);
    const obj = creates.find((c) => c.type === type && c.at === 60);
    const pick = held.find((h) => h.who === 'P1' && obj && h.obj === obj.obj);
    const released = new RegExp(`^\\[test-entry\\] force: release:p1:3 P1 \\(frames 120, [^)]*\\): ReleaseHeldItem\\(0x[0-9A-F]+, 3\\) = 1;`, 'm').test(run.output);
    const hp2 = probeLines(run.output, HP_LINE).filter((h) => h.who === 'P2' && h.at > 120);
    return { creates, obj, pick, released, hp2 };
  };
  const pot = thrown(res, '0x1302'), box = thrown(crateRun, '0x1300');
  if (!pot.obj || pot.obj.cat !== '0x5' || !(Number(pot.obj.rowIndex) >= 228 && Number(pot.obj.rowIndex) <= 229)) p.push(`firepot create: ${pot.obj ? `category ${pot.obj.cat} row ${pot.obj.rowIndex}` : 'no create line of 0x1302 at 60'} (category 0x5, row 228 or 229 expected)`);
  if (!box.obj || box.obj.cat !== '0x2' || !(Number(box.obj.rowIndex) >= 225 && Number(box.obj.rowIndex) <= 226)) p.push(`crate create: ${box.obj ? `category ${box.obj.cat} row ${box.obj.rowIndex}` : 'no create line of 0x1300 at 60'} (category 0x2, row 225 or 226 expected)`);
  for (const [what, t] of [['firepot', pot], ['crate', box]]) {
    if (!t.pick || !near(t.pick.at, 81, 1)) p.push(`P1 held the ${what}: ${t.pick ? `at ${t.pick.at}` : 'no held line'} (at 81 expected)`);
    if (!t.released) p.push(`no "force: release:p1:3 ... = 1" line for the ${what} at 120`);
  }
  // The firepot's attack set 0 does the content's 120 (Item rule x 1.0 at the default): P2's first hp line after the throw
  // (venom's ticks come after it).
  const potHit = pot.hp2[0];
  if (!potHit || potHit.at >= 600 || Number(potHit.to) - Number(potHit.from) !== 120) p.push(`the firepot's hit on P2: ${potHit ? `${potHit.from} -> ${potHit.to} at ${potHit.at}` : 'no hp line after 120'} (120 before the KO at 600 expected)`);
  // The crate hits P2 and breaks (the box's hit row: break flag bit 0): it is destroyed and its contents are created in
  // the same frame (the hp line of the hit is logged a frame or two later: break at 142, hp at 144).
  const crateHit = box.hp2.find((h) => h.at < 600);
  const broke = box.obj && probeLines(crateRun.output, ITEM_DESTROY).find((d) => d.obj === box.obj.obj && d.at > 120 && d.at < 600);
  const contents = box.creates.filter((c) => c.at !== 'setup' && broke && near(c.at, broke.at, 1));
  if (!crateHit) p.push('P2 takes no damage from the thrown crate (120-600)');
  if (!broke) p.push('no destroy line of the crate after its throw (it did not break)');
  else if (!contents.length) p.push(`no create line where the crate broke at ${broke.at} (its contents)`);
  const hits = (t) => t.hp2.slice(0, 3).map((h) => `${h.from}->${h.to}@${h.at}`).join(' ') || 'none';
  console.log(`      words ${words?.count} ${words?.typeCount} ${words?.end}; firepot ${pot.obj?.obj} row ${pot.obj?.rowIndex} held ${pot.pick?.at} slot ${firepot?.slot} ${firepot?.state}, P2 hp ${hits(pot)}; ` +
    `crate ${box.obj?.obj} row ${box.obj?.rowIndex} held ${box.pick?.at}, P2 hp ${hits(box)}, broke at ${broke?.at ?? '-'}, contents ${contents.map((c) => `${c.type}@${c.at}`).join(' ') || 'none'}`);
  return [p, res];
});

// The vanilla hit row of each type id in main.dol: the first of the 225 hit-type records 0x80340120 (0x8C bytes, +0 the id)
// with that id, or row 224 when none has it (FindInfo 801248EC's miss). An object created by the game gets that row:
// StageObj::Setup passes n = desc u16 +0x90 to CreateHit (lhz r4,0x90(r28) 800D186C, bl 800D1874), StageObjDesc::Clear
// 8010F318 leaves it 0 and the drop code (SpawnItem) does not write it (Ghidra opga, read-only, 2027-01-02).
let vanillaHitRows = null;
function vanillaHitRow(type) {
  if (!vanillaHitRows) {
    const dol = fs.readFileSync(path.join(DISC, 'sys', 'main.dol'));
    const start = 0x80340120, size = 225 * 0x8C;
    let table = null;
    for (let i = 0; i < 18 && !table; i++) {
      const off = dol.readUInt32BE(i * 4), at = dol.readUInt32BE(0x48 + i * 4), len = dol.readUInt32BE(0x90 + i * 4);
      if (start >= at && start + size <= at + len) table = dol.subarray(off + start - at, off + start - at + size);
    }
    if (!table) throw new Error('main.dol: the hit-type records 0x80340120 are in no section');
    vanillaHitRows = new Map();
    for (let r = 224; r >= 0; r--) vanillaHitRows.set(table.readUInt32BE(r * 0x8C), r);
  }
  return vanillaHitRows.get(type) ?? 224;
}

// The drops of a fight are random between runs, with or without a mod: two no-mod runs spawned a barrel and a box, then a
// chest and a box, at different spawn points, and in some runs a container breaks during the idle fight (P227: a chest at
// fight frame 1277, 9 fight-time creates against 2; inferred: the tornado of stage 0xA, StageArb::ThrowVictim 800B4DA4,
// throws it and it breaks where it lands, StageObj::UpdateMain 80118FC0). So the fight-time creates are not compared by
// count, type or place: each one, in both runs, must be of a vanilla type and hold the vanilla hit row of that type
// (vanillaHitRow, from main.dol), the row it gets without the mod.
gameTest('item-types-identity: versus with both fighters idle and items at the default for 1500 frames, with item-add loaded (nothing of it spawned) and without: equal setup create lines (types, positions, hit rows), fight-time creates in both runs all of vanilla types with the vanilla hit row of their type (the first hit-type record of the id in main.dol), and the type-table words but for the widened counts', async () => {
  const p = [];
  const enter = 'versus:p1=0,p2=0,p1cpu=0,p2cpu=0,stage=0xA';
  const probes = { OPGA_TEST_ITEM_PROBE: '1500' };
  const vanilla = await forceRun('item-types-identity-off', 'ko:p2@frames=1500', probes, null, { enter });
  const modded = await forceRun('item-types-identity-on', 'ko:p2@frames=1500', probes, 'item-add', { enter, fixtures: ['status-add'], prepare: writeItemAddModel });
  for (const [label, res] of [['off', vanilla], ['on', modded]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: no battle.end`);
  }
  const text = (c) => `${c.type} ${c.cat} ${c.pos} row ${c.rowIndex ?? c.row} at ${c.at}`;
  const all = (out) => [...out.matchAll(ITEM_CREATE)].map((m) => ({ ...m.groups }));
  const ca = all(vanilla.output), cb = all(modded.output);
  const a = ca.filter((c) => c.at === 'setup').map(text), b = cb.filter((c) => c.at === 'setup').map(text);
  if (a.length === 0) p.push('no setup create line in the run without the mod');
  if (a.join('\n') !== b.join('\n')) {
    const i = a.findIndex((x, k) => x !== b[k]);
    p.push(`setup create lines differ (${a.length} / ${b.length}), first at ${i}: "${a[i]}" / "${b[i]}"`);
  }
  const fa = ca.filter((c) => c.at !== 'setup'), fb = cb.filter((c) => c.at !== 'setup');
  // At least the drops of the fight start (frame 1) in each run; the counts may differ (random breaks).
  if (fa.length === 0 || fb.length === 0) p.push(`fight-time creates: ${fa.length} / ${fb.length} (at least one in each run expected)`);
  for (const [label, list] of [['off', fa], ['on', fb]]) {
    for (const c of list) {
      const type = parseInt(c.type, 16);
      if (type >= 0x1300) p.push(`${label}: a create of the mod's type ${c.type} at ${c.at}`);
      else if (c.rowIndex == null || Number(c.rowIndex) !== vanillaHitRow(type)) {
        p.push(`${label}: ${c.type} at ${c.at} got hit row ${c.rowIndex ?? c.row} (its vanilla row ${vanillaHitRow(type)} expected)`);
      }
    }
  }
  const wa = vanilla.output.match(ITEM_WORDS)?.groups, wb = modded.output.match(ITEM_WORDS)?.groups;
  if (!wa || wa.count !== '0x75' || wa.typeCount !== '0xE1' || wa.end !== '0xE1') p.push(`off words: ${JSON.stringify(wa)} (vanilla 0x75 / 0xE1 / 0xE1 expected)`);
  if (!wb || wb.count !== '0x78' || wb.typeCount !== '0xE6' || wb.end !== '0xE6') p.push(`on words: ${JSON.stringify(wb)} (0x78 / 0xE6 / 0xE6 expected)`);
  const table = (out) => out.match(/^\[item-probe\] type table (0x[0-9A-F]+) count (\d+)/m);
  const ta = table(vanilla.output), tb = table(modded.output);
  if (!ta || !tb || Number(tb[2]) !== Number(ta[2]) + 3) p.push(`type table counts ${ta?.[2]} / ${tb?.[2]} (the mod's 3 more expected)`);
  console.log(`      ${a.length} setup create line(s) each; fight-time ${fa.length} / ${fb.length}, off: ${fa.map(text).join('; ')}; on: ${fb.map(text).join('; ')}; type table ${ta?.[2]} / ${tb?.[2]}`);
  vanilla.seconds += modded.seconds;
  return [p, vanilla];
});

// ---- phase 9 step 8: based items through the remap quirk (fixture item-add; docs/mod-system-phase9.md step 8, L8) ----

const ITEM_TOUCH = /^\[item-probe\] touch: (?<who>P\d) type (?<type>0x[0-9A-F]+) object (?<obj>0x[0-9A-F]+) via (?<via>\S+) at (?<at>\d+)$/gm;
const ITEM_DESTROY = /^\[item-probe\] destroy: type (?<type>0x[0-9A-F]+) object (?<obj>0x[0-9A-F]+) at (?<at>\d+)$/gm;
const REMAP_LINE = /^\[mods\] object remap: (?<count>\d+) based type\(s\) in the object_type table (?<table>0x[0-9A-F]+)(?<rest>[^\n]*)$/m;

gameTest('item-based: item-add:tonic (a touch item on vanilla:meat) spawned on burning P1 at 300 is touched through the remap (the meat\'s touch attack; since step 12 its own touch data heals 20 % of max HP in place of the meat\'s 5 %); a second tonic and a vanilla meat spawned beside P1 at 320 get the meat\'s pick-up timer (InitPickupItemTimer) and vanish at the same frame; the object_type remap table holds 0x1300 -> 0x1007, 0x1301 -> 0x1013, 0x1302 -> 0x1011', async () => {
  const p = [];
  const force = 'status:0:p1@frames=1;item:item-add:tonic:p1@frames=300;item:item-add:tonic:p1:-2@frames=320;item:0x1013:p1:-3.5@frames=320;ko:p2@frames=1500';
  const res = await forceRun('item-based', force, { OPGA_TEST_STATUS_PROBE: '600', OPGA_TEST_ITEM_PROBE: '1300' }, 'item-add',
    { fixtures: ['status-add'], prepare: writeItemAddModel });
  forceCommon('item-based', res, p);
  const out = res.output;
  const remap = out.match(REMAP_LINE)?.groups;
  if (!remap || remap.count !== '3' || !/0x1300 -> 0x1007, 0x1301 -> 0x1013, 0x1302 -> 0x1011/.test(remap.rest)) {
    p.push(`remap line: ${remap ? remap.count + remap.rest : 'none'} (3 based types 0x1300 -> 0x1007, 0x1301 -> 0x1013, 0x1302 -> 0x1011 expected)`);
  }
  const creates = probeLines(out, ITEM_CREATE), touches = probeLines(out, ITEM_TOUCH), destroys = probeLines(out, ITEM_DESTROY);
  const first = creates.find((c) => c.type === '0x1301' && c.at === 300);
  const second = creates.find((c) => c.type === '0x1301' && c.at === 320);
  const meat = creates.find((c) => c.type === '0x1013' && c.at === 320);
  if (!first || !second || !meat) p.push(`creates: tonic at 300 ${!!first}, tonic at 320 ${!!second}, meat at 320 ${!!meat} (all three expected)`);
  const touch = touches.find((t) => t.who === 'P1' && t.type === '0x1301');
  if (!touch || touch.at < 300 || touch.at > 302) p.push(`touch: ${touch ? `${touch.type} at ${touch.at} via ${touch.via}` : 'no "touch: P1 type 0x1301" line'} (at 300-302 expected)`);
  const later = touches.filter((t) => t.at > 305);
  if (later.length) p.push(`a later touch (${later.map((t) => `${t.who} ${t.type}@${t.at}`).join(', ')}): the items beside P1 must not be touched`);
  const max = Number(probeLines(out, FIGHTER_LINE).find((f) => f.who === 'P1')?.max ?? 0);
  // Without the remap the tonic is never touched (step 8: the unmodified build has no touch line). Since phase 9 step 12
  // (docs/mod-system-phase9.md step 12 "Data defaults") the tonic's own `touch = { heal = 0.2 }` answers the touch in
  // place of the meat's case (5 %), so the heal is 20 % of max HP, clamped to the HP taken (step 17 found the old 5 %).
  const heal = probeLines(out, HP_LINE).find((h) => h.who === 'P1' && touch && h.at > touch.at && h.at <= touch.at + 2 && Number(h.to) < Number(h.from));
  if (!heal || Number(heal.from) - Number(heal.to) !== Math.min(Number(heal.from), Math.trunc(max * 0.2))) {
    p.push(`P1 heal after the tonic: ${heal ? `${heal.from} -> ${heal.to}` : 'no hp line'} (the tonic's 20 % of ${max}, clamped to the HP taken, expected)`);
  }
  const gone = (obj) => (obj ? destroys.find((d) => d.obj === obj && d.at > 320) : undefined);
  const dTonic = gone(second?.obj), dMeat = gone(meat?.obj);
  if (!dMeat) p.push('no destroy line of the vanilla meat spawned at 320 (its pick-up timer)');
  if (!dTonic) p.push('no destroy line of the tonic spawned at 320: it did not get the meat\'s pick-up timer');
  if (dTonic && dMeat && !near(dTonic.at, dMeat.at, 1)) p.push(`the tonic vanished at ${dTonic.at}, the meat at ${dMeat.at} (the same frame expected)`);
  console.log(`      remap ${remap?.table}${remap?.rest ?? ''}; touch ${touch?.type} via ${touch?.via} at ${touch?.at}, heal ${heal?.from}->${heal?.to} (max ${max}); ` +
    `tonic 320 gone at ${dTonic?.at}, meat 320 gone at ${dMeat?.at}`);
  return [p, res];
});

// ---- phase 9 step 9: extended supports in battle (mods/support_content.h; fixture support-add) ----
//   - support-add (headless): versus:p1=0,p2=0,p2cpu=0,stage=0xC,p1support=support-add:hotpearl with seed:1@frames=1,
//     support:p1@frames=60, contact:p2@frames=300 and ko:p2@frames=900, the status and item probes: the support 0x40 gets
//     code s40 and type 0x203F (also in the item probe's "support row" line: where the game reads them), the composed
//     oga2.apf serves support/s40.pac (the derived pack: prl.spd replaced, every entry retyped) and the game reads it, the
//     support object is created with type 0x203F and updated every frame (Support::Update counted by the item probe: the
//     eight support_actor blocks read the bit table), every object its steps spawn carries hit type 3 in its hit row
//     (hotpearl.spd's attack record 0), and the first of them, which the contact force places on P2's body, gives P2
//     status 2 (spin) within CONTACT_SLACK frames through the game's own hit; P2 never gets status 0 (burning, Pearl's
//     own hit type 1).
//   - support-identity (headless, identity): p1support=0x1D (Pearl) with the same forces, once with support-add loaded
//     (and nothing of it used) and once without a mod: equal vanilla support rows (the item probe's "support rows" and
//     "support row" lines: support.entry, support.object_type, support.enemy_health and the support_actor bit table where
//     the game reads them), the same probe lines of the support and the fighters through the first burst (the anchor's
//     words and copies, the support object's create line and first update, the first burst's six objects with their hit
//     types, the contact's status, order, HP and mirror lines on P2, the fighter lines; object addresses and positions
//     masked, frames within SUPPORT_FRAME_SLACK), the same make-up of the first SUPPORT_BURSTS bursts (type, category,
//     hit type and attack record of each object, in order; each start within 5 frames), update counts at 120 within 5,
//     Pearl's type 0x201D, hit type 1 on every spawned object, the contact burns P2 (status 0) as many frames after the
//     placed object's creation in both runs, and P2 gets no status but 0 (spin is hotpearl's).
// P240: both fighters idle on Eden Rock day (0xC, mrj_a: no traps, no tornado), P1 at (-3, -2) and P2 at (3, -2) in x / z.
// Whether a burst reaches P2 by itself is chance, so no check counts those hits. seed:1 at fight frame 1 (srand) fixes
// rand's sequence, but the motion phases still drift under load: both fighters start their long idle motion (fighter
// +0x22C bit 4, CharaAction::StandMain 80030C78: 300 counted idle frames, then the wait motion's next loop) at 346 in one
// run and 364 in another, and Pearl's first burst came at 303 in one run and 304 (from other positions) in another, with
// 241 Support::Update calls by 300 in both; after that the bursts reached P2 in some runs only. The cases check the rows,
// what the game creates through the first burst (in order, frames within a few), the bursts' make-up and a forced
// contact (contact:p2 places the first object of the burst at 303 on P2's body).
const SUPPORT_ENTER = 'versus:p1=0,p2=0,p2cpu=0,stage=0xC';
const SUPPORT_FORCE = 'seed:1@frames=1;support:p1@frames=60;contact:p2@frames=300;ko:p2@frames=900';
const SUPPORT_PROBES = { OPGA_TEST_STATUS_PROBE: '300,600', OPGA_TEST_ITEM_PROBE: '120,300,600' };
const SUPPORT_AFTER_BURST = 10, SUPPORT_FRAME_SLACK = 3, SUPPORT_BURSTS = 3, CONTACT_SLACK = 5;
// hotpearl.spd from the fixture's hotpearl.spd.toml and the disc's prl.spd (no game bytes in the repository).
function writeSupportAdd(mods) {
  const folder = path.join(mods, 'support-add', 'content', 'supports', 'hotpearl');
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const text = fs.readFileSync(path.join(folder, 'hotpearl.spd.toml'), 'utf8');
  fs.writeFileSync(path.join(folder, 'hotpearl.spd'), spdTool.write(spdTool.fromTomlModel(text, { apf, dir: folder })));
}
async function supportRun(name, support, fixture) {
  const enabled = fixture ? [fixture] : [];
  const { userData, mods } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  if (fixture === 'support-add') writeSupportAdd(mods);
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: `${SUPPORT_ENTER},p1support=${support}`, OPGA_TEST_FORCE: SUPPORT_FORCE, OPGA_TEST_BATTLE_PROBE: '1', ...SUPPORT_PROBES };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 150000, extraEnv: env });
  fs.writeFileSync(path.join(GAME_BASE, name, 'output.txt'), res.output);
  console.log(`      ${name}: ${res.seconds.toFixed(1)} s`);
  for (const m of res.output.matchAll(/^\[test-entry\] (force: (?:support|contact).*)$/gm)) console.log(`        ${m[1]}`);
  for (const m of res.output.matchAll(/^\[item-probe\] (support row: P1 .*)$/gm)) console.log(`        ${m[1]}`);
  return res;
}
const SUPPORT_FIRST = /^\[item-probe\] support: object (?<obj>0x[0-9A-F]+) type (?<type>0x[0-9A-F]+) first update \(spd 0x[0-9A-F]+ id (?<id>0x[0-9A-F]+) attacks (?<attacks>0x[0-9A-F]+)\) at (?<at>\d+)$/gm;
const SUPPORT_COUNT = /^\[item-probe\] support updates at (?<at>\d+): (?<list>.*)$/gm;
const supportCalls = (out, type) => probeLines(out, SUPPORT_COUNT).map((l) => ({ at: l.at, calls: Number((l.list.match(new RegExp(`${type} (\\d+)`)) ?? [])[1] ?? 0) }));
// The objects the support's steps spawn (Support::SpawnActionObject: an allocated hit type with the .spd's attack record):
// the hit type of their first record, from the item probe's create lines after the call.
// Only the objects whose record lies in the called support's attack records (its first update line names them): the CPU
// P2's own support spawns objects too. rel: the record's offset in the .spd's attack records.
const supportShots = (out, records) => [...out.matchAll(/^\[item-probe\] create: type (0x[0-9A-F]+) category (0x[0-9A-F]+) [^\n]* object (0x[0-9A-F]+) [^\n]* attacks \d+ at (0x[0-9A-F]+) hit type (0x[0-9A-F]+) desc type [^\n]* at (\d+)$/gm)]
  .map((m) => ({ type: m[1], cat: m[2], obj: m[3], record: parseInt(m[4], 16), hit: m[5], at: Number(m[6]) }))
  .filter((s) => s.at > 60 && s.record >= records && s.record < records + 8 * 0x50)
  .map((s) => ({ ...s, rel: s.record - records }));
const supportShotsOf = (out, type) => {
  const firstLine = probeLines(out, SUPPORT_FIRST).find((l) => l.type === type);
  return firstLine ? supportShots(out, parseInt(firstLine.attacks, 16)) : [];
};
// The bursts: the spawned objects grouped where more than 10 frames lie between two.
function supportBursts(shots) {
  const bursts = [];
  for (const s of shots) {
    const last = bursts[bursts.length - 1];
    if (!last || s.at - last.shots[last.shots.length - 1].at > 10) bursts.push({ start: s.at, shots: [s] });
    else last.shots.push(s);
  }
  return bursts.map((b) => ({ ...b, makeUp: b.shots.map((s) => `${s.type}/${s.cat}/hit ${s.hit}/record +0x${s.rel.toString(16)}`).join(', ') }));
}
// P240: the contact force's placed object, its create frame among the support's spawned objects and P2's first status
// from then on.
const CONTACT_PLACED = /^\[test-entry\] force: contact:p2 P2 \(frames \d+, fight frame (?<armed>\d+), round \d+\): object (?<obj>0x[0-9A-F]+) type (?<type>0x[0-9A-F]+) \(desc type 0x[0-9A-F]+\) hit type (?<hit>0x[0-9A-F]+) placed from /m;
function supportContact(label, out, supportType, hit, status, p) {
  const placed = out.match(CONTACT_PLACED);
  if (!placed) {
    p.push(`${label}: no "force: contact:p2 ... placed from ... on P2's body" line`);
    return null;
  }
  const armed = Number(placed.groups.armed);
  const created = supportShotsOf(out, supportType).find((s) => s.obj === placed.groups.obj && s.at >= armed);
  const at = created?.at ?? null;
  if (placed.groups.hit !== hit) p.push(`${label}: the placed object has hit type ${placed.groups.hit} (${hit} expected)`);
  if (at == null) p.push(`${label}: no create line of the placed object ${placed.groups.obj} among the support's spawned objects after ${armed}`);
  const set = at == null ? undefined : probeLines(out, STATUS_SET).find((s) => s.who === 'P2' && s.at >= at);
  if (at != null && (!set || set.id !== status || set.at - at > CONTACT_SLACK)) {
    p.push(`${label}: the placed object (created at ${at}) gave P2 ${set ? `status ${set.id} at ${set.at}` : 'no status'} (status ${status} within ${CONTACT_SLACK} frames expected)`);
  }
  console.log(`      ${label}: contact: object ${placed.groups.type} hit type ${placed.groups.hit} created at ${at ?? '-'}, P2 status ${set ? `${set.id} at ${set.at}` : 'none'}`);
  return { at, set };
}
// The item probe's support row of P1's support.
const supportRow = (out) => out.match(/^\[item-probe\] support row: P1 support (?<id>0x[0-9A-F]+) code '(?<code>[^']*)' group (?<group>0x[0-9A-F]+) flags (?<flags>0x[0-9A-F]+); object type (?<type>0x[0-9A-F]+|none); enemy health (?<health>0x[0-9A-F]+|none)(?:; support_actor (?<actor>\d))?$/m)?.groups;
function supportCommon(label, res, type, spdId, statusWanted, statusNot, p, shotHit = null) {
  forceCommon(label, res, p);
  const out = res.output;
  if (shotHit) {
    const shots = supportShotsOf(out, type);
    if (!shots.length || shots.some((s) => s.hit !== shotHit)) p.push(`${label}: the support's spawned objects: ${shots.map((s) => `${s.type} hit ${s.hit}@${s.at}`).slice(0, 6).join(', ') || 'none'} (all with hit type ${shotHit} expected)`);
    else console.log(`      ${label}: ${shots.length} spawned object(s) of type ${[...new Set(shots.map((s) => s.type))].join('/')} with hit type ${shotHit}, the first at ${shots[0].at}`);
  }
  const spawn = out.match(/^\[test-entry\] force: support:p1 P1 \(frames 60, fight frame 60, round 0\): SpawnSupportActor\(0x[0-9A-F]+, 0\): support (0x[0-9A-F]+) handle (0x[0-9A-F]+);/m);
  if (!spawn || spawn[2] === '0x0') p.push(`${label}: force line ${spawn ? `support ${spawn[1]} handle ${spawn[2]}` : 'missing'} (a support handle expected)`);
  const created = [...out.matchAll(/^\[item-probe\] create: type (0x20[0-9A-F]{2}) category (0x[0-9A-F]+) [^\n]* at (\d+)$/gm)].map((m) => ({ type: m[1], cat: m[2], at: Number(m[3]) }));
  // Later supports: a Den Den Mushi from a box would call its toucher's (no fighter moves here).
  if (created[0]?.type !== type || created[0]?.at !== 60) p.push(`${label}: support objects created ${created.map((c) => `${c.type}@${c.at}`).join(', ') || 'none'} (the first of type ${type} at 60 expected)`);
  const first = probeLines(out, SUPPORT_FIRST).filter((l) => l.type === type);
  if (!first.length || first[0].id !== spdId || !near(first[0].at, 61, 2)) p.push(`${label}: first update of type ${type}: ${first[0] ? `spd id ${first[0].id} at ${first[0].at}` : 'none'} (spd id ${spdId} at 61 expected)`);
  const calls = supportCalls(out, type);
  const at120 = calls.find((c) => c.at === 120)?.calls ?? 0, at300 = calls.find((c) => c.at === 300)?.calls ?? 0;
  if (at120 < 50 || at300 <= at120) p.push(`${label}: Support::Update calls of ${type}: ${at120} at 120, ${at300} at 300 (about one a frame from 61 expected)`);
  const row = supportRow(out);
  if (!row || row.type !== type || row.actor !== '1') p.push(`${label}: support row of P1: ${row ? `code '${row.code}' type ${row.type} support_actor ${row.actor ?? '-'}` : 'none'} (type ${type} with its support_actor bit expected)`);
  const sets = probeLines(out, STATUS_SET).filter((s) => s.who === 'P2');
  if (sets.some((s) => s.id !== (statusWanted ?? '0'))) p.push(`${label}: P2 got status ${sets.find((s) => s.id !== (statusWanted ?? '0')).id} (only ${statusWanted ?? '0'} expected)`);
  if (statusNot != null && sets.some((s) => s.id === statusNot)) p.push(`${label}: P2 got status ${statusNot}`);
  console.log(`      ${label}: support ${spawn?.[1]} type ${created[0]?.type} category ${created[0]?.cat} first update ${first[0]?.at} (spd id ${first[0]?.id}); updates ${at120} at 120, ${at300} at 300; P2 statuses ${sets.map((s) => `${s.id}@${s.at} dur ${s.dur}`).join(', ') || 'none'}`);
}

gameTest('support-add: p1support=support-add:hotpearl (0x40, base prl) is called by support:p1: support/s40.pac (prl.spd replaced, entries retyped to 0x203F) is read, the object of type 0x203F is updated every frame (support_actor bit table), its spawned objects carry hit type 3 and the one placed on P2 spins P2 (status 2), no burning', async () => {
  const p = [];
  const res = await supportRun('support-add', 'support-add:hotpearl', 'support-add');
  supportCommon('support-add', res, '0x203F', '0x1D', '2', '0', p, '0x3');
  // P240: the contact force, not a random hit: the first object of the 303 burst on P2's body.
  supportContact('support-add', res.output, '0x203F', '0x3', '2', p);
  const out = res.output;
  const row = supportRow(out);
  if (row && (row.id !== '0x40' || row.code !== 's40')) p.push(`support-add: support row of P1: support ${row.id} code '${row.code}' (0x40 with code s40 expected)`);
  for (const text of ['[test-entry] p1support support-add:hotpearl = 0x40',
    '[mods] support 0x40 support-add:hotpearl: code s40, type 0x203F; base vanilla:prl; pack support/s40.pac (from vanilla:prl + hotpearl.pack.toml)',
    '[mods] support 0x40 support-add:hotpearl: code s40 in support.entry, type 0x203F in support.object_type (base vanilla:prl type 0x201D); pack support/s40.pac',
    '[mods] oga2.apf:/support/s40.pac from support-add']) {
    if (!out.includes(text)) p.push(`no "${text}" line`);
  }
  // prl.pac's 11 entries retyped, plus the replace.
  if (!/^\[mods\] support 0x40 support-add:hotpearl: support\/s40\.pac composed \(\d+ bytes, 12 operation\(s\) with the retyped entries\)$/m.test(out)) p.push('no "support/s40.pac composed (..., 12 operation(s) ...)" line');
  if (!/^\[mods\] bit tables: object_type\.support_actor at 0x[0-9A-F]{8}: 60 vanilla type\(s\), 1 extended support type\(s\)$/m.test(out)) p.push('no "[mods] bit tables: object_type.support_actor ...: 60 vanilla type(s), 1 extended support type(s)" line');
  if (/^\[mods\] oga2\.apf:\/support\/prl\.pac/m.test(out)) p.push('support/prl.pac was read as a mod file');
  return [p, res];
});

gameTest('support-identity: p1support=0x1D (Pearl) called by support:p1, with support-add loaded and without a mod: equal vanilla support rows, equal support and fighter probe lines through the first burst, the same burst make-up, type 0x201D, hit type 1, the object placed on P2 burns P2 in both runs', async () => {
  const p = [];
  const bare = await supportRun('support-identity', '0x1D', null);
  supportCommon('support-identity no mod', bare, '0x201D', '0x1D', null, '2', p, '0x1');
  const mod = await supportRun('support-identity-mod', '0x1D', 'support-add');
  supportCommon('support-identity support-add', mod, '0x201D', '0x1D', null, '2', p, '0x1');
  // P240: a forced contact burns P2 in both runs, as many frames after the placed object's creation; later hits are chance.
  const contacts = [bare, mod].map((r, i) => supportContact(`support-identity ${i ? 'support-add' : 'no mod'}`, r.output, '0x201D', '0x1', '0', p));
  const lag = contacts.map((c) => (c?.set && c.at != null ? c.set.at - c.at : null));
  if (lag[0] != null && lag[1] != null && lag[0] !== lag[1]) p.push(`the placed object burned P2 ${lag[0]} frame(s) after its creation without a mod, ${lag[1]} with support-add (as many expected)`);
  if (!/^\[mods\] bit tables: object_type\.support_actor at 0x[0-9A-F]{8}: 60 vanilla type\(s\), 0 extended support type\(s\)$/m.test(bare.output)) p.push('no mod: no "bit tables: ... 60 vanilla type(s), 0 extended" line');
  // The vanilla support rows where the game reads them (no addresses in these lines: compared as they are).
  const rows = (out) => out.split(/\r?\n/).filter((l) => /^\[item-probe\] support rows?: /.test(l));
  const ra = rows(bare.output), rb = rows(mod.output);
  if (ra.length !== 3 || ra.join('\n') !== rb.join('\n')) {
    const i = Math.max(0, ra.findIndex((l, k) => l !== rb[k]));
    p.push(`vanilla support rows differ (${ra.length} / ${rb.length} lines): "${ra[i] ?? '-'}" / "${rb[i] ?? '-'}"`);
  }
  // The game's lines of the support and the fighters through the first burst (its last object + SUPPORT_AFTER_BURST
  // frames), in order, with object addresses and positions masked and the frames compared within SUPPORT_FRAME_SLACK:
  // Pearl's motion phase, and with it the first burst's frame and positions, drifts by a frame under load, and the
  // fighters' long idle motion (fighter +0x22C bit 4) by up to 18 frames, so those mirror lines are left out. The item
  // drops of the round start are rolled before seed:1 acts and are left out too.
  const lines = (out) => {
    const firstBurst = supportBursts(supportShotsOf(out, '0x201D'))[0];
    const until = firstBurst ? firstBurst.shots[firstBurst.shots.length - 1].at + SUPPORT_AFTER_BURST : 0;
    return out.split(/\r?\n/).flatMap((l) => {
      if (/^\[item-probe\] (words|copy|type table)/.test(l)) return [{ text: l.replace(/\b0x[89][0-9A-F]{7}\b/g, 'ADDR'), at: null }];
      const at = l.match(/ at (\d+)$/);
      if (!at || Number(at[1]) > until) return [];
      if (!/^\[item-probe\] (create: type 0x(?:20|11)[0-9A-F]{2} |support: object |destroy: type 0x11)/.test(l) &&
        !/^\[status-probe\] (fighter|mirror|status|order|hp|effect)/.test(l)) return [];
      const mirror = l.match(/^\[status-probe\] mirror: P\d \+0x22C (0x[0-9A-F]+) -> (0x[0-9A-F]+) at/);
      if (mirror && ((parseInt(mirror[1], 16) ^ parseInt(mirror[2], 16)) >>> 0) === 0x4) return [];
      return [{ text: l.slice(0, at.index).replace(/\b0x[89][0-9A-F]{7}\b/g, 'ADDR').replace(/ at \(-?[0-9.]+, -?[0-9.]+, -?[0-9.]+\)/, ' at (pos)'), at: Number(at[1]) }];
    });
  };
  const a = lines(bare.output), b = lines(mod.output);
  const n = Math.max(a.length, b.length);
  let first = -1;
  for (let i = 0; i < n && first < 0; i++) {
    if (a[i]?.text !== b[i]?.text || (a[i].at != null && !near(a[i].at, b[i].at, SUPPORT_FRAME_SLACK))) first = i;
  }
  if (first >= 0) p.push(`probe lines through the first burst differ at ${first} of ${a.length} / ${b.length}: "${a[first] ? `${a[first].text} at ${a[first].at}` : '-'}" / "${b[first] ? `${b[first].text} at ${b[first].at}` : '-'}"`);
  // The bursts' make-up (positions drift after the first burst, the make-up does not).
  const bursts = [bare, mod].map((r) => supportBursts(supportShotsOf(r.output, '0x201D')));
  for (let i = 0; i < SUPPORT_BURSTS; i++) {
    const x = bursts[0][i], y = bursts[1][i];
    if (!x || !y) {
      p.push(`burst ${i + 1}: ${x ? `at ${x.start}` : 'none'} without a mod, ${y ? `at ${y.start}` : 'none'} with support-add (${SUPPORT_BURSTS} bursts in each run expected)`);
      continue;
    }
    if (x.makeUp !== y.makeUp) p.push(`burst ${i + 1} (at ${x.start} / ${y.start}): ${x.shots.length} object(s) "${x.makeUp}" without a mod, ${y.shots.length} "${y.makeUp}" with support-add`);
    if (!near(x.start, y.start, 5)) p.push(`burst ${i + 1} started at ${x.start} without a mod, at ${y.start} with support-add (within 5 frames expected)`);
  }
  // The update counts: hit stops pause the stage objects, so a frame or two apart.
  const c1 = supportCalls(bare.output, '0x201D').find((c) => c.at === 120)?.calls ?? 0, c2 = supportCalls(mod.output, '0x201D').find((c) => c.at === 120)?.calls ?? 0;
  if (Math.abs(c1 - c2) > 5) p.push(`Support::Update calls at 120: ${c1} without a mod, ${c2} with support-add (within 5 expected)`);
  console.log(`      support-identity: bursts ${bursts.map((r) => r.slice(0, SUPPORT_BURSTS).map((x) => `${x.start}x${x.shots.length}`).join('/')).join(' | ')}; updates at 120 ${c1} / ${c2}`);
  console.log(`      support-identity: ${ra.length} row line(s) ${ra.join('\n') === rb.join('\n') ? 'equal' : 'differ'}; ${a.length} probe lines through the first burst without a mod, ${b.length} with support-add; ${first < 0 ? 'equal' : `first difference at ${first}`}`);
  return [p, { ...bare, seconds: bare.seconds + mod.seconds }];
});

// ---- phase 9 step 10: status behaviour (docs/mod-system-phase9.md step 10, mods/status_behaviour.h) ----

// The forced entry of step 1 with a keyboard script (OPGA_INPUT_SCRIPT; KEY_A is the stick's left) let in
// (OPGA_PAD_ISOLATE=0), the fighter probe every 10 fight frames and the status probe.
// P247: the fight cases' keyboard scripts count game frames from the round anchor ("+<n>f", pad.cpp), not seconds: on a
// loaded machine the game runs slower than the host clock, so a key timed in seconds lands at another fight frame than
// the forced actions (@frames=) it is meant to meet. The stick is held left for 120 frames from fight frame 120 (2 s from
// 2 s at 60 frames a second).
const STICK_LEFT_INPUT = '+120f:KEY_A:120f';
const BEHAVIOUR_FRAMES = Array.from({ length: 40 }, (_, i) => 20 + 10 * i).join(',');
async function behaviourRun(name, force, input, fixture = null, { enter = FORCE_ENTER, probes = {} } = {}) {
  const enabled = fixture ? [fixture] : [];
  const { userData } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: force, OPGA_TEST_STATUS_PROBE: '300', OPGA_TEST_FIGHTER_PROBE: BEHAVIOUR_FRAMES,
    OPGA_PAD_ISOLATE: '0', OPGA_TEST_BATTLE_PROBE: '1', ...probes };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', input, killMs: 150000, extraEnv: env });
  fs.writeFileSync(path.join(GAME_BASE, name, 'output.txt'), res.output);
  console.log(`      ${name}: ${res.seconds.toFixed(1)} s`);
  return res;
}
// The fighter probe's positions: frame -> { p1: [x, y, z], p2: [...] }.
function fighterPositions(out) {
  const at = new Map();
  for (const m of out.matchAll(/^\[stage-probe\] fighters at fight frame (\d+): P1 (\S+) (\S+) (\S+), P2 (\S+) (\S+) (\S+)$/gm)) {
    at.set(Number(m[1]), { p1: [Number(m[2]), Number(m[3]), Number(m[4])], p2: [Number(m[5]), Number(m[6]), Number(m[7])] });
  }
  return at;
}
// P1's x and z displacement between two probed frames.
function p1Move(out, from, to) {
  const pos = fighterPositions(out);
  const a = pos.get(from), b = pos.get(to);
  return a && b ? { dx: b.p1[0] - a.p1[0], dz: b.p1[2] - a.p1[2] } : null;
}
const round3 = (v) => (v == null ? '-' : v.toFixed(3));

// The factor multiplies GetMoveSpeedRate's rate, as the game's own factors do (shoes 1.5, shield 0.8). The distance is
// not proportional to the rate: HitMove::IntegrateVelocity 8006A4D8 drags the run velocity and zeroes a small one, so
// (seen with Luffy walking away from P2, the game's rate 0.9) a factor 0.8 gave 0.55 of the distance, 0.6 gave 0.10 and
// 0.5 none. So the case checks the rate itself on every call and that the slowed P1 covers less than half the distance.
gameTest('status-speed: with status-add, status:status-add:slow:p1 at fight frame 60 (speed 0.5) and the stick held left for 2 s from 2 s (versus:p1=0,p2=0,p2cpu=0,stage=0xA): GetMoveSpeedRate returns the game\'s rate x 0.5 while the status is on (status probe), and P1 covers less than half the distance of the same run without the status (the game\'s drag: a rate of 0.45 does not move)', async () => {
  const p = [];
  const input = STICK_LEFT_INPUT;
  const slow = await behaviourRun('status-speed', 'status:status-add:slow:p1@frames=60;ko:p2@frames=400', input, 'status-add');
  forceCommon('status-speed', slow, p);
  const plain = await behaviourRun('status-speed-plain', 'ko:p2@frames=400', input, 'status-add');
  forceCommon('status-speed (no status)', plain, p);
  // Before P1 reaches the wall (x about 9.3 in the plain run).
  const a = p1Move(slow.output, 120, 200), b = p1Move(plain.output, 120, 200);
  if (!a || !b) p.push('no fighter probe lines at fight frames 120 / 200');
  const ratio = a && b && b.dx !== 0 ? a.dx / b.dx : null;
  if (b && !(Math.abs(b.dx) > 3)) p.push(`without the status P1 moved ${round3(b.dx)} in x (the stick held: a clear move expected)`);
  if (ratio == null || !(Math.abs(ratio) < 0.5)) p.push(`distance ratio ${round3(ratio)} (below 0.5 expected; with ${round3(a?.dx)}, without ${round3(b?.dx)})`);
  if (!/^\[mods\] status behaviour: .*status-add:slow speed 0\.5/m.test(slow.output)) p.push('no "[mods] status behaviour: ... status-add:slow speed 0.5" line');
  const rates = [...slow.output.matchAll(/^\[status-probe\] speed: P1 rate ([\d.]+) -> ([\d.]+) \(factor ([\d.]+)\) at (\d+)$/gm)].map((m) => m.slice(1).map(Number));
  if (!rates.length) p.push('no "speed: P1 rate ... (factor 0.5000)" line');
  for (const [v, r, f, at] of rates) if (f !== 0.5 || Math.abs(r - v * 0.5) > 0.0005 || at < 61 || at > 661) p.push(`speed line at ${at}: rate ${v} -> ${r} factor ${f} (x 0.5 while slow is on expected)`);
  if (/^\[status-probe\] speed: /m.test(plain.output)) p.push('a speed line in the run without the status');
  console.log(`      P1 dx 120-200 with slow ${round3(a?.dx)}, without ${round3(b?.dx)}: ratio ${round3(ratio)}; rate lines ${rates.map(([v, r, , at]) => `${v}->${r}@${at}`).join(' ')}`);
  slow.seconds += plain.seconds;
  return [p, slow];
});

// The stick moves a fighter relative to the camera (CharaMove::MoveByStick 80040B38 turns it by BattleCamera::GetViewYaw),
// so the case compares the first 30 frames of the move with a run without the status from the same place: the
// directions differ by the angle the runtime wrote to +0x6060 (-90, +90 or 180 degrees).
gameTest('status-input: with status-behaviour, status:status-behaviour:dizzy_spin:p1 at fight frame 60 (input.rotate, 300 frames) and the stick held from 2 s: fighter +0x228 bit 4 on for the status, the angle +0x6060 written (-pi/2, +pi/2 or pi), and P1 moves in a direction turned by at least 60 degrees against the same run without the status', async () => {
  const p = [];
  const input = STICK_LEFT_INPUT;
  const res = await behaviourRun('status-input', 'status:status-behaviour:dizzy_spin:p1@frames=60;ko:p2@frames=420', input, 'status-behaviour');
  forceCommon('status-input', res, p);
  const plain = await behaviourRun('status-input-plain', 'ko:p2@frames=420', input, 'status-behaviour');
  forceCommon('status-input (no status)', plain, p);
  const out = res.output;
  const angle = out.match(/^\[status-probe\] input: P1 status-behaviour:dizzy_spin rotates the stick by (-?[\d.]+) at (\d+)$/m);
  if (!angle) p.push('no "input: P1 status-behaviour:dizzy_spin rotates the stick by <angle>" line');
  else if (![-1.5708, 1.5708, 3.1416].some((v) => Math.abs(Number(angle[1]) - v) < 0.001)) p.push(`angle ${angle[1]} is not -pi/2, +pi/2 or pi`);
  const bit = mirrorBit(out, 'P1', '0x228', 0x4);
  if (!near(bit.on[0], 61, 2) || !near(bit.off[0], 361, 2)) p.push(`P1 +0x228 bit 4 on ${bit.on.join(',') || '-'} off ${bit.off.join(',') || '-'} (61 / 361 expected)`);
  if (/^\[status-probe\] input: /m.test(plain.output)) p.push('an input line in the run without the status');
  const r = p1Move(out, 120, 150), v = p1Move(plain.output, 120, 150);
  if (!r || !v) p.push('no fighter probe lines at 120 / 150');
  let turn = null;
  if (r && v) {
    const lr = Math.hypot(r.dx, r.dz), lv = Math.hypot(v.dx, v.dz);
    if (lr < 0.5 || lv < 0.5) p.push(`P1 moved ${round3(lr)} with the status and ${round3(lv)} without in 30 frames (a clear move expected)`);
    else turn = Math.acos(Math.max(-1, Math.min(1, (r.dx * v.dx + r.dz * v.dz) / (lr * lv)))) * 180 / Math.PI;
    if (turn != null && turn < 60) p.push(`the move turned by ${turn.toFixed(1)} degrees (at least 60 expected)`);
  }
  console.log(`      angle ${angle?.[1] ?? '-'}; bit 4 ${bit.on}/${bit.off}; P1 120-150 with (${round3(r?.dx)}, ${round3(r?.dz)}), without (${round3(v?.dx)}, ${round3(v?.dz)}): turned ${turn?.toFixed(1) ?? '-'} degrees`);
  res.seconds += plain.seconds;
  return [p, res];
});

// The CPU's view (AiStatus::Update 800073B4): the status probe's "ai:" lines give AI block +0xF0 bit 4 and the mash flag
// +0x140 as they change (mods/status_behaviour_guest.cpp).
gameTest('status-ai: with status-behaviour, p2cpu=4 and status:status-behaviour:spin_ai:p2 at fight frame 60 (ai.mirror = 4, 300 frames): fighter +0x228 bit 4 and the AI block +0xF0 carry it, the CPU\'s mash flag +0x140 goes on 15-39 frames later (level 4) while it is on and is 0 after', async () => {
  const p = [];
  const res = await behaviourRun('status-ai', 'status:status-behaviour:spin_ai:p2@frames=60;ko:p2@frames=460', null, 'status-behaviour',
    { enter: 'versus:p1=0,p2=0,p2cpu=4,stage=0xA' });
  forceCommon('status-ai', res, p);
  const out = res.output;
  const bit = mirrorBit(out, 'P2', '0x228', 0x4);
  // A fighting CPU's status time stretches (hit stop), so the bit is compared with the side slot's own end line.
  const end = probeLines(out, SIDE_END).find((s) => s.who === 'P2' && s.name === 'status-behaviour:spin_ai');
  if (!end) p.push('no "status: P2 end status-behaviour:spin_ai" line');
  if (!near(bit.on[0], 61, 2) || !near(bit.off[0], end?.at, 2)) p.push(`P2 +0x228 bit 4 on ${bit.on.join(',') || '-'} off ${bit.off.join(',') || '-'} (61 / the end at ${end?.at ?? '-'} expected)`);
  const ai = [...out.matchAll(/^\[status-probe\] ai: P2 \+0xF0 (0x[0-9A-F]+) \+0x140 (\d+) at (\d+)$/gm)].map((m) => ({ f0: parseInt(m[1], 16), mash: Number(m[2]), at: Number(m[3]) }));
  const on = ai.filter((a) => a.at > 62 && a.at < (end?.at ?? 360));
  if (!on.some((a) => (a.f0 & 4) !== 0)) p.push('no "ai: P2 +0xF0 ..." line with bit 4 while spin_ai is on');
  const mashes = on.map((a) => a.mash);
  const toggles = mashes.filter((m, i) => i > 0 && m !== mashes[i - 1]).length;
  // Seen (2027-01-02): the flag goes on once, 15 + rand % ((8 - level) x 6) frames after the bit (level 4: at 77 for a set at
  // 61), and stays on while the bit does: after the first on AiStatus::Update compares its counter with the off period
  // +0x138 again (equal: on again, the counter 0), so its toggle branch is not reached.
  const firstOn = on.find((a) => a.mash !== 0);
  if (!firstOn || firstOn.at - 61 < 15 || firstOn.at - 61 > 15 + 24) p.push(`the mash flag +0x140 went on at ${firstOn?.at ?? '-'} (15-39 frames after the set at 61 expected, level 4)`);
  const last = ai.filter((a) => a.at > (end?.at ?? 360) + 3).at(-1) ?? ai.at(-1);
  if (!last || (last.f0 & 4) !== 0 || last.mash !== 0) p.push(`after the status: ${last ? `+0xF0 0x${last.f0.toString(16)} +0x140 ${last.mash}` : 'no ai line'} (bit 4 off, mash 0 expected)`);
  console.log(`      P2 bit 4 ${bit.on}/${bit.off}; ${ai.length} ai lines, ${toggles} mash toggles while on`);
  return [p, res];
});

gameTest('status-behaviour-identity: item_effect:2:p1 at fight frame 60 with the stick held left (versus:p1=0,p2=0,p2cpu=0,stage=0xA) with status-behaviour loaded and unused and with no mod: equal positions of P1 (within two frames of walking: a scripted key reaches the game through the SDL event queue) and no behaviour line', async () => {
  const p = [];
  const force = 'item_effect:2:p1@frames=60;ko:p2@frames=400';
  const input = STICK_LEFT_INPUT;
  const withMod = await behaviourRun('status-behaviour-identity-mod', force, input, 'status-behaviour');
  forceCommon('status-behaviour-identity (status-behaviour)', withMod, p);
  const without = await behaviourRun('status-behaviour-identity', force, input);
  forceCommon('status-behaviour-identity (no mod)', without, p);
  if (!/^\[mods\] status behaviour: /m.test(withMod.output)) p.push('status-behaviour run: no "[mods] status behaviour:" line (the mod was not loaded)');
  const a = fighterPositions(withMod.output), b = fighterPositions(without.output);
  const frames = [...a.keys()].filter((f) => b.has(f));
  if (frames.length < 30) p.push(`only ${frames.length} probed frames in both runs`);
  // A frame of walking with the shoes (the largest step between two probes / 10).
  let step = 0;
  for (const f of frames) if (a.has(f + 10)) step = Math.max(step, Math.abs(a.get(f + 10).p1[0] - a.get(f).p1[0]) / 10);
  let worst = 0, at = null;
  for (const f of frames) {
    // P1 only: the idle P2 (p2cpu=0) jumps by itself at a different frame from run to run with no mod at all (seen: a
    // +0x228 0x2 / +0x22C 0x40 event at 385 in one run and none in the other; phase 9 steps 4 and 5 saw the same).
    const d = Math.max(...[0, 1, 2].map((i) => Math.abs(a.get(f).p1[i] - b.get(f).p1[i])));
    if (d > worst) { worst = d; at = f; }
  }
  if (worst > 2 * step + 1e-3) p.push(`positions differ by ${round3(worst)} at fight frame ${at} (two frames of walking: ${round3(2 * step)})`);
  if (/^\[status-probe\] (speed|input|contact|water|cleanse|ai): /m.test(withMod.output)) p.push('a behaviour line in the status-behaviour run');
  const end = Math.max(...frames);
  console.log(`      ${frames.length} frames; largest difference ${round3(worst)} at ${at} (a walking frame ${round3(step)}); P1 x at ${end}: ${round3(a.get(end)?.p1[0])} / ${round3(b.get(end)?.p1[0])}`);
  withMod.seconds += without.seconds;
  return [p, withMod];
});

// ---- phase 9 step 11: item-effect filters (docs/mod-system-phase9.md step 11, mods/points/item_effect.h) ----

// A forced run with several fixture folders (the first through makeGameRoot, the others copied beside it) and an
// optional OPGA_PAD_SCRIPT (the guard held).
async function filterRun(name, force, fixtures, enabled, { enter = FORCE_ENTER, input = null, pad = '', probes = {} } = {}) {
  const { userData, mods } = makeGameRoot(name, fixtures[0] ?? null, enabled, { skipLogos: true, skipMovie: true });
  for (const f of fixtures.slice(1)) fs.cpSync(path.join(FIXTURES, f), mods, { recursive: true });
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: force, OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_STATUS_PROBE: '300',
    ...(input ? { OPGA_PAD_ISOLATE: '0' } : {}), ...probes };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad, input, killMs: 150000, extraEnv: env });
  fs.writeFileSync(path.join(GAME_BASE, name, 'output.txt'), res.output);
  console.log(`      ${name}: ${res.seconds.toFixed(1)} s`);
  return res;
}
const filterLines = (out, re) => [...out.matchAll(re)].map((m) => ({ ...m.groups, at: Number(m.groups.at) }));
const ARMOR_LINE = /^\[status-probe\] armor: (?<who>P\d) absorbed \(class (?<cls>0x[0-9A-F]+)[^)]*\) at (?<at>\d+)$/gm;
const GUARD_LINE = /^\[status-probe\] guard: (?<who>P\d) in GuardMain at (?<at>\d+)$/gm;
const DENY_LINE = /^\[status-probe\] can_guard: (?<who>P\d) denied \((?<where>command|guard)\) at (?<at>\d+)$/gm;
// The guard held: the keyboard's E (the pad's R with the analog trigger at 255, input_mapping.cpp) for 360 game frames from
// frame 120 after the round anchor (2 s for 6 s at 60 frames a second; frames, not seconds, since P247). OPGA_PAD_SCRIPT's R sets only the digital bit, with which CheckCommand(0x25) never answered 1 (seen):
// the guard reads the analog trigger (the game's input bit 0x20, 'analog R past 8').
const GUARD_INPUT = '+120f:KEY_E:360f';

gameTest('effect-filters: with effect-add and effect-script: effect-add:wall on P1 for 1800 frames against a level 4 CPU that does not grab (versus:p1=0,p2=0,p2cpu=4,stage=0xA): item_effect.armor armours P1 and the CPU\'s hits are absorbed (armor lines, no reaction); effect-add:haste on P1 with the guard held: item_effect.can_guard denies it (denied lines) and P1 never enters GuardMain, where the pass-through effect-vanilla run with the same input guards', async () => {
  const p = [];
  const one = await filterRun('effect-filters', 'item_effect:effect-add:wall:p1:1800@frames=60;ko:p2@frames=1900', ['effect-add', 'effect-script'],
    ['effect-add', 'effect-script'], { enter: 'versus:p1=0,p2=0,p2cpu=4,stage=0xA', probes: { OPGA_TEST_CHARA_PROBE: '1000' } });
  forceCommon('effect-filters (armor)', one, p);
  if (!/^\[mod:effect-script\] loaded: item_effect\.armor true, item_effect\.can_guard true, status\.effect_get true$/m.test(one.output)) p.push('no load line of effect-script');
  // P248: the CPU never grabs (effect-script's ai.choose_command turns its grab pick, AI attack 7 = action 0xD, into
  // attack 0 step 0xB), so what it lands are hits the armour takes; a grabbing CPU landed none in one of several runs.
  // The wall lasts 1800 frames (900 until P248): twelve no-grab runs absorbed 1 to 31 hits in 900 frames.
  const cpuPicks = aiProbe(one.output).p2;
  const grabPicks = cpuPicks.filter((k) => k.attack === '0x7');
  if (!cpuPicks.length) p.push('the level 4 CPU made no pick (no "[chara-probe] ai pick: P2" line)');
  if (grabPicks.length) p.push(`the CPU picked the grab (AI attack 0x7) ${grabPicks.length} times (at updates ${grabPicks.slice(0, 5).map((k) => k.update).join(', ')})`);
  const aiCount = one.output.match(/^\[mod:effect-script\] battle\.end: ai\.choose_command (\d+) picks, (\d+) grabs replaced$/m);
  if (!aiCount || Number(aiCount[1]) < 1) p.push(`effect-script: ${aiCount ? aiCount[0] : 'no ai.choose_command count line at battle.end'} (picks expected)`);
  const armors = filterLines(one.output, ARMOR_LINE).filter((a) => a.who === 'P1' && a.at > 61 && a.at <= 1861);
  if (!armors.length) p.push('no "armor: P1 absorbed" line while effect-add:wall was on (the CPU\'s hits)');
  const count = one.output.match(/^\[mod:effect-script\] battle\.end: armor (\d+) armoured, (\d+) absorbed; can_guard (\d+) denied; free_skill (\d+) freed$/m);
  if (!count || Number(count[1]) < 1 || Number(count[2]) < 1) p.push(`effect-script counts: ${count ? count[0] : 'no battle.end line'} (armoured and absorbed at least once expected)`);
  // Run 2: haste on P1, the guard held; the veto denies.
  const force2 = 'item_effect:effect-add:haste:p1:900@frames=60;ko:p2@frames=600';
  const two = await filterRun('effect-filters-guard', force2, ['effect-add', 'effect-script'], ['effect-add', 'effect-script'], { input: GUARD_INPUT });
  forceCommon('effect-filters (can_guard)', two, p);
  const denied = filterLines(two.output, DENY_LINE).filter((d) => d.who === 'P1');
  const guards = filterLines(two.output, GUARD_LINE).filter((g) => g.who === 'P1' && g.at > 61 && g.at < 600);
  if (!denied.length) p.push('no "can_guard: P1 denied" line with the guard held while effect-add:haste was on');
  if (guards.length) p.push(`P1 entered GuardMain at ${guards.map((g) => g.at).join(', ')} while can_guard denied it`);
  const count2 = two.output.match(/^\[mod:effect-script\] battle\.end: armor \d+ armoured, \d+ absorbed; can_guard (\d+) denied; free_skill \d+ freed$/m);
  if (!count2 || Number(count2[1]) < 1) p.push(`effect-script guard run: ${count2 ? count2[0] : 'no battle.end line'} (denied at least once expected)`);
  // Run 3: the same input with the pass-through fixture: P1 guards.
  const three = await filterRun('effect-filters-control', force2, ['effect-add', 'effect-script'], ['effect-add', 'effect-vanilla'], { input: GUARD_INPUT });
  forceCommon('effect-filters (control)', three, p);
  const guards3 = filterLines(three.output, GUARD_LINE).filter((g) => g.who === 'P1');
  if (!guards3.length) p.push('control run (effect-vanilla): P1 never entered GuardMain with the guard held');
  if (filterLines(three.output, DENY_LINE).length) p.push('control run: a can_guard denied line');
  console.log(`      armor lines P1 ${armors.length} (${armors.slice(0, 4).map((a) => `${a.cls}@${a.at}`).join(' ')}); ${count?.[0]?.replace('[mod:effect-script] ', '') ?? '-'}; CPU picks ${cpuPicks.length}, ${aiCount ? `${aiCount[2]} grabs replaced` : '-'}; guard run: ${denied.length} denied lines, ${guards.length} GuardMain; control: ${guards3.length} GuardMain (first at ${guards3[0]?.at ?? '-'})`);
  one.seconds += two.seconds + three.seconds;
  return [p, one];
});

gameTest('effect-filters-identity: item_effect:1:p1 and item_effect:0:p2 at fight frame 60 (versus:p1=0,p2=0,p2cpu=0,stage=0xA) with effect-vanilla (every item_effect filter passing through) and without a mod: equal effect lines, +0x230 mirror lines and snapshot effects', async () => {
  const p = [];
  const force = 'item_effect:1:p1@frames=60;item_effect:0:p2@frames=60;ko:p2@frames=1000';
  const withMod = await filterRun('effect-filters-identity-mod', force, ['effect-script'], ['effect-vanilla']);
  forceCommon('effect-filters-identity (effect-vanilla)', withMod, p);
  const without = await filterRun('effect-filters-identity', force, [], []);
  forceCommon('effect-filters-identity (no mod)', without, p);
  const calls = withMod.output.match(/^\[mod:effect-vanilla\] battle\.end: (\d+) pass-through calls$/m);
  if (!calls || Number(calls[1]) < 1) p.push(`effect-vanilla: ${calls ? calls[0] : 'no battle.end line'} (the filters were asked)`);
  const lines = (out) => identityLines(out).concat([...out.matchAll(/^\[status-probe\] ((?:armor|guard|can_guard|guard_break|free_skill): .*)$/gm)].map((m) => m[1]));
  const a = lines(withMod.output), b = lines(without.output);
  if (a.length < 4) p.push(`only ${a.length} effect / +0x230 / snapshot lines`);
  const n = Math.max(a.length, b.length);
  for (let i = 0; i < n; i++) {
    if (a[i] !== b[i]) {
      p.push(`line ${i + 1} differs: with effect-vanilla "${a[i] ?? '(none)'}", without "${b[i] ?? '(none)'}"`);
      break;
    }
  }
  console.log(`      ${a.length} / ${b.length} lines${a.length === b.length && a.every((l, i) => l === b[i]) ? ', equal' : ''}; ${calls?.[0]?.replace('[mod:effect-vanilla] ', '') ?? '-'}`);
  withMod.seconds += without.seconds;
  return [p, withMod];
});

// ---- phase 9 step 12: item behaviour points (fixtures item-add, item-script, status-add, item-vanilla; docs/mod-system-phase9.md step 12) ----

const ITEM_BEHAVIOUR = /^\[item-probe\] behaviour: (?<what>[^\r\n]*)\r?$/gm;
// P211: Eden Rock day (0xC, mrj_a, "no traps"): no tornado to throw or break the items of the case (Alabasta 0xA's
// StageArb::OnTornadoAttack 800B4BAC broke the refused crate in the verifier's runs); the fight-start drops still vary.
const ITEM_BEHAVIOUR_ENTER = 'versus:p1=0,p2=0,p2cpu=0,stage=0xC';
const behaviourLines = (out) => [...out.matchAll(ITEM_BEHAVIOUR)].map((m) => m.groups.what);
// P1's HP taken just before a touch.
const heal0 = (out, touch) => Number(probeLines(out, HP_LINE).filter((h) => h.who === 'P1' && h.at <= touch.at).pop()?.to ?? 0);

gameTest('item-behaviour: on Eden Rock day (0xC, no tornado) item-add:tonic touched by P1 at 280 (600 HP taken by hp:p1:600, more than the meat\'s 5 %) takes its touch data (heal 20 % of max HP, soaked through CharaStatus::Set) and the script\'s 100 gauge (item.touch); item.pickup denies item-add:crate to P2 (P2 holds nothing); P1 picks a crate up (item.picked_up), item.release doubles its speed (mode 3, the velocity vectors scaled), the crate breaks (item.break) and its contents are created', async () => {
  const p = [];
  const force = 'hp:p1:600@frames=250;item:item-add:tonic:p1@frames=280;item:item-add:crate:p2:1.5@frames=200;pickup:p2@frames=220;' +
    'item:item-add:crate:p1:1.5@frames=300;pickup:p1@frames=320;release:p1:3@frames=360;item:item-add:firepot:p2:-2@frames=400;' +
    // P211: the bomb's OnContact removed the way UpdateTurretCannon 80110648 does, its second event 7 handler by SetHandler.
    'item:vanilla:bomb:p2:-4@frames=700;handler:remove:0xB:0x801009AC@frames=710;handler:set:7:0:1@frames=711;handler:dispatch:0xB@frames=712;' +
    'ko:p2@frames=900';
  const res = await forceRun('item-behaviour', force, { OPGA_TEST_STATUS_PROBE: '600', OPGA_TEST_ITEM_PROBE: '250,340' }, 'item-add',
    { fixtures: ['item-script', 'status-add'], prepare: writeItemAddModel, enter: ITEM_BEHAVIOUR_ENTER });
  forceCommon('item-behaviour', res, p);
  const out = res.output;
  const lines = behaviourLines(out);
  const creates = probeLines(out, ITEM_CREATE), touches = probeLines(out, ITEM_TOUCH), held = probeLines(out, ITEM_HELD);
  // The tonic: its data (heal 0.2, soaked 0x20 for 300 frames) and the script's gauge.
  const touch = touches.find((t) => t.who === 'P1' && t.type === '0x1301');
  if (!touch || touch.at < 280 || touch.at > 282) p.push(`touch: ${touch ? `at ${touch.at}` : 'no "touch: P1 type 0x1301" line'} (280-282 expected)`);
  if (touch && heal0(out, touch) <= Math.trunc(Number(probeLines(out, FIGHTER_LINE).find((f) => f.who === 'P1')?.max ?? 0) * 0.05)) p.push('P1 had no more than 5 % of max HP taken before the tonic: the check cannot tell its 20 % from the meat\'s 5 %');
  const data = lines.find((l) => /^touch P1 item-add:tonic 0x1301 by data: heal 0\.2 \(\d+\), status 0x20 300 frames \(item\.touch\); extra gauge 100 coins 0$/.test(l));
  if (!data) p.push(`no "behaviour: touch P1 item-add:tonic 0x1301 by data: heal 0.2 (...), status 0x20 300 frames (item.touch); extra gauge 100 coins 0" line (${lines.filter((l) => l.startsWith('touch')).join(' | ') || 'none'})`);
  if (!/^\[mod:item-script\] touch: P1 item-add:tonic, the data and 100 gauge$/m.test(out)) p.push('no script line of item.touch');
  const max = Number(probeLines(out, FIGHTER_LINE).find((f) => f.who === 'P1')?.max ?? 0);
  const heal = probeLines(out, HP_LINE).find((h) => h.who === 'P1' && touch && h.at > touch.at && h.at <= touch.at + 2 && Number(h.to) < Number(h.from));
  if (!heal || Number(heal.from) - Number(heal.to) !== Math.min(Number(heal.from), Math.trunc(max * 0.2))) p.push(`P1 heal after the tonic: ${heal ? `${heal.from} -> ${heal.to}` : 'no hp line'} (20 % of ${max} expected, not the meat's 5 %)`);
  if (!/^\[test-entry\] force: hp:p1:600 P1 \([^)]*\): ChangeHp\(cp 0x[0-9A-F]+, -600\): hp taken 0 -> 600\r?$/m.test(out)) p.push('no "force: hp:p1:600 ... hp taken 0 -> 600" line');
  // P2's pick-up is denied.
  if (!/^\[mod:item-script\] pickup denied: P2 item-add:crate$/m.test(out)) p.push('no script line "pickup denied: P2 item-add:crate"');
  if (!lines.some((l) => /^pickup P2 item-add:crate object 0x[0-9A-F]+ denied \(item\.pickup\)$/.test(l))) p.push('no "behaviour: pickup P2 item-add:crate ... denied (item.pickup)" line');
  if (!/^\[test-entry\] force: pickup:p2 P2 \([^)]*\): PickUpItem\([^)]*\) object 0x[0-9A-F]+ type 0x1300 = 0; held 0x0 -> 0x0$/m.test(out)) p.push('no "force: pickup:p2 ... type 0x1300 = 0; held 0x0 -> 0x0" line');
  if (held.some((h) => h.who === 'P2' && h.obj)) p.push('P2 held an object');
  // P1's crate: picked up, released at double speed, broken, its contents created.
  const crate = creates.find((c) => c.type === '0x1300' && c.at === 300);
  const pick = held.find((h) => h.who === 'P1' && crate && h.obj === crate.obj);
  if (!crate || !pick || !near(pick.at, 321, 1)) p.push(`P1 held the crate: ${pick ? `at ${pick.at}` : 'no held line'} (at 321 expected)`);
  if (!/^\[mod:item-script\] picked up: P1 item-add:crate type 0x1300$/m.test(out)) p.push('no script line "picked up: P1 item-add:crate type 0x1300"');
  if (!/^\[mod:item-script\] release: P1 item-add:crate mode 3 speed x2$/m.test(out)) p.push('no script line "release: P1 item-add:crate mode 3 speed x2"');
  const release = lines.map((l) => l.match(/^release P1 item-add:crate mode 3 -> 3 speed 2\.000000 \((\d+) velocity vector\(s\) scaled\) = 1$/)).find(Boolean);
  if (!release || Number(release[1]) < 1) p.push(`release line: ${release ? release[0] : lines.filter((l) => l.startsWith('release')).join(' | ') || 'none'} (mode 3, speed 2, at least one vector scaled, = 1 expected)`);
  // P211: P1's crate by its object address (another crate may break first), at any frame after the release.
  const broke = [...out.matchAll(/^\[mod:item-script\] break: item-add:crate type 0x1300 mode (-?\d+) kind (-?\d+)\r?$/gm)];
  const breakLine = crate ? lines.find((l) => l.startsWith(`break item-add:crate object ${crate.obj} `)) : undefined;
  const gone = crate ? probeLines(out, ITEM_DESTROY).find((d) => d.obj === crate.obj && d.at > 360) : undefined;
  if (!broke.length || !breakLine || !gone) p.push(`no break of P1's crate ${crate?.obj} (script line ${broke.length}, behaviour line ${breakLine ? 'yes' : 'no'}, destroy ${gone ? gone.at : 'none'})`);
  const after = gone ? creates.filter((c) => c.at !== 'setup' && near(c.at, gone.at, 1) && c.type !== '0x1300') : [];
  if (gone && !after.length) p.push(`no create line when P1's crate broke at ${gone.at} (its contents)`);
  // P211: opga.item.get(opga.item.held(p)) while P1 holds the crate (an address at or above 0x80000000).
  if (!new RegExp(`^\\[mod:item-script\\] held item: P1 object ${crate?.obj} type 0x1300 id item-add:crate category 2 base 0x1007 added true\\r?$`, 'm').test(out)) p.push(`no script line "held item: P1 object ${crate?.obj} type 0x1300 id item-add:crate category 2 base 0x1007 added true" (opga.item.get of the held crate)`);
  // P211: the bomb's handlers follow the game's RemoveHandler / SetHandler: OnContact 801009AC leaves the 0xB thunk's kept
  // handlers, the second event 7 handler leaves 7's, and a dispatch of 0xB reaches the provider with no handler left.
  if (!lines.some((l) => /^removehandler object 0x[0-9A-F]+ event 0xB handler 0x801009AC: dropped from the event thunk's handlers, now \[\]$/.test(l))) p.push('no "behaviour: removehandler ... 0x801009AC: dropped ..., now []" line');
  if (!lines.some((l) => /^sethandler object 0x[0-9A-F]+ event 0x7 handler 0x0 nth 1: the event thunk's handlers, now \[0x80100BBC\]$/.test(l))) p.push('no "behaviour: sethandler ... event 0x7 handler 0x0 nth 1: ..., now [0x80100BBC]" line');
  if (!lines.some((l) => /^event vanilla:bomb 0xB object 0x[0-9A-F]+: 0 kept handler\(s\) \[\]$/.test(l))) p.push('no "behaviour: event vanilla:bomb 0xB ...: 0 kept handler(s) []" line (the dispatch after the removal)');
  if (!/^\[mod:item-script\] bomb event 0xB object 0x[0-9A-F]+\r?$/m.test(out)) p.push('no script line "bomb event 0xB" (the provider of the dispatch)');
  for (const m of out.matchAll(/^\[test-entry\] (force: handler:[^\r\n]*)\r?$/gm)) console.log(`        ${m[1]}`);
  // The firepot's update callback and events through the thunks (its base's init sets the update word).
  if (!/^\[mods\] item behaviour: item-add:firepot 0x1302 row 0x[0-9A-F]+ init 0x[0-9A-F]{8} .* -> init thunk 0x[0-9A-F]+ \(item\.callback\.update, item\.event\)\r?$/m.test(out)) p.push('no "[mods] item behaviour: item-add:firepot ... (item.callback.update, item.event)" install line');
  if (!/^\[mod:item-script\] firepot update 120: object 0x[0-9A-F]+ vanilla\(\) -?\d+\r?$/m.test(out)) p.push('the firepot\'s update provider did not run 120 times');
  console.log(`      tonic touch at ${touch?.at}, heal ${heal?.from}->${heal?.to} (max ${max}); crate held ${pick?.at}, ` +
    `${release ? release[1] : 0} vector(s) scaled; break ${breakLine ?? 'none'}; creates after 360: ${after.map((c) => `${c.type}@${c.at}`).join(', ') || 'none'}`);
  for (const m of out.matchAll(/^(\[mods\] item behaviour: .*|\[mod:item-script\] firepot .*)\r?$/gm)) console.log(`      ${m[1]}`);
  return [p, res];
});

gameTest('item-behaviour-identity: force-item\'s spawns (meat, sword, barrel on idle P1, 600 HP taken first) on Eden Rock day (0xC) with item-vanilla (every item provider of the meat, the sword and the barrel returns vanilla(), every filter passes) and without a mod: equal probe lines of the forced objects, touches, held objects, P1\'s HP, statuses and item effects; the providers ran', async () => {
  const p = [];
  // P211: force-item's spawns on Eden Rock day (0xC); P1's HP taken by hp:p1:600 (Eden Rock's water puts burning out).
  const force = 'hp:p1:600@frames=250;item:0x1013:p1@frames=300;item:0x1018:p1@frames=400;item:0x1000:p1:1.5@frames=500;' +
    'pickup:p1@frames=520;release:p1:1@frames=560;ko:p2@frames=900';
  const probes = { OPGA_TEST_STATUS_PROBE: '600', OPGA_TEST_ITEM_PROBE: '510,540,600' };
  const mod = await forceRun('item-behaviour-identity-mod', force, probes, 'item-vanilla', { enter: ITEM_BEHAVIOUR_ENTER });
  forceCommon('item-behaviour-identity (item-vanilla)', mod, p);
  const none = await forceRun('item-behaviour-identity', force, probes, null, { enter: ITEM_BEHAVIOUR_ENTER });
  forceCommon('item-behaviour-identity (no mod)', none, p);
  // P211: only what the mod's points touch, event by event (the stage's random drops and whatever they do may differ):
  // the three forced objects (type, category, hit row, where), the touches of the meat and the sword and what each did
  // (the heal right after the meat, slot 0 right after the sword), the barrel's pick-up and release.
  const forced = (out) => {
    const all = probeLines(out, ITEM_CREATE);
    const objects = [['0x1013', 300], ['0x1018', 400], ['0x1000', 500]].map(([type, at]) => all.find((c) => c.type === type && c.at === at));
    const lines = objects.map((c, i) => (c ? `create ${c.type} ${c.cat} ${c.pos} row ${c.rowIndex ?? c.row} at ${c.at}` : `no create ${i}`));
    const touches = probeLines(out, ITEM_TOUCH);
    for (const c of objects.slice(0, 2)) {
      const t = c && touches.find((x) => x.obj === c.obj);
      lines.push(t ? `touch ${t.who} ${t.type} via ${t.via} at ${t.at}` : `no touch of ${c?.type}`);
      if (!t) continue;
      if (t.type === '0x1013') {
        const h = probeLines(out, HP_LINE).find((x) => x.who === t.who && x.at > t.at && x.at <= t.at + 2 && Number(x.to) < Number(x.from));
        lines.push(h ? `heal ${h.from}->${h.to} at ${h.at}` : 'no heal');
      } else {
        const e = probeLines(out, EFFECT_LINE).find((x) => x.who === t.who && x.slot === '0' && x.what === 'on' && x.at > t.at && x.at <= t.at + 2);
        lines.push(e ? `slot 0 on ${e.left} at ${e.at}` : 'no slot 0');
      }
    }
    const barrel = objects[2];
    const held = probeLines(out, ITEM_HELD).filter((h) => h.who === 'P1');
    const pick = barrel && held.find((h) => h.obj === barrel.obj);
    const drop = pick && held.find((h) => h.at > pick.at && h.what === 'none');
    lines.push(`barrel held ${pick?.at ?? '-'} dropped ${drop?.at ?? '-'}`);
    return lines;
  };
  const a = forced(mod.output), b = forced(none.output);
  const diff = a.filter((x, i) => x !== b[i]).concat(a.length === b.length ? [] : [`${a.length} lines against ${b.length}`]);
  if (!a.length) p.push('no probe lines of the forced objects');
  if (diff.length) p.push(`the runs differ: ${diff.slice(0, 4).join(' | ')} (with item-vanilla) against ${b.filter((x, i) => x !== a[i]).slice(0, 4).join(' | ')}`);
  const calls = mod.output.match(/^\[mod:item-vanilla\] calls: (.*)$/m)?.[1] ?? '';
  const n = (name) => Number(calls.match(new RegExp(`(?:^|, )${name} (\\d+)`))?.[1] ?? 0);
  for (const name of ['touch', 'init', 'pickup', 'release']) if (n(name) < 1) p.push(`item-vanilla: ${name} never called (calls: ${calls || 'no line'})`);
  if (n('touch') < 2) p.push(`item-vanilla: touch called ${n('touch')} times (the meat and the sword: at least 2 expected)`);
  if (!/^\[mods\] item behaviour: vanilla:barrel 0x1000 row 0x[0-9A-F]+ init 0x[0-9A-F]+ .* -> init thunk 0x[0-9A-F]+ \(item\.callback\.init, item\.callback\.exit, item\.callback\.update, item\.callback\.draw, item\.event\)$/m.test(mod.output)) p.push('no "[mods] item behaviour: vanilla:barrel ..." install line');
  mod.seconds += none.seconds;
  console.log(`      ${a.length} forced lines equal: ${diff.length === 0}; item-vanilla calls: ${calls}`);
  console.log(`      ${[...mod.output.matchAll(/^\[mods\] item behaviour: (.*)$/gm)].map((m) => m[1]).join('\n      ')}`);
  return [p, mod];
});

// ---- phase 9 step 15: appear lists, the spawner and spawning (fixtures item-appear, item-appear-none; docs/mod-system-phase9.md step 15) ----

// "[item-probe] appear: entry 0 A 0x1300 1.00" (the anchor's dump of the loaded stage table, mods/item_appear.h).
const APPEAR_LIST = /^\[item-probe\] appear: entry (?<entry>\d) (?<list>[ABC]) (?<pairs>none|[^\r\n]+?)\r?$/gm;
const APPEAR_HEAD = /^\[item-probe\] appear: table (?<table>0x[0-9A-F]+) stage (?<stage>\S+) entries (?<entries>\d+) index (?<index>-?\d+)\r?$/m;
const SPAWNER_DROP = /^\[item-probe\] spawner: drop (?<type>0x[0-9A-F]+)[^\r\n]* at \((?<pos>[^)]*)\) point (?<point>-?\d+) pair (?<pair>-?\d+) (?<what>denied \(item\.spawning\)|object (?<obj>0x[0-9A-F]+)) = (?<r>\d)\r?$/gm;
const DROP_LEVEL = /^\[item-probe\] drop level: battle type (?<type>-?\d+) setting (?<setting>-?\d+) entry (?<entry>-?\d+)(?: -> (?<want>-?\d+))?[^\r\n]*\r?$/gm;
const appearLists = (out) => [...out.matchAll(APPEAR_LIST)].map((m) => ({ ...m.groups, types: m.groups.pairs === 'none' ? [] : m.groups.pairs.split(' ').filter((_, i) => i % 2 === 0) }));
const appearOf = (lists, entry, list) => lists.find((l) => l.entry === String(entry) && l.list === list);
const spawnerDrops = (out) => [...out.matchAll(SPAWNER_DROP)].map((m) => ({ ...m.groups }));

gameTest('item-appear: on Eden Rock day (0xC, no tornado) with Item Drop Lots for 1200 frames and fixtures item-add + item-appear: entries 0 and 1 hold A = crate 0x1300 1.0 and B = tonic 0x1301 1.0, no toadstool 0x1019 in entries 0-2, every spawner drop is a crate; a crate swung at P2 breaks into a tonic (list B); the spawning points and opga.item.spawn / spawn_hazard run from the script', async () => {
  const p = [];
  const enter = 'versus:p1=0,p2=0,p1cpu=0,p2cpu=0,stage=0xC,items=1';
  const force = 'item:item-add:crate:p1:1.5@frames=300;pickup:p1@frames=320;release:p1:3@frames=360;ko:p2@frames=1200';
  const res = await forceRun('item-appear', force, { OPGA_TEST_STATUS_PROBE: '600', OPGA_TEST_ITEM_PROBE: '1100' }, 'item-add',
    { fixtures: ['item-appear', 'status-add'], prepare: writeItemAddModel, enter });
  forceCommon('item-appear', res, p);
  const out = res.output;
  const head = out.match(APPEAR_HEAD)?.groups;
  if (!head || head.stage !== 'vanilla:mrj_a' || head.index !== '0') p.push(`appear head: ${head ? JSON.stringify(head) : 'none'} (stage vanilla:mrj_a, index 0 expected)`);
  const lists = appearLists(out);
  for (const entry of [0, 1]) {
    const a = appearOf(lists, entry, 'A'), b = appearOf(lists, entry, 'B');
    if (a?.pairs !== '0x1300 1.00') p.push(`entry ${entry} A: ${a?.pairs ?? 'no line'} (0x1300 1.00 expected)`);
    if (b?.pairs !== '0x1301 1.00') p.push(`entry ${entry} B: ${b?.pairs ?? 'no line'} (0x1301 1.00 expected)`);
  }
  for (const l of lists) if (Number(l.entry) <= 2 && l.types.includes('0x1019')) p.push(`entry ${l.entry} ${l.list} still holds the toadstool: ${l.pairs}`);
  if (lists.length !== 12) p.push(`${lists.length} appear list lines (12 expected: entries 0-3, lists A-C)`);
  for (const [what, re] of [['crate into A', /^\[mods\] appear: item-add:crate 0x1300 into list A weight 1\.00 on every stage \(item-appear\)\r?$/m],
    ['tonic into B', /^\[mods\] appear: item-add:tonic 0x1301 into list B weight 1\.00 on every stage \(item-appear\)\r?$/m],
    ['toadstool out', /^\[mods\] appear: vanilla:toadstool 0x1019 out of every list on every stage \(appear\.toml of item-appear\)\r?$/m],
    ['training entry', /^\[mods\] appear: Training uses entry 0 \(item-appear\)\r?$/m],
    ['the table edit', /^\[item-probe\] appear: edit stage vanilla:mrj_a entry 0 A: [^\r\n]* -> 0x1300 1\.00\r?$/m]]) {
    if (!re.test(out)) p.push(`no line of the ${what}`);
  }
  const drops = spawnerDrops(out);
  if (!drops.length) p.push('no spawner drop line');
  for (const d of drops) if (d.type !== '0x1300' || d.r !== '1') p.push(`spawner drop ${d.type} at (${d.pos}) = ${d.r} (only crates 0x1300, created, expected)`);
  // The crate P1 swings at P2 breaks into its contents: the tonic, the only pair of list B (history ring B).
  const creates = probeLines(out, ITEM_CREATE);
  const crate = creates.find((c) => c.type === '0x1300' && c.at === 300);
  const gone = crate ? probeLines(out, ITEM_DESTROY).find((d) => d.obj === crate.obj && d.at > 360) : undefined;
  const contents = gone ? creates.filter((c) => c.at !== 'setup' && near(c.at, gone.at, 1) && c.type !== '0x1300' && c.type !== '0x101F' && c.type !== '0x1020') : [];
  if (!crate || !gone) p.push(`P1's crate: ${crate ? `${crate.obj}, no destroy after the release` : 'no create of 0x1300 at 300'}`);
  else if (!contents.length || contents.some((c) => c.type !== '0x1301')) p.push(`the crate's contents at ${gone.at}: ${contents.map((c) => c.type).join(', ') || 'none'} (the tonic 0x1301 expected)`);
  // The script: the points ran, the two spawn actions made objects.
  for (const [what, re] of [['item.appear', /^\[mod:item-appear\] appear: stage vanilla:mrj_a entry 0 list A: item-add:crate\r?$/m],
    ['item.drop_level', /^\[mod:item-appear\] drop level: battle type 1 setting 1 vanilla 0 -> 0 limit \d+\r?$/m],
    ['item.odds_blend', /^\[mod:item-appear\] odds blend: battle type 1 wait (?:45|90)\.0 blend 45\.0\r?$/m],
    ['item.spawned', /^\[mod:item-appear\] spawned: item-add:crate type 0x1300 point \d+ object 0x[0-9A-F]+\r?$/m],
    ['the spawn actions', /^\[mod:item-appear\] spawn actions: fire patch 0x[0-9A-F]+ tonic 0x[0-9A-F]+\r?$/m],
    ['item.contents', /^\[mod:item-appear\] contents: item-add:crate 0x1300 flags \d+ -> 0x1301\r?$/m],
    ['item.can_spawn', /^\[mod:item-appear\] can spawn: item-add:tonic 0x1301 list B\r?$/m]]) {
    if (!re.test(out)) p.push(`no script line of ${what}`);
  }
  const fire = creates.find((c) => c.type === '0x1107'), tonic = creates.find((c) => c.type === '0x1301' && c.at !== 'setup' && (!gone || c.at < gone.at - 1));
  if (!fire) p.push('no create of the fire patch 0x1107 (opga.item.spawn_hazard)');
  if (!tonic) p.push('no create of a tonic 0x1301 before the crate broke (opga.item.spawn)');
  console.log(`      ${head ? `table ${head.table} stage ${head.stage} entries ${head.entries} index ${head.index}` : 'no head'}; ` +
    `${lists.filter((l) => Number(l.entry) <= 1).map((l) => `${l.entry}${l.list} ${l.pairs}`).join('; ')}`);
  console.log(`      spawner drops: ${drops.map((d) => `${d.type}@p${d.point}`).join(' ') || 'none'}; crate ${crate?.obj} broke at ${gone?.at ?? '-'} into ${contents.map((c) => c.type).join(', ') || 'nothing'}; fire patch ${fire?.obj ?? '-'} tonic ${tonic?.obj ?? '-'}`);
  for (const m of out.matchAll(/^\[item-probe\] ((?:drop level|odds blend|can spawn|contents|spawn): [^\r\n]*)\r?$/gm)) console.log(`        ${m[1]}`);
  return [p, res];
});

gameTest('item-training: the training entry (Eden Rock, 0xC) with item-appear\'s [training] items = "entry0" drops from appear entry 0 (a crate); without a mod the game selects entry 2 (SetDropLevel; Eden Rock\'s table has 3 entries) and drops only types of its list A', async () => {
  const p = [];
  const run = async (name, fixture, fixtures) => {
    const enabled = fixture ? [fixture, ...fixtures] : [];
    const { userData, mods } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
    for (const more of fixtures) fs.cpSync(path.join(FIXTURES, more), mods, { recursive: true });
    if (fixture) writeItemAddModel(mods);
    writeDirectConfig(userData, enabled);
    const env = { OPGA_TEST_ENTER: 'training', OPGA_TEST_FORCE: 'ko:p2@frames=900', OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_STATUS_PROBE: '600', OPGA_TEST_ITEM_PROBE: '800' };
    const res = await runGameTwice(userData, { headless: true, until: TRAINING_KO, afterMs: 1500, pad: '', killMs: 150000, extraEnv: env });
    fs.writeFileSync(path.join(GAME_BASE, name, 'output.txt'), res.output);
    console.log(`      ${name}: ${res.seconds.toFixed(1)} s`);
    return res;
  };
  const mod = await run('item-training', 'item-add', ['item-appear', 'status-add']);
  const none = await run('item-training-none', null, []);
  for (const [label, res] of [['item-appear', mod], ['no mod', none]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: no forced KO of P2 at 900`);
  }
  const level = (out) => [...out.matchAll(DROP_LEVEL)].map((m) => ({ ...m.groups }));
  const lm = level(mod.output), ln = level(none.output);
  if (!lm.length || lm[0].type !== '0' || lm[0].entry !== '2' || lm[0].want !== '0') p.push(`item-appear drop level: ${JSON.stringify(lm[0])} (battle type 0, entry 2 -> 0 expected)`);
  if (!/^\[item-probe\] drop level: [^\r\n]*\(\[training\] items of item-appear\) \(index now 0\)/m.test(mod.output)) p.push('no "drop level: ... ([training] items of item-appear) (index now 0)" line');
  const dm = spawnerDrops(mod.output);
  if (!dm.length || dm.some((d) => d.type !== '0x1300')) p.push(`item-appear spawner drops: ${dm.map((d) => d.type).join(', ') || 'none'} (crates 0x1300, at least one, expected)`);
  const headNone = none.output.match(APPEAR_HEAD)?.groups;
  // Without a mod SetDropLevel selects entry 2 in Training (battle type 0): the drop-level line reads the index after it
  // (the anchor's head comes before the round start, index 0 from StageTable::Reset). Eden Rock's table has 3 entries,
  // so SetAppearIndex keeps 2, and every drop is a type of entry 2's list A.
  if (!ln.length || ln[0].type !== '0' || ln[0].entry !== '2') p.push(`no-mod drop level: ${JSON.stringify(ln[0])} (battle type 0, entry 2 expected)`);
  if (!headNone || headNone.entries !== '3') p.push(`no-mod appear head: ${JSON.stringify(headNone)} (3 entries expected)`);
  const dn = spawnerDrops(none.output);
  const listsNone = appearLists(none.output);
  const aNone = ln.length ? appearOf(listsNone, ln[0].entry, 'A') : undefined;
  if (!dn.length) p.push('no-mod: no spawner drop in Training');
  for (const d of dn) if (!aNone || !aNone.types.includes(d.type)) p.push(`no-mod drop ${d.type} is not in list A of entry ${ln[0]?.entry} (${aNone?.pairs ?? 'no line'})`);
  console.log(`      item-appear: ${lm.map((l) => `type ${l.type} entry ${l.entry} -> ${l.want}`).join('; ')}; drops ${dm.map((d) => d.type).join(' ') || 'none'}`);
  console.log(`      no mod: ${ln.map((l) => `type ${l.type} entry ${l.entry}`).join('; ')}; head ${headNone ? `entries ${headNone.entries} index ${headNone.index}` : 'none'}; ` +
    `entry 2 A ${appearOf(listsNone, 2, 'A')?.pairs ?? '-'}; drops ${dn.map((d) => `${d.type}@p${d.point}`).join(' ') || 'none'}`);
  mod.seconds += none.seconds;
  return [p, mod];
});

gameTest('item-appear-identity: item-types-identity\'s inputs (versus, both fighters idle, items at the default, 1500 frames on stage 0xA) with item-appear-none (an appear.toml with no rows) and without a mod: equal appear dumps, drop-level lines and setup create lines; every spawner drop a type of list A of entry 0 (drops are random between runs, so they are compared by kind, not by count)', async () => {
  const p = [];
  const enter = 'versus:p1=0,p2=0,p1cpu=0,p2cpu=0,stage=0xA';
  const probes = { OPGA_TEST_ITEM_PROBE: '1500' };
  const none = await forceRun('item-appear-identity-off', 'ko:p2@frames=1500', probes, null, { enter });
  const mod = await forceRun('item-appear-identity-on', 'ko:p2@frames=1500', probes, 'item-appear-none', { enter });
  for (const [label, res] of [['off', none], ['on', mod]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: no battle.end`);
    if (/^\[item-probe\] appear: edit /m.test(res.output)) p.push(`${label}: an appear table edit`);
  }
  const dump = (out) => [...out.matchAll(APPEAR_LIST)].map((m) => m[0].trim());
  const da = dump(none.output), db = dump(mod.output);
  if (da.length !== 12 || da.join('\n') !== db.join('\n')) p.push(`appear dumps differ or are incomplete (${da.length} / ${db.length} lines)`);
  const ha = none.output.match(APPEAR_HEAD)?.groups, hb = mod.output.match(APPEAR_HEAD)?.groups;
  if (!ha || !hb || ha.stage !== hb.stage || ha.entries !== hb.entries || ha.index !== hb.index) p.push(`appear heads ${JSON.stringify(ha)} / ${JSON.stringify(hb)}`);
  const levels = (out) => [...out.matchAll(DROP_LEVEL)].map((m) => m[0].trim());
  if (levels(none.output).join('\n') !== levels(mod.output).join('\n') || !levels(none.output).length) p.push('drop-level lines differ or are missing');
  const setup = (out) => [...out.matchAll(ITEM_CREATE)].map((m) => m.groups).filter((c) => c.at === 'setup').map((c) => `${c.type} ${c.cat} ${c.pos} row ${c.rowIndex ?? c.row}`);
  if (!setup(none.output).length || setup(none.output).join('\n') !== setup(mod.output).join('\n')) p.push('setup create lines differ or are missing');
  const listA = (out) => appearOf(appearLists(out), 0, 'A')?.types ?? [];
  for (const [label, res] of [['off', none], ['on', mod]]) {
    const drops = spawnerDrops(res.output);
    if (!drops.length) p.push(`${label}: no spawner drop`);
    for (const d of drops) if (!listA(res.output).includes(d.type)) p.push(`${label}: spawner drop ${d.type} not in entry 0 list A (${listA(res.output).join(' ')})`);
  }
  console.log(`      dumps equal: ${da.join('\n') === db.join('\n')} (${da.length} lines); drops off ${spawnerDrops(none.output).map((d) => d.type).join(' ')}; on ${spawnerDrops(mod.output).map((d) => d.type).join(' ')}`);
  none.seconds += mod.seconds;
  return [p, none];
});

// ---- phase 9 step 16: the support lists of the character select and the chart's support row (mods/support_pages.h) ----
// docs/mod-system-phase9.md step 16, P215 / P223. Fixtures support-add (hotpearl 0x40, visible, open, icon.png) and
// support-names (support-names:far with id 0x50 from a given ids.toml, the only own support of the visible fighter
// support-names:zoro); the icons are solid white 128 x 24 PNGs written here (the select tints a name: 7F,60,00 off the
// cursor, 7F,00,00 on it).
//   - support-select-list (windowed, three runs and one without the fixture): fighter_select, A on Luffy, A (costume 1P),
//     DOWN onto "All Support", A (the list opens on its page 0), Z: runtime list 1, page 1 (Gun Type: Pearl's type) with
//     hotpearl on line 0 drawn from its icon (a solid red block: the cursor's line); without the fixture Z does nothing.
//   - support-select-pick (headless): the same presses, A on hotpearl: the settings block's support 0x40, the CPU's
//     picks, the stage select's A; in the battle support:p1 calls it: create type 0x203F.
//   - chart-support-icon (headless): versus:p1=0,p1support=support-add:hotpearl, the pause menu's Command Chart: the
//     support row's lookup of group 0xB index 0xBC is answered from support.icon (the provider's line).
//   - support-names (windowed, P223): Z, UP x2 onto cell 0 (support-names:zoro), A, A (costume): the own list's row 0 is
//     support-names:far (0x50); its name sprite gets index 0x85 + 0x1D (Pearl's) and draws the icon, not cell 0's
//     magenta face (index 0xD5); the face of cell 0 stays magenta; three runs. P245: row 0 is the cursor's line, whose
//     tint 7F,00,00 turns both the white icon and the magenta face into a solid red block, so the pixel half tests the
//     block's shape: the icon fitted to the base's name picture is a thin bar, the face a square (redBlob).
const SUPPORT_SELECT_PAD = '+5.5:A:0.15;+6.5:A:0.15;+7.3:DOWN:0.1;+7.8:A:0.15;+9.5:Z:0.1';
const SUPPORT_SELECT_TIMES = [9.2, 11.2];
const SUPPORT_PICK_PAD = `${SUPPORT_SELECT_PAD};+11:A:0.15;+12.2:A:0.15;+13.2:A:0.15;+14.2:A:0.15;+15.2:A:0.15;+18:A:0.15;+19:A:0.15`;
const SUPPORT_LIST_LINE = /^\[mods\] support pages: P1 list (\d+) of (\d+): page (\d+);(.*)$/m;
const WHITE_ICON = [255, 255, 255, 255];
// The middle of line 0's name in the side-0 All Support list (the name is drawn at x 0.025, y 0.35 of the picture,
// KSSupportList::Init; measured on the captures, which hold the window: the icon fills 92 % of the box, the vanilla
// "????" 8 %).
const SUPPORT_LINE0_BOX = [0.045, 0.35, 0.125, 0.39];
function writeSupportIcons(mods) {
  const add = path.join(mods, 'support-add', 'content', 'supports', 'hotpearl');
  if (fs.existsSync(add)) fs.writeFileSync(path.join(add, 'icon.png'), solidPng(128, 24, WHITE_ICON));
  const far = path.join(mods, 'support-names', 'content', 'supports', 'far');
  if (fs.existsSync(far)) {
    fs.writeFileSync(path.join(far, 'icon.png'), solidPng(128, 24, WHITE_ICON));
    const face = path.join(mods, 'support-names', 'content', 'characters', 'zoro', 'menu');
    fs.mkdirSync(face, { recursive: true });
    fs.writeFileSync(path.join(face, 'face.png'), solidPng(40, 47, [255, 0, 255, 255]));
  }
}
function supportPagesRoot(name, fixture) {
  const root = makeGameRoot(name, fixture, fixture ? [fixture] : [], { skipLogos: true, skipMovie: true });
  if (fixture === 'support-add') writeSupportAdd(root.mods);
  writeSupportIcons(root.mods);
  if (fixture === 'support-names') {
    fs.mkdirSync(path.join(root.userData, 'USA', 'ModSaves'), { recursive: true });
    fs.writeFileSync(path.join(root.userData, ID_MAP), '[format]\nversion = 1\n\n[support]\n"support-names:far" = 0x50\n');
  }
  writeDirectConfig(root.userData, fixture ? [fixture] : []);
  return root;
}
// Red pixels of a tinted solid name (the cursor's line: 7F,00,00 modulates white to red).
const redCount = (file, box) => boxCount(file, box, (r, g, b) => r >= 170 && g <= 70 && b <= 70);
const orangeCount = (file, box) => boxCount(file, box, (r, g, b) => r >= 170 && g >= 110 && g <= 220 && b <= 70);

gameTest('support-select-list: in the All Support list Z opens runtime list 1 of support-add (page 1, Gun Type: hotpearl on line 0, drawn from its icon), the same on three runs; without the fixture Z does nothing', async () => {
  const p = [];
  const root = supportPagesRoot('support-select-list', 'support-add');
  const options = (prefix) => ({ headless: false, until: DIRECT_SELECT, shots: { prefix, times: SUPPORT_SELECT_TIMES }, pad: SUPPORT_SELECT_PAD,
    killMs: 90000, extraEnv: { OPGA_TEST_ENTER: 'fighter_select' } });
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runGameTwice(root.userData, options(`supportlist_${i}_`)));
  const bare = supportPagesRoot('support-select-list-off', null);
  const off = await runGameTwice(bare.userData, options('supportlist_off_'));
  const shot = (res, prefix, t) => res.captured.find((f) => f.endsWith(`${prefix}${t}.png`));
  for (const [label, res] of [...runs.map((r, i) => [`run ${i + 1}`, r]), ['no mod', off]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the character select was not entered`);
  }
  for (const [i, r] of runs.entries()) {
    const out = r.output;
    const list = out.match(SUPPORT_LIST_LINE);
    console.log(`      run ${i + 1}: ${out.match(/^\[mods\] support pages: P1 Z: .*$/m)?.[0] ?? 'no Z line'}; ${list?.[0] ?? 'no list line'}`);
    if (!list || list[1] !== '1' || list[3] !== '1' || !/^ 1:0x40\/1$/.test(list[4])) p.push(`run ${i + 1}: runtime list line ${list?.[0] ?? 'missing'} (list 1, page 1, " 1:0x40/1" expected)`);
    if (!/^\[mods\] support pages: support-add:hotpearl: icon .*icon\.png 128 x 24 drawn \d+ x \d+ as the select name/m.test(out)) p.push(`run ${i + 1}: no "icon ... drawn ... as the select name" line`);
  }
  if (!/^\[mods\] support pages: 1 visible extended support\(s\) on the All Support list's runtime lists \(Z\): support-add:hotpearl 0x40 \(icon icon\.png\)$/m.test(runs[0].output)) p.push('no boot line of the support pages');
  if (/\[mods\] support pages:/.test(off.output)) p.push('no mod: a support pages line');
  const files = runs.map((r, i) => SUPPORT_SELECT_TIMES.map((t) => shot(r, `supportlist_${i}_`, t)));
  const offFiles = SUPPORT_SELECT_TIMES.map((t) => shot(off, 'supportlist_off_', t));
  if (files.flat().some((x) => !x) || offFiles.some((x) => !x)) p.push('a capture is missing');
  else {
    const offRed = redCount(offFiles[1], SUPPORT_LINE0_BOX);
    for (const [i, f] of files.entries()) {
      const before = redCount(f[0], SUPPORT_LINE0_BOX), after = redCount(f[1], SUPPORT_LINE0_BOX);
      console.log(`      run ${i + 1}: line 0 red pixels ${before.n} of ${before.all} before Z, ${after.n} after (no mod after Z ${offRed.n}); vanilla list before Z vs no mod ${boxDifference(f[0], offFiles[0], SUPPORT_LINE0_BOX)?.toFixed(1)}`);
      if (after.n < after.all * 0.7 || offRed.n > after.all * 0.3) p.push(`run ${i + 1}: line 0 is not the icon's red block after Z (${after.n} of ${after.all}; no mod ${offRed.n})`);
      const d = boxDifference(f[0], offFiles[0], SUPPORT_LINE0_BOX);
      if (d === null || d > 12) p.push(`run ${i + 1}: the vanilla list before Z differs from the no-mod list at line 0 by ${d?.toFixed(1)}`);
    }
    const between = [1, 2].map((k) => boxDifference(files[0][1], files[k][1], SUPPORT_LINE0_BOX));
    console.log(`      after Z, run 1 vs runs 2 / 3 at line 0: ${between.map((d) => d?.toFixed(1)).join(' / ')}`);
    if (between.some((d) => d === null || d > 10)) p.push('the runs disagree at line 0 after Z');
  }
  return [p, { ...runs[0], seconds: [...runs, off].reduce((t, r) => t + r.seconds, 0) }];
});

gameTest('support-select-pick: A on hotpearl on runtime list 1 picks support 0x40 for P1; the battle calls it (support:p1): the object of type 0x203F', async () => {
  const p = [];
  const { userData } = supportPagesRoot('support-select-pick', 'support-add');
  const env = { OPGA_TEST_ENTER: 'fighter_select', OPGA_TEST_FORCE: 'support:p1@frames=60;ko:p2@frames=300', OPGA_TEST_BATTLE_PROBE: '1',
    OPGA_TEST_ITEM_PROBE: '120' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1000, pad: SUPPORT_PICK_PAD, killMs: 150000, extraEnv: env });
  gameCommon(res, p);
  const out = res.output;
  const pick = out.match(/^\[mods\] support pages: P1 picks support-add:hotpearl \(0x40\) on runtime list 1$/m);
  const a = out.match(/^\[mods\] support pages: P1 A on page (\d+) line (\d+) \((0x[0-9A-F]+)[^)]*\)$/m);
  const spawn = out.match(/^\[test-entry\] force: support:p1 P1 [^\n]*SpawnSupportActor\(0x[0-9A-F]+, 0\): support (0x[0-9A-F]+) handle (0x[0-9A-F]+);/m);
  const created = [...out.matchAll(/^\[item-probe\] create: type (0x20[0-9A-F]{2}) category (0x[0-9A-F]+) [^\n]* at (\d+)$/gm)].map((m) => `${m[1]}@${m[3]}`);
  console.log(`      ${out.match(SUPPORT_LIST_LINE)?.[0] ?? 'no list line'}; ${a?.[0] ?? 'no A line'}; ${pick?.[0] ?? 'no pick line'}`);
  console.log(`      force ${spawn ? `support ${spawn[1]} handle ${spawn[2]}` : 'none'}; support objects ${created.join(', ') || 'none'}; ${res.seconds.toFixed(1)} s`);
  if (!a || a[1] !== '1' || a[2] !== '0' || a[3] !== '0x40') p.push(`A line ${a?.[0] ?? 'missing'} (page 1 line 0, 0x40 expected)`);
  if (!pick) p.push('no "P1 picks support-add:hotpearl (0x40) on runtime list 1" line');
  if (!spawn || spawn[1] !== '0x40' || spawn[2] === '0x0') p.push(`the force called ${spawn ? `support ${spawn[1]} handle ${spawn[2]}` : 'nothing'} (support 0x40 with a handle expected)`);
  if (created[0] !== '0x203F@60') p.push(`support objects ${created.join(', ') || 'none'} (the first of type 0x203F at 60 expected)`);
  if (!/^\[mods\] oga2\.apf:\/support\/s40\.pac from support-add$/m.test(out)) p.push('support/s40.pac was not read');
  if (!res.seen) p.push('no battle.end (ko:p2@frames=300)');
  return [p, res];
});

gameTest('chart-support-icon: the Command Chart of P1 with support-add:hotpearl draws its support row from support.icon (group 0xB index 0xBC answered with icon.png)', async () => {
  const p = [];
  const { userData } = supportPagesRoot('chart-support-icon', 'support-add');
  const answer = /^\[mods\] support\.icon: P1 support-add:hotpearl \(0x40\): (.*) \(chart row, group 0xB index 0xBC from 0x80162A50; record (0x[0-9A-F]+)\)$/m;
  const res = await runGameTwice(userData, { headless: true, until: answer, afterMs: 1500, pad: DIRECT_CHART_PAD, killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: 'versus:p1=0,p1support=support-add:hotpearl,p2=1,p2cpu=0,stage=0xA' } });
  gameCommon(res, p);
  const out = res.output;
  const m = out.match(answer);
  console.log(`      ${m?.[0] ?? 'no support.icon line'}; ${out.match(/^\[mods\] support pages: support-add:hotpearl: icon .* as the chart name .*$/m)?.[0] ?? 'no chart record line'}; ${res.seconds.toFixed(1)} s`);
  if (!/^\[test-entry\] p1support support-add:hotpearl = 0x40$/m.test(out)) p.push('no "[test-entry] p1support support-add:hotpearl = 0x40" line');
  if (!m) p.push('no support.icon answer line for the chart row');
  else {
    if (!/icon\.png$/.test(m[1])) p.push(`the answer is ${m[1]} (the content's icon.png expected)`);
    if (m[2] === '0x0') p.push('the answer has no record');
  }
  if (!/^\[mods\] support pages: support-add:hotpearl: icon .*icon\.png 128 x 24 drawn \d+ x \d+ as the chart name/m.test(out)) p.push('no "icon ... drawn ... as the chart name" line');
  return [p, res];
});

// Z, UP x2 onto cell 0 (support-names:zoro), A, A (costume 0), the own list opens; captures 1.2 s after it.
const SUPPORT_NAMES_PAD = '+4.5:Z:0.1;+5.2:UP:0.1;+5.6:UP:0.1;+6.2:A:0.15;+8.5:A:0.15';
const SUPPORT_NAMES_TIMES = [7.5, 10.5];
// The middle of the own list's row 0 name (measured: the icon fills 98 %) and the middle of cell 0's face.
const SUPPORT_OWN_ROW0_BOX = [0.05, 0.49, 0.13, 0.535];
const SUPPORT_NAMES_FACE_BOX = [0.345, 0.17, 0.40, 0.24];
// P245: the window the red block of row 0 is followed in (the own list is drawn tilted; the block's lower edge is
// covered by the cannon in both builds), and the shape bounds: measured on 1296 x 999 captures (the long / short axes
// of the block from its second moments), the icon bar 127 x 56 px (aspect 2.28, short axis 0.056 of the picture's
// height), the square face 0xD5 of the P223 defect 119 x 98 px (aspect 1.21, short axis 0.098).
const SUPPORT_OWN_BLOB_WINDOW = [0, 0.35, 0.35, 0.65];
const SUPPORT_BAR_ASPECT = 1.8, SUPPORT_BAR_SHORT = 0.075;
// The largest 4-connected block of solid red pixels (the cursor's tint of a solid picture: R >= 230, G and B <= 30)
// that has a pixel in `seedBox`, followed within `window` (fractions of the picture): its pixel count and its long /
// short axes (those of a solid rectangle with the block's second moments: length = sqrt(12 variance)), so a tilted bar
// and a tilted square tell apart without knowing the angle.
function redBlob(file, seedBox, window) {
  const { width, height, channels, pixels } = readPng(file);
  const [wx0, wy0, wx1, wy1] = window, [sx0, sy0, sx1, sy1] = seedBox;
  const X0 = Math.floor(width * wx0), X1 = Math.ceil(width * wx1), Y0 = Math.floor(height * wy0), Y1 = Math.ceil(height * wy1);
  const red = (k) => pixels[k * channels] >= 230 && pixels[k * channels + 1] <= 30 && pixels[k * channels + 2] <= 30;
  const seen = new Uint8Array(width * height);
  let best = { n: 0, long: 0, short: 0, height };
  for (let sy = Math.floor(height * sy0); sy < Math.ceil(height * sy1); sy++) for (let sx = Math.floor(width * sx0); sx < Math.ceil(width * sx1); sx++) {
    const seed = sy * width + sx;
    if (seen[seed] || !red(seed)) continue;
    seen[seed] = 1;
    const stack = [seed];
    let n = 0, mx = 0, my = 0, mxx = 0, myy = 0, mxy = 0;
    while (stack.length) {
      const k = stack.pop(), x = k % width, y = (k - x) / width;
      n++; mx += x; my += y; mxx += x * x; myy += y * y; mxy += x * y;
      for (const [nx, ny] of [[x + 1, y], [x - 1, y], [x, y + 1], [x, y - 1]]) {
        if (nx < X0 || ny < Y0 || nx >= X1 || ny >= Y1) continue;
        const nk = ny * width + nx;
        if (!seen[nk] && red(nk)) { seen[nk] = 1; stack.push(nk); }
      }
    }
    if (n <= best.n) continue;
    mx /= n; my /= n;
    const vx = mxx / n - mx * mx, vy = myy / n - my * my, cxy = mxy / n - mx * my;
    const mid = (vx + vy) / 2, spread = Math.sqrt(((vx - vy) / 2) ** 2 + cxy * cxy);
    best = { n, long: Math.sqrt(12 * (mid + spread)), short: Math.sqrt(12 * Math.max(mid - spread, 0)), height };
  }
  return best;
}
gameTest('support-names: support-names:far (id 0x50) in the own support list of support-names:zoro draws its icon, not the runtime page\'s face 0xD5 (P223); the face of cell 0 stays magenta; three runs', async () => {
  const p = [];
  const root = supportPagesRoot('support-names', 'support-names');
  const options = (prefix) => ({ headless: false, until: DIRECT_SELECT, shots: { prefix, times: SUPPORT_NAMES_TIMES }, pad: SUPPORT_NAMES_PAD,
    killMs: 90000, extraEnv: { OPGA_TEST_ENTER: 'fighter_select' } });
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runGameTwice(root.userData, options(`supportnames_${i}_`)));
  const shot = (res, prefix, t) => res.captured.find((f) => f.endsWith(`${prefix}${t}.png`));
  for (const [i, r] of runs.entries()) {
    gameCommon(r, p);
    const out = r.output;
    const row = out.match(/^\[mods\] support pages: P1 own list row 0: support-names:far \(0x50\) as vanilla:prl's pictures \(name (0x[0-9A-F]+) -> (0x[0-9A-F]+), portrait 0x50 -> 0x1D\)$/m);
    console.log(`      run ${i + 1}: ${row?.[0] ?? 'no own list line'}; ${out.match(/^\[mods\] registry support 0x50 = support-names:far.*$/m)?.[0] ?? out.match(/registry support .*support-names:far.*$/m)?.[0] ?? 'no registry line'}`);
    if (!row || row[1] !== '0xD5' || row[2] !== '0xA2') p.push(`run ${i + 1}: own list line ${row?.[0] ?? 'missing'} (name 0xD5 -> 0xA2 expected)`);
    if (!/^\[mods\] support pages: the name sprite 0x[0-9A-F]+ of support-names:far draws its icon/m.test(out)) p.push(`run ${i + 1}: the keyed name sprite did not draw the icon`);
    if (!/chara pages: A on cell 0 \(0x[0-9A-F]+\) of page 1/.test(out)) p.push(`run ${i + 1}: no A on cell 0 of the runtime page`);
  }
  const files = runs.map((r, i) => SUPPORT_NAMES_TIMES.map((t) => shot(r, `supportnames_${i}_`, t)));
  if (files.flat().some((x) => !x)) p.push('a capture is missing');
  else {
    const magenta = (r, g, b) => r >= 170 && b >= 170 && g <= 80;
    for (const [i, [grid, own]] of files.entries()) {
      const red = redCount(own, SUPPORT_OWN_ROW0_BOX), pink = boxCount(own, SUPPORT_OWN_ROW0_BOX, magenta);
      const faceBefore = boxCount(grid, SUPPORT_NAMES_FACE_BOX, magenta), faceAfter = boxCount(own, SUPPORT_NAMES_FACE_BOX, magenta);
      const faceDiff = boxDifference(grid, own, SUPPORT_NAMES_FACE_BOX);
      const blob = redBlob(own, SUPPORT_OWN_ROW0_BOX, SUPPORT_OWN_BLOB_WINDOW);
      const aspect = blob.short > 0 ? blob.long / blob.short : 0;
      console.log(`      run ${i + 1}: own list row 0 red ${red.n} / magenta ${pink.n} of ${red.all}; its red block ${blob.n} px, ${blob.long.toFixed(1)} x ${blob.short.toFixed(1)} (aspect ${aspect.toFixed(2)}, short axis ${(blob.short / blob.height).toFixed(3)} of the height); cell 0 magenta ${faceBefore.n} before the list, ${faceAfter.n} with it (of ${faceAfter.all}), difference ${faceDiff?.toFixed(1)}`);
      if (red.n < red.all * 0.7) p.push(`run ${i + 1}: the own list's row 0 is not the icon's red block (${red.n} of ${red.all})`);
      if (pink.n > red.all * 0.02) p.push(`run ${i + 1}: the own list's row 0 shows the magenta face (${pink.n} pixels)`);
      if (aspect < SUPPORT_BAR_ASPECT || blob.short > blob.height * SUPPORT_BAR_SHORT) {
        p.push(`run ${i + 1}: the own list's row 0 red block is not the icon's thin bar (${blob.long.toFixed(1)} x ${blob.short.toFixed(1)} px, aspect ${aspect.toFixed(2)} < ${SUPPORT_BAR_ASPECT} or short axis ${(blob.short / blob.height).toFixed(3)} > ${SUPPORT_BAR_SHORT} of the height: a square, the face 0xD5)`);
      }
      if (faceAfter.n < faceAfter.all * 0.9 || faceDiff === null || faceDiff > 5) p.push(`run ${i + 1}: cell 0's face changed with the own list (${faceAfter.n} of ${faceAfter.all} magenta, difference ${faceDiff?.toFixed(1)})`);
    }
  }
  return [p, { ...runs[0], seconds: runs.reduce((t, r) => t + r.seconds, 0) }];
});

// P239: a can_guard veto does not stop a real grab. CheckCommand(0x30) (the B command, the grab entry 802E8BE8) is never
// asked; a CheckCommand(0x25) the game runs as 0x30 still starts GuardMain (Ghidra), so it stays vetoed. The run:
// effect-add:haste on P1 (effect-script denies guarding while it is on), the guard held (E) first, then P1 walks to the idle P2 and presses B: the guard is refused (denied lines, no GuardMain), the grab is
// granted ("grab: P1 granted") and P2 takes the grab's damage from P1 (battle probe), the only fighter who attacks.
const GRAB_LINE = /^\[status-probe\] grab: (?<who>P\d) granted \(command 0x30\) at (?<at>\d+)$/gm;
// P252: frame-keyed inputs (P247) on Eden Rock day (0xC); there P1 starts at x -3 and P2 at +3, and D still walks P1 to P2. Before:
// x 3.0, P2 at -3.0 at the start.
const GRAB_GUARD_INPUT = '+120f:KEY_E:90f;+228f:KEY_D:60f';
const GRAB_PAD = '+306f:B:6f;+336f:B:6f;+366f:B:6f;+396f:B:6f';

gameTest('effect-filters-grab: with effect-add and effect-script, effect-add:haste on P1 (versus:p1=0,p2=0,p2cpu=0,stage=0xA): the guard held is refused by item_effect.can_guard, then P1 walks to the idle P2 and presses B: CheckCommand(0x30) is granted and P2 takes the grab\'s damage while the veto stays on (P239)', async () => {
  const p = [];
  const force = 'item_effect:effect-add:haste:p1:900@frames=60;ko:p2@frames=700';
  const res = await filterRun('effect-filters-grab', force, ['effect-add', 'effect-script'], ['effect-add', 'effect-script'],
    { enter: 'versus:p1=0,p2=0,p2cpu=0,stage=0xC', input: GRAB_GUARD_INPUT, pad: GRAB_PAD, probes: { OPGA_TEST_FIGHTER_PROBE: BEHAVIOUR_FRAMES } });
  forceCommon('effect-filters-grab', res, p);
  const denied = filterLines(res.output, DENY_LINE).filter((d) => d.who === 'P1');
  const guards = filterLines(res.output, GUARD_LINE).filter((g) => g.who === 'P1' && g.at > 61 && g.at < 700);
  const grabs = filterLines(res.output, GRAB_LINE).filter((g) => g.who === 'P1' && g.at > 61 && g.at < 700);
  const damage = probeDamage(res.output);
  const pos = fighterPositions(res.output);
  if (!denied.length) p.push('no "can_guard: P1 denied" line with the guard held while effect-add:haste was on');
  if (guards.length) p.push(`P1 entered GuardMain at ${guards.map((g) => g.at).join(', ')} while can_guard denied it`);
  if (!grabs.length) p.push('no "grab: P1 granted (command 0x30)" line after the B presses: the grab was not granted');
  if (denied.length && grabs.length && !(grabs[0].at > denied[0].at)) p.push(`the grab (${grabs[0].at}) came before the denial (${denied[0].at})`);
  // Damage comes as a negative amount; the ko force's last call takes the rest (hp_taken = max).
  const p2hits = damage.filter((d) => d.player === 2 && d.applied < 0 && d.taken < d.max);
  if (!p2hits.length) p.push('P2 took no damage before the ko: the grab did not land');
  if (grabs.length && p2hits.length && !pos.size) p.push('no fighter positions');
  console.log(`      denied ${denied.map((d) => `${d.where}@${d.at}`).join(' ') || '-'}; GuardMain ${guards.length}; grab granted ${grabs.map((g) => g.at).join(' ') || '-'}; P2 damage ${p2hits.map((d) => -d.applied).join(' ') || '-'}`);
  const shown = [...pos.keys()].filter((f) => f % 50 === 0).map((f) => `${f}: P1 ${round3(pos.get(f).p1[0])}/${round3(pos.get(f).p1[2])} P2 ${round3(pos.get(f).p2[0])}/${round3(pos.get(f).p2[2])}`);
  console.log(`      positions ${shown.join('; ')}`);
  return [p, res];
});

// ---- phase 6 step 6: select.characters on the vanilla page (fixture chara-select-list) ----

// ---- phase 9 step 13: the look of statuses and item effects (docs/mod-system-phase9.md L5, step 13; fixture status-look) ----
//   - status-look-lines (headless, versus:p1=0,p2=1,p2cpu=0,stage=0xA, status probe): status:status-look:glow:p2,
//     status:status-look:shell:p1 and item_effect:status-look:shine:p1 at fight frame 30: P2's glow turns its tint on
//     over the game's mode 0 (FadeFighterTint, fade 30), makes the poison particle 100/0x19 on part 0x10 and the frozen
//     shell's model 0xD on parts 0x10 and 0x11, plays its start cue (status-look:glint, sound.play) and at its end (300 frames,
//     the force's default) gives
//     the tint back to the game (P212: a written status mode, the stage light sent on the next frame with fade 30); P1's shell makes the mod model 4 (mod_e_04.gmf, added to battle/battle.pac) on part 0x12
//     and plays the end cue; P1's shine (an item effect) makes particle 0x65/0x2F.
//   - status-look (windowed, three runs and one without the force, stage 0xA, P2 Zolo idle): a capture 1.5 s after the
//     glow was set: Zolo's box (P2_BOX) has blue pixels and a mean b - r 10 above the run without it, on the three runs
//     (which agree). P212: a fifth run with a 60-frame glow: the P2 box at 2.5, 3.5, 5 and 7 s within a small margin of the
//     run without the force (captured then too), no blue, and the stage light sent with fade 30.
//   - status-look-fade (headless, P212): two level 4 CPUs, the glow set 25 times on each fighter for 45 frames: every end
//     of the tint is followed by the game's send with UpdateTint's own frame count (FadeFighterTint's frames left).
//   - status-look-identity (windowed): hit:1:p2 (burning) at fight frame 30 with status-look loaded and without a mod:
//     captures at 1.5, 2 and 2.5 s, the P2 box's mean b - r equal within a small margin (the flicker of modes 3 / 4
//     may be on either colour in a capture), and no tint / look line.
const LOOK_ENTER = 'versus:p1=0,p2=1,p2cpu=0,stage=0xA';
// Zolo (P2) idle at his start on stage 0xA, in the window capture (title bar included).
const P2_BOX = [0.74, 0.46, 0.88, 0.70];
function writeStatusLookAssets(mods) {
  const dir = path.join(mods, 'status-look');
  fs.writeFileSync(path.join(dir, 'content', 'sounds', 'glint.wav'), soundWav(22050, 1, 0.5, (t) =>
    Math.exp(-6 * t) * (0.5 * Math.sin(2 * Math.PI * 1568 * t) + 0.2 * Math.sin(2 * Math.PI * 2349 * t))));
  const apf = path.join(ROOT, 'data', 'extract', 'files', 'oga2.apf');
  const pack = fsm.readApfFile(apf, 'battle/battle.pac');
  const entry = pack && fsm.pacEntries(pack).find((e) => e.name === 'com_e_ice.gmf');
  if (!entry) throw new Error('no com_e_ice.gmf in battle/battle.pac of the disc');
  fs.mkdirSync(path.join(dir, 'models'), { recursive: true });
  fs.writeFileSync(path.join(dir, 'models', 'shell.gmf'), fsm.entryData(pack, entry));
}
function lookRoot(name, enabled) {
  const root = makeGameRoot(name, 'status-look', enabled, { skipLogos: true, skipMovie: true });
  writeStatusLookAssets(root.mods);
  writeDirectConfig(root.userData, enabled);
  return root;
}
// The mean of b - r over a box of a capture, and the blue pixels (b > r + 40 and b > g + 10).
function boxBlue(file, [fx0, fy0, fx1, fy1]) {
  const { width, height, channels, pixels } = readPng(file);
  const x0 = Math.floor(width * fx0), x1 = Math.ceil(width * fx1), y0 = Math.floor(height * fy0), y1 = Math.ceil(height * fy1);
  let sum = 0, count = 0;
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const i = (y * width + x) * channels, r = pixels[i], g = pixels[i + 1], b = pixels[i + 2];
      sum += b - r;
      if (b > r + 40 && b > g + 10) count++;
    }
  }
  return { blue: sum / ((x1 - x0) * (y1 - y0)), count, size: (x1 - x0) * (y1 - y0), width };
}

test('status-look-report (phase 9 step 13): the looks of status-look in the "Statuses and items" rows, the mod model takes common model 4; status-look-bad: one error per refused look part', () => {
  const p = [];
  const enabled = ['status-look', 'status-look-bad'];
  const { userData, mods } = makeRoot('status-look-report', ['status-look'], enabled);
  writeStatusLookAssets(mods);
  const res = run(userData);
  common(res, 0, p);
  for (const id of enabled) expectRow(res.report, id, 'on', p);
  for (const [sid, row] of [
    ['status-look:glow', '| `status-look:glow` | `status` | `0x20` | `0x20` | - | duration 600 (step 4); look tint (80, 140, 255) fade 30 priority order particle 0x64/0x19 on part 0x10 model 0x0D com_e_ice on parts 0x10 0x11 (step 13); sound start glint (step 13) | added | `status-look` |'],
    ['status-look:shell', '| `status-look:shell` | `status` | `0x21` | `0x21` | - | duration 300 (step 4); look model 0x04 = models/shell.gmf on parts 0x12 (step 13); sound end glint (step 13) | added | `status-look` |'],
    ['status-look:shine', '| `status-look:shine` | `item_effect` | `0x10` | - | - | duration 300 (step 5); look particle 0x65/0x2F on part 0x10 (step 13) | added | `status-look` |'],
  ]) {
    const got = statusItemRow(res.report, sid);
    if (got !== row) p.push(`row of ${sid}: ${got ?? 'missing'}`);
  }
  const mod = 'status-look-bad';
  const refusals = [
    'look.particles bank must be a vanilla bank: 100 (0x64), 0x65, 0x66 (the fighter\'s own), 0x6A-0x6D (stage and items), 0x6E or 0x6F (mod particle files are not built, L5; skipped)',
    'look.model must be a common model of battle.pac ("vanilla:nothing" is none) (ignored)',
    'look file models/missing.gmf of status-look-bad:nofile is not in the mod folder (ignored)',
    'look.tint needs colour = [r, g, b] (ignored)',
    'look.tint.priority must be none, order, burning, burst or flash (ignored)',
  ];
  for (const part of refusals) if (!reportLine(res.report, 'error', mod, part)) p.push(`no error "${part}"`);
  const lines = res.report.split('\n');
  const badLines = lines.filter((l) => /^- \*\*(error|warning)\*\* `status-look-bad`: /.test(l));
  if (badLines.length !== refusals.length) p.push(`status-look-bad has ${badLines.length} error / warning line(s), not ${refusals.length}: ${badLines.join(' / ')}`);
  const others = lines.filter((l) => /^- \*\*(error|warning)\*\* /.test(l) && !l.includes('`status-look-bad`'));
  if (others.length) p.push(`errors or warnings of status-look: ${others.join(' / ')}`);
  const badprio = statusItemRow(res.report, 'status-look-bad:badprio');
  if (!badprio?.includes('look tint (1, 2, 3) fade 30 priority order (step 13)')) p.push(`row of status-look-bad:badprio: ${badprio ?? 'missing'} (the tint kept with priority order)`);
  for (const sid of ['status-look-bad:badbank', 'status-look-bad:badmodel', 'status-look-bad:nofile', 'status-look-bad:notint']) {
    const row = statusItemRow(res.report, sid);
    if (!row || row.split(' | ')[5]?.includes('look')) p.push(`row of ${sid}: ${row ?? 'missing'} (no look expected)`);
  }
  const plan = res.output.match(/^\[mods\] status look: .*$/m)?.[0];
  if (!plan?.includes('; model 0x4 mod_e_04.gmf from status-look')) p.push(`no "[mods] status look: ... model 0x4 mod_e_04.gmf from status-look" line (${plan ?? 'none'})`);
  return [p, res];
});

gameTest('status-look-lines: status:status-look:glow:p2, status:status-look:shell:p1, item_effect:status-look:shine:p1 at fight frame 30 (versus:p1=0,p2=1,p2cpu=0,stage=0xA): the glow tint over the game\'s mode 0 and back, its particle and two ice models, its start cue through sound.play; the mod model 4 on P1\'s head and the end cue; the item effect\'s particle', async () => {
  const p = [];
  const name = 'status-look-lines';
  const { userData } = lookRoot(name, ['status-look']);
  const env = { OPGA_TEST_ENTER: LOOK_ENTER, OPGA_TEST_FORCE: 'status:status-look:glow:p2@frames=30;status:status-look:shell:p1@frames=30;item_effect:status-look:shine:p1@frames=30;ko:p2@frames=800',
    OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_STATUS_PROBE: '200' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 150000, extraEnv: env });
  fs.writeFileSync(path.join(GAME_BASE, name, 'output.txt'), res.output);
  forceCommon(name, res, p);
  const out = res.output;
  const line = (re) => { const m = out.match(re); return m ? { ...m.groups, at: Number(m.groups.at) } : null; };
  const near = (a, b, d = 2) => a !== undefined && b !== undefined && Math.abs(a - b) <= d;
  if (!/^\[mods\] status look: model 0x4 mod_e_04\.gmf added to battle\/battle\.pac for status-look:shell$/m.test(out)) p.push('no "status look: model 0x4 mod_e_04.gmf added to battle/battle.pac" line');
  const on = line(/^\[status-probe\] look: P2 status-look:glow on \(1 particle\(s\), 2 model\(s\)\) at (?<at>\d+)$/m);
  if (!on || !near(on.at, 31)) p.push(`P2 glow on: ${on ? `at ${on.at}` : 'no line'} (at 31 expected)`);
  for (const [re, what] of [
    [/^\[status-probe\] look: P2 status-look:glow particle 0x64\/0x19 on part 0x10 created at (?<at>\d+)$/m, 'P2 glow particle 0x64/0x19 created'],
    [/^\[status-probe\] look: P2 status-look:glow model 0xD on part 0x10 created at (?<at>\d+)$/m, 'P2 glow model 0xD on part 0x10 created'],
    [/^\[status-probe\] look: P2 status-look:glow model 0xD on part 0x11 created at (?<at>\d+)$/m, 'P2 glow model 0xD on part 0x11 created'],
    [/^\[status-probe\] tint: P2 mode ext status-look:glow \(80, 140, 255\) fade 30 over game mode 0 at (?<at>\d+)$/m, 'P2 tint: mode ext status-look:glow (80, 140, 255) fade 30'],
    [/^\[status-probe\] sound\.play: P2 status-look:glow start status-look:glint playing(?: slot \d+)? at (?<at>\d+)$/m, 'P2 sound.play start status-look:glint playing'],
    [/^\[status-probe\] look: P1 status-look:shell model 0x4 on part 0x12 created at (?<at>\d+)$/m, 'P1 shell model 0x4 (the mod model) created'],
    [/^\[status-probe\] look: P1 status-look:shine particle 0x65\/0x2F on part 0x10 created at (?<at>\d+)$/m, 'P1 shine particle 0x65/0x2F created'],
  ]) {
    const m = line(re);
    if (!m || !near(m.at, on?.at ?? 31)) p.push(`${what}: ${m ? `at ${m.at}` : 'no line'}`);
  }
  const off = line(/^\[status-probe\] look: P2 status-look:glow off after (?<frames>\d+) frames \((?<creates>\d+) creates\) at (?<at>\d+)$/m);
  if (!off || !near(off.at, (on?.at ?? 31) + 300, 3)) p.push(`P2 glow off: ${off ? `at ${off.at} after ${off.frames}` : 'no line'} (300 frames after it went on: the force's frames)`);
  const back = line(/^\[status-probe\] tint: P2 mode game (?<mode>\d+) again \(status-look:glow off\) at (?<at>\d+)$/m);
  if (!back || !off || !near(back.at, off.at, 1)) p.push(`P2 tint back to the game: ${back ? `mode ${back.mode} at ${back.at}` : 'no line'}`);
  // P212: the game (mode 0 kept, nothing sent) gets a status mode written and sends the stage light on the next frame by
  // its own path: FadeFighterTint's frames left 30 (li r29,0x1e 80082628), not UpdatePreAction's r29.
  const sent = line(/^\[status-probe\] tint: P2 game mode 0 sent after mode (?<prev>[5-7]), fade (?<fade>-?\d+) \(UpdateTint's (?<table>[^)]*)\) at (?<at>\d+)$/m);
  if (!sent || !back || sent.at !== back.at + 1 || sent.fade !== '30' || sent.table !== '30') p.push(`P2 stage light sent back: ${sent ? `after mode ${sent.prev} fade ${sent.fade} (${sent.table}) at ${sent.at}` : 'no line'} (fade 30 on the frame after ${back?.at} expected)`);
  const shellOff = line(/^\[status-probe\] look: P1 status-look:shell off after (?<frames>\d+) frames \(\d+ creates\) at (?<at>\d+)$/m);
  const endCue = line(/^\[status-probe\] sound\.play: P1 status-look:shell end status-look:glint (?<state>playing(?: slot \d+)?|busy) at (?<at>\d+)$/m);
  if (!shellOff || !near(shellOff.at, (on?.at ?? 31) + 300, 3)) p.push(`P1 shell off: ${shellOff ? `at ${shellOff.at}` : 'no line'} (300 frames after it went on)`);
  if (!endCue || !shellOff || endCue.at !== shellOff.at) p.push(`P1 shell end cue: ${endCue ? `${endCue.state} at ${endCue.at}` : 'no line'}`);
  if (/not created|not composed|not found/.test(out.match(/^\[status-probe\] (look|sound\.play): .*$/gm)?.join('\n') ?? '')) p.push('a look line says not created / not composed / not found');
  if (/^\[status-probe\] tint: P1 /m.test(out)) p.push('P1 got a tint (shell and shine have none)');
  const looks = out.match(/^\[status-probe\] (look|tint|sound\.play): .*$/gm) ?? [];
  console.log(`      ${looks.length} look lines; glow ${on?.at}-${off?.at} (${off?.creates} creates), tint back ${back?.at}, stage light sent at ${sent?.at} fade ${sent?.fade}; shell off ${shellOff?.at}, end cue ${endCue?.state}; ${res.seconds.toFixed(1)} s`);
  for (const l of looks) console.log(`        ${l}`);
  return [p, res];
});

// P212: every end of a look's tint gives FadeFighterTint a frame count of UpdateTint's own table (GameFade), never the
// register UpdatePreAction left (80034E94 / 80034EA8). Two level 4 CPUs with the glow set 25 times on each, 45 frames
// long every 90 frames from fight frame 30 (P2 20 frames later): an end where the game kept its mode (the glow's time
// ran out) gets a status mode written and the game's send on the next frame; a hit flash (mode 1) or burning (3 / 4)
// that takes over ends the look on a frame the game sent its mode itself. The frame count is FadeFighterTint's frames
// left in the Battle work, read right after the game's send.
const LOOK_FADE_SETS = Array.from({ length: 25 }, (_, k) => 30 + 90 * k);
gameTest('status-look-fade: status-look:glow on P1 and P2 for 45 frames every 90 frames, two level 4 CPUs (versus:p1=0,p1cpu=4,p2=1,p2cpu=4,stage=0xA): each end of the tint is followed by the game\'s send with a frame count of UpdateTint\'s table (no leftover r29), at least 40 ends', async () => {
  const p = [];
  const name = 'status-look-fade';
  const { userData } = lookRoot(name, ['status-look']);
  const env = { OPGA_TEST_ENTER: 'versus:p1=0,p1cpu=4,p2=1,p2cpu=4,stage=0xA',
    OPGA_TEST_FORCE: [...LOOK_FADE_SETS.flatMap((f) => [`status:status-look:glow:p1:45@frames=${f}`, `status:status-look:glow:p2:45@frames=${f + 20}`]), 'ko:p2@frames=2400'].join(';'),
    OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_STATUS_PROBE: '600' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 180000, extraEnv: env });
  fs.writeFileSync(path.join(GAME_BASE, name, 'output.txt'), res.output);
  forceCommon(name, res, p);
  const lines = [...res.output.matchAll(/^\[status-probe\] tint: (P[12]) (.*) at (\d+)$/gm)].map((m) => ({ who: m[1], text: m[2], at: Number(m[3]) }));
  let ends = 0, sameFrame = 0, nextFrame = 0, rewritten = 0, resumed = 0;
  const fades = {};
  for (const who of ['P1', 'P2']) {
    const own = lines.filter((l) => l.who === who);
    for (let i = 0; i < own.length; i++) {
      if (!/^mode game \d+ again \(status-look:glow off\)$/.test(own[i].text)) continue;
      ends++;
      let j = i + 1;
      while (j < own.length && /not sent; mode [5-7] written again$/.test(own[j].text)) { rewritten++; j++; }
      const s = own[j];
      const m = s?.text.match(/^game mode (\d+) sent after mode (\d+), fade (-?\d+) \(UpdateTint's ([^)]*)\)( \(fade disabled\))?$/);
      if (!m) {
        // The look went on again before the game's send (a fresh tint line), or the battle ended.
        if (s && /^mode ext /.test(s.text)) { resumed++; continue; }
        if (!s) continue;
        p.push(`${who} end at ${own[i].at}: next tint line "${s.text}" at ${s.at} (the game's send expected)`);
        continue;
      }
      if (s.at === own[i].at) sameFrame++; else nextFrame++;
      if (m[4] === 'leftover r29' || m[3] !== m[4]) p.push(`${who} end at ${own[i].at}: mode ${m[1]} sent at ${s.at} after mode ${m[2]} with fade ${m[3]} (UpdateTint's ${m[4]})`);
      if (s.at > own[i].at + 1 + (j - i - 1)) p.push(`${who} end at ${own[i].at}: the game's send came at ${s.at}`);
      const key = `${m[2]}->${m[1]}:${m[3]}`;
      fades[key] = (fades[key] ?? 0) + 1;
    }
  }
  if (lines.some((l) => /leftover/.test(l.text))) p.push('a tint line names a leftover r29');
  if (ends < 40) p.push(`only ${ends} ends of the tint (40 or more expected: 50 sets)`);
  console.log(`      ${ends} ends: ${sameFrame} sent by the game on the same frame, ${nextFrame} on the next after a written mode, ${rewritten} written again, ${resumed} back on before a send; fades (prev->mode:frames) ${JSON.stringify(fades)}; ${res.seconds.toFixed(1)} s`);
  return [p, res];
});

gameTest('status-look: the glow (status-look:glow:p2 at fight frame 30) makes P2 bluer in a capture 1.5 s later on three runs than in a run without the force; a glow of 60 frames gives the tint back (P212): the P2 box at 2.5, 3.5, 5 and 7 s as in the run without the force, the stage light sent with fade 30', async () => {
  const p = [];
  const { userData } = lookRoot('status-look', ['status-look']);
  const options = (prefix, force, times = [2]) => ({ headless: false, until: ROUND_RUNS, shots: { prefix, times }, pad: '', killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: LOOK_ENTER, OPGA_TEST_STATUS_PROBE: '200', ...(force ? { OPGA_TEST_FORCE: force } : {}) } });
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push([`run ${i + 1}`, await runGameTwice(userData, options(`status_look_${i}_`, 'status:status-look:glow:p2@frames=30')), `status_look_${i}_`]);
  runs.push(['no force', await runGameTwice(userData, options('status_look_base_', null, [2, ...LOOK_END_TIMES])), 'status_look_base_']);
  const short = await runGameTwice(userData, options('status_look_end_', 'status:status-look:glow:p2:60@frames=30', LOOK_END_TIMES));
  const blue = [];
  for (const [label, res, prefix] of runs) {
    gameCommon(res, p);
    const file = res.captured.find((f) => f.endsWith(`${prefix}2.png`));
    if (!res.seen || !file) { p.push(`${label}: no capture 2 s after the round runs`); blue.push(null); continue; }
    const b = boxBlue(file, P2_BOX);
    if (b.width < 640) p.push(`${label}: the capture is ${b.width} px wide (the window was not captured)`);
    blue.push(b);
    console.log(`      ${label}: P2 box mean b - r ${b.blue.toFixed(2)}, ${b.count} blue of ${b.size} pixels; ${file}; ${res.seconds.toFixed(1)} s`);
  }
  const base = blue[3];
  if (base && base.count > 100) p.push(`no force: ${base.count} blue pixels in the P2 box`);
  for (let i = 0; i < 3; i++) {
    const b = blue[i];
    if (!b || !base) continue;
    if (b.count < 1000) p.push(`run ${i + 1}: only ${b.count} blue pixels in the P2 box`);
    if (b.blue - base.blue < LOOK_BLUE_MARGIN) p.push(`run ${i + 1}: mean b - r ${b.blue.toFixed(2)}, not ${LOOK_BLUE_MARGIN} above the run without the force (${base.blue.toFixed(2)})`);
  }
  const counts = blue.slice(0, 3).filter(Boolean).map((b) => b.count);
  if (counts.length === 3 && Math.max(...counts) - Math.min(...counts) > 0.25 * Math.max(...counts)) p.push(`the three runs disagree: ${counts.join(', ')} blue pixels`);
  // The end (P212): the glow's 60 frames end at about fight frame 91; the game sends the stage light on the next frame
  // with fade 30 (a written status mode), so from 2.5 s on the P2 box is the run without the force again.
  gameCommon(short, p);
  const sent = short.output.match(/^\[status-probe\] tint: P2 game mode 0 sent after mode [5-7], fade (?<fade>-?\d+) \(UpdateTint's (?<table>[^)]*)\) at (?<at>\d+)$/m)?.groups;
  if (!sent || sent.fade !== '30' || sent.table !== '30') p.push(`60-frame glow: the stage light sent ${sent ? `with fade ${sent.fade} (${sent.table}) at ${sent.at}` : 'not (no line)'} (fade 30 expected)`);
  const baseRes = runs[3][1];
  for (const t of LOOK_END_TIMES) {
    const fa = short.captured.find((f) => f.endsWith(`status_look_end_${t}.png`)), fb = baseRes.captured.find((f) => f.endsWith(`status_look_base_${t}.png`));
    if (!fa || !fb) { p.push(`no capture at ${t} s in ${fa ? 'the run without the force' : 'the 60-frame glow run'}`); continue; }
    const ba = boxBlue(fa, P2_BOX), bb = boxBlue(fb, P2_BOX);
    console.log(`      end ${t} s: P2 box mean b - r ${ba.blue.toFixed(2)}, ${ba.count} blue (60-frame glow) / ${bb.blue.toFixed(2)}, ${bb.count} blue (no force)`);
    if (ba.count > 100) p.push(`end ${t} s: ${ba.count} blue pixels in the P2 box after the glow ended`);
    if (Math.abs(ba.blue - bb.blue) > LOOK_IDENTITY_MARGIN) p.push(`end ${t} s: mean b - r ${ba.blue.toFixed(2)} after the glow, ${bb.blue.toFixed(2)} without it (more than ${LOOK_IDENTITY_MARGIN} apart)`);
  }
  console.log(`      60-frame glow: stage light sent at ${sent?.at} with fade ${sent?.fade}; ${short.seconds.toFixed(1)} s`);
  return [p, { ...runs[0][1], seconds: runs.reduce((s, r) => s + r[1].seconds, 0) + short.seconds }];
});
// P212: captures after a 60-frame glow (on at fight frame 31, off at about 91, faded back by about 122).
const LOOK_END_TIMES = [2.5, 3.5, 5, 7];
const LOOK_BLUE_MARGIN = 10;

gameTest('status-look-identity: hit:1:p2 (burning) at fight frame 30 with status-look loaded and without a mod: the P2 box\'s mean b - r at 1.5, 2 and 2.5 s within a small margin, no look line', async () => {
  const p = [];
  const times = [1.5, 2, 2.5];
  const options = (prefix) => ({ headless: false, until: ROUND_RUNS, shots: { prefix, times }, pad: '', killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: LOOK_ENTER, OPGA_TEST_FORCE: 'hit:1:p2@frames=30', OPGA_TEST_STATUS_PROBE: '200' } });
  const withMod = lookRoot('status-look-identity', ['status-look']);
  const a = await runGameTwice(withMod.userData, options('status_look_id_mod_'));
  const none = makeGameRoot('status-look-identity-none', null, [], { skipLogos: true, skipMovie: true });
  writeDirectConfig(none.userData, []);
  const b = await runGameTwice(none.userData, options('status_look_id_none_'));
  for (const [label, res] of [['mod', a], ['no mod', b]]) gameCommon(res, p);
  if (/^\[status-probe\] (look|tint|sound\.play): /m.test(a.output)) p.push('the run with status-look has a look line');
  if (!/^\[status-probe\] status: P2 set 0 dur 300/m.test(a.output) || !/^\[status-probe\] status: P2 set 0 dur 300/m.test(b.output)) p.push('P2 burning was not set in both runs');
  for (const t of times) {
    const fa = a.captured.find((f) => f.endsWith(`status_look_id_mod_${t}.png`)), fb = b.captured.find((f) => f.endsWith(`status_look_id_none_${t}.png`));
    if (!fa || !fb) { p.push(`no capture at ${t} s in ${fa ? 'the run without a mod' : 'the run with status-look'}`); continue; }
    const ba = boxBlue(fa, P2_BOX), bb = boxBlue(fb, P2_BOX);
    console.log(`      ${t} s: P2 box mean b - r ${ba.blue.toFixed(2)} (status-look) / ${bb.blue.toFixed(2)} (no mod)`);
    if (ba.count > 100 || bb.count > 100) p.push(`${t} s: ${ba.count} / ${bb.count} blue pixels in the P2 box (none expected while burning)`);
    if (Math.abs(ba.blue - bb.blue) > LOOK_IDENTITY_MARGIN) p.push(`${t} s: mean b - r ${ba.blue.toFixed(2)} with status-look, ${bb.blue.toFixed(2)} without (more than ${LOOK_IDENTITY_MARGIN} apart)`);
  }
  return [p, { ...a, seconds: a.seconds + b.seconds }];
});
// The flames of status 0 are animated and modes 3 / 4 alternate every 2 frames, and two direct runs are not frame-alike:
// the captures of two runs differ by up to about 5.3 (seen; one run alone moves by 9 between its captures). The glow
// shifts the box by about 21 and gives it about 3,500 blue pixels, which burning never has (none seen).
const LOOK_IDENTITY_MARGIN = 10;

// The page line of the adapter (mods/points/menu.cpp) and the cells it lists ("2:0x1", "7:-").
const CHARA_PAGE_LINE = /^\[mods\] select\.characters: (\d+) of 24 fighters shown \(hidden: ([^)]*)\); cells (.*)$/m;
const charaCells = (text) => Object.fromEntries((text ?? '').split(' ').filter(Boolean).map((w) => w.split(':')));
// The Versus grid (character.select_grid_versus): cell c shows this fighter without a mod.
const VERSUS_GRID = [0x16, 0x11, 0x0, 0x2, 0x4, 0x17, 0x18, 0x7, 0x14, 0x1, 0x3, 0x5, 0xA, 0x19,
  0xE, 0x15, 0xB, 0xC, 0x13, 0x8, 0x1A, 0x10, 0x6, 0x9, 0xF, 0xD, 0x12, 0x1B];
// The pointer adapter's item line of the grid (mouse-menus CellListView: x0,y0,x1,y1 of each cell it can point at).
const cellListItems = (out) => {
  for (const m of out.matchAll(/mouse: menu CellListView [0-9A-F]{8} selected -?\d+ items(.*)$/gm)) {
    const items = Object.fromEntries([...m[1].matchAll(/ (\d+):([\d.]+),([\d.]+),([\d.]+),([\d.]+)/g)].map((x) => [Number(x[1]), x.slice(2).map(Number)]));
    if (Object.keys(items).length >= 20) return items;
  }
  return null;
};
// A face's box shrunk to its middle (its own pixels, not the cursor model beside it).
const faceCore = ([x0, y0, x1, y1]) => { const dx = (x1 - x0) * 0.2, dy = (y1 - y0) * 0.2; return [x0 + dx, y0 + dy, x1 - dx, y1 - dy]; };
// P245: the 1P cursor on cell 8 (Vivi, p1=20) turns its crossed bones about 1.5 s, then rests about 0.6 s in the same
// pose (a turn and a rest: about 2.1 s); turning, they sweep over the cores of cells 1, 7, 9 and 15 (up to 43 over a
// core between two captures 0.5 s apart). One capture 4 s after the scene change matched across runs only while every
// run drew the same frame then: on a loaded machine it did not (the P215 verifier: cells 1 / 7 / 9 / 15 off, 20.1 on
// cell 15). Each run now takes a burst of captures 0.15 s apart over 3.45 s (so a whole rest falls in it) and compares
// its quietest pair of successive captures (every face within CHARA_REST of the next capture: the cursor at rest, the
// same pose on every run); a capture of the startup screen (black while the boot shaders compile) is left out.
const CHARA_LIST_TIMES = Array.from({ length: 24 }, (_, k) => Number((4 + 0.15 * k).toFixed(2)));
const CHARA_REST = 2;
// The burst starts 4 s after the select is queued and the startup screen is gone (with 24 threads of another process
// busy, the boot shaders compiled until 12-16 s after the scene change; the runtime logs the screen's end). A run waits
// up to 150 s for both (a heavier load than that, with four more games running, drained the queue at about 8 pipelines
// a second: minutes).
const CHARA_READY = Object.assign((out) => DIRECT_SELECT.test(out) && /^\[runtime\] startup screen gone /m.test(out),
  { description: 'the select queued and the startup screen gone' });
// The mean brightness of all face cores below which a capture is the startup screen (seen: 0.6 on the startup screen,
// 69-70 on the page).
const CHARA_STARTUP_MEAN = 12;
// The face cores of one capture cut out once (RGB rows; boxDifference's pixels), their mean brightness, and the mean
// absolute difference of two cuts (boxDifference's measure; null for captures of different sizes).
function faceCrops(file, boxes) {
  const { width, height, channels, pixels } = readPng(file);
  let sum = 0, all = 0;
  const crops = boxes.map(([fx0, fy0, fx1, fy1]) => {
    const x0 = Math.floor(width * fx0), x1 = Math.ceil(width * fx1), y0 = Math.floor(height * fy0), y1 = Math.ceil(height * fy1);
    const out = new Uint8Array((x1 - x0) * (y1 - y0) * 3);
    let k = 0;
    for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) {
      const i = (y * width + x) * channels;
      for (let c = 0; c < 3; c++) { out[k++] = pixels[i + c]; sum += pixels[i + c]; }
    }
    all += out.length;
    return out;
  });
  return { file, width, height, crops, mean: sum / all };
}
function cropDifference(a, b, c) {
  if (a.width !== b.width || a.height !== b.height) return null;
  const pa = a.crops[c], pb = b.crops[c];
  let sum = 0;
  for (let i = 0; i < pa.length; i++) sum += Math.abs(pa[i] - pb[i]);
  return sum / pa.length;
}

gameTest('chara-select-list: select.characters (fixture chara-select-list) empties Shanks\' cell and swaps Luffy / Zolo on the vanilla page; the faces differ from the no-mod page at those three cells only, the same on three runs; the pointer adapter skips the empty cell', async () => {
  const p = [];
  const root = makeGameRoot('chara-select-list', 'chara-select-list', ['chara-select-list'], { skipLogos: true, skipMovie: true });
  const options = (prefix) => ({ headless: false, until: CHARA_READY, shots: { prefix, times: CHARA_LIST_TIMES }, pad: '', killMs: 150000,
    extraEnv: { OPGA_TEST_ENTER: 'fighter_select:p1=20' } });
  writeDirectConfig(root.userData, ['chara-select-list']);
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runGameTwice(root.userData, options(`charasel_${i}_`)));
  writeDirectConfig(root.userData, []);
  const off = await runGameTwice(root.userData, options('charasel_off_'));
  for (const [label, res] of [...runs.map((r, i) => [`run ${i + 1}`, r]), ['no mod', off]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the character select was not entered`);
  }
  const first = runs[0].output;
  const line = first.match(CHARA_PAGE_LINE);
  console.log(`      ${line?.[0] ?? 'no select.characters line'}`);
  if (!line || line[1] !== '23' || line[2] !== 'vanilla:syn') p.push('no "[mods] select.characters: 23 of 24 fighters shown (hidden: vanilla:syn)" line');
  const cells = charaCells(line?.[3]);
  const moved = [2, 7, 9];
  for (let c = 0; c < 28; c++) {
    if (VERSUS_GRID[c] >= 0x18) { if (cells[c] !== undefined) p.push(`DATA cell ${c} is in the page line`); continue; }
    const want = c === 7 ? '-' : c === 2 ? '0x1' : c === 9 ? '0x0' : `0x${VERSUS_GRID[c].toString(16).toUpperCase()}`;
    if (cells[c] !== want) p.push(`cell ${c} is ${cells[c]}, not ${want}`);
  }
  if (!/select\.characters: .* \(removed true, moved true true, added false\)/.test(first)) p.push('the script\'s edit line (removed true, moved true true, added false) is missing');
  if (/\[mods\] select\.characters:/.test(off.output)) p.push('no mod: select.characters arranged the page');
  // The pointer adapter: every cell but 7 on the mod page, all 28 without the mod.
  const targets = cellListItems(first), offTargets = cellListItems(off.output);
  console.log(`      pointer targets with the mod: ${targets ? Object.keys(targets).join(' ') : 'none'}; without: ${offTargets ? Object.keys(offTargets).length : 0} cells`);
  if (!targets || targets[7] || Object.keys(targets).length !== 27) p.push('the pointer adapter does not list the 27 cells without cell 7');
  if (!offTargets || Object.keys(offTargets).length !== 28) p.push('no mod: the pointer adapter does not list 28 cells');
  const shot = (res, prefix, t) => res.captured.find((f) => f.endsWith(`${prefix}${t}.png`));
  const series = [...runs.map((r, i) => shot.bind(null, r, `charasel_${i}_`)), shot.bind(null, off, 'charasel_off_')]
    .map((at) => CHARA_LIST_TIMES.map((t) => at(t)));
  if (series.flat().some((x) => !x) || !offTargets) p.push('a capture (or the no-mod cell boxes) is missing');
  else {
    const boxes = Array.from({ length: 28 }, (_, c) => faceCore(offTargets[c]));
    const worst = (a, b) => Math.max(...boxes.map((_, c) => cropDifference(a, b, c) ?? 255));
    // P245: each run's page is the first capture of its quietest pair of successive captures (the cursor at rest).
    const rest = series.map((files, r) => {
      const label = r < 3 ? `run ${r + 1}` : 'no mod';
      const caps = files.map((file) => faceCrops(file, boxes));
      const startup = caps.filter((c) => c.mean < CHARA_STARTUP_MEAN).length;
      let pick = null;
      const steps = [];
      for (let k = 0; k + 1 < caps.length; k++) {
        if (caps[k].mean < CHARA_STARTUP_MEAN || caps[k + 1].mean < CHARA_STARTUP_MEAN) { steps.push('-'); continue; }
        const d = worst(caps[k], caps[k + 1]);
        steps.push(d.toFixed(1));
        if (!pick || d < pick.d) pick = { d, k };
      }
      console.log(`      ${label}: worst face change to the next capture ${steps.join(' ')}${startup ? ` (${startup} of ${caps.length} captures the startup screen)` : ''}; ${pick ? `the page of ${CHARA_LIST_TIMES[pick.k]} s (${pick.d.toFixed(1)})` : 'no pair'}`);
      if (!pick) p.push(`${label}: the startup screen covered the page (${startup} of ${caps.length} captures)`);
      else if (pick.d > CHARA_REST) p.push(`${label}: the cursor never rested between two captures (the quietest pair changes a face by ${pick.d.toFixed(1)}, more than ${CHARA_REST})`);
      return caps[pick?.k ?? 0];
    });
    const pages = rest.slice(0, 3), offPage = rest[3];
    const vsOff = pages.map((x) => boxes.map((_, c) => cropDifference(x, offPage, c)));
    const between = [1, 2].map((k) => boxes.map((_, c) => cropDifference(pages[0], pages[k], c)));
    const fmt = (row) => row.map((d, c) => `${c}:${d?.toFixed(1)}`).join(' ');
    console.log(`      run 1 vs no mod, per cell: ${fmt(vsOff[0])}`);
    console.log(`      run 1 vs runs 2 / 3, worst cell: ${Math.max(...between.flat()).toFixed(2)}`);
    for (const [r, row] of vsOff.entries()) {
      for (let c = 0; c < 28; c++) {
        if (row[c] === null) { p.push(`run ${r + 1}: capture sizes differ`); break; }
        if (moved.includes(c) && row[c] < (c === 7 ? 6 : 30)) p.push(`run ${r + 1}: cell ${c} differs from the no-mod page by only ${row[c].toFixed(1)}`);
        if (!moved.includes(c) && row[c] > 10) p.push(`run ${r + 1}: cell ${c} differs from the no-mod page by ${row[c].toFixed(1)}`);
      }
    }
    for (const row of between) for (let c = 0; c < 28; c++) if (row[c] === null || row[c] > 10) p.push(`the mod runs disagree at cell ${c} (${row[c]?.toFixed(1)})`);
  }
  return [p, { ...runs[0], seconds: [...runs, off].reduce((t, r) => t + r.seconds, 0) }];
});

// fighter_select with one picker: LEFT takes the 1P cursor from Luffy (moved to cell 9) onto Zolo (cell 2, Luffy's old
// cell), A opens the costume list, A takes costume 1P, A the first own support; the CPU's cursor on Crocodile (a fighter
// that stayed) the same; the stage select's A on RANDOM starts the battle (the presses count from the scene change).
const CHARA_PICK_PAD = '+4.5:LEFT:0.1;+5.5:A:0.15;+6.5:A:0.15;+7.5:A:0.15;+8.7:A:0.15;+9.7:A:0.15;+10.7:A:0.15;+14:A:0.15';

gameTest('chara-select-pick: on the page of chara-select-list, picking Zolo in Luffy\'s old cell and the CPU\'s Crocodile starts the battle with Zolo against Crocodile', async () => {
  const p = [];
  const root = makeGameRoot('chara-select-pick', 'chara-select-list', ['chara-select-list'], { skipLogos: true, skipMovie: true });
  writeDirectConfig(root.userData, ['chara-select-list']);
  const env = { OPGA_TEST_ENTER: 'fighter_select', OPGA_TEST_FORCE: 'ko:p2@frames=300', OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_CHARA_PROBE: '60' };
  const res = await runGameTwice(root.userData, { headless: true, until: BATTLE_OVER, afterMs: 1000, pad: CHARA_PICK_PAD, killMs: 120000, extraEnv: env });
  gameCommon(res, p);
  const out = res.output;
  const probe = charaProbe(out);
  console.log(`      ${out.match(CHARA_PAGE_LINE)?.[0] ?? 'no select.characters line'}`);
  console.log(`      P1 +0xC ${probe.p1.id ?? '-'} code ${probe.p1.code ?? '-'}, P2 +0xC ${probe.p2.id ?? '-'} code ${probe.p2.code ?? '-'}; ${res.seconds.toFixed(1)} s`);
  if (!CHARA_PAGE_LINE.test(out)) p.push('no select.characters page line');
  if (probe.p1.id !== '0x1' || probe.p1.code !== 'zor') p.push(`P1 is ${probe.p1.id} ${probe.p1.code}, not Zolo (0x1 zor)`);
  if (probe.p2.id !== '0x9' || probe.p2.code !== 'crc') p.push(`P2 is ${probe.p2.id} ${probe.p2.code}, not Crocodile (0x9 crc)`);
  if (!res.seen) p.push('no battle.end (ko:p2@frames=300)');
  return [p, res];
});

// ---- phase 6 step 9: voice sets in the game ----
// docs/mod-system-phase6.md I7, I11, step 9. Direct entry, OPGA_TEST_CHARA_PROBE (its "[chara-probe] voice:" lines,
// mods/points/fighter.cpp), ko:p2@frames=600, headless; the run ends 8 s after battle.end (the win line).
//   - voice-set: versus:p1=voice-set:v,p1cpu=0,p2=9 (fixture voice-set, its WAV files written here; ko:p2@frames=900):
//     P1 (base luf) against Crocodile loads Luffy's _e packs, sound variant 2, offset 0x780. Its intro line is the intro
//     cue's stream (PlayVoiceStream, no offset); its jump line (slot 14, PlayVoice) and hurt line (slot 0 / 1,
//     DamageMain) play the attack and hurt cues' streams with PickVoiceId answering each id minus 0x780; the win line
//     after the KO is the win cue's stream; each stream is read from the composed eventeng.afs and an AX voice plays it.
//     P230: the round does not rely on a CPU's choices. P1 is the pad's: Y (the jump, game input 0x40000) at
//     +1 .. +5 s from the fight anchor (JumpMain 8002F63C calls PlayVoice(14) at every jump start, no chance), and
//     OPGA_TEST_FORCE spawns the bomb blast 0x1103 on P1 at fight frames 480 and 600 (the blast's hit goes through
//     DamageMain, whose PickVoiceId call 8003F64C is unconditional); Crocodile (CPU level 1) may hit P1 too.
//     Slot 7 (the attack line of AttackMain) is logged when it comes up. P2 keeps the game's lines.
//   - voice-identity: no mod, versus:p1=0,p1cpu=1,p2=0: every line is the game's (source game), the intro line's id
//     plays on an AX voice, no line comes from a set or a script.
const VOICE_LINE = /^\[chara-probe\] voice: P(\d) id (0x[0-9A-F]+) (\S+)(?: (\d+) (\S+) via (\S+))? opponent (\S+): (set|script|game \(as its base\)|game) (none|0x[0-9A-F]+)(.*)$/gm;
const voiceLines = (out) => [...out.matchAll(VOICE_LINE)].map((m) => ({ player: Number(m[1]), id: m[2], kind: m[3],
  slot: m[4] === undefined ? null : Number(m[4]), name: m[5] ?? null, caller: m[6] ?? null, opponent: m[7], source: m[8], heard: m[9], tail: m[10] }));
const axStreams = (out) => [...out.matchAll(/^\[audio\] AX\(GC\): voice pb 0x[0-9A-F]+ -> (\w+) \(stream: slot (\d+) file (0x[0-9A-F]+)\)$/gm)]
  .map((m) => ({ category: m[1], slot: Number(m[2]), file: m[3] }));
async function voiceRun(name, fixture, enter, frames = 600, { pad = '', forces = '' } = {}) {
  const { userData, mods } = makeGameRoot(name, fixture, fixture ? [fixture] : [], { skipLogos: true, skipMovie: true });
  if (fixture) writeVoiceWavs(mods);
  writeDirectConfig(userData, fixture ? [fixture] : []);
  const env = { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: `${forces}ko:p2@frames=${frames}`, OPGA_TEST_CHARA_PROBE: String(CHARA_PROBE_FRAMES),
    OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 8000, pad, killMs: 180000, extraEnv: env });
  const lines = voiceLines(res.output), ax = axStreams(res.output);
  const shown = (l) => `P${l.player} ${l.kind}${l.slot === null ? '' : ` ${l.slot} ${l.name} via ${l.caller}`} ${l.source} ${l.heard}${l.tail}`;
  const kinds = {};
  for (const l of lines) { const k = `P${l.player} ${l.slot === null ? l.kind : `slot ${l.slot}`} ${l.source}`; kinds[k] = (kinds[k] ?? 0) + 1; }
  console.log(`      ${name}: ${lines.length} voice lines (${Object.entries(kinds).map(([k, n]) => `${k} x${n}`).join(', ') || '-'}); ` +
    `AX streams ${[...new Set(ax.map((a) => `${a.category}:${a.file}`))].join(' ') || '-'}; ${res.seconds.toFixed(1)} s`);
  for (const l of lines.filter((x) => x.slot === null).slice(0, 8)) console.log(`        ${shown(l)}`);
  return { res, lines, ax, shown };
}

// P230: Y (the jump) from the fight anchor, the bomb blast 0x1103 on P1 at fight frames 480 and 600 (the hurt line).
const VOICE_JUMP_PAD = [1, 1.8, 2.6, 3.4, 4.2, 5].map((t) => `+${t}:Y:0.1`).join(';');
const VOICE_BLAST_FRAMES = [480, 600];
const VOICE_BLAST_FORCES = VOICE_BLAST_FRAMES.map((f) => `item:0x1103:p1@frames=${f};`).join('');

gameTest('voice-set: versus:p1=voice-set:v (base luf) on the pad against Crocodile says its intro, jump, hurt and win cues (PickVoiceId answers the cue minus Luffy\'s variant-2 offset 0x780); each plays on an AX voice', async () => {
  const p = [];
  const { res, lines, ax, shown } = await voiceRun('voice-set', 'voice-set', 'versus:p1=voice-set:v,p1cpu=0,p2=9', 900,
    { pad: VOICE_JUMP_PAD, forces: VOICE_BLAST_FORCES });
  gameCommon(res, p);
  if (!res.seen) p.push('no battle.end (ko:p2@frames=900)');
  const jumps = (res.output.match(/^\[hle\] PAD: game input port 0 = 0x00040000$/gm) ?? []).length;
  const blasts = VOICE_BLAST_FRAMES.filter((f) => new RegExp(`^\\[test-entry\\] force: item:0x1103:p1 P1 \\(frames ${f}, .* type 0x1103 `, 'm').test(res.output));
  console.log(`      jump presses the game read: ${jumps}; blasts spawned on P1 at fight frames ${blasts.join(', ') || '-'}`);
  if (!jumps) p.push('the game read no Y (game input 0x40000) on port 0');
  if (blasts.length !== VOICE_BLAST_FRAMES.length) p.push(`the blasts on P1 spawned at ${blasts.join(', ') || 'no frame'}, not ${VOICE_BLAST_FRAMES.join(', ')}`);
  if (!registryLine('character', '0x20', 'voice-set:v', 'assigned').test(res.output)) p.push('no "[mods] registry character 0x20 = voice-set:v (assigned" line');
  const streams = Object.fromEntries([...res.output.matchAll(/^\[mods\] eventeng\.afs:#(\d+) (\w+)\.adx \(stream (0x[0-9A-F]+)\) from voice-set$/gm)].map((m) => [m[2], m[3]]));
  console.log(`      cue streams read: ${Object.entries(streams).map(([c, id]) => `${c} ${id}`).join(', ') || '-'}`);
  const played = (id) => ax.some((a) => a.file === id);
  const intro = lines.find((l) => l.player === 1 && l.kind === 'intro');
  if (!intro || intro.source !== 'set' || !streams.intro || intro.heard !== streams.intro) p.push(`P1 intro: ${intro ? shown(intro) : 'none'} (the intro cue's stream ${streams.intro ?? '-'} expected from the set)`);
  else if (!played(intro.heard)) p.push(`the intro stream ${intro.heard} plays on no AX voice`);
  // A slot pick of the set: the cue's stream as played, PickVoiceId's answer + the caller's offset = that stream, the
  // offset Luffy's variant-2 0x780 (against Crocodile P1 loads chara/luf_e_1p_*: fighter +0x1C = 2), an AX voice of it.
  const slotLine = (label, slots, cue, caller) => {
    const all = lines.filter((l) => l.player === 1 && slots.includes(l.slot));
    const l = all.find((x) => x.source === 'set');
    if (!l || !streams[cue] || l.heard !== streams[cue] || l.caller !== caller) {
      p.push(`P1 ${label}: ${all.map(shown).join(' / ') || 'none'} (the ${cue} cue's stream ${streams[cue] ?? '-'} from the set via ${caller} expected)`);
      return;
    }
    const m = l.tail.match(/^ \(PickVoiceId answers (0x[0-9A-F]+), offset (0x[0-9A-F]+)\)$/);
    const sum = m ? ((parseInt(m[1], 16) + parseInt(m[2], 16)) & 0xFFFF) : -1;
    if (!m || sum !== parseInt(streams[cue], 16)) p.push(`the ${label} pick ${shown(l)}: answer + offset is not ${streams[cue]}`);
    else if (m[2] !== '0x780') p.push(`the ${label} pick ${shown(l)}: offset ${m[2]}, not Luffy's variant-2 0x780`);
    if (!played(streams[cue])) p.push(`the ${cue} stream ${streams[cue]} plays on no AX voice`);
  };
  slotLine('jump (slot 14)', [14], 'attack', 'PlayVoice');
  slotLine('hurt (slot 0 / 1)', [0, 1], 'hurt', 'DamageMain');
  // Slot 7 (AttackMain 800333F8: move codes 2, 3, 7, 8 with fighter +0x234 bit 0x200) is rare for the CPU: reported only.
  const attacks = lines.filter((l) => l.player === 1 && l.slot === 7);
  console.log(`      attack (slot 7): ${attacks.map(shown).join(' / ') || 'not played in this round'}`);
  const win = lines.find((l) => l.player === 1 && l.kind === 'win');
  if (!win || win.source !== 'set' || !streams.win || win.heard !== streams.win) p.push(`P1 win: ${win ? shown(win) : 'none'} (the win cue's stream ${streams.win ?? '-'} expected)`);
  else if (!played(win.heard)) p.push(`the win stream ${win.heard} plays on no AX voice`);
  const p2 = lines.filter((l) => l.player === 2);
  if (p2.some((l) => l.source !== 'game')) p.push(`P2 (vanilla) lines not the game's: ${p2.filter((l) => l.source !== 'game').map(shown).join(' / ')}`);
  return [p, res];
});

gameTest('voice-identity: no mod, versus:p1=0,p1cpu=1,p2=0: every voice line is the game\'s, the intro line plays on an AX voice', async () => {
  const p = [];
  const { res, lines, ax, shown } = await voiceRun('voice-identity', null, 'versus:p1=0,p1cpu=1,p2=0');
  gameCommon(res, p);
  if (!res.seen) p.push('no battle.end (ko:p2@frames=600)');
  if (!lines.length) p.push('no voice lines');
  const other = lines.filter((l) => l.source !== 'game');
  if (other.length) p.push(`lines not the game's: ${other.map(shown).join(' / ')}`);
  const intro = lines.find((l) => l.player === 1 && l.kind === 'intro');
  if (!intro || intro.heard === 'none') p.push(`P1 intro: ${intro ? shown(intro) : 'none'}`);
  else if (!ax.some((a) => a.file === intro.heard)) p.push(`P1's intro ${intro.heard} plays on no AX voice`);
  const slots = lines.filter((l) => l.slot !== null);
  if (!slots.length) p.push('no slot pick');
  for (const l of slots) {
    const m = l.tail.match(/^ \(PickVoiceId answers (none|0x[0-9A-F]+), offset (0x[0-9A-F]+)\)$/);
    const sum = m && m[1] !== 'none' ? `0x${((parseInt(m[1], 16) + parseInt(m[2], 16)) & 0xFFFF).toString(16).toUpperCase()}` : 'none';
    if (!m || sum !== l.heard) { p.push(`slot pick ${shown(l)}: answer + offset ${sum}`); break; }
  }
  if (!lines.some((l) => l.kind === 'win')) p.push('no win line');
  return [p, res];
});

// ---- phase 6 step 7: the character select's runtime pages (docs/mod-system-phase6.md I10, step 7; fixture chara-pages) ----

// "[mods] chara pages: page <k> of <p>: cells 0:0x20/1 1:-1/2 ..." (fighter cells in cell order).
const CHARA_PAGE_SWITCH = /^\[mods\] chara pages: page (\d+) of (\d+): cells (.*)$/gm;
const charaPageLines = (out) => [...out.matchAll(CHARA_PAGE_SWITCH)].map((m) => ({ page: Number(m[1]), pages: Number(m[2]), cells: m[3] }));
// The window point of the indicator (its box 0.42-0.68 x 0.075-0.115 of the picture; 1280 x 960, the picture fills it).
const CHARA_INDICATOR = [Math.round(1280 * 0.55), Math.round(960 * 0.095)];
// Pixels of a box that pass `test(r, g, b)`.
function boxCount(file, [fx0, fy0, fx1, fy1], test) {
  const { width, height, channels, pixels } = readPng(file);
  const x0 = Math.floor(width * fx0), x1 = Math.ceil(width * fx1), y0 = Math.floor(height * fy0), y1 = Math.ceil(height * fy1);
  let n = 0, all = 0;
  for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) {
    const i = (y * width + x) * channels;
    all++;
    if (test(pixels[i], pixels[i + 1], pixels[i + 2])) n++;
  }
  return { n, all };
}
// Cyan pixels (the fixture's name picture) in a box.
function boxCyan(file, [fx0, fy0, fx1, fy1]) {
  const { width, height, channels, pixels } = readPng(file);
  const x0 = Math.floor(width * fx0), x1 = Math.ceil(width * fx1), y0 = Math.floor(height * fy0), y1 = Math.ceil(height * fy1);
  let n = 0;
  for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) {
    const i = (y * width + x) * channels;
    if (pixels[i] <= 80 && pixels[i + 1] >= 170 && pixels[i + 2] >= 170) n++;
  }
  return n;
}
function charaPagesRoot(name) {
  const root = makeGameRoot(name, 'chara-pages', ['chara-pages'], { skipLogos: true, skipMovie: true });
  writeCharaPagesPictures(root.mods);
  writeDirectConfig(root.userData, ['chara-pages']);
  return root;
}
// Z opens page 1 at +4.5, UP x2 takes the 1P cursor from Luffy's cell 2 to cell 0 (chara-pages:one), Z at +8 goes back.
const CHARA_PAGES_PAD = '+4.5:Z:0.1;+5.2:UP:0.1;+5.6:UP:0.1;+8:Z:0.1';
const CHARA_PAGES_TIMES = [7, 9.5];

gameTest('chara-pages: Z opens the runtime page of the fixture chara-pages (cell 0 the magenta face of 0x20, cell 1 the dark green of the locked 0x21, the other fighter cells empty) and the indicator, the 1P cursor on cell 0 shows its cyan name picture, the same on three runs; Z goes back to the vanilla page, equal to the no-mod run; a click on the indicator (mouse-menus) opens the page', async () => {
  const p = [];
  const root = charaPagesRoot('chara-pages');
  const options = (prefix, pad = CHARA_PAGES_PAD) => ({ headless: false, until: DIRECT_SELECT, shots: { prefix, times: CHARA_PAGES_TIMES }, pad, killMs: 90000,
    extraEnv: { OPGA_TEST_ENTER: 'fighter_select' } });
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runGameTwice(root.userData, options(`charapages_${i}_`)));
  const pointer = await runGameTwice(root.userData, { headless: false, until: DIRECT_SELECT, shots: { prefix: 'charapages_ptr_', times: [7] }, pad: '',
    input: `+5:MOVE_${CHARA_INDICATOR[0]}_${CHARA_INDICATOR[1]};+5.4:MOUSE_LEFT:0.15`, killMs: 90000,
    extraEnv: { OPGA_TEST_ENTER: 'fighter_select', OPGA_PAD_ISOLATE: '0' } });
  writeDirectConfig(root.userData, []);
  const off = await runGameTwice(root.userData, options('charapages_off_'));
  const shot = (res, prefix, t) => res.captured.find((f) => f.endsWith(`${prefix}${t}.png`));
  for (const [label, res] of [...runs.map((r, i) => [`run ${i + 1}`, r]), ['pointer run', pointer], ['no mod', off]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the character select was not entered`);
  }
  const first = runs[0].output;
  if (!/^\[mods\] chara pages: character select 0x[0-9A-F]+, 1 runtime page\(s\); 0x20 state 0, 0x21 state 2$/m.test(first)) p.push('no "chara pages: character select .., 1 runtime page(s); 0x20 state 0, 0x21 state 2" line');
  for (const [i, r] of runs.entries()) {
    const lines = charaPageLines(r.output);
    console.log(`      run ${i + 1}: pages ${lines.map((l) => l.page).join(' -> ') || 'none'}${i === 0 && lines[0] ? `; page 1 cells ${lines[0].cells}` : ''}`);
    if (lines.map((l) => l.page).join(',') !== '1,0') p.push(`run ${i + 1}: pages ${lines.map((l) => l.page).join(',')} (1, 0 expected: Z, Z)`);
    const cells = lines[0]?.cells.split(' ') ?? [];
    if (cells[0] !== '0:0x20/1' || cells[1] !== '1:-1/2') p.push(`run ${i + 1}: page 1 starts ${cells.slice(0, 2).join(' ')} (0:0x20/1 1:-1/2 expected)`);
    if (cells.length !== 24 || cells.slice(2).some((c) => !c.endsWith(':-1/4'))) p.push(`run ${i + 1}: page 1 has other cells than empty ones after cell 1`);
  }
  const pointerPages = charaPageLines(pointer.output).map((l) => l.page).join(',');
  console.log(`      pointer run: ${pointer.output.match(/mouse: CellListView [0-9A-F]{8} click on item \d+.*$/m)?.[0] ?? 'no click line'}; pages ${pointerPages || 'none'}`);
  if (!/mouse: CellListView [0-9A-F]{8} click on item 28/.test(pointer.output)) p.push('pointer run: the pointer adapter took no click on item 28 (the indicator)');
  if (pointerPages !== '1') p.push(`pointer run: pages ${pointerPages} (1 expected: the click on the indicator)`);
  if (charaPageLines(off.output).length || /\[mods\] chara pages:/.test(off.output)) p.push('no mod: a chara pages line');
  const offTargets = cellListItems(off.output);
  const files = runs.map((r, i) => CHARA_PAGES_TIMES.map((t) => shot(r, `charapages_${i}_`, t)));
  const offFiles = CHARA_PAGES_TIMES.map((t) => shot(off, 'charapages_off_', t));
  const pointerFile = shot(pointer, 'charapages_ptr_', 7);
  if (files.flat().some((x) => !x) || offFiles.some((x) => !x) || !pointerFile || !offTargets) p.push('a capture (or the no-mod cell boxes) is missing');
  else {
    const fmt = (v) => v.map((c) => c.toFixed(0)).join('/');
    const box = (c) => faceCore(offTargets[c]);
    for (const [i, f] of files.entries()) {
      const one = boxMean(f[0], box(0)), two = boxMean(f[0], box(1));
      // The darkened green face (colour 0x14 of 0x7F): green pixels well above red and blue.
      const green = boxCount(f[0], box(1), (r, g, b) => g >= 20 && g > r + 12 && g > b + 12);
      const white = (file) => boxCount(file, [0.42, 0.06, 0.68, 0.13], (r, g, b) => r >= 200 && g >= 200 && b >= 200).n;
      const cyan = boxCyan(f[0], [0, 0, 1, 1]), offCyan = boxCyan(offFiles[0], [0, 0, 1, 1]);
      const indicator = white(f[0]), offIndicator = white(offFiles[0]);
      console.log(`      run ${i + 1}, page 1: cell 0 mean ${fmt(one)}, cell 1 mean ${fmt(two)} (green ${green.n} of ${green.all}); cyan pixels ${cyan} (no mod ${offCyan}); white pixels of the indicator band ${indicator} (no mod ${offIndicator})`);
      if (!(one[0] > 2 * one[1] + 20 && one[2] > 2 * one[1] + 20)) p.push(`run ${i + 1}: cell 0 is not the magenta face (${fmt(one)})`);
      if (green.n < green.all * 0.3 || two[1] > 160) p.push(`run ${i + 1}: cell 1 is not the dark green face (${green.n} of ${green.all} green pixels, mean ${fmt(two)})`);
      if (cyan < offCyan + 500) p.push(`run ${i + 1}: the name picture (cyan) is not shown (${cyan} cyan pixels, no mod ${offCyan})`);
      if (indicator < offIndicator + 80) p.push(`run ${i + 1}: no indicator text (${indicator} white pixels, no mod ${offIndicator})`);
    }
    const clicked = boxMean(pointerFile, box(0));
    console.log(`      pointer run, after the click: cell 0 mean ${fmt(clicked)}`);
    if (!(clicked[0] > 2 * clicked[1] + 20 && clicked[2] > 2 * clicked[1] + 20)) p.push(`pointer run: after the click cell 0 is not the magenta face (${fmt(clicked)})`);
    const between = [1, 2].map((k) => [0, 1].map((c) => boxDifference(files[0][0], files[k][0], box(c))));
    console.log(`      page 1, run 1 vs runs 2 / 3 at cells 0 / 1: ${between.map((r) => r.map((d) => d?.toFixed(1)).join(' / ')).join(', ')}`);
    if (between.flat().some((d) => d === null || d > 10)) p.push('the mod runs disagree at cells 0 / 1 of page 1');
    // Back on the vanilla page: every cell of the grid as without the mod (the cursor on Kuina's cell 0 in both).
    const cellsOff = Object.keys(offTargets).map(Number);
    const vsOff = files.map((f) => cellsOff.map((c) => boxDifference(f[1], offFiles[1], box(c))));
    console.log(`      vanilla page after Z, run 1 vs no mod, worst cell: ${Math.max(...vsOff[0]).toFixed(1)}`);
    for (const [r, row] of vsOff.entries()) for (const [k, d] of row.entries()) if (d === null || d > 10) p.push(`run ${r + 1}: after Z, cell ${cellsOff[k]} differs from the no-mod page by ${d?.toFixed(1)}`);
  }
  return [p, { ...runs[0], seconds: [...runs, pointer, off].reduce((t, r) => t + r.seconds, 0) }];
});

// Z, UP x2 onto chara-pages:one (0x20, Zolo-based), A, DOWN, A (its second owned costume), A (support); the CPU's
// cursor on Crocodile: Z back to the vanilla page (P1 is done, state 5), A x3 (one press spare); the stage select's A on
// RANDOM.
const CHARA_PAGES_PICK_PAD = '+4.5:Z:0.1;+5.0:UP:0.1;+5.4:UP:0.1;+6.0:A:0.15;+7.2:DOWN:0.1;+7.8:A:0.15;+8.8:A:0.15;+10:Z:0.1;+11:A:0.15;+12:A:0.15;+13:A:0.15;+14:A:0.15;+17:A:0.15;+18:A:0.15';

gameTest('chara-pages-pick: on the runtime page, chara-pages:one (0x20) picked with its second costume reaches the battle as P1 +0xC 0x20 with the canonical packs of that costume; its costume list shows its own char_sel_x20.pac', async () => {
  const p = [];
  const { userData } = charaPagesRoot('chara-pages-pick');
  const env = { OPGA_TEST_ENTER: 'fighter_select', OPGA_TEST_FORCE: 'ko:p2@frames=300', OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_CHARA_PROBE: '60' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1000, pad: CHARA_PAGES_PICK_PAD, killMs: 120000, extraEnv: env });
  gameCommon(res, p);
  const out = res.output;
  const probe = charaProbe(out);
  const load = out.match(/^\[mods\] chara pages: P1 loads the costume pack of 0x20 chara-pages:one: BUFF\/char\/char_sel_x20\.pac into group 0x48 \(handle 0x[0-9A-F]+\)$/m);
  const into = out.match(/^\[mods\] chara pages: the costume pack of 0x20 \(entry attribute (0x[0-9A-F]+)\) is loaded into group 0x48$/m);
  console.log(`      ${charaPageLines(out).map((l) => `page ${l.page}`).join(', ') || 'no page'}; ${out.match(/^\[mods\] chara pages: A on .*$/m)?.[0] ?? 'no A line'}`);
  console.log(`      ${[...out.matchAll(/^\[mods\] chara pages: P\d shows .*$/gm)].map((m) => m[0]).join('; ') || 'no portrait line'}; ${out.match(/^\[mods\] chara pages: name plate lookup .*$/m)?.[0] ?? 'no name plate lookup'}`);
  console.log(`      ${load?.[0] ?? 'no pack load line'}; ${into?.[0] ?? 'no pack loaded line'}; ${out.match(/^\[mods\] chara pages: the costume list of .*$/m)?.[0] ?? 'no costume list line'}`);
  console.log(`      P1 +0xC ${probe.p1.id ?? '-'} costume ${probe.p1.costume ?? '-'} code ${probe.p1.code ?? '-'} model ${probe.p1.model ?? '-'}; requests ${probe.p1.requests.join(', ') || '-'}; P2 ${probe.p2.id ?? '-'} ${probe.p2.code ?? '-'}; ${res.seconds.toFixed(1)} s`);
  if (charaPageLines(out)[0]?.page !== 1) p.push('Z did not open page 1');
  if (!/^\[mods\] chara pages: A on cell 0 \(0x20\) of page 1$/m.test(out)) p.push('no "chara pages: A on cell 0 (0x20) of page 1" line');
  if (!load) p.push('no "P1 loads the costume pack of 0x20 chara-pages:one: BUFF/char/char_sel_x20.pac into group 0x48" line');
  if (!into) p.push('the costume pack of 0x20 was not loaded into group 0x48');
  if (!/^\[mods\] chara pages: the costume list of chara-pages:one shows group 0x48$/m.test(out)) p.push('the costume list did not show group 0x48');
  if (probe.p1.id !== '0x20' || probe.p1.code !== 'x20') p.push(`P1 is ${probe.p1.id} ${probe.p1.code}, not 0x20 x20`);
  const costume = probe.p1.costume;
  if (!costume || costume === '0x0') p.push(`P1 costume ${costume} (the second owned costume expected, not 0)`);
  const n = costume ? Number(probe.p1.model ?? costume) + 1 : null;
  if (!probe.p1.requests.some((r) => new RegExp(`^0x20 chara/x20(_e|_w|s)?_${n}p_a\\.pac$`).test(r))) p.push(`no request of chara/x20_${n}p_a.pac (${probe.p1.requests.join(', ')})`);
  if (!res.seen) p.push('no battle.end (ko:p2@frames=300)');
  return [p, res];
});

// P219: chara-costumes gives chara-pages:one seven costumes (c0-c4 its slots, Zolo's costumes 0-4; c5 / c6 past them
// with solid yellow / blue select pictures), so the costume picker takes its list. Z, UP x2, A opens the list (the
// pack loads); DOWN x6 walks c1-c4, then scrolls to c5 and c6; UP goes back to c5 on row 3. A capture 1.2 s after each
// step (the cross fade is over; at 0.8 s one run caught it half way): the portrait follows the costume on the cursor's
// row (the runtime pages' portrait of an extended fighter).
const CHARA_COSTUMES_PAD = '+4.5:Z:0.1;+5.2:UP:0.1;+5.6:UP:0.1;+6.2:A:0.15;+8.5:DOWN:0.1;+10:DOWN:0.1;+11.5:DOWN:0.1;+13:DOWN:0.1;+14.5:DOWN:0.1;+16:DOWN:0.1;+17.5:UP:0.1';
const CHARA_COSTUMES_TIMES = [8.2, 9.7, 11.2, 12.7, 14.2, 15.7, 17.2, 18.7];
// The costume and picture each capture shows.
const CHARA_COSTUMES_WANT = [['c0', '0x0'], ['c1', '0x1'], ['c2', '0x2'], ['c3', '0x3'], ['c4', '0x4'], ['c5', '0x10'], ['c6', '0x11'], ['c5', '0x10']];
// The portrait box clear of the labels and the cursor (above "Costume", and left of the label column below it).
const CHARA_PORTRAIT_BOXES = [[0.01, 0.17, 0.31, 0.31], [0.01, 0.39, 0.15, 0.72]];
const CHARA_COSTUME_ROWS = /^\[mods\] select\.costume_list: P1 chara-pages:one rows (\d+)-(\d+) of (\d+): (.*)$/gm;
const CHARA_COSTUME_PORTRAIT = /^\[mods\] chara pages: P1 portrait of chara-costumes:(\S+) \(row (\d+)\): group 0x48 picture (0x[0-9A-F]+)$/gm;
function portraitCount(file, test) {
  return CHARA_PORTRAIT_BOXES.reduce((t, b) => { const c = boxCount(file, b, test); return { n: t.n + c.n, all: t.all + c.all }; }, { n: 0, all: 0 });
}
function portraitDiff(a, b) {
  return CHARA_PORTRAIT_BOXES.reduce((t, box) => t + boxMeanDiff(a, b, box), 0) / CHARA_PORTRAIT_BOXES.length;
}

gameTest('chara-pages-costumes: chara-pages:one with seven costumes (chara-costumes) on the runtime page: the picker takes its list, and the portrait follows the costume on the cursor\'s row through DOWN x6 (c1-c4, the scroll to c5 and c6) and UP (c5), the same on three runs (P219)', async () => {
  const p = [];
  const root = makeGameRoot('chara-pages-costumes', 'chara-pages', ['chara-pages', 'chara-costumes'], { skipLogos: true, skipMovie: true });
  writeCharaPagesPictures(root.mods);
  const pictures = path.join(root.mods, 'chara-costumes', 'content', 'costumes', 'pictures');
  fs.mkdirSync(pictures, { recursive: true });
  fs.writeFileSync(path.join(pictures, 'c5.png'), solidPng(256, 256, [255, 255, 0, 255]));
  fs.writeFileSync(path.join(pictures, 'c6.png'), solidPng(256, 256, [0, 0, 255, 255]));
  writeDirectConfig(root.userData, ['chara-pages', 'chara-costumes']);
  const runs = [];
  for (let i = 0; i < 3; i++) {
    runs.push(await runGameTwice(root.userData, { headless: false, until: DIRECT_SELECT, shots: { prefix: `characostumes_${i}_`, times: CHARA_COSTUMES_TIMES },
      pad: CHARA_COSTUMES_PAD, killMs: 90000, extraEnv: { OPGA_TEST_ENTER: 'fighter_select' } }));
  }
  const yellow = (r, g, b) => r >= 170 && g >= 170 && b <= 80;
  const blue = (r, g, b) => b >= 170 && r <= 80 && g <= 80;
  const files = [];
  for (const [i, res] of runs.entries()) {
    gameCommon(res, p);
    if (!res.seen) { p.push(`run ${i + 1}: the character select was not entered`); continue; }
    const rows = [...res.output.matchAll(CHARA_COSTUME_ROWS)];
    // Consecutive repeats dropped (the first picture is written again when the game's own write moved the graph).
    const portraits = [...res.output.matchAll(CHARA_COSTUME_PORTRAIT)].map((m) => `${m[1]}:${m[3]}`).filter((v, k, all) => k === 0 || v !== all[k - 1]);
    const want = CHARA_COSTUMES_WANT.map(([c, pic]) => `${c}:${pic}`);
    console.log(`      run ${i + 1}: rows ${rows.map((m) => `${m[1]}-${m[2]} of ${m[3]}`).join(', ') || '-'}; portraits ${portraits.join(' ') || '-'}; ${res.seconds.toFixed(1)} s`);
    if (!rows.length || rows[0][1] !== '0' || rows[0][3] !== '7') p.push(`run ${i + 1}: the picker did not take chara-pages:one's list (rows 0-4 of 7 expected)`);
    if (rows.at(-1)?.[1] !== '2' || rows.at(-1)?.[2] !== '6') p.push(`run ${i + 1}: the window is not on rows 2-6 after DOWN x6`);
    if (portraits.join(' ') !== want.join(' ')) p.push(`run ${i + 1}: portraits ${portraits.join(' ')} (${want.join(' ')} expected)`);
    const shots = CHARA_COSTUMES_TIMES.map((t) => res.captured.find((f) => f.endsWith(`characostumes_${i}_${t}.png`)));
    if (shots.some((f) => !f)) { p.push(`run ${i + 1}: a capture is missing`); continue; }
    files.push(shots);
    const y = shots.map((f) => portraitCount(f, yellow)), b = shots.map((f) => portraitCount(f, blue));
    const steps = shots.slice(1).map((f, k) => portraitDiff(shots[k], f));
    console.log(`      run ${i + 1}: yellow ${y.map((c) => c.n).join('/')} blue ${b.map((c) => c.n).join('/')} of ${y[0].all}; step differences ${steps.map((v) => v.toFixed(1)).join(' / ')}`);
    for (const [k, [c]] of CHARA_COSTUMES_WANT.entries()) {
      const wantYellow = c === 'c5', wantBlue = c === 'c6';
      if (wantYellow !== (y[k].n > y[k].all * 0.5)) p.push(`run ${i + 1}, capture ${k} (${c}): yellow ${y[k].n} of ${y[k].all}`);
      if (wantBlue !== (b[k].n > b[k].all * 0.5)) p.push(`run ${i + 1}, capture ${k} (${c}): blue ${b[k].n} of ${b[k].all}`);
    }
    for (const [k, v] of steps.entries()) if (v < 3) p.push(`run ${i + 1}: the portrait did not change from capture ${k} to ${k + 1} (${v.toFixed(1)})`);
  }
  if (files.length === 3) {
    const between = [1, 2].map((r) => files[0].map((f, k) => portraitDiff(f, files[r][k])));
    console.log(`      run 1 vs runs 2 / 3, worst capture: ${between.map((row) => Math.max(...row).toFixed(1)).join(' / ')}`);
    if (between.flat().some((v) => v > 10)) p.push('the runs disagree in the portrait box');
  }
  return [p, { ...runs[0], seconds: runs.reduce((s, r) => s + r.seconds, 0) }];
});

gameTest('chara-pages-locked: A on the locked chara-pages:two (0x21, cell 1 of the runtime page) is refused as on a locked vanilla fighter: no costume list, no pack load within 4 s', async () => {
  const p = [];
  const { userData } = charaPagesRoot('chara-pages-locked');
  const A_LINE = /^\[mods\] chara pages: A on cell 1 \(-1, refused, locked 0x21\) of page 1$/m;
  const res = await runGameTwice(userData, { headless: true, until: A_LINE, afterMs: 4000, pad: '+4.5:Z:0.1;+5.2:UP:0.1;+6.2:A:0.15', killMs: 90000,
    extraEnv: { OPGA_TEST_ENTER: 'fighter_select' } });
  gameCommon(res, p);
  const out = res.output;
  console.log(`      ${charaPageLines(out).map((l) => `page ${l.page}`).join(', ') || 'no page'}; ${out.match(/^\[mods\] chara pages: A on .*$/m)?.[0] ?? 'no A line'}; ${res.seconds.toFixed(1)} s`);
  if (!res.seen) p.push('no "chara pages: A on cell 1 (-1, refused, locked 0x21) of page 1" line');
  if (/chara pages: P\d loads the costume pack of 0x21/.test(out)) p.push('the locked fighter\'s costume pack was loaded');
  if (/chara pages: the costume list of chara-pages:two/.test(out)) p.push('the locked fighter\'s costume list opened');
  return [p, res];
});

// ---- phase 6 step 2: a fighter on its own files (docs/mod-system-phase6.md I2, I3, step 2; fixture chara-files) ----
//   - chara-files (headless): versus:p1=chara-files:red (0x20, base luf): P1 +0xC 0x20 with the code "x20", requests
//     chara/x20_1p_c.pac, _a, _b, each read from the composed oga2.apf as chara-files' ("[mods] oga2.apf:/chara/x20_1p_a.pac
//     from chara-files"), a the derived pack (one entry operation), b the whole pack, c an alias of luf_1p_c; zbroken's a
//     not composed and served with luf_1p_a's bytes; ko:p2@frames=600, battle.end. A second run pauses and opens the
//     Command Chart (DIRECT_CHART_PAD): battle/pause/cmd_x20.pac_eng is read, served with Luffy's bytes.
//   - chara-look (windowed, three runs and one with vanilla:luf; stage 0xA, p2cpu=0, both fighters idle): the body of
//     pack a is painted magenta, so magenta pixels fill part of the fighter box 2 s after the round runs on the three
//     runs (agreeing) and none with Luffy.
function charaFilesRoot(name) {
  const root = makeGameRoot(name, 'chara-files', ['chara-files'], { skipLogos: true, skipMovie: true });
  writeCharaFiles(root.mods);
  writeDirectConfig(root.userData, ['chara-files']);
  return root;
}

gameTest('chara-files: versus:p1=chara-files:red loads chara/x20_1p_c / _a / _b from the mod under the canonical code; the Command Chart reads cmd_x20.pac_eng (Luffy\'s bytes)', async () => {
  const p = [];
  const { userData } = charaFilesRoot('chara-files');
  const env = { OPGA_TEST_ENTER: 'versus:p1=chara-files:red,p2=0', OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_CHARA_PROBE: String(CHARA_PROBE_FRAMES),
    OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 120000, extraEnv: env });
  const probe = charaProbe(res.output);
  charaCommon('chara-files', { res, probe }, p);
  const a = probe.p1;
  if (!/^\[test-entry\] p1 chara-files:red = 0x20$/m.test(res.output)) p.push('no "[test-entry] p1 chara-files:red = 0x20" line');
  if (a.id !== '0x20' || a.code !== 'x20') p.push(`P1 +0xC ${a.id} code ${a.code} (0x20 "x20" expected)`);
  const want = ['0x20 chara/x20_1p_c.pac', '0x20 chara/x20_1p_a.pac', '0x20 chara/x20_1p_b.pac'];
  if (a.requests.slice(0, 3).join(', ') !== want.join(', ')) p.push(`P1 requests ${a.requests.join(', ') || 'none'} (${want.join(', ')} expected)`);
  for (const text of ['[mods] character 0x20 chara-files:red: character.code = character.code_copy = x20',
    '[mods] character 0x20 chara-files:red: character.own_supports = vanilla:kjg vanilla:jon',
    '[mods] oga2.apf:/chara/x20_1p_c.pac from chara-files', '[mods] oga2.apf:/chara/x20_1p_a.pac from chara-files', '[mods] oga2.apf:/chara/x20_1p_b.pac from chara-files',
    '[mods] character 0x21 chara-files:tmpl: character.code = character.code_copy = x21',
    '[mods] character 0x22 chara-files:zbroken: files.a not composed; served with /chara/luf_1p_a.pac']) {
    if (!res.output.includes(text)) p.push(`no "${text}" line`);
  }
  const derived = res.output.match(/^\[mods\] character 0x20 chara-files:red: files\.a \/chara\/x20_1p_a\.pac composed from `vanilla:luf` \+ `red\.pack\.toml`, (\d+) bytes, FNV-1a 64 ([0-9A-F]{16}), 1 entry operation\(s\)$/m);
  if (!derived) p.push('no composed line of the derived pack a (1 entry operation)');
  if (!/^\[mods\] character 0x20 chara-files:red: files\.c \/chara\/x20_1p_c\.pac composed from `vanilla:luf`, \d+ bytes, an alias of \/chara\/luf_1p_c\.pac$/m.test(res.output)) p.push('no alias line of c');
  const aliases = res.output.match(/^\[mods\] character 0x20 chara-files:red: (\d+) file\(s\) of luf served under x20$/m);
  if (!aliases || Number(aliases[1]) < 35) p.push(`aliases of luf: ${aliases?.[1] ?? 'none'}`);
  if (!reportLine(res.report, 'error', 'chara-files', 'files.a /chara/x22_1p_a.pac is not served from the mod')) p.push('no report error for zbroken\'s a');
  // The Command Chart: the pause menu, A on its first entry.
  const chartLine = /^\[mods\] oga2\.apf:\/battle\/pause\/cmd_x20\.pac_eng from chara-files$/m;
  const chart = await runGameTwice(userData, { headless: true, until: chartLine, afterMs: 2500, pad: DIRECT_CHART_PAD, killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: 'versus:p1=chara-files:red,p2=0' } });
  gameCommon(chart, p);
  if (!chart.seen) p.push('chart run: battle/pause/cmd_x20.pac_eng was not read');
  console.log(`      chara-files: P1 ${a.id} "${a.code}", requests ${a.requests.join(', ')}; derived a ${derived?.[1] ?? '-'} bytes FNV ${derived?.[2] ?? '-'}; ${aliases?.[1] ?? '-'} aliases; chart ${chart.seen ? 'read' : 'not read'}; ${res.seconds.toFixed(1)} + ${chart.seconds.toFixed(1)} s`);
  return [p, { ...res, seconds: res.seconds + chart.seconds }];
});

// Magenta pixels (red.pack.toml paints luf_1p.gmf's textures RGB565 0xF81F / RGB5A3 0xFC1F) in the fighters' box.
const FIGHTER_BOX = [0.05, 0.15, 0.95, 0.9];
function boxMagenta(file, [fx0, fy0, fx1, fy1]) {
  const { width, height, channels, pixels } = readPng(file);
  const x0 = Math.floor(width * fx0), x1 = Math.ceil(width * fx1), y0 = Math.floor(height * fy0), y1 = Math.ceil(height * fy1);
  let magenta = 0;
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const i = (y * width + x) * channels, r = pixels[i], g = pixels[i + 1], b = pixels[i + 2];
      if (r >= g + 80 && b >= g + 80) magenta++;
    }
  }
  return { magenta, size: (x1 - x0) * (y1 - y0) };
}

gameTest('chara-look: chara-files:red draws its magenta body 2 s after the round runs on three runs, and vanilla:luf draws none', async () => {
  const p = [];
  const { userData } = charaFilesRoot('chara-look');
  const options = (prefix, p1) => ({ headless: false, until: ROUND_RUNS, shots: { prefix, times: [2] }, pad: '', killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: `versus:p1=${p1},p2=1,p2cpu=0,stage=0xA` } });
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runGameTwice(userData, options(`chara_look_${i}_`, 'chara-files:red')));
  const base = await runGameTwice(userData, options('chara_look_base_', '0'));
  const counts = [];
  for (const [label, res, prefix] of [...runs.map((r, i) => [`run ${i + 1}`, r, `chara_look_${i}_`]), ['vanilla:luf', base, 'chara_look_base_']]) {
    gameCommon(res, p);
    const file = res.captured.find((f) => f.endsWith(`${prefix}2.png`));
    if (!res.seen || !file) { p.push(`${label}: no capture 2 s after the round runs`); counts.push(null); continue; }
    const c = boxMagenta(file, FIGHTER_BOX);
    counts.push(c.magenta);
    console.log(`      ${label}: ${c.magenta} magenta of ${c.size} pixels in the fighter box; ${file}; ${res.seconds.toFixed(1)} s`);
  }
  const [r1, r2, r3, b] = counts;
  const own = [r1, r2, r3].filter((c) => c !== null);
  if (b === null || b > 100) p.push(`vanilla:luf: ${b} magenta pixels in the fighter box`);
  for (const [i, c] of [r1, r2, r3].entries()) if (c !== null && c < 1000) p.push(`run ${i + 1}: only ${c} magenta pixels in the fighter box`);
  if (own.length === 3) {
    const lo = Math.min(...own), hi = Math.max(...own);
    if (hi - lo > 0.15 * hi) p.push(`the three runs disagree: ${own.join(', ')} magenta pixels`);
  }
  return [p, { ...runs[0], seconds: [...runs, base].reduce((s, r) => s + r.seconds, 0) }];
});

// ---- phase 6 step 8: the Command Chart of an extended fighter (docs/mod-system-phase6.md I9, step 8; fixture chart-own) ----
//   - chart-own (windowed; stage 0xA, p2=1 p2cpu=0; DIRECT_CHART_PAD, a capture 4.5 s after the pause opens): three runs
//     of chart-own:own (names from lang/, drawn by the text service), one of vanilla:luf (its base), one of
//     chart-own:pack (command_chart a copy of vanilla:zor's file) and one of vanilla:zor. The chart opens on page 2: the
//     name column of the Super and Secret rows (CHART_NAME_BOXES) differs from the base's and agrees between the three
//     runs; the pack fighter's equals Zolo's; the stderr lines name the lang pictures served (19-23) and the boot line
//     and report warning the refused chart.own.3 ("Tornado Dash": no T in the pause font).
//   - chart-base (headless): chart-own:plain, neither role nor names: cmd_x22.pac_eng is read from the composed
//     oga2.apf (Luffy's bytes under the canonical name), the runtime sees the chart load into its group and draw (the
//     first name lookup) and serves no lang picture; no fault.
const CHART_NAME_BOXES = [[0.40, 0.355, 0.72, 0.565], [0.40, 0.715, 0.72, 0.77]];
const chartRoot = (name) => {
  const root = makeGameRoot(name, 'chart-own', ['chart-own'], { skipLogos: true, skipMovie: true });
  writeDirectConfig(root.userData, ['chart-own']);
  return root;
};
const chartEnter = (p1) => `versus:p1=${p1},p2=1,p2cpu=0,stage=0xA`;
const CHART_LOAD_LINE = (id, sid) => new RegExp(`^\\[mods\\] command chart ${id} ${sid}: loading battle/pause/cmd_x${id.slice(2).toLowerCase()}\\.pac_eng into group 0x[0-9A-F]+; (\\d+) name\\(s\\) from lang/$`, 'm');

gameTest('chart-own: the Command Chart of chart-own:own shows its lang/ names (three runs agree, the base\'s differ); chart-own:pack shows the names of its file (vanilla:zor\'s)', async () => {
  const p = [];
  const { userData } = chartRoot('chart-own');
  const options = (prefix, p1) => ({ headless: false, until: CHEATS_READY, shots: { prefix, times: [4.5] }, pad: DIRECT_CHART_PAD, killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: chartEnter(p1) } });
  // A capture of the window's frame only (the window was not on screen when it was taken: 160 x 28) is taken again once.
  const run = async (prefix, p1) => {
    const res = await runGameTwice(userData, options(prefix, p1));
    const file = res.captured.find((f) => f.endsWith(`${prefix}4.5.png`));
    if (!file || readPng(file).width >= 640) return res;
    console.log(`      ${prefix}4.5.png is ${readPng(file).width} px wide (the window was not captured); once more`);
    const again = await runGameTwice(userData, options(prefix, p1));
    return { ...again, seconds: again.seconds + res.seconds };
  };
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(['own', `run ${i + 1}`, await run(`chart_own_${i}_`, 'chart-own:own'), `chart_own_${i}_`]);
  runs.push(['base', 'vanilla:luf', await run('chart_own_luf_', '0'), 'chart_own_luf_']);
  runs.push(['pack', 'chart-own:pack', await run('chart_own_pack_', 'chart-own:pack'), 'chart_own_pack_']);
  runs.push(['zor', 'vanilla:zor', await run('chart_own_zor_', '1'), 'chart_own_zor_']);
  const files = {};
  for (const [kind, label, res, prefix] of runs) {
    gameCommon(res, p);
    const file = res.captured.find((f) => f.endsWith(`${prefix}4.5.png`));
    if (!res.seen || !file) { p.push(`${label}: no Command Chart capture (pause not reached)`); continue; }
    (files[kind] ??= []).push(file);
    console.log(`      ${label}: ${file}; ${res.seconds.toFixed(1)} s`);
  }
  const own = runs.filter((r) => r[0] === 'own').map((r) => r[2]);
  for (const [i, res] of own.entries()) {
    const load = res.output.match(CHART_LOAD_LINE('0x20', 'chart-own:own'));
    if (!load || load[1] !== '24') p.push(`run ${i + 1}: no load line with 24 lang names (${load?.[0] ?? 'none'})`);
    const served = [...res.output.matchAll(/^\[mods\] command chart 0x20 chart-own:own: name (\d+) from lang\/ "([^"]*)" \(text picture (0x[0-9A-F]+), record (0x[0-9A-F]+)\)$/gm)];
    const indexes = served.map((m) => Number(m[1])).sort((a, b) => a - b);
    if (i === 0) console.log(`      run ${i + 1}: lang names served ${served.map((m) => `${m[1]} "${m[2]}"`).join(', ') || 'none'}`);
    for (const want of [19, 20, 21, 22]) if (!indexes.includes(want)) p.push(`run ${i + 1}: name ${want} was not served from lang/`);
    if (indexes.some((n) => n === 3 || n > 24)) p.push(`run ${i + 1}: served indexes ${indexes.join(', ')}`);
    if (!/^\[mods\] command chart 0x20 chart-own:own: 24 name\(s\) from lang\/ \(0-2, 4-24\), the others from the base's file$/m.test(res.output)) p.push(`run ${i + 1}: no boot line of the 24 lang names`);
  }
  if (!reportLine(own[0]?.report ?? '', 'warning', 'chart-own', 'chart-own:own: lang key chart.own.3: the game\'s menu font has no \'T\'')) p.push('no report warning for chart.own.3');
  const pack = runs.find((r) => r[0] === 'pack')?.[2];
  if (pack) {
    if (!/^\[mods\] oga2\.apf:\/battle\/pause\/cmd_x21\.pac_eng from chart-own$/m.test(pack.output)) p.push('pack: cmd_x21.pac_eng was not read from the mod');
    const load = pack.output.match(CHART_LOAD_LINE('0x21', 'chart-own:pack'));
    if (!load || load[1] !== '0') p.push(`pack: no load line with 0 lang names (${load?.[0] ?? 'none'})`);
    if (/command chart 0x21 chart-own:pack: name \d+ from lang/.test(pack.output)) p.push('pack: a lang name was served');
  }
  const diff = (a, b) => CHART_NAME_BOXES.map((box) => boxDifference(a, b, box));
  const fmt = (d) => d.map((v) => (v === null ? '-' : v.toFixed(1))).join(' / ');
  if (files.own?.length === 3 && files.base?.length === 1) {
    for (const [i, f] of files.own.entries()) {
      const d = diff(f, files.base[0]);
      console.log(`      run ${i + 1} against vanilla:luf (Super names / Secret name): ${fmt(d)}`);
      if (d.some((v) => v === null || v < 8)) p.push(`run ${i + 1}: the name column differs from the base's by only ${fmt(d)}`);
    }
    for (const [i, j] of [[0, 1], [0, 2], [1, 2]]) {
      const d = diff(files.own[i], files.own[j]);
      console.log(`      run ${i + 1} against run ${j + 1}: ${fmt(d)}`);
      if (d.some((v) => v === null || v > 3)) p.push(`runs ${i + 1} and ${j + 1} disagree in the name column (${fmt(d)})`);
    }
  }
  if (files.pack?.length === 1 && files.zor?.length === 1) {
    const d = diff(files.pack[0], files.zor[0]);
    console.log(`      chart-own:pack against vanilla:zor: ${fmt(d)}`);
    if (d.some((v) => v === null || v > 3)) p.push(`chart-own:pack's names differ from vanilla:zor's (${fmt(d)})`);
    if (files.base?.length === 1) {
      const b = diff(files.pack[0], files.base[0]);
      console.log(`      chart-own:pack against vanilla:luf: ${fmt(b)}`);
      if (b.some((v) => v === null || v < 8)) p.push(`chart-own:pack's names equal the base's (${fmt(b)})`);
    }
  }
  return [p, { ...runs[0][2], seconds: runs.reduce((s, r) => s + r[2].seconds, 0) }];
});

gameTest('chart-base: chart-own:plain (no command_chart role, no lang names) opens its base\'s Command Chart: cmd_x22.pac_eng with Luffy\'s bytes, no lang picture, no fault', async () => {
  const p = [];
  const { userData } = chartRoot('chart-base');
  const drawn = /^\[mods\] command chart 0x22 chart-own:plain: the chart draws \(first name lookup: index \d+\)$/m;
  const res = await runGameTwice(userData, { headless: true, until: drawn, afterMs: 2500, pad: DIRECT_CHART_PAD, killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: chartEnter('chart-own:plain') } });
  gameCommon(res, p);
  const out = res.output;
  if (!/^\[test-entry\] p1 chart-own:plain = 0x22$/m.test(out)) p.push('no "[test-entry] p1 chart-own:plain = 0x22" line');
  if (!/^\[mods\] oga2\.apf:\/battle\/pause\/cmd_x22\.pac_eng from chart-own$/m.test(out)) p.push('cmd_x22.pac_eng was not read from the composed oga2.apf');
  const load = out.match(CHART_LOAD_LINE('0x22', 'chart-own:plain'));
  if (!load || load[1] !== '0') p.push(`no load line with 0 lang names (${load?.[0] ?? 'none'})`);
  if (!res.seen) p.push('the chart did not draw (no first name lookup)');
  if (/command chart 0x22 chart-own:plain: name \d+ from lang/.test(out)) p.push('a lang name was served');
  if (/command chart 0x22 chart-own:plain: \d+ name\(s\) from lang/.test(out)) p.push('a boot line gives plain lang names');
  const other = out.match(/^\[mods\] command chart 0x22 chart-own:plain: lookup of index .*$/m)?.[0];
  console.log(`      chart-base: ${load?.[0] ?? 'no load line'}; ${out.match(drawn)?.[0] ?? 'not drawn'}; ${other ?? 'no other lookup'}; ${res.seconds.toFixed(1)} s`);
  return [p, res];
});

// ---- phase 5 step 2: the reskinned stage in the game ----

const RESKIN_ENTER = 'versus:stage=stage-reskin:docks';
const ROUND_RUNS = /^\[test-entry\] versus: the round is running$/m;
function reskinRoot(name) {
  const root = makeGameRoot(name, 'stage-reskin', ['stage-reskin'], { skipLogos: true, skipMovie: true });
  fs.writeFileSync(path.join(root.mods, 'stage-reskin', 'content', 'stages', 'docks', 'icon.png'), solidPng(8, 8, [255, 0, 255, 255]));
  writeDirectConfig(root.userData, ['stage-reskin']);
  return root;
}

gameTest('stage-reskin: versus:stage=stage-reskin:docks loads stage/x40_0.pac and x40_9.pac from the composed oga2.apf, plays bgm_tours on slot 0, lights as arb_a; 0x41\'s bad pack edit keeps fsm_a\'s file', async () => {
  const p = [];
  const { userData } = reskinRoot('stage-reskin');
  const env = { OPGA_TEST_ENTER: RESKIN_ENTER, OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_STAGE_PROBE: String(STAGE_PROBE_FRAMES),
    OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 120000, extraEnv: env });
  const probe = stageProbe(res.output);
  stageCommon('0x40', { res, probe }, '0x40', p);
  const out = res.output.split(/\r?\n/);
  const has = (text) => out.includes(text);
  for (const text of ['[test-entry] stage stage-reskin:docks = 0x40', '[mods] stage 0x40 stage-reskin:docks: stage.files slot 0 = stage/x40_0.pac',
    '[mods] stage 0x40 stage-reskin:docks: stage.files slot 3 = stage/x40_9.pac', '[mods] stage 0x40 stage-reskin:docks: stage.code = x40',
    '[mods] stage 0x40 stage-reskin:docks: stage.enemy_spawn_points = 2 point(s)', '[mods] oga2.apf:/stage/x40_0.pac from stage-reskin',
    '[mods] oga2.apf:/stage/x40_9.pac from stage-reskin', '[mods] stage 0x41 stage-reskin:zbroken: files.main not composed; stage.files keeps stage/fsm_a_0.pac']) {
    if (!has(text)) p.push(`no line "${text}"`);
  }
  if (!registryLine('stage', '0x40', 'stage-reskin:docks', 'assigned').test(res.output)) p.push('no "[mods] registry stage 0x40 = stage-reskin:docks (assigned" line');
  const derived = res.output.match(/^\[mods\] stage 0x40 stage-reskin:docks: files\.main \/stage\/x40_0\.pac composed from `vanilla:arb_a` \+ `floor\.pack\.toml`, (\d+) bytes, FNV-1a 64 ([0-9A-F]{16}), 2 entry operation\(s\)$/m);
  if (!derived) p.push('no "files.main /stage/x40_0.pac composed from ..." line');
  if (!probe.requests.includes('0x40 0 stage/x40_0.pac') || !probe.requests.includes('0x40 3 stage/x40_9.pac')) p.push(`the loader asked for ${probe.requests.join(', ') || 'nothing'}`);
  if (!probe.files?.startsWith('0 "stage/x40_0.pac"') || !probe.files.includes('3 "stage/x40_9.pac"')) p.push(`stage.files of 0x40: ${probe.files}`);
  if (probe.light !== '255 255 255 255') p.push(`light colour ${probe.light}, not arb_a's 255 255 255 255`);
  if (!probe.same?.includes('0xA')) p.push(`the hook slots equal ${probe.same?.join(' ') ?? '-'}, not arb_a's`);
  const track = res.output.match(/^\[mods\] battle probe stage\.music track (0x[0-9A-F]+)/m)?.[1];
  if (track !== '0x80BF') p.push(`stage.music track ${track}, not bgm_tours 0x80BF`);
  const slots = streamSlots(res.output);
  if (!slots.some((s) => s.slot === 0 && s.file === '0x80BF')) p.push(`no AX voice of slot 0 playing 0x80BF (${slots.map((s) => `${s.slot}:${s.file}`).join(', ')})`);
  if (slots.some((s) => s.file === '0x808F')) p.push('arb_a\'s own track 0x808F played');
  if (!/- \*\*error\*\* `stage-reskin`: .*zbroken\/stage\.toml files\.main: \/stage\/x41_0\.pac of stage-reskin:zbroken is not composed/.test(res.report)) p.push('no report error for 0x41\'s refused pack edit');
  const docks = stageRow(res.report, 'stage-reskin:docks');
  if (!docks?.[3]?.startsWith('`stage/x40_0.pac` from `vanilla:arb_a` + `floor.pack.toml`, composed (')) p.push(`report Stages main cell: ${docks?.[3]}`);
  console.log(`      stage-reskin: derived x40_0.pac ${derived?.[1] ?? '-'} bytes FNV ${derived?.[2] ?? '-'}; requests ${probe.requests.join(', ')}; track ${track}; ` +
    `slot 0 ${slots.filter((s) => s.slot === 0).map((s) => s.file).join(' ')}; light ${probe.light}; ${res.seconds.toFixed(1)} s`);
  return [p, res];
});

// Magenta floor pixels (the fixture paints arb_field.gmf's textures RGB565 0xF81F) in the lower middle of the capture.
// arb_a's tornado covers the middle of the floor once it spawns (P186: one capture at 3 s counted 245k, 249k and 328k
// on three runs). StageArb::UpdateTornado 800B3838 rolls its first delay as ((rand() & 0x7FFF) % 7 + 3) * 60 stage
// frames (800B3860-800B38A8), counted only while the round plays (StageMan +8 bit 0x800 clear, cleared by
// Stage::ResetForNextRound at 8005E3B8 from BattleMain::Init), so it never shows before 3 s of play. The case captures
// at 1, 1.5 and 2 s after the round runs, before the earliest tornado, and counts a pixel that is magenta in any of the
// three (the fighters stand still; the union also covers the thin drifting haze). Six runs counted 352.5k-353.0k.
const FLOOR_BOX = [0.1, 0.55, 0.9, 0.95];
const FLOOR_SHOTS = [1, 1.5, 2];
function floorMagenta(files) {
  let union = null, size = 0, width = 0;
  const each = [];
  for (const file of files) {
    const png = readPng(file);
    const [fx0, fy0, fx1, fy1] = FLOOR_BOX;
    const x0 = Math.floor(png.width * fx0), x1 = Math.ceil(png.width * fx1), y0 = Math.floor(png.height * fy0), y1 = Math.ceil(png.height * fy1);
    if (union === null) { width = png.width; size = (x1 - x0) * (y1 - y0); union = new Uint8Array(png.width * png.height); }
    if (png.width !== width) return null;
    let magenta = 0;
    for (let y = y0; y < y1; y++) {
      for (let x = x0; x < x1; x++) {
        const i = (y * png.width + x) * png.channels, r = png.pixels[i], g = png.pixels[i + 1], b = png.pixels[i + 2];
        if (r >= g + 60 && b >= g + 60) { magenta++; union[y * png.width + x] = 1; }
      }
    }
    each.push(magenta);
  }
  return { magenta: union ? union.reduce((s, v) => s + v, 0) : 0, each, size };
}

gameTest('stage-reskin-look: the reskinned floor draws magenta 1-2 s after the round runs on three runs, and arb_a (0xA) draws none', async () => {
  const p = [];
  const { userData } = reskinRoot('stage-reskin-look');
  const options = (prefix, stage) => ({ headless: false, until: ROUND_RUNS, shots: { prefix, times: FLOOR_SHOTS }, pad: '', killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: `versus:stage=${stage},p2cpu=0` } });  // both fighters human and idle: a still scene
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runGameTwice(userData, options(`reskin_${i}_`, 'stage-reskin:docks')));
  const base = await runGameTwice(userData, options('reskin_base_', '0xA'));
  const counts = [];
  for (const [label, res, prefix] of [...runs.map((r, i) => [`run ${i + 1}`, r, `reskin_${i}_`]), ['0xA', base, 'reskin_base_']]) {
    gameCommon(res, p);
    const files = FLOOR_SHOTS.map((s) => res.captured.find((f) => f.endsWith(`${prefix}${s}.png`)));
    if (!res.seen || files.some((f) => !f)) { p.push(`${label}: not every capture ${FLOOR_SHOTS.join(' / ')} s after the round runs`); counts.push(null); continue; }
    const c = floorMagenta(files);
    if (!c) { p.push(`${label}: capture sizes differ`); counts.push(null); continue; }
    counts.push(c.magenta);
    console.log(`      ${label}: ${c.magenta} magenta of ${c.size} pixels in the floor box in any capture (each ${c.each.join(' / ')}); ${files[0]}; ${res.seconds.toFixed(1)} s`);
  }
  const [r1, r2, r3, b] = counts;
  const reskin = [r1, r2, r3].filter((c) => c !== null);
  if (b === null || b > 200) p.push(`arb_a (0xA): ${b} magenta pixels in the floor box`);
  for (const [i, c] of [r1, r2, r3].entries()) if (c !== null && c < 20000) p.push(`run ${i + 1}: only ${c} magenta pixels in the floor box`);
  if (reskin.length === 3) {
    const lo = Math.min(...reskin), hi = Math.max(...reskin);
    if (hi - lo > 0.02 * hi) p.push(`the three runs disagree: ${reskin.join(', ')} magenta pixels`);
  }
  return [p, { ...runs[0], seconds: [...runs, base].reduce((s, r) => s + r.seconds, 0) }];
});

// ---- phase 5 step 7: a collision built by tools/hsdc.mjs (docs/mod-system-phase5.md step 7, design 18.2 R4b) ----
// Fixture stage-collision: stage-collision:raised (0x40, base vanilla:arb_a) whose files.main is arb_a's pack with
// arb_a_hit.hsd replaced by the file this case writes: the disc's arb_a_hit.hsd exported to OBJ by hsdc, every vertex
// 2.0 higher, every face whose centroid lies at x below COLLISION_CUT dropped (the mesh ends there), built back like
// arb_a. Both fighters are human and idle (p2cpu=0): P1 starts at (3, 0), on the raised floor; P2 at (-3, 0), past the
// cut mesh's edge, where arb_a has floor, so P2 falls at the round start and rings out (the pad script has no stick and
// the D-pad does not walk, so nobody is moved). The fighter probe logs both every 20 fight frames; the same run on
// arb_a (0xA) is the base.
const COLLISION_FRAMES = Array.from({ length: 29 }, (_, i) => Math.max(1, 20 * i));   // 1, 20, 40 ... 560
const COLLISION_CUT = -1.0;
const RING_OUT = -300;   // CharaAction::RingOutMain 8002BFD0: 300 damage out of water (vault references/stage-collision)
function collisionFighters(out) {
  const at = {};
  for (const m of out.matchAll(/^\[stage-probe\] fighters at fight frame (\d+): P1 (\S+) (\S+) (\S+), P2 (\S+) (\S+) (\S+)$/gm)) {
    at[Number(m[1])] = { p1: [Number(m[2]), Number(m[3]), Number(m[4])], p2: [Number(m[5]), Number(m[6]), Number(m[7])] };
  }
  return at;
}
function collisionFile() {
  const vanilla = hsdc.read(hsdc.loadSource('vanilla:arb_a', APF));
  const cut = (g) => ({ ...g, faces: g.faces.filter((f) => f.vi.reduce((s, v) => s + g.verts[v][0], 0) / f.vi.length >= COLLISION_CUT), sub: g.sub.map(cut) });
  const obj = hsdc.toObj(cut(hsdc.raise(hsdc.geometry(vanilla), 2.0)), 'vanilla:arb_a');
  return { built: hsdc.build(hsdc.fromObj(obj).root, vanilla), vanilla };
}
async function collisionRun(name, stage, built) {
  const { userData, mods } = makeGameRoot(name, 'stage-collision', ['stage-collision'], { skipLogos: true, skipMovie: true });
  fs.writeFileSync(path.join(mods, 'stage-collision', 'content', 'stages', 'raised', 'arb_a_hit.hsd'), built);
  writeDirectConfig(userData, ['stage-collision']);
  const env = { OPGA_TEST_ENTER: `versus:stage=${stage},p2cpu=0`, OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_FIGHTER_PROBE: COLLISION_FRAMES.join(','),
    OPGA_TEST_STAGE_PROBE: String(STAGE_PROBE_FRAMES), OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1000, pad: '', killMs: 120000, extraEnv: env });
  return { res, at: collisionFighters(res.output), probe: stageProbe(res.output), damage: probeDamage(res.output) };
}

gameTest('stage-collision: stage-collision:raised (0x40, base arb_a) plays on a collision hsdc built from arb_a\'s mesh: P1 stands 2.0 higher than on arb_a at fight frame 120, P2 falls past the cut mesh\'s edge where arb_a has floor and rings out', async () => {
  const p = [];
  const file = collisionFile();
  const built = hsdc.read(file.built);
  const base = await collisionRun('stage-collision-0a', '0xA', file.built);
  const mod = await collisionRun('stage-collision', '0x40', file.built);
  const fmt = (v) => (v ? v.map((x) => x.toFixed(3)).join(' ') : '-');
  const minY = (at, who) => Math.min(...Object.values(at).map((f) => f[who][1]));
  for (const [label, r] of [['arb_a', base], ['raised', mod]]) {
    gameCommon(r.res, p);
    if (!r.res.seen) p.push(`${label}: no battle.end (ko:p2@frames=600)`);
    if (!/ko P2 \(frames 600/.test(r.res.output)) p.push(`${label}: no "[test-entry] force: ko P2 (frames 600" line`);
    if (Object.keys(r.at).length !== COLLISION_FRAMES.length) p.push(`${label}: ${Object.keys(r.at).length} fighter probe lines, ${COLLISION_FRAMES.length} expected`);
    const rings = r.damage.filter((d) => d.amount === RING_OUT).map((d) => `P${d.player}`);
    console.log(`      ${label}: P1 at 120 ${fmt(r.at[120]?.p1)}, lowest y ${minY(r.at, 'p1').toFixed(3)}; P2 at 1 ${fmt(r.at[1]?.p2)}, at 120 ${fmt(r.at[120]?.p2)}, ` +
      `lowest y ${minY(r.at, 'p2').toFixed(3)}; ring-outs (-300) ${rings.join(' ') || 'none'}; ${r.res.seconds.toFixed(1)} s`);
  }
  if (!p.length) {
    const a = base.at, b = mod.at;
    const dy = b[120].p1[1] - a[120].p1[1];
    if (Math.abs(dy - 2.0) > 0.05) p.push(`P1 y at fight frame 120: ${b[120].p1[1].toFixed(3)} on 0x40, ${a[120].p1[1].toFixed(3)} on arb_a (2.0 higher expected)`);
    if (Math.abs(b[120].p1[0] - a[120].p1[0]) > 0.05 || Math.abs(b[120].p1[2] - a[120].p1[2]) > 0.05) p.push(`P1 stands at ${fmt(b[120].p1)} on 0x40, ${fmt(a[120].p1)} on arb_a`);
    if (Math.abs(minY(b, 'p1') - b[120].p1[1]) > 0.05) p.push(`P1 left the raised floor on 0x40 (lowest y ${minY(b, 'p1').toFixed(3)})`);
    // arb_a has floor where P2 starts: P2 stays there and takes no ring-out.
    if (Math.abs(minY(a, 'p2') - a[1].p2[1]) > 0.05 || base.damage.some((d) => d.amount === RING_OUT)) p.push(`P2 did not stand still on arb_a (lowest y ${minY(a, 'p2').toFixed(3)}, start ${fmt(a[1].p2)})`);
    if (!(a[1].p2[0] < COLLISION_CUT)) p.push(`P2 starts at x ${a[1].p2[0]} on arb_a, not past the cut (${COLLISION_CUT})`);
    if (!(minY(b, 'p2') < -5)) p.push(`P2's lowest y on 0x40 is ${minY(b, 'p2').toFixed(3)} (below -5 expected: arb_a's ring-out height is -6)`);
    if (!mod.damage.some((d) => d.player === 2 && d.amount === RING_OUT)) p.push('no ring-out damage (-300) for P2 on 0x40');
    if (mod.damage.some((d) => d.player === 1 && d.amount === RING_OUT)) p.push('P1 rang out on 0x40');
    // The tool's own query of the built file agrees with what the game did.
    const q1 = hsdc.query(built, a[120].p1[0], a[120].p1[2]), v1 = hsdc.query(file.vanilla, a[120].p1[0], a[120].p1[2]);
    if (!q1 || !v1 || Math.abs(q1.height - v1.height - 2.0) > 0.001) p.push(`hsdc query at P1's start: ${q1?.height} built, ${v1?.height} vanilla`);
    if (hsdc.query(built, a[1].p2[0], a[1].p2[2]) !== null || hsdc.query(file.vanilla, a[1].p2[0], a[1].p2[2]) === null) p.push('hsdc query at P2\'s start: the built file has floor there or arb_a has none');
  }
  const out = mod.res.output;
  if (!registryLine('stage', '0x40', 'stage-collision:raised', 'assigned').test(out)) p.push('no "[mods] registry stage 0x40 = stage-collision:raised (assigned" line');
  if (!/^\[mods\] stage 0x40 stage-collision:raised: files\.main \/stage\/x40_0\.pac composed from `vanilla:arb_a` \+ `collision\.pack\.toml`, \d+ bytes, FNV-1a 64 [0-9A-F]{16}, 1 entry operation\(s\)$/m.test(out)) p.push('no "files.main /stage/x40_0.pac composed ... 1 entry operation(s)" line');
  if (!out.split(/\r?\n/).includes('[mods] oga2.apf:/stage/x40_0.pac from stage-collision')) p.push('no "[mods] oga2.apf:/stage/x40_0.pac from stage-collision" line');
  if (!mod.probe.requests.includes('0x40 0 stage/x40_0.pac')) p.push(`the loader asked for ${mod.probe.requests.join(', ') || 'nothing'}`);
  if (!mod.probe.same?.includes('0xA')) p.push(`the hook slots equal ${mod.probe.same?.join(' ') ?? '-'}, not arb_a's`);
  if (/\*\*error\*\* `stage-collision`/.test(mod.res.report)) p.push('the report has an error of stage-collision');
  console.log(`      built collision ${file.built.length} bytes (arb_a ${hsdc.write(file.vanilla).length}); ${built.hdr.readUInt16BE(0x30)} faces, ${built.cell.length} cells`);
  return [p, { ...mod.res, seconds: base.res.seconds + mod.res.seconds }];
});

// ---- phase 5 step 3: stage slot providers 0-5 (docs/mod-system-phase5.md H7, H8; mods/stage_slots.h) ----
// Fixture stage-script: stage-script:arena (0x40, base vanilla:arb_a) with script providers on its six slots, each calling
// vanilla(), and a stage.update provider keyed vanilla:fsm_a. Direct entry versus:stage=<id>, headless.
const STAGE_SCRIPT_LOADED = /^\[mod:stage-script\] loaded: stage\.load true, stage\.init true, stage\.handle_event true, stage\.exit true, stage\.update true, stage\.draw true$/m;
const STAGE_HOOKS_PROBE = 'rows:stage.hooks:0-0x22';
// "[mods] table probe (after the DOL load) rows stage.hooks row 0x.. copy <hex> dol <hex>" -> { row: { copy, dol } }.
function hookRows(out) {
  const rows = {};
  for (const m of out.matchAll(/^\[mods\] table probe \(after the DOL load\) rows stage\.hooks row (0x[0-9A-F]+) copy ([0-9A-F]+|unreadable) dol ([0-9A-F]+|unreadable)$/gm)) {
    rows[Number(m[1])] = { copy: m[2], dol: m[3] };
  }
  return rows;
}
const recordWords = (hex) => (hex && hex.length === 0x4C * 2 ? Array.from({ length: 19 }, (_, k) => hex.slice(k * 8, k * 8 + 8)) : null);
async function stageScriptRun(name, stage, { until, afterMs = 1000, frames = 600, probe = false, fixture = 'stage-script' } = {}) {
  const enabled = fixture ? ['stage-script'] : [];
  const { userData } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: `versus:stage=${stage}`, OPGA_TEST_FORCE: `ko:p2@frames=${frames}`, OPGA_TEST_BATTLE_PROBE: '1' };
  if (probe) env.OPGA_TEST_TABLE_PROBE = STAGE_HOOKS_PROBE;
  return runGameTwice(userData, { headless: true, until, afterMs, pad: '', killMs: 120000, extraEnv: env });
}
const modLines = (out) => out.split(/\r?\n/).filter((l) => l.startsWith('[mod:stage-script] ')).map((l) => l.slice('[mod:stage-script] '.length));

gameTest('stage-script: the six script providers of stage-script:arena (0x40, base arb_a) run for every call of its slots and call vanilla() (arb_a\'s function) each time; record 0x40 of the copy holds the thunks, record 0 one, every other record is the DOL\'s', async () => {
  const p = [];
  const res = await stageScriptRun('stage-script', '0x40', { until: /^\[stage-slots\] exit of stage-script:arena /m, probe: true });
  gameCommon(res, p);
  const out = res.output, lines = modLines(out);
  if (!STAGE_SCRIPT_LOADED.test(out)) p.push('no load line of stage-script');
  if (!registryLine('stage', '0x40', 'stage-script:arena', 'assigned').test(out)) p.push('no "[mods] registry stage 0x40 = stage-script:arena (assigned" line');
  const installed = [...out.matchAll(/^\[mods\] stage slot: (stage\.\w+) (\S+) \((0x[0-9A-F]+)\) slot (\d+) by stage-script: thunk (0x[0-9A-F]{8}) in record 0x[0-9A-F]{8} \(was (0x[0-9A-F]{8})\)$/gm)]
    .map((m) => ({ point: m[1], stage: m[2], id: m[3], slot: Number(m[4]), thunk: m[5], was: m[6] }));
  if (installed.length !== 7 || !/^\[mods\] stage slots: 7 thunk\(s\) written into the stage\.hooks copy$/m.test(out)) p.push(`${installed.length} stage slot lines (7 expected)`);
  if (!BATTLE_OVER.test(out)) p.push('no battle.end (ko:p2@frames=600)');
  // The script's own log: load, init once; the events; Update and Draw counts equal the runtime's; exit once, after battle.end.
  const count = (re) => lines.filter((l) => re.test(l)).length;
  if (count(/^load stage-script:arena id 0x40 stage_man 0x[0-9A-F]+ work 0x[0-9A-F]+$/) !== 1) p.push('load was not logged once with id 0x40');
  if (count(/^init stage-script:arena id 0x40$/) !== 1) p.push('init was not logged once');
  const events = lines.filter((l) => /^event \d+ at update \d+$/.test(l)).map((l) => Number(l.split(' ')[1]));
  if (events.filter((e) => e === 1).length !== 1 || !events.includes(6) || events.some((e) => e < 1 || e > 7)) p.push(`events ${events.join(' ')} (1 once, 6, nothing outside 1-7)`);
  if (lines.some((l) => l.startsWith('update: frame '))) p.push(`the frame field differed from the script's count: ${lines.find((l) => l.startsWith('update: frame '))}`);
  if (lines.some((l) => l.startsWith('fsm_a update'))) p.push('the vanilla:fsm_a provider ran on 0x40');
  const exit = lines.find((l) => l.startsWith('exit stage-script:arena: '));
  const m = exit?.match(/^exit stage-script:arena: load (\d+), init (\d+), events (\d+) \(([\d ]*)\), update (\d+), draw (\d+)$/);
  const runtime = out.match(/^\[stage-slots\] exit of stage-script:arena \(0x40\): load (\d+)\/(\d+), init (\d+)\/(\d+), handle_event (\d+)\/(\d+), exit (\d+)\/(\d+), update (\d+)\/(\d+), draw (\d+)\/(\d+) \(calls \/ vanilla\)$/m);
  console.log(`      script: ${exit ?? 'no exit line'}; runtime: ${runtime?.[0].replace(/^\[stage-slots\] /, '') ?? 'no exit line'}; ${res.seconds.toFixed(1)} s`);
  if (!m) p.push('no exit line of the script');
  if (!runtime) p.push('no "[stage-slots] exit of stage-script:arena" line');
  if (m && runtime) {
    const r = runtime.slice(1).map(Number);
    for (let i = 0; i < 12; i += 2) if (r[i] !== r[i + 1]) p.push(`slot ${i / 2}: ${r[i]} calls, ${r[i + 1]} vanilla()`);
    if (Number(m[1]) !== 1 || r[0] !== 1 || Number(m[2]) !== 1 || r[2] !== 1 || r[6] !== 1) p.push(`load ${m[1]} / init ${m[2]} / exit ${r[6]} (1 each)`);
    if (Number(m[3]) !== r[4] || Number(m[5]) !== r[8] || Number(m[6]) !== r[10]) p.push('the script\'s counts differ from the runtime\'s');
    if (r[8] < 600 || r[10] < 600) p.push(`update ${r[8]} / draw ${r[10]} calls (600 fight frames at least)`);
  }
  if (out.indexOf('[mod:stage-script] exit ') < out.search(BATTLE_OVER)) p.push('exit ran before battle.end');
  const row = scriptRow(res.report, 'stage-script');
  if (!row || row[5] !== 'running') p.push(`the Scripts row of stage-script is ${row?.[5] ?? 'missing'}`);
  // The copy: record 0 slot 4 and record 0x40 (row 0x22) slots 0-5 hold the thunks, everything else the DOL's words
  // (record 0x40: arb_a's, row 0xA of the DOL).
  const rows = hookRows(out);
  const thunkOf = (stage, slot) => installed.find((i) => i.stage === stage && i.slot === slot)?.thunk.slice(2);
  for (let r = 1; r <= 0x21; r++) if (!rows[r] || rows[r].copy !== rows[r].dol) p.push(`stage.hooks row 0x${r.toString(16)}: the copy differs from the DOL`);
  const fsm = recordWords(rows[0]?.copy), fsmDol = recordWords(rows[0]?.dol);
  if (!fsm || !fsmDol || fsm.some((w, k) => (k === 5 ? w !== thunkOf('vanilla:fsm_a', 4) : w !== fsmDol[k]))) p.push(`stage.hooks row 0: ${rows[0]?.copy ?? 'missing'} (the DOL's with slot 4 = the thunk)`);
  const ext = recordWords(rows[0x22]?.copy), arb = recordWords(rows[0xA]?.dol);
  if (!ext || !arb || ext[0] !== '00000040' || ext.some((w, k) => k >= 1 && (k <= 6 ? w !== thunkOf('stage-script:arena', k - 1) : w !== arb[k]))) p.push(`stage.hooks row 0x22: ${rows[0x22]?.copy ?? 'missing'} (0x40, thunks in slots 0-5, arb_a's slots 6-17)`);
  if (installed.some((i) => i.stage === 'stage-script:arena' && i.was !== `0x${arb?.[i.slot + 1]}`)) p.push('a saved word of 0x40 is not arb_a\'s');
  return [p, res];
});

gameTest('stage-script-vanilla: the stage.update provider keyed vanilla:fsm_a runs on versus:stage=0 and not on stage 1 (fsm_b)', async () => {
  const p = [];
  const fsmA = await stageScriptRun('stage-script-fsm-a', '0', { until: BATTLE_OVER, frames: 120, afterMs: 500 });
  const fsmB = await stageScriptRun('stage-script-fsm-b', '1', { until: BATTLE_OVER, frames: 120, afterMs: 500 });
  for (const [label, res] of [['stage 0', fsmA], ['stage 1', fsmB]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: no battle.end (ko:p2@frames=120)`);
    if (!/^\[mods\] stage slot: stage\.update vanilla:fsm_a \(0x0\) slot 4 by stage-script: thunk 0x[0-9A-F]{8} in record 0x[0-9A-F]{8} \(was 0x800668A4\)$/m.test(res.output)) p.push(`${label}: no thunk in record 0 slot 4 (was 0x800668A4)`);
    if (modLines(res.output).some((l) => /^(load|init|event|update frame|exit) /.test(l))) p.push(`${label}: a provider of stage-script:arena ran`);
  }
  const a = modLines(fsmA.output).filter((l) => l.startsWith('fsm_a update '));
  const b = modLines(fsmB.output).filter((l) => l.startsWith('fsm_a update '));
  console.log(`      stage 0: ${a.join('; ') || 'no fsm_a line'} (${fsmA.seconds.toFixed(1)} s); stage 1: ${b.length} fsm_a line(s) (${fsmB.seconds.toFixed(1)} s)`);
  if (!a.includes('fsm_a update 1 (vanilla:fsm_a id 0x0 frame 1)')) p.push('stage 0: the fsm_a provider did not run (no "fsm_a update 1 (vanilla:fsm_a id 0x0 frame 1)")');
  if (b.length) p.push(`stage 1: the fsm_a provider ran (${b[0]})`);
  return [p, { ...fsmA, seconds: fsmA.seconds + fsmB.seconds }];
});

gameTest('stage-slots-identity: with no stage provider nothing is written, every record of the stage.hooks copy is the DOL\'s', async () => {
  const p = [];
  const res = await stageScriptRun('stage-slots-identity', '0x0', { fixture: null, probe: true, afterMs: 300,
    until: /^\[mods\] table probe \(after the DOL load\) rows stage\.hooks row 0x22 /m });
  gameCommon(res, p);
  if (!/^\[mods\] stage slots: 0 thunk\(s\) written into the stage\.hooks copy$/m.test(res.output)) p.push('no "[mods] stage slots: 0 thunk(s) written" line');
  if (/^\[mods\] thunk \d+ 0x[0-9A-F]{8} for runtime:stage-slots /m.test(res.output)) p.push('a thunk of runtime:stage-slots was taken');
  if (/ for runtime:stage-gimmicks /.test(res.output) || /^\[gimmicks\] /m.test(res.output)) p.push('a gimmick thunk was taken or registered (phase 5 step 5)');
  const rows = hookRows(res.output);
  const differ = [];
  for (let r = 0; r <= 0x21; r++) if (!rows[r] || rows[r].copy !== rows[r].dol) differ.push(`0x${r.toString(16)}`);
  console.log(`      rows 0-0x21: ${0x22 - differ.length} of 34 equal the DOL${differ.length ? ` (differ: ${differ.join(' ')})` : ''}; ${res.seconds.toFixed(1)} s`);
  if (differ.length) p.push(`stage.hooks rows ${differ.join(' ')} differ from the DOL`);
  return [p, res];
});

// ---- phase 5 step 5: gimmick callbacks on existing types (docs/mod-system-phase5.md H9; mods/stage_gimmicks.h) ----
// Fixture stage-gimmick: stage-gimmick:deck (0x40, base vanilla:brt_a) with gimmicks on brt_a's pack types; the script's
// update calls vanilla() and counts per object against the stage's Update frame. Direct entry versus:stage=<id>, headless.
const gimmickLines = (out) => out.split(/\r?\n/).filter((l) => l.startsWith('[mod:stage-gimmick] ')).map((l) => l.slice('[mod:stage-gimmick] '.length));
async function stageGimmickRun(name, stage, { fixture = 'stage-gimmick', until, frames = 600, afterMs = 1000, types = '' } = {}) {
  const enabled = fixture ? ['stage-gimmick'] : [];
  const { userData } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: `versus:stage=${stage}`, OPGA_TEST_FORCE: `ko:p2@frames=${frames}`, OPGA_TEST_BATTLE_PROBE: '1' };
  if (types) env.OPGA_TEST_GIMMICK_PROBE = types;
  return runGameTwice(userData, { headless: true, until, afterMs, pad: '', killMs: 120000, extraEnv: env });
}

gameTest('stage-gimmick: on stage-gimmick:deck (0x40, base brt_a) the script\'s init / exit / update of type 0x114 replace brt_a\'s (vanilla() runs them) and a draw is added, type 0x101 (no callbacks) gets init / exit / update; each object is updated once a frame; without the mod brt_a\'s rows keep the game\'s words', async () => {
  const p = [];
  fs.mkdirSync(SHOTS, { recursive: true });
  const res = await stageGimmickRun('stage-gimmick', '0x40', { until: /^\[stage-slots\] exit of stage-gimmick:deck /m, types: '0x114,0x101' });
  fs.writeFileSync(path.join(SHOTS, 'stage-gimmick.txt'), res.output);  // the whole output, for a reader of the result
  gameCommon(res, p);
  const out = res.output, lines = gimmickLines(out);
  if (!/^\[mod:stage-gimmick\] loaded: gimmick\.init true, gimmick\.exit true, gimmick\.update true, gimmick\.draw true$/m.test(out)) p.push('no load line of stage-gimmick');
  for (const [key, type, line] of [['wheel', '0x114', 6], ['lamp', '0x101', 11]]) {
    if (!out.includes(`[mods] gimmick stage-gimmick:${key}: type ${type} on stage-gimmick:deck (content/stages/deck/gimmicks.toml:${line})`)) p.push(`no "[mods] gimmick stage-gimmick:${key}" line`);
  }
  if (!/^\[mods\] stage slot: stage\.load stage-gimmick:deck \(0x40\) slot 0 by runtime:stage-gimmicks: thunk 0x[0-9A-F]{8} in record 0x[0-9A-F]{8} \(was 0x8006636C\)$/m.test(out)) p.push('no slot 0 thunk of runtime:stage-gimmicks in record 0x40 (was brt_a\'s Load 0x8006636C)');
  // The registration after brt_a's Load: 0x114's words brt_a's, 0x101's none.
  const reg = {};
  for (const m of out.matchAll(/^\[gimmicks\] stage-gimmick:deck \(0x40\): stage-gimmick:(\w+) type (0x[0-9A-F]+) row (0x[0-9A-F]{8}) \(list (\d)\): (\w+) thunk (0x[0-9A-F]{8}) \((.*)\)$/gm)) {
    reg[`${m[1]} ${m[5]}`] = { type: m[2], row: m[3], list: m[4], thunk: m[6], was: m[7] };
  }
  const want = { 'wheel init': "replaces the stage's 0x800E1D10", 'wheel exit': "replaces the stage's 0x800E1C94",
    'wheel update': "replaces the stage's 0x800E13B8", 'wheel draw': 'the type had none', 'lamp init': 'the type had none',
    'lamp exit': 'the type had none', 'lamp update': 'the type had none' };
  for (const [k, was] of Object.entries(want)) if (reg[k]?.was !== was || reg[k]?.list !== '1') p.push(`registration ${k}: ${reg[k] ? `${reg[k].was} (list ${reg[k].list})` : 'missing'}, not "${was}" (list 1)`);
  if (Object.keys(reg).length !== 7) p.push(`${Object.keys(reg).length} registration lines, not 7 (one Load)`);
  // The rows at fight frame 60 hold the thunks.
  const probe = (o, type) => o.match(new RegExp(`^\\[gimmick-probe\\] stage (0x[0-9A-F]+) type ${type}: row (0x[0-9A-F]{8}) \\(list (\\d)\\) init (0x[0-9A-F]{8}) exit (0x[0-9A-F]{8}) update (0x[0-9A-F]{8}) draw (0x[0-9A-F]{8})$`, 'm'));
  const w = probe(out, '0x114'), l = probe(out, '0x101');
  if (!w || w[1] !== '0x40' || w[4] !== reg['wheel init']?.thunk || w[5] !== reg['wheel exit']?.thunk || w[6] !== reg['wheel update']?.thunk || w[7] !== reg['wheel draw']?.thunk) p.push(`the 0x114 row at fight frame 60: ${w?.[0] ?? 'no probe line'} (the four thunks)`);
  if (!l || l[4] !== reg['lamp init']?.thunk || l[5] !== reg['lamp exit']?.thunk || l[6] !== reg['lamp update']?.thunk || l[7] !== '0x00000000') p.push(`the 0x101 row at fight frame 60: ${l?.[0] ?? 'no probe line'} (three thunks, draw 0)`);
  // Each object once a frame: updates = object-frames within 2 (the first updates run before the stage's Init, when its
  // Update count is still 0); the script's counts equal the runtime's; vanilla() ran for every call.
  const summary = {};
  for (const m of out.matchAll(/^\[mod:stage-gimmick\] summary stage-gimmick:(\w+): (\d+) object\(s\), (\d+) update\(s\), (\d+) object-frame\(s\), (\d+) draw\(s\)$/gm)) {
    summary[m[1]] = { objects: Number(m[2]), updates: Number(m[3]), span: Number(m[4]), draws: Number(m[5]) };
  }
  const runtime = {};
  for (const m of out.matchAll(/^\[gimmicks\] exit of stage-gimmick:(\w+) object 0x[0-9A-F]{8} \(type 0x[0-9A-F]+\): init (\d+)\/(\d+), exit (\d+)\/(\d+), update (\d+)\/(\d+), draw (\d+)\/(\d+) \(calls \/ vanilla\), (\d+) object\(s\) updated$/gm)) {
    runtime[m[1]] = m.slice(2, 11).map(Number);
  }
  const stageExit = out.match(/^\[stage-slots\] exit of stage-gimmick:deck \(0x40\): .* update (\d+)\/(\d+), draw (\d+)\/(\d+) \(calls \/ vanilla\)$/m);
  for (const key of ['wheel', 'lamp']) {
    const s = summary[key], r = runtime[key];
    console.log(`      ${key}: ${s ? `${s.objects} object(s), ${s.updates} update(s) over ${s.span} object-frame(s), ${s.draws} draw(s)` : 'no summary'}; runtime ${r ? `init ${r[0]}/${r[1]} exit ${r[2]}/${r[3]} update ${r[4]}/${r[5]} draw ${r[6]}/${r[7]}` : 'no exit line'}`);
    if (!s || s.objects < 1) { p.push(`${key}: no object was updated`); continue; }
    if (Math.abs(s.updates - s.span) > 2 * s.objects) p.push(`${key}: ${s.updates} updates over ${s.span} object-frames (not once a frame)`);
    if (!r) { p.push(`${key}: no "[gimmicks] exit of stage-gimmick:${key}" line (exit did not run)`); continue; }
    if (r[0] < s.objects || r[0] !== r[1] || r[2] < 1 || r[2] !== r[3] || r[4] !== r[5] || r[6] !== r[7]) p.push(`${key}: calls and vanilla() differ (${r.join(' ')})`);
    if (r[4] !== s.updates || r[8] !== s.objects) p.push(`${key}: the runtime saw ${r[4]} updates of ${r[8]} object(s), the script ${s.updates} of ${s.objects}`);
  }
  if (summary.wheel && runtime.wheel && (summary.wheel.draws < 100 || runtime.wheel[6] !== summary.wheel.draws)) p.push(`wheel: ${summary.wheel.draws} draw(s) (runtime ${runtime.wheel[6]})`);
  if (summary.lamp && summary.lamp.draws !== 0) p.push('lamp: a draw ran (no provider)');
  if (!stageExit) p.push('no "[stage-slots] exit of stage-gimmick:deck" line');
  const inits = lines.filter((x) => /^init stage-gimmick:(wheel|lamp) /.test(x));
  if (inits.some((x) => / -> 0$/.test(x)) || inits.length < 2) p.push(`init lines: ${inits.join('; ') || 'none'} (each object's init answers non-zero)`);
  const exitAt = out.indexOf('[mod:stage-gimmick] exit stage-gimmick:wheel ');
  if (exitAt < 0 || exitAt < out.search(BATTLE_OVER)) p.push('the wheel\'s exit did not run after battle.end');
  const row = scriptRow(res.report, 'stage-gimmick');
  if (!row || row[5] !== 'running') p.push(`the Scripts row of stage-gimmick is ${row?.[5] ?? 'missing'}`);
  // Without the mod: brt_a (2) keeps the game's words in both rows, and no gimmick thunk is taken.
  const plain = await stageGimmickRun('stage-gimmick-none', '2', { fixture: null, frames: 120, afterMs: 300, types: '0x114,0x101',
    until: /^\[gimmick-probe\] stage 0x2 type 0x101: /m });
  gameCommon(plain, p);
  const pw = probe(plain.output, '0x114'), pl = probe(plain.output, '0x101');
  console.log(`      no mod, brt_a: ${pw?.[0] ?? 'no 0x114 probe line'}; ${pl?.[0] ?? 'no 0x101 probe line'}; ${plain.seconds.toFixed(1)} s`);
  if (!pw || pw[4] !== '0x800E1D10' || pw[5] !== '0x800E1C94' || pw[6] !== '0x800E13B8' || pw[7] !== '0x00000000') p.push('no mod: the 0x114 row of brt_a does not hold the game\'s 800E1D10 / 800E1C94 / 800E13B8 / 0');
  if (!pl || pl[4] !== '0x00000000' || pl[5] !== '0x00000000' || pl[6] !== '0x00000000' || pl[7] !== '0x00000000') p.push('no mod: the 0x101 row of brt_a is not all 0');
  if (/for runtime:stage-gimmicks /.test(plain.output) || /^\[gimmicks\] /m.test(plain.output)) p.push('no mod: a gimmick thunk was taken or registered');
  return [p, { ...res, seconds: res.seconds + plain.seconds }];
});

// ---- phase 5 step 4: stage slot providers 6-17 (docs/mod-system-phase5.md H7, H8; mods/stage_slots.h) ----
// Fixture stage-hazard: stage-hazard:field (0x40, base vanilla:fsm_a) with script providers on slots 9-17: a constant
// +x push on P1, the floor 1.0 higher in a box around P1's start, over_floor false, the rest passed through. Both
// players idle (p2cpu=0); OPGA_TEST_FIGHTER_PROBE logs P1 / P2 at fight frames 1, 120 and 300 (the push runs
// from the round start, event 6). The no-mod run plays
// fsm_a (0) itself, the stage 0x40 plays as.
const HAZARD_FRAMES = '1,120,300';
const HAZARD_MIN_DRIFT = 0.5;  // P1's +x drift at fight frame 300 against the no-mod run, at least
const HAZARD_LOADED = /^\[mod:stage-hazard\] loaded: stage\.push true, stage\.ground_query true, stage\.over_floor true, stage\.material_at true$/m;
function fighterProbe(out) {
  const at = {};
  for (const m of out.matchAll(/^\[stage-probe\] fighters at fight frame (\d+): P1 (\S+) (\S+) (\S+), P2 (\S+) (\S+) (\S+)$/gm)) {
    at[Number(m[1])] = { p1: [Number(m[2]), Number(m[3]), Number(m[4])], p2: [Number(m[5]), Number(m[6]), Number(m[7])] };
  }
  return at;
}
async function hazardRun(name, stage, fixture) {
  const enabled = fixture ? ['stage-hazard'] : [];
  const { userData } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, enabled);
  const env = { OPGA_TEST_ENTER: `versus:stage=${stage},p2cpu=0`, OPGA_TEST_FORCE: 'ko:p2@frames=400', OPGA_TEST_FIGHTER_PROBE: HAZARD_FRAMES,
    OPGA_TEST_BATTLE_PROBE: '1', MKW_PERF_STATS: '1' };
  const until = fixture ? /^\[mod:stage-hazard\] exit /m : BATTLE_OVER;
  return runGameTwice(userData, { headless: true, until, afterMs: fixture ? 500 : 1000, pad: '', killMs: 120000, extraEnv: env });
}

gameTest('stage-hazard: on stage-hazard:field (0x40, base fsm_a) stage.push drifts idle P1 along +x and stage.ground_query raises the floor around P1\'s start by 1.0; over_floor false everywhere and the pass-through providers of slots 10, 11, 12, 14, 16, 17 leave the round running to its forced KO', async () => {
  const p = [];
  const base = await hazardRun('stage-hazard-none', '0', null);
  const mod = await hazardRun('stage-hazard', '0x40', 'stage-hazard');
  for (const [label, res] of [['no mod', base], ['stage-hazard', mod]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the run did not reach its end`);
    if (!BATTLE_OVER.test(res.output)) p.push(`${label}: no battle.end (ko:p2@frames=400)`);
  }
  const a = fighterProbe(base.output), b = fighterProbe(mod.output);
  const fmt = (v) => (v ? v.map((x) => x.toFixed(3)).join(' ') : '-');
  console.log(`      no mod: P1 at 1 ${fmt(a[1]?.p1)}, 120 ${fmt(a[120]?.p1)}, 300 ${fmt(a[300]?.p1)}; P2 at 1 ${fmt(a[1]?.p2)} (${base.seconds.toFixed(1)} s)`);
  console.log(`      stage-hazard: P1 at 1 ${fmt(b[1]?.p1)}, 120 ${fmt(b[120]?.p1)}, 300 ${fmt(b[300]?.p1)}; P2 at 1 ${fmt(b[1]?.p2)} (${mod.seconds.toFixed(1)} s)`);
  const out = mod.output;
  if (!HAZARD_LOADED.test(out)) p.push('no load line of stage-hazard');
  if (!registryLine('stage', '0x40', 'stage-hazard:field', '(?:assigned|kept)').test(out)) p.push('no "[mods] registry stage 0x40 = stage-hazard:field" line');
  const slotsWritten = [...out.matchAll(/^\[mods\] stage slot: (stage\.\w+) stage-hazard:field \(0x40\) slot (\d+) by stage-hazard: thunk 0x[0-9A-F]{8} in record 0x[0-9A-F]{8} \(was (0x[0-9A-F]{8})\)$/gm)]
    .map((m) => ({ point: m[1], slot: Number(m[2]), was: m[3] }));
  if (slotsWritten.length !== 11 || !/^\[mods\] stage slots: 11 thunk\(s\) written into the stage\.hooks copy$/m.test(out)) p.push(`${slotsWritten.length} stage slot lines (11 expected: slots 2, 3, 9-17)`);
  // fsm_a's words: 9, 10, 13, 15, 16, 17 are null (RQ4 part 2), so the thunks run the null defaults there.
  for (const slot of [9, 10, 13, 15, 16, 17]) if (slotsWritten.find((w) => w.slot === slot)?.was !== '0x00000000') p.push(`slot ${slot} of 0x40 was ${slotsWritten.find((w) => w.slot === slot)?.was ?? "not written"} (fsm_a: 0)`);
  const exit = out.match(/^\[mod:stage-hazard\] exit stage-hazard:field: push (\d+) \(P1 (\d+)\), ground (\d+) \(raised (\d+)\), line (\d+) \(hits (\d+)\), over_floor (\d+), material (\d+), attack (\d+), body (\d+), fighter_late (\d+), slot16 (\d+)$/m);
  const runtime = out.match(/^\[stage-slots\] exit of stage-hazard:field \(0x40\), slots 6-17: (.*) \(calls \/ vanilla\)$/m);
  console.log(`      script: ${exit?.[0].replace(/^\[mod:stage-hazard\] /, "") ?? "no exit line"}; runtime: ${runtime?.[1] ?? "no slots 6-17 line"}`);
  if (!exit) p.push('no exit line of the script');
  if (!runtime) p.push('no "[stage-slots] exit of stage-hazard:field (0x40), slots 6-17" line');
  if (exit) {
    const [push, pushed, ground, raised, line, , , material, attack, body, late, slot16] = exit.slice(1).map(Number);
    if (pushed < 300 || push < pushed) p.push(`push ran ${push} times, ${pushed} for P1 (300 at least)`);
    if (raised < 120 || ground <= raised) p.push(`ground query ${ground} calls, ${raised} raised`);
    if (line === 0 || material === 0 || body === 0 || late === 0) p.push(`line ${line}, material ${material}, body ${body}, fighter_late ${late} (each called)`);
    if (slot16 !== 0) p.push(`slot16 ran ${slot16} times (no reader in main.dol)`);
    if (runtime) {
      const rows = Object.fromEntries([...runtime[1].matchAll(/(\w+) (\d+)\/(\d+)/g)].map((m) => [m[1], [Number(m[2]), Number(m[3])]]));
      if (rows.push?.[0] !== push || rows.ground_query?.[0] !== ground || rows.body_contact?.[0] !== body || rows.fighter_late?.[0] !== late ||
        (attack && rows.attack_contact?.[0] !== attack)) p.push('the script\'s counts differ from the runtime\'s');
      if (rows.over_floor && rows.over_floor[1] !== 0) p.push(`over_floor ran vanilla() ${rows.over_floor[1]} times (the provider never calls it)`);
      for (const k of ['push', 'ground_query', 'line_query', 'material_at', 'body_contact', 'fighter_late', 'attack_contact']) if (rows[k] && rows[k][0] !== rows[k][1]) p.push(`${k}: ${rows[k][0]} calls, ${rows[k][1]} vanilla()`);
    }
  }
  const s0 = a[1]?.p1, s1 = b[1]?.p1;
  if (!s0 || !s1 || !a[120] || !b[120] || !a[300] || !b[300]) p.push('a fighter probe line is missing');
  else {
    if (Math.abs(s0[0] - s1[0]) > 0.25 || Math.abs(s0[2] - s1[2]) > 0.05) p.push(`P1 starts at ${fmt(s1)} on 0x40, ${fmt(s0)} on fsm_a`);
    const dy = b[120].p1[1] - a[120].p1[1];
    if (Math.abs(dy - 1.0) > 0.05) p.push(`P1 y at fight frame 120: ${b[120].p1[1].toFixed(3)} (no mod ${a[120].p1[1].toFixed(3)}), not 1.0 higher`);
    const dx = b[300].p1[0] - a[300].p1[0];
    console.log(`      P1 at frame 120: y ${dy >= 0 ? "+" : ""}${dy.toFixed(3)}; at frame 300: x ${dx >= 0 ? "+" : ""}${dx.toFixed(3)} against the no-mod run`);
    if (!(dx >= HAZARD_MIN_DRIFT)) p.push(`P1 x at fight frame 300 is ${dx.toFixed(3)} from the no-mod run (at least +${HAZARD_MIN_DRIFT} expected)`);
  }
  // The frame time for the record (docs/mod-system-phase5.md "Uncertainties": script query slots): MKW_PERF_STATS.
  const perf = (o) => [...o.matchAll(/busy ms\/frame over \d+ frames: avg ([\d.]+) median ([\d.]+) p95 ([\d.]+)/g)].map((m) => m.slice(1, 4).join(' / '));
  console.log(`      busy ms/frame (avg / median / p95), last window: no mod ${perf(base.output).pop() ?? '-'}; stage-hazard ${perf(out).pop() ?? '-'}`);
  return [p, { ...mod, seconds: base.seconds + mod.seconds }];
});

// ---- phase 5 step 6: a new gimmick type in composed setup files (docs/mod-system-phase5.md step 6, design 18.2 R4d) ----
// Fixture stage-gimmick-new: stage-gimmick-new:yard (0x40, base vanilla:brt_a) whose files.main is brt_a's pack with
// brt_a.obj_typ and brt_a.obj_reg replaced by the files this case writes through tools/objreg.mjs: type 0x101 copied as
// 0xF80 (the RQ7 block), and brt_a's first 0x101 record copied as a record of 0xF80 with flag 0x80000 and a node name
// on effect 0 (anchor 2; the record has no effects, so the name is only relocated). Stage::Update state 9 creates every
// record without flag 0x10000 (HasFlagBit16 8010F24C at 80062F5C, StageObj::Create at 80062F70), so the added object is
// created at load, before the round, and Create clears its 0x80000 (BeginRound 8005D9B4 would create it from round 2).
const NEW_GIMMICK = objreg.NEW_TYPE_FIRST;
function gimmickNewFiles() {
  const typ = objreg.loadSource('vanilla:brt_a.obj_typ', APF).data, reg = objreg.loadSource('vanilla:brt_a.obj_reg', APF).data;
  const added = objreg.addRecord(reg, { type: 0x101 }, (raw, r) => {
    raw.writeUInt32BE(NEW_GIMMICK, 0);
    raw.writeUInt32BE((raw.readUInt32BE(4) | 0x80000) >>> 0, 4);
    raw[objreg.EFF0 + 0xE] = 2;
    r.names.set(0, Buffer.from('beacon_node', 'latin1'));
  });
  return { typ: objreg.addType(typ, 0x101, NEW_GIMMICK), reg: added.data, index: added.index, base: added.base, typBytes: typ.length, regBytes: reg.length };
}

gameTest('stage-gimmick-new: on stage-gimmick-new:yard (0x40, base brt_a) the composed setup files add type 0xF80 and one object of it; the object is created, its script init / update / exit run (update once a frame), the round ends by ko:p2@frames=600', async () => {
  const p = [];
  fs.mkdirSync(SHOTS, { recursive: true });
  const files = gimmickNewFiles();
  const { userData, mods } = makeGameRoot('stage-gimmick-new', 'stage-gimmick-new', ['stage-gimmick-new'], { skipLogos: true, skipMovie: true });
  const yard = path.join(mods, 'stage-gimmick-new', 'content', 'stages', 'yard');
  fs.writeFileSync(path.join(yard, 'brt_a.obj_typ'), files.typ);
  fs.writeFileSync(path.join(yard, 'brt_a.obj_reg'), files.reg);
  writeDirectConfig(userData, ['stage-gimmick-new']);
  const env = { OPGA_TEST_ENTER: 'versus:stage=0x40', OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_GIMMICK_PROBE: '0xF80' };
  const res = await runGameTwice(userData, { headless: true, until: /^\[stage-slots\] exit of stage-gimmick-new:yard /m, afterMs: 1000, pad: '', killMs: 120000, extraEnv: env });
  fs.writeFileSync(path.join(SHOTS, 'stage-gimmick-new.txt'), res.output);
  gameCommon(res, p);
  const out = res.output;
  const lines = out.split(/\r?\n/).filter((l) => l.startsWith('[mod:stage-gimmick-new] ')).map((l) => l.slice('[mod:stage-gimmick-new] '.length));
  console.log(`      files: brt_a.obj_typ ${files.typBytes} -> ${files.typ.length} bytes, brt_a.obj_reg ${files.regBytes} -> ${files.reg.length} bytes (record ${files.index} from record ${files.base})`);
  if (!res.seen) p.push('no "[stage-slots] exit of stage-gimmick-new:yard" line');
  if (!BATTLE_OVER.test(out)) p.push('no battle.end');
  if (!/ko P2 \(frames 600/.test(out)) p.push('no "[test-entry] force: ko P2 (frames 600" line');
  if (!/^\[mods\] stage 0x40 stage-gimmick-new:yard: files\.main \/stage\/x40_0\.pac composed from `vanilla:brt_a` \+ `setup\.pack\.toml`, \d+ bytes, FNV-1a 64 [0-9A-F]{16}, 2 entry operation\(s\)$/m.test(out)) p.push('no "files.main /stage/x40_0.pac composed ... 2 entry operation(s)" line');
  if (!out.split(/\r?\n/).includes('[mods] oga2.apf:/stage/x40_0.pac from stage-gimmick-new')) p.push('no "[mods] oga2.apf:/stage/x40_0.pac from stage-gimmick-new" line');
  // The registration after brt_a's Load: the new type's row in list 1 (the pack's rows), no words of the game.
  const reg = {};
  for (const m of out.matchAll(/^\[gimmicks\] stage-gimmick-new:yard \(0x40\): stage-gimmick-new:beacon type 0xF80 row (0x[0-9A-F]{8}) \(list (\d)\): (\w+) thunk (0x[0-9A-F]{8}) \((.*)\)$/gm)) {
    reg[m[3]] = { row: m[1], list: m[2], thunk: m[4], was: m[5] };
  }
  for (const cb of ['init', 'exit', 'update']) if (reg[cb]?.was !== 'a new type of the pack' || reg[cb]?.list !== '1') p.push(`registration ${cb}: ${reg[cb] ? `${reg[cb].was} (list ${reg[cb].list})` : 'missing'}, not "a new type of the pack" (list 1)`);
  if (Object.keys(reg).length !== 3) p.push(`${Object.keys(reg).length} registration lines, not 3`);
  const probe = out.match(/^\[gimmick-probe\] stage 0x40 type 0xF80: row (0x[0-9A-F]{8}) \(list (\d)\) init (0x[0-9A-F]{8}) exit (0x[0-9A-F]{8}) update (0x[0-9A-F]{8}) draw (0x[0-9A-F]{8})$/m);
  if (!probe || probe[1] !== reg.init?.row || probe[3] !== reg.init?.thunk || probe[4] !== reg.exit?.thunk || probe[5] !== reg.update?.thunk || probe[6] !== '0x00000000') p.push(`the 0xF80 row at fight frame 60: ${probe?.[0] ?? 'no probe line'} (init / exit / update thunks, draw 0)`);
  // The object: one init of type 0xF80 (answer 1: the type has no init of the game), updated once a frame, one exit.
  const inits = lines.filter((x) => x.startsWith('init stage-gimmick-new:beacon '));
  const summary = lines.map((x) => x.match(/^summary stage-gimmick-new:beacon: (\d+) object\(s\), (\d+) update\(s\), (\d+) object-frame\(s\)$/)).find(Boolean);
  const runtime = out.match(/^\[gimmicks\] exit of stage-gimmick-new:beacon object 0x[0-9A-F]{8} \(type 0xF80\): init (\d+)\/(\d+), exit (\d+)\/(\d+), update (\d+)\/(\d+), draw (\d+)\/(\d+) \(calls \/ vanilla\), (\d+) object\(s\) updated$/m);
  console.log(`      ${inits.join('; ') || 'no init line'}; ${summary ? `${summary[1]} object(s), ${summary[2]} update(s) over ${summary[3]} object-frame(s)` : 'no summary'}; runtime ${runtime ? runtime.slice(1, 10).join(' ') : 'no exit line'}; ${res.seconds.toFixed(1)} s`);
  if (inits.length !== 1 || !/ type 0xF80 record 0x[0-9A-F]+ at frame \d+: .* -> 1$/.test(inits[0] ?? '')) p.push(`init lines: ${inits.join('; ') || 'none'} (one, type 0xF80, answer 1)`);
  if (!summary || Number(summary[1]) !== 1) p.push(`summary: ${summary?.[0] ?? 'none'} (one object)`);
  else if (Math.abs(Number(summary[2]) - Number(summary[3])) > 2 || Number(summary[2]) < 500) p.push(`${summary[2]} updates over ${summary[3]} object-frames (once a frame, a 600-frame round)`);
  if (!runtime) p.push('no "[gimmicks] exit of stage-gimmick-new:beacon" line (exit did not run)');
  else {
    const r = runtime.slice(1, 10).map(Number);
    if (r[0] !== 1 || r[1] !== 1 || r[2] !== 1 || r[3] !== 1 || r[4] !== r[5] || r[6] !== 0 || r[8] !== 1 || (summary && r[4] !== Number(summary[2]))) p.push(`runtime counts ${r.join(' ')} (init 1/1, exit 1/1, update calls = vanilla = the script's, no draw, 1 object)`);
  }
  const exitAt = out.indexOf('[mod:stage-gimmick-new] exit stage-gimmick-new:beacon ');
  if (exitAt < 0 || exitAt < out.search(BATTLE_OVER)) p.push('the beacon\'s exit did not run after battle.end');
  for (const cb of ['init', 'exit', 'update']) {
    const note = `- \`stage-gimmick-new\`: gimmick stage-gimmick-new:beacon on stage-gimmick-new:yard: its ${cb} of type 0xF80 is added (a new type of the pack)`;
    if (!res.report.split(/\r?\n/).includes(note)) p.push(`no report line "${note}"`);
  }
  if (/\*\*(error|warning)\*\* `stage-gimmick-new`/.test(res.report)) p.push('the report has an error or warning of stage-gimmick-new');
  const row = scriptRow(res.report, 'stage-gimmick-new');
  if (!row || row[5] !== 'running') p.push(`the Scripts row of stage-gimmick-new is ${row?.[5] ?? 'missing'}`);
  return [p, res];
});

gameTest('guard-fresh-save: the guard build boots, reaches the title and writes the quick-start save without a guard miss', async () => {
  const p = [];
  const { res } = await freshSaveRun('guard-fresh-save', { extraEnv: { OPGA_TABLE_GUARD_FATAL: '0' } });
  gameCommon(res, p);
  if (!res.seen) p.push('no "quick start: new save written"');
  guardSummary('fresh save', res, p);
  return [p, res];
});

// ---- phase 5 step 10: random pools, round draws and the Training stage (docs/mod-system-phase5.md H12, H13) ----

// Fixture stage-random: stage-random (stage-random:docks 0x40, base arb_a; its script removes every vanilla stage from
// stage.random_pool and adds docks) and stage-random-two (stage-random-two:drum 0x41, base drm_a; adds drum). Both
// stages are hidden, so only the scripts put them in the pool; a pool of one stage makes the draw deterministic, and
// with two the VARIOUS bag gives the other one in the second round.
const poolDraws = (out) => [...out.matchAll(/^\[mods\] stage\.random_pool: mode (\d) draws (0x[0-9A-F]+) \(n (\d+) of (\d+)/gm)]
  .map((m) => ({ mode: Number(m[1]), stage: m[2], n: Number(m[3]), count: Number(m[4]) }));
const forceLines = (out) => [...out.matchAll(/^\[test-entry\] force: ko P(\d) .*round (\d+)\): .*; stage (0x[0-9A-F]+) StageMan (0x[0-9A-F]+)$/gm)]
  .map((m) => ({ player: Number(m[1]), round: Number(m[2]), stage: m[3], stageMan: m[4] }));
async function poolRun(name, fixture, enabled, env, options = {}) {
  const { userData } = makeGameRoot(name, fixture, enabled, { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, enabled);
  const res = await runGameTwice(userData, { headless: true, until: options.until ?? BATTLE_OVER, afterMs: options.afterMs ?? 1500, pad: '',
    killMs: 150000, extraEnv: { OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_STAGE_PROBE: String(STAGE_PROBE_FRAMES), ...env } });
  const probe = stageProbe(res.output);
  console.log(`      ${name}: draws ${poolDraws(res.output).map((d) => `${d.mode}:${d.stage} (${d.n}/${d.count})`).join(', ') || '-'}; ` +
    `round draws ${[...res.output.matchAll(/^\[mods\] stage\.round_drawn: (0x[0-9A-F]+)/gm)].map((m) => m[1]).join(', ') || '-'}; ` +
    `stage ${probe.stage ?? '-'} (parameter ${probe.param ?? '-'}); KOs ${forceLines(res.output).map((f) => `r${f.round} ${f.stage}/${f.stageMan}`).join(', ') || '-'}; ${res.seconds.toFixed(1)} s`);
  return { res, probe };
}

gameTest('stage-random: a stage.random_pool that keeps only stage-random:docks (hidden, base arb_a) makes RANDOM (versus:stage_mode=2) play 0x40', async () => {
  const p = [];
  const { res, probe } = await poolRun('stage-random', 'stage-random', ['stage-random'], { OPGA_TEST_ENTER: 'versus:stage_mode=2', OPGA_TEST_FORCE: 'ko:p2@frames=300' });
  gameCommon(res, p);
  const out = res.output;
  if (!registryLine('stage', '0x40', 'stage-random:docks', 'assigned').test(out)) p.push('no "[mods] registry stage 0x40 = stage-random:docks (assigned" line');
  const draws = poolDraws(out);
  if (draws.length !== 1 || draws[0].mode !== 2 || draws[0].stage !== '0x40' || draws[0].count !== 1) p.push(`the draws ${JSON.stringify(draws)}, not one mode 2 draw of 0x40 from a pool of 1`);
  if (!/stage\.random_pool mode 2: \d+ stage\(s\) in, \d+ vanilla removed, docks true; pool stage-random:docks$/m.test(out)) p.push('no script line "stage.random_pool mode 2: ... docks true; pool stage-random:docks"');
  if (probe.stage !== '0x40' || probe.param !== '0x40') p.push(`StageMan +4 ${probe.stage} / parameter +0x10 ${probe.param}, not 0x40`);
  if (!probe.requests.includes('0x40 0 stage/arb_a_0.pac')) p.push(`the loader did not ask for stage/arb_a_0.pac with 0x40 (${probe.requests.join(', ') || 'no request'})`);
  if (!res.seen) p.push('no battle.end (ko:p2@frames=300)');
  return [p, res];
});

gameTest('stage-various: with stage-random-two\'s drum in the pool too, VARIOUS (versus:stage_mode=3,wins=2) plays one added stage in round 1 and the other after the round draw, which sets battle flag 0x800', async () => {
  const p = [];
  const { res, probe } = await poolRun('stage-various', 'stage-random', ['stage-random', 'stage-random-two'],
    { OPGA_TEST_ENTER: 'versus:stage_mode=3,wins=2', OPGA_TEST_FORCE: 'ko:p2@frames=300' });
  gameCommon(res, p);
  const out = res.output;
  for (const [id, sid] of [['0x40', 'stage-random:docks'], ['0x41', 'stage-random-two:drum']]) {
    if (!registryLine('stage', id, sid, 'assigned').test(out)) p.push(`no "[mods] registry stage ${id} = ${sid} (assigned" line`);
  }
  const draws = poolDraws(out);
  const ids = new Set(['0x40', '0x41']);
  // The first draw is BuildBattleParam's, the second the round draw after round 1; the game draws once more after the
  // deciding round too (seen in the game run; no round uses it).
  if (draws.length < 2 || draws.some((d) => d.mode !== 3 || !ids.has(d.stage)) || draws[0].stage === draws[1].stage || draws[0].count !== 2 || draws[1].count !== 1) {
    p.push(`the draws ${JSON.stringify(draws)}: not two mode 3 draws of the two added stages (2, then the 1 left)`);
  }
  const round = out.match(/^\[mods\] stage\.round_drawn: (0x[0-9A-F]+), battle flag 0x800 set$/m)?.[1];
  if (!draws[1] || round !== draws[1].stage) p.push(`stage.round_drawn ${round ?? 'missing'}, not the second draw ${draws[1]?.stage}`);
  if (probe.stage !== draws[0]?.stage) p.push(`round 1 runs on ${probe.stage}, not the first draw ${draws[0]?.stage}`);
  const kos = forceLines(out).filter((f) => f.player === 2);
  if (kos.length < 2) p.push(`${kos.length} forced KO(s) of P2, not 2`);
  else if (kos[1].stageMan !== draws[1]?.stage) p.push(`the second round runs on StageMan ${kos[1].stageMan} (parameter ${kos[1].stage}), not ${draws[1]?.stage}`);
  if (!res.seen) p.push('no battle.end after two rounds');
  return [p, res];
});

const TRAINING_RUNS = /^\[test-entry\] training: type (0x[0-9A-F]+) stage (0x[0-9A-F]+) wins (0x[0-9A-F]+) time (0x[0-9A-F]+) p1 (0x[0-9A-F]+) p2 (0x[0-9A-F]+) flags (0x[0-9A-F]+)$/m;
const TRAINING_KO = /^\[test-entry\] force: ko P2 /m;
gameTest('stage-training: the training entry starts Training on stage-training:arena (0x40, base arb_a), the stage training.stage answers: battle type 0, one win, the CPU at level 1, health refilled (a KO leaves the round running)', async () => {
  const p = [];
  const { res, probe } = await poolRun('stage-training', 'stage-training', ['stage-training'], { OPGA_TEST_ENTER: 'training', OPGA_TEST_FORCE: 'ko:p2@frames=300' },
    { until: TRAINING_KO, afterMs: 4000 });
  gameCommon(res, p);
  const out = res.output;
  if (!/^\[test-entry\] training: training\.stage = 0x40$/m.test(out)) p.push('no "[test-entry] training: training.stage = 0x40" line');
  if (!/training\.stage: vanilla 0xC, got 0xC -> arena$/m.test(out)) p.push('no script line "training.stage: vanilla 0xC, got 0xC -> arena"');
  if (!/^\[test-entry\] training: result \d+ -> 10, settings .*\+0xE4=0x40/m.test(out)) p.push('no "training: result .. -> 10" line with +0xE4=0x40');
  const run = out.match(TRAINING_RUNS);
  if (!run) p.push('no "[test-entry] training: type .." line at the fight anchor');
  else {
    if (run[1] !== '0x0' || run[2] !== '0x40' || run[3] !== '0x1' || run[5] !== '0x0' || run[6] !== '0x1') p.push(`Training's parameter words: ${run[0]}`);
    if ((parseInt(run[7], 16) & 0x68000000) !== 0x68000000) p.push(`flags ${run[7]} without 0x8000000 (no time limit) and 0x20000000 / 0x40000000 (Training's refills)`);
  }
  // Training's refill: a deadly hit leaves 1 HP (CharaParam::ChangeHp 80092F88; vault entities/training-mode).
  const ko = out.match(/^\[test-entry\] force: ko P2 .*: hp taken (-?\d+) -> (-?\d+) of (-?\d+);/m);
  console.log(`      ${run?.[0] ?? 'no parameter line'}; ${ko?.[0] ?? 'no KO line'}`);
  if (!ko || Number(ko[2]) !== Number(ko[3]) - 1) p.push(`the forced KO ${ko?.[0] ?? 'missing'}: not 1 HP left`);
  if (probe.stage !== '0x40' || probe.param !== '0x40') p.push(`StageMan +4 ${probe.stage} / parameter +0x10 ${probe.param}, not 0x40`);
  if (!res.seen) p.push('no forced KO of P2 at fight frame 300');
  if (BATTLE_OVER.test(out)) p.push('battle.end in Training (a KO ends no Training round)');
  return [p, res];
});

gameTest('stage-pool-identity: without a mod RANDOM draws a vanilla stage by the game\'s own code (no stage.random_pool line, id below 0x14) and the training entry plays Eden Rock (0xC)', async () => {
  const p = [];
  const random = await poolRun('stage-pool-identity', null, [], { OPGA_TEST_ENTER: 'versus:stage_mode=2', OPGA_TEST_FORCE: 'ko:p2@frames=300' });
  const training = await poolRun('stage-pool-identity-training', null, [], { OPGA_TEST_ENTER: 'training', OPGA_TEST_FORCE: 'ko:p2@frames=300' },
    { until: TRAINING_KO, afterMs: 1500 });
  for (const r of [random, training]) {
    gameCommon(r.res, p);
    if (/^\[mods\] stage\.(random_pool|round_drawn):|^\[mods\] training\.stage:/m.test(r.res.output)) p.push('a stage pool line without a mod');
  }
  const id = random.probe.stage ? parseInt(random.probe.stage, 16) : NaN;
  if (!(id < 0x14) || random.probe.param !== random.probe.stage) p.push(`RANDOM played ${random.probe.stage} (parameter ${random.probe.param}), not a vanilla id below 0x14`);
  if (!random.res.seen) p.push('RANDOM: no battle.end');
  const run = training.res.output.match(TRAINING_RUNS);
  if (!run || run[1] !== '0x0' || run[2] !== '0xC') p.push(`Training: ${run?.[0] ?? 'no parameter line'} (type 0, stage 0xC expected)`);
  if (training.probe.stage !== '0xC') p.push(`Training: StageMan +4 ${training.probe.stage}, not 0xC`);
  if (/^\[test-entry\] training: training\.stage = /m.test(training.res.output)) p.push('Training: training.stage changed the stage without a mod');
  return [p, { ...random.res, seconds: random.res.seconds + training.res.seconds }];
});

// ---- phase 5 step 8: the stage_select entry and select.stages on the vanilla page (docs/mod-system-phase5.md step 8) ----

const STAGE_SELECT_UP = /^\[test-entry\] stage_select: the stage select takes input \(work (0x[0-9A-F]+), cursor item (-?\d+) value (0x[0-9A-F]+)\); items (.*)$/m;
const PAD_ANCHOR = /PAD: script anchor at ([\d.]+) s/;
// The 22 cells of the page (vault entities/stage-select "Input details and hit areas"): centre x = 0.07 + 0.087 column,
// y = 0.61 + 0.12 row (+0.03 on odd columns); item 2k the top of column k, 2k + 1 the bottom; icons 48 x 56 of 640 x 480.
const stageCell = (i) => {
  const col = Math.floor(i / 2), row = i % 2;
  const x = 0.07 + 0.087 * col, y = 0.61 + 0.12 * row + (col % 2 ? 0.03 : 0);
  return [x - 0.036, y - 0.055, x + 0.036, y + 0.055];
};
const stageItems = (text) => (text ?? '').split(' ').map((w) => { const [v, st] = w.split('/'); return { value: v, state: Number(st) }; });

gameTest('stage-select-entry: OPGA_TEST_ENTER=stage_select reaches the stage select\'s input within 10 s of the first PADRead; A on RANDOM starts a battle with stage mode 2', async () => {
  const p = [];
  const { userData } = makeGameRoot('stage-select-entry', null, [], { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, []);
  const env = { OPGA_TEST_ENTER: 'stage_select', OPGA_TEST_FORCE: 'ko:p2@frames=300', OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1000, pad: '+0.5:A:0.2', killMs: 120000, extraEnv: env });
  gameCommon(res, p);
  const out = res.output;
  const up = out.match(STAGE_SELECT_UP);
  const anchor = out.match(PAD_ANCHOR);
  const result = out.match(/^\[test-entry\] stage_select: result 6, stage (0x[0-9A-F]+) mode (\d+), settings/m);
  console.log(`      ${out.match(/^\[test-entry\] stage_select: the character select decides.*$/m)?.[0] ?? 'no decide line'}; anchor at ${anchor?.[1] ?? '-'} s; ` +
    `cursor item ${up?.[2] ?? '-'} value ${up?.[3] ?? '-'}; result 6 stage ${result?.[1] ?? '-'} mode ${result?.[2] ?? '-'}; ${res.seconds.toFixed(1)} s`);
  if (!/^\[test-entry\] stage_select: result \d+ -> \(3, 8\), settings/m.test(out)) p.push('no "stage_select: result .. -> (3, 8)" line');
  if (!/^\[test-entry\] stage_select: the character select decides \(KSCharSelect work 0x[0-9A-F]+, \d pick\(s\)\): StateMoveCursorsOut 801BF16C$/m.test(out)) p.push('no decide line');
  if (!up) p.push('the stage select did not take input (no anchor line)');
  else if (up[2] !== '10' || up[3] !== '0x14') p.push(`the cursor starts on item ${up[2]} value ${up[3]}, not RANDOM (10, 0x14)`);
  if (up && stageItems(up[4]).some((c) => c.state === 4)) p.push('a cell of state 4 without a mod');
  if (!anchor || Number(anchor[1]) > 10) p.push(`the anchor at ${anchor?.[1] ?? 'no'} s of the script clock (10 s at most)`);
  if (!result || result[2] !== '2') p.push(`no battle with stage mode 2 (${result?.[0] ?? 'no result 6 line'})`);
  if (!res.seen) p.push('no battle.end (ko:p2@frames=300)');
  if (!/ko P2 \(frames 300/.test(out)) p.push('no "[test-entry] force: ko P2 (frames 300" line');
  if (/\[mods\] select\.stages:/.test(out)) p.push('select.stages arranged a page without a mod');
  return [p, res];
});

// P196: fighter_select with a fixed stage, then the game's own picks (A on Luffy, his costume and support; the CPU's
// cursor on Crocodile the same) and A on the stage select. stage=0xB (unlocked on a new save) puts the cursor on its cell
// and the battle is on 0xB. stage=0xA is locked on a new save (PrjRecord InitDefaults 80076610), so the stage select
// lists no cell for it: the entry starts it on RANDOM (stage mode 2) and logs why, and A starts a battle on a drawn
// stage; before the fix StateSetupCursor 801C9FE4 stored -1 as the cursor and StateWaitFirstCursor 801C9E4C's
// GetStageState call at 801C9F88 (801936BC > PrjRecord::GetStageState 800758FC), when the cursor first arrived, read
// through a float, unmapped. Without a mod and with one
// (stage-pages, which adds a runtime page to the same stage select); no unmapped guest touch in any run.
// P218: with stage-pages the RANDOM draw is stage.random_pool's (runtime:stage-pool, docs/mod-system-phase5.md H12): the
// open vanilla stages and the fixture's visible open 0x40 (0x41 is locked), so about one run in nine drew 0x40, which
// the case took for a wrong stage. The mod run now takes the stage the pool's line names: a vanilla id or 0x40.
const DECIDE_POOL = /^\[mods\] stage\.random_pool: mode 2 draws (0x[0-9A-F]+) \(n \d+ of \d+(?:, refilled)?; pool \d+ vanilla 0x[0-9A-F]+, (\d+) added;/m;
const DECIDE_PAD = '+5.5:A:0.15;+6.5:A:0.15;+7.5:A:0.15;+8.7:A:0.15;+9.7:A:0.15;+10.7:A:0.15;+14:A:0.15';
const DECIDE_REFUSED = /^\[test-entry\] fighter_select: stage 0xA has state 2 on this save \(the stage select lists no cell for it\); stage mode 2, the cursor starts on RANDOM$/m;
gameTest('stage-select-decide: fighter_select:stage=0xB / 0xA, the picks by the pad, A on the stage select starts the battle (0xB on its cell; the locked 0xA on RANDOM: a vanilla stage, with the mod the pool\'s draw, a vanilla stage or 0x40), without and with a mod, no unmapped touch', async () => {
  const p = [];
  const runs = [];
  for (const fixture of [null, 'stage-pages']) {
    const root = makeGameRoot(`stage-select-decide-${fixture ? 'mod' : 'off'}`, fixture, fixture ? [fixture] : [], { skipLogos: true, skipMovie: true });
    if (fixture) writeStagePagesPictures(root.mods);
    writeDirectConfig(root.userData, fixture ? [fixture] : []);
    for (const stage of ['0xB', '0xA']) {
      const label = `${fixture ?? 'no mod'}, stage=${stage}`;
      const env = { OPGA_TEST_ENTER: `fighter_select:stage=${stage}`, OPGA_TEST_FORCE: 'ko:p2@frames=300', OPGA_TEST_BATTLE_PROBE: '1',
        OPGA_TEST_STAGE_PROBE: String(STAGE_PROBE_FRAMES) };
      const res = await runGameTwice(root.userData, { headless: true, until: BATTLE_OVER, afterMs: 1000, pad: DECIDE_PAD, killMs: 120000, extraEnv: env });
      runs.push(res);
      gameCommon(res, p);
      const out = res.output;
      const result = out.match(/^\[test-entry\] fighter_select: result 6, stage (0x[0-9A-F]+) mode (\d+), settings/m);
      const probe = stageProbe(out);
      const touch = out.match(/WARNING unmapped guest touch.*$/m)?.[0];
      const refused = DECIDE_REFUSED.test(out);
      console.log(`      ${label}: ${refused ? 'refused (RANDOM); ' : ''}result 6 stage ${result?.[1] ?? '-'} mode ${result?.[2] ?? '-'}; parameter +0x10 ${probe.param ?? '-'}, StageMan +4 ${probe.stage ?? '-'}; ${touch ?? 'no unmapped touch'}; ${res.seconds.toFixed(1)} s`);
      if (touch) p.push(`${label}: ${touch}`);
      if (!res.seen) p.push(`${label}: no battle.end (ko:p2@frames=300)`);
      if (stage === '0xB') {
        if (refused || /fighter_select: stage 0x[0-9A-F]+ has state/.test(out)) p.push(`${label}: the entry refused an unlocked stage`);
        if (!result || result[1] !== '0xB' || result[2] !== '0') p.push(`${label}: the battle is not stage 0xB mode 0 (${result?.[0] ?? 'no result 6 line'})`);
        if (probe.param !== '0xB' || probe.stage !== '0xB') p.push(`${label}: battle parameter +0x10 ${probe.param}, StageMan +4 ${probe.stage} (0xB expected)`);
      } else {
        if (!refused) p.push(`${label}: no "fighter_select: stage 0xA has state 2 on this save ..." line`);
        if (!result || result[2] !== '2') p.push(`${label}: the battle is not of stage mode 2 (${result?.[0] ?? 'no result 6 line'})`);
        const pool = out.match(DECIDE_POOL);
        if (fixture) {
          // The pool: the open vanilla stages and the fixture's open 0x40.
          console.log(`      ${label}: ${pool?.[0].replace(/^\[mods\] /, '') ?? 'no stage.random_pool line'}`);
          if (!pool || pool[2] !== '1') p.push(`${label}: no "stage.random_pool: mode 2 draws .. (.. 1 added ..)" line (${pool?.[0] ?? 'none'})`);
          const drawn = pool ? parseInt(pool[1], 16) : -1;
          if (pool && !(drawn < 0x14 || drawn === 0x40)) p.push(`${label}: the pool drew ${pool[1]} (a vanilla stage or 0x40 expected)`);
          if (probe.param === null || probe.param !== probe.stage || (pool && parseInt(probe.param, 16) !== drawn)) p.push(`${label}: battle parameter +0x10 ${probe.param}, StageMan +4 ${probe.stage} (the drawn ${pool?.[1] ?? '-'} expected)`);
        } else {
          if (pool) p.push(`${label}: stage.random_pool drew without a mod (${pool[0]})`);
          if (probe.param === null || probe.param !== probe.stage || parseInt(probe.param, 16) >= 0x14) p.push(`${label}: battle parameter +0x10 ${probe.param}, StageMan +4 ${probe.stage} (one vanilla stage expected)`);
        }
      }
    }
  }
  return [p, { ...runs[0], seconds: runs.reduce((s, r) => s + r.seconds, 0) }];
});


gameTest('stage-select-list: select.stages (fixture stage-select-list) empties fsm_a\'s cell and swaps arp_a / lgt_b on the vanilla page; the icon band differs from the no-mod page at those three cells only, the same on three runs; the pointer adapter skips the empty cell', async () => {
  const p = [];
  const root = makeGameRoot('stage-select-list', 'stage-select-list', ['stage-select-list'], { skipLogos: true, skipMovie: true });
  const options = (prefix) => ({ headless: false, until: STAGE_SELECT_UP, shots: { prefix, times: [1] }, pad: '', killMs: 90000,
    extraEnv: { OPGA_TEST_ENTER: 'stage_select' } });
  writeDirectConfig(root.userData, ['stage-select-list']);
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runGameTwice(root.userData, options(`stagesel_${i}_`)));
  writeDirectConfig(root.userData, []);
  const off = await runGameTwice(root.userData, options('stagesel_off_'));
  const shot = (res, prefix) => res.captured.find((f) => f.endsWith(`${prefix}1.png`));
  for (const [label, res] of [...runs.map((r, i) => [`run ${i + 1}`, r]), ['no mod', off]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the stage select did not take input`);
  }
  const first = runs[0].output;
  const page = stageItems(first.match(STAGE_SELECT_UP)?.[4]);
  const want = { 0: ['-1', 4], 4: ['0x7', 1], 6: ['0x4', 1], 10: ['0x14', 1], 11: ['0x15', 1] };
  for (const [cell, [value, state]] of Object.entries(want)) {
    if (page[cell]?.value !== value || page[cell]?.state !== state) p.push(`run 1: cell ${cell} is ${page[cell]?.value}/${page[cell]?.state}, not ${value}/${state}`);
  }
  const vanillaPage = stageItems(off.output.match(STAGE_SELECT_UP)?.[4]);
  for (let c = 0; c < 22; c++) {
    if ([0, 4, 6].includes(c)) continue;
    if (page[c]?.value !== vanillaPage[c]?.value || page[c]?.state !== vanillaPage[c]?.state) p.push(`cell ${c}: ${page[c]?.value}/${page[c]?.state} with the mod, ${vanillaPage[c]?.value}/${vanillaPage[c]?.state} without`);
  }
  if (!/^\[mods\] select\.stages: 19 of 20 stages shown \(hidden: vanilla:fsm_a\); cells /m.test(first)) p.push('no "[mods] select.stages: 19 of 20 stages shown (hidden: vanilla:fsm_a)" line');
  if (!/select\.stages: .* \(removed true, moved true true, added false\)/.test(first)) p.push('the script\'s edit line (removed true, moved true true, added false) is missing');
  if (/\[mods\] select\.stages:/.test(off.output)) p.push('no mod: select.stages arranged the page');
  // The pointer adapter's item line of the stage select list (work +0x2250): cell 0 is not a target.
  const work = first.match(STAGE_SELECT_UP)?.[1];
  const list = work ? (parseInt(work, 16) + 0x2250).toString(16).toUpperCase().padStart(8, '0') : null;
  const targets = list ? first.match(new RegExp(`mouse: menu CellListView ${list} selected -?\\d+ items(.*)$`, 'm')) : null;
  if (!targets) p.push(`no "mouse: menu CellListView ${list}" line (the pointer adapter did not list the page)`);
  else {
    const ids = [...targets[1].matchAll(/ (\d+):/g)].map((m) => Number(m[1]));
    console.log(`      pointer targets of the page: ${ids.join(' ')}`);
    if (ids.includes(0) || ids.length !== 21) p.push(`the pointer adapter lists cells ${ids.join(' ')} (21 without cell 0 expected)`);
  }
  // Thresholds from the first runs (2027-01-01): the three changed cells differ by 77-118, the others by 0-4.1; the
  // cells next to the cursor (RANDOM, item 10: cells 8, 11, 12) move by up to 4 between two runs of the same page.
  const files = runs.map((r, i) => shot(r, `stagesel_${i}_`));
  const offFile = shot(off, 'stagesel_off_');
  if (files.some((x) => !x) || !offFile) p.push('a capture 1 s after the anchor is missing');
  else {
    const vsOff = files.map((x) => Array.from({ length: 22 }, (_, c) => boxDifference(x, offFile, stageCell(c))));
    const between = [1, 2].map((k) => Array.from({ length: 22 }, (_, c) => boxDifference(files[0], files[k], stageCell(c))));
    const fmt = (row) => row.map((d, c) => `${c}:${d?.toFixed(1)}`).join(' ');
    console.log(`      run 1 vs no mod, per cell: ${fmt(vsOff[0])}`);
    console.log(`      run 1 vs runs 2 / 3, worst cell: ${Math.max(...between.flat()).toFixed(2)}`);
    for (const [r, row] of vsOff.entries()) {
      for (let c = 0; c < 22; c++) {
        const moved = [0, 4, 6].includes(c);
        if (row[c] === null) { p.push(`run ${r + 1}: capture sizes differ`); break; }
        if (moved && row[c] < 30) p.push(`run ${r + 1}: cell ${c} differs from the no-mod page by only ${row[c].toFixed(1)}`);
        if (!moved && row[c] > 10) p.push(`run ${r + 1}: cell ${c} differs from the no-mod page by ${row[c].toFixed(1)}`);
      }
    }
    for (const row of between) for (let c = 0; c < 22; c++) if (row[c] === null || row[c] > 10) p.push(`the mod runs disagree at cell ${c} (${row[c]?.toFixed(1)})`);
  }
  return [p, { ...runs[0], seconds: [...runs, off].reduce((t, r) => t + r.seconds, 0) }];
});

// Phase 5 step 9 (docs/mod-system-phase5.md H11): the runtime pages. The stage_select entry (the block's stage 0 fixed
// puts the cursor on cell 0, fsm_a), R / L / A from the pad script after the anchor, the pointer's click by
// OPGA_INPUT_SCRIPT (anchored too). The fixture's pictures are written by the case (solid PNGs).
const STAGE_PAGE_LINE = /^\[mods\] stage pages: page (\d+) of (\d+): cells (.*)$/gm;
const pageLines = (out) => [...out.matchAll(STAGE_PAGE_LINE)].map((m) => ({ page: Number(m[1]), pages: Number(m[2]), cells: m[3] }));
// The icon box shrunk to its middle (the icon's own pixels, not the frame around it).
const iconCore = (i) => { const [x0, y0, x1, y1] = stageCell(i); const dx = (x1 - x0) * 0.25, dy = (y1 - y0) * 0.25; return [x0 + dx, y0 + dy, x1 - dx, y1 - dy]; };
// The window point of the indicator's "> R" arrow (1280 x 960, the picture fills the window).
const NEXT_ARROW = [Math.round(1280 * 0.95), Math.round(960 * 0.91)];

// P191: the captures wait for the page change. Each mod run captures 0.5 s after the game logs page 1 (R) and 0.5 s after
// it logs page 0 (L), not at fixed times after the anchor (under load R came after a 1.5 s capture); L comes at +5 s, and
// a run whose L was logged before its page-1 capture ended is run once more.
// P217: the stage cursor on cell 0 animates: its ring (centre 0.0723 / 0.614 of the capture, radius to 0.06 of its width)
// stays, but two red and two blue arms outside it (out to 0.108) turn and swing, at no period a set of captures could
// match, and reach into cells 1, 2 and 3. So cells 0-3 are compared without the arms: in each capture the angles
// (3-degree sectors, two more on each side) where arm-coloured pixels lie outside the ring are found, and the pixels at
// those angles from the ring's outer band to past the arm tips (0.056 to 0.114 of the width) are left out in both
// captures; the rest is compared by the plain mean, as the other cells are. On the verifier's captures and 45 no-mod
// captures at every phase of the arms the largest masked difference of two equal pages was 0.9 (unmasked up to 26), at
// least 24 % of a cell stayed; a whole dim vanilla icon in cell 1 measures 19.3, half of cell 0 or 2 replaced 34-37, a
// stale page-1 cell 1 18.7. The limit is 5, and a cell of which less than 15 % is left fails.
const PAGES_PAD = '+0.5:R:0.1;+5:L:0.1';
const PAGES_LIMIT = 5, PAGES_SHARE = 0.15;
const NEAR_RING = [0, 1, 2, 3];
const RING = { cx: 0.0723, cy: 0.614, armFrom: 0.063, armTo: 0.108, maskFrom: 0.056, maskTo: 0.114, sectors: 120, spread: 2, minPixels: 3 };
const armColour = (r, g, b) => (r > 130 && g < 75 && b < 50 && r > 2.5 * g + 20) || (b > 120 && r < 64 && b > g + 30);
const ringSector = (x, y, cx, cy) => Math.floor(((Math.atan2(y - cy, x - cx) + Math.PI) / (2 * Math.PI)) * RING.sectors) % RING.sectors;
// The sectors of a capture (decoded PNG) that hold an arm.
function armSectors(png) {
  const cx = RING.cx * png.width, cy = RING.cy * png.height, r0 = RING.armFrom * png.width, r1 = RING.armTo * png.width;
  const count = new Array(RING.sectors).fill(0);
  for (let y = Math.max(0, Math.floor(cy - r1)); y < Math.min(png.height, cy + r1); y++) for (let x = Math.max(0, Math.floor(cx - r1)); x < Math.min(png.width, cx + r1); x++) {
    const r = Math.hypot(x - cx, y - cy);
    if (r < r0 || r > r1) continue;
    const i = (y * png.width + x) * png.channels;
    if (armColour(png.pixels[i], png.pixels[i + 1], png.pixels[i + 2])) count[ringSector(x, y, cx, cy)]++;
  }
  const arm = new Array(RING.sectors).fill(false);
  for (let k = 0; k < RING.sectors; k++) if (count[k] >= RING.minPixels) for (let d = -RING.spread; d <= RING.spread; d++) arm[(k + d + RING.sectors) % RING.sectors] = true;
  return arm;
}
// Calls fn(x, y) for every pixel of the box that no arm of the given captures covers; returns the share of the box.
function forUnmasked(pngs, [fx0, fy0, fx1, fy1], fn) {
  const p = pngs[0], arms = pngs.map(armSectors);
  const cx = RING.cx * p.width, cy = RING.cy * p.height, m0 = RING.maskFrom * p.width, m1 = RING.maskTo * p.width;
  const x0 = Math.floor(p.width * fx0), x1 = Math.ceil(p.width * fx1), y0 = Math.floor(p.height * fy0), y1 = Math.ceil(p.height * fy1);
  let n = 0;
  for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) {
    const r = Math.hypot(x - cx, y - cy);
    if (r >= m0 && r <= m1) { const k = ringSector(x, y, cx, cy); if (arms.some((a) => a[k])) continue; }
    fn(x, y);
    n++;
  }
  return n / ((x1 - x0) * (y1 - y0));
}
// Mean R, G, B of a box of a capture, without the arms.
function ringFreeMean(file, box) {
  const png = readPng(file);
  const sum = [0, 0, 0];
  let n = 0;
  forUnmasked([png], box, (x, y) => { const i = (y * png.width + x) * png.channels; for (let c = 0; c < 3; c++) sum[c] += png.pixels[i + c]; n++; });
  return sum.map((v) => (n ? v / n : 0));
}
// The difference of two captures over cell c ({ diff, share }; null if the sizes differ): cells 0-3 without the arms of
// either capture, the others whole.
function cellDifference(a, b, c) {
  if (!NEAR_RING.includes(c)) { const d = boxDifference(a, b, stageCell(c)); return d === null ? null : { diff: d, share: 1 }; }
  const pa = readPng(a), pb = readPng(b);
  if (pa.width !== pb.width || pa.height !== pb.height) return null;
  let sum = 0, n = 0;
  const share = forUnmasked([pa, pb], stageCell(c), (x, y) => {
    const ia = (y * pa.width + x) * pa.channels, ib = (y * pb.width + x) * pb.channels;
    for (let k = 0; k < 3; k++) sum += Math.abs(pa.pixels[ia + k] - pb.pixels[ib + k]);
    n++;
  });
  return { diff: n ? sum / (3 * n) : 0, share };
}
const cellFails = (d) => d === null || d.diff > PAGES_LIMIT || d.share < PAGES_SHARE;
const fmtCell = (d) => (d === null ? 'size differs' : `${d.diff.toFixed(1)}${d.share < 1 ? ` (${(100 * d.share).toFixed(0)} % compared)` : ''}`);
// The output index of the first page-`page` line after the first page-1 line (-1: none).
function pageLineAfterR(out, page) {
  const all = [...out.matchAll(STAGE_PAGE_LINE)];
  const r = all.findIndex((m) => m[1] === '1');
  const m = r < 0 ? null : all.slice(page === 1 ? r : r + 1).find((x) => Number(x[1]) === page);
  return m ? m.index : -1;
}
const pageCue = (name, page, prefix) => ({ name, delay: 0.5, prefix, when: (o) => pageLineAfterR(o, page) >= 0 });

gameTest('stage-pages: R opens the runtime page of the fixture stage-pages (cell 0 the magenta icon of 0x40, cell 1 the dark green of the locked 0x41, the other cells empty), the same on three runs; L goes back to the vanilla page, equal to the no-mod band; a click on the indicator\'s "> R" (mouse-menus) opens the page', async () => {
  const p = [];
  const root = makeGameRoot('stage-pages', 'stage-pages', ['stage-pages'], { skipLogos: true, skipMovie: true });
  writeStagePagesPictures(root.mods);
  const options = (prefix) => ({ headless: false, until: STAGE_SELECT_UP, pad: PAGES_PAD, killMs: 90000,
    cues: [pageCue('page1', 1, `${prefix}p1_`), pageCue('page0', 0, `${prefix}p0_`)], extraEnv: { OPGA_TEST_ENTER: 'stage_select:stage=0' } });
  // The page-1 capture must be done before L's page 0 was logged.
  const inOrder = (res) => { const l = pageLineAfterR(res.output, 0); return l < 0 || (res.cues[0].doneAt !== null && res.cues[0].doneAt <= l); };
  writeDirectConfig(root.userData, ['stage-pages']);
  const runs = [];
  for (let i = 0; i < 3; i++) {
    let res = await runGameTwice(root.userData, options(`stagepages_${i}_`));
    if (res.seen && !inOrder(res)) {
      console.log(`      run ${i + 1}: L was logged before the page-1 capture ended; once more`);
      res = await runGameTwice(root.userData, options(`stagepages_${i}_`));
    }
    if (!inOrder(res)) p.push(`run ${i + 1}: L was logged before the page-1 capture ended (twice)`);
    runs.push(res);
  }
  // The pointer run: the keyboard and mouse reach the game only without OPGA_PAD_ISOLATE (pad.cpp skips InputMapping and
  // input.pad_read under it), so this run alone lets them in; the click is scripted (OPGA_INPUT_SCRIPT, anchored); the
  // capture waits for page 1.
  const pointer = await runGameTwice(root.userData, { headless: false, until: STAGE_SELECT_UP, pad: '', cues: [pageCue('page1', 1, 'stagepages_ptr_')],
    input: `+1:MOVE_${NEXT_ARROW[0]}_${NEXT_ARROW[1]};+1.4:MOUSE_LEFT:0.15`, killMs: 90000, cueMs: 15000,
    extraEnv: { OPGA_TEST_ENTER: 'stage_select:stage=0', OPGA_PAD_ISOLATE: '0' } });
  writeDirectConfig(root.userData, []);
  const off = await runGameTwice(root.userData, { headless: false, until: STAGE_SELECT_UP, shots: { prefix: 'stagepages_off_', times: [6] }, pad: PAGES_PAD,
    killMs: 90000, extraEnv: { OPGA_TEST_ENTER: 'stage_select:stage=0' } });
  for (const [label, res] of [...runs.map((r, i) => [`run ${i + 1}`, r]), ['pointer run', pointer], ['no mod', off]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the stage select did not take input`);
  }
  const first = runs[0].output;
  const up = first.match(STAGE_SELECT_UP);
  if (up && (up[2] !== '0' || up[3] !== '0x0')) p.push(`the cursor starts on item ${up[2]} value ${up[3]}, not fsm_a (0, 0x0)`);
  for (const [i, r] of runs.entries()) {
    const lines = pageLines(r.output);
    console.log(`      run ${i + 1}: pages ${lines.map((l) => l.page).join(' -> ') || 'none'}${i === 0 && lines[0] ? `; page 1 cells ${lines[0].cells}` : ''}`);
    if (lines.map((l) => l.page).join(',') !== '1,0') p.push(`run ${i + 1}: pages ${lines.map((l) => l.page).join(',')} (1, 0 expected: R, L)`);
    const cells = lines[0]?.cells.split(' ') ?? [];
    if (cells[0] !== '0:0x40/1' || cells[1] !== '1:-1/2') p.push(`run ${i + 1}: page 1 starts ${cells.slice(0, 2).join(' ')} (0:0x40/1 1:-1/2 expected)`);
    if (cells.slice(2).some((c) => !c.endsWith(':-1/4'))) p.push(`run ${i + 1}: page 1 has other cells than empty ones after cell 1`);
  }
  const pointerPages = pageLines(pointer.output).map((l) => l.page).join(',');
  console.log(`      pointer run: ${pointer.output.match(/mouse: CellListView [0-9A-F]{8} click on item \d+.*$/m)?.[0] ?? 'no click line'}; pages ${pointerPages || 'none'}`);
  if (!/mouse: CellListView [0-9A-F]{8} click on item 23/.test(pointer.output)) p.push('pointer run: the pointer adapter took no click on item 23 (the "> R" arrow)');
  if (pointerPages !== '1') p.push(`pointer run: pages ${pointerPages} (1 expected: the click on "> R")`);
  if (!/^\[mods\] stage pages: stage select 0x[0-9A-F]+, 1 runtime page\(s\); 0x40 state 0, 0x41 state 2$/m.test(first)) p.push('no "stage pages: stage select .., 1 runtime page(s); 0x40 state 0, 0x41 state 2" line');
  if (pageLines(off.output).length || /\[mods\] stage pages:/.test(off.output)) p.push('no mod: a stage pages line');
  // The pointer adapter's targets (pointer run): the usable cells and the indicator's arrows 22 / 23.
  const pointerUp = pointer.output.match(STAGE_SELECT_UP)?.[1];
  const pointerList = pointerUp ? (parseInt(pointerUp, 16) + 0x2250).toString(16).toUpperCase().padStart(8, '0') : null;
  const targetLines = pointerList ? [...pointer.output.matchAll(new RegExp(`mouse: menu CellListView ${pointerList} selected -?\\d+ items(.*)$`, 'gm'))] : [];
  if (!targetLines.some((m) => / 22:/.test(m[1]) && / 23:/.test(m[1]))) p.push('the pointer adapter lists no indicator arrows (items 22 / 23)');
  const files = runs.map((r) => [r.cues?.[0]?.file, r.cues?.[1]?.file]);
  const offFile = off.captured.find((f) => f.endsWith('stagepages_off_6.png'));
  const pointerFile = pointer.cues?.[0]?.file;
  if (files.flat().some((x) => !x) || !offFile || !pointerFile) p.push('a capture is missing');
  else {
    const fmt = (v) => v.map((c) => c.toFixed(0)).join('/');
    const magenta = (m) => m[0] > 2 * m[1] + 20 && m[2] > 2 * m[1] + 20;
    for (const [i, f] of files.entries()) {
      const dock = ringFreeMean(f[0], iconCore(0)), loft = ringFreeMean(f[0], iconCore(1)), back = ringFreeMean(f[1], iconCore(0));
      if (i === 0) console.log(`      page 1: cell 0 mean ${fmt(dock)}, cell 1 mean ${fmt(loft)}; after L cell 0 mean ${fmt(back)}`);
      if (!magenta(dock)) p.push(`run ${i + 1}: cell 0 is not the magenta icon (${fmt(dock)})`);
      if (!(loft[1] > loft[0] + 5 && loft[1] > loft[2] + 5 && loft[1] < dock[0])) p.push(`run ${i + 1}: cell 1 is not the dark green icon (${fmt(loft)})`);
      if (magenta(back)) p.push(`run ${i + 1}: after L cell 0 is still the magenta icon (${fmt(back)})`);
    }
    const clicked = ringFreeMean(pointerFile, iconCore(0));
    console.log(`      pointer run, after the click: cell 0 mean ${fmt(clicked)}`);
    if (!magenta(clicked)) p.push(`pointer run: after the click cell 0 is not the magenta icon (${fmt(clicked)})`);
    // The three runs' page 1, every cell (0-3 without the cursor's arms).
    const between = [1, 2].map((k) => Array.from({ length: 22 }, (_, c) => cellDifference(files[0][0], files[k][0], c)));
    console.log(`      page 1, run 1 vs runs 2 / 3 at cells 0-3: ${between.map((r) => r.slice(0, 4).map(fmtCell).join(' / ')).join(', ')}`);
    for (const [k, row] of between.entries()) for (let c = 0; c < 22; c++) if (cellFails(row[c])) p.push(`page 1: run ${k + 2} differs from run 1 at cell ${c} by ${fmtCell(row[c])}`);
    // Back on the vanilla page: every cell of the icon band as without the mod (the cursor on fsm_a in both; cells 0-3
    // without the arms). Page 1 would fail here: its cells 2-21 are empty.
    const vsOff = files.map((f) => Array.from({ length: 22 }, (_, c) => cellDifference(f[1], offFile, c)));
    console.log(`      vanilla page after L, run 1 vs no mod: cells 0-3 ${vsOff[0].slice(0, 4).map(fmtCell).join(' / ')}; worst cell ${Math.max(...vsOff[0].map((d) => d?.diff ?? Infinity)).toFixed(1)}`);
    for (const [r, row] of vsOff.entries()) for (let c = 0; c < 22; c++) if (cellFails(row[c])) p.push(`run ${r + 1}: after L, cell ${c} differs from the no-mod page by ${fmtCell(row[c])}`);
    const indicator = boxDifference(files[0][0], offFile, [0.70, 0.885, 0.98, 0.935]);
    console.log(`      indicator box, run 1 page 1 vs no mod: ${indicator?.toFixed(1)}`);
  }
  return [p, { ...runs[0], seconds: [...runs, pointer, off].reduce((t, r) => t + r.seconds, 0) }];
});

gameTest('stage-pages-pick: R then A on cell 0 of the runtime page starts the battle on the extended stage 0x40 (settings +0xE4, battle parameter +0x10), ended by ko:p2@frames=300', async () => {
  const p = [];
  const root = makeGameRoot('stage-pages-pick', 'stage-pages', ['stage-pages'], { skipLogos: true, skipMovie: true });
  writeStagePagesPictures(root.mods);
  writeDirectConfig(root.userData, ['stage-pages']);
  const env = { OPGA_TEST_ENTER: 'stage_select:stage=0', OPGA_TEST_FORCE: 'ko:p2@frames=300', OPGA_TEST_BATTLE_PROBE: '1',
    OPGA_TEST_STAGE_PROBE: String(STAGE_PROBE_FRAMES) };
  const res = await runGameTwice(root.userData, { headless: true, until: BATTLE_OVER, afterMs: 1000, pad: '+0.5:R:0.1;+1.5:A:0.2', killMs: 120000, extraEnv: env });
  gameCommon(res, p);
  const out = res.output;
  const result = out.match(/^\[test-entry\] stage_select: result 6, stage (0x[0-9A-F]+) mode (\d+), settings/m);
  const probe = stageProbe(out);
  console.log(`      ${pageLines(out).map((l) => `page ${l.page}`).join(', ') || 'no page'}; ${out.match(/^\[mods\] stage pages: A on .*$/m)?.[0] ?? 'no A line'}; result 6 stage ${result?.[1] ?? '-'} mode ${result?.[2] ?? '-'}; parameter +0x10 ${probe.param ?? '-'}, StageMan +4 ${probe.stage ?? '-'}; ${res.seconds.toFixed(1)} s`);
  if (pageLines(out)[0]?.page !== 1) p.push('R did not open page 1');
  if (!/^\[mods\] stage pages: A on cell 0 \(0x40\) of page 1$/m.test(out)) p.push('no "stage pages: A on cell 0 (0x40) of page 1" line');
  if (!result || result[1] !== '0x40' || result[2] !== '0') p.push(`the battle is not stage 0x40 mode 0 (${result?.[0] ?? 'no result 6 line'})`);
  if (probe.param !== '0x40' || probe.stage !== '0x40') p.push(`battle parameter +0x10 ${probe.param}, StageMan +4 ${probe.stage} (0x40 expected)`);
  if (!probe.requests.some((r) => r === '0x40 0 stage/fsm_a_0.pac')) p.push(`the loader did not ask for the base's stage/fsm_a_0.pac (${probe.requests.join('; ')})`);
  if (!res.seen) p.push('no battle.end (ko:p2@frames=300)');
  return [p, res];
});

gameTest('stage-pages-locked: A on the locked 0x41 (cell 1 of the runtime page) is refused as on a locked vanilla stage: no battle within 4 s', async () => {
  const p = [];
  const root = makeGameRoot('stage-pages-locked', 'stage-pages', ['stage-pages'], { skipLogos: true, skipMovie: true });
  writeStagePagesPictures(root.mods);
  writeDirectConfig(root.userData, ['stage-pages']);
  const env = { OPGA_TEST_ENTER: 'stage_select:stage=0', OPGA_TEST_BATTLE_PROBE: '1' };
  const A_LINE = /^\[mods\] stage pages: A on cell 1 \(-1, refused, locked 0x41\) of page 1$/m;
  const res = await runGameTwice(root.userData, { headless: true, until: A_LINE, afterMs: 4000, pad: '+0.5:R:0.1;+1:DOWN:0.1;+1.8:A:0.2', killMs: 90000, extraEnv: env });
  gameCommon(res, p);
  const out = res.output;
  console.log(`      ${pageLines(out).map((l) => `page ${l.page}`).join(', ') || 'no page'}; ${out.match(/^\[mods\] stage pages: A on .*$/m)?.[0] ?? 'no A line'}; ${res.seconds.toFixed(1)} s`);
  if (!res.seen) p.push('no "stage pages: A on cell 1 (-1, refused, locked 0x41) of page 1" line');
  if (/^\[test-entry\] stage_select: result 6/m.test(out)) p.push('a battle started from the locked stage');
  if (/battle probe battle\.start|versus: the round is running/.test(out)) p.push('a round started');
  return [p, res];
});

// ---- phase 4 step 5: the extended record and the mod save store ----

const STORE_STEM = 'AF-GOQE-ONE PIECE_GRAND ADVENTURE';
const storeFolder = (userData) => path.join(userData, 'USA', 'ModSaves', 'Card A', STORE_STEM);
const readOr = (file) => (fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : null);
// "[entries.\"<id>\"]" ... "<block> = \"<hex>\"" of a store mod file.
const storeBlock = (text, stringId, block) => {
  const at = text?.indexOf(`[entries."${stringId}"]`) ?? -1;
  if (at < 0) return null;
  const section = text.slice(at).split(/\r?\n\[/)[0];
  const m = section.match(new RegExp(`^${block} = "([0-9A-F]*)"$`, 'm'));
  return m ? Buffer.from(m[1], 'hex') : null;
};
const RECORD_PROBE_SET = /^\[mods\] record probe \(set\): character 0x20 state (\d+) experience (\d+), stage 0x40 state (\d+);.*HasJoinedCrew ([0-9A-F: ]+); (\d+) routed, (\d+) on an unknown record$/m;
const RECORD_PROBE_LOADED = /^\[mods\] record probe \(loaded\): character 0x20 state (\d+) experience (\d+), stage 0x40 state (\d+);.*$/m;
const CARD_READ = /CARD: read slot A file \d+ length \d+ -> 0/;
const filesOf = (dir) => (fs.existsSync(dir) ? fs.readdirSync(dir).sort() : []);
const folderBytes = (dir) => Object.fromEntries(filesOf(dir).map((f) => [f, fs.readFileSync(path.join(dir, f)).toString('hex')]));
function writeStoreConfig(userData, enabled) {
  fs.writeFileSync(path.join(userData, 'Config.toml'),
    `# Written by tools/mods-check.mjs (record-store)\n[paths]\ndvd_root = "${DISC.replaceAll('\\', '/')}"\nmods_root = "../mods"\n\n` +
    `[mods]\ndisabled = []\nenabled = [${enabled.map((id) => JSON.stringify(id)).join(', ')}]\n\n[mods.quick-start]\nauto_load_save = true\nskip_logos = true\nskip_opening_movie = true\n\n` +
    '[video]\nwindow_width = 1280\nwindow_height = 960\n');
}

gameTest('record-store: an extended entry\'s record rows go to USA/ModSaves/Card A/<stem>/registry-probe.toml after the card write, come back after a restart, stay when the mod is off or missing; the GCI stays the golden vanilla save', async () => {
  const p = [];
  const { res, gci } = await freshSaveRun('record-store', { fixture: 'registry-probe', enabled: ['registry-probe'], extraEnv: { OPGA_TEST_RECORD_PROBE: '1' } });
  const root = path.join(GAME_BASE, 'record-store');
  const userData = path.join(root, 'UserData'), mods = path.join(root, 'mods');
  const folder = storeFolder(userData);
  gameCommon(res, p);
  if (!res.seen) p.push('run 1: no "quick start: new save written"');
  const set = res.output.match(RECORD_PROBE_SET);
  console.log(`      run 1: ${set?.[0] ?? 'no record probe line'}`);
  if (!set) p.push('run 1: no "[mods] record probe (set): ..." line');
  else {
    if (set[1] !== '0' || set[2] !== '1234' || set[3] !== '0') p.push(`run 1: the probe read ${set[1]} / ${set[2]} / ${set[3]}, not 0 / 1234 / 0`);
    const crew = Object.fromEntries(set[4].trim().split(' ').map((kv) => kv.split(':')).map(([k, v]) => [parseInt(k, 16), v]));
    for (let id = 0x18; id <= 0x20; id++) if (crew[id] !== '0') p.push(`run 1: HasJoinedCrew 0x${id.toString(16)} = ${crew[id]}, not 0 (a hidden row)`);
    if (set[6] !== '0') p.push(`run 1: ${set[6]} routed call(s) met an unknown record`);
  }
  if (!/^\[mods\] extended record: 2 entries, routed ids: character from 0x18, stage from 0x40; region 0x[0-9A-F]{8} \+0x26800$/m.test(res.output)) p.push('run 1: no "[mods] extended record: 2 entries, routed ids: character from 0x18, stage from 0x40; region ..." line');
  if (!/^\[mods\] save store: written Card A\/AF-GOQE-ONE PIECE_GRAND ADVENTURE \(registry-probe\.toml; card sum 0x[0-9A-F]{8}\)$/m.test(res.output)) p.push('run 1: no "[mods] save store: written Card A/<stem> (registry-probe.toml; ...)" line');
  const modFile = readOr(path.join(folder, 'registry-probe.toml'));
  const progress = storeBlock(modFile, 'registry-probe:probe', 'progress'), stage = storeBlock(modFile, 'registry-probe:arena', 'stage');
  console.log(`      run 1: registry-probe.toml ${modFile ? `${modFile.length} bytes` : 'missing'}; experience ${progress && progress.length === 0x34 ? progress.readUInt32BE(0x14) : '-'}, state ${progress && progress.length === 0x34 ? progress.readUInt32BE(8) : '-'}, stage ${stage && stage.length === 4 ? stage.readUInt32BE(0) : '-'}`);
  if (!progress || progress.length !== 0x34 || progress.readUInt32BE(0x14) !== 1234 || progress.readUInt32BE(0) !== 0x20 || progress.readUInt32BE(8) !== 0) p.push('run 1: registry-probe.toml does not hold the probe\'s progress row (id 0x20, state 0, experience 1234)');
  if (!stage || stage.length !== 4 || stage.readUInt32BE(0) !== 0) p.push('run 1: registry-probe.toml does not hold the arena\'s stage word 0');
  if (!storeBlock(modFile, 'registry-probe:probe', 'results')) p.push('run 1: registry-probe.toml has no results row');
  const storeToml = readOr(path.join(folder, 'store.toml'));
  if (!storeToml || !readOr(path.join(folder, 'ids.toml'))) p.push('run 1: store.toml or ids.toml is missing');
  if (gci) {
    const sum = gci.readUInt32BE(0x2084);
    if (!storeToml?.includes(`sum = 0x${sum.toString(16).toUpperCase().padStart(8, '0')}`)) p.push(`run 1: store.toml's sum is not the GCI's checksum word 0x${sum.toString(16)}`);
    if (!modFile?.includes(`sum = 0x${sum.toString(16).toUpperCase().padStart(8, '0')}`)) p.push('run 1: registry-probe.toml\'s sum is not the GCI\'s');
    const { sha256 } = freshSaveHash(gci);
    if (sha256 !== FRESH_SAVE_GOLDEN) p.push(`run 1: record hash ${sha256} is not the golden ${FRESH_SAVE_GOLDEN} (an extended write reached the card)`);
  } else p.push(`run 1: no ${FRESH_SAVE_GCI}`);
  const cardA = filesOf(path.join(userData, 'USA', 'Card A'));
  if (cardA.join('|') !== `${STORE_STEM}.gci`) p.push(`run 1: Card A holds ${cardA.join(', ') || 'nothing'}, not only the GCI`);
  let seconds = res.seconds;

  // Run 2: the same root, the probe reads after the boot load.
  const two = await runGameTwice(userData, { headless: true, until: RECORD_PROBE_LOADED, afterMs: 1500, pad: '', killMs: 60000, extraEnv: { OPGA_TEST_RECORD_PROBE: 'read' } });
  seconds += two.seconds;
  gameCommon(two, p);
  const loaded = two.output.match(RECORD_PROBE_LOADED);
  console.log(`      run 2: ${loaded?.[0] ?? 'no loaded probe'}`);
  if (!loaded || loaded[2] !== '1234' || loaded[1] !== '0' || loaded[3] !== '0') p.push(`run 2: after the boot load the probe reads ${loaded ? `${loaded[1]} / ${loaded[2]} / ${loaded[3]}` : 'nothing'}, not 0 / 1234 / 0`);
  if (!/^\[mods\] extended record: record 0x[0-9A-F]{8} loaded; 2 entries from the mod save store Card A\/AF-GOQE-ONE PIECE_GRAND ADVENTURE$/m.test(two.output)) p.push('run 2: no "[mods] extended record: record ... loaded; 2 entries from the mod save store Card A/<stem>" line');

  // Run 3: registry-probe off; its file stays and is noted.
  const before = folderBytes(folder);
  writeStoreConfig(userData, []);
  const three = await runGameTwice(userData, { headless: true, until: CARD_READ, afterMs: 5000, pad: '', killMs: 60000 });
  seconds += three.seconds;
  gameCommon(three, p);
  if (!three.seen) p.push('run 3: the card was not read');
  if (/quick start: .*memory-card window shown/.test(three.output)) p.push('run 3: the card load showed a card window');
  if (!three.report.includes('registry-probe.toml kept, not loaded (the mod is off or missing)')) p.push('run 3: the report does not note registry-probe.toml as kept and not loaded');
  if (JSON.stringify(folderBytes(folder)) !== JSON.stringify(before)) p.push('run 3: the store folder changed with the mod off');

  // Run 4: the GCI deleted (a new save on this test card), registry-other on, registry-probe off.
  fs.rmSync(path.join(userData, FRESH_SAVE_GCI), { force: true });
  fs.cpSync(path.join(FIXTURES, 'registry-other'), mods, { recursive: true });
  writeStoreConfig(userData, ['registry-other']);
  const probeFile = fs.readFileSync(path.join(folder, 'registry-probe.toml'));
  const four = await runGameTwice(userData, { headless: true, until: NEW_SAVE_WRITTEN, afterMs: 3000, pad: '', killMs: 60000 });
  seconds += four.seconds;
  gameCommon(four, p);
  if (!four.seen) p.push('run 4: no "quick start: new save written"');
  const files4 = filesOf(folder);
  console.log(`      run 4: the store folder holds ${files4.join(', ')}`);
  if (!files4.includes('registry-other.toml')) p.push('run 4: no registry-other.toml');
  if (!fs.readFileSync(path.join(folder, 'registry-probe.toml')).equals(probeFile)) p.push('run 4: registry-probe.toml changed while the mod was missing');
  if (!readOr(path.join(folder, 'store.toml'))?.includes('"registry-probe"')) p.push('run 4: store.toml does not list the kept registry-probe.toml');
  const gci4 = readOr(path.join(userData, FRESH_SAVE_GCI)) !== null ? fs.readFileSync(path.join(userData, FRESH_SAVE_GCI)) : null;
  if (!gci4 || freshSaveHash(gci4).sha256 !== FRESH_SAVE_GOLDEN) p.push('run 4: the new save\'s record hash is not the golden one');

  // Run 5: registry-probe on again: its progress comes back.
  writeStoreConfig(userData, ['registry-probe', 'registry-other']);
  const five = await runGameTwice(userData, { headless: true, until: RECORD_PROBE_LOADED, afterMs: 1500, pad: '', killMs: 60000, extraEnv: { OPGA_TEST_RECORD_PROBE: 'read' } });
  seconds += five.seconds;
  gameCommon(five, p);
  const back = five.output.match(RECORD_PROBE_LOADED);
  console.log(`      run 5: ${back?.[0] ?? 'no loaded probe'}`);
  if (!back || back[2] !== '1234') p.push(`run 5: re-added, the probe reads experience ${back?.[2] ?? 'nothing'}, not 1234`);
  return [p, { ...res, seconds }];
});

gameTest('record-fail: a failed card write drops the mod save store\'s snapshot: no USA/ModSaves/Card A folder', async () => {
  const p = [];
  // The fresh-save route; a failed write never prints "new save written", so the run ends after the store's line.
  const { userData } = makeGameRoot('record-fail', 'registry-probe', ['registry-probe'], { skipLogos: true, skipMovie: true });
  writeStoreConfig(userData, ['registry-probe']);
  const res = await runGameTwice(userData, { headless: true, until: /the snapshot is dropped/, afterMs: 3000, pad: '', killMs: 60000,
    extraEnv: { OPGA_TEST_RECORD_PROBE: '1', OPGA_TEST_CARD_WRITE_FAIL: '1' } });
  gameCommon(res, p);
  if (!/CARD: write slot A file \d+ length \d+ \(failed on purpose: OPGA_TEST_CARD_WRITE_FAIL\) -> -5/.test(res.output)) p.push('no failed write of slot A');
  if (!RECORD_PROBE_SET.test(res.output)) p.push('no "[mods] record probe (set)" line (nothing to keep)');
  if (!/^\[mods\] save store: the card write of Card A\/AF-GOQE-ONE PIECE_GRAND ADVENTURE failed \(result -5\); the snapshot is dropped, the store is unchanged$/m.test(res.output)) p.push('no "[mods] save store: the card write ... failed ...; the snapshot is dropped" line');
  if (fs.existsSync(path.join(userData, 'USA', 'ModSaves', 'Card A'))) p.push(`USA/ModSaves/Card A exists: ${filesOf(path.join(userData, 'USA', 'ModSaves', 'Card A')).join(', ')}`);
  return [p, res];
});

// ---- phase 6 step 3: costume owned state in a game (docs/mod-system-phase6.md step 3) ----

// The fresh-save route with costume-add and costume-more on (fixture costume-add): the fixture's script asks
// opga.costume.owned / list / label / get on the first frame with a record (the guest backend: GetCostumeFlags 80193574,
// an extended fighter's row through the extended record), unlocks robe (an extended index: the store) and red-two (slot
// 2 of costume-add:red: SetCostumeOwned 80075B5C through the extended record) and logs them again; the GCI keeps the
// golden record hash (no costume reaches the card) and the store file costume-add.toml holds costume-add:red's progress
// row, whose owned byte (+4) is its costumes' default (red-zero and red-one owned, 0x03) with red-two's unlock (0x07),
// and robe = true in [costumes].
gameTest('costume-store: costume owned state, lists and labels through the game\'s record and the store; unlocks of a store costume and an extended fighter\'s slot; the GCI stays golden', async () => {
  const p = [];
  const { res, gci } = await freshSaveRun('costume-store', { fixture: 'costume-add', enabled: ['costume-add', 'costume-more'] });
  gameCommon(res, p);
  if (!res.seen) p.push('no "quick start: new save written"');
  if (!gci) p.push(`no ${FRESH_SAVE_GCI}`);
  else if (freshSaveHash(gci).sha256 !== FRESH_SAVE_GOLDEN) p.push(`the record hash ${freshSaveHash(gci).sha256} is not the golden one`);
  const lines = res.output.split(/\r?\n/);
  const find = (re) => lines.find((l) => re.test(l));
  const before = find(/\[mod:costume-add\] costumes owned \(frame \d+\): /);
  console.log(`      ${before ?? 'no owned line'}`);
  const wantBefore = 'vanilla:luf/0=true vanilla:luf/1=false vanilla:luf/4=true vanilla:zor/1=false sun-vest=true robe=false red-zero=true red-one=true red-two=false';
  if (!before?.endsWith(wantBefore)) p.push(`owned before: ${before}`);
  for (const want of ['[mod:costume-add] costume list vanilla:luf: costume-add:straw-coat vanilla:luf/0 vanilla:luf/1 vanilla:luf/2 vanilla:luf/3 vanilla:luf/4 costume-add:sun-vest costume-more:beach',
    '[mod:costume-add] costume list costume-add:red: costume-add:red-zero costume-add:red-one costume-add:red-two',
    '[mod:costume-add] costume labels: sun-vest=Sun Vest (7P) vanilla:luf/1=Coat vanilla:luf/2=vanilla:2 robe=6P',
    '[mod:costume-add] costume red-two: fighter 0x20 index 2 model 3 base vanilla:uso/0',
    '[mods] costumes costume-add:red (0x20): character.attributes count 3 (was 5), 3 costume(s)',
    '[mods] costume.unlock costume-add:robe (vanilla:zor 0x01 index 5): store of costume-add, now owned',
    '[mods] costume.unlock costume-add:red-two (costume-add:red 0x20 index 2): SetCostumeOwned(0x20, 2, 1), now owned',
    '[mod:costume-add] costumes owned after the unlocks: vanilla:luf/0=true vanilla:luf/1=false vanilla:luf/4=true vanilla:zor/1=false sun-vest=true robe=true red-zero=true red-one=true red-two=true']) {
    if (!lines.some((l) => l.includes(want))) p.push(`no line "${want}"`);
  }
  const store = path.join(GAME_BASE, 'costume-store', 'UserData', 'USA', 'ModSaves', 'Card A', 'AF-GOQE-ONE PIECE_GRAND ADVENTURE', 'costume-add.toml');
  const text = fs.existsSync(store) ? fs.readFileSync(store, 'utf8') : null;
  if (!text) p.push('no store file costume-add.toml');
  else {
    const red = text.split('[entries."costume-add:red"]')[1]?.match(/^progress = "([0-9A-Fa-f]+)"/m)?.[1];
    const owned = red ? parseInt(red.slice(8, 10), 16) : null;
    const robe = /^"costume-add:robe" = true$/m.test(text);
    console.log(`      store: costume-add:red progress +4 = ${owned === null ? 'none' : '0x' + owned.toString(16).padStart(2, '0')}; [costumes] robe ${robe}`);
    // The script unlocks on the first frame with a record, long before quick start's new save copies the record.
    if (owned !== 0x07) p.push(`costume-add:red's owned byte is ${owned}, not 0x07 (the default 0x03 and red-two's unlock)`);
    if (!robe) p.push('no "costume-add:robe" = true in [costumes]');
  }
  return [p, res];
});

// ---- phase 6 step 4: the five-slot rows and the costume files in battle (docs/mod-system-phase6.md I5, step 4; fixture
// costume-add) ----
//   - costume-battle (headless): versus:p1=0,p1costume=costume-add:sun-vest (index 6, model number 7): the probe's model
//     variant 0x6, the requests chara/luf_1p_c.pac, luf_7p_a.pac, luf_7p_b.pac, a read from costume-add (the derived pack
//     a), the part record in mod RAM with default_hide 0x18 and the head offset 0.5, the one-shot of InitShapeTable, ko:p2;
//     a second run with p1costume=1 keeps the vanilla path (luf_2p_a / _2p_b, the relocated row, no costume wrap line).
//   - costume-extended (headless): versus:p1=costume-add:red,p1costume=costume-add:red-two (slot 2 of the extended
//     fighter based on Usopp): model variant 0x2, requests chara/x20_3p_a.pac and x20_3p_b.pac, both aliases of Usopp's
//     costume-0 packs (red-two's base), the slot's rows written from vanilla:uso/0, ko:p2.
//   - costume-look (windowed, three runs and one with costume 0; stage 0xA, p2cpu=0): the sun vest's pack a paints
//     Luffy's body magenta, so magenta pixels fill part of the fighter box 2 s after the round runs (agreeing), none with
//     costume 0.
const COSTUME_LINE = (n) => new RegExp(`^\\[chara-probe\\] P${n} costume (0x[0-9A-F]+): part record (0x[0-9A-F]{8}): \\+0 (0x[0-9A-F]+) \\+4 (0x[0-9A-F]+) \\+8 (0x[0-9A-F]+) \\+C (0x[0-9A-F]+), (\\d+) part\\(s\\); head offset (-?[0-9.e+-]+)$`, 'm');
function costumeRoot(name) {
  const root = makeGameRoot(name, 'costume-add', ['costume-add'], { skipLogos: true, skipMovie: true });
  writeDirectConfig(root.userData, ['costume-add']);
  return root;
}
async function costumeRun(userData, enter) {
  const env = { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_CHARA_PROBE: String(CHARA_PROBE_FRAMES),
    OPGA_TEST_BATTLE_PROBE: '1' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 120000, extraEnv: env });
  const probe = charaProbe(res.output);
  const c = res.output.match(COSTUME_LINE(1));
  probe.p1.part = c ? { costume: c[1], record: c[2], show: c[3], defaultHide: c[4], hide: c[5], forceShow: c[6], parts: Number(c[7]), head: Number(c[8]) } : null;
  return { res, probe };
}
const showCostume = (f) => `P1 ${f.id ?? '-'} costume ${f.costume ?? '-'} model ${f.model ?? '-'}; requests ${f.requests.join(', ') || '-'}; part ${f.part ? `${f.part.record} +4 ${f.part.defaultHide} ${f.part.parts} part(s), head ${f.part.head}` : '-'}`;

gameTest('costume-battle: p1costume=costume-add:sun-vest (index 6) loads chara/luf_7p_a.pac from the mod and _7p_b as an alias, with its part record and head offset from mod RAM; p1costume=1 keeps the vanilla rows and files', async () => {
  const p = [];
  const { userData } = costumeRoot('costume-battle');
  const run = await costumeRun(userData, 'versus:p1=0,p1costume=costume-add:sun-vest,p2=1,stage=0xA');
  charaCommon('costume-battle', run, p);
  const a = run.probe.p1, out = run.res.output;
  console.log(`      sun-vest: ${showCostume(a)}; ${run.res.seconds.toFixed(1)} s`);
  if (!/^\[test-entry\] p1costume costume-add:sun-vest = index 6, model number 7$/m.test(out)) p.push('no "[test-entry] p1costume costume-add:sun-vest = index 6, model number 7" line');
  if (a.id !== '0x0' || a.costume !== '0x6' || a.model !== '0x6') p.push(`P1 ${a.id} costume ${a.costume} model variant ${a.model} (0x0 / 0x6 / 0x6 expected)`);
  const want = ['0x0 chara/luf_1p_c.pac', '0x0 chara/luf_7p_a.pac', '0x0 chara/luf_7p_b.pac'];
  if (a.requests.slice(0, 3).join(', ') !== want.join(', ')) p.push(`P1 requests ${a.requests.join(', ') || 'none'} (${want.join(', ')} expected)`);
  for (const text of ['[mods] oga2.apf:/chara/luf_7p_a.pac from costume-add',
    '[mods] costume costume-add:sun-vest: /chara/luf_7p_b.pac an alias of /chara/luf_1p_b.pac',
    '[mods] costume costume-add:sun-vest: /battle/vs/eng_luf_7p.pac an alias of /battle/vs/eng_luf_1p.pac',
    '[mods] fighter.part_records: costume-add:sun-vest takes its part record (InitShapeTable, SetupFighter\'s masks)']) {
    if (!out.includes(text)) p.push(`no "${text}" line`);
  }
  const composed = out.match(/^\[mods\] costume costume-add:sun-vest: files\.pack_a \/chara\/luf_7p_a\.pac composed, (\d+) bytes, FNV-1a 64 ([0-9A-F]{16}), 1 entry operation\(s\)$/m);
  if (!composed) p.push('no composed line of the derived pack a (1 entry operation)');
  const rows = out.match(/^\[mods\] costume rows costume-add:sun-vest: vanilla:luf 0x00 index 6, model number 7, part record (0x[0-9A-F]{8}) \(mod RAM of vanilla:luf\/0; default_hide, head_offset_y\), head offset 0\.5, logic variant 0$/m);
  if (!rows) p.push('no "[mods] costume rows costume-add:sun-vest ..." line');
  if (!a.part || a.part.record !== rows?.[1] || a.part.defaultHide !== '0x18' || a.part.head !== 0.5 || a.part.parts < 1) p.push(`P1 part record ${JSON.stringify(a.part)} (the record of the rows line, +4 0x18, head 0.5)`);
  // Costume 1: the vanilla path.
  const base = await costumeRun(userData, 'versus:p1=0,p1costume=1,p2=1,stage=0xA');
  charaCommon('costume-battle costume 1', base, p);
  const b = base.probe.p1;
  console.log(`      costume 1: ${showCostume(b)}; ${base.res.seconds.toFixed(1)} s`);
  const wantBase = ['0x0 chara/luf_1p_c.pac', '0x0 chara/luf_2p_a.pac', '0x0 chara/luf_2p_b.pac'];
  if (b.model !== '0x1' || b.requests.slice(0, 3).join(', ') !== wantBase.join(', ')) p.push(`costume 1: model ${b.model}, requests ${b.requests.join(', ')}`);
  if (!b.part || b.part.record === rows?.[1] || !/^0x818/.test(b.part.record)) p.push(`costume 1: part record ${b.part?.record} (the relocated row expected)`);
  if (/fighter\.part_records: /.test(base.res.output) || /fighter\.model: /.test(base.res.output)) p.push('costume 1: a costume wrap answered');
  return [p, { ...run.res, seconds: run.res.seconds + base.res.seconds }];
});

gameTest('costume-extended: the extended fighter costume-add:red in its third costume (slot 2) loads chara/x20_3p_a.pac, an alias of its base costume vanilla:uso/0', async () => {
  const p = [];
  const { userData } = costumeRoot('costume-extended');
  const run = await costumeRun(userData, 'versus:p1=costume-add:red,p1costume=costume-add:red-two,p2=9,stage=0xA');
  charaCommon('costume-extended', run, p);
  const a = run.probe.p1, out = run.res.output;
  console.log(`      red-two: ${showCostume(a)}; ${run.res.seconds.toFixed(1)} s`);
  if (a.id !== '0x20' || a.code !== 'x20' || a.costume !== '0x2' || a.model !== '0x2') p.push(`P1 ${a.id} "${a.code}" costume ${a.costume} model ${a.model} (0x20 x20 0x2 0x2 expected)`);
  const want = ['0x20 chara/x20_1p_c.pac', '0x20 chara/x20_3p_a.pac', '0x20 chara/x20_3p_b.pac'];
  if (a.requests.slice(0, 3).join(', ') !== want.join(', ')) p.push(`P1 requests ${a.requests.join(', ') || 'none'} (${want.join(', ')} expected)`);
  for (const text of ['[test-entry] p1costume costume-add:red-two = index 2, model number 3',
    '[mods] costume costume-add:red-two: /chara/x20_3p_a.pac an alias of /chara/uso_1p_a.pac',
    '[mods] costume costume-add:red-two: /chara/x20_3p_b.pac an alias of /chara/uso_1p_b.pac']) {
    if (!out.includes(text)) p.push(`no "${text}" line`);
  }
  const rows = out.match(/^\[mods\] costume rows costume-add:red-two: costume-add:red 0x20 index 2, model number 3, part record (0x[0-9A-F]{8}) \(the relocated row of vanilla:uso\/0\), head offset [-0-9.e+]+, logic variant 0$/m);
  if (!rows) p.push('no "[mods] costume rows costume-add:red-two ..." line');
  if (!a.part || a.part.record !== rows?.[1]) p.push(`P1 part record ${a.part?.record} (${rows?.[1]} expected)`);
  return [p, run.res];
});

gameTest('costume-look: the sun vest (costume-add:sun-vest) draws Luffy\'s magenta body 2 s after the round runs on three runs, and costume 0 draws none', async () => {
  const p = [];
  const { userData } = costumeRoot('costume-look');
  const options = (prefix, costume) => ({ headless: false, until: ROUND_RUNS, shots: { prefix, times: [2] }, pad: '', killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: `versus:p1=0,p1costume=${costume},p2=1,p2cpu=0,stage=0xA` } });
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runGameTwice(userData, options(`costume_look_${i}_`, 'costume-add:sun-vest')));
  const base = await runGameTwice(userData, options('costume_look_base_', '0'));
  const counts = [];
  for (const [label, res, prefix] of [...runs.map((r, i) => [`run ${i + 1}`, r, `costume_look_${i}_`]), ['costume 0', base, 'costume_look_base_']]) {
    gameCommon(res, p);
    const file = res.captured.find((f) => f.endsWith(`${prefix}2.png`));
    if (!res.seen || !file) { p.push(`${label}: no capture 2 s after the round runs`); counts.push(null); continue; }
    const c = boxMagenta(file, FIGHTER_BOX);
    counts.push(c.magenta);
    console.log(`      ${label}: ${c.magenta} magenta of ${c.size} pixels in the fighter box; ${file}; ${res.seconds.toFixed(1)} s`);
  }
  const [r1, r2, r3, b] = counts;
  const own = [r1, r2, r3].filter((c) => c !== null);
  if (b === null || b > 100) p.push(`costume 0: ${b} magenta pixels in the fighter box`);
  for (const [i, c] of [r1, r2, r3].entries()) if (c !== null && c < 1000) p.push(`run ${i + 1}: only ${c} magenta pixels in the fighter box`);
  if (own.length === 3) {
    const lo = Math.min(...own), hi = Math.max(...own);
    if (hi - lo > 0.15 * hi) p.push(`the three runs disagree: ${own.join(', ')} magenta pixels`);
  }
  return [p, { ...runs[0], seconds: [...runs, base].reduce((s, r) => s + r.seconds, 0) }];
});

// ---- phase 6 step 5: the costume picker, the random pick and the Tournament roll (docs/mod-system-phase6.md I6, step 5;
// fixtures costume-add, costume-picker) ----
const PICKER_ROWS = /^\[mods\] select\.costume_list: P1 vanilla:luf rows (\d+)-(\d+) of (\d+): (.*)$/gm;
const PICKER_PICK = /^\[mods\] select\.costume_list: P1 picks (\S+) \(index (\d+), model number (\d+)\)$/m;
const PICKER_RANDOM = /^\[mods\] select\.costume_list: random pick P1 (0x[0-9A-F]+) costume (\S+) \(index (\d+) of (\d+) offered\)$/gm;
// The portrait box of the 1P side (left half, around the big picture) and the 1P label band (x 0.2, y 0.3 + 0.08 k).
const PORTRAIT_BOX = [0.0, 0.1, 0.5, 0.95];
const LABEL_BAND = [0.12, 0.26, 0.3, 0.7];
// The label of row k (32 x 29 at x 0.2, y 0.3 + 0.08 k of the 512 x 448 picture) in a window capture (1280 x 960 client
// under the title bar: 1296 x 999).
const PICKER_LABEL_BOX = (k) => [0.206, 0.33 + 0.0769 * k, 0.264, 0.372 + 0.0769 * k];
const PICKER_LABELS = /^\[mods\] select\.costume_list: P1 labels (.*)$/gm;
const GREEN_LABEL = 'pictures/green-label.png';
function pickerRoot(name, mods) {
  const root = makeGameRoot(name, 'costume-add', mods, { skipLogos: true, skipMovie: true });
  fs.cpSync(path.join(FIXTURES, 'costume-picker'), root.mods, { recursive: true });
  // costume-pick:green's files.label_picture (P198): solid white, 64 x 58 (drawn 32 x 29; the game tints list labels,
  // yellow off the cursor's row, as it does its "1P"-"5P").
  fs.writeFileSync(path.join(root.mods, 'costume-pick', 'content', 'costumes', ...GREEN_LABEL.split('/')), solidPng(64, 58, [255, 255, 255, 255]));
  writeDirectConfig(root.userData, mods);
  return root;
}
// The game's label tint off the cursor's row (the "3P" glyph's brightest pixels are about 240 / 182 / 0).
function boxLabelYellow(file, box) {
  return boxCount(file, box, (r, g, b) => r >= 200 && g >= 140 && b <= 60);
}
function boxGreen(file, [fx0, fy0, fx1, fy1]) {
  const { width, height, channels, pixels } = readPng(file);
  const x0 = Math.floor(width * fx0), x1 = Math.ceil(width * fx1), y0 = Math.floor(height * fy0), y1 = Math.ceil(height * fy1);
  let green = 0;
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const i = (y * width + x) * channels, r = pixels[i], g = pixels[i + 1], b = pixels[i + 2];
      if (g >= 160 && r <= 80 && b <= 80) green++;
    }
  }
  return { green, size: (x1 - x0) * (y1 - y0) };
}
function boxMeanDiff(fileA, fileB, [fx0, fy0, fx1, fy1]) {
  const a = readPng(fileA), b = readPng(fileB);
  const x0 = Math.floor(a.width * fx0), x1 = Math.ceil(a.width * fx1), y0 = Math.floor(a.height * fy0), y1 = Math.ceil(a.height * fy1);
  let sum = 0, n = 0;
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const i = (y * a.width + x) * a.channels, j = (y * b.width + x) * b.channels;
      for (let c = 0; c < 3; c++) sum += Math.abs(a.pixels[i + c] - b.pixels[j + c]);
      n += 3;
    }
  }
  return n ? sum / n : 0;
}
// P231: the frames captured 1.5-2.3 s after the game read UP. The labels are drawn over a glow that flickers behind them
// (in 0.2 s steps one run's own captures of row 2's box differed by up to 19 on the mean; its bright pixels pass the
// label-yellow test), and the cursor's skull, one row down, moves into row 2's box. The darkest value of each pixel over
// the five frames leaves the glow out: the label-yellow pixels of the vanilla rows then agree wholly between captures
// (share 1.00), while a different label shares at most 0.47 ("3P" where "5P" is, or the next row's label).
const PICKER_UP_DELAYS = [1.5, 1.7, 1.9, 2.1, 2.3];
// A PNG of 8-bit RGB (3 channels) or RGBA (4) rows, unfiltered.
function writeRgbPng(file, width, height, channels, pixels) {
  const chunk = (type, data) => {
    const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
    const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
    const crc = Buffer.alloc(4); crc.writeUInt32BE(crc32(body));
    return Buffer.concat([len, body, crc]);
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0); ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8; ihdr[9] = channels === 4 ? 6 : 2;
  const stride = width * channels, raw = Buffer.alloc(height * (stride + 1));
  for (let y = 0; y < height; y++) pixels.copy(raw, y * (stride + 1) + 1, y * stride, (y + 1) * stride);
  fs.writeFileSync(file, Buffer.concat([Buffer.from([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]), chunk('IHDR', ihdr),
    chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]));
}
// The per-pixel darkest of the captures, written next to the first as <name>_darkest.png; returns its path.
function darkestOf(files) {
  const ims = files.map(readPng);
  const { width, height, channels } = ims[0];
  if (ims.some((im) => im.width !== width || im.height !== height || im.channels !== channels)) return null;
  const pixels = Buffer.from(ims[0].pixels);
  for (const im of ims.slice(1)) for (let i = 0; i < pixels.length; i++) if (im.pixels[i] < pixels[i]) pixels[i] = im.pixels[i];
  const out = files[0].replace(/\.png$/, '_darkest.png');
  writeRgbPng(out, width, height, channels, pixels);
  return out;
}
// The label-yellow pixels (the test of boxLabelYellow) of a box in two captures: a, b and the share both have of the
// pixels either has.
function yellowOverlap(fileA, fileB, [fx0, fy0, fx1, fy1]) {
  const a = readPng(fileA), b = readPng(fileB);
  const x0 = Math.floor(b.width * fx0), x1 = Math.ceil(b.width * fx1), y0 = Math.floor(b.height * fy0), y1 = Math.ceil(b.height * fy1);
  const yellow = (im, i) => im.pixels[i] >= 200 && im.pixels[i + 1] >= 140 && im.pixels[i + 2] <= 60;
  let na = 0, nb = 0, both = 0, either = 0;
  for (let y = y0; y < y1; y++) {
    for (let x = x0; x < x1; x++) {
      const p = yellow(a, (y * a.width + x) * a.channels), q = yellow(b, (y * b.width + x) * b.channels);
      if (p) na++;
      if (q) nb++;
      if (p && q) both++;
      if (p || q) either++;
    }
  }
  return { a: na, b: nb, share: either ? both / either : 1 };
}

gameTest('costume-picker: Luffy\'s eight owned costumes (costume-add, costume-pick) scroll in the five-row picker: DOWN x6 from costume 0 shows rows 3-7 with costume-pick:green\'s own portrait, the same on three runs; green\'s label_picture (P198) is its row\'s label, its base\'s "3P" without it, the vanilla rows unchanged', async () => {
  const p = [];
  const { userData, mods } = pickerRoot('costume-picker', ['costume-add', 'costume-pick']);
  const downs = [6.3, 6.7, 7.1, 7.5, 7.9, 8.3].map((t) => `+${t}:DOWN:0.1`).join(';');
  // UP at +13.5 takes the cursor to row 3 (sun-vest), so row 4's label (green) is drawn unselected, clear of the cursor.
  // P231: the captures wait for the game. Under load the game runs behind the clock: captures 10 and 12 s after the scene
  // change caught green's portrait still fading in and the cursor between rows (the label band 40.1 apart). The first
  // capture is 2 s after the game logs "rows 3-7 of 8" (the sixth DOWN), the labels' five 1.5-2.3 s after the game reads
  // UP (game input 0x1). A run whose UP was read before its first capture ended runs once more.
  const rowsAt = (out) => out.search(/^\[mods\] select\.costume_list: P1 vanilla:luf rows 3-7 of 8: /m);
  const upAt = (out) => { const r = rowsAt(out); if (r < 0) return -1; const u = out.slice(r).search(/^\[hle\] PAD: game input port 0 = 0x00000001$/m); return u < 0 ? -1 : r + u; };
  const cues = (prefix) => [{ name: 'rows', when: (out) => rowsAt(out) >= 0, delay: 2, prefix },
    { name: 'up', when: (out) => upAt(out) >= 0, delays: PICKER_UP_DELAYS, prefix: `${prefix}up_` }];
  const options = (prefix) => ({ headless: false, until: DIRECT_SELECT, cues: cues(prefix), cueMs: 40000, pad: `+5.5:A:0.15;${downs};+13.5:UP:0.1`,
    killMs: 90000, extraEnv: { OPGA_TEST_ENTER: 'fighter_select' } });
  const inOrder = (res) => res.cues[0].doneAt !== null && upAt(res.output) >= res.cues[0].doneAt;
  const runOnce = async (prefix) => {
    const res = await runGameTwice(userData, options(prefix));
    if (!res.seen || inOrder(res)) return res;
    console.log(`      ${prefix}: the game read UP before the first capture ended; once more`);
    return runGameTwice(userData, options(prefix));
  };
  const runs = [];
  for (let i = 0; i < 3; i++) runs.push(await runOnce(`costume_picker_${i}_`));
  // P198: a fourth run without green's label_picture.
  const greenToml = path.join(mods, 'costume-pick', 'content', 'costumes', 'green.toml');
  fs.writeFileSync(greenToml, fs.readFileSync(greenToml, 'utf8').replace(/^label_picture = .*\r?\n/m, ''));
  const bare = await runOnce('costume_picker_bare_');
  gameCommon(bare, p);
  const files = [];
  for (const [i, res] of runs.entries()) {
    gameCommon(res, p);
    const rows = [...res.output.matchAll(PICKER_ROWS)];
    const last = rows.at(-1);
    const file = res.cues[0].file;
    const g = file ? boxGreen(file, PORTRAIT_BOX) : null;
    console.log(`      run ${i + 1}: ${rows.length} rows line(s), last ${last ? `${last[1]}-${last[2]} of ${last[3]}: ${last[4]}` : '-'}; green ${g ? `${g.green} of ${g.size}` : '-'} in the portrait box; ${file ?? 'no capture'}; ${res.seconds.toFixed(1)} s`);
    if (!res.seen || !file) { p.push(`run ${i + 1}: no capture 2 s after the "rows 3-7" line`); continue; }
    if (!inOrder(res)) p.push(`run ${i + 1}: the game read UP before the first capture ended (twice)`);
    files.push(file);
    if (!rows.length || rows[0][1] !== '0' || rows[0][3] !== '8') p.push(`run ${i + 1}: the list did not open on rows 0-4 of 8`);
    if (!last || last[1] !== '3' || last[2] !== '7') p.push(`run ${i + 1}: the window is not on rows 3-7 after DOWN x6`);
    if (last && last[4] !== 'vanilla:luf/2 vanilla:luf/3 vanilla:luf/4 costume-add:sun-vest costume-pick:green') p.push(`run ${i + 1}: rows ${last[4]}`);
    if (!g || g.green < 2000) p.push(`run ${i + 1}: only ${g?.green} green pixels in the portrait box (costume-pick:green's select_picture)`);
  }
  if (files.length === 3) {
    const d = [boxMeanDiff(files[0], files[1], LABEL_BAND), boxMeanDiff(files[0], files[2], LABEL_BAND)];
    console.log(`      label band mean difference against run 1: ${d.map((v) => v.toFixed(1)).join(', ')}`);
    if (d.some((v) => v > 8)) p.push(`the label band differs between runs (${d.map((v) => v.toFixed(1)).join(', ')})`);
  }
  // P198: the labels after UP (rows 3-7: luf/2, luf/3, luf/4, sun-vest, green): 0x3 0x4 0x5 0x1 0xF9 with green's
  // label_picture (row 4 of side 0: 0xF5 + 4), 0x3 0x4 0x5 0x1 0x3 without it (its base luf/2's "3P").
  const labelsOf = (res) => [...res.output.matchAll(PICKER_LABELS)].at(-1)?.[1] ?? '-';
  // P231: the darkest of the five frames after UP, per pixel (null unless all five were captured).
  const late = (res) => (res.cues[1].files.length === PICKER_UP_DELAYS.length ? darkestOf(res.cues[1].files) : null);
  const bareFile = late(bare);
  console.log(`      P198: labels ${runs.map(labelsOf).join(' / ')}; without the label_picture ${labelsOf(bare)}; ${bare.seconds.toFixed(1)} s`);
  for (const [i, res] of runs.entries()) if (labelsOf(res) !== '0x3 0x4 0x5 0x1 0xF9') p.push(`run ${i + 1}: labels ${labelsOf(res)} (0x3 0x4 0x5 0x1 0xF9 expected)`);
  if (labelsOf(bare) !== '0x3 0x4 0x5 0x1 0x3') p.push(`without the label_picture: labels ${labelsOf(bare)} (0x3 0x4 0x5 0x1 0x3 expected: green's base's "3P")`);
  if (!/^\[mods\] select\.costume_list: costume-pick:green label_picture 64 x 58 drawn 32 x 29$/m.test(runs[0].output)) p.push('no "costume-pick:green label_picture 64 x 58 drawn 32 x 29" line');
  const lateFiles = runs.map((r) => late(r));
  if (lateFiles.some((f) => !f) || !bareFile) p.push('a capture after the game read UP is missing (five frames each)');
  else {
    const row4 = PICKER_LABEL_BOX(4);
    const vanillaRows = [0, 1, 2].map(PICKER_LABEL_BOX);
    const blue = lateFiles.map((f) => boxLabelYellow(f, row4)), bareBlue = boxLabelYellow(bareFile, row4);
    const vsBare = lateFiles.map((f) => boxMeanDiff(f, bareFile, row4));
    // P231: the vanilla rows by their label-yellow pixels (the glyphs' fill), as the share both have of those either has.
    const vanillaYellow = lateFiles.map((f) => vanillaRows.map((b) => yellowOverlap(f, bareFile, b)));
    const vanillaVsBare = vanillaYellow.map((rows) => Math.min(...rows.map((o) => o.share)));
    const vanillaPlain = lateFiles.map((f) => Math.max(...vanillaRows.map((b) => boxMeanDiff(f, bareFile, b))));
    console.log(`      P198: row 4 label box label-yellow ${blue.map((b) => `${b.n}/${b.all}`).join(', ')} (without ${bareBlue.n}/${bareBlue.all}); mean difference from the run without ${vsBare.map((v) => v.toFixed(1)).join(', ')}`);
    console.log(`      P231: vanilla rows 0-2 label-yellow overlap with the run without (worst): ${vanillaVsBare.map((v) => v.toFixed(2)).join(', ')} (pixels ${vanillaYellow[0].map((o) => `${o.a}/${o.b}`).join(', ')}); plain box mean ${vanillaPlain.map((v) => v.toFixed(1)).join(', ')}`);
    for (const [r, o] of vanillaYellow[0].entries()) if (o.b < 150) p.push(`the run without the label_picture: vanilla row ${r} has only ${o.b} label-yellow pixels`);
    for (const [i, b] of blue.entries()) if (b.n < b.all * 0.8) p.push(`run ${i + 1}: row 4's label is not green's solid label_picture (${b.n} of ${b.all} label-yellow pixels)`);
    if (bareBlue.n > bareBlue.all * 0.4) p.push(`without the label_picture row 4's label is a solid block (${bareBlue.n} of ${bareBlue.all} label-yellow pixels)`);
    for (const [i, v] of vsBare.entries()) if (v < 20) p.push(`run ${i + 1}: row 4's label differs from the base's "3P" by only ${v.toFixed(1)}`);
    for (const [i, v] of vanillaVsBare.entries()) if (v < 0.9) p.push(`run ${i + 1}: a vanilla row's label shares only ${(v * 100).toFixed(0)} % of its label-yellow pixels with the run without the label_picture`);
  }
  return [p, { ...runs[0], seconds: [...runs, bare].reduce((s, r) => s + r.seconds, 0) }];
});

gameTest('costume-pick: A, DOWN x2, A picks costume-add:sun-vest (index 6) in the character select, and the battle loads its model number 7 (chara/luf_7p_a.pac, or the _e set against Crocodile) with P1 costume 0x6', async () => {
  const p = [];
  const { userData } = pickerRoot('costume-pick', ['costume-add']);
  const pad = '+5.5:A:0.15;+6.3:DOWN:0.1;+6.7:DOWN:0.1;+7.5:A:0.15;+8.5:A:0.15;+9.7:A:0.15;+10.7:A:0.15;+11.7:A:0.15;+12.7:A:0.15;+15:A:0.15;+16:A:0.15';
  const env = { OPGA_TEST_ENTER: 'fighter_select', OPGA_TEST_FORCE: 'ko:p2@frames=300', OPGA_TEST_BATTLE_PROBE: '1', OPGA_TEST_CHARA_PROBE: '60' };
  const res = await runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1000, pad, killMs: 120000, extraEnv: env });
  gameCommon(res, p);
  const out = res.output;
  const probe = charaProbe(out);
  const rows = out.match(new RegExp(PICKER_ROWS.source, 'm'));
  const pick = out.match(PICKER_PICK);
  console.log(`      ${rows?.[0] ?? 'no rows line'}`);
  console.log(`      ${pick?.[0] ?? 'no pick line'}; P1 +0xC ${probe.p1.id ?? '-'} costume ${probe.p1.costume ?? '-'} model ${probe.p1.model ?? '-'}; requests ${probe.p1.requests.join(', ') || '-'}; ${res.seconds.toFixed(1)} s`);
  if (!rows || rows[4] !== 'costume-add:straw-coat vanilla:luf/0 vanilla:luf/4 costume-add:sun-vest') p.push('the list is not straw-coat, luf/0, luf/4, sun-vest');
  if (!pick || pick[1] !== 'costume-add:sun-vest' || pick[2] !== '6') p.push('no "P1 picks costume-add:sun-vest (index 6 ...)" line');
  if (probe.p1.id !== '0x0' || probe.p1.costume !== '0x6' || probe.p1.model !== '0x6') p.push(`P1 ${probe.p1.id} costume ${probe.p1.costume} model ${probe.p1.model} (0x0 0x6 0x6 expected)`);
  // Against Crocodile the game asks for the _e set (chara/luf_e_7p_a.pac, phase 6 step 4); the model number 7 is what counts.
  if (!probe.p1.requests.some((r) => /^0x0 chara\/luf(_e|_w|s)?_7p_a\.pac$/.test(r))) p.push('no request of chara/luf(_e)_7p_a.pac');
  if (!res.seen) p.push('no battle.end (ko:p2@frames=300)');
  return [p, res];
});

gameTest('costume-random: with only Luffy on the page and only his costumes 0 and 5 owned, every random pick (Y) draws Luffy in costume 0 or costume-add:straw-coat (5), never a locked one', async () => {
  const p = [];
  const { userData } = pickerRoot('costume-random', ['costume-add', 'costume-random']);
  const pad = [5, 6.5, 8, 9.5, 11].map((t) => `+${t}:Y:0.1`).join(';');
  const until = (out) => (out.match(PICKER_RANDOM) ?? []).length >= 25;
  until.description = '25 random picks';
  const res = await runGameTwice(userData, { headless: true, until, afterMs: 500, pad, killMs: 60000, extraEnv: { OPGA_TEST_ENTER: 'fighter_select' } });
  gameCommon(res, p);
  const picks = [...res.output.matchAll(PICKER_RANDOM)];
  const counts = {};
  for (const m of picks) counts[m[3]] = (counts[m[3]] ?? 0) + 1;
  console.log(`      ${picks.length} random pick(s): ${Object.entries(counts).map(([k, v]) => `index ${k} x${v}`).join(', ') || '-'}; offered ${[...new Set(picks.map((m) => m[4]))].join('/') || '-'}; ${res.seconds.toFixed(1)} s`);
  if (picks.length < 25) p.push(`only ${picks.length} random picks (25 expected from five Y presses)`);
  for (const m of picks) {
    if (m[1] !== '0x0') p.push(`a random pick drew fighter ${m[1]}, not Luffy`);
    if (m[3] !== '0' && m[3] !== '5') p.push(`a random pick drew costume ${m[2]} (index ${m[3]}), which is locked`);
    if (m[4] !== '2') p.push(`a random pick offered ${m[4]} costumes, not 2`);
  }
  if (!counts['5']) p.push('no random pick drew costume-add:straw-coat (index 5)');
  if (!/^\[mods\] select\.characters: 1 of 24 fighters shown/m.test(res.output)) p.push('no "select.characters: 1 of 24 fighters shown" line');
  return [p, res];
});

// ---- phase 4 step 6: the drop-in card (G15) ----

const RECORD_INJECT_SET = /^\[mods\] record inject \(set\): record 0x[0-9A-F]{8}: (.*)$/m;
const RECORD_INJECT_LOADED = /^\[mods\] record inject \(loaded\): record 0x[0-9A-F]{8}: (.*)$/gm;
const RECORD_INJECT_LOADED_ONE = /^\[mods\] record inject \(loaded\): /m;
const RECORD_DUMP = /^\[mods\] record dump: record 0x[0-9A-F]{8}, 0x23F0 bytes to .*$/m;
const INJECTED = 'ranking 0x20 (count 1), password 0x20, crew 0x00 0x20 0x00, support 0x40';
const SANITISED_CARD = 'ranking 0x00 (count 1), password 0x00, crew 0x00 0x00 0x00, support 0x37';
const gciFails = (gci) => checkGci(gci).filter((r) => !r.ok).map((r) => `${r.name}: ${r.detail}`);
const loadedLines = (output) => [...output.matchAll(RECORD_INJECT_LOADED)].map((m) => m[1]);
const sanitisedItems = (text) => (text ?? '').split('[[sanitised]]').slice(1).map((s) => {
  const v = (k) => s.match(new RegExp(`^${k} = (.*)$`, 'm'))?.[1];
  return `${JSON.parse(v('field'))} ${v('row')} ${v('index')} ${JSON.parse(v('value'))} ${v('fallback')}`;
});
// A root of its own with only a card file and Config.toml (quick start loads the save at boot).
function cardRoot(name, gci, enabled, fixtures = []) {
  const { userData, mods } = makeGameRoot(name, null, enabled, { skipLogos: true, skipMovie: true });
  for (const fixture of fixtures) fs.cpSync(path.join(FIXTURES, fixture), mods, { recursive: true });
  writeStoreConfig(userData, enabled);
  fs.mkdirSync(path.join(userData, 'USA', 'Card A'), { recursive: true });
  fs.writeFileSync(path.join(userData, FRESH_SAVE_GCI), gci);
  return userData;
}

gameTest('card-dropin: extended ids never reach the card (gci-check passes, the fallbacks on the card, the real values in the store and restored after the copy-back and the boot load); the card loads in a vanilla runtime; a foreign value is repaired; a vanilla card with mods on is unchanged', async () => {
  const p = [];
  const both = ['registry-probe', 'registry-helper'];
  // Run A: a no-mod fresh save, the golden one.
  const a = await freshSaveRun('card-dropin-a');
  gameCommon(a.res, p);
  let seconds = a.res.seconds;
  if (!a.gci) return [[...p, 'run A: no GCI'], a.res];
  if (freshSaveHash(a.gci).sha256 !== FRESH_SAVE_GOLDEN) p.push('run A: the no-mod fresh save is not the golden one');
  for (const f of gciFails(a.gci)) p.push(`run A: gci-check: ${f}`);
  // Run B: both mods, the inject before quick start's save.
  const { userData: bData, mods: bMods } = makeGameRoot('card-dropin-b', 'registry-probe', both, { skipLogos: true, skipMovie: true });
  fs.cpSync(path.join(FIXTURES, 'registry-helper'), bMods, { recursive: true });
  writeStoreConfig(bData, both);
  const b = await runGameTwice(bData, { headless: true, until: NEW_SAVE_WRITTEN, afterMs: 3000, pad: '', killMs: 60000, extraEnv: { OPGA_TEST_RECORD_INJECT: '1' } });
  seconds += b.seconds;
  gameCommon(b, p);
  const injected = b.output.match(RECORD_INJECT_SET)?.[1];
  console.log(`      run B: inject ${injected ?? 'none'}; loaded ${loadedLines(b.output).join(' | ') || 'none'}`);
  if (injected !== INJECTED) p.push(`run B: the inject wrote "${injected}", not "${INJECTED}"`);
  if (!/^\[mods\] registry support 0x40 = registry-helper:helper /m.test(b.output)) p.push('run B: registry-helper:helper is not support 0x40');
  const bGci = readOr(path.join(bData, FRESH_SAVE_GCI)) !== null ? fs.readFileSync(path.join(bData, FRESH_SAVE_GCI)) : null;
  if (!bGci) return [[...p, 'run B: no GCI'], { ...b, seconds }];
  for (const f of gciFails(bGci)) p.push(`run B: gci-check: ${f}`);
  const card = (gci) => `ranking 0x${gci.readUInt32BE(RECORD + 0x740).toString(16).padStart(2, '0').toUpperCase()} (count ${gci[RECORD + 0x73D]}), password 0x${gci.readUInt32BE(RECORD + 0xC94).toString(16).padStart(2, '0').toUpperCase()}, crew ${[0, 1, 2].map((i) => `0x${gci[RECORD + 0x165F + i].toString(16).padStart(2, '0').toUpperCase()}`).join(' ')}, support 0x${gci[RECORD + 0x1667].toString(16).padStart(2, '0').toUpperCase()}`;
  console.log(`      run B: the card holds ${card(bGci)}`);
  if (card(bGci) !== SANITISED_CARD) p.push(`run B: the card holds "${card(bGci)}", not "${SANITISED_CARD}"`);
  const folder = storeFolder(bData);
  const probeItems = sanitisedItems(readOr(path.join(folder, 'registry-probe.toml')));
  const helperItems = sanitisedItems(readOr(path.join(folder, 'registry-helper.toml')));
  console.log(`      run B: store [[sanitised]] ${[...probeItems, ...helperItems].join('; ')}`);
  if (probeItems.join('; ') !== 'ranking.character 0 0 registry-probe:probe 0x00000000; password_fighter.character 0 0 registry-probe:probe 0x00000000; adventure.crew 0 1 registry-probe:probe 0x00000000') p.push('run B: registry-probe.toml does not list the three character fields');
  if (helperItems.join('; ') !== 'adventure.supports 0 0 registry-helper:helper 0x00000037') p.push('run B: registry-helper.toml does not list the support field');
  if (!/^\[mods\] sanitiser: 4 fields given a vanilla value in the card copy$/m.test(b.output)) p.push('run B: no "4 fields given a vanilla value" line');
  if (!loadedLines(b.output).includes(INJECTED)) p.push('run B: the copy-back did not restore the live record');
  if (!/^\[mods\] sanitiser: 4 of 4 sanitised fields restored in record/m.test(b.output)) p.push('run B: no "4 of 4 sanitised fields restored" line');
  if (!b.report.includes('\n## Saves\n') || !b.report.includes('| sanitised | `adventure.supports row 0 [0]` | `registry-helper:helper` (0x40) | 0x37 | `registry-helper` |')) p.push('run B: the report\'s Saves section lacks the support row');
  // Run C: the same root, the boot load.
  const c = await runGameTwice(bData, { headless: true, until: RECORD_INJECT_LOADED_ONE, afterMs: 1500, pad: '', killMs: 60000, extraEnv: { OPGA_TEST_RECORD_INJECT: 'read' } });
  seconds += c.seconds;
  gameCommon(c, p);
  console.log(`      run C: loaded ${loadedLines(c.output).join(' | ') || 'none'}`);
  if (loadedLines(c.output)[0] !== INJECTED) p.push('run C: the boot load did not restore the real values');
  // Run D: the vanilla runtime (no mods) with B's GCI alone.
  const dDump = path.join(GAME_BASE, 'card-dropin-d.bin');
  const dData = cardRoot('card-dropin-d', bGci, []);
  const d = await runGameTwice(dData, { headless: true, until: RECORD_DUMP, afterMs: 1500, pad: '', killMs: 60000, extraEnv: { OPGA_TEST_RECORD_INJECT: 'read', OPGA_TEST_RECORD_DUMP: dDump } });
  seconds += d.seconds;
  gameCommon(d, p);
  console.log(`      run D: loaded ${loadedLines(d.output)[0] ?? 'none'}`);
  if (!d.seen) p.push('run D: the card was not loaded');
  if (/quick start: .*memory-card window shown/.test(d.output)) p.push('run D: the load showed a card window');
  if (/sanitiser: (load repair|restored)/.test(d.output)) p.push('run D: a repair or restore in the vanilla runtime');
  if (loadedLines(d.output)[0] !== SANITISED_CARD) p.push(`run D: the loaded record holds "${loadedLines(d.output)[0]}", not the card's values`);
  if (fs.existsSync(dDump)) {
    const dump = fs.readFileSync(dDump), onCard = bGci.subarray(RECORD, RECORD + 0x2218);
    const diff = differingRanges(dump.subarray(0, 0x2218), onCard, false).filter((r) => r !== '0x21A8-0x21AB');
    if (diff.length) p.push(`run D: the record differs from the card's at ${diff.slice(0, 4).join(', ')}`);
  } else p.push('run D: no record dump');
  // Run E: a foreign card (crew byte 2 = 0x25), both mods on, no store.
  const foreign = Buffer.from(bGci);
  foreign[RECORD + 0x165F + 2] = 0x25;
  fixGciSum(foreign);
  const eData = cardRoot('card-dropin-e', foreign, both, ['registry-probe', 'registry-helper']);
  const e = await runGameTwice(eData, { headless: true, until: RECORD_INJECT_LOADED_ONE, afterMs: 1500, pad: '', killMs: 60000, extraEnv: { OPGA_TEST_RECORD_INJECT: 'read' } });
  seconds += e.seconds;
  gameCommon(e, p);
  const repairs = e.output.match(/^\[mods\] sanitiser: load repair: .*$/gm) ?? [];
  console.log(`      run E: ${repairs.join(' | ') || 'no repair'}; loaded ${loadedLines(e.output)[0] ?? 'none'}`);
  // The boot load puts slot A's data into record 0 and record 1 (UpdateFlow 8007BE28 / 8007BE34-8007BE44): one repair per
  // loaded record, one row in the report.
  const loads = loadedLines(e.output).length;
  if (!repairs.length || repairs.length !== loads || repairs.some((l) => l !== '[mods] sanitiser: load repair: adventure.crew row 0 [2] holds 0x25, not a vanilla value; set to 0x19')) p.push(`run E: ${repairs.length} repair line(s) for ${loads} load(s), not one per load for crew byte 2`);
  const repairRows = e.report.split('\n').filter((l) => l.startsWith('| repaired |'));
  if (repairRows.length !== 1 || !repairRows[0].startsWith('| repaired | `adventure.crew row 0 [2]` | 0x25 | 0x19 | - |')) p.push(`run E: the report's Saves has ${repairRows.length} repaired row(s): ${repairRows.join(' / ')}`);
  if (loadedLines(e.output)[0] !== 'ranking 0x00 (count 1), password 0x00, crew 0x00 0x00 0x19, support 0x37') p.push('run E: the loaded record does not hold the repaired crew byte');
  // Run F: A's vanilla GCI with registry-probe on, no store.
  const fDump = path.join(GAME_BASE, 'card-dropin-f.bin');
  const fData = cardRoot('card-dropin-f', a.gci, ['registry-probe'], ['registry-probe']);
  const f = await runGameTwice(fData, { headless: true, until: RECORD_DUMP, afterMs: 1500, pad: '', killMs: 60000, extraEnv: { OPGA_TEST_RECORD_DUMP: fDump } });
  seconds += f.seconds;
  gameCommon(f, p);
  if (/sanitiser: (load repair|restored|.*given a vanilla value)/.test(f.output)) p.push('run F: the sanitiser changed something on a vanilla card');
  // The card copy's last 0x1D8 bytes are the start of the compare copy (vault entities/save-record "On the memory card"):
  // zero in quick start's new save, the loaded record's start after a load (LoadSave refreshes it, vanilla behaviour). So
  // the golden record is compared on its 0x2218 bytes (play time masked), and the tail must be the record's start.
  if (fs.existsSync(fDump)) {
    const dump = fs.readFileSync(fDump);
    const diff = differingRanges(dump.subarray(0, 0x2218), a.gci.subarray(RECORD, RECORD + 0x2218), false).filter((r) => r !== '0x21A8-0x21AB');
    const tail = dump.subarray(0x2218, CARD_COPY).equals(dump.subarray(0, CARD_COPY - 0x2218));
    console.log(`      run F: a re-save's record ${diff.length ? `differs at ${diff.slice(0, 4).join(', ')}` : 'equals the golden fresh save\'s'}; compare-copy tail ${tail ? 'is the record\'s start' : 'differs'}`);
    if (diff.length) p.push(`run F: the record a re-save would write differs from the golden fresh save at ${diff.slice(0, 4).join(', ')}`);
    if (!tail) p.push('run F: the card copy\'s tail is not the record\'s start');
  } else p.push('run F: no record dump');
  if (fs.existsSync(path.join(fData, 'USA', 'ModSaves', 'Card A'))) p.push('run F: a store folder was written without a save');
  return [p, { ...b, seconds }];
});

// The captain select's RESET item (vault entities/adventure-captain-select): KSCapSel::HandleInput 801915CC asks
// HasJoinedCrew for every id (the loop 80191978-80191994) before it opens the list. The direct entry: the autoload's end
// queues the main menu (3, 6); A on Grand Adventure (the cursor's first entry) once the menu takes input, then the
// runtime decides on RESET (KSCapSel work +0x53C = 5, the item of value 5, and the latched A) when the list stopped.
const DIRECT_CAPSEL_PAD = '+0.3:A:0.2';
const DIRECT_CAPSEL_DONE = /^\[test-entry\] captain_select: decide on RESET /m;

gameTest('record-crew: the widened HasJoinedCrew loop of KSCapSel::HandleInput (80191990) reads the extended record for ids 0x18-0x20', async () => {
  const p = [];
  const { userData } = makeGameRoot('record-crew', 'registry-probe', ['registry-probe'], { skipLogos: true, skipMovie: true });
  writeDirectConfig(userData, ['registry-probe']);
  const res = await runGameTwice(userData, { headless: true, until: DIRECT_CAPSEL_DONE, afterMs: 2500, pad: DIRECT_CAPSEL_PAD, killMs: 60000,
    extraEnv: { OPGA_TRACE_RECORD: '1', OPGA_TEST_ENTER: 'captain_select:reset=1' } });
  gameCommon(res, p);
  if (!res.seen) p.push('the route did not run through');
  const calls = [...res.output.matchAll(/^\[mods\] extended record: HasJoinedCrew (0x[0-9A-F]{2}) from (0x[0-9A-F]{8}) -> record (0x[0-9A-F]{8}) row (0x[0-9A-F]{8})/gm)];
  const inHandleInput = calls.filter((m) => { const lr = parseInt(m[2], 16); return lr > 0x801915CC && lr < 0x80191B80; });
  const ids = [...new Set(inHandleInput.map((m) => parseInt(m[1], 16)))].sort((a, b) => a - b);
  console.log(`      HasJoinedCrew routed from HandleInput: ${ids.map((id) => `0x${id.toString(16)}`).join(', ') || 'none'} (${inHandleInput[0]?.[2] ?? '-'}); ${calls.length} routed HasJoinedCrew line(s)`);
  for (let id = 0x18; id <= 0x20; id++) if (!ids.includes(id)) p.push(`HasJoinedCrew 0x${id.toString(16)} from HandleInput was not routed`);
  const region = res.output.match(/^\[mods\] extended record: .*; region (0x[0-9A-F]{8}) \+(0x[0-9A-F]+)$/m);
  if (!region) p.push('no "[mods] extended record: ...; region" line');
  else for (const m of inHandleInput) {
    const row = parseInt(m[4], 16), base = parseInt(region[1], 16);
    if (row < base || row >= base + parseInt(region[2], 16)) p.push(`HasJoinedCrew ${m[1]} read ${m[4]}, outside the extended record`);
  }
  if (ids.length < 9) for (const line of res.output.split(/\r?\n/).filter((l) => /extended record: |PAD: script|scene/.test(l)).slice(0, 30)) console.log(`      | ${line}`);
  if (/extended record: .* runs on .*not the game fiber/.test(res.output)) p.push('a record function ran off the game fiber');
  const bounds = res.output.match(/^\[mods\] bounds: .*$/m)?.[0] ?? '';
  if (!/0x80191990 character ids\/read 0x18 -> 0x21/.test(bounds)) p.push('the 80191990 bound is not widened to 0x21');
  return [p, res];
});

gameTest('guard-registry: the guard build with registry-probe (hidden entries, widened bounds) runs the Versus battle without a guard miss', async () => {
  const p = [];
  const { userData } = makeGameRoot('guard-registry', 'registry-probe', ['registry-probe'], { skipLogos: false, skipMovie: false });
  writeBattleConfig(userData, ['registry-probe']);
  const res = await runGameTwice(userData, { headless: false, until: BATTLE_OVER, afterMs: 3000, pad: BATTLE_ROUTE, killMs: 280000,
    extraEnv: { OPGA_TEST_BATTLE_PROBE: '1', OPGA_TABLE_GUARD_FATAL: '0' } });
  gameCommon(res, p);
  if (!res.seen) p.push('the battle did not end (no battle.end)');
  if (!/^\[mods\] bounds: .*0x8018F740 character ids\/read 0x18 -> 0x21/m.test(res.output)) p.push('the bounds are not widened (no 0x8018F740 -> 0x21)');
  guardSummary('registry-probe battle', res, p);
  return [p, res];
});

// ---- P244: pack.toml op = "pictures" in the game (fixture tpl-pictures, its PNGs written here) ----
// The pictures, at the vanilla sizes: solid colours with a marker block (top left, a quarter of the width and a sixth of
// the height) and a diagonal line. Under the grid cursor the select shows char_sel_cos_def.tpl picture <id> (red); the
// costume list shows char_sel_nam.tpl image k for costume k (magenta for 1P); the versus screen nam_1p.tpl images 0 / 1
// (cyan portrait, orange name); the Grand Battle menu char02_nam.tpl (green) when Nami is one of its six random fighters.
const TPL_PICTURES = {
  'buff/char/char_sel_cos_def.pac': [['nami0.png', 208, 428, [255, 0, 0], [255, 255, 255]]],
  'buff/char/char_sel_nam.pac': [['select0.png', 208, 428, [255, 0, 255], [255, 255, 255]]],
  'battle/vs/eng_nam_1p.pac': [['vs.png', 296, 344, [0, 255, 255], [255, 255, 0]], ['name.png', 152, 57, [255, 128, 0], [255, 255, 255]]],
  'buff/char/nam/sp_nam.pac': [['menu.png', 288, 238, [0, 255, 0], [255, 255, 255]]],
};
function writeTplPictures(mods) {
  for (const [pack, pictures] of Object.entries(TPL_PICTURES)) {
    for (const [name, w, h, fill, mark] of pictures) {
      const rgba = new Uint8Array(w * h * 4);
      for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) {
        const m = (x < w / 4 && y < h / 6) || Math.abs(x - (y * w) / h) < 3;
        rgba.set([...(m ? mark : fill), 255], (y * w + x) * 4);
      }
      fs.writeFileSync(path.join(mods, 'tpl-pictures', 'packs', 'oga2.apf', ...pack.split('/'), name), gxTool.writePng({ width: w, height: h, rgba }));
    }
  }
}
// Pixels of a capture within `tol` of an RGB colour on every channel.
function colourPixels(file, [r, g, b], tol = 24) {
  const pic = gxTool.readPng(fs.readFileSync(file));
  let n = 0;
  for (let i = 0; i < pic.width * pic.height; i++) {
    const o = i * 4;
    if (Math.abs(pic.rgba[o] - r) <= tol && Math.abs(pic.rgba[o + 1] - g) <= tol && Math.abs(pic.rgba[o + 2] - b) <= tol) n++;
  }
  return n;
}
// The Grand Battle menu: DOWN and A from the main menu, then B and A every 8 s so the menu draws six new fighters each time.
const TPL_MENU_PAD = ['+0.3:DOWN:0.15', '+0.9:A:0.2', ...Array.from({ length: 16 }, (_, i) => {
  const t = 0.9 + 8 * (i + 1);
  return `+${(t - 1.6).toFixed(1)}:B:0.15;+${t.toFixed(1)}:A:0.2`;
})].join(';');
const TPL_MENU_READ = /^\[mods\] oga2\.apf:\/buff\/char\/nam\/sp_nam\.pac from tpl-pictures$/m;
// P253: every capture of tpl-pictures waits for the screen it shows. A run's pad route counts from the scene's start
// (the direct entry's anchor) and a capture counted from the log line, so a fixed pair of times raced: the select
// capture at 4 s against A at +4.3 s showed the costume list in some runs ("select red: 168 pixels"). Now each capture
// is a burst (captureBurst) started by the log line of its screen and ended by the picture it waits for:
//  - select (no pad input at all, so nothing moves the cursor off Nami): from the grid taking input (the mouse
//    adapter's first "mouse: menu CellListView" line after the scene change) to the first capture with the red
//    picture; without the mod TPL_QUIET_SHOTS captures of the game's screen;
//  - costume list (A, DOWN, UP): from UP's release (the pad script's "PAD: script buttons" lines) to the first capture
//    with the magenta picture; the A has to come after the grid took input;
//  - versus: from the read of eng_nam_1p.pac (with the mod the "[mods] ... from tpl-pictures" line, without it the
//    game's "[opga] dvd read" at the pack's offset) to the captures with the cyan portrait and the orange name, and
//    never past the battle's music (the first "-> music (stream:" line after the read: the versus screen is gone);
//  - Grand Battle menu: from 0.5 s after the first read of sp_nam.pac to the first capture with the green picture.
// A capture of the runtime's startup screen (black while the boot shaders compile: mean brightness below
// TPL_STARTUP_MEAN) is not a capture of the game's screen. This branch has no "[runtime] startup screen gone" line
// (P245, on mod-p9-s16); after the merge the first burst of each run can wait for it too.
const TPL_SELECT_TIMES = Array.from({ length: 40 }, (_, k) => Number((0.5 + 0.3 * k).toFixed(1)));
const TPL_BURST_TIMES = Array.from({ length: 30 }, (_, k) => Number((0.3 + 0.3 * k).toFixed(1)));
const TPL_VS_TIMES = Array.from({ length: 30 }, (_, k) => Number((0.2 + 0.2 * k).toFixed(1)));
const TPL_MENU_TIMES = Array.from({ length: 15 }, (_, k) => Number((0.5 + 0.25 * k).toFixed(2)));
const TPL_QUIET_SHOTS = 8;
const TPL_STARTUP_MEAN = 12;
const TPL_GRID_UP = /^\[hle\] mouse: menu CellListView /m;
const TPL_LIST_PAD = '+4.3:A:0.2;+6:DOWN:0.15;+6.6:UP:0.15';
const TPL_MUSIC = /-> music \(stream: /;
// The mean of a capture's RGB channels (the startup screen is black with a line of text).
function pictureMean(file) {
  const pic = gxTool.readPng(fs.readFileSync(file));
  let sum = 0;
  for (let i = 0; i < pic.width * pic.height; i++) sum += pic.rgba[i * 4] + pic.rgba[i * 4 + 1] + pic.rgba[i * 4 + 2];
  return sum / (pic.width * pic.height * 3);
}
// Where `re` first matches in `out` after index `from` (-1: nowhere).
const lineAt = (out, re, from = 0) => { const m = out.slice(from).search(re); return m < 0 ? -1 : from + m; };

gameTest('tpl-pictures: P244, pack.toml op = "pictures" re-encodes Nami\'s select standing picture, costume-list picture, versus picture and name and Grand Battle menu portrait from PNGs; the four packs are rebuilt with a pictures row each, and windowed captures show each picture (red / magenta / cyan and orange / green), none of them without the mod', async () => {
  const p = [];
  const root = makeGameRoot('tpl-pictures', 'tpl-pictures', ['tpl-pictures'], { skipLogos: true, skipMovie: true });
  writeTplPictures(root.mods);
  writeDirectConfig(root.userData, ['tpl-pictures']);
  const listing = fsm.apfListing(path.join(DISC, 'files', 'oga2.apf'));
  const vsOffset = listing.find((e) => e.path === 'battle/vs/eng_nam_1p.pac')?.offset;
  const vsRead = new RegExp(`^\\[opga\\] dvd read #\\d+ /oga2\\.apf off=0x${(vsOffset ?? 0).toString(16).toUpperCase()} `, 'm');
  const VS_MOD_READ = /^\[mods\] oga2\.apf:\/battle\/vs\/eng_nam_1p\.pac from tpl-pictures$/m;
  // Each burst's captures as { file, mean, n (the colours' pixel counts), game (not the startup screen), late }.
  const bursts = {};
  const judged = (key, colours) => (file, out) => {
    const mean = pictureMean(file);
    const shot = { file, mean, game: mean >= TPL_STARTUP_MEAN, n: colours.map((c) => colourPixels(file, c)) };
    (bursts[key] ??= []).push(shot);
    return shot;
  };
  const gameShots = (key) => (bursts[key] ?? []).filter((s) => s.game && !s.late);
  const RED = [255, 0, 0], MAGENTA = [255, 0, 255], CYAN = [0, 255, 255], ORANGE = [255, 128, 0], GREEN = [0, 255, 0];
  // 1. The select: the 1P cursor on Nami (p1=2), no input.
  const gridUp = Object.assign((out) => { const at = lineAt(out, DIRECT_SELECT); return at >= 0 && lineAt(out, TPL_GRID_UP, at) >= 0; },
    { description: 'the select\'s grid taking input' });
  const selectOptions = (key, on) => {
    const judge = judged(key, [RED]);
    return { headless: false, until: gridUp, pad: '', killMs: 90000, extraEnv: { OPGA_TEST_ENTER: 'fighter_select:p1=2' },
      shots: { prefix: `tplpic_${key}_`, times: TPL_SELECT_TIMES, stop: (f, out) => {
        const s = judge(f, out);
        return on ? s.game && s.n[0] >= 50000 : gameShots(key).length >= TPL_QUIET_SHOTS;
      } } };
  };
  // 2. The costume list: A (her costume list; it keeps the grid picture, dimmed, until the cursor moves over the list),
  //    DOWN to 5P and UP to 1P: char_sel_nam.tpl image 0.
  const upReleased = Object.assign((out) => { const up = lineAt(out, /PAD: script buttons 0x0008 at/); return up >= 0 && lineAt(out, /PAD: script buttons 0x0000 at/, up) >= 0; },
    { description: 'UP released in the costume list' });
  const listOptions = (key, on) => {
    const judge = judged(key, [MAGENTA]);
    return { headless: false, until: upReleased, pad: TPL_LIST_PAD, killMs: 90000, extraEnv: { OPGA_TEST_ENTER: 'fighter_select:p1=2' },
      shots: { prefix: `tplpic_${key}_`, times: TPL_BURST_TIMES, stop: (f, out) => {
        const s = judge(f, out);
        return on ? s.game && s.n[0] >= 50000 : gameShots(key).length >= TPL_QUIET_SHOTS;
      } } };
  };
  // 3. The versus screen (Nami against the CPU's Crocodile): the portrait at once, the name about 2.5 s after the read.
  const vsOptions = (key, on) => {
    const judge = judged(key, [CYAN, ORANGE]);
    const read = on ? VS_MOD_READ : vsRead;
    return { headless: false, until: read, pad: '', killMs: 90000, extraEnv: { OPGA_TEST_ENTER: 'versus:p1=2' },
      shots: { prefix: `tplpic_${key}_`, times: TPL_VS_TIMES, stop: (f, out) => {
        const s = judge(f, out);
        if (lineAt(out, TPL_MUSIC, lineAt(out, read)) >= 0) { s.late = true; return true; }
        const all = gameShots(key);
        return on ? all.some((x) => x.n[0] >= 50000) && all.some((x) => x.n[1] >= 8000) : all.length >= TPL_QUIET_SHOTS;
      } } };
  };
  const sel = await runGameTwice(root.userData, selectOptions('select', true));
  const list = await runGameTwice(root.userData, listOptions('list', true));
  const vs = await runGameTwice(root.userData, vsOptions('vs', true));
  // 4. The Grand Battle menu, from 0.5 s after the first read of sp_nam.pac (the pictures pop in over about 0.5 s).
  const menuJudge = judged('menu', [GREEN]);
  const menuOptions = { headless: false, until: /^\[test-entry\] captain_select: the main menu takes input/m, pad: TPL_MENU_PAD, killMs: 150000, cueMs: 140000,
    cues: [{ name: 'menu', when: (out) => TPL_MENU_READ.test(out), times: TPL_MENU_TIMES, prefix: 'tplpic_menu_',
      stop: (f, out) => { const s = menuJudge(f, out); return s.game && s.n[0] >= 15000; } }], extraEnv: { OPGA_TEST_ENTER: 'captain_select' } };
  let menu = await runGameTwice(root.userData, menuOptions);
  if (!menu.cues[0]?.file) {
    console.log(`      Nami was not among the menu's fighters in ${menu.seconds.toFixed(1)} s; once more`);
    const again = await runGame(root.userData, menuOptions);
    menu = { ...again, seconds: menu.seconds + again.seconds };
  }
  // 5. Without the mod: the select, the costume list and the versus screen.
  writeDirectConfig(root.userData, []);
  const off = await runGameTwice(root.userData, selectOptions('off_select', false));
  const offList = await runGameTwice(root.userData, listOptions('off_list', false));
  const offVs = await runGameTwice(root.userData, vsOptions('off_vs', false));
  const runs = [['select', sel], ['costume list', list], ['versus', vs], ['menu', menu], ['no mod select', off], ['no mod costume list', offList], ['no mod versus', offVs]];
  fs.mkdirSync(path.join(GAME_BASE, 'tpl-pictures'), { recursive: true });
  for (const [label, res] of runs) {
    fs.writeFileSync(path.join(GAME_BASE, 'tpl-pictures', `output-${label.replaceAll(' ', '-')}.txt`), res.output);
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: the run did not reach its point`);
  }
  if (!vsOffset) p.push('battle/vs/eng_nam_1p.pac is not in the disc\'s oga2.apf listing');
  for (const [label, res] of [['costume list', list], ['no mod costume list', offList]]) {
    const grid = lineAt(res.output, TPL_GRID_UP, Math.max(0, lineAt(res.output, DIRECT_SELECT))), a = lineAt(res.output, /PAD: script buttons 0x0100 at/);
    if (grid < 0 || a < 0 || a < grid) p.push(`${label}: the A came before the select's grid took input (grid line at ${grid}, A at ${a})`);
  }
  // The rebuilt packs and the report's rows.
  for (const pack of Object.keys(TPL_PICTURES)) {
    if (!new RegExp(`^\\[dvd\\] oga2\\.apf: pack /${pack.replaceAll('.', '\\.')} rebuilt from the pack\\.toml of tpl-pictures: 1 entry operation\\(s\\)`, 'm').test(sel.output)) {
      p.push(`no "pack /${pack} rebuilt from the pack.toml of tpl-pictures" line`);
    }
  }
  const rows = [
    ['/buff/char/char_sel_cos_def.pac', 'char_sel_cos_def.tpl', 'image 2: 208 x 428 C8 with an RGB5A3 palette from nami0.png'],
    ['/buff/char/char_sel_nam.pac', 'char_sel_nam.tpl', 'image 0: 208 x 428 C8 with an RGB5A3 palette from select0.png'],
    ['/battle/vs/eng_nam_1p.pac', 'nam_1p.tpl', 'image 0: 296 x 344 C8 with an RGB5A3 palette from vs.png, image 1: 152 x 57 C8 with an RGB5A3 palette from name.png'],
    ['/buff/char/nam/sp_nam.pac', 'char02_nam.tpl', 'image 0: 288 x 238 C8 with an RGB5A3 palette from menu.png'],
  ];
  for (const [pack, entry, detail] of rows) {
    const row = sel.report.split('\n').find((l) => l.startsWith(`| \`oga2.apf\` | \`${pack}\` | \`${entry}\` | 0 | pictures | \`tpl-pictures\` | ${detail}; `));
    if (!row) p.push(`the report has no pictures row for ${pack} (${detail})`);
  }
  if (!TPL_MENU_READ.test(menu.output)) p.push('the menu runs never read sp_nam.pac (Nami not drawn among the six fighters)');
  // The captures: with the mod the best capture of the game's screen in each burst, without it every one.
  const counts = [];
  const best = (key, c, label, min) => {
    const shots = gameShots(key);
    const top = shots.reduce((b, s) => (!b || s.n[c] > b.n[c] ? s : b), null);
    const startup = (bursts[key] ?? []).filter((s) => !s.game).length;
    counts.push(`${label} ${top ? `${top.n[c]} (${path.basename(top.file)})` : '-'} of ${shots.length} capture(s)${startup ? `, ${startup} of the startup screen` : ''}`);
    if (!top) p.push(`${label}: no capture of the game's screen (${startup} of the startup screen)`);
    else if (top.n[c] < min) p.push(`${label}: at most ${top.n[c]} pixels in ${shots.length} capture(s) (at least ${min} expected in one)`);
  };
  const none = (key, c, label, max = 2000) => {
    const shots = gameShots(key);
    const worst = shots.reduce((b, s) => (!b || s.n[c] > b.n[c] ? s : b), null);
    const startup = (bursts[key] ?? []).filter((s) => !s.game).length;
    counts.push(`${label} at most ${worst ? `${worst.n[c]} (${path.basename(worst.file)})` : '-'} in ${shots.length} capture(s)${startup ? `, ${startup} of the startup screen` : ''}`);
    if (shots.length < 2) p.push(`${label}: ${shots.length} capture(s) of the game's screen (2 or more expected)`);
    else if (worst.n[c] > max) p.push(`${label}: ${worst.n[c]} pixels in ${path.basename(worst.file)} (at most ${max} expected)`);
  };
  best('select', 0, 'select red', 50000);
  best('list', 0, 'costume list magenta', 50000);
  best('vs', 0, 'versus cyan', 50000);
  best('vs', 1, 'versus orange (the name)', 8000);
  best('menu', 0, 'menu green', 15000);
  none('off_select', 0, 'no mod select red');
  none('off_list', 0, 'no mod costume list magenta');
  none('off_vs', 0, 'no mod versus cyan');
  none('off_vs', 1, 'no mod versus orange');
  console.log(`      pixels: ${counts.join('; ')}`);
  return [p, { ...sel, seconds: runs.reduce((t, [, r]) => t + r.seconds, 0) }];
});

// ---- P249: replaced pictures of the pause menu's words (fixture tpl-pause, its PNGs written here) ----
// str_pause.pac_eng eng_str_pausemenu.tpl image 0 ("Command Chart", message 0xB:0x23, 184 x 33) at its own size and image 3
// ("Fighter Select", 0xB:0x26, 168 x 33) at 200 x 40: plain green (the picture that crashed the builder: no part to cut
// letters from) and magenta with a white marker (top left, a quarter of the width, a fifth of the height). The text
// service cuts the cheats menu's letters from these words (mods/text_service.h); a word whose picture is not the game's
// is left out of the font, so the cheats labels come from the other 26 words.
const TPL_PAUSE = [['chart.png', 184, 33, [0, 255, 0], false], ['fighter.png', 200, 40, [255, 0, 255], true]];
function writeTplPause(mods) {
  for (const [name, w, h, fill, marker] of TPL_PAUSE) {
    const rgba = new Uint8Array(w * h * 4);
    for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) rgba.set([...(marker && x < w / 4 && y < h / 5 ? [255, 255, 255] : fill), 255], (y * w + x) * 4);
    fs.writeFileSync(path.join(mods, 'tpl-pause', 'packs', 'oga2.apf', 'battle', 'pause', 'str_pause.pac_eng', name), gxTool.writePng({ width: w, height: h, rgba }));
  }
}
const TPL_PAUSE_LEFT_OUT = /^\[mods\] text: the game's menu font read from 26 of 28 words of message group 0xB; left out, their pictures are not the game's \(a mod changed them\): 0x23 "Command Chart", 0x26 "Fighter Select"$/m;
const TPL_PAUSE_VANILLA = /^\[mods\] text: the game's menu font read from 28 of 28 words of message group 0xB$/m;

gameTest('tpl-pause: P249, pack.toml op = "pictures" replaces two words of the battle pause menu (eng_str_pausemenu.tpl image 0 at its size, image 3 at another); the pause menu opens without a crash and draws them (the green picture black in the cursor row, the magenta one red: the row tints), the text service leaves the two words out of the cheats font and the Cheats item is still made; off: all 28 words, the rows the game\'s', async () => {
  const p = [];
  const root = makeGameRoot('tpl-pause', 'tpl-pause', ['tpl-pause'], { skipLogos: true, skipMovie: true });
  writeTplPause(root.mods);
  writeDirectConfig(root.userData, ['tpl-pause']);
  const options = (prefix) => ({ headless: false, until: CHEATS_READY, shots: { prefix, times: [1.5, 3.5] }, pad: '+2:START:0.2', killMs: 120000,
    extraEnv: { OPGA_TEST_ENTER: 'versus' } });
  const shot = (res, prefix, t) => res.captured.find((f) => f.endsWith(`${prefix}${t}.png`));
  const on = await runGameTwice(root.userData, options('tplpause_on_'));
  writeDirectConfig(root.userData, []);
  const off = await runGameTwice(root.userData, options('tplpause_off_'));
  for (const [label, res] of [['mod on', on], ['mod off', off]]) {
    gameCommon(res, p);
    if (!res.seen) p.push(`${label}: no pause menu (no "cheats_menu: ... labels made")`);
  }
  if (!/^\[dvd\] oga2\.apf: pack \/battle\/pause\/str_pause\.pac_eng rebuilt from the pack\.toml of tpl-pause: 1 entry operation\(s\)/m.test(on.output)) {
    p.push('mod on: no "pack /battle/pause/str_pause.pac_eng rebuilt from the pack.toml of tpl-pause" line');
  }
  const detail = 'image 0: 184 x 33 C4 with an RGB5A3 palette from chart.png, image 3: 200 x 40 C4 with an RGB5A3 palette from fighter.png (was 168 x 33)';
  const row = on.report.split('\n').find((l) => l.startsWith('| `oga2.apf` | `/battle/pause/str_pause.pac_eng` | `eng_str_pausemenu.tpl` | 1 | pictures | `tpl-pause` | '));
  if (!row) p.push('mod on: the report has no pictures row for eng_str_pausemenu.tpl (entry 1 of the pack)');
  else if (!row.includes(`| ${detail}; `)) p.push(`mod on: the pictures row reads ${row}`);
  if (!TPL_PAUSE_LEFT_OUT.test(on.output)) p.push(`mod on: no "26 of 28 words ... left out ... 0x23 "Command Chart", 0x26 "Fighter Select"" line (${on.output.match(/^\[mods\] text: the game's menu font.*$/m)?.[0] ?? 'none'})`);
  if (!/cheats_menu: 11 labels made from 26 words/.test(on.output)) p.push(`mod on: the cheats labels were not made from 26 words (${on.output.match(/cheats_menu: .*labels made.*$/m)?.[0] ?? on.output.match(/cheats_menu: no glyph.*$/m)?.[0] ?? 'none'})`);
  if (!TPL_PAUSE_VANILLA.test(off.output)) p.push(`mod off: no "28 of 28 words" line (${off.output.match(/^\[mods\] text: the game's menu font.*$/m)?.[0] ?? 'none'})`);
  if (!/cheats_menu: 11 labels made from 28 words/.test(off.output)) p.push('mod off: the cheats labels were not made from 28 words');
  // The captures, in the boxes of the pause list's rows 0 and 1 of 4 (Command Chart with the cursor on it, Fighter
  // Select). The Versus pause menu tints its words by row (seen in the runs): the cursor row's word red, the other rows'
  // yellow (the game's own words with a dark outline). So a plain green picture draws black, but only in the cursor
  // row; white and magenta draw red there; in another row magenta draws red and white yellow (row 1's marker). With
  // the mod most of row 0 (green, the cursor's) is black and most of row 1 (magenta) red (about 16,000 of 19,825 pixels
  // each on a 1296 x 999 capture); without it row 0 has about 2,300 black (the outline of the game's red word) and row 1
  // no red (its word yellow).
  const counts = [];
  const boxPixels = (file, box, test) => {
    const pic = readPng(file);
    let n = 0;
    for (let y = Math.floor(pic.height * box[1]); y < Math.ceil(pic.height * box[3]); y++) {
      for (let x = Math.floor(pic.width * box[0]); x < Math.ceil(pic.width * box[2]); x++) {
        const o = (y * pic.width + x) * pic.channels;
        if (test(pic.pixels[o], pic.pixels[o + 1], pic.pixels[o + 2])) n++;
      }
    }
    return n;
  };
  const black = (r, g, b) => r <= 24 && g <= 24 && b <= 24, red = (r, g, b) => r >= 215 && g <= 40 && b <= 40;
  for (const [label, res, prefix, on_] of [['mod on', on, 'tplpause_on_', true], ['mod off', off, 'tplpause_off_', false]]) {
    for (const t of [1.5, 3.5]) {
      const file = shot(res, prefix, t);
      if (!file) { p.push(`${label}: no capture at ${t} s`); continue; }
      const chart = boxPixels(file, pauseRow(0, 4), black), fighter = boxPixels(file, pauseRow(1, 4), red);
      counts.push(`${label} ${t} s row 0 black ${chart}, row 1 red ${fighter}`);
      if (on_ && chart < 10000) p.push(`${label} (${t} s): ${chart} black pixels in the Command Chart row (the green picture; at least 10000 expected)`);
      if (on_ && fighter < 10000) p.push(`${label} (${t} s): ${fighter} red pixels in the Fighter Select row (the magenta picture; at least 10000 expected)`);
      if (!on_ && chart > 5000) p.push(`${label} (${t} s): ${chart} black pixels in the Command Chart row (at most 5000 expected)`);
      if (!on_ && fighter > 2000) p.push(`${label} (${t} s): ${fighter} red pixels in the Fighter Select row (at most 2000 expected)`);
    }
  }
  console.log(`      pixels: ${counts.join('; ')}`);
  console.log(`      ${on.output.match(/^\[mods\] text: the game's menu font.*$/m)?.[0] ?? '-'}`);
  console.log(`      captures: ${[...on.captured, ...off.captured].map((f) => path.basename(f)).join(', ')}`);
  return [p, { ...on, seconds: on.seconds + off.seconds }];
});

gameTest('guard-battle: the guard build runs a Versus battle and its pause menu without a guard miss', async () => {
  const p = [];
  const { userData } = makeGameRoot('guard-battle', null, [], { skipLogos: false, skipMovie: false });
  writeBattleConfig(userData, []);
  const res = await runGameTwice(userData, { headless: false, until: BATTLE_OVER, afterMs: 3000, pad: PAUSE_ROUTE, killMs: 280000,
    extraEnv: { OPGA_TEST_BATTLE_PROBE: '1', OPGA_TABLE_GUARD_FATAL: '0' } });
  gameCommon(res, p);
  if (!res.seen) p.push('the battle did not end (no battle.end)');
  guardSummary('battle and pause', res, p);
  return [p, res];
});

// Phase 5 step 11 (docs/mod-system-phase5.md step 11): the stage steps change which tables the game reads (canonical
// stage.files / stage.code rows, spawn points, slot thunks in the stage.hooks copy, the stage.side_cases split), so the
// guard build runs a battle on an extended stage with the step 2 fixture (stage-reskin: docks 0x40, zbroken 0x41) and the
// step 3 fixture (stage-script: arena 0x42 with its six slot providers) on: versus:stage=0x40, then the scripted stage.
gameTest('guard-stage: the guard build runs a battle on stage-reskin:docks (0x40) and one on stage-script:arena (slot thunks) without a guard miss', async () => {
  const p = [];
  const enabled = ['stage-reskin', 'stage-script'];
  const { userData, mods } = makeGameRoot('guard-stage', 'stage-reskin', enabled, { skipLogos: true, skipMovie: true });
  fs.cpSync(path.join(FIXTURES, 'stage-script'), mods, { recursive: true });
  fs.writeFileSync(path.join(mods, 'stage-reskin', 'content', 'stages', 'docks', 'icon.png'), solidPng(8, 8, [255, 0, 255, 255]));
  writeDirectConfig(userData, enabled);
  const run = (stage) => runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 240000,
    extraEnv: { OPGA_TEST_ENTER: `versus:stage=${stage}`, OPGA_TEST_FORCE: 'ko:p2@frames=300', OPGA_TEST_BATTLE_PROBE: '1',
      OPGA_TEST_STAGE_PROBE: String(STAGE_PROBE_FRAMES), OPGA_TABLE_GUARD_FATAL: '0' } });
  const docks = await run('0x40');
  gameCommon(docks, p);
  if (!docks.seen) p.push('docks: the battle did not end (no battle.end)');
  const docksProbe = stageProbe(docks.output);
  if (docksProbe.stage !== '0x40') p.push(`docks: StageMan +4 is ${docksProbe.stage ?? 'not logged'}, not 0x40`);
  if (!docksProbe.requests.includes('0x40 0 stage/x40_0.pac')) p.push(`docks: the loader did not ask for stage/x40_0.pac (${docksProbe.requests.join('; ') || 'no request'})`);
  guardSummary('stage-reskin:docks battle', docks, p);
  const arena = await run('stage-script:arena');
  gameCommon(arena, p);
  if (!arena.seen) p.push('arena: the battle did not end (no battle.end)');
  const thunks = arena.output.match(/^\[mods\] stage slots: (\d+) thunk\(s\) written into the stage\.hooks copy/m);
  console.log(`      arena: ${thunks?.[1] ?? 'no'} slot thunk(s); StageMan +4 ${stageProbe(arena.output).stage ?? '-'}; ${arena.seconds.toFixed(1)} s`);
  if (!thunks || Number(thunks[1]) < 6) p.push(`arena: ${thunks?.[1] ?? 'no'} slot thunk(s) written (6 or more expected)`);
  if (!/^\[test-entry\] stage stage-script:arena = 0x42$/m.test(arena.output)) p.push('arena: no "[test-entry] stage stage-script:arena = 0x42" line');
  guardSummary('stage-script:arena battle', arena, p);
  return [p, { ...arena, seconds: docks.seconds + arena.seconds }];
});

// Phase 6 step 13 (docs/mod-system-phase6.md step 13): the character steps change which tables the game reads (the
// canonical code rows, the 16 argument-borne id rows with the pack_b_per_costume / gum_gum_storm flags, the three Secret
// Attack tables, the own-support and stats rows, the costume count bytes), so the guard build runs a battle with the
// step 1 fixture (chara-base: luf 0x20, uso 0x21 as the CPU) and one with the step 2 fixture (chara-files: red, its own
// packs under its canonical code) on. Both fixtures are on in both runs, so chara-files' ids follow chara-base's
// (red is 0x23): the runs name the fighters by string id.
gameTest('guard-chara: the guard build runs a battle of chara-base:luf against the CPU chara-base:uso and one of chara-files:red (own packs) without a guard miss', async () => {
  const p = [];
  const enabled = ['chara-base', 'chara-files'];
  const { userData, mods } = makeGameRoot('guard-chara', 'chara-base', enabled, { skipLogos: true, skipMovie: true });
  fs.cpSync(path.join(FIXTURES, 'chara-files'), mods, { recursive: true });
  writeCharaFiles(mods);
  writeDirectConfig(userData, enabled);
  const run = (enter) => runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 240000,
    extraEnv: { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: 'ko:p2@frames=600', OPGA_TEST_BATTLE_PROBE: '1',
      OPGA_TEST_CHARA_PROBE: String(CHARA_PROBE_FRAMES), OPGA_TABLE_GUARD_FATAL: '0' } });
  const base = await run('versus:p1=chara-base:luf,p2=chara-base:uso,p2cpu=1');
  const baseProbe = charaProbe(base.output);
  charaCommon('chara-base', { res: base, probe: baseProbe }, p);
  const b1 = baseProbe.p1, b2 = baseProbe.p2;
  if (b1.id !== '0x20' || b1.code !== 'x20') p.push(`chara-base: P1 +0xC ${b1.id} code ${b1.code} (0x20 "x20" expected)`);
  if (b2.id !== '0x21' || b2.code !== 'x21') p.push(`chara-base: P2 +0xC ${b2.id} code ${b2.code} (0x21 "x21" expected)`);
  if (!b1.requests.includes('0x20 chara/x20_1p_a.pac')) p.push(`chara-base: P1 requests ${b1.requests.join(', ') || 'none'} (no x20_1p_a)`);
  console.log(`      chara-base: P1 ${b1.id} "${b1.code}", P2 ${b2.id} "${b2.code}"; ${base.seconds.toFixed(1)} s`);
  guardSummary('chara-base:luf / uso battle', base, p);
  const files = await run('versus:p1=chara-files:red,p2=0');
  const filesProbe = charaProbe(files.output);
  charaCommon('chara-files', { res: files, probe: filesProbe }, p);
  const red = files.output.match(/^\[test-entry\] p1 chara-files:red = (0x[0-9A-F]+)$/m)?.[1] ?? null;
  const f1 = filesProbe.p1;
  if (!red || f1.id !== red || f1.code !== `x${red.slice(2).toLowerCase()}`) p.push(`chara-files: P1 +0xC ${f1.id} code ${f1.code} (the test entry's ${red ?? 'no'} id)`);
  if (red && !files.output.includes(`[mods] oga2.apf:/chara/x${red.slice(2).toLowerCase()}_1p_a.pac from chara-files`)) p.push(`chara-files: pack a of ${red} not read from the mod`);
  console.log(`      chara-files: red ${red ?? '-'}, P1 ${f1.id} "${f1.code}", requests ${f1.requests.join(', ') || '-'}; ${files.seconds.toFixed(1)} s`);
  guardSummary('chara-files:red battle', files, p);
  return [p, { ...files, seconds: base.seconds + files.seconds }];
});

// Phase 9 step 17 (docs/mod-system-phase9.md step 17): the item and support steps change which rows of the relocated
// tables the game reads (appended item.type_records and item.hit_types rows behind the vanilla ones, the widened counts
// 80126040 / 80124800 / 801260A0, the object_type remap table, the support.entry / support.object_type rows of an
// extended support and the support_actor bit table), so the guard build runs item-type's two entries (the firepot and
// the crate, each spawned on P1, picked up and thrown at P2) and support-add's entry (hotpearl called by support:p1) with
// item-add, status-add and support-add all on. The ids are the fixtures' own: items 0x1300-0x1302, statuses 0x20-0x22,
// the support 0x40 (type 0x203F).
gameTest('guard-items: the guard build runs item-type\'s firepot and crate throws and support-add\'s hotpearl call with item-add, status-add and support-add on, without a guard miss', async () => {
  const p = [];
  const enabled = ['item-add', 'status-add', 'support-add'];
  const { userData, mods } = makeGameRoot('guard-items', 'item-add', enabled, { skipLogos: true, skipMovie: true });
  for (const more of ['status-add', 'support-add']) fs.cpSync(path.join(FIXTURES, more), mods, { recursive: true });
  writeItemAddModel(mods);
  writeSupportAdd(mods);
  writeDirectConfig(userData, enabled);
  const run = (enter, force, probes) => runGameTwice(userData, { headless: true, until: BATTLE_OVER, afterMs: 1500, pad: '', killMs: 240000,
    extraEnv: { OPGA_TEST_ENTER: enter, OPGA_TEST_FORCE: force, OPGA_TEST_BATTLE_PROBE: '1', ...probes, OPGA_TABLE_GUARD_FATAL: '0' } });
  const itemProbes = { OPGA_TEST_STATUS_PROBE: '300', OPGA_TEST_ITEM_PROBE: '100' };
  const thrown = async (label, item, type, rows) => {
    const res = await run(ITEM_TYPE_ENTER, itemTypeForce(item), itemProbes);
    forceCommon(label, res, p);
    const obj = probeLines(res.output, ITEM_CREATE).find((c) => c.type === type && c.at === 60);
    if (!obj || !rows.includes(Number(obj.rowIndex))) p.push(`${label}: ${obj ? `create of ${type} with row ${obj.rowIndex}` : `no create line of ${type} at 60`} (row ${rows.join(' or ')} of item.hit_types expected)`);
    const held = probeLines(res.output, ITEM_HELD).find((h) => h.who === 'P1' && obj && h.obj === obj.obj);
    if (!held) p.push(`${label}: P1 never held the ${type} object`);
    console.log(`      ${label}: ${type} ${obj?.obj ?? '-'} row ${obj?.rowIndex ?? '-'} held ${held?.at ?? '-'}; ${res.seconds.toFixed(1)} s`);
    guardSummary(`${label} (${item})`, res, p);
    return res;
  };
  const firepot = await thrown('firepot', 'item-add:firepot', '0x1302', [228, 229]);
  const crate = await thrown('crate', 'item-add:crate', '0x1300', [225, 226]);
  const support = await run(`${SUPPORT_ENTER},p1support=support-add:hotpearl`, SUPPORT_FORCE, SUPPORT_PROBES);
  forceCommon('hotpearl', support, p);
  const created = [...support.output.matchAll(/^\[item-probe\] create: type (0x20[0-9A-F]{2}) category (0x[0-9A-F]+) [^\n]* at (\d+)$/gm)].map((m) => ({ type: m[1], at: Number(m[3]) }));
  if (created[0]?.type !== '0x203F' || created[0]?.at !== 60) p.push(`hotpearl: support objects created ${created.map((c) => `${c.type}@${c.at}`).join(', ') || 'none'} (the first of type 0x203F at 60 expected)`);
  if (!support.output.includes('[mods] oga2.apf:/support/s40.pac from support-add')) p.push('hotpearl: support/s40.pac was not read from the mod');
  const updates = supportCalls(support.output, '0x203F').find((c) => c.at === 300)?.calls ?? 0;
  if (updates < 200) p.push(`hotpearl: ${updates} Support::Update calls of 0x203F by fight frame 300 (about one a frame from 61 expected)`);
  console.log(`      hotpearl: first support object ${created[0]?.type ?? '-'} at ${created[0]?.at ?? '-'}, ${updates} updates by 300; ${support.seconds.toFixed(1)} s`);
  guardSummary('hotpearl (support-add:hotpearl)', support, p);
  return [p, { ...support, seconds: firepot.seconds + crate.seconds + support.seconds }];
});

let failed = 0;
const report = (c, problems, res) => {
  const seconds = res ? `${res.seconds.toFixed(1)} s` : '-';
  console.log(`${problems.length ? 'FAIL' : 'pass'}  ${c.name}  (exit ${res?.r.status}, ${seconds})${problems.length ? `: ${problems.join('; ')}` : ''}`);
  if (problems.length) {
    failed++;
    if (res) console.log(res.output.split(/\r?\n/).filter((l) => l.startsWith('[mods]') || l.startsWith('mods-check')).slice(0, 16).map((l) => `      | ${l}`).join('\n'));
  }
};
const cases = MODE === 'game' || MODE === 'page' || MODE === 'modram' || MODE === 'guard' ? [] : CASES;
for (const c of cases) {
  let problems, res;
  try {
    [problems, res] = c.fn();
  } catch (error) {
    problems = [`threw ${error.stack ?? error}`];
  }
  report(c, problems, res);
}
const ONLY = process.env.OPGA_MODS_CHECK_ONLY ?? '';
// The guard cases run only in the guard mode (on the build/guard executable), and only they run there.
const games = MODE === 'headless' ? [] : GAME_CASES.filter((c) => (MODE === 'guard' ? c.name.startsWith('guard-') : !c.name.startsWith('guard-') && (MODE === 'all' ||
  (MODE === 'modram' ? c.name.startsWith('modram') : (MODE === 'page') === c.page))) && (!ONLY || c.name.startsWith(`${ONLY}:`)));
if (games.length) {
  if (!fs.existsSync(path.join(DISC, 'files', 'movie', 'e3demo.sfd'))) {
    console.error(`mods-check: the game cases need the extracted disc at ${DISC}`);
    process.exit(2);
  }
  clearStaleGameRoots();
  fs.mkdirSync(GAME_BASE, { recursive: true });
  const before = snapshot(DEV_USER_DATA);
  for (const c of games) {
    let problems, res;
    try {
      [problems, res] = await c.fn();
    } catch (error) {
      problems = [`threw ${error.stack ?? error}`];
    }
    report(c, problems, res);
  }
  const after = snapshot(DEV_USER_DATA);
  const changed = [...new Set([...Object.keys(before), ...Object.keys(after)])].filter((k) => before[k] !== after[k]);
  const devCase = { name: `the game cases left ${DEV_USER_DATA} alone` };
  report(devCase, changed.length ? [`changed: ${changed.slice(0, 8).join(', ')}`] : [], { r: { status: '-' }, seconds: 0, output: '' });
  if (failed) console.log(`mods-check: game roots kept in ${GAME_BASE}`);
  else fs.rmSync(GAME_BASE, RM_TREE);
}
const total = cases.length + (games.length ? games.length + 1 : 0);
if (failed) console.log(`mods-check: temp roots kept in ${BASE}`);
else fs.rmSync(BASE, RM_TREE);
console.log(`mods-check: ${total - failed}/${total} pass`);
process.exit(failed ? 1 : 0);
