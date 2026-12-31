# Mod system phase 2: data

Phase 2 of `docs/mod-system-design.md` 18.1 adds the following, on branch `feature/mod-system` with one commit per
verified step, on top of phase 1 (`docs/mod-system-phase1.md`, design 17.5):

- composed `oga2.apf`, AFS and `.nxd` files;
- pack entry edits;
- table schemas for documented tables;
- hiding menu entries.

The game keeps reading its own formats with its own code, and the runtime serves composed files (design 6.2). As in
phase 1, nothing runs mod code yet.

Format facts come from the vault: references/fsm ("Node table", "Key words of a pack entry", "Chunk", "Bank files",
"Writing a node table", "Boot headroom"), references/afs ("Writing an AFS") and entities/disc-layout. The Python
prototypes `programs/ModResearch/r1/fsmw.py` and `afsw.py` and the readers `programs/ApfTools/fsm.py` and `pac.py`
are the reference implementations: each C++ writer is tested against them and against the disc.

## Decisions

- **E1. Composed files are range maps, not copies.**
  - A composed archive is a list of ranges. Each range comes from the vanilla file, a mod file, or a small generated
    file in `Cache/mods/<set-hash>/`: the header and node table, an AFS header, a rebuilt pack.
  - The DVD layer (`dvd.cpp`) gets a range-mapped entry kind beside the plain host file. Its reads stitch the ranges
    together, and its size and disc slot come from the composed length.
  - Nothing large is copied, so a set that adds one texture to `oga2.apf` costs a few kilobytes in the cache.
  - With no mod touching an archive, the vanilla file is served exactly as before.
- **E2. Mod paths.**
  - **`oga2.apf` entries:** `files/oga2.apf/<path inside the archive>`, matched without case like the game's lookup.
    An existing path replaces that entry; a new path adds a file node, with its directories created as needed.
  - **AFS entries:** `files/<name>.afs/<index>.<ext>` (decimal index, e.g. `0123.adx`) or `files/<name>.afs/@<name>`
    (entry name from the name table) replaces an entry. Any other file name is appended. Appended entries take the
    next indexes in load order and then by file name, and the report lists each appended entry with its index and its
    stream id (`0x8000 + index` for `oga_bgm.afs`, `0xA000 + index` for `eventeng.afs`; vault references/afs). Stable
    ids for appended sounds are the sound registry's job in phase 3.
  - **`.nxd` slots:** `files/oga2.apf/<bank path>.nxd/<slot>.pac` replaces a slot (decimal index). Appending uses the
    first free index or `+<name>.pac`, and the report gives the index. Every slot is padded to the bank's slot size, and
    a slot pack larger than the slot size is a load error.
  - **Pack edits:** `packs/oga2.apf/<pack path>/pack.toml` (design 7.1). The rebuilt pack is a replaced `oga2.apf`
    entry.
  - D6 of phase 1 (archive folders are skipped as "phase 2") is lifted for these three kinds.
- **E3. Order and conflicts.**
  - Mods apply in load order. A later whole-entry replacement wins and is reported as an override.
  - A pack edit applies on top of the pack as the earlier layers left it, whether vanilla or replaced, and is reported
    when it edits a replaced pack (design 5.5).
  - Byte patches of one entry merge when their ranges do not overlap. Overlapping ranges are an error naming both mods.
- **E4. The cache key** is the set hash (phase 1 D4). The generated parts are written once per set into
  `Cache/mods/<set-hash>/`, and a set whose folder already holds them reuses them. A partial or stale folder (version
  stamp, a missing part) is rebuilt.
- **E5. Writer limits are checked, not assumed** (design 6.2):
  - paths up to 63 characters, no duplicate paths;
  - offsets below 2 GiB;
  - for `oga2.apf`, the boot headroom: about 2,480 added files and 300 sibling levels. Past it, the set is refused with
    a clear error. The mod-RAM fallback of design 6.2 comes with mod RAM in phase 3;
  - AFS: at most 0x2000 entries, each entry below 128 MiB;
  - `.nxd`: slot size.
