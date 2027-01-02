<img width="1651" height="430" alt="One Piece: Grand Recompilation" src="docs/banner.png" />

# One Piece: Grand Recompilation

<p align="center">
  <img alt="Windows 10 / 11, x64" src="https://img.shields.io/badge/Windows-10%20%2F%2011%20%C2%B7%20x64-0078D4">
  <img alt="Linux, x86_64 / aarch64" src="https://img.shields.io/badge/Linux-x86__64%20%2F%20aarch64-FCC624">
  <img alt="macOS 12+, arm64 / x86_64" src="https://img.shields.io/badge/macOS-12%2B%20%C2%B7%20arm64%20%2F%20x86__64-555555">
  <img alt="PowerPC static recompilation" src="https://img.shields.io/badge/PowerPC-static%20recompilation-FF9F0A">
  <img alt="Milestones M0 to M10 done" src="https://img.shields.io/badge/milestones-M0%E2%80%93M10%20done-2EA44F">
  <a href="LICENSE"><img alt="License: GPLv3" src="https://img.shields.io/badge/license-GPLv3-2EA44F?logo=gnu&amp;logoColor=white"></a>
</p>

A native PC build of **Shonen Jump's One Piece: Grand Adventure** (GameCube, NTSC-U `GOQEAF`), made with static
recompilation: the game's `main.dol` is translated to C++ ahead of time and compiled into a normal executable for
Windows, Linux or macOS.

There is no emulator in the loop, no interpreter, no JIT and no PowerPC code at run time.

> [!IMPORTANT]
> There is no game code, no assets and no game data anywhere in this repository.
> You need your own dump of the NTSC-U disc. The translation runs on your machine against your dump, and nothing in this
> project uploads anything.

---

## What it does

**Runs the game natively.** All 11,061 functions of `main.dol` are translated (10,963 function starts in the function
map, the rest found while translating). The build runs the game's own startup (OSInit, DVD, the CRI file system), the
memory-card check, the Bandai Namco, CRI Sofdec and ADX logos, the opening movie and the title screen at 60 FPS, and
from there the game itself. Every milestone in [STATUS.md](STATUS.md) (M0 to M10) is done.

**Saves to a memory card in a host folder.** Slot A is a folder of `.gci` files, the format Dolphin's GCI folders use.
The game creates its 3-block save there (`AF-GOQE-ONE PIECE_GRAND ADVENTURE.gci`), writes it from Options > Memory
Card, and loads it on the next boot ("Loaded game data."), settings included. An installed game keeps the card in
`%LOCALAPPDATA%\One Piece Grand Recompilation\USA\Card A`, beside Config.toml, logs and cache. Uninstalling, updating or
rebuilding never touches it.

**Plays the game.** Played through so far: the memory-card prompt, the opening movie (also as the title screen's
attract mode), the title screen and menus, Grand Battle (a Versus battle against the CPU from the settings through the
fight, the KO and the win jingle back to the character select, with the battle timer at the game's own pace), Grand
Adventure up to the Sea Map, and Options. Not every mode, stage and character has been played through yet.

**Sound.** The GameCube's audio DSP is replaced by a native mixer for the game's own AX microcode, and the game's ARAM
is a host buffer. The CRI ADX music and voices, the Sofdec movie sound and the sound-bank effects play through the PC's
audio device at 32 kHz. Measured against independent decodes of the disc data, the opening movie, the title music and a
spoken clip match (correlation 0.99 or better, no drift, no gaps). The game's own Options > Sound (Stereo by default, or
Mono) still decides whether it mixes in stereo.

**Controls: gamepads, keyboard and mouse.** Every button, stick direction and trigger can be remapped on the
**F10 > Controls** page: to any key, mouse button or wheel direction (two per control), and on a gamepad to any button,
trigger or stick direction. Gamepads take controller ports 1 to 4, and the page moves each gamepad and the keyboard to
the port you want; a gamepad and the keyboard can share one. The keyboard and mouse start on port 1 with this layout:

| Key / mouse | GameCube | Used for |
|---|---|---|
| Left mouse button | A | Accept; first attack chain |
| Right mouse button | B | Back; throw (close range) |
| F | X | Second attack chain |
| Space | Y | Jump |
| Q | L | Super, support and secret attacks (L + A / B / X) |
| E | R | Range and specialty attacks (R + A / X / B) |
| Tab | Z | Z (in Training it seems to change the Set CPU option) |
| Enter, Esc | START | Pause menu; confirm on some screens |
| W A S D | Control stick | Move, menu cursor |
| Drag with the middle mouse button | C-stick | Camera: pans the Sea Map, moves menu cursors (the fight camera frames both fighters by itself) |
| I J K L | C-stick | The same as the drag |
| Mouse wheel | D-pad up / down | Lists and menus, one press per notch |
| Arrow keys | D-pad | Menus |

A left click also skips the credits, and so does the gamepad button that does the same as the left mouse button: A of the
GameCube controller, or whatever you mapped there.

