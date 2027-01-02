# Writing mods for the One Piece Grand Adventure recompilation

This is the authoring guide for user mods of the PC recompilation of One Piece Grand Adventure (GameCube NTSC-U,
`GOQEAF`). It is written so that an AI agent or a modder can build a mod from nothing: every key, folder and hook
point below is one the runtime reads today (mod API `1`, `opga.api.version` `"1.0"`; mod system phases 0-6 and 9), and
every example is a file of a fixture under [`runtime/tests/mods/`](../runtime/tests/mods/README.md) that the mod
check loads. The fixture path is given with each example; copy from there.

Where this guide and the code disagree, the code wins; the design record is
[`docs/mod-system-design.md`](../docs/mod-system-design.md) (its sections 17.4-17.11 "as built" are the authoritative
notes, section 18.1 the phase table). Headers under `runtime/include/mods/` carry the exact key lists at their top.

## Contents

1. [Quick start: a worked example](#1-quick-start-a-worked-example)
2. [Where mods live and how they load](#2-where-mods-live-and-how-they-load)
   1. [Folders](#21-folders)
   2. [The manifest `mod.toml`](#22-the-manifest-modtoml)
   3. [Turning mods on, load order and states](#23-turning-mods-on-load-order-and-states)
   4. [Who wins when two mods touch one thing](#24-who-wins-when-two-mods-touch-one-thing)
   5. [The set cache](#25-the-set-cache)
   6. [The report and the log](#26-the-report-and-the-log)
   7. [The Mods page (F10 > Mods)](#27-the-mods-page-f10--mods)
   8. [Ids and saves](#28-ids-and-saves)
3. [Replacing and editing the game's data](#3-replacing-and-editing-the-games-data)
   1. [`files/`: whole files, archive entries, AFS entries, bank slots](#31-files-whole-files-archive-entries-afs-entries-bank-slots)
   2. [`packs/`: entries inside a pack (`pack.toml`)](#32-packs-entries-inside-a-pack-packtoml)
   3. [`patches/`: cells of `main.dol` tables](#33-patches-cells-of-maindol-tables)
   4. [`textures/`: texture replacements](#34-textures-texture-replacements)
4. [Content](#4-content)
   1. [Rules shared by every content kind](#41-rules-shared-by-every-content-kind)
   2. [Menus](#42-menus)
   3. [Grand Adventure](#43-grand-adventure)
   4. [Stages](#44-stages)
   5. [Characters](#45-characters)
   6. [Costumes](#46-costumes)
   7. [Supports](#47-supports)
   8. [Status effects](#48-status-effects)
   9. [Item effects](#49-item-effects)
   10. [Items and hazards](#410-items-and-hazards)
   11. [Appear lists (what the stages drop)](#411-appear-lists-what-the-stages-drop)
   12. [Looks and HUD icons](#412-looks-and-hud-icons)
   13. [Sounds](#413-sounds)
   14. [Text (`lang/`)](#414-text-lang)
   15. [Options (`options.toml`)](#415-options-optionstoml)
5. [Luau scripts](#5-luau-scripts)
   1. [Turning scripts on; the sandbox](#51-turning-scripts-on-the-sandbox)
   2. [Capabilities](#52-capabilities)
   3. [Subscribing: hook kinds](#53-subscribing-hook-kinds)
   4. [The `opga` API](#54-the-opga-api)
   5. [Hook points by name](#55-hook-points-by-name)
   6. [What scripts cannot reach](#56-what-scripts-cannot-reach)
6. [Tools](#6-tools)
7. [Checking a mod](#7-checking-a-mod)
8. [Limits and what is not built](#8-limits-and-what-is-not-built)
9. [Fixture index](#9-fixture-index)

## 1. Quick start: a worked example

The fixture `runtime/tests/mods/pause-item/pause-item` is a complete mod: a manifest, a string file and a script that
adds an item to the battle pause menu. These steps install it and check it without starting the game.

1. **Make the mod folder.** The mods folder is `mods/` beside `opga-recomp.exe` (section 2.1). The folder name is the
   mod's id:

   ```
   mods/pause-item/
     mod.toml
     lang/en.toml
     scripts/main.luau
   ```

   `mod.toml` (from `runtime/tests/mods/pause-item/pause-item/mod.toml`):

   ```toml
   [mod]
   id = "pause-item"
   name = "Script: pause item"
   version = "1.0.0"
   api = "1"
   description = "The text service and a scripted pause item (phase 3 step 9): adds \"Mod item\" (lang key mod_item) under the battle pause menu's items and Cheats; selecting it logs and turns a half-speed battle clock on or off."

   [scripts]
   entry = "scripts/main.luau"

   [capabilities]
   scripts = true
   ```

   `lang/en.toml`:

   ```toml
   mod_item = "Mod item"
   ```

   `scripts/main.luau` (shortened; the fixture also slows the battle clock through `battle.clock`):

   ```lua
   local label = opga.text.label("mod_item")
   local slow = false
   local function on_select()
       slow = not slow
       opga.log.info("Mod item selected: slow clock " .. (slow and "on" or "off"))
   end
   opga.hook.list("menu.pause", function(ctx, list)
       list:add("pause-item.mod_item", { label = label, on_select = on_select })
   end)
   ```

2. **Turn it on.** In `Config.toml` of the user data folder (section 2.1):

   ```toml
   [mods]
   enabled = ["pause-item"]
   ```

3. **Check it.** Run `opga-recomp.exe --mods-check`. It boots only the mod system (no window, no game), writes
   `Logs/mods-report.md` and exits 0 when every mod of `enabled` loaded and no script stopped. The run prints:

   ```
   [mod:pause-item] loaded: picture 0xB:0x11B "Mod item", text Mod item, menu.pause true, battle.clock true
   [scripts] pause-item: scripts/main.luau loaded (1 module, 573 KiB) in 55 ms
   ...
   mods-check: report <user data>\Logs\mods-report.md
   mods-check: every enabled user mod loaded
   ```

   The report's "User mods" row says `on`, and "Scripts" lists `menu.pause (list)` and `battle.clock (phased filter)`.

4. **Play it.** Start the game, start any battle, pause: "Mod item" is the last row (after Cheats). A on it writes
   `[mod:pause-item] Mod item selected ...` to the log.

To check a mod without touching your own installation, give the runtime a scratch user data folder with
`OPGA_TEST_USER_DATA_DIR` (a test switch the checks use): `<scratch>/UserData/Config.toml` with
`[paths] mods_root = "../mods"` and `[mods] enabled = ["pause-item"]`, the mod in `<scratch>/mods/pause-item/`, then
`OPGA_TEST_USER_DATA_DIR=<scratch>/UserData opga-recomp.exe --mods-check`. This exact sequence was run on the fixture
above for this guide.

## 2. Where mods live and how they load

### 2.1 Folders

```
<install>/game/
  opga-recomp.exe
  assets/DATA/                 the extracted disc (never changed)
  mods/                        the mods folder (default <executable dir>/mods)
    <mod-id>/                  one folder per mod; the folder name is the id
<user data>/                   %LOCALAPPDATA%\One Piece Grand Recompilation, or UserData/ of a portable root
  Config.toml                  [mods] enabled / disabled, [mods.<id>] options, [paths] mods_root
  USA/Card A/                  the memory card's GCI saves (always vanilla)
  USA/ModSaves/ids.toml        the installation's id map (section 2.8)
  USA/ModSaves/Card A/<save>/  the mods' part of each save
  Cache/mods/<set-hash>/       what the runtime generated for the current set of mods
  Logs/mods-report.md          the load report, rewritten at every start
```

A portable root is a folder holding `portable.txt` at or above the executable; its `UserData/` is then the user data
folder. `[paths] mods_root` in `Config.toml` moves the mods folder; a relative value is relative to `Config.toml`.

A mod folder (every part but `mod.toml` is optional):

```
<mod-id>/
  mod.toml                     the manifest (2.2)
  files/                       whole files by disc path, archive entries, AFS entries, bank slots (3.1)
  packs/oga2.apf/<pack>/pack.toml   entry edits inside a pack (3.2)
  patches/*.patch.toml         cells of main.dol tables (3.3)
  textures/                    texture replacements, Dolphin naming (3.4)
  content/                     menus, stages, characters, costumes, supports, statuses, items, sounds (4)
    remove.toml
    stages/<name>/stage.toml        characters/<name>/character.toml     costumes/*.toml
    supports/<name>/support.toml    statuses/*.toml   item_effects/*.toml   items/*.toml   hazards/*.toml
    sounds/*.toml                   gimmicks/*.toml
  scripts/                     Luau modules; the entry is named in mod.toml (5)
  lang/<language>.toml         strings for the text service (4.14)
  options.toml                 settings drawn on the Mods page (4.15)
```

A `<mod-id>.opgamod` archive is listed as an error ("archive mods are not supported yet"); only folders load.

### 2.2 The manifest `mod.toml`

| Section / key | Required | Meaning |
| --- | --- | --- |
| `[mod] id` | yes | `[a-z0-9-]`, equal to the folder name; the namespace of everything the mod adds (`<id>:<name>`). A bundled mod's id (2.3) is refused |
| `[mod] name` | yes | shown on the Mods page and in the report |
| `[mod] version` | yes | `MAJOR[.MINOR[.PATCH]]`, semver 2.0.0 ordering (`-pre` counts, `+build` is ignored, a leading zero is refused) |
| `[mod] api` | yes | `"1"` (a string or an integer; only the major is compared) |
| `[mod] authors` | no | a list of strings |
| `[mod] description` | no | shown on the Mods page |
| `[mod] game` | no | default `"GOQEAF"` (the only game) |
| `[dependencies]` | no | `"<mod id>" = "<requirement>"`: must be present, on and satisfy the requirement; it loads first |
| `[order] after` / `before` | no | lists of mod ids: soft order between two mods that are both on |
| `[conflicts]` | no | `"<mod id>" = "<reason>"`: when both are enabled, both stay off |
| `[scripts] entry` | no | a `.luau` / `.lua` path inside `scripts/`; needs `capabilities.scripts = true` |
| `[capabilities]` | no | booleans: `scripts`, `memory_raw`, `save`, `status`, `item`, `input_host`, `settings_write`, `card_errors` (5.2) |

A requirement is a comma-separated AND of `*`, `=`, `>`, `>=`, `<`, `<=`, `^`, `~` and a bare version (`=`). Unknown
sections, keys and capabilities are warnings. The smallest mod that loads (`runtime/tests/mods/good/good-mod/mod.toml`):

```toml
[mod]
id = "good-mod"
name = "Good mod"
version = "1.0.0"
api = "1"
description = "The smallest mod that loads: a manifest and nothing else."
```

A dependency (`runtime/tests/mods/dependent-pair/addon-mod/mod.toml`; `base-lib` 1.2.0 loads first):

```toml
[mod]
id = "addon-mod"
name = "Add-on"
version = "0.3.0"
api = "1"

[dependencies]
"base-lib" = "^1.1"
```

A declared conflict (`runtime/tests/mods/conflict/conflict-a/mod.toml`):

```toml
[conflicts]
"conflict-b" = "both replace the same title screen"
```

No fixture uses `[order]`; its form is `[order] after = ["<id>"]`, `before = ["<id>"]`.

### 2.3 Turning mods on, load order and states

- `Config.toml` `[mods] enabled = ["id", ...]` lists the user mods that are on, **in load order**. A folder it does not
  list is `new` and off. The runtime never writes `enabled` by itself; the Mods page does.
- `[mods] disabled = ["id", ...]` turns **bundled** mods off: `cheats-menu`, `mouse-menus`, `credits-skip`,
  `quick-start`, `adventure-autosave`, `model-outline` (all on by default). `--disable-mod <id>` does it for one run.
  A user id in `disabled` is ignored with a warning; a bundled id in `enabled` is a warning.
- States: `error` (the manifest does not parse, the id breaks a rule, `api` is not 1, the archive form), `new` (good,
  not enabled), `off` (enabled, but a rule turned it off; the report gives the reason) and `on`.
- Rules, in this order: a declared conflict pair that are both enabled are both off; a mod whose dependency is missing,
  in error, off or not satisfied is off (transitively); dependency edges and `after` / `before` edges that form a cycle
  turn every mod on the cycle off.
- The sort puts dependencies first, then `after` / `before`, then the order of `enabled`. **Later in the order wins**
  wherever only one can win.

### 2.4 Who wins when two mods touch one thing

| Both mods touch | Result |
| --- | --- |
| different files, entries, rows, cells, fields | merged |
| the same whole file under `files/` | the later mod's file; each is a row of the report's "File overrides" |
| one replaces a whole pack, another edits its entries | the edit applies only if its mod is later; an earlier edit is a warning |
| the same pack entry / bytes | the later mod wins a replace; overlapping byte patches refuse the later row (error naming both) |
| the same table cell | the later mod's value; both are rows of "Table patches" |
| the same field of a registry entry (an `edit`) | the later mod wins; the report lists the change |
| events, filters and vetoes on one hook point | all run, in load order |
| a provider key (one stage slot, one fighter's AI) | the first claim holds it; a second needs `{ override = true }` |
| `content/remove.toml` of several mods | the union; a union that would hide every entry of a list is refused |

### 2.5 The set cache

The ordered set of mods that are on (id, version, the bytes of `mod.toml`, each other file's path, size and time)
hashes to a 16-hex-digit *set hash*. Everything generated for that set is kept in `Cache/mods/<set-hash>/`: `set.toml`,
the composed `oga2.apf.head` and `<name>.afs.head`, rebuilt packs under `packs/`, encoded sounds under
`sounds/<mod>/<id>.adx`, each with a `.stamp`. A stamp that matches is reused, so an unchanged set starts as fast as the
game alone. The current set and the two most recently used are kept; the cache is always safe to delete. With no user
mod on there is no set and no folder.

### 2.6 The report and the log

Every start, and every `--mods-check`, writes `<user data>/Logs/mods-report.md`. It has no time stamp, so two starts of
one set write the same file (apart from the script call times). Sections, each present when it has content:

- the header (mods root, API, set hash, set cache, `[mods] enabled`, the result);
- **Bundled mods**, **User mods** (state, version, reason), **Load order**;
- **File overrides**, **Archive entries** (three tables: `oga2.apf` paths, AFS entries with index and stream id, bank
  slots), **Pack edits** (archive, pack, entry, op, mod), **Texture layers**;
- **Table patches** (schema, row, column, value, mod, what it replaced), **Hidden content**;
- **Registries** (Entries, Flags, Bounds, Id map), **Tables**, **Stages**, **Characters**, **Costumes**,
  **Statuses and items**, **Items**, **Sounds**;
- **Options**, **Scripts** (a row per VM, its subscriptions, a block for each stopped VM, the Calls table of handlers
  over 2 ms), **Mod RAM**, **Saves**;
- **Errors and warnings** (every problem, naming the mod, the file and the key), **Notes**.

`--mods-check` starts no disc layer and no game, so its report has no file overrides, archive entries, pack edits or
texture layers: those are composed when the game starts. Run the game once and read the report again to see them.

The runtime's console output goes to a transcript under `Logs/run_<time>_pid<pid>/`. Lines worth searching:
`[mods] ...` (the loader, first reads of mod files, table writes), `[dvd] oga2.apf composed ...`, `[mod:<id>] ...`
(your script's `print` and `opga.log`), `[scripts] <id>: scripts stopped: <message>` (with a traceback).

### 2.7 The Mods page (F10 > Mods)

Press F10 in the game window, then Mods. The page lists the bundled mods (on / off, their options) and the installed
user mods: enabled ones in load order, then the others by folder name, and a "missing" row for an enabled id without a
folder. It turns mods on and off (a mod in error cannot be turned on), moves them up and down, draws each mod's
`options.toml`, shows its declared capabilities, its ids and the ids reserved for mods no longer installed, a
"scripts stopped: ..." cue, and "Open folder". Turning mods on or off and the order take effect at the next start (the
menu shows `Mods*` and "Restart to apply changes"); options apply at once. Every change is written to `Config.toml`.

### 2.8 Ids and saves

Added fighters, stages, supports, statuses, item effects, items and hazards get numeric ids the game uses internally.
The installation's map is `USA/ModSaves/ids.toml` (`"<mod>:<name>" = 0x20` per registry table): a known string id keeps
its number, a new one takes the lowest free number of its range in load order, and **numbers are never reused**: an
entry of a mod that is off or gone keeps its line (listed as reserved). Deleting a line frees its number.
`--mods-check` plans ids but does not write the map.

| Registry | Extended range |
| --- | --- |
| `character` | 0x20-0x3F, then 0x60-0x7F |
| `stage`, `support` | 0x40-0x7F |
| `status` | 0x20-0xFF (the status's own hit type by default) |
| `item_effect` | 0x10-0x3F |
| `item`, `hazard` (shared) | 0x1300-0x1FFF |
| costumes (per fighter) | index 5-254 (model number index + 1); an extended fighter's own costumes fill its slots 0-4 first |
| new stage object types | 0xF80-0xFFF (chosen by the mod, section 4.4) |

The memory card stays a vanilla card. Before each save the runtime writes a vanilla value into every save field that
holds a mod id (the entry's `save_fallback`, or an empty value) and keeps the real value, the mods' progress and
`opga.save` values in `USA/ModSaves/Card A/<save>/`; a load puts them back. The GCI alone is a complete vanilla save;
copy `USA/ModSaves/` with it to keep the mods' progress.

## 3. Replacing and editing the game's data

The game reads its own archives with its own code; the runtime serves **composed** files (the vanilla file with the
mods' entries replaced or appended), so no game code changes for these edits. Nothing here is checked by
`--mods-check` (no disc layer): start the game and read the report's "Archive entries" and "Pack edits".

### 3.1 `files/`: whole files, archive entries, AFS entries, bank slots

| Path in the mod | Effect |
| --- | --- |
| `files/<disc path>` (e.g. `files/movie/oga2op.sfd`) | replaces or adds a plain disc file; `files/sys/` is refused |
| `files/oga2.apf/<path>` | replaces that entry of `oga2.apf` (matched without case) or adds a file with its folders |
| `files/<name>.afs/<index>.<ext>` | replaces entry `<index>` (decimal, e.g. `0189.adx`) of `oga_bgm.afs` / `eventeng.afs` |
| `files/<name>.afs/@<name>` | replaces the entry of that name |
| `files/<name>.afs/<other name>` | appends an entry (stream id `0x8000 + index` in `oga_bgm.afs`, `0xA000 + index` in `eventeng.afs`) |
| `files/oga2.apf/<bank>/<slot>.pac` | replaces slot `<slot>` of a `.nxd` bank; slot = the current count appends |
| `files/oga2.apf/<bank>/+<name>.pac` | appends a slot |
| `files/oga2.apf` (a whole file) | replaces the whole archive (folder edits of earlier mods are then not applied) |

The five banks (slot size, slot count): `buff/adv_loot.nxd` (0xE800, 133), `buff/eventface.nxd` (0x1800, 137),
`buff/nex_pac_list.nxd` (0xA000, 515), `card/card_normal.nxd` (0x15000, 266), `treasure/gallery_n.nxd` (0x66800, 120).
A slot file must be an FSM_v1.2 pack no larger than the slot.

Fixtures (their payloads are written by `tools/mods-check.mjs` at test time, so no game bytes are committed):
`game-files/movie-swap` (`files/movie/oga2op.sfd`, the opening movie), `game-archive/archive-swap`
(`files/oga2.apf/MEMORYCARD/Memorycard_Eng.pac`), `game-afs/title-music` (`files/oga_bgm.afs/0189.adx`, the title
music), `game-bank/face-swap` (`files/oga2.apf/buff/eventface.nxd/3.pac`, a Grand Adventure speaker face).

Use the sound service (4.13) rather than raw AFS files for new music and effects: it encodes WAV files and gives the cue
a name.

### 3.2 `packs/`: entries inside a pack (`pack.toml`)

`packs/oga2.apf/<pack path>/pack.toml` edits the entries of one pack of `oga2.apf`;
`packs/oga2.apf/<bank>/<slot>/pack.toml` edits a bank slot. The same file format is the `edits` file of a content file
role (`{ from = ..., edits = "x.pack.toml" }`, 4.1). Each `[[entry]]` row:

| Key | Meaning |
| --- | --- |
| `name` or `index` | the entry (name matched without case; index = the place among the file nodes) |
| `op` | `add`, `replace`, `remove`, `patch`, `pictures` |
| `file` | `add` / `replace`: a file beside `pack.toml` |
| `type`, `keys` | `add`: the entry type and key words 1-4 (one of them is required); entry names at most 31 characters |
| `patch` | `patch`: a list of `{ offset, u8 \| u16 \| u32 \| bytes, repeat }` (big-endian; `bytes` a hex string or an array; `repeat` repeats the value) on the unpacked entry |
| `pictures` | `pictures`: a list of `{ image, file, format, palette, fit }` (below) |

A row with a problem is an error and skipped; the other rows apply. Unchanged entries keep their bytes; a rebuilt pack
is logged as `[dvd] oga2.apf: pack /<pack> rebuilt from the pack.toml of <ids>: ...`.

A byte patch (`runtime/tests/mods/game-pack/pack-logo/packs/oga2.apf/buff/top_main.pac/pack.toml`: the title logo's top
16 texel rows white):

```toml
[[entry]]
name = "logo.gmf"
op = "patch"
patch = [ { offset = 0x23020, bytes = "FFFF", repeat = 4096 } ]
```

A replaced entry (`runtime/tests/mods/support-add/support-add/content/supports/hotpearl/hotpearl.pack.toml`):

```toml
[[entry]]
name = "prl.spd"
op = "replace"
file = "hotpearl.spd"
```

**Pictures (`op = "pictures"`).** The runtime encodes PNGs into an entry that is a GX TPL when it composes the
archive, so a mod ships only its pictures. `image` is the index in the TPL (the count appends one); `file` a `.png`
beside the `pack.toml`; `format` one of `i4 i8 ia4 ia8 rgb565 rgb5a3 rgba8 c4 c8 c14x2 cmpr` (default the image's
own); `palette` `rgb5a3 rgb565 ia8` (default the image's own); `fit = true` scales the PNG to the image's size,
`fit = [w, h]` to that size; without `fit` the PNG's own size is written. Refused: an unreadable or interlaced PNG, an
entry that is no TPL, an image index past the count, a side over 1024 texels. Use `tools/tpl.mjs info | decode` to see
an entry's images, sizes and formats first. From
`runtime/tests/mods/tpl-pictures/tpl-pictures/packs/oga2.apf/battle/vs/eng_nam_1p.pac/pack.toml` (Nami's versus
picture and name):

```toml
[[entry]]
name = "nam_1p.tpl"
op = "pictures"
pictures = [ { image = 0, file = "vs.png" }, { image = 1, file = "name.png" } ]
```

The same fixture replaces `char_sel_nam.tpl` image 0 (`buff/char/char_sel_nam.pac`, the costume list picture),
`char_sel_cos_def.tpl` image 2 and `char02_nam.tpl`; `tpl-pause/tpl-pause` replaces two words of the battle pause menu
(`battle/pause/str_pause.pac_eng`, `eng_str_pausemenu.tpl` images 0 and 3, one at another size).

### 3.3 `patches/`: cells of `main.dol` tables

`patches/*.patch.toml` (read in file-name order) set cells of the game's tables by schema and column name. The runtime
writes them into guest RAM after the DOL is loaded and before the game runs; `main.dol` itself is never changed.

```toml
[[table]]
schema = "<schema>"
row = <n>               # or
key = "<string id>"     # a row of an id-keyed table
set = { <column> = <value>, ... }
```

| Schema | Rows | Columns |
| --- | --- | --- |
| `stage.music` | by `stage` id (`vanilla:fsm_a`, `<mod>:<name>`) | `track`: an `oga_bgm.afs` stream 0x8000-0x9FFF, `vanilla:<bgm name>`, or a music cue |
| `arena.ladder` | 100 places (row 0 = rank 1) | `character` (id), `costume` 0-4, `support`, `level` 1-100, `hp` `atk` `def` `spr` `spt` `itm` 0-20, `card_class` 0-5, `special` 0-6 |
| `character.start_stats` | by `character` id | `level` 1-100, `hp` `atk` `def` `spr` `spt` `itm` 0-20 |
| `character.start_exp` | by `character` id | `exp` (u32) |

A value is a number, `"vanilla:<name>"` or `"<mod>:<name>"` of an entry a mod that is on adds (hidden ones included);
a vanilla id given as a number works with a warning, an extended id as a number is refused (it differs between
installations). A bad row or cell is an error and skipped; the rest applies. `--mods-check` reports the planned values.

From `runtime/tests/mods/tables/table-a/patches/music.patch.toml`:

```toml
[[table]]
schema = "stage.music"
key = "vanilla:fsm_a"
set = { track = "vanilla:bgm_tours" }

[[table]]
schema = "arena.ladder"
row = 37
set = { character = "vanilla:krk", level = 60 }
```

`runtime/tests/mods/game-table-relocated/table-relocated/patches/relocated.patch.toml` sets
`character.start_stats` `key = "vanilla:luf"` `set = { level = 9 }`; `game-table-registry` sets rows of an added
fighter and stage. A fighter's `[stats]` and a stage's `music` (section 4) write these same tables.

### 3.4 `textures/`: texture replacements

`textures/` holds replacement textures with Dolphin's naming (`tex1_<w>x<h>_<hash>_<fmt>.png` or `.dds`), so packs made
for Dolphin work unchanged. They load whether or not `[video] texture_replacements` is on; a later mod wins, and the
user's own texture folder stays above every mod. Fixture: `game-textures/logo-paint`
(`textures/tex1_256x128_3bfcee483ef6be60_5.png`, the title logo, written by the check in solid magenta).

## 4. Content

### 4.1 Rules shared by every content kind

- **String ids.** Vanilla entries are `vanilla:<code>`; a mod's entries are `<mod>:<name>` (the folder or file stem,
  or `id`). Inside a mod's own files and scripts a bare `<name>` often means its own entry (said per kind).
- **Vanilla codes.** Characters: `luf zor nam uso snj cho smk syn bon crc nic bgy kro krk mhk arn enl ace orm wpo bib
  tsg kui zef` (0x00-0x17). Stages: `fsm_a fsm_b brt_a brt_b arp_a arp_b lgt_a lgt_b drm_a drm_b arb_a arb_b mrj_a mrj_b
  sky_a sky_b mxm_a mxm_b sfx_a sfx_b` (0x00-0x13, the selectable ones), `sp_sou sp_dnt sp_grk sp_det_a sp_det_b
  sp_shp_a sp_shp_b sp_twn_a sp_twn_b sp_mry_a sp_mry_b sp_mrf_a sp_mrf_b sp_rac` (0x14-0x21), `db0`-`db7`. Supports:
  `kjg jon ysk gen wbr pmn tng njn xzf drk gnf xtg rkl bbk ysp for rsu mmc one mdf ude thr mgw rcy kbj jng shm bch gin
  prl xmk thu hch kob jam abt syr gdt str csm kal xpl xck xma xmb zrc xpy xcs xpa xpb wip zma zmb zmc` (0x00-0x35).
  Costumes: `vanilla:<character>/<index>` (five for luf zor nam uso snj cho nic, two for the others). Statuses:
  `burning poison spin frozen oil bind strong_poison spin_model frozen_hold script_timer shock_mark confusion
  forced_combo status_10 overlay carried` (and read-only `dizzy`, `invincible`). Item effects: `sword shield shoes
  jewel stance level_1 level_2 level_3 speed free_support`. Items: `barrel beehive bomb box etp gaimon jewel kagari meat
  oil shield shoes sword toadstool treasure coin_00 coin_01 bat bblade denden goldi_env mdial capsule`. Hazards: `blast
  blast_2 oil_puddle bomb_blast bomb_blast_2 bee_swarm spore_cloud fire_patch hazard_1108 hazard_1109`. The lists are
  `runtime/src/mods/registries/*.toml`; music names (`vanilla:bgm_tours`, ...) are `runtime/src/mods/schemas/bgm.toml`.
- **Add or edit.** A file that gives an entry of its own adds it; `edit = "vanilla:<code>"` (or another mod's id)
  changes an existing entry instead. Fighters, stages and supports are added as `content/<kind>/<name>/<kind>.toml` and
  edited as a flat file `content/<kind>/<code>.toml`. Statuses, item effects, items and hazards are flat files that may
  hold several entries (`[[status]]` arrays, in file order).
- **Bases.** An added fighter, stage, support or item plays as its `base` (its table rows, quirk flags and behaviour),
  then applies its own keys. A key the content does not set keeps the base's value or file.
- **Hidden until visible.** Added fighters, stages and supports are hidden unless `visible = true`; hidden entries can
  still be played through scripts and the test entry.
- **File roles.** A content key that names a file takes a path in the mod (relative to the content file, never leaving
  the mod) or `{ from = "vanilla:<code>" | "<path>", edits = "<file>.pack.toml" }`: a copy of that pack with the
  `pack.toml` edits of 3.2 applied. The runtime serves roles under **canonical names** (fighters `x<id>`, stages
  `x<id>`, supports `s<id>`, lower-case hex), so a mod never overwrites a vanilla file. A role whose composition fails
  keeps the base's file with a report error.
- **Text.** `name`, `help` and `label` take `"@lang:<key>"` (the mod's `lang/en.toml`) or plain text.
- **Flags.** `[flags]` sets quirk flags of fighters and stages (the report's Registries > Flags lists every flag and its
  vanilla set). From `runtime/tests/mods/quirk-edit/quirk-edit/content/characters/luf.toml`:

  ```toml
  [character]
  edit = "vanilla:luf"

  [flags]
  flag_200 = true      # the eq quirk at 80093A14 (CharaParam::IsChara12Flag200): vanilla only 0xC
  third_super = false  # the tree at 80162E98 (CommandList::Draw): vanilla 0-5 and 10
  ```

- **Errors.** Every refused key, file or entry is a report error naming the mod, the file and the key; unknown keys
  are warnings. A refused entry gets no id.

### 4.2 Menus

**Hide entries** of the main menu and the Grand Battle menu with `content/remove.toml` (the save is never changed):

```toml
# runtime/tests/mods/game-hidden/hide-entries/content/remove.toml
menu_entries = ["top.card_collection", "grand_battle.training"]
```

Entry ids: `top.grand_adventure`, `top.grand_battle`, `top.treasure`, `top.card_collection`, `top.options`;
`grand_battle.versus`, `.arena`, `.tournament`, `.training`, `.records`, `.special_game`. The files of every mod that is
on are merged; a union that hides a whole list is refused and that list stays the game's. `characters`, `stages` and
`adventure_events` in `remove.toml` are warnings (not read; hide select cells with the list points instead).

**Reorder and hide from a script** with the list points `menu.top` and `menu.grand_battle`
(`runtime/tests/mods/scripts-menu/script-menu-order/scripts/main.luau`):

```lua
opga.hook.list("menu.top", function(ctx, list)
    list:move("top.options", { before = "top.treasure" })
    list:remove("top.card_collection")
end)
```

A script cannot bring back an entry `remove.toml` hid, and `list:add` on these two lists returns false (new menu
entries need mod screens, which are not built).

**Add a pause menu item**: `menu.pause` is the one list a script may add to (the worked example, section 1). The label
is a picture from `opga.text.label` (drawn from the game's pause-menu font, so only its letters:
`':ABCDEFGHIJKMNOPRSUVYabcdefghiklmnoprstuwy` and space) or a text. `on_select` runs on A. At most eight rows are drawn.

**The select screens**: `select.stages` and `select.characters` (section 5.5) remove or swap cells of the vanilla pages;
added stages and fighters appear on runtime pages (4.4, 4.5).

### 4.3 Grand Adventure

Grand Adventure content (event rows, dialogue, conditions, rewards, campaigns, the party select) is phase 7 of the
design and is **not built** (deferred by the user). What works today is data replacement: whole files and entries under
`files/` and `packs/` (3.1, 3.2), including the Grand Adventure banks: `buff/eventface.nxd` (speaker faces; fixture
`game-bank/face-swap` replaces slot 3, Luffy's face on the first page of a new adventure), `buff/nex_pac_list.nxd`
(dialogue packs) and `buff/adv_loot.nxd`. The `adventure.*` hook points exist only for the bundled mods (C++).

### 4.4 Stages

`content/stages/<name>/stage.toml` adds the stage `<mod>:<name>`:

| Key | Meaning |
| --- | --- |
| `base` | **required**: one of the 34 stages with a hook record (`vanilla:fsm_a` ... `vanilla:sp_rac`, ids 0-0x21; `db0`-`db7` are refused) |
| `save_fallback`, `visible`, `[flags]` | as in 4.1; `visible = true` puts it on a runtime page of the stage select and in RANDOM / VARIOUS |
| `name`, `help` | text ids (`@lang:...`); the runtime pages draw `name` (help stays blank) |
| `icon` | a PNG (fitted to 48 x 56) for the runtime page cell; else the base's icon |
| `name_picture` | a PNG of the name (up to 512 x 128); else the text service's picture of `name` |
| `music` | a stream id, `"vanilla:<bgm>"` or a music cue (`"<cue>"`, `"<mod>:<cue>"`) |
| `files.main` / `files.sound` / `files.preview` | slot 0 pack (`stage/x<id>_0.pac`), the sound bank (`stage/x<id>_9.pac`), the select preview (`buff/stage/x<id>.pac`); a file role (4.1) |
| `[stage.spawn_points] points` | up to 10 `{ pos = [x, y, z], yaw, groups = [0-5] }` (stored for enemy groups; not yet read) |

A reskin (`runtime/tests/mods/stage-reskin/stage-reskin/content/stages/docks/stage.toml`; `floor.pack.toml` beside it
paints the floor textures, `lang/en.toml` has `[stage] docks = "Magenta Docks"`):

```toml
[stage]
base = "vanilla:arb_a"
name = "@lang:stage.docks"
help = "@lang:stage.docks_help"
icon = "icon.png"
music = "vanilla:bgm_tours"
files.main = { from = "vanilla:arb_a", edits = "floor.pack.toml" }
files.sound = { from = "vanilla:arb_a" }
files.preview = { from = "vanilla:arb_a" }

[stage.spawn_points]
points = [
    { pos = [0.0, 0.0, -3.0], yaw = 1.57, groups = [0, 1, 2, 3, 4, 5] },
    { pos = [2.0, 0.0, 3.0], yaw = -1.57, groups = [1] },
]
```

A visible stage on the runtime page (`runtime/tests/mods/stage-pages/stage-pages/content/stages/dock/stage.toml`):

```toml
[stage]
base = "vanilla:fsm_a"
visible = true
name = "@lang:stage.dock"
help = "@lang:stage.dock_help"
icon = "icon.png"
name_picture = "name.png"
```

On the stage select **L / R** switch between the vanilla page and pages of 20 visible mod stages. A visible stage
starts with its base's default state, so one based on `fsm_b` starts locked.

**Stage logic** is its base's hook record; a script replaces any of the 18 slots with
`opga.hook.provide("stage.<slot>", "<mod>:<name>", fn)` (vanilla stages too: `"vanilla:fsm_a"`), `vanilla()` calling
the base's function. Script slots: `stage.load`, `stage.init`, `stage.handle_event`, `stage.exit`, `stage.update`,
`stage.draw`, `stage.ground_query`, `stage.line_query`, `stage.attack_contact`, `stage.body_contact`, `stage.push`,
`stage.fighter_late`, `stage.over_floor`, `stage.slot16`, `stage.material_at` (fields in 5.5). `load`, `init` and
`exit` must call `vanilla()`. Also keyed by stage: `stage.light_color` (return `{ r, g, b, a }`) and
`stage.damage_ignore` (return a boolean). Fixtures: `stage-script`, `stage-hazard` (push, ground query, over floor),
`stage-collision`.

**Gimmicks** give object types of the stage pack script callbacks: `content/stages/<name>/gimmicks.toml` (or
`content/gimmicks/*.toml` with `stages = [...]`) declares `[[gimmick]] name`, `type`; the key is `"<mod>:<name>"` and
`gimmick.init` / `gimmick.exit` / `gimmick.update` / `gimmick.draw` are its providers (they replace the stage's own
callbacks of that type). From `runtime/tests/mods/stage-gimmick-new/stage-gimmick-new/content/stages/yard/gimmicks.toml`:

```toml
[[gimmick]]
name = "beacon"
type = 0xF80
```

A **new object type** takes an id from 0xF80-0xFFF: the stage's `.obj_typ` needs a type record for it and its
`.obj_reg` an object record, both written with `tools/objreg.mjs` and shipped as `op = "replace"` rows of the stage's
`files.main` edits (the same fixture's `setup.pack.toml`). Objects are created at stage load; spawning one from a script
is not built.

**Collision**: `tools/hsdc.mjs --build` writes a `_hit.hsd` from an OBJ mesh; ship it as a `replace` row of
`files.main` (fixture `stage-collision`).

**Pools and Training**: `stage.random_pool` (a list; `list:add("<mod>:<name>", 0)` adds any stage with a hook record,
hidden ones included) decides what RANDOM and VARIOUS draw (`runtime/tests/mods/stage-random/stage-random`);
`training.stage` (a filter; return a stage name of the mod, a string id or an id) moves Training
(`runtime/tests/mods/stage-training/stage-training/scripts/main.luau`):

```lua
opga.hook.filter("training.stage", function(ctx, stage)
    return "arena"
end)
```

### 4.5 Characters

`content/characters/<name>/character.toml` adds the fighter `<mod>:<name>`. Its files are served under the canonical
code `x<id>` (`chara/x20_1p_a.pac`, `battle/pause/cmd_x20.pac_eng`, `battle/vs/eng_x20_1p.pac`,
`buff/char/char_sel_x20.pac`, ...); every file it does not give is its base's bytes under that name.

| Key | Meaning |
| --- | --- |
| `[character] base` | optional; a fighter with a base is that fighter under a new id (rows, quirk flags, special functions, AI and voice cases). Without a base, Luffy's body rows are the template and the fighter must give `[files] a`, `b`, `c` and at least one costume |
| `save_fallback`, `visible`, `[flags]` | 4.1; `visible = true` puts it on a runtime page of the character select |
| `name` | a text id; drawn on the runtime page when there is no `name` picture |
| `code` | an authoring name shown in the report; never written |
| `supports` | its own supports (at most 6), any entries of the support registry |
| `[stats]` | `level`, `hp`, `atk`, `def`, `spr`, `spt`, `itm`, `exp`: its Grand Adventure start stats (`character.start_stats` / `start_exp`) |
| `[unlock] default` | `"open"`, `"locked"` or `"hidden"`: its default state in a new record |
| `[files] a` / `b` / `c` / `d` | costume 0's battle packs (`chara/x<id>_1p_a.pac` ...); file roles (4.1) |
| `[files] stage_flag` | a PNG (fitted to 256 x 256) or TPL: its WANTED poster on stage 0x12 (`sfx_a`) |
| `[files.menu] select_portrait`, `menu_portrait`, `vs`, `command_chart`, `secret_model` | menu and versus files; file roles |
| `[files.menu] face`, `name` | PNGs for the runtime page: the face (fitted to 40 x 47) and the name plate |
| `[voices]` | its voice set (below) |

`new_skill`, `party_portrait`, `unlock_notice` and `[unlock] condition` are kept with a note (Grand Adventure, not
built).

A fighter on its own files (`runtime/tests/mods/chara-files/chara-files/content/characters/red/character.toml`;
`red.pack.toml` paints the body textures, `red_b.pac` is a whole pack):

```toml
[character]
base = "vanilla:luf"
save_fallback = "vanilla:luf"
name = "@lang:char.red"
code = "red"
supports = ["vanilla:kjg", "vanilla:jon"]

[files]
a = { from = "vanilla:luf", edits = "red.pack.toml" }
b = "red_b.pac"
c = { from = "vanilla:luf" }

[stats]
level = 7
hp = 3
atk = 4
exp = 1234

[unlock]
default = "locked"
```

A fighter without a base (`.../chara-files/content/characters/tmpl/character.toml`, with its one costume in
`tmpl/costumes/default.toml`: `[costume] character = "chara-files:tmpl"`):

```toml
[character]
name = "@lang:char.tmpl"

[files]
a = { from = "vanilla:zor" }
b = { from = "vanilla:zor" }
c = { from = "vanilla:zor" }
```

A visible fighter with its own face and name picture
(`runtime/tests/mods/chara-pages/chara-pages/content/characters/one/character.toml`):

```toml
[character]
base = "vanilla:zor"
save_fallback = "vanilla:zor"
visible = true

[files.menu]
face = "menu/face.png"
name = "menu/name.png"
```

On the character select **Z** switches between the vanilla page and pages of 24 visible mod fighters (locked ones
darkened, hidden ones "?").

**A new body model.** `tools/gmf-compose.mjs` builds a fighter body `.gmf` from a skinned FBX in place of a base
fighter's body, so the base's animations drive it. Ship the written `.gmf` as a `replace` row in the edits file of
`[files] a` (the row form of `hotpearl.pack.toml` in 3.2, with `name = "<base>_1p.gmf"`). The body textures can also be
repainted in place with byte patches (`red.pack.toml`) or pictures rows.

**Moveset data.** `tools/chara-status.mjs` writes a fighter's `_status.bin` (entry type 0x28 of its `a` pack) as
`status.toml` and back; ship the `.bin` as a `replace` row of `[files] a`. There is no compiler for moves, hits or
hurt boxes yet.

**Voice sets.** `[voices]` maps voice slots to sound cues of `content/sounds` (kind `voice`) or to sound ids (numbers).
Keys: `intro`, `win` (or `[voices.intro]` / `[voices.win]` tables of lines per opponent code, `any` for the rest) and
the in-battle slots `hurt`, `hurt_0a`, `hurt_0d`, `ringout`, `ringout_water`, `ko`, `hurt_10`, `attack`, `dash`,
`grab`, `item_release`, `item_effect_0b`, `item_effect_0c`, `item_effect_12`, `blown_away`, `jump`, `idle`,
`item_use`, `support`, `support_ride`, `slot15`, `slot21`-`slot23`. `continue` is not played (a warning). From
`runtime/tests/mods/voice-set/voice-set/content/characters/v/character.toml` (cues in `content/sounds/voices.toml`):

```toml
[character]
base = "vanilla:luf"
save_fallback = "vanilla:luf"

[voices]
intro = "intro"
win = "win"
attack = "attack"
jump = "attack"
hurt = "hurt"
hurt_0a = "hurt"
```

The `fighter.voice` provider (keyed by fighter) answers before the voice set.

**Command Chart.** The chart names of fighter `<name>` come from `lang/` keys `chart.<name>.0` to `.24` (drawn in the
pause font: only its letters, else that name stays the file's with a warning), or from a shipped file
(`[files.menu] command_chart`); without either the base's chart shows. From
`runtime/tests/mods/chart-own/chart-own/lang/en.toml` (shortened):

```toml
[chart.own]
0 = "Own Jab"
1 = "Own Hook"
19 = "Magenta Storm"
```

**AI.** The CPU's decisions are script providers keyed by fighter (`ai.select_mode`, `ai.choose_command`,
`ai.choose_target`; an extended fighter takes its own provider, else its base's), with `ai.tick` and `ai.level`
(`runtime/tests/mods/ai-script/ai-script/scripts/main.luau`):

```lua
opga.hook.provide("ai.choose_command", "vanilla:luf", function(ctx, vanilla)
    return { attack = 1, step = 0xB }
end)
```

`ai.choose_command` answers one of the game's 21 `{ attack, step }` pairs or `{ attack = -1 }`; an answer the game
cannot play is refused and the game's pick runs. `ai.select_mode` answers a mode 0-10.

**Special slots.** `fighter.special.init` / `update` / `release` (keyed by fighter) replace the CharaSpecial functions
a fighter has from its base (Usopp, Crocodile and Mihawk have them); `vanilla()` runs the base's
(`runtime/tests/mods/chara-special/chara-special`).

### 4.6 Costumes

A costume is its own content for any fighter, vanilla or added: `content/costumes/<id>.toml`, or
`content/characters/<name>/costumes/<id>.toml` (the fighter defaults to `<mod>:<name>`).

| Key | Meaning |
| --- | --- |
| `[costume] id` | optional, default the file stem; the string id is `<mod>:<id>` |
| `character` | the fighter: `vanilla:<code>`, `<mod>:<name>` or a bare name of this mod |
| `base` | a vanilla costume whose model, part record, head offset, pictures and logic are the defaults (default costume 0) |
| `save_fallback` | a vanilla costume of the fighter (or its base) that vanilla data gets in its place |
| `label` | `@lang:<key>` or text |
| `order` | `"first"`, `"last"` (default), `"after:<costume>"`, `"before:<costume>"` |
| `[files]` | roles `pack_a`, `pack_b`, `pack_d`, `select_picture`, `vs_picture`, `secret_model`, `label_picture` (a PNG: the list label, at most 104 px wide; white or grey on transparency, the game tints it) |
| `[model]` | `default_hide`, `hide`, `show` (u32 part masks), `parts` (at most 32 node names), `head_offset_y` |
| `[unlock] condition` | `"owned"` (default) or `"locked"` (until `opga.costume.unlock`) |
| `[costume] edit = "vanilla:<code>/<i>"` | change a vanilla costume: `label`, `[model]` and `[files]` only |

From `runtime/tests/mods/costume-add/costume-add/content/costumes/sun-vest.toml` (served as `chara/luf_7p_a.pac`):

```toml
[costume]
character = "vanilla:luf"
label = "Sun Vest"

[files]
pack_a = { from = "vanilla:luf/0", edits = "sunvest.pack.toml" }

[model]
default_hide = 0x18
head_offset_y = 0.5
```

With a select picture and a label picture (`runtime/tests/mods/costume-picker/costume-pick/content/costumes/green.toml`):

```toml
[costume]
character = "vanilla:luf"
base = "vanilla:luf/2"
label = "Green"

[files]
select_picture = "pictures/green.png"
label_picture = "pictures/green-label.png"
```

An edit (`runtime/tests/mods/costume-add/costume-more/content/costumes/luf-coat.toml`):

```toml
[costume]
edit = "vanilla:luf/1"
label = "Coat"

[model]
default_hide = 0x10
```

The character select lists every owned costume of a fighter in a scrolling window of five rows; Y's random pick and the
Tournament roll draw from the same list. Owned state of an added costume is kept in the mod save store by string id.
Script points: `costume.list`, `costume.owned`, `costume.label`, `costume.logic`, and `opga.costume`.

### 4.7 Supports

`content/supports/<name>/support.toml` adds a support (0x40-0x7F) served as `support/s<id>.pac`:

| Key | Meaning |
| --- | --- |
| `[support] base` | **required**: a vanilla support (`vanilla:kjg`, which has two bodies, is refused) |
| `code` | an authoring name; never written |
| `files` | the pack: a whole pack of the mod, or `{ from = "vanilla:<code>", edits = "<file>.pack.toml" }`; left out: a copy of the base's |
| `visible` | `true`: offered on a runtime list of the character select's All Support list (Z steps the lists) |
| `icon` | a PNG: its name picture on that list and on the Command Chart's support row |
| `[unlock] default` | `"open"`, `"locked"` or `"hidden"` |

The support plays as its base with its own `.spd` (its behaviour file, pack entry type 0x28). There is no runtime
compiler: write the `.spd` with `tools/spd.mjs --from-toml` and ship it in the pack. From
`runtime/tests/mods/support-add/support-add/content/supports/hotpearl/`:

```toml
# support.toml
[support]
base = "vanilla:prl"
code = "hotpearl"
files = { from = "vanilla:prl", edits = "hotpearl.pack.toml" }
visible = true
icon = "icon.png"

[unlock]
default = "open"
```

```toml
# hotpearl.spd.toml, the source of hotpearl.spd: node tools/spd.mjs --from-toml hotpearl.spd.toml hotpearl.spd
[spd]
from = "vanilla:prl"

[[attack]]
row = 0
hit_type = 3
```

`hotpearl.pack.toml` is the `replace` row of 3.2. A fighter's `supports` may name added supports.

### 4.8 Status effects

`content/statuses/*.toml`, one `[status]` or several `[[status]]` per file (ids follow file order):

| Key | Meaning |
| --- | --- |
| `id` / `edit` | add `<mod>:<id>` (default the file stem) / change an entry (`vanilla:burning`, `<mod>:<name>`); not both |
| `hidden` | an edit only: the status is off (its hit type stops applying it) |
| `duration` | frames, 0 = no limit; **required** for an added status |
| `scaled_by_stat` | multiply the duration by the defender's ITM factor |
| `hit_type` | an added status only: one of the free vanilla hit types 4, 5, 0xB; default its own id |
| `tick` | `{ percent, interval, can_ko }`: damage as % of max HP every `interval` frames |
| `blocks` | statuses that cannot be set while it is on |
| `ends_on` | statuses whose set ends it; `"water"` |
| `group` | an exclusive set |
| `speed` | a move speed factor |
| `input` | `{ rotate = true, shuffle = true }`: the stick turned / the face buttons shuffled |
| `contact` | passed on by a melee hit, as burning |
| `cleansed` | cleared by the cleanse |
| `ai` | `{ mirror, mirror_22c }`: bits set on the fighter while it is on (the CPU reads them) |
| `look`, `sound` | 4.12 |

Moves, items and supports apply an added status through its hit type. From
`runtime/tests/mods/status-add/status-add/content/statuses/statuses.toml`:

```toml
[[status]]
id = "soaked"
duration = 300
tick = { percent = 1.0, interval = 30 }
blocks = ["vanilla:burning"]

[[status]]
id = "venom"
duration = 240
scaled_by_stat = true
tick = { percent = 2.0, interval = 20, can_ko = true }

[[status]]
id = "slow"
duration = 600
speed = 0.5
```

An edit (`runtime/tests/mods/status-edit/status-edit/content/statuses/burning.toml`):

```toml
[status]
edit = "vanilla:burning"
duration = 600
tick = { percent = 1.0, interval = 20 }
```

Behaviour keys (`runtime/tests/mods/status-behaviour/status-behaviour/content/statuses/behaviour.toml`):

```toml
[[status]]
id = "spark"
duration = 300
contact = true
ends_on = ["water"]
cleansed = true
```

### 4.9 Item effects

`content/item_effects/*.toml`, `[item_effect]` or `[[item_effect]]`: `id` / `edit`, `duration` (frames; default the
game's 900), `acts_as` (vanilla slots the game's checks answer as on while it is on), `mirror` (bits set on the fighter;
0x80 and 0x800 are refused), `group = "item"` (the exclusive group of sword, shield, shoes, jewel and free_support),
`speed`, `look`, `sound`. From `runtime/tests/mods/effect-add/effect-add/content/item_effects/effects.toml`:

```toml
[[item_effect]]
id = "haste"
duration = 600
acts_as = ["vanilla:shoes"]
mirror = 4

[[item_effect]]
id = "edge"
duration = 600
acts_as = ["vanilla:sword"]
mirror = 1
group = "item"
```

### 4.10 Items and hazards

`content/items/*.toml` and `content/hazards/*.toml`, `[item]` / `[[item]]` (`[hazard]` / `[[hazard]]`):

| Key | Meaning |
| --- | --- |
| `id` / `edit` | add / change (`hidden = true` in an edit drops it from the appear lists) |
| `category` | `container`, `touch`, `coin`, `carried`; a hazard `hazard` (default: the base's) |
| `base` | a vanilla item or hazard whose record, rows and behaviour in every type test it takes (default by category: box, meat, coin_00, bat; fire_patch) |
| `model` | a `.gmf` in the mod or `"vanilla:<item>"` (composed into the stage packs) |
| `motion` | a `.gaf` in the mod (default the base's) |
| `attacks` | `[{ set, damage, type, status, reaction }]`; `status` is a status string id (its hit type) |
| `touch` | `{ heal, gauge, item_effect, status, support, coins }` |
| `ai` | `{ kind, flags }`: how the CPU treats it |
| `appear` | `[{ list = "A" \| "B" \| "C", stages = "all", weight }]` (4.11) |
| `look` | 4.12 |

From `runtime/tests/mods/item-add/item-add/content/items/items.toml` (the statuses are `status-add`'s):

```toml
[[item]]
id = "crate"
category = "container"
base = "vanilla:box"
model = "vanilla:box"

[[item]]
id = "tonic"
category = "touch"
base = "vanilla:meat"
touch = { heal = 0.2, status = "status-add:soaked" }

[[item]]
id = "firepot"
category = "carried"
base = "vanilla:kagari"
model = "models/firepot.gmf"
attacks = [{ set = 0, damage = 120, status = "status-add:venom" }]
```

No fixture adds a hazard; a hazard takes the same keys with `category = "hazard"` and a hazard `base`. `use`, `life`,
`uses` and `contents` are kept and listed but read by nothing yet. Behaviour beyond the data is scripted with the
`item.*` points (`runtime/tests/mods/item-script/item-script`).

### 4.11 Appear lists (what the stages drop)

Each stage's appear table has entries; entries 0 and 1 hold list A (what the spawner drops, 4 slots), B (barrel and box
contents, 8) and C (chest contents, 8). An item's `appear` rows add it to entries 0 and 1; `content/items/appear.toml`
removes vanilla types and picks the entry Training uses. From `runtime/tests/mods/item-appear/item-appear/`:

```toml
# content/items/appear_rows.toml
[[item]]
edit = "item-add:crate"
appear = [{ list = "A", stages = "all", weight = 1.0 }]

[[item]]
edit = "item-add:tonic"
appear = [{ list = "B", weight = 1.0 }]
```

```toml
# content/items/appear.toml (shortened)
[[remove]]
item = "vanilla:box"
list = "A"

[[remove]]
item = "vanilla:toadstool"

[training]
items = "entry0"
```

`[[remove]]` takes `item`, an optional `list` and `stages`; `[training] items` is `"entry0"`, `"entry1"` or
`"entry2"`. A full list refuses an add with a report line. Script points: `item.appear`, `item.drop_level`,
`item.odds_blend`, `item.spawning`, `item.spawned`, `item.contents`, `item.can_spawn`, and the actions
`opga.item.spawn` / `opga.item.spawn_hazard`.

### 4.12 Looks and HUD icons

A status or item effect may carry `look` and `sound` (`runtime/tests/mods/status-look/status-look/content/statuses/look.toml`):

```toml
[[status]]
id = "glow"
duration = 600
look = { tint = { colour = [80, 140, 255], fade = 30, priority = "order" }, particles = [{ bank = 100, index = 0x19, part = 0x10 }], model = "vanilla:com_e_ice", model_parts = [0x10, 0x11] }
sound = { start = "glint" }

[[status]]
id = "shell"
duration = 300
look = { model = "models/shell.gmf", model_parts = [0x12] }
sound = { end = "glint" }
```

- `tint`: `colour` RGB, `fade` frames, `priority` `"none"`, `"order"` (default), `"burning"`, `"burst"`, `"flash"`
  (how it competes with the game's own tints).
- `particles`: `{ bank, index, part }` on the game's effect banks (0x66 is the fighter's own bank); mod particle files
  are not built.
- `model`: `"vanilla:<common model>"` or a `.gmf` of the mod (up to five mod models, the free common numbers), on
  `model_parts`.
- `sound`: `start` / `end` cues of the mod (4.13).
- `icon`: a PNG drawn by the runtime's HUD row under the skill gauges (the game draws no status icons). An edit may give
  only the icon (`runtime/tests/mods/hud-icons/hud-icons/content/statuses/icons.toml`):

  ```toml
  [[status]]
  edit = "status-add:soaked"
  look = { icon = "icons/drop.png" }

  [[status]]
  edit = "vanilla:poison"
  look = { icon = "icons/poison.png" }
  ```

### 4.13 Sounds

`content/sounds/*.toml` defines cues (`[[cue]]`):

| Key | Meaning |
| --- | --- |
| `id` | `[a-z0-9_.-]+`; the cue is `<mod>:<id>` |
| `kind` | `music` (stereo, appended to `oga_bgm.afs`), `effect` or `voice` (mono, `eventeng.afs`) |
| `file` | a WAV beside the `.toml`: 16-bit PCM, mono or stereo, 1,000-384,000 Hz (resampled to 48,000 Hz and encoded to ADX once, cached) |
| `stream` | instead of `file`: a disc stream 0x8000-0xBFFF or `"vanilla:<bgm name>"` |
| `game_sound` | instead of `file`: a MusyX sound id below 0x4000 (plays only while its group is loaded) |
| `volume` | file cues: gain 0.0-4.0 (default 1.0) |
| `loop`, `loop_start`, `loop_end` | file cues: loop (seconds) |

From `runtime/tests/mods/sound-script/sound-script/content/sounds/sounds.toml`:

```toml
[[cue]]
id = "chime"
kind = "effect"
file = "chime.wav"
volume = 0.9

[[cue]]
id = "theme"
kind = "music"
file = "theme.wav"
loop = true

[[cue]]
id = "tours"
kind = "music"
stream = "vanilla:bgm_tours"
```

A cue name is the mod's own `<id>`, another mod's `<mod>:<id>` or `vanilla:<name>`. Cues are used by stage `music`,
`stage.music` and `[table] track` values, voice sets, looks and `opga.sound.play`. There is no way to stop a sound;
FLAC and OGG are not read.

### 4.14 Text (`lang/`)

`lang/en.toml` holds the mod's strings: flat keys, or tables whose keys join with `.` (`[stage] docks = "..."` is
`stage.docks`). Content refers to them as `"@lang:<key>"`; scripts use `opga.text.get(key)`. English is the only
language read. Strings drawn as pictures (pause items, Command Chart names, stage names on the runtime page) use the
game's pause-menu font, which has only the letters listed in 4.2. From
`runtime/tests/mods/stage-reskin/stage-reskin/lang/en.toml`:

```toml
[stage]
docks = "Magenta Docks"
docks_help = "Alabasta A, repainted."
```

### 4.15 Options (`options.toml`)

`[[option]]` rows: `key` (`[A-Za-z0-9_-]`, at most 64), `type` `bool` / `int` (`min`, `max` required, `step` default 1) /
`choice` (`choices`: strings or `{ value, label }`) / `string` (`max_length`, default 256), `label` (default the key),
`description` (or `help`), `default`. The Mods page draws them; values live in `Config.toml` `[mods.<id>]` and apply at
once; scripts read them with `opga.options.get(key)`. A bad row is dropped with a warning; a stored value that does not
fit falls back to the default. From `runtime/tests/mods/options/opts-mod/options.toml`:

```toml
[[option]]
key = "fast"
type = "bool"
label = "Fast menus"
description = "Skips the menu fades."
default = false

[[option]]
key = "level"
type = "int"
label = "Level"
min = 1
max = 9
step = 2
default = 3

[[option]]
key = "mode"
type = "choice"
label = "Mode"
help = "How hard the mod plays."
choices = [{ value = "easy", label = "Easy" }, { value = "hard", label = "Hard" }, "custom"]
default = "easy"
```

## 5. Luau scripts

### 5.1 Turning scripts on; the sandbox

`[scripts] entry = "scripts/main.luau"` with `[capabilities] scripts = true` gives the mod its own Luau 0.751 VM
(interpreter). The entry chunk runs once at boot, before the game; **subscriptions can only be made while it runs**.

- Libraries: base, coroutine, table, string, math, utf8, bit32; `os` has only `clock`, `debug` only `traceback`. There
  is no `io`, `loadstring`, `getfenv`, `setfenv`, `buffer` or `vector`. Every module is compiled from source.
- `require("util")` loads `scripts/util.luau`; `./` and `../` are relative to the requiring module; a name that leaves
  `scripts/` is refused. A module runs once and is cached
  (`runtime/tests/mods/scripts-good/script-good/scripts/main.luau`: `require("util")`, `require("./lib/helper")`).
- `print(...)` writes `[mod:<id>] ...` to the log.
- Time budget: the entry chunk 2,000 ms, one call 100 ms, all calls of one frame 250 ms (`vanilla()` does not count).
- Calls that read the game (`opga.mem`, `opga.status`, `opga.item`, `opga.sound.play`) are not available at top
  level: no game exists while loading.
- **The first error stops the mod's scripts**: its handlers pass through from then on (a filter keeps its input, a veto
  allows, a provider runs `vanilla()`), the log says `[scripts] <id>: scripts stopped: <message>` with a traceback, the
  report and the Mods page show it, and `--mods-check` exits 1. The mod's files, tables and textures stay.

### 5.2 Capabilities

| Capability | Gives |
| --- | --- |
| `scripts` | the VM at all |
| `memory_raw` | `opga.mem` (raw guest memory; unstable across runtime versions) |
| `save` | `opga.save` |
| `status` | `opga.status.set`, `clear`, `effect_set`, `effect_clear` |
| `item` | `opga.item.release`, `spawn`, `spawn_hazard` |
| `input_host`, `settings_write`, `card_errors` | parse, but have no API yet |

An undeclared capability stops the scripts at the call (`runtime/tests/mods/scripts-capability/*`:
`capability memory_raw not declared`).

### 5.3 Subscribing: hook kinds

| Call | Kind | Handler |
| --- | --- | --- |
| `opga.hook.event(point, fn)` | event | `fn(ctx)`; return nothing |
| `opga.hook.filter(point, fn, { priority = n })` | filter | `fn(ctx, value)` returns the new value (return `value` to keep it) |
| `opga.hook.filter(point, { before = f, after = g })` | phased filter | `f(ctx)` before the game's code, `g(ctx)` after; change the writable fields of `ctx` (a plain `fn` is `before`) |
| `opga.hook.veto(point, fn)` | veto | `fn(ctx)` returns `true` to allow, `false` to deny |
| `opga.hook.provide(point, key, fn, { override = true })` | provider | `fn(ctx, vanilla)`; `vanilla()` runs the game's (or the next) answer and returns it; return the answer |
| `opga.hook.list(point, fn)` | list | `fn(ctx, list)`; `list:ids()`, `list:contains(id)`, `list:remove(id)`, `list:move(id, "start" \| "end" \| { before = id } \| { after = id })`, `list:add(id, value)` |

`ctx` is valid only during the call. Reading a field gives its value; writing a writable field is type- and
range-checked; writing another field is an error. A provider key is a string id (`"vanilla:luf"`, `"<mod>:<name>"`);
each key has one provider, and a second claim needs `override = true`. `opga.api.has(name)` tells whether a point is
bound for scripts.

A phased filter (`runtime/tests/mods/battle-script/battle-script/scripts/main.luau`):

```lua
opga.hook.filter("battle.damage", function(ctx)
    if ctx.player ~= 0 or ctx.amount >= 0 then return end
    ctx.amount = -((-ctx.amount) // 2)
end)

opga.hook.filter("ai.level", function(ctx, level)
    return 3
end)
```

A veto and a provider (`runtime/tests/mods/status-script/status-script/scripts/main.luau`, capability `status`):

```lua
opga.hook.veto("status.applying", function(ctx)
    if ctx.player == 0 and ctx.status_id == "vanilla:burning" then return false end
    return true
end)

opga.hook.provide("status.tick", "vanilla:poison", function(ctx, vanilla)
    if ctx.elapsed % 60 ~= 0 then return 0 end
    return 10   -- heal 10 HP every 60 frames instead of the game's damage
end)
```

### 5.4 The `opga` API

| Call | Notes |
| --- | --- |
| `opga.log.info / warn / error / debug(text)` | `[mod:<id>] ...`; at most 60 lines a second; `debug` only with `OPGA_SCRIPTS_DEBUG=1` |
| `opga.api.has(name)`, `opga.api.version` (`"1.0"`), `.major`, `.minor` | bound points and services |
| `opga.hook.*` | 5.3 |
| `opga.options.get(key)` | the mod's option (boolean, number or string; nil for an unknown key); works at top level |
| `opga.text.get(key)`, `opga.text.label(key_or_text)`, `opga.text.language` | a string of `lang/`; a picture handle for menus (only the pause font's letters) |
| `opga.sound.play(cue)`, `opga.sound.cue(cue)` | play is queued to the next frame and returns a handle (`.state` `queued` / `playing` / `busy` / `failed`, `.slot`, `.why`); cue describes a cue |
| `opga.actions.ping(tag)` | a probe of the action queue (logs when it ran) |
| `opga.save.get(key)`, `set(key, value)`, `keys()` | `save`: the mod's values, kept with the next card save in `USA/ModSaves`; booleans, numbers, strings up to 4096 bytes; keys 1-64 of `A-Z a-z 0-9 _ . -` |
| `opga.mem.read8/16/32(addr)`, `write8/16/32(addr, v)` | `memory_raw`: mapped guest memory only |
| `opga.costume.list(fighter)`, `get(costume)`, `owned(costume)`, `label(costume)`, `unlock(costume)` | the costume registry; `unlock` runs at the next frame |
| `opga.status.get(player, status)` | `{ id, name, active, duration, elapsed, order }` or nil; `player` 0 or 1 |
| `opga.status.set(player, status[, frames])`, `clear(player, status)` | `status`: through the game's calls and every status point |
| `opga.status.effect_get(player, effect)` | `{ id, name, active, frames }` or nil |
| `opga.status.effect_set(player, effect[, frames])`, `effect_clear(player, effect)` | `status` |
| `opga.item.get(object)`, `opga.item.held(player)` | `{ object, type, id, category, base, added, x, y, z }`; the object a fighter holds |
| `opga.item.release(player, mode)` | `item`: release what the fighter holds (mode 0-6) |
| `opga.item.spawn(type, x, y, z[, yaw])`, `opga.item.spawn_hazard(type, x, y, z)` | `item`: create an item / hazard object; returns its address or nil |

Statuses, effects, items and costumes take numbers or string ids; a bare name is the script's own mod's entry. The
other namespaces of the design (`registry`, `battle`, `fighter`, `ai`, `stage`, `menu`, `input`, `card`, `record`,
`settings`, `ui`, `scene`, `adventure`) are not built.

### 5.5 Hook points by name

Fields marked `*` are writable. `player` is 0 or 1. String ids are `vanilla:<code>` / `<mod>:<name>`.

**Scenes and frames**

| Point | Kind | Fields, result |
| --- | --- | --- |
| `frame` | event | `number` (frames since start, once per game loop pass) |
| `scene.change` | event | `from`, `to` (records `{ type, sub, arg }`; `from` nil at the first), `branch`, `result`, `data` |
| `scene.result` | phased | `from`, `branch`, `result*`, `data` |

**Menus and selects**

| Point | Kind | Fields, result |
| --- | --- | --- |
| `menu.top`, `menu.grand_battle` | list | entry ids of 4.2; remove and move only |
| `menu.top.mode` | event | `mode` |
| `menu.pause` | list | `mode`; `list:add(id, { label = picture or text, on_select = fn })`; the game's items are `item.<type>` and `cheats-menu.cheats` |
| `select.stages` | list | the 20 stage cells (`vanilla:<code>`); remove leaves the cell empty, move swaps; add refused |
| `select.characters` | list | the 24 fighter cells; as above |

**Battle, AI, music**

| Point | Kind | Fields, result |
| --- | --- | --- |
| `battle.start` | event | `type`, `stage`, `adventure`, `wins_needed`, `p1` / `p2` (`{ character, support, costume, cpu }`) |
| `battle.round_start` | event | `round`, `p1_wins`, `p2_wins` |
| `battle.ko` | event | `round`, `winner` |
| `battle.end` | event | `reason` (`main_menu`, `fighter_select`, `forfeit`, `finished`), `round`, `p1_wins`, `p2_wins` |
| `battle.damage` | phased | `player`, `max_hp`, `hp_taken`, `amount*` (negative = damage) |
| `battle.clock` | phased | `clock*` |
| `battle.tick` | event | `remaining`, `elapsed` |
| `ai.level` | filter | `player`; value the CPU level 0-3 |
| `ai.tick` | event | `player`, `fighter`, `fighter_id`, `mode`, ... |
| `ai.select_mode` | provider (fighter) | `requested`, ...; answer 0-10 |
| `ai.choose_command` | provider (fighter) | `chase`, `arg`, `opponent`, ...; answer `{ attack, step }` |
| `ai.choose_target` | provider (fighter) | `plan`, ...; answer a plan number |
| `stage.music` | filter | `type`, `stage`; value an `oga_bgm.afs` stream 0x8000-0x9FFF or a music cue id |

**Stages** (providers keyed by stage string id unless noted)

| Point | Kind | Fields, result |
| --- | --- | --- |
| `stage.load` / `init` / `exit` | provider | `stage`, `id`, `stage_man` (+ `work` for load); must call `vanilla()` |
| `stage.handle_event` | provider | + `event` |
| `stage.update`, `stage.draw` | provider | + `frame` |
| `stage.ground_query` | provider | + `x`, `y`, `z`, `kind*`, `material*`; answer the floor y |
| `stage.line_query` | provider | + `x y z dx dy dz`, `hit_x* hit_y* hit_z*`, `material*`; answer 0 / 1 |
| `stage.attack_contact` | provider | + `node`, `body`, `part`, `attack`, `previous`, `player` |
| `stage.body_contact` | provider | + `node`, `body`, `player` |
| `stage.push` | provider | + `node`, `body`, `kind`, `player`, `x y z`, `push_x* push_y* push_z*` |
| `stage.fighter_late` | provider | + `node`, `player`; answer 0 or an item node |
| `stage.over_floor` | provider | + `x y z`; answer a boolean |
| `stage.slot16` | provider | bound; the game never calls it |
| `stage.material_at` | provider | + `x`, `z`, `mode`, `part`; answer 0-0xFFFF |
| `stage.light_color` | provider | `stage`, `base`, `stage_id`; answer `{ r, g, b, a }` |
| `stage.damage_ignore` | provider | `stage`, `base`, `stage_id`, ...; answer a boolean |
| `stage.random_pool` | list | `mode` (2 RANDOM, 3 VARIOUS); `list:add("<mod>:<name>", 0)` |
| `training.stage` | filter | `vanilla`; value a stage id, string id or a bare name of the mod |
| `gimmick.init` / `exit` / `update` / `draw` | provider (gimmick `<mod>:<name>`) | `gimmick`, `stage`, `type`, `object`, `flags`, `x`, `y`, `z`, `state`, `record`; init answers the game's init result (0 destroys the object) |

**Fighters and costumes**

| Point | Kind | Fields, result |
| --- | --- | --- |
| `fighter.voice` | provider (fighter) | `fighter`, `base`, `fighter_id`, `player`, `opponent`, `opponent_id`, `kind`, `slot`, `slot_name`, `caller`; answer a sound id |
| `fighter.special.init` / `update` / `release` | provider (fighter) | `fighter`, `id`, `player`, `work`, `frame` |
| `costume.list` | list | `fighter`, `character` |
| `costume.owned` | filter | `fighter`, `character`, `costume`, `index`; value a boolean |
| `costume.label` | provider (costume) | as `costume.owned`; answer a text |
| `costume.logic` | filter | as `costume.owned`; value the costume string id whose logic runs (default its base) |

**Statuses and item effects**

| Point | Kind | Fields, result |
| --- | --- | --- |
| `status.from_hit` | phased | `player`, `hit_type*`, `status*`, `frames*`, `scaled*`, `status_id`, `vanilla_hit_type` |
| `status.applying` | veto | `player`, `status`, `status_id`, `frames`, `cause` |
| `status.applied`, `status.ended` | event | `player`, `status`, `status_id`, `duration`, `elapsed`, `cause` |
| `status.tick` | provider (status) | `player`, `status`, `status_id`, `duration`, `elapsed`, `can_ko*`; answer an HP amount (negative damages) |
| `status.speed` | filter | `player`, `vanilla`, `factor` |
| `status.input` | phased | `player`, `x*`, `z*`, `buttons*`, `rotate`, `shuffle` |
| `status.contact` | phased | `attacker`, `defender`, `status`, `status_id`, `attack_class`, `result`, `pass*` |
| `status.environment` | filter | `player`, `status`, `status_id`, `kind`, `y`, `level`, `has_water` |
| `status.cleanse` | list | `player`, `counter` |
| `item_effect.applying` | phased | `player`, `slot`, `slot_id`, `frames*`, `by_default`, `allow*` |
| `item_effect.mirror` | filter | `player`, `slot`, `slot_id` |
| `item_effect.guard_break` | phased | `attacker`, `defender`, `breaks*`, `shielded*`, `attack_class`, `result` |
| `item_effect.armor` | phased | `player`, `attack_class`, `reaction`, `armored*`, `absorbed` |
| `item_effect.free_skill` | filter | `player`, `phase`, `first`, `last` |
| `item_effect.can_guard` | veto | `player`, `where` |

**Items**

| Point | Kind | Fields, result |
| --- | --- | --- |
| `item.callback.init` / `update` / `exit` / `draw` | provider (item) | `object`, `type`, `id`, `arg` |
| `item.event` | provider (item) | `object`, `type`, `id`, `event`, `a`, `b` |
| `item.touch` | provider (item) | `player`, `object`, `type`, `id`, `gauge*`, `coins*`; `vanilla()` applies the item's `touch` data |
| `item.use` | provider (item) | `player`, `object`, `type`, `id`, `phase` |
| `item.pickup` | veto | `player`, `object`, `type`, `id` |
| `item.picked_up` | event | as `item.pickup` |
| `item.release` | phased | `player`, `object`, `type`, `id`, `mode*`, `speed*` |
| `item.damage` | phased | `player`, `attack_type`, `owner`, `type`, `id`, `coins_max*` |
| `item.break` | phased | `object`, `type`, `id`, `mode`, `kind`, `sub`, `no_contents*`, `contents*` |
| `item.ai` | filter | `object`, `type`, `id`, `flags*` |
| `item.appear` | list | `stage`, `stage_id`, `entry`, `list` |
| `item.drop_level` | filter | `battle_type`, `setting`, `vanilla`, `limit*`, `interval*`; value the appear entry |
| `item.odds_blend` | filter | `battle_type`, `wait*`; value the blend |
| `item.spawning` | veto | `type`, `id`, `x`, `y`, `z`, `point`, `pair`, `object` |
| `item.spawned` | event | as `item.spawning` |
| `item.contents` | filter | `container`, `id`, `flags`; value the contents type |
| `item.can_spawn` | veto | `type`, `id`, `previous`, `flags`, `list` |

"..." marks fields not listed here; the exact fields of every point are the `b::Register(...)` calls in
`runtime/src/mods/points/*.cpp`, `stage_slots.cpp`, `stage_gimmicks.cpp` and `chara_special.cpp`. Each fixture script
logs the fields it uses (section 9).

### 5.6 What scripts cannot reach

Hook points that exist for the runtime and the bundled mods only (C++, no Luau binding): `battle.hit_result`,
`fighter.hit_reaction`, `fighter.param_reset`, `stage.collision_alloc` / `collision_free` / `collision_update`,
`status.fx_before` / `fx_after`, `status.tint`, `status.look`, `status.icon`, `item_effect.icon`, `support.icon`,
`menu.texture`, `menu.update`, `menu.pause.input`, `menu.pause.selector`, `menu.top.auto_save`,
`menu.top.auto_save_test`, `card.task.*`, `card.window`, `input.pad_read`, `gfx.outline`, `heap.alloc_failed`,
`adventure.map.*`, `adventure.credits.*`. `opga.hook.*` on any of them is a load error
(`runtime/tests/mods/scripts-hook/script-hook-unknown`: `there is no hook point 'battle.hit_result' for scripts`).
There is no C++ mod API for user mods: a user mod is data plus Luau.

## 6. Tools

All are Node scripts in `tools/` with no dependencies; they read the disc's archives themselves (`--apf` defaults to
`data/extract/files/oga2.apf`) and never write into the disc. The runtime never runs them: a mod ships what they write.

| Tool | Use |
| --- | --- |
| `tools/tpl.mjs` | GX TPL pictures: `info <source>`, `decode <source> <folder>` (PNGs of each image), `encode <out.tpl> <png>[:<format>[:<palette>]] ...`, `replace <source> <out.tpl> <i>=<png>[@fit] ...`, `selftest`. A source is a `.tpl`, `x.pac#<entry>` or an archive path (`battle/vs/eng_nam_1p.pac`). Use `info` before a `pictures` row (3.2) |
| `tools/gxtex.mjs` | the library under `tpl.mjs` (PNG read / write, every GX texture format, TPL layout) for other tools |
| `tools/gmf.mjs` | the `.gmf` model format: `--check`, `--dump <source>`, `--mesh <source>`, `--selftest`; a source is a `.gmf`, a `.pac`, an archive path or `vanilla:<code>` (`vanilla:nam`) |
| `tools/gmf-compose.mjs` | a fighter body `.gmf` from a skinned binary FBX 7.x: `--fbx <in.fbx> --base vanilla:<code> --out <out.gmf>`, options `--textures <dir>`, `--rename a=b,...` (bone renames to the base's names, such as `Body_Pelvis`), `--drop` / `--keep <mesh>,...`, `--scale`, `--max-texture <n>` (default 256), `--cull none\|back\|keep`, `--bank`, `--alias shape=mesh,...`, `--report`. It keeps the base's skeleton names so the base's animation bank drives the mesh, and aliases missing hand-pose shapes (P250). Ship the result as a `replace` row of `[files] a` (4.5) |
| `tools/fbx.mjs` | the binary FBX reader `gmf-compose` uses |
| `tools/spd.mjs` | a support's `.spd` as TOML and back: `--to-toml <source>`, `--from-toml <in.toml> <out.spd>`, `--dump`, `--check`, `--selftest`; `[spd] from = "vanilla:<code>"` lists only changes (4.7) |
| `tools/chara-status.mjs` | a fighter's `_status.bin` as `status.toml` and back (`from = "vanilla:luf_1p"` lists only changes) |
| `tools/objreg.mjs` | a stage's `.obj_reg` / `.obj_typ` setup files as TOML and back (new gimmick types and objects, 4.4) |
| `tools/hsdc.mjs` | stage collision `_hit.hsd`: `--export` to OBJ, `--build` from OBJ (`--like <vanilla hsd>`), `--query` |
| `tools/fsm.mjs` | the FSM_v1.2 read side (list `oga2.apf`, read a file, list a pack's entries, unpack an entry) for scripts of your own |
| `tools/mods-check.mjs` | the regression suite of the fixtures (section 7) |

## 7. Checking a mod

1. **`opga-recomp.exe --mods-check`** (implies `--headless`): boots the mod system with your `Config.toml`, plans
   everything that does not need the game (manifests, order, content, registries and ids, table patches, options,
   sounds, scripts loaded and subscribed), writes `Logs/mods-report.md`, prints its path and exits **0** when every id
   of `[mods] enabled` is `on` and no script stopped, else **1**. It starts no window, sound or game, writes no
   `ids.toml` and composes no archive. Read "User mods", "Errors and warnings" and "Scripts" first. The worked example
   (section 1) shows the output and the scratch-folder form with `OPGA_TEST_USER_DATA_DIR`.
2. **Start the game** and read the report again: archive entries, pack edits, rebuilt packs, texture layers and the
   first-read log lines (`[mods] oga2.apf:/<path> from <id>`) appear once the disc layer composes. A composition that
   passes a limit (section 8) is refused with a report error and the vanilla archive is served.
3. **Jump straight to what you test** with the test entry (`docs/test-entry.md`): for example
   `OPGA_TEST_ENTER=versus:p1=<mod>:<name>,stage=<mod>:<name>` starts a Versus battle with your fighter on your stage
   when the first menu scene ends; `fighter_select`, `stage_select`, `training`, `main_menu` and `captain_select` start
   those screens; `OPGA_TEST_FORCE=ko:p2@frames=600` ends a round; `p1costume=<mod>:<costume>` and
   `p1support=<mod>:<name>` pick costumes and supports. These are test switches, not settings.
4. **The fixture suite** `node tools/mods-check.mjs` runs `--mods-check` on every headless case of
   `runtime/tests/mods/` in temporary roots (never the developer's `build/native/UserData`); `all` adds the game cases,
   `game` runs only them, `page` drives the Mods page, `OPGA_MODS_CHECK_ONLY=<case>` runs one game case. To make your
   mod a regression case, add a folder `runtime/tests/mods/<case>/<id>/`, a case in `tools/mods-check.mjs` and a row in
   `runtime/tests/mods/README.md`.

## 8. Limits and what is not built

**Limits the runtime checks** (a passed limit is a report error; where a whole archive is refused, the vanilla one is
served):

- `oga2.apf`: at most 3,762 files in all (1,362 vanilla), paths of at most 63 printable ASCII characters, a file below
  4 GiB, the archive below 2 GiB, folders at most 300 deep; one mod may not name one entry twice.
- AFS: at most 0x2000 entries, an entry below 0x10000 sectors, an appended name of at most 31 printable characters.
- Packs: entry names of at most 31 characters; overlapping byte patches of two mods refuse the later row. Bank slots: a
  slot file at most the slot size; a slot past the count is skipped.
- Pictures: at most 1024 texels a side. Text pictures: only the pause font's letters (4.2), at most 48 bytes.
- Scripts: 2,000 ms at load, 100 ms per call, 250 ms per frame; 60 log lines a second; at least 256 KiB of host stack
  left per call.
- Content: 10 spawn points per stage; 6 own supports per fighter; costume index at most 254; at most 7 item models per
  stage pack; 5 mod models for looks; 8 pause menu rows; id ranges of 2.8 (a used-up range refuses the entry, counting
  reserved ids).
- Mod RAM is 8 MiB at `0x81800000` with 4,096 thunks; there is no budget, and a request that does not fit is a report
  error.

**Not built** (design 17.x "Not built" items and 18.1):

- `.opgamod` archives; developer reload of scripts; an `options.changed` event; toasts.
- Grand Adventure content (phase 7): events, dialogue rows, conditions, rewards, campaigns, the party select, unlock
  notices, `new_skill` / `party_portrait`, belongings and the adventure item rules.
- Modes and extras (phase 8): special games, Arena rows, the Tournament, cards, Treasure; enemy groups (spawn points are
  stored but unread); direct test entries for the Tournament, Arena and Duck Race.
- Menus: new entries in the main menu and the Grand Battle menu (mod screens); `remove.toml` `characters`, `stages`,
  `adventure_events`; the help line of an added stage or fighter (blank).
- Stages without a base; stage objects spawned by script; schemas of tables inside pack entries.
- The moveset compilers (`moves.toml`, `hits.toml`, ...) and the rule filters of moves; a data AI profile (scripts are
  the AI API); the MusyX bank writer (a fighter keeps its base's sound bank or ships a whole `c` pack); `continue` in a
  voice set.
- FLAC / OGG; stopping a sound.
- Luau bindings of `status.tint`, `status.look`, `status.icon`, `item_effect.icon`, `support.icon`; mod particle files;
  a vanilla item's `model` / `motion` / `attacks` edit (a warning); readers of the item keys `use`, `life`, `uses`,
  `contents`; adds to appear entry 2; a runtime `.spd` compiler; a support portrait of its own.
- The script namespaces `registry`, `battle`, `fighter`, `ai`, `stage`, `menu`, `input`, `card`, `record`,
  `settings`, `ui`, `scene`, `adventure`; the capabilities `input_host`, `settings_write`, `card_errors`.
- Files served by path at run time (the path lookup hook) and files scoped to one player's fighter.

Not covered by a game run, so less certain: a script provider of `stage.light_color` / `stage.damage_ignore`, a Secret
Attack model of an added fighter, the Tournament with added fighters, `fighter.special.release`, a looping encoded cue,
status contact, water and the cleanse (unit tests only).

## 9. Fixture index

Every folder is `runtime/tests/mods/<case>/<mod id>/`; `runtime/tests/mods/README.md` says what each case expects.
Files the check writes at test time (WAV, PNG, `.gmf`, `.spd`, game bytes) are named in each fixture's comments.

| To learn | Fixture |
| --- | --- |
| the smallest mod; dependencies; conflicts; cycles | `good/good-mod`, `dependent-pair`, `conflict`, `cycle`, `missing-dependency` |
| whole files, archive entries, AFS, banks, textures | `game-files/movie-swap`, `game-archive/archive-swap`, `game-afs/title-music`, `game-bank/face-swap`, `game-textures/logo-paint` |
| pack byte patches; PNG pictures in packs | `game-pack/pack-logo`; `tpl-pictures/tpl-pictures`, `tpl-pause/tpl-pause` |
| table patches | `tables/table-a`, `game-table/table-music`, `game-table-relocated/table-relocated`, `table-ids/table-ids` |
| hidden menu entries; menu lists; a pause item | `game-hidden/hide-entries`; `scripts-menu/*`; `pause-item/pause-item` |
| options | `options/opts-mod`, `scripts-api/script-options` |
| scripts: modules, sandbox, errors, scenes | `scripts-good/script-good`, `scripts-sandbox/*`, `scripts-error`, `scripts-api/script-scenes` |
| battle, AI level, stage music | `battle-script/battle-script` |
| sounds | `sound-script/sound-script`, `voice-set/voice-set` |
| stages | `stage-base`, `stage-reskin`, `stage-pages`, `stage-script`, `stage-hazard`, `stage-collision`, `stage-gimmick`, `stage-gimmick-new`, `stage-random`, `stage-training`, `stage-select-list` |
| fighters | `chara-base`, `chara-files`, `chara-flag`, `chara-pages`, `chart-own`, `voice-set`, `ai-script`, `chara-special`, `chara-select-list`, `quirk-edit` |
| costumes | `costume-add/costume-add`, `costume-add/costume-more`, `costume-picker/costume-pick` |
| supports | `support-add/support-add`, `support-names/support-names` |
| statuses and item effects | `status-add`, `status-edit`, `status-behaviour`, `effect-add`, `status-script`, `effect-script` |
| items, appear lists | `item-add`, `item-script`, `item-appear` |
| looks, HUD icons | `status-look`, `hud-icons` |
| what errors look like | `bad-manifest`, `wrong-api`, `id-mismatch`, `archive`, `registry-bad`, `chara-bad`, `costume-bad`, `stage-bad`, `status-bad`, `scripts-syntax`, `scripts-capability`, `scripts-nocap`, `scripts-hook` |
