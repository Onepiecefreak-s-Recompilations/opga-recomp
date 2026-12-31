# One Piece: Grand Recompilation: one loop iteration

The recompilation is driven by repeated iterations of this protocol, by the main session (`/loop` with this
file as the prompt, or a Ralph loop) and by `opga-recomp` worker agents for scoped sub-tasks. Each iteration
moves one milestone in [STATUS.md](STATUS.md) or removes one blocker. It never ends without updating STATUS.md.

The game is One Piece Grand Adventure (GameCube NTSC-U `GOQEAF`); its inputs are in `projects/opga/` and every tool
defaults to that project (`build.ps1 -Project`, `--project` on the node tools). The code base is the Unlimited
Adventure (Wii `RIPEAF`) recompilation of 2026-12-11: every guest address in `runtime/src/hle/**` that came with it is
a `RIPEAF` address, a candidate only, never evidence for OPGA until confirmed in Ghidra project `opga`. OPGA is a
GameCube game: there is no IOS, NAND, MEM2 or Wii Remote, and aurora is configured for its GameCube SDK side.
STATUS.md lists what is ported.

## Starting the loop

In a Claude Code session in this repo. Ghidra does not have to be running: when `list_instances` has no `opga`,
the session (or the worker that needs Ghidra) starts it on the project as `.claude/ghidra-mcp/project.md`
"Starting Ghidra" says.

```text
/loop Run one iteration of programs/Recomp/LOOP.md for One Piece: Grand Recompilation.
```

`/loop` without an interval lets each iteration pace the next one. A Ralph loop (`/ralph-loop`) with the same
prompt works too. Cloud routines cannot reach Ghidra, Dolphin or the disc dump, so the loop runs locally.

## Tools

| Command | What it proves |
|---|---|
| `node programs/Recomp/tools/status.mjs` | metrics block in STATUS.md (map, rebind, translate, compile, last run) |
| `powershell -File programs/Recomp/tools/build.ps1 [-Stage map|rebind|translate|configure|compile]` | pipeline; logs in `build/logs/` |
| `powershell -File programs/Recomp/tools/run.ps1 -Seconds 20 [-Headless]` | bounded run; `build/logs/run.log` |
| `node programs/Recomp/tools/check-sites.mjs [--list] [--ghidra]` | every row of `projects/opga/sites.toml` (the hook sites: SDK `platform` replacements and game-function `wrap`s) sits on a function start and carries its MAP name, matches the MKWii symbol of its `mkw` address or a cited override, and equals the code: a platform row the `OPGA_PLATFORM` line on its address (provider, source, `base`, the provider's register effects), a wrap row (`provider = "hub"`) the Hook Hub binding in its source; one row per address. `--ghidra` also asks Ghidra (`opga`) that a function starts there |

A crash naming a guest address `0xF0xxxxxx` is an `OPGA_TODO` poison: the runtime used an MKWii address
`0x80xxxxxx` that has no OPGA counterpart yet (`projects/opga/rebind_report.md`).

## Iteration

1. **Orient.** `node programs/Recomp/tools/status.mjs` and read `programs/Recomp/STATUS.md`
   (current blocker, next steps, temporary debug edits).
2. **Pick one target**: the current blocker, else the first open next step. Register it in the open-points ledger
   (`node .claude/hooks/opga-loop.mjs add "<target>" --test "<check that fails today>"`).
3. **Reproduce.** Run the cheapest check that shows the failure today: a build stage
   (`powershell -File programs/Recomp/tools/build.ps1 -Stage <stage>`), a run (`tools/run.ps1`), or a translator
   test. Keep the failing output in `build/logs/`.
4. **Read before guessing.** For runtime behaviour, read the game's code in Ghidra (project `opga`, through the
   `ghidra-mcp:ghidra-agent-mcp` agent) and the upstream HLE it replaces. For GameCube SDK behaviour, aurora's
   `lib/dolphin/` is the reference implementation. When the recomp and the game disagree, run the same moment in
   Dolphin (`programs/DolphinHarness`) and compare RAM.
5. **Fix the cause in the right layer**, never in `generated/`:
   - wrong/missing function start → `projects/opga/MAP.txt` inputs (Ghidra export, `sdk_names.tsv`, `map_config.json`)
   - MKWii address with no OPGA match → `projects/opga/rebind_overrides.tsv` + `build.ps1 -Stage rebind`
   - Wii-only runtime layer → its GameCube counterpart (aurora `lib/dolphin/`: PAD, SI, CARD, AR / ARQ, VI)
   - OPGA-specific engine or CRI middleware behaviour → OPGA HLE in `runtime/src/hle/opga/`
   - an optional game feature → a bundled mod in `runtime/src/mods/bundled/` on hook points
     (`runtime/src/mods/points/`, `docs/mod-system-design.md` 9.6 and A.19)
   - wrong lifted instruction → translator + a translator test
6. **Prove it.** Rerun the failing check; it passes now. After any rebind or HLE-registration change,
   `check-sites.mjs` must exit 0 (a moved or new provider also needs its `sites.toml` row, written by hand: an
   `OPGA_PLATFORM` line is a `platform` row, a game function the runtime wraps is a `wrap` row with
   `provider = "hub"` bound through the Hook Hub; then `build.ps1 -Stage translate`).
   Mark the ledger point done with the command and result, then spawn `opga-verifier` with the id.
7. **Record.**
   - `node programs/Recomp/tools/status.mjs` (metrics block), then edit STATUS.md: milestone state, new current
     blocker, next steps, temporary debug edits.
   - New game facts (SDK globals, addresses, struct offsets) go into the vault page `entities/main-dol-layout`
     (or the page that owns the subsystem) and `obsidian-wiki memory sync`, as CLAUDE.md requires.

## Parallel work for workers

Hand `opga-recomp` agents work that does not touch the same files:

- **rebind batch**: resolve up to 20 TODO addresses from one library section of `projects/opga/rebind_report.md`
  (OS, VI, DVD, GX, AI/DSP/AR/ARQ, CARD, EXI/SI/PAD) by reading the game's SDK functions in Ghidra (project
  `opga`); output rows for `projects/opga/rebind_overrides.tsv`.
- **SDK naming batch**: name ambiguous Dolphin matches (`projects/opga/dsy_matches.txt`) in one SDK library
  range; output rows for `projects/opga/sdk_names.tsv`.
- **Platform module**: replace one Wii-only runtime module with its GameCube counterpart (PAD input, CARD saves, ARAM,
  DVD on the disc root), or prove OPGA does not need it.

Only the main session edits STATUS.md, runs the full build and merges worker output.