**Point and click in menus** (not in the game). Move the mouse and an arrow appears over the game. Pointing at a menu item
selects it the way the stick would (same sound, the game's own cursor moves there), a left click on it accepts it, and a
click beside the items does nothing. The right button is still B and the wheel still scrolls. This works in the main
menu, Options, Grand Battle and its settings, character, costume, support and stage select, the battle pause menu (its
choices, the Cheats item and the Command Chart's page arrows), Grand Adventure (captain select, the sea map's ports,
the map menu, World Map, crew and party screens, level-up), name and password input, Treasure, Card Collection (cards
and page corners) and the YES / NO windows. Lists that keep the chosen line in the middle and scroll (Treasure > Music,
the voice, gallery and costume lists) are not moved by pointing: a click picks a line and the wheel scrolls. The arrow
hides in fights and as soon as a key or a gamepad is used, and screens with nothing to choose (story text, "press A")
keep the left click as A. The menus follow the controller port
the keyboard and mouse drive (F10 > Controls; most menus read controller 1). It is the bundled mod `mouse-menus`; turn it off with
`disabled = ["mouse-menus"]` under `[mods]` in `Config.toml` (`runtime/src/mouse_pointer.cpp`,
`runtime/src/mods/bundled/mouse-menus.cpp`; checked by `node tools/mouse-menus-check.mjs all`). The arrow was drawn for this feature by
[Melad1590](https://github.com/Melad1590).

The middle mouse button alone presses nothing: the game has no lock-on. Esc is START only while the F10 menu is closed;
with it open, Esc closes it. While the F10 menu is open the game sees an idle controller. The keyboard layout is saved
under `[keyboard]` in `Config.toml`; a gamepad's layout is saved per controller model, and the ports in
`controller_ports.dat`, both beside it. Rumble follows the game's own vibration calls and can be switched off.

**Button icons that match your controls.** The Pause Menu's Command Chart, the Secret Attack clash and the help
line of Treasure's character viewer (Rotate, Costume, Zoom, Return) show what you really press: the key, mouse button
or gamepad button that is mapped to each GameCube button. There are icons for every key of a QWERTY or QWERTZ keyboard (the letters follow the keyboard layout set in the system), the mouse, and Xbox,
PlayStation, GameCube, Switch (Pro Controller, Switch 2 Pro, Joy-Cons as a pair or one held sideways) and Steam (both
Steam Controllers, Steam Deck) controllers. While Steam runs it may hand a Steam Controller to the game as an Xbox pad,
which then shows Xbox icons. They change at once when you remap a button, and follow the device used last on player 1's
port. **F10 > Controls > Button icons in the game** fixes one kind instead, or brings the GameCube art back; a GameCube
controller shows that art by itself. Replacements of your own in `texture_replacements/` (with `texture_replacements =
true`) win over the icons. They are drawn by `tools/button-icons/gen.cs`, and no game art is shipped: the clash labels
are the game's own textures, and when the game loads them the runtime redraws the button on them, with the coloured ring
in the shape of that button.

**A Cheats item in the battle pause menu** (not in the game). Pause during a battle and pick **Cheats** to switch Infinite
HP, Infinite Gauge, No Knockdown and Always Defense Break for player 1, and Infinite time, which stops a timed battle's
clock from counting down. A toggles the highlighted cheat, B goes back.
The cheats start off and stay as set from battle to battle until the game is closed. It is the bundled mod
`cheats-menu`; turn it off with `disabled = ["cheats-menu"]` under `[mods]` in `Config.toml`. It is the Dolphin patch
BP-001 (`programs/CheatsMenu`) done by the runtime (`runtime/src/mods/bundled/cheats-menu.cpp`): the game stays the retail `main.dol`, and the labels are made in the
game's own menu font from its words in memory, so no game art is shipped.

**A quicker start** (not in the game). Three settings under `[mods.quick-start]` in `Config.toml`, all on by default;
with all three set to `false`, or the bundled mod turned off (`disabled = ["quick-start"]` under `[mods]`), the start
is the game's own (`runtime/src/mods/bundled/quick-start.cpp`):
- `auto_load_save`: the save is loaded at power-on without the memory-card screens. With no save on the card, the game
  starts without data and a new save is created right away; a corrupt save is deleted the game's own way (aurora keeps
  the file in `Card A/_deleted`) and replaced by a new one. Any other problem (no card, a broken card, no free space,
  a read or write error) shows the game's own memory-card screens, and you choose as usual.
- `skip_logos`: leaves out the Bandai Namco, Ganbarion and CRI Sofdec / ADX logos.
- `skip_opening_movie`: leaves out the opening movie at power-on, so the game goes to the title screen. The title
  still plays the movie when left alone for 30 seconds, as in the game.

**Auto Save during Grand Adventure** (not in the game; off by default). The game saves an adventure only when you pick
Save on the map menu, and its own Auto Save never runs on the sea map. With `adventure_auto_save = true` under
`[mods.adventure-autosave]` in `Config.toml`, and the game's own **Options > Auto Save** on, the runtime also saves the adventure, map progress
included, the way the map menu's Save does:
- after each battle, once you are back on the sea map;
- after moving to another area (the next sea chart, or an area picked on the World Map);
- after a cleared adventure, when the credits return to the main menu (where the game itself skips its Auto Save).

It uses the normal save file and shows no questions: the word "Saving" appears in the bottom right corner, in the
game's own font and drawn by the game, until the save is done. A memory-card problem (no card, no free space, a write
error) still shows the game's own memory-card window. With the setting off, the game saves as it always did
(`runtime/src/mods/bundled/adventure-autosave.cpp`; check: `node tools/adventure-save-check.mjs all`).

