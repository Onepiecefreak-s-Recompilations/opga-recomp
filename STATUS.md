# One Piece: Grand Recompilation: status

The hand-off between sessions. Read this first; update it last. One iteration of the loop is described in
[LOOP.md](LOOP.md). Measured numbers live in the metrics block below (rewritten by `node programs/Recomp/tools/status.mjs`).

**Baseline (2026-12-12, version 0.9.0, scaffold).** The recompilation targets One Piece Grand Adventure (GameCube
NTSC-U `GOQEAF`, project `projects/opga/`). The code base is a copy of the tracked tree of *One Piece: Recompiled
Adventure* 1.0.0 (Unlimited Adventure, Wii `RIPEAF`, repository `opua-recomp`), which began as the Unlimited Cruise 2
and Unlimited Cruise 1 recompilations, which began as WiiCompiled (Mario Kart Wii). All of those are **Wii** games;
OPGA is a **GameCube** game on an earlier Ganbarion engine with CRI middleware (ADX, AFS, Sofdec).

Done in the scaffold:

- **Identity.** Names, ids, the launcher (`OpgaRecomp.Setup.*`), the CMake target (`opga_recomp` → `opga-recomp.exe`),
  environment variables (`OPGA_*`), the log tag (`[opga]`), `.recomp.json` (system GameCube, serial `GOQEAF`) and the
  version (`launcher/Directory.Build.props`, 1.2.4). Region facts in `runtime/include/guest_abi/guest_region.h`: game
  code `GOQE`, NTSC; MEM1 arena lo `0x8040E4A0` is derived from the stack top and **not confirmed**.
- **Project inputs** `projects/opga/`: `recomp.yml` (DOL SHA-256, 24 MiB MEM1, r13 `0x803FFDA0`, r2 `0x80400FC0`, entry
  `0x80003154`), `ghidra_functions.txt` (9,209 functions, headless export of Ghidra project `opga`), `dsy_matches.txt`
  (Dolphin `totaldb.dsy`: 3,335 matched, 1,156 ambiguous), `map_config.json` (two SDK spans, four fixed boot symbols,
  the evidence in its `notes`) and `MAP.txt` / `map_report.json` (10,974 starts, 506 SDK names). The OPUA project data
  was not copied.
- **aurora for GameCube** (`runtime/CMakeLists.txt`, `MKW_AURORA_LINK_TARGETS`): `AURORA_TARGET_RVL` stays off (aurora's
  Dolphin SDK side), `AURORA_ENABLE_CARD` is on, and `aurora::os` (AR / ARQ) and `aurora::card` are linked beside
  `aurora::gx` / `pad` / `si` / `vi` / `mtx` everywhere aurora is linked (runtime library, products, prebuilt package
  export and its producers `launcher/Prepare-NativePrebuilt.*`, macOS compile check). `main.cpp` sets
  `AuroraConfig.mem2Size = ARAM_DEFAULT_SIZE` (16 MiB ARAM for `ARInit`) and `mem1Size = 0` (the runtime owns MEM1).
- **Removed** (Unlimited Adventure engine code, bound to `RIPEAF` addresses): `hle/opua` ai_view, dev_menu, dev_pages,
  fishing_pc, pc_pictures + `pc_art.inc` + `tools/pcart_gen`, wiimote_opua, wpad_info_opua, sound_opua, gx_opua, vi_opua
  and coroutine. Kept in `runtime/src/hle/opga/`: `guest_call.h`, `gx_texel.h`, the switch header and the milestone /
  status module (no game addresses: GXInit, GXBegin, GXCopyDisp and DVDReadPrio markers only).
- **Dev tools for the GameCube layout.** The disc is `data/extract/sys` + `data/extract/files` (no `DATA/` partition
  level): `tools/build.ps1` (translate entry read from `recomp.yml`), `tools/run.ps1`, `tools/make-icon.mjs` (product
  icon from the GameCube banner `files/opening.bnr`, BNR1 96x32 RGB5A3, centred on a square).
- The slim LLVM toolchain comes from this repository's release `toolchain-llvm-22.1.8-r1` (built by
  `toolchain.yml`, pinned by SHA-256 in `launcher/prepare-portable-tools.sh`).

Comments in `runtime/src` that describe Unlimited Adventure behaviour say "OPUA"; every guest address in
`runtime/src/hle/**` (`MKW_GADDR`, `OPGA_TODO`, `OPGA_UNBOUND`; the replaced functions are `projects/opga/sites.toml` rows) is still a `RIPEAF` address with
its `/*mkw:…*/` origin. None of them is evidence for OPGA.

## Milestones

Status is `done`, `partial` or `open`. *Date* is the day the status was last confirmed. Details are in the progress
sections below.

| # | Milestone | Status | Date | Done | Open | Code / evidence |
|---|---|---|---|---|---|---|
| M0 | Scaffold: identity, manifest, function map, aurora for GameCube | done | 2026-12-12 | identity, manifest, function map, aurora GameCube set | none | `projects/opga/`, `third_party/aurora` |
| M1 | `rebind`: runtime SDK bindings re-pointed at GOQEAF, `check-bindings.mjs` clean | done | 2026-12-12 | 0 `OPGA_TODO`, 0 `OPGA_UNBOUND`; 222/222 bindings ok; every other site removed with GOQEAF evidence | none | `tools/m1-gate.mjs`, `projects/opga/rebind_overrides.tsv`, `projects/opga/sdk_names.tsv` |
| M2 | Translate + compile + link with the GameCube aurora set | done | 2026-12-12 | `opga-recomp.exe` links and starts | none | `tools/build.ps1` |
| M3 | Wii-only runtime layers replaced (memory map, boot globals, DVD, IOS / NAND / SC / ES / WPAD / BT / WC24 off) | done | 2026-12-12 | `tools/m3-gate.mjs` FINISHED: no Wii-only file or identifier in runtime code (allowlist: aurora's `mem2Size` field = ARAM size, `AURORA_TARGET_RVL OFF`); MEM1-only memory map; GameCube disc (byte offsets, real header); Wii AX mixer, Bluetooth / Wii Remote, NAND, Riivolution, WC24, Hollywood, SC removed | none | `tools/m3-gate.mjs`, `tools/m3_allowlist.tsv`, `runtime/tests/dvd_gamecube_tests.cpp` |
| M4 | Boot to `main` (OSInit, `[opga] milestone main`) | done | 2026-12-12 | `[opga] milestone main` | none | `build/logs/run.log` |
| M5 | First GX frame, VI | done | 2026-12-12 | GX frames at 60 FPS: memory-card prompt, publisher logo | none | `hle/gx/`, `hle/vi.cpp`; `build/logs/pad_*.png` |
| M6 | GameCube controller through PAD (aurora::pad), keyboard / mouse mapping | done | 2026-12-12 | SDL gamepads; keyboard and mouse scheme on port 1 (left / right mouse = A / B, wheel = D-pad, middle drag = C-stick, WASD, Space = Y ...); F10 page lists it; `m6-gate` 53/53 | - | `hle/opga/pad.cpp`, `tools/m6-gate.mjs` |
| M7 | Audio: AI / DSP / AX or the game's own mixer, ARAM through aurora AR / ARQ, CRI ADX streams | done | 2026-12-12 | GameCube AX HLE with ITD; movie, title music and a spoken clip match independent disc decodes (corr >= 0.99, no drift, no gaps); 32 kHz host output with no drops; Music / Sound Effects / Voices sliders; `m7-gate` 24/24 | - | `hle/audio/ax_gc.cpp`, `ax_gc_itd.h`, `audio_categories.cpp`, `tools/m7-gate.mjs` |
| M8 | Memory-card saves through CARD (aurora::card) | done | 2026-12-12 | the game creates, writes and stamps its 3-block save (a valid GCI, `AF-GOQE-ONE PIECE_GRAND ADVENTURE.gci`) and loads it on the next boot; a setting saved in run A (Sound: Mono) is back in run B, and saving again in run B leaves it unchanged | none | `tools/m8-check.mjs`, `tools/m8-gate.mjs`, `build/logs/m8/` |
| M9 | Sofdec movies (`movie/*.sfd`), title screen, a battle | done | 2026-12-13 | the only movie the game names (`movie/oga2op.sfd`) plays at boot and as the title's attract mode, picture moving, sound = disc decode (0.999); title, menus; a Versus battle vs the CPU from settings through the fight, KO and win jingle back to the character select at 60 FPS, timer at the game's 1 count / 1.5 s; `m9-gate` 23/23 | - | `tools/m9-check.mjs`, `tools/m9-gate.mjs`, `build/logs/m9/` |
| M10 | Launcher: GameCube disc check and extraction (no partitions), memory card instead of NAND / SYSCONF | done | 2026-12-12 | `tools/m10-gate.mjs` FINISHED (no Wii-era text under launcher/); GameCube-only disc check (nodtool info), extraction byte-identical to `data/extract`; memory card instead of NAND / SYSCONF; icon from `opening.bnr`; Windows self-tests pass | none | `tools/m10-gate.mjs`, `tools/m10_allowlist.tsv`, `build/logs/m10_e2e_install.log` |

### Player feedback: opga-recomp issue 1 (2026-12-22, version 1.0.1)

One player's bug reports and requests, with 13 logs (`Logs.zip`; Windows 10, Ryzen 5 3400G with Vega 11 graphics, D3D12,
two Xbox pads; window sizes between 854x480 and 1920x1017, and from run 3804 on the config line shows
`resolution_multiplier=4`). Worked through one milestone at a time, in this order. "Lead" is what the logs show, not a cause.