- **E6. Table schemas start with a small set of `main.dol` tables** whose layout the vault documents with addresses.
  They are edited in guest RAM after the DOL is loaded and before the game reads them (design 7.2). Pack-internal
  tables (event rows, routes) come with their systems in phases 7 and 8. Each schema is a TOML file in
  `runtime/src/mods/schemas/`, embedded in the executable at build time.
- **E7. Hiding menu entries** starts with the lists the vault documents well enough to hide an entry without touching
  the save record: `menu.top` (entities/top-menu: the five entries come from record +0x15D8) and
  `menu.grand_battle` (entities/grand-battle-menu). Others follow as their lists are reverse-engineered. A hidden entry
  must not change what is saved: record +0x15D8 is part of the save.

## Steps

Each step ends with a build (`build/all.ps1 build`), ctest through `build/all.ps1` only, the step's own check, and
one commit. Each step is a ledger point verified by opga-verifier. Game runs use `OPGA_TEST_USER_DATA_DIR` roots under
`build/mods-check-tmp/` (phase 1 step 3), never `build/native/UserData`.

### Step 1: range-mapped disc files and the composed `oga2.apf`

- `runtime/src/mods/fsm_writer.*` (C++): read an FSM header and node table (methods 0 and 3 for the table, from
  references/fsm "Chunk"; the runtime only needs to read the vanilla table), build a new node table, and write a
  stored (method 0) header + table. The rules are those of references/fsm "Writing a node table": files first, then
  subdirectories in pre-order, next-sibling indexes, padded names, and header counts.
- Range map and DVD entry kind (E1): `runtime/src/mods/composed_file.*`. `dvd.cpp` serves a range-mapped entry, and its
  first-read log line names the mod that owns the range a read starts in (`[mods] oga2.apf:/chara/luf_1p_a.pac from
  <id>`).
- Compose `oga2.apf` from `files/oga2.apf/...` of the mods that are on (E2, E3), with the limits of E5 and the cache of
  E4. The report gets an "Archive entries" section with replaced and added paths, the mod, and what each replaced.
- Unit tests:
  - rebuilding the disc's table gives the vanilla unpacked table byte for byte (0xAC64 bytes, 1,418 nodes; the test
    is skipped when the extracted disc is absent);
  - a C++ port of the walk `802520C0` and the lookup `80252DD4` finds replaced and added entries at the written
    blocks;
  - the limits are checked.
- Game check (`tools/mods-check.mjs`):
  - a mod replaces an entry the boot always reads with a copy of another entry of the same type, and the log shows the
    read served from the mod;
  - a second case adds 2,000 small new files and the game still reaches the title screen (headroom; design 6.2 says
    +2,000 booted);
  - with the mods off, the vanilla file is served (no range map).

As built (`runtime/src/mods/fsm_writer.cpp`, `composed_file.cpp`, `archive_compose.cpp`, `file_layers.cpp`,
`hle/storage/dvd.cpp`; headers in `runtime/include/mods/`):
- `fsm_writer` reads the header and the node table (methods 0 and 3), builds the tree from the table order (a
  directory owns the nodes up to its next sibling), and writes a table and a stored head in the header's byte order,
  with u16 or u32 name offsets and key words, so step 3's packs can use it. `GameWalk` / `GameFind` port `802520C0` /
  `80252DD4`; node starts are computed in table order, since the walk visits later siblings first.
- `ComposedFile` ranges come from the vanilla file, a mod file, a cache file, or memory (when the cache cannot be
  written). `dvd.cpp` keeps a `composed` pointer per entry (carried through `BuildAndPublishRuntimeFst` by path); a
  read segment of such an entry is served by the range map, and its first read in a mod range logs
  `[mods] oga2.apf:/<path> from <id>` (the lower-case path the game looks up). The composed `oga2.apf` no longer fits
  its disc slot and moves past the disc end. Without a `files/oga2.apf/` folder nothing is composed and the read path
  tests one null pointer per segment.