**No dark outline around characters** (a choice the game does not offer). The GameCube version draws a thin dark
green-brown line around characters and other models (a screen pass over the frame's alpha). It is off by default;
**F10 > Graphics > Outline around models**, or `model_outline = true` under `[mods.model-outline]`, brings the original
look back at once (`runtime/src/mods/bundled/model-outline.cpp`).

**Bundled mods.** The Cheats item, point and click in menus, the credits skip, the quicker start, Auto Save during
Grand Adventure and the outline switch are the runtime's bundled mods (`runtime/src/mods/bundled/`, built on the hook
points of the mod system, `docs/mod-system-design.md` 9.6): `cheats-menu`, `mouse-menus`, `credits-skip`,
`quick-start`, `adventure-autosave` and `model-outline`. All six are on by default; `disabled = [...]` under `[mods]`
in `Config.toml` turns any of them off by id, from the next start, and `--disable-mod <id>` on the command line for
one run. A `Config.toml` of an earlier version keeps its choices: the runtime moves its old keys (`[game]`
`cheats_menu`, `mouse_menus`, `auto_load_save`, `skip_logos`, `skip_opening_movie`, `adventure_auto_save`, `[video]`
`model_outline`) to `[mods]` / `[mods.<id>]` the first time it reads the file.

**Your own mods** (phases 1 to 6 and 9 of the mod system, branch `feature/mod-system`; `docs/mod-system-design.md` 17.5
to 17.11). The authoring guide, with every key, hook point and tool and examples from the fixtures, is
[`mods/README.md`](mods/README.md). A mod is a folder `mods/<id>/` beside the executable with a `mod.toml` that says `id = "<id>"`;
`[paths] mods_root` in `Config.toml` moves the folder (relative to `Config.toml`). `enabled = ["id", ...]` under
`[mods]` lists the mods that are on, in load order (a later mod wins); a mod it does not list is new and off. So far a
mod can replace or add whole disc files (`files/`, by disc path), entries of `oga2.apf` (`files/oga2.apf/<path>`),
entries of `oga_bgm.afs` and `eventeng.afs` (`files/oga_bgm.afs/0189.adx` by index, `@<name>` by name, any other name is
appended) and slots of the five `.nxd` banks (`files/oga2.apf/buff/eventface.nxd/3.pac`); edit entries inside a pack
(`packs/oga2.apf/<pack>/pack.toml`: add, replace, remove, patch bytes); set cells of four `main.dol` tables by name
(`patches/*.patch.toml`: `stage.music`, `arena.ladder`, `character.start_stats`, `character.start_exp`); hide main menu
and Grand Battle entries (`content/remove.toml`, `menu_entries = ["top.card_collection"]`; the save is not changed); and
add textures (`textures/`, Dolphin naming, below your own `texture_replacements`). The game reads all of it with its own
code: the runtime serves composed archives and caches what it generates in `Cache/mods/<set-hash>/`.