| # | Issue item | Status | What is known | Done when |
|---|---|---|---|---|
| I1 | Bug 1: stereo turns into mono when saving | fixed in 1.0.2 | cause and fix below | `m8-gate` passes with the unchanged-save checks |
| I2 | Bug 2: loading delays, visual and audio stutter | two causes fixed in 1.0.2; a new player log is needed | causes and fixes below. The player's logs show bursts of freezes (0.2-1.4 s in total, several within 2-4 s) in dialogue, at scene starts and in battle, with sound missing. Found and fixed: waiting for shaders (picture only), and writing the settings file after a window change (picture and sound). Whether these are all of the player's freezes is not known: the old logs do not name a cause | a player log of a build with the freeze log names the cause of every freeze with `audio-lost` above 0, and it is gone or masked |
| I3 | Bug 2: ADX audio corrupts, all BGM stops | fixed in 1.0.2 (e9ac40e) | "BGM lost after One Piece Heat" below; run 12276 is the log it was fixed from | the player confirms on 1.2.0 |
| I4 | Bug 2: "sometimes causing the game to break" | the break is fixed in 1.0.3; what triggers it is unknown | Run 3828, just after t=1625: five of the six character pictures in the Battle submenu were never unpacked, and the game drew their empty records every frame (2,601 warnings). The menu now checks, loads again and logs; see "Missing character pictures" below. No log ends in a crash message | a player log with a `[opga] menu pictures:` line names the trigger, or none shows up in the next logs |
| I5 | From the logs, not reported: long stretches at 14-49 FPS | software part fixed in 1.0.4; a new player log is needed | Run 3804: 300 seconds below 50 FPS, all but a few before t=673. It is the only log that starts with `frame_interpolation_fps=120` (at `resolution_multiplier=4`). Likely cause (inferred, the log does not name it): the GPU was asked for more than it can do, and the recompilation did not back off; see "Slow stretches with frame interpolation" below. 4x alone is not too much for this PC: the five runs at 4x without interpolation, all but two in a larger window, hold 60 | a player log of a build with the `[opga] slow` line shows 60 FPS with interpolation on, or names what the slow seconds wait for |
| I6 | Request 1: keyboard, mouse and controller mapping, port choice | done, released in 1.2.0 | F10 > Controls maps every control for the keyboard, mouse and gamepads and moves devices between ports; the game's prompts show the mapped buttons. Found on the way: in 1.1.0 a gamepad on port 1 did nothing. See "Controls" below | the player confirms on 1.2.0 |
| I7 | Request 3: skippable credits | done in 1.0.3 | A click of the left mouse button ends them; see "Skipping the credits" below. Since 2026-12-23 also the pad button mapped to the same control as the left mouse button (A by default) | the player confirms on 1.2.0 |
| I8 | Request 2: optional launcher with settings and mods | open | `Config.toml` holds the settings; mods come with the planned mod system (`docs/mod-system-design.md`; since phase 1, 2026-12-31, folder mods in `mods/` with `[mods] enabled` and F10 > Mods; since phase 2, the same day, archive entries, pack edits, table patches and hidden menu entries; since phase 3, 2027-01-01, Luau scripts, options, text and sound services; since phase 4, the same day, hidden fighters, stages and supports with extended ids, the id map and the mod save store beside a card that stays vanilla; since phase 5, the same day, playable mod stages: reskins, scripted hook slots, gimmicks, stage select pages, pools and the Training stage; since phase 6, the same day, playable mod fighters with their own ids, files and optional bases, costumes for any fighter, voice sets, AI providers, the Command Chart and character select pages; since phase 9, 2027-01-02, mod status effects, item effects, battle items, hazards and supports in Grand Battle play, their hook points, looks and HUD icons, the stages' drop lists and the support select pages), the disc overlay `[paths] overlay_roots` was removed on 2026-12-30; the game must keep starting without it. Largest item, so last | settings and a mod folder set in the launcher are active in the game, and the game starts alone as before |

**Freezes while shaders are built (I2, 2026-12-22).** A copy of the screen into a texture waits until every shader its
pass uses is built (`requireReadyPipelines`: a skipped draw would stay missing in the copy). At the start of a battle the
render thread therefore waited in `get_pipeline`, the GX worker waited for a free frame, and the game waited in
`GXDrawDone`. The four builders were held up too: each finished shader was compressed, committed and flushed to
`dawn_cache.db` under one lock. Fixes: aurora writes that cache on a thread of its own; `runtime/src/initial_pipelines.bin`
(936 setups, 18 KB, inside the exe) lists the setups seen so far and they are built from the first start on by low-priority
threads. `tools/make-pipeline-seed.mjs` extends the list from `pipeline_cache.db` files. A setup that is not in the list
can still freeze the picture briefly. Longest freezes at the battle start (`build/logs/issue1/i2`, m9 battle script,
empty cache, one run each unless noted; the stage is random, so runs differ):

| | before | after |
|---|---|---|
| all processors | 1033 ms (filled cache 450) | none over 100 ms |
| 4 logical processors | 468 + 517 ms, 400 + 450 ms (2 runs) | none over 100 ms; filled cache none |
| 4 processors, cache writer only | | 300 + 141 ms |
| 4 processors, list made only from another play history | | 120 ms |
| every shader slowed by 120 ms, no list | | 1691 + 649 ms (the size of the player's freezes) |

A first start builds the whole list in about 12 s on 4 logical processors, with the "shaders compiling" notice in the corner.
The sound kept running in all of these (`audio-lost=0`), because the game's wait for the GX worker keeps serving it.

**Freezes with missing sound: settings written on the game thread (I2, 2026-12-22).** 300 ms after the window was moved or
resized, and on every change in the F10 bar, the game thread rewrote `Config.toml` and waited for the disk, once per
value (four times for a resize). Measured here on an NVMe drive (`i2/resize_before1.log`, `resize_before2.log`): each of 8
resizes froze the game for 166-233 ms and lost 65-108 ms of sound; with the fix none (`resize_recomp1/2.log`), and the
last size is in the file even when the window is closed 60 ms after the resize. Settings now go to a writer thread
(`WriteSetting` in `runtime_config.h`), which `FlushSettings` empties before the process ends. The player's window size
differs from run to run (854x480, 1177x698, 1305x784, 1920x1017), so they did resize; how many of their gaps this
explains is not known. Not explained: the 0.6-0.8 s stalls seen here on 2026-12-22 (`m7_run1_stall_t26.log`,
`bgmfix/before.log`, `bgmfix/m7_run1_rerun.log`); three more intro-movie runs had none. The first second after the start, on a
black screen, still has one or two freezes of 0.1-0.4 s.

To name the cause of any freeze that is left, every present that takes over 100 ms now writes a `[opga] hitch` line
with the time spent waiting for the GX worker and in disc reads, the shaders built and the sound time lost, and on Windows
a stack of the game thread when it was not waiting for the renderer (`hle/opga/hitch_watch.cpp`; `OPGA_TRACE_HITCH=1`
writes all threads). `starved` cannot show such a gap: 28 bytes always stay queued. The "95 ms missing every 150-190 s"
noted here earlier was a rounding error: the log line comes every 5.005 s and prints `t` to 0.1 s.

**Slow stretches with frame interpolation (I5, 2026-12-23).** Interpolation at 120 FPS draws every game frame twice. When a
frame was late, aurora left the extra picture out of that one frame and was back at full load on the next, and it lowered the
load for good only when 75 % of the frames in a second were late. An overloaded GPU settles below that and stays slow for as
long as the scene lasts, without a log line; run 3804 has none either. Now 6 late frames within a second (54 FPS) take one extra
picture away at once, and it comes back for a try after 5 quiet seconds, then 10, 20 ... up to 160
(`lib/gx/interpolation_load_control.hpp`, `opga_interpolation_load_control_tests`). While no extra picture is shown (also on a
60 Hz display) its per-draw work is skipped. Measured with `tools/i5-check.mjs` (`build/logs/issue1/i5`), each picture made to cost a
fixed time on a pretended GPU (`OPGA_TEST_PICTURE_MS`), display claimed as 120 Hz (`OPGA_TEST_REFRESH_HZ`):

| cost of a picture | interpolation | before | after |
|---|---|---|---|
| 11 ms | off | 60 FPS | |
| 11 ms | 120 | 51 FPS, never recovers | about 59 FPS (single seconds at 52-55, on tries) |
| 15 ms | 120 | 43 FPS, never recovers | about 59 FPS |
| 3 ms | 180 | | 60 game frames, 180 pictures: nothing taken away |

What is inferred: that this is what happened to the player. The log fits (steady 45-49 in menus, the same music at 30 FPS at
t=332-405 and at 59 at t=492-501, after t=673 only 6 single slow seconds, interpolation off from the next run on), but it does not say
when a setting was changed or how fast the display is, and the 14-30 FPS stretches may have had another cause on top, such as a second program or a higher
setting that was tried. Where a GPU cannot draw even the plain frames in time, only a lower resolution helps. The integrated Radeon of a Ryzen 9 9900X held 60 FPS
in the main menu and in a Versus battle at 4x with interpolation (`I5_BATTLE=1`, `battle_4x_120.log`), so the overload was not reproduced on real hardware.
A second with fewer than 55 game frames now logs `[opga] slow` with the waits for the GPU, the renderer and the display, the render size, the
refresh rate and the interpolation state. `OPGA_TEST_ADAPTER=integrated` picks the slower GPU of a PC with two.

**Black screen at boot with interpolation on a fast display (2026-12-23).** Found while testing I5: with interpolation on and a display above
60 Hz the game stopped before its first picture (5 of 5 boots, both GPUs; never at 60 Hz or with interpolation off). When two frames
were finished within one retrace, `VI_HLE_PresentFrame` moved the second one's display time a period on, and every later frame with
it. With two frame slots the game then waited for the renderer across each retrace, never slept in `VIWaitForRetrace`, and the
priority-31 loader never ran (read from the code; the fix confirms it). Such a frame now goes out at once without extra pictures. Boots at a claimed 75, 120
and 144 Hz reach the first picture, and at 120 Hz the main menu (75 and 144 were not run further).

**Direct3D 11 (2026-12-23, released in 1.1.0).** Windows builds now include Dawn's Direct3D 11 backend. It is chosen with `graphics_api = "d3d11"` or on
the F10 Graphics page (used from the next start), and automatically when neither Vulkan nor Direct3D 12 starts (Automatic tries Vulkan, Direct3D 12, Direct3D 11). That is aimed at PCs such as the
HD Graphics 4600 one from the player logs, which Dawn refuses on Direct3D 12; no such PC has run it yet. Beside Direct3D 12 and Vulkan on an RTX 5070:
menus and Versus battles look the same and hold 60 FPS without errors. The integrated Radeon, compatibility mode and a window resize work too.
Test switches: `OPGA_TEST_NO_BACKENDS=D3D12,Vulkan`, `OPGA_TEST_COMPAT=1`, and `MOVE_<x>_<y>` in `OPGA_INPUT_SCRIPT`.

**Controls (I6, 2026-12-23, released in 1.2.0).** In 1.1.0 `PADInit` put port 1 into aurora's keyboard mode, and a port in that mode ignores its gamepad: an
emulated Xbox pad on port 1 reached the game with no button, on ports 2 and 3 with all (`build/logs/controls/baseline_port1.log`). So a
player's first pad was dead, which fits the request for port switching (inferred). Now aurora's keyboard mode is off, and
`runtime/src/input_mapping.cpp` holds the keyboard and mouse bindings (`[keyboard]` in `Config.toml`) and adds them to the pad of
their port. `pad_mapping.cpp` sets gamepad bindings and ports through aurora. `button_prompts.cpp` replaces `keyboard_prompts.cpp`: it draws the
Command Chart glyphs and the clash icons from one icon sheet (`tools/button-icons/gen.cs`, 449 icons, each with a premade cutout) for the mapping in use, live; the rings of the clash wheel take the shape of the button (`prompts-check.mjs wheel`).
Tests: `tools/controls-check.mjs` (10 cases, headless, side by side: every control with the default layout, after remapping by clicks on the
F10 page and after a restart, for the keyboard and mouse and for emulated Xbox 360, Xbox One, DualShock 3, DualShock 4, DualSense, GameCube
Switch (Pro, Switch 2 Pro, Joy-Cons) and Steam (both Steam Controllers, Deck) pads, the last two families with every input bound and pressed in turn; ports; icons of all keys and buttons) and `tools/prompts-check.mjs` (screenshots). The pads are SDL virtual joysticks with the real
USB ids (`OPGA_VIRTUAL_PADS`, `hle/opga/virtual_pads.h`): everything from SDL up is covered, the Windows drivers below it are not.
Saving a pad layout or a port froze the game for 116-200 ms (up to 1.6 s under load) with sound lost, because aurora flushed each file to
disk on the game thread; the settings files are now built in memory and written by a thread of their own (`write_file_in_background`, aurora `lib/io.hpp`), as `Config.toml` already does.
Closing the window waits for that thread (`aurora_flush_settings`, tested under disk load by `tools/exit-save-check.mjs`). A pad file with
impossible button entries now falls back to the default buttons. Decisions taken without asking: `docs/controls-questions.md`.

**Stereo turned into mono by saving (I1, 2026-12-22).** The game keeps two save records and the boot load fills both. For
the first, `8007621C` replaces the loaded Sound option with the console's setting from SRAM; the runtime answered the SRAM
read with zeros, which means mono. So with a stereo save the game played in stereo while Options showed Mono, and the
next save wrote Mono; the next load (or a soft reset, B + X + START) was mono. Reproduced: boot on a stereo save, Options >
Memory Card > Save, no option touched: save byte 0x2783 went 0 -> 1 and the next boot had L = R in every frame.
Fix: `hle/opga/sound_mode.cpp` keeps the save's option in both records, and the SRAM read in `hle/os/os_interrupt.cpp` returns
a console set to stereo, so a new game now starts in Stereo instead of Mono. `OPGA_HLE_SOUND_MODE=0` with `OPGA_HLE_SRAM=0`
brings the old behaviour back. The log now names every sound-mode change and its caller. A save that already says Mono
stays Mono: the player sets Options > Sound to Stereo once and saves. The auto save after a Grand Adventure
session was not played, but the code covers it: every card task takes its data from `8007C488` -> `80076554`, a plain copy of
the current record, and only the loaders, the new-record defaults, Options and the soft reset write the option. In the player's logs no load follows a save in the same run, so there the switch must have come with the next
start of the game; a switch in the middle of play would be another fault, and the new log line would show it.

**BGM lost after One Piece Heat (2026-12-22).** Player report on 1.0.1: all BGM stops in two-player Versus while voices
and effects go on. CRI's port stop (`802B6F64`) waits in a bare memory loop for a callback that the AI DMA interrupt
makes; the translated loop never let the interrupt in, timed out (a drop of 6-17 frames), skipped the stream's
deactivate and left LsStream slot 0 silent until a restart. One Piece Heat triggers it: `80042064` resumes all sound and
pauses the stage BGM again in one call. `hle/opga/stream_stop.cpp` waits first and delivers interrupts
(`OS_HLE_DeliverDueInterrupts`); off with `OPGA_HLE_STREAM_STOP=0`. `OPGA_TEST_BGM_BOUNCE=55,65` replays the sequence on
slot 0: without the fix the music stays silent, with it the callback comes after 20-40 ms and the music returns.
Not yet replayed with two players and the Heat item itself.  M7 gate that day: 23/24 in each of two passes (one host-rate check, a
different run each time); an A/B of that run with the new code off and on gave 31,997-32,003 Hz both ways. The same player's logs show a second fault, the missing
character pictures (next paragraph); `hle/opga/heap_watch.cpp` logs failed game-heap allocations and the free space every
30 s (`OPGA_HLE_HEAP_WATCH=0` turns it off).

**Missing character pictures (I4, 2026-12-22).** The Battle submenu loads six pictures and draws them when their jobs have
ended, without checking that each one was unpacked. In run 3828 records 1-5 stayed empty in both openings, so the game read
a texture header at address 0. Removing the unpack callback (type 0x2A) after the first picture gives the same two bad
reads, the same warnings and the same screen. Why the callback did not run for the player is **not known**: low memory, used-up
heap handles, a wrong current heap, a scheduler count off by one, all characters unlocked, and backing out during a load were each
forced or replayed and do not give that log. `hle/opga/menu_pictures.cpp` checks the records when loading ends, loads
again up to three times, skips the drawing while one is empty, and logs per job the file data, its magic and the callback, so
the next log names the trigger. Off with `OPGA_HLE_MENU_PICTURES=0`. `OPGA_TEST_PICTURE_FAULT=<n>` breaks the first n loads:
1 = all six pictures back after one reload; 99 = clean menu without pictures; 99 with the module off = the player's fault.
Open beside it: `SelectThread` in `os_scheduler.cpp` compares the scheduler-disable count unsigned (the game's `801FC7C4`
tests it signed), and `os_alarm.cpp` does not lower a count at or below 0. An unpack job runs with the count at -1, so an
alarm there could leave it too high and hang the game. No player log shows it; not changed.
M9 gate that day: 21/23. Both misses are in the checks' timing, not from this module: the 64 s title shot caught the logo still
sliding in (also over the limit with the module off), and the win line and the victory jingle were logged in the other
order (in order in a second run with the module on, and in two runs with it off).

**Skipping the credits (I7, 2026-12-22).** The credits are mode 4 of the top menu; their scroll `801CE2D4` counts 10,800
frames (three minutes) and the game offers no way out. `hle/opga/credits.cpp` sets that counter to its last frame when the left
mouse button is pressed, so the music fade, the unlock notices and the way to the main menu are the game's own. The pad
button mapped to the same GameCube control as the left mouse button does the same (A unless remapped, any port; `tools/credits-check.mjs`
tries it on 17 emulated pads). The other mouse buttons, keys and pad buttons do not skip, nor does either while F10 is open. Since the mod system's phase 0 it is the bundled mod `credits-skip` (`runtime/src/mods/bundled/credits-skip.cpp`): off with `--disable-mod credits-skip` or `[mods] disabled` (the switch `OPGA_HLE_CREDITS_SKIP` is gone).
`OPGA_TEST_CREDITS=1` opens the credits at the first top menu, `=2` with an unlock notice pending. Skipped at frame 796 and played in
full, the save record and its copy (17,456 bytes) are identical in both modes, and the main menu comes up about 5 s after the click
(about 12 s with the notice). A memory-card save made afterwards is the same file, byte for byte, after skipped and after full credits when it is written at the
same time. Not tested: the credits reached by finishing the story (it needs a save just before the end).

**Movies, title and a battle (M9, 2026-12-13).** `node tools/m9-check.mjs` (two windowed runs, empty card,
`OPGA_PAD_ISOLATE=1` so only the scripted input reaches the game), then `node tools/m9-gate.mjs`:
- Movies: main.dol names one movie, `movie/oga2op.sfd` (`80073688` maps movie ids 0 and 1 to it); `e3demo.sfd` is on the
  disc but never played. It plays at boot and again as the title screen's attract mode (after about 35-45 s idle). Both
  times the picture moves (shot-to-shot differences, at most one dark shot for the movie's own fades) and the sound
  matches an independent decode of the SFD's ADX (0.999, no gaps, no drift).
- Title screen: `bgm_title` plays, the picture is up.
- Battle: Grand Battle > Versus > Single Player, settings # of Wins 1 / Time Limit 60, Luffy against the CPU, random
  stage, 20 s of attacks, then idle. `OPGA_TRACE_BATTLE=1` logs the game's battle timer every second (parameter block
  `*(u32*)0x803F85A0`, +0x190 / +0x194 / +0x198): it starts at 6099 (60 x 100 + 99) and falls 66.67 per second, the
  game's 10/9 per frame (one count per 90 frames, 1.5 s), with VI at 60.0 Hz; it stops when the round ends (a KO with
  time left) and the block is cleared when the game leaves the battle. The streams play in order: stage music, both
  fighters' opening lines (`bs_*`), the announcer (`sa_def_fbt`, `sa_def_ft`), the victory jingle (`jing_win`), the
  winner's line (`ws_*`), then `bgm_modsel` again at the character select. 60 FPS throughout (at most one second below 58,
  while the stage loads), no fatal / unknown / unimplemented line.