- `PlanFileLayers` lists `files/<name>.apf/` folders over an archive file in `archiveFolders` (no note); AFS folders keep
  a note (step 2). `ComposeModArchives` (`DVDInit`) composes over the archive the layer serves: the disc's, or a mod's
  whole `oga2.apf`; a folder of a mod earlier than that whole file is not applied (warning).
- Structural conflicts are skipped with a warning (a file where the archive has a folder, a folder where it has a
  file); a folder over a `.nxd` gets a note (step 4). E5 refuses the whole composition with an error and serves the
  archive as it is: a path over 63 characters or outside printable ASCII, two files of one mod naming one entry, a
  file of 4 GiB, a composed archive of 2 GiB, more than 3,762 files (1,362 + 2,400, a margin of 81 below the replay's
  2,481), a walk deeper than 300. The written table is read back with the walk and the lookup before it is served.
- The cache is `Cache/mods/<set-hash>/oga2.apf.head` and `oga2.apf.stamp` (writer version, base size and time, head size
  and FNV-1a 64); the head is rebuilt in memory at every start and the file is rewritten only when the stamp or the
  bytes differ. The report has an "Archive entries" section (archive, path, mod, what it replaces).
- `--mods-check` starts no DVD layer, so it does not compose `oga2.apf` and does not see E5 errors.
- Game check: `archive-swap` replaces `memorycard/memorycard_eng.pac` (read by `Memorycard_Init` `8007C488` at every boot,
  its banner and icon only copied into the save buffer) with the vanilla pack plus 0x800 marker bytes, since no pack
  the boot reads has a twin of the same type. The trace shows the stored table read (`off=0x800 len=0xB000`) and the
  entry at block 0x31741 (`off=0x18BAC000 len=0x2111`); the title is the read of `buff/top_main.pac` at its moved
  offset. `archive-many` adds 2,000 files (3,362 in all, data area 0x19000) and reaches the title.

### Step 2: composed AFS

- `runtime/src/mods/afs_writer.*`: read the AFS header and name table, and write a new header with back-to-back
  entries (references/afs "Writing an AFS": entry 0 on a sector, later entries at ceil(size / 0x800) steps, the header
  growing past 0x2000 / 0x3000, the name table at the end).
- Compose `oga_bgm.afs` and `eventeng.afs` from `files/<name>.afs/...` (E2) as range maps. The report lists replaced
  and appended entries with index and stream id.
- Unit tests:
  - rebuilding each disc AFS with no change gives the vanilla header;
  - the ported CRI placement rule (`802A883C`, `adxf_GetPtStat` `802AA258`) finds replaced and appended entries;
  - the 0x2000 limit is enforced.
- Game check: a mod replaces the title-screen music entry with another track's ADX, and the log shows the read served
  from the mod. Find the title BGM's index in the vault (entities/boot-and-title, entities/sound-and-music or the
  name table) and file it if it is missing.

As built (`runtime/src/mods/afs_writer.cpp`, header `runtime/include/mods/afs_writer.h`; `file_layers.cpp`, `report.cpp`,
`hle/storage/dvd.cpp`):
- `afs::ReadArchive` reads the header and the name table; `afs::Place` and `afs::WriteHeader` lay entries out back to
  back (entry 0 at the archive's first offset, or later when the header passes it, the name table after the last entry,
  the file end on a sector); `afs::CriLoad` / `afs::CriFind` port `adxf_GetPtStat` `802AA258` and
  `adxf_GetFnameRangeEx` `802A883C`. Rebuilt with no change, both disc headers come out byte for byte (`oga_bgm.afs`
  0x2000 bytes, `eventeng.afs` 0x3000), with every offset, the name table offset and the file size.