A mod can also run **Luau scripts** (`[scripts] entry = "scripts/main.luau"` and `capabilities.scripts = true` in
`mod.toml`; design 17.7). Each mod gets its own sandboxed Luau 0.751 VM (no `io`, `os` only with `clock`, `require` only
inside the mod's `scripts/` folder) with a time budget (2 s at load, 100 ms per call, 250 ms per frame); a script that
fails or runs too long stops that mod's scripts only, and the log, the report and F10 > Mods say why. Scripts hook
`frame`, `scene.change` / `scene.result`, the main menu and Grand Battle lists (remove and move entries), the pause menu
(add an item with a label and a callback), `battle.start` / `round_start` / `ko` / `end`, `battle.damage` /
`battle.clock` / `battle.tick`, `ai.level` and `stage.music` through `opga.hook`, and use `opga.log`, `opga.options`,
`opga.text` (strings from `lang/<code>.toml` and labels drawn in the game's own menu font), `opga.sound` (play a cue),
`opga.save` (the mod's own values, kept with the save; `capabilities.save`) and, with `capabilities.memory_raw`,
`opga.mem`. A mod declares its settings in `options.toml` (bool, int range, choice, string); F10 > Mods draws them, they
are stored under `[mods.<id>]` in `Config.toml` and apply at once. Sounds are cues in `content/sounds/*.toml`: a 16-bit
PCM WAV of the mod (encoded once to ADX and appended to `oga_bgm.afs` for music or `eventeng.afs` for effects and
voices), a disc track or a game sound id. Examples: the fixtures in `runtime/tests/mods/` (`scripts-api`,
`scripts-menu`, `battle-script`, `pause-item`, `sound-script`).

**Content ids and mod saves** (phase 4; design 17.8). A mod can add fighters, stages and supports
(`content/characters/<name>/character.toml` with `[character] base = "vanilla:luf"`, the same under `stages/` and
`supports/`) and edit the flags of any entry (`content/characters/zor.toml` with `edit = "vanilla:zor"`). Added
entries get their own ids and rows in the game's tables and stay hidden unless `visible = true`: stages can be shown
since phase 5, fighters since phase 6 and supports since phase 9 (below). Their ids (characters 0x20-0x3F, then 0x60-0x7F; stages and supports 0x40-0x7F) are kept by name in
`USA/ModSaves/ids.toml`, so they stay the same across starts; a removed mod's ids stay reserved for it, and deleting a
line of that file frees one. Table patches can name them (`"<mod>:<name>"` as a row key). The memory card stays a
vanilla card: before every save the runtime writes a vanilla value into each save field that holds a mod id and keeps
the real value, with the mods' own progress and `opga.save` values, in `USA/ModSaves/Card A/<save>/`; a load puts it
back, and a value no vanilla game writes (a hand-edited or foreign card) is repaired to a vanilla value. **Moving
saves:** the GCI in `USA/Card A/` alone is a complete vanilla save (Dolphin and a real console read it); copy
`USA/ModSaves/` with it to keep the mods' progress.

**Stages** (phase 5; design 17.9). `content/stages/<name>/stage.toml` adds the stage `<mod>:<name>`: `base` (required:
one of the 34 stages with a hook record, ids 0-0x21 such as `vanilla:arb_a`; its hook functions, table rows and quirk
flags are the defaults), `visible = true` (shown on a runtime page of the stage select and drawn by RANDOM / VARIOUS),
`name` / `help` (`@lang:` ids), `icon` and `name_picture` (PNG), `music` (a stream id, `"vanilla:<bgm>"` or a cue) and
`files.main` / `files.sound` / `files.preview`: a pack of the mod, or `{ from = "vanilla:arb_a", edits =
"floor.pack.toml" }` for a copy of a pack with entry edits (a new texture over the base's collision and setup). The
runtime serves them as `stage/x<id>_0.pac`, `stage/x<id>_9.pac` and `buff/stage/x<id>.pac` of the composed `oga2.apf`.
`[stage.spawn_points] points` (up to 10) is stored for the enemy groups of a later phase. Scripts replace any of the
stage's 18 hook slots with `opga.hook.provide("stage.update", "<mod>:<name>", fn)` (`stage.load`, `init`,
`handle_event`, `exit`, `update`, `draw`, and the collision, contact, push and floor slots 9-17; slots 6-8 are C++
only), with `vanilla()` the base's function; vanilla stages take providers too (`"vanilla:fsm_a"`).
`content/stages/<name>/gimmicks.toml` gives object types of the stage pack script callbacks (`gimmick.init` / `exit` /
`update` / `draw`); new object types take ids 0xF80-0xFFF. `stage.light_color`, `stage.damage_ignore`,
`stage.random_pool` (the RANDOM / VARIOUS pools), `select.stages` (hide or move cells of the vanilla page) and
`training.stage` (the Training stage) complete it. On the stage select **L / R** switch between the vanilla page and the
pages of visible mod stages. Two offline tools build the files a new stage needs: `node tools/hsdc.mjs` (a collision
`_hit.hsd` from an OBJ mesh, and back) and `node tools/objreg.mjs` (the `.obj_reg` / `.obj_typ` setup files to TOML and
back); both read the packs of the disc's `oga2.apf` themselves (`tools/fsm.mjs`). Examples: the fixtures `stage-reskin`,
`stage-script`, `stage-hazard`, `stage-gimmick`, `stage-gimmick-new`, `stage-collision`, `stage-pages`, `stage-random`
and `stage-training` in `runtime/tests/mods/`.

**Characters** (phase 6; design 17.10). `content/characters/<name>/character.toml` adds the fighter `<mod>:<name>`
(id 0x20-0x3F, then 0x60-0x7F). `base` is optional: a fighter with a base (`vanilla:luf`) is that fighter under a new
id (its rows, quirk flags, special functions, AI and voice cases); one without a base takes Luffy's body rows as a
template and must give `[files] a`, `b`, `c` and at least one costume. The runtime names the fighter's files after a
canonical code `x<id>` (`chara/x20_1p_a.pac`, `battle/pause/cmd_x20.pac_eng`, `battle/vs/eng_x20_1p.pac`,
`buff/char/char_sel_x20.pac`, ...); the content's `code` is only shown in the report. File roles: `[files]` `a` / `b` /
`c` / `d` and `stage_flag` (a PNG or TPL: the fighter's WANTED poster on stage 0x12), `[files.menu]`
`select_portrait`, `menu_portrait`, `vs`, `command_chart`, `secret_model`, `face` and `name` (PNGs for the character
select); each is a pack of the mod, `{ from = "vanilla:luf", edits = "red.pack.toml" }` (a copy with entry edits) or
left out (the base's bytes under the canonical name). `name`, `[stats]` (Grand Adventure start level and stats),
`supports = ["vanilla:kjg", ...]`, `[unlock] default = "open" | "locked" | "hidden"` and `visible = true` (shown on a
runtime page of the character select) complete it. **Costumes** are their own content (`content/costumes/<id>.toml`,
or `costumes/` beside the fighter) for any fighter, vanilla or added: `character`, `base` (a vanilla costume),
`label`, `order`, `[model]` (part masks, part names, head offset), `[files]` (`pack_a`, `pack_b`, `pack_d`,
`vs_picture`, `secret_model`, `select_picture`, `label_picture`) and `[unlock] condition = "owned" | "locked"`; the character select
lists every costume of a fighter in a scrolling window of five rows, and Y's random pick draws from them. **Voice sets**
(`[voices]`) map the intro, win and in-battle voice slots (`jump`, `hurt`, `ko`, ...) to sound cues, also per opponent.
Scripts hook `ai.tick`, `ai.select_mode`, `ai.choose_command`, `ai.choose_target` (the CPU's decisions), the
`fighter.special.init` / `release` / `update` slots, `fighter.voice`, `select.characters` (hide and move fighters of
the vanilla page) and the `costume.*` points (`list`, `owned`, `label`, `logic`, `unlock`). The Command Chart of a
fighter takes its names from `lang/` keys `chart.<name>.0`-`.24`. On the character select **Z** switches between the
vanilla page and the pages of visible mod fighters. `node tools/chara-status.mjs` writes a fighter's `_status.bin` as
`status.toml` and back. Examples: the fixtures `chara-base`, `chara-files`, `chara-flag`, `chara-pages`,
`chara-select-list`, `chara-special`, `chart-own`, `costume-add`, `costume-picker`, `voice-set` and `ai-script` in
`runtime/tests/mods/`.

**Statuses, items and supports** (phase 9; design 17.11). `content/statuses/*.toml` and `content/item_effects/*.toml`
add status effects (ids 0x20-0xFF, each with its own hit type for moves, items and supports) and item effects (0x10-0x3F)
or edit and hide vanilla ones: `duration`, `tick` (a share of max HP every N frames), `blocks`, `ends_on`, `group`,
`speed`, `input`, `contact`, `cleansed`, `ai`, an item effect's `acts_as` (the vanilla slots it counts as) and `mirror`
bits, and a `look` (tint, particles on fighter parts, a model, an icon for the runtime HUD row) with start / end
sounds. `content/items/*.toml` and `content/hazards/*.toml` add battle items and hazards (0x1300-0x1FFF) on a vanilla
`base` whose behaviour they take in every type test of the game, with their own `model`, `attacks` (damage, hit type),
`touch` (heal, gauge, item effect, status, coins, support call), `ai` and `appear` rows (the stages' drop lists;
`content/items/appear.toml` removes vanilla ones and can give Training drops). `content/supports/<name>/support.toml`
adds a support (0x40-0x7F) on a vanilla `base` with its own `.spd` in its pack, an `icon` and `visible = true` (shown on
a runtime list of the All Support list, Z switches). Scripts hook the `status.*` points (`get`, `set`, `clear`,
`from_hit`, `applying`, `applied`, `ended`, `tick`, `speed`, `input`, `contact`, `environment`, `cleanse`), the
`item_effect.*` filters (`applying`, `mirror`, `guard_break`, `armor`, `free_skill`, `can_guard`) and the `item.*`
points (callbacks and events, `touch`, `use`, `pickup`, `release`, `damage`, `break`, `ai`, `appear`, `drop_level`,
`odds_blend`, `spawning`, `contents`, `can_spawn`), with `opga.status` and `opga.item` (capabilities `status` and
`item`); the tint, look and icon points are C++ only. `node tools/spd.mjs` writes a support's `.spd` as TOML and
back. Examples: the fixtures `status-add`, `effect-add`, `item-add`, `item-appear`, `status-script`, `effect-script`,
`item-script`, `status-look`, `hud-icons` and `support-add` in `runtime/tests/mods/`.

**F10 > Mods** turns bundled and installed mods on and off, sets the bundled mods' options, your mods' options and the
load order, and opens the mods folder; changes apply at the next start, options at once. Every start writes
`Logs/mods-report.md` (load order, states and reasons, file overrides, texture layers, archive entries, pack edits,
table patches, hidden content, mod RAM, options, scripts, sounds, the relocated tables, registries and ids, and what the
save sanitiser did); `--mods-check` on the command line writes it without starting the game and exits 1 when an enabled
mod did not load or its scripts stopped.

**An in-game settings bar.** Press **F10** in the game window for the runtime settings bar: resolution, graphics
(display mode, aspect ratio, VSync, FPS counter, the outline around models, edge smoothing (4x multisample
anti-aliasing, on by default, `msaa` under `[video]`), and the graphics API: Automatic, Direct3D 12, Direct3D 11 or Vulkan on Windows; edge smoothing and
the graphics API are used from the next start), controls (ports, button mapping, button icons,
setting up a gamepad SDL does not recognise, vibration) and audio (Master, Music for background music, jingles and
the movie, Sound Effects for menu, battle and field sounds, Voices for spoken lines, and Mute) and mods (see above).
Changes go to `Config.toml`.

**Offline only.** The game has no online features, so the runtime has no network stack and never connects to the
internet.

> [!NOTE]
> Version 1.2.4. Every milestone is done: boot, graphics, the controller, memory-card saves, audio, the movie, the
> title, a battle and the setup. What is left in [STATUS.md](STATUS.md) is clean-up, and the known differences below.

Known differences from the original:

- A reset (the game's `OSResetSystem` call) closes the program instead of restarting the game.
- Only on Windows has the game been built and played. The Linux setups (x86_64 and aarch64 AppImages) and the macOS
  setup are built by CI and published with each release, but no game has been built or played with them yet.

## Requirements

- One of:
  - Windows 10 (1903 or newer) or 11, x64, with a GPU that supports Vulkan, Direct3D 12 or Direct3D 11 (tried in that order)
  - Linux, x86_64 or aarch64, with a GPU that supports Vulkan or OpenGL
  - macOS 12 or later, Apple silicon (arm64) or Intel (x86_64), with Metal
- Free disk space: about 20 GB for the setup (it checks before it starts: the extracted disc, the local build and a
  margin; most of it is freed once the game is installed unless you keep the build files), or about 3 GB for a source
  build (about 1.2 GB for the extracted disc, about 1.6 GB for the translated sources and the build)
- A clean, unmodified **NTSC-U `GOQEAF`** disc image of One Piece: Grand Adventure, dumped by you.
  `main.dol` is checked by SHA-256 (`projects/opga/recomp.yml`); any other region or a modified executable is rejected.

> [!NOTE]
> Nobody here will tell you where to get the game. Dumping your own disc is on you, and links to game files won't be
> provided or tolerated.

## Installing with the setup

The setup in [`launcher/`](launcher/README.md) is the player-facing way in: one file per platform
(`opga-recomp-setup.exe`, an AppImage, a macOS .pkg) that carries the translator and a portable compiler toolchain but no game code. Run it, pick your NTSC-U `GOQEAF` disc image
(ISO / GCM, or RVZ, WIA, GCZ, CISO or TGC), and it checks that the image is a GameCube disc with that game id and an
unmodified `main.dol`, extracts it, translates and compiles the game on your machine (a one-time wait), installs it with
shortcuts, and starts it. There is no system-settings file to copy: a GameCube game keeps its settings on the memory
card. Started again (or from the shortcut) it launches the game, and a newer setup updates the installation in place.

Build the Windows setup with `powershell -ExecutionPolicy Bypass -File launcher/Build-Installer.ps1`; see
[`launcher/README.md`](launcher/README.md) for the command line, the other platforms, the installed layout and where
saves go.

## Building from source

Owning the game is still required even if you compile everything yourself.

The steps below are for Windows. On Linux and macOS, `launcher/local-build.sh` and `launcher/local-build-macos.command`
run the same translate → configure → compile chain with the host's clang; see [`launcher/README.md`](launcher/README.md).

On Windows you'll need: .NET 11 SDK, Node.js 20+, CMake 3.25+, Ninja and LLVM-MinGW clang
(`winget install MartinStorsjo.LLVM-MinGW.UCRT`, or point `OPGA_LLVM_MINGW` at its `bin` folder).

1. Extract your disc into `data/extract` at the repository root, so that `data/extract/sys/main.dol` and
   `data/extract/files/` exist (a GameCube disc has no partitions). With Wiimm's ISO Tools:
   `wit extract <your image> <temp>` and move `<temp>/P-GOQE/sys` and `<temp>/P-GOQE/files` into `data/extract/`.
   `data/` is ignored by git; it can be a folder or a directory link.
2. Translate and compile:

```powershell
powershell -ExecutionPolicy Bypass -File tools/build.ps1 -Stage translate
powershell -ExecutionPolicy Bypass -File tools/build.ps1 -Stage configure
powershell -ExecutionPolicy Bypass -File tools/build.ps1 -Stage compile
```

3. Run it (portable layout: Config.toml, the memory card, cache and logs go to `build/native/UserData`; the log is
   `build/logs/run.log`):

```powershell
powershell -ExecutionPolicy Bypass -File tools/run.ps1 -Seconds 600
```

The full pipeline is `map` → `rebind` → `translate` → `configure` → `compile` (`tools/build.ps1` with no `-Stage`
runs all of them). `map` and `rebind` regenerate files that are already committed: `map` needs Dolphin's
`Sys/totaldb.dsy` (`data/totaldb.dsy` or `OPGA_DOLPHIN_DSY`) and the Ghidra function list
`projects/opga/ghidra_functions.txt`. Logs go to `build/logs/<stage>.log`.

The translator builds and tests on its own, with no game data:

```powershell
dotnet build translator/Translator.sln -c Release
dotnet test translator/Translator.sln -c Release
```

Milestones M1, M3 and M6 to M10 have a gate script in `tools/` (`m1-gate.mjs`, `m3-gate.mjs`, `m6-gate.mjs` to
`m10-gate.mjs`; `m6`-`m9` with an `m*-check.mjs` that makes the runs the gate judges); [STATUS.md](STATUS.md) says what
each one checks and gives the evidence for the other milestones.

The mod loader has its own check, `node tools/mods-check.mjs [all | game | page]`: without a mode it runs `--mods-check`
on the fixtures of `runtime/tests/mods/` (the script fixtures included); `game` starts the game with each kind of mod (a
whole file, textures, `oga2.apf` entries, an AFS entry, a pack edit, a bank slot, a table patch, hidden menu entries,
mod RAM and the thunk pool, scripts at the title and in the menus, a Versus battle with a battle script, a scripted
pause item, mod sounds at the title and in a battle, the relocated tables and quirk flags, hidden registry entries, the
extended record and the mod save store, a card written with mod entries that must stay vanilla, mod stages: reskins,
slot scripts, hazards, gimmicks and new object types, a generated collision, the stage select pages, pools and Training,
mod fighters: own ids, files and costumes in battle, the costume picker, the character select pages, voice sets, AI
providers, the Command Chart, special slots and the Secret Attack scene, mod statuses, item effects, items, hazards and
supports in battle, their looks and HUD icons, the appear lists and the support select pages)
and checks the log, the report and captures of the window (`OPGA_MODS_CHECK_ONLY=<case>` runs one of them); `page`
drives F10 > Mods (with the options of a user mod) and checks the `Config.toml` it writes; `all` runs every case. The
test switches the game cases use (`OPGA_TEST_MODRAM`, `OPGA_TEST_THUNKS`, `OPGA_TEST_BATTLE_PROBE`,
`OPGA_TEST_TEXT_DUMP`, `OPGA_TRACE_AI`, `OPGA_TRACE_SOUND_GROUPS`) are listed in design 17.7 item 24, those of phase 4
(`OPGA_TEST_TABLE_PROBE`, `OPGA_TEST_QUIRK_PROBE`, `OPGA_TEST_RECORD_PROBE`, `OPGA_TEST_RECORD_INJECT`,
`OPGA_TEST_RECORD_DUMP`, `OPGA_TEST_CARD_WRITE_FAIL`, `OPGA_TRACE_RECORD`) in 17.8 item 22, those of phase 5
(`OPGA_TEST_STAGE_PROBE`, `OPGA_TEST_FIGHTER_PROBE`, `OPGA_TEST_GIMMICK_PROBE`) in 17.9 item 15, those of phase 6
(`OPGA_TEST_CHARA_PROBE`, the entry keys `p1=<mod>:<name>` and `p1costume=<costume id>`, the force
`esoteric:p1@frames=N`) in 17.10 item 18, those of phase 9 (`OPGA_TEST_STATUS_PROBE`, `OPGA_TEST_ITEM_PROBE`,
`OPGA_TEST_HUD_PROBE`, `p1support=<mod>:<name>` and the forces `status:`, `hit:`, `item_effect:`, `item:`, `pickup:`,
`release:`, `support:`, `seed:`, `hp:`) in 17.11 item 2. A game case starts at
the scene it tests instead of walking the menus: `OPGA_TEST_ENTER=versus` (or `versus:stage=<mod>:<name>`,
`fighter_select`, `stage_select`, `training`, `main_menu`, `captain_select`) enters it through the game's own scene
router and `OPGA_TEST_FORCE=ko:p2@p1hits=5` ends the round (`docs/test-entry.md`). Each run uses a user data folder of
its own through `OPGA_TEST_USER_DATA_DIR` (test runs only), so `build/native/UserData` and its memory card are never
touched.

The relocation map `projects/opga/tables.toml` (the per-id tables, bounds and id tests the translator rewrites for
extended ids) has `node tools/check-tables.mjs`, which checks every row against `main.dol` in about a second.
`node tools/gci-check.mjs <file>` checks a memory-card save against the vanilla rules (size, header, checksum, every id
field and state in its vanilla range) and writes nothing. `tools/build.ps1 -TableGuard` builds a developer variant into
`build/guard` that tests every load and store the map could have missed; `node tools/mods-check.mjs guard` runs it.
Checks come in tiers: a change runs the **fast tier** (build, ctest, `dotnet test` when the translator changed,
check-tables, check-sites, the m1 gate, the headless `mods-check` cases and the game cases it touches); a finished
phase of the mod system runs the **phase tier** once (the fast tier, every game case the phase added, the existing
cases of the areas it touched and `mods-check guard`); a release, and the end of the mod system work, runs the **full
tier** (also `mods-check all`, the credits, cli and controls checks and the m3 / m10 gates).

### Layout

| Path | What |
|---|---|
| `translator/` | C# translator: DOL → IR/SSA → one C++ function per guest function |
| `runtime/` | C++ runtime: HLE of the Dolphin SDK parts the game needs (OS, DVD, VI, GX, PAD, AI / DSP, AR / ARQ, CARD), the GameCube AX microcode mixer, game-specific HLE in `runtime/src/hle/opga/` |
| `third_party/aurora/` | aurora (GX / VI rendering and the window on WebGPU through Dawn; PAD, SI, CARD and ARAM; input and audio output through SDL3), configured for GameCube |
| `projects/opga/recomp.yml` | translator manifest: DOL hash, memory, SDA bases, entry, function map |
| `projects/opga/MAP.txt` | generated function map (Ghidra starts + Dolphin SDK signatures + thunk families) |
| `projects/opga/map_config.json` | SDK spans, fixed boot symbols and loop splits that are not function starts, with the evidence for each |
| `projects/opga/sdk_names.tsv` | SDK names given by hand from the game's code (`ADDR<TAB>Name<TAB>evidence`) |
| `projects/opga/rebind_overrides.tsv` | manual SDK address overrides (`MKWADDR<TAB>OPGAADDR\|unbound<TAB>note`) |
| `projects/opga/rebind_report.md` | generated: mapped / unbound / TODO runtime addresses |
| `projects/mkwii-reference/MAP.txt` | reference SDK symbol map, used only to rebind the runtime's SDK addresses |
| `tools/` | build, run, map, rebind, status and milestone gate scripts (developer checkout); the mod checks and the modder tools `hsdc.mjs` (stage collision), `objreg.mjs` (stage setup files), `chara-status.mjs` (a fighter's `_status.bin`), `spd.mjs` (a support's `.spd`), `gci-check.mjs` |
| `launcher/` | the player setup and launcher: GameCube disc check, local build with a bundled toolchain, install, launch |
| `docs/` | design notes ([reference-study.md](docs/reference-study.md)) and the README banner |
| `generated/`, `build/` | outputs, never committed: they contain translated game code |

## FAQ

**Is this an emulator?**
No. Everything is compiled to native code before you press play. At run time nothing emulates a GameCube CPU or GPU.

**Do you provide the game or a prebuilt executable?**
No. The translated code is derived from the game, so it is never committed or released. You build it from your own dump.

**Which game version works?**
Only the NTSC-U release `GOQEAF`. Translating another executable against this manifest would give a subtly broken game.

**Does it run on Linux or macOS?**
Both are supported: the Linux AppImages (x86_64, aarch64) are published with each release, and the macOS setup (`.pkg`,
`.run`) is added to it once its build succeeds. So far the game itself has only been built and played on Windows, so
reports from Linux and macOS are welcome.

**The game crashed or stopped with an error.**
Errors are loud on purpose. Open an issue with `build/logs/run.log` (or the log in the user data folder) attached.

**Will you fix original bugs?**
No. Behaviour identical to the original game on real hardware is the goal. Report only things where this build differs
from the game.

**Is it done?**
Every milestone in [STATUS.md](STATUS.md) is done; what is left there is clean-up. Not every mode, stage and character
has been played through yet, so reports from the parts not listed above are welcome.

## Other recompilations of this game

**[Grand Adventure+ Recomp](https://github.com/SGTgopher/Grand-Adventure-Plus-Recomp)** by
[SGTgopher](https://github.com/SGTgopher): a separate recompilation to C, for Windows. According to its documentation
(version 0.1.2), it has these things that this project doesn't have yet:

- **The [Grand Adventure+](https://github.com/SGTgopher/Grand-Adventure-Plus) mod**: plays 0.163.0 and the Saving Ace
  edition 0.163.1 besides the stock game, with Japanese or English voices and a choice of opening movie. These need
  your own discs of other games in the series as well.
- **A launcher for settings and saves**: picks the game and the display settings before the start, keeps up to five named
  save files, and imports Dolphin's raw memory cards.
- **Anime Colors**: a ready-made recolour of the game's textures, based on the texture mod by Remote_Performer2021.

## AI usage

AI coding tools were used during development of this project. Game behaviour is checked against the original game
running in Dolphin.

## Credits

- **[WiiCompiled](https://github.com/patchzyy/wiicompiled)** - the basis of this project: its translator, runtime,
  aurora fork and setup (`launcher/`) were taken as the starting point, through the One Piece Unlimited Cruise and
  Unlimited Adventure recompilations, and adjusted for this game and the GameCube. GPL-3.0.
- **[aurora](https://github.com/encounter/aurora)** - the GX rendering / windowing / GameCube SDK backend. MIT.
- **[Dawn](https://dawn.googlesource.com/dawn)** - Google's WebGPU implementation behind aurora's Direct3D, Vulkan,
  Metal and OpenGL backends.
- **[Dolphin Emulator](https://github.com/dolphin-emu/dolphin)** - the reference for GameCube hardware behaviour, the SDK
  signature database used to name SDK functions, and the source of the free DSP coefficient ROM bundled with the
  runtime.

Bundled third-party components and their licenses are listed in [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md).

## License

One Piece: Grand Recompilation is free software: you can redistribute it and/or modify it under the terms
of the [GNU General Public License, version 3](LICENSE) as published by the Free Software Foundation.

It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

Not affiliated with, endorsed by, or associated with Nintendo, Bandai Namco, Ganbarion, Eiichiro Oda, Shueisha, Toei
Animation or CRI Middleware. One Piece is a trademark of its respective owners. No game code, assets or other
intellectual property of those companies is contained in, distributed with, or obtainable through this project.