- New test switch: `OPGA_PAD_ISOLATE=1` makes PADRead ignore real devices. Without it, a key pressed at the machine while
  the game window has the focus reaches the game (that is how an earlier scripted run missed the memory-card prompt).
- `[opga] dvd read` now also logs every read at offset 0 (a file started again, e.g. the movie in attract mode).

**Audio finished (M7, 2026-12-12).** Measured instead of listened to. `node tools/m7-check.mjs` makes three headless
runs on an empty card with `OPGA_AUDIO_DUMP`, then `node tools/m7-gate.mjs` judges them:
- Fidelity: `tools/m7-fidelity.mjs` decodes the disc data itself (its own ADX decoder, Sofdec demuxer and resampler,
  nothing shared with the runtime) and aligns it with the capture in 0.5 s windows. The opening movie
  (`movie/oga2op.sfd`, played at the game's AX ratio 0x17FA0) correlates 0.9999 over 32 s; the title screen, which plays
  `bgm_title` and `bgm_titlefx` together (stream slots 0 and 1), is explained 0.996-0.999 (median, across runs) by the two fitted together; the
  captain's spoken clip (`eventeng.afs` #586) 0.9998. No lag jump (gap or repeat) and no drift (pitch) in any window. A
  0.1 % pitch error drops the title's correlation to 0.87 with 15 samples/s of drift, so the test would catch one.
- Host output: the backend logs every 5 s (rate, dropped blocks, pushes that found the queue empty): 31,998-32,002 Hz,
  no drops, no gaps in all three runs.
- ITD (initial time delay): GOQEAF's sound driver turns it on per voice from sound-bank macro opcode 0x58, with a
  32-sample buffer per voice and shifts from the pan (Ghidra: 80246C70, 802462C4, 8024E0F8). `ax_gc_itd.h` delays the
  left / right copies by their shifts and steps each shift one sample per millisecond towards its target (the step rate
  is inferred; Dolphin leaves ITD as a TODO); unit test `opga_ax_gc_itd_tests`; with `OPGA_TEST_ITD=0,32` the capture's
  right channel lags the left by exactly 32 samples. In the runs so far the game itself never turned ITD on.
- Volume sliders: the mixer classifies each voice from the driver's records (stream voice: the LsStream slot of its
  ARAM ring and the file id it plays; synth voice: sequencer or FX start) and scales it by Music, Sound Effects or
  Voices (`audio_categories.cpp`). Music: BGM, jingles, movies; Voices: the short mono clips in `oga_bgm.afs` (most named per character, so probably spoken lines),
  `eventeng.afs`; Sound Effects: sound-bank FX. The template's UI slider and external-media ducking are gone (old keys
  are ignored). Runs at Music 0.5 / at 0 / at 1 show the expected peaks.

**Keyboard and mouse (M6, 2026-12-12; bindings since 2026-12-23 in `runtime/src/input_mapping.cpp`, see "Controls" under issue 1).**
Port 1 takes the keyboard and mouse beside a gamepad (README "Controls" has the default layout). Fed from the overlay's SDL event loop:
one D-pad press per wheel notch, a middle-button drag as a virtual C-stick (100 px = full tilt, centred on release), Enter and Esc as START;
the middle button alone presses nothing (the game has no lock-on). While the F10 overlay is open the game sees an idle controller and Esc
only closes the overlay.
`OPGA_INPUT_SCRIPT` pushes real SDL key / mouse / wheel / motion events for tests, and PADRead logs the game's own
decoded input word (0x80392430 + 4). `node tools/m6-check.mjs` (two runs, no PAD script) then `node tools/m6-gate.mjs`:
every binding reaches the guest PADStatus and the game's decoded bits; with the keyboard and mouse alone the game gets
from the memory-card prompt (left mouse retries the card, Left + left mouse cancels) past the movie to the main menu
(the wheel moves its cursor), into Grand Adventure and the Sea Map, where the drag pans the view.

**Memory-card saves (M8, 2026-12-12; Sound direction of the test swapped 2026-12-22).** `node tools/m8-check.mjs` runs the game twice with scripted input on an empty
card folder (the dev `UserData/USA` is moved aside and restored): run A cancels the "no game data" load, opens
Options, sets Sound to Mono (new games start in Stereo since I1 above; they started in Mono before) and saves through
Options > Memory Card > Save > "Save data?" YES > "OK to save game data on Memory Card in Slot A?" YES; the game shows
"Saved game data." Run B boots on that card. `node tools/m8-gate.mjs` judges the artifacts in `build/logs/m8/`:
CARDCreate "ONE PIECE:GRAND ADVENTURE" 24,576 bytes, CARDWrite and CARDSetStatus -> 0; the GCI is valid (GOQE / AF, 3
blocks, 24,640 bytes, banner and icon, comments "ONE PIECE:GRAND ADVENTURE" / the save time); run B opens (0) and reads
the save and plays in mono (L = R in every frame), so the setting came back from the card, and then saves again with no
option touched, which must leave the save on Mono; the artifacts
must be newer than the exe and the CARD sources. With a save present the game shows "Loaded game data." and goes on to
the logos and the opening movie (no memory-card prompt).

