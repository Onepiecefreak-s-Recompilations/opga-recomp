# Mod fixtures

Fixtures for `tools/mods-check.mjs` (mod system phase 1 step 2, `docs/mod-system-phase1.md`). Each folder here is one
case and holds the mods of that case as a mods folder holds them (`<id>/mod.toml`, `<id>.opgamod`). The check copies
one or more cases into a temporary mods root, writes a temporary `Config.toml` (`[paths] mods_root`,
`[mods] enabled`) and runs the runtime with `--mods-check`.

| Case | Mods | Expected with all of them enabled |
| --- | --- | --- |
| `good` | `good-mod` | on |
| `dependent-pair` | `base-lib` 1.2.0, `addon-mod` (needs `base-lib ^1.1`) | both on, `base-lib` first |
| `bad-manifest` | `broken-mod` (an unclosed string) | error |
| `wrong-api` | `future-mod` (`api = "2"`) | error |
| `missing-dependency` | `needy-mod` (needs `absent-mod`) | off |
| `cycle` | `cycle-a`, `cycle-b` (each needs the other) | both off |
| `conflict` | `conflict-a` (conflicts with `conflict-b`), `conflict-b` | both off |
| `id-mismatch` | the folder `folder-name` with `id = "other-id"` | error |
| `archive` | `packed-mod.opgamod` (not a real zip) | error: archives are not supported yet |
| `tables` | `table-a`, `table-b` (loads after `table-a`), each with `patches/*.patch.toml` | both on; the report's "Table patches" lists `stage.music` row 0 from `table-a` and again from `table-b` over it, and `arena.ladder` row 37; errors for the unknown schema `stage.sounds` (row skipped) and the track 0x7000 (cell skipped) (phase 2 step 5) |
| `hidden` | `hide-a`, `hide-b`, `hide-rest`, each with `content/remove.toml` | `hide-a` and `hide-b` on: "Hidden content" lists `top.card_collection` (both mods) and `grand_battle.training`; an error for `top.nope`, a warning for `stages`. Then `hide-a` and `hide-rest` on: all five main menu entries would be hidden, so an error and only the Grand Battle row (phase 2 step 6) |
| `options` | `opts-mod` (`options.toml`: `fast` bool, `level` int 1-9 step 2, `mode` choice easy / hard / custom, `title` string of at most 12), `bad-opts` (an `options.toml` whose rows are wrong but `kept`) | both on, with `[mods.opts-mod] level = 11, mode = "nope", title = "Nami"`: the report's "Options" lists the four options of `opts-mod` (level and mode their defaults, with a warning each; title from Config.toml) and `kept` of `bad-opts`; nine warnings for `bad-opts` (an unknown key, six dropped rows, two ignored fields), no error (phase 3 step 6) |
| `scripts-good` | `script-good` (`scripts/main.luau`, `scripts/util.luau`, `scripts/lib/helper.luau`, which requires `../util`) | on, its VM running with three modules; it prints `[mod:script-good] script-good loaded: Hello, Luffy, 42` and asserts the sandbox (no `io`, `os` with `clock` only, `debug` with `traceback` only, no `loadstring` / `getfenv` / `setfenv`). Also the game case `scripts-title` (phase 3 step 4) |
| `scripts-syntax` | `script-syntax` (does not compile, line 3) | on, scripts stopped: `scripts/main.luau:3: Expected identifier when parsing expression, got '='`; exit 1 (phase 3 step 4) |
| `scripts-error` | `script-error` (an error at load, line 3, called from line 5) | on, scripts stopped: `scripts/main.luau:3: attempt to index nil with 'missing'` with a two-line traceback; exit 1 (phase 3 step 4) |
| `scripts-loop` | `script-loop` (an endless top-level loop around an endless `pcall`) | on, scripts stopped after 2 s: `scripts/main.luau:3: the entry chunk ran longer than 2000 ms (the load limit)`; exit 1 (phase 3 step 4) |
| `scripts-capability` | `script-capability` (`opga.mem.read32` without `capabilities.memory_raw`) | on, scripts stopped: `scripts/main.luau:2: capability memory_raw not declared`; exit 1 (phase 3 step 4) |
| `scripts-sandbox` | `script-io` (`io.open`), `script-os` (`os.execute`), `script-loadstring`, `script-require-out` (`require("../mod")`, a `mod.luau` beside its `mod.toml`) | all on, each with its scripts stopped at line 2: `attempt to index nil with 'open'`, `attempt to call a nil value` twice, `require: '../mod' is outside the mod's scripts folder`; exit 1 (phase 3 step 4) |
| `scripts-nocap` | `script-nocap` (`[scripts] entry` without `capabilities.scripts`) | error: `scripts.entry needs capabilities.scripts = true`, no VM (phase 3 step 4) |
| `scripts-hook` | `script-hook-unknown` (`opga.hook.filter("battle.hit_result", ...)`: a C++ point not bound for scripts; it was `battle.damage` until phase 3 step 8 bound that) | on, scripts stopped: `scripts/main.luau:3: opga.hook.filter: there is no hook point 'battle.hit_result' for scripts`; exit 1 (phase 3 step 5) |
| `scripts-api` | `script-scenes` (`opga.log` at load, at every `scene.change` with from / to / branch, every 120 frames; one `opga.actions.ping`), `script-broken` (raises in its third `frame` call), `script-slow` (busy-loops in frame 30), `script-options` (`options.toml`: `fast`, `level`, `mode`; reads them at load, at `scene.change` and logs a change) | all on and running with their subscriptions (`--mods-check` fires no hook), the load lines of `script-scenes` and `script-options`. Also the game case `scripts-api`: `script-broken` and `script-slow` (the 100 ms per-call limit) stop alone, `script-scenes` counts one `frame` per loop pass, the F10 page turns `fast` on and `script-options` sees it (phase 3 step 5) |
| `scripts-menu` | `script-menu-order` (`menu.top`: moves `top.options` before `top.treasure`, removes `top.card_collection`), `script-menu-add` (adds an entry to `menu.top`: refused; logs `menu.top.mode` and its `menu.grand_battle` call), `script-menu-hide-all` (removes every `menu.grand_battle` entry) | all on and running with their list subscriptions (phase 3 step 7). Also the game case `scripts-menu`: the main menu shows grand_adventure, grand_battle, options, treasure, the add is refused and logged and the mod goes on, the Grand Battle list stays the game's with a report warning, the record's entry lists unchanged; with the mods off, the vanilla lists |
| `battle-script` | `battle-script` (`battle.damage`: halves the damage to player 1 by writing `amount`; `ai.level`: returns 3; `stage.music`: returns bgm_tours 0x80BF; `battle.start` / `round_start` / `ko` / `end` logged once each) | on and running with its seven subscriptions (phase 3 step 8). Also the game case `battle`: the Versus route with quick-start off, every hit on player 1 halved, the AI log `[AI] P2 cpu level 3`, slot 0 playing 0x80BF, each battle event once; with the mod off, the game's damage, CPU level and stage track |
| `pause-item` | `pause-item` (`lang/en.toml` `mod_item = "Mod item"`; `opga.text.label("mod_item")`; `menu.pause`: adds `pause-item.mod_item` with that label and an `on_select` that logs and turns a half-speed `battle.clock` on or off) | on and running with its two subscriptions and its load line (phase 3 step 9). Also the game case `pause-item`: on the `battle` route the pause menu shows Command Chart, Fighter Select, Main Menu, Cheats and Mod item, A on Mod item logs its line once, the Cheats selector still turns Infinite HP on, the labels are the old builder's bytes (`opga_text_service_tests <dump>`); with the mod off, the game's items and Cheats |
| `sound-script` | `sound-script` (`content/sounds/sounds.toml`: `chime` an effect from `chime.wav` at volume 0.9, `theme` looping music from `theme.wav`, `tours` the disc stream `vanilla:bgm_tours`; the two WAV files are not in the repository: `tools/mods-check.mjs` writes them; the script plays `chime` three seconds after the title scene with `opga.sound.play` and returns `"theme"` from `stage.music`) | on and running with its three subscriptions and its load line, the three cues in the report's Sounds section, both ADX in the set cache and reused by a second start (phase 3 step 10). Also the game cases `sound-menu` (the chime, eventeng.afs entry 1409 / stream 0xA581, plays at the title on an LsStream slot; off: vanilla) and `sound-battle` (on the `battle` route oga_bgm.afs entry 878 / stream 0x836E plays on slot 0) |