- `ComposeAfs` takes one folder level. Per mod in load order, `<index>.<ext>` (up to nine digits) and `@<name>` (case
  folded) replace an entry as the earlier mods left it, so a later mod can replace an earlier mod's appended entry; then
  the other files are appended in file-name order. A replaced entry keeps its name record, an appended one gets its
  file name (date and the last u32 zero). An appended name that an entry already has is a warning (the file is still
  appended; the warning names the `@` and index forms). Subfolders, an index past the count and an unknown name are
  warnings.
- Ranges: the header from the cache file, runs of untouched entries as single vanilla ranges (adjacent on the disc,
  adjacent in the composed file), each mod file, and the name table from the same cache file after the header. The
  log label of a mod range is `#<index> <name> (stream 0x....)`.
- E5 refusals (the archive is served as it is, with a report error): more than 0x2000 entries, an entry of 0x10000
  sectors or more (0x7FFF800 bytes is the largest), a composed file of 2 GiB or more, an appended name over 31
  characters or outside printable ASCII, two files of one mod naming one entry. The written header is read back with
  the CRI ports before it is served. A base whose stored offsets break the CRI rule (only a mod's whole file can) is a
  warning, and its entries are taken at their stored offsets.
- The cache is `Cache/mods/<set-hash>/<name>.head` (header, then name table) and `<name>.stamp`, as for `oga2.apf`.
  The report's "Archive entries" section gets a second table for AFS entries (archive, index, stream id, entry name,
  mod, what it replaces); `ArchiveEntry` has `index` and `streamId`. `files/<name>.afs/` folders go to
  `archiveFolders` and `ComposeModArchives` picks the composer by extension; the step-2 note is gone.
- Game check `afs`: `title-music` puts the bytes of entry 191 (`bgm_tours.adx`, 0x3EC000) at `0189.adx` over
  `bgm_title.adx` (189, 0x3D3000, stream 0x80BD), the title music on stream slot 0 (a vanilla run reads it at
  0x11479800 as the title starts, and `bgm_titlefx`, 190, stream 0x80BE, on slot 1 about 18 s later at 0x1184C800).
  With the mod on: "[mods] oga_bgm.afs:#189 bgm_title.adx (stream 0x80BD) from title-music", AX slot 0 playing file
  0x80BD, and `bgm_titlefx` read at its moved offset 0x11865800 (+0x19000; 688 entries moved). With it off: no range
  map, the title music at 0x11479800. `runGame` takes a `killMs` for this run (75 s).

### Step 3: pack entry edits

- `packs/oga2.apf/<pack path>/pack.toml` with `[[entry]]` rows: `name` or `index`, and `op` = `add`, `replace`,
  `remove` or `patch` (design 7.1), plus `type`, `keys`, `file` and `patch = [{offset, u8|u16|u32|bytes}]`.
- The rebuilt pack is an FSM archive with stored entries (method 0, `80251F54`). Unchanged entries keep their packed
  bytes, with no recompression, and key words are carried over or taken from the row.
- Merging follows E3. The report lists each pack and its entry operations.
- Unit tests: rebuilding a disc pack with no edit reads back entry for entry (names, key words, unpacked bytes, using
  the method 3 / 7 decoders, `ApfTools/pac.py` as the reference); add, replace, remove and patch; overlapping patches
  from two mods are an error.
- Game check: a pack edit patches bytes of the title-logo texture inside its pack, `tex1_256x128_3bfcee483ef6be60_5`
  (vault references/title-logo-textures; find the pack and entry and file them). The screenshot shows the changed
  pixels, and the logo is unchanged with the mod off.

As built (`runtime/src/mods/pack_edit.cpp`, `cache_file.cpp`, `archive_compose.cpp`, `fsm_writer.cpp`,
`hle/storage/dvd.cpp`; headers in `runtime/include/mods/`):
- `cache_file` holds what `archive_compose.cpp` and `afs_writer.cpp` had twice: FNV-1a 64, the whole-file read, the atomic
  write, the stamp text and `StoreStamped` (reuse when stamp and bytes match, else write both, the stamp last). The
  stamps of the head files are the same text as before.