**Launcher (M10, 2026-12-12).** `node tools/m10-gate.mjs` scans everything under `launcher/` (C#, scripts, project files,
docs; comments and user-facing text included) for Wii-era assumptions (NAND / SYSCONF, partitions / tickets / TMD / keys /
WBFS, Wii / RVL / Wii Remote / Bluetooth wording, Mario Kart Wii / Unlimited Adventure / Cruise leftovers, the template's
files/memcard/banner.tpl); `tools/m10_allowlist.tsv` keeps three reasoned rows (the Wii-disc rejection in
NodToolInfoParser, the toolchain download pin, the upstream WiiCompiled credit). Three batches:
- Shared (Setup.Common): SysconfSeed deleted; `RuntimeConfiguration.UserDataDirectory` / `MemoryCardDirectory`
  (`<user data>/USA/Card A`, aurora's GCI folder); `NodToolInfoParser` accepts GameCube discs only (a Wii "Partition"
  line or an invalid magic is refused); `ProductIcon` reads the BNR1 banner `files/opening.bnr` (96x32 RGB5A3) and uses
  its left 32x32 square (Luffy's face), the same crop as `tools/make-icon.mjs`.
- Windows: no `--sysconf`, no SYSCONF / NAND seeding; accepted images .iso .gcm .ciso .gcz .rvz .wia .tgc; extracted-disc
  validation also requires the GameCube magic and a BNR banner; uninstall keeps the memory-card saves (and the
  user-data folder if it sits inside the install folder); self-tests rewritten for GOQEAF.
- Linux / macOS / scripts / README: the same for the Linux and macOS setups (`extract-disc.command` checks the magic),
  payload deny lists, and a README that describes the GameCube flow and where saves go.

Result: the four launcher projects build with 0 warnings; `opga-recomp-setup.exe --self-test` passes; the Linux setup's
`install` path run on `data/opga.iso` with the pinned nodtool v2.0.0-alpha.10 read the header, extracted, validated and
generated the icon (`build/logs/m10_e2e_install.log`, stopping at the build step, which the throwaway workspace lacked),
and all 11 extracted files are byte-identical to `data/extract`.

**Wii layers removed (M3, 2026-12-12).** `node tools/m3-gate.mjs` scans `runtime/` (code, not comments), the CMake
files and `tools/run.ps1` for Wii-only files and identifiers (IOS / IPC, NAND / ISFS, SC / SYSCONF, ES, WC24 / KD,
Bluetooth, Wii Remote / WPAD / KPAD, Riivolution, Hollywood / 0xCD00 registers, MEM2, Broadway, Wii AX, the Wii disc
magic); legitimate hits go in `tools/m3_allowlist.tsv` with a reason (two rows: aurora's `AuroraConfig.mem2Size` is the
ARAM size; `AURORA_TARGET_RVL OFF` switches aurora's Wii target off). After the first verification the gate was widened
(IoVector / ioctl, case variants, RVL, revolution / DWC / HBM, Gpio, 0xCD8 / 0x0D8 registers, `.S` files, `runtime/game`,
a comment stripper that keeps string literals) and the leftovers it found removed (the IOS `IoVector` reader, a
`rvlOffset` parameter name). Six batches:
- Bluetooth / Wii Remote: `hle/bluetooth`, `include/bluetooth`, `src/wiimote` and their test deleted; `bthprops` unlinked.
- Wii storage: NAND, Riivolution (and its pugixml dependency), WC24 / KD, Hollywood GPIO, SC serial / console identity
  deleted; the mod-folder overlay survived as `hle/storage/disc_overlay.cpp` (`[paths] overlay_roots`) until 2026-12-30.
- Memory map: MEM2 and the Hollywood register path removed; the map is MEM1 x3 plus the locked cache
  (`memory_access_tests gc-map`); Gekko PVR. Ghidra: no instruction in main.dol builds a MEM2 or 0xCD00 address.
- Audio: the Wii AX mixer removed (ax_mix.cpp 1,574 -> 380 lines: the DSP mailbox plus the GameCube AX path).
- DVD: FST offsets are bytes (the old x4 Wii reading dropped `oga_bgm.afs` and `opening.bnr` past 4 GiB); the disc header
  and DVDLowReadDiskID come from the real `boot.bin` (GameCube magic 0xC2339F3D at +0x1C); reads past a file's end
  return the following disc data, as the drive does; `opga_dvd_gamecube_tests`.
- Host: Wii Remote, NAND root, SC and `[audio] mix_worker` settings and UI removed (old Config.toml keys are ignored; `mix_worker` came back on 2026-12-23);
  one `[controller] rumble` switch; the controller page lists the GameCube ports. Also removed: the Unlimited Adventure
  template's Game menu (mouse camera, dev menu, PC button art), which nothing in the runtime read.

Result: build clean; ctest 17/17 (four Wii tests gone, the DVD test added); M1 gate still FINISHED; a scripted run reads the
same files (eventeng.afs, movie/oga2op.sfd, oga2.apf, oga_bgm.afs), reaches the title screen at 60 FPS and dumps the same
audio levels as before.

**Rebind finished (M1, 2026-12-12).** `node tools/m1-gate.mjs` counts the `OPGA_TODO` and `OPGA_UNBOUND` sites left in
`runtime/` and runs `check-bindings.mjs`; it exits 0 only when both counts are 0 and no binding is bad. It is the gate of
the M1 point in the open-points loop (`.claude/hooks/opga-loop.mjs add --gate`). Six `opga-recomp` batches (OS-a, OS-b,
GX, audio, Wii-only, VI/DVD) resolved every site from Ghidra project `opga`:
- Bound (sdk_names.tsv rows, then rebind): the OSCache.o range / LC functions (the DC range calls now notify the GX
  texture cache; the locked-cache DMA now copies), PPCArch.o accessors, OSFatal, __OSSetInterruptHandler,
  OSGetCurrentThread, OSGetTime, PPCHalt and OSResetSystem (both now exit the process instead of hanging).
- Removed, each with an `unbound` row in `rebind_overrides.tsv` citing the GOQEAF evidence: functions GOQEAF does not
  link (dead-stripped SDK functions, MKWii jump-table labels, GXDisplayList.o, OSMessage, mutexes, OSJoinThread ...),
  Wii-only layers (IOS / IPC, NAND / ISFS, SC, ES, Bluetooth SYSCONF, STM / power button, the Wii AX library, AXFX,
  nw4r), and replacements whose GOQEAF code runs translated instead (DVDReadPrio, __VIInit, __init_hardware, PPCMtdec).
  Files emptied by the removals were deleted (esp, ios, sc, bt_sysconf, nand_api, nand_async, nand_isfs, os_message,
  ax_effects).
- Result: rebind reports 257 mapped sites, 0 unbound, 0 TODO; check-bindings 222/222. Build and ctest pass. A scripted
  run (LEFT, A, START, A, START, A) shows the memory-card prompt, the Sofdec / ADX logos and the title screen at 60 FPS,
  with the same menu sounds and title music as before.

**Rebind, first pass (2026-12-12).** `build.ps1 -Stage rebind` re-pointed the runtime at GOQEAF by symbol name
(`projects/opga/rebind_report.md`): 106 sites (104 addresses) mapped, 255 registrations `OPGA_UNBOUND` (the translated
SDK code runs instead), 125 address uses (110 distinct) `OPGA_TODO` (fatal when reached). `check-bindings.mjs`: 99
bindings, 99 ok (each on a MAP function start whose Dolphin-signature name matches the MKWii symbol). Bound by name:
OSReport / OSPanic, the OS thread switch and interrupt core (OSSaveContext, OSSetCurrentContext, OSSleepThread,
OSWakeupThread, OSResumeThread, OSCancelThread, SelectThread, __OSMaskInterrupts ...), alarms, cache, DVDLowRead /
LowSeek / LowInquiry / LowReadDiskID and DVDRead(Abs)AsyncPrio, VIInit / VIWaitForRetrace / VISetNextFrameBuffer /
VIFlush, 48 GX functions, AIInit / AIInitDMA, DSPInit / DSPAddTask, EXI, SIInit, PADReset / PADRecalibrate.
`rebind_overrides.tsv` and `native_entries.tsv` exist with no rows yet.

Open rows per library (TODO distinct / unbound): OS 23 / 65, VI 13 / 11, DVD 1 / 6, GX 19 / 84, AX/DSP/AI 26 / 16,
NAND/ISFS/IOS 27 / 55, SC 3 / 14, WPAD/KPAD/BT 0 / 3, NW4R 0 / 1. The NAND/ISFS/IOS, SC and WPAD rows are Wii-only
and go away with M3 rather than being bound. The bindings carry RVL-SDK semantics: GameCube versions of the same
function (DVDLow* on the DI registers instead of IOS `/dev/di`, OSInit without IOS, VI without the Wii modes) still have
to be checked against GOQEAF in Ghidra before the boot can be trusted.

**OS context and thread functions named (2026-12-12).** From their code in Ghidra `opga` (vault
`entities/main-dol-layout`, "OS context and thread functions"), in `projects/opga/sdk_names.tsv`: `OSGetCurrentContext`
801F7420, `OSLoadContext` 801F74AC, `OSClearContext` 801F75BC, `OSInitContext` 801F75E0, `__OSReschedule` 801FC9EC,
`OSCreateThread` 801FCA1C, `OSExitThread` 801FCC04. Not in GOQEAF, recorded as `unbound` in `rebind_overrides.tsv`:
`__OSTimeToSystemTime` (only `__OSGetSystemTime` reads 0x800030D8), `OSSetPeriodicAlarm` (dead-stripped: `OSSetAlarm`
801F62D0 is followed by `OSCancelAlarm` 801F6338) and `__OSDefaultPowerCallback` (RVL power button). After `map` +
`rebind`: 113 sites (109 addresses) mapped, 251 unbound, 122 TODO uses (107 distinct); `check-bindings.mjs` 103/103,
now including the `OSLoadContext`, `OSClearContext`, `OSCreateThread` and `OSExitThread` HLEs.

**Translator: absolute branches outside the image (2026-12-12).** The first `translate` stopped at depth 4 with
"Address 0x00000060 is outside the loaded RAM image": GOQEAF's `__OSDBJump` template (801F5E5C) is `bla 0x60`, which
`OSExceptionInit` copies to low memory and never runs at its DOL address (the Wii DOLs have no `bla`). Target discovery
(`Translator.Cli/Program.cs`, `DiscoverTranslationTargetsCore`) now skips branch and call targets outside the loaded
image; the call site still lowers to `InvokeDirectCpu<0x00000060u>`, which reports the missing target if reached. Test
`AbsoluteCallOutsideTheImageIsNotQueuedForTranslation` (fails without the fix); translator suite 744/744.

**Map: Ghidra loop splits (2026-12-12).** The second `translate` stopped in code generation: "State-free ABI at
0x802CB2F4 retained CpuContext access: InvokeDirectCpu<0x802CB314u>". 802CB2F4 is `b 802CB314`, and 802CB314 is the
loop test that branches back into 802CB2F8: one bottom-tested loop that Ghidra `opga` splits into a one-instruction
`thunk_FUN_802cb314` and a function at the test. A scan of all 17 Ghidra thunks found 11 such splits. `map_config.json`
now lists the 11 loop tests under `exclude` (with the evidence; it was called `notStarts` then), and `build-function-map.mjs` drops those
from the map (10,963 starts). Ghidra itself is unchanged (its inline scripts are disabled, and recreating the function
by hand gives the same split). With that, `translate` completes: 11,061 functions, data init and build shards written.

**First full build (2026-12-12).** `build.ps1 -Stage translate` (11,061 functions), `-Stage configure` and
`-Stage compile` exit 0: `build/native/opga-recomp.exe` (54,711,296 bytes) links against `libaurora_gx`, `pad`, `si`,
`vi`, `mtx`, `core`, `os` and `card`. No runtime code calls CARD or AR / ARQ yet, so the linker pulls none of their
objects (`CARDInit` / `ARInit` are not in the exe; `PADRead` is). The executable has not been run. Note: a build
directory configured with `-DMKW_BUILD_PRODUCTS=OFF` keeps that in its cache; `build.ps1 -Stage configure` does not
reset it (`cmake -DMKW_BUILD_PRODUCTS=ON build/native` does).

**GameCube memory map and boot globals (2026-12-12).**
- `Memory::Config::GameCubeDefaults()` (`memory.cpp`): MEM1 physical / cached / uncached plus the locked cache; no MEM2.
  `SystemBridge::Initialize` uses it.
- `SeedLowMemDefaults` writes the GameCube boot block: game code, maker `AF` disc 0, disc magic `0xC2339F3D`, boot
  magic `0x0D15EA5E`, BootInfo version 1, memory size 24 MiB, console type 3 (`OS_CONSOLE_RETAIL3`), TV format, arena
  `0x8040E4A0`-`0x817F0000`, bus / CPU clock 162 / 486 MHz. The Wii IOS / MEM2 / IPC entries are gone.
- The runtime DVD FST reservation moved to the top of MEM1 (`0x817F0000`, 64 KiB); the arena ends below it.
- `timebase_contract.h`: the GameCube bus clock, 162 MHz, so the time base is 40.5 MHz (81 ticks / 2000 ns); it was
  the Wii's 243 MHz.
- `OSGetConsoleType` HLE returns 3 (was the Wii's 0x21). The GX texture write hooks no longer need MEM2 (they used to
  stay off without it, and probing it faulted).
- `kDefaultEntryAddress` is GOQEAF `__start` 0x80003154 (was OPUA's 0x8000403C); the `.ctors` comment cites GOQEAF's
  `__init_cpp` 801FDA44.

**First run (2026-12-12).** `tools/run.ps1 -Seconds 20 -Headless`: the runtime maps 4 regions, seeds the boot block
("GameCube low memory: MEM1 24 MB, arena 0x8040E4A0 - 0x817F0000, FST reserve 0x817F0000, console type 0x3"), loads
the DOL sections at the GOQEAF addresses and starts translated `__start`. OS init runs into the bound
`__OSInterruptInit` (801FA2B4) and `__OSInitAudioSystem` (801F67C0) HLEs, called from OSInit (801F56D8), which still
read MKWii globals: poison accesses at `0xF03868F8` (`kInterruptHandlerTablePtrAddr`, `os_internal.h`) and
`0xF0386608`..`0xF0386624` (`kDspInitializedAddr` and neighbours, `ax_internal.h`), logged and survived. The run then
stopped on "MMIO read blocked (non-GPU)" at `0xCC003024`. Correction (later the same day): that read is
`OSGetResetCode` (801FB2E0, called by OSInit at 801F5A44: `lis 0xCC00` / `addi 0x3000` / `lwz 0x24`), not
`DVDLowReset` as first recorded; the first search only matched a `lwz rX,0x3024(rY)` form.

**Disc init for GameCube (2026-12-12).**
- Named in `sdk_names.tsv` (evidence in each row): `OSGetResetCode` 801FB2E0, `DVDInit` 801FFC68, `__DVDFSInit`
  801FF0D0, `__DVDClearWaitingQueue` 80202550. The rebind binds the runtime's `OSGetResetCode` (cold boot) and
  `DVDInit` HLEs by name; `check-bindings.mjs` 105/105.
- `rebind_overrides.tsv` maps the DVD globals of the HLE: `__DVDWaitingQueue` 0x803658F8, DVDInitialized 0x803F8970
  (r13-0x7430), Canceling 0x803F8940, ResumeFromHere 0x803F8950, PausingFlag 0x803F8938, executing 0x803F8928.
- The `DVDInit` HLE now does what GOQEAF's own does minus the drive (bootInfo / IDShouldBe, r13-0x7434,
  `__DVDThreadQueue`); the Wii-only DVDLow contexts, the PrepareReset flag and the disc-1 header write are gone.
  `dvd.cpp` has no `OPGA_TODO` left.
- New MMIO device `hle/storage/gc_di_regs.cpp` (`hle/gc_di_regs.h`): the GameCube DI registers 0xCC006000-0xCC00603F
  for a drive that is always ready, lid closed, no interrupt pending; only the DISR / DICVR mask bits latch; DICR
  TSTART is logged and never stays set. Hooked into the 32-bit MMIO read / write slow paths next to the Hollywood GPIO.
  Test: `opga_memory_access_tests gc-di`.
- Run: `OSGetResetCode` returns 0, `DVDInit` indexes 11 disc files and publishes 14 FST entries (295 bytes) at
  0x817F0000, OSInit's `DVDInquiryAsync` goes through GOQEAF's `stateReady` and the DI device without stopping.

**GXInit for GameCube (2026-12-12).**
- `gx_internal.h`: `kGXDataSize` = 0x5B0 and `GxDataOffset()`. The GameCube `__GXData` has the RVL fields the HLE uses
  from RVL +0x108 on at 0x50 lower; fields below +0x80 are unchanged. All 49 `__GXData` accesses in `gx_init.cpp`,
  `gx_stubs.cpp`, `gx_texture.cpp` and `gx_transform.cpp` go through it.
- `sdk_names.tsv`: `GXInit` 80210A14, `__GXFifoInit` 80211E74; the rebind binds the GXInit HLE (check-bindings 106/106).
- `rebind_overrides.tsv`: `__GXData` pointer 0x803FD698 (r2-0x3928) and struct 0x80365DE0, the FIFO object 0x80365D60,
  `__GXCurrentThread` 0x803F8B10, the PE thread queue 0x803F8B34 and the draw-done byte 0x803F8B30.
- `__GX__FifoInit` does what GOQEAF's `__GXFifoInit` does (CP interrupt, current thread, three words cleared) instead
  of zeroing the RVL FIFO objects; the PE queue init clears head and tail.
- Run (`tools/run.ps1 -Seconds 20 -Headless`): "[opga] milestone main", "GX initialized, FIFO at 0x80365D60
  (base=0x81770000 size=0x00080000)", "[opga] milestone frame" (one GXCopyDisp); the process stays up for the full
  20 s (exit=timeout) but the status line stays at copies=1.

**OS scheduler and VI for GOQEAF (2026-12-12).**
- `rebind_overrides.tsv` (24 rows, evidence in each): RunQueueBits / RunQueueHint / Reschedule (0x803F88A0 / A4 / A8),
  RunQueue[32] 0x80364D98, DefaultThread 0x803651B0, IdleContext 0x803654C8, the switch-thread callback pointer, the
  `__OSInterruptTable` pointer 0x803F8850, the alarm queue 0x803F8828, OSCreateThread's FP slow-path globals, and the VI
  globals (IsInitialized, r13-0x73D8, TV mode, retrace count / queue, pre / post callbacks, `HorVer` 0x80365A78 fields
  and bufAddr 0x80365AA8).
- `sdk_names.tsv`: `VISetPreRetraceCallback` 80202FB8, `VISetPostRetraceCallback` 80202FFC, `VIConfigure` 80203C64,
  `VIConfigurePan` 8020446C, `VIGetRetraceCount` 80204A18, `VIGetNextField` 80204AC4; the rebind binds their HLEs.
- `fiber_manager.cpp`, `hle/os/os_internal.h`, `hle/os/os_thread.cpp` and `hle/vi.cpp` have no `OPGA_TODO` left. The
  OSCreateThread HLE's FP slow path now fills 0x100 bytes per area with 0xFFFFFFFF, as GOQEAF does.
- Rebind: 162 sites (154 addresses) mapped, 243 unbound, 71 TODO uses (60 distinct); check-bindings 111/111.
- Run: past `VIWaitForRetrace` (no more scheduler poison); the remaining poison reads are the AX globals in
  `__OSInitAudioSystem` (0x80386608..0x80386624). It stops after 2 s in `ARInit`.

### ARAM (AR / ARQ)

- `runtime/src/hle/opga/ar.cpp` replaces `ARInit` 80207514, `ARStartDMA` 80207424, `ARGetDMAStatus` 802073E8 and
  `ARQPostRequest` 802090C4. ARAM is aurora's host buffer (`ARGetStorageAddress`, 16 MiB from
  `AuroraConfig.mem2Size`). `ARInit` sets the game's own AR globals (r13-0x731C init flag, -0x7338 callback, -0x7328
  stack pointer 0x4000, -0x7324 free blocks, -0x7320 block table, -0x7334 size, and the OS ARAM size 0x800000D0) without the interrupt handler or the
  `__ARChecksize` probe. `ARStartDMA` copies at once and then calls the registered DMA callback; `ARQPostRequest` fills
  the request as GOQEAF does (no priority; a null callback becomes `__ARQCallbackHack`), copies the whole transfer at
  once and calls the request's callback. `ARQInit`, `ARAlloc`, `ARFree`,
  `ARGetSize` and `ARGetBaseAddress` run translated (globals only). Transfers are logged (`ARAM: ...`, first eight, then
  every 256th, with running totals).
