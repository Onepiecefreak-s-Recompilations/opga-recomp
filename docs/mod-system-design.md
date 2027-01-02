# Mod system: design

Status: phases 0-6 and 9 are built: phase 0 (the substrate, 18.1), phase 1 (the frame), phase 2 (data) (2026-12-31),
phase 3 (scripts and services), phase 4 (saves and ids), phase 5 (stages) and phase 6 (characters) (2027-01-01) and
phase 9 (status effects and items, 2027-01-02), branch `feature/mod-system`; where they differ from the sections below,
17.4, 17.5, 17.6, 17.7, 17.8, 17.9, 17.10 and 17.11 list it. Phases 7 and 8 are design only (deferred by the user). The reverse-engineering research
is closed (18.2): its results are in the body, in `projects/opga/tables.toml` and in the hook catalogue of Appendix A;
the checks it leaves for the implementation are listed in 18.2. It answers STATUS item I8 ("optional launcher with
settings and mods") for the mod half.

Game facts come from the OPGA vault (`wiki/` in the workspace) and are cited as *(vault: page)*. Runtime facts are
cited as `path:line` in this repository. No statement is marked **(verify)** any more; what still needs a run in the
game is marked "later (implementation check)" and listed in 18.2.

---

## 1. The problem in one paragraph

A mod that hooks a native function to replace or extend it collides with every other mod that hooks the same
function: whoever hooks last decides, and the others break without notice. The runtime has the same problem inside
itself today. Its override system (`PPC_NATIVE_OVERRIDE`, `REGISTER_NATIVE_*`, about 280 registrations in 41 files)
allows one native per guest address and never calls the loser (`runtime/src/abi_bridge.cpp:101-143,456-474`), so its
own modules already chain each other by hand where they share a function
(`runtime/src/hle/opga/adventure_save_hooks.h:1-23`).

This design therefore **replaces the existing override and hook systems completely** with one mechanism used by
everybody, from the SDK layer through the runtime's own features to user mods (section 9). On top of it, mods get
typed systems instead of raw hooks: a virtual file system, content registries, structured patches, and a catalogue of
hook points whose combination rules are fixed in advance, so that any number of mods on the same hook point give one
defined result.

## 2. Facts the design rests on

| Fact | Consequence for mods | Source |
|---|---|---|
| Files are found **by path**. `80252FB0` mounts `oga2.apf` into a flat list (lower-case path, block, size, char sum); `80252DD4(path)` looks a path up; the file open `80299D7C` asks the archive first, then the disc. Only one archive is mounted. | One lookup function decides where every game file comes from: a virtual file system can sit there. A loose disc file with an archive path is never read, because the archive is asked first. | vault: references/fsm |
| The disc layer already rebuilds the FST, keeps replaced files and appends new ones past the disc end (`runtime/src/hle/storage/dvd.cpp:511-656`); `ReadDisc` maps disc offsets to host files (`dvd.cpp:363-408`). | Virtual (composed) archive files can be served at the DVD layer without touching game code. | runtime |
| Packs (`.pac`) are FSM archives of typed entries (1 model, 2 animation, 4/5/6 sound, 7 texture group, 0x1A camera path, 0x20-0x2F per-screen callbacks). Compression 0 stored, 3 LZ, 7 zlib. | Mods can edit single entries of a pack; the loader re-packs (stored) so mod authors never compress. | vault: references/fsm, references/menu-asset-formats |
| The disc holds only `oga2.apf`, `oga_bgm.afs` (878 ADX, stream id 0x8000+n), `eventeng.afs` (1,409 ADX, id 0xA000+n), two SFD movies and the banner. | Sounds are AFS entries; new sounds are appended AFS entries in a virtual AFS. | vault: entities/disc-layout, references/afs |
| Content is sized in code: 24 characters (code table `0x802EF490`, many per-id tables), at most 5 costumes, 54 supports, 125 belonging records, 20 selectable stages, 34 stage hook records, 5 captains, 16 areas, 15 ports x 8 events, 16 special games, 266 cards. | New content cannot simply get id 24, 20, 54 ... in the vanilla tables: dozens of tables and loops would overflow. The translator relocates and widens them (section 8.3). Costumes are not widened: they get their own hook points (12.2.8). | vault: references/character-ids, entities/stage-select, entities/grand-adventure |
| The save record is 0x2218 bytes of arrays packed back to back; 89 accessors (`80073C14`-`80076F0C`) use constant offsets; a record whose first word is not 0x2218 is refused. | The memory-card save cannot grow. Mod progress lives in a separate store (section 13). | vault: entities/save-record |
| The game has no menu text renderer: every label and every dialogue line is a texture (group, index), records at `802CC200`. | Mods need a text-to-texture service, or every new word is a hand-made texture. | vault: references/menu-texture-groups, references/adventure-map-scripts |
| Screen positions of menu sprites are constants in code, not in data. | Moving vanilla menu elements needs a layout hook, not a data edit. | vault: references/menu-asset-formats |
| Host code can read and write guest memory and call guest functions (`runtime/src/hle/opga/guest_call.h:17-88`); there is no host allocator into the game heap; room is made by raising ArenaLo at boot (`runtime/src/system_bridge.cpp:465-481`). `Memory::Config` accepts extra regions (`runtime/src/memory.cpp:443-473`). | Mod data that the game must read (extended tables, thunks) needs its own guest region. | runtime |
| An indirect call to an unregistered guest address is fatal (`abi_bridge.cpp:260-289`). The translator turns every call to an address without a native at build time into a static direct call (`translator/src/Translator.Core/Build/TranslatedBuildShardEmitter.cs:126-156`). | Hook points must be known when the game is translated, and callbacks the game calls through pointers (stage hooks, pack handlers, task processes) can reach host code only through guest addresses known at boot (sections 9.1, 9.5). | runtime |
| Today's override system: 279 registrations: 226 SDK replacements (OS, GX, VI, AX, DVD, CARD, PAD, AR, MusyX `sal`, C stdio) and 53 in game modules (mouse menus 17, cheats menu 9, menu pictures 7, adventure save 6, quick start 4, credits 3, stream stop, sound mode, heap watch 2 each, model outline 1); the translator finds them by regex in the runtime source (`translator/src/Translator.Core/GeneratedMarkers.cs:60-95`); modules are switched off with `OPGA_HLE_<X>=0` (`runtime/src/hle/opga/opga_hle_switch.h`). | Everything to port onto the new substrate (section 17). | runtime (counted 2026-12-29) |
| aurora's texture replacement supports priorities and virtual file sources (`third_party/aurora/include/aurora/texture.hpp:46-105`); bundled packs already layer under user packs (`runtime/src/button_prompts.cpp:740-756`). | Texture mods need almost no new code. | runtime |
| One SDL audio stream fed by the game's own AX mix (`runtime/src/hle/audio/audio.cpp:76-111`); no host mixer bus. | New sounds go through the game's own ADX/MusyX path, not a host mixer. | runtime |
| The executable is compiled on the player's machine (`launcher/README.md:96-118`), one static binary that exports nothing; there is no plugin or scripting engine. | Native DLL mods would need a stable exported ABI and still could not hook direct calls. Code mods use an embedded script VM. | runtime |

## 3. Principles

1. **One mechanism for everybody.** SDK replacements, the runtime's integrated fixes, its optional features (cheats
   menu, mouse menus, auto save ...) and user mods all use the same hook substrate and the same combination rules. The
   old override macros, the dispatch priorities and the per-module environment switches of the features are removed,
   not kept beside it. Some runtime changes stay integrated in the runtime and never become mods (section 9.6.1).
2. **Mods never hook addresses.** Hook sites are declared in one manifest that the translator reads (section 9.1); each
   is a named hook point with fixed combination rules. A mod that needs a new hook point gets it by a runtime release,
   not by patching.
3. **Data first, scripts second.** Everything the game already reads from files (packs, event tables, dialogue, audio)
   is modded as data through the virtual file system and structured patches. Scripts are for behaviour the game has
   only in code (stage logic, AI, rules, menus).
4. **Finest-grained merging.** Two mods conflict only when they change the same thing: the same pack entry, the same
   table row and column, the same registry field, the same exclusive hook key. Different entries of one pack, different
   rows of one table, different fields of one character merge without a conflict.
5. **Every conflict is reported, none is silent.** The result of a load is deterministic for a given mod list and
   order, and every overridden value is listed in the conflict report.
6. **String ids outside, numbers inside.** Mods name content with namespaced ids (`luffy-plus:gear-luffy`,
   `vanilla:zor`). Numeric ids are assigned at load time and never stored in the memory card.
7. **The memory card stays vanilla.** A save written with mods loads in the game without mods and in Dolphin. Mod
   progress goes to a mod save store beside it.
8. **New content has its own id everywhere.** A new fighter, stage, support or campaign is an extended id in the
   engine itself: the translator relocates every per-id table to a larger copy, widens every bound check and turns
   every hard-coded id test into data (section 8.3). Nothing borrows a vanilla slot; a vanilla `base` only supplies
   default data.
9. **Fail soft.** A broken mod is disabled with a message; a missing asset falls back to the content's base, or to vanilla content; a script error
   disables that script, logs it and the game goes on.

## 4. Architecture

```
                       +-------------------------------------------------------------+
  mods/<id>/mod.toml   |                       Mod Loader (boot)                     |
  files/ patches/      |  discover -> validate -> order -> compose -> registries ->  |
  content/ scripts/    |  thunks -> subscriptions -> freeze  (before the game runs)  |
  textures/ lang/      +----+-----------+-------------+-------------+-----------+----+
                            |           |             |             |           |
              +-------------v--+  +-----v------+  +---v--------+  +-v-------+  +v-----------+
              | Virtual File   |  | Registries |  | Hook Hub   |  | Script  |  | Services   |
              | System         |  | (content)  |  | (chains,   |  | host    |  | text, sound|
              | apf / afs /    |  | ids, rows  |  | rules,     |  | (Luau)  |  | mod RAM,   |
              | nxd / disc /   |  | relocation |  | thunks)    |  |         |  | mod saves, |
              | textures       |  |            |  |            |  |         |  | options    |
              +-------+--------+  +-----+------+  +-----+------+  +----+----+  +-----+------+
                      |                 |               |              |             |
   bundled mods (C++, same API): cheats-menu, mouse-menus, adventure-autosave ...  (integrated fixes: 9.6.1)
                      |                 |               |              |             |
  ====================|=================|===============|==============|=============|=======
                 hook sites (projects/opga/sites.toml -> translator):  platform | wrap | thunk
  ---------------------------------------------------------------------------------------------
     platform providers (SDK HLE: OS, GX, VI, AX, DVD, CARD, PAD, AR)  |  translated game code
```

- **Hook sites**: the only place where host code meets guest code. Declared in `projects/opga/sites.toml` and
  emitted by the translator, in three kinds: `platform` (SDK replacement, bound at link time), `wrap` (game function
  with a hook chain), `thunk` (guest addresses the game may call through pointers) (section 9.1).
- **Mod Loader**: runs at start-up, before the Hook Hub freezes and before any guest code runs. Changing the mod set
  needs a restart.
- **Bundled modules**: the runtime's current game features, rewritten as mods in C++ against the same API and listed on
  the Mods page like any other mod (section 9.6).
- **Virtual File System (VFS)**: every byte the game reads from the disc goes through it (section 6).
- **Registries**: one per content kind; they own the id model and the extended tables (section 8).
- **Hook Hub**: subscriber chains per hook point and their combination rules (section 9).
- **Script host**: embedded Luau, one sandboxed VM per mod (section 10).
- **Services**: shared tools every system uses: text rendering, sound conversion, mod RAM, the mod save store,
  per-mod options (section 11).

## 5. Folder structure, manifest, load order

### 5.1 Install layout

The installed game is `<install>\game\opga-recomp.exe` with `assets\DATA\` beside it (`launcher/README.md:96-118`).
Mods live in `<install>\game\mods\` (a `[paths] mods_root` key can move it; portable installs keep it under the
portable root). Per-user state stays in the user data folder, which uninstalling and updating never touch. As built
in phase 1 (17.5 items 1-4): there is no `load_order.toml`; the enabled user mods and their order are
`Config.toml` `[mods] enabled`, the bundled mods that are off `[mods] disabled`, and `[paths] mods_root` (relative to
`Config.toml`) moves the folder from its default `<executable dir>/mods`. A `.opgamod` is listed but not loaded yet.

```
<install>/game/
  opga-recomp.exe
  assets/DATA/                      extracted disc (unchanged)
  mods/
    <mod-id>/                       a mod as a folder (the folder name is the id, 17.5 item 3) ...
    <mod-id>.opgamod                ... or the same tree as a zip (not loaded in phase 1)

<user data>/                        %LOCALAPPDATA%\One Piece Grand Recompilation
  Config.toml                       [mods] enabled / disabled, [paths] mods_root (written by the Mods page)
  USA/Card A/                       vanilla GCI saves (unchanged)
  USA/ModSaves/Card A/<save>/       mod save store (section 13)
  Cache/mods/<set-hash>/            composed packs, converted audio and textures
  Logs/mods-report.md               load report: order, overrides, conflicts, errors
```

### 5.2 Mod folder

Every folder is optional except `mod.toml`.

```
<mod-id>/
  mod.toml                    manifest
  files/                      whole-file replacement and new files, by game path
    oga2.apf/                 paths inside the archive, e.g. oga2.apf/chara/luf_1p_a.pac
    oga_bgm.afs/              entries by name or index, e.g. oga_bgm.afs/0123.adx, oga_bgm.afs/@bgm_battle01.adx
    eventeng.afs/
    movie/oga2op.sfd          plain disc files
  packs/                      entry-level edits of packs (section 7.1)
    oga2.apf/chara/luf_1p_a.pac/
      pack.toml               entry list: add / replace / remove, entry type and key words
      luf_status.bin          entry data
  patches/                    structured edits of data tables and of main.dol tables (section 7.2)
    *.patch.toml
  content/                    new content and edits of vanilla content, by registry (section 8)
    characters/<name>/character.toml (+ assets)
    stages/<name>/stage.toml
    supports/  belongings/  music/  sounds/  cards/  special_games/
    statuses/  item_effects/  items/  hazards/     (section 12.8)
    adventures/<campaign>/campaign.toml, areas/, events/, dialogue/
    menus/*.menu.toml
    remove.toml               vanilla content this mod hides (section 7.3)
  scripts/                    Luau; entry point named in mod.toml
  textures/                   aurora texture packs, Dolphin naming (tex1_WxH_..._fmt.png|.dds)
  lang/en.toml                strings for the text service (section 11.1)
  options.toml                user options shown on the Mods page
  README.md, icon.png         shown on the Mods page
```

### 5.3 Manifest

```toml
[mod]
id = "gear-luffy"                 # [a-z0-9-], unique, becomes the namespace
name = "Gear Luffy"
version = "1.2.0"                 # semver
authors = ["..."]
api = "1"                         # mod API major version (section 15)
game = "GOQEAF"                   # only NTSC-U for now

[dependencies]
"core-ui-kit" = ">=0.3"           # must be present and loaded first

[order]
after = ["hd-textures"]           # soft ordering, used if both are present
before = []

[conflicts]
"other-luffy-mod" = "both replace Luffy's moveset"

[scripts]
entry = "scripts/main.luau"

[capabilities]                    # shown to the user; anything not listed is refused
scripts = true
memory_raw = false                # raw guest memory access (section 10.3)
save = true                       # uses the mod save store
input_host = false                # keyboard keys bound to no GameCube control (section 10.5)
settings_write = false            # changes the game's own Options (Appendix A.7)
card_errors = false               # may answer memory-card error texts (Appendix A.5)
```

### 5.4 Discovery and order

1. Read `mods/*/mod.toml` and `mods/*.opgamod`. Reject a mod whose `api` major differs, whose id repeats, or whose
   manifest does not parse; it shows up on the Mods page as an error.
2. Take the enabled set and the user order from `load_order.toml`; new mods are appended disabled.
3. Sort: dependencies first, then `after` / `before`, then the user order (a stable topological sort). A cycle or a
   missing dependency disables the mods involved.
4. Compose (sections 6-8) in that order. **Later in the order wins** where something is exclusive.
5. Hash the ordered list of (id, version, file hashes) into the *set hash*. The composed output is cached under
   `Cache/mods/<set-hash>/`; an unchanged set starts as fast as without mods.
6. Write `Logs/mods-report.md`, hand out thunks, subscribe every bundled module and mod, then freeze the Hook Hub
   (section 9.3). Guest code starts only after the freeze.

As built in phase 1 (17.5 items 1-13): step 1 rejects a `.opgamod` (not loaded yet) and a folder whose name is not
the id; step 2 reads `Config.toml` `[mods] enabled`, and a mod it does not list is `new` (off); the states are error /
new / off / on; conflicts are judged before dependencies, dependency and `after` / `before` edges form cycles alike,
and the sort takes, among the mods that are ready, the earliest in the user order. Step 5 hashes each file's path,
size and time instead of its contents. In step 6 a user mod that is on gets a `Tier::User` owner but no subscription
until phase 3 (since phase 3 its scripts subscribe through that owner, 17.7 item 6).

### 5.5 Conflict model

| What two mods touch | Result |
|---|---|
| different files, entries, rows, fields | merged, no report |
| the same whole file in `files/` | later mod wins, reported as an override |
| the same pack entry, table cell or registry field | later mod wins, reported as an override |
| one replaces a whole file, another edits entries of it | the edit applies on top of the replacement, reported |
| events and filters on one hook point | all run, combined by the hook's rule (section 9.3) |
| the same exclusive hook key (one stage's logic, one fighter's AI) | the owner of the content holds it; a second claim needs `override = true` and is reported; two overrides: later wins, reported as a conflict |
| a declared `[conflicts]` pair both enabled | both are kept off until the user disables one |
| an edit to content another mod removed | the edit is dropped, reported |

## 6. Virtual file system

### 6.1 Layers

The VFS answers "which bytes does path P have" by looking through layers, top first:

1. **Scoped layers** (active only inside a scope: one battle fighter, one stage, one campaign; section 6.4)
2. **Mod layers**, one per mod, in load order (top = last)
3. **Vanilla** (the extracted disc, unchanged)

Each layer can *add* a file, *replace* a file, *edit entries* of a pack (section 7.1), or *remove* a file (a removed
file looks missing, which the game treats as it would on a disc: avoid this for files the game always loads; prefer
hiding the content, section 7.3).

### 6.2 Composed archives at the DVD layer

The game keeps reading `oga2.apf`, `oga_bgm.afs` and `eventeng.afs` with its own code. The runtime serves them as
**composed files**:

- **oga2.apf**: the loader writes a new FSM node table that lists vanilla entries, replaced entries and new entries,
  stored (method 0): the mount `80252FB0` unpacks the table with the generic chunk decoder `8024FB6C`, which takes
  method 0 (vault: references/fsm, "Writing a node table"; tested by rebuilding the disc's table byte for byte and
  reading an extended one with a port of the walk `802520C0` and the lookup `80252DD4`). The writer emits per directory
  the files first, then the subdirectories in pre-order; directory nodes carry the index of the next sibling and
  files + subdirectories as count; names padded to 4 bytes with their offsets; header counts and `tableSize` (0x20 +
  table) rewritten. The stored table moves the data area from 0x5800 to 0xB800 (vanilla nodes), but blocks count from
  the data area, so unchanged entries keep their block numbers: the composed file is header + table, then the vanilla
  data from 0x5800 on, then new and changed data from block 0x31741 (the end of the vanilla data). A replaced entry
  rewrites its node's block and size; a new path is a new node. The disc layer serves the composed file through the
  existing replacement path (`dvd.cpp:532-582` already places grown or added files), with a range map instead of one
  host file: each range comes from the vanilla file, a mod file or the cache. Limits the writer checks: paths of at
  most 63 characters, no duplicate paths (the first match in walk order wins), offsets below 2 GiB. It also checks
  the boot headroom (vault: references/fsm, "Boot headroom"). The list costs 0x4C bytes per file in heap 1, which
  `InitSystem` `8007F018` makes current for the mount; it is 0x1C0000 bytes and is shared with MusyX, the stream work
  blocks and `PrjRoot::Create` `80072B38`. 0x2F000 bytes (192,512) of it stay free after the vanilla boot: a
  recompilation run logged that, equal to the vault's replay, and a composed archive of +2,000 files left 0x9E40,
  exactly 2,000 x 0x4C less, and still booted (task R1e; vault: references/fsm, "Boot headroom"). That is enough for
  about 2,480 added files, and the writer keeps a margin below that. Past that, `LsStream::Init` `80234490` or the base sound score fails and the boot crashes. Each
  sibling directory before the current one along the walk `802520C0` costs one 0x90-byte stack frame on the 64 KiB
  boot stack: the walk starts at `r1` = 0x8040E138, about 449 levels fit, and the writer allows 300 so interrupt
  handlers keep room (measured with a painted stack: a 300-directory sibling chain took 318 frames of exactly 0x90
  bytes and left 18,888 bytes; vault: references/fsm). When a composed archive passes a limit the runtime does not refuse it. It wraps the mount
  `80252FB0`, sets the mount's alloc / free hook words `0x80356708` / `0x8035670C` to the mod-RAM allocator
  (section 11.3) for that call, and clears them after. The list and the mount's buffers then live in mod RAM and
  heap 1 keeps its vanilla headroom. A walk deeper than 300 levels is filled by a host walk of the same list. No
  hook in game code is needed for archives inside the limits; wrapping `80252DD4` (section 6.3) stays for dynamic
  lookups only.
- **AFS files**: the writer rewrites header and name table with replaced and appended entries (format in vault:
  references/afs, "Writing an AFS"). CRI's loader keeps only the sector of entry 0 and every entry's size in sectors
  (`adxf_GetPtStat` `802AA258`) and computes an entry's place as the sum of the earlier sizes (`802A883C`), so the
  composed file lays all entries back to back, each starting on the sector after the previous one; a replaced entry
  of another size moves all later ranges, and entry 0 moves back when the header outgrows 0x2000 / 0x3000 bytes
  (1,022 / 1,534 entries). Appended entries get the next indexes, so new streams have ids `0x8000 + n` from 0x836E
  and `0xA000 + n` from 0xA581. The only index check is CRI's against the count in the composed header; no game code
  compares an id with the vanilla counts (vault: references/afs). The limit is 0x2000 entries per file: the id decode
  of `80232FC0` gives indexes 0-0x1FFF, and the ptinfo buffers of `80234490` hold 0x2001 entries; each entry stays
  below 128 MiB. The name table is written for tools only; the game never reads it.
- **`.nxd` banks** (equal-sized packs, read by `801552B4` / `80155440`, vault: references/fsm, "Readers and slot
  indexes"): the writer appends slots, each a pack padded to the bank's slot size. A bank has no header; a slot sits
  at index * slot size, and no reader checks the index against the vanilla slot count (133 / 137 / 515 / 266 / 120).
  So an appended slot loads as soon as something produces its index:
  - Dialogue (section 12.5): rows appended to `btlevetbl.tbl` select slots appended to `nex_pac_list.nxd`. `8018A578`
    takes both the row count and the slot size from that table, so no code changes (vault:
    references/fsm).
  - Speaker faces (`eventface.nxd`): the index comes from the speaker formula in `8018A7AC` (speaker * 5 + face below
    0x18; speakers 0x18-0x4F through the 56-entry jump table `0x80348A04`, `cmplwi 0x37` at `8018A918`; a copy at
    `8018B6FC` with table `0x80348B04`). Both switches are `[[unmapped]]`: new speakers need a hook on `8018A7AC`
    that returns their slot (vault: references/fsm).
  - Gallery pictures: character id * 5 + picture; `TreasureGallery::LoadPicture` `801DDD8C` takes the id from the
    24-entry table at `0x80318988` (character ids in Treasure slot order). A new character (extended ids start at 0x20, 8.2) would index slot
    0xA0 or higher, past the vanilla 120, so the gallery needs a hook that maps a fighter to its own slot rather than more
    rows (vault: references/fsm).
  - Cards: the global card number = set start + index, from two per-set arrays in small data (`0x803FD1F8` counts,
    `0x803FD200` starts, 77 `r2` sites in the Card menu). They are relocated `[[table]]` rows of section 8.3; a third
    set starting at 266 reads appended slots without a reader change, while the album's two-set logic and the
    record's two bit blocks need hooks (vault: references/fsm, entities/card-collection).
  - Loot pictures: the loot id of the reward rows (vault: references/fsm).
- **Plain disc files** (`movie/*.sfd`, `opening.bnr`): replaced in the disc layer. The VFS registers a mod's `files/`
  in the disc index the way the extracted disc is registered (`ScanDirectory` in `runtime/src/hle/storage/dvd.cpp`).
  The runtime had a disc overlay (`[paths] overlay_roots`) for this; it was removed on 2026-12-30, so mod files reach
  the game only through the mod system.

Because the game never sees anything but its own formats, this needs **no hook in game code** for static edits.

As built in phase 2 (17.6 items 2-10): `oga2.apf`, both AFS files and the five `.nxd` banks are range maps served by
`dvd.cpp`, with the mod paths of 17.6 item 3. The limits are checked, but a composed archive past one is **refused**
(an error, and the archive is served as it is): the mod-RAM mount described above is not built. Phase 3 dropped it
(F15, 17.7 item 1), so the refusal stays. The file limit is 3,762 files (1,362 + 2,400, a margin below the replay's
2,481). Bank slots can be replaced as well as appended, and the padding of a slot is a zero gap of the range map.

### 6.3 Path lookup hook

Two runtime wrappers make the VFS dynamic: `80252DD4` (archive lookup) and `80299D7C` (file open) *(vault: references/fsm)*. They let the VFS:

- resolve scoped layers (the same path gives different data for player 1 and player 2, section 6.4);
- serve paths that do not exist in the archive at all (new fighters' `chara/<code>_...` names);
- count misses, so the report can list files a mod expected but the game never asked for.

Every file in a composed archive also has a unique internal name, so a scoped variant is just another entry the
lookup can return.

As built in phase 2 (17.6 item 21): neither wrapper exists, and none was needed. Every static edit of phase 2 is in
the composed files, which the game's own walk and lookup read. Scoped layers, paths served at run time and counting
misses are still design.

### 6.4 Scopes

A scope is a context the runtime knows from its own hooks: `battle`, `fighter[0..3]`, `stage`, `campaign`,
`screen:<id>`. A mod's content can attach files to a scope; for example a costume variant that only one player's copy of a fighter
should load. A new fighter needs no scope for its own files: it has its own code, so its paths are its own
(`chara/<code>_...`, section 8.3). Scopes are entered and
left by Hook Hub events, so a scope can never leak past a battle or a screen.

### 6.5 Textures

`textures/` folders are registered with aurora as virtual replacement sources, one per mod, priority = load order
(`texture.hpp:46-105`). The user's own `texture_replacements` stay above all mods (priority 0 for the user, mods
below), so a user pack still wins. The Dolphin naming means packs made for Dolphin work unchanged
(vault: references/button-prompt-textures, references/title-logo-textures).

As built in phase 1 (17.5 item 18): a mod's priority is `-1000 + position` (0 for the first mod that is on, so later
mods win), below the user's folder (0) and the bundled button prompts (-1). Mod textures load whether or not
`[video] texture_replacements` is on, and only for a mod that has a `textures/` folder.

## 7. Editing and removing existing content

### 7.1 Pack entry edits

`packs/<archive path>/pack.toml`:

```toml
[[entry]]
name = "luf_status.bin"          # match by entry name ...
op = "replace"                   # add | replace | remove | patch
file = "luf_status.bin"

[[entry]]
index = 3                        # ... or by index when names repeat
op = "patch"
patch = [ { offset = 0x120, u16 = 1200 } ]   # small binary edits, merged per byte range

[[entry]]
name = "my_extra.tpl"
op = "add"
type = 7                         # entry type (vault: references/menu-asset-formats)
keys = [7, 0x30, 0, 12]          # key words 1-4: type, group or slot, base, count or role
file = "my_extra.tpl"
```

The loader rebuilds the pack (stored entries; the decoder handles method 0, `80251F54`, vault: references/fsm) into the
cache. Two mods editing different entries merge; byte patches on one entry merge per non-overlapping range.

As built in phase 2 (17.6 items 8-10): the folder is `packs/oga2.apf/<pack path>/pack.toml`, and a slot of a `.nxd`
bank is `packs/oga2.apf/<bank>/<slot>/pack.toml` (other `packs/<x>/` folders are a warning). `index` counts the file
nodes only, `bytes` takes a hex string or an array, and `repeat` repeats a value. Unchanged entries keep their chunk
byte for byte; only replaced, patched and added entries are stored chunks.

### 7.2 Structured table patches

Many tables the game reads are data inside packs (event rows, routes, dialogue rows) or inside `main.dol` (character
stats, stage music, arena ladder). Mods edit them by **named schema**, not by offset:

```toml
# patches/arena.patch.toml
[[table]]
schema = "arena.ladder"          # 0x802EFCC0, 100 places x 10 (vault: entities/arena-mode)
row = 37
set = { opponent = "vanilla:krk", level = 60 }

[[table]]
schema = "stage.music"           # 0x802EE1B0, one halfword per stage id (vault: entities/battle-flow-and-hud)
key = "vanilla:arb_0"
set = { track = "gear-luffy:boss-theme" }
```

Each schema is defined once in the runtime (`runtime/src/mods/schemas/*.toml`): where the table is (pack entry or guest
address), row size, columns with types, and how string ids map to numbers. `main.dol` tables are edited in guest RAM
after the DOL is loaded and before the game reads them, which gives the same result as a DOL patch without touching the
pinned `main.dol` (`projects/opga/recomp.yml:17-19`). For a table the translator relocates (section 8.3) the edits land
in the relocated copy, which the game reads; the vanilla original stays untouched. Merging is per cell.

Schemas are the place where the reverse-engineering work becomes moddable: every table the vault documents can get a
schema, and a schema can be added in any runtime release without changing the mod API.

As built in phase 2 (17.6 items 11-15): four `main.dol` schemas (`stage.music`, `arena.ladder`,
`character.start_stats`, `character.start_exp`), embedded at build time. The patches apply right after
`InitializeDataSections` copies the DOL into guest RAM. The example above does not run as written: `arb_0` is not a
stage id (the codes are `arb_a` / `arb_b`), the ladder's column is `character`, not `opponent`, and an id such as
`gear-luffy:boss-theme` is a registry id, which comes in phase 4. Phase 2 takes `vanilla:<name>` and numbers. Schemas
in pack entries parse but are refused, and tables the translator relocates come in phase 4.

### 7.3 Removing content

Removing means **hiding**, not deleting files, because other content may still reference them:

```toml
# content/remove.toml
characters = ["vanilla:wpo"]          # not shown in selects, random pools, the Arena ladder ...
stages = ["vanilla:sou"]
menu_entries = ["top.card_collection"]
adventure_events = [ { campaign = "vanilla:luf", area = "C", port = 2, event = 1 } ]
```

A registry entry has a `visible` flag that selects, random draws, unlock notices and condition tables respect. The
loader checks references: a Grand Adventure battle against a removed fighter falls back to the fighter's base (or a vanilla
fighter the mod names) or is reported as an error, never a crash. Vanilla save data of hidden content is kept untouched.

As built in phase 2 (17.6 items 16-18): only `menu_entries` is read, for the lists `menu.top` and
`menu.grand_battle`. `characters`, `stages` and `adventure_events` are warnings until their phases, and so are
unknown keys. The files of all mods that are on are merged as a union, and a union that would hide every entry of a
list is refused. Hiding never writes the save record.

## 8. Registries and the id model

### 8.1 Registries

| Registry | Vanilla entries | Key fields | Vault page |
|---|---|---|---|
| `character` | 24 (`luf` .. `zef`) | code, names, costumes (entries of the `costume` registry below, 12.2.8), files (12.2), stats, supports, voice set (12.2.5), AI profile (12.2.6; not built, 17.10 item 20), command chart, menu pictures, unlock, `save_fallback` (13), the value fields `support_class` and `duck_race_mount`, the quirk and AI flags (tables below; rows in 8.3), `pirate` / `male` (below) | references/character-ids, references/command-charts |
| `costume` | per character: 5 slots for Luffy, Zolo, Nami, Usopp, Sanji, Chopper, Robin, 2 for the others; mods append any number per fighter (12.2.8) | character, base, model number (index + 1), part-visibility record and head offset, files by role, label, unlock, `save_fallback`; its own hook points `costume.*` (12.2.8, A.9; as built in 17.10 items 7-9) | references/character-ids |
| `stage` | 20 selectable + `sp_*` | code, file slots, hook record and `[logic]` slots (12.3), music, icon, unlock, the `as:<id>` flag (8.3 "Stages"), spawn points (12.3) | entities/stage-select, entities/function-map |
| `support` | 54 | owner, file, reward, object `type` from 0x203F with the `support_actor` flag (12.2.7, 8.3 "R10e"), behaviour `supports/<id>/support.toml` written as its `.spd` (12.2.7), icon (`support.icon`, A.3), support flags (below) | references/character-ids, entities/support-data |
| `belonging` | 124 (+ end mark) Grand Adventure belongings | effect, owner, source | references/character-ids |
| `status` | 16 statuses (ids 0-0x12, 8 / 0xA / 0xB unused) | duration, tick, speed, input, ends, look, sound (12.8 items 1-3; side block per fighter, 8.3) | entities/status-effects |
| `item_effect` | 10 slots (sword, shield, shoes, jewel ...) | duration, exclusive group, effect, mirror bit, dash extra (12.8 items 1-2, A.10) | entities/status-effects |
| `item` | battle item types 0x1000-0x102C | type id 0x1300-0x1FFF, category, model per stage pack, attacks, contents, use, touch effect, AI, appear weights (12.8 item 4) | entities/battle-items |
| `hazard` | blasts, oil puddle, bee swarm, spore cloud, fire patch (0x1100-0x1107) | type id from the `item` block, attacks, life, look (12.8) | entities/battle-items |
| `music` | 85 Music-menu tracks, KSSound 1-24 | AFS entry, label | references/character-ids, entities/menu-framework |
| `sound` | AFS entries, MusyX banks | cue -> source | section 12.4 |
| `special_game` | 8 shown (16 save slots) | rules, battle type (12.6), stage, unlock, the `one_player` flag (below) | entities/special-games |
| `enemy_group` | 99 (0-98; 0-50 Rumble Battles, 51-98 helpers) | default stage, enemies, at once, strength 0-10, up to 100 members (support, strength 0-10, spawn point or random); ids up to 0xFF, tables in 8.3, authoring in 12.3 | entities/adventure-battles-and-rewards |
| `card` | 266 | set, class, picture | entities/card-collection |
| `campaign` | 5 captains | the fields of 12.5: `areas`, `areas.<letter>.name` / `chart` / `chart_size`, `start`, `joins` / `leaves`, `join_effects`, `ship_upgrades`, `ending` / `farewell`, `arrival_scenes`, `special_routes`, `support_counts`, `record_full`, `games`, `stage_look`, `unlocks`; events and dialogue (12.5) | entities/grand-adventure, entities/adventure-map |
| `adventure_condition` | 44 bonus conditions + event conditions | test; mod ids from 8 (conditions) and 44 (bonuses) (12.5 "Id spaces") | entities/adventure-battles-and-rewards |
| `menu_entry` | every entry of every list | anchor, label, action | entities/menu-index |
| `confirm_message` | ids 0-0x1A | texts, buttons | entities/tutorial-and-messages |

A mod can **edit** a vanilla entry (`content/characters/zor.toml` with `edit = "vanilla:zor"` changes fields),
**add** an entry, or **hide** one.

**Quirk flags are registry fields (R5aa, R5ae).** The `flag` of every `[[quirk]]` row of `tables.toml` (8.3) is a field
of the registry its `key` names: a boolean, or a value when the flag carries one after a colon (`duck_race_mount:4`
is the field `duck_race_mount` with value 4). A vanilla entry has the field set for the id the instruction compares
with, a new entry copies it from its `base` (12.2) or sets it, and the translator's `flag(id)` reads it from the
registry flag table in mod RAM (8.3). The 18 `eq` rows R5j added to the fighter code carry 11 character fields; R5l
and R8c add three more fields and the support class is a value field of the same registry:

| Field | Registry | Vanilla | What the game does with it | Vault |
|---|---|---|---|---|
| `action2b_exit_clear` | `character` | Wapol (0x13) | action 0x2B's exit (`ScriptAction2BExit`, `8002F008`) clears fighter byte +0x64D5 | references/character-ids |
| `guard_special` | `character` | Ohm (0x12) | `GuardMain` `80031C20` takes its second guard branch when `800599A0()` is 2 (`80031CB8`) | references/character-ids |
| `command_move17_needs_1a` | `character` | Usopp (3) | `AttackCheck` `80033CAC` lets move 0x17 out only with learned command 0x1A (`80095248`; three copies `80033F60`, `8003414C`, `80034354`) | references/character-ids |
| `command_moves1a_1c_need_18` | `character` | Bon Clay (8) | the same for moves 0x1A-0x1C and learned command 0x18 (`80033F80`, `8003416C`, `80034374`) | references/character-ids |
| `slash_level_shapes` | `character` | Vivi (0x14) | `SetSlashLevelShapes` `8003664C` sets the slash-level shapes (fighter +0x64C8 below 3; `80036668`) | references/character-ids |
| `robin_hand_user` | `character` | Robin (0xA) | `CharaRobinHand` `SelectHook` `80081F64` tests it on the opponent (`80081F8C`) | references/character-ids |
| `body_particle_22` | `character` | Eneru (0x10) | `CharaStateFx::Update` keeps particle 0x22 of the fighter's own bank at part 0x10 (slot +0x105C; `800833AC`) | references/character-ids |
| `firearm_own_slot` | `character` | Usopp (3) | a `CharaFirearm` projectile counts for the owner's slot instead of 1 - slot (`Create` `80085964` at `80085D94`, `OnHitKind25` `80086050` at `800860B4`, `OnContactKind25` `80086194` at `8008622C`) | references/character-ids |
| `counter_635c` | `character` | Kuro (0xC) | `IsChara12CounterActive` `800939CC`: the fighter's counter +0x635C is above 0 (`800939DC`) | references/character-ids |
| `flag_200` | `character` | Kuro (0xC) | `IsChara12Flag200` `80093A04`: the fighter's flag 0x200 (`80093A14`) | references/character-ids |
| `part_bit_query` | `character` | Crocodile (9) | `IsChara9PartBit1Visible` `80093A54` / `IsChara9PartBit2Visible` `80093AB0` answer the part bits 2 / 4 (`80093A74`, `80093AD0`) | references/character-ids |
| `support_class` | `character` | 0-3 per id | the class of the support work in `Support::Init` `80123AC4` (switch `80123FA8`), answered for an extended owner through `character.support_class` (A.9); default 0 | references/character-ids |
| `duck_race_mount` | `character` | Nami 4 (Waver), Ace 0x23 | the Grand Battle Duck Race mount in `KSBattleMenu::ApplyExitSettings` `801ADA80`: Nami rides Waver when `GetSupportOwnerState(4)` is open (`801ADD00`), Ace support 0x23 (`801ADD2C` human, `801ADD50` CPU), everyone else Karoo 0x28; `special_game.mount` (A.8) still sees the result | entities/special-games |
| `duck_race_swap` | `character` | Trace (0x11) | in Buggy's Duck Race `BuildBattleRequest` swaps the opponent to Buggy (0xB) when the player fighter has it (`8019E5F8`); a campaign's own opponent is `games.duck_race` (12.5) | entities/adventure-map |
| `one_player` | `special_game` | games 5, 6, 7 (Box Crusher, Boat Race, Snow Shovel) | `KSSpgameSel::StateSelectGame` `801729C8` refuses the second pad's decide with sound 6 (tree `80172ABC`-`80172ACC`) | entities/special-games |
| `ai_attack8_motion_gate` | `character` | Mihawk (0xE) | `AiStatus::CanUseCharaMove` `80006BB0` lets the AI take attack 8 only while bit 0x40 of the status motion flags +0x50 is clear (`80006BF4`) | references/character-ids |
| `ai_attack1_motion_gate` | `character` | Zolo (1) | the same for attack 1 and bits 0x78 (`80006C00`); no caller asks for attack 1 | references/character-ids |
| `ai_skip_attack_choice_2` | `character` | Usopp (3) | `CpuAI::SelectAttack` `80010390` skips choice 2 (attack 8) in the second pass of its rotation (`80010D48`) | references/character-ids |
| `ai_item_8000_seeker` | `character` | Usopp (3) | the AI looks for items with AI flag 0x8000 (`800112C8`, `80011EE4`, `800120B8`, `800157F0`, `8001B85C`, `8001C30C`, and `8001EB08` in `ChooseTarget`) | references/character-ids |
| `ai_wootz_armor` | `character` | Krieg (0xD) | in Wootz Smash (battle type 8) the slot-1 fighter clears hazard flag 0x800 in `CpuAI::ReactToHazard400` `80011708` and always moves away (`8001178C`) | references/character-ids |
| `ai_low_hp_target_mode_2` | `character` | Crocodile (9) | below 50 % HP `ChooseTarget` and `ChooseTargetAndAttack` set target mode +0xC = 2 (`8001EAFC`, `8001F064`; their `part_bit_query` call passes the AI status, not a fighter, so `flag(id)` must answer 0 for a value outside the registry) | references/character-ids |
| `ai_item_4000_stop` | `character` | 0-5, 0xA (the Straw Hats) | `ReactToItem` stops the fighter at an item with AI flag 0x4000 (`IsCharaId0To5Or10` `8001F45C`, `8001F460`) | references/character-ids |
| `ai_evade_when_hp_lower` | `character` | Usopp (3) | `IsLowerValueChara3` `8001F574` answers 1 to `TryEvadeThreat` when his HP percent is below the opponent's (`8001F590`) | references/character-ids |

The AI's 16 tests of its own fighter's id (AI_MAN +8, the id as a word) are 15 `[[quirk]]` rows (R5ac): the eight
`ai_*` fields above, and the Kuro gates `80006988` / `800069C4` reuse `flag_200` / `counter_635c`; `80007468` tests
an object kind, not an id (vault: references/character-ids). No `ai.*` hook is needed for them.

The quirk rows of the earlier audits (R5a, R5b, R5c, R5l, R10e) carry these fields; their sites are the rows of
`tables.toml` named by the flag (8.3):

| Field | Registry | Vanilla | What the game does with it | Vault |
|---|---|---|---|---|
| `variant_e_self`, `variant_e_opponent`, `variant_w_self` | `character` | Luffy (0); Crocodile, Arlong, Eneru (mask 0x18200); Sanji (4) | the `luf_e` and `snj_w` model sets in `BuildBattleParam` (`80070E94`, `80070EBC`, `80070ED4`) | references/character-ids |
| `secret_variant_self`, `secret_variant_opponent`, `secret_variant_w` | `character` | Luffy (0) | the Secret Attack file variants in `RequestSecretFiles` (`80148634`-`801486A8`) | references/character-ids |
| `third_super` | `character` | 0-5, 0xA | the third Super row of the Command Chart (`80162E98`, a `tree` quirk) | references/character-ids, references/command-charts |
| `default_hidden`, `default_locked`, `default_costume3` | `character` | 0x10, 0x12, 0x16, 0x17; 6-8, 0xA, 0xE, 0x11; Robin (0xA) | the states and costume a new save gives (`InitDefaults` `8007665C`, `80076710`); an extended fighter's default goes to the extended record, the card's record stays vanilla | references/character-ids |
| `no_treasure_unlock_3` | `character` | Mihawk (0xE) | no kind-3 Treasure page (`UnlockTreasurePage` `8007412C`, `mask` quirk with form `rlwinm.`) | references/character-ids, entities/save-record |
| `fire_body_particle`, `own_particle_bank_poison`, `own_particle_bank_rotation_model`, `own_particle_bank_overlay` | `character` | Trace (0x11), Krieg (0xD), Usopp (3), Ohm (0x12) | `CharaStateFx::Update` takes these particles from the fighter's own bank (`80083194`, `80083680`, `80083FA8`, `800844D0`) | references/character-ids |
| `ride_sound_owner` | `character` and `support` | Nami with Waver (4), Trace with his boat (0x23), Vivi with Karoo (0x28) | the ride sound `CharaScene::SetupSupport` plays (`80042E28`-`80042E84`) | references/character-ids |
| `training_attack_mark` | `support` | Patty, Conis (0x2E, 0x2F) | Training's attack mark (`800429D0`, a `tree` quirk) | references/character-ids |
| `all_support_owner_only` | `support` | 0x23, 0x1E, 0x14, 0x22 | listed in the All Support list only for its owner (`KSSupportList::BuildTypePages`, `801BB938`-`801BB968`) | references/character-ids |
| `pirate`, `male` | `character` | the `IsCharaInFlagSet` set; attribute byte 0 | read by the internal wraps `character.flag_set` (`800736E0`) and `character.entrant_masks` (`80070988`) (A.17) | references/character-ids |
| `as:<id>` | `stage` | each vanilla stage for itself | "plays as vanilla stage id": the base's single-stage tests run for a new stage (46 rows, 8.3 "Stages") | entities/stage-select |
| `support_actor` | `object_type` | 0x2000-0x203B and every support registry `type` | the eight support range tests (8.3 "R10e", 12.2.7) | entities/support-data |
| `data_slot`, `character_cell`, `event_byte` | `character` (encodings, not content fields) | the DATA cells 0x18-0x1B; event speaker and fighter bytes | the translator's range tests of the character select (12.2.1) and the byte encoding of 12.5; no entry sets them | references/character-ids |

As built in phase 4 (17.8 items 9-13): six registries exist, `character`, `stage`, `support`, `special_game`,
`belonging` and `enemy_group`, with their vanilla entries embedded (`runtime/src/mods/registries/*.toml`, checked
against `main.dol`). Only `character`, `stage` and `support` take content so far: adds (hidden until their system's
phase) and `[flags]` edits of any entry. The quirk fields of the tables above are read from flag tables in mod RAM for
119 of the 140 `[[quirk]]` rows; the paired tests (`ride_sound_owner`, `all_support_owner_only`), the encodings and
the `object_type` trees stay code. A mask field of a vanilla entry cannot be edited.

### 8.2 Ids

- Every entry has a string id `<namespace>:<name>`; vanilla uses `vanilla:` and the game's own codes (`vanilla:zor`,
  `vanilla:arb_0`).
- Vanilla entries keep their numeric game ids (characters 0-23, stages 0x00-0x13, supports 0-0x35 ...).
- New entries get **extended ids** from a range no vanilla code uses as a value (R5i, settled):
  - **characters** from 0x20-0x3F, then 0x60-0x7F (64 ids). The character id is the only id that reaches a `slw` from
    a field (`BuildBattleParam` `80070EBC`, `CollectEntrantMasks` `80070A50`, `UnlockTreasurePage` `8007412C`; vault:
    references/character-ids), and `slw` reads the low six bits of the shift (vault of the recompilations:
    platforms/gamecube), so for these ids a mask test the translator missed yields 0, the same "no special case" that
    the `cmplwi 0x17` jump tables give. Ids 0x40-0x5F are never assigned: there a missed mask reads the bit of a vanilla
    fighter (0x49 would pass Crocodile's luf_e test). The sentinels 0x18-0x1B (DATA cells) and 0x19 ("nobody") lie below
    the range;
  - **stages and supports** from 0x40 to 0x7F: every `slw` by a stage id shifts a loop counter below 0x14 inside an
    `[[unmapped]]` function (`PickStage` `80071848`, `StartNextSeriesGame` `80070468`, vault: entities/stage-select),
    and no `slw` shifts by a support id (`8006181C` shifts by the support's group, vault: references/character-ids), so
    masks do not constrain them; 0x40 keeps them clear of the sp / db stage ids 0x14-0x29, the state ids 0x2B-0x2D and
    the support sentinels 0x36 / 0x37;
  - the cap 0x7F holds in byte fields whether they are loaded signed or not (R5s, settled): the 101 loads that carry
    a character id into a character accessor, the 17 for supports and the 5 for stages include no `lbz` + `extsb`;
    the only sign-extending ones are four `lha` (`801B0894` ... `801B1684`, 16 bits), and no compare of the fighter
    id meets an immediate 0x1C-0x7F (vault: references/character-ids, "Completion of the character audit"). Ids
    from 0x80 stay unused: `slw` would give 0x80-0x9F the mask bit of 0x00-0x1F at a missed mask test, the
    tournament and Treasure wheel bytes read with `lbz` + `extsb` are counts, slot numbers and positions, not ids
    (vault: references/character-ids, "Signed fields and the AI's character tests").
  Extended ids are assigned in load order and recorded by string id in the mod save store, so adding or removing a mod
  never renumbers anyone's save.
- **Guest code sees extended ids as ordinary ids.** A new fighter is id 0x20 in the character select, in the battle,
  in Grand Adventure rows and in every table the game reads; there is no vanilla slot behind it (section 8.3). Only
  the memory card never sees it (section 13).

As built in phase 4 (17.8 item 10): the ranges above, assigned in load order and recorded installation-wide in
`USA/ModSaves/ids.toml` (ids are fixed before the tables are filled, so they cannot be per save file; each store folder
keeps a copy). Ids are never reused: an entry of a mod that is off or removed keeps its id reserved, and a used-up range
refuses a new entry; deleting a line of the map frees its id.

### 8.3 Extended tables (how new fighters, stages, supports and campaigns run)

The game sizes its content in code: per-id tables at constant addresses and loops and bound checks against 24, 20, 54
or 5 (section 2). In a static recompilation every one of those reads passes through the translator, so the tables can
grow at build time instead of being worked around at run time.

**The relocation map.** Task R5 (section 18.2) audits every per-id site and writes `projects/opga/tables.toml`, which
the translator reads next to `sites.toml`. The format is frozen (format 1, phase 4; 17.8 item 2), and the header comment
of `projects/opga/tables.toml` is its reference: `[[table]]` (`name`, `key`, `address`, `stride`, `rows`,
`capacity`, `writable`, `relocate`, `fill`, `sites`, `end_sites`, `data_refs`, `anchors`, `readers`),
`[[bound]]` (`at`, `key`, `vanilla`, `delta`, `over`, `body`, `step_bytes` / `row_bytes`), `[[limit]]` (a fixed
limit that is never widened), `[[quirk]]` (`at`, `key`, `flag`, `vanilla_id` and a `test` of `eq`, `tree`, `mask`,
`split`, `range`, `arith`, `encoding` or, since phase 9 step 8, `remap` (a compare or switch input reads `base_of(id)` from a halfword table, docs/mod-system-phase9.md L8) with its own fields), `[[unmapped]]` (`at`, `key`, `reason`, `fallback`,
`hook`, `entry`, `proto`, `kind`) and `[[record_field]]` (the id fields of section 13). An unknown key, or one its
row kind does not take, fails the build. The attribute table `0x802EF460` (stride 2, 24 rows, sites `800737A0`,
`800737C0`) is a typical `[[table]]` row.

The translator writes the base it assigned to every copy into a generated header next to the hook-site tables, which
the runtime reads to fill the copies.

The translator then:

- **relocates each table**: the instructions that form a table's address point at a copy in mod RAM (section 11.3)
  with `capacity` rows; the runtime fills rows 0-23 from the vanilla table and the extended rows from the registry
  before the first guest instruction runs. Examples: the code table `0x802EF490`, the attribute table `0x802EF460` (costume count and a flag byte), model
  numbers `0x80300DF0`, the CharaSpecial hook table `0x803009D8`, the Treasure voice table `0x80318BE0` (vault:
  references/character-ids, entities/function-map, entities/treasure-menu);
- **widens each bound**: a compare against the vanilla count becomes a compare against the registry's size, so loops
  over "all characters" include the new ones;
- **turns each quirk into data**: a hard-coded test of one id becomes a test of a per-character flag, set for the
  vanilla character that had it and settable by any new one. Examples: the luf / snj variant tests in
  `BuildBattleParam` (`80070E94`, `80070EBC`, `80070ED4`), the Secret Attack variants in `RequestSecretFiles`
  (`80148634`-`801486A8`), the third Super row for ids 0-5 and 10 (`80162E98`) (vault: references/character-ids,
  references/command-charts).

**Address forms (R5f, settled).** The translator lifts each guest instruction on its own (`PpcLifter.Lift`,
`translator/src/Translator.Core/Lifting/PpcLifter.cs:15-35`): `lis` becomes an immediate assign (`PpcLifter.cs:125`),
`addi` / `ori` / `addis` a binary op on a register (`:133`, `:716`, `:1156`), and a D-form load or store an `IrLoad` /
`IrStore` of base register plus displacement (`DFormLoad` / `DFormStore`, `:2683`, `:2698`). A table address becomes a
number only after SSA, when `BuildKnownUIntConstants` folds the `lis` into the instruction that completes it
(`CodeGen/CxxLinearCodeGenerator.cs:630-700`); the emitter uses that fold only to pick memory helpers
(`TryGetKnownEffectiveAddress`, `CodeGen/CxxLinearCodeGenerator.EmitInstruction.cs:653-665`). r13 and r2 are guest
registers, never folded: their values are the SDA bases in `projects/opga/recomp.yml` (`sda_base`, `sda2_base`), which
the runtime loads before any translated code (`CodeGen/RuntimeConfigGenerator.cs:41-48`). In the game the three
tables checked so far (code `0x802EF490`, attributes `0x802EF460`, model numbers `0x80300DF0`, vault:
references/character-ids) are reached only through nine `lis` / `addi` pairs completed in small accessors
(`8007378C`, `800737A0`, `800737C0`, and `80095B18`, `80098334`, `800983F8`, `80098504`, `800985D0`, `80098680`), then
indexed with `rlwinm` / `mulli` and an `add` or an indexed load; no site uses r13, r2 or `ori`, and no data word points
into them. Ghidra had references at only two of the nine, so the audit cannot rest on Ghidra cross-references.

| Form | Seen in the game | How the translator handles it |
|---|---|---|
| `lis` + `addi` / `subi` / `ori` | all nine sites above (`addi` / `subi`) | rewritten: the completing instruction becomes `rD = copy + (value - address)`, an immediate; the `lis` stays untouched, because the compiler may let one `lis` feed several pairs of different tables ^[inferred] |
| `lis` + D-form load / store (`lbz rD, lo(rA)`) | none in these three | rewritten: the effective address becomes the immediate `copy + (value - address)` and the access goes through it |
| SDA: `addi rD, r13 / r2, off` or `lwz rD, off(r13 / r2)` | none for characters; the per-set card tables are reached only this way: `subi rD,r2,0x3DC8` (26 sites) and `-0x3DC0(r2)` (51) for `0x803FD1F8` / `0x803FD200`, `subi rD,r2,0x74E0` (5) for `0x803F9AE0`, `subi r3,r13,0x7A98` (3) for `0x803F8308` (vault: entities/card-collection) | rewritten like a D-form, value = SDA base + off; found only by the site list, since r13 / r2 do not fold |
| indexed access (`lbzx`, `add` + load) after a site | `800737C4`, every model site (vault: references/character-ids) | nothing to do: it uses the register the rewritten site set |
| pointer returned or stored | `GetCharaCode` returns `&table[id]` to 32 callers | nothing to do: the pointer already points into the copy; needs mod RAM to be plain guest memory (11.3, R6) |
| end constant `address + rows * stride` | none here; `0x80300E68`, one past the model table, is the next table's start (`80094194`, vault: references/character-ids) | `end_sites` only, after review: becomes `copy + size * stride` with the registry size read from a mod-RAM word |
| pointer word in DOL data | none here | `data_refs`: the runtime rewrites the word in guest RAM before the first guest instruction |
| constant that does not fold (base passed in from another function, a phi of two bases, a pointer the game built at run time) | none here | not rewritable at the site; the developer guard below reports it, and the fix is the site where the base was formed |
| arithmetic that leaves the table (`&A[id] + k` landing in table B, a shared base below the table plus a register index) | none here | not rewritable by the map: the folded constant lies outside the range; `[[unmapped]]` with a hook |
| shared base: a constant equal to an address in table A that only serves as the base of an `addi` into object B | `GetArenaEntry` forms `0x802EF140` (own supports) at `800735F4` and adds 0xB68-0xB80 for the arena tables; `InitDefaults` reaches the stat tables from `0x802F01D0` (`80076624`, sites `80076648`, `8007664C`) (vault: references/character-ids) | `anchors`: left unchanged and exempt from the matching rule; the `addi` that lands in a mapped table is the site |
| base - stride before an update-form loop (`subi rX, rX, 4` then `lwzu`) | `BuildCellList` `801BD53C`, `801BD568` (vault: references/character-ids) | nothing to do: it uses the register the rewritten site set |
| per-id array inside a heap or stack object, unrolled loop, jump table on the id | the 24-word array of `LoadCostumePac` (`801BA3C8`); the grids copied to `BuildCellList`'s stack (`801BD51C`); seven `cmplwi 0x17` / `bctr` switches (`IsCharaInFlagSet` `800736E0`, `PickIntroVoice` `80098FC8`, `PickWinVoice` `800994E4`, `ChooseTarget` `8001E50C`, `ChooseTargetAndAttack` `8001EFC8`, `DamageMain` `8003EA30` (switch `8003F090`), `800DE814`) (vault: references/character-ids) | not rewritable by the map: `[[unmapped]]`, handled by a hook (section 9) or a hand-written site fix; the `cmplwi 0x17` of a switch is never a `[[bound]]` (widening it would index past the jump table), so an extended id takes the default case until a hook adds one |

**Matching rule.** Sites are matched by the guest address of the completing instruction, never by value, because one
value can belong to two tables (the end of one is the start of the next) and a `lis` can be shared. The map is checked
against the code on every build: after SSA a translator pass looks at every folded constant and every folded effective
address; a value inside a mapped table's half-open range at an instruction that is not in `sites` or `anchors` fails the build with
that address, and a value equal to a table's end is printed as a warning for review. `--table-audit` prints all of
them as rows ready for `tables.toml`. Until that pass exists, R5a-e list the sites in Ghidra by searching the low
halves of each table range after its `lis` (the method used for the three tables above); the pass then checks their lists.

**Emitted code.** The rewrite runs where the lifted instructions are collected by address
(`Translation/FunctionTranslator.cs:300-304`), so a leaf function inlined into its callers is rewritten in every copy
(candidates go through the same `BuildLinearIr`, `FunctionTranslator.cs:532`). A rewritten pair emits one constant,
for example `r0 = 0x9xxxxxxxu;` instead of `r0 = r4 + -2928;`, and the usual flat memory helpers then read the copy.
Developer builds also emit, at each rewritten pair, a check that the source register still holds the expected high
half, so a stale map stops at the site. A bound (`cmpwi` / `cmplwi`, `PpcLifter.cs:841-849`; a `li` loop count,
`:122`) becomes a compare with, or a load of, a registry-size word in mod RAM that the runtime writes before the first
guest instruction. A quirk becomes a call to a runtime function `flag(id)` and a compare of its result with 1; the
translator refuses an `eq` rewrite when the CR field feeds anything other than `beq` / `bne`. A `tree` quirk replaces
the whole compare tree in `span` with that one test and a branch to the tree's true and false targets (the third Super
test `80162E98` feeds `beq` and `bge`, so it is not an `eq` quirk). A `mask` quirk (R5i) replaces the `slw` at
`at` by `rD = mask_bits(id)`: `1 << id` unchanged for an id below 0x20, and for an extended id the OR of `mask` over
every mask row with that `at` whose flag the content sets (one `slw` can feed several tests: `8007665C` feeds
`andis. 0xC5` and `and. 0x245C0`). The test after it (`and.`, `andis.`, `rlwinm.` in `UnlockTreasurePage` `80074130`,
field `form`) is left as it is, so no 64-bit mask is needed; the flag is a bit per id in a registry flag table in mod
RAM (vault: references/character-ids). Masks held in data instead of code are not quirks: the announcer set's
character word (+8 of `0x802F0330`, 0 in the only set, so `SelectVoiceFromSet` `80077310` never runs the test,
vault: entities/options-menu) stays under the `[[unmapped]]` row of `CollectEntrantMasks`, and the 16-bit stage masks
of the series rows `0x802EECC0` (vault: entities/stage-select) under `stage.random_pool`.

As built in phase 4 (17.8 items 3, 5-8, 12, 13): the rewrite runs where `BuildLinearIr` collects the instructions, with
the values of check-tables' fold; a site that does not fold or folds outside its table fails the build. No developer
check of the high half is emitted (the fold is the check). Bounds read words in the tables region after the copies;
quirks read a synthetic id built inline from 256-byte flag tables (no `flag(id)` call), and a `tree` keeps its compares
with a representative id per exit. The guard is the separate `-TableGuard` build.

Bound checks next to the three tables: the getters and the model sites check nothing; the callers do, for example the
range guard 0 <= id < 0x18 in `OpenDetailPanel` (`8018F738`, `8018F740`) and the loops to 0x18 that end at
`801BA3C8`, `80161CD4`, `801DF158` and `80076888` (record defaults, which stay vanilla, see below; vault:
references/character-ids). The audit records the width of each id field a site reads; a byte field caps the extended
range at 0xFF. Extended ids are 0x20-0x3F and 0x60-0x7F for characters, 0x40-0x7F for stages and supports (8.2).

**Character audit (R5a / R5g, draft `projects/opga/tables.toml`).** 27 per-character tables (the PrjRoot tables at
`0x802EF140`-`0x802F031C`, the part-visibility rows `0x802E97F4`, model numbers, CharaSpecial `0x803009D8`, eight
BattleData tables `0x8033D520` and `0x803013C8`-`0x803028F8`, the Secret Attack files `0x80348020`, the two select
grids `0x803180A8` / `0x80318108`, six Treasure tables `0x80318988`-`0x80318BE0` and `0x8031B1D0`), 39 bounds against
0x18, 17 quirks and 10 `[[unmapped]]` rows; no data word points into any of them (vault: references/character-ids,
entities/function-map). Three facts change the plan above: a constant equal to a table address can be only a shared
base (`anchors`); single-id tests also come as compare trees and as `1 << id` masks; and `slw` takes the low 6 bits
of its shift, so an id 0x40-0x5F at a mask test that was not rewritten reads the bit of id - 0x40, while 0x20-0x3F
read 0 (vault: references/character-ids). The mask census (R5i) found four shifts by a character id, the three
above and `UnlockTreasurePage` `8007412C` (Mihawk's kind-3 skip, mask 0x4000), and no `srw`, `sraw` or `rlwnm` by
an id; it fixed the ranges of 8.2 (vault: references/character-ids, "1 << id masks (R5i)"). **Completion (R5j, settled).** A constant-tracking scan of every folded value and effective address
(`programs/ModResearch/r5j/audit_sites.py`) confirms every character site of the draft and adds two: `SetupFighter`
reaches the part-visibility table from the base `0x802E6D78` (`800363F0`, `80036414`), and `subi r4,r3,4`
`801BD568` (the Versus grid - 4) folds inside the select grid, so it is an `anchor` (vault: references/character-ids).
The `cmplwi` sweep over the fighter id (+0xC and `GetFighterCharaId` `80097360`, both branch edges) adds 18 `eq`
quirks in the fighter code (Wapol `8002F008`, Ohm `80031CB8`, Usopp and Bon Clay in `AttackCheck` `80033F60` /
`80033F80`, Vivi `80036668`, Robin `80081F8C`, Eneru `800833AC`, Usopp's projectiles `80085D94`, Kuro `800939DC`,
Crocodile `80093A74` ...; their flags are character fields, 8.1), a switch on the owner's id in `Support::Init`
(`80123FA8`, hook `character.support_class`) and four voice pickers with id trees (`PickIntroVoiceAdvSpecial`
`80098764` ..., hook `fighter.voice`), all `[[unmapped]]` or `[[quirk]]` rows now; the AI's own tests of
its character at AI_MAN +8 are 15 `[[quirk]]` rows on AI fields (R5ac, 8.1; vault: references/character-ids). The six compares R5a left open and the
`CharaStateFx::Update` pairs are classified (three are not ids; `80149840`, `80149864`, `801F463C` are bounds), and
the loop counts add three `li` bounds over the 24 roster rows of the party select (`8017D300`, `8017E75C`,
`8017E380`) and the unrolled wheel of `TreasureCharMenu::Init` (`801EF900`, hook `treasure.character_wheel`, vault:
references/character-ids). The
four character tables of the adventure data (R5o) are rows: the 24 ids at `0x80314670` are never read (its 14 sites
are anchors), and the roster `0x8031484C` and the voice tables `0x803175C4` / `0x80317624` (`eventeng.afs`
`ava_<code>_000` / `_001`) are read only through 24-entry stack copies, so their readers are hooks
(`adventure.party_roster`, `adventure.fighter_voice`, A.14; vault: references/character-ids, entities/grand-adventure).

**Supports, belongings, special games, cards, statuses (R5c, `tables.toml` section "R5c").** Fourteen tables: support
entries `0x802EF508` and the searched enemy-health pairs `0x8033B308`, the belonging records `0x80315174`, the special
game order `0x803174E0` and three rule tables by rule index (battle type - 6: `0x8033CA90`, `0x80311180`,
`0x803483D0`), five per-set card tables, the built-in item types `0x80307DE8` and the hit-type records `0x80340120`
(vault: references/character-ids, entities/special-games, entities/card-collection, entities/battle-items). Five facts
change the plan above:

- **Most support bounds guard fixed work arrays, not tables.** The `cmpwi 0x36` loops of the character select run over
  cells of 0xB4 bytes in the select work, and the All Support list fills 6 x 28 cells of its own work with ids 0-0x32;
  widening them overruns the work, so they are `[[unmapped]]` with a hook on the list, not `[[bound]]` rows (vault:
  references/character-ids). The same holds for the 8-entry special game list and the album's two card sets (vault:
  entities/special-games, entities/card-collection).
- **Bounds widen to the id limit, not the entry count.** The sentinels 0x36 ("All Support" cell, `801B6474`) and 0x37
  ("no support") sit between the last vanilla id and the extended supports from 0x40, as 0x18-0x1B and 0x19 sit below
  the extended characters from 0x20 (vault: references/character-ids). A widened bound therefore becomes "highest id + 1", and the rows of the
  gap in every relocated copy are filled as hidden entries.
- **Completion of the R5c audit (R5l).** No interior address and no data word reaches the support, rule, belonging
  or item-type tables; the hit-type records are also formed by `StageObjType::GetTable` `80124808` and by the five
  miss branches of `FindInfo` `801248EC`, which add 0x7A80 (row 224) after the base, so the translator keeps the
  second `addi` and rewrites only the base (vault: entities/battle-items). Each of the five passes forms the base
  again with `addic.` (`80124908`, `80124A2C`, `80124B50`, `80124C74`, `80124D98`: the null test of the inlined
  table pointer), so the site map rewrites `addic` / `addic.` immediates like an `addi` and keeps the record bit
  (vault: entities/battle-items). `FindInfo` searches in five passes of
  `li 0x2D` / `mtctr` unrolled x5, which no single count can widen: an `[[unmapped]]` row with the provider
  `item.find_hit_type`, and `GetTypeCount` `80124800` (`li r3,0xE1`) a `[[bound]]`. A third support table,
  `0x8030E6B8` (54 pairs {support id, object type}, searched by `li 0x36` / `mtctr` at `80125870` and `80125DF4`),
  is a searched `[[table]]` like the enemy-health pairs; every other compare with 0x37 tests "no support" and stays
  (vault: references/character-ids). Of the six instructions that form `0x80311180`, only `addi r3,r31,0`
  `8015DF68` in `SubGameWindow::Init` reads the window byte; the six bases are anchors for the code pointers and data
  behind it (vault: entities/special-games). The card menu finds a card's set in fifteen `li 2` / `mtctr` loops over
  `card.set_first` with a `cmpwi 1` for the last set inside, so they sit under the `menu.card_sets` hook with the
  album, and the record set loops under `record.route` (vault: entities/card-collection). The Duck Race mounts are
  itemised (`li 4` / `0x23` / `0x28`, `801ADCF0`-`801ADD64`) with three character quirks (Nami `801ADD00`, Ace
  `801ADD2C`, `801ADD50`; vault: entities/special-games), and the Treasure belonging pictures (name n + 0x6F,
  description n + 0xD7, 104 each, `801F0368`) take `treasure.picture` (vault: entities/treasure-menu).
- **Support object types (R10e).** Quirks can also key on an object-type id instead of a registry index: key
  `object_type` with a flag bit per 16-bit type id. The eight support range blocks (`cmpwi 0x2000` / `cmpwi 0x203B`,
  for example `Support::UpdateAction` `80122BA4`) are `tree` quirks with the flag `support_actor`, which the runtime
  sets for 0x2000-0x203B and for each support registry `type` (from 0x203F); the equality and `>= 0x2000` tests are
  `[[limit]]` rows (12.2.7, vault: entities/support-data).
- **Bounds over sparse ids (R5m).** The bodies of the character loops fall in three kinds (vault:
  references/character-ids, "Bounds over sparse ids (R5m)"): position loops over an order table (the Treasure loops
  `801DF158`, `801DF88C`, `801DFB94`, `801ED5EC` over `0x80318988`), whose bound counts entries and widens to the
  entry count, since order tables stay dense; id loops that only read relocated tables or record getters (`80191990`
  over `HasJoinedCrew` `80075AE4`), which widen to the id limit; and id loops that write a work array sized for 24 in
  their own object (`BuildRoster` `8017E920` 0x2C-byte rows, `801DBA44` 0x68-byte rows, `80161CD4`, `801C11EC`),
  which overrun it when widened and so become `[[unmapped]]` hooks unless their allocation is widened with them.
- **Every `[[bound]]` row classified (R5r).** Each of the 47 rows carries `over` and `body` (vault:
  references/character-ids, "Every `[[bound]]` row (R5r)"; stage rows: entities/stage-select). `over = "entries"`:
  the counter is a position in a dense list or a slot count (widen to the entry count); `"ids"`: an id (widen to
  highest id + 1); `"split"`: values from the vanilla count up mean something else, so the row is never widened as
  one range. `body = "order"`: reads rows through the position only; `"read"`: reads relocated tables or record
  getters only (gap-safe); `"write"`: writes, or reads back, an array, slot range or record sized for the vanilla
  count (needs the allocation widened or a hook); `"fixed"`: not a count of the key at all, never widened. Counts:
  ids / write 14, split / read 11, ids / read 7, entries / write 6, entries / order 5, entries / fixed 3, entries /
  read 1. Four results change the plan:
  - The 11 `split` rows are the character select's DATA slots 0x18-0x1B (`801BD6F8`, `801BF950`, `801B307C`,
    `801B4248`, `801B5A28`, `801B70F0`, `801BD410`, `801BE43C`) and the event speaker / fighter bytes, where 0x18 + n
    is support n (`8018A8F8`, `8018B6E0`, `8019E6D0`; vault: references/character-ids,
    references/adventure-map-scripts). The select tests
    become a two-range quirk (id < 0x18, or 0x20 <= id < limit); the event bytes take the registry encoding of 12.5.
  - The three `fixed` rows count sprites or model slots: `801AE274` (24 battle-menu sprites), `801CDBF8`
    (`DataBank` model slots 0-0x17 of the top menu), `801C9464` (model slots 0x35-0x36) (vault:
    references/character-ids, entities/top-menu). The translator leaves them unchanged.
  - The `TexMan` rows (`801BA3C8`, `801C11EC`, `801C138C`, `801C14AC`, `801B99DC`: slot id + 0xD; `80181ACC`,
    `80181EEC`: id + 0x11) index the static 72-word slot table `0x803E3248` (slots 0-0x47, cleared by `TexMan::Init`
    `802CC444` in 3 steps of 24 words, `li r0,3` / `mtctr` at `802CC454`), whose slots 0x30-0x3F are the free pool
    of `TexMan::Open` `802CC2B4` (vault: references/character-ids). Widening reaches the pool at id 0x23 (0x1F for
    id + 0x11), so extended characters do not use id + 0xD. The slot table is formed only inside `TexMan` (11
    sites, no slot check), so it becomes the relocated `[[table]]` `texman.slots` (72 rows, 256 in the copy), and
    the `texture_slot` hook maps extended index i (0-0x3F) to slot 0x48 + i in the character select (0x48-0x87) and
    0x88 + i in the party select (0x88-0xC7), past every vanilla slot; the free pool stays 0x30-0x3F for its six
    users. `Init`'s clear count `802CC454` is a `[[bound]]` (`step_bytes` 0x60, `row_bytes` 4) that widens with the
    copy: 256 slots take 11 steps, so the copy is allocated with 264 words (R5w; vault: references/character-ids).
  - The work objects behind the `write` rows and their allocations: character select 0x39F78 (`801C13B4`), pause
    record 0xD1C (`80161B9C`), Treasure Gallery 0x1E8 (`801DFA04`), Treasure share block 0xD6C (`801DB8B8`,
    `801DBD50`), party select 0x1909C (`80181FC8`), the stack copy of the codes `0x80317D18` in `UnpacDyn`
    `8019ACE8`, and the save record (`80076888`, `801785B8`), which stays vanilla (13) (vault:
    references/character-ids). Each heap allocation is one `Mem::Alloc` of a constant, but fields follow every
    24-row array, so widening in place moves every offset behind the array. The field census (R5w) finds no object
    that can take the extended range in place: the pause record's pointers are followed by four `MenuItem`s
    (+0xC24), the gallery's four arrays by fields at +0x198, both share-block arrays by fields (+0x368, +0xD40);
    only the select words (+0x78 to +0xB4, ids to 0x26), the select cells (2 more) and the party roster (11 more
    rows to +0x32DC) leave gaps, far below 64 extended ids (vault: references/character-ids, "Work objects behind
    the `write` rows (R5w)"). So every `write` loop keeps its vanilla array and puts the rows of extended ids in a
    side block owned by its hook: `select.costume_pac` / `select.characters`, `pause.record_rows`
    (`PauseRecord::Init` `80161B9C`), `treasure.gallery_rows` (`TreasureGallery::Init` `801DFA04`),
    `treasure.share_rows` (`Treasure::InitBelongings` `801DB8B8`, `Treasure::Init` `801DBD50`),
    `adventure.party_roster` (`KSAdvPartySel::BuildRoster` `8017E6E0`) and `character.by_code` for the stack copy of
    `UnpacDyn` (`li 0xC` / `mtctr` `8019ACF4`).
  The count and copy sites of R5r are rows (R5v; vault: references/character-ids, "Count and copy sites of R5r"):
  `80162A3C` (icon = support id + 0x86, `cmpwi 0xBD`) an `[[unmapped]]` provider `support.icon`; `801DF1B0`,
  `801BD6CC` / `801BD6B0` (delta 4: 24 + 4 DATA cells) and `801DBC20` / `801DBC9C` entries / write bounds, the last
  two counting 0x20-byte copy steps of 24 rows of 0x24 (`step_bytes`, `row_bytes`); `0x80317D18` the table
  `character.code_copy` (site `8019AD08`, anchor `8019AEEC`) and `0x803119C0` the table `character.pause_sort_key`
  (site `80161C38` from the anchor `80161BB4`). The eight `split` select tests (`cmpwi rX,0x18`, lt = character)
  get `[[quirk]]` rows with test `"split"` and `ranges = [[0x00, 0x18], [0x20, -1]]` (-1 = registry limit): the
  translator makes the lt outcome hold for both ranges, so 0x18-0x1B stay DATA slots; the three event bytes get test
  `"encoding"` and are never rewritten (12.5).
  A widened id bound is "highest id + 1": with characters from 0x20 the gap
  is 0x18-0x1F (8 rows), then 0x40-0x5F only after 32 new fighters. Gap rows below the first extended id hold the
  vanilla bytes at `address + id * stride`, the bytes a vanilla read past the table saw; gap rows between id blocks
  hold a copy of row 0, so a pointer column stays valid; the registry marks gap ids `visible = false`, and the
  extended record answers "hidden" (state 3) for an id no entry has. Searched tables (hook records, enemy health) and
  order tables get no gap rows. A remap of extended ids onto dense guest ids is not needed.
- **Status 0x13.** `CharaStatus::Set` `800921F0` accepts id 0x13 (`cmpwi 0x13` / `ble` `80092200`), whose slot would
  overlap the order bytes at CHARAPARAM +0x104, but its six callers pass only 0-7, 9 and 0xC-0x12 (`UpdatePreAction`
  `80034F1C` / `80034F3C`, `ReactionBindThenSpawn` `80039A84`, `ReactionBindFall` `80039CC8`, `ApplyStatusEffect`
  `8003B1EC` / `8003B398`; vault: entities/status-effects). The `status` hooks of 12.8 bound vanilla slots at 0x12 and
  send every other id to the side block.
- **Searched and copied tables.** The enemy-health pairs and the own-support rows are searched by content up to a
  negative word, so their copies need the terminator moved behind the extended rows and the `li 0x37` search count
  (`80061660`) widened; `BelongingTable::Find` copies all 125 belonging records to its stack (1000 words, `801786C8`),
  so belongings beyond 125 need a hook there (vault: references/character-ids).
- **Status and item-effect slots stay fixed.** Every status site addresses CHARAPARAM fields (+0x6C + 8 x id, order
  bytes +0x104, item effects +0x1C + 8 x slot) and the per-status work is a jump table (`80092338`, `0x8033C2B8`), so
  nothing there is relocated: extended statuses use the side block of 12.8 (vault: entities/status-effects).
- **Counts in `addi` and loop ends.** Item types are counted by `addi r29,r28,0x75` (`80126040`), a bound form besides
  `cmpwi` / `li`, and the hit-type loop ends at the constant `0x80347C2C` (`801260A0`), the audit's first real
  `end_site`; the hit-type records are written by `LoadStageTable`, so that copy is `writable` (vault:
  entities/battle-items).

**Campaign audit (R5d, `tables.toml` "captains / campaigns").** No reader indexes a per-captain table by the
captain id, so the relocation map does not serve campaigns (vault: entities/grand-adventure, "Id-site audit of the
campaign tables"):

- **Stack copies behind a shared base.** Thirteen functions form `0x80314670` (anchors `80170D70` ... `80189C1C`), copy
  all five 16-word rows of the area order `0x80315034` to their stack with D-form loads and pick the row by a compare
  tree on the captain (`cmpwi 2`, then 0 / 4); the rows are stored Luffy, Buggy, Chaser, Crocodile, Usopp, so the tree
  is the only captain-to-row map, and an id other than 0-4 leaves the row pointer at 0. `GetJoiningMember` `801799BC`
  does the same for the join blocks (0x1E0 bytes per captain at `0x80314864`), `GetCaptainFolderName` `801A686C`
  copies the five folder names `0x80317E50` (vault: entities/grand-adventure).
- **Trees, not tables.** Start state `801A6418`, endings `80178924`, captain unlocks `8017845C`, the captain select
  (`801926C8`, `80190FE0`: six items unrolled, item value 5 = RESET) and the captain lines `8016CE64` hold the
  per-captain data as constants in compare trees (vault: entities/grand-adventure, entities/adventure-captain-select).
- **New fields.** `relocate = false` with `readers` marks a table that stays in place and whose D-form loads inside the
  listed readers the matching rule accepts (the readers are replaced by hooks, 12.5); `[[limit]]` lists compares and
  loop ends against a per-campaign limit that is never widened: 16 areas and the list end 0x11 (`80171F94`,
  `80189BE4`, `80177ABC`), 15 ports and 8 events per port, which the 0x150-byte event rows (8 per port) and the done
  bit area x 0x78 + port x 8 + event build in (`SetupPortPanel` `8018E910`, vault: entities/grand-adventure).
- **Readers and loop counts (R5n).** Entries, prototypes and callers of the thirteen readers are on the vault page
  (entities/grand-adventure, "Campaign readers, joins, captain lines and loop counts"); `GetJoiningMember(captain,
  area, port, event)` `801799BC` reads all four join blocks the same way, and the captain lines `0x80317560` are five
  fixed and 4 x 5 random cue words in captain-id order (`PlayCaptainLine` `8016CE64`). New `[[limit]]` rows: crew of 8
  (`801A63D8`, `8019FD3C`), 15 support slots (`801A6270`, `8019FD88`), events (`8018FC0C`, `801A4AB4`) and ports
  (`801A5284`); new `[[bound]]` rows over captains (`80192984`, `80174268`). The former limit site `801A2284` is the map's
  scene test, not an area loop (vault: entities/grand-adventure).
- In the code read the captain id is a word and never a shift count, so the extended campaign range is free ^[inferred];
  it has to avoid 5, the RESET item value of the captain select, and -1, its "locked" value (vault:
  entities/adventure-captain-select).

**The save record is the exception (R5e, settled).** Its per-id arrays (results and progress per character, supports,
stages, special-game slots, high-score tables, the five captain blocks, clear counts and play times) are part of the
0x2218-byte record that goes to the memory card, and the card stays vanilla (section 13). The record is a heap block
reached only through the SDA word `r13-0x77B0` (159 instructions, all in `80073C2C`-`80076ED8`; no `lis` form, no
data word), the root slots +0x1A28 / +0x1A2C and the getter `GetCurrent` `80076ED0` (10 callers), so no instruction
holds a constant inside it and `tables.toml` cannot relocate it (vault: entities/save-record, "Id sites (R5e)").
Routing is therefore done **at the accessors, one `wrap` site each**, not by table rows: `tables.toml` section
`save_record` lists them as `[[unmapped]]` rows with `fallback = "extended_record"`. The accessors bound almost nothing
(only the password slots, unsigned < 4, and `GetStageState`'s 0x2B-0x2D), so an unrouted extended index writes into
another field that goes to the card (measured for index 0x40): a character index lands in the support rows (+0x1204) and in captain 1's adventure
slot (+0x1A08), support 0x40 in the main-menu entries (+0x15E8), stage 0x40 in the captain list (+0x1648) (vault:
entities/save-record). The wraps cover:

- the character accessors `80073FF8`, `800748F0`-`80074A90`, `80074B54`-`80074EF8`, `80075ABC`-`80075DBC` and the
  unrolled 24-row count `CountCharasWithTime` `80074D1C`; the support accessors `8007592C`-`80075AA8`; stages
  `80075870` / `800758FC`; special-game slots `80075730`-`8007585C` and the difficulty bits `80075300` / `800753E4`;
  the captain accessors `800751D4`-`800751FC`, `80075E88` / `80075ED8`; battle types `80075F4C` / `80075F9C`
  (vault: entities/save-record);
- the three accessors that hand out a pointer into the record, which return a pointer into the extended record for an
  extended index: `GetCharaSlot` `80073F90`, `GetAdventureSave` `800750F4`, `GetRankingTable` `80074F58`; and the
  direct writer of a captain slot, `UpdateSaveConfirm` `801A138C` (vault: entities/save-record);
- the {id, state} lists the menus search by content (captains +0x1630, main menu +0x15D8, Grand Battle +0x1600,
  Treasure +0x20BC), which hold vanilla ids only: an extended campaign or menu entry gets its state from the extended
  record through the `adventure` / `menu` hooks, never a pair in these lists;
- `OnUnlock` `80076F2C`, whose notice numbers are id + base (character id, 0x18 + support, 0x4E + stage, 0x93 +
  character for Costume Art ...) in a 192-bit field at root +0x1A10 that `QueueNotice` `80071CD4` fills and that ends
  at the record-0 pointer +0x1A28: an extended id gets its notice from a hook (`record.unlock_notice`), never a bit
  (vault: entities/save-record).

`SelectRecord` `8006EEF8` points the one pointer at record 0 or record 1 (slot B, or the snapshot taken when an
adventure starts), and the `KSRecordQuery` readers call every accessor once per record. So the **extended record** is
one block per guest record plus a compare copy, in mod RAM with the vanilla row layout and rows for extended ids only;
a wrap picks the block by comparing `*(r13-0x77B0)` with root +0x1A28 / +0x1A2C. The whole-record functions do the
same to the extended blocks: `SnapshotRecord` `8007607C`, `RestoreAdventureSlots` `80076010`, `HasUnsavedChanges`
`800760D8` (a change only in the extended record also counts), `RefreshCompareCopy` `800761E8`, `LoadSave`
`8007621C`, `LoadSaveKeepSound` `800763B8` and `InitDefaults` `80076610` (vault: entities/save-record). The mod save
store persists the extended blocks; vanilla ids keep using the real record.

As built in phase 4 (17.8 items 14-15): 30 accessors are wrapped (27 rebase the pointer word, three are C++ handlers),
plus six of the seven whole-record functions (all but `RestoreAdventureSlots`), `CreateSaveBuffer` and the `OnUnlock`
guard. The special-game, captain, battle-type, damage-bonus and ranking accessors, the three pointer-returning
accessors and `UpdateSaveConfirm` are not wrapped yet: phase 4 adds no entry to their keys. Ids are routed only while
their registry has an added entry.

**A `base` is only default data.** A new fighter may name a vanilla fighter (`base = "vanilla:luf"`) to copy its rows
as defaults: costumes, model numbers, CharaSpecial hooks, quirk flags, voice table. After loading, the new fighter's
rows are its own; nothing is redirected at battle entry, nothing is restored at exit, and any two fighters can meet in
one battle, two new fighters on the same base included. The same holds for stages (their own record in the hook table
`8032A0F0`, vault: entities/function-map), supports, belongings and campaigns (sections 12.2-12.5); battle items get appended type records instead (section 12.8).

**Stages (R5b).** The stage registry has 14 tables (34 rows for ids 0-0x21, the code names 42 with `db0`-`db7`, the
grid order and the unlock events 20), every one reached through one accessor and no data word (vault:
entities/stage-select, "Stage-keyed tables and their sites"). Four facts change the general scheme:

- The hook records `0x8032A0F0` are found by content, not by index: two 34-step loops (`li r0,0x22` at `80064190`,
  `8006454C`) compare word 0 with the id (vault: entities/function-map). The relocated copy holds the new records
  behind the vanilla ones, and the two loop counts are `[[bound]]` rows with the registry size; an extended stage
  needs a record or the copy reads from address -4.
- Single-stage tests become `[[quirk]]` rows with the flag `as:<id>` ("plays as vanilla stage id"): set for that
  vanilla stage and for every new stage whose `base` is it, so the stage objects, voices, fighter effects and
  Duck Race code of the base (about 50 sites, 0x21 alone 17) run for the new stage too. Besides `eq` and `tree`
  the stage code tests equality without a compare (`subfic rA, id, k`, `subi`, `or`, then a shift; `8006517C`,
  `800C106C`; vault: entities/stage-select), test kind `arith`, which the translator rewrites at the `subfic`.
  Every tree now has its full id set and span (R5k), and three readers take the id without a getter: Baratie's
  `ResetIntroObjects` (StageMan +4 at `8005DF18`, tree 2-3), `StageTable::GetAppearPosition` (r13-0x7668, stage 4
  at `80129714`) and `Stage::InitEnemySpawner` `80062600` (vault: entities/stage-select, "Audit completion (R5k)").
- `InitEnemySpawner` searches the 99 enemy-group rows `0x8032AB08` for the stage's first row (`li 0x21` / `mtctr`
  unrolled x3 at `8006262C`, not found = row 0) and clamps the stored stage id to 0x21 (`800626DC`), which indexes a
  fifteenth stage table, the spawn points `0x80339940` (0xC8 per stage, 33 rows, read by `ChooseEnemySpawnPoint`
  `8006173C`). The table is relocated, the clamp is an ids / read `[[bound]]` (delta -1), and the group search is
  the provider `stage.enemy_groups`: a new stage without groups gets row 0 as a vanilla stage without a row does
  (vault: entities/stage-select, entities/adventure-battles-and-rewards).
- **Enemy groups are a registry of their own (R5ad).** The group index is one byte, block +0xC of the battle's
  special-game block (battle parameter +0x40 = request +0x40 in Grand Adventure, `SetupAdventureBattle` `80071344`;
  menu +0xEC in the Grand Battle menu, `SetupMenuBattle` `800715A4`): written with `stb` by `BuildBattleRequest`
  (`8019E58C` event type 1, `8019E6C8` type 6, 0 for types 7-0xB) and by the Rumble levels (`801AB074`-`801AB104`),
  read with `lbz` (`800626FC`) into the word Stage +0xBE4. In vanilla play every battle that runs the spawner (types
  0xB / 0x11 and adventure battles with helpers, `Battle::SetupStageAndOptions` `8004FD14`) has a block, so the block
  names the group and the stage search decides nothing *inferred* (vault: entities/adventure-battles-and-rewards,
  entities/stage-select). The group rows (`enemy_group.rows`, 0x10 each) and members (`enemy_group.members`, 100 x 6
  bytes per group) are `[[table]]` rows keyed by `enemy_group` with capacity 256 (the byte), relocated with the sites
  of `InitEnemySpawner`, `UpdateEnemySpawner` `80060ADC` and `ChooseEnemySpawnPoint`; no data word points into them.
  New groups take ids 99-255 without widening anything; the group's strength and each member's strength (0-10) index
  the fixed 11-row tables `0x8033B4C0` / `0x8033B518`, which the registry checks instead of relocating (vault:
  entities/adventure-battles-and-rewards, "Group index, readers and spawn points").
- The random pools (`PickStage` `80071848`) are one 32-bit word with bit `1 << id` per open stage and rotate by 20;
  `slw` takes the shift's low six bits, so `1 << 0x40` sets the bit of stage 0. That function, the stage select's
  list (`801C95CC`, with the values 0x14 / 0x15 for RANDOM / VARIOUS and picture indexes 0x1A + id and 0x2F + id),
  the flag-0x800 test `id < 0x14` after the round draw (`800524D0`) and the unlock table copied to the stack
  (`801782FC`) are `[[unmapped]]`: hooks `stage.random_pool` (`80071848`), `select.stages` (`801C95CC`),
  `stage.round_drawn` (`800524D0`) and `adventure.event_unlocks` (`801782FC`) replace them (vault: entities/stage-select).
- Stage ids also appear as immediates: Training `li 0xC` (`801ADE9C`, vault: entities/training-mode), the
  special-game stages in `Battle::Setup` (15 sites, vault: entities/special-games) and the Rumble Battle levels
  (`801AB070`-`801AB108`, vault: entities/battle-settings). They are `[[unmapped]]` rows, not rewritten: the Training
  literal sits under the internal wrap `battle_menu.exit_settings` (`ApplyExitSettings`, `801ADA80`, vault:
  entities/stage-select), which runs the filter `training.stage` after the base body; the special-game and Rumble
  Battle literals are served by the filter `special_game.stage`. Each `Battle::Setup` immediate belongs to one
  battle type (jump table `0x80329DC4`) or, for type 2, one adventure event type (`0x80329DA0`), so the filter
  receives (type, event type, vanilla stage); type 0xD (Usopp Duel) draws `rand % 0x14` until an open stage
  (`80051FC8`), which the same filter may redraw from `stage.random_pool` (vault: entities/stage-select,
  entities/special-games). The `addi 0x22B0` in `Battle::Setup` (`80051C60`, `80051F68`) is a BattleJob list, and
  the two camera rows past 0x21 are gap rows (vault: entities/stage-select).

The per-stage states at record +0x1548 (20 words, vault: entities/save-record) stay vanilla like the other record
arrays; `GetStageState` `800758FC` gets the fallback `extended_record`.

**Unmapped sites and their hooks (R5h, settled).** Every `[[unmapped]]` row of `tables.toml` now names its
replacement: `entry` (the start of the function that holds `at`; 38 of the 83 `at` lie inside a function), `proto`
(the Ghidra signature, or the arguments the code shows), `hook`, `kind` and `no_mod` (what runs when no mod content
is involved). Each entry becomes one wrap site of `sites.toml` (9.1). The 83 rows fall on 80 entries and 36 hooks:
31 rows under 12 providers keyed by content (17 of them `adventure.campaign`; also `fighter.voice`,
`ai.choose_target`, `stage.light_color`, `stage.damage_ignore`, `status.tick`, `adventure.dialogue_lookup`,
`treasure.picture`, `adventure.start`, `adventure.ending`, `adventure.unlock`, `record.unlock_notice`), 11 under 7
lists (`select.characters`, `select.stages`, `select.supports`, `select.captains`, `stage.random_pool`,
`menu.special_games`, `menu.card_sets`), 2 under the filter `special_game.stage`, 15 under 13 internal wraps with a
C++ handler (A.17), 22 extended record routes (`record.route` 19, `record.mirror` 3) and 2 data-only rows. Rows in one
function share its hook: the two rows of `InitDefaults` `80076610`, the Training stage and the Duck Race mount of
`ApplyExitSettings` `801ADA80`, the captain items and pairs of `StateSetupList` `801926C8`. Every hook's vanilla path
is the base body, so a game with no mod content runs each hooked function as today; the vanilla loops and switches
are not widened, and extended entries go to runtime pages, side blocks or the extended record. Two rows of the
R5a list are not id sites: the `cmplwi 0x17` switch in `DamageMain` `8003EA30` (`8003F090`) reads the reaction kind
of the pending attack (fighter +0x1FD8), and the one at `800DE814` the state of a stage object (`StageObj::GetState`
`800CBFC4`) in `Update` `800DE7AC`; both stay vanilla. The speaker switch at `8018B6E0` lies in
`KSEventScript::StateRunRow` `8018B08C`, whose case blocks Ghidra keeps outside the function body. (vault:
references/character-ids, entities/stage-select, entities/grand-adventure, entities/save-record,
entities/special-games, entities/status-effects, entities/battle-pause-menu-and-cheats)

**Missed sites.** A site the audit missed still reads the vanilla table, which stays in place, so vanilla ids keep
working there and only an extended id reads past it. A missed site whose constant folds already fails the build
(matching rule above); the guard covers the rest. In developer builds the translator emits, on every load and store
whose address is not a translate-time constant, range tests against the merged spans of the mapped vanilla tables
(for characters `0x802E97F4`-`0x80300E68`, `0x803013C8`-`0x80302A18`, `0x803180A8`-`0x8031A980`, `0x8031B1D0`,
`0x8033D520` and `0x80348020`, vault: references/character-ids, entities/function-map) and an exact test
only inside them. No rewritten site touches a vanilla range any more, so each hit is a missed site: it is logged once with
the guest address of the instruction (known at translation time) and the address it read, and added to the map. For a
`writable` table the hit is fatal, because the vanilla rows there are no longer updated. Release builds emit no guard.

## 9. Hook substrate and Hook Hub

This section replaces the existing override and hook systems. After it is built, the runtime has no
`PPC_NATIVE_OVERRIDE`, no `REGISTER_NATIVE_*`, no Base / ModTranslated / Native priorities, no `NextTranslation` /
`BaseTranslation`, no regex scan of the runtime source by the translator and no `OPGA_HLE_<X>` switches for the
features that become bundled mods (full list in section 17; the integrated changes keep theirs, 9.6.1).

### 9.1 Hook sites

A **hook site** is the only place where host code meets a guest function. All sites are declared in one manifest,
`projects/opga/sites.toml`, which the translator reads instead of scanning `runtime/src`:

```toml
[[site]]
address = 0x80092F88
name = "game.fighter_change_hp"        # unique; the hook points of 9.2 are built on it
kind = "wrap"                          # platform | wrap | thunk
signature = "void(ptr fighter, s32 delta)"   # EABI arguments r3.. / f1.., return r3 / f1
thread = "game"                        # game | job | interrupt (section 9.7)
vault = "entities/battle-pause-menu-and-cheats"

[[site]]
address = 0x801FF860
name = "sdk.dvd_read_async_prio"
kind = "platform"                      # SDK function: the guest body is not translated
signature = "s32(ptr block, ptr dst, s32 len, s32 offset, ptr cb, s32 prio)"
provider = "hle/storage/dvd.cpp"
effects = "eabi"                       # or an explicit list for the few non-EABI SDK routines (OSContext ...)
vault = "entities/main-dol-layout"

[thunks]
count = 4096                           # section 9.5
base = 0x81FFC000                      # the top 16 KiB of mod RAM, reserved (sections 9.5, 11.3)
```

| Kind | Translator emits | Runtime binds | Who may attach |
|---|---|---|---|
| `platform` | no body; every direct and indirect call goes to `platform::<name>` | at link time, exactly one C++ provider per site; a missing or second provider fails the build | platform tier only (SDK HLE) |
| `wrap` | the body as `base_<addr>`, an entry `site_<addr>` that calls the site's resolved chain; never inlined | the Hook Hub resolves the chain at freeze to one function pointer per site (no subscriber: the pointer is `base_<addr>`) | integrated fixes (9.6.1), bundled mods, user mods, through hook points (9.2) |
| `thunk` | entries in the indirect-dispatch table for `count` addresses at `base` | each forwards to `HookHub::InvokeThunk(index, cpu)` | registries and mod screens hand them out (9.5) |

Properties:

- **One declaration per address**, checked by a `check-sites` tool that replaces `check-bindings.mjs`: the address is a
  function start in `MAP.txt`, the name is unique, the signature matches the Ghidra prototype in project `opga`,
  every `platform` site has exactly one provider.
- **Declared effects instead of derived ones.** Wrap sites follow the EABI by construction (the chain is entered and
  left like a normal call), so the translator no longer needs to derive a register contract from C++ source
  (`translator/src/Translator.Core/Analysis/RuntimeNativeGuestEffectAnalyzer.cs`). Platform sites declare `effects`.
- **Typed adapters are generated.** From `signature` the translator writes a C++ adapter that reads the arguments from
  the guest context and writes the result back, so subscribers never touch registers.
- **Cost.** A platform site is a direct call to its provider, as today. A wrap site costs one indirect call through a
  pointer fixed at freeze, or nothing extra when nobody subscribes (the pointer is the base body).
- **Adding a site is a runtime change.** A new site needs a translate stage, like a new native today
  (wiicompiled page of the recomp vault). Mods cannot declare sites; they ask for hook points in a runtime release.
  The player's machine compiles the game (`launcher/README.md:96-118`), so a site added by a runtime update reaches
  players with the next local rebuild, which the build fingerprint already triggers.

As built in phase 3 (17.7 item 4): the pool is the one `[thunks]` table above (`base`, `count`), not `kind = "thunk"`
rows, which check-sites refuses; the translator emits nothing for it, and the runtime registers one native per thunk
before the function registry is finalized (no `HookHub::InvokeThunk`).

**Sites of the work-object side blocks (R5w).** No work object behind a `write` bound can grow in place (8.3), so
each one gets a `wrap` site on the function that allocates and fills it; the handler runs the base body for the
vanilla ids and builds the rows of extended ids in a side block it owns. `texture_slot` needs no site of its own.

| Hook point (A.17) | `wrap` site | Work and side block | Vault |
|---|---|---|---|
| `pause.record_rows` | `PauseRecord::Init` `80161B9C` | 0xD1C work: rows of 0x7C at +0x24 and pointers at +0xBC4 (loop `80161CD4`), four `MenuItem`s from +0xC24; the side block holds the rows and pointers of extended ids | references/character-ids, entities/battle-pause-menu-and-cheats |
| `treasure.gallery_rows` | `TreasureGallery::Init` `801DFA04` | 0x1E8 work, four 24-word arrays +0x18 .. +0x198 (fill `801DFB94`), fields from +0x198; the side block holds four words per extended id | references/character-ids, entities/treasure-menu |
| `treasure.share_rows` | `Treasure::InitBelongings` `801DB8B8`, `Treasure::Init` `801DBD50` | 0xD6C share block: flags 24 x 0x24 at +8, rows of 0x68 at +0x380 (`801DBA44`), fields at +0x368 and from +0xD40; the side block sits next to it | references/character-ids, entities/treasure-menu |
| `texture_slot` | none: a slot map over the relocated `texman.slots` (8.3) | slots 0x48 + i (character select) and 0x88 + i (party select) of the 256-slot copy, computed by the widened loops (`801C14AC`, `80181EEC`) and `select.costume_pac`; `TexMan::Init` `802CC444` clears the copy through the widened `[[bound]]` `802CC454` | references/character-ids |

The functions that read the side-blocked arrays after `Init` are known (R5af; vault: references/character-ids,
"Readers of the side-blocked arrays (R5af)"): each hook point's row in A.14 / A.17 lists the readers it wraps, as
further `wrap` sites or as reads through the hook. Where the sprites and pictures of extended ids go in these works
(R5ah) is left for the implementation (18.2).

### 9.2 Hook points

A hook point is the mod-facing name for one or more wrap sites plus a typed context: `battle.damage` is built on the
site at `80092F88` (vault: entities/battle-pause-menu-and-cheats) with a context that names the attacker, the defender, the hit and the stage instead of raw
pointers. The full catalogue, in seventeen groups (sixteen for mods, one internal), is Appendix A. Each hook point
has:

- a stable name (`battle.damage`, `stage.update`, `menu.top`);
- a kind from 9.3 that fixes how several subscribers combine;
- a typed context built from guest state through schemas (section 10.3);
- a thread rule (9.7);
- for battle hook points, whether it fires during the secret-attack heap swap and so must not read heap-5 objects
  kept from before it (11.3, "What runs in the window");
- the API version that added it (section 15).

Hook points are defined in the runtime (`runtime/src/mods/points/*.cpp`), not in the manifest, so one site can carry
several hook points (the scene router `8006D934` gives `scene.change` and the scope changes of section 6.4) and one hook
point can span several sites (`sound.play` covers `80232FC0` and `80231A20`) *(vault: entities/boot-and-title, entities/main-dol-layout)*.

### 9.3 Hook kinds, combination and freeze

| Kind | What a subscriber does | Combination of several subscribers |
|---|---|---|
| `event` | observes (round started, fighter KO'd, scene changed) | all run, in tier then load order; cannot change the hooked call or its value; a handler may still write schema fields marked writable and call actions (10.4) |
| `filter` | gets a value, returns a value (damage, gauge gain, music track, CPU level, a menu list) | chained in tier, then priority, then load order; each sees the previous result |
| `filter` (phased) | two halves: `before(ctx)` may change the call's inputs, `after(ctx, result)` may change its result and see what the call did | `before` halves in chain order, then the base exactly once, then `after` halves in reverse chain order |
| `veto` | answers allow / deny (may this attack hit, may this menu entry open) | all run; any deny wins; the denying mod is logged |
| `provider` | decides for one **key** (the logic of stage K, the AI of fighter K, the screen S) | exactly one per key: the content's owner, otherwise vanilla. Another mod takes a key only with `override = true` (reported); the provider may call `vanilla()` to run the game's code (the base body, or the provider below it) |
| `list` | adds, removes, moves entries of an ordered list (menu entries, select grids, random pools) | operations apply in tier then load order against stable entry ids and anchors |

There is deliberately **no "around any function" kind**, for user mods and for the runtime's own modules alike. The
only full replacement is a `provider`, and it is always bound to a key, so two parties replace the same logic only
when they claim the same content, which the conflict report shows by name.

**Phased filters** exist for hook points whose effect depends on fighter or battle fields the call reads and writes
(No Knockdown and Always Defense Break set fields before `8003EA30` and `800543A0` run and restore them after; Infinite
Time holds the clock across `800A2C38`, vault: entities/battle-pause-menu-and-cheats). A phased filter cannot skip the
base or call it twice, so it is not an around hook: the base always runs once, and the fields a `before` half may
write are the ones the hook point's context schema marks writable. Appendix A marks the phased hook points.

Besides hooks, the catalogue has **queries** (read-only views such as `menu.targets`) and **actions** (curated game
calls such as `card.save`, section 10.4). Neither takes part in a chain.

**Freeze.** Subscriptions are made while the loader runs. When it is done the hub resolves every wrap site's chain to
one function pointer and every hook point's subscriber list to a fixed array, then refuses further subscriptions
(as the function registry refuses registrations after `Finalize` today, `runtime/src/abi_bridge.cpp:328-336`). In
developer mode, script reload swaps the handlers inside a frozen subscription, never the chain shape.

### 9.4 Example

```lua
-- two mods, both active, both well-defined
opga.hook.filter("battle.damage", function(ctx, damage)      -- mod A: double damage in the rain stage
  if ctx.stage.id == "vanilla:arb_1" then return damage * 2 end
  return damage
end)

opga.hook.filter("battle.damage", function(ctx, damage)      -- mod B: no chip damage on guard
  if ctx.hit.guarded then return 0 end
  return damage
end)
-- result: B(A(base)) in load order; the report lists both subscribers on battle.damage,
-- and the bundled cheats-menu mod (bundled tier) runs before both when its damage cheats are on
```

### 9.5 Callback thunk pool

The game calls many things through function pointers: stage hook slots (18 per record, copied to StageMan +0x1C,
vault: entities/function-map), pack entry handlers for types 0x20-0x2F (`80252638`, vault: references/fsm), task
update / draw processes (vault: entities/menu-framework), gimmick and item types (`801252F4`), per-character
CharaSpecial hooks (`0x803009D8`). An indirect call to an unknown address is fatal (`abi_bridge.cpp:260-289`).

The `thunk` sites of 9.1 give a pool of guest addresses that the indirect dispatch knows from the start. Registries
hand them out: a scripted stage gets up to 18 for its hook record, a mod screen two for its task processes, a fighter
one per scripted CharaSpecial slot. The game only sees ordinary function pointers; a thunk that was handed out runs
its owner's provider, one that was not is a reported fatal error, as today.

**Placement: 4,096 thunks at `0x81FFC000`-`0x81FFFFFF`, the top 16 KiB of mod RAM (11.3), 4 bytes apart.** The
dispatch itself needs no bytes there: `FindRawByAddressPtr` is a hash lookup by address
(`runtime/include/guest_abi/dispatch.h:343-354`), so any address would do. The pool still sits inside mod RAM
because a guest pointer the game calls should behave like a MEM1 code address in every case no scan can rule out.
What was checked (task R6a; vault: entities/main-dol-layout, "Pointers outside MEM1"): the consumers keep a callback
as a plain word and only test it against 0 before the call (pack-entry callbacks in `LibFile::LoadAllThread`
`80253C44` and set by `80252638`, vault: references/fsm; StageObj type callbacks +0x50..+0x5C stored by
`801252F4`; `CharaSpecial::Init` `800822B8` on `0x803009D8`; the hook record `0x8032A0F0` copied word by word by
`Stage::Init` `80064560`; task processes stored by `Task::AddUpdate` `80258BBC`, all in vault:
entities/main-dol-layout). No game code writes or patches code (`icbi` only in SDK boot and cache code), no
`addis 0x4000` or `subis 0x8000` site takes a callback, and `OSCreateThread` HLE passes the entry address to the
fiber unchanged (`runtime/src/hle/os/os_thread.cpp:248-301`). A pointer that reached a read, `+ 0x40000000` or
`& 0x3FFFFFFF` anyway would land on mapped bytes of mod RAM or its aliases instead of the unmapped pages a
`0x9F000000` pool would hit (11.3) ^[inferred]. The runtime fills the 16 KiB with the `trap` word `0x7FE00008` and
never allocates there; the mod heap (slot 14) and the rest of mod RAM end below `0x81FFC000`. Only the cached
addresses are dispatch entries: no vanilla code calls through an alias.

As built in phase 3 (17.7 item 4): the pool is at `0x81FFC000`-`0x81FFFFFF` as placed, trap-filled, with the runtime
arena below it (there is no mod heap, F15). `mods::thunks` hands thunks to C++ owners only (scripts never see one),
before and after the freeze; a call to a thunk nobody holds is a fatal report naming its index and last holder. No
registry or mod screen uses the pool yet.

### 9.6 Tiers and bundled mods

Every subscriber belongs to a tier. Tiers order chains and decide what may be attached where:

| Tier | Who | Attaches to | Can be turned off |
|---|---|---|---|
| `platform` | SDK HLE: OS, GX, VI, AX / MusyX `sal`, DVD, CARD, PAD, AR, C stdio (226 replacements today) | `platform` sites only, one provider each | no |
| `runtime` | the integrated fixes of 9.6.1 (menu pictures reload, CRI stream stop, sound mode on load, heap failure report, and the new MusyX deferred-pop fix): part of the runtime, not mods | the sites of the functions they fix, ordered first (as built, `sound_mode.cpp` wraps `SoundMode::IsStereo` and `Sound::SetOutputMode` on two `wrap` hub sites like the other fixes, 17.4 item 1; vault: entities/function-map, entities/main-dol-layout) | as today: their `OPGA_HLE_<X>` test switches; never on the Mods page |
| `bundled` | the runtime's optional game features, now mods in C++: `cheats-menu`, `mouse-menus`, `adventure-autosave`, `quick-start`, `credits-skip`, `model-outline` | hook points like any mod | yes, on the Mods page |
| `user` | mods from `mods/` | hook points | yes |

Bundled mods use the C++ form of the same API that Luau mods use (section 10.3): they subscribe to `menu.pause`,
`battle.damage`, `battle.clock`, `menu.texture` ... instead of owning addresses. They replace the hand-made chaining
between modules (`runtime/src/hle/opga/adventure_save_hooks.h`, deleted in phase 0 step 9) with ordinary chains, and they are the first
test that the API is enough: if the cheats menu cannot be written as a mod, a hook point is missing.

The bundled mods' switches move from `[game]` keys and `OPGA_HLE_<X>` variables to the Mods page and `[mods] disabled = [...]`
in `Config.toml`; their own settings move to `[mods.<id>]` (section 11.4). A one-time migration reads the old
`[game]` keys (`cheats_menu`, `mouse_menus`, `adventure_auto_save`, `auto_load_save`, `skip_logos`,
`skip_opening_movie`) and `[video] model_outline` and writes the new ones (as built in phase 0: 17.4 item 9).

#### 9.6.1 Integrated runtime changes (not mods)

Decided on 2026-12-30: these stay integrated changes of the runtime, as they are today. They are not mods, are not on
the Mods page, and keep their behaviour, their settings and their switches. They do not become bundled mods:

| Change | Source | Kept as |
|---|---|---|
| Button prompts: the game's button pictures show the bound keyboard or gamepad buttons | `runtime/src/button_prompts.cpp` | host code on aurora's texture loads, no guest site; `[video] button_prompts` / `keyboard_prompts` |
| Fix: Battle menu pictures reload | `runtime/src/hle/opga/menu_pictures.cpp` | `runtime` tier on its `wrap` sites; `OPGA_HLE_MENU_PICTURES` |
| Fix: CRI stream stop | `runtime/src/hle/opga/stream_stop.cpp` | `runtime` tier on its `wrap` sites; `OPGA_HLE_STREAM_STOP` |
| Fix: sound mode on load | `runtime/src/hle/opga/sound_mode.cpp` | `runtime` tier on its `wrap` sites (as built, 17.4 item 1); `OPGA_HLE_SOUND_MODE` |
| Fix: heap failure report | `runtime/src/hle/opga/heap_watch.cpp` | `runtime` tier on its `wrap` sites; `OPGA_HLE_HEAP_WATCH` |
| Fix: MusyX deferred group pop (new, 11.2) | `runtime/src/hle/opga/sound_pop.cpp` (built in phase 3, 17.7 item 21); `SoundBank::PopGroup` `80231520` (vault: references/musyx-banks) | `runtime` tier on a `wrap` site of `80231520` (`sound.pop_group`, A.17): a drained deferred pop calls `ClearFxBase` with the deferred group's word instead of the caller's; `OPGA_HLE_SOUND_POP` |
| Host settings: aspect ratio, graphics options, music / effects / voice volume, key bindings, mouse camera drag, rumble, Discord status, FPS counter | `runtime_config.h`, `settings_overlay.cpp`, `dynamic_aspect.cpp`, `audio_categories.cpp`, `input_mapping.cpp`, `discord_presence.cpp` ... | host code and `Config.toml` / F10 settings; mods cannot change them (section 16) |

Mouse menus were weighed for this list and stay a bundled mod: the pointer targets of 12.1 item 7 carry their
per-screen knowledge, `input.pointer`, `input.pad` and `menu.pick` do the rest, and only the arrow itself is host code
(`ui.pointer`, `runtime/src/mouse_pointer.cpp`). If the adapters turn out not to cover a screen, mouse menus move here.

The only change to the four existing fixes is how they attach: a `sites.toml` row instead of a `REGISTER_NATIVE_*` line,
once the old macros are gone (17.3). The MusyX pop fix is the one integrated change that did not exist before; it is
written on its `wrap` site directly, and its run with an out-of-order release is a check left for the implementation
(18.2).

As built in phase 3 (17.7 item 21): the pop fix exists (`hle/opga/sound_pop.{h,cpp}`, owner `runtime:sound-pop`, on
the wrap row `80231520`, off with `OPGA_HLE_SOUND_POP=0`). A vanilla route already releases out of order: at the end
of a Versus battle three deferred pops are drained in one call, and the fix clears their FX bases.

### 9.7 Threads

Guest threads run as fibers on the runtime's CPU (`runtime/src/fiber_manager.cpp`). Hooks fire on the guest fiber
that called the function, which gives one logical thread for scripts. A site's `thread` field marks the others, whose
hook points are either data-only (no script) or queue an event to the next frame:

- `job`: the pack job thread `80253FEC` (priority 31, vault: references/fsm) and pack entry callbacks: data-only for scripts, the VFS and
  registries serve them in C++;
- `interrupt`: DVD completion callbacks in the deferred interrupt context (`dvd.cpp:233-240`): platform tier only;
- the audio mixer and the GX worker are host threads and have no sites.

## 10. Scripting

As built in phase 3 (17.7 items 5-14): Luau 0.751 (interpreter only, no JIT) in `runtime/third_party/luau`, one
sandboxed VM per mod with `[scripts] entry` and `capabilities.scripts = true`. The budget is by time, not by
instruction count (Luau has no count hook): 2 s for the entry chunk, 100 ms per call, 250 ms per frame. A script error
or budget stop stops that mod's scripts (its handlers pass through) and shows in the log, the report and the Mods page
row; there is no toast and no developer reload yet. The API built so far is `opga.log`, `opga.api`, `opga.hook`,
`opga.options`, `opga.mem`, `opga.actions.ping`, `opga.text` and `opga.sound`, on an opt-in binding layer of 16
points; actions run at the `frame` point (`8007F4BC`).

### 10.1 Choice: Luau

| Option | For | Against |
|---|---|---|
| **Luau** (chosen) | sandbox by design (no `io`, `os`, `load` of bytecode), fast interpreter, gradual types, MIT, small C++ embed, same on every platform | a new dependency |
| Lua 5.4 | well known | sandboxing is manual |
| WebAssembly | any language, strong isolation | heavier embed, harder for modders, marshalling cost per hook |
| native DLL / compiled-in C++ | full speed | no stable ABI, a crash takes the game down, unsafe to share; compiled-in mods would need a rebuild per mod set |

C++ stays the language of the `platform`, `runtime` and `bundled` tiers (section 9.6), which ship with the runtime and use
the same hook points as Luau mods. User mods have no C++ tier: a native mod would need a stable exported ABI, and a
site it declared itself would bring back address hooks.

### 10.2 VMs and lifetime

- One Luau VM per mod; a script error disables that mod's subscriptions, shows a toast, logs a trace.
- Per-call budget (instruction count) with a warning in developer mode; a runaway handler is stopped and disabled.
- `developer = true` reloads scripts and textures on a key press and at every scene change.

### 10.3 API surface

```
opga.hook.event / filter / veto / provide / list      Hook Hub (section 9)
opga.registry.<kind>.get(id) / all() / visible(id)     read registries (writes happen in content/ data)
opga.battle      fighters, stage, rules, clock, spawn effects, play sound
opga.fighter     state, action, CHARAPARAM (max HP +0x120, damage taken +0x122, HP left +0x124, skill charges +0x12A),
                 position, input, change HP (80092F88)    vault: entities/battle-pause-menu-and-cheats
opga.ai          see section 12.2.6
opga.stage       objects, gimmicks, camera
opga.menu        screens, lists, sprites, cursor, dialogs, pointer targets, pick (section 12.1)
opga.input       pad words per port (filter), every host button (press, release, held), pointer, capture,
                 bindings, device; keyboard keys bound to no GameCube control need capabilities.input_host (10.5)
opga.card        card tasks, dialog answers, save, follow-up tasks (Appendix A.5)
opga.record      the game's save record: loaded, changed, fields (A.6)
opga.status      statuses and item effects of a fighter: get, set, clear (A.10)
opga.item        battle items and hazards: spawn, appear tables, contents (A.11)
opga.settings    the game's own Options: get, set (settings_write), changed, read filter (A.7)
opga.ui          sprites drawn by the game, the menu pointer, live texture swaps, clear colour (Appendix A.16)
opga.scene       scene results, push
opga.adventure   campaign state, crew, events, flags
opga.text        labels and dialogue pictures (section 11.1)
opga.sound       play cue, music
opga.save        this mod's store (section 13)
opga.options     this mod's options
opga.log
opga.mem         raw guest memory, only with capabilities.memory_raw
```

Guest structures are exposed through **schemas** the runtime keeps (generated from the Ghidra types of project
`opga`): scripts write `fighter.param.max_hp`, never `read16(p + 0x120)`. The schema is versioned with the API
(section 15). Raw memory stays possible for research mods but is a declared capability the Mods page shows.

### 10.4 Actions: making the game do something

A script changes values through hooks and schemas. When it needs the game to *do* something it would not do this
frame (start a card save, move a list's selection, end the credits, draw a sprite), it calls an **action**. Actions are
the only guest calls a mod can cause; there is no call-any-address API, also not with `memory_raw`.

- Each action is a C++ wrapper in the runtime around game functions named in its catalogue row (Appendix A), with typed
  arguments, checked state (`adventure.credits.skip` only while the scroll state runs, `card.save` only when no card
  task runs) and a version.
- An action runs on the game fiber at a safe point it declares: inside a named hook (`adventure.credits.skip` from
  `adventure.credits.scroll`), or queued to the next `frame` event.
- An action that the game's state refuses returns `false` and logs why; it never half-runs.
- New actions come with runtime releases, like hook points.

### 10.5 Host input

The game reads only GameCube controllers. Mods that react to the PC's mouse and keyboard get them from the runtime:

- `input.pointer`: the mouse position on the 0-1 sprite plane and the 512 x 448 frame (vault: entities/menu-framework),
  already corrected for the window's aspect and letterbox, and the wheel; nothing while the F10 overlay holds the
  input or the pointer is outside the picture.
- `input.bindings`: which host input drives which GameCube control on which port, as F10 > Controls set it. A mod
  asks "is the control bound to the left mouse button pressed on any pad" instead of naming gamepad buttons.
- `input.device`: which kind of device each port used last.
- `input.pad`: a filter on each port's words after the frame's controller read. It is the only way a mod presses a
  GameCube button, so a pressed button reaches the game exactly as a real one does.
- `input.button`: press and release events and the held state of every host input, by the name F10 > Controls
  shows (a key, a mouse button, a gamepad button), with its device, its port and the GameCube control bound to it. The
  mouse buttons are inputs like any other; the pointer adds only the position. Keyboard keys that drive no GameCube
  control need `capabilities.input_host`, shown on the Mods page, so a mod does not see what is typed without saying so.
- `input.capture`: while a mod uses a host input (a mouse button to pick a menu item, a key for its own screen), the
  GameCube control bound to it does not see it, so one press is not also a controller press.

## 11. Shared services

Memory is not a design limit. The recompilation runs on a PC, so the runtime gives mods whatever memory they need: mod
RAM (11.3), a larger ARAM, larger or extra heaps, and relocated tables with more slots. Budgets, headroom figures and
"how much is free in vanilla" numbers below are background, not caps a mod has to fit into; where a vanilla limit is a
fixed array or a loop count in the game code, the fix is a relocation or a hook (8.3), not a smaller mod.

### 11.1 Text service

Menus and dialogue are pictures (vault: references/menu-texture-groups, references/adventure-map-scripts). The text
service turns strings from `lang/<language>.toml` into the same textures:

- styles copied from the vanilla groups (menu labels, help line, dialogue lines 41 pixels high in C4, name plates,
  command chart names), each a font, size, colours and the GX format of the vanilla pictures;
- a bundled font with the glyphs the game lacks, plus the game's own menu-font glyphs where they exist (the cheats menu
  already builds labels from them, `runtime/src/hle/opga/cheats_menu.cpp:1-14`);
- results are texture records in a free group (groups 0x30-0x3F are handed out by `802CC2B4`, vault: references/menu-texture-groups),
  or entries inside composed packs, cached per set hash.

As built in phase 3 (17.7 item 19): strings from `lang/<code>.toml` (English fallback) and menu labels only, drawn from
the game's own 33-pixel menu-font glyphs (a string with a letter the font lacks is refused, naming the letters). No
bundled font and no dialogue, help-line, name-plate or command-chart styles yet. The pictures are C4 records in the
mod-RAM arena, served through `menu.texture` as group 0xB keys 0x110-0x1FF rather than a free group, rendered in guest
memory at first use and kept per owner and text for the run (no set-hash cache). The cheats menu is built on the
service, with byte-identical labels.

### 11.2 Sound service

- Mod authors ship WAV, FLAC or OGG; the loader converts them once to ADX like the vanilla entries (encoding 3,
  4-bit, 48,000 Hz; stereo for music, mono for voices, vault: references/afs), caches them, then appends them to the
  composed AFS (section 6.2). 48,000 Hz rather than the 32 kHz of the game's output (README): Play `80232FC0` picks
  a free ADXT slot by channels and rate, and the slots are made for 48,000 Hz, one for 24,000 (vault:
  entities/main-dol-layout). The game plays them with its own CRI code, so volume categories and Options > Sound
  still work.
- Cues: `sounds/*.toml` gives each sound a string id and a source (a vanilla AFS entry, a mod file, or a MusyX
  sound id inside a bank). Every system refers to cues, never to raw stream ids.
- MusyX banks (R7, vault: references/musyx-banks). A bank is a FileComb (`.hd` / `.msx`) of `.proj` (one SFX group:
  id lists and a 10-byte FX table), `.pool` (sound macros, tables) and `.sdir` (0x20-byte sample entries with a
  0x28-byte DSP-ADPCM coefficient block each), plus a sample body (`.bd` / `.samp`, DSP-ADPCM, 0x20-aligned). The loader
  (`SoundRes::UnpackScore` `80232EB4`, `UnpackWave` `80232D90`, `Register` `80232990`, `sndPushGroup` `80245EAC`)
  takes a **packed sound word** `group << 23 | fx_base`, and a game sound id below 0x4000 is `group << 7 | index`
  (FX = `fx_base + index`, `GetFxId` `80232710`). All 216 vanilla banks and bodies parse and rebuild byte-identically.
- New sound effects that need MusyX (positional battle sounds, fighter voices played by `_ap.bin` / `_status.bin`
  ids, anything a move script names by a game sound id): the loader encodes the mod's WAV to DSP-ADPCM, builds one
  bank per mod (group from the free range 0x5F-0x7F, FX, macro, sample and table ids above the vanilla maxima 0xBAF /
  2,891 / 2,862 / 50 because ids are global among loaded groups and the first loaded wins; each FX a five-command
  one-shot macro; FX entries sorted and contiguous, at most 128 per group), and adds it as a type 4 entry (`.msx`)
  followed by a type 5 entry (`.samp`) whose key 2 is the packed word (vault: references/musyx-banks, "Writing a new
  sound"). The cue then names `group << 7 | index`. Replacing one vanilla sound rewrites the sample and its directory
  entry in the owning bank and keeps FX, group and macro ids; replacing a bank keeps its group id and FX base.
- Limits (vault: references/musyx-banks): 33 free groups x 128 sounds; 32 registered sound resources at once
  (`0x80369D00`), 128 pushed groups, FX tables and sample directories, 2,048 macros and tables, 48 voices; samples of
  all loaded groups and the stream rings share one ARAM area of 0x7FC000 - 0x500 bytes, filled by `aramStoreData`
  `8024ED40` without a bound check, so the service sums the sample bytes of every bank a scene loads and never lets
  them pass the area: memory is not a design limit (section 11), so where mod banks need more the runtime gives MusyX a
  larger ARAM area instead of refusing the bank; the vanilla headroom per scene was not measured (R7a dropped). A bank
  is resident in main RAM (`.hd` size) while loaded.
- **Where a mod bank is pushed and popped** (task R7b; vault: references/musyx-banks, "Push, pop and the resource
  table"). Content-owned sounds go in the pack of their content and are pushed and popped with it by the game's own
  handlers: a fighter's bank in its `_c` pack (word from the fighter table row, 12.4), a stage's in its `_9` pack
  with the word at `.obj_reg` +0x120 (`StageTable::GetFirstWord` `801299E8`; key 4 must be 0, because the second
  source `GetStageValueFE88` `801299D0` reads a zero table and the bank is skipped), a support's in its pack with
  the word at `.spd` +0x10 (copied to type record +0xA0 by `UnpackPlayerCommonData` `8012A51C`; the `.spd` entry
  must come before the bank). Treasure voices take their words from constants in `GetWaveGroupId` `801F15E0`; an
  extended character gets 0, which merges into `oga2_base` and loads nothing, so `treasure.voice_group` (new
  internal filter on that function) answers from the registry. Sounds that belong to no content (menu and UI
  effects, scripts) go in **one resident mod bank** pushed at boot right after `oga2_base` (`PrjRoot::Create`
  `80072B38`) and marked with `SoundRes::SetResident` `8023280C`: it sits under every scene group, so no pop waits
  for it, `ReleaseNonResident` `80232B80` keeps it across a soft reset, and nothing calls `Release` on it. Its `.hd`
  stays in heap 1 (about 0x2F000 bytes free after the boot, R1c) or, when it is larger, in mod RAM (11.3), and its
  samples stay in ARAM, so the service counts it in every scene's ARAM sum. The resident push is the internal hook
  `sound.resident_bank` (A.17).
- **Stack order and the table.** Groups are a stack (`0x80369858`, 42 words); `SoundBank::PopGroup` `80231520`
  defers a pop that is not on top (16-entry lists, no bound check) and drains it after the next pop, but there calls
  `ClearFxBase` with the caller's word, so the deferred group keeps its FX base. Integrated fix (9.6.1, internal hook
  `sound.pop_group`, A.17): the runtime passes the deferred word. `SoundRes::Register` `80232990` has no full-table check (33rd entry: stores
  through a null entry and a group that is never popped) and merges a second bank with an already loaded word, so
  the service gives every mod bank its own word, counts the table per scene (vanilla battle about 14 of 32 with
  `.acx` entries included; vault: references/musyx-banks) and refuses a pack that would pass 32.
- Fallback: anything that needs no MusyX macro or positional mode (menu jingles, announcer lines, music, one-shot
  voice clips the service starts itself) goes through ADX in the composed AFS as above.

As built in phase 3 (17.7 items 20 and 21): the ADX path only. Mods ship 16-bit PCM WAV (no FLAC or OGG); cues are
`content/sounds/*.toml` (not `sounds/*.toml`) and name a mod WAV, a disc stream (`vanilla:<bgm name>`) or a MusyX game
sound id. Music is appended stereo to `oga_bgm.afs`, effects and voices mono to `eventeng.afs`. `opga.sound.play`
and cue ids for `stage.music` are built, and so is the pop fix of 9.6.1. The MusyX mod bank writer, DSP-ADPCM, the
resident bank and `treasure.voice_group` come with phase 6 (fighter voices).

### 11.3 Mod RAM

An extra guest region outside the 24 MiB the game knows about. It holds extended tables the runtime builds,
text-service textures, extended records, the mod heap below and other runtime-owned data the game reads.

As built in phase 3 (17.7 items 1-3): mod RAM is mapped as placed below (8 MiB, three windows on the MEM1 store,
`opga_mod_ram_tests` and an `OPGA_TEST_MODRAM=1` run on Windows), with one runtime arena `0x81800000`-`0x81FFBFFF` kept
on the host and the thunk pool above it. No memory fitting on PC (F15, user decision 2026-12-31): the mod heap (slot
14), its slot-15 retry in `heap.alloc_failed`, the soft-reset rebuild `heap.mod_heap_reset` and the headroom work
described under "Mod heap" and "Heap 5's ARAM copy" below are not built (the scene-leftover report is deferred, 17.7
item 26); those paragraphs stay as the research record. The blocks of the bundled mods moved from under ArenaLo into the
arena, so ArenaLo is the vanilla `0x8040E4A0` again.

**Placement: `0x81800000`-`0x81FFFFFF` (8 MiB), directly above MEM1, with the two aliases MEM1 has: physical
`0x01800000` and uncached `0xC1800000`** (vault: entities/main-dol-layout). `Memory::Config` gets three regions (`MODRAM_PHYS`, `MODRAM`,
`MODRAM_UNCACHED`) on the MEM1 backing store, so all three addresses reach the same bytes the way MEM1's windows do
(the store is already a 32 MiB window, `runtime/src/guest_flat_memory.cpp:363-371`). The MEM1 regions keep 24 MiB, so
the boot block still says 24 MiB (`0x80000028`, `0x800000F0`) and ArenaHi stays below the DVD FST
(`runtime/src/system_bridge.cpp:436-482`): neither OSInit nor the game heaps ever hand out mod RAM. The region can
grow to `0x83FFFFFF` (40 MiB) by widening that window to 64 MiB; it must not go past physical 64 MiB or into a
`0x9xxxxxxx` range. The reserved block under ArenaLo (cheats menu) is not needed.

What was checked (task R6; addresses in vault: entities/main-dol-layout, "Pointers outside MEM1"):

- **No range checks.** No SDK or game code compares a pointer with the end of MEM1: `lis 0x8180` occurs only in
  `__OSInitMemoryProtection` `801FAC88`, which the runtime replaces; the callers of `OSGetArenaHi` `801F6774` and
  `OSGetArenaLo` `801F677C` run at boot or on fatal errors; the memory bounds stored by `SetArenaInfo` `802BCE78` are
  never read (vault: entities/main-dol-layout).
- **Address encodings set the limits instead.** `GXInitTexObj` `80214EB0`, `GXInitTlutObj` `80215498`, `GXCopyDisp`
  `80214390` and `GXCopyTex` `802144F8` keep 21 bits of `address >> 5` (64 MiB); `EXIDma` `8022DE6C` masks with
  `0x03FFFFE0`; `GXSetArray` `80212D1C` and `GXSetCPUFifo` `80211B68` mask with `0x3FFFFFFF` (physical alias); game
  and MusyX code make uncached pointers by adding `0x40000000` (`SupportData::RelocatePointers` `80124710`, the sound
  unpacker at `80043678`, MusyX stream code at `8023C098`), and MusyX `salInitAi` `8024F2F0` / `salCallback` `8024F180` convert the AI DMA
  buffer pointer to physical with `subis 0x8000` (vault: entities/main-dol-layout). A `0x9xxxxxxx` region would wrap in the first and reach
  unmapped `0xDxxxxxxx` in the last, which the fault handler commits as zero pages and only logs
  (`runtime/src/guest_flat_memory.cpp:743-786`). ^[inferred]
- **Translated code** reaches any mapped address through the flat 4 GiB reservation
  (`runtime/include/guest_abi/flat_memory.h:11-16`), and SDK HLE that takes a pointer (DVD reads, AR / ARQ, GX through
  `GuestToHostPtr`) goes through `Memory::Contains` / `GetPointer`, so it works unchanged.
- **Runtime changes the region needs:** `ClassifyBacking` (`runtime/src/memory.cpp:387-396`) puts the three mod-RAM
  regions on the MEM1 store; the helpers that assume 24 MiB take the mod-RAM windows too: `CanonicalizeGxMainRamAddress`
  (`runtime/include/gx_guest_write.h:18-29`, otherwise a texture there is keyed by an unmapped physical address when
  the guest texobj is read back), `MixResolveRange` (`runtime/src/hle/audio/ax_internal.h:59-83`, sound data),
  the aurora write-tracking alias (`runtime/src/hle/gx/gx_guest_write_hooks.cpp:69`, otherwise textures in mod RAM are
  re-hashed on every use) and `InRam` in `runtime/src/hle/opga/heap_watch.cpp:26`. `MainMemory` in
  `runtime/src/hle/opga/ar.cpp:75-79` already masks with `0x01FFFFFF` and fits.
- **The thunk pool** (9.5) takes the top 16 KiB, `0x81FFC000`-`0x81FFFFFF`, filled with `trap` words; the indirect
  dispatch resolves those addresses without reading them, and keeping them inside mod RAM makes a stray read or alias
  conversion of a callback land on mapped bytes (task R6a; vault: entities/main-dol-layout).
- **Checked in the runtime** (task R6c; prototype in the worktree branch `research/modram`, Windows; vault:
  entities/main-dol-layout, "Pointers outside MEM1"). The three regions and the widened helpers above are all the
  mapping needs: `guest_flat_memory.cpp` sizes the MEM1 section from the highest region end, so it grows to 32 MiB
  and the host view of MEM1 runs on into mod RAM unchanged. A test (`opga_mod_ram_tests`) checks the aliasing at both
  ends, the one host range across `0x81800000` and that `0x82000000` stays unmapped. With `OPGA_TEST_MODRAM=1` a
  40-second run to the title screen staged every disc read in mod RAM (77 reads, read back through all three
  windows), moved the 53 CMPR / C4 / C8 textures to `0x81C00000` (loaded through the physical window; the texobj
  field `0x01C00000 >> 5` fits the 21 bits of `GXInitTexObj` `80214EB0`), sent 4,063 ARQ uploads (`ARQPostRequest`
  `802090C4`) and 6,000 AI DMA blocks (`AIInitDMA` `80206B1C`) through mod RAM, with no mismatch and the same
  picture as the vanilla run. macOS (`guest_flat_memory_macos.cpp`) is not run yet: later (implementation check,
  R6f, blocked: needs macOS).

**Mod heap and `heap.alloc_failed`** (not built: dropped in phase 3, F15). Game heaps still hold what the game loads
itself; allocations return 0 without a report, so the loader reports each composed pack's size against its vanilla
size. The heap module (vault: entities/main-dol-layout, "Heap module and free paths"): table `0x803E2F08` of 16
slots; the game creates slots 0 (root), 1 (library init), 15 (the rest of heap 0, `8007F1C0`) and 5 (a battle, 3 MiB,
`80051864`), and in a battle its own allocation hooks `8004C5EC` / `8004C584` already fall back from slot 5 to slot 15.
`802BBEE4` is the handle allocator, not a free path; the free paths are `802BC15C`, `802BCE98`, `802BC718` and
`802BBD38` (handles). Each takes the heap slot from the block header (`*(p - 8)`); an empty slot makes it return without
writing, otherwise it merges the block with adjacent free neighbours of its ring. None checks the slot or the address.

So the runtime builds **slot 14 as a real game heap inside mod RAM** (vault: entities/main-dol-layout): a descriptor and block ring in the layout
`InitializeSub` `802BCC58` writes (descriptor +0x00 first block, +0x08 handle table of 256, +0x18 size; block header
0x20 bytes, slot at +0x18), stored at `0x803E2F40`. `heap.alloc_failed` wraps `AllocFromHeap` `802BC2C4` and
`AllocHandleFromHeap` `802BBEE4`: when the call returns 0 (in a battle, after the game's own fallback to slot 15 also
failed) it reports the request and retries with slot 14. Blocks from slot 14 carry slot 14, so the game's own free
paths return them to the mod heap and merge them only with blocks of that heap; no free path needs a hook. Runtime
data in mod RAM that is not a slot-14 block must never reach a game free path; where the game might free a pointer
the runtime hands it (a replaced table or texture buffer), the pointer gets a 0x20-byte header with slot 13, which is
never created, so the free is a no-op. Slot 14 is never created by the game, so `DestroyHeap` and `ResetHeap`
(`802BC88C`) never touch it ^[inferred].

**Heap 5's ARAM copy and the fallback** (task R6b; vault: entities/main-dol-layout, "Heap module and free paths"). The
copy is made only for the secret-attack scene: `Battle::UpdateSecretAttackSequence` `8004C834` writes all of heap 5
to ARAM (state 4, `AramHeap::Write` `8025B704`), empties it with `ResetHeap(5)` and builds the scene there (state
5), and reads heap 5 back (state 0xC, `AramHeap::Read` `8025B664`). `RestoreHeapFromAram` `80052664` and
`FlushAndResetHeap` `80052638` run only in `Main::SoftReset` `8007F3D0`, which then destroys slot 15 and restarts the
game loop. So `heap.alloc_failed`:

- **Falls back for every slot but 5.** In a battle the game's hooks `8004C5EC` / `8004C584` (vault:
  entities/main-dol-layout) call `802BC2C4` / `802BBEE4` with slot 5 and, on 0, again with slot 15; every other
  request goes straight to 15. A wrap that retried the inner slot-5 call with slot 14 would skip slot 15, so a 0 from
  slot 5 passes through unchanged and the retry happens when the slot-15 call fails; a request for a slot that was
  never created is reported and not retried. Slot 14 thus only stands in for slot 15, and it is not part of the copy:
  a block taken before the scene stays valid across it and the restored heap 5 still points at it, as with slot 15
  ^[inferred].
- **Resets slot 14 where the game destroys slot 15.** `SoftReset` throws slot 15 away without freeing its blocks
  (`Mem::DestroyHeap` `802BC99C` with 15, only from `8007F3D0`; vault: entities/main-dol-layout), and fallback blocks are lost with it. A wrap on
  `802BC99C` (internal hook `heap.mod_heap_reset`, A.17) rebuilds slot 14 as one free block (the layout `ResetHeap`
  writes) after the game destroys slot 15;
  without it every soft reset leaks the slot-14 blocks of the session ^[inferred].
- **Reports, but does not free, scene leftovers.** A block taken from slot 14 between state 5 and state 0xC that is
  still allocated when state 0xC overwrites heap 5 may be referenced only from the discarded scene data; the game
  has the same leak for slot 15 until the next soft reset ^[inferred]. The runtime marks such blocks when they are
  allocated and lists those still held at state 0xC in `Logs/mods-report.md`; freeing them could cut a pointer held
  outside heap 5.
- **No heap-5 pointer is used during the scene.** Between state 5 and the end of state 0xC heap 5 holds scene data,
  so runtime code and hook providers must not dereference a pointer into heap 5 that they kept from before.
- **What runs in the window** (task R6d; vault: entities/main-dol-layout, "What runs during the swap window"). From
  `Battle::StartSecretAttack` `8004D1F8` to state 0xD battle flag 0x10 is set and the update priorities 0x13-0x27,
  0x32, 0x33 and draw priorities 0x14-0x2F, 0x3E, 0x3F are paused; priorities 0xF-0x12 and 0x28-0x31 run. Heap 5
  holds the stage, its objects and items (update 0x17 / 0x21) and the scene (0x2B); fighters, `CharaParam` and the
  objects the sequence keeps across the swap are outside it ^[inferred]. So in the window:
  - **run, on data outside heap 5** (vault: entities/main-dol-layout): `frame`, `input.*`, `sound.play` (scene sounds; the battle sound request list,
    0x33, is paused), `gfx.*` / `ui.*`, `vfs.*` and `pack.handlers` (the scene's files), `heap.alloc_failed`,
    `battle.tick` (`BattleMain::Update` `800A2EBC` every frame; it reads `CharaParam` for the HUD, its KO test is off),
    `battle.clock` (`UpdateTimer` `800A2C38` is called and returns at once), `battle.damage` (the scene's hits:
    `CharaParam::AddHp` `80093318` from `Esoteric::ApplyHitDamage` `8014BB58`), `fighter.gauge` (state 9,
    `800928F8`), `fighter.code` (`80073784` from the scene's `UpdateEffectModels` `8014DA34`) and `fighter.model`
    (`80098678` from `RequestSecretFiles` `80148604`). Providers of these must not read stage, item or other
    heap-5 objects they found before the scene.
  - **do not run** (their tasks are paused, or the code tests flag 0x10; vault: entities/main-dol-layout): `fighter.*` per-frame points (action,
    hit reaction, commands, voice), `status.*`, `item_effect.*`, `item.*`, `hazard.*`, `stage.<slot>` /
    `stage.gimmick`, `battle.hit_result`, `battle.pause` (`Battle::CanOpenPause` `80050234` tests flags 0x7C), `ai.*`
    (the AI task 0x11 runs, but `BattleParam::IsRoundInPlay` `8005977C` is 0) and the cut-in tasks (0x28, none
    exists then). A task a mod adds in the window at a paused priority would run: the pause only clears nodes that
    exist at state 2 (`Task::SetUpdatePausedRange` `80258988`), so the runtime queues such additions until state 0xD.
  - **allocations** (vault: entities/main-dol-layout): the current heap is 5 only between priorities 0x2A and 0x2C (`Battle::SetHeapMain` `8004C560`
    / `SetHeapSecondary` `8004C53C`) and in the scene's `UseMainHeap` `8004D174` scopes, 15 elsewhere. A block a hook
    takes in the window therefore comes from slot 15 (or 14), except in the scene's band, where it is lost at state
    0xC; the runtime keeps no game-heap block it took between those priorities past state 0xC. The scene takes slot-15
    blocks only when heap 5 is full; whether vanilla ever does was not measured (R6e dropped: memory is not a
    limit), and the leftover report above covers the case.

### 11.4 Options

`options.toml` declares typed options (bool, int range, choice, string) with labels; the Mods page draws them in the
F10 overlay (ImGui, `runtime/src/settings_overlay.cpp`), they are stored in `Config.toml` under `[mods.<id>]`, and
scripts read them through `opga.options`.

As built in phase 3 (17.7 item 15): `[[option]]` rows with `key`, `type`, `label`, `description`, `default` and the
per-type fields; an int is always a slider (`min` and `max` are required). The Mods page draws the options of a mod
that was on at the start; changes apply at once, without a restart. `opga.options.get(key)` reads the live value;
there is no `options.changed` event yet.

## 12. Systems

### 12.1 Menus

Facts: every menu is a set of tasks (pool of 256, update and draw processes by priority), a root task with an 8-entry
scene ring routes results through `8006D934`, sprites are 0xB4-byte objects on a 0-1 screen, lists use KSMenuCursor
`801C29C0` (at most 200 items), dialogs are ConfirmMessage `801D67B8` (ids 0-0x1A, table `0x80318520`)
*(vault: entities/menu-framework, entities/menu-index, entities/tutorial-and-messages)*.

What mods get:

1. **Menu entry lists** (`list` hooks). Every vanilla list gets stable entry ids and becomes editable:

   | List | Owner | Vanilla entries | Vault |
   |---|---|---|---|
   | `menu.top` | KSTopMenu `801CF608` | 5 (record +0x15D8) | entities/top-menu |
   | `menu.grand_battle` | KSBattleMenu `801B04B4` | Versus, Arena, Tournament, Training, Records, Special Game | entities/grand-battle-menu |
   | `menu.options` | Options `801D3324` | 8 rows | entities/options-menu |
   | `menu.pause` | PAUSE_MENU_Init `80160CC0` | item types 0-8 (labels `0x803118B8`) | entities/battle-pause-menu-and-cheats |
   | `menu.battle_settings` | KSBattleSet `801ACEC4` | rule rows | entities/battle-settings |
   | `menu.treasure` | Treasure `801DBD50` | Character, Music, Gallery | entities/treasure-menu |
   | `menu.adventure_map` | adventure map menu | World Map, Status, Loot, Save/Quit | entities/adventure-menus |
   | `menu.special_games` | Special Game list | 8 | entities/special-games |

   ```toml
   # content/menus/top.menu.toml
   [[entry]]
   list = "menu.top"
   id = "gear-luffy:gallery"
   after = "top.treasure"
   label = "@lang:menu.gallery"        # text service
   help = "@lang:menu.gallery.help"    # scrolling help line
   action = { screen = "gear-luffy:gallery" }
   ```

   Vanilla entries can be hidden, moved and relabelled. A new entry opens a mod screen, starts a battle with given
   settings, or pushes a scene `{kind, sub, arg}` into the root ring.

   As built in phase 2 (17.6 items 16-18): `menu.top` and `menu.grand_battle` exist as `list` points. They are on
   seven `wrap` sites around the functions that build, refresh and label the two lists. `KSBattleMenu::Init` is one
   of them, `KSTopMenu::Create` is not: it calls `SetupMainMenuItems` `801CCD48`, the only reader of record +0x15D8.
   A subscriber can remove and reorder vanilla entries. Added ids are ignored with a note, because new entries need
   the mod screens (item 2). The only subscriber is the runtime-tier owner `runtime:hidden-content`, driven by
   `content/remove.toml`. Hidden entries close up, the cursor skips them, and the save record is never written. The
   other lists, `*.menu.toml`, relabelling and new entries are still design.

2. **Mod screens**. A screen is declared in data (sprites, lists, texts, music number 1-24 or a cue) and driven by a
   script `provider` for `screen:<id>`. The runtime builds it from the game's own parts so it looks native: a task
   with thunk processes (9.5), 0xB4 sprite objects, a KSMenuCursor list (wrap, 10-frame ease, repeat 25 / 7 frames),
   KSMenuObj fades, the ScrollTelop help line `8019ABE8` (vault: entities/menu-framework, entities/tutorial-and-messages), ConfirmMessage-style dialogs. New dialogs get ids above 0x1A
   through the `confirm_message` registry and the wrapper of `801D67B8`.

3. **Layout of vanilla screens**. Sprite positions are code constants, so the hook `menu.sprite_setup` on the sprite
   setup (`80193B80` / `80193AD8`, vault: entities/menu-framework) is a `filter` keyed by (screen, sprite index) that may move, scale or hide a vanilla
   sprite. Each screen gets a sprite index map in its schema as it is reverse-engineered.

4. **Replacing a vanilla screen** is a `provider` on `screen:<id>` with `override = true` (for example a stage select
   with more pages). Exclusive and reported.

5. **Selects with new content**. The character select (24 cells, 28 in Versus, grids `0x803180A8` / `0x80318108`) and
   the stage select (20 stages + RANDOM, VARIOUS in 11 x 2) have no free cells. The runtime adds **pages**: L / R
   switches between the vanilla page and runtime-drawn pages of extended entries, drawn with the same sprite kinds;
   cells come from the registry order and the `list` hooks `select.characters` / `select.stages`
   *(vault: entities/character-select, entities/stage-select)*. Hidden vanilla entries show as empty cells so the
   vanilla page layout stays intact.

   As built in phase 5 for the stage select (17.9 items 11, 12): `select.stages` removes and moves cells of the vanilla
   page (a removed cell is empty with state 4, so the grid's wrap is unchanged); visible added stages fill runtime
   pages of 20 cells with RANDOM / VARIOUS kept, L / R switch pages, the runtime draws the page indicator, and the
   icons and names are runtime-owned indexes of texture group 8 served through `TexMan::Get`.

   As built in phase 6 for the character select (17.10 items 10, 11): `select.characters` removes and moves the 24
   fighter cells of the vanilla page (a removed cell has value -1, +4 -1 and state 4; the DATA row stays); visible added
   fighters fill runtime pages of the same grid, and **Z**, not L / R, switches pages (the character select reads no Z
   and no digital L / R; digital L also raises the analog-L bit the hidden L reads); faces and name plates are
   runtime-owned indexes 0xD5-0xEE of group 5, the costume pack of an extended fighter loads into group 0x48 + i.

6. **Mod manager**: a Mods page in the F10 overlay (enable, order, options, conflicts, errors, "restart needed").
   This is runtime UI, not a game screen.

7. **Pointer targets**. Every screen that a pointer can drive has an adapter in the runtime that knows its items and
   how its own input moves the selection: the two list types (`801C29C0`, `801C35F8`, vault: entities/menu-framework) and the screens with their own
   input (character and stage select, sea map and World Map, name input, Treasure, Card Collection, Arena, the card
   window), from the per-screen facts on the vault pages Appendix A.3 names. `menu.targets` lists the items and their
   rectangles; `menu.pick` moves the selection; A and B are pressed through `input.pad`. This is what makes mouse,
   touch or remapped-input mods possible without per-screen hooks of their own.

### 12.2 Characters

A character is everything below, all in `content/characters/<name>/`. Every part is optional; a part left out comes from the
fighter's base, if it names one, or from defaults.

```toml
# content/characters/gear/character.toml: the fighter gear-luffy:gear (as built in phase 6, 17.10 item 4)
[character]
code = "glf"                      # an authoring name for the report; the runtime names the files x<id> (x20_...)
base = "vanilla:luf"              # optional: rows, quirk flags, special words, AI and voice cases copied (17.10 item 2);
                                  # without it the template vanilla:luf's body rows, and a / b / c and a costume required
save_fallback = "vanilla:luf"     # what the card gets where the record holds this fighter id (section 13)
name = "@lang:char.gear_luffy"
visible = true                    # on a runtime page of the character select (Z)
supports = ["vanilla:kjg", "vanilla:jon"]   # own supports, vanilla only in phase 6 (I14)
# costumes are their own content (12.2.8): content/costumes/*.toml with character = this fighter

[files]                           # by role, served under the canonical code: chara/x20_1p_a.pac, ...
a = { from = "vanilla:luf", edits = "gear.pack.toml" }   # a derived pack: Luffy's with entry edits
b = "gear_b.pac"                  # a whole pack of the mod
c = { from = "vanilla:luf" }      # a plain copy; a role left out is the base's file under the canonical name
stage_flag = "flag.png"           # the WANTED poster of stage 0x12 (PNG or TPL, 17.10 item 6)

[files.menu]
face = "menu/face.png"            # the select face (40 x 47) and name plate; else the base's pictures
name = "menu/name.png"
command_chart = { from = "vanilla:luf" }   # or lang/ keys chart.gear.0 .. .24 over the file's names

[stats]                           # Grand Adventure start level and stats (character.start_stats / start_exp rows)
level = 5
hp = 4
atk = 5
def = 3
spr = 2
spt = 3
itm = 2

[unlock]
default = "open"                  # open | locked | hidden: the extended record's default state
condition = "adventure.level:vanilla:luf>=15"   # kept with a note: read in phase 7

[voices]                          # sound cues (11.2) per event and voice slot (17.10 item 14)
intro = "intro"
win = ["win1", "win2"]
jump = "jump"
hurt = "hurt"
```

#### 12.2.1 Identity and menus

Code, names, select portraits (`buff/char/char_sel_<c>.pac`, `buff/char/<c>/sp_<c>.pac`), VS screen
(`battle/vs/eng_<chr>_<n>p.pac`), HUD faces (`battle/window/<chr>_1p/_2p.pac`), heads in `vs_common.tpl`, Treasure
files (`treasure/char_a_`, `voice_`, `eng_prof_`, `bel_m_<code>_<nn>`, `gallery_s_`), unlock notice
(`secret_msg/char<id>.pac`), skill pictures (`buff/nskill/<c>_nskill.pac`) *(vault: references/character-ids,
entities/treasure-menu, entities/battle-flow-and-hud)*. Each is a file role in `[files.menu]`; missing pictures are
made by the text service from the name, or inherited.

**Passwords and the DATA cells (R5p).** A new fighter has no password: the decoder keeps its limit of 24 (section 13),
and the crew status page (`BuildPasswords` `8017B8F4`, the only caller of `Password::Encode` `8007D294`) must not show
one for an extended crew member (R5t: the encoder turns ids 24-61 into a text the decoder refuses and cuts the line of
ids from 62 at a random letter, so the filter `adventure.crew_password` on `BuildPasswords` rewrites, after the base
body, the 0x13-word line of every crew position with an id of 0x18 or more at menu +0x1874 + 0x4C x position: word 0 =
-1, which the band `ScrollTelop` `8019ABE8` draws as nothing, or the mod's own picture words; `SetPasswordMember`
`8017C1A0` only selects a line; vault: entities/name-and-password). On the Versus grid the cell values 0x18-0x1B are the
four DATA slots, and six tests take every value from 0x18 up as a slot (`RequestCharacter` `801B307C`, `BuildCellList`
`801BD6F8`, `ShowCellCharacter` `801B4248`, `HandleDecide` `801B5A28`, `UpdateGrid` `801B70F0`, `ToggleProgressData`
`801BD410`; only `StatePlaceCells` `801BF950` also tests `< 0x1C`). An extended fighter in a cell (id 0x20 or more,
8.2) would be read as slot 8 or more, so the translator rewrites these six compares into the range test
0x18 <= value < 0x1C (`tables.toml` `[[quirk]]` `data_slot`) *(vault: entities/name-and-password,
entities/character-select)*.

#### 12.2.2 Model, costumes, animation

The `_b` pack holds the main animation bank (198 places), models are `.gmf` (skeleton, geometry, textures), animations
`.gaf` *(vault: references/menu-asset-formats, references/adventure-map-scripts)*. Costumes map to model numbers
(`0x80300DF0`, 5 per character; extended costumes through `costume.model`, 12.2.8) and variant sets `_w` / `_e` (`80040000`, flags `80022EE8`) *(vault: references/character-ids)*.
Each model number also has a part-visibility record, 0x90 bytes of the character's 0x2D0-byte row at `0x802E97F4`
(default, hide and show masks over up to 32 parts named in the model), and the battle reads per-character body data
by id: height, effect and head offsets, two offset vectors, sound id offsets and three more words (BattleData tables
`0x803013C8`-`0x80302A18` and `0x8033D520`) *(vault: references/character-ids, entities/function-map)*. A `[model]`
table in the character file fills these rows; left out, they come from the base.

**Formats (R3).** A `.gmf` is a list of models (a fighter file has six: body, parts, damage dummy, effect parts,
after-image, face morph targets), each a FileCombine archive of `.act2` (node tree: names, parent / child / sibling
links, rest position, rotation x-y-z in radians, scale), `.gpl2` (geometry objects: GX vertex arrays with s16 and
fraction bits, a state list of texture, vertex descriptor, TEV and node-matrix states, GX display lists), `.tpl2` (a
standard GX TPL, CMPR / RGB5A3 / RGBA8, no palettes or mipmaps) and optional `.skn2` (CPU skinning: rigid and two-bone
groups of 12-byte vertices, u8 weight pairs). It is loaded by `DataBank::UnpacModel` `802C39AC` / `LMHier::LoadModelPack`
`802D40D0` (battle: `BattleUnpac::UnpacModel` `800AE830`), drawn by `LMDisp::DrawObject` `802D204C` and skinned by
`LMSkin::Transform` `802DADEC`. A `.gaf` holds keyframed node tracks per sequence; a fighter's motion bank has 198
sequence slots, the slot is the animation id; stage packs also use a command-stream form. Every one of the 6,304
`.gmf`, 3,689 keyframe `.gaf` and 344 command-stream `.gaf` in `oga2.apf` was parsed and rebuilt byte-identically by a
reference writer, and the display lists of all 32,758 geometry objects decode cleanly against their vertex
descriptors *(vault: references/model-formats)*. A writer is therefore in reach: the runtime's asset tool gets a
`.gmf` / `.gaf` composer that follows the hard layout rules (32-byte aligned display lists, skin groups on fresh
32-byte blocks, skin entries in geometry order, one link per skinned object) and drops the exporter slack the vanilla
files carry *(vault: references/model-formats, "What a writer must produce")*.

Limits a composer checks *(vault: references/model-formats, "Limits")*: 10 matrix slots per draw (state kind 4), u16
vertex counts and 16-bit indices, 8,191 textures per model, 2 coordinate sets, at most 32 skin entries
(`LMSkin::Relocate` `802D4C98`) and 35 skinned objects (`LMSkin::CreateInstance` `802D4EF0`) per model, 680 vertices
per rigid and 338 per two-bone skin group (locked-cache buffers set by `802DAD64`), u16 node, link, sequence, track
and key counts. Track and `_hit.bin` box names must match `.act2` node names *(vault: references/moveset-files)*;
morph tracks name a node of another model of the same file (`luf_shape:SHPFceATg0AShape`).

Fields the composer sets instead of copying vanilla bytes (R3b) *(vault: references/model-formats, "Object flags",
"What a writer must produce")*: the 24-bit object flags come from the `[model]` material settings: blend (opaque with
alpha write 0x10 / 0x8000, alpha blend 0x20, additive 0x40), alpha test 0x800 for cut-out textures, no z write 0x40000
for translucent objects, cull (two-sided 0x100, default back), unlit 0x10000 unless the object has normals and asks for
lighting, billboard 0x800000, draw-on-top 0x2000, 0x1 on morph targets and 0x4 on all; `LMDisp::SetRenderState`
`802D1E30`, `LMDisp::DrawObject` `802D204C` and `LibObj::DrawNode` `802C1620` read them *(vault:
references/model-formats)*. The link u16 is computed: the linked object's `.skn2` entry (its ordinal among the
6-component objects) or 0xFFFF; `LibObj::CreateFromModel` `802C27D0` uses it to pick the entry `LMSkin::Transform`
`802DADEC` runs *(vault: references/model-formats)*. Constants: texture-state bits 16-31 0x11 or 0 after the wrap
mode, normal header +8 25.0, `.act2` +0xC 0xC, rest-transform word 0xB and zeros at +4-+0xC; `.gaf` bits 0x8 and 0x100
are never set (no file uses them; colour keys would be u16 index, u16 0, RGBA8 for `LAAnime::ApplyColorTrack`
`802D6FE0`) *(vault: references/model-formats)*. More than two weights per vertex use n-bone skin groups (u16 index
and u8 weight per vertex, weights summing to 256, an accumulation buffer zeroed with `dcbz` that no rigid or two-bone
group writes, a flush list; `LMSkin::TransformAccumulate` `802DB708`) *(vault: references/model-formats, ".skn2:
skinning")*; no vanilla file uses them, so the composer emits them only after one has run in the game: later
(implementation check, R3d).

Mod paths, in order of cost: retextures replace `.tpl2` images of the same size and format (needs only
`textures/`); new meshes on a vanilla skeleton keep the `.act2` and `.gaf` and rewrite `.gpl2` / `.skn2`; a new
skeleton needs its own `.gaf` motion bank with all 198 slots the moveset uses (12.2.3). Until a writer-built model
has been run in the game (later, implementation check R3a), the shipped fallback is retextures and reuse /
recombination of vanilla models and animations.

**As built (ledger P243, 2027-01-02).** `tools/gmf.mjs` reads and writes `.gmf` in the canonical layout (a port of the
R3 reader / writer; `--check` over the 1,307 fighter-pack `.gmf`) and `tools/gmf-compose.mjs` builds a fighter body from
a skinned FBX (`tools/fbx.mjs`, textures through `tools/gxtex.mjs`): the base's `.gmf` with its body model replaced,
the base's other models kept; the base's body nodes plus the FBX bones (renamed, scaled to the base's pelvis height);
skinned objects with two-influence vertices, unskinned objects (state 4, `GX_VA_PNMTXIDX`) for one-bone meshes. A mod
ships the result in a derived `a` pack (`op = "replace"` of `<base>_1p.gmf`). Run in the game (Versus, windowed): the
Cardass Post-Timeskip Nami on `vanilla:nam` and Law on `vanilla:mhk`, animated by the base banks. Rules found on the
way (vault references/model-formats): every skin group holds at least two vertices (the transform loops run `n - 1`
times), and a `.skn2` keeps 4 bytes an entry after its last entry for the pointer table `LMSkin::Relocate` writes there.
Shape aliases (ledger P250): the composer reads the base's motion bank (every keyframe `.gaf` of `chara/<code>_1p_b.pac`,
or `--bank`) and finds the track names the base body has and the composed body lacks; a visibility (0x20) name of a
pose family the composed body has (`objLHand_CShape` next to the FBX's `objLHand_A/BShape`) becomes an extra object of
that name, a copy of the family member whose base namesake lies nearest (bounding boxes), with its own link, skin entry
and user lists, so the pose that hides hand A to show hand C shows the FBX's hand. Post-Timeskip Nami on `vanilla:nam`:
`objLHand_CShape` = `objLHand_AShape`; Law on `vanilla:mhk`: none. The other missing names are reported, not aliased
(Nami: `SHPFceAShape`, the eye shapes `nam4nShape` / `nam5nShape`, the clima-tact `nam8nShape`; Law: `SHPFceAShape`,
`mhk14nShape` / `mhk15nShape`, Mihawk's cross `mhk7nShape` / `mhk8nShape` and sword `mhk16nShape`); `--alias
shape=mesh` adds one by hand. `--check` rebuilds every vanilla body with its bank and finds no missing name.
Not covered: face morphs (the card faces stay static), n-bone skinning, the Secret Attack scene model, the bank's
visibility switches of non-hand shapes (the FBX's clima-tact meshes draw in every pose, where `nam8nShape` is switched).

#### 12.2.3 Moveset

A fighter's moveset is six entries of its `_a` pack, type 0x28 (key word 2 = slot) and 0x29, unpacked by
`CharaUnpac::UnpackUserBin` `800438CC` / `UnpackUserHit` `80043834` into fighter +0x150..+0x164; all model sets of a
fighter share them except `_status.bin` *(vault: references/moveset-files)*:

| Entry | Layout | Referenced by |
|---|---|---|
| `_status.bin` (slot 0) | 0x160 bytes: +4 max HP, +6 flags, +0xE water ring-out, +0x12 support / +0x13-+0x18 Super / +0x19 Secret command ids, +0x1A fire body, run and idle-voice values, 24 voice pairs and the win / intro / continue voice lists, +0x118 crew flags | CHARAPARAM +0 (`CharaParam::Create` `800936B4`) (vault: references/moveset-files) |
| `_ap.bin` (slot 1) | 0x10 header (three sizes, version 0x18EE947C), command table (0x10 bytes: id, input windows, context mask, action offset), actions (0x58-byte header: 10 blocks, optional table of 0x20-byte camera cuts) of events in 12 classes with fixed sizes (`0x803266F0`) | `CharaAction::Init` `80027550`, `TryStartAction` `8002694C`, `ExecCommand` `8002677C`; cuts: `CmdSelectCameraCut` `80023B90` (vault: references/moveset-files) |
| `_param.bin` (slot 2) | attack records of 0x50 bytes: class, reaction, hit type, flags, power, attack number | class-5 / class-8 events by index (`OnAttackCommand` `8002767C`); copied to fighter +0x1FD4 by `ApplyHit` `8003B3F0` (vault: references/moveset-files) |
| `_usehitefc.bin` (slot 3) | up to 12 hit-effect records of 0x20 bytes: kind (particle bank or model), two variants of particle / model / animation, sound, rotation flags and angles | hit object +0x78 (`HitContMan::SetUserCallbacks` `80052804`), played by `PlayAttackEffects` `80053188` for the bits 0x10000 << k of attack record +0x20 (vault: references/moveset-files) |
| `_firearm.bin` (slot 4) | projectile records of 0xA0 bytes: look, movement kind 0-0x27, speed, homing, second attack record, end effect and sound, three child projectiles, flags | class-8 events by index (`OnFirearmCommand` `800284B8`, `CharaFirearm::Create` `80085964`); children by `OnDestroy` `8008F724` (vault: references/moveset-files) |
| `_hit.bin` (0x29) | "obb": hurt volumes, one per model node (name, part id, box) | `Hit::CreateBodyParts` `8006C0E4` (vault: references/moveset-files) |

The `_d` pack is not a moveset: it holds the Duck Race animations and replaces `_b` on stage 0x21
(`CharaLoad::RequestCharaPac` `80040000`) *(vault: references/moveset-files)*. The input table `0x802E6D78` (0x98 bytes
per command, matcher `8004448C`) and the command tree are global; costs and learn checks are hard-coded (`80033CAC`,
`80095248`) *(vault: references/command-charts)*.

Three levels, each usable alone:

1. **Data**: replace or patch the six entries as pack entries, or write them as text that the loader compiles to
   the same bytes (the parsers rebuild all 450 vanilla moveset files byte for byte, the 79 status files with their fields decoded (R2b; tools in
   `programs/ModResearch/r2`), vault: references/moveset-files):
   - `status.toml` names every byte of the 0x160 (codec `r2st.py`, the 79 vanilla files round-trip): `max_hp` (+4),
     `flags` (+6: `no_damage_from_flag_1000` bit 2, `no_water_ringout_loss` 0x10, `body_flag_200000` 0x100),
     `percent_08`, `body_mode` (+0xD), `cannot_swim` (+0xE: water ring-out 350 HP, `RingOutMain` `8002BFD0`; branch
     condition 0x13 tests the opponent's), `support_command`, `super_commands` (6), `secret_command`, `fire_body`
     (+0x1A), `run_percent` (+0x26, `RunMain` `80030128`), `run_start_steps` / `run_loop_steps` (+0x28 / +0x2A),
     `idle_voice_delay` / `idle_voice_stop` (+0x34 / +0x36, `StandMain` `800311F4`), `voices` (24 slots of two sound
     ids, `PickVoiceId` `80091F68`), `win_voices` (6) / `crew_win_voices` (4) (`PickWinVoice` `80099468`),
     `continue_voices` (2, `PickContinueVoice` `80098EBC`), `adventure_win_voices` (9) / `adventure_win_special` (3),
     `intro_voices` (8) / `crew_intro_voices` (3) (`PickIntroVoice` `80098F8C`), `adventure_intro_voices` (8) /
     `adventure_intro_special` (3), `crew_flags` (+0x118: bit 0 crew voice pairing, 0x20 ring-out ends the mode
     timer), `bounce_factor` (+0xA: index 0-2 into `0x80326D20`, `DamageMain` `8003EDB4`, used by `UpdateBlowSlide`
     `80037248` / `BlowRebound` `8003857C`), `slide_factor` (+0xB: index 0-4 into `0x80326D2C`, `8003EDCC`),
     `footstep_class` (+0xC: 0-3, `CharaStateFx::Init` `80082AC0` -> `BattleReaction` step / landing sounds),
     `throw_grab_records` (+0x10 / +0x11: built-in grab record 0-9 of throw commands 0x13 / 0x14,
     `CreateGrabTrailHit` `8002DFB4`, table `0x802E8E08`), `frozen_shell_skip_parts` (+0x2C-+0x33: up to 8 body parts,
     0-ended, that get no ice block, `CharaStateFx::Update` `80084184`). The fields with no reader in the whole
     program (R2c branch-aware scan `r2flow.py`: +0x00, +0x02, +0x09, +0x0F, +0x24 and the two id lists +0xB4 / +0xF6)
     are named `unused_<offset>` and copied; the zero ranges are written as zeros, not exposed. Sound ids are the per-character ids before the offset of `GetCharaSoundIdOffset`, so a new fighter's
     lists name its own sound bank (12.2.5) *(vault: references/moveset-files)*.
   - `moves.toml`: one `[[command]]` per command (id, windows, context mask) with its action: `blocks`, each a list
     of events `{ class = "attack", record = "gum_pistol", frames = 6 }`, and `cameras`, the action's camera cuts
     (`group`, `index`, `fov`, `target`, `distance`, `pitch`, `yaw`; read only by class-0xA events,
     `CmdSelectCameraCut` `80023B90`, which also writes a run-time byte +3 into each cut). Every field of the event
     classes is named (codec `r2ev.py`, the 79 vanilla files round-trip; all pad fields are 0): `motion` (0),
     `move` (1: `mode` 0-0x15, `frames`, `a`, `b`, `c`; `CmdMove` `800255F4`), `turn` (2: `mode` 0-7, `angle`, `cone`,
     `frames`, `range`; `OnTurnCommand` `8002978C`), `sound` (3: `mode` 0-8, `keep`, `sound`, `alt_sound`,
     `delay` (time A: updates before the sound starts) and `length` (time B: frame time until it is stopped, 0 = to
     the end), both read by `BattleSound::Update` `800A7CDC`; `OnSoundCommand` `800292AC`), `effect` (4: `kind` 0-0x13, `part`, `id`, `id2`, `flags`, `flags2`,
     `offset`, `rotation`, `scale`; `OnEffectCommand` `80028594`), `attack` (5), `wait` (6), `branch` (7: `cond` 0-0x2E,
     `block`, `arg3`, `block3`, `s8` / `s9` / `sA`, `wC`-`w1C`, and per condition the names of the vault table, for
     example `button`, `presses`, `op`, `value`, `slot`; `CmdBranch` `80023E50`), `firearm` (8), `state` (9: `cmd`
     0-0x36, `a`-`e`, `f`, `g` with per-command names; `OnStateCommand` `80027784`), `camera` (0xA: `group`, `frames`,
     `on`), `set` (0xB). Modes, kinds, conditions and commands are enums with the vault names; values the code does
     not handle (move 0xB / 0xC, effect 0 / 1, branch 3 / 0x19, state 0xB / 0x29) are refused. Class-1 mode 5 keeps
     its unread word `a` as written. Trigger slots: `branch` conditions 7 / 8 / 0x1E arm, test and disarm one of 30
     slots that code fires (`SetBranchSignal` `80027380`: attack contact, absorb, projectile hit), so the compiler
     names the slot by its firing event *(vault: references/moveset-files)*.
   - `hits.toml`: named attack records with no raw field (R2d): `class`, `reaction`, `hit_type`, `flags` (+0xC),
     `power` (+0x10, base damage of `ComputeDamage` `80054D0C`), `hit_stun` (+0x12, `ApplyHit` `8003B850` ->
     damage-state length), `guard_stun` (+0x13, `OnHitReceived` `8003CF3C` -> `GuardMain` `80031F20`), `knockback`
     (+0x14 / +0x18 / +0x1C vector, `DamageMain` `8003EA30`), `contact_effect` (+0x20 low byte and bits 8-15 / 28-29,
     `PlayHitEffects` `80053694`), `hit_effects` (the `_usehitefc` records selected by bits 0x10000 << k of +0x20),
     `attack_no`, `parts` (+0x28-+0x3C, up to 6 attacker body parts that carry the volume, `UpdateAttacks`
     `80055CEC`), `ext_flags` (+0x40, written only when `flags` has 0x10000000, which the compiler then sets),
     `reaction_time` (+0x48, ms for the dizzy, bind and pause reactions), `flags2` (+0x4C: damage-state kind in bits
     28-31, contact filters, camera shake, distance / height damage); +0x44 is written as -1 (only the part-id remap
     `80094608` touches it). Bit names come from the vault table; bits it does not name (the damage-work flags that
     `DamageMain` `8003EA30` sets from +0x0C / +0x40 / +0x4C) are written as numbers copied from the base move, and
     naming them is later (implementation check, R2e). And the `[[hit_effect]]` records (`kind`,
     `guarded` / `hit` = variant 0 / 1 particle or model and animation, `sound`, `flags`, `rotation`;
     `PlayAttackEffects` `80053188`): variant 0 plays on hit result 3 (guard path), variant 1 on a landed hit
     (`ResolveHitResult` `800543A0`); `firearm.toml`: named projectile records with `children` (three
     firearm / attack pairs at +0x4C, spawned by `CharaFirearm::OnDestroy` `8008F724`) and `launch_attack` (+0x62,
     `Launch` `8008FE58`); `hurt.toml`: node name, part id and box per volume *(vault: references/moveset-files)*.
     Records are reachable through events, projectiles, child projectiles and the eaten-item queue; the compiler
     warns about a record none of these reach (vanilla: Krieg 31 / 32).
   - Records are referenced by name; the compiler assigns indices and offsets. Limits: indices are bytes (256
     attack records, 256 projectiles per fighter; the code does not bound them, so the compiler must), at most 10
     blocks per action, event sizes fixed by class, at most 12 hit-effect records per fighter (12 mask bits), at
     most 30 trigger slots per action. Two vanilla quirks are carried as flags so vanilla files round-trip
     (`bgy` command 5, `smk` command 0x11).
   - Hit types are the `ApplyStatusEffect` `8003B178` values; the vanilla per-move table is on the vault page
     (vault: references/moveset-files, entities/status-effects). New statuses (12.8) are new hit-type values that
     the `status` hooks map.
2. **Rules**: `filter` hooks on the hard-coded rules: `fighter.command_cost` (`80033CAC`), `fighter.command_learned`
   (`80095248`), `fighter.command_match` (`8004448C`, may add or remove commands for this fighter),
   `fighter.hit_reaction` (`8003EA30`), `battle.hit_result` (`800543A0`), `battle.damage` (`80092F88`) *(vault: references/command-charts, entities/battle-pause-menu-and-cheats)*.
3. **Script moves**: `fighter.action` events (enter, frame, hit, end) for every action state (table `802E8B28`,
   vault: entities/function-map), with spawn helpers (projectile, effect, sound cue, camera shake) for moves the data
   cannot express. Scripted logic is keyed by the fighter, so it never touches other fighters.

Command Chart: the layout is one fixed table of 27 slots (`0x80311A40`); per fighter only the name pictures
(`battle/pause/cmd_<code>.pac_eng`) and five command ids differ *(vault: references/command-charts)*. A fighter gives
its move names in `lang/` and the text service makes the 27 pictures.

#### 12.2.4 Special logic

Per-character hard-coded logic lives in the CharaSpecial hooks `0x803009D8` *(vault: entities/function-map)*. A fighter's row in
the relocated table starts as its base's (or empty); `provider` hooks `fighter.special.<slot>` keyed by the fighter replace single slots through
thunks (9.5).

#### 12.2.5 Sounds and voice

- Voice bank in `_c` (`oga2_luf` / `oga2_lufe`), battle lines in `oga_bgm.afs` (name prefixes `be` / `bs` / `ws` /
  `we` + code, *inferred* in the vault), opponent-specific lines (`80098F8C` / `80099468`), Treasure voice table
  (`0x80318BE0 + 0x13C * c`, counts `0x80318BC8`) *(vault: references/character-ids, entities/treasure-menu)*.
- A fighter lists a **voice set**: event kinds (intro, win, lose, attack n, hurt, KO, super, secret, taunt, against
  <character>) mapped to sound cues. The `fighter.voice` `provider` (keyed by fighter) picks the cue; default is the
  vanilla selection. Treasure voice lists come from the same set.

#### 12.2.6 AI

Facts: the CPU AI is code: CpuAI `80007D50`-`8001CE00` (state machine `80008BB0`), AI_MAN 0x278 bytes at fighter
+0x1D8, modes 0-10 (normal, guard, do nothing, flee, chase, support, item, jump, guard crush, super, secret), level by
`8001F6B4`, mode by `8002000C`, CPU levels 0-3 (`80035F48`); no per-character AI data *(vault: entities/function-map,
entities/training-mode, entities/adventure-battles-and-rewards)*.

What mods get:

- **AI profile (data)**: per fighter, weights for the 11 modes per CPU level, preferred commands by range and
  situation, guard and jump rates. The `ai.select_mode` provider default reads the profile; with no profile it runs the
  vanilla code.
- **`ai.select_mode`** (`provider`, keyed by fighter, on `8002000C`, vault: entities/training-mode): choose the mode; may call `vanilla()`.
- **`ai.choose_command`** (`provider`, keyed by fighter): choose the next command (by command id from the fighter's
  command list) inside a mode, or leave it to the vanilla state machine.
- **`ai.level`** (`filter`, on `8001F6B4` / `80035F48`, vault: entities/training-mode,
  entities/adventure-battles-and-rewards): difficulty mods for every fighter.
- **`ai.tick`** (`event`): read-only view for overlays and training tools.

So a new fighter owns its AI; a "harder CPU" mod filters the level for all; neither collides.

#### 12.2.7 Supports, belongings, Grand Adventure data

Supports (`0x802EF508`, 12 bytes, file `support/<code>.pac`), own supports (`0x802EF140`), belongings per
character (`0x802F01FC`, records at `0x80315174`), start stats (`0x802F0214`) and experience (`0x802F02BC`) are registry fields
*(vault: references/character-ids)*. New supports and belongings get extended ids and their own rows in the
relocated tables, like fighters. Battle items are section 12.8.

**Support behaviour file (R10d, settled).** A support's behaviour is its `<code>.spd` (pack entry type 0x28), fully
known and written byte-identically by `programs/ModResearch/r10d/spd.py` over all 56 vanilla files (vault:
entities/support-data). It is a state machine: a 0x40-byte header (id +0x02, movement class +0x03 that picks the
update function in `Support::Update` `8011DAD4`, attack mode +0x04, counts, the bank's packed sound word +0x10,
range +0x2C, power +0x30, HP drain +0x34), eight 0x320-byte states from +0x40 (flags, 4 transitions with 9
conditions chosen by `Support::ChooseNextAction` `80122E10`, 8 attack / spawn steps and their motion reactions run by
`Support::UpdateAction` `80122238` and `SpawnActionObject` `8011BDAC`, 6 effect and 6 sound-cue commands), four
speed floats at +0x1940, then node names, 8 effect records and 8 sound cues in the `.obj_reg` layouts, the attack
records (item layout, their number set by the block size, not +0x0C) and the launch vectors. The loader is
`StageUnpac::UnpackPlayerCommonData` `8012A51C` (`SupportData::RelocatePointers` `80124694`, `Support::OnCreate`
`801243F0` copies the first 0x1974 bytes per instance) (vault: entities/support-data). A mod support is therefore
data, in two files: the registry content file `content/supports/<id>/support.toml` (`[support] base = ...`, the
support's entry, which the runtime reads), and the modder's `.spd` source, a TOML file of any name with an `[spd]`
table (`from = "<source>"` names a base support, then header fields, `[[state]]`, `[[attack]]` (with any `status`
registry hit type, 12.8), `[[effect]]`, `[[cue]]` and `[[launch]]` rows override it), which the offline tool
`tools/spd.mjs` writes as the `.spd` with `spd.py`'s rules; the mod ships that `.spd` in its pack (phase 9 step 3,
`docs/mod-system-phase9.md`; the `[spd]` table keeps a source from being taken for the registry file). Limits from the layout: 8 states, 4 transitions, 8 steps, 6 + 6 commands per state, 8 effect records, 8
cues; the attack and launch lists are open. Fields with no reader (+0x1940, +0x1950, effect-command actions other
than 7, cue trigger 7) are copied from the base support; a run of a written support with an added state, attack
record and node name is later (implementation check, R10f).

**Object type of a support (R10e, settled).** Every support registry entry has a `type`: the object type its pack
entries carry (key 3) and its row `{id, type}` in the relocated pairs table `support.object_type` `0x8030E6B8`, which
`SetupSupportEntries` `80125848` writes into the side's placeholder record (vault: entities/support-data, "Object type
of a support"). The registry assigns extended types from **0x203F** upward (0x203C-0x203E are the placeholder records,
0x2025 is taken by the item branch of `StageObj::Setup` `800D1330`); the vanilla holes 0x2002, 0x2022, 0x2023, 0x2029
are not handed out, so one rule covers every new support. Every type test 0x2000-0x203F has a `tables.toml` row
(section 8.3, "R10e"):

| Sites | Test | Row |
|---|---|---|
| eight inlined blocks `cmpwi 0x2000` / `cmpwi 0x203B` (`SetManualControl` `8011A620`, `UpdateActionObjects` `8011BB7C`, `OnObjectEvent` `8011CDD0`, `UpdateStationaryType` `8011E9BC`, `UpdateLeapType` `8011F6CC`, `UpdateRunnerType` `8011FC84` / `801206AC`, `UpdateAction` `80122BA4`) | is the object a support | `[[quirk]]` `tree`, key `object_type`, flag `support_actor`, span of 0x18 bytes each: one flag test, set for 0x2000-0x203B and every registry `type`; a wider `cmpwi` would take in the placeholders (vault: entities/support-data) |
| `GetIconTableEntry` `8011A84C`, `SetupSupportEntries` `801258DC` (== 0x2000) | `kjg` only: own icon rows `0x8033FB00`, second body 0x2001 | `[[limit]]`: a new support takes the general path (one body, rows `0x8033FB18`) (vault: entities/support-data) |
| `UnpackStageEffectAnime` / `UnpackStageAnime` / `UnpackStageModel` `8012AABC` / `8012AE94` / `8012B054`, `TreasureCharDataSupport::LoadModelCallback` `801EDFB8` (>= 0x2000) | bank split, Treasure model | `[[limit]]`: already true for every type from 0x203F (vault: entities/support-data) |
| `StageObj::Setup` `800D1EDC` (0x2025 in an item tree) | item branch | `[[limit]]`; 0x2025 is never assigned (vault: entities/support-data) |
| `li 0x203C` / `0x203D` `801258D0` / `801258D8`, `li 0x203E` (`UpdateEnemySpawner` `800611DC`, `ChooseEnemySpawnPoint` `8006195C`, `InitEnemySpawner` `80062620`, `LoadObjPack` `8012B5DC`) | placeholder ids, not tests | `[[limit]]`: reserved (vault: entities/support-data) |

The `object_type` flag table holds one bit per 16-bit type id (8 KB in mod RAM, filled before the first guest
instruction). A support with two bodies like `kjg` is not offered: the second body's type is the constant 0x2001.

#### 12.2.8 Costumes

A costume is its own content with its own hook points, like a fighter or a stage, not a count in the character file.
Any mod can add costumes to any fighter, vanilla or extended, and several mods can add costumes to the same fighter;
nothing caps their number below the 250 extended indexes a byte-valued model number leaves (see Content).
As built in phase 6 (17.10 items 7-9, 11): the registry, the content keys, the five-slot row readers, the costume files
and the character select's picker, random pick and Tournament roll; `costume.model` / `costume.files` are content keys,
`label_picture` is the label in the select (it loads no font); the party select, Treasure and Arena pickers wait for
phases 7 and 8.

**Facts.** *(vault: references/character-ids "Costumes" and "Costume readers", entities/character-select "Costumes",
entities/save-record, entities/adventure-menus, entities/treasure-menu, entities/battle-flow-and-hud,
entities/grand-battle-menu (+8 / +0x6C), references/adventure-map-scripts (column 47), entities/arena-mode (3-bit
costume, portraits), entities/battle-records (`8014A470`), references/moveset-files (branch 0x21))*

- A costume is an index from 0, chosen per player and carried as a word: battle request +0x74 + 4 x player (character
  +0x64, support +0x6C, controlled +0x7C), the Grand Battle work +8 / +0x6C (the defaults are copied back on every
  visit, so it is never kept), and column 47 of an adventure event row (costume - 1, -1 = default); as a byte in the
  Tournament entrant record +0x24 (`lbz` `80169180` in `Tour::DrawResultScene` `80168EB0`) and as 3 bits in an Arena
  ladder entry.
- Vanilla slots: the count is byte 0 of the attribute row `0x802EF460 + 2 x id` (`GetCostumeCount` `800737B8`): 5 for
  Luffy, Zolo, Nami, Usopp, Sanji, Chopper and Robin, 2 for the others. Its two callers: `InitDefaults` `80076610`
  (call `8007669C`, `cmpwi r3,5` `800766A0`): a count of 5 gives a new save the owned bits 0 and 4 (Robin, `cmpwi 0xA`
  `80076710`, also 3), any other count the bits 0 and 1, each new bit with `OnUnlock`; and `OpenCostumeList`
  `801B3F68` (call `801B3FC0`).
- Model: `GetModelVariant` `80098678` returns byte `0x80300DF0 + 5 x id + costume` - 1 (the model variant; the model
  number n is variant + 1), and five more functions read the same bytes inline (`mulli id, 5`): `ResetModelState`
  `80095AE0`, `SetAllPartsVisible` `800982F8` and `ApplyPartVisibility` `800983D0` take the fighter of a player
  (`Chara::GetByPlayer`, fighter +0xC id, +0x10 costume), `SetPartsVisibleByChara` `800984EC` and
  `ApplyDefaultPartVisibility` `800985B8` take (id, costume). Their `addi 0xDF0` sites `80095B18`, `80098334`,
  `800983F8`, `80098504`, `800985D0` and `80098680` inside `GetModelVariant` are the six `tables.toml`
  `character.model_number` sites. Bytes: 1 2 3 4 5 for the five-costume fighters, 1 2 1 1 1 for the others, so for
  every owned vanilla costume variant = costume.
- Part records: n picks the record `0x802E97F4 + 0x2D0 x id + 0x90 x (n - 1)`, five per character (R5g). Seven sites
  read the table: the five functions above and `SetupFighter` `80035F48`, which forms the base `0x802E6D78`
  (`80035F64`) and adds 0x2A7C at `800363F0` and `80036414`. It calls `GetModelVariant(fighter +0xC, +0x10)`
  (`800363E4`), multiplies by 0x90 (`800363EC`), passes record +0x10 (the part names) with the model +0x40 to
  `CharaAction::InitShapeTable` `80036B48` (`8003640C`; its only caller; it clears 0x500 bytes from fighter
  +0x1958 (`80036B74`) and stores up to 32 node words there with `LibObjMan::FindNode`), and the record words +0 / +4 (`lwzx` `80036434`, `lwz` `80036438`)
  as show / hide masks to `CharaAction::SetShapeVisibility` `80036894` (`8003643C`; 15 calls in 11 functions: the others are the motion command handler `OnStateCommand` `800278E8`,
  `CharaSpecial::UpdateCrc` and `CharaFirearm` projectile handlers). No call lies between `8003640C` and `8003643C`.
- Head offset: `BattleData::GetCharaHeadOffsetY` `800AD3F0` reads the float `0x803025F8 + 0x14 x id + 4 x index`
  (`tables.toml` `character.head_offset_y`, site `800AD400`) and returns slot 0 when it is negative (`fcmpo` with 0.0,
  `bgelr` `800AD410`). `DrawPlayerMarker` `800413E0` (`80041434`), `CharaStateFx::Update` `80082BE4` (`80083F44`, the
  status-7 particle on the head) and `Tour::DrawResultScene` (`801691B0`) pass the model variant; `Chara::LateUpdate`
  `80022A74` (`80022C04`, fighter +0x10) and `TreasureCharData::UpdateModel` `801EC344` (`801EC614`, CharData +0x48)
  pass the costume.
- The callers of `GetModelVariant` (15 calls in 11 functions) and the number each needs:

| Caller (call) | What the variant does there | Needs |
|---|---|---|
| `SetupFighter` `80035F48` (`800363E4`) | picks the part record (above) | the costume's own record (`fighter.part_records`) |
| `MakeCharaPacPath` `8003FE64` (`8003FE90`), `MakeCharaPacPathVariant` `8003FD64` (`8003FDBC`), `CharaLoad::RequestCharaPac` `80040000` (`80040078`) | n in `chara/<code><letters>_<n>p_<lod>.pac` (format `0x802EDF80`) | own n (`costume.files`) |
| `BattleTitle::Init` `800ADBE0` (`800ADCDC`) | entry +0xC for `VSCallBridge::Create` `8015E1E8`, copied by `VSCall::Create` `8007B874` to VSCall +0x1C / +0x34: the versus picture `battle/vs/eng_<code>_<n>p.pac` (`VSCall::StartLoad` `8007B09C`) | own n (`costume.files`) |
| `EsotericDataload::RequestSecretFiles` `80148604` (`8014871C`, `801488B4`, `80148984`) | n in the Secret Attack model `<name>_<n>p.pac` (format `0x80310588`, names `0x80348020`, three per fighter: `esoteric/luf`, `lufa`, `lufw`), loaded only when present (`SnFileLoad::HasFileData`) | own n (`costume.files` role `secret_model`, default the base's file) |
| `DrawPlayerMarker` `800413E0` (`80041428`), `CharaStateFx::Update` `80082BE4` (`80083F38`), `Tour::DrawResultScene` `80168EB0` (`80169188`) | head offset index (above) | own (`fighter.head_offset`) |
| `CharaStateFx::Update` (`80084538`, `800845E4`) | left in r4 for `GetCharaOffsetVectorB` `800AD3DC` / `GetCharaOffsetVectorA` `800AD3C8`, which read only the id | either |
| `InitHud` `8004FA64` (`8004FC48`) | descriptor +4 for `BtlWndMan::CreatePart` `800B081C`; `BtlWndChrMan::Create` `800AFFBC` reads the descriptor's +0 and +8..+0x1C only | either |
| `CmdBranch` `80023E50` (`80024844`) | motion-script branch condition 0x21: compares the variant with operand +0x10 by the compare kind +0xC (0-7, table `0x8032675C`: 0 ==, 1 !=, 2 <, 3 <=, 4 >, 5 >= of operand against variant, unsigned; 6 never, 7 always), branch target byte +2 | the base's (`costume.logic`) |

- Files: `MakeCharaPacPath` and `MakeCharaPacPathVariant` print n with `%d`, so any model number forms a name. Packs `a`
  and `d` use n; pack `b` uses n only for ids 0, 1, 3 and 4 (Luffy, Zolo, Usopp, Sanji), pack `c` always 1. The
  battle loader `RequestCharaPac` (r4 the letter, r5 id, r6 costume, r7 variant flags) stores letter 3 (`d`) in slot 1
  with `b` (`cmpwi r23,3` `80040014`, `li r23,1` `80040038`), so there `d` follows the `b` rule (`cmpwi r23,1`
  `8004007C`), and on stage 0x21 a request for `b` loads `d` (`cmpwi r3,0x21` `800400D8`). The Arena portrait is
  `arena/<code>_NN.pac`, the select portraits group 0xD + id of `buff/char/char_sel_<code>.pac` (costume 0 from
  `char_sel_cos_def.pac`, `LoadCostumePac` `801BA25C`), the Costume Art `treasure/gallery_s_<code>.pac` (count
  `0x802F01E4`: 5 or 2).
- Owned: bits 0-4 of byte +0x4 of the character's record row (`+0xD08 + 0x34 x id`), that is record
  `+0xD0C + 0x34 x id` (`PrjRecord::SetCostumeOwned` `80075B5C`). `KSRecordQuery::GetCostumeFlags`
  `80193574` (callers `801B7A20`, `801BCF54`, `801BDD94`, `801BE1B0`, `801BE730`) ORs the bits of record 0 and record 1
  into five words; `80075B5C` sets bit n - 1 for a costume item (kinds 7 and 8, `KSAdvResult::ApplyPrize` `80184374`).
- Pickers, each built for five rows: the character select (`OpenCostumeList` `801B3F68`: five 0x2C-byte items per
  player at work +0x32730 + 0xDC x player, five label sprites at work + (5 x player + 0x457) x 0xB4 + 0x228, labels
  "1P"-"5P" = `eng_str.tpl` 0-4); the party select of Grand Adventure (`80180214`, list at work +0x114, costume icons
  of `StateSetupCostumeIcons` `8017D28C`); the random pick (`801B7850`); the Tournament CPU roll (`801BE6BC`); the
  Treasure model viewer's Z, which tries only the next two numbers (`801ECB78`).
- Costume-keyed logic: the Secret Attack favourite (`8014A470`, by character, costume and the fighter's switch
  +0x1E58), the same-fighter mark (`8007143C`: character and costume equal), the variant sets `_w` / `_e` (12.2.2),
  and the motion-script branch 0x21 on the model variant (above).

**Content.** One file per costume, `content/costumes/<id>.toml` (or under the fighter's folder):

```toml
[costume]
id = "luffy-plus:sun-vest"
character = "vanilla:luf"          # the fighter it belongs to, vanilla or extended
base = "vanilla:luf/0"             # optional: model, part visibility, head offset, pictures, favourite and logic copied as defaults
save_fallback = "vanilla:luf/0"    # what the card and vanilla code see wherever this costume would be stored or tested
label = "@lang:costume.sun_vest"   # the list label; text service (11.1) when no picture is given
order = "after:vanilla:luf/4"      # anchor in the fighter's `costume.list` (9.3)

[files]                            # by role; the runtime gives the costume its model number n and serves these paths
pack_a = "chara/luf_sunvest_a.pac"    # served as chara/luf_<n>p_a.pac (pack roles as in 12.2)
pack_d = "chara/luf_sunvest_d.pac"    # served as chara/luf_<n>p_d.pac
pack_b = "chara/luf_sunvest_b.pac"    # only where pack b follows the costume: ids 0, 1, 3, 4, and extended fighters that say so; pack c is always 1
select_picture = "pictures/select.tpl"
label_picture = "pictures/label.png"  # the list label as a picture (as built: a PNG, drawn 29 px high; phase 6 P198)
vs_picture = "battle/vs/sunvest.pac"  # served as battle/vs/eng_luf_<n>p.pac
secret_model = "esoteric/sunvest.pac" # optional: served as esoteric/luf_<n>p.pac; default the base's file
arena_portrait = "arena/sunvest.pac"
costume_art = "pictures/art.tpl"      # optional Treasure gallery entry

[model]                            # optional: the part-visibility record (default, hide and show masks, part names)
default_hide = 0x18
head_offset_y = 0.0                # optional: GetCharaHeadOffsetY's value; negative = slot 0 of the fighter, as in the game

[unlock]
condition = "owned"                # or an adventure reward, a belonging, a script answer (12.5, 13)
```

A vanilla costume is `vanilla:<code>/<index>` (index 0-4). An extended costume gets its index at load time, per
fighter, from 5 up in list order, and its model number is index + 1 (6 .. 255), so its model variant equals its index:
the readers that index a five-slot row with the costume and those that index it with the variant (the head offset,
above) ask for the same costume. That leaves 250 extended costumes per fighter. An extended fighter's costumes fill its
own five slots 0-4 first, in list order: they are rows of its relocated model-number, part-visibility and head-offset
tables (8.3), its attribute count byte is the number of slots filled, and the vanilla code runs on them unchanged; its
further costumes take indexes 5 and up. Indexes and model numbers are never stored on the card (principle 6).

**Counts.** `GetCostumeCount` `800737B8` is a read of the relocated attribute row (8.3), not a `costume.list` reader:
it returns the vanilla count for ids 0-23 and the slot count above for an extended fighter, whatever costumes mods
add. So `InitDefaults` gives a new save the vanilla owned bits and notices for every vanilla fighter (8.1: the card's
record stays vanilla; principle 7). `costume.list` is read only by the pickers, the random pick, the Tournament roll
and the Treasure viewer's Z; the call of `OpenCostumeList` at `801B3FC0` lies behind `select.costume_list`.

**Five-slot rows.** Three per-fighter tables hold five slots per fighter: the model numbers `0x80300DF0` (5 bytes),
the part records `0x802E97F4` (5 x 0x90) and the head offsets `0x803025F8` (5 floats). Relocation (8.3) gives an
extended fighter its rows, but no row has room for index 5 and up: the code fixes the strides (`mulli` 5, 0x2D0,
0x14), and 0x2D0 = 5 x 0x90, so slot 5 of one fighter is slot 0 of the next. Following the relocated getters of 8.3 and
A.17 (one wrap per function, the vanilla rows read from the relocated copy, an extended answer from the registry), every
reader of these rows is covered by a wrap (A.17); with an index of 0-4 each base body runs unchanged:

- `fighter.model` (`GetModelVariant` `80098678`): for an extended costume the variant n - 1, which is its index, from
  `costume.model`. Its eleven callers then get the costume's own number, which each caller in the table above needs
  or tolerates, except `CmdBranch` (`fighter.costume_branch`) and `SetupFighter`'s record read (`fighter.part_records`).
- `fighter.head_offset` (`GetCharaHeadOffsetY` `800AD3F0`): the costume's `head_offset_y` (default the base's),
  slot 0 of the fighter when it is negative.
- `fighter.part_records`: the five inline readers (`80095AE0`, `800982F8`, `800983D0`, `800984EC`, `800985B8`) do
  their base body's steps on the costume's record in mod RAM (11.3) for an extended costume. `SetupFighter` is not
  wrapped: `InitShapeTable` `80036B48`, which only `SetupFighter` calls, takes the names of the costume's record when
  the fighter's costume (+0x10) is extended, and arms a one-shot that gives that fighter's next `SetShapeVisibility`
  `80036894` call the record's words +0 / +4. That call is `SetupFighter`'s own at `8003643C`, since no call lies
  between `8003640C` and `8003643C`. The two loads at `80036434` / `80036438` still read the relocated copy past the
  fighter's row (plain mod RAM), and their values are replaced.
- `fighter.costume_branch` (`CmdBranch` `80023E50`): for condition 0x21 (command byte +1) of a fighter whose costume
  is extended, `fighter.model` answers with the costume `costume.logic` returns (by default the base) while the base
  body runs; `80024844` is `CmdBranch`'s only call of `GetModelVariant`.

**Hook points** (A.9, `costume.*`). Every costume system the game has goes through one of them; the vanilla handler
answers from the vanilla tables for indexes 0-4, and a mod's handler answers for its own costumes.

| Hook point | Kind | What it answers |
|---|---|---|
| `costume.list` | list (key: fighter) | the costumes a fighter offers, in order. Vanilla: 0 .. count - 1 of `0x802EF460`. Every picker, the random pick, the Tournament roll and the Treasure viewer's Z read it; `GetCostumeCount` does not (Counts) |
| `costume.owned` | filter (key: fighter, costume) | whether a costume can be chosen. Vanilla: the five bits of `GetCostumeFlags`; an extended costume from the mod save store (13) |
| `costume.model` | provider (key: fighter, costume) | the model number, the part-visibility record and the head offset. Vanilla: the bytes of `0x80300DF0`, the records of `0x802E97F4` and the floats of `0x803025F8`; an extended costume's record and offset live in mod RAM (11.3). Read by `fighter.model`, `fighter.part_records` and `fighter.head_offset` |
| `costume.files` | provider (key: fighter, costume, role) | the path a model, versus, Secret Attack, Arena, select or Costume Art file of the costume is read from (VFS scope of `fighter.load`, 6.4), under the costume's own n |
| `costume.label` | provider (key: fighter, costume) | the list label: `eng_str.tpl` 0-4 for vanilla indexes, the costume's picture or a text-service label otherwise |
| `costume.logic` | filter (key: fighter, costume) | the costume a costume-keyed test sees (favourite `8014A470`, variant sets, the motion-script branch 0x21 through `fighter.costume_branch`): by default the costume's `base` |
| `costume.unlock` | action | marks a costume owned: bit n - 1 through `80075B5C` for a vanilla costume, the store for an extended one |

**Pickers.** The internal hooks `select.costume_list` and `adventure.party_costumes` (A.17) own the five-row pickers:
they build the list from `costume.list` and `costume.owned`, show five rows at a time and scroll when there are more
(the cursor and label sprites stay the game's five; the runtime moves the window and redraws the labels), and pass
the chosen index on in the same word the game uses. While a fighter's list holds only its vanilla costumes the base
bodies run unchanged; any extended costume, even a third one of a two-costume fighter, goes through the handler.

**Saves.** The card keeps only the vanilla bits 0-4 of byte +0x4; an extended costume's owned state is a store field
(13; phase 4, 18.1). Whether a record field holds a chosen costume is not established (18.2); if one does, the
sanitiser writes the costume's `save_fallback` there. Where vanilla data names a costume of 0-4 (an Arena ladder
entry's 3-bit costume, an event row's column 47), a patch may name only vanilla costumes; an extended one is reached
through `costume.list` and the event hooks (12.5).

As built in phase 4 (17.8 items 16-18): no record field holds a chosen costume (RQ4: it lives in the select's menu
block, the party select's work and BattleParam +0x74), so the store fields are all this needs; the store has the
owned-bit API by costume string id (`Store::CostumeOwned` / `SetCostumeOwned`) for the costume registry of phase 6.

**Combination.** Two mods conflict only when they give the same costume id or both replace the same vanilla
costume's `costume.model` / `costume.files`; adding costumes to one fighter never conflicts. The list order is tier then
load order, each costume at its anchor (9.3).

### 12.3 Stages

Facts: 20 selectable ids plus `sp_*` (34 ids with files, hooks, music and BattleData rows; every stage-keyed table
and the single-stage tests are listed in vault entities/stage-select "Stage-keyed tables and their sites" and in
`tables.toml`, design 8.3 "Stages"), file table `801299F4(id, n)` = `0x8030E948 + 0xA0 * id + 0x20 * n` (5 path
slots, only `_0.pac` and `_9.pac` filled), hook table `8032A0F0` (34 records of 0x4C bytes: stage id + 18 function
pointers, copied to StageMan `*(0x803F85B0)` +0x1C: 0 Load, 1 Init, 2 HandleEvent, 3 Exit, 4 Update, 5 Draw, 6-10
and 17 collision callbacks and queries, 11-16 contact, push, fighter and floor hooks, table below), music
`0x802EE1B0` by `8004E428`, gimmick types `801252F4` into `80307DE8`, stage objects 0x4D8 bytes *(vault:
entities/stage-select, entities/function-map, entities/battle-flow-and-hud, references/stage-collision)*.

```toml
# content/stages/docks/stage.toml: the stage east-blue-docks:docks (as built in phase 5, 17.9 item 4)
[stage]
base = "vanilla:arb_a"           # required: its 18 hook functions, rows and quirk flags (one of ids 0-0x21)
visible = true                   # on a runtime page of the stage select and in the RANDOM / VARIOUS pools
name = "@lang:stage.docks"
help = "@lang:stage.docks_help"
icon = "icon.png"                # select icon, made into the group-8 style picture
name_picture = "name.png"        # optional; else the text service draws `name`
music = "east-blue-docks:theme"  # sound cue, stream id or "vanilla:<bgm>"
files.main = { from = "vanilla:arb_a", edits = "floor.pack.toml" }   # or a pack path in the mod
files.sound = "stage/docks_9.pac"
files.preview = { from = "vanilla:arb_a" }
```

Slots are replaced by providers, not by keys of `stage.toml`: a script calls `opga.hook.provide("stage.update",
"east-blue-docks:docks", fn)` (17.9 items 6-7).

Three levels:

1. **Reskin**: the stage's own id and hook record (relocated `8032A0F0`, vault: entities/function-map), new files and music; the base's 18 hook
   functions are copied into its record and run unchanged, and the stage gets the base's `as:<id>` quirk flag
   (8.3 "Stages"), so the base's stage objects and its single-stage tests work for it; its rows in the BattleData
   tables (start and demo positions, camera, shadow) default to the base's. Water comes from the stage data, not the
   id (`Stage::HasWater` `8005FE34`, vault: entities/stage-select). Needs only files; works first.
2. **Scripted stage**: any of the 18 slots in StageMan's copy of the record is replaced by a thunk (9.5) that calls
   the mod's `stage.<slot>` provider, with `vanilla()` calling the base's function. Typical: Update and
   HandleEvent (a Versus round sends 1, 2 at load, 3, 6 at the round start, 7, and 4 after the KO; 17.9 item 7)
   for hazards, Draw for effects.
3. **Gimmicks**: new gimmick types registered through `801252F4(type, init, exit, update, draw)` (vault: entities/function-map) with thunks; placed by
   the stage's data or by script.

As built in phase 5 (17.9 items 2-14): a reskin needs a `base` (a stage without one is refused), its files are served
under canonical names (`stage/x<id>_0.pac`, `_9.pac`, `buff/stage/x<id>.pac`), the base's stage-id tests are quirk rows
(40 of them, not only the five this section knew), slots are thunks written into the relocated `stage.hooks` record,
gimmicks are declared in `gimmicks.toml` and placed by the stage's data only (script spawning is still design), and new
object types take ids 0xF80-0xFFF.

**Collision and setup data (R4).** A stage pack carries its own collision, so a new stage needs no base collision
*(vault: references/stage-collision)*:

- `<stage>_hit.hsd` (pack type 0x2A, `UnpackHitStageData` `8012B0B8`, `HitStage::Create` `8013AC78`, vault: references/stage-collision): parts of a
  0x110-byte header with file-relative offsets to vertices, normals, 0x38-byte faces (3 or 4 vertices, kind byte
  +0xE: 1 floor, 2 wall, 4, 5 invisible wall; material byte +0xF), a corner height grid, 0x30-byte cells with a
  floor list and a wall list, a u16 cell map (0xFFFF empty), optional sub-parts (+0xA4 / +0xA8), bone bindings and a
  cylinder index (kind 2). The format is understood far enough to write: a parser in the R4 scratch folder rebuilds
  all 34 stage-table files and 13 others byte for byte; the layout order and limits (u16 counts, u8 lists of at most
  255 faces per cell, 18 x 12 x 6 cylinder cells) are on the vault page. The composer (6.2) writes `stage/<id>_0.pac`
  with a `collision.hsd` produced by a tool `hsdc` from a mesh (OBJ / glTF with a material and kind per face): it
  computes normals, centroids, the cell grid (default 48 x 48 of 1.0 from -24, free per part), per-cell floor and wall
  lists and corner heights, and sets cell method 4 or 5. Leave +0x104 at 0 (bit 31 marks a file as relocated).
  Fields R4 did not trace are copied from a vanilla file. As built in phase 5 (17.9 item 10): `hsdc` is the offline
  tool `tools/hsdc.mjs` (OBJ only), the mod ships the built file in a `files.main` pack edit, and a stage on a
  generated `_hit.hsd` collides like vanilla (R4b settled, `stage-collision`).
- Materials (face +0xF, vault: references/stage-collision): `GetAttributeRecursive` `80136CB0` answers 0x16 where no floor is; 1, 2 and 0x12 are water
  (`Stage::IsBodyInWater` `8005FEFC`, `CharaAction::RingOutMain` `8002BFD0`); 0-0x14 pick sounds and effects in the
  stage's own 0x4EC0-byte `<stage>_reac.bin` (`SurfaceFx::PlaySurfaceEvent` `80127458`). A mod schema
  `stage.materials` names them; new materials above 0x14 fall back to 0 for effects.
- `<stage>.obj_reg` (type 0x2E, `Stage::RelocateObjectRecords` `8005FC14`): water level +0x128 (-10000 = none,
  `Stage::HasWater` `8005FE34`), ring-out height +0x130 (`CharaAction::RingOutCheck` `8002D1A8`), return points
  +0x580 and water return points +0x600 with counts +0x13C / +0x13E, item appear entries +0x160, stage objects
  (0x588 bytes from +0x780). Round-start positions and camera limits stay in the DOL tables keyed by id
  (`BattleData::GetStageStartPosition` `800AD82C`, vault: entities/stage-select, references/stage-collision), which the relocated tables of 8.3
  give the new id.
- `.obj_reg` and `.obj_typ` writer (R4a, vault: references/stage-setup-files): the composer writes both with
  `programs/ModResearch/r4a/objreg.py`, which rebuilds all 68 files of the 34 stage-table packs (and all 128 of the
  64 packs) byte for byte. `.obj_reg`: word 0 is the shadow colour (`Stage::Update` `8006331C` to
  `BattleShadow::SetColor` `800A5AC4`), +0x18 / +0x20 the item drop points (`StageItemDrop::PickSpawnPoint`
  `800BCF18`), +0x120 the stage table (getters `80129628`-`80129AA8`), +0x770 the record count, 0x588-byte object
  records from +0x780 (`StageObj::Create` `800D1F70` / `Setup` `800D1330`: type +0x00, flags +0x04, masks
  +0x08 / +0x0C, transform +0xA0, model slot +0x9C, up to 8 effect records of 0x5C at +0x128 and 8 sound cues of
  0x30 at +0x408 with counts +0x92 / +0x93), then a tail in a fixed order: +0x24 data blocks, 0x34-byte camera-hit
  volumes (+0x28), names (+0x2C, older packs only), 0x20-byte effect node names (effect +0x28 for anchor modes 2,
  4, 5, which `Stage::RelocateObjectRecords` `8005FC14` relocates two effects per 0xB8-byte pass). Records without
  flag 0x10000 are created at stage load (`Stage::Update` `80062ABC` state 9, `StageObj::Create` at `80062F70`; `Create`
  clears 0x80000 on them); `Stage::BeginRound` `8005D9B4` creates only records with 0x10000 | 0x80000, and nothing in
  round 1 (17.9 item 8, phase 5 step 6; the reading "flag 0x80000 = created at round start" was wrong); the others are
  templates for stage code (`StageObjDesc::LoadPreset` `8010F258`). `.obj_typ`: a count and 0xD0-byte type records that
  `StageObjType::LoadStageTable` `80126014` puts before the 117 built-in types (id +0x08, category +0x0C, flags
  +0x10 / +0x14, model keys +0x18 / +0x1C, motion keys +0x3C / +0x40, rebased by `RebaseResourceIndices`
  `8012629C`; callbacks are 0 in the file). A record must find its type record (+0x00, index +0x72, variant +0x94)
  in the pack's `.obj_typ` or the built-in table. Fields with no reader found (listed on the vault page) are copied
  from the base stage, also those R4c would have traced. As built in phase 5 (17.9 item 9): the writer is the offline
  tool `tools/objreg.mjs` (a port of `objreg.py` with a TOML form), the mod ships the produced entries in a pack edit,
  and a composed file with an added type (ids 0xF80-0xFFF) and object loads and creates like vanilla (R4d settled,
  `stage-gimmick-new`).
- Sub-part indices are used by the stage's own code (`HitStage::SetPartEnabled` `80131D1C`, vault: references/stage-collision), so a reskin that keeps
  its base's hook functions must keep the base's sub-part count and order *inferred*.

Slots 6-17 (filled per stage in `8032A0F0`; StageMan +0x38 ... +0x64, vault: references/stage-collision,
entities/function-map). A scripted stage replaces a slot with a thunk calling the `stage.<slot>` provider (contracts as
built in phase 5, RQ4; results and script fields in 17.9 item 7):

| Slot | Provider | Called from | Contract |
|---|---|---|---|
| 6, 7, 8 | `stage.collision_alloc`, `stage.collision_free`, `stage.collision_update` (C++ only) | `Stage::Update` `80062ABC` installs them in load state 9 into the root part (+0xC8, +0xCC, +0xD0) (vault: references/stage-collision) | 6 once (part, `HitStage::AllocCallback` `8013B000`); 7 (part, `FreeCallback` `8013AFE0`) from `HitStage::Destroy` `8013A7D8`; 8 (root part) every frame from `HitStage::Update` `8013A4CC`: the part's update callback, not a line filter (phase 5 step 4) |
| 9 | `stage.ground_query` | part +0xD4 (`SetGroundQueryFunc` `80132000`) (vault: references/stage-collision) | (part, query, result) -> height; result +0x1A kind, +0x1C material; `vanilla()` = `GroundTestRecursive` `801370C4` |
| 10 | `stage.line_query` | part +0xD8 (`SetLineQueryFunc` `80131FD8`) (vault: references/stage-collision) | walls and segments; `vanilla()` = `LineTestRecursive` `801325A0` |
| 11 | `stage.attack_contact` | `HitContMan::ProcessAttackCallbacks` `80056500`, per attack volume per frame (vault: references/stage-collision) | (node, body, hit part, attack, StageMan, previous) -> new value stored at contact +0x1C (grass cutting, breakables); r7 is StageMan; null: the stored value stays |
| 12 | `stage.body_contact` | same, per body per frame (vault: references/stage-collision) | (node, body, 0, 0, StageMan, 0), result ignored (snow, clouds) |
| 13 | `stage.push` | `Stage::ApplyForcesHook` `80060094` (vault: references/stage-collision) | (node, body, StageMan) before the stage push forces (wind, currents); scripts write `push_x/y/z`, added to HitMove +0xB8 |
| 14 | `stage.fighter_late` | `Stage::CallHook58` `8005D8D4` from `Chara::LateUpdate` `80022A74` (at `80022AE0`) (vault: references/stage-collision) | (Chara +0x1F0 node, StageMan) -> an item node the fighter picks up (`PickUpItem` `8002EEA8`) or 0 (the "no arguments" reading was wrong) |
| 15 | `stage.over_floor` | `Stage::IsPositionOverFloor` `8005FE80` (vault: references/stage-collision) | (StageMan, position) -> bool; default: material is not 0x16 |
| 16 | `stage.slot16` | no reader found (vault: references/stage-collision) | bound, never called |
| 17 | `stage.material_at` | part +0xE4 (`SetAttributeQueryFunc` `80131FB0`) (vault: references/stage-collision) | (part, mode; f1 x, f2 z) -> material (u16); `vanilla()` = `GetAttributeRecursive` |

**Enemy groups and spawn points (R5ad).** A stage that hosts Rumble Battles or helpers needs its 10 spawn points
(relocated `0x80339940` + 0xC8 x id, read by `ChooseEnemySpawnPoint` `8006173C`): position, y rotation in radians
(word +0xC) and a mask of the support groups that may appear there (word +0x10, bit `GetSupportGroup(support)`
`80073758`, groups 0-5; 0 = unused). A member with a fixed point is placed there untested; a random one needs a point
of its group whose ground is not material 0x16 (or the stage's `stage.over_floor` / StageMan +0x5C query) and no
enemy within 1.5 (vault: entities/stage-select, entities/adventure-battles-and-rewards). The groups themselves are
the `enemy_group` registry (8.1, 8.3):

```toml
[stage.spawn_points]             # up to 10; a stage without them never hosts groups
points = [ { pos = [0.0, 0.0, -3.0], yaw = 1.57, groups = [0, 1, 2, 3, 4, 5] } ]

[[enemy_group]]                  # content/enemy_groups/docks-navy.toml
id = "docks-navy"
stage = "east-blue-docks"        # default group of the stage (provider stage.enemy_groups); optional
at_once = 4                      # at most 8 (the spawner's slots)
strength = 2                     # 0-10, a row of the two fixed strength tables (8.3)
members = [ { support = "vanilla:zma", count = 6, strength = 0 }, { support = "vanilla:tsg", point = 0 } ]
```

Events name a group in column 34 (12.5), data the event pack carries, so a mod group works there without a hook.
The four Rumble levels store their group as immediates (0x2F-0x32, `stb` to menu +0xF8 at `801AB074`-`801AB104`) in
the function the filter `special_game.stage` already wraps (`KSBattleSet::UpdateDifficultyInput` `801AAF34`), so
that filter answers the level's group together with its stage (vault: entities/battle-settings,
entities/special-games, entities/adventure-battles-and-rewards). Enemies come from support packs
(`support/<code>.pac`), so a member is any support, vanilla or extended (12.2.7).

Hooks `stage.music` (filter on `8004E428`, vault: entities/battle-flow-and-hud), `training.stage` (filter on the hard-coded stage 12 in
`801ADA80`, vault: entities/training-mode) and `select.stages` / `stage.random_pool` (lists for RANDOM / VARIOUS)
complete it.

### 12.4 Sound and music

- Replace any AFS entry by name or index (`files/oga_bgm.afs/`), any MusyX bank as a pack entry, or one MusyX sound
  inside its bank (section 11.2; vault: references/musyx-banks).
- New MusyX sounds get game sound ids `group << 7 | index` in a mod group 0x5F-0x7F (11.2). Battle sounds pick their
  3D mode from the id tree `BattleSound::GetSoundCategory` `800A6594`; ids of the mod groups fall to mode 0 (plain),
  so a `sound.category` filter on it (A.15) lets a mod sound be positional (vault: references/musyx-banks).
- Fighter sounds: move-script and voice ids are written for variant 0 and moved to a variant's group by
  `GetCharaSoundIdOffset` `800AD41C` (table `0x80302568`); a fighter's bank word comes from `0x80302448` (24 x 3
  words). A new fighter's `_c` pack carries its own bank in a mod group, its scripts use that group's ids, and both
  tables get rows for the extended id in `tables.toml` (8.3; vault: references/musyx-banks).
- Stage and support sounds need no table (task R7b): a new stage's bank word is the `.obj_reg` field +0x120 the
  stage writer fills in (12.3; vault: references/stage-setup-files), a new support's is `.spd` +0x10 (vault:
  entities/battle-items), each with a mod group of its own; a Treasure voice page of an extended character gets its
  words from the `treasure.voice_group` filter on `GetWaveGroupId` `801F15E0` (11.2; vault: references/musyx-banks).
  Sounds no content owns go in the resident mod bank of 11.2.
- Add tracks: `content/music/*.toml` gives a cue, a label and where the track appears (Music menu, stage, menu
  number). The Music menu (85 tracks, `0x8031A9B8`) becomes the list `treasure.music` (A.3); KSSound numbers 1-24 (`801C770C`) get a
  `menu.music` filter; stage music a `stage.music` filter *(vault: entities/menu-framework, references/character-ids)*.
- `sound.play` (`filter` on `80232FC0` / `80231A20` and `Sound::PlayWithVolPan` `80231928`, which battle sounds use,
  vault: entities/main-dol-layout, references/musyx-banks) may swap a cue for another; global replacements (for example a
  different announcer, set `0x802F0330`, vault: entities/save-record) are filters, character-owned lines are the
  `fighter.voice` provider.
- Six LsStream slots and no queue: `80232FC0` returns 0 when all are busy *(vault: entities/main-dol-layout)*; the
  sound service queues one-shot mod sounds rather than dropping them.

### 12.5 Grand Adventure

Facts: five captains are hard-coded (ids 0 luf, 1 uso, 2 smk, 3 crc, 4 bgy; folders `801A686C`), area order tables
(16 words each at `0x80315034` ...), join tables (`0x80314864` ...), start state `801A6418`, unlocks `8017845C`,
endings `80178924`, special cases `801884F0`, leaves `80179950`. Events are **data**:
`buff/map_eve/<cap>/advevemap_<letter>.pac`, one type 0x27 entry of 86-byte rows (port byte, 84 column bytes, one
unread byte), unpacked by `80188278` into 15 ports x 8 events x 84 words (0x150 bytes per event) and read through
the getters `801896D4`-`80189BC8` (vault: references/adventure-map-scripts, "Column census and readers"). Routes `route_data.bin` (type 0x25), objects `map_<x>_data.bin` (type 0x2F), area
models `buff/map/<letter>.pac`. Dialogue: `btlevetbl.tbl` (515 rows, id = area*400 + port*20 + msg, matched by
`8018A578`) and `nex_pac_list.nxd` (515 slots of 0xA000: `.dat` 0x58-byte rows + `.tpl` line pictures)
*(vault: entities/grand-adventure, references/adventure-map-scripts, entities/adventure-map,
entities/adventure-battles-and-rewards)*.

**Editing a vanilla adventure (data only, no hooks):**

```toml
# content/adventures/luf-tweaks/events.toml
[[event]]
campaign = "vanilla:luf"
area = "C"
port = 2
slot = 1                          # event slot 0-7 at that port
op = "set"                        # set | add | remove
type = "battle"
when = [{ done = { area = "C", port = 1, event = 0 } }]
opponent = "gear-luffy:gear-luffy"   # the row holds the fighter's extended id (8.3); see "Values outside the byte encoding"
level = 40
stats = { hp = 12, atk = 10, def = 8, spr = 9, itm = 4, spt = 6 }
cpu = "hard"
stage = "east-blue-docks:east-blue-docks"
music = "gear-luffy:boss-theme"
rules = ["vanilla:time_60", "vanilla:opponent_fast"]
bonus = "vanilla:hp_above_50"
reward = { support = "vanilla:sup_xx" }
exp = 1500
dialogue_before = "luf-tweaks:docks_intro"
```

The loader compiles rows into the 86-byte format by schema `adventure.event` and re-packs `advevemap_<letter>.pac`.
Merging is per (campaign, area, port, slot), conflicts per field. Rows of one port are written consecutively in slot
order (the unpack counts events by consecutive port bytes and has no bound on the event index, so a ninth row or a
port that comes back would overwrite another event; vault: references/adventure-map-scripts).

**Schema `adventure.event`** (every column is one byte, 255 = none; work offsets and readers per column: vault
references/adventure-map-scripts, "Column census and readers" and "Id spaces"). The loader also writes the kind
bytes no code reads (1 condition, 5 type, 6 character, 9 group, 12 stage, 24 music, 13 rule, 14 bonus, 15 reward;
value tags 2 loot, 4 ship, 6 character, 0 area), so a compiled row reads like a vanilla one in the tools.

| Field | Columns | Values (vanilla encoding) | Reader |
|---|---|---|---|
| `port` | byte 0 | 0-14 (the game takes 15 and stops at 16; the loader takes 0-14) | `80188278` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `slot` | row order | 0-7 within the port | `80188278` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `when` (0-2 conditions) | 0-5, 6-11 | `has` / `lacks` loot 0-149 (types 0 / 1), `ship` (2), `done` / `not_done` area id, port, event (3 / 4), `with` / `without` character 0-23 or support (24 + id) (6 / 7) | `801A0030` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `type` | 13 | battle 1, scene 3, event_battle 4, duck_race 5, rumble 6, box_crusher 7, snow_shovel 8, snake_battle 9, battle_bowl 10, boat_race 11 | `8019DE30`, `8019D8F0`, `8019FABC` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `dialogue_before`, `dialogue_after` | 15-17, 24-26 | (speaker, speaker, message): both speakers the same (`80189450` builds the id only then), message 0-19 | `80189450` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `battle_dialogue`, `pair_dialogue` | 18-20, 21-23 | (your fighter, opponent, message); the pair one plays when you fight with the first against the second | `80189988`, `80189918` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `fighter` | 28 | the fighter of an `event_battle` (default: speaker 1) | `80189864` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `opponent` | 31 | character 0-23 | `80189A7C`, `8018EC24` in `SetupPortPanel` `8018E910` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `group` | 34 | enemy group 0-97 (Rumble Battle, or helpers in a battle) | `80189A50` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `exp`, `items`, `level`, `stats`, `cpu`, `gauge`, `costume` | 36-47 | exp / 100 (0-254), `normal` / `lots` / `few`, level 0-100, six stats 0-20 (written in the row order HP, ATK, DEF, SPR, ITM, SPT), CPU rank `normal` 0 or 3, `easy` 2, `hard` 4, `hardest` 5, behaviours 1 and 6-13, gauge `full` / `normal` / `empty`, costume 1-5 | `801897A0`, `8019DE30` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `support` | 49 | opponent support, 24 + id | `8018982C` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `stage` | 52 | stage id (0x1D / 0x1E switch with the ship, 0x2B = stage 0 version 2) | `80189A24` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `music` | 55 | 1-4 (`zakofight`, `zakonavy`, `zakobw`, `boss`), none = the stage's | `801899F8`, `8004E428` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `rules` | 58, 61, 64, 67 | up to four of the rules 0-61 | `801896D4`, `8019DAC8` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `bonus` | 70 | bonus condition 0-43 (35 = none, always met) | `80189774`, `80184724` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `reward` | 73, 76 | `support` (type 0, value 24 + id) or `loot` (type 1, 1-149); needs a `bonus` (with none it is never given) | `8019DE30`, `80186FD0` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |
| `opens` | 79, 82 | area id (type 2, slot 2 only); the loader refuses `opens` together with `reward` (the area slot resets the bonus to 0, `8019DE30`) | `80186FD0` (vault: references/adventure-map-scripts, entities/adventure-battles-and-rewards) |

The loader refuses a value outside these encodings unless the field names a registry entry that the runtime
answers (next paragraph). Condition B of types 3 / 4 tests condition A's event in the game (`80189B20` has no slot
argument; vault: references/adventure-map-scripts, "Quirks"); the loader writes B's event anyway and the
`adventure.condition` provider answers slot B from the compiled table, so mod rows get the intended test, while
vanilla rows keep the game's behaviour unless a mod opts in.

**Values outside the byte encoding.** The runtime keeps the compiled event table of every loaded area (key: campaign,
area id, port, event) with full-width fields. The getters `801896D4`-`80189BC8` and `StartEventScript` `80189450`
are internal hook points (`adventure.event_table`, A.17) that answer from it, so a field can hold what a byte or the
vanilla encoding cannot: an extended character in a condition or a speaker (in the byte, 0x20 would read as support 8,
because values from 24 are supports), a registry music, a mod condition or bonus, a mod event kind. The byte column
then holds the nearest vanilla value for the readers that bypass the getters: `CalcRecordRate` `80170D5C` reads
the event type (+0x120) directly to count battles (types 1 and 5-11), `SetupPortPanel` `8018E910` reads the opponent
(+0x168) for its name picture (opponent + 0x30), `StateFinishLoad` `801884F0` writes Luffy's Zolo stats into three
rows (vault: references/adventure-map-scripts, entities/grand-adventure). The full list (R8a, vault:
references/adventure-map-scripts, "Direct readers outside the getters") adds the map menu, which reads the row itself:
`SetupInfoLine` `8018DE9C` (opponent, stage, level, the four rules and the bonus as picture numbers, the port name
area x 10 + port - 1), `SetupDetailPanel` `8018E568` (costume), `OpenDetailPanel` `8018F600` (the figure, only for an
opponent 0-0x17), `OpenPortEventList` `8018FBA8` (type and opponent), and the World Map's bonus count from +0x204
(`DrawPointGrid` `80175704`). These panel functions get the internal wrap `adventure.event_panel` (A.17): after the
base body it replaces the picture numbers of every field whose compiled value names a registry entry (fighter `ui`,
stage, rule, bonus), so the byte only has to keep the readers in range. The event's port is map work +0x3A848, the
ship's port; +0x3A84C, the cursor's, which `BuildBattleRequest` uses for the rules, equals it once the ship has
arrived (`AdvanceRoute` `801A3810`). Extended opponents fit the byte (0x20-0x3F,
0x60-0x7F), but a `rumble` row tests the opponent against 0-0x17 (`8019DE30`: outside, it is a Rumble Battle without
an opponent), so `adventure.battle_request` sees the compiled opponent, and the panel picture comes from the fighter's
`ui` entry. Extended stages (0x40-0x7F) and supports (24 + 0x40-0x7F) fit the byte as they are.

**Limits per area file** (vault: references/adventure-map-scripts): 15 ports, 8 events per port, 4 rules, 2
conditions, 2 rewards; dialogue ids area x 400 + port x 20 + message keep 20 messages per port in the vanilla id space
(more through `adventure.dialogue_lookup`); a script holds at most 25 rows with a text picture and fewer than 50 rows
(`8018A3FC` stores them without a bound into a work whose fields start at +0x1200).

**Dialogue** is written as text:

```toml
[[dialogue]]
id = "docks_intro"
lines = [
  { speaker = "vanilla:luf", face = 2, text = "@lang:docks.1", voice = "luf-tweaks:docks_1" },
  { speaker = "gear-luffy:gear-luffy", face = 0, text = "@lang:docks.2" },
]
```

The text service renders the 41-pixel C4 line pictures and the `.dat` rows; the loader appends `nex_pac_list.nxd`
slots and `btlevetbl.tbl` rows. Ids beyond the 20 messages per port, and speakers that are extended ids (speaker
numbers 0-23, 24 + support, 75 / 78 / 79), go through the `adventure.dialogue_lookup` provider on `8018A578` and the
portrait hook on `8018A7AC` *(vault: references/adventure-map-scripts)*.

**Rules and conditions**: event conditions (`801A0030`), the 44 bonus conditions (`80184724`), rewards, experience and
the battle request (0x174 bytes, `8019DE30`) get hooks: `adventure.condition` (provider keyed by condition id;
mods add conditions with extended ids), `adventure.bonus` (provider keyed by bonus id), `adventure.battle_request`
(filter), `adventure.reward` (filter), `adventure.experience` (filter, vault: entities/adventure-level-up)
*(vault: entities/adventure-battles-and-rewards, entities/grand-adventure)*.

Id spaces (vault: references/adventure-map-scripts, "Id spaces"): every one is a `switch` or compare tree in code,
none a table, so extension is by provider, never by relocation. Condition types are 0-4, 6, 7 (5 and above 7 are
true in `801A0030`); mod conditions get registry ids from 8 up, kept in the compiled table, with the byte set to
-1 (always true) for code that bypasses the getters. Bonus ids are 0-43 (6 and 32-34 have pictures but no test;
-1 and unknown ids are never met in `80184724`); mod bonuses get ids from 44 up, a result picture (`buff/bonus_str.pac`
picture = id, vault: entities/adventure-battles-and-rewards) and a panel line from the text service. Reward kinds
are support, loot and area (`80186FD0`); new kinds (experience, a costume, a mod item) go through
`adventure.reward`. Event kinds 1-11 are fixed in `8019DE30`, `8019D8F0` and `8019FABC`; a mod kind is stored as
the vanilla kind it extends (`battle` for anything with an opponent, `scene` for none) and `adventure.battle_request`
reads the compiled kind. The two script-row fields that carry ids, sound (word 19, any sound id) and body animation
(word 20, 0-4 by a compare tree at `8018B928`), take registry sounds by id and more animations through the
provider `adventure.script_motion` (key: fighter, A.14); rows have no opcodes (vault: references/adventure-map-scripts, "Event script").

Captain-keyed code inside the battle request (vault: entities/adventure-battles-and-rewards, "How BuildBattleRequest
fills the request"): the Duck Race (type 5) and Battle Bowl (type 10) opponents and supports are chosen per captain,
area id 9 sets the Skypiea stage look, and G Alubarna 8.1 gives Luffy Gum Gum Storm. A campaign states these as
fields (`games.duck_race.opponent`, `games.battle_bowl.opponent`, `stage_look = { area = ..., value = 2 }`) and
`adventure.battle_request` applies them; for the vanilla captains the fields hold the values above.

**New campaigns** (a sixth captain, a new story):

```
content/adventures/<campaign>/
  campaign.toml        captain fighter, optional base campaign, area order (<= 16), start state, joins, leaves, endings
  areas/<letter>/      map model pac, routes, objects, port names (text service)
  events/*.toml        event rows as above
  dialogue/*.toml
```

A campaign has its own captain id. Its area order, joins and folder name are fields of its registry entry, not rows of
relocated tables: the game reads them only through fixed five-row stack copies and compare trees (8.3, R5d), so the
readers are replaced by `adventure.campaign` provider hooks that answer from the registry for every captain, vanilla
included: `GetAreaIndex` `80179028`, `GetAreaAt` `80179514`, `SetAreaOpen` `80178B04`, `GetJoiningMember`
`801799BC`, `GetCaptainFolderName` `801A686C`, `GetAreaLetterName` `801A67C8`, `StateLoadAllAreas` `80188738`,
`LoadArea` `80189C04`, the World Map functions (DrawPointGrid with its `lis` at `80175770`, BuildPointGrid `80177620`, ...) and KSAdvEnd (`80170D5C`, `801719C4`)
(vault: entities/grand-adventure). Its files (`buff/map/*`, `buff/map_eve/<cap>/*`, routes and objects) are served
under its own folder. Its adventure state (0x210 bytes, vault:
entities/grand-adventure) lives in its row of the extended record (8.3), not in one of the five captain blocks of the
card's record (+0x1658, 0x214 bytes each, vault: entities/save-record), so the card never sees it (section 13). The captain select (KSCapSel `80192BEC`, vault: entities/adventure-captain-select) gets a page of
extended captains. Endings, unlocks and ship changes are providers keyed by campaign (`adventure.ending`,
`adventure.unlock`, `adventure.ship_upgrade`, A.14). Limits per campaign stay the
game's: 16 areas, 15 ports, 8 events per port, 100 objects per area.

**Campaign fields from the hard-coded sites** (R8; vault: entities/grand-adventure, "Hard-coded campaign sites beyond
the tables"). Each vanilla captain's entry carries the values the code holds today, and the hooks answer from the
entry for every captain:

| `campaign.toml` field | Replaces | Vanilla example (vault: entities/grand-adventure) |
|---|---|---|
| `areas` (area ids 0-15, at most 16, in order) | the order rows `0x80315034` ... and their readers (`adventure.campaign`) | Chaser: K, L, H, C, D, E, G, N (vault: entities/grand-adventure) |
| `start` (crew, supports, ship) | `InitNewState` `801A6418` (`adventure.start`) | Usopp: Usopp, seven chosen fighters, support Pepper, ship 3 (vault: entities/grand-adventure) |
| `joins`, `leaves` | `GetJoiningMember` `801799BC` (keyed by list position), `GetLeavingMember` `80179950` (keyed by area id), both from `ApplyEventResult` `8019FABC` (`adventure.join` / `leave`) | Luffy leaves: D 0.0 Nami (vault: entities/grand-adventure) |
| `join_effects` | the Mihawk join (support 0x1E put first) in `8019FABC` (`adventure.join`) | Mihawk -> support 0x1E (vault: entities/grand-adventure) |
| `ship_upgrades` | `CheckShipUpgrade` `80178A6C` (not keyed by captain; `adventure.ship_upgrade`) | Luffy: 0 -> 1 after C 4.2, 1 -> 2 after I 4.0 (vault: entities/grand-adventure) |
| `ending` (one or more events, "all of" or "any of") and `farewell` (dialogue) | `IsCaptainEventCleared` `80178924`, `UpdateEndingCheck` `801A2DBC` (`adventure.ending`) | Usopp: all of P 1.0-7.0; farewell id 5602 (missing in vanilla) (vault: entities/grand-adventure) |
| `arrival_scenes` (on area load: join, name input, stat copy) | `StateFinishLoad` `801884F0`, `UpdateEventScript` `801A47D4` (`adventure.arrival`) | Luffy: Robin joins after G 8.1; Usopp: name input at A 0.0 (vault: entities/grand-adventure) |
| `special_routes` (an event that opens an area through a scene) | the water-spout branch of `801A2DBC` -> `801A2C44` (`adventure.special_route`) | Luffy: at I 5 with G 8.1 done, script 3204, film, opens J (vault: entities/grand-adventure) |
| `support_counts` (uses counted per new support) | `AddSupport` `801A6258` (`adventure.support_count`) | Usopp: 3 (vault: entities/grand-adventure) |
| `record_full` (battles, supports, crew, loot) | the tree in `CalcRecordRate` `80170D5C` (`adventure.campaign`) | Luffy: 73, 13, 8, 37 (vault: entities/grand-adventure) |
| `games`, `stage_look` | the captain cases of `BuildBattleRequest` `8019DE30` (`adventure.battle_request`) | Buggy Battle Bowl: Trace with support 0x23 (vault: entities/grand-adventure) |
| `unlocks` (stages, special games, captains, Gum Gum Storm) | `UpdateWinUnlocks` `801A2724`, `CheckBountyRewards` `8017845C` (`adventure.unlock`) | Luffy: stage group 1 at A Mustard Village 0 (vault: entities/grand-adventure) |

Area ids, not list positions, key the done and bonus bits (area x 0x78 + port x 8 + event, 16 areas x 0xF0 bytes),
the dialogue ids (area x 400) and every hard-coded site; only the join tables, the open-area bits, the event files
`advevemap_<letter>`, the captain route blocks and the "Complete!!" counts use the position. Every other per-area
resource is keyed by the area id and has 16 slots (R8b, vault: entities/adventure-map, "Per-area data and its key"):
the area models `buff/map/<letter>.pac`, the objects and node positions of `map_<x>_data.bin` (key word 2 = area id,
map work +0x3174), route block 0, the port counts `0x80317478`, the World Map flags `0x80317E8C` and chart pictures
(area + 0x14), the port names (area x 10 + port - 1, so at most 10 named ports per area). So a campaign's areas are ids
0-15 of its own state, and the runtime serves the campaign's own `buff/advmap_main.pac` entries, area pacs and
port-name pictures while its map runs. The per-captain World Map tables (grid `0x803172E4`, lines `0x8031737C`,
"Complete!!" counts `0x80314FE4`) and the captain route blocks (`RebuildOpenRoutes` `8019F4E8`: work +0x3B98C +
captain x 0x7D0, five blocks, so a sixth captain would read past the map work) become campaign fields answered by
`adventure.campaign` at `BuildPointGrid` `80177620`, `DrawPointGrid` `80175704` and `RebuildOpenRoutes` (vault:
entities/adventure-map).

**Area names and chart size** (R8c, vault: entities/adventure-map, "Area names and the large-chart flag"). The sea map
shows no area name; an area's name is two pictures keyed by the area id: the World Map panel name (group 3 of
`buff/adv_world_map.pac`, picture 0xC4 + area, set by `UpdateCursorSprites` `80176598`) and the "Go to the next map"
question (ConfirmMessage id area + 5, picture 9 + area of `message/eng_message.pac`, opened by `UpdateOpenMapChange`
`801A4B24`; vault: entities/adventure-map, entities/tutorial-and-messages). A campaign therefore gives each area a
field `areas.<letter>.name` (text, rendered by the text service into both pictures of that area id while the campaign
runs) and `areas.<letter>.chart` (the chart picture area + 0x14) with `chart_size = "large" | "small"`: the World Map
flag `0x80317E8C` is 1 exactly for the six 192 x 140 chart pictures and only selects the draw scales 0.4 / 1.0
instead of 0.36 / 0.7 (`DrawPointGrid` `80175704`, `UpdateCursorSprites` `80176598`; vault: entities/adventure-map), so
the `adventure.campaign` provider at `GetCharaListFlag` `801A6724` answers `chart_size`. The 0x11 compare at
`BuildBattleRequest` `8019E5F8` is the player fighter against Trace in Buggy's Duck Race branch (a `[[quirk]]`, part of
the `games.duck_race` field above; vault: entities/adventure-map, entities/adventure-battles-and-rewards), not an
area value. The captain select's compares with 5 (R5y, vault: entities/grand-adventure, "The remaining compares with
5") are the RESET position of its six-item page, so `select.captains` keeps the vanilla page and puts captains from 5
on its runtime page; the way-to-Skypiea, status and stream compares count frames, particles and script rows.

**Serving the area pictures** (R8d, vault: entities/adventure-map, "How the area pictures are loaded"). Both packs
are read again on every open into a fresh texture group that is freed on close: the World Map panel opens group 3
with 0xFF slots (`BuildPointGrid` `80177620`), loads `buff/adv_world_map.pac` (`StateLoadArchive` `801775D8`) through
the fixed type 7 handler `TexMan::LoadGroup` `802CCE24` (charts at slots 0x14-0x23, names at 0xC4-0xD3, slots
0xD8-0xFE free) and calls `SetupSprites` `80174E90` once the load is done; each "Go to the next map" question
(`ConfirmMessage::Init` `801D67B8`, ids 5-0x14 only from `UpdateOpenMapChange` `801A4B24`) opens a free group of
exactly 0x6D slots and loads `message/eng_message.pac`, whose `LoadTextureCallback` `801D5B74` puts the 109 pictures at
slots 0-0x6C. Every draw finds its picture by slot each frame. So the runtime swaps the pictures of the running
campaign in the texture records after the load, through the internal hook `adventure.area_pictures` (A.17): at the
entry of `SetupSprites` it rewrites records 0x14 + area (`areas.<letter>.chart`) and 0xC4 + area (`name`) of group 3,
and after the base body of `LoadTextureCallback` with a confirm id 5-0x14 it rewrites record 9 + area (`name`, in the
62-pixel question style of the text service). It sets the record's TPL descriptor, GX format, width and height
(+0, +0xC, +0x10, +0x12) to its own picture in mod RAM and keeps +4, the vanilla TPL buffer that `TexMan::Close`
frees. Vanilla campaigns and areas a campaign does not rename keep the vanilla pictures. A composed
`buff/adv_world_map.pac` per campaign (6.2, served while its map runs) is the fallback for a campaign that replaces
the whole panel; it must keep the entry keys (group 3, bases 0 / 0x14 / 0x24) and at most 0xFF slots, and a composed
`message/eng_message.pac` exactly 109 pictures, because `LoadGroup` has no slot bound (vault: entities/adventure-map).

### 12.6 Grand Battle modes

- **Arena**: ladder `0x802EFCC0` (100 places x 10) as table schema; rewards and card classes as filters *(vault:
  entities/arena-mode)*.
- **Tournament**: sizes and seeding tables as schemas; CPU-vs-CPU result as a filter *(vault: entities/tournament-mode)*.
- **Training**: CPU behaviours as a list, stage as a filter *(vault: entities/training-mode)*.
- **Special games**: new games are `special_game` entries with their own battle type in the relocated rule table
  `8033CA90` (vanilla types up to 0x14), rules in script (`battle.rules` provider keyed by the game), shown in `menu.special_games`; scores in
  the mod save store *(vault: entities/special-games, entities/battle-flow-and-hud)*.
- **Battle rules for every mode**: `battle.start`, `battle.round_start`, `battle.ko`, `battle.end` events,
  `battle.clock` filter (`800A2C38`), `battle.win_condition` provider keyed by battle type
  *(vault: entities/battle-flow-and-hud)*.

### 12.7 Cards, Treasure, unlocks

- Cards (266 in two sets, `0x803F9AE0`) get extended entries in new sets; the album gets pages; owned mod cards are in
  the mod save store *(vault: entities/card-collection)*.
- Treasure lists (characters, music, gallery) are the `list` hooks `treasure.characters`, `treasure.music` and
  `treasure.gallery` (A.3); belongings and voices come from the registries.
- Unlocks: every registry entry has `unlock`; vanilla conditions are named predicates (vault: entities/unlocks), mods
  can add predicates in script. Unlock notices for extended content use the SecretMsg window `801F44C8` with
  text-service pictures; their bits are in the mod save store, not in the 0xB4-bit list at root +0x1A10.

### 12.8 Status effects and battle items

Facts *(vault: entities/status-effects, entities/battle-items, entities/battle-settings)*:

- **Statuses.** A fighter has 19 status slots in its CHARAPARAM at +0x6C + 8 x id (active, duration in frames, 0 =
  no limit, elapsed), with order bytes at +0x104 saying which came last. `CharaStatus::Set` `800921F0`, `GetActive`
  `8009215C`, `Clear` `800921D4`; the per-frame work is `CharaParam::UpdateTimedEffects` `800922DC` with a 19-entry
  handler table at `0x8033C2B8`. Attacks carry a hit type in attack word 2; `CharaDamage::ApplyStatusEffect`
  `8003B178` turns it into a status and a duration (scaled by `GetDamageStatFactor` `80094750`). The vanilla statuses:
  0 burning, 1 poison, 2 control rotation, 3 frozen, 4 oil, 5 attached-model bind, 6 strong poison, 7 control rotation
  with model, 9 frozen without limit, 0xC script timer (no reader but script branches, and no attack record of a
  fighter, support, item or stage object carries hit type 0xC, so it is never set), 0xD shock mark (Eneru; a
  particle only), 0xE confusion, 0xF forced combo (`AttackMain` `80032708` plays the next chain step instead of the
  command), 0x10 (a particle and a mirror bit, no effect found), 0x11 attached overlay, 0x12 carried (set by attack
  reaction 0x17, case 0x17 of `DamageMain` `8003EA30` (switch `8003F090`), Wapol's eating moves; released by his projectile kind 0x24,
  `CharaFirearm::OnContactKind24` `800864EC`); ids 8, 0xA and 0xB are unused, and 0xC, 0xD, 0xF, 0x10 have no per-frame work (empty case `800926C8`). Damage ticks go through
  `CharaParam::ChangeHp` `80092F88` with flag 2, so no status KOs. Durations scale by
  `GetDamageStatFactor(defender, 6)` = stat-effect row 9 at the attacker's ITM / row 10 at the defender's ITM (1.0 at
  ITM 5 each, `PrjRoot::GetStatEffect` `8007366C`) (vault: entities/status-effects).
- **Burning exists** (status 0): hit type 1, 300 frames, 0.5 % of max HP every 20 frames, orange / red flicker
  (`CharaStateFx::UpdateTint` `800822DC`), flame particles and HUD icon 1 (`CharaStateFx::Update` `80082BE4`), passed on by a
  burning fighter's melee hit (`HitContMan::ResolveHitResult` `800543A0`), put out by water (`CharaAction::UpdatePreAction`
  `80034E4C`) and by state command 0x27 (`CharaAction::OnStateCommand` `80027784`); fire on an oiled fighter makes a fire patch (`StageObjFirePatch::Spawn`
  `80103724`; vault: entities/status-effects).
- **Look and AI.** Tint by order (`800822DC`), particles, attached models and HUD icons (`80082BE4`, which also writes the status
  mirror bits at fighter +0x228 / +0x22C that input, movement and the CPU read); move speed in `GetMoveSpeedRate` `8002FE40`,
  stick and button remapping in `RemapInput` `8003487C`; the CPU copies the mirror words (`AiStatus::Update` `800073B4`; vault: entities/status-effects).
- **Item effects** are a second array, CHARAPARAM +0x1C + 8 x slot, slots 0-9: 0 sword, 1 shield, 2 shoes (900 frames,
  `SetStatusDefaultDuration` `80092824`), 3 jewel, 8 speed; `SetStatusForDuration` `8009276C` clears 0-3 and 9 before
  setting one of them, so a fighter holds one of sword, shield, shoes, jewel. What they do (R10): the **sword** makes
  hits break a guard and forbids guarding (`HitContMan::ResolveHitResult` `800543A0` mask 0x481 of fighter +0x230,
  `CharaAction::CheckCommand` `800343DC`), no damage factor; the **shield** is super armour (`CharaDamage::TryArmorAbsorb`
  `8003E220`: damage without reaction, model `com_e_shield`), an unbreakable guard and speed x0.8; the **shoes** give
  speed x1.5, a jump sound and a dash with an extra hit and the `com_e_spdush` model; the **jewel** pays for one support
  call, skill or 3-charge move (`CharaAction::AttackCheck` `80033E4C`), makes it guard-breaking, gives the support an
  aura and is used up when the move ends (`CharaAction::AttackExit` `80032278`); 4 is Zolo's stance (his command 4
  toggles it with state command 0xC and branch condition 0x1C; no guard while on), 5-7 are Mihawk's three-step level
  (state command 0x14: a = 1 steps up, a = 0 clears; nothing reads it but its particle and mirror bit), 8 is the
  shoes' speed without the look, 9 a free support call nothing sets (no setter call or store starts it; R10a, vault:
  entities/status-effects "Move-script use of the item-effect slots"). Each
  active slot ORs a mirror bit into fighter +0x230 and shows a particle from the table `0x80300B58` (`CharaStateFx::Update`
  `80082BE4`); the hit code and the CPU read only that mirror word (vault: entities/status-effects, entities/battle-items).
- **Effect resources** a status or item effect points to: particle banks by number (`BattleEffect::CreateParticle`
  `8009E124`): 100 / 0x65 / 0x6E / 0x6F = `battle/battle.pac` `com_efc` / `com2_efc` / `sup_efc` / `sup2_efc`, 0x67-0x6A
  the two fighters' own files, 0x6A-0x6D the stage pack's four particle files (`<stage>_efc`, `<stage>2_efc`, `item_efc`,
  `item2_efc`); common models and animations by number from the `battle.pac` type 0x21 / 0x22 entries (model 0xD
  `com_e_ice`, 0x1F `com_e_shield`; 4, 8, 9, 0x2D, 0x2E unused). The status and item-effect HUD icons are recorded
  (`BtlWndMan::SetPlayerIconActive` `800B0648`, `SetItemEffectIcon` `800B0520`) but nothing draws them
  (vault: entities/status-effects).
- **Items** are stage-object types 0x1000-0x102C: type records (0xD0 bytes, category, init / exit / update / draw at
  +0x50..+0x5C) at `0x80307DE8`, appended behind the stage's own types by `StageObjType::LoadStageTable` `80126070`;
  hit-type records (0x8C bytes: contact class, attack data with damage and hit type, debris, spawned type, sound) at
  `0x80340120`; models in every stage pack (key 3 = type id). The spawner drops what list A of the stage's
  appear table (`GetAppearEntry` `80129A30`, entry picked by `SetDropLevel` `800BC40C`, blended over time by
  `UpdateItemOdds` `800BC150`, dropped by `SpawnItem` `800BCD80`; containers in normal battles, also a brazier on arb_b,
  bombs directly in Snake Battle); a barrel or box holds an item of list B, a chest one
  of list C (`SpawnContents` `800C5EF4`, `PickWeightedDrop` `800C6728`). Carried items are picked up
  (`CharaAction::PickUpItem` `8002EEA8`) and used by releasing them (`ReleaseHeldItem` `8002E2DC`, actions 7, 8, 10; action 9
  `HeldItemUseMain` `8002AFC8`); touch items run `CharaDamage::ApplyItemEffect` `8003BD20` (meat, sword, shield, shoes,
  Den Den Mushi, coins). Item damage is scaled by the Item rule (`8003C3C0`); items apply statuses through their attack
  data (brazier and blasts burning, spore cloud poison, bee swarm control rotation, oil oil). The CPU classifies them
  in a 64-slot table (`AiItem::Register` `8001A378`; vault: entities/battle-items).
- **Supports** carry statuses too (R10b): `support/<code>.pac` > `<code>.spd` (type 0x28), whose attack records
  (0x50 bytes, the item layout; offset +0x196C, count byte +0xC) become the support's hit type in `Support::OnCreate`
  `801243F0` (its `SetParams` call `80124544`). Burning: Trace's boat, Pearl, Satori, Shura; poison: Satori; control rotation: Onion; confusion 0xE,
  forced combo 0xF and 0x10: only Ms. April Fool's Day (`mgw`, one record each). Main.dol attack data
  (`0x80304BB8`-`0x80306FF8`) and the hit-type records give only 1, 2, 3 and 6 (oil: 0x1014, 0x102C, 0x1102; the fire
  patch 0x1107 burns) (vault: entities/status-effects "Hit types outside the fighters").
  A mod support gives a status by putting its hit type into word 2 of an attack record of its `.spd` (R10d): the first
  +0x0C records form the support's own hit, the others are used by spawned objects (`Support::SpawnActionObject`
  `8011BDAC`, record = step attack index); `StageUnpac::UnpackObjCommonData` `80129C50` turns classes 0xF-0x11 into 8
  when the file is a stage object's (vault: entities/support-data).
- **Grand Adventure belongings** (records at `0x80315174`) are not battle items; they are the `belonging` registry
  (section 8.1, vault: references/character-ids).

What mods get:

1. **Registries.** `status` (the 16 vanilla statuses as `vanilla:burning`, `vanilla:poison` ..., plus the non-slot
   states dizzy and invincibility as read-only entries), `item_effect` (the 10 slots, `vanilla:sword` ...), `item` (the
   item types, `vanilla:barrel` ... `vanilla:coin_5`) and `hazard` (the objects items create: blasts, oil puddle, bee
   swarm, spore cloud, fire patch). Every entry can be edited field by field, added, or hidden, as in section 8.
2. **Own ids.** New statuses, item effects, items and hazards get extended ids (section 8.2). The status and item-effect
   arrays sit inside the fixed CHARAPARAM of each fighter, so they are not relocated: vanilla ids keep their slots, and
   the runtime keeps the slots of extended ids in a side block per fighter in mod RAM, run by the same hooks (the
   per-frame update, the tint, the mirror bits, the AI view). New item types get type records and hit-type records
   appended to the two tables (as `LoadStageTable` already appends the stage's own) with thunks (9.5) for their
   callbacks, and extended type ids from **0x1300-0x1FFF** (R11, settled): no built-in record, hit-type row, support
   type or `<stage>.obj_typ` record of the 64 stage packs uses that block (stage types end at 0xF24, items
   0x1000-0x102C, hazards 0x1100-0x1109, stage effects 0x1200-0x1245, supports 0x2000-0x203E, 0xFFFF means none), no
   code tests a constant in it, and no code derives a category from id bits. The only range tests are the bank split
   at 0x1000 / 0x2000 (`RebaseResourceIndices` `8012629C`, `UnpackStageModel` `8012AFB4`: below 0x1000 the stage
   banks, 0x1000-0x1FFF the item banks, 0x2000 and up no stage-pack model) and type >= 0x2000 = support actor
   (`Support::OnObjectEvent` `8011CDD0`), so ids from 0x2000 are ruled out. Item and hazard registries share the
   block. The appended records must be in the type table before the pack's model entries are unpacked, so the
   append is a hook on `LoadStageTable` `80126014`; the hit-type search `FindInfo` `801248EC` is unrolled over 225
   records and gets a hook rather than a new count (vault: entities/battle-items, "Type-id ranges").
   New hit types (attack word 2) get extended values, so a mod's moves and items can carry a mod status.
3. **A status in data.** Duration and scaling, the damage tick (percent, interval, whether it may KO), speed factor,
   stick rotation or button shuffle, motion pause, exclusive group (like 0xE / 0xF / 0x10), what ends it (time, water,
   any hit, a hit type, stick shaking), what it does to the AI, and its look and sound: tint colour, flicker or fade
   and its priority against the other tints, particles and the body parts they sit on, an attached model, a HUD icon
   (made by the texture service), start and end sounds. Anything a data field cannot say is a `status.tick` provider.
   Particles and models name a vanilla bank / model number or a mod file: the loader binds mod particle files to free
   bank numbers above 0x6F and mod models to the unused common model numbers or numbers above 0x34 (the binding calls
   are `Battle::Setup` `80051864` and the stage and fighter loads; vault: entities/status-effects). The game records
   status and item-effect icons but draws none (`BtlWndChrMan::Draw` `800AF9C4`, vault: entities/status-effects), so
   the runtime draws every icon, vanilla included, in its own HUD layer next to the fighter window; a vanilla status
   has no icon picture until a mod gives it one.
4. **An item in data.** Category (container, carried, touch, coin, hazard), model and textures (the loader adds them to
   every composed stage pack, key 3 = its type id; see "Item models" below), attack sets (damage, attack type, hit type and so the status it
   applies), contents for containers, use modes (throw, strong / weak swing, held use), life time, uses, what touching
   it does (heal, gauge, an item effect, a status, a support call), the AI kind and flags, and its weights in the
   appear tables. Behaviour beyond data is a provider on its callbacks or events.

   **Item models (R11).** The game finds an item's model through its type record: the stage pack's model entry (type
   0x21) has key 3 = type id and key 2 = model key, `UnpackStageModel` `8012AFB4` puts it into model slot 0x176 +
   key 2, and the record's +0x1C holds the same key, which `RebaseResourceIndices` `8012629C` turns into that slot;
   motions (0x22 `<name>_00.gaf`) work the same with slot 0x174 + key 2 and record +0x3C (vault:
   entities/battle-items, "Item models in the stage packs"). Per stage pack a new item needs one `.gmf` entry
   (key 2 = its model key, key 3 = its type id), optionally one `.gaf` entry, and its particles in a particle bank
   (`item_efc` is bank 8, `item2_efc` bank 9, one file each; a new item's particles go into a mod bank, 12.8 item 3).
   The loader assigns model keys 0x29-0x2F and motion keys 9-0x1F, the only keys inside the ranges that
   `ReleaseStageData` `8012BA74` frees per stage (models 0x00-0x2F, motions 0x00-0x1F); so the vanilla bank takes at most 7 new item
   models per stage; more go into a larger model bank (below). The item models and motions are byte-identical in all lettered stage packs (the particle files
   `item_efc.ptc` / `.tpl` and `item2_efc.tpl` come in 2-4 versions, so a new item's particles are added to each pack's own files), and a
   pack is one file and one load job (`LoadStagePack` `8012C0FC`), so there is no shared item pack: the modkit
   keeps one entry list per item and the composed-archive writer repeats it in every stage pack that has the
   vanilla items (38 lettered packs with the full set, the 16 old unlettered packs, and the special-game packs; not
   `dbg5_0`, which has none, nor `db5_a` with only coins; the `stage/*_9.pac` files are sound packs), writing the record before the model entries. A
   shared pack loaded by a second job was not looked into; model keys past 0x2F need a larger model bank (config
   `0x8033BF78`) with `ReleaseStageData` freeing the added keys, which the runtime sizes as the mods need (memory is
   not a design limit, section 11; R11a dropped for that reason).
5. **Editing vanilla content** works the same way: `edit = "vanilla:burning"` with `tick = { percent = 1.0, can_ko =
   true }` makes fire deadlier; `hidden = true` on `vanilla:poison` turns hit type 2 into nothing; an `item.appear`
   list removes the toadstool from every stage or adds a new item with a weight.

```toml
# content/statuses/soaked.toml: a new status
[status]
id = "storm:soaked"
duration = 420                    # frames
scaled_by_stat = true
speed = 0.85
ends_on = ["vanilla:burning"]     # setting burning clears it ...
blocks = ["vanilla:burning"]      # ... and while soaked, burning cannot be set
tick = { percent = 0.0 }

[status.look]                     # phase 9 step 13: a tint over the game's, vanilla particles on parts, a model
tint = { colour = [80, 140, 255], fade = 30, flicker = [200, 230, 255], flicker_frames = 4, priority = "order" }
particles = [{ bank = 100, index = 0x19, part = 0x10 }, { bank = 100, index = 0x19, part = 0x11 }]
model = "models/drips.gmf"        # a mod model (a free common model number) or "vanilla:com_e_ice"
motion = "models/drips.gaf"
model_parts = [0x10]
icon = "icons/soaked.png"

[status.sound]                    # cues of this mod's content/sounds
start = "splash"
end = "drip"

# content/items/water_bucket.toml: a new carried item that applies it
[item]
id = "storm:water_bucket"
category = "carried"
model = "models/bucket.gmf"
attacks = [ { type = 8, damage = 40, status = "storm:soaked" } ]
use = ["throw", "swing"]
ai = { kind = "carried" }
appear = [ { list = "B", stages = "all", weight = 0.08 } ]
```

The hook points are the `status` and `item` groups of Appendix A.10 and A.11; R10d settled the support file; the
stage particle bank 0x6A (R10c) is left for the implementation (18.2), and more item models per stage are a larger
model bank (item 4). Because nothing vanilla starts status 0xC or slot 9, a mod may give them a meaning
(`edit = "vanilla:script_timer"`) without changing vanilla play; the `vanilla:` entries for slots 4-7 stay bound to
Zolo's and Mihawk's scripts (vault: entities/status-effects).

## 13. Saves

Invariant: **the GCI save never contains an extended id or a mod-only value**.

- **Mod save store**: `USA/ModSaves/Card A/<save file>/<mod-id>.toml`, one per mod, keyed by string ids, plus
  `ids.toml` (string id <-> extended id at the time of writing). Written whenever the game writes the card
  (hooked on the CARD bridge, after a successful write), read after a load.
- **Sanitising on write (R5e, settled)**: every card task copies the current record once, when the task is made:
  `MemoryCard::Create` `8007C488` calls `CreateSaveBuffer` `80076554`, which copies 0x23F0 bytes (the record and the
  first 0x1D8 bytes of its compare copy, which hold no id field) into a new heap block; the "GANB" header and the
  checksum are computed later from that block (vault: entities/save-record, "The card copy"). The sanitiser is a post
  hook on `CreateSaveBuffer`: in the returned block it replaces every field that holds an extended id by the
  content's `save_fallback` (a vanilla id it names) or the field's empty value, and records the real value by field
  and row in the store. The live record is not changed by the sanitiser, but after a successful card task `MemoryCard::UpdateFlow`
  `8007BB60` copies the card data back into the buffer (`8007BDC0`) and loads it into the live record (`LoadSave`
  `8007621C` / `LoadSaveKeepSound` `800763B8`), also for saves; so the `record.loaded` hook (A.6) puts the real values
  back from the store after that copy-back. The fields (`tables.toml` `[[record_field]]` rows; vault: entities/save-record, "Id fields"):

  | Field | Record offset | Rows | Width | Empty |
  |---|---|---|---|---|
  | high-score character (written by `InsertRankingEntry`) | +0x73C + 0x2C k + 4 + 4 i | 31 tables x 5 | 32-bit | none (the count byte +0x73D) |
  | password fighter character (written by `SaveCharaSlot`) | +0xC90 + 0x1C k + 4 | 4 | 32-bit | none (used word +0 = 0) |
  | adventure crew (+3 is the captain) | +0x165C + 0x214 c + 3 | 5 x 8 | 8-bit | 0x19 |
  | adventure supports | +0x165C + 0x214 c + 0xB | 5 x 15 | 8-bit | 0x37 |
  | adventure area / node / event of the last battle | +0x165C + 0x214 c + 0 | 5 x 3 | 8-bit | campaign data (R5d, R8) |

  The byte fields cap extended character and support ids at 0xFF (and they must not be 0x19 / 0x37). The other
  id-valued words (row numbers +0xD08 / +0x11E8, the {id, state} lists +0x15D8 / +0x1600 / +0x1630 / +0x20BC, the
  announcer set +0x72C) are written only by vanilla code with vanilla ids and need no sanitiser; the record holds no
  last-used selection. On a load (`record.loaded`: `8007621C`, `800763B8`) the stored real values are written back
  into the record when the field still holds the fallback the store expects; otherwise the card's value stays
  *(vault: entities/save-record)*.
- **Password fighters (R5p, settled)**: passwords stay vanilla only. The format carries a character value 0-61, but
  `Password::Decode` `8007C630` refuses every value from 24 up (`cmplw` `8007CB78` against the limit word
  `0x802F051C`), and an extended id is assigned per installation, so a password text would name another fighter, or
  none, elsewhere; the limit stays (`tables.toml` `[[limit]]`). `StateDecodePassword` `801BE9BC` is the only writer of
  the four slots, so the password row of the sanitiser never meets an extended id from the game; it stays for a mod
  that writes a slot through the record hooks *(vault: entities/name-and-password)*.
- **Costumes** (12.2.8): the card keeps the vanilla owned bits 0-4 of record +0xD0C + 0x34 x id; an extended costume's owned state is a store field. Whether a record field holds a chosen costume is not established (18.2); if one does, the sanitiser writes the costume's `save_fallback` there.
- **Content progress of extended content** (results, levels, clears, unlocks, play times) lives in the extended
  record (8.3), which only the store persists. The `save.read` / `save.write` hooks on the record accessors (`80073C14`-`80076F0C`, vault: entities/save-record) answer for extended ids from the
  store.
- **Removing a mod** keeps its store file; the game loads with vanilla values; re-adding the mod restores its
  progress.
- Today's auto save during Grand Adventure (`runtime/src/hle/opga/adventure_save.cpp`) becomes the bundled mod
  `adventure-autosave` (9.6) on the card, record, settings and adventure hook points (Appendix A.18); it writes the
  game's own record to the card and does not use the mod store.

As built in phase 4 (17.8 items 14-19): the store is TOML, not JSON: `USA/ModSaves/Card A/<gci stem>/store.toml`,
`ids.toml` and one `<mod-id>.toml` per mod, committed after a successful write of slot A (slot B is never written).
The sanitiser is as described, with the fields' vanilla ranges of entities/save-record; every accepted load also
repairs a value outside them (a hand-edited or foreign card), and `adventure.position` is neither sanitised nor
checked. `node tools/gci-check.mjs` checks a GCI against these rules. The `save.read` / `save.write` hooks are the
extended record's wraps (runtime tier); scripts get `opga.save` for their own keys.

## 14. Tools and workflow

- **opga-modkit** (CLI, built from `programs/ApfTools`):
  - `unpack` vanilla archives and packs into a mod-shaped tree;
  - `new character --from zor`, `new stage --from arb_0`, `new campaign --from luf`: scaffolds with every file role;
  - `convert`: PNG <-> GX texture formats (C4/I4/RGB5A3 with TLUT), WAV/OGG -> ADX;
  - `check`: validate a mod against the vanilla data and the schemas; `check --with <other mods>` prints the
    conflict report the game would print;
  - `pack`: make a `.opgamod`.
- **Runtime**: `--mods-check` (load, compose, report, exit; for CI of mod packs), `Logs/mods-report.md`, `[mods]
  developer = true` (hot reload, per-hook timing on the F10 performance page, VFS miss list).
- **Test mods**: one small mod per system in `runtime/tests/mods/` (a texture, a pack entry, a table patch, a menu entry,
  a reskinned stage, a new fighter with a base, an event row, a dialogue, a filter script), each with a gate script like the
  existing `tools/*-check.mjs`, so every runtime release proves the API still works.

## 15. Versioning and compatibility

- `api` major version in `mod.toml`. A major bump changes hook contexts or registry fields incompatibly; minor
  releases only add hook points, schemas and fields.
- Hook points and schemas are listed with the version that added them (`opga.api.has("battle.damage")`).
- Mods are written against the runtime, never against generated code or guest addresses, so a new translator or a
  rebuilt executable does not break them. The only exception is `opga.mem` (raw memory), which is marked unstable.
- Only NTSC-U `GOQEAF` exists today (the DOL hash is pinned, `projects/opga/recomp.yml:17-19`); a mod's `game` field
  is there for a future second release.

## 16. Safety

- Luau without `io`, `os`, `debug`, `load` of bytecode; file access only to the mod's own folder, read-only; no network.
  As built in phase 3 (17.7 item 6): `os` keeps only `clock` and `debug` only `traceback`, and the only file access is
  `require` from a snapshot of the mod's `scripts/` folder.
- No native code in mods.
- Capabilities declared in `mod.toml` and shown on the Mods page; anything undeclared is refused at call time.
- Mods cause guest calls only through actions (10.4); keyboard keys bound to no GameCube control need `input_host`,
  changing the game's Options needs `settings_write`, card error texts need `card_errors`.
- A mod cannot change runtime settings, the user's texture packs or another mod's data; its save store is its own.
- Content filing rule of this workspace: adult content in mods is out of scope for the vanilla vault and for bundled
  test mods.

## 17. Replacing today's override system

The new substrate replaces the old one completely; nothing of the old one stays as a second path.

### 17.1 What is removed

| Removed | Where | Replaced by |
|---|---|---|
| `PPC_NATIVE_OVERRIDE` / `_VOID` | `runtime/include/hle_stubs.h:40-54` | `platform` sites |
| `REGISTER_NATIVE_FUNCTION`, `_AS`, `_WRAPPER_AS`, `_REPLACEMENT_AS`, `AbiTrampoline` | `runtime/include/abi_bridge.h:37-183` | `platform` / `wrap` sites with generated adapters |
| function kinds Base / ModTranslated / Native, priorities, `moduleId`, winner selection | `runtime/include/guest_abi/dispatch.h:23-32`, `runtime/src/abi_bridge.cpp:101-143,328-370` | one declaration per address; chains in the Hook Hub |
| `GuestFunctions::NextTranslation` / `BaseTranslation` | `abi_bridge.cpp:441-474`, `runtime/include/guest_function_imports.h:12-36` | `vanilla()` / `next()` inside a chain; `base_<addr>` emitted by the translator |
| hand-made chaining between modules | `runtime/src/hle/opga/adventure_save_hooks.h` | ordinary chains |
| regex scan of the runtime source, native index, derived register effects | `translator/src/Translator.Core/GeneratedMarkers.cs`, `RuntimeNativeIndex.cs`, `Analysis/RuntimeNativeGuestEffectAnalyzer.cs`; `projects/opga/recomp.yml` `runtime.native_registration_root` | the translator reads `projects/opga/sites.toml`; as built the scan and the analyzer stay as `check-sites`' comparison of the rows with the code (17.4 item 15) |
| `native_entries.tsv`, `check-bindings.mjs` | `projects/opga/`, `tools/` | `sites.toml`, `check-sites` |
| leftovers of the base's mod pipeline (`FunctionKind::ModTranslated`, the "Retro Rewind" comment) | `abi_bridge.cpp:361-363` | nothing |
| `OPGA_HLE_<X>=0` switches of the bundled mods (`CHEATS`, `MOUSE_MENUS`, `ADVENTURE_SAVE`, `CREDITS_SKIP`, `MODEL_OUTLINE`) | those modules, `runtime/src/hle/opga/opga_hle_switch.h` | Mods page, `[mods] disabled`, `--disable-mod <id>` for test runs; the integrated changes keep theirs (9.6.1) |
| `[game]` feature keys, `[video] model_outline` | `runtime/include/runtime_config.h:289-379,443-553` | `[mods.<id>]` with a one-time migration (9.6) |

The rebind step (MKWii names to OPGA addresses, `rebind_overrides.tsv`, `rebind_report.md`) keeps its job but writes
`platform` rows of `sites.toml` instead of feeding a regex scan.

### 17.2 Where each registration goes

Counted 2026-12-29: 279 registrations in 41 files under `runtime/src`.

| Today | Count | New home |
|---|---|---|
| `hle/os/*` (init, interrupts, cache, threads, context, time, alarm, reset, report, sleep, scheduler) | 71 | `platform` sites |
| `hle/gx/*` | 92 | `platform` sites |
| `hle/vi.cpp`, `hle/audio/audio.cpp`, `hle/storage/dvd.cpp`, `hle/c_stdio.cpp` | 33 | `platform` sites |
| `hle/opga/card.cpp`, `pad.cpp`, `ar.cpp`, `dvd.cpp` (status polls), `musyx.cpp` | 30 | `platform` sites |
| `hle/opga/menu_pictures.cpp`, `stream_stop.cpp`, `sound_mode.cpp`, `heap_watch.cpp` | 13 | stay integrated runtime changes (9.6.1): `runtime` tier on their `wrap` sites (`sound_mode.cpp` too, 17.4 item 1); behaviour and switches unchanged |
| `hle/opga/cheats_menu.cpp` | 9 | bundled mod `cheats-menu` (Appendix A.18) |
| `hle/opga/mouse_menus.cpp` | 17 | bundled mod `mouse-menus` (A.18); the 17 per-screen wrappers become the pointer-target adapters of 12.1 item 7, the arrow (`mouse_pointer.cpp`) stays host code behind `ui.pointer` |
| `hle/opga/adventure_save.cpp` | 6 | bundled mod `adventure-autosave` (A.18) |
| `hle/opga/quick_start.cpp` | 4 | bundled mod `quick-start` (A.18) |
| `hle/opga/credits.cpp` | 3 | bundled mod `credits-skip` on the `adventure.credits` hook points (A.14, A.18) |
| `hle/opga/model_outline.cpp` | 1 | bundled mod `model-outline`: a `veto` on `gfx.outline` (`802E13F8`, vault: entities/model-outline) |

The split between `platform` and `runtime` is the rule for the future: an SDK function is `platform` and never visible to
mods; anything in game code (`800067A0`-`801F5438`, the Ganbarion library and CRI, vault: entities/function-map) is a
`wrap` site with hook points, even when only the runtime itself subscribes.

### 17.3 Order of work

1. Translator reads `sites.toml`; `check-sites` written; all 279 registrations listed as rows (226 `platform`, 53
   `wrap`), generated adapters for both. The build then produces the same program as today with the old macros still
   in place as thin shims onto the new sites, and the milestone gates (`tools/m*-gate.mjs`) and module checks
   (`tools/*-check.mjs`) pass unchanged. (As built there was no shim stage: 17.4 item 8.)
2. Hook Hub with tiers and freeze; the four integrated fixes moved onto their sites unchanged (9.6.1), the six feature
   modules rewritten as bundled mods on hook points; the module checks pass again.
3. Shims, macros, priorities, `NextTranslation`, the regex scan and the bundled mods' `OPGA_HLE_<X>` switches deleted; config
   migration; the gates pass.

Only then does work on user mods (section 18) begin. Because this diverges the runtime and translator from the
wiicompiled base that other recompilations share, the shared recompilation vault records the decision on the OPGA
project page.

### 17.4 Phase 0 as built

Phase 0 was built on branch `feature/mod-system` in the steps of `docs/mod-system-phase0.md` (2026-12-30 to
2026-12-31; each step's "As built" note there). Where the result differs from sections 9 and 17 above, this list wins
(corrections B1-B14 of the phase-0 plan, then what steps 10 and 11 added):

1. **Sound mode on load is a `wrap` hub site** (B1): `sound_mode.cpp` wraps `SoundMode::IsStereo` and
   `Sound::SetOutputMode` and calls the game's code below it, so its two rows are `kind = "wrap"`, `provider = "hub"`,
   in the `runtime` tier (`HookHub::AttachRuntime`), like the other three integrated fixes. 9.6, 9.6.1 and 17.2 called
   it a `platform` provider.
2. **`base = true` on platform rows** (B2): the translated body stays for the provider, which reaches it with
   `Sites::Base(site)`. Five rows: the four `hle/opga/dvd.cpp` status wrappers and `OSFatal`.
3. **Effects.** Wrap rows keep `effects = "full"` in phase 0 (B3; their handlers still take the guest context);
   `"eabi"` parses and is rejected until a translator supports it. Platform rows carry the effects of their provider.
4. **Bound at link time** (B4) means a link-time check: the generated `sites_table.cpp` references
   `opga_platform_0x<address>` for every platform row, so a row without its `OPGA_PLATFORM` line fails the link, and
   `Sites::Freeze` refuses a provider without a row, a second native on an address and a stale table. Calls keep the
   function registry and its guards; there is no `platform::<name>` symbol and no generated typed adapter (the
   `OPGA_PLATFORM` expansion reads the arguments, `abi_bridge.h` `AbiCall`).
5. **Thunks** parse (`kind = "thunk"`) and `check-sites` rejects them until mod RAM exists (phase 3, B5). (Phase 3
   kept the refusal: the pool is the `[thunks]` table, 17.7 item 4.)
6. **The Ghidra check is opt-in** (`tools/check-sites.mjs --ghidra`, B6).
7. **Hook points of the bundled mods** are built on the sites the modules used before (B7): Appendix A.19.
8. **No shim stage** (B8, replaces 17.3 step 1): the old macros kept registering until their last user was ported;
   during steps 3-10 the translator cross-checked the rows against them.
9. **Settings** (B9, step 10): the two switches of before, `[game] cheats_menu` and `mouse_menus`, became
   `[mods] disabled = ["cheats-menu", "mouse-menus"]` (a `false` joins the list); the options moved 1:1, same key, to
   `[mods.<id>]`: `[mods.quick-start] auto_load_save`, `skip_logos`, `skip_opening_movie`,
   `[mods.adventure-autosave] adventure_auto_save`, `[mods.model-outline] model_outline` (still live from F10 >
   Graphics). All six bundled mods are on by default. The runtime moves the old keys once, when it reads a
   `Config.toml` that still has them (`runtime_config.h` `MigrateLegacyModKeys`: a key the new place already has is
   dropped, a moved key keeps its comment, each move is logged) and writes the file back; the launcher writes the new
   keys and adds no default beside an old key it finds (`RuntimeConfiguration.EnsureFeatureDefaults`).
10. **`--disable-mod <id>`** on the command line (B10) turns a bundled mod off for one run; it replaced the bundled
    mods' `OPGA_HLE_CHEATS`, `OPGA_HLE_MOUSE_MENUS`, `OPGA_HLE_ADVENTURE_SAVE`, `OPGA_HLE_CREDITS_SKIP` and
    `OPGA_HLE_MODEL_OUTLINE` (step 10). `tools/run.ps1` passes `OPGA_RUN_EXTRA_ARGS` for check runs.
11. **The native-index machinery is gone** (B11): `emit-native-index`, `runtime/native-index.json`, its digest in
    `launcher/build-cache.sh` and `ToolkitFingerprint.cs` (translation identity `opga-translation-v2` /
    `opga-toolkit-translation-v2`: the project, its `sites.toml` included, instead of `runtime/src`), the extraction
    steps of `Build-Installer.ps1`, `build-appimage.sh` and `macos/build-setup-pkg.command`, and `--native-source-dir`
    of the local-build scripts.
12. **Function kinds** (B12): `FunctionKind` keeps `BaseTranslated` and `Native`; `ModTranslated`, priorities and
    `moduleId` are gone from the runtime and from the generated registration records (`BulkTranslatedFunctionRecord`
    lost its `priority` / `moduleId` fields, the emitter its `0u, 0ull`). An address's entry is its native over its
    body; of two natives the first stays and `Sites::Freeze` refuses the second.
13. **`GuestFunctions::Entry(addr)`** (B13) replaces `BaseTranslation`, `NextTranslation`, `MKW_GUEST_NEXT` and
    `OpgaGuest::CallBase`: the entry registered at the address once `mods::Boot` bound the sites, called without the
    dispatcher's guards (`MKW_GUEST_FUNC` uses it for translated bodies; a provider runs the body below its own site
    with `Sites::Base`, a runtime-tier handler with `HookHub::Next`). Generated symbol names stay `func_XXXXXXXX`;
    there is no `base_<addr>` / `site_<addr>` (9.1).
14. **Every site address stays dynamic** for the translator (B14), so codegen did not change: a site's body (when
    kept) is registered but left out of the generated indirect-dispatch table, and a hub row nobody binds still gets
    its entry, calling the body.
15. **The translation reads only `sites.toml`** (step 11): `translate-recursive` and `emit-build-shards` no longer read
    `runtime/src` (`recomp.yml` `runtime:` has only `sites`; a project without it, a generic DOL, has no host code at
    any address). The regex scan of the runtime sources survives in one place, `check-sites`
    (`translator/src/Translator.Core/Sites/RuntimeSourceScan.cs`): it compares every platform row with the
    `OPGA_PLATFORM` line on its address (provider, source, `base`, and the register effects of the provider's
    definition, `RuntimeNativeGuestEffectAnalyzer`) and every wrap row with the Hook Hub binding in its `source`, so a
    row and the code it names cannot drift apart. 17.1 listed the analyzer as removed; it stays, as that check.
    `native_entries.tsv`, `check-bindings.mjs`, `emit-sites` and its generator are gone; a row off a `MAP.txt` function
    start is an error.
16. **Generated output.** After step 11 `generated/` differs from the phase-0 baseline (step 0) in
    `build_shards/shards.cmake`, `build_shards/sites/` and the 16 `build_shards/base_registration/*.cpp` tables (their
    records lost `0u, 0ull`, so their content-addressed names changed); `generated/functions` and the base and
    dispatch shards are byte-identical.

### 17.5 Phase 1 as built

Phase 1 was built on branch `feature/mod-system` in the steps of `docs/mod-system-phase1.md` (2026-12-31; plan
`a2adcb8`, loader core `16aa230`, boot / report / cache / `--mods-check` `6df5b1a`, `files/` and texture layers
`5b43dd9`, the Mods page `7fd55f9`; each step's "As built" note there). Where the result differs from sections 5 and 6
above, this list wins (decisions D1-D7 of the phase-1 plan, then what the steps added):

1. **The load order is in `Config.toml`** (D1), not in `mods/load_order.toml`, because the installed `game/` folder
   may not be writable: `[mods] enabled = ["id", ...]` lists the user mods that are on, in the user's order; a mod in
   the folder that it does not list is off and shown as new. `[mods] disabled` stays the bundled mods that are off
   (17.4 item 9). A user id in `[mods] disabled` (or `--disable-mod`) is ignored with a report warning; a bundled id
   in `[mods] enabled` is a warning; an enabled id with no folder is an error. The runtime never writes `enabled`
   unasked: the default `Config.toml` documents both keys commented out (`runtime_config.h`).
2. **`[paths] mods_root`** (D1) moves the mods folder; a relative value is relative to `Config.toml`, like `dvd_root`.
   The default is `<executable dir>/mods`.
3. **The folder name is the id** (D3): `mods/<id>/mod.toml` must say `id = "<id>"`. The id, folder, reserved-word,
   bundled-id, duplicate, `api` and `game` rules are checked in `mods::Resolve`, not in the manifest parse, so a
   manifest that parses survives in the plan (and on the Mods page) for a mod in error. The parse
   (`mods/manifest.h`, toml11) requires `id`, `name`, `version` and `api`; `game` defaults to `GOQEAF`; its errors
   name the file, the line and the key; unknown sections, keys and capabilities are warnings.
4. **Folders only** (D2): a `*.opgamod` is listed as an error ("archive mods are not supported yet") and not loaded.
   A folder beats an archive of the same name, which is ignored with a warning, as is a second archive of one name,
   so the plan holds at most one entry per id.
5. **States.** `error` (the manifest or a rule of item 3), `new` (good, not in `[mods] enabled`), `off` (enabled, but
   a rule below turned it off; the reason is kept) and `on`. `--mods-check` succeeds when every id of
   `[mods] enabled` is `on`.
6. **Conflicts are judged on the set the user enabled**, before dependencies prune it: a declared `[conflicts]` pair
   that are both enabled are both off, even if a dependency would have turned one of them off anyway.
7. **Dependencies** turn a mod off when the dependency is missing, has an error, is an archive, does not satisfy the
   requirement, is not enabled or is off, transitively until nothing changes. A dependency on a bundled mod's id turns
   the dependent off: `[dependencies]` names user mods.
8. **Cycles.** Dependency edges and `[order] after` / `before` edges (only between two mods that are on) form one
   graph; its strongly connected components (Tarjan) with more than one mod, or a mod with an edge to itself, are
   cycles, and every mod on one is turned off, then the dependency rule runs again, until no cycle is left. A
   dependency on itself is therefore a cycle; `after` / `before` naming the mod itself is a warning and ignored.
9. **The sort** is Kahn's algorithm that takes, among the mods whose predecessors are placed, the earliest in the
   order of `[mods] enabled`. Later in the order wins (5.4 step 4).
10. **Versions** (`mods/version.h`): `MAJOR[.MINOR[.PATCH]]` with missing parts 0 (`=1.2` means `=1.2.0`),
    `-prerelease` ordered as semver 2.0.0, `+build` accepted and ignored in comparisons; a number with a leading zero
    is rejected. A requirement is a comma-separated AND of `*`, `=`, `>`, `>=`, `<`, `<=`, `^`, `~` and a bare version
    (`=`); the exclusive upper bound of `^` and `~` is computed on the numbers only.
11. **`api`** is a string (`"1"`, `"1.2"`) or an integer; only its major is checked (`kModApiMajor = 1`).
12. **The set hash** (D4) is FNV-1a 64 over the mods that are on, in load order: id, version, the bytes of
    `mod.toml`, and every other file's relative path (forward slashes, sorted), size and last-write time. Strings are
    hashed with a length prefix, numbers as 8 bytes little-endian; a size or time that cannot be read counts as 0
    with a flag, so the fingerprint changes once it can be read. 16 lowercase hex digits; empty when no mod is on.
    Phase 2, which first writes composed files, may switch to content hashes for the files it composes. (It did not:
    the set hash stays the cache key, and each generated file has a stamp of its own; 17.6 item 7.)
13. **Boot** (`mods::Boot`): the user mods are planned before the bundled mods subscribe, and every mod that is on
    gets a `Tier::User` owner, in load order, before `HookHub::Freeze`. Nothing subscribes for it until phase 3 (its
    scripts do since then, 17.7 item 6).
    `mods::BootReport()` keeps the plan for the DVD layer, the texture layers and the Mods page.
14. **The cache** is `Cache/mods/<set-hash>/set.toml` (the ordered ids and versions), rewritten and touched at every
    start. Pruning only looks at folders named by 16 hex digits and keeps the current set and the two most recently
    used by `set.toml` time. With no user mod on there is no set and no folder.
15. **The report** `Logs/mods-report.md` has the mods root, the set hash, the bundled mods on and off, the user mods
    with state, version and reason, the load order, the file overrides, the texture layers, errors and warnings, and
    notes. It has no time stamp, so two starts of one set write the same file.
16. **`--mods-check`** implies `--headless`: it boots the mod system, writes the report, prints its path and returns
    after `mods::Boot`, before `SystemBridge::Initialize` (no aurora, window, sound, Discord or game). It exits 0 when
    every enabled user mod loaded, else 1 without setting the runtime exit code (no popup, no fatal log). It starts no
    DVD layer or aurora, so its report has no file overrides or texture layers. The launcher did not change.
17. **`files/`** (D6, `mods/file_layers.h`, `hle/storage/dvd.cpp` `DVDInit`): each mod's `files/` is registered after
    the disc's `files/` and `sys/` scans, in load order (later wins), with paths compared case-folded like the DVD
    lookup. Skipped with a report line: a top-level `files/sys` (error: a mod cannot add to or replace the system
    files); a folder whose name is a disc archive (`.afs` / `.apf`), only when the disc has that file (note: archive
    entry edits come in phase 2; phase 2 serves `oga2.apf/` and `<name>.afs/` folders as archive entries, 17.6
    item 3); any other folder over a file and any file over a folder (warning: the FST cannot
    hold both); a file over 4 GiB or unreadable. A whole archive as a plain file is a normal replacement. The log line
    `[mods] /path from <id>` is written at the first read that starts in the file (`ReadDisc`), since `DVDOpen` and
    `DVDConvertPathToEntrynum` run translated. The report has one override row per mod file (over the disc's file,
    over an earlier mod's, or new), so a path two mods serve has two rows. With no user mod on, the read path tests
    one empty vector.
18. **Textures** (D5, `mods/texture_layers.h`): after `aurora_initialize`, each mod that is on and has a `textures/`
    folder (aurora would create a missing one) is loaded with
    `load_replacement_directory(dir, {.priority = -1000 + position})`, whatever `[video] texture_replacements` says;
    the groups are released before `aurora_shutdown`. aurora needed no change. The report lists the texture count per
    mod.
19. **Bundled mod options** (D7, `mods/bundled.h`): `BundledModOption` (key, label, type bool, default, description,
    and an optional `current` / `apply` pair for an option that takes effect at once), declared with
    `OPGA_BUNDLED_MOD_WITH_OPTIONS` by `quick-start`, `adventure-autosave` and `model-outline`. Only model-outline's
    switch has `current` / `apply`: it is live and stays in step with F10 > Graphics. User mods' `options.toml` is
    phase 3 (11.4; built, 17.7 item 15).
20. **The Mods page** (F10 > Mods, `runtime/src/mods_page.cpp`): at its first draw it reads the options from
    `Config.toml` (`RuntimeConfigFile::FindModOption`) and takes `[mods] enabled` (repeats collapsed) and `[mods] disabled`
    (unknown and user ids kept, in order) from the start-up configuration, then keeps its own copies of all three; every change goes through
    `RuntimeConfigFile::WriteSetting` and is logged as `[mods] Mods page: ...`. Installed rows are the enabled mods in
    their order, then the others by folder name; an enabled id with no folder shows as a "missing" row; a mod in error
    cannot be turned on (its checkbox is disabled while it is off; one already in `enabled` can still be unchecked). Rows show "(on after a restart)" style cues, the page "Restart to apply changes", and
    the menu label becomes `Mods*` (`"Mods*###ModsMenu"`, so the popup id stays). "Open folder" creates the folder
    first, then opens it with `SDL_OpenURL` and a percent-encoded `file://` URL; how that URL behaves with a space or
    non-ASCII characters in the path is not verified. `settings_overlay::MarkTestItem` is public, and `menu.mods` and
    the page's rows are test items for `OPGA_INPUT_SCRIPT`.
21. **Checks.** `tools/mods-check.mjs` without a mode runs `--mods-check` on the fixtures of `runtime/tests/mods/`
    (headless, temp roots); `game` starts the executable itself (not `tools/run.ps1`) on roots under
    `build/mods-check-tmp` (a file override served and its log line; a magenta title logo from a texture mod, captured
    with `tools/capture-window.ps1`; both gone with the mods off), answers the fresh card's boot question with
    `OPGA_PAD_SCRIPT` and copies the shader caches; `page` drives the Mods page with `OPGA_INPUT_SCRIPT` and checks
    `Config.toml`; `all` runs every case (18 at the end of step 4). All of them point the runtime at their own user
    data with `OPGA_TEST_USER_DATA_DIR` (test runs only: it replaces `ApplicationDataDirectory`), so
    `build/native/UserData` and its memory card are never touched. `tools/cli-check.mjs` has five `--mods-check`
    cases.

### 17.6 Phase 2 as built

Phase 2 was built on branch `feature/mod-system` in the steps of `docs/mod-system-phase2.md` (2026-12-31; plan
`3593e11`, composed `oga2.apf` and range-mapped DVD entries `bd6f7d6`, composed AFS `32b2168`, pack entry edits
`0caa01b`, `.nxd` slots `e756203`, table schemas and patches `4c36b30` + `0a1ec79`, hidden menu entries `30e9d24`;
each step's "As built" note there). Where the result differs from sections 6, 7, 12.1 and Appendix A.3 above, this
list wins (decisions E1-E7 of the phase-2 plan, then what the steps added). As in phase 1, nothing runs mod code yet.

1. **What phase 2 adds.** The runtime serves composed `oga2.apf`, `oga_bgm.afs`, `eventeng.afs` and `.nxd` banks, and
   rebuilds packs from `pack.toml` edits. It edits four `main.dol` tables in guest RAM from `patches/*.patch.toml`, and
   hides menu entries of `menu.top` and `menu.grand_battle` from `content/remove.toml`. The game reads its own formats
   with its own code throughout (6.2).
2. **Composed files are range maps** (E1, `mods/composed_file.h`). A `ComposedFile` is a list of ranges, each from the
   vanilla file, a mod file, a cache file or memory (used when the cache cannot be written). A gap between ranges reads
   as zeros, which is how a bank slot is padded. `dvd.cpp` keeps a `composed` pointer per entry, carried through
   `BuildAndPublishRuntimeFst` by path. A read segment of such an entry is served by the range map, and its size and
   disc slot come from the composed length: the composed `oga2.apf` no longer fits its disc slot and moves past the disc
   end. The first read that starts in a mod range logs `[mods] oga2.apf:/<path> from <id>` (the lower-case path the
   game looks up), `[mods] oga_bgm.afs:#<index> <name> (stream 0x....) from <id>` or
   `[mods] oga2.apf:/<bank>#<slot> from <id>`. Without a mod folder for an archive nothing is composed, the vanilla file
   is served as before, and the read path tests one null pointer per segment.
3. **Mod paths** (E2). D6 of phase 1 (archive folders skipped, 17.5 item 17) is lifted for these kinds.
   `PlanFileLayers` lists `files/<name>.apf/` and `files/<name>.afs/` folders in `archiveFolders` for the composers
   instead of serving them as files, and `ComposeModArchives` (`DVDInit`) picks the composer by extension:

   | Path in the mod | Effect |
   |---|---|
   | `files/oga2.apf/<path>` | replaces that entry (matched without case), or adds a file node with its directories |
   | `files/<name>.afs/<index>.<ext>` | replaces entry `<index>` (decimal, up to nine digits, e.g. `0189.adx`) |
   | `files/<name>.afs/@<name>` | replaces the entry of that name in the name table (case folded) |
   | `files/<name>.afs/<other>` | appends an entry |
   | `files/oga2.apf/<bank>/<slot>.pac` | replaces slot `<slot>` (decimal, up to nine digits); slot = the current count appends |
   | `files/oga2.apf/<bank>/+<name>.pac` | appends at the next free slot |
   | `packs/oga2.apf/<pack path>/pack.toml` | edits the entries of a pack (item 9) |
   | `packs/oga2.apf/<bank>/<slot>/pack.toml` | edits the entries of a bank slot (item 10) |

   `<bank>` is the path of one of the five banks, e.g. `buff/eventface.nxd`. Other `packs/<x>/` folders are a
   warning. A whole archive as a plain file (`files/oga2.apf`) is still a whole replacement. `ComposeModArchives`
   composes over the archive the layer serves: the disc's, or a mod's whole file, and a folder of a mod earlier than
   that whole file is not applied (warning).
4. **`oga2.apf`** (`mods/fsm_writer.h`, `mods/archive_compose.h`). `fsm_writer` reads the header and node table
   (methods 0 and 3), builds the tree from the table order (a directory owns the nodes up to its next sibling) and
   writes a stored table and head in the header's byte order, with u16 or u32 name offsets and key words.
   `GameWalk` / `GameFind` port the walk `802520C0` and the lookup `80252DD4`; node starts are computed in table order,
   since the walk visits later siblings first. The written table is read back with both ports before it is served. A
   file where the archive has a folder, or a folder where it has a file, is skipped with a warning. The report's
   "Archive entries" section lists archive, path, mod and what each entry replaces.
5. **Limits and refusals** (E5, design 6.2). A limit that is passed refuses the whole composition of that archive with
   a report error, and the archive is served as it is; the mod-RAM fallback of 6.2 is not built (phase 3, with mod RAM;
   phase 3 dropped it, 17.7 item 1).
   - `oga2.apf`: a path over 63 characters or outside printable ASCII, two files of one mod naming one entry, a file of
     4 GiB, a composed archive of 2 GiB, more than 3,762 files (1,362 + 2,400, a margin of 81 below the replay's
     2,481), a walk deeper than 300.
   - AFS: more than 0x2000 entries, an entry of 0x10000 sectors or more (0x7FFF800 bytes is the largest), a composed
     file of 2 GiB or more, an appended name over 31 characters or outside printable ASCII, two files of one mod naming
     one entry. The written header is read back with the CRI ports. A base whose stored offsets break the CRI rule (only
     a mod's whole file can) is a warning, and its entries are taken at their stored offsets.
   - Banks and packs refuse per bank, file or row, not the whole archive (items 9 and 10).
   - `--mods-check` starts no DVD layer, so it composes nothing and does not see these errors.
6. **AFS** (`mods/afs_writer.h`). `afs::ReadArchive` reads the header and name table; `afs::Place` and
   `afs::WriteHeader` lay entries out back to back (entry 0 at the archive's first offset, or later when the header
   passes it; the name table after the last entry; the file end on a sector). `afs::CriLoad` / `afs::CriFind` port
   `adxf_GetPtStat` `802AA258` and `adxf_GetFnameRangeEx` `802A883C`. With no change both disc headers rebuild byte for
   byte (`oga_bgm.afs` 0x2000 bytes, `eventeng.afs` 0x3000). `ComposeAfs` takes one folder level. Per mod in load
   order, `<index>` and `@<name>` files replace an entry as the earlier mods left it, so a later mod can replace an
   earlier mod's appended entry; then the other files are appended in file-name order. A replaced entry keeps its name
   record, and an appended one gets its file name (date and the last u32 zero). An appended name that an entry already
   has is a warning, and the file is still appended. Subfolders, an index past the count and an unknown name are
   warnings. Ranges: the header from the cache, each run of untouched entries as one vanilla range, each mod file, and
   the name table after the header in the same cache file. The report's second "Archive entries" table lists archive,
   index, stream id (`0x8000 + index` for `oga_bgm.afs`, `0xA000 + index` for `eventeng.afs`), entry name, mod and
   what it replaces. Stable ids for appended sounds are the sound registry's job in phase 3 (cues, 17.7 item 20).
7. **The cache** (E4, `mods/cache_file.h`). The key stays the set hash of 17.5 item 12; no content hashes. Each
   generated file has a stamp beside it: two comment lines, the writer version, the base file's size and last-write
   time, and the size and FNV-1a 64 of the bytes. The files are `Cache/mods/<set-hash>/oga2.apf.head`,
   `<name>.afs.head` (header, then name table), `packs/<pack path>` and `packs/<bank>/<slot>.pac`, each with its
   `.stamp`. The bytes are rebuilt in memory at every start; `StoreStamped` reuses the file when stamp and bytes match,
   and otherwise writes both again, the stamp last, so a file without its stamp is stale. When the cache cannot be
   written the range comes from memory.
8. **Pack rebuilds** (`mods/pack_edit.h`). A pack is the header, the nodes in table order and each file's packed bytes.
   Every pack on the disc lists its files first and then the developer's directory nodes, all with next index 0, so
   `fsm_writer`'s `BuildTree` does not apply to packs: `WriteNodeList` writes a node list in its own order. The rebuilt
   pack keeps the header fields (byte order, byte 1, align, index width, key words) and the directory nodes, writes a
   stored node table, and lays the entries out one after the other on the pack's align in table order. An unchanged
   entry keeps its chunk byte for byte (method, chunk byte order, the packing tool's garbage); a replaced, patched or
   added entry is a stored (method 0) chunk in the byte order of the chunk it replaces, with key word 0 = 0x6E `n`.
   Added entries go after the last file, before the directories, so no index moves. Method 7 chunks are read with the
   runtime's own inflate (`DecodeMethod7`: zlib header, stored / fixed / dynamic blocks, adler-32 and unpacked size
   checked), because the runtime links no zlib of its own.
9. **`pack.toml` rows** (`ParsePackToml`). `[[entry]]` has `name` (matched without case) or `index` (the place among
   the file nodes, in the order of the pack reader `802527C0`), `op` (`add`, `replace`, `remove`, `patch`), `type`,
   `keys` (key words 1-4), `file` and `patch = [{offset, u8 | u16 | u32 | bytes}]`. Beyond the plan, `bytes` is a hex
   string or an array, and `repeat` repeats any value. `add` needs `type` or `keys`, and entry names have at most 31
   characters (the 32-byte name of the entry record). A row with a problem is an error and skipped; the others apply.
   Merging (E3, `BuildPack`): a mod's names and indexes name the pack as the earlier mods left it, so its own removes do
   not shift its indexes. Byte ranges are kept per entry across mods; a patch overlapping another mod's range refuses
   the later row with an error naming both mods. A replace or remove of an entry another mod patched drops that patch
   (warning). Each edited pack starts from the pack as the `files/` layers left it, the archive's or the whole file of
   the last mod that replaced it; a `pack.toml` of a mod earlier than that mod is not applied (warning), and the rows of
   that mod or a later one say "over the whole pack of mod '...'". The rebuilt pack is a replaced `oga2.apf` entry,
   owned by the last mod whose rows applied, logged as `[dvd] oga2.apf: pack /<pack> rebuilt from the pack.toml of
   <ids>: <n> entry operation(s), <size> bytes (was <size>), <cache state>`. The report's "Pack edits" section lists
   archive, pack, entry, index, op, mod and detail.
10. **`.nxd` slots** (`mods/bank_compose.h`). `kBanks` holds the five banks of the vault's references/fsm "Bank files
    (.nxd)" (path, slot size, slot count). The bank a composition starts from must agree: the archive's entry must be
    slot size x slot count, and a mod's whole `.nxd` a multiple of the slot size (its count may differ); otherwise that
    bank's slot edits are an error and not applied, and the rest of `oga2.apf` still composes. Per mod in load order the
    indexed files go first in index order (so `133.pac`, `134.pac` append in a row), then the `+` files by name; a later
    mod can replace an earlier mod's appended slot. Rules beyond the plan:
    - a slot past the count is a warning and skipped (no sparse append: a gap slot of zeros has no pack header);
    - two files of one mod naming one slot (`8.pac`, `008.pac`): the first by file name is taken, the other is an error;
    - a slot file must be non-empty, at most the slot size, and an FSM_v1.2 header whose node table lies inside the
      file, else it is an error and skipped;
    - slot file names are not archive paths, so the 63-character and ASCII checks do not apply;
    - warnings: a subfolder in a bank folder, a folder over a `.nxd` that is not one of the five, a `pack.toml` at a
      bank's own folder, a slot folder whose name is not decimal.

    A slot `pack.toml` runs `BuildPack` (item 9) on the slot as the `files/` layers left it (the archive's whole slot,
    or the mod's slot file); one of a mod earlier than the mod that replaced that slot or the whole bank is not applied
    (warning), and a rebuilt pack larger than the slot is an error. Its rows name the pack `/<bank>#<slot>`.
    `ComposeBank` returns the bank as parts: each run of untouched slots is one range of the base, each mod slot file a
    range of its own length, each rebuilt slot a cache or memory range, and the rest of a slot a zero gap. The bank's
    node moves past the vanilla data like any replaced entry, with size slots x slot size. `dvd.cpp` logs `[dvd]
    oga2.apf: bank /<bank> slots from <ids>: <n> replaced, <n> appended, <n> rebuilt; <slots> slots of 0x<size> (was
    <n>), <bytes> bytes`. The report's third "Archive entries" table lists archive, bank, slot, file, mod and what it
    replaces.
11. **Schema format** (E6, `mods/tables.h`, `runtime/src/mods/schemas/*.toml`). Configure reads each schema file with
    `file(READ ... HEX)` and writes `<build>/mods_generated/embedded_schemas.cpp` with `file(CONFIGURE)`
    (`runtime/cmake/EmbeddedSchemas.cmake`), rewritten only when its text changes; each file is a configure dependency.
    No `#embed`. A file holds `[[schema]]` rows and `[namespace.<name>]` tables. A schema has `name`, `page` (the vault
    page), `description`, `location`, `row_size`, `rows`, an optional `key` and `columns`. `location = { address }` is
    guest RAM; `{ pack, entry }` parses, and a patch on such a schema is refused ("tables in pack entries are not
    supported yet"). `key = { namespace = "<ns>" }` makes the row index the id; `key = { column = "<name>" }` names the
    row whose column holds the key, resolved in guest RAM when the patches apply (no shipped schema uses it). Columns
    have `name`, `type` (u8, u16, u32, s8, s16, s32, f32, big-endian), `offset`, and optional `shift` / `width` (a bit
    field), `id` (namespace of an id column), `range` (inclusive) and `hex`. Beyond the plan: bit fields, shared
    namespace tables and `hex`. A problem in an embedded file is a report error of the whole set, and that schema is
    left out.
12. **The four schemas**, each checked against `main.dol` (the table bytes, and the instructions that form its base and
    index):
    - `stage.music` (`stage.toml`): 0x802EE1B0, 2 x 34, key `stage`, `track` u16, id `bgm`, range 0x8000-0x9FFF;
    - `arena.ladder` (`arena.toml`): 0x802EFCC0, 10 x 100, row 0 = rank 1, twelve columns with bit fields for
      character / costume (byte 0) and card class / special type (byte 9);
    - `character.start_stats` (`character.toml`): 0x802F0214, 7 x 24, key `character`, level and six stats;
    - `character.start_exp` (`character.toml`): 0x802F02BC, 4 x 24, key `character`, `exp` u32.

    The namespaces (`ids.toml`) are `stage` (the 42 codes of 0x802EF790), `character` (the 24 codes of 0x802EF490) and
    `bgm` (the 85 Music-menu tracks of 0x8031A9B8, named after their `oga_bgm.afs` entries; other tracks are given by
    number). A key past a table's rows is an error: `db0` is id 34, and `stage.music` has 34 rows.
13. **Patch files.** `<mod>/patches/*.patch.toml` are read in file-name order; other files and folders in `patches/` are
    warnings. A `[[table]]` row has `schema`, `row` or `key`, and `set`. A value is a number or `"vanilla:<name>"` for
    an id column (f32 takes floats); another prefix is an error that says registry ids come in phase 4. A row is skipped
    for an unknown schema, a schema in a pack entry, both or neither of row and key, a row or key out of the table, an
    unknown key word or a missing `set`; a cell for an unknown column, a wrong type or a value outside the type's, the
    field's or the column's range. Each is a report error, and the rest applies.
14. **Merging** is per cell (schema, row, column) in load order, then file order, then row order; a row given by key
    and one given by index name the same cell. The report's "Table patches" section has one row per value set (schema,
    row with its key, column, value, mod, and what it replaces: the game's value once the patches have applied, or the
    earlier mod). One mod setting a cell twice: its later row wins and names the mod itself. Overrides are rows, not
    warnings.
15. **The apply moment.** No scene-group event fires before the game reads its tables (`scene.result` and
    `scene.change` fire when the first scene ends), so the patches apply at the end of the DOL load. `mods::Boot`
    parses and merges every mod's patches without guest RAM, so `--mods-check` reports the planned values and their
    errors. `SystemBridge::Initialize` calls `mods::ApplyTablePatches()` right after `InitializeDataSections` copies the
    DOL's sections into guest RAM, before the static constructors (the game's own `__init_cpp`) and before any guest
    code. It merges again with guest RAM, writes each cell (a bit field read-modify-write), reads every cell back for a
    line `[mods] table stage.music row 0 track = 0x80BF (table-music)`, logs `[mods] tables: <n> cell(s) of <m>
    schema(s) written after the DOL load` and rewrites the report with the game's values. With no patches it writes
    nothing. Tables the translator relocates (8.3) come in phase 4, pack-internal tables with their systems in phases 7
    and 8.
16. **Menu list points** (E7, `mods/points/menu.{h,cpp}`). No state of the game hides an entry: state 0 only makes the
    cursor step over a slot. Both menus copy the record's {id, state} pairs into work items once per build, so the list
    points permute that copy and never the record (record +0x15D8 is part of the save): shown entries first in list
    order, hidden ones last with state 0, every id once, the counts stay 5 / 6. Sprite flag 0x2000000 goes on the label
    model of each hidden slot and off the others; the remaining entries close up into the top slots. Seven `wrap` rows
    in `projects/opga/sites.toml` (`provider = "hub"`, `users = ["runtime:hidden-content"]`; check-sites 279 -> 286):
    - `menu.top`: after `KSTopMenu::SetupMainMenuItems` `801CCD48` (the only reader of record +0x15D8, called by
      `Create` `801CF608` and `RefreshAfterCardLoad` `801CEBD0`; permutation, flags, `ListRefreshItemTextures`
      `801C3178` for a loaded slot whose id changed); after `StateBuildMainMenu` `801D37B4` (help words = id + 1,
      `HelpSetText` `801C4C90` when one changed); before `StateSlideInMainMenu` `801D38F8` (work +0x20, "select slot
      1", cleared when slot 1 does not hold id 1).
    - `menu.grand_battle`: after `KSBattleMenu::Init` `801B04B4` and `RefreshGameStates` `801B0234` (permutation, flags,
      `KSSprite::SetNodeTexture` `801C515C` after a refresh that changed a loaded slot's id); after
      `KSBattleMenu::Resume` `801B03BC`, a site beyond the research (Resume runs `SetupSprites` again, which resets the
      label flags, so the flag goes back on every slot of state 0); after `ShowHelpText` `801B171C` (help entries 0-5
      get word 0 = id + 1, and `ScrollTelop::SetText` `8019A670` runs again).
17. **List entries** (`mods/menu_entries.h`) are the game's ids with stable names: `top.grand_adventure` 0,
    `top.grand_battle` 1, `top.treasure` 2, `top.card_collection` 3, `top.options` 4; `grand_battle.versus` 0, `.arena`
    1, `.tournament` 2, `.training` 3, `.records` 4, `.special_game` 5. A subscriber hides an entry by removing it and
    may move the others. An added id is ignored with a hub note (new entries need the mod screens of 12.1 item 2), a
    result with nothing shown keeps the game's list (note), and so does a work whose slots do not hold each id once (a
    save edited by hand). The adapters log `[mods] menu.top: 4 of 5 entries shown (hidden: top.card_collection)` when
    they change a list.
18. **`content/remove.toml`** (`mods/content_remove.h`, `hidden_content.cpp`): `menu_entries = [...]`. An unknown id is
    a report error and skipped; a value that is not a string, a `menu_entries` that is not a list or a file that does
    not parse is an error; `characters`, `stages`, `adventure_events` (later phases) and unknown keys are warnings. Boot
    reads the file of every mod that is on, before the hub freezes, and merges them as a union (each entry with the mods
    that hide it, in load order). A union that hides every entry of a list is refused with an error naming the list and
    the mods, and that list stays the game's. With something hidden, the runtime-tier owner `runtime:hidden-content`
    subscribes to the two list points; with nothing hidden no adapter is linked and the game's code runs as before. The
    report's "Hidden content" section has one row per entry (list, entry, mods), and the stderr summary a line
    `[mods] hidden content: ...`.
19. **The report** gains "Archive entries" (three tables: `oga2.apf` paths, AFS entries, bank slots; `ArchiveEntry` has
    `index`, `streamId`, `slot` and `file`), "Pack edits", "Table patches" and "Hidden content". A `--mods-check` report
    has "Table patches" (planned values) and "Hidden content", but no archive entries or pack edits (no DVD layer).
20. **Test-only environment variables** (none is a user setting):
    - `OPGA_TEST_DISC_APF`, `OPGA_TEST_DISC_FILES`: the extracted disc's `oga2.apf` and `files/` folder for the unit
      tests, read from the environment, with the workspace's `data/extract` paths compiled in as defaults
      (`runtime/cmake/PlatformTests.cmake`) by the fsm_writer, afs_writer, pack_edit and bank_compose tests; a test that needs
      the disc is skipped without it. `opga_tables_tests` takes `OPGA_TEST_DISC_DOL` (`main.dol`) and
      `OPGA_TEST_DISC_FILES` only as compile definitions; it reads no environment variable.
    - `OPGA_TEST_TABLE_PROBE=<schema>[:<row>][,...]`: logs `[mods] table probe (<moment>) <schema> row <r> <column> =
      <value>` from guest RAM after the DOL load (mods on or off) and at the first GXCopyDisp ("first frame").
    - `OPGA_TEST_MENU_PROBE=1`: adds the runtime-tier `menu.update` subscriber `runtime:menu-probe`, which logs slot,
      id, state, help word and the record's +0x15D8 / +0x1600 bytes each time the cursor of either list stands on
      another slot (one frame late, since it fires before `ListHandleInput` `801C320C`).
    - `OPGA_MODS_CHECK_ONLY=<case>`: `tools/mods-check.mjs` runs only that game case.
21. **Not built, still design.** The path lookup hook of 6.3 (no phase 2 edit needed it), the mod-RAM mount past the
    archive limits (6.2, phase 3; dropped there, 17.7 item 1), stable sound ids for appended AFS entries (phase 3; the
    cues of 17.7 item 20), registry ids and relocated
    tables (phase 4), schemas in pack entries (phases 7 and 8), the other lists of 12.1 and the other keys of
    `remove.toml`. Not covered by a game run: a battle playing a patched `stage.music` track (the probes prove the value
    in guest RAM, and the translated reader reads guest RAM), the way back to the menus after a battle or a special
    game, Options' card load (`RefreshAfterCardLoad`), hiding Grand Battle itself (unit test only) and the Grand Battle
    texture refresh.
22. **Checks.** `tools/mods-check.mjs` adds the headless cases `tables` and `hidden` and the game cases `archive`,
    `archive-many` (+2,000 files, 3,362 in all, reaches the title), `afs`, `pack`, `bank`, `table` and `hidden`
    (fixtures and expectations in `runtime/tests/mods/README.md`); `runGame` takes a `killMs` and a `pad` script. New
    ctest programs: `opga_fsm_writer_tests`, `opga_afs_writer_tests`, `opga_pack_edit_tests`, `opga_bank_compose_tests`,
    `opga_tables_tests` and `opga_content_remove_tests`, plus the menu adapters in `opga_mod_points_tests` and the apply
    call in `opga_system_bridge_tests`. Checked at step 6 (P124): check-sites 286/286, m1-gate FINISHED, ctest 305
    passed plus the 14 aurora `NOT_BUILT`, mods-check all 27/27, credits 25/25, cli-check 8/8, controls 3837/3885 (the
    same 48 prompt lines), m3-gate and m10-gate FINISHED.

### 17.7 Phase 3 as built

Phase 3 was built on branch `feature/mod-system` in the steps of `docs/mod-system-phase3.md` (2026-12-31 to 2027-01-01;
plan `af78e01`, mod RAM and the runtime arena `8ef3cf7`, the thunk pool `e684630`, Luau vendored `6b2396e` and the
script host `08b65fb`, the script API core `6706b37`, options `63a513a`, menu lists for scripts `3cdbeee`, battle, AI
and stage-music points `fa636e8` + `8dd206d`, the text service and a pause item `d0de927`, the sound service and the
MusyX pop fix `4c5f950`; step 3 was dropped; each step's "As built" note there). Where the result differs from sections
9, 10, 11, 12.1 and Appendix A above, this list wins (decisions F1-F15 of the phase-3 plan, then what the steps added).
Mod code now runs: a user mod's Luau scripts subscribe to the hook points bound for scripts.

1. **No memory fitting on PC** (F15, user decision 2026-12-31). Mod RAM exists only because translated code reaches
   guest addresses by itself; it is one plain region with a simple arena. Dropped with step 3: the mod heap (slot 14),
   the slot-15 retry of `heap.alloc_failed`, the soft-reset rebuild `heap.mod_heap_reset` and every headroom or budget
   measurement (11.3); F13 (the slot-14 retry in `heap_watch.cpp`) went with them. Dropped from step 2: the `oga2.apf`
   mount fallback in mod RAM (6.2, `vfs.mount`), so the 3,762-file limit stays a refusal (17.6 item 5). Should a mod set
   need more, the mount's alloc / free hook words `0x80356708` / `0x8035670C` can then point at two thunks on the arena.
   If mod RAM ever runs out, the fix is a wider window (40 MiB, 11.3), not a smaller mod.
2. **Mod RAM** (F1, step 1; `guest_abi/memory.h`, `memory.cpp`, `mods/mod_ram.h`). 8 MiB at `0x81800000`, physical
   `0x01800000`, uncached `0xC1800000`. `GameCubeDefaults` has seven regions (`MEM1_PHYS`, `MODRAM_PHYS`, `MEM1`,
   `MODRAM`, `MEM1_UNCACHED`, `MODRAM_UNCACHED`, `LOCKED_CACHE`); `ClassifyBacking` puts the six RAM windows on the MEM1
   store, which `guest_flat_memory.cpp` sizes from the highest region end (32 MiB). Layout: the runtime arena
   `0x81800000`-`0x81FFBFFF` (0x7FC000 bytes; the plan's arena end `0x81BFFFFF` and the mod heap above it went with F15)
   and the thunk pool `0x81FFC000`-`0x81FFFFFF`, 4,096 `trap` words `0x7FE00008` that `modram::InitializeGuest` writes
   and reads back right after `Memory::Init`. Beyond the plan: `TryResolveRegion` runs on into the next region when it
   starts where the last one ended, so the checked path, like the fast path, takes one host range across `0x81800000`.
   Widened to 32 MiB: `CanonicalizeGxMainRamAddress` and the GX write-generation map, the aurora alias,
   `MixResolveRange` (`g_mixRamSize`), `heap_watch.cpp` `InRam`, the `milestones.cpp` bound and the crash dump's
   hexdump; `tables.cpp` keeps MEM1 only (a schema names a game table). `guest_flat_memory_macos.cpp` needed no change;
   its run (R6f) stays blocked.
3. **The arena** (`mods::modram`): first fit, the books on the host (no guest headers), alignment 32 by default (a power
   of two, at least 4), an owner per block; `Allocate`, `AllocateQuiet` (no log line), `Free`, `Blocks`, `UseByOwner`,
   `Failures`. A request that does not fit returns 0 and is a report error; there is no budget or headroom check. The
   bundled mods' blocks left ArenaLo, which is the vanilla `0x8040E4A0` again: `adventure-autosave` at `0x81800000`
   (+0x1000, taken whenever the mod is on, whatever its option says) and `cheats-menu` at `0x81801000` (+0x10000, since
   step 9 +0x100). The report's "Mod RAM" section lists the blocks, the use per owner and the thunks;
   `mods::RecordModRam()` rewrites it for owners that allocate after the boot.
4. **Thunks** (F2, step 2; `mods/thunks.h`). `projects/opga/sites.toml` has one `[thunks] base = 0x81FFC000, count =
   4096` table; `kind = "thunk"` rows stay refused, now because pool addresses are not function starts (replacing the
   reason of 17.4 item 5). check-sites compares the table with `mods/thunks.h` and `mods/mod_ram.h` (inside mod RAM,
   above the arena, no `[[site]]` row in the pool) and reports `"thunks": 4096`. Codegen is unchanged: `thunks::Freeze`
   runs from `mods::Boot` right after `Sites::Freeze` (not inside it) and before `TranslatedFunctionRegistry::Finalize`,
   registering 4,096 natives `thunk#<i>` (`Entry<I>`, the f14-f31 guard) that `FindRawByAddressPtr` finds. API:
   `Allocate(owner, name, handler, thread)` (the lowest free thunk, or 0), `AllocateQuiet`, `Release`, `Typed(callable)`
   (integers, enums and guest pointers from r3.., floats from f1.., the result to r3 or f1), `AddressOf`, `IndexOf`,
   `IsThunk`, `InPool`. Beyond the plan, thunks can be taken before and after the freeze (the entries are registered
   once; a holder fills an atomic slot, and a released holder is kept until exit). A call to a thunk nobody holds is a
   fatal report naming the index, the address, LR and the last holder. Each thunk declares the thread the game calls it
   on (9.7). Phase 3 has no user of the pool besides the test switch `OPGA_TEST_THUNKS`.
5. **Luau** (F3, step 4). Luau 0.751 (commit `658989e5a686c2983fc47bbf28c20a4733aef232`, MIT) in
   `runtime/third_party/luau`, the 127 upstream files byte-identical to the tag, recorded in `UPSTREAM.txt` and
   `THIRD-PARTY-NOTICES.md` (with the Lua 5.1 licence). Built: `Common`, `Ast`, `Bytecode` (beyond F3: the compiler's
   `BytecodeBuilder` moved there upstream), `Compiler` and `VM`, as the static library `opga_luau` from
   `runtime/cmake/Luau.cmake` (no unity build, `-w`, none of the runtime's `-ffast-math`). No CLI, tests or `CodeGen`:
   interpreter only (decision 6). It is compiled from source in every configuration, not carried by the native prebuilt
   package; the third-party source fingerprint already covers it.
6. **VMs and the sandbox** (10.2, 16; `mods/script_host.h`). One `lua_State` per user mod that is on and has `[scripts]
   entry`, loaded in load order in `mods::Boot` after the Hub owners and before `HookHub::Freeze` (F7). Opened: base,
   coroutine, table, string, math, utf8, bit32; `os` holds `clock` only and `debug` `traceback` only; `io`,
   `loadstring`, `getfenv`, `setfenv`, `buffer` and `vector` are absent. Every module is compiled from source, so no
   bytecode a mod ships is loaded. `luaL_sandbox` seals the globals, libraries, string metatable and `opga`; each module
   runs in its own environment. `require` reads a snapshot of `scripts/` taken once: `./` and `../` names are relative
   to the requiring module, others to `scripts/`; names that leave the folder, backslashes, drives, absolute paths and
   `@aliases` are refused, links out of the folder skipped, cycles errors, names case-sensitive. A guest-reading call at
   top level raises "<api> is not available while loading". Memory has no cap; the report shows each VM's bytes. No
   developer reload (F9). `print` writes `[mod:<id>] <text>`.
7. **Budget** (F4): `lua_callbacks()->interrupt` measures time: the entry chunk 2,000 ms, one call 100 ms, all calls of
   one frame 250 ms (new; active from the first frame point). Past a limit it raises at every later safepoint, so a
   `pcall` in the script cannot swallow it. There is no developer mode, so calls over 2 ms are counted per handler (the
   report's Calls table) and the first is logged.
8. **Errors** (F5): every entry into a VM is `lua_pcall` with a traceback inside a C++ `try`. The first error or budget
   stop stops the VM, and its handlers pass through (a filter keeps its input, a veto allows, a provider runs
   `vanilla()`, a list is not edited, phased halves do nothing). The log gets `[scripts] <id>: scripts stopped:
   <message>` and the traceback, the report an error and the Scripts rows, the Mods page row "scripts stopped:
   <message>"; the mod's files, tables and textures stay. No toast (decision 5; 10.2). `--mods-check` exits 1 when
   scripts of an enabled mod stopped.
9. **Capabilities** (F8): `[scripts] entry` without `capabilities.scripts = true`, or an entry that is not a `.luau` /
   `.lua` path inside `scripts/`, is a load error (`mods::Resolve`). `opga.mem` needs `memory_raw`. `save`,
   `input_host`, `settings_write` and `card_errors` parse but have no API yet (`opga.api.has` is false). Beyond the
   plan, the Mods page lists each user mod's declared capabilities under its row (16).
10. **The binding layer** (F6; `mods/script_bindings.h`, no Luau in it). A point is visible to scripts only when its
    group registers a `Binding`: `Event`, `Filter`, `Phased`, `Veto`, `Provider` or `List` (with an adder, or a refusal
    text), with typed fields `ReadOnly`, `Writable` (type- and range-checked, optional `min` / `max`) and `Computed`,
    and `Record` tables of named integers. `Binding::check` (`IntegerRange`) checks a script's result, `fromString` lets
    a script return a name where an integer is expected (cue ids). A point of the job or interrupt thread cannot be
    bound. Contexts never expose a `CpuContext`. The 16 bound points: `frame`, `scene.change`, `scene.result`;
    `menu.top`, `menu.grand_battle`, `menu.top.mode`, `menu.pause`; `battle.start`, `battle.round_start`, `battle.ko`,
    `battle.end`, `battle.damage`, `battle.clock`, `battle.tick`; `ai.level`; `stage.music`.
11. **The API** (10.3 as built; `mods/script_api.h`; `opga.api.version` `"1.0"`, major 1, minor 0).
    - `opga.log.info / warn / error / debug`: `[mod:<id>] ...` lines, at most 60 a second per mod (the rest counted in
      one line); `debug` only with `OPGA_SCRIPTS_DEBUG=1`.
    - `opga.api.has(name)`: true for bound points and built services (`log`, `api`, `hook`, `options`, `actions`,
      `actions.ping`, `text`, `text.get`, `text.label`, the sound calls; `mem` only with `memory_raw`).
    - `opga.hook.event / filter / veto / provide / list`: only while the entry chunk runs; `{ priority = n }` for
      filters, `{ override = true }` for providers, `{ before = f, after = g }` for phased filters. A bad subscription
      (unbound point, wrong kind, a second provider, a key of the wrong type, after load) is the script's error at load.
      Each subscription is a report row. The context is a userdata proxy valid during the call only.
    - `opga.options.get(key)`; `opga.mem.read8/16/32`, `write8/16/32` (mapped ranges of MEM1, mod RAM, their aliases and
      the locked cache; unsigned reads, writes from -2^(n-1) to 2^n - 1); `opga.actions.ping(tag)`; `opga.text.get /
      label / language` (item 19); `opga.sound.play / cue` (item 20).
    - Not yet: the other namespaces of 10.3 (`registry`, `battle`, `fighter`, `ai`, `stage`, `menu`, `input`, `card`,
      `record`, `status`, `item`, `settings`, `ui`, `scene`, `adventure`, `save`).
12. **The frame point and actions** (A.1, 10.4). `frame` is a wrap of `Main::UpdateSoundListener` `8007F4BC`, not begin
    frame `8025A544`: one caller (`8007F368` in `Main::RunGameLoop` `8007F1C0`), once per loop pass also on passes
    without draws, never in the disc-error loop `80081188`. The adapter counts frames from 1, fires `frame` and runs the
    game's code. When a VM runs, the runtime owner `runtime:scripts` subscribes first: it resets the per-frame budget
    and runs the actions queued since the last frame point in order (`api::QueueAction`, `false` with a reason when the
    game's state refuses); a stopped mod's actions are dropped. Without scripts the site stays on the game's code.
13. **`scene.change`** gets its `to` from a second new wrap, `PrjRoot::StartNextScene` `80071DCC`: in the menu branch
    the router `8006D934` starts the next scene itself and clears the ring slot, so reading the ring after the router
    saw an empty slot. `from` is the previous change's `to` (nil at the first). Fields: `scene.change` `from`, `to`,
    `branch`, `result`, `data`; `scene.result` `from`, `branch`, `result` (writable), `data`; `frame` `number`.
14. **The game fiber and the host stack** (9.7). Every call into a VM first checks that it runs on the host thread that
    booted the mods, on the default guest thread; a call off it is a fatal report (a runtime bug, not the script's).
    `api::StackHeadroom` stops the mod's scripts when a call would have less than 256 KiB (`kStackReserve`) of host
    stack left (Windows `VirtualQuery`, Linux `pthread_getattr_np`, macOS `pthread_get_stackaddr_np`; off Windows a
    libco fiber's stack is not measured). Measured: 688 bytes per nested Luau C call; the game's first calls had
    1019-1021 KiB left.
15. **Options** (11.4, F10; step 6, with `opga.options.get` moved to step 5; `mods/options.h`). `options.toml`
    `[[option]]` rows: `key` (`[A-Za-z0-9_-]`, at most 64), `type` bool / int (`min` and `max` required, `step`, 1 by
    default) / choice (`choices`, `{ value, label }` or plain strings, values unique) / string (`max_length` in code
    points, default 256, at most 4096), `label` (default the key), `description` (`help` accepted), `default`. A bad row
    is dropped with a warning; a stored value of the wrong type, out of range, not a choice or too long falls back to
    the default with a warning (Config.toml is not rewritten). Values live in `Config.toml` `[mods.<id>]`
    (`RuntimeConfigFile::WriteSetting`, no change needed). The Mods page draws a checkbox, a slider snapped to the step,
    a combo and a text field under each user mod that was on at the start, disabled while its checkbox is off; bool and
    choice write at once, the slider and the text field at the end of the edit; options apply at once, without "Restart
    to apply changes". `LoadOptions` runs before the scripts, so a top-level `opga.options.get` works; there is no
    `options.changed` event. The report's "Options" section shows the values of the start.
16. **Menu lists for scripts** (F14, A.3; step 7). `menu.top` and `menu.grand_battle` are bound as lists without fields:
    `list:ids()`, `contains`, `remove`, `move(id, "start" | "end" | { before = id } | { after = id })` on the phase 2
    ids. `list:add` returns false and logs "adding entries comes with mod screens; scripts may remove and move the
    game's entries" without stopping the script. `menu.top.mode` is an event with a read-only `mode` for scripts (the
    C++ point stays a filter; a script sees the mode after every bundled filter). The chain order is
    `runtime:hidden-content` (`content/remove.toml`), the bundled mods, then the scripts in load order, so a script
    cannot bring back an entry `remove.toml` hid. A list left with nothing to show keeps the game's list, now with a
    report warning naming the subscribers (`menu::SetWarningSink` -> `mods::RecordRuntimeLine`). No site row changed.
17. **`menu.pause` is the one list scripts may add to** (F14; step 9). `list:add(id, { label = picture or text,
    on_select = fn }, anchor)`; field `mode` (battle parameter block +4). The item is the game's type 9, which the
    dispatch `8015FBA8` has no case for; the draw table's entry 9, the halfword `0x803118CA` (read only by
    `PauseMenu::Draw` `801605B0`), is set to key 0x10F, whose provider gives the n-th lookup since the title 0xB:0x22
    the n-th scripted row in draw order. A on the item (`menu.pause.input`, the game's own A conditions) plays the
    confirm sound, logs `[mods] menu.pause: '<id>' selected` and calls `on_select` on the game fiber;
    `PauseTask::TakeInput()` hides the pad words from the game's update for that call, so the game does not also buzz.
    Scripts may remove and move the game's items (`item.<type>`, `cheats-menu.cheats`). Beyond the plan: slots after the
    list are written -1, an emptied list keeps the game's list with a warning, and a scripted item past the eighth row
    or without a drawable label is left out with a hub note.
18. **Battle, AI and stage music** (A.8, A.12, A.13; step 8; all after the game's code of their site).
    - `battle.start` on `Battle::Create` `800522C0` (`type`, `stage`, `adventure`, `wins_needed`, records `p1` / `p2`
      `{character, support, costume, cpu}`); `battle.round_start` on `BattleMain::Create` `800A3D00` (`round`,
      `p1_wins`, `p2_wins`; not when the task allocation failed); `battle.ko` on `BattleMain::CheckKnockout` `800A2958`
      when it returns non-zero (`round`, `winner`); `battle.end` on `Battle::SetBattleOver` `800501D4`, once per battle
      (the game's own flag guard), `reason` `main_menu` / `fighter_select` / `forfeit` (the pause menu's calls) or
      `finished`.
    - `ai.level` filters `BattleParam::GetPlayerCpuLevel` `8005A3F4`, not `8001F6B4` / `80035F48` (they return nothing):
      the CPU level 0-3 (the parameter word less 1), only for CPU players, every reader of the word sees it.
    - `stage.music`: `Battle::StartStageBgm` `8004E428` sets a scope flag, and `BattleSound::PlayStream` `800A7364`'s r4
      (the track) is filtered only inside it; battle work +0x490 keeps the game's track. A result is an `oga_bgm.afs`
      stream id 0x8000-0x9FFF or, since step 10, a music cue id.
    - Script bindings also for `battle.damage` (phased; `player`, `max_hp`, `hp_taken`, writable `amount`
      -32768..32767), `battle.clock` (phased; writable `clock`, written back only when changed; since step 9 the after
      half reads the clock the game's step left) and `battle.tick` (`remaining`, `elapsed`). `battle.hit_result` stays
      unbound.
    - The eighth new wrap row is `DebugStub::CpuAILog` `8007763C`, whose retail body only returns: `hle/opga/ai_log.cpp`
      (runtime tier, owner `runtime:ai-log`) prints the game's `[AI] P<n> cpu level <l>` lines with `OPGA_TRACE_AI=1`.
    - The battle route (decision 1): `tools/m9-check.mjs`' Versus route works on a fresh test card once `quick-start` is
      off (`[mods] disabled = ["quick-start"]`); the fight starts at 123 s.
19. **The text service** (11.1, F11; step 9; `mods/text_service.h`). Strings: `lang/<code>.toml` of every folder mod
    that is on, read before the scripts (flat keys or tables joined with `.`), looked up in the current language
    (`"en"`), then English. Pictures: the cheats menu's label builder moved unchanged into `text::font`; the letters are
    those of the 28 menu-font words of group 0xB plus the drawn `w`, `K`, `B`, `:`
    (`':ABCDEFGHIJKMNOPRSUVYabcdefghiklmnoprstuwy`), at most 48 bytes, and a missing letter is refused naming each. A
    picture is one arena block (record +0, image entry +0x18, TPL header +0x20, C4 texels +0x60; record +0xC 8, +0x10
    width, +0x12 33, +0x14 0) plus one shared palette block of `runtime:text`, rendered on first use once the font is in
    guest RAM. Keys of group 0xB (`TexMan::Get` `802CC200` has no bound check): 0x100-0x10E the cheats menu, 0x10F the
    pause rows, 0x110-0x1FF 240 service pictures, each a `menu.texture` provider of `runtime:text` (a key without a
    picture falls back to 0xB:0x22). The cheats menu uses the service (pictures 0x110-0x11A, its block 0x100 bytes;
    `hle/opga/cheats_labels.*` removed), and its labels are byte-identical to the builder of `fa636e8`
    (`opga_text_service_tests` on a synthetic font and on dumps of game runs: 12 of 12 labels with the test mod, 11 of
    11 without). Not in phase 3 (decision 2): the bundled font, the dialogue styles and free texture groups.
20. **The sound service** (11.2, F12; step 10; `mods/adx_encoder.h`, `mods/sound_service.h`).
    - Encoder: 16-bit PCM WAV (format 1 or extensible), mono or stereo, 1,000-384,000 Hz; a windowed-sinc resampler to
      48,000 Hz (Blackman, 32 taps a side); CRI ADX encoding 3, version 4, cutoff 500, in the disc's shape (copyright
      offset 0x24, the 0x8001 end frame for a clip, the v4 loop block with the loop start's frame on a sector),
      bit-exact to the game's decoder (`ADX_DecodeMono4` `802A8528`, `ADX_GetCoefficient` `802A1CB8`: 7400 / -3342 at
      48,000 Hz). No FLAC or OGG (decision 3).
    - Cues: `content/sounds/*.toml` `[[cue]]` rows: `id`, `kind` music / effect / voice, one of `file` (a WAV beside the
      `.toml`), `stream` (0x8000-0xBFFF or `vanilla:<bgm name>`) and `game_sound` (below 0x4000); `volume` 0-4; `loop`,
      `loop_start`, `loop_end`. Bad rows are report errors. Cache: `Cache/mods/<set-hash>/sounds/<mod>/<id>.adx` with a
      stamp. Music goes stereo into `oga_bgm.afs` (stream `0x8000 + index`), effects and voices mono into `eventeng.afs`
      (`0xA000 + index`), through `AfsExtraFile` (always appended, after the mod's own `files/<archive>/` files; the
      archive is composed even without a `files/` folder). Stream ids come from the composer's rows; the report gains
      "Sounds"; the mixer puts a mod stream in the category of its cue's kind.
    - `opga.sound.play(cue)` (not at top level) queues to the frame point and returns a handle whose `state` is
      `queued`, then `playing` (with `slot`, the LsStream slot 0-5), `busy` (logged) or `failed`. Music plays with
      `LsStream::Play(id, 2, -1)` `80232FC0`, everything else with `Sound::Play` `80231A20`. There is no stop.
      `opga.sound.cue(cue)` describes a cue. A cue name is the mod's own `<id>`, another mod's `<mod>:<id>` or
      `vanilla:<name>`; `stage.music` takes a music cue id. Not observed: whether CRI loops an encoded cue.
    - Not in phase 3 (decision 4): the MusyX mod bank writer, DSP-ADPCM, `sound.resident_bank` and
      `treasure.voice_group` (phase 6).
21. **The MusyX deferred pop fix** (9.6.1, `sound.pop_group`; `hle/opga/sound_pop.{h,cpp}`, runtime tier, owner
    `runtime:sound-pop`, a new wrap row `80231520`; `OPGA_HLE_SOUND_POP=0` turns it off, `OPGA_TRACE_SOUND_GROUPS=1`
    logs every call). It snapshots the deferred words and the caller's FX base, runs the game's `SoundBank::PopGroup`,
    clears the FX base (u16 `0x80369900 + 2 * ((word >> 23) & 0x1FF)` = 0xFFFF) of every drained word unless another
    pushed or deferred word has the same group, and gives the caller its base back when the caller was deferred. The
    check of 18.2 ran without mod banks: at the end of a Versus battle `PopGroup` ran 5 times, 3 of them deferred, and
    the pop of `0x170007D4` drained all three in one call; the fix cleared their bases (the game's drain would have
    cleared the caller's three times). The shared vault's fix matrix has the row.
22. **Sites and generated code.** Eleven new `wrap` rows: `8007F4BC`, `80071DCC` (step 5); `800522C0`, `800A3D00`,
    `800A2958`, `800501D4`, `8005A3F4`, `8004E428`, `800A7364`, `8007763C` (step 8); `80231520` (step 10). Each needed a
    translate rerun, and the calls to them now dispatch (as for every wrap row). check-sites 286 -> 297 rows (71 wrap)
    plus `"thunks": 4096`. Nothing under `generated/` is committed.
23. **The report** gains "Mod RAM" (with "Thunks"), "Options", "Scripts" (a row per VM, a block per stopped VM, the
    Calls table, whose times are the only part that varies between runs) and "Sounds". Lines that arrive after the boot
    rewrite it: `mods::RecordRuntimeLine`, `RecordModRam`, `RecordScripts`.
24. **Test-only and developer switches** (none is a user setting): `OPGA_TEST_MODRAM=1` (disc reads, ARQ / AR transfers,
    AI DMA blocks and CMPR / C4 / C8 textures staged through arena blocks of `runtime:modram-test`),
    `OPGA_TEST_THUNKS=1` (thunk 0 stored in the task-update hook word `0x80399570` at the first scene change),
    `OPGA_TEST_BATTLE_PROBE=1` (runtime owner `runtime:battle-probe`: damage, the four events, `ai.level`,
    `stage.music`), `OPGA_TEST_TEXT_DUMP=<file>` (the font words and every picture as written), `OPGA_TRACE_AI=1`,
    `OPGA_TRACE_SOUND_GROUPS=1`, `OPGA_SCRIPTS_DEBUG=1` (`opga.log.debug` lines). `opga_sound_service_tests` reads the
    disc through `OPGA_TEST_DISC_FILES` like the phase-2 tests. `OPGA_HLE_SOUND_POP` is the integrated fix's switch
    (9.6.1).
25. **Checks.** New ctest programs `opga_mod_ram_tests`, `opga_thunk_tests`, `opga_script_host_tests`,
    `opga_mod_options_tests`, `opga_script_api_tests`, `opga_text_service_tests` and `opga_sound_service_tests` (ctest
    305 -> 312 passed, plus the 14 aurora `NOT_BUILT`); the translator tests cover the `[thunks]` table (`dotnet test`
    847 at step 2). `tools/mods-check.mjs` adds headless cases for the script fixtures (`scripts-good`, `-syntax`,
    `-error`, `-loop`, `-capability`, `-sandbox`, `-nocap`, two mods isolated, `scripts-hook`, `scripts-api`,
    `scripts-menu`, `battle-script`, `pause-item`, `sound-script`) and `options`, the page case `options`, and the game
    cases `modram`, `modram-autosave`, `modram-thunks`, `scripts-title`, `scripts-api`, `scripts-menu`, `battle`,
    `pause-item`, `sound-menu` and `sound-battle` (fixtures in `runtime/tests/mods/README.md`); `tools/cli-check.mjs`
    adds `--mods-check` with a failing script (9 cases). Checked at step 10 (P143): build ok, ctest 312 passed plus the
    14 aurora `NOT_BUILT`, check-sites 297/297, m1-gate FINISHED, mods-check all 53/53 (the dev UserData untouched),
    credits 25/25, cli-check 9/9, controls 3837/3885 (the same 48 prompt lines), m3-gate and m10-gate FINISHED.
26. **Not built, still design.** Developer reload (10.2, F9), the toast, `options.changed`, the bundled font and the
    dialogue styles (phase 7), FLAC / OGG, MusyX mod banks and the resident bank (phase 6), a way to stop a sound, adds
    to `menu.top` / `menu.grand_battle` (mod screens, 12.1), the other points and namespaces of 10.3 and Appendix A for
    scripts, any registry or mod-screen user of the thunk pool, the mount fallback (item 1), the Luau JIT, and the
    secret-attack leftover report (no scripted route reaches a secret attack). Not covered by a game run: mod RAM on
    macOS (R6f) and a looping encoded cue.

### 17.8 Phase 4 as built

Phase 4 was built on branch `feature/mod-system` in the steps of `docs/mod-system-phase4.md` (2027-01-01; plan
`0354c9f`, `tables.toml` as translator input and check-tables `a2a34ef`, table relocation `70e1763`, registries and the
id map `7cbac3f` + `510145a`, widened bounds and quirk flags `e03fd3a` + `4bf0ebe`, the extended record and the mod save
store `d3a60b9` + `04ea610`, sanitising and gci-check `449f512`, table patches on registry ids `0a8bd31`, the direct
test entry `0673fa2` merged in `04182fc`, per-run temp folders for the unit tests `71b7448`; each step's "As built" note
there). Where the result differs from sections 8.1-8.3, 12.2.8 "Saves", 13 and Appendix A.6 / A.17 above, this list wins
(decisions G1-G17 of the phase-4 plan, then what the steps added). Phase 4 makes no new content playable: mods add
hidden fighters, stages and supports with extended ids, and the id machinery under them is proven with those hidden
entries. The pickers, file roles and side blocks that make them playable are the `[[unmapped]]` hooks of phases 5-9.

1. **No memory fitting** (phase 3 F15 holds). The tables region takes `0x81800000`-`0x818F27A0` of mod RAM (the 67
   copies +0xED8C0, then the words and flag tables +0x4EE0); the figure is information, not a budget.
2. **`tables.toml` is a translator input, format 1** (G1, G2, G3; step 1; `Translator.Core/Tables/TablesManifest.cs`).
   `recomp.yml` `runtime.tables: projects/opga/tables.toml` turns it on. The header comment of
   `projects/opga/tables.toml` is the format reference (`[format] version = 1`; row kinds `[[table]]`, `[[bound]]`,
   `[[limit]]`, `[[quirk]]`, `[[unmapped]]`, `[[record_field]]`), replacing the example of 8.3 "The relocation map". The
   parser reuses the strict TOML subset reader of `sites.toml`: an unknown key, a key the row kind or the quirk's test
   does not take, a wrong type or value, a missing field or a duplicate name fails the translation with the line. Fields
   added while freezing: `fill` (`id`, `searched`, `order`, `zero`; G3), `[[limit]] word` (the limit held in a data
   word, `Password::Decode` `8007CB78` against `0x802F051C`), and `a|b` flags of a tree with two true exits. Without the
   key, or with `--no-tables`, the translation is byte-identical to the one before the map was read.
3. **check-tables** (step 1; `TablesChecker.cs`, `check-tables` in `Translator.Cli`, `node tools/check-tables.mjs`).
   `GuestFoldIndex` lifts every `MAP.txt` function (9,599) with the translator's own front end and folds like
   `BuildKnownUIntConstants`, with r13 / r2 as the SDA bases and a call ending r0 and r3-r12. It checks each row against
   `main.dol` (instruction forms, immediates, the G9 proofs of item 13), the matching rule of 8.3 (a fold inside a
   mapped table at an unlisted instruction is `unlisted` and fails; a step from a register already pointing into the
   table, or up to 0x10 below it for an `lwzu` loop, is accepted), the region against `mods/mod_ram.h`, and the runtime
   sources for hex literals inside a relocated table (6: 5 marked `tables: vanilla`, 1 moved, 0 open). Result: 80 tables
   (67 relocated, 13 in place), 65 bounds, 140 quirks, 118 unmapped, 17 limits, 5 record fields, 294 sites, 36 anchors,
   1 end site; 425 rows ok, 0 unlisted; 69 warnings (54 end constants, reviewed). Every row the first run refused was a
   row shape (RQ1, filed in the vault pages the rows cite): nothing was reclassified as `[[unmapped]]`. The check takes
   about a second and also prints every bound and quirk row as "rewritten" or "kept: <reason>".
4. **The golden fresh save** (G12). With no mods, the save quick start writes on a fresh test card has a fixed record:
   GCI `0x2090`, 0x23F0 bytes, play time +0x21A8 zeroed, hash
   `ed95981b933286532646574838bad2c12269d4838b7890a445e2497d54fcc802` (`FRESH_SAVE_GOLDEN` in `tools/mods-check.mjs`,
   case `fresh-save`). Only the GCI header's modification time and the seconds of comment 2's date differ between runs,
   both outside the record. Every step checked it; hidden entries and the relocated, widened and flag-reading build
   leave it unchanged.
5. **Relocation** (G5; step 2; TQ1). The rewrite is not in the emitter: it runs where `BuildLinearIr` collects the
   lifted instructions by address (8.3 "Emitted code"), so leaf-inlined copies are rewritten too and discovery, boundary
   repairs and emission see the same instruction. A site's value comes from the same fold as check-tables; a site that
   does not fold, folds outside its table or to two values fails the translation. The last write of the folded register
   becomes `rD = copy + (v - address)` (`addi` / `subi` / `ori` / `add` / `mr` / `addic`, whose carry stays the original
   operands'; a record form's CR0 reads the new value); a load or store reads a temporary effective address; an end site
   becomes `copy + word * stride`. The `lis` stays. Each rewritten instruction leads with `// tables: ...`; a stale
   rewrite throws. Step 2 rewrote 267 instructions in 221 functions.
6. **The layout** (G4; `TablesLayout.cs`, `TablesWords.cs`). `translate-recursive` writes
   `generated/tables/tables_layout.{h,cpp}` (base, size, one copy address per table, the flag sets, mask rows and
   words); a product without tables has no such folder and links no layout, so every table stays in place at run time
   too. The registrar reserves the region as the runtime arena's first block at static initialisation
   (`modram::ReserveTables`, owner `runtime:tables`), so the bundled blocks moved up (adventure-autosave now at
   `0x818F27A0`; check expectations derive it from the logged region).
7. **Fill before the patches** (G6). `SystemBridge::Initialize`: `InitializeDataSections`, `mods::FillTableCopies`
   (vanilla rows, gap rows by 8.3 R5m, extended rows, moved terminators, `data_refs` (none in the game), then the words
   of item 12), `ApplyTablePatches` through `tables::RelocatedView`, then the static constructors. The vanilla tables
   stay in place and unchanged. `tables::Resolve`, `Address(name, row)` and `TexManSlot(group)` give HLE the copy; the
   runtime's own reads of `texman.slots` and `card.set_count` moved to them.
8. **The developer guard** (G17). `--table-guard` (`tools/build.ps1 -TableGuard`, into `build/guard`) emits
   `MKW_TABLE_GUARD(ea, pc)` before every load and store whose address neither folds nor is a stack slot; a hit logs
   once per instruction and table and aborts on a writable table (`OPGA_TABLE_GUARD_FATAL=0` keeps running). The SDK
   start-up's `.bss` clear (`__fill_mem` and memset / memcpy before `main`) is exempt. `node tools/mods-check.mjs guard`
   (`guard-fresh-save`, `guard-registry`, `guard-battle`, on the full menu route on purpose) found no missed site after
   that exemption. Release output is unchanged.
9. **Registries** (G10; step 3; `mods/registry.{h,cpp}`, `runtime/src/mods/registries/*.toml`). Six, embedded:
   `character` 24, `stage` 42, `support` 54, `special_game` 8 (named after the games), `belonging` 124 and `enemy_group`
   99 (numeric names), checked against `main.dol` by `opga_registry_tests`. Only `character`, `stage` and `support` take
   content in phase 4: `content/<characters|stages|supports>/<name>/<kind>.toml` adds `<mod>:<name>` (`base`,
   `save_fallback`, `visible`, `[flags]`), `content/<folder>/<name>.toml` with `edit = "vanilla:<code>"` edits flags.
   Added entries are hidden (`visible = true` is a note); every other key is a warning naming the phase that reads it.
   An added entry copies its base's fields, then its own; edits apply after all adds, the later mod winning; each value
   set is a report row. Refusals are report errors (a bad name, a base that is not vanilla, an add as a flat file, a
   second entry of one name, a used-up range, ...). Quirk fields come from the translator (`TablesFlags`: the vanilla id
   set of each flag from its `eq` / `tree` / `mask` / `arith` rows; 67 flag sets, 4 mask rows), so the map is their one
   source. A mask field of a vanilla entry cannot be edited (G8): a warning, not applied.
10. **Ids and the id map** (G11 as changed; 8.2). `<user data>/USA/ModSaves/ids.toml` (`[format] version = 1`, one table
    per registry, `"<mod>:<name>" = 0x20`) is the installation's map, read before the fill. A known string id keeps its
    id; a new one takes the lowest id of its ranges (characters 0x20-0x3F then 0x60-0x7F, stages and supports 0x40-0x7F)
    that the map does not hold, in load order. **Ids are never reused** (narrower than the draft's "oldest tombstone
    reused", `510145a`): an entry of a mod that is off or gone keeps its line and is listed as reserved, and a used-up
    range refuses a new entry with an error counting the reserved ids; deleting a line frees its id. A map that does not
    parse or breaks a rule is refused whole (a report error, a new map, the old file kept as `ids.toml.bad`). The map is
    written atomically and only when an id was assigned or the map refused; `--mods-check` plans without writing.
11. **Extended rows** (8.3 "A `base` is only default data"). In an `id` table an added entry's row is its base's row;
    without a base it is zero except the pointer columns, which hold row 0's word. A `searched` table gets a record per
    entry after the vanilla records (word 0 = its id) and the terminator moves behind them. `order` and `zero` tables
    get nothing in phase 4: their system's hook appends visible entries.
12. **Widened bounds** (G7; step 4). 50 `[[bound]]` rows read a word of the tables region (`cmpwi` / `cmplwi` compare
    with it, `li` and the `mtctr` counts load it, `addi` `80126040` adds it); the 3 `fixed` and 12 `split` rows stay
    code. Words: `ids` rows `Size() + delta`, except a row whose immediate covers fewer ids than its registry, which
    stays vanilla (`800626DC`, 34 of 42 stages); `entries` rows the vanilla immediate plus the added entries, but the
    vanilla immediate over an `order` table; `write`, `fixed` and `split` the vanilla value until their phase's side
    block lands; `texman.slots` counts the copy's steps (3 -> 11) in every relocated build. The one end word is
    `max(Size(), rows)` for a registry key, else `rows`. With no mod content every word but texman's is the vanilla
    immediate.
13. **Quirk flags** (G8, G9; step 4). Of 140 quirks, 119 are rewritten and 21 kept as code: 3 encodings, the 8
    `object_type` trees (ids from 0x2000; phase 6) and 10 paired tests (`ride_sound_owner` at `80042E28`-`80042E84`,
    `all_support_owner_only` at `801BB938`-`801BB968`: a flag cannot say which partner, so rewriting one would change
    vanilla pairs). A rewritten quirk reads a synthetic id built inline from a 256-byte flag table (`id < 0x100 ?
    table[id] : 0`): an `eq` or `arith` row uses the id itself wherever the flag agrees with vanilla, else `vanilla_id`
    or `vanilla_id ^ 1`, so every register, CR bit and carry is the vanilla one; a `tree` compares the representative of
    the exit its flag names in every compare of the span; a `split` / `range` compare reads a forced value from its
    split table; a `mask` `slw` is `id < 0x100 ? word[id] : slw`. 208 instructions (319 functions hold some rewritten site, the step 2 relocations included). The translation
    runs the check-tables proof of every rewritten quirk and its own (`TableCodePlan`: a tree span only compares and
    branches, each flag's ids take one exit, and no CR field the span writes is read after an exit); a refusal fails the
    translation. A `range` rewrite sends every id from `hi` to the `<` exit (no such cell exists in phase 4).
14. **The extended record** (G13; step 5; `mods/extended_record.{h,cpp}`, `extended_record_sites.cpp`). 38 runtime-tier
    sites of owner `runtime:extended-record` (check-sites 297 -> 335): 30 `record.route` accessors (character results
    and progress, belongings, Costume Art, supports, stages, `CountCharasWithTime` `80074D1C`, `CopyCharaTreasureData`
    `80075C8C`, `UnlockTreasurePage` `80073FF8`), 6 `record.mirror` functions (`SnapshotRecord`, `HasUnsavedChanges`,
    `RefreshCompareCopy`, `LoadSave` and `LoadSaveKeepSound`, which are also `record.loaded`, `InitDefaults`),
    `record.sanitise` (`CreateSaveBuffer` `80076554`) and the `OnUnlock` `80076F2C` guard. RQ2: 27 accessors rebase (the
    pointer word at `r13-0x77B0` is set so the base body lands in the extended row, then restored); three are C++
    handlers (`CountCharasWithTime`, `CopyCharaTreasureData` on a shadow record, and `UnlockTreasurePage` kind 4, which
    also opens the Gallery entry at record +0x20BC). RQ3: every routed call ran on the game fiber, the card task
    included, so a rebase needs no lock. Ids are routed only while the key's registry has an added entry (characters
    from 0x18, supports from 0x36, stages from 0x40); with none, every handler is its base body and no block is
    allocated. Blocks: one region of 0x26800 bytes, one block per guest record (taken by address at the first
    `InitDefaults`), each a live and a compare copy in the record's row layout for ids 0-0xFF, then the shadow record.
    Defaults: an added entry gets its base's vanilla defaults and state 3 (hidden) while hidden; an id no entry has gets
    hidden rows. **Differs from 8.3:** the special-game, captain, battle-type, damage-bonus and ranking accessors,
    `GetCharaSlot`, `GetAdventureSave`, `GetRankingTable`, `UpdateSaveConfirm` and `RestoreAdventureSlots` are not
    wrapped: phase 4 adds no entry to their keys, so a pass-through wrap would be untested code; they come with the
    registries that add such entries (phases 8-9).
15. **No extended notices** (G16). The `OnUnlock` guard queues no bit for an extended id (id + base would set another
    notice's bit) and logs once; `record.unlock_notice` comes with phase 6.
16. **The mod save store** (G14, 13; `mods/save_store.{h,cpp}`). TOML, not the JSON of 13 (Q1): `USA/ModSaves/Card
    A/<gci stem>/` holds `store.toml` (format 1, the card stamp: the written data's "GANB" checksum word and size word,
    the list of mod files), `ids.toml` (a copy of the map) and one `<mod>.toml` per mod (`[entries."<mod>:<name>"]` rows
    in hex, `[[sanitised]]`, `[costumes]`, `[save]`). The snapshot is taken at `CreateSaveBuffer`; the card bridge's
    file observer commits it on a successful write of slot A (each file `.tmp` then renamed, `store.toml` last) and
    drops it on a failed one. `Card B` is never written (RQ5: no card task writes slot B; record 1 is only loaded into).
    Files of a mod that is off or gone are kept byte for byte and not loaded; a newer format or a file that does not
    parse makes the folder read-only. `Card A/` itself stays a plain GCI folder. Moving saves: the GCI alone is a
    complete vanilla save; the store folder adds the mods' progress.
17. **`opga.save`** (Q5). `get(key)`, `set(key, value)` (nil removes) and `keys()` for the calling mod, behind
    `capabilities.save`: booleans, finite numbers, strings up to 4096 bytes, keys of 1-64 of `A-Z a-z 0-9 _ . -`; kept
    with the next commit in the mod's `[save]`. Costume owned bits by costume string id exist as the store API only
    (`Store::CostumeOwned` / `SetCostumeOwned`); the costume registry is phase 6's.
18. **Sanitising and load repair** (G15, 13; step 6; `mods/sanitiser.{h,cpp}`). The five `[[record_field]]` rows are a
    constant table checked against `tables.toml` by `opga_sanitiser_tests`. After `CreateSaveBuffer`'s base body, on its
    buffer only, an added entry's id becomes its `save_fallback`, else the field's empty value (0x19 crew, 0x37
    supports), else `vanilla:luf`, and the real value is a `[[sanitised]]` item of the entry's mod; any other value
    outside the vanilla range is repaired there. On every accepted load: repair first (a foreign value becomes the empty
    value or `vanilla:luf`, logged), then the extended record's image, then restore where the field still holds the
    stored fallback (also when the card stamp differs, with a note). Repairs and restores are mirrored into the compare
    copy, so a load alone is no unsaved change. `LoadSaveKeepSound` ends with `SelectRecord(0)`, so a load's record is
    the one current at entry (step 5 had applied the image to record 0 twice; fixed in step 6). `adventure.position` has
    no registry and no proven bound: neither sanitised, repaired nor checked. The vanilla ranges (RQ6): characters
    0-0x17, supports 0-0x35 and the empty value; the high-score character also 0x19 and -1. RQ4: no record field and no
    byte of the adventure state holds a chosen costume (it lives in the select's menu block, the party select's work and
    BattleParam +0x74), so no `[[record_field]]` was added; 12.2.8 "Saves" needs only the store fields.
19. **gci-check** (`node tools/gci-check.mjs <file> [--json]`, writes nothing). 17 checks against the vault rules: size
    0x6040, `GOQEAF`, the file name, banner and icon formats, blocks and comments, "GANB" and the sum, the size word
    0x2218, zeros from 0x4480, the five fields in their vanilla ranges, costume owned bits 0-4 and 329 state words 0-4.
    The `card-dropin` case proves a card written with mod entries passes it, loads on a vanilla runtime without a card
    window, and that a foreign value is repaired.
20. **Table patches on registry ids** (step 7; `mods/tables.h` "Ids"). `schemas/ids.toml` is gone: its `character` and
    `stage` namespaces are the registries' vanilla entries, its `bgm` names moved to `schemas/bgm.toml`. In a registry
    namespace a key or id value is a string id (`"vanilla:<code>"` or `"<mod>:<name>"` of an entry a mod that is on
    adds, hidden ones included); boot plans the registries before the patches, so `--mods-check` resolves the same ids.
    A number that is a vanilla id is taken with a warning naming the entry (the phase 2 form); an extended id as a
    number is refused (it differs between installations). A schema that is a whole relocated id table
    (`character.start_stats`, `character.start_exp`, `stage.music`) has the copy's rows from the first extended id to
    the capacity; gap rows stay refused. A `bgm` cell may name a music cue of `content/sounds`: a stream cue resolves at
    parse time, a file cue when `oga_bgm.afs` is composed.
21. **The report and the Mods page.** New sections "Tables" (copy, rows, capacity, fill, owner), "Registries" (with
    "Entries", "Flags", "Bounds" and "Id map") and "Saves" (sanitised, repaired, restored, not restored). Boot logs
    `[tables] ... copies filled`, `[mods] registry ...`, `[mods] ids: ...`, `[mods] bounds: ...`, `[mods] quirk flags:
    ...` and `[mods] sanitiser: ...`. The F10 Mods page shows each mod's ids under its row and the ids reserved for mods
    no longer in the folder (built; not looked at in a screenshot).
22. **Test-only switches** (none is a user setting). `OPGA_TEST_TABLE_PROBE` (`table:` / `vanilla:` rows, `copies`,
    `rows:<table>:<first>[-<last>]`, `words`, `flag:<key>:<field>:<ids>`, extended rows of a relocated schema),
    `OPGA_TEST_QUIRK_PROBE=flag_200`, `OPGA_TEST_RECORD_PROBE=1|read`, `OPGA_TRACE_RECORD=1`,
    `OPGA_TEST_CARD_WRITE_FAIL=1` (every slot-A write fails with IOERROR), `OPGA_TEST_RECORD_INJECT=1`,
    `OPGA_TEST_RECORD_DUMP=<file>`, `OPGA_TABLE_GUARD_FATAL=0` (guard build). The direct test entry
    (`docs/test-entry.md`; `mods/test_entry.{h,cpp}`, owner `runtime:test-entry`): `OPGA_TEST_ENTER=<scene>[:k=v,...]`
    (`versus`, `fighter_select`, `main_menu`, `captain_select`, `dump`) starts the tested scene through the scene router
    when the first menu scene ends, `OPGA_TEST_FORCE=ko:pN@<condition>` ends a round through `CharaParam::ChangeHp`, and
    `OPGA_PAD_SCRIPT` presses written `+s` count from the entry's anchor. Without them nothing subscribes.
23. **Checks and their tiers.** New ctest programs `opga_tables_relocation_tests`, `opga_registry_tests`,
    `opga_extended_record_tests` and `opga_sanitiser_tests` (ctest 312 -> 316 passed, plus the 14 aurora `NOT_BUILT`);
    every unit test writes to a temp folder of its own per run (`runtime/tests/test_temp_dir.h`), so two checkouts can
    run ctest at once. Translator tests `TablesManifestTests`, `TablesCheckerTests`, `TableRelocationTests`,
    `TablesFlagsTests`, `TableCodeTests` (`dotnet test` 921). `tools/mods-check.mjs` adds the headless cases
    `registries` (and `-map`, `-bad`, `-capacity`, `-corrupt`), `gci-check`, `tables-registry` and `summary match`, the
    game cases `fresh-save`, `table-relocated`, `table-relocated-battle`, `registry-probe`, `quirk-edit`, `quirk-chart`,
    `hidden-select`, `record-store`, `record-fail`, `record-crew`, `card-dropin`, `table-registry`, and the `guard`
    mode. The game cases that need a battle or a deep menu use the direct entry (a Versus case about 30-40 s a run
    instead of the 60 s fight after a two-minute route). From step 5 on, a step runs the **fast tier**: build, ctest,
    `dotnet test` when the translator changed, check-tables, check-sites, the m1 gate, the headless `mods-check` cases
    and the game cases on the routes the step touches. The **full tier** runs once per phase, at its docs step: all of
    the above plus `mods-check all`, `mods-check guard`, credits, cli, controls and the m3 / m10 gates (phase 4's run:
    ledger P154, `docs/mod-system-phase4.md` step 8).
24. **Not built, still design.** The 94 `[[unmapped]]` rows with `fallback = "hook"` (by hook group: adventure 33,
    select 10, menu 8, fighter 6, stage 6, treasure 6, special game 5, character 4, record 3, ai 2, battle menu 2,
    status 2, and one each for belonging, item, item effect, pause and support; 2 data-only rows stay vanilla) come with
    the phases of their systems (5-9); so do the `write` rows' side blocks and their words, the accessors item 14 leaves
    unwrapped, `record.unlock_notice` and visible extended entries (every added entry stays hidden), the `object_type`
    registry and `support_actor` (phase 6), the costume registry (phase 6; the store API exists), adds to the other
    registries and the `registry` / `record` / `save.read` / `save.write` script namespaces beyond `opga.save`. Not
    covered by a run: a manual Dolphin load of a `card-dropin` GCI (Q8) and a screenshot of the Mods page's id lines.

### 17.9 Phase 5 as built

Phase 5 was built on branch `feature/mod-system` in the steps of `docs/mod-system-phase5.md` (2027-01-01; plan
`4da1284`, the phase-tier rule `2a12d07`; the extended stage plays as its base `e49c437` merged in `c863eb8` with the
test fixes `7c18f44` / `01a02ae`, reskin content `59b2d15`, slot providers 0-5 `3d7723f` + `ae7d271` and 6-17
`d34df71` + `c89ba5b`, gimmick callbacks `bb693d3`, `tools/objreg.mjs` and a new gimmick type `0a037ad` + `a5e53ff`,
`tools/hsdc.mjs` and a generated collision `b88c97d` + `7519a37`, the `stage_select` entry and `select.stages`
`2da9a34`, the runtime stage select pages `c1f578d`, pools and Training `43e2631` + `4704211`; each step's "As built"
note there). Where the result differs from sections 8.3 "Stages", 12.1 item 5, 12.3 and Appendix A.4 / A.13 / A.17
above, this list wins (decisions H1-H14 of the phase-5 plan, then what the steps found). Phase 5 makes extended stages
playable: a mod stage has its own id, files, music, name and icon, runs its base's hook record with any slot replaced
by a script or C++ provider, may carry gimmicks and new object types, and is picked on a runtime page of the stage
select, from the RANDOM / VARIOUS pools or as the Training stage.

1. **No memory fitting** (phase 3 F15 holds). Stage packs, thunks, runtime pictures and pages take what they need.
2. **A stage is its base under a new id** (H1; step 1). Phase 4 already filled an added stage's table rows and its
   `stage.hooks` record from its base. A `base` is one of the 34 stages with a hook record (ids 0-0x21); a stage
   without a base and one based on `db0`-`db7` (0x22-0x29) are refused by `registry::Build` (a report error naming the
   key). `PrjRoot::PickStage` `80071848` returns a fixed stage (mode 0) unchanged, so `versus:stage=0x40` reaches
   battle parameter +0x10 and StageMan +4 as it is. A Versus battle asks the stage file loader for slot 0 and then
   slot 3 (the `_9.pac` sound bank).
3. **The stage modules' own id tests became quirk rows** (H5; step 1, RQ1). The census (every `lwz rX,4(rY)` on the
   function's StageMan, `*(0x803F85B0)` or `Stage::GetInstance` `80064758`, followed to a compare with 0-0x29) found
   that the stage modules test their own ids in their slot functions (the a / b pair of a stage shares one module),
   not only the five tests the plan named: **40 rows** in the `tables.toml` section "stages: StageMan +4 tests read
   through this", 17 `eq` (among them `80062BD8` `as:0x5` and `80066474` `as:0x3`), 22 `tree` (the `face_hit` tree at
   `80062BF8`-`80062C28`, a new registry field with the vanilla ids 8-0xA, 0xC, 0xD, 0x10, 0x11) and one `split` at
   `801247A4`. `StageObjType::GetSideValue` `80124774` (`cmplwi 0x13` before a switch through the 20 words at
   `0x80347C54`) read outside memory for an extended Drum stage; its words are the relocated table
   `stage.side_cases` (site `801247B4`) with the `split` quirk `side_case` (ranges `[[0, 0x14], [0x40, -1]]`). Kept as
   code: the three `cmpwi 0x27` tests of `db5` (`80062F8C`, `800633C0`, `800602CC`; db5 is no base),
   `SurfaceFx::PlaySurfaceEvent` `80127664` (an extended stage gets fsm_a's surface answer) and
   `StageArp::OnCollisionHit` `800B6054`. After step 1: check-tables 466/466 (81 tables, 68 relocated, 180 quirks), 159
   quirk rows rewritten and 21 kept (271 instructions), 65 flag tables, 9 split tables; the tables region grew to
   `0x81800000` +0xF33A0.
4. **Stage content** (H2-H4; step 2; `mods/stage_content.{h,cpp}`). `content/stages/<name>/stage.toml` `[stage]` takes
   `base`, `save_fallback`, `visible`, `[flags]` (phase 4), and `name` / `help` (`@lang:` text ids), `icon` (a PNG),
   `name_picture` (a PNG up to 512 x 128, step 9), `music` (a stream id, `"vanilla:<bgm>"` or a cue id), `files.main` /
   `files.sound` / `files.preview` (a pack path in the mod, or `{ from = "vanilla:<code>" | "<path>", edits =
   "<file>.pack.toml" }`) and `[stage.spawn_points] points` (up to 10, `pos`, `yaw`, `groups` 0-5). Design 12.3's
   `extra` is `sound`. A key the stage does not set keeps the base's file; a refused key keeps the base's row; other
   keys of `[stage]` are warnings. **Canonical names** (H2): the runtime writes `stage/x<id>_0.pac` (slot 0),
   `stage/x<id>_9.pac` (slot 3) and the code `x<id>` (lower-case hex; preview `buff/stage/x<id>.pac`) into the
   `stage.files` / `stage.code` copies for the keys the stage sets; `ComposeApf` step 3d serves the mod's pack, or a
   derived pack (the source as the layers above left it, with the edits file's phase 2 entry edits applied, cached in
   `Cache/mods/<set>/packs/`), under that name; `ConfirmStageFiles` writes every row the composition did not serve
   back to the base's bytes before any stage loads. `vanilla:<code>` names a stage's own slot 0 / slot 3 pack (the sp
   stages' packs are not named after their codes) or `buff/stage/<code>.pac` (ids 0-0x13: the sp stages have no
   preview). RQ2: `StageUnpac::LoadStagePack` `8012C080` finds entries by type only, so a renamed pack loads, and the
   open goes through the composed `oga2.apf` lookup. `music` is a `stage.music` row keyed `"<mod>:<name>"` (the
   phase 4 step 7 table patch path, before the mod's own `patches/`). Spawn points are written into the
   `stage.enemy_spawn_points` row (ten 0x14-byte points; x, y, z, yaw as f32, the group mask); the clamp `800626DC`
   still keeps extended ids out of the spawner (phase 8). The report has a "Stages" section.
5. **Base-keyed switches** (H6; step 2; `mods/points/stage.{h,cpp}`, two `wrap` rows). `stage.light_color`
   (`Battle::GetStageLightColor` `8004BEA8`, 0xRRGGBBAA, scripts `{ r, g, b, a }`) and `stage.damage_ignore`
   (`StageObjHit::IsDamageIgnoredByStage` `800F8280`, a boolean) are providers keyed by string id (`"vanilla:arb_a"`,
   `"<mod>:<name>"`) on runtime-tier handlers (`runtime:stage-base`, always attached); an extended stage without a
   provider runs its base's case. **Differs from H6:** RQ3 found that only the light colour reads battle parameter
   +0x10 (`BattleParam::GetStageId` `8005A67C` at `8004BEBC`); the damage-ignore test reads `Stage::GetStageId`
   `80060078` (StageMan +4) at `800F82A0`. So the light colour wrap swaps battle parameter +0x10 and the damage-ignore
   wrap StageMan +4 to the base id for the length of the base call. Not checked in a game run: a script provider of
   either switch.
6. **Slot thunks in the relocated record** (H7; steps 3-4; `mods/stage_slots.{h,cpp}`, `stage_slots_guest.cpp`). At the
   end of `FillTableCopies`, before the table patches and the first guest instruction, `stage_slots::Install` writes
   one thunk (owner `runtime:stage-slots`, named `stage.<slot> <stage> (<mod>; record <id> slot <n>, was <word>)`) over
   each provided slot of the stage's record in the `stage.hooks` copy; `Stage::ChangeStage` / `Init` copy it into
   StageMan +0x1C with the rest, so no wrap site and no codegen. With no stage provider no thunk is written and the
   copy's records equal the DOL's (`stage-slots-identity`). Providers key vanilla stages too (`vanilla:fsm_a`).
   `vanilla()` runs the saved word through `guest_call.h` with the call's registers, or the game's default for a null
   word (item 7). Each Exit logs the per-slot calls and `vanilla()` counts. **Script host fix:** `Vm::OutsideBudget`
   runs `vanilla()` outside the running call's time budget (the game's own Update inside `stage.update` had tripped
   the 100 ms per-call limit); this holds for every provider point.
7. **The 18 slots** (H8; RQ4, Ghidra `opga`). Points are `ProviderPoint<std::string, Call, R>` keyed by the stage's
   string id, exclusive per (stage, slot). Slots 0-5: `stage.load` (StageMan, unpack work), `stage.init`,
   `stage.handle_event` (StageMan, event), `stage.exit`, `stage.update`, `stage.draw` (StageMan; scripts get `frame`,
   the stage's Update calls since its Init); none of the 34 records has a null word there. `stage.load` / `init` /
   `exit` must call `vanilla()` (`Binding::vanillaRequired`): a script that returns without it stops its mod's scripts
   and the game's function runs. In a Versus round the events are 1, 2 (load), 3, 6 (round start), 7, 4 (after the
   KO), each once (event 5 of `Stage::BeginRound` `8005D9B4` is sent only before Init). Slots 6-17 as the 12.3 table
   now says:
   `stage.collision_alloc`, `stage.collision_free` and **`stage.collision_update`** (slot 8 is the root part's update
   callback that `HitStage::Update` `8013A4CC` calls every frame, not a line filter) are C++ only; `stage.ground_query`
   (f1 the floor y; writable `kind` / `material` written back to result +0x1A / +0x1C), `stage.line_query` (0 / 1;
   writable `hit_x/y/z`, `material`), `stage.attack_contact` (u32 stored at contact +0x1C; **r7 is StageMan**),
   `stage.body_contact`, `stage.push` (writable `push_x/y/z` added to HitMove +0xB8 after the chain),
   `stage.fighter_late` (0 or an item node in guest RAM), `stage.over_floor` (bool), **`stage.slot16`** (bound, no
   reader in `main.dol`) and `stage.material_at` (0-0xFFFF). H8's result tables became a number / boolean result with
   writable fields (a script record holds integers only). Null defaults: 9 `GroundTestRecursive` `801370C4`, 10
   `LineTestRecursive` `801325A0`, 17 `GetAttributeRecursive` `80136CB0`, 15 `GetGroundAttribute` `80136F2C` != 0x16,
   11 the previous stored value (the game skips the call and keeps it), 14 returns 0, 6-8 / 12 / 13 / 16 nothing. The
   thunk writes r3 or f1 (`detail::CallGame` returns both).
8. **Gimmicks** (H9; step 5; `mods/stage_gimmicks.{h,cpp}`). `content/stages/<name>/gimmicks.toml` (or
   `content/gimmicks/*.toml` with `stages = [...]`) declares `[[gimmick]] name`, `type`; the key is `"<mod>:<name>"`,
   and its callbacks are the providers of `gimmick.init` (returns the init answer) / `gimmick.exit` /
   `gimmick.update` / `gimmick.draw` (the C++ form of A.13 `stage.gimmick`: `Declare` plus `InitHook()` /
   `CallHook()`). Every stage with a usable gimmick gets the slot 0 thunk (owner `runtime:stage-gimmicks` when no
   `stage.load` provider holds it): after the game's Load returned, the runtime takes the first row of the type in the
   three lists of `StageObjType::SetCallbacks` `801252F4`, saves the stage's words and writes the thunks of the
   provided callbacks, so a mod replaces the stage's own callbacks (the report says so) and the types exist before
   the objects are created. Script fields `gimmick`, `stage`, `type`, `object`, `flags`, `x`, `y`, `z`, `state`,
   `record`. RQ5 / RQ6: an object copies its callbacks once, in `Create`; init(obj, record) in `StageObj::Setup`
   `800D1330` (0 destroys the object), exit in `StageObj::Deactivate` `800D0FB4`, update in `StageObj::Update`
   `800CF630`, draw in `StageObj::Draw` `800CF090`; eleven functions register types, none passes a draw, and
   **arb_a / arb_b register nothing**. **Objects are created at stage load** (correction of 12.3 and the vault):
   `Stage::Update` state 9 creates every `.obj_reg` record without flag 0x10000 (`StageObj::Create` at `80062F70`) and
   `Create` clears 0x80000; `BeginRound` `8005D9B4` creates only records with 0x10000 | 0x80000 and returns at once
   while Stage +8 has 0x40000 (set by state 10, cleared only by `ResetAfterRoundTask` `8005E170`), so it creates
   nothing in round 1. **Not built:** spawning an object from a script.
9. **New gimmick types and `tools/objreg.mjs`** (step 6; R4d settled). The tool ports `objreg.py` (`--dump`, `--typ`,
   `--to-toml` / `--from-toml` with named fields over a `raw` record and `from = <n>` copies, `--check [<pack>...]`
   over the stage packs of `oga2.apf` through `tools/fsm.mjs`, `--selftest`); all 128 files of the 64 packs rebuild
   byte for byte, directly and through TOML. **New gimmick types take 0xF80-0xFFF** (RQ7: the 64 packs hold 1,105 type
   ids up to 0xF24, the built-in rows 0x1000-0x1245, the common and shared lists 0x203C-0x203E, and no compare in the
   text is a type id there; below 0x1000 is needed because `RebaseResourceIndices` `8012629C` gives an id below 0x1000
   the stage banks). Items keep 0x1300-0x1FFF for phase 9. A new type needs the `.obj_typ` count raised and a record
   whose id, nth +0x72 and variant +0x94 find a row (`CloneToList` `8012504C` has no not-found path). A composed
   `.obj_typ` / `.obj_reg` with an added type and object (a new node name, a camera-hit block, the tail moved) loads,
   creates and runs the mod's callbacks (`stage-gimmick-new`); fields with no traced reader stay base-record copies
   (the R4c leftovers).
10. **`tools/hsdc.mjs`** (step 7; R4b settled; with `tools/fsm.mjs`, the FSM_v1.2 read side). `read` / `write` port
    `hsd.py` (47 files rebuild byte for byte, 17 of the older layout refused); `--export` writes an OBJ with `o
    part<n>` and `g k<kind>_m<material>` groups; `--build` takes an OBJ of triangles and quads with `--like <vanilla
    hsd>` for the grid and untraced header fields. Build rules derived from the 47 files: list A floors (kinds 1, 4)
    and list B walls (2, 5) whose xz footprint meets the cell grown by 5 % of its size; method 4 with a floor, 5
    without; header +0x40 / +0x44 the highest / lowest corner height. No model-node bindings, 0x4C records or dome
    indexes are built (only arp_a / arp_b have them). A pack whose `_hit.hsd` was built from an OBJ (a `files.main`
    pack edit) collides as the vanilla file does: fighters stand at its height and ring out where it has no floor.
11. **The vanilla stage select page** (H11; step 8; `select.stages` in `mods/points/menu.{h,cpp}`, one `wrap` row on
    `BuildStageList` `801C95CC`). The list's entries are the 20 stage cells in place order (`vanilla:<code>`); RANDOM
    and VARIOUS stay at places 10 / 11. A removed stage leaves its own cell empty (value -1, state **4**, icon flag
    0x2000000: state 0 in the middle of the grid would shift the left / right wrap of `ListMoveHorizontal` `801C3B58`),
    a move swaps cells, adds are refused with a note (extended stages come on runtime pages). A fixed stage that left
    the page starts the cursor on RANDOM. RQ9: the stage select reads no L / R.
12. **Runtime pages** (H11; step 9; `mods/stage_pages.{h,cpp}`, `stage_pages_layout.cpp`,
    `runtime/src/stage_pages_overlay.cpp`; one `wrap` row on `KSMenuObj::HelpSetText` `801C4C90`). Visible added stages
    (**`visible = true` is honoured for stages**; a visible stage gets its base's default state, so one on fsm_b starts
    locked) fill pages of 20 cells in registry order, RANDOM / VARIOUS kept. L / R (menu bits 0x100000 / 0x200000)
    while the list is idle switch the ring vanilla -> 1 .. n -> vanilla; the vanilla page's words are saved and put
    back; a runtime cell gets value = id (open) or -1 (locked / "?"), empty cells state 4; then the game's own refresh
    of name, help and preview runs and `Sound::Play(0, 2)`. Pictures (RQ10): the cells keep texture group 8 and a
    runtime-tier handler on `TexMan::Get` serves the runtime-owned indexes 0xAF-0xEE (icon of 0x40-0x7F, from `icon`
    box-filtered to 48 x 56, else the base's icon) and 0x6F-0xAE (the name picture the game already asks for as 0x2F
    + id, from `name_picture`, else the text service picture of `name`, else transparent); `HelpSetText` n >= 0x17
    becomes the blank entry 0x16 (the help table has no room for an extended id). A page indicator `L <  Stages k / n
    > R` is drawn by the runtime; mouse-menus' stage select view adds it as items 22 / 23. With no visible added stage
    every handler runs the layer under it. **Not built:** the help line of an extended stage (blank), the text
    service's `name` picture on the direct entry (the pause font is not loaded there).
13. **Pools** (H12; step 10; `mods/stage_pool.{h,cpp}`, `wrap` rows on `PickStage` `80071848` and
    `Battle::PickNextStage` `800524B0`). `stage.random_pool` is a list (context `mode`, 2 RANDOM / 3 VARIOUS) of the
    open vanilla stages, then the visible open added ones; `list:add("<mod>:<name>", any)` may add any stage with a
    hook record, hidden ones too. The draw is the game's rule (RQ11: AND with the open set, refill when empty, n =
    ((rand() >> 3) & 0xFFF) % count, the n-th set bit) over the game's word and a runtime bag of added ids, one
    `rand()` call; without added stages it is the game's draw bit for bit. The Tournament's VARIOUS takes one stage per
    match from the same bag and never draws between rounds. **Not wrapped:** `StartNextSeriesGame` `80070308` (no
    menu reaches it; its `[[unmapped]]` row keeps the hook name). `stage.round_drawn` sets battle flag 0x800 for an
    extended id after the base body.
14. **Training** (H13; step 10). `training.stage` is a filter (field `vanilla`, 0xC) on a runtime-tier handler after
    the base body of `ApplyExitSettings` `801ADA80`, for request 10 only: it writes the answer into the block and both
    root copies (+0x8BC, +0x9C0). An answer without a hook record keeps 0xC; scripts return an id or a string id.
15. **Test switches and entries** (H14; `docs/test-entry.md`). `versus:stage=<mod>:<name>`, the entries
    `stage_select` (the game runs its own character select exit after the runtime writes `HandleDecide` `801B59AC`'s
    words; RQ8) and `training`; `OPGA_TEST_STAGE_PROBE=<frames>` (loader requests, hook record, files, light colour,
    side value, setup and face-hit words, quirk flags), `OPGA_TEST_FIGHTER_PROBE=<frames>[,...]` (fighter positions)
    and `OPGA_TEST_GIMMICK_PROBE=<type>[,...]` (a type's row and callback words); the force line ends with the battle's
    stage; `OPGA_INPUT_SCRIPT` takes anchored `+s` times, and `OpgaPad::SetScriptAnchor` now starts the clock first
    (the anchor had read -0.00 s without a pad script).
16. **Checks and their tiers.** New ctest programs `opga_stage_tests`, `opga_stage_slots_tests`,
    `opga_stage_gimmicks_tests`, `opga_stage_pages_tests`, `opga_stage_pool_tests`; new headless `mods-check` cases
    `stages`, `hsdc`, `objreg`, `stage-pages`; game cases `stage-base`, `stage-base-drm`, `stage-reskin`,
    `stage-reskin-look`, `stage-collision`, `stage-script`, `stage-script-vanilla`, `stage-slots-identity`,
    `stage-hazard`, `stage-gimmick`, `stage-gimmick-new`, `stage-random`, `stage-various`, `stage-training`,
    `stage-pool-identity`, `stage-select-entry`, `stage-select-list`, `stage-pages`, `stage-pages-pick`,
    `stage-pages-locked`, and `guard-stage` (the guard build on the reskin and slot fixtures). Each step ran the fast
    tier with the game cases on its routes. **The phase tier replaces the full tier per phase** (user, 2027-01-01):
    the docs step runs the fast tier once more, every game case the phase added, the existing cases of the areas it
    touched and `mods-check guard`, not `mods-check all`, credits, cli, controls or the m3 / m10 gates unless a step
    changed what they cover; the whole suite runs once at the end of the mod system work. Phase 5's run: ledger P170,
    `docs/mod-system-phase5.md` step 11.
17. **Not built, still design.** Stages without a base (a Load that allocates a stage work in mod code), objects
    spawned by script (`StageObj::Create` `800D1F70` with a runtime-built record), `special_game.stage`,
    `stage.enemy_groups` and `enemy_group` content (phase 8, H13), the `stage.materials` schema, 12.3's `[logic]`
    table (slots are bound by `opga.hook.provide("stage.<slot>", "<mod>:<name>", ...)` in a script or a C++
    provider), the `opga.stage` namespace of 10.3, the help line of an extended stage, a wrap of
    `StartNextSeriesGame`. Not covered by a run: a script provider of `stage.light_color` / `stage.damage_ignore`,
    Training's reset after a KO (a Training round has no end), the menu route of `training.stage` (unit test only) and
    the pointer-driven stage select cases of `tools/mouse-menus-check.mjs` (they need the developer's card).

### 17.10 Phase 6 as built

Phase 6 was built on branch `feature/mod-system` in the steps of `docs/mod-system-phase6.md` (2027-01-01; plan
`2d9a8b4`; the extended fighter plays as its base `20e143e` merged in `14ec85c`, canonical code and file roles
`a4fa8ae` + `34cf0c6`, the costume registry `9638f4d` + `fd26f88`, costume rows and files in battle `755cb27` +
`e67f3a0`, the costume picker `9f85d4d`, `select.characters` `b3eac9e`, the character select pages `73106b2` (both
merged with P198 `aab204a` and P219 `deac1ff` in `303995b`), the Command Chart `0318851` + `d7c8930`, voice sets
`a910ec4` + `759ac32`, AI providers `b86827f`, special slots and switches `439eea2`, `tools/chara-status.mjs`
`28c4468` + `34c6de9`; the fixes P190 `f97bb33` + `8d97d6c`, P192 `2614b38` + `f98b1d9`, P194 `7d7d4d7` + `cdc78a7`,
P196 `5651124`, P218 `8497b91`, the cleanup merge `c0da750`; each step's "As built" note there). Where the result
differs from sections 8.1 (`character`, `costume`), 8.3, 12.1 item 5, 12.2 / 12.2.1-12.2.8 and Appendix A.4 / A.9 /
A.12 / A.17 above, this list wins (decisions I1-I16 of the phase-6 plan, then what the steps found). Phase 6 makes
extended fighters playable: a mod fighter has its own id, files under a canonical code, costumes, voices, Command Chart
names, select pictures and pirate flag, runs its base's behaviour (or a documented template's) with script providers on
its AI and special slots, and is picked on a runtime page of the character select; costumes are content for any
fighter, vanilla or added.

1. **No memory fitting** (phase 3 F15 holds). Packs, costume records, pictures, thunks and strings in mod RAM take
   what they need.
2. **A fighter is its base under a new id; a base is optional** (I1; steps 1-2). Phase 4 fills every character table
   row, the quirk flags and the extended record of an added fighter from its base; `versus:p1=<mod>:<name>` runs a round
   as the base does (every id-filled table row equals the base's; `chara-base`, `chara-base-cpu`). A fighter **without**
   `base` is filled from the template `vanilla:luf` (`characters::FillEntries` gives the fill the template as base),
   then `character.attributes` 0 0, `character.special_hooks` 0 0 0 and an empty own-support record, and no quirk flag;
   `registry::Build` refuses it without `files.a` / `b` / `c` and a costume file (a report error naming the key). The
   report lists the 27 template rows. The phase 4 fixtures that added fighters without a base now name
   `base = "vanilla:luf"`.
3. **Argument-borne id tests became quirk rows** (I4; step 1, RQ1). A census of `main.dol` with the R5j decoder (1482
   compares with an immediate 0-0x1C in the path builders, BattleData getters, `VSCall`, `BattleTitle`,
   `EsotericDataload`, the voice pickers, `CharaStateFx` and `KSCharSelect*`, each register traced to its definition;
   28 indexed loads outside the map) gave **16 rows** in the `tables.toml` section "characters: argument-borne id tests":
   the three path-builder trees of the new flag `pack_b_per_costume` (vanilla 0, 1, 3, 4: `8003FEB4`, `8003FDE0`,
   `8004009C`), ten `eq` rows of the new flag **`gum_gum_storm`** (`KSTopMenu::SetSecretAttackValues` `801CF758` turns
   a side's +0x18 into Storm / Cannon only for fighter 0; without the rows a Luffy-based fighter always got Gum Gum
   Storm) and three relocated tables: `character.secret_effect_files` `0x80348140`, `character.secret_sound_files`
   `0x80348200` and `character.secret_scene_entries` `0x803482B0` (row 0x18 up are jump-table words an extended id
   read as a count). After step 1: check-tables 482/482 (84 tables, 71 relocated, 193 quirks), 172 quirk rows rewritten
   and 21 kept (290 instructions), 67 flag tables; the region is `0x81800000` +0xF45A0. Both flags are registry fields,
   copied from the base and settable in `[flags]`.
4. **Character content and the canonical code** (I2, I3, I13; step 2; `mods/chara_content.{h,cpp}`).
   `content/characters/<name>/character.toml` `[character]` takes `base`, `save_fallback`, `visible`, `[flags]`
   (phase 4), `name`, `code` (an authoring name shown in the report, never written), `supports` (at most 6 vanilla
   supports: the fighter's `character.own_supports` record), `[stats]` (`level`, `hp`, `atk`, `def`, `spr`, `spt`,
   `itm`, `exp`: `character.start_stats` / `start_exp` patch rows keyed by the string id, before the mod's own
   `patches/`), `[unlock] default` (`open` 0, `locked` 2, `hidden` 3: the extended record's default state), `[voices]`
   (item 14), `[files]` `a` / `b` / `c` / `d` (costume 0's packs) and `stage_flag` (item 6), `[files.menu]`
   `select_portrait`, `menu_portrait`, `vs`, `command_chart`, `secret_model`, `face`, `name` (item 11). A role is a
   whole file of the mod, `{ from = "vanilla:<code>" | "<path>", edits = "<file>.pack.toml" }` (a derived pack, phase 2
   entry edits) or nothing. `new_skill`, `party_portrait`, `unlock_notice` and `[unlock] condition` are kept with a
   note ("read in phase 7"). **Canonical code** (I2): `WriteRows` writes `x<id>` (lower-case hex) into the fighter's
   `character.code` and `character.code_copy` rows, so every code-formed name is canonical. **Every role is always
   served** (I3): `ComposeApf` step 3e serves the roles the fighter sets under the canonical names, and **alias rules**
   (`ApfAliasRule`: a new entry whose range reads the archive's own data, no copy) serve every other code-formed file
   of the base under `x<id>` (`chara/<base>(_w|s|_e)?_<n>p_<lod>.pac`, the versus pictures, `cmd_<base>.pac_*`, the
   select and menu portraits, `buff/nskill/<base>_nskill.pac`; 39 for a Luffy-based fighter); a role whose composition
   fails keeps the base's alias with a report error, and without a composed `oga2.apf` `ConfirmFiles` writes the
   base's code back before any fighter loads. RQ2: the battle unpackers find entries by type and key, never by name, so
   packs named `x20_*` with entries named `luf_*` load. `secret_model` points the nonzero words of the fighter's
   `character.secret_attack_files` row at a runtime string `esoteric/x<id>` (no run reaches a Secret Attack of it). A
   given role serves only the plain set: against Crocodile the game asks for `chara/luf_e_<n>p_a.pac`, which stays the
   base's alias. The report has a "Characters" section.
5. **The code is also matched against names** (P190, P192). Not every reader of `GetCharaCode` forms a file name:
   `StageUnpac::UnpackStageTextures` `8012ACCC` loads the per-fighter pirate-flag chunk of `stage/sfx_a_0.pac` (24
   `stg_sfx<code>.tpl`) by `strstr(chunk name, code)`, and EsotericScnplay's `InitAnimScheduler` `8014F5E0`,
   `UpdateEffectModels` `8014DA34` and `UpdateParticles` `8014E340` map scene objects, effect models and emitters by
   the attacker's and the opponent's code. With `x20` nothing matched: the flag record stayed zero and
   `LMDisp::LoadTexture` `802D1A98` read a texture header at guest 0 on stage 0x12 (the unmapped touch under
   `Battle::DrawPrimaryLists`), and the scene left the attacker's object at 0xFFFFFFFF (29 unmapped touches in
   `LibObjMan::PlayMotion`). The fix (`mods/chara_stage.{h,cpp}`, `mods/chara_esoteric.{h,cpp}`; four runtime-tier
   wraps) is **`characters::StageCodeSwap`**: for the length of each body the code rows of every added fighter hold
   its base's code (the template's without a base), then the canonical code again. None of the four forms a file name
   or reaches `SelectThread` / `OSSleepThread`, so no other guest thread sees a swapped row. A swap rather than a file
   role, because the names live in the base's data and `InitAnimScheduler` also forms motion names from them. Test
   force `esoteric:p1@frames=N` (item 18); cases `chara-stage-sfx`, `chara-esoteric`, `esoteric-identity`.
6. **A fighter's own pirate flag on stage 0x12** (P194; `[files] stage_flag`; `mods/chara_stage_flag.{h,cpp}`). The 24
   chunks are 256 x 256 CMPR images, drawn as the two WANTED posters behind the ring (1P left, 2P right). After the
   game's body of `UnpackStageTextures` filled slot 6 + player of group 9, the P190 wrap points the TexMan record's word
   0 at the fighter's entry in mod RAM (owner `runtime:characters`; a PNG box-filtered to 256 x 256 RGBA8, or TPL image
   0 with its palette) and sets +0xC / +0x10 / +0x12; +4 keeps the base's chunk, which `TexMan::Close` frees as before.
   Not a `TexMan::Get` module: `StageObjSfx::InitFlags` asks for the record once and the draw reads the record itself.
   Without the role the base's flag shows (P190). Case `chara-stage-flag`.
7. **The costume registry and its list points** (I5; step 3; `mods/costumes.{h,cpp}`, `registries/costume.toml`,
   `mods/points/costume.{h,cpp}`, `opga.costume`). 69 vanilla costumes `vanilla:<code>/<index>`, checked against
   `0x802EF460` (counts) and `0x80300DF0` (model number = index + 1). `content/costumes/*.toml` or
   `content/characters/<name>/costumes/*.toml` (the fighter defaults to `<mod>:<name>`) with `id`, `character`, `base`
   (a vanilla costume of the fighter or its base; default costume 0), `save_fallback`, `label`, `order` (`first`,
   `last`, `after:<id>`, `before:<id>`), `[model]`, `[files]`, `[unlock] condition = "owned" | "locked"` and `[costume]
   edit = "vanilla:<code>/<i>"` for a vanilla costume. Indexes: an extended fighter's costumes fill its slots 0-4
   first, then every added costume takes 5, 6, ... in list order (index 254 the last). `WriteRows` writes an extended
   fighter's costume count byte (slots filled); the extended record's default owned byte comes from the `owned`
   conditions; owned bits past the slots are store fields (`Store::CostumeOwned`). Points `costume.list`,
   `costume.owned`, `costume.label`, `costume.unlock`; scripts `opga.costume.list` / `get` / `owned` / `label` /
   `unlock`. The GCI keeps the golden hash (`costume-store`).
8. **Five-slot row readers and costume files in battle** (I5; step 4; `mods/costume_battle.{h,cpp}`, ten runtime-tier
   wraps). RQ3: over the `_ap.bin` of the 69 plain-set `chara/*_a.pac`, 3014 branch events, **55 with condition 0x21**
   (85 over all 79 packs of the disc: the 10 `luf_e_*` / `snj_w_*` sets hold the same events), all compare kind 0, in
   Luffy, Zolo, Usopp and Sanji; so the default of **`costume.logic`** (a filter, value a costume string id) is the
   costume's base. The kind table of `CmdBranch` `80023E50` is `0x8032675C` (12.2.8 corrected). The favourite
   `8014A470` and the same-fighter mark `8007143C` read the costume word only as a number. A costume with rows (an
   extended fighter's slot, a costume past the slots, an edited vanilla costume with `[model]`) gets its base's model
   number, 0x90-byte part record and head offset, then its `[model]` keys; slot k of an extended fighter is written into
   its relocated rows (files `chara/x<id>_<k+1>p_*`), a costume past the slots gets a record in mod RAM. The wraps:
   `fighter.model` (`GetModelVariant` `80098678`: model number - 1 past the slots), `fighter.head_offset` (`800AD3F0`),
   `fighter.part_records` (the five readers run their base body with slot 0 of the fighter's rows holding the costume's
   record, restored after; `InitShapeTable` `80036B48` and the one-shot at `8003643C`) and `fighter.costume_branch`
   (`CmdBranch`, condition 0x21). Costume files are composed under the model number (`chara/luf_7p_a.pac`,
   `battle/vs/eng_luf_7p.pac`, `esoteric/luf_7p.pac`), every other file of the base costume an alias.
   `costume.model` and `costume.files` are content keys, not hook points: the rows and files are built before any
   script runs, and a record-valued answer would need a script value type with floats. Not reached in a run: a
   condition-0x21 branch of a costume with rows, the five part readers' swap (their callers are the scenes).
9. **The scrolling costume picker, random pick and Tournament roll** (I6; step 5; `mods/costume_picker.{h,cpp}`,
   `costume_picker_layout.cpp`, seven runtime-tier handlers). RQ4: the list is five items, item k = costume k
   (`ShowCostumeList` `801BE158` packs the owned rows, `OpenCostumeList` `801B3F68` sets the count); the portrait of
   costume k is index k of group 0xD + id; the random pick `801B7850` and the roll `801BE6BC` have no five-wide array
   besides `GetCostumeFlags`. A fighter whose offered list (`costume.list` filtered by `costume.owned`) differs from the
   game's is **taken**: a window of at most five rows scrolls past its edges (the press taken from the pad word,
   sound 2), labels and portraits follow the window, and after A block +8 is the row's costume index. The random pick
   and the roll answer `GetCostumeFlags` 1 0 0 0 0 and then write a costume of the offered list drawn with the game's
   `rand()`. **Label pictures** (P198): the select loads no text-service font (group 0xB) and its font has no digits,
   so `[files] label_picture` (a PNG drawn the game's label height, at most 104 px wide, at group 5 index 0xF5 + 5 side +
   row) is the label of an added costume; the game tints list labels, so a label picture should be white or grey on
   transparency. `select.costume_pac` (`LoadCostumePac` for an extended id) is item 11's.
10. **`select.characters` on the vanilla page** (I10; step 6; `mods/points/menu.{h,cpp}`, three wrap rows). RQ5: the
    screen reads A, B, X, Y, the held bit and the directions only; **Z 0x80000 and digital L / R are read nowhere**. The
    list's entries are the 24 fighter cells in cell order (the DATA row is no entry); a removed fighter leaves its cell
    empty (value -1, **+4 -1** (any id >= 0 shows a full portrait and name), state 4, face flag 0x2000000), a move swaps
    cells, adds are refused with a note. `StatePlaceCells` `801BF874` flags the empty cells again after a Restart;
    `UpdateRandomPick` advances the rand seed past every draw whose first open id is a hidden open fighter; a start
    fighter and default both off the page make the default the first open fighter shown; a page without an open
    fighter is refused. The Tournament roll's adapter draws a hidden open fighter again among those shown.
11. **Runtime pages of extended fighters** (I10; step 7; `mods/chara_pages.{h,cpp}`, `chara_pages_layout.cpp`,
    `chara_pages_overlay.cpp`; six runtime-tier handlers). `visible = true` is honoured for characters. RQ8: group 5
    (`char_sel_main.pac`, opened with 0xFF records) is used up to 0xD4 (faces 0x38-0x4F, names 0x56-0x6D, the
    Tournament faces 0xBD-0xD4), so the pages take 0xD5-0xEE (faces 0xD5 + cell, name plates 0xED + side) and the picker
    0xF5-0xFE; an extended id at the game's formulas collides (id + 0x38 is a name, id + 0x56 a support tab).
    Visible extended fighters fill pages of 24 fighter cells in registry order (state from `GetCharaState`: open, locked
    (darkened), hidden ("?"), empty); **Z** (pad trigger bit 0x80000 of port 0, and of port 1 with two humans or in the
    Tournament) switches vanilla -> 1 .. n -> vanilla while no cursor is in a list and every grid cursor rests; the
    vanilla words are saved and put back; on a runtime page Y is dropped (the pick would store a -1 cell index). The
    indicator "Z  Fighters k / n" is drawn by the runtime; mouse-menus adds it as item 28. Faces come from `[files.menu]
    face` (fitted to 40 x 47) or the base's face; the wrap of `SetCharacter` `801B2D98` gives an extended id its base's
    portrait index and the name plate 0xED + side (`[files.menu] name`, else the text service's `name`, else the
    base's name). The **costume pack** of an extended fighter: `LoadCostumePac` for an id from 0x18 would set flags of
    other fields (id 0x20's loaded flag is id 8's done flag), so the pages open group `0x48 + i` and start the game's
    own load of `BUFF/char/char_sel_x<id>.pac` with the side's pending flag and handle; the wrap of
    `OnCostumePacLoaded` `801BA120` sends its entries to that group; `ReleaseResources` closes the pages' groups first.
    **P219**: when the picker takes an extended fighter's list, the portrait follows the picked row
    (`costume_picker::RowPicture`; an added costume's `select_picture` at 0x10 + index - 5 of group 0x48 + i).
12. **The runtime tier of `TexMan::Get`** (step 8; `mods/texman_runtime.{h,cpp}`). The hub gives a wrap site one
    runtime-tier handler, so `texman_runtime` is that handler for `TexMan::Get` `802CC200` and asks four modules in the
    order they attach: the stage pages (group 8, phase 5), the Command Chart (the chart's group), the costume picker
    (group 5 labels, group 0xD + id and 0x48 + i select pictures) and the character pages (group 5 faces and name
    plates); the first nonzero record wins, else menu.texture and the game. A module gets the guest return address:
    **answer only the draw** (the chart answers only from `DrawRow` `8016202C`-`80162B7C`, the pages never from TexMan's
    own code `802CBF4C`-`802CD400`), because `TexMan::LoadGroup`'s lookups must reach the game's records or the unpack
    writes the file's header into a runtime record.
13. **The Command Chart** (I9; step 8; `mods/command_chart.{h,cpp}`, `command_chart_names.cpp`; wraps on
    `PauseMenu::Destroy` `80160B7C` and `CommandListLoad::Init` `80161F6C`). RQ7: `PauseMenu::Init` `80160CC0` opens
    the group (`TexMan::Open(-1, 0x1B)`, pause work +0xD4); `CommandList::DrawRow` asks `TexMan::Get` for every name on
    every draw; the support row's name is group 0xB's (0x86 + support), so a fighter's support row shows vanilla names
    (I14). The role `command_chart` (item 4) and `lang/` keys `chart.<name>.0`-`.24` combine: each key is a text service
    picture (pause font, group 0xB, loaded in the pause) scaled to the chart's 23-px names (`ChartSize`); a text the
    font cannot draw is a report warning and keeps the file's name; 25 / 26 stay the file's.
14. **Voice sets** (I7; step 9; `mods/chara_voices.{h,cpp}`, `fighter.voice` in `mods/points/fighter.{h,cpp}`, seven
    site rows). RQ9: `PickVoiceId` `80091F68` has four callers and three add `GetCharaSoundIdOffset` (`PlayVoice`,
    `PlayVoiceWithOption`, `CharaDamage::DamageMain`; `PlayVoiceEntry5` does not), so the compensation is per caller, by
    the return address (`cpu->lr`). The 24 slots are named after the code that plays them (`hurt`, `hurt_0a`,
    `hurt_0d`, `ringout`, `ringout_water`, `ko`, `hurt_10`, `attack`, `dash`, `grab`, `item_release`,
    `item_effect_0b` / `_0c` / `_12`, `blown_away`, `jump`, `idle`, `item_use`, `support`, `support_ride`,
    `slot15` / `slot21`-`slot23`); `[voices.intro]` / `[voices.win]` tables hold lines per opponent (`any` the general
    one). The chain: script providers of the fighter (else its base's), then the voice set (the content owner's answer
    below the script chain), then the game's code with the base id in +0xC for a based fighter's pickers (I11). A cue
    resolves on its first line; one that does not is a warning and the game's line plays. `continue` is a warning (no
    wrap). Not reached in a run: slot 7 (`AttackMain`, rare CPU moves) and `PlayVoiceWithOption` (unit test only).
15. **AI providers** (I8; step 10; `mods/points/ai.{h,cpp}`, six wrap rows). RQ6: AI_MAN is the pointer at fighter
    +0x1D8; the mode is per AI_MAN at +0x190 (requested) and +0x192 (current, copied by `CpuAI::Update` `800177A0`
    before its switch); `SetAiMode` writes globals for both slots, so it is not the key. Points: `ai.tick` (event after
    `UpdateAiMan` `80020564` when `CpuAI::Update` ran), `ai.select_mode` (provider at the entry of `CpuAI::Update`;
    vanilla() is the game's requested mode, kept per slot; answer 0-10), `ai.choose_command` (provider on `SelectAttack`
    `80010390` / `SelectChaseAttack` `80010F4C`; answer `{ attack, step }` of the 21 pairs (`kPairs`) or
    `{ attack = -1 }`; an answer that is no pair or whose action `HasActionEntry` denies is refused and the game's pick
    runs), `ai.choose_target` (`ChooseTarget` `8001E4C4` / `ChooseTargetAndAttack` `8001EC98`; an extended fighter runs
    with AI_MAN +8 = its base's id for the body, I11). Keys are string ids; an extended fighter takes its own provider,
    else its base's. **Script records**: `ApiReadValue` now reads a table of named integers, so a script can return a
    record (`stage.light_color`'s `{ r, g, b, a }` included). Two direct-entry runs are not frame-alike (the first pick
    came at AI update 196 and 215), so `ai-identity` checks properties, not a pick-by-pick diff. The data AI profile of
    12.2.6 is not built.
16. **Special slots and base-keyed switches** (I11, I12; step 11; `mods/chara_special.{h,cpp}`,
    `mods/chara_switches.{h,cpp}`). CharaSpecial words exist for Usopp, Crocodile and Mihawk only (Kuro has none; every
    Release word is 0). `chara_special::Install` at the end of `FillTableCopies` writes a thunk (owner
    `runtime:chara-special`) per provided (fighter, slot) into the `character.special_hooks` copy; `vanilla()` runs the
    saved word or nothing for 0; a key writes its own row only (a provider keyed `vanilla:crc` does not reach a
    Crocodile-based fighter). Points `fighter.special.init` / `release` / `update` (fields `fighter`, `id`, `player`,
    `work`, `frame`). **`character.support_class`** is read only in the Duck Race (`Support::Init` `80123AC4` with
    battle type 0x10 and support data +3 = 5): a wrap of `CharaParam::GetCharaId` `80097360` answers only the call
    from 80123FA8; no direct entry reaches the Duck Race, so it is unit-tested only. **`character.flag_set`** wraps
    `IsCharaInFlagSet` `800736E0` (the `pirate` field); **`character.entrant_masks`** matches an extended entrant by its
    base's bit after `CollectEntrantMasks` `80070988` (unit-tested: the one announcer set has mask 0). `support_class`
    and `pirate` are registry hook fields (copied from the base, settable in `[flags]`).
17. **`tools/chara-status.mjs`** (I15; step 12). `_status.bin` <-> `status.toml` (`--check`, `--to-toml`,
    `--from-toml`, `--selftest`), r2st.py's layout with the 12.2.3 names; sources a `.bin`, a `.pac`,
    `chara/<set>_a.pac` or `vanilla:<set>` read from `oga2.apf` (`tools/fsm.mjs`); `from = "<source>"` takes every field
    not given; sound ids are numbers (a cue id is refused with a pointer to `[voices]`); non-zero reserved bytes are
    kept as `zero_<offset>`. All 79 vanilla files rebuild byte for byte, directly and through TOML. 12.2.3's "bit 2" of
    +0x06 is mask 0x2 (Ghidra).
18. **Test switches and entries** (I16; `docs/test-entry.md`). `p1` / `p2` take a string id of the character registry
    (`versus:p1=<mod>:<name>`), `p1costume` / `p2costume` one of the costume registry; the entry writes a side's +0x18
    Storm word from `gum_gum_storm`; `OPGA_TEST_FORCE=esoteric:p1@frames=N` starts a side's Secret Attack the way a
    landed Secret hit does (P192); **`OPGA_TEST_CHARA_PROBE=<frames>`** logs the pack requests, then per fighter +0xC,
    +0x10, +0x1C, the code, model variant, sound offset, table entry, the named rows, the id-filled tables equal to a
    vanilla row, the flags, the costume record, and as they happen the voice picks, the AI picks and counts, the
    Secret Attack scene objects and the special-slot counts at each `battle.ko`. **P196**: the `fighter_select` /
    `stage_select` entries refuse a fixed stage the save has locked (the stage select lists no cell for it and
    `StateSetupCursor` `801C9FE4` would store cursor item -1, which `StateWaitFirstCursor` `801C9E4C` passes to
    `GetStageState`): the stage mode becomes 2 (RANDOM) with a log line (`stage-select-decide`).
19. **Checks and their tiers.** New ctest programs `opga_chara_tests`, `opga_costume_tests`, `opga_chara_pages_tests`,
    `opga_command_chart_tests`, `opga_voice_tests`, `opga_chara_special_tests`; new headless `mods-check` cases
    `characters`, `costumes`, `chara-pages`, `voices`, `chara-status-tool`; game cases `chara-base`, `chara-base-cpu`,
    `chara-files`, `chara-look`, `chara-stage-sfx`, `chara-stage-flag`, `chara-esoteric`, `esoteric-identity`,
    `costume-store`, `costume-battle`, `costume-extended`, `costume-look`, `costume-picker`, `costume-pick`,
    `costume-random`, `chara-select-list`, `chara-select-pick`, `chara-pages`, `chara-pages-pick`,
    `chara-pages-costumes`, `chara-pages-locked`, `chart-own`, `chart-base`, `voice-set`, `voice-identity`,
    `ai-script`, `ai-identity`, `ai-extended`, `chara-special`, `chara-switches`, `special-identity`,
    `stage-select-decide`, and **`guard-chara`** (the guard build with the `chara-base` and `chara-files` fixtures: a
    battle of `chara-base:luf` against the CPU `chara-base:uso` and one of `chara-files:red`, 0 misses). Each step ran
    the fast tier with the game cases on its routes; the phase tier ran once in step 13 (ledger P185,
    `docs/mod-system-phase6.md` step 13). Runtime lessons: a guest call made from a handler of the same site must pass
    the caller's context (lr included), or the handler takes its own nested call for the game's (the first picker
    build recursed until the host stack overflowed); a run-time swap of a table row must not reach a thread switch.
20. **Not built, still design.** The data AI profile of 12.2.6 (I8: script providers are the profile until a format is
    designed on real ones); the MusyX bank writer (I7: a fighter keeps its base's `c` bank or ships a whole `c` pack;
    the MusyX pop fix with a mod fighter bank stays open, 18.2); the moveset compilers (`moves.toml`, `hits.toml`,
    `firearm.toml`, `hurt.toml`) and the rule filters `fighter.command_*`, `fighter.action`, `fighter.variant` (I15);
    extended supports (I14: `.spd` content, the `object_type` flag, `select.supports`, phase 9); the party select
    costumes (`adventure.party_costumes`), `nskill`, the unlock notice and conditions, `opga.record` from scripts and the
    Grand Adventure voice pickers (phase 7); the Treasure viewer's Z, the Arena / Costume Art pictures, the pause record
    name pictures, `treasure.voice_group` and the Arena rows (phase 8); `continue` in a voice set; the help line of an
    extended fighter. Not covered by a run: a Secret Attack model of an extended fighter, the Tournament (its roll and
    its entrant faces), a page switch with two human pickers, a Restart from the stage select onto a runtime page,
    `character.support_class` (the Duck Race) and `character.entrant_masks`, `fighter.special.release`
    (`ReleaseFighter` did not run before the case ended).

### 17.11 Phase 9 as built

Phase 9 was built on branch `feature/mod-system` in the 17 steps of `docs/mod-system-phase9.md` (2027-01-01 / 02; plan
`e4c88d4` merged in `a380c4a`; each step's "As built" note there, the merges below on `feature/mod-system`). It follows
phase 6 directly: phases 7 and 8 are deferred by the user (18.1). Where the result differs from sections 8.1
(`status`, `item_effect`, `item`, `hazard`, `support`), 8.2, 8.3 ("Status and item-effect slots stay fixed", R10e),
12.2.7, 12.8 items 1-5 and Appendix A.4 (`select.supports`), A.10, A.11 and A.17 (`status.route`,
`item_effect.route`, `status.effect_banks`, `item.types`, `item.find_hit_type`) above, this list wins (decisions L1-L13
of the phase 9 plan, then what the steps found). Phase 9 adds statuses, item effects, battle items, hazards and
supports of their own to Grand Battle play (Versus, Training and the battle types that run the same code): registries
with extended ids, side blocks for the fixed slots, appended type records, a translator remap for type-keyed code, the
A.10 / A.11 hook points, a runtime HUD layer and the support select pages.

1. **No memory fitting** (phase 3 F15 holds): side blocks, appended records and rows, attack copies, the remap and bit
   tables, thunks and icons take what they need.
2. **Test switches and probes** (L12; step 1, `55a69fc`, merge `8cd1871`; P224 `8c2667f`). `OPGA_TEST_FORCE` gains
   `status:`, `hit:`, `item_effect:`, `item:`, `pickup:`, `release:` (modes 0-6), later `support:` (step 9), `seed:`
   (MSL `srand` 80226D4C, P240), `hp:` and `handler:` (step 12), each once per round, a number or a string id of its
   registry, in `mods/test_forces.{h,cpp}` (not `test_entry.cpp`); the frames, dx and mode go before the `@`.
   `OPGA_TEST_STATUS_PROBE` and `OPGA_TEST_ITEM_PROBE` (`mods/status_probe.*`, `mods/item_probe.*`) log every change
   the checks assert (step 14 adds `OPGA_TEST_HUD_PROBE`, the HUD layer's placements); the internal event
   `fighter.param_reset` (`CharaParam::Create` 800936B4 / `Reset` 8009333C) carries the side blocks. RQ7 seen: a touch
   item on an idle fighter applies through `OnHitReceived`. `item:` refuses a type whose record keeps its desc (flags
   +0x14 bit 0x200000, P224).
3. **Four registries** (L1; step 2, `2a2d9d6`, merge `378dda5`). `status` (18 entries: slots 0-7, 9, 0xC-0x12 and the
   read-only `vanilla:dizzy` 0x1E / `vanilla:invincible` 0x1F; extended 0x20-0xFF), `item_effect` (slots 0-9; extended
   0x10-0x3F), `item` (23 types of categories 2-5; 0x102B left out) and `hazard` (0x1100-0x1109), the last two sharing
   0x1300-0x1FFF (`SharesIds`); sparse embedded tables checked against `main.dol` by `opga_registry_tests`.
   `content/statuses|item_effects|items|hazards/*.toml` add, edit and hide; an added status's hit type is its own id
   (a free vanilla value 4, 5 or 0xB may be named once). The report's "Statuses and items" and "Items" sections.
   (P222: item-effect slots 4-8 are untimed, set with frames 0; the registry matches.)
4. **`tools/spd.mjs`** (L11; step 3, `55011cb`, P202 `90746f1` + `398248a`, merge `7e33f21`). The Node port of
   spd.py: `.spd` <-> a TOML with an `[spd]` table (`from = "<source>"` lists only the changes), the 56 vanilla files
   byte for byte, the layout limits as refusals, truncated or damaged files refused with their own messages (P202).
   12.2.7's `support.toml` compiler is this offline tool: the runtime takes the mod's `.spd`.
5. **The status side block** (L2; step 4, `396b4d1`; merged with step 5 and step 14 in `1ec4731`). Six always-attached
   runtime wraps (`CharaStatus::Set` 800921F0, `Clear`, `GetActive`, `GetOrder`, `UpdateTimedEffects` 800922DC,
   `ApplyStatusEffect` 8003B178; owner `runtime:status`), the base body alone while nothing is live. 8 bytes per added
   status per CHARAPARAM in mod RAM; one order across both arrays (the game's running max starts at 1, so a first set
   gets 2); the data tick through `ChangeHp` (flag 2, or 0 with `can_ko`); `blocks`, `group`, `ends_on` and a hidden
   vanilla status's refused `Set`. No `tables.toml` row: `status.route` keeps `no_mod`.
6. **The item-effect side block, `acts_as` and mirror bits** (L3; step 5, `617039e`, in `1ec4731`). Seven runtime
   handlers (`SetStatusForDuration` 8009276C, `SetStatusDefaultDuration`, `ClearStatus`, `GetStatusValue`,
   `GetStatusTimer`, `CharaParam::Update`, `CharaStateFx::Update` 80082BE4) and the events `status.fx_before` /
   `status.fx_after`; an added effect without `duration` gets the game's 900 frames; `acts_as` answers every
   `GetStatusValue` caller but `CharaStateFx::Update`'s loop, so the vanilla slot's particle, icon and end path stay
   off; mirror bits are ORed in after the game's code and taken out before its next call. P225 (`83e4418`, in
   `9bcfcda`): `mirror` may not name `AttackMain`'s 0x80 / 0x800.
7. **Appended item and hazard types** (L7; step 6, `161a5ce`; merged with step 8 in `7998a87`). Records behind the 117
   rows of the `item.type_records` copy and hit rows behind the 225 of `item.hit_types` (attack copies in mod RAM with
   the content's `attacks`); the count spaces of `registry::PlanWords` widen 80126040 / 80124800 / 801260A0 (0x75 ->
   0x78, 0xE1 -> 0xE6 with `item-add`); `item.find_hit_type` on `FindInfo` 801248EC (runtime tier, internal); model
   keys 0x29-0x2F and motion keys 9-0x1F, the models composed into the 62 stage packs with the vanilla item set (not
   `db5_a`, `dbg5_0`). The design's `item.types` action on `LoadStageTable` is not built: the records are data (L7).
8. **Based items and the `remap` quirk** (L8; step 8, `35a3648`, merge `7998a87`). The translator's `test = "remap"`
   (key `object_type`, `flag = "base"`): a compare or subi of a register with an immediate 0x1000-0x12FF reads
   `base_of(id)` from a 0x10000-halfword table in the tables region (entry 0 the identity), so a based type takes its
   base's case in every switch and test. The census (check-tables `RemapCensus`): 283 instructions, 89 rows, 71
   rewritten (231 instructions: 215 compares, 16 subi switches) and 18 kept; `mods/object_remap.*` writes the bases.
   P226 (`8bf7ddf`, merge `b59d634`): the remap table 0x818F45A0 (+0x20000) and step 9's bit table 0x819145A0 (+0x2000)
   are disjoint; P227 (`d14ea48`, merge `2d3a11f`): `item-types-identity` compares rows, not random drop counts.
9. **Extended supports in battle** (L11; step 9, `ab6bec9`, merge `b59d634`). `content/supports/<name>/support.toml`
   (`base` required, `vanilla:kjg` refused; `files` a whole pack or `{ from, edits }` with the mod's `.spd`); the object
   type is 0x203F + (id - 0x40) (`supports::ObjectType`, no ids.toml row), the canonical code `s<id>`, the pack
   `support/s40.pac` with every entry's key 3 retyped; `support.entry` / `support.object_type` rows; the eight R10e
   `support_actor` trees are rewritten to read an `object_type` bit table (TQ2; `TablesWords.BitTables`,
   `supports::FillActorFlags`); `p1support=<mod>:<name>` and the force `support:p<n>` (`SpawnSupportActor` 80041A3C).
   P229 (`2e42bec` + `9974417`, merge `1977f72`): `tools/build.ps1` rebuilds a stale translator.
10. **Status hook points and `opga.status`** (step 7, `7955465`, merge `30a93a1`). `status.get`, `status.set` /
    `status.clear`, `status.from_hit` (phased), `status.applying` (veto), `status.applied` / `status.ended` (with a
    cause), `status.tick` (provider; L4's hide-and-run of `UpdateTimedEffects`, proven by `status-script-identity`);
    vanilla edits of `duration`, `tick`, `scaled_by_stat` run through them; capability `status`. Fired by step 4's
    wraps (no adapters, `points::BindStatus` from `mods::Boot`).
11. **Status behaviour** (step 10, `515b72a`; merged with step 11 in `9bcfcda`). `status.speed` (a factor of
    `GetMoveSpeedRate` 8002FE40's rate, not of the distance), `status.input` (`RemapInput` begins at 80034844;
    `input.rotate` = bit 4 plus the runtime's angle), `status.contact` (in the `ResolveHitResult` handler),
    `status.environment` (`ends_on = ["water"]`), `status.cleanse`, the AI mirror bits (`ai = { mirror }`), on
    `status.fx_after`. P232 (`d2bbe9c`, branch `mod-p9-fixes`, not yet merged) corrects the step's notes (water,
    mash flag, cleanse, contact, speed).
12. **Item-effect filters** (step 11, `b5c2a91`, in `9bcfcda`). `item_effect.get` / `set` / `clear`
    (`opga.status.effect_*`), `item_effect.applying`, `item_effect.mirror`, `item_effect.guard_break`,
    `item_effect.armor` (`TryArmorAbsorb` 8003E220), `item_effect.free_skill` (`AttackCheck` begins at 80033CAC),
    `item_effect.can_guard` (`GuardMain` begins at 80031C20; the guard is the analog R). P239 (`51bb82c` + `7b58230`,
    branch `mod-p9-fixes`, not yet merged): the veto no longer denies `CheckCommand`'s grab answer 0x30.
13. **Item behaviour** (step 12, `9e68813`, P211 `55686a9`, merge `d663cfb`). `item.callback.*` and `item.event`
    (an init thunk in the type's row of the `item.type_records` copy takes over the object's words and event handlers;
    P211: the game's own `RemoveHandler` / `SetHandler` are mirrored), `item.touch` (data: heal, gauge, item effect,
    status, coins, support), `item.use`, `item.pickup` / `item.picked_up`, `item.release` (mode, speed),
    `item.damage`, `item.break`, `item.ai`; `opga.item` (`get`, `held`, `release`; capability `item`).
14. **The look** (step 13, `78ee19f`, P212 `b4fe12e`, merge `475b1a7`). `look = { tint, particles, model,
    model_parts, icon }` and `sound = { start, end }`: the tint a runtime handler of `UpdateTint` 800822DC by priority
    against the game's modes (P212: a defined 30-frame fade back when a look tint ends), particles and models in
    BattleEffect slots on vanilla banks (L5), mod models at the free common numbers 4, 8, 9, 0x2D, 0x2E composed into
    `battle/battle.pac`; points `status.tint` (filter) and `status.look` (provider).
15. **The runtime HUD layer** (L6; step 14, `f13b7ee`, merge `1ec4731`). RQ11 settled: the game draws no status or
    item-effect icon (`BtlWndChrMan::Draw`'s list at block +0x3C is the win marks; P228 `6ac8b01` corrects the note), so
    the layer draws every icon a mod gives (`look.icon` PNG, providers `status.icon` / `item_effect.icon`) in a row
    under the skill gauges, hidden while the windows slide out.
16. **Spawning and appear lists** (L10; step 15, `1ae4603`, P242 `bced2d0`, merge `ba80d65`). `appear` rows and
    `content/items/appear.toml` removes applied in the `StageTable::SetData` 80129AA8 wrap to entries 0-2 (adds into 0
    and 1, the capacities A 4, B 8, C 8); `[training] items = "entry0"`; points `item.appear`, `item.drop_level`,
    `item.odds_blend`, `item.spawning` / `item.spawned`, `item.contents`, `item.can_spawn`, and the actions
    `item.spawn` / `hazard.spawn` (`opga.item.spawn`, `spawn_hazard`). P242: `SetData` runs on the stage loader's
    thread (its site row says `thread = "job"`), so the script points run at the next `SetDropLevel` on the game fiber.
17. **Support pages and the chart icon** (step 16, `5a18127` with P223, merge `5ac7a42`). Runtime lists of visible
    extended supports on the character select's All Support list (Z steps the ring, an indicator), `[support] icon`
    and `[unlock] default`, the provider `support.icon` for the names and the Command Chart's support row. P223: no
    group 5 index is taken (an extended row uses its base's picture indexes and keyed sprites).
18. **Cases made reproducible** (P240 `006a6e1`, open while `support-identity` is reworked): `item-type`,
    `support-add` and `support-identity` run with both fighters idle on Eden Rock day (0xC) and `seed:1@frames=1`.
    Phase 6 cases fixed during phase 9: P230 `voice-set` and P231 `costume-picker` (`084865d` / `87df1c4`, merge
    `8f5e8b1`). P233 (`opga_script_api_tests` on a fake clock, `7017251`) and P246 (private temp folders in the unit
    tests, `1bf8b12` / `ff16af2`) are on `mod-p9-fixes`, not yet merged.
19. **Checks.** New ctest programs `opga_status_tests`, `opga_item_effect_tests`, `opga_support_tests`,
    `opga_status_behaviour_tests`, `opga_status_look_tests`, `opga_status_hud_tests`, `opga_support_pages_tests`;
    headless cases `registries-status`, `spd-tool`, `hud-icons`, `support-pages`, `status-look-report`; the game cases
    `force-*`, `status-*`, `effect-*`, `item-*`, `support-*`, `chart-support-icon` and **`guard-items`** (the guard
    build with `item-add`, `status-add` and `support-add` on `item-type`'s two entries and `support-add`'s, 0 misses).
    After step 16: check-tables 571 / 571 (282 quirks: 251 rewritten, 31 kept; 537 instructions; one remap and one bit
    table; region `0x81800000` +0x1165A0), check-sites 436 / 436. Each step ran the fast tier; the phase tier ran once
    in step 17 (ledger P216, `docs/mod-system-phase9.md` step 17).
20. **Supersedes** (P241). Three statements of earlier as-built sections no longer hold:
    - 17.10 item 4: a fighter's `supports` are no longer "at most 6 vanilla supports": since step 9 any entry of the
      support registry, extended ones included (`mods/chara_content.cpp`, the check "is no entry of the support
      registry"); the limit of 6 stays (`kMaxOwnSupports = kOwnSupportWords - 2`, `mods/chara_content.h`). 17.10 item
      20's "extended supports (phase 9)" is items 9 and 17 here.
    - 17.8 items 13 and 24: the 8 `object_type` trees are no longer kept as code and did not come with phase 6: since
      step 9 they are rewritten `tree` rows with the flag `support_actor` (`projects/opga/tables.toml` section R10e);
      there is no `object_type` registry, an extended support's type is a function of its id (item 9).
    - 17.7 item 20: `treasure.voice_group` did not come with phase 6: 17.10 item 20 moved it to phase 8, deferred
      (no wrap of `GetWaveGroupId` 801F15E0 in `projects/opga/sites.toml` or the runtime).
21. **Not built, still design.** Luau bindings of `status.tint`, `status.look`, `status.icon`, `item_effect.icon` and
    `support.icon` (C++ and bundled owners only); mod particle files (L5: BattleEffect holds 14 banks, all bound; a
    larger work and a `.ptc` writer are a later piece); more than 7 item models per stage pack; a vanilla item's
    `model` / `motion` / `attacks` edit (a warning); the item keys `use`, `life`, `uses`, `contents` (kept, no
    reader), debris and the break sound, `item.ai` for `SeekRecoveryItem`; adds into appear entry 2 (the special-game
    entry, phase 8) and `item.appear` for a table loaded between two round starts; a mouse-menus view of the support
    lists and a support portrait of its own (group 7 keeps the base's); a runtime `support.toml` compiler (item 4).
    The n-bone skin group of the model composer (R3d) is not phase 9's: it belongs to the FBX to `.gmf` converter
    (ledger P243). Deferred with phase 7: the adventure item rules and conditions, belongings and ITM for extended
    entries, `adventure.party_supports`; with phase 8: `item.box_rain`, the special-game drop entry, the Treasure and
    Card support pictures, direct entries for the Tournament and the Arena. Not covered by a run: contact passing,
    water and the cleanse (unit tests only, 18.2), `item_effect.free_skill`, `guard_break`, `mirror` and `applying`
    beyond the pass-through, the Luau `effect_set` / `effect_clear`, a second human picker's support list.

## 18. Implementation plan

### 18.1 Phases

| Phase | Delivers | Needs |
|---|---|---|
| **0. Substrate** | `sites.toml`, translator and `check-sites`, Hook Hub, tiers, integrated fixes and bundled mods ported, old system deleted (section 17.3) | runtime and translator only |
| **1. Frame** | mod discovery, manifest, order, Mods page, report, set-hash cache, aurora texture layers per mod, whole-file `files/`. Done 2026-12-31, as built in 17.5 | phase 0 |
| **2. Data** | composed `oga2.apf` / AFS / nxd, pack entry edits, table schemas for documented tables, remove (hide) for menu entries. Done 2026-12-31, as built in 17.6 | R1 |
| **3. Scripts and services** | Luau host, thunk pool, mod RAM, text service, sound service, options, first user hook points (battle, menu lists, stage music, AI level). Done 2027-01-01, as built in 17.7 | R6 (settled; the macOS run R6f is a check in 18.2) |
| **4. Saves and ids** | registries with extended ids, `tables.toml` and table relocation in the translator, widened bounds, quirk flags, the extended record, mod save store (including the owned bits of extended costumes as store fields, 12.2.8), sanitising. Done 2027-01-01, as built in 17.8 | R5 |
| **5. Stages** | reskinned stages, scripted stage slots, gimmicks, stage select pages. Done 2027-01-01, as built in 17.9 | R4 for new collision (R4b, R4d settled in phase 5) |
| **6. Characters** | fighters with their own ids and optional bases, file roles, voice sets, AI providers, command chart, character select pages; costumes for any fighter with the `costume.*` hook points, the five-slot row readers (`fighter.model`, `fighter.head_offset`, `fighter.part_records`, `fighter.costume_branch`) and the scrolling pickers (12.2.8). Done 2027-01-01, as built in 17.10 | R2, R3, R5 |
| **7. Grand Adventure** | event rows, dialogue, conditions, rewards; then campaigns. Deferred by the user (2027-01-01) | R8 |
| **8. Modes and extras** | special games, arena, tournament, cards, treasure. Deferred by the user (2027-01-01) | schemas as documented |
| **9. Status effects and items** | status, item effect, item and hazard registries, side blocks for extended statuses, appended item types, the A.10 / A.11 hook points; extended supports (moved from phase 6). Done 2027-01-02, as built in 17.11 | R10, R11 |

**Open after phase 6** (what phase 6 answered is in 17.10: optional bases, canonical files, costumes of any fighter,
the pickers of the character select, voices, AI providers, the Command Chart and the character select pages; what it
left, with the phase that takes it):

- **Tournament entrant faces** (P220, phase 8): the entrant face index id + 0xBD (`801BA548`) of an extended fighter
  lands in the character pages' group 5 range 0xD5-0xF4; the Tournament roll itself is unit-tested only (no direct
  entry to the Tournament).
- **The party select** (P221, phase 7): Grand Adventure's crew screen does not show extended fighters, and its
  costume list (`adventure.party_costumes`, `80180214`) offers no extended costume.
- **Code-formed paths without an alias rule** (P193, phase 8): `tournament/<code>_champ_anim.pac` (`EnterResult`
  `8016647C`), `arena/<code>_%02d.pac` (`801D966C`) and the Treasure files (`gallery_s_`, `char_a_`, `bel_m_`,
  `voice_`, `%s/%s_%s_%s.pac`: `801DF088`, `801EC344`, `801F065C`, `801F0FF8`, `801F1FBC`); an extended fighter there
  opens missing files until each has a rule or a role.
- **Support name indexes** (P223): settled in phase 9 step 16 (17.11 item 17): an extended support row draws its
  base's picture indexes and the runtime answers the keyed name sprite, so no group 5 index is taken.
- **The Duck Race support class**: `character.support_class` is read only there (`Support::Init` `80123AC4`, battle
  type 0x10); its wrap is unit-tested, no run reaches it until the Duck Race has a direct entry (phase 8).
- **`ReleaseFighter` timing**: `fighter.special.release` did not run within 1.5 s of `battle.end` in a Versus case
  (every vanilla Release word is 0); when the game releases a fighter after the battle is unread.
- **`SuspendForStageSelect`** (`801C1218`): the character select is always suspended, not destroyed, when the stage
  select opens (801AE330 calls `SuspendForStageSelect`; docs/mod-system-phase5.md RQ8, `mods/test_entry.cpp`). Open is whether the
  runtime character pages' texture groups 0x48 + i are closed or kept across that suspend: their close in
  `ReleaseResources` is not checked by a case, and a Restart back from the stage select onto a runtime page was not run.

**Open after phase 9** (what phase 9 built is in 17.11; what it left, 17.11 item 21):

- **Phase 7 and phase 8 rows of statuses, items and supports**: the adventure item rules, belongings and ITM,
  `adventure.party_supports`; `item.box_rain`, the special-game drop entry (appear entry 2), the Treasure and Card
  support pictures, the Tournament and Arena entries.
- **Luau bindings** of `status.tint`, `status.look`, `status.icon`, `item_effect.icon` and `support.icon`; mod
  particle files (a larger BattleEffect work and a `.ptc` writer); more than 7 item models per stage pack.
- **Unmerged fixes**: P232, P233, P239 and P246 are verified on branch `mod-p9-fixes`; P240 (`support-identity`) is
  being reworked.
- **Checks without a direct entry**: contact passing, water and the cleanse of status behaviour (unit tests only;
  18.2).

### 18.2 Reverse-engineering tasks (Ghidra project `opga`, results filed in the vault)

A closed record (2026-12-30). The tasks were worked through by the research loop in
[mod-research-loop.md](mod-research-loop.md), which holds their ledger points and the tasks found on the way; R1 and
R5 are split there into R1a-f and R5a-ah. The user then trimmed the list to the tasks the design needs and stopped
the research. Status: **settled** (the answer is in the body and on the vault page the row cites), **dropped:
trimmed** (left out by the user; what the design needs from it is a check below), **dropped: memory is not a limit**
(it only measured a vanilla budget, section 11), **blocked: needs macOS**.

| Task | What | Why | Status |
|---|---|---|---|
| R1 | FSM writer: node table layout and whether the mount takes a stored node table; AFS writer | composed archives (6.2) | settled (as R1a-f / R5a-ah) |
| R1c | boot heap and stack headroom of the `oga2.apf` mount (`80252FB0`, vault: references/fsm) | limits of the composed `oga2.apf` (6.2) | settled |
| R1d | callers of the bank readers `801552B4` / `80155440` (vault: references/fsm): slot index and any bound by the vanilla slot count | appended `.nxd` slots (6.2, 12.5) | settled |
| R1e | runtime check of the boot headroom of the `oga2.apf` mount: heap 1 free bytes after `PrjRoot::Create` `80072B38` and the stack low-water mark of the walk `802520C0` (vault: references/fsm, "Boot headroom") | limits of the composed `oga2.apf` (6.2) | settled |
| R1f | `.nxd` index sources: the speaker test in `8018A7AC`, the gallery table `0x80318988`, the card constants `0x803FD1F8`-`0x803FD204` (vault: references/fsm, "Readers and slot indexes") | appended faces, gallery pictures and cards (6.2, 8.3) | settled |
| R2 | `_ap.bin`, `_param.bin`, `_status.bin`, `_firearm.bin`, the `_d` pack | moveset schemas (12.2.3) | settled |
| R2a | `_ap.bin` event fields of classes 1 move, 2 turn, 3 sound, 4 effect, 7 branch, 9 state, 0xA camera, and the reader of an action's 0x20-byte record table (vault: references/moveset-files) | `moves.toml` names every field (12.2.3) | settled |
| R2b | `_status.bin` fields +0x00, +0x02, +0x24-+0x36 and the id lists, `_usehitefc.bin` fields and reader, code users of attack records no script uses (vault: references/moveset-files) | `status.toml`, `hits.toml` without `raw` fields (12.2.3) | settled |
| R2c | `_status.bin` fields with no reader found in the fighter code (+0x00, +0x02, +0x09-+0x0C, +0x0F-+0x11, +0x24, +0x2C-+0x31, the id lists +0xB4 / +0xF6), the `BattleSound` queue +0x60 / +0x64 reader behind sound time A / B (`PlayPositional` `800A6264`), the two `_usehitefc` variants (`PlayAttackEffects` `80053188`) (vault: references/moveset-files) | `status.toml` without `unread_` fields, `hits.toml` (12.2.3) | settled |
| R2d | `_param.bin` attack-record fields still raw (+0x12-+0x1F, +0x28-+0x44, +0x48) and their readers in `ApplyHit` `8003B3F0` / `OnHitReceived` `8003C3C0` (vault: references/moveset-files) | `hits.toml` without `raw` fields (12.2.3) | settled |
| R2e | damage-work flags 0x400-0x80000 and work +0x54 that `DamageMain` `8003EA30` sets from attack record +0x0C / +0x40 / +0x4C, their effect in the reaction handlers of table `0x802EDEC8`, and the readers of the vanilla +0x48 values 0x2000N (vault: references/moveset-files) | `hits.toml` names every bit of `ext_flags` / `flags2` (12.2.3) | dropped: trimmed |
| R3 | `.gmf` and `.gaf` writers | new models and animations (12.2.2) | settled |
| R3a | runtime check of writer-built models and animations: a canonical-layout `luf_1p.gmf`, an edited and an added skinned object, a new `.gaf` sequence; the skin limits of `LMSkin::Relocate` `802D4C98`, `LMSkin::CreateInstance` `802D4EF0`, `LMSkin::InitLockedCache` `802DAD64` (vault: references/model-formats) | model composer (12.2.2) | dropped: trimmed |
| R3b | fields the R3 writer copies unread: object flags and `LMDisp::SetRenderState` `802D1E30`, texture-state bits 16-23, `.gaf` bit 0x8 and colour, n-bone skin groups (`LMSkin::TransformAccumulate` `802DB708`) (vault: references/model-formats) | composer sets them from model data (12.2.2) | settled |
| R3c | the R3 reference reader / writer moved from the scratchpad into a durable tool | composer, census (12.2.2, 6.2) | settled |
| R3d | runtime check of composer-set model fields: composed object flags draw with the GX state `LMDisp::SetRenderState` `802D1E30` / `LibObj::DrawNode` `802C1620` predict, and an n-bone skin entry (`LMSkin::TransformAccumulate` `802DB708`) skins like its two-bone equivalent (vault: references/model-formats) | n-bone groups and composed flags in the model composer (12.2.2) | dropped: trimmed |
| R4 | stage geometry and collision data, hook slots 9-17 | new stages (12.3) | settled |
| R4a | stage setup and object-type files: `.obj_reg` object records (0x588 bytes from +0x780, sub-blocks by kind byte +0x136 in `Stage::RelocateObjectRecords` `8005FC14`), appear entries, return points, `.obj_typ` (vault: references/stage-collision) | a full `.obj_reg` writer (12.3) | settled |
| R4b | collision fields R4 did not trace (cell +0x02 / +0x0C / flags, face flag 0x80 and kind 4, per-vertex records, the method `HitBody::SnapToGround` `8012E520` asks for) and a runtime check of a generated `_hit.hsd` (vault: references/stage-collision) | the `hsdc` collision tool (12.3) | settled (phase 5 step 7: `tools/hsdc.mjs`, 17.9 item 10) |
| R4c | readers of the stage setup fields R4a left open: `.obj_reg` header +0x10, +0x138, +0x140, +0x560, floats +0x680-+0x76F, word 1, appear entry +0x00 / +0x10, record +0x73, effect +0x0D / +0x0F / +0x44, cue flag 0x40, camera-hit +0x24 / +0x25, the +0x24 blocks of types 0xA9 / 0x29B (init callbacks from `StageObjType::SetCallbacks` `801252F4`), `.obj_typ` +0x74 / +0x88, the record-count bound (vault: references/stage-setup-files) | named fields instead of base-stage copies in the `.obj_reg` writer (12.3) | dropped: trimmed |
| R4d | runtime check of a composed `.obj_reg` / `.obj_typ` (added object and type record, new node name and camera-hit block, moved tail) through `Stage::RelocateObjectRecords` `8005FC14` and `Stage::BeginRound` `8005D9B4` (vault: references/stage-setup-files) | the stage composer (12.3) | settled (phase 5 step 6: `tools/objreg.mjs`, new types 0xF80-0xFFF, 17.9 item 9) |
| R5 | **id-site audit** into `projects/opga/tables.toml`: every per-id table (address, stride, rows) with every instruction that forms its address and how (lis / addi, SDA offset, loaded pointer); every compare or loop end against 0x18, 0x14, 0x36, 5; every hard-coded test of one id; every per-id array and id field of the save record; the width of each id field | extended tables (8.3) | settled (as R1a-f / R5a-ah) |
| R6 | pointer range checks against MEM1 in SDK and game code; heap free path | mod RAM (11.3) | settled |
| R6a | thunk pool placement: confirm no guest code reads bytes at, masks or converts a callback pointer it calls (OSCreateThread entry, alarm / DVD / CARD / AR callbacks, task tables); outcome: none does, the pool sits inside mod RAM at `0x81FFC000` (9.5; vault: entities/main-dol-layout) | thunk pool placement (9.5, 11.3) | settled |
| R6b | battle heap 5 and its ARAM copy: when `Battle::RestoreHeapFromAram` `80052664` and `FlushAndResetHeap` `80052638` run, and whether blocks the battle took from slot 15 (or the mod heap, slot 14) stay valid or leak across that copy (vault: entities/main-dol-layout) | `heap.alloc_failed` in battles (11.3) | settled |
| R6c | runtime check of the mod RAM mapping: three regions on the MEM1 store at `0x01800000` / `0x81800000` / `0xC1800000`, a texture, a sound buffer and a DVD read placed there, on Windows and macOS (`guest_flat_memory_macos.cpp`; vault: entities/main-dol-layout) | mod RAM (11.3) | settled |
| R6d | the secret-attack swap of heap 5 (`Battle::UpdateSecretAttackSequence` `8004C834` states 5-0xC, vault: entities/main-dol-layout): which tasks, threads and hook points still run while heap 5 holds scene data and whether they touch heap-5 objects; whether the vanilla scene leaves slot-15 blocks allocated at state 0xC | `heap.alloc_failed` and hook points during the scene (11.3, 9.2) | settled |
| R6f | the mod RAM check of R6c on macOS: the prototype (worktree branch `research/modram`) built there, `opga_mod_ram_tests` and a run with `OPGA_TEST_MODRAM=1` (`guest_flat_memory_macos.cpp`; vault: entities/main-dol-layout, "Pointers outside MEM1") | mod RAM on macOS (11.3) | blocked: needs macOS |
| R6e | runtime check of the secret-attack swap (`Battle::UpdateSecretAttackSequence` `8004C834`): slot-15 blocks the scene takes in states 5-0xB and still holds at state 0xC, pack load jobs aimed at heap 5 in flight at state 5, fighters and battle work +0x410 / +0x414 outside heap 5 (vault: entities/main-dol-layout) | scene leftovers and the window rules (11.3) | dropped: memory is not a limit |
| R7 | MusyX `.hd` / `.bd` bank format | new sound effects (11.2) | settled |
| R7a | runtime check of the MusyX ARAM headroom per scene: the sample top `0x803F8D64` against the stream-ring bottom `0x803F8D68` (`aramStoreData` `8024ED40` has no bound check) in a 4-player battle with the largest fighter banks, stage and supports (vault: references/musyx-banks) | mod bank budget (11.2) | dropped: memory is not a limit |
| R7b | where a mod MusyX bank is pushed and popped (resident next to `main/base.pac` or per scene; `SoundBank::PopGroup` `80231520` pops in stack order), occupancy of the 32-entry table `0x80369D00`, and the packed-word sources of stages, supports and treasure voices (vault: references/musyx-banks) | loading mod banks (11.2, 12.4) | settled |
| R7c | the resident mod bank (push and `SoundRes::SetResident` `8023280C` after `oga2_base` in `PrjRoot::Create` `80072B38`, heap 1 cost), A.17 rows `treasure.voice_group` (`GetWaveGroupId` `801F15E0`) and the resident bank, the `SoundBank::PopGroup` `80231520` `ClearFxBase` fix, a runtime check of an out-of-order release (vault: references/musyx-banks) | resident bank, pop fix (11.2, 12.4, A.17) | dropped: memory is not a limit; its A.17 rows and the 9.6.1 fix are in the design, the release run is a check below |
| R8 | event-row column widths and value ranges, condition and bonus id ranges, campaign hard-coded sites | Grand Adventure (12.5) | settled |
| R9 | getters of the Options settings other than Auto Save (`80073CE0`, vault: entities/top-menu): sound, rumble, screen offset | `settings.read` (A.7) | settled |
| R10 | statuses and item effects: what item-effect slots 0-9 do in the fighter code, names and behaviour of statuses 0xC, 0xD, 0xF, 0x10, which supports carry which hit type (fighters: done by R2, vault: references/moveset-files), the particle banks 100 / 0x65 / 0x6A / 0x6F and model 0xD, the HUD icon pictures, the stat pair of `GetDamageStatFactor(..., 6)` (vault: entities/status-effects) | statuses and item effects (12.8) | settled |
| R10a | item-effect slots 4-9 in use: what sets slot 9 (free support call; `AttackMain` `80032708` only re-sets it), which move scripts use state commands 0xC (slot 4) and 0x14 (slots 5-7) and `CmdBranch` condition 0x1C (vault: entities/status-effects, references/moveset-files) | `item_effect` registry (12.8, A.10) | settled |
| R10b | hit types of supports and other non-fighter attacks (support packs `support/*.pac`), the sources of statuses 0xC, 0xE, 0xF, 0x10, the object kinds that give type 6 and the fire patch's type (vault: entities/status-effects) | `status` registry (12.8) | settled |
| R10c | runtime check of particle bank 0x6A (stage file from `80062E00` against player 2's second fighter bank from `UpdateLoad` `80023228`) and of particle 3 of each stage's `<stage>_efc.ptc` (frozen shell, `800842C0`) (vault: entities/status-effects) | effect resources (12.8) | dropped: trimmed |
| R10d | support data `<code>.spd` (`support/*.pac` entry type 0x28): header, the tables at +0x195C / +0x1960, part records (0x5C bytes, +0x1964), action records (0x30 bytes, +0x1968; `Support::GetActionParamId` `8011A7E4`), launch block (+0x1970) and a byte-identical writer; the attack records (+0x196C, the item layout) are known (`Support::OnCreate` `801243F0`; vault: entities/status-effects) | new supports with own attacks and statuses (12.2.7, 12.8) | settled |
| R10e | object types of extended supports: the five free types 0x2002, 0x2022, 0x2023, 0x2025, 0x2029 of the pairs `0x8030E6B8`, or the eight `cmpwi 0x203B` tests widened (`Support::UpdateAction` `80122BB4`, `UpdateActionObjects` `8011BB8C`, `OnObjectEvent` `8011CDE0` ...) and the lone `cmpwi 0x2000` sites (`GetIconTableEntry` `8011A84C`, `StageObjType::SetupSupportEntries` `801258DC`, `StageUnpac::UnpackStageModel` `8012B054` ...) checked for types from 0x203C (vault: entities/support-data) | the support registry's object type, `tables.toml` rows (12.2.7, 8.3) | settled |
| R10f | `.spd` fields with no reader (header +0x00, +0x1940, +0x1950; state +0x06, +0x0E; effect-command actions other than 7, cue trigger 7; effect +0x0D / +0x0F / +0x44), the `Support::OnObjectEvent` `8011C7BC` event cases of effect triggers 1 / 5 and cue +0x0D, and a runtime check of a support written by `programs/ModResearch/r10d/spd.py` with an added state, attack record and node name (vault: entities/support-data) | `support.toml` fields a mod may set (12.2.7, 12.8) | dropped: trimmed |
| R11 | items: a type-id range no stage type uses, adding item models to every composed stage pack, the input of the held use (`HeldItemUseMain` `8002AFC8`), the Box Crusher box types, the coin bytes of the appear entries (vault: entities/battle-items) | new items (12.8) | settled |
| R11a | more item resources per stage: whether a second stage-pack job (a shared mod item pack with the handlers of `LoadStagePack` `8012C0FC`) runs at load time, whether model slots 0x1A6-0x1C5 and motion slots 0x194-0x1A3 are free in every battle, or whether the model bank (config `0x8033BF78`) grows with `ReleaseStageData` `8012BA74` extended (vault: entities/battle-items) | more than 7 new item models per stage (12.8) | dropped: memory is not a limit |
| R5g | the per-character table `0x802E97F4` (0x2D0-byte rows, read with the model numbers by the part-visibility functions, vault: references/character-ids): layout, rows, sites | extended tables (8.3), new fighters (12.2) | settled |
| R5h | id-keyed code the relocation map cannot rewrite: per-id arrays inside objects (`LoadCostumePac` `801BA3C8`, vault: references/character-ids), jump tables on an id, unrolled loops, bases passed between functions; the hook that replaces each | `[[unmapped]]` rows (8.3), hook sites (9.1) | settled |
| R5i | `1 << id` mask census: every `slw` whose shift is a character id and the `and` that tests it (`BuildBattleParam` `80070EBC`, `InitDefaults` `8007665C`, `CollectEntrantMasks` `80070988`, vault: references/character-ids); `slw` uses the low 6 bits, so decide whether extended ids start at 0x20-0x3F (masks read 0) rather than 0x40 (masks read the bit of id - 0x40) | ids (8.2), `mask` quirks (8.3) | settled |
| R5j | completion of the character audit: interior offsets of the `0x8030`-`0x8035` tables, `li` / `mtctr` loop counts, the bounds marked "context" and the unclassified `cmpwi 0x18` (`8000F26C`, `800930FC`, `80149840`, `80149864`, `801F463C`, `80118D90`), `CharaStateFx::Update` `cmpwi r0,0x3` pairs (`8008397C`), the switch at `800DE814` (vault: references/character-ids) ; a sweep of `cmplwi` single-id tests on fighter id fields (the `cmpwi`-only search missed the four CharaStateFx tests)| `tables.toml` (8.3) | settled |
| R5k | completion of the stage audit: stage-id reads that bypass the getters `8005A67C` / `80060078`, the full id sets of the trees in the stage-object code (`800F84C8`, `80104AA4`), stage loop counts, interior table addresses, the battle-type case of each stage immediate in `Battle::Setup` `80051864`, the two camera rows past id 0x21 (vault: entities/stage-select) | `tables.toml` (8.3), new stages (12.3) | settled |
| R5l | completion of the R5c audit: interior offsets of `0x802EF508`, `0x8033CA90`, `0x80340120`; `li` / `mtctr` counts 0x36, 0x37, 0x13, 8 and 2; the card set loops; data words into the hit-type records `0x80340120`-`0x80347C2C` and the item types `0x80307DE8`; site or anchor for the six `0x80311180` sites; the Duck Race mount literals in `801ADA80` (vault: references/character-ids, entities/card-collection, entities/battle-items, entities/special-games) | `tables.toml` (8.3), supports, cards, special games, items (12.6-12.8) | settled |
| R5m | bounds over sparse id ranges: whether a widened bound is the id limit with hidden gap rows or a remap, and what each widened loop body does with a hidden row (characters 0x18-0x3F, supports 0x36-0x3F, stages); callers of `CharaStatus::Set` `800921F0` with status 0x13 (vault: references/character-ids, entities/status-effects) | widening rule (8.2, 8.3) | settled |
| R5n | campaign reader hooks: entries, prototypes and callers of the thirteen area-order readers behind the base `0x80314670` (`GetAreaIndex` `80179028` ... `LoadArea` `80189C04`), the unread `GetJoiningMember` branches `8017A06C` / `8017A200` / `8017A394`, the order of the captain lines `0x80317560`, `li` / `mtctr` counts and `cmpwi 8` in the adventure code (vault: entities/grand-adventure) | `adventure.campaign` providers (12.5), `[[limit]]` rows (8.3) | settled |
| R5o | character tables met by R5d: `0x80314670` (24 ids), `0x8031484C` (`BuildRoster` `8017E6E0`), `0x803175C4` / `0x80317624` (sound cues, sites `8018114C`, `80185F0C`) (vault: entities/grand-adventure) | `tables.toml` characters (8.3) | settled |
| R5p | password fighters with extended ids: the id width and bound of the password decode (`StateDecodePassword` `801BE9BC`, `SaveCharaSlot` `80073F2C`), whether a password can name an extended id (>= 0x20), the DATA cells 0x18-0x1B (`BuildCellList` `801BD518`, `GetCharaSlot` `80073F90`) (vault: entities/name-and-password, entities/save-record, entities/character-select) | password fighters in the sanitiser (13), new fighters (12.2.1) | settled |
| R5q | unlock notices: readers of the 192 notice bits at root +0x1A10 that `QueueNotice` `80071CD4` sets for `OnUnlock` `80076F2C`, how notice n becomes a message, picture or sound (vault: entities/save-record) | `record.unlock_notice` for extended content (8.3, A.6) | settled |
| R5r | body class of every widened id loop in `tables.toml`: position loop over an order table, id loop over relocated tables and record getters, or id loop writing a work array sized for 24 (`801AE274`, `BuildRoster` `8017E920`, `801DBA44`, `80161CD4`, `801C11EC`, vault: references/character-ids), with the allocation of each work object | `[[bound]]` `over` field and the work-array hooks (8.3) | settled |
| R5s | id field widths: sign-extending loads (`lbz` + `extsb`, `lha`) of character, support and stage ids and compares of a character id field with 0x1C-0x7F (vault: references/character-ids) | the extended ranges and the 0x7F cap (8.2) | settled |
| R5t | the crew status password of an extended crew member: what `BuildPasswords` `8017B8F4` and the line change `8017C1A0` show when `Password::Encode` `8007D294` gets an id of 24 or more, whether the scrolling band `8019ABE8` takes an empty line, and the hook that hides or replaces it (vault: entities/name-and-password) | no password for new fighters (12.2.1, 13) | settled |
| R5u | the notice window for extended notices: `SecretMsg::Draw` `801F3D00` positions, the loader callbacks `801F3B80` / `801F3B54` / `801F3B04` / `801F3AB4` (pack entry types 0x27, 0x24, 0x20, 0x21) and the texture group each fills, the entries of `secret_msg/char<id>.pac` (model 0x1E0, animation set 200, group 1 picture 0) (vault: entities/unlocks) | the `model` and picture answers of `record.unlock_notice` (A.6, 12.2.1) | settled |
| R5v | rows for the count and copy sites R5r met: `cmpwi 0xBD` `80162A3C` (support icon), `li r3,0x18` `801DF1B0` (`TreasureScrollMenu::Init` count), `li 0x18` / `li 0x1C` `801BD6CC` / `801BD6B0` (select cell count), `li 0x1B` `801DBC20` / `801DBC9C` (24 x 9 words), the tables `0x80317D18` (codes, `UnpacDyn` stack copy) and `0x803119C0` (sort keys, `PauseRecord::Init`); the `[[quirk]]` form for the 11 `split` bounds (two ranges in the character select, hook for the event bytes) (vault: references/character-ids) | `tables.toml` rows and quirks (8.3) | settled |
| R5w | work objects behind the `write` bounds: the fields after each 24-row array of the character select 0x39F78, pause record 0xD1C, Treasure Gallery 0x1E8, Treasure share block 0xD6C and party select 0x1909C works, whether each can grow in place or needs a side-block hook; the `TexMan` slot map for extended characters (slots id + 0xD / id + 0x11 reach the free pool from 0x30 of the table `0x803E3248`) (vault: references/character-ids) | work-array hooks and `[[limit]]` rows (8.3, 9.1) | settled |
| R5x | what the set of `IsCharaInFlagSet` `800736E0` (1 for ids 0-5, 7-0xF, 0x11, 0x13, 0x17) and the four output words of `CollectEntrantMasks` `80070988` mean, and who consumes them (`PickIntroVoice` `800991AC`, `SelectVoiceFromSet` `80077310`, other callers) (vault: references/character-ids) | named registry fields for `character.flag_set` / `character.entrant_masks` (A.17, 8.3) | settled |
| R5ac | the AI's tests of its own character: the compares of AI_MAN / AI status +8 with ids 3, 6, 8, 9, 0xA, 0xC, 0xD, 0xE (`80006988` ... `8001F590`) and the callers of the Kuro and Crocodile queries (`IsChara12CounterActive` `800939CC`, `IsChara9PartBit2Visible` `80093AB0`) (vault: references/character-ids) | `[[quirk]]` rows or `ai.*` hooks (8.3, A) | settled |
| R5z | signed bytes whose meaning is open: the tournament bytes +0x308-+0x30C / +0x3A4 (`Tour` `8016629C`-`8016C430`), the Card byte +0x358 (`801E89C0`), the `TreasureCharMenu` bytes +0xF8 / +0x110, `lha` +0xAA (`80010FBC`) and +0xD0C / +0xD48 (`801B1234`) (vault: references/character-ids) | whether ids from 0x80 can ever be used (8.2) | dropped: trimmed |
| R5aa | Appendix A rows for the hooks the R5j / R5o rows propose: `adventure.party_roster` (`BuildRoster` `8017E6E0`), `adventure.fighter_voice` (`StateSelectFighter` `80180EC0`, `StatePlayLevelUpVoice` `80185EC8`), `character.support_class` (`Support::Init` `80123AC4`), `treasure.character_wheel` (`TreasureCharMenu::Init` `801EF7A4`), and registry fields for the 18 new quirk flags (vault: references/character-ids) | hook catalogue (A), registries (8.1) | settled |
| R5ab | the site cross-check `audit_sites.py` on the other `tables.toml` sections: base - 4 anchors (`8017814C`, `8017832C`, `8016D818`, `8016CEE4`, `80174558`), entry instructions missing from the rows (the join tables in `GetJoiningMember`, `801A5A58`, `80177BCC`, `80175118`, the area order off `0x80314670`) and listed sites the scan cannot fold (`801260A0`, `8015DF68`, `8016CEDC`) (vault: references/character-ids) | `tables.toml` (8.3) | settled |
| R8a | direct readers of the adventure event table outside the getters `801896D4`-`80189BC8` (known: `SetupPortPanel` `8018E910`, `CalcRecordRate` `80170D5C`, `StateFinishLoad` `801884F0`, `StartEventScript` `80189450`) and the port fields map work +0x3A848 / +0x3A84C (vault: references/adventure-map-scripts, entities/grand-adventure) | the byte rule for compiled fields and `adventure.event_table` (12.5) | settled |
| R8b | per-area data of a new area and its key (area id or list position): port and area names, World Map positions and the flag `0x80317E8C` (`GetCharaListFlag` `801A6724`), condition texts, `route_data.bin`, `map_<x>_data.bin`, `buff/map/<letter>.pac` (vault: entities/adventure-map, entities/grand-adventure) | `areas/<letter>/` of a new campaign (12.5) | settled |
| R8c | area names of a campaign's areas on the sea map and in the World Map panel and their key (the chart picture is area id + 0x14, `DrawPointGrid` `80175E8C`), the effect of the World Map flag `0x80317E8C` (`GetCharaListFlag` `801A6724`), the word `BuildBattleRequest` `8019DE30` tests against 0x11 at `8019E5F8` (vault: entities/adventure-map) | `areas/<letter>/` names of a new campaign (12.5) | settled |
| R5y | the captain-count compares with 5 R5n left unclassified (KSAdvStream, KSAdvStatus, KSCapSel, the spout scene), each as a `[[limit]]`, `[[bound]]` or `[[unmapped]]` row (vault: entities/grand-adventure) | campaigns with more than five captains (12.5) | settled |
| R5ad | enemy groups and spawn points for new stages and Rumble content: the sources and width of the group index (special-game block +0xC, battle request +0x4C / +0x54), the readers of the group rows `0x8032AB08` / `0x8032B138` in `UpdateEnemySpawner` `80060ADC`, the spawn-point words of `0x80339940` (vault: entities/adventure-battles-and-rewards, entities/stage-select) | `stage.enemy_groups`, new stages with enemies (8.3, 12.3) | settled |
| R5ae | Appendix A rows for the hooks of R5k / R5l / R5v / R5w: `stage.enemy_groups` (`80062600`), `item.find_hit_type` (`801248EC`), `support.icon` (`8016202C`), `character.by_code` (`8019ACE8`), `pause.record_rows` (`80161B9C`), `treasure.gallery_rows` (`801DFA04`), `treasure.share_rows` (`801DB8B8`), `texture_slot` (vault: references/character-ids, entities/stage-select, entities/battle-items) | Appendix A, `tables.toml` (8.3) | settled |
| R8d | serving a campaign's area pictures: how `buff/adv_world_map.pac` (`KSAdvWorldMap::StateLoadArchive` `801775D8`, group 3) and `message/eng_message.pac` (`ConfirmMessage_Init` `801D67B8`, a free texture group per open) are loaded, and where the runtime can swap the pictures 0xC4 + area, area + 0x14 and 9 + area for the running campaign (file service per campaign, or the texture group after load) (vault: entities/adventure-map, entities/tutorial-and-messages) | `areas.<letter>.name` / `chart` of a new campaign (12.5) | settled |
| R5af | readers of the side-blocked arrays: every function besides the hooked `Init` that reads the 24-row arrays the side-block hooks own (pause record rows +0x24 / pointers +0xBC4 after `PauseRecord::Init` `80161B9C`; Treasure Gallery +0x18..+0x138 in `TreasureGallery::Update` `801DF088` and `LoadPicture` `801DDD8C`; share block +8 / +0x380 in `Treasure::Update` and the list draws; party roster +0x2CC4; `TreasureCharMenu` +0x38 / +0x98 / +0xF8 in its update `801EF530`) (vault: references/character-ids, entities/treasure-menu) | the reader lists of `pause.record_rows`, `treasure.gallery_rows`, `treasure.share_rows`, `adventure.party_roster`, `treasure.character_wheel` (A.14, A.17) | settled |
| R5ag | whether the battle request (map work +0x3B030) is cleared before `BuildBattleRequest` `8019DE30`: an event of type 1 without a group (`GetEnemyGroup` `80189A50` = -1) writes neither the group byte +0x4C nor the helpers word +0x54 (`StepApplyStageSetup` `8004F77C`) (vault: entities/adventure-battles-and-rewards) | the default a composed event without a group writes (12.3, 12.5 column 34) | dropped: trimmed |
| R8e | runtime check of the area-picture swap: records rewritten at `KSAdvWorldMap::SetupSprites` `80174E90` and after `ConfirmMessage::LoadTextureCallback` `801D5B74` show the runtime's picture, the record fields the draw path reads besides those `TexObj::AttachHeader` `802CC5F4` sets (+8, +0x14), no GX texture object cached, `TexMan::Close` `802CC228` leaves the runtime picture alone (vault: entities/adventure-map) | `adventure.area_pictures` (12.5, A.17) | dropped: trimmed |
| R5ah | the other per-row data of the side-blocked works: party select sprites +0x28C / +0x17A4 / +0x2C0 + 0xB4 i and words +0x80 + 4i of the 0x1909C work, the pause record name pictures 0x60 + id of group 0xB (`0x80311990`, `PauseRecord::Draw` `80161688`), the Treasure Gallery pictures 0x1B2 + id of group 0x14: extent, other readers, free room (vault: references/character-ids) | where `adventure.party_roster`, `pause.record_rows` and `treasure.gallery_rows` put the sprites and pictures of extended ids (A.14, A.17) | dropped: trimmed |

**Checks left for implementation.** What the trimmed and blocked tasks still owe the design, each a run in the game
or a short code check when the system is built; until then the fallback named in the body holds:

- **R3a**: a writer-built model and animation (canonical `luf_1p.gmf`, an edited and an added skinned object, a new
  `.gaf` sequence) loads, draws, skins and animates like vanilla; until then models are retextures and
  recombinations (12.2.2; vault: references/model-formats).
- **R3d**: composed object flags draw with the GX state `LMDisp::SetRenderState` `802D1E30` predicts, and an n-bone
  skin entry skins like its two-bone equivalent; until then the composer writes no n-bone group (12.2.2; vault:
  references/model-formats).
- **R4b** (settled in phase 5 step 7, 17.9 item 10): a stage pack with a `_hit.hsd` built by `tools/hsdc.mjs`
  collides like vanilla (`stage-collision`; 12.3; vault: references/stage-collision).
- **R4d**, with the **R4c** leftovers (settled in phase 5 step 6, 17.9 item 9): a composed `.obj_reg` / `.obj_typ`
  with an added object, type record, node name and camera-hit block relocates and creates like vanilla
  (`stage-gimmick-new`); fields with no traced reader stay base-stage copies (12.3; vault:
  references/stage-setup-files).
- **R2e** leftovers: the meaning of the damage-work flag bits behind `ext_flags` / `flags2`; until then `hits.toml`
  writes them as numbers copied from the base move (12.2.3; vault: references/moveset-files).
- **R10c**: which binding of particle bank 0x6A wins (the stage's file against player 2's second fighter bank) and
  whether particle 3 of every `<stage>_efc.ptc` is the same frozen shell (12.8; vault: entities/status-effects).
- **R10f**: a support rebuilt by `spd.py` with an added state, attack record and node name runs like vanilla (phase 9
  built the writer, `tools/spd.mjs`, and ran a retyped `.spd` with an edited hit type; no run adds a state); the
  unread `.spd` fields stay base copies (12.2.7; vault: entities/support-data).
- **Status behaviour without a direct entry** (phase 9 step 10, 17.11 item 11): `contact` passing a status by a
  melee hit, `ends_on = ["water"]` and the cleanse (fighter +0x64D8, Chopper's command 0x17) are unit-tested
  (`opga_status_behaviour_tests`); a game run needs a `training` entry on a water stage and a forced cleanse.
- **R6f**: the mod RAM prototype and `opga_mod_ram_tests` on macOS (11.3; vault: entities/main-dol-layout).
- **R8e**: the records `adventure.area_pictures` rewrites show the runtime's picture, the draw path reads no record
  field besides those it writes, and `TexMan::Close` leaves the picture alone (12.5, A.17; vault:
  entities/adventure-map).
- **R5ag**: whether the battle request is cleared before `BuildBattleRequest` `8019DE30`; until it is known,
  `adventure.battle_request` writes the group byte and the helpers word itself for every compiled row, so a mod event
  without a group never inherits the previous battle's helpers (12.5; vault: entities/adventure-battles-and-rewards).
- **R5ah**: where the per-row sprites of the party select, the pause record name pictures (`0x80311990`) and the
  Treasure Gallery pictures of extended ids go; the side-block hooks own them (A.14, A.17; vault:
  references/character-ids).
- **Costumes** (12.2.8). Settled in phase 6 (17.10 items 8, 9): the random pick `801B7850`, the Tournament roll
  `801BE6BC` and `LoadCostumePac` `801BA25C` have no array sized by five besides `GetCostumeFlags` (RQ4), the favourite
  `8014A470` reads the costume word only as a number, and the condition-0x21 branches of the vanilla motion scripts all
  test equality in four fighters, so the `costume.logic` default is the costume's base (RQ3); the picker scrolls by
  its own handlers, not by the Grand Adventure+ candidates. Still unread: the party select list `80180214` (phase 7)
  and the Treasure viewer Z `801ECB78` (phase 8); whether a save record field or the Grand Adventure party state holds
  a chosen costume (the accessors `80073C14`-`80076F0C`, vault: entities/save-record), which decides the sanitiser rule
  of 12.2.8 Saves; and which of `SetupFighter`'s callees read fighter +0x10, should a later hook want to change the
  costume word during `SetupFighter` (12.2.8 does not). Until then extended costumes are offered on the character
  select (and in its random pick and Tournament roll) only.
- **MusyX pop fix** (9.6.1): an out-of-order release of a mod fighter bank through `SoundBank::PopGroup` `80231520`
  keeps every FX base right with the fix (11.2; vault: references/musyx-banks). As built in phase 3 (17.7 item 21) the
  fix runs on a vanilla out-of-order release at the end of a Versus battle (three deferred pops drained in one call).
  Still open after phase 6: phase 6 built no MusyX bank writer (17.10 item 20, I7), so no mod fighter bank exists to
  run it with; a fighter keeps its base's `c` bank or ships a whole `c` pack.

## 19. Open questions and risks

- **Id-site completeness**: the audit R5 is settled (`projects/opga/tables.toml`, 8.3), but a site it missed would
  still read the vanilla table with an extended id. Developer builds log each load from a mapped table's vanilla range
  (8.3), so missed sites surface with their address; those logs decide when new content is safe to ship.
- **Heap budget**: modded packs larger than vanilla may not fit the game heaps; `heap.alloc_failed` falls back to the
  mod heap in mod RAM (11.3, settled by R6). Memory is not a design limit (section 11), so this is a report, not a cap.
  As built in phase 3 there is no mod heap (F15, 17.7 item 1): if a real mod set ever fails a game allocation, the
  fix is a larger or extra game heap (section 11), not a smaller mod.
- **Checks left for implementation**: the runs and code checks listed at the end of 18.2 (models, collision, stage
  setup, support files, the area-picture swap, the battle request clear, the MusyX pop fix, mod RAM on macOS). Each
  has a fallback in the body until it is done.
- **Modes without researched hooks**: the Arena rewards and card classes, the Tournament CPU-vs-CPU result and the
  Training CPU behaviours of 12.6 have no hook point in Appendix A yet; they get theirs with phase 8 (18.1).
- **Hook coverage is a release decision**: a mod that needs a hook point that does not exist waits for a runtime
  release. Appendix A is the starting set; requests go through the runtime repository.
- **Performance**: per-frame hooks (stage update, AI tick, fighter action frames) run Luau at 60 FPS with up to four
  fighters; budgets and per-hook timings make costs visible.
- **Existing community mods**: the Grand Adventure+ mod of another recompilation patches `main.dol` with added
  sections (shared recompilation vault, projects/opga). This runtime pins the retail DOL (`projects/opga/recomp.yml:17-19`),
  so such mods do not load; they would have to be rewritten as data, patches and scripts against this API.
- **Launcher**: STATUS I8 also asks for mods in the optional launcher; the launcher would write only `Config.toml`
  (`[mods] enabled`, `[paths] mods_root`; there is no `load_order.toml`, 17.5 item 1), and the game must keep starting
  without it.

---

## Appendix A. Hook catalogue by group

The hook points, query APIs and actions mods get, in seventeen groups: sixteen for mods (A.1-A.16) and the internal
hooks of the runtime (A.17). This is the complete catalogue: every hook point, provider, filter, list, veto, event,
internal wrap and record route the design names in sections 6-13, and every `hook` of `projects/opga/tables.toml`, has
one row here. A group is mostly one namespace (`battle.*`, `adventure.*` ...); a few entries sit in the group they
serve (`frame` in `scene`, `training.stage` in `stage`, `music.fade` in `sound`, `treasure.picture` in `menu`). A group
is the unit of the API version (section 15): it can gain entries in a minor release. Content that is data needs no
hook; each group names the registry fields a mod author sets instead (8.1).

| Group | Namespace | Entries | Covers |
|---|---|---|---|
| A.1 | `scene.*`, `frame` | 4 | scene flow, scene results, the frame |
| A.2 | `input.*` | 6 | controllers, host mouse and keyboard, bindings |
| A.3 | `menu.*`, `treasure.*` lists, `screen:<id>`, `support.icon` | 23 | menu lists, cursors, sprites, textures, dialogs, mod screens, pointer targets, Treasure and Card lists |
| A.4 | `select.*` | 4 | character, stage, support and captain selects |
| A.5 | `card.*` | 4 | memory-card tasks, their texts and follow-ups |
| A.6 | `record.*` | 4 | the game's save record, unlock notices |
| A.7 | `settings.*` | 4 | the game's own Options |
| A.8 | `battle.*`, `special_game.*` | 10 | damage, hits, clock, rounds, rules, special-game stages and mounts |
| A.9 | `fighter.*`, `character.*`, `costume.*` | 20 | fighter loading, variants, CharaSpecial, commands, actions, voices, gauge, support class, codes, costumes |
| A.10 | `status.*`, `item_effect.*` | 22 | status effects and item effects |
| A.11 | `item.*`, `hazard.*` | 20 | battle items, containers, hazards, item types |
| A.12 | `ai.*` | 5 | computer fighters |
| A.13 | `stage.*`, `training.stage` | 9 | stage hook slots, gimmicks, music, lights, random pools, enemy groups |
| A.14 | `adventure.*` | 28 | Grand Adventure rules, rewards, campaigns, map, party select, ending, credits |
| A.15 | `sound.*`, `music.*` | 3 | sounds and music |
| A.16 | `gfx.*`, `ui.*` | 5 | drawing, the menu pointer, live texture swaps |
| A.17 | internal (runtime only) | 41 | VFS, relocated getters, side blocks, record routes, sound service, mod heap (dropped in phase 3: F15, docs/mod-system-phase3.md), costume pickers and five-slot row readers |

Entries count table rows; a row may name several points of one kind (`battle.start` / `battle.round_start` / `battle.ko` /
`battle.end`).
Kinds are those of section 9.3; `action` is a curated game call (section 10.4), `query` a read-only view, `API` a
runtime service. **Added**: `first` = in the first set (2026-12-29); `2026-12-30` = added when the catalogue was
grouped to cover the runtime's own features; `2026-12-30 (Rxx)` = added from research task Rxx (18.2); `2026-12-30
(P99: ...)` = added in the final design pass from the research or section named. Every guest address and its meaning
is from the vault page in its row.

### A.1 `scene`: scene flow and frames

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `scene.change` | event | `8006D934` result routing; openers `0x8033B9B0` | entities/boot-and-title, entities/menu-index | first |
| `scene.result` | filter (phased; key: scene type) | `8006D934(root, child, result, data)`: the result a scene ends with, before the router turns it into the next {type, sub, arg} | entities/boot-and-title | 2026-12-30 |
| `scene.push` | API | root scene ring (+0xC) | entities/menu-framework | first |
| `frame` | event | main loop `8007F1C0` | entities/menu-framework | first |

As built in phase 3 (17.7 items 12 and 13): `frame` is a wrap of `Main::UpdateSoundListener` `8007F4BC`, called once
per pass of `Main::RunGameLoop` `8007F1C0` (at `8007F368`); it carries the action queue. `scene.change` takes its `to`
from a second wrap, `PrjRoot::StartNextScene` `80071DCC`. `frame`, `scene.change` and `scene.result` are bound for
scripts.

### A.2 `input`: controllers, mouse and keyboard

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `input.pad` | filter (key: port) | after the frame's controller read `80257BFC` / `80257F3C`, before the update processes: held, newly-pressed (pad 1 `80392438`) and repeat (pad 1 `80392440`) words and sticks; a filter may add or remove buttons for this frame | entities/menu-framework | 2026-12-30 |
| `input.button` | events `.press` / `.release`, query `held` | every host input as F10 > Controls names it: keyboard keys, mouse buttons, gamepad buttons; context: device, the port it drives, the GameCube control bound to it, and for a mouse button the pointer position; keyboard keys bound to no GameCube control only with capability `input_host` | host (section 10.5) | 2026-12-30 |
| `input.pointer` | query + events `.move` / `.wheel` | host mouse position, mapped onto the 512 x 448 frame and the 0-1 sprite plane; its buttons are `input.button` inputs | entities/menu-framework | 2026-12-30 |
| `input.bindings` | query | which key, mouse button or gamepad button drives each GameCube control of each port (F10 > Controls) | host (section 10.5) | 2026-12-30 |
| `input.device` | event | the device used last on a port changed (keyboard and mouse, a gamepad) | host (section 10.5) | 2026-12-30 |
| `input.capture` | API | keeps any host input from the GameCube control bound to it while the mod uses it (a click that picks a menu item does not also press that control; a key a mod screen uses does not reach the game) | host (section 10.5) | 2026-12-30 |

### A.3 `menu`: screens, lists, dialogs

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `menu.top` | list | KSTopMenu `801CF608` | entities/top-menu | first |
| `menu.grand_battle` | list | KSBattleMenu `801B04B4` | entities/grand-battle-menu | first |
| `menu.options` | list | Options `801D3324` | entities/options-menu | first |
| `menu.pause` | list | PAUSE_MENU_Init `80160CC0` | entities/battle-pause-menu-and-cheats | first |
| `menu.battle_settings` | list | KSBattleSet `801ACEC4` | entities/battle-settings | first |
| `menu.treasure` | list | Treasure `801DBD50` | entities/treasure-menu | first |
| `menu.adventure_map` | list | the Grand Adventure map menu (KSAdventureMenu, opened by B on the sea map `8018FF98`, input `801A15E8`): World Map, Status, Loot, Save/Quit | entities/adventure-menus | 2026-12-30 (P99: 12.1) |
| `menu.cursor` | event + filter | KSMenuCursor `801C29C0`, second list type `801C320C` / `801C35F8` / `801C3344` (used by `mouse-menus`) | entities/menu-framework | first |
| `menu.sprite_setup` | filter | `80193B80` / `80193AD8` | entities/menu-framework | first |
| `menu.texture` | provider (key: group, index) | `802CC200` texture record lookup | references/menu-texture-groups | first |
| `menu.confirm` | provider (key: id) | ConfirmMessage `801D67B8` | entities/tutorial-and-messages | first |
| `menu.music` | filter | KSSound `801C770C` | entities/menu-framework | first |
| `menu.open` / `menu.close` | event (key: screen) | a screen's tasks created in / removed from the task pool `80258090`-`80259B88` | entities/menu-framework | 2026-12-30 |
| `menu.update` | event (key: screen) | the per-frame process of each screen: KSMenuCursor input `801C19DC`, second list `801C320C` | entities/menu-framework | 2026-12-30 |
| | | character select `801B8FD4` | entities/character-select | |
| | | stage select `801C9CCC` | entities/stage-select | |
| | | Grand Adventure party select, Fighter page `80180EC0` | entities/adventure-menus | |
| | | battle pause, layout phase `8016046C` | entities/battle-pause-menu-and-cheats | |
| | | sea map `801A4AE4`, World Map `80176F10` | entities/adventure-map | |
| | | name input `8016F96C` | entities/name-and-password | |
| | | Treasure `801DB1F8`, `801ED520`, `801EF530`, `801DD12C`, `801DF088` | entities/treasure-menu | |
| | | Card Collection `801EB908` | entities/card-collection | |
| | | Arena opponent `801DA1EC` | entities/arena-mode | |
| | | card window update `801D62C0` | entities/memory-card-dialogs | |
| `menu.targets` | query | the selectable items of the open screens: index, rectangle on the 0-1 sprite plane (hit rectangle rules of both list types `801C29C0` / `801C35F8`), selected or not, whether the screen takes input this frame | entities/menu-framework | 2026-12-30 |
| `menu.pick` | action | moves a screen's selection to item i the way its own input does (same sound, same cursor motion; second list: `ListMoveVertical` steps), through a per-screen adapter in the runtime; queued and run before the next frame's update processes, so a screen's update never runs on a selection changed under it (the sea map's cursor glide `801A3B88` replaces its idle state for that frame) | entities/menu-framework, entities/adventure-map | 2026-12-30 |
| `menu.top.auto_save` | filter (bool) | the auto-save test on entering the main menu (state `801CE744`), skipped after the credits (`801CEC28`, work +0x10) | entities/top-menu | 2026-12-30 |
| `menu.special_games` | list | the Special Game select's 8 entries in a 2 x 4 grid (`KSSpgameSel::BuildGameList` `8017258C`); extended games on a runtime page | entities/special-games | 2026-12-30 (R5h) |
| `menu.card_sets` | list | the card sets the Card Collection album pages through: the two vanilla sets of `HandleAlbumInput` `801E9234` (set choice +0x33C); an extended set is a further page. The other Card menu functions with the set loops: `Card::UpdateLargeCardView` `801E75A4`, `DrawName` `801E7DD8`, `DrawPageTurn` `801E8028`, `DrawAlbum` `801E88D0`, `DrawCardCount` `801E99BC`, `UpdateState` `801EA450` | entities/card-collection | 2026-12-30 (R5h) |
| `treasure.picture` | provider (key: character, picture) | the Treasure Gallery picture of a character: `TreasureGallery::LoadPicture` `801DDD8C` reads `gallery_n.nxd` slot treasure order x 5 + picture; an extended fighter names its own picture. Also the belonging pictures of the Treasure Character page (`TreasureCharDataBelong::Draw` `801EFF70`: name 0x6F + n, description 0xD7 + n) | references/character-ids, entities/treasure-menu | 2026-12-30 (R5h) |
| `support.icon` | provider (key: support) | the support icon of a row of the pause menu's Command Chart: `CommandList` `DrawRow` `8016202C` (called per row by the chart's draw `80162E50`) draws TexMan group 0xB picture support id + 0x86 (`80162A38`), `cmpwi 0xBD` (`80162A3C`) turns ids from 0x37 into icon 0xBC ("none") and id 0x36 draws nothing (`80162A58`); the provider answers the picture of an extended support, `vanilla()` runs the base body | references/character-ids, references/command-charts | 2026-12-30 (R5ae) |
| `treasure.characters` / `treasure.music` / `treasure.gallery` | list | the Treasure lists: the Character wheel (order table `0x80318988`, built through the internal `treasure.character_wheel`), the Music list of 85 tracks (`801DD778`, stream ids `0x8031A9B8`) and the Gallery list (through `treasure.gallery_rows`); extended entries go on runtime pages (12.7) | entities/treasure-menu | 2026-12-30 (P99: 12.4, 12.7) |
| `screen:<id>` | provider (key: screen) | a mod screen built from the game's parts, its task processes through thunks (9.5), driven by the mod's script; with `override = true` it replaces a vanilla screen (12.1 items 2 and 4) | entities/menu-framework | 2026-12-30 (P99: 12.1) |

As built in phase 2 (17.6 item 16): `menu.top` and `menu.grand_battle` are on the sites `801CCD48`, `801D37B4`,
`801D38F8` (main menu) and `801B04B4`, `801B0234`, `801B03BC`, `801B171C` (Grand Battle); `801CF608` (`KSTopMenu::Create`) is not a
`menu.top` list site; its own wrap row carries `menu.top.mode` (phase 0, used by credits-skip).

As built in phase 3 (17.7 items 16, 17 and 19): `menu.top` and `menu.grand_battle` are bound for scripts (remove and
move; adds are refused until mod screens exist), `menu.top.mode` as a read-only event. `menu.pause` stays on
`BuildItemList` `8015F70C` (A.19) and is the one list a script may add to: a type-9 item with a text-service label
(key 0xB:0x10F through the draw table entry `0x803118CA`) and an `on_select` run from `menu.pause.input` `8015FBA8`.
The text service owns `menu.texture` keys 0xB:0x110-0x1FF.

### A.4 `select`: character and stage select

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `select.characters` | list | KSCharSelect `801C13B4`; the vanilla page is built by `KSCharSelect::BuildCellList` `801BD518` from the two grids, extended fighters go on runtime pages (12.1). As built in phase 6 (17.10 items 9-11): the 24 fighter cells in cell order, remove (value -1, +4 -1, state 4) and move; adds are refused, visible added fighters are on the runtime pages (Z); the Y random pick and the Tournament roll never draw a hidden fighter; `select.costume_list` and `select.costume_pac` are the runtime's picker and pack handlers (internal) | entities/character-select | first; entry 2026-12-30 (R5h) |
| `select.stages` | list | KSStageSelect `801CA8C8`; the vanilla page is built by `KSStageSelect::BuildStageList` `801C95CC` (values 0x14 / 0x15 RANDOM / VARIOUS), extended stages go on runtime pages (12.1). As built in phase 5 (17.9 items 11, 12): the 20 stage cells in place order, remove (the cell stays, state 4) and move; adds are refused, visible added stages are on the runtime pages (L / R) | entities/stage-select | first; entry 2026-12-30 (R5h) |
| `select.supports` | list | the support cells of the character select (`UpdateAllSupportList` `801B8208` and the other loops to 0x36 over its 0xB4-byte cells) and the All Support list (`KSSupportList::BuildTypePages` `801BB834`: ids 0-0x32 into 6 pages x 28 cells of 0x2C); the vanilla loops stay at 0x36, extended supports go on runtime pages | references/character-ids | 2026-12-30 (R5h) |
| `select.captains` | list | the captain select's six items (`KSCapSel::StateSetupList` `801926C8`: item value 5 = RESET, the {captain, state} pairs at record +0x1630) and its captain-to-fighter tree (`UpdateCaptainInfo` `80190FE0`); extended captains on a runtime page, their state from the extended record. The page's other readers of position 5 (RESET) are the same list (R5y): `KSCapSel::SetupSprites` `80190424` (picture 0x1E at position 5, 0x19 + position otherwise), `HandleInput` `801915CC` and `StateShowCaptain` `80192188` (position, item and label value 5); the handler runs their base bodies on the vanilla page only | entities/adventure-captain-select, entities/grand-adventure | 2026-12-30 (R5h, R5y) |

### A.5 `card`: memory card tasks

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `card.task.start` / `.text` / `.end` | event (key: mode) | card task `8007C488(mode)`, run each frame by `8007BB60`; context: mode, the screen waiting for the task (boot load, Options, map menu, main menu), each new text, and at `.end` the result (data loaded, no data, saved, cancelled, the error text) | entities/memory-card-dialogs | 2026-12-30 |
| `card.dialog` | provider (key: card task, text id) | the flow's text index and answer words (flow block `0x803F7CC0`: +8 text, +0x10 answered, +0x14 answer), the card window's draw `801D5D10` | entities/memory-card-dialogs | 2026-12-30 |
| `card.save` | action | starts card task mode 3, the game's own auto save of the current record (`8007C488`) | entities/memory-card-dialogs | 2026-12-30 |
| `card.follow_up` | action, only from `card.task.end` | starts a new card task (a mode-3 save after a load, a load after a save ...) in the place of the one that ended, so the screen that waited for the first waits for the new one too, then goes on as usual. Each waiting screen has an adapter in the runtime: the boot load scene keeps its task in work +8 and waits in `8016E984` before its finish state `8016E938` | entities/boot-and-title | 2026-12-30 |
| | | the main menu's auto save keeps its task in work +0xB0 (`801CE744`) | entities/top-menu | |

`card.dialog`: the key is a card task, not a card mode. A mod owns the texts of the tasks it starts through an action
(`card.save`, `card.follow_up`, `adventure.map.save`) and of a task the game starts that it adopts in the
`card.task.start` event (quick-start adopts the boot load). Two mods that adopt the same game task are a key conflict
and are reported; two mods saving through their own tasks never collide, even when the texts are the same (2, 0x10,
0x14, 0x11 of mode 3). This replaces the hand-made sharing of today's card wrappers between quick start and auto save
(`runtime/src/hle/opga/adventure_save_hooks.h`). Within its tasks a provider claims texts one by one. For a claimed
text the window stays hidden and the provider answers it once (YES, NO or A); every text no provider claims shows as
usual and the player answers it. A provider may also end an information text at once ("Loaded game data." closes after
0x5DD ms by itself; the provider sets the window's time to its end) or hold one for a number of frames ("Saved game
data." until a "Saving" sprite has shown long enough). The first text of a task that no provider claims shows the
window for the rest of that task, and so does a frame limit: a task whose claimed texts do not end within it shows its
window too, and the player answers as usual. Providers see every text of the task (claimed or not) through
`card.task.text`. A claim is reported on the Mods page, and an error text (no card, no space, a changed card) can be
claimed only by a mod that declares `capabilities.card_errors`.

### A.6 `record`: the save record

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `record.loaded` | event; context: which record, and a load or a save's copy-back | the card task `8007BB60` wrote a record from card data: `8007621C` (a mode-2 load, first pass; takes the console's Sound instead of the save's; at boot into record 0) or `800763B8` (keeps the save's Sound; at boot into record 1, and after every successful mode 1 or 3 save it copies the save buffer back into the current record and refreshes the compare copy) | entities/main-dol-layout, entities/memory-card-dialogs | 2026-12-30 |
| `record.changed` | query | the record differs from its compare copy (`800760D8`) | entities/save-record | 2026-12-30 |
| `record.fields` | query | the record's fields by schema (0x2218 bytes, its compare copy after it) | entities/save-record, entities/main-dol-layout | 2026-12-30 |
| `record.unlock_notice` | provider (key: content, with the unlock kind of `OnUnlock` `80076F2C`) | the unlock notice of an extended id (R5q, settled). A vanilla notice is bit n of root +0x1A10 (n = id + base, `QueueNotice` `80071CD4`, which does not bound n; the 192 bits end at the record-0 pointer +0x1A28), not saved, read only by the `SecretMsg` window (`HasPendingNotice` `801F46D0`, `Init` `801F44C8`, `FinishLoading` `801F389C`, `Update` `801F4290`, `Draw` `801F3D00`) and cleared by `ClearNotices` `80071C68` when it closes. The window shows the set bits below 0xB4 in order: picture 0x19 + n of `secret_msg.tpl` (skipped when smaller than 30 x 31), and for a character (n < 0x18) also its name picture n, the header picture 0x18 and the model of `secret_msg/char%02d.pac` (loaded for the first character bit only); no sound but sound 1 on A. The provider returns `{ message, title, portrait }`: message and title are pictures or text for the text service, title and portrait only for characters; nil means no notice. Pack layout (R5u, settled): `secret_msg/char%02d.pac` (decimal id, `Init` loop bound `cmpwi 0x18` at `801F463C`) holds one type 0x24 texture, the full-body portrait (CMPR, up to 352 x 446), which `LoadPortraitTextureCallback` `801F3B54` puts into texture group 1 as picture 0; the window's model is the cursor `cursor_sub_top.gmf` of `eng_secret_msg.pac` (type 0x20 / 0x21 into model 0x1E0 / animation set 200 + key 2, `LoadModelCallback` `801F3B04`, `LoadAnimeCallback` `801F3AB4`), and `secret_msg.tpl` (type 0x27, group 0xCD, `LoadTextureCallback` `801F3B80`) holds names 0-0x17, header 0x18, messages 0x19 + n. Positions (`Draw` `801F3D00`, screen fractions): portrait (0.25, 0.55), name (0.25, 0.89), header (0.44, 0.34), message (0.44, 0.5); other notices one message at (0.5, 0.5). So `portrait` is one picture the runtime loads into group 1 (a mod notice pack of the same layout, or a picture made by the texture service), and `title` replaces name picture n. For an extended id `OnUnlock` queues the content in the runtime's notice list (mod RAM, not saved, like the bits) instead of a bit; `HasPendingNotice` also answers for the list, the window shows its notices after bit 0xB3 with the two vanilla layouts (the character layout through the provider, since `Draw` takes it only for n < 0x18, test at `801F4130`), and `ClearNotices` empties it | entities/save-record, entities/unlocks | 2026-12-30 |

The record is the game's own save data. A mod's own data goes to its save store (`opga.save`, section 13); that store
is the internal `save.read` / `save.write` of A.17.

### A.7 `settings`: the game's own Options

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `settings.get` | query (key: setting) | the Options values in the record block +0x728: `sound` (+0x730, 0 Stereo, 1 Mono), `rumble.1p` / `rumble.2p` (+0x728 bits 0 / 1), `auto_save` (+0x728 bit 2), `screen_offset` (+0x734 x, +0x738 y) | entities/options-menu | 2026-12-30 |
| `settings.set` | action (key: setting); capability `settings_write` | through the game's own setters, so their effects happen as from the Options menu: `80073D54` sound (then `80231274`: sound driver, CRI, SRAM), `80073CF0` rumble, `80073CB4` auto save, `80073C48` screen offset (VI origin) | entities/options-menu | 2026-12-30 |
| `settings.changed` | event (key: setting) | one of these setters ran: the Options menu, Default Settings, or a mod's `settings.set`; a card load reports through `record.loaded` | entities/options-menu | 2026-12-30 |
| `settings.read` | filter (key: setting) | the value the game uses, without changing the record (R9, settled): `auto_save` at `IsAutoSave` `80073CE0` for the Grand Battle menu (`801AE960`) and main menu (`801CE744`) save tests; `rumble.1p` / `rumble.2p` at `IsRumbleOn` `80073D30` when `BattleParam::Create` `8005A718` copies it once per battle into battle-param +0x188 + 4 pad, and per rumble at that word's getter `8005A2B0`, whose only caller `Battle::StartRumbleIfEnabled` `8004C674` gates `PadRumble::Start` `80258214` for hits and ring-outs; `sound` and `screen_offset` have no reader during play (`GetSoundMode` `80073DAC` and `GetScreenOffset` `80073C9C` serve only the Options menu): the game pushes them when they are set or loaded, so the filter runs on the argument of `Sound::SetOutputMode` `80231274` and `VideoSys::SetScreenOffset` `8025A478`, and a filter whose answer changes later takes effect when the runtime calls that push again. Callers inside the Options menu are not filtered, so it shows the record's values | entities/options-menu | 2026-12-30 |

These are the game's settings, saved in its record and shown in its Options menu. A mod's own options are
`opga.options` (section 11.4). A value set through `settings.set` makes the record differ from its copy, so the game's
own auto save writes it like a change made in Options.

### A.8 `battle`: rounds and rules

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `battle.damage` | filter (phased) | `80092F88` | entities/battle-pause-menu-and-cheats | first |
| `battle.hit_result` | filter (phased) | `800543A0` | entities/battle-pause-menu-and-cheats | first |
| `battle.clock` | filter (phased) | `800A2C38` | entities/battle-pause-menu-and-cheats | first |
| `battle.start` / `battle.round_start` / `battle.ko` / `battle.end` | event | battle flow, stage HandleEvent 5 / 6 | entities/battle-flow-and-hud | first |
| `battle.rules` / `battle.win_condition` | provider (key: battle type) | rule table `8033CA90` | entities/special-games | first |
| `battle.tick` | event | the round task's tick `800A2EBC`, every frame of a battle | entities/battle-flow-and-hud | 2026-12-30 |
| `battle.round_over` | event | battle event 0x100 (`800A2EBC` / `800A3BB8`) | entities/battle-flow-and-hud | 2026-12-30 |
| `battle.pause` | event | the pause menu opens (PAUSE_MENU_Init `80160CC0`) | entities/battle-pause-menu-and-cheats | 2026-12-30 |
| `special_game.stage` | filter (key: battle type) | the stage a special game or a Rumble Battle level plays on: the stage immediates of `Battle::Setup` `80051864` before `BattleParam::SetStageId` `80059AD4`, and the Rumble Battle levels of `KSBattleSet::UpdateDifficultyInput` `801AAF34` (menu +0xE4); at the Rumble levels it also answers the enemy group (menu +0xF8, the block byte +0xC; R5ad, vault: entities/battle-settings) | entities/special-games, entities/battle-settings | 2026-12-30 (R5h) |
| `special_game.mount` | filter (key: special game) | the Duck Race mount the Grand Battle menu writes as a literal in `KSBattleMenu::ApplyExitSettings` `801ADA80` (Karoo 0x28, Trace's boat 0x23, Waver 4); the game's own choice per fighter is the character field `duck_race_mount` (8.1) | references/character-ids | 2026-12-30 (R5h) |

As built in phase 3 (17.7 item 18): `battle.start` is on `Battle::Create` `800522C0`, `battle.round_start` on
`BattleMain::Create` `800A3D00`, `battle.ko` on `BattleMain::CheckKnockout` `800A2958` (when it returns non-zero) and
`battle.end` on `Battle::SetBattleOver` `800501D4` (once per battle, with a `reason`), each after the game's code. These
four, `battle.damage` (phased, writable `amount`), `battle.clock` (phased, writable `clock`) and `battle.tick` are bound
for scripts; `battle.hit_result` is not.

### A.9 `fighter`: fighters, movesets and costumes

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `fighter.load` | event + VFS scope | CharaLoad `8003FBF4`, path builders `8003FE64` / `8003FD64` | references/character-ids | first |
| `fighter.variant` | filter | `80022EE8` variant flags | references/character-ids | first |
| `fighter.special.<slot>` | provider (key: fighter) | CharaSpecial table `0x803009D8` (thunks) | entities/function-map | first |
| `fighter.command_match` | filter | `8004448C` | references/command-charts | first |
| `fighter.command_cost` | filter | `80033CAC` | references/command-charts | first |
| `fighter.command_learned` | filter | `80095248` | references/command-charts | first |
| `fighter.action` | event | action state table `802E8B28` | entities/function-map | first |
| `fighter.hit_reaction` | filter (phased) | `8003EA30` | entities/battle-pause-menu-and-cheats | first |
| `fighter.voice` | provider (key: fighter) | `PickIntroVoice` `80098F8C` / `PickWinVoice` `80099468`, and the Grand Adventure pickers tried before them, `PickIntroVoiceAdvSpecial` `80098764`, `PickIntroVoiceAdv` `8009891C`, `PickWinVoiceAdvSpecial` `80098B44`, `PickWinVoiceAdv` `80098CE0` (id trees, R5j) | references/character-ids | first; pickers 2026-12-30 (R5j) |
| `fighter.gauge` | filter (phased) | skill charges change `800928F8(cp, delta)`, capped by the fighter's level | entities/battle-pause-menu-and-cheats | 2026-12-30 |
| `fighter.add_gauge` | action | calls `800928F8` with the game's own cap | entities/battle-pause-menu-and-cheats | 2026-12-30 |
| `character.support_class` | provider (key: character) | the class of a support called by a fighter: `Support::Init` `80123AC4(obj, desc)` switches on the owner's id (`GetFighterCharaId` `80097360`, `cmplwi 0x17` and jump table `0x8033FDA0` at `80123FA8`) and stores class 1 for 0, 1, 4, 0xA, 0xB, 0x11, 0x12, 0x15, 0x17, 0 for 2, 3, 5, 0x14, 0x16, 2 for 6-9, 0xE-0x10, 3 for 0xD, 0x13 at work +0x458, which picks a row of 0x14 bytes at `0x8033FA48`-`0x8033FAA4` that scales the support's fields; the provider answers 0-3 for an extended owner from the character field `support_class` (8.1), `vanilla()` runs the switch (its default is class 0) | references/character-ids | 2026-12-30 (R5aa) |
| `character.by_code` | provider (key: code) | the character id of a three-letter code in the Grand Adventure status screen: `KSAdvStatusChr::UnpacDyn` `8019ACE8(this, entry)` copies the 24 codes `0x80317D18` to its stack (`li 0xC` / `mtctr` `8019ACF4`, site `8019AD08`) and finds the pack entry's name in the copy (`strstr` in the loop closed at `8019AD5C`; a miss gives 0x19); the provider answers the id of an extended code, `vanilla()` runs the search for the vanilla codes | references/character-ids | 2026-12-30 (R5ae) |
| `costume.list` | list (key: fighter) | the costumes a fighter offers: the character select picker (`select.costume_list`, in place of `OpenCostumeList`'s `GetCostumeCount` call at `801B3FC0`), the party select list `80180214`, the random pick `801B7850`, the Tournament roll `801BE6BC`, the Treasure viewer Z `801ECB78`. `GetCostumeCount` `800737B8` is not a reader: it keeps the vanilla count, so `InitDefaults` `80076610` (call `8007669C`, `cmpwi r3,5` `800766A0`) gives every new save the vanilla owned bits (12.2.8 Counts) | references/character-ids, entities/character-select, entities/adventure-menus | 2026-12-31 |
| `costume.owned` | filter (key: fighter, costume) | `KSRecordQuery::GetCostumeFlags` `80193574`, called from `801B7A20`, `801BCF54`, `801BDD94`, `801BE1B0`, `801BE730` (five words from bits 0-4 of record +0xD0C + 0x34 x id, both records); extended costumes from the store (13) | entities/save-record | 2026-12-31 |
| `costume.model` | provider (key: fighter, costume) | the model number (an extended costume's is index + 1), the part-visibility record and the head offset, read through `fighter.model` (`GetModelVariant` `80098678`), `fighter.part_records` (the inline readers `ResetModelState` `80095AE0`, `SetAllPartsVisible` `800982F8`, `ApplyPartVisibility` `800983D0`, `SetPartsVisibleByChara` `800984EC`, `ApplyDefaultPartVisibility` `800985B8`, and `SetupFighter` `80035F48`'s record read at `800363E4`-`8003643C` through `InitShapeTable` `80036B48` / `SetShapeVisibility` `80036894`) and `fighter.head_offset` (`GetCharaHeadOffsetY` `800AD3F0`); vanilla tables `0x80300DF0`, `0x802E97F4`, `0x803025F8` (12.2.8) | references/character-ids | 2026-12-31 |
| `costume.files` | provider (key: fighter, costume, role) | paths under the costume's own model number n: `MakeCharaPacPath` `8003FE64`, `MakeCharaPacPathVariant` `8003FD64`, `CharaLoad::RequestCharaPac` `80040000`; the versus picture of `VSCall::StartLoad` `8007B09C` (n from `BattleTitle::Init` `800ADBE0`); the Secret Attack model `esoteric/<name>_<n>p.pac` of `EsotericDataload::RequestSecretFiles` `80148604`; `LoadCostumePac` `801BA25C`, Arena portraits, Costume Art; served through the `fighter.load` VFS scope | references/character-ids, references/menu-texture-groups | 2026-12-31 |
| `costume.label` | provider (key: fighter, costume) | the list label: `eng_str.tpl` 0-4 ("1P"-"5P") or the costume's picture or a text-service label (11.1) | references/menu-texture-groups | 2026-12-31 |
| `costume.logic` | filter (key: fighter, costume) | the costume costume-keyed code sees: the Secret Attack favourite `8014A470`, the variant flags `80022EE8`, the motion-script branch 0x21 of `CmdBranch` `80023E50` (`80024844`, through `fighter.costume_branch`); default the costume's `base` | entities/battle-records, references/character-ids, references/moveset-files | 2026-12-31 |
| `costume.unlock` | action | marks a costume owned: `80075B5C` (bit n - 1) for a vanilla costume, the store for an extended one | entities/unlocks | 2026-12-31 |

Character fields need no hook: the quirk and AI flags, `support_class`, `duck_race_mount`, `pirate` and `male` are
registry fields (8.1, rows in `tables.toml`). A support is data: its registry entry `content/supports/<id>/support.toml`
and a `.spd` the mod builds offline with `tools/spd.mjs` from an `[spd]` TOML, with the registry `type` and the
`support_actor` flag (12.2.7, 8.1); its hooks are `character.support_class` (above),
`support.icon` (A.3), `select.supports` (A.4) and the internal `adventure.party_supports` (A.17).

As built in phase 6 (17.10 items 7, 8, 14, 16): `fighter.special.init` / `release` / `update` are thunks in the
`character.special_hooks` copy, keyed by the fighter's own string id (no fallback to the base's key);
`fighter.voice` wraps the two Versus pickers and `PickVoiceId` `80091F68` (the sound-id offset compensated per caller),
the Grand Adventure pickers are phase 7's; `character.support_class` answers only `CharaParam::GetCharaId`'s call from
`80123FA8` (the Duck Race), `character.flag_set` wraps `IsCharaInFlagSet` `800736E0`, `character.entrant_masks` wraps
`CollectEntrantMasks` `80070988`; `costume.list`, `owned`, `label`, `logic` (a filter on the costume string id) and
`unlock` are points, `costume.model` and `costume.files` are content keys (the rows and files exist before any script
runs); the readers `fighter.model`, `fighter.head_offset`, `fighter.part_records`, `fighter.costume_branch` are
runtime-tier wraps. `fighter.load`, `fighter.variant`, the `fighter.command_*` filters, `fighter.action`,
`character.by_code` are not built.

### A.10 `status`: status effects and item effects

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `status.get` | query (key: status) | active, duration, elapsed, order: `CharaStatus::GetActive` `8009215C`, `GetOrder` `80092048`, slots at CHARAPARAM +0x6C + 8 x id; extended ids from the side block | entities/status-effects | 2026-12-30 |
| `status.set` / `status.clear` | action (key: status) | `CharaStatus::Set` `800921F0` / `Clear` `800921D4` for vanilla ids, the side block for extended ids | entities/status-effects | 2026-12-30 |
| `status.from_hit` | filter (phased; key: hit type) | which status and how many frames a hit type gives, before the stat scaling: `CharaDamage::ApplyStatusEffect` `8003B178` (`GetDamageStatFactor` `80094750`) | entities/status-effects | 2026-12-30 |
| `status.applying` | veto (key: status) | may this fighter get this status now (resistances, `blocks` of other statuses, immunities); on `800921F0` | entities/status-effects | 2026-12-30 |
| `status.applied` / `status.ended` | event (key: status) | a slot became active / its time ran out or it was cleared (`800921F0`, `800922DC`, `800921D4`) | entities/status-effects | 2026-12-30 |
| `status.tick` | provider (key: status) | the per-frame work of one status: case of the handler table `0x8033C2B8` in `CharaParam::UpdateTimedEffects` `800922DC`; `vanilla()` runs the game's case | entities/status-effects | 2026-12-30 |
| `status.look` | provider (key: status) | particles, attached models, HUD icon and mirror bits of one status in `CharaStateFx::Update` `80082BE4` | entities/status-effects | 2026-12-30 |
| `status.tint` | filter (phased) | the tint mode and colour chosen by priority and order in `CharaStateFx::UpdateTint` `800822DC` | entities/status-effects | 2026-12-30 |
| `status.speed` | filter | the move speed factor of statuses and item effects (`GetMoveSpeedRate` `8002FE40`) | entities/status-effects | 2026-12-30 |
| `status.input` | filter (phased) | stick rotation and button shuffle (`CharaAction::RemapInput` `8003487C`) | entities/status-effects | 2026-12-30 |
| `status.contact` | filter (phased) | contact passing between fighters: a burning fighter's melee hit sets burning on the defender and clears its own (`HitContMan::ResolveHitResult` `800543A0` tail, `UpdatePreAction` `80034E4C`) | entities/status-effects | 2026-12-30 |
| `status.environment` | filter (key: status) | ends by the stage: burning put out in water (`Stage::HasWater` in `80034E4C`) | entities/status-effects | 2026-12-30 |
| `status.cleanse` | list | the statuses the cleanse of state command 0x35 removes (1, 6, 2, 0xE, 0xF, 0x10; `80082BE4`) | entities/status-effects | 2026-12-30 |
| `item_effect.get` | query (key: slot) | CHARAPARAM +0x1C + 8 x slot (`GetStatusValue` `80092728`, `GetStatusTimer` `80092708`) | entities/status-effects | 2026-12-30 |
| `item_effect.set` / `item_effect.clear` | action (key: slot) | `SetStatusForDuration` `8009276C` (clears 0-3 and 9 first), `SetStatusDefaultDuration` `80092824` (900 frames), `ClearStatus` `80092748` | entities/status-effects | 2026-12-30 |
| `item_effect.applying` | veto / filter (key: slot) | may it be set, and for how long (the exclusive group 0-3 and 9 is data of the registry) | entities/status-effects | 2026-12-30 |
| `item_effect.mirror` | filter (key: slot) | the mirror bit, particle, part and end puff of an active slot: the loop over the table `0x80300B58` in `CharaStateFx::Update` `80082BE4` (masks into fighter +0x230); extended slots get bits of the side block | entities/status-effects | 2026-12-30 |
| `item_effect.guard_break` | filter (phased) | whether a hit breaks the defender's guard: hitter mask 0x481 (sword, jewel move) against the defender's shield bit in `HitContMan::ResolveHitResult` `800543A0` | entities/status-effects | 2026-12-30 |
| `item_effect.armor` | filter (phased) | whether a pending hit is taken without a reaction (shield, attack classes and reactions it does not cover) in `CharaDamage::TryArmorAbsorb` `8003E220` | entities/status-effects | 2026-12-30 |
| `item_effect.free_skill` | filter (key: move) | whether a support call, skill or 3-charge move costs charges (jewel slot 3, slot 9) in `CharaAction::AttackCheck` `80033E4C`, and when the slot is used up (`AttackExit` `80032278`) | entities/status-effects | 2026-12-30 |
| `item_effect.can_guard` | veto | guard refused while sword or slot 4 is active (`CharaAction::CheckCommand` `800343DC` command 0x25, `GuardMain` `80031E30`) | entities/status-effects | 2026-12-30 |
| `status.icon` / `item_effect.icon` | provider | the icon the runtime HUD layer draws for a status or slot; the game only records them (`BtlWndMan::SetPlayerIconActive` `800B0648`, `SetItemEffectIcon` `800B0520`) | entities/status-effects | 2026-12-30 |

The speed factors are `status.speed` (slots 1, 2, 8); the dash extra of the shoes and slot 8 (attack data `0x802E8F48`
and model 0x10 in `DashMain`, vault: entities/status-effects) is data of the slot's registry entry. Settled by R10a / R10b
(vault: entities/status-effects): slot 9 is never set (`AttackMain` `80032708` only re-sets it), slot 4 is Zolo's
stance and 5-7 Mihawk's level (`CharaAction::OnStateCommand` `80027784` commands 0xC / 0x14, `CmdBranch` `80023E50`
condition 0x1C), so `item_effect.free_skill` and `item_effect.can_guard` see vanilla traffic only for slots 0, 3 and 4;
supports apply hit types through their `.spd` attack records (`Support::OnCreate` `801243F0`), and status 0x12 comes
from attack reaction 0x17 (`DamageMain` `8003EA30` (switch `8003F090`)), so `status.from_hit` also needs the reaction key for 0x12. Left
for the implementation: the stage particle bank 0x6A and its collision with player 2's second fighter bank (R10c, 18.2).

Both groups sit on registries (`status`, `item_effect`, 8.1): a status or a slot is data (12.8 items 1-3), extended
ids live in the fighter's side block through the internal `status.route` / `item_effect.route` and their banks through
`status.effect_banks` (A.17); the hook points above are for what data cannot say.

### A.11 `item`: battle items and the objects they create

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `item.appear` | list (key: stage, entry, list A / B / C) | the stage's appear table: four entries of 0x100 bytes, list A what the spawner drops, B barrel and box contents, C chest contents (`GetAppearEntry` `80129A30`) | entities/battle-items | 2026-12-30 |
| `item.drop_level` | filter | which appear entry a battle type uses (`SetDropLevel` `800BC40C`) | entities/battle-items | 2026-12-30 |
| `item.odds_blend` | filter | when and how fast entry 0 blends into entry 1 (`UpdateItemOdds` `800BC150`) | entities/battle-items | 2026-12-30 |
| `item.spawning` | veto + event (key: type) | the spawner drops an item (`SpawnItem` `800BCD80`, point `PickSpawnPoint` `800BCF18`, tick `800BD348`) | entities/battle-items | 2026-12-30 |
| `item.spawn` | action | creates an item or hazard at a position (`StageObjDesc::SetType` / `StageObj::Create` `800D1F70`) | entities/battle-items | 2026-12-30 |
| `item.contents` | filter | the item a container will hold, rolled before it breaks (`SpawnContents` `800C5EF4`, `PickWeightedDrop` `800C6728`) | entities/battle-items | 2026-12-30 |
| `item.can_spawn` | veto (key: type) | the per-type live limit checks `PickWeightedDrop` asks (beehive, toadstool, Gaimon ...) | entities/battle-items | 2026-12-30 |
| `item.callback.<init / exit / update / draw>` | provider (key: type) | the type record's callbacks at +0x50..+0x5C (records `0x80307DE8`), through thunks; `vanilla()` runs the game's | entities/battle-items | 2026-12-30 |
| `item.event` | provider (key: type, event 7 released / 0xB contact / 0xF picked up or thrown / 0x12 hit / 0x19 break) | object event handlers (`StageObjEvent::AddHandler` `80117E20`) | entities/battle-items | 2026-12-30 |
| `item.pickup` | veto + event | a fighter picks up a carried item (`CharaAction::PickUpItem` `8002EEA8`, from `OnAttackContact` `8003DA7C`) | entities/battle-items | 2026-12-30 |
| `item.release` | filter (phased) | throw and swing: release mode and velocity (`ReleaseHeldItem` `8002E2DC`, actions 7 / 8 / 10) | entities/battle-items | 2026-12-30 |
| `item.use` | provider (key: type) | the held use, action 9, started by X pressed while holding (`HeldItemUseCheck` `8002B3F4`, pressed word of the pad history `80044810`; refused for Gaimon) and run by `HeldItemUseMain` `8002AFC8`: motion 0x2B, the swing-trail model 0x18 / motion 0x16 (blade in state 1: 0x2A / 0x23) of `battle/battle.pac` | entities/battle-items | 2026-12-30 |
| `item.types` | action (phased) | appends the records of new item and hazard types (ids 0x1300-0x1FFF) to the type table before the stage pack's models are unpacked (`LoadStageTable` `80126014`), and their hit-type records to the search of `FindInfo` `801248EC` (through `item.find_hit_type`) | entities/battle-items | 2026-12-30 |
| `item.find_hit_type` | provider (key: type id) | `StageObjType::FindInfo` `801248EC(type, n)`: the n-th hit-type record whose word 0 is the type, searched over the 225 records `0x80340120` in five passes of `li 0x2D` / `mtctr` unrolled x5 (`80124918`), then up to `GetTypeCount` `80124800`; a miss returns row 224. No single count widens it, so the provider answers the records `item.types` appended for an extended type (0x1300-0x1FFF) and `vanilla()` runs the search for vanilla ids | entities/battle-items | 2026-12-30 (R5ae) |
| `item.box_rain` | filter | Box Crusher boxes: the 50-box layout `0x8033D6E0` (`DropLayoutBox` `800BCBE8`) and the refill types `0x80302FB8` (`DropBoxes` `800BC590`, `SpawnBoxStack` `800BCA24`) | entities/battle-items | 2026-12-30 |
| `item.touch` | provider (key: type) | what touching a pick-up does: heal, gauge, item effect, support call, coins (`CharaDamage::ApplyItemEffect` `8003BD20`) | entities/battle-items | 2026-12-30 |
| `item.damage` | filter (phased) | item damage with the Item rule factor and bonus, and coins knocked out (`OnHitReceived` `8003C3C0`, `80059D8C`, `80059D08`) | entities/battle-items, entities/battle-settings | 2026-12-30 |
| `item.break` | event + filter | a container or item breaks: contents flags, debris, sound (`StageObj::Break` `800CE658`) | entities/battle-items | 2026-12-30 |
| `item.ai` | filter (key: type) | the AI kind and flags an object gets (`AiItem::Register` `8001A378`) and the recovery-item search (`SeekRecoveryItem` `8001C8CC`) | entities/battle-items | 2026-12-30 |
| `hazard.spawn` | action | a blast, puddle, swarm, cloud or fire patch (`StageObjFirePatch::Spawn` `80103724`, `StageObjShortBlast::Spawn` `800FAAE8`, `StageObjMine::Spawn` `800FA8D4`) | entities/battle-items | 2026-12-30 |

New item and hazard types take ids 0x1300-0x1FFF, their models are entries keyed by type id in every stage pack
(12.8 "Item models"), and the held use is X while holding (R11, vault: entities/battle-items); past 7 new item
models per stage the model bank grows (12.8 item 4). Items and hazards are the `item` / `hazard` registries (8.1): a
new item is data, and the rows above are for behaviour beyond data.

### A.12 `ai`: computer fighters

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `ai.select_mode` | provider (key: fighter) | `8002000C` | entities/training-mode | first |
| `ai.choose_command` | provider (key: fighter) | CpuAI state machine `80008BB0` | entities/function-map | first |
| `ai.level` | filter | `8001F6B4`, `80035F48`; as built `BattleParam::GetPlayerCpuLevel` `8005A3F4` (17.7 item 18) | entities/training-mode, entities/adventure-battles-and-rewards | first |
| `ai.tick` | event (key: fighter) | each CPU fighter's AI update, after the state machine `80008BB0`: a read-only view for overlays and training tools (12.2.6) | entities/function-map | 2026-12-30 (P99: 12.2.6) |
| `ai.choose_target` | provider (key: fighter) | the per-character cases of the AI's target choice: `ChooseTarget` `8001E4C4` and `ChooseTargetAndAttack` `8001EC98` switch on AI_MAN +8 (`cmplwi 0x17` at `8001E50C`, `8001EFC8`); `vanilla()` runs the game's body, whose default case serves a fighter without a provider; the id tests after the switch (`8001EAFC`, `8001F064`) are `[[quirk]]` rows (R5ac) | references/character-ids | 2026-12-30 (R5h) |

The AI's tests of its own character are the `ai_*` fields of the character registry (8.1, R5ac), not hooks; a
fighter's AI profile is data (12.2.6).

As built in phase 3 (17.7 item 18): `8001F6B4` (`SetCpuLevel`) and `80035F48` return nothing, so `ai.level` filters the
getter `BattleParam::GetPlayerCpuLevel` `8005A3F4` that every reader of the level calls: the CPU level 0-3, for CPU
players only, bound for scripts. The game's `[AI]` log lines go through the empty `DebugStub::CpuAILog` `8007763C`,
which the runtime prints with `OPGA_TRACE_AI=1`.

As built in phase 6 (17.10 item 15): `ai.select_mode` sits at the entry of `CpuAI::Update` `800177A0` (the mode is per
AI_MAN at +0x190 / +0x192; `8002000C` `SetAiMode` writes globals for both slots, so it is not wrapped);
`ai.choose_command` is on `SelectAttack` `80010390` / `SelectChaseAttack` `80010F4C` (an answer is one of the 21
(attack, step) pairs `UpdateActionStep` `80008BB0` reads); `ai.tick` fires after `UpdateAiMan` `80020564`;
`ai.choose_target` runs an extended fighter's base case by the id swap of I11. Keys are string ids, an extended
fighter falls back to its base's provider. The data AI profile is not built.

### A.13 `stage`: stages and training

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `stage.<slot>`: `stage.load` / `stage.init` / `stage.handle_event` / `stage.exit` / `stage.update` / `stage.draw` | provider (key: stage) | hook table `8032A0F0`, StageMan `0x803F85B0` +0x1C (thunks): slots 0-5 of the record; slots 6-17 are the next row (12.3) | entities/function-map | first |
| `stage.collision_alloc` / `stage.collision_free` / `stage.collision_update` / `stage.ground_query` / `stage.line_query` / `stage.attack_contact` / `stage.body_contact` / `stage.push` / `stage.fighter_late` / `stage.over_floor` / `stage.material_at` | provider (key: stage) | slots 6-17 of the hook record, through thunks like `stage.<slot>` (contracts in the 12.3 table): 6-8 installed into the root collision part by `Stage::Update` `80062ABC`, 9 / 10 / 17 queries of the part (`SetGroundQueryFunc` `80132000`, `SetAttributeQueryFunc` `80131FB0`), 11 / 12 from `HitContMan::ProcessAttackCallbacks` `80056500`, 13 `Stage::ApplyForcesHook` `80060094`, 14 `Stage::CallHook58` `8005D8D4`, 15 `Stage::IsPositionOverFloor` `8005FE80`; slot 16 has no reader (`stage.slot16`, bound, never called); slot 8 is the root part's update callback (`HitStage::Update` `8013A4CC`; `stage.collision_line_filter` before phase 5 step 4) | references/stage-collision | 2026-12-30 (P99: R4) |
| `stage.gimmick` | API (thunks) | `801252F4`; as built (17.9 item 8) the providers `gimmick.init` / `gimmick.exit` / `gimmick.update` / `gimmick.draw` keyed by `"<mod>:<name>"` of a `gimmicks.toml` entry, registered after the stage's slot 0 Load | entities/function-map | first |
| `stage.music` | filter | `8004E428`; as built with `BattleSound::PlayStream` `800A7364` (17.7 item 18) | entities/battle-flow-and-hud | first |
| `training.stage` | filter | `801ADA80` | entities/training-mode | first |
| `stage.light_color` | provider (key: stage) | `Battle::GetStageLightColor` `8004BEA8` (jump table on the stage id, `cmplwi 0x20` at `8004BEC0`, white otherwise) | entities/stage-select | 2026-12-30 (R5h) |
| `stage.damage_ignore` | provider (key: stage) | which object hits a stage ignores: `StageObjHit::IsDamageIgnoredByStage` `800F8280` (cases for stages 0, 1, 2, 0xA, 0xB, 0xE) | entities/stage-select | 2026-12-30 (R5h) |
| `stage.random_pool` | list | the RANDOM / VARIOUS bags of `PrjRoot::PickStage` `80071848` (one word with bit 1 << id per open stage, root +0x1990 / +0x1998) and the series stage masks of `StartNextSeriesGame` `80070308` (rows `0x802EECC0`); extended stages are drawn from a runtime bag next to them | entities/stage-select | 2026-12-30 (R5h) |
| `stage.enemy_groups` | provider (key: stage) | the default enemy group of a stage (Rumble Battles, helpers): `Stage::InitEnemySpawner` `80062600` takes the first of the 99 group rows `0x8032AB08` (0x10 each, word 0 = stage) for StageMan +4 (`li 0x21` / `mtctr`, body unrolled x3, `8006262C`; none: row 0, `800626B4`), then lets the special-game block byte +0xC (`BattleParam::GetSpecialGameBlock` `8005A548`) override it, and stores the row index at Stage +0xBE4 for `UpdateEnemySpawner` `80060ADC`; the provider answers a group for an extended stage (without one it gets row 0, as a vanilla stage without a row does), `vanilla()` runs the search. The block byte (R5ad: `stb` in `BuildBattleRequest` `8019E58C` / `8019E6C8` and the Rumble levels `801AB074`-`801AB104`, `lbz` at `800626FC`) overrides it in every vanilla battle that spawns enemies, so the provider matters only for a mod battle without a block; the groups are the `enemy_group` registry (8.1, rows `enemy_group.rows` / `enemy_group.members`, ids up to 0xFF) | entities/stage-select, entities/adventure-battles-and-rewards | 2026-12-30 (R5ae) |

Enemy groups are the `enemy_group` registry (8.1, authoring in 12.3) and a stage's spawn points are stage data
(12.3); `stage.enemy_groups` only picks a stage's default group, and `special_game.stage` (A.8) answers the Rumble
levels' groups.

As built in phase 3 (17.7 items 18 and 20): `stage.music` is a scope flag set by `Battle::StartStageBgm` `8004E428` and
a filter of the track (r4) of `BattleSound::PlayStream` `800A7364` inside it, so the track the game plays changes and
battle work +0x490 keeps the game's pick. It takes an `oga_bgm.afs` stream id 0x8000-0x9FFF or a music cue id and is
bound for scripts.

As built in phase 5 (17.9 items 5-8, 13, 14): the slot points are keyed by the stage's string id (`"vanilla:fsm_a"`,
`"<mod>:<name>"`) and written as thunks into the relocated `stage.hooks` record; slots 6-8 are C++ only.
`stage.light_color` swaps battle parameter +0x10 to the base id for the base call, `stage.damage_ignore` StageMan +4
(`IsDamageIgnoredByStage` reads `Stage::GetStageId` `80060078`, not the parameter). `stage.random_pool` wraps
`PickStage` only: `StartNextSeriesGame` is not wrapped (no menu reaches it). `training.stage` runs for request 10 and
writes the block and both root copies. `stage.enemy_groups` is phase 8.

### A.14 `adventure`: Grand Adventure, its map, its ending and the credits

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `adventure.condition` | provider (key: condition) | `801A0030` | references/adventure-map-scripts | first |
| `adventure.bonus` | provider (key: bonus) | `80184724` | entities/adventure-battles-and-rewards | first |
| `adventure.battle_request` | filter | `KSAdventureMap::BuildBattleRequest` `8019DE30`: the battle request an event row makes, filtered after the base body. Its hard-coded opponents and supports per captain (captain word map work +0x3B02C, tree at `8019E5AC` in the Duck Race case and `8019E768` in the Battle Bowl case; R8c / R5y) are replaced there by the campaign's `games.duck_race` / `games.battle_bowl` fields (12.5); the Trace test `8019E5F8` is the character field `duck_race_swap` (8.1); the handler writes the group byte +0x4C and the helpers word +0x54 itself for every compiled row, so an event without a group never inherits the previous battle's helpers (`StepApplyStageSetup` `8004F77C`; check left for implementation, 18.2 R5ag) | entities/adventure-battles-and-rewards, entities/adventure-map | first; captain tree 2026-12-30 (R8c, R5y) |
| `adventure.dialogue_lookup` | provider (key: dialogue id) | `8018A578`, portraits `KSEventScript::LoadStateNextFace` `8018A7AC` and the name plate of `KSEventScript::StateRunRow` `8018B08C` (speakers 0-0x4F vanilla) | references/adventure-map-scripts | first; entries 2026-12-30 (R5h) |
| `adventure.start` / `adventure.ending` / `adventure.unlock` | provider (key: campaign) | `801A6418`, `80178924`, `8017845C`; also the ending check `UpdateEndingCheck` `801A2DBC` and the win unlocks `UpdateWinUnlocks` `801A2724` (campaign fields `start`, `ending` / `farewell`, `unlocks`, 12.5) | entities/grand-adventure | first; R8 sites 2026-12-30 (P99: R8) |
| `adventure.join` / `leave` | filter | joins `GetJoiningMember` `801799BC` (called from `8019FABC`; `801884F0` is only Robin's arrival join), leaves `80179950`; the campaign's `join_effects` (the Mihawk join, support 0x1E put first, in `8019FABC`) | entities/grand-adventure | first |
| `adventure.ship_upgrade` | provider (key: campaign) | `CheckShipUpgrade` `80178A6C` (not keyed by captain in vanilla): answers the campaign's `ship_upgrades` | entities/grand-adventure | 2026-12-30 (P99: R8) |
| `adventure.arrival` | provider (key: campaign, area) | the scenes on an area load: `StateFinishLoad` `801884F0` (Robin's join, Luffy's Zolo stat copy) and `UpdateEventScript` `801A47D4` (name input): answers `arrival_scenes` | entities/grand-adventure | 2026-12-30 (P99: R8) |
| `adventure.special_route` | provider (key: campaign) | an event that opens an area through a scene: the water-spout branch of `UpdateEndingCheck` `801A2DBC` -> `801A2C44`; answers `special_routes` | entities/grand-adventure | 2026-12-30 (P99: R8) |
| `adventure.support_count` | filter (key: campaign, support) | the uses counted for a new support in `AddSupport` `801A6258`; answers `support_counts` | entities/grand-adventure | 2026-12-30 (P99: R8) |
| `adventure.reward` | filter (key: reward kind) | the reward an event row grants at the result (`StateGrantRewards` `80186FD0`: support, loot, area); new kinds (experience, a costume, a mod item) go through it (12.5) | entities/adventure-battles-and-rewards | 2026-12-30 (P99: R8) |
| `adventure.experience` | filter | the experience a battle gives, read by the result screen `80187DA0` (+0xC) | entities/adventure-level-up | 2026-12-30 (P99: 12.5) |
| `adventure.script_motion` | provider (key: fighter) | the body animation of an event-script row: word 20, values 0-4 by the tree at `8018B928` (battle scripts only); a fighter adds animations past 4 (12.5) | references/adventure-map-scripts | 2026-12-30 (P99: R8) |
| `adventure.map.state` | event (key: state function) | the sea map's main state +0xD0, run by `801A5E38` | entities/adventure-map | 2026-12-30 |
| `adventure.map.idle` | event | the map reaches its idle state `801A4AE4` after a battle (map scenes 0xF / 0x10 come back through `801A68F0(task, state, won)`), an area change or a start; context `reason` = battle, area or start | entities/adventure-map, entities/grand-adventure | 2026-12-30 |
| `adventure.map.area_entered` | event | the next area is loaded in the same map task (`801A2240`, area at work +0x3AE15) | entities/adventure-map | 2026-12-30 |
| `adventure.map.exit` | event | the map closes (`8019D378`) | entities/adventure-map | 2026-12-30 |
| `adventure.map.save` | action, only from `adventure.map.idle` (after an area change: the idle event with reason area, once the area load `801A2240`, `801A5B1C`, `801A4BCC` has ended) | what the map menu's Save does (`801A138C`, `801A12A8`), with the auto-save card mode; refuses while `settings.get("auto_save")` is off. While its card task runs, the map's main state +0xD0 points at a runtime wait state (a thunk, 9.5) instead of the idle state `801A4AE4`, and goes back to `801A4AE4` when the task ends, the way the map's own screens each have their own state; no base is skipped | entities/adventure-menus, entities/adventure-map | 2026-12-30 |
| `adventure.cleared` | event | the ending screen ("Total war record", `801A2D60`), before result 5 starts the credits | entities/grand-adventure | 2026-12-30 |
| `adventure.credits.start` | event | the staff roll is laid out and its music starts (`801CE520`, music 0x18) | entities/main-dol-layout | 2026-12-30 |
| `adventure.credits.scroll` | event, every frame of the scroll, before the scroll step runs; context: frame (+0x30), last frame 0x2A30 | scroll state `801CE2D4` | entities/main-dol-layout | 2026-12-30 |
| `adventure.credits.skip` | action, only from `adventure.credits.scroll` | sets the frame to the last one; the scroll step's one run in this frame then starts the fade-out `801C7590` and the next state, so the unlock notices `801CDFA8` and the way back to the menu `801CE634` are those of a full run | entities/main-dol-layout | 2026-12-30 |
| `adventure.credits.end` | event | notices shown, main menu next (`801CDFA8`, `801CE634`) | entities/main-dol-layout, entities/top-menu | 2026-12-30 |
| `adventure.captain_notices` | list | the captain notices after the credits, from the captain slots at record +0x1630 (`801CDFA8`) | entities/top-menu | 2026-12-30 |
| `adventure.campaign` | provider (key: campaign) | a campaign's area order, joins, folder name, area letters, World Map flags and captain lines (12.5), at the readers `GetAreaIndex` `80179028`, `GetAreaAt` `80179514`, `SetAreaOpen` `80178B04`, `GetJoiningMember` `801799BC`, `StateLoadAllAreas` `80188738`, `LoadArea` `80189C04`, `KSAdvEnd::CalcRecordRate` `80170D5C` and `Init` `801719C4`, the World Map `DrawSelectedPointInfo` `801750C0`, `DrawPointGrid` `80175704`, `UpdateCursorSprites` `80176598`, `StateSelectPoint` `80176F10`, `BuildPointGrid` `80177620`, and `GetCaptainFolderName` `801A686C`, `GetAreaLetterName` `801A67C8`, `GetCharaListFlag` `801A6724`, `PlayCaptainLine` `8016CE64`, and (R8b) `RebuildOpenRoutes` `8019F4E8` for the captain route blocks; each answers from the campaign entry, `vanilla()` runs the base body for captains 0-4 | entities/grand-adventure | 2026-12-30 (R5h) |
| `adventure.crew_password` | filter (key: crew position) | after `KSAdvStatusMenu::BuildPasswords` `8017B8F4`: the 0x13-word band line at menu +0x1874 + 0x4C x position of a crew member with an id of 0x18 or more is replaced (word 0 = -1 hides it; `SetPasswordMember` `8017C1A0` selects lines only) | entities/name-and-password | 2026-12-30 (R5t) |
| `adventure.party_roster` | list (key: roster position) | the Fighter page roster of the party select: `KSAdvPartySel::BuildRoster` `8017E6E0(this)` copies the 24 position bytes `0x8031484C` (position -> character id) to its stack (`8017E6F4`), walks them to 0x18 (`li r29,0x18` `8017E75C`; 8 party bytes in the other mode) and writes rows of 0x2C at work +0x2CC4 of the 0x1909C work (`8017E920`); the next field is +0x32DC, room for 11 rows only, so the list's vanilla positions keep their rows and the handler puts the rows of extended crew members in a side block and a runtime page of the roster. Readers of the rows (R5af): `StateSetupCostumeIcons` `8017D28C` (24 rows, `8017D310`), `UpdateFighterPanel` `8017DE80` (row of the cursor index, `8017DEC0`), `CreateFighterCursor` `8017E294` (counts rows with a fighter in three unrolled passes of 8 from `8017E2D8`, writes their cursor points, `KSMenuCursor::SetItems` `8017E49C` copies them into the cursor's own 200-item area), `SetupPortraits` `8017E528` (`8017E5D0`), `StateSelectFighter` (`KSMenuObj::FindItemByValue` `80180F50`, row of the cursor index `80181028`-`801812D0`) and `StateFadeInPortraits` `801815A0` (row 0, `80181748`); the per-row sprites +0x28C / +0x17A4 / +0x2C0 + 0xB4 i and words +0x80 + 4i of the same work go with the rows | references/character-ids, entities/grand-adventure | 2026-12-30 (R5aa, R5af) |
| `adventure.fighter_voice` | provider (key: fighter, cue `select` / `level_up`) | the crew member's voice in the party select: `StateSelectFighter` `80180EC0` plays `0x803175C4`[id] (`eventeng.afs` `ava_<code>_000`, site `8018114C`) when a fighter is chosen, `StatePlayLevelUpVoice` `80185EC8` plays `0x80317624`[work +0x7C] (`ava_<code>_001`, site `80185F0C`) on a level-up, each from a 24-entry stack copy and through `801C792C`; the provider answers the cue (a sound-service id, 11.2) of an extended id, `vanilla()` the table entry | references/character-ids, entities/grand-adventure | 2026-12-30 (R5aa) |

A campaign is the `campaign` registry (8.1). Its fields (12.5) are answered by the hooks above: `areas`, joins and
folder names by `adventure.campaign`, `start` / `ending` / `unlocks` by their providers, `join_effects` by
`adventure.join`, `ship_upgrades`, `arrival_scenes`, `special_routes` and `support_counts` by the four R8 rows,
`games` / `stage_look` by `adventure.battle_request`; per area `areas.<letter>.chart_size` by `adventure.campaign` at
`GetCharaListFlag`, and `areas.<letter>.name` / `chart` by the internal `adventure.area_pictures` (A.17). Event rows
and dialogue are data (12.5); the crew password is `adventure.crew_password`; unlock notices of extended content are
`record.unlock_notice` (A.6).

The credits are mode 4 of the top menu, which the game reaches after a cleared adventure (result 5 of the ending,
vault: entities/grand-adventure), so they sit in this group.

### A.15 `sound`: sounds and music

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `sound.play` | filter | `80232FC0`, `80231A20` and `Sound::PlayWithVolPan` `80231928` (battle sounds); the sound service queues one-shot mod sounds here when the six LsStream slots are busy (12.4) | entities/main-dol-layout, references/musyx-banks | first; `80231928` 2026-12-30 (R7) |
| `sound.category` | filter (key: sound id) | the 3D mode of a battle sound, from the id tree `BattleSound::GetSoundCategory` `800A6594`; mod groups fall to mode 0 (plain) unless a mod answers (12.4) | references/musyx-banks | 2026-12-30 (P99: R7) |
| `music.fade` | action | fade-out `801C7590(song, frames)`, fade-in `801C7994(song, frames)` | entities/main-dol-layout | 2026-12-30 |

`menu.music` (A.3) and `stage.music` (A.13) choose the music of a screen and of a stage.

### A.16 `gfx` and `ui`: drawing

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `gfx.outline` | veto | GcOutline::Draw `802E13F8` (used by `model-outline`) | entities/model-outline | first |
| `gfx.clear_color` | action | the clear colour `8025A0E8` (a GXColor, through GXSetCopyClear) | entities/boot-and-title | 2026-12-30 |
| `ui.sprite` | action, from `frame` or `menu.update` | draws a picture (a texture record, or a region of one) with the game's own SnDraw::DrawTiledSprite `80154A1C` at a draw priority | entities/menu-framework | 2026-12-30 |
| `ui.pointer` | API | the runtime's menu pointer, an arrow drawn by the host over the picture: show, hide, position follows the mouse | host (`runtime/src/mouse_pointer.cpp`) | 2026-12-30 |
| `ui.texture_swap` | API | replaces a texture by its hash while the game runs: a live entry in the mod's aurora replacement source (`texture.hpp:46-105`) | host | 2026-12-30 |

### A.17 Internal (runtime only, not for scripts)

| Hook point | Kind | Guest function | Vault | Added |
|---|---|---|---|---|
| `vfs.lookup` | internal (VFS) | `80252DD4` archive lookup | references/fsm | first |
| `vfs.open` | internal (VFS) | `80299D7C` file open | references/fsm | first |
| `vfs.mount` | internal (VFS fallback) | `80252FB0` mount `oga2.apf`. Dropped in phase 3 (F15, 17.7 item 1): a composed archive past the limits is refused | references/fsm | first |
| `pack.handlers` | internal (thunks) | `80252638` set handler type 0x20-0x2F | references/fsm | first |
| `select.costume_list` | internal (wrap, C++ handler) | the character select costume picker `OpenCostumeList` `801B3F68`: five 0x2C-byte items at work +0x32730 + 0xDC x player and five label sprites; builds the list from `costume.list` / `costume.owned`, shows five rows and scrolls past them; base body unchanged while the fighter's list holds only its vanilla costumes (12.2.8). As built in phase 6 (17.10 item 9): seven runtime-tier handlers on `ShowCostumeList` `801BE158`, `OpenCostumeList`, `UpdateGrid` `801B6E40`, `GetCostumeFlags` `80193574` (by caller: `ShowCostumeList`, `HideCostumeList` `801BDD34`, the random pick, the roll), the random pick `801B7850`, the Tournament roll `801BE6BC` and `LoadCostumePac` | entities/character-select | 2026-12-31 |
| `adventure.party_costumes` | internal (wrap, C++ handler) | the party select costume list `80180214` (work +0x114) and its icons `StateSetupCostumeIcons` `8017D28C`, as `select.costume_list` (12.2.8) | entities/adventure-menus, entities/menu-framework | 2026-12-31 |
| `fighter.code` | internal (getter; its table is relocated, 8.3) | `80073784` | references/character-ids | first |
| `fighter.stats` | internal (getter; its table is relocated, 8.3) | `80073648` | references/character-ids | first |
| `fighter.model` | internal (getter; its table is relocated, 8.3) | `80098678`; the getter reads the relocated row of the fighter for vanilla indexes 0-4 and asks `costume.model` (A.9, 12.2.8) for an extended index (variant = index), so one wrap on `80098678` serves its 15 calls in 11 functions; the inline readers of the same rows are `fighter.part_records` and `fighter.head_offset` | references/character-ids | first |
| `fighter.head_offset` | internal (getter; its table is relocated, 8.3) | `BattleData::GetCharaHeadOffsetY` `800AD3F0` (`character.head_offset_y` `0x803025F8`, site `800AD400`; callers `80041434`, `80022C04`, `80083F44`, `801691B0`, `801EC614`): the relocated row for indexes 0-4, the costume's `head_offset_y` from `costume.model` for an extended one, slot 0 when negative (12.2.8) | references/character-ids | 2026-12-31 |
| `fighter.part_records` | internal (wraps, C++ handlers) | the part-record readers `ResetModelState` `80095AE0`, `SetAllPartsVisible` `800982F8`, `ApplyPartVisibility` `800983D0`, `SetPartsVisibleByChara` `800984EC`, `ApplyDefaultPartVisibility` `800985B8`: for an extended costume the base body's steps on the costume's record in mod RAM; `CharaAction::InitShapeTable` `80036B48` (only caller `SetupFighter` `80035F48`, `8003640C`): the costume record's names and a one-shot for the record's words +0 / +4 at the next `SetShapeVisibility` `80036894` of that fighter (`8003643C`) (12.2.8) | references/character-ids | 2026-12-31 |
| `fighter.costume_branch` | internal (wrap, scope) | `CmdBranch` `80023E50`, condition 0x21 (`80024844`): `fighter.model` answers with the `costume.logic` costume of the fighter while the base body runs (12.2.8) | references/moveset-files | 2026-12-31 |
| `stage.files` | internal (getter; its table is relocated, 8.3) | `801299F4` | entities/stage-select | first |
| `adventure.event_table` | internal (scopes) | unpack `80188278`, getters `801896D4`-`80189BC8`, `StartEventScript` `80189450` | references/adventure-map-scripts | first |
| `adventure.event_panel` | internal (wrap, C++ handler) | the map menu's own readers of the event row, `SetupInfoLine` `8018DE9C`, `SetupDetailPanel` `8018E568`, `SetupPortPanel` `8018E910`, `OpenDetailPanel` `8018F600`, `OpenPortEventList` `8018FBA8`: after the base body the picture numbers of fields whose compiled value names a registry entry (opponent, stage, rule, bonus) are replaced by that entry's pictures | references/adventure-map-scripts | 2026-12-30 (R8a) |
| `adventure.area_pictures` | internal (wrap, C++ handler) | the area pictures of the running campaign (12.5): at the entry of `KSAdvWorldMap::SetupSprites` `80174E90` (only caller `StateWaitLoad` `80177560`, after `buff/adv_world_map.pac` filled group 3) records 0x14 + area (chart) and 0xC4 + area (name) of group 3; after the base body of `ConfirmMessage::LoadTextureCallback` `801D5B74` (unpack thread, before `ConfirmMessage::Update` `801D62C0` leaves state 0) record 9 + area of the confirm group (work +0x14) when the work's id is 5-0x14. A record is 0x18 bytes (`TexObj::AttachHeader` `802CC5F4`): the handler writes +0 (TPL descriptor), +0xC (GX format), +0x10 / +0x12 (width, height) and keeps +4 (the vanilla TPL buffer `TexMan::Close` frees); nothing is written for vanilla campaigns | entities/adventure-map | 2026-12-30 (R8d) |
| `save.read` / `save.write` | internal (store) | accessors `80073C14`-`80076F0C`, card task `8007C488` | entities/save-record, entities/memory-card-dialogs | first |
| `heap.alloc_failed` | internal | `AllocFromHeap` `802BC2C4` and `AllocHandleFromHeap` `802BBEE4`: a 0 from the slot-15 call is reported and retried in the mod heap, slot 14 in mod RAM (11.3). Dropped in phase 3 (F15, docs/mod-system-phase3.md): there is no mod heap and no slot-14 retry | entities/main-dol-layout | first |
| `heap.mod_heap_reset` | internal | after `Mem::DestroyHeap` `802BC99C` destroys slot 15 (only from `SoftReset` `8007F3D0`) the runtime rebuilds slot 14 as one free block (11.3). Dropped in phase 3 with the mod heap (F15, docs/mod-system-phase3.md) | entities/main-dol-layout | 2026-12-30 (P99: R6b) |
| `sound.resident_bank` | internal | after `oga2_base` is pushed in `PrjRoot::Create` `80072B38`: pushes the resident mod bank and marks it with `SoundRes::SetResident` `8023280C`, so no scene pop waits for it (11.2) | references/musyx-banks | 2026-12-30 (P99: R7b) |
| `sound.pop_group` | internal (integrated fix, 9.6.1) | `SoundBank::PopGroup` `80231520`: a drained deferred pop clears the FX base with the deferred group's word, not the caller's (11.2). Built in phase 3 (17.7 item 21) | references/musyx-banks | 2026-12-30 (P99: R7b) |
| `treasure.voice_group` | internal (filter, C++ handler) | `GetWaveGroupId` `801F15E0`: the packed sound word of a Treasure voice page comes from constants, and an extended character gets 0 (which merges into `oga2_base`), so the handler answers its bank's word from the registry (11.2, 12.4) | references/musyx-banks | 2026-12-30 (P99: R7b) |
| `status.effect_banks` | internal | the particle-bank and common-model bindings of `Battle::Setup` `80051864` (the wrap `special_game.stage` also uses) and of the stage and fighter loads: mod particle files get free bank numbers above 0x6F, mod models free common model numbers (12.8 item 3) | entities/status-effects | 2026-12-30 (P99: R10) |
| `select.costume_pac` | internal (wrap, C++ handler) | `KSCharSelect::LoadCostumePac` `801BA25C`: TexMan slot id + 0xD and the loaded flag at select work +0x18 + 4 x id for vanilla ids; an extended id gets a pool slot and a flag in a side block. As built in phase 6 (17.10 item 11): an extended id's pack loads into group 0x48 + i through the game's own load, its entries sent there by a wrap of `OnCostumePacLoaded` `801BA120` | references/character-ids | 2026-12-30 (R5h) |
| `character.flag_set` | internal (wrap, C++ handler) | `PrjRoot::IsCharaInFlagSet` `800736E0`: an extended id answers the registry field `pirate` (R5x, settled: the set is every id but Smoker, Eneru, Ohm, Vivi, Tashigi and Kuina; read by Trace's intro line choice `PickIntroVoice` `800991AC` and by `CollectEntrantMasks` `80070A90`) | references/character-ids | 2026-12-30 (R5h) |
| `character.entrant_masks` | internal (wrap, C++ handler) | `PrjRoot::CollectEntrantMasks` `80070988`: an entrant with an extended id is tested against the caller's mask through the registry's mask flags (8.3 `mask` quirks) instead of 1 << id. Its outputs (R5x, settled): return = entrants in the mask, then `won` (the entrant at battle work +0x870, the last round's winner, set by `PrjRoot::ReportBattleResult` `800725A8`), `other`, `male` (registry field `male`, attribute byte 0 of `0x802EF460`, every entrant) and `pirate` (`flag_set`); the only consumer is the announcer's `PrjRecord::SelectVoiceFromSet` `80077310`, which vanilla never reaches (set mask 0) | references/character-ids | 2026-12-30 (R5h) |
| `stage.round_drawn` | internal (wrap, C++ handler) | `Battle::PickNextStage` `800524B0` stores the drawn stage at battle +0x7AC unconditionally (`800524C8`) and sets battle flag 0x800 only below 0x14 (`800524D0` / `800524DC`); the handler sets the flag for an extended stage too | entities/stage-select | 2026-12-30 (R5h) |
| `adventure.event_unlocks` | internal (wrap, C++ handler) | after `AdvUnlock::OnEventUnlockStage` `801782FC` (20 stage rows) and `AdvUnlock::OnEncounterWon` `8017812C` (15 special-game rows), the handler opens the extended stages and games whose registry unlock event {captain, area, node, event} matches | entities/grand-adventure | 2026-12-30 (R5h) |
| `battle_menu.exit_settings` | internal (wrap, C++ handler) | `KSBattleMenu::ApplyExitSettings` `801ADA80`: after the base body the runtime runs `training.stage` (stage 0xC at `801ADE9C`) and `special_game.mount` | references/character-ids, entities/training-mode | 2026-12-30 (R5h) |
| `adventure.party_supports` | internal (wrap, C++ handler) | `KSAdvPartySel::SetupSupportList` `8017D754`: pictures support id + 0xAD (`8017D970`), id + 6, group + 0x6A; a cell with an extended support gets registry pictures | references/character-ids | 2026-12-30 (R5h) |
| `belonging.find` | internal (wrap, C++ handler) | `BelongingTable::Find` `801786B8` copies all 125 records to its stack; an index from 0x7D or a name the vanilla table lacks is answered from the registry | references/character-ids | 2026-12-30 (R5h) |
| `special_game.slot` / `special_game.ranking_table` | internal (wrap, C++ handler) | game id to record slot (`KSSpgameSel::GetUnlockIdForGame` `80173514`) and battle type and level to high-score table (`BattleRule::GetSubGameTableNumber` `800A8B44`); extended games get slots and tables in the extended record | entities/special-games | 2026-12-30 (R5h) |
| `status.route` / `item_effect.route` | internal (wrap, C++ handler) | `CharaStatus::Set` `800921F0` (vanilla ids 0-0x12) and `SetStatusForDuration` `8009276C` / `SetStatusDefaultDuration` `80092824` (slots 0-9): other ids go to the fighter's side block (12.8); the A.10 points sit on the same entries | entities/status-effects | 2026-12-30 (R5h) |
| `record.route` | internal (record route) | each record accessor of 8.3 (`tables.toml` section `save_record`, one wrap per accessor): a vanilla index runs the base body, an extended index reads or writes the extended block of the record `*(r13-0x77B0)` points at | entities/save-record | 2026-12-30 (R5h) |
| `record.mirror` | internal (record route) | the whole-record functions `SnapshotRecord` `8007607C`, `RestoreAdventureSlots` `80076010`, `HasUnsavedChanges` `800760D8`, `RefreshCompareCopy` `800761E8`, `LoadSave` `8007621C`, `LoadSaveKeepSound` `800763B8`, `InitDefaults` `80076610` repeat their copy or reset on the extended blocks | entities/save-record | 2026-12-30 (R5h) |
| `record.sanitise` | internal | after `CreateSaveBuffer` `80076554` copies the record for a card task, the sanitiser of section 13 rewrites the `[[record_field]]` rows in that buffer | entities/save-record | 2026-12-30 (R5h) |
| `pause.record_rows` | internal (wrap, C++ handler) | `PauseRecord::Init` `80161B9C(menu, arg, sort)`, the pause menu's record page: for each open id (loop `80161CD4`, count +0xC) a row of 0x7C at work +0x24 (`CopyCharaTreasureData`) with sort key `0x803119C0`[id] (site `80161C38`) and a pointer at +0xBC4, sorted with the `CompareBy*` functions of `0x80311980`; four `MenuItem`s follow at +0xC24 in the 0xD1C work, so after the base body the handler builds the rows and pointers of extended ids in a side block, which the page's update and draw read through the same hook. Readers it wraps (R5af): `PauseRecord::Update` `80161250` (`qsort` of the pointers +0xBC4 over the count +0xC at `8016136C`, scroll +0xE clamped to count - 0x10) and `PauseRecord::Draw` `80161688` (16 lines, pointer +0xBC4[line + scroll] at `80161714`; row +0 id, +8 time, +0xC, +0x10; name picture `0x80311990`[id] = 0x60 + id of group 0xB at `801617F4`, a `[[table]]` the earlier audits missed); the rows themselves are reached only through the pointers, also by the comparators `CompareByCharaOrder` `8016122C` (+4), `CompareByTime` `8016110C` (+0x5C), `CompareByDamage` `801610C4` (+0x58), `CompareByHits` `8016107C` (+0x56), so extended rows can live anywhere and only the pointer list and count need the side block | references/character-ids, entities/battle-pause-menu-and-cheats | 2026-12-30 (R5ae, R5af) |
| `treasure.character_wheel` | internal (wrap, C++ handler) | `TreasureCharMenu::Init` `801EF7A4`, the Treasure Character wheel (update `801EF530`): three passes unrolled by 8 (`801EF900`) fill the words +0x38 / +0x98 and the slot bytes +0xF8 of its 0x118-byte work, and `li r3,0x18` (`801EF998`) stores the count byte +0x110, both read with `lbz` + `extsb` (`801EF0C4`-`801EF148`); the arrays are back to back, so the handler keeps the 24 vanilla slots and gives extended characters their slots in a side block (the signed bytes keep the vanilla slots 0-0x17, so no value above 0x7F reaches them; R5z was dropped). Readers it wraps (R5af): `SetCharaAvailable` `801EF074(menu, slot, flag)` (returns for slot >= 0x18 at `801EF088`, then rebuilds +0xF8 and +0x110 from the 24 words, `li r0,6` / 4 per pass at `801EF09C`; called by `TreasureCharData::Update` `801ED520` for each closed position), `GetSelectedCharaId` `801EF170` (`0x80318988`[+0xF8[+0x10]], `801EF194`), `Draw` `801EF1A8` (count +0x110, slot +0xF8[(i + +0x10) mod count], +0x98[slot] at `801EF31C`, name picture 0x50 + `0x80318988`[slot]) and `Update` `801EF530` (+0x110, +0xF8, +0x98, `801EF5B4`-`801EF728`) | references/character-ids, entities/treasure-menu | 2026-12-30 (R5aa, R5af) |
| `treasure.gallery_rows` | internal (wrap, C++ handler) | `TreasureGallery::Init` `801DFA04`: the 0x1E8 work "TREASURE_GALLERY_MAN" with four arrays of 24 words at +0x18, +0x78, +0xD8, +0x138 back to back and fields from +0x198 (fills `801DFB94`, `801DFC48`; `Update` `801DF088` at `801DF158`, `801DF88C`), of which `TreasureScrollMenu::Init` `801DD5A8` reads 0x18 entries (`801DF1B0`); extended characters get their four words in a side block and a runtime page of the scroll list. Readers (R5af): the arrays are keyed by gallery position (`0x80318988`), not by id; +0x18 (art state) and +0xD8 (new flag) are written and read only by the per-frame loop of `TreasureGallery::Update` `801DF088` (`801DF860`-`801DF880`), and +0xD8 has no reader (`TreasureScrollMenu::Init` `801DD5A8` drops its r6); +0x78 (enabled) is read by `TreasureScrollMenu::DataInit` `801DCA7C` through scroll work +8 and +0x138 (texture records, written at `801DF134`-`801DF160`) by `TreasureScrollMenu::DrawItems` `801DC128` through scroll work +4, both stored by the call at `801DF1BC` with the count `li r3,0x18` (`801DF1B0`); so the handler passes side arrays and the larger count to that call and runs the two `Update` loops over them, and the scroll menu sizes its own list from the count (`TreasureGallery::LoadPicture` and `UpdateCharacterList` `801DE4E4` use only the selected position) | references/character-ids, entities/treasure-menu | 2026-12-30 (R5ae, R5af) |
| `treasure.share_rows` | internal (wrap, C++ handler) | `Treasure::InitBelongings` `801DB8B8` and `Treasure::Init` `801DBD50`, which allocate the 0xD6C share block "TREASURE_SHARE_DATA" (pointer r13-0x75D8): belonging flags 24 x 0x24 at +8 (fills `801DBC20`, `801DBC9C`), cursor fields +0x368, rows of 0x68 at +0x380 (`CopyCharaTreasureData`, `801DBA44`, `801DBED8`), fields from +0xD40; the rows of extended ids live in a side block next to the share block. Readers it wraps (R5af, every function through r13-0x75D8): belonging flags +8 in `TreasureCharDataBelong::Init` `801F0A70` (`801F0B4C`) and `HandleInput` `801EFA4C` (`801EFC58`, `801EFD40`); rows +0x380 in `TreasureCharData::Update` `801ED520` (row +8 of each wheel position at `801ED5C4`, rows +0x58 / +0x5C / +0x60 of the selected id at `801ED614`-`801ED674`), `TreasureCharData::Setup` `801ED07C` (the same words of row 0, no index, `801ED09C`-`801ED0FC`) and `HandleModelViewInput` `801ECB78` (row byte +4, `801ECD78`, `801ECDA8`); `Treasure::Update` and the list draws read only +0x368 and +0xD40, not the arrays | references/character-ids, entities/treasure-menu | 2026-12-30 (R5ae, R5af) |
| `texture_slot` | internal (slot map over the relocated `texman.slots`, 8.3) | the TexMan slot of a character's texture group, slots of the 72-word table `0x803E3248` (slots 0-0x47, `TexMan::Init` `802CC444`; formed only inside TexMan, no slot check): id + 0xD in the character select (`Create` `801C13B4` loop `801C14AC`, `LoadCostumePac` `801BA25C`, `Suspend` `801C11EC`, `SuspendForStageSelect` `801C138C`, `ReleaseResources` `801B99DC`) and id + 0x11 in the party select (`SetModeParams` `80181EEC`, `ReleaseResources` `80181ACC`). The copy has 256 slots (264 words: `Init`'s clear count `802CC454` widens from 3 to 11 steps of 24); extended index i (0-0x3F) gets slot 0x48 + i in the select and 0x88 + i in the party select, past the vanilla slots 0-0x47, applied by the widened loops and `select.costume_pac`; the free pool 0x30-0x3F of `TexMan::Open` `802CC2B4` keeps its six users | references/character-ids | 2026-12-30 (R5ae) |

### A.18 The runtime's features on this catalogue

| Feature | Built from |
|---|---|
| `model-outline` | `gfx.outline` veto; an `options.toml` switch |
| `cheats-menu` | `menu.pause` entry opening a mod screen; `battle.damage`, `battle.clock`, `fighter.hit_reaction`, `battle.hit_result`, `fighter.gauge` (phased filters); `battle.tick` with `opga.fighter` for the HP refill; `fighter.add_gauge` |
| `mouse-menus` | `input.pointer`, `input.button` and `input.capture` (the left mouse button), `menu.update`, `menu.targets`, `menu.pick`, `input.pad` (presses A once the pointed item is selected), `ui.pointer` |
| `credits-skip` | `adventure.credits.scroll`; `input.button.press` of the left mouse button, or of a gamepad button bound to the same GameCube control (`input.bindings`; the press's device tells a gamepad from a key); `adventure.credits.skip` |
| `quick-start` | `scene.result` (autoload result 0 passed on as 1 or 3, logos result 1 as 3) and `gfx.clear_color` (the logo scene's last clear colour); `card.task.start` (adopts the boot load), `card.dialog` (boot load texts 2, 3, 4, 0xF, 5, 0x2A, 0x2B, 0x2C; the new save's 2, 0x14, 0x10, 0x11), `card.task.end` with result no data (after 0xF or 0x2C) and `card.follow_up` (mode 3, the new save the boot load waits for) |
| `adventure-autosave` | `settings.get("auto_save")` (saves only with the game's own Auto Save on); `adventure.map.idle` (reason battle or area: the save is made there), `adventure.map.area_entered` (marks that the next idle follows an area change), `adventure.map.exit`, `adventure.credits.end`, `menu.top.auto_save`; `adventure.map.save` (holds the map while it saves), `card.task.start`, `card.dialog` (texts 2, 0x10, 0x14, 0x15, 0x11), `record.changed`; `ui.sprite` for the "Saving" word |

The card texts are those of vault: entities/memory-card-dialogs; the quick-start results are from vault:
entities/boot-and-title.

The runtime's own mod systems (not mods, not on the Mods page) are built from the internal hooks of A.17 and a few
mod-facing ones:

| System | Built from |
|---|---|
| virtual file system (6) | `vfs.lookup`, `vfs.open`, `vfs.mount` (mount fallback in mod RAM; dropped in phase 3, F15), `pack.handlers` |
| extended content ids (8.3) | the relocated getters `fighter.code`, `fighter.stats`, `fighter.model`, `fighter.head_offset`, `stage.files`; the side blocks `select.costume_pac`, `pause.record_rows`, `treasure.gallery_rows`, `treasure.share_rows`, `treasure.character_wheel`, `texture_slot`; the id answers `character.flag_set`, `character.entrant_masks`, `stage.round_drawn`, `adventure.event_unlocks`, `battle_menu.exit_settings` (with `training.stage`, `special_game.mount`), `adventure.party_supports`, `belonging.find`, `special_game.slot` / `special_game.ranking_table`; the pages of `select.characters`, `select.stages`, `select.supports`, `select.captains`, `menu.special_games`, `menu.card_sets` |
| extended record and saves (8.3, 13) | `record.route`, `record.mirror`, `record.sanitise`, `save.read` / `save.write`, `record.loaded`, `record.unlock_notice` |
| compiled Grand Adventure data (12.5) | `adventure.event_table`, `adventure.event_panel`, `adventure.area_pictures`, `adventure.campaign` and the campaign providers of A.14 |
| status and item side blocks (12.8) | `status.route`, `item_effect.route`, `status.effect_banks`, `item.types`, `item.find_hit_type`; the runtime HUD layer through `status.icon` / `item_effect.icon` |
| sound service (11.2, 12.4) | `sound.resident_bank`, `treasure.voice_group`, `sound.play` (queued one-shot mod sounds); the integrated fix `sound.pop_group` (9.6.1) |
| mod heap (11.3) | `heap.alloc_failed`, `heap.mod_heap_reset` (both dropped in phase 3, F15: there is no mod heap) |

### A.19 Phase 0: the points the bundled mods use, as built

Correction B7 of `docs/mod-system-phase0.md`: the hook points of the six bundled mods are built on the sites the
modules used before (40 `wrap` rows, now `provider = "hub"`); contexts still carry the call's `CpuContext` for the
actions that call the game (correction B3), and a few catalogue entries are not built yet or are built differently.
Groups in `runtime/src/mods/points/<group>.{h,cpp}`; each header states its points.

| Point (kind) | Site | Differs from A.1-A.17 | Used by |
|---|---|---|---|
| `scene.result` (phased filter), `scene.change` (event) | `8006D934` | as A.1; context `branch` = child +0xA | quick-start |
| `input.pad_read` (event) | none: the PADRead HLE, once per read before the keyboard and mouse are added | new; the phase-0 stand-in for `input.pad` / `input.capture` | mouse-menus |
| `menu.top.mode` (filter, u32) | `801CF608` | new: the mode `KSTopMenu::Create` opens in (part of `menu.top`) | credits-skip (test only) |
| `menu.top.auto_save` (filter, bool) | `801CEC28` | applied only when the main menu opens after the credits (vanilla false) | adventure-autosave |
| `menu.top.auto_save_test` (phased filter) | `801CE744` | new: around the test state | adventure-autosave |
| `menu.texture` (provider, key group << 16 \| index) | `802CC200` | as A.3 | cheats-menu |
| `menu.pause` (list of item types) | `8015F70C` | as A.3 on `BuildItemList` instead of `PAUSE_MENU_Init` `80160CC0`; the adapter lays the rows out again | cheats-menu |
| `menu.pause.input` (event), `menu.pause.selector` (phased filter) | `8015FBA8`, `8015EA5C` | new: the item's A and its selector, until the mod screens of 12.1 exist | cheats-menu |
| `menu.update` (event, key: screen in the context) | 17 screen functions of A.3 (`801C19DC` after its base) | as A.3; action `ReplaceFrame()` on the sea map stands for `menu.pick`'s glide | mouse-menus |
| `card.task.start` (event) | `8007C488` | as A.5 without `.text` / `.end`; context `followUp` | quick-start, adventure-autosave |
| `card.task.update` (phased filter) | `8007BB60` | new: the phase-0 form of `card.task.text` / `card.dialog`; the claims of texts stay in the mods | quick-start, adventure-autosave |
| `card.window` (phased filter) | `801D5D10` | new: around the card window's draw (the "Saving" word, for `ui.sprite`) | adventure-autosave |
| `card.follow_up` (action) | `8016E938` | as A.5 for the boot load only; called from `card.task.update`'s after half | quick-start |
| `battle.tick` (event), `battle.damage`, `battle.hit_result`, `battle.clock` (phased filters) | `800A2EBC`, `80092F88`, `800543A0`, `800A2C38` | as A.8 | cheats-menu |
| `fighter.hit_reaction` (phased filter) | `8003EA30` | as A.9 | cheats-menu |
| `adventure.map.idle` (event) | `801A4AE4`; reason from `801A68F0` (battle) and `801A2240` (area) | fires on every idle frame with `reason`; action `Hold()` stands for `adventure.map.save`'s wait state | adventure-autosave |
| `adventure.map.area_entered`, `adventure.map.exit` (events) | `801A2240`, `8019D378` | as A.14 | adventure-autosave (exit) |
| `adventure.credits.scroll` (event, action `Skip()`), `adventure.credits.end` (event) | `801CE2D4`, `801CE634` | as A.14 (`end` only after a staff roll) | credits-skip |
| `adventure.credits.scroll_end` (event) | `801CE2D4` | new: the scroll step moved the menu on | credits-skip |
| `gfx.outline` (veto), `gfx.clear_color` (action) | `802E13F8`, `8025A0E8` | as A.16 | model-outline, quick-start |

Not built yet for these mods: `settings.get` (the mods call `IsAutoSave` `80073CE0`), `record.changed` (`800760D8`),
`card.save` (the mods call `8007C488`), `ui.sprite` (`80154A1C`), `input.button` / `input.bindings` (the credits skip
reads the host input directly), `menu.targets` / `menu.pick` (the per-screen adapters are still in the mod).

Phase 3 (17.7 item 10) bound these points for scripts: `frame` and `scene.change` (new sites `8007F4BC`, `80071DCC`),
`scene.result`, `menu.top`, `menu.grand_battle`, `menu.top.mode` (an event for scripts), `menu.pause` (with an adder),
`battle.tick`, `battle.damage`, `battle.clock`, and the new `battle.start` / `round_start` / `ko` / `end`, `ai.level`
and `stage.music` (eight new sites with `8007763C`, 17.7 item 18). The other points of this table stay C++ only.

## Appendix B. Example: a new fighter

```
mods/gear-luffy/
  mod.toml
  content/characters/gear-luffy/
    character.toml            code = "glf", base = "vanilla:luf" (defaults), files by role, stats, unlock
    voice.toml                event kinds -> cues
    ai.toml                   mode weights per CPU level, preferred commands
    moves.toml                command list and hit data as text (formats settled by R2, 12.2.3)
  packs/oga2.apf/chara/glf_a.pac/pack.toml    status / ap / param / firearm entries
  files/oga2.apf/chara/glf_b.pac             animation bank (whole file)
  files/oga2.apf/chara/glf_c.pac             voice bank (whole file)
  content/sounds/voice.toml                  cues -> sounds/*.ogg (converted to ADX, appended to oga_bgm.afs)
  sounds/*.ogg
  textures/                                  retextures of the base model
  lang/en.toml                               name, move names (command chart), profile, unlock notice
  scripts/main.luau                          fighter.action handlers for two scripted moves
```

At load: the fighter gets extended id 0x20 (the first character id, 8.2) and its rows in every relocated table, filled from Luffy's rows and then
from its own data; its files are its own (`chara/glf_*`); the character select shows it on page 2, its menu pictures
come from the text service, its voice and AI providers are bound to its key. In battle it is fighter 0x20, and it can
meet Luffy and any other fighter based on Luffy. Luffy's hard-coded quirks apply only where the mod keeps the quirk
flags it copied. Its results go to its row of the extended record, saved to `ModSaves/.../gear-luffy.toml`; the GCI
sees only vanilla ids (an adventure crew slot holding it is written as its `save_fallback`).

As built in phase 6 (17.10): the files are served under the canonical code `x20` (`chara/x20_1p_a.pac`, ...), not
`glf`; a role names a pack of the mod or `{ from = "vanilla:luf", edits = "<file>.pack.toml" }` in `[files]` of
`character.toml` (a `files/oga2.apf/chara/glf_*` file would not be read by the fighter); the voice set is `[voices]` in
`character.toml` (cues in `content/sounds/*.toml`, 16-bit PCM WAV); the fighter is on the character select's runtime
page 1 (Z) when `visible = true`, its face and name from `[files.menu]`; `ai.toml` and `moves.toml` are not built (a
script provider on `ai.*` is the AI profile, the moveset ships as raw entries of a derived `a` pack, `_status.bin`
through `tools/chara-status.mjs`); `fighter.action` is not a point yet.