- `fsm_writer` reads method 7 chunks with its own inflate (`DecodeMethod7`: zlib header, stored / fixed / dynamic
  blocks, the adler-32 and the unpacked size checked). The runtime links no zlib of its own (aurora's zlib-ng exists
  only in the GX build, not in the platform-only test build or the prebuilt package), so the decoder is
  self-contained. `WriteNodeList` writes a node list in its own order. Every pack on the disc lists its files first and
  then the developer's directory nodes, all with next index 0, so `BuildTree` does not apply to packs.
- A pack (`pack::ReadPack` / `WritePack`) is the header, the nodes in table order and each file's packed bytes. The
  rebuilt pack keeps the header fields (byte order, byte 1, align, index width, key words) and the directory nodes,
  writes a stored node table, and lays the entries out one after the other on the pack's align in table order: an
  unchanged entry keeps its chunk byte for byte (method, chunk byte order, the packing tool's garbage); a replaced,
  patched or added one is a stored chunk in the byte order of the chunk it replaces, with key word 0 = 0x6E `n`.
  Added entries go after the last file, before the directories, so no index moves.
- `pack.toml` rows (`ParsePackToml`): `name` (matched without case) or `index` (the place among the file nodes, the
  order of the pack reader `802527C0`), `op`, `type`, `keys` (key words 1-4), `file`, `patch = [{offset, u8 | u16 |
  u32 | bytes}]`. Beyond the plan, `bytes` is a hex string or an array, and `repeat` repeats any value (the game check
  writes 0x2000 bytes as `bytes = "FFFF", repeat = 4096`). A row with a problem is an error and skipped; the others
  apply. `add` needs `type` or `keys`; entry names are at most 31 characters (the 32-byte name of the entry record).
- E3 (`BuildPack`): a mod's names and indexes name the pack as the earlier mods left it, so its own removes do not shift
  its indexes. Byte ranges are kept per entry across the mods; a patch overlapping another mod's range refuses the later
  row with an error naming both mods. A replace or remove of an entry another mod patched drops that patch (warning).
- `ComposeApf` takes `packsDirectory` per source (`<mod>/packs/oga2.apf`). Each edited pack starts from the pack as the
  files/ layers left it: the archive's, or the whole file of the last mod that replaced it; a `pack.toml` of a mod
  earlier than that mod is not applied (warning), one of that mod or a later one is, and its rows say "over the whole
  pack of mod '...'". The rebuilt pack is a replaced entry whose range comes from
  `Cache/mods/<set-hash>/packs/<pack path>` (stamped like the head; from memory when the cache cannot be written), owned
  by the last mod whose rows applied, so the first read logs `[mods] oga2.apf:/<pack> from <id>`. It also gets an
  "Archive entries" row. `dvd.cpp` passes every `packs/oga2.apf/` folder (other `packs/<x>/` folders are a warning) and
  logs `[dvd] oga2.apf: pack /<pack> rebuilt from the pack.toml of <ids>: <n> entry operation(s), <size> bytes (was
  <size>), <cache state>`. A `pack.toml` for a `.nxd` gets a note (step 4).
- The report has a "Pack edits" section (archive, pack, entry, index, op, mod, detail: byte ranges, sizes, key words,
  the base).
- Tests (`opga_pack_edit_tests`): the method 7 decoder; `pack.toml` rows and refusals; add, replace, remove and patch on
  a synthetic pack with its directories kept; the merge of two mods' patches and the overlap error; indexes after a
  remove; a pack edit over a mod's whole pack; the rebuilt pack inside a composed `oga2.apf` with its cache file and
  reuse. On the disc: all 15,955 entries of the 1,362 files unpack (method 0: 173, 3: 2,295, 7: 13,487); the 1,357
  `.pac` files rebuild with no edit and read back entry for entry (names, key words, chunk bytes, directory nodes); six
  packs (methods 7; 3 + 7 big-endian with align 0x800; 0; 0 + 3; 0 + 7; directories only) compared unpacked; the
  title-logo patch composed over the disc.
- The title logo `tex1_256x128_3bfcee483ef6be60_5` is texture 4 of the `.tpl` at 0x1D00 of `logo.gmf`, entry 19 of
  `buff/top_main.pac` (type 1, model bank slot 0xC, method 7); its image data starts at 0x1D00 + 0x21320 = 0x23020 of
  the unpacked entry (XXH64 of its 0x10000 bytes = 0x3bfcee483ef6be60). Texture 0 of the same `.tpl` is the glow,
  `3bfa7b8deca10652`.
- Game check `pack`: `pack-logo` patches 0x2000 bytes from 0x23020 to 0xFF (the logo's first four tile rows, 16 texel
  rows) and the title shows a white bar over SHONEN JUMP'S (x 187-1109, y 63-126 of the 1296x999 capture). White pixels
  (each channel 248 or more) in the top band of the logo area (x 25-75 %, y 5-15 %, 65,448 pixels): 39,458-39,512 on the
  shots at 5, 7 and 9 s with the mod on (0 at 3 s, the logo still sliding in), 397 with it off. The pack grows from
  1,634,126 to 2,024,302 bytes (logo.gmf stored). `tools/mods-check.mjs` takes `OPGA_MODS_CHECK_ONLY=<case>` to run one
  game case.

### Step 4: `.nxd` slots

- Replace and append slots of the five banks (references/fsm "Bank files"; E2), composed as part of `oga2.apf`.
  Slots are padded to the slot size, and the report lists each slot and its index.
- Unit tests: slot offsets, padding, a slot that is too large, append indexes.
- Game check: a mod replaces one `treasure/gallery_n.nxd` or `card/card_normal.nxd` slot with another slot of the same
  bank, and the read log shows the slot served from the mod when that screen loads it. If no scripted run can reach a
  screen that reads a bank, a headless check of the composed bytes plus the boot run is enough; say so in the step's
  as-built note.

As built (`runtime/src/mods/bank_compose.cpp`, `archive_compose.cpp`, `report.cpp`, `hle/storage/dvd.cpp`; header
`runtime/include/mods/bank_compose.h`):
- `kBanks` holds the five banks of references/fsm "Bank files (.nxd)" (path, slot size, slot count). The disc's
  `oga2.apf` has exactly these five `.nxd` files, each its table size with a pack header at every slot. A bank the
  composition starts from must agree: the archive's entry must be slot size x slot count, and a mod's whole `.nxd` a
  multiple of the slot size (its count may differ). Otherwise the bank's slot edits get an error and are not applied;
  the rest of `oga2.apf` still composes.
- Mod paths (E2): `files/oga2.apf/<bank>/<slot>.pac` (decimal, up to nine digits, `0005.pac` = 5) replaces a slot, and
  `<slot>.pac` with slot = the current count appends one (the "first free index" of E2). `+<name>.pac` appends at the
  next free index. Per mod in load order, the indexed files go first in index order (so `133.pac`, `134.pac` append in a
  row), then the `+` files by name. A later mod can replace an earlier mod's appended slot.
- Decisions beyond the plan:
  - A slot past the count is a warning and skipped: no sparse append, because a gap slot of zeros has no pack header
    for the reader.
  - Two files of one mod naming one slot (`8.pac`, `008.pac`): the first by file name is taken and the other gets an
    error. The bank and the archive still compose; E5 refuses the whole archive only for archive paths.
  - A slot file must be non-empty, at most the slot size, and an FSM_v1.2 header whose node table lies inside the file.
    Otherwise it is an error and that file is skipped.
  - Slot file names are not archive paths, so the E5 path checks (63 characters, printable ASCII) do not apply to them.
  - Warnings: a subfolder in a bank folder, a folder over a `.nxd` that is not one of the five, a `pack.toml` at a bank's
    own folder, and a slot folder whose name is not decimal.
- Slot pack edits are built: `packs/oga2.apf/<bank>/<slot>/pack.toml` runs step 3's `BuildPack` on the slot as the
  files/ layers left it. That is the archive's slot (the whole slot, padding included; `ReadPack` ignores what follows the
  pack), or the mod's slot file. A `pack.toml` of a mod earlier than the mod that replaced that slot, or the whole bank,
  is not applied (warning). A rebuilt pack larger than the slot is an error. The rebuilt slot is cached as
  `Cache/mods/<set-hash>/packs/<bank>/<slot>.pac` with a stamp (`kBankWriterVersion`), or kept in memory. Its pack edit
  rows name the pack `/<bank>#<slot>`.