- `sdk_names.tsv`: `ARRegisterDMACallback` 802073A4, `ARGetDMAStatus` 802073E8, `ARGetBaseAddress` 802075D8,
  `ARGetSize` 802075E0, `__ARQCallbackHack` 80208F84. check-bindings 115/115.
- Run: the log shows `ARAM: 16 MiB at host ...`, and the boot passes `ARInit`. No ARAM transfer has run yet: the boot
  stops first (see below).

### Audio, first step (AI / DSP layer)

- GOQEAF has no AX library: its sound driver is a MusyX-style `hw*` / `sal*` layer that builds AX command lists for the
  GameCube AX DSP microcode itself (hash 0x4e8a8b21, Dolphin's `AXUCode`: no `lpf` in the 0xBC-byte parameter block, no
  compressor command, old mixer-control bits). Music and voices go through CRI ADX/GC.
- `sdk_names.tsv`: `AIRegisterDMACallback` 80206AD8, `AIStartDMA` 80206BA4, the AI stream getters / setters
  (80206C94..80206EC4) and `DSPCheckMailToDSP` / `DSPCheckMailFromDSP` / `DSPReadMailFromDSP` / `DSPSendMailToDSP`
  (80209310..80209348); the runtime's AI and DSP mail HLEs are bound to them.
- `rebind_overrides.tsv`: the AI globals (init flag, callback busy, stack switch, DMA callback; r13-0x7368..-0x7374)
  and the DSP task-list globals (r13-0x72E8, -0x72E0..-0x72CC). `hle/audio/audio.cpp` has no `OPGA_TODO` left; the AX
  mixer's own MKWii task constants (`kAxDspTask*`, `kAx*Callback`) stay until the GameCube AX path is ported.
- `hle/opga/musyx.cpp` replaces `salInitDsp` 8024F384: same task, `DSPInit` / `DSPAddTask`, then the task's init
  callback 8024F1F4 is delivered where the DSP's init interrupt lands (after the flag clear, interrupts on), because
  the translated spin at 8024F418 has no point where the runtime could deliver it.
- `include/hle/gc_vi_regs.h`: 16-bit reads of the VI DTV status register 0xCC00206E return 0 (NTSC-U retail: ANSI
  font, no component cable). The OS font code (`OSGetFontEncode` 801F9994 and two siblings) reads it inline.
  `opga_memory_access_tests gc-vi` covers it.
- `OPGA_TRACE_NATIVE=1` now also prints the guest stack backchain of the next native call after 3 s without a frame
  (`[opga] stall backchain`).
- check-bindings 123/123. Run: past `AIStartDMA`, `salInitDsp` and `CARDInit`; the first ARAM transfer runs
  (`ARQPostRequest` MEM1->ARAM 0x500 bytes to ARAM 0x4000). The AI DMA callback 8024F150 has not been seen yet.

### Interrupt delivery

- `OSDisableInterrupts` 801FA238, `OSEnableInterrupts` 801FA24C and `OSRestoreInterrupts` 801FA260 are bound to the
  runtime's interrupt HLEs (`sdk_names.tsv`). The game's own enable / restore calls go through
  `OSEnableInterrupts_Guest_801a65c0` / `OSRestoreInterrupts_Guest_801a65d4` (`hle/os/os_interrupt.cpp`): when they
  turn interrupts back on they deliver what is due (VI retrace, OS alarms, AI DMA; at most every 0.25 ms), as hardware
  takes a pending interrupt when MSR[EE] is set. The runtime's own callers (fiber switches, alarm / message HLEs) keep
  the plain functions.
- Interrupt-context callbacks restore the interrupted thread's state afterwards, like `rfi`: the AI DMA tick
  (`hle/audio/audio.cpp`: the runtime flag and the current context's +0x1A2 bit go back to their exact earlier values) and the delivery above. GOQEAF's AI DMA callback 8024F150 enables interrupts around its
  synth frame (`OSEnableInterrupts` at 8024F1BC, synth at 8024F1C8, `OSDisableInterrupts` at 8024F1CC); without the
  restore the main thread was left with interrupts off and every later disable / restore pair kept them off.
- Diagnostics with `OPGA_TRACE_NATIVE=1`: the status line also prints the delivery count, the VI retrace count and the
  interrupt state with the last on / off change; the stall dump prints the last 64 changes (thread, call site) and,
  with `OPGA_STALL_MEM1=<file>`, writes MEM1 from the stalled thread. DVD reads are logged for the first 64 reads, the
  first read of each file, then every 256th (`[opga] dvd read #n`).
- check-bindings 126/126. Run: the CRI file waits pass. 13 disc reads: `oga2.apf` header (0x800, 0x5000),
  `main/base.pac` (0xA0800 at 0xD01E800 in `oga2.apf`), then the `oga_bgm.afs` and `eventeng.afs` partition tables. The
  AI DMA callback 8024F150 runs, so MusyX's synth frame runs. The game's main loop (`8007F1C0`) starts.

### Reset switch

- `include/hle/gc_pi_regs.h`: 32-bit reads of PI INTSR (0xCC003000) return 0x00010000 (reset switch released, no
  interrupt cause pending), for `OSGetResetButtonState` 801FB40C in the per-frame controller poll. Other PI registers
  and INTSR writes stay blocked; `opga_memory_access_tests gc-pi` covers it.
- Run: past the controller poll; the next stop is a later call in the same main-loop iteration, on the memory card.

### Memory card

- `hle/storage/card_bridge.cpp` (`include/hle/card_bridge.h`): the game's CARD API with guest addresses on aurora's CARD
  library (`aurora::card`, GCI folder per slot: `<user data>/USA/Card A`, created and formatted by `CARDInit`; slot B
  is absent). It translates `CARDFileInfo` / `CARDStat` (big-endian SDK layouts) and guest buffers, completes every
  operation at once and keeps a result code per slot. File operations answer NOCARD on a slot that is not attached (FATAL_ERROR
  before `CARDInit`); a mount that ends BROKEN or ENCODING leaves the slot attached, as GOQEAF's mount callback does,
  so check and format still work. The synchronous calls set the result code too. Every value GOQEAF's card code reads matches
  what GOQEAF's CARD library gives it; the start errors returned directly and the known differences (start errors
  arriving through the result code, no access check, CARDStat offsets and CARDFileInfo offset / length / iBlock that
  the game never reads, and the save time stamp GOQEAF writes on each save while aurora keeps the creation time) are
  listed in `card_bridge.h`. Before `CARDInit` the result code is 0 and `CARDUnmount` answers FATAL_ERROR. aurora's
  format on a GCI folder erases no files (GOQEAF formats only after a BROKEN / ENCODING check and the player's yes;
  aurora reports BROKEN only for more than 127 files).
- `hle/opga/card.cpp` replaces `CARDInit` 8020ADC8, `CARDGetResultCode` 8020AFD0, `CARDFreeBlocks` 8020B000,
  `CARDCheckExAsync` 8020D698 (`CARDCheckAsync` 8020DC28 calls it), `CARDProbeEx` 8020DD1C, `CARDMountAsync` 8020E424,
  `CARDUnmount` 8020E660, `CARDFormatAsync` 8020EEA8, `CARDOpen` 8020F364, `CARDClose` 8020F480, `CARDCreateAsync`
  8020F60C, `CARDReadAsync` 8020FB14, `CARDWriteAsync` 8020FE78, `CARDDeleteAsync` 80210030, `CARDGetStatus` 80210338
  and `CARDSetStatusAsync` 8021044C: every CARD call the game makes. A guest callback, if given, is queued and
  delivered like the EXI interrupt that ends a real CARD operation (`Card_HLE_DeliverCallbacks`, from the interrupt
  delivery on re-enable and the scheduler's idle loop). GOQEAF passes none and polls `CARDGetResultCode`; besides the
  state machine 802E3288, `802E4718` waits on it and `802E47C8` probes each frame. The file sits in `hle/opga/` because `tools/rebind-runtime.mjs`
  would otherwise read the GOQEAF addresses as MKWii ones and unbind them.
- `opga_card_bridge_tests` drives the bridge against a temporary GCI folder: probe, mount, check, free blocks, create,
  write, read back, a `CARDStat` round trip of the fields `CARDSetStatus` takes, `iBlock` written as 0 (aurora reports no
  start block), `chan` = -1 after a failed open and after close (close then answers READY, as GOQEAF's does),
  reopen, delete, unmount. aurora's CARD sources are compiled into the test with
  aurora's logging and io units instead of linking `aurora_core`.
- check-bindings 142/142. Run: the per-frame card probe passes. The main loop now runs: 20 s headless with no stop,
  60 `GXCopyDisp` per second. `CARD: initialized for GOQEAF`, no mount yet; the card folder is created and empty.

### First visible frame

- Idle time: the frame present no longer waits for the retrace on the host (`VI_HLE_PresentFrame` in
  `hle/vi.cpp`; it still stamps Aurora's present schedule for `GXCopyDisp`). GOQEAF waits for the retrace itself (`VIWaitForRetrace` in its frame end
  80259B88), and the scheduler's idle loop sleeps until the retrace once no thread is ready. The host-side pace had
  blocked the whole guest for the rest of each frame, so the lowest-priority threads never ran. The boot loaders'
  "lib file" worker (priority 31, started by 80253FEC) starved, and the memory-card scene waited for its data forever.
- GX names: 45 more GX functions named in `sdk_names.tsv` (Ghidra evidence per row): the TEV color / alpha inputs and
  ops, konst colors / selects, `GXSetNumTevStages`, `GXSetNumChans`, `GXSetChanCtrl`, channel colors,
  `GXSetColorUpdate` / `GXSetAlphaUpdate`, `GXSetZMode`, `GXSetCullMode`, the display / texture copy source and
  destination, `GXInitTlutObj`, `GXSetArray`, `GXSetNumTexGens`, `GXClearVtxDesc`, `GXSetVtxDescv`, fog, dither,
  viewport jitter, scissor offset, clip mode and others. Unbound, the game's own versions only wrote `__GXData` and set
  dirty bits, which the bound `__GXSetDirtyState` replacement discards, so aurora got half the state. The other
  unbound GX names of the runtime are not in GOQEAF (dead-stripped or inline; evidence: no gap in their object file's function order) and
  stay unbound. `GXGetCPUFifo` exists (8021209C) but has the GameCube form (no argument, returns the FIFO), unlike the
  runtime's Wii-form replacement, so it stays unbound. `__GXInitRevisionBits` 80210870 is now bound to the runtime's no-op; its callers are `GXInit`
  (replaced) and `GXAbortFrame` 80213288, so the VAT bits it would set in `__GXData` are not set after a GX abort.
- `OPGA_TRACE_NATIVE=1` status lines now also print draws per second (`GXBegin` calls, vertices,
  `GXCallDisplayList`), fiber switches per guest thread and `SelectThread` outcomes; `OPGA_TRACE_SAMPLE=1` prints a
  guest backchain every second from a varying native call.
- check-bindings 187/187, ctest 20/20. Run: the game shows its boot memory-card prompt ("There is no "One Piece
  Grand Adventure" game data on the Memory Card in Slot A. Cancel load of save data?" YES / NO) at 60 FPS. The card
  code mounted slot A and found no save (`CARDOpen` -> -4). Per frame: 39 `GXBegin` fans of 4 vertices and 2 display
  lists.

### Audio: GameCube AX microcode

`hle/audio/ax_gc.cpp` runs the command lists of GOQEAF's DSP microcode (hash 0x4e8a8b21, Dolphin's `AXUCode`)
instead of the Wii AX mixer: 5 ms frames of 160 samples at 32 kHz, nine buses (main / AUX A / AUX B, L R S), the
GameCube command set (0x00 SETUP .. 0x13 SEND_AUX_AND_MIX, `CMD_MORE` included), the 0xBC-byte parameter block
without `lpf`, the old mixer-control bits, the signed volume envelope and per-millisecond PB updates. The DSP
accelerator (`AcceleratorT`, now shared with the Wii path) reads voice samples from aurora's ARAM
(`OPGA_AramHost` in `hle/opga/ar.cpp`). `ax_mix.cpp` switches to this path when the task's microcode hashes to
0x4e8a8b21 and answers each list with a yield mail, as before.

Run (scripted LEFT, A, START, A, START, A; `OPGA_AUDIO_DUMP`): 49 s of 32 kHz stereo reach the host
(`build/logs/opga_audio.wav`): menu sounds at 8 s and 20 s (ADPCM, peak 9093); the opening movie's audio from about 33 s
(after START at 30 s) (a PCM16 voice pair, ratio 0x17FA0); after A at 34 s skips the movie, the title music streamed from
`oga_bgm.afs` (another PCM16 pair, ratio 0x18000; RMS 2700-8200 to the end). L and R are identical in every frame
(new games started in Mono then; since I1 above they start in Stereo, and `m7-check` / `m9-check` set `OPGA_HLE_SRAM=0`
to keep Mono for their references). `OPGA_TRACE_AX=1` prints each new command-list shape, the running
voices and a per-second line (frames, parameter blocks, voice-milliseconds, output peak); there is no "unknown AX
command" any more.

### Controller input (PAD)

`hle/opga/pad.cpp` replaces GOQEAF's `PADInit` 80205C2C, `PADRead` 80205D7C, `PADControlMotor` 8020607C, `PADReset`
80205A08 and `PADRecalibrate` 80205B18 with aurora's PAD layer (SDL gamepads plus keyboard on port 0). `PADRead`
writes each of the four 12-byte GameCube `PADStatus` entries big-endian into guest memory (aurora's PC struct has an
extra `extButton` word). The keyboard defaults are Dolphin's GameCube keyboard layout (arrows main stick, I/J/K/L
C-stick, T/F/G/H D-pad, X=A, Z=B, C=X, S=Y, D=Z, Q=L, W=R, Return=Start); the user's saved `keyboard_bindings.dat`
wins. While the settings overlay has the input the game reads an idle controller. Rumble follows the overlay's
vibration switch.

Testing: `OPGA_PAD_SCRIPT="8:LEFT:0.2;9:A:0.2"` ORs timed button presses into port 0. The run logs the guest entry read
back from `0x80392200`: `00 01 00 00 ...` (LEFT) and `01 00 00 00 ...` (A), error byte 0. The memory-card prompt's cursor
starts on NO; A on NO checks the card again ("Checking Memory Card in Slot A ..."), LEFT then A (YES) shows "Cancelled
... game data load.", which stays until a later press; after START and A the Bandai Namco Games logo follows
(`build/logs/pad_prompt.png`, `pad_retry.png`, `pad_cancel.png`, `pad_logo.png`).

### Taken over from the other recompilations (2026-12-23)

- **Function map.** `build-function-map.mjs` no longer takes catch-block labels and other places inside a function for
  function starts: 9,581 starts instead of 10,963 (1,382 removed, none added). `tools/find-functions.mjs` and
  `tools/dol-match.mjs` are new; `rebind-runtime.mjs` leaves addresses marked `/*opga*/` in
  shared files alone (no file needs the mark today). The translator recognises jump tables whose index was copied with `mr`.
- **Disc reads complete later.** The asynchronous DVD reads queue their callback (`storage/dvd.cpp`,
  `DVD_HLE_DrainCompletions`): the command block is BUSY when the call returns, as on the console, and the callback runs
  when interrupts are delivered or the scheduler idles. Cancel and the status functions know the queue (`hle/opga/dvd.cpp`).
- **Audio mix on its own thread.** `[audio] mix_worker` (default on; F10, "Mix audio on a worker thread") moves the AX
  command list off the game thread (`ax_mix.cpp`). The voices are classified for the volume sliders on the game thread
  first (`GcAxClassifyVoices`), because that reads the game's sound tables. On the
  development PC the game thread spends 6.1 us per 5 ms sound frame on it in a battle instead of 18.2 us (0.24 % of a
  core saved), and 5.4 instead of 11.7 us over a whole run; movie, music and speech match the disc as before (`m7-gate` 24/24).
- **Setup reads the disc image itself** (`launcher/OpgaRecomp.Setup.Common/Disc`): ISO / GCM, CISO, GCZ, WIA, RVZ and
  TGC. nodtool is no longer downloaded, bundled or run. The extracted tree is byte-identical to `nodtool extract` for each
  of these formats.
- The fatal-error dialog names the folder the log is really in; the native platform tests link statically, so they start
  without llvm-mingw on `PATH`.

### Edge smoothing and a quicker start: opga-recomp issue 3 (2026-12-28)

- **Edge smoothing**: `[video] msaa` (1 or 4, default 4, F10 > Graphics "Edge smoothing", from the next start) is
  passed to aurora's `AuroraConfig.msaa`; aurora already rendered the scene multisampled and resolved it before EFB
  copies, peeks and the present. With MSAA aurora turns asynchronous readback off; OPGA's EFB copies (frame captures,
  the shadow copy, R8 colour, and the filter) are colour copies on the GPU path, so nothing depends on it.
  Checked on D3D12 (1x and 4x), D3D11 and Vulkan (4x): the m9 Versus route, the title (ship ropes continuous at 4x,
  dashed at 1x; the 2D logo 0.2 % of pixels apart), the Sea Map with 120 FPS interpolation at a claimed 144 Hz,
  `prompts-check.mjs game xbox360` (Command Chart and clash icons); no validation errors. Compatibility mode (`OPGA_TEST_COMPAT=1`) at 4x on all three: same route, no errors (`build/logs/issue3/msaa_compat`). Only 1x and 4x exist in WebGPU / Dawn; 2x and 8x were tried and dropped (Vulkan ends at startup). Logs and shots:
  `build/logs/issue3/`.