Two cases are for the game runs of `node tools/mods-check.mjs all` (phase 1 step 3); the headless cases only see
their manifests. The check adds the payload to its temporary copy, so no large or binary file is committed:

| Case | Mod | The check adds | Expected in the game |
| --- | --- | --- | --- |
| `game-files` | `movie-swap` | `files/movie/oga2op.sfd`, a hard link to the disc's `movie/e3demo.sfd` | `[mods] /movie/oga2op.sfd from movie-swap` in the log, the file over the disc's in the report |
| `game-textures` | `logo-paint` | `textures/tex1_256x128_3bfcee483ef6be60_5.png`, solid magenta 256x128 | the title screen logo drawn magenta |
| `game-archive` | `archive-swap` | `files/oga2.apf/MEMORYCARD/Memorycard_Eng.pac`: the disc's `memorycard/memorycard_eng.pac` (6,417 bytes at 0xD0BF000 of `oga2.apf`) and 0x800 bytes of 0xA5 | `[mods] oga2.apf:/memorycard/memorycard_eng.pac from archive-swap`, the entry read from block 0x31741 of the composed archive, the title (phase 2 step 1) |
| `game-archive-many` | `archive-many` | 2,000 files of 16 bytes, `files/oga2.apf/zz_mods_check/f0000.bin` to `f1999.bin` | `oga2.apf` composed with 3,362 files, and the title still reached |
| `game-afs` | `title-music` | `files/oga_bgm.afs/0189.adx`: the bytes of the disc's `oga_bgm.afs` entry 191 (`bgm_tours.adx`, 0x3EC000 bytes at 0x11A97800) | `oga_bgm.afs` composed (189 replaced, 688 entries moved by 0x19000), `[mods] oga_bgm.afs:#189 bgm_title.adx (stream 0x80BD) from title-music` when the title music starts, `bgm_titlefx` (190) read at its moved offset 0x11865800 (phase 2 step 2) |
| `game-pack` | `pack-logo` | nothing (its `packs/oga2.apf/buff/top_main.pac/pack.toml` is committed): a `patch` of `logo.gmf` (entry 19) that sets the first 0x2000 bytes of the title logo's image data (0x23020 of the unpacked entry) to 0xFF | `buff/top_main.pac` rebuilt (1 entry operation), `[mods] oga2.apf:/buff/top_main.pac from pack-logo`, the logo's top 16 texel rows white on the title screen (phase 2 step 3) |
| `game-bank` | `face-swap` | `files/oga2.apf/buff/eventface.nxd/3.pac`: slot 6 of the disc's `buff/eventface.nxd` (`icon01_zor_normal.tpl`, 0x1800-byte slots at 0x1E61800 of `oga2.apf`) without its trailing zeros | the bank composed (1 slot replaced), `[mods] oga2.apf:/buff/eventface.nxd#3 from face-swap` when a new Grand Adventure (Luffy) shows its first scene, Zolo's face beside Luffy's first line (phase 2 step 4) |
| `game-table` | `table-music` | nothing (its `patches/music.patch.toml` is committed): `stage.music` row `vanilla:fsm_a` = `vanilla:bgm_tours` (0x80BF) and row 11 = 0x80BD | `[mods] table stage.music row 0 track = 0x80BF (table-music)` and the row 11 line, read back from guest RAM after the DOL load; `OPGA_TEST_TABLE_PROBE` shows both values at the first frame, and 0x80A1 / 0x8090 with the mod off (phase 2 step 5) |
| `game-hidden` | `hide-entries` | nothing (its `content/remove.toml` is committed): hides `top.card_collection` and `grand_battle.training` | four main menu entries and five Grand Battle entries, the cursor never on a hidden one, the record's entry lists unchanged (phase 2 step 6) |