- Composition: `ComposeBank` returns the bank as parts: each run of untouched slots is one range of the base (the
  archive's data, or the mod's whole `.nxd`, owned by that mod), each mod slot file is a range of its own length, and
  each rebuilt slot is a cache or memory range. The rest of a slot is a gap that `ComposedFile` reads as zeros (the
  padding). `ComposeApf` keeps the parts in `Change::parts`. The bank's node moves past the vanilla data like any
  replaced entry, and its size becomes slots x slot size. Mod-owned ranges are labelled `/<bank>#<slot>`, so the first
  read logs `[mods] oga2.apf:/buff/eventface.nxd#3 from <id>`. `dvd.cpp` logs `[dvd] oga2.apf: bank /<bank> slots from
  <ids>: <n> replaced, <n> appended, <n> rebuilt; <slots> slots of 0x<size> (was <n>), <bytes> bytes`.
- Report: `ArchiveEntry` gets `slot` (and `file`: the mod's file name, or `pack.toml` for a rebuilt slot). "Archive
  entries" gets a third table: archive, bank, slot, file, mod, and what it replaces (the archive's slot, a mod, or
  nothing for an appended slot).
- Tests (`opga_bank_compose_tests`): on synthetic data, slot names, then a synthetic `buff/eventface.nxd` of 137 x
  0x1800 inside a synthetic archive:
  - slot offsets, and zero padding after a short pack (the padding is a gap, not a range);
  - appends by index and by name (137, 138, 139), and a gap (warning);
  - the too-large slot, the non-pack, the double slot and the subfolder;
  - conflicts of two mods (the later wins, and each row names what it replaces);
  - slot pack edits over a mod's slot and over the archive's, with their cache file and its reuse; an earlier mod's
    `pack.toml` under a later slot file, a slot past the end, a bad folder, a `pack.toml` at the bank;
  - a mod's whole `.nxd` of 10 slots under slot edits, a whole `.nxd` of another size, and a bank whose size disagrees
    with the table.

  On the disc (skipped without it): five `.nxd` files, each its table's size with 133 / 137 / 515 / 266 / 120 pack
  headers, and slot 1 of all five replaced by slot 0 composes (1,362 files). It reads slot 0's bytes at slot 1 and the
  disc's at slot 2 and at the last slot. `opga_fsm_writer_tests` now expects the warning for a folder over a `.nxd` that
  is not a bank.