- **Quicker start**: `runtime/src/hle/opga/quick_start.cpp` (since the mod system's phase 0 the bundled mod
  `quick-start`, `runtime/src/mods/bundled/quick-start.cpp`, with `[mods.quick-start]`), `[game] auto_load_save`,
  `skip_logos` and `skip_opening_movie`, all on by default. Wraps `8007C488` / `8007BB60` (boot-load window hidden; answers given through
  flow +0x10 / +0x14 for 0xF YES, 5 A, 0x2A YES, 0x2C A; text 4 ended at once; any other text shows the window),
  `8016E938` (after a boot without data, starts a mode-3 card task, the game's auto save, that writes record 0 with
  0x14 YES and 0x11 A answered) and `8006D934` (autoload result 0 passed on as 1 or 3, logo result 1 as 3; clear
  colour (0,0,0,0) as the logo scene leaves it). Cases checked (`build/logs/issue3/quick2`, `OPGA_TRACE_QUICK_START=1`):
  save (no window, title, save unchanged), no save (new save written, a second boot loads it silently), corrupt save
  (deleted into `Card A/_deleted`, new save written, second boot loads it), all off (the game's own window, logos and
  movie), movie only (logos, then the title), logos only (movie plays), a full card (2042-block filler: window with
  0x21, nothing written), a broken card (128 files, aurora reports -6: window with the format question 0xA, nothing
  formatted); the verifier added no card (`Card A` a file: window with 0x1F).
- `tools/run.ps1` and `tools/instance.mjs` turn the quicker start off for the timed routes of the check tools
  (`run.ps1 -QuickStart`, or a `[game]` table in the extra TOML, keeps it; since phase 0 of the mod system a
  `[mods.quick-start]` table).

### Mod system, phase 0: the substrate (2026-12-30 / 31, branch `feature/mod-system`)

Plan and as-built notes per step: `docs/mod-system-phase0.md`; design `docs/mod-system-design.md` (17.4 lists where the
build differs). What exists now:

- **Hook sites.** `projects/opga/sites.toml`: 279 rows, one per address where host code meets a guest function, 226
  `platform` (SDK replacements; the provider is an `OPGA_PLATFORM` / `OPGA_PLATFORM_BASE` line,
  `runtime/include/mods/site_adapter.h`; 5 keep the translated body) and 53 `wrap` (`provider = "hub"`). It is the
  translator's only view of the runtime (`translate-recursive`, `emit-build-shards`, which also writes the site table
  `generated/build_shards/sites/`); `node tools/check-sites.mjs` (in `m1-gate`) checks every row against `MAP.txt`, the
  MKWii map, the vault and the code in `runtime/src`.
- **Hook Hub** (`runtime/include/mods/hook_hub.h`): 27 typed hook points in `runtime/src/mods/points/`, tiers runtime /
  bundled / user, frozen at boot (`mods::Boot` in `main.cpp`, before the function registry is published). The four
  integrated fixes (menu pictures, stream stop, sound mode, heap watch) are its runtime tier on their wrap sites and
  keep their `OPGA_HLE_<X>` switches.
- **Bundled mods** (`runtime/src/mods/bundled/`): `cheats-menu`, `mouse-menus`, `credits-skip`, `quick-start`,
  `adventure-autosave`, `model-outline`, all on by default. `Config.toml` `[mods] disabled = [...]` and
  `--disable-mod <id>` turn one off; their options are `[mods.quick-start]`, `[mods.adventure-autosave]`,
  `[mods.model-outline]`. An older `Config.toml` is migrated once when the runtime reads it (the old `[game]` /
  `[video]` keys move there, logged as `[runtime-config] Config.toml: ... moved to ...`). Their old `OPGA_HLE_<X>`
  switches are gone.
- **The old override system is gone**: `PPC_NATIVE_OVERRIDE`, `REGISTER_NATIVE_*`, priorities and
  `FunctionKind::ModTranslated`, `NextTranslation` / `BaseTranslation` (now `GuestFunctions::Entry`), the native
  index (`emit-native-index`, `runtime/native-index.json` and its launcher identity), `check-bindings.mjs`,
  `native_entries.tsv`, `emit-sites`.
- Checked after step 11 (P109, `build/logs/p109/`): build and ctest (298 + 14 aurora `_NOT_BUILT`, as before), dotnet
  test 831/831, launcher self-tests, check-sites 279/279, m1 / m3 / m10 FINISHED, credits 25/25, controls 3837/3885 (the
  48 stale prompt lines, the same ones), exit-save 18/18, cli-check 3/3, model outline on / off / turned off and an
  old-style `Config.toml` in instance runs (same log lines `[hub] frozen ...` / `[sites] frozen ...` as step 9). Not run
  by P109: the checks that move the developer's memory card aside (m6-m9, cheats, adventure-save, mouse-menus).

### Mod system, phase 1: the frame (2026-12-31, branch `feature/mod-system`)

Plan and as-built notes per step: `docs/mod-system-phase1.md`; design `docs/mod-system-design.md` (17.5 lists where
the build differs). Commits `a2adcb8` (plan), `16aa230` (loader core), `6df5b1a` (boot, report, cache,
`--mods-check`), `5b43dd9` (`files/` and texture layers), `7fd55f9` (the Mods page). What exists now:

- **User mods** are folders `mods/<id>/` with a `mod.toml` (`runtime/src/mods/manifest.cpp`, `version.cpp`,
  `loader.cpp`): the folder name is the id; `Config.toml` `[mods] enabled = [...]` lists the mods that are on, in load
  order (a mod it does not list is new and off); `[paths] mods_root` moves the folder (relative to `Config.toml`,
  default `<executable dir>/mods`). `[mods] disabled` stays the bundled mods that are off. No `load_order.toml`, and
  `*.opgamod` archives are listed but not loaded. Dependencies, `[conflicts]`, `[order] after / before` and cycles
  decide which mods are on; every mod that is on gets a `Tier::User` owner before `HookHub::Freeze` (no scripts yet).
- **Report and cache.** Every start writes `Logs/mods-report.md` (mods root, set hash, bundled and user mods with state
  and reason, load order, file overrides, texture layers, errors, warnings, notes) and, with a user mod on,
  `Cache/mods/<set-hash>/set.toml` (current set and the two most recent kept).
- **`--mods-check`** boots the mod system only (implies `--headless`), writes the report, prints its path and exits
  0 when every enabled mod loaded, else 1.
- **`files/`** replaces or adds whole disc files in the DVD layer (`hle/storage/dvd.cpp` `DVDInit`, later mod wins,
  `[mods] /path from <id>` logged at the first read); not under `/sys/`, and folders named like a disc archive wait
  for phase 2 (since phase 2 they hold archive entries, below). **`textures/`** is an aurora replacement source per
  mod at priority `-1000 + position`, below the user's `texture_replacements` and the button prompts.