The two mod RAM cases of `node tools/mods-check.mjs modram` (phase 3 step 1; also in `all` and `game`) use no fixture:
`modram` runs a root without mods to the title with and without `OPGA_TEST_MODRAM=1` (staged disc reads, ARQ transfers,
AI DMA blocks and CMPR / C4 / C8 textures in mod RAM, no mismatch, the same picture, ArenaLo vanilla), and
`modram-autosave` runs the adventure auto save after the credits on a copy of the dev card (the "Saving" hint drawn from
its block in mod RAM, the root's card written).

One case is for the Mods page run of `node tools/mods-check.mjs page` (phase 1 step 4), together with
`bad-manifest` for a row in error:

| Case | Mods | Config.toml the check writes | What the scripted F10 > Mods run does |
| --- | --- | --- | --- |
| `page` | `page-first`, `page-second` | `enabled = ["page-first"]` | enables `page-second` (appended), moves it up, clicks `broken-mod`'s disabled checkbox |
| `options` | `opts-mod` | `enabled = ["opts-mod"]`, `[mods.opts-mod] level = 5` | turns on "Fast menus" and picks "Hard" in the "Mode" combo: `[mods.opts-mod]` gains `fast = true` and `mode = "hard"`, nothing else changes, and the next `--mods-check` reports both from Config.toml (phase 3 step 6) |