- Game check `bank` (`tools/mods-check.mjs`; `runGame` takes a `pad` script):
  - A scripted run reaches a bank read on the fresh test card. Gallery and Card Collection are not reachable there:
    Gallery needs an Arena rank of 30 and owned Costume Art, and Card Collection needs a first card. A new Grand
    Adventure is reachable: card question, START, then A every 3 s up to 30 s. Its first scene reads
    `buff/nex_pac_list.nxd` slot 0 and `buff/eventface.nxd` slots 3 and 0, as a probe showed with every slot of both
    banks replaced by its own bytes.
  - `face-swap` puts slot 6 of `eventface.nxd` (`icon01_zor_normal`, trailing zeros cut) at `3.pac`.
  - With the mod on: "[dvd] oga2.apf: bank /buff/eventface.nxd slots from face-swap: 1 replaced, 0 appended, 0 rebuilt;
    137 slots of 0x1800 (was 137), 841728 bytes", "[mods] oga2.apf:/buff/eventface.nxd#3 from face-swap" once, and
    the report row. Zolo's face shows beside Luffy's first line ("Wow! It's a great day for sailing!").
  - With it off: nothing is composed, and Luffy smiles.
  - Screenshots 6 and 9 s after the last press: the face box differs by a mean of 34.6 per channel between the two
    runs, and the text box by 0.0.
  - The route mounts the test card and opens the game file, and writes nothing: a run of the route shows only "CARD:
    initialized", "mount slot A" and "open slot A", and no GCI is created.