- **F10 > Mods** (`runtime/src/mods_page.cpp`): the bundled mods with their switch and options (`[mods] disabled`,
  `[mods.<id>]`; model-outline's stays live and in step with Graphics) and the installed mods with enable, Up / Down,
  state and reason; the mods folder (Open folder), the set hash and the report. Changes apply at the next start.
- **Checks.** `node tools/mods-check.mjs` (headless `--mods-check` cases on `runtime/tests/mods/`), `game` (a file
  override and a texture mod in game runs), `page` (the Mods page by `OPGA_INPUT_SCRIPT`), `all`; they run on their
  own user data through `OPGA_TEST_USER_DATA_DIR` (test runs only), never `build/native/UserData`.
- Checked at step 4 (P116): build and ctest (299 + 14 aurora `_NOT_BUILT`), mods-check all 18/18, cli-check 8/8,
  credits 25/25 (steps 2 and 3), controls 3837/3885 (the 48 stale prompt lines of the baseline).

### Mod system, phase 2: data (2026-12-31, branch `feature/mod-system`)

Plan and as-built notes per step: `docs/mod-system-phase2.md`; design `docs/mod-system-design.md` (17.6 lists where
the build differs). Commits `3593e11` (plan), `bd6f7d6` (range-mapped DVD entries, composed `oga2.apf`), `32b2168`
(composed AFS), `0caa01b` (pack entry edits, `cache_file`, the runtime's own method 7 inflate), `e756203` (`.nxd`
slots), `4c36b30` + `0a1ec79` (table schemas and patches), `30e9d24` (hidden menu entries). What exists now:

- **Composed archives** (`runtime/src/mods/composed_file.cpp`, `fsm_writer.cpp`, `archive_compose.cpp`,
  `afs_writer.cpp`, `bank_compose.cpp`; `hle/storage/dvd.cpp`): `oga2.apf`, `oga_bgm.afs`, `eventeng.afs` and the five
  `.nxd` banks are range maps over the vanilla file, the mod files and generated parts in `Cache/mods/<set-hash>/`
  (each with a stamp; rebuilt in memory at every start, rewritten only when it differs). Mod paths
  `files/oga2.apf/<path>`, `files/<name>.afs/<index>.<ext>` / `@<name>` (anything else appended),
  `files/oga2.apf/<bank>/<slot>.pac` / `+<name>.pac`. Past a writer limit (3,762 files or a walk deeper than 300 for
  `oga2.apf`, 0x2000 entries for an AFS) the composition is refused with a report error and the archive is served as it
  is; a bank slot file larger than its slot is skipped with an error and the rest still composes. With no mod folder for an archive nothing is composed.
- **Pack edits**: `packs/oga2.apf/<pack>/pack.toml` (and `packs/oga2.apf/<bank>/<slot>/pack.toml`) with `add`,
  `replace`, `remove` and `patch` rows; the rebuilt pack keeps unchanged chunks byte for byte and is a replaced
  `oga2.apf` entry. Overlapping patches of two mods are an error naming both.
- **Table schemas** (`runtime/src/mods/tables.cpp`, `runtime/src/mods/schemas/*.toml`, embedded by
  `runtime/cmake/EmbeddedSchemas.cmake`): `stage.music`, `arena.ladder`, `character.start_stats`,
  `character.start_exp`. `patches/*.patch.toml` cells are merged per cell and written to guest RAM by
  `SystemBridge::Initialize` right after `InitializeDataSections`, before any guest code; each cell is read back into
  the log.
- **Hidden menu entries**: `content/remove.toml` `menu_entries` (`top.*`, `grand_battle.*`), merged as a union over the
  mods that are on; the runtime-tier owner `runtime:hidden-content` subscribes to the new list points `menu.top` and
  `menu.grand_battle` (seven `wrap` sites, `projects/opga/sites.toml` 286 rows). Hidden entries close up, the cursor
  skips them, and the save record is not written.
- **Report**: new sections "Archive entries", "Pack edits", "Table patches" and "Hidden content".
- **Checks.** `node tools/mods-check.mjs` adds the headless cases `tables` and `hidden` and the game cases `archive`,
  `archive-many`, `afs`, `pack`, `bank`, `table` and `hidden` (`OPGA_MODS_CHECK_ONLY=<case>` runs one game case).
  Test-only switches: `OPGA_TEST_DISC_APF` / `OPGA_TEST_DISC_FILES` (the disc for the unit tests; `opga_tables_tests` takes
  `OPGA_TEST_DISC_FILES` and `OPGA_TEST_DISC_DOL` only as compile-time paths), `OPGA_TEST_TABLE_PROBE`, `OPGA_TEST_MENU_PROBE`.
- Checked at step 6 (P124): mods-check all 27/27, check-sites 286/286, ctest 305 + 14 aurora `NOT_BUILT`, credits
  25/25, cli-check 8/8, controls 3837/3885 (the 48 stale prompt lines of the baseline), m1 / m3 / m10 FINISHED.

### Mod system, phase 3: scripts and services (2027-01-01, branch `feature/mod-system`)

Plan and as-built notes per step: `docs/mod-system-phase3.md`; design `docs/mod-system-design.md` (17.7 lists where
the build differs). Commits `af78e01` (plan), `8ef3cf7` (mod RAM and the runtime arena), `e684630` (the thunk pool),
`6b2396e` (Luau 0.751 vendored) + `08b65fb` (the script host), `6706b37` (the script API core), `63a513a` (options),
`3cdbeee` (menu lists for scripts), `fa636e8` + `8dd206d` (battle, AI level and stage music points), `d0de927` (the
text service and a scripted pause item), `4c5f950` (the sound service and the MusyX pop fix). Step 3 (the mod heap)
was dropped: no memory fitting on PC (user decision 2026-12-31, plan F15). What exists now:

- **Mod RAM** (`runtime/src/mods/mod_ram.cpp`): 8 MiB of guest RAM at `0x81800000` (physical `0x01800000`, uncached
  `0xC1800000`) on the MEM1 store; a first-fit runtime arena `0x81800000`-`0x81FFBFFF` with an owner per block, and
  the thunk pool `0x81FFC000`-`0x81FFFFFF` (4,096 trap words). The cheats-menu and adventure-autosave blocks moved
  there, so ArenaLo is the vanilla `0x8040E4A0` again. No mod heap, no allocation retry, no headroom checks.
- **Thunks** (`runtime/src/mods/thunks.cpp`): the `[thunks]` table of `projects/opga/sites.toml` (checked by
  check-sites against the runtime), 4,096 natives registered before the function registry is finalized; C++ owners
  take them with a typed handler; a call to an unheld thunk is a fatal report.
- **Luau scripts** (`runtime/third_party/luau`, `runtime/src/mods/script_host.cpp`, `script_api.cpp`,
  `script_bindings.cpp`): one sandboxed VM per user mod with `[scripts] entry` and `capabilities.scripts`, a time
  budget (2 s load, 100 ms per call, 250 ms per frame), errors that stop only that mod's scripts (log, report, Mods
  page row), calls only on the game fiber with a 256 KiB host-stack reserve. API: `opga.log`, `opga.api`, `opga.hook`
  on 16 bound points, `opga.options`, `opga.mem` (`memory_raw`), `opga.actions.ping`, `opga.text`, `opga.sound`.
- **New sites** (`sites.toml` 286 -> 297 rows, 71 wrap): the `frame` point `8007F4BC` with the action queue,
  `StartNextScene` `80071DCC` for `scene.change`, `battle.start` / `round_start` / `ko` / `end` (`800522C0`,
  `800A3D00`, `800A2958`, `800501D4`), `ai.level` (`8005A3F4`), `stage.music` (`8004E428` + `800A7364`), the AI log
  `8007763C` and the pop fix `80231520`.
- **Options**: `options.toml` of a user mod (bool, int, choice, string), drawn on F10 > Mods, stored under
  `[mods.<id>]`, read live by `opga.options.get`.
- **Menus**: scripts remove and move `menu.top` / `menu.grand_battle` entries (adds refused until mod screens) and add
  `menu.pause` items with a label and an `on_select` callback.
- **Text service** (`runtime/src/mods/text_service.cpp`): `lang/<code>.toml` strings and labels drawn from the game's
  own menu-font glyphs into the arena, served as `menu.texture` keys 0xB:0x110-0x1FF; the cheats menu uses it with
  byte-identical labels.
- **Sound service** (`runtime/src/mods/adx_encoder.cpp`, `sound_service.cpp`): `content/sounds/*.toml` cues; a mod's
  WAV encoded to ADX bit-exact to the game's decoder, cached per set, appended to `oga_bgm.afs` / `eventeng.afs`;
  `opga.sound.play` queued to the frame point; cue ids for `stage.music`.
- **Fix: MusyX deferred group pop** (`runtime/src/hle/opga/sound_pop.cpp`, runtime tier on `80231520`,
  `OPGA_HLE_SOUND_POP`): a drained deferred pop clears the deferred group's FX base; the vanilla end of a Versus
  battle defers three pops and drains them in one call.
- **Report**: new sections "Mod RAM" (with the thunks), "Options", "Scripts" and "Sounds".
- **Checks.** New ctest programs `opga_mod_ram_tests`, `opga_thunk_tests`, `opga_script_host_tests`,
  `opga_mod_options_tests`, `opga_script_api_tests`, `opga_text_service_tests`, `opga_sound_service_tests`;
  `node tools/mods-check.mjs` adds the script, options, menu, battle, pause-item and sound cases and the game cases
  `modram`, `modram-autosave`, `modram-thunks`, `scripts-title`, `scripts-api`, `scripts-menu`, `battle` (the Versus
  route on a fresh card with quick-start off), `pause-item`, `sound-menu`, `sound-battle`; `tools/cli-check.mjs` a
  failing-script case. Test switches: `OPGA_TEST_MODRAM`, `OPGA_TEST_THUNKS`, `OPGA_TEST_BATTLE_PROBE`,
  `OPGA_TEST_TEXT_DUMP`, `OPGA_TRACE_AI`, `OPGA_TRACE_SOUND_GROUPS`, `OPGA_SCRIPTS_DEBUG`.
- Checked per step (ledger P134, P145, P137-P143): step 1 ctest 306, mods-check 29/29, check-sites 286/286; step 2
  ctest 307, `dotnet test` 847, mods-check 30/30; step 4 ctest 309, mods-check 41/41, cli-check 9/9; step 6 mods-check
  32/32; step 5 ctest 310, check-sites 288/288, mods-check 44/44; step 7 mods-check 46/46; step 8 check-sites 296/296,
  mods-check 48/48; step 9 ctest 311, mods-check 50/50; step 10 ctest 312 (plus the 14 aurora `NOT_BUILT`),
  check-sites 297/297, m1-gate FINISHED, mods-check all 53/53, credits 25/25, cli-check 9/9, controls 3837/3885 (the
  48 stale prompt lines of the baseline), m3 / m10 FINISHED.

### Mod system, phase 4: saves and ids (2027-01-01, branch `feature/mod-system`)

Plan and as-built notes per step: `docs/mod-system-phase4.md`; design `docs/mod-system-design.md` (17.8 lists where
the build differs). Commits `0354c9f` (plan), `a2a34ef` (`tables.toml` as translator input, check-tables),
`70e1763` (table relocation), `7cbac3f` + `510145a` (registries and the id map), `e03fd3a` + `4bf0ebe` (widened
bounds and quirk flags), `d3a60b9` + `04ea610` (the extended record and the mod save store), `449f512` (sanitising,
load repair, gci-check), `0a8bd31` (table patches on registry ids), `0673fa2` merged in `04182fc` (direct test
entry), `71b7448` (per-run temp folders for the unit tests), then the step 8 docs commit. Nothing new is playable yet:
added entries stay hidden until phases 5-9. What exists now:

- **The relocation map** `projects/opga/tables.toml` (format 1) is a translator input (`recomp.yml` `runtime.tables`):
  80 tables (67 relocated to copies in mod RAM at `0x81800000` +0xF27A0, 13 in place), 65 bounds, 140 quirks, 118
  unmapped, 17 limits, 5 record fields. `node tools/check-tables.mjs` checks every row against `main.dol` (425/425,
  0 unlisted constants). The translator rewrites 267 site instructions, 50 bound words and 119 quirks (208
  instructions) where it collects the lifted code, so inlined copies are rewritten too; `--no-tables` is byte-identical
  to the tree without the map. `tools/build.ps1 -TableGuard` builds the developer guard variant (`build/guard`).
- **Registries** (`runtime/src/mods/registry.cpp`): character 24, stage 42, support 54, special game 8, belonging 124,
  enemy group 99. Mods add hidden characters, stages and supports (`content/<kind>s/<name>/<kind>.toml`) and edit
  flags (`edit = "vanilla:<code>"`); extended ids (characters 0x20-0x3F then 0x60-0x7F, stages and supports 0x40-0x7F)
  are kept installation-wide in `USA/ModSaves/ids.toml` and never reused.
- **The extended record** (`runtime/src/mods/extended_record.cpp`, 38 runtime-tier sites, check-sites 297 -> 335):
  record accessors route extended ids to blocks in mod RAM, only while a registry has an added entry.
- **The mod save store** (`runtime/src/mods/save_store.cpp`): `USA/ModSaves/Card A/<gci stem>/` (`store.toml`,
  `ids.toml`, one `<mod>.toml` per mod), committed after a successful slot-A write; `opga.save` for scripts.
- **Sanitising and load repair** (`runtime/src/mods/sanitiser.cpp`): the card copy gets vanilla values in the five id
  fields, the real values go to the store and come back on load; a foreign value is repaired. `node tools/gci-check.mjs`
  checks a GCI against the vanilla rules (17 checks).
- **Table patches** name registry entries (`"<mod>:<name>"` keys and values; `schemas/ids.toml` is gone) and music
  cues in `bgm` cells.
- **Checks.** New ctest programs `opga_tables_relocation_tests`, `opga_registry_tests`, `opga_extended_record_tests`,
  `opga_sanitiser_tests` (ctest 316 passed plus the 14 aurora `NOT_BUILT`); `dotnet test` 921; `tools/mods-check.mjs`
  adds the registry, `gci-check` and `tables-registry` headless cases, the game cases `fresh-save` (the golden fresh
  save `ed95981b...`), `table-relocated`, `table-relocated-battle`, `registry-probe`, `quirk-edit`, `quirk-chart`,
  `hidden-select`, `record-store`, `record-fail`, `record-crew`, `card-dropin`, `table-registry`, and the `guard` mode.
  Game cases enter the tested scene directly (`OPGA_TEST_ENTER`, `OPGA_TEST_FORCE`, `docs/test-entry.md`). From step 5
  on, each step ran the fast tier; the full tier ran once at step 8 (ledger P154): `dotnet test` 921/921, check-tables
  425/425 + region, check-sites 335/335, m1 / m3 / m10 gates FINISHED, build, ctest 316/330 (the 14 aurora `NOT_BUILT`),
  `mods-check all` 73/73 (17.6 min), `mods-check guard` 4/4, credits 25/25, cli-check 9/9, controls 3837/3885 (the 48
  prompt lines of the baseline); the dev memory card unchanged.

### Mod system, phase 5: stages (2027-01-01, branch `feature/mod-system`)