### Step 5: table schemas

- `runtime/src/mods/schemas/*.toml`, embedded at build time. A schema has:
  - its location: a guest address, or a pack entry, which is parsed but refused until a pack-table schema exists;
  - the row size and row count;
  - typed columns: u8, u16, u32, s8, s16, s32, f32, and id columns with a key namespace;
  - a key column, for rows addressed by key instead of index.
- `patches/*.patch.toml` (design 7.2): `[[table]]` with `schema`, then `row` or `key`, and `set`. Merging is per cell;
  the later mod wins and is reported.
- Ids in phase 2 are the vanilla names (`vanilla:arb_0`, `vanilla:krk`) and numbers. Registry ids of mod content come
  in phase 4.
- Apply in guest RAM after the DOL is loaded and before the game reads the tables. Find the right moment, a boot event
  of the scene group or the end of the DOL load, and say which in the as-built note.
- First schemas, only where the vault gives address, row size and columns:
  - `stage.music` (0x802EE1B0, entities/battle-flow-and-hud);
  - `arena.ladder` (0x802EFCC0, entities/arena-mode);
  - one or two more chosen from the vault with their pages cited.
- Unit tests: schema parse, patch parse, cell merge and conflict report, key lookup, type range errors.
- Check: a game run with a `stage.music` patch. A runtime readback line after the patches apply
  (`[mods] table stage.music row … = …`), plus a guest-memory check that the value is in place, proves it. With the
  mod off the table holds the vanilla value.

### Step 6: hiding menu entries

- Research first (Ghidra project `opga`, read-only, results filed in the vault):
  - how KSTopMenu `801CF608` builds, draws and moves through its five entries from record +0x15D8, and what a
    "hidden" entry needs (skipped by the cursor, not drawn, the others closing up or a gap);
  - the same for KSBattleMenu `801B04B4`;
  - which functions are the right `wrap` sites for a `list` hook point.
- Then:
  - new `sites.toml` rows, `check-sites` green;
  - a `menu` group `list` point per list (design 9.3, A.3);
  - `content/remove.toml` `menu_entries = ["top.card_collection", ...]` with stable entry ids per list;
  - the remove list applied as a runtime-tier subscriber of the list point, driven by the mods that are on.
  - Saves are untouched (E7). Hiding the entry the cursor starts on moves the cursor to the next visible entry.
- Unit tests for the remove-list parse and id checks. Game check: a mod hides `top.card_collection`. A scripted run on
  the main menu shows four entries (screenshot), the cursor never lands on the hidden one, and the save record bytes
  at +0x15D8 are unchanged. With the mod off there are five.

### Step 7: docs

- `docs/mod-system-design.md` 17.6 "Phase 2 as built" (E1-E7 and what changed while building), with pointers from
  6.2, 7.1-7.3, 12.1 and 18.1. Also README, STATUS and CONTRIBUTING (new checks, mod paths).
- The shared vault `projects/opga.md` gets a phase 2 entry, and any SDK, aurora or tooling fact goes on its page.
  Game facts (pack and entry of the title logo, the title BGM index, menu list code) are filed in the OPGA vault by the
  step that finds them.