Plan and as-built notes per step: `docs/mod-system-phase5.md`; design `docs/mod-system-design.md` (17.9 lists where
the build differs). Commits `4da1284` (plan), `2a12d07` (the phase-tier rule), `e49c437` merged in `c863eb8` with the
test fixes `7c18f44` / `01a02ae` (the extended stage plays as its base), `59b2d15` (reskin content), `3d7723f` +
`ae7d271` (slot providers 0-5), `d34df71` + `c89ba5b` (slot providers 6-17), `bb693d3` (gimmick callbacks),
`0a037ad` + `a5e53ff` (`tools/objreg.mjs`, new gimmick types), `b88c97d` + `7519a37` (`tools/hsdc.mjs`, a generated
collision), `2da9a34` (`stage_select` entry, `select.stages`), `c1f578d` (runtime stage select pages), `43e2631` +
`4704211` (pools and Training), then the step 11 docs commit. What exists now:

- **Mod stages** (`content/stages/<name>/stage.toml`, `mods/stage_content.cpp`): a stage needs a `base` (ids 0-0x21) and
  may set `visible`, `name`, `help`, `icon`, `name_picture`, `music`, `files.main` / `sound` / `preview` (a pack, or a
  copy of a pack with entry edits) and `[stage.spawn_points]`. Its files are served as `stage/x<id>_0.pac`,
  `stage/x<id>_9.pac` and `buff/stage/x<id>.pac` of the composed `oga2.apf`; the report has a "Stages" section.
- **The base's behaviour for the new id**: 40 quirk rows for the stage modules' own id tests (check-tables 466/466; the
  `face_hit` flag, the relocated `stage.side_cases` table), and the base-keyed providers `stage.light_color` /
  `stage.damage_ignore`.
- **Stage hook slots** (`mods/stage_slots.cpp`): providers `stage.<slot>` for all 18 slots keyed by stage string id,
  written as thunks into the relocated `stage.hooks` record (no codegen); scripts bind slots 0-5 and 9-17, slot 8 is
  `stage.collision_update` (the part's per-frame update). `vanilla()` runs outside a script's time budget.
- **Gimmicks** (`mods/stage_gimmicks.cpp`): `gimmicks.toml` types with `gimmick.init` / `exit` / `update` / `draw`
  providers, registered after the stage's Load; new object types take ids 0xF80-0xFFF.
- **Tools** `tools/hsdc.mjs` (collision: 47 files byte for byte, OBJ export and build), `tools/objreg.mjs` (setup files:
  128 files byte for byte, TOML form) and `tools/fsm.mjs` (the `oga2.apf` read side); R4b and R4d settled.
- **Stage select**: `select.stages` hides and moves vanilla cells; visible mod stages are on runtime pages (L / R, an
  indicator, icons and names through runtime-owned texture indexes); `stage.random_pool` draws them for RANDOM /
  VARIOUS; `stage.round_drawn`; `training.stage` moves Training to a mod stage.
- **Checks.** New ctest programs `opga_stage_tests`, `opga_stage_slots_tests`, `opga_stage_gimmicks_tests`,
  `opga_stage_pages_tests`, `opga_stage_pool_tests`; headless cases `stages`, `hsdc`, `objreg`, `stage-pages`; 20 game
  cases (`stage-base` ... `stage-pool-identity`) and `guard-stage`; test entries `versus:stage=<mod>:<name>`,
  `stage_select`, `training` and the probes `OPGA_TEST_STAGE_PROBE`, `OPGA_TEST_FIGHTER_PROBE`,
  `OPGA_TEST_GIMMICK_PROBE` (`docs/test-entry.md`). Each step ran the fast tier; the **phase tier** ran once at step 11
  (ledger P170; user rule 2027-01-01: no whole-suite run per phase): see `docs/mod-system-phase5.md` step 11.

### Mod system, phase 6: characters (2027-01-01, branch `feature/mod-system`)

Plan and as-built notes per step: `docs/mod-system-phase6.md`; design `docs/mod-system-design.md` (17.10 lists where
the build differs, 18.1 what phase 6 left). Commits `2d9a8b4` (plan), `20e143e` + `14ec85c` (the extended fighter
plays as its base), `a4fa8ae` + `34cf0c6` (canonical code and file roles), `9638f4d` + `fd26f88` (the costume
registry), `755cb27` + `e67f3a0` (costume rows and files in battle), `9f85d4d` (the costume picker), `b3eac9e`
(`select.characters`), `73106b2` (character select pages; merged with P198 `aab204a` and P219 `deac1ff` in
`303995b`), `0318851` + `d7c8930` (the Command Chart), `a910ec4` + `759ac32` (voice sets), `b86827f` (AI providers),
`439eea2` (special slots and switches), `28c4468` + `34c6de9` (`tools/chara-status.mjs`), the fixes P190 `f97bb33`,
P192 `2614b38`, P194 `7d7d4d7`, P196 `5651124`, then the step 13 docs commit. What exists now:

- **Mod fighters** (`content/characters/<name>/character.toml`, `mods/chara_content.cpp`): an optional `base` (else the
  template `vanilla:luf` and the roles a / b / c plus a costume), `name`, `visible`, `supports`, `[stats]`,
  `[unlock] default`, `[files]` `a`-`d` and `stage_flag`, `[files.menu]` portraits, versus picture, chart, Secret
  Attack model, face and name. Files are served under the canonical code `x<id>`, every role the fighter does not set
  as an alias of the base's file; 16 quirk rows (`pack_b_per_costume`, `gum_gum_storm`) and three Secret Attack tables
  keep the base's behaviour for the new id (check-tables 482/482). The stage 0x12 flag and the Secret Attack scene
  match the code against names: the code rows hold the base's code for those bodies (P190, P192); `stage_flag` puts a
  fighter's own poster there (P194).
- **Costumes** (`content/costumes/*.toml`, `mods/costumes.cpp`, `costume_battle.cpp`, `costume_picker.cpp`): for any
  fighter, with `[model]` rows, costume files under the model number, `costume.*` points and `opga.costume`; the
  character select lists every costume in a scrolling window of five (labels from `label_picture`, P198), Y's random
  pick and the Tournament roll draw them; owned bits past the slots are store fields (the GCI stays golden).
- **Character select**: `select.characters` hides and moves vanilla fighters; visible mod fighters are on runtime
  pages (Z, an indicator, faces and name plates through runtime indexes of group 5, the costume pack in group 0x48 + i;
  the portrait follows the picked costume, P219). `mods/texman_runtime` is the one runtime-tier `TexMan::Get` handler
  for the stage pages, the chart, the picker and the character pages.
- **Battle behaviour**: voice sets (`[voices]`, `fighter.voice`, the sound-id offset compensated per caller), AI
  providers (`ai.tick`, `ai.select_mode`, `ai.choose_command`, `ai.choose_target`), the Command Chart's names from
  `lang/`, special-slot thunks (`fighter.special.*`) and the base-keyed switches (`character.support_class`,
  `character.flag_set`, `character.entrant_masks`); scripts can return records.
- **Tools**: `tools/chara-status.mjs` (`_status.bin` <-> `status.toml`, the 79 vanilla files byte for byte).
- **Checks.** New ctest programs `opga_chara_tests`, `opga_costume_tests`, `opga_chara_pages_tests`,
  `opga_command_chart_tests`, `opga_voice_tests`, `opga_chara_special_tests`; headless cases `characters`, `costumes`,
  `chara-pages`, `voices`, `chara-status-tool`; 32 game cases (`chara-base` ... `stage-select-decide`) and
  `guard-chara`; test entries `p1=<mod>:<name>`, `p1costume=<costume id>`, the force `esoteric:p1@frames=N` and the
  probe `OPGA_TEST_CHARA_PROBE` (`docs/test-entry.md`). Each step ran the fast tier; the **phase tier** ran once at
  step 13 (ledger P185): see `docs/mod-system-phase6.md` step 13.
- **Left for later phases** (design 18.1): the Tournament entrant faces (P220) and code-formed Tournament / Arena /
  Treasure paths (P193) with phase 8, the party select (P221) with phase 7, the support name index overlap (P223) with
  phase 9 step 16; the AI profile data, the MusyX bank writer and the moveset compilers are not built.

### Mod system, phase 9: status effects and items (2027-01-01 / 02, branch `feature/mod-system`)

Plan and as-built notes per step: `docs/mod-system-phase9.md`; design `docs/mod-system-design.md` (17.11 lists where
the build differs and what phase 9 supersedes in 17.7, 17.8 and 17.10; 18.1 what it left). Merges on
`feature/mod-system`: `a380c4a` (plan), `7e33f21` (step 3, `tools/spd.mjs`), `378dda5` (step 2, registries),
`8cd1871` (step 1, test switches and probes; P224 `8c2667f`), `1ec4731` (steps 4, 5 and 14: side blocks and the HUD
layer), `30a93a1` (step 7, status points), `7998a87` (steps 6 and 8: appended and based items, the remap quirk),
`b59d634` (step 9, extended supports), `1977f72` (P229), `9bcfcda` (steps 10, 11, P225), `d663cfb` (step 12 with
P211), `2d3a11f` (P227), `8f5e8b1` (P230, P231), `ba80d65` (step 15 with P242), `475b1a7` (step 13 with P212),
`5ac7a42` (step 16 with P223), then the step 17 docs commit. What exists now:

- **Registries and content**: `status` (extended 0x20-0xFF, each with its own hit type), `item_effect` (0x10-0x3F),
  `item` and `hazard` (0x1300-0x1FFF) with `content/statuses|item_effects|items|hazards/*.toml`; side blocks in mod
  RAM for the fixed slots (`mods/status_side*`, `mods/item_effects*`), `acts_as` and mirror bits; appended type
  records and hit rows behind the relocated copies (`mods/item_types*`), their models in the stage packs.
- **Based items**: the translator's `remap` quirk (key `object_type`, 71 rewritten rows and 18 kept census lines) sends
  an added type down its base's case of every type test (`mods/object_remap`).
- **Supports**: `content/supports/<name>/support.toml` with the mod's `.spd` (`tools/spd.mjs`), type 0x203F + (id -
  0x40), the `support_actor` bit table for the eight R10e trees, runtime lists on the All Support list and the chart
  icon (`mods/support_content`, `mods/support_pages*`).
- **Hook points**: `status.*` (queries, actions, filters, veto, events, tick provider, speed, input, contact,
  environment, cleanse), `item_effect.*`, `item.*` (callbacks, events, touch, use, pick-up, release, damage, break, AI,
  appear lists, drop level, spawning, contents), `opga.status` and `opga.item`; the look (`status.tint`,
  `status.look`) and the runtime HUD icon layer (`status.icon`, `item_effect.icon`; RQ11: the game draws none).
- **Checks.** New ctest programs `opga_status_tests`, `opga_item_effect_tests`, `opga_support_tests`,
  `opga_status_behaviour_tests`, `opga_status_look_tests`, `opga_status_hud_tests`, `opga_support_pages_tests`;
  headless cases `registries-status`, `spd-tool`, `hud-icons`, `support-pages`, `status-look-report`; the `force-*`,
  `status-*`, `effect-*`, `item-*`, `support-*` and `chart-support-icon` game cases and `guard-items`; the probes
  `OPGA_TEST_STATUS_PROBE`, `OPGA_TEST_ITEM_PROBE`, `OPGA_TEST_HUD_PROBE` (`docs/test-entry.md`). Each step ran the
  fast tier; the **phase tier** ran once at step 17 (ledger P216): see `docs/mod-system-phase9.md` step 17.
- **Left** (design 17.11 item 21, 18.1): Luau bindings of the tint, look and icon points, mod particle files, more than
  7 item models per stage pack, appear entry 2 and the other phase 7 / 8 rows; the verified fixes P232, P233, P239 and
  P246 wait on branch `mod-p9-fixes`.

Next: phases 6 and 9 are built; phases 7 and 8 stay deferred (the user's decision of 2027-01-01).

## Current blocker

None that stops the run.

## Next steps

1. The runtime's published FST adds a `/sys` directory (boot.bin, bi2.bin, apploader.img, main.dol, fst.bin) that the
   real disc's FST does not have; the game runs with it, but the guest FST should match the disc.
2. Settle the 21 ambiguous SDK names (`map_report.json` `sdkAmbiguousNames`) in `projects/opga/sdk_names.tsv`.
3. Reset: `OSResetSystem` (801FB0E0) is now replaced and exits the process; on a GameCube (0,0,0) / (1,0,0) restart the
   game. Restart the guest instead (callers 802599A0, 800053E0, 8000312C).
4. Confirm the map's SDK span ends (801F5438, 80231254, 802B8434, 802BBB9C) and `memcpy` in Ghidra project `opga`.
5. Confirm the MEM1 arena lo in OPGA's OSInit (`guest_region.h`).

## Temporary debug edits

None.

<!-- metrics:begin (tools/status.mjs) -->
```json
{
  "measured": "2026-12-22T20:17:34.340Z",
  "mapStarts": 10963,
  "mapNamed": 691,
  "mapSdkNamed": 505,
  "rebindMappedDistinct": 250,
  "rebindUnbound": 0,
  "rebindTodoDistinct": 0,
  "translatedFunctions": 11061,
  "translateOk": true,
  "compileErrors": 0,
  "compileLastLine": "[2/3] Linking CXX executable opga-recomp.exe",
  "executables": [
    "opga-recomp.exe"
  ],
  "runMilestones": [
    "M2 guest code ran OSInit",
    "M2 reached main",
    "M3 first GX draw",
    "M3 first GXCopyDisp (not yet a presented frame)",
    "M4 disc file read"
  ],
  "runFatal": null
}
```
<!-- metrics:end -->
