# Third-Party Notices

One Piece: Grand Recompilation (based on WiiCompiled) is licensed under the GNU General Public License v3.0
(see [`LICENSE`](LICENSE)). It incorporates, links against, or redistributes the third-party
components listed below. Each remains under its own license and copyright.

Nothing listed here is Nintendo intellectual property. This project ships no game code, assets,
or data of any kind - see the [README](README.md).

---

## Bundled in this repository

### aurora - MIT

Copyright (c) 2022 Luke Street.
Source: <https://github.com/encounter/aurora> - vendored in `third_party/aurora/`, license text at
`third_party/aurora/LICENSE`.

Aurora itself vendors:

- **magic_enum** 0.7.2 - MIT, Copyright (c) 2019-2021 Daniil Goncharov.
  `third_party/aurora/include/magic_enum.hpp`.
  Source: <https://github.com/Neargye/magic_enum>
- **libogc-derived SRAM structures** - zlib-style license, Copyright (c) Michael Wiedenbauer
  (shagkur) and Dave Murphy (WinterMute). `third_party/aurora/lib/card/SRAM.hpp`.
  Source: <https://github.com/devkitPro/libogc>

### Menu pointer arrow

`runtime/assets/pointer/opga-cursor.png` (48 x 48), the arrow of the menu pointer (`runtime/src/mouse_pointer.cpp`),
was drawn for this feature by [Melad1590](https://github.com/Melad1590) and given to the project in
[issue 4](https://github.com/Onepiecefreak-s-Recompilations/opga-recomp/issues/4). It is copied beside the executable
(`pointer/`).

### Dolphin Emulator data files - GPL-2.0-or-later

Copyright (c) 2003+ Dolphin Emulator Project.
Source: <https://github.com/dolphin-emu/dolphin> - license at
<https://github.com/dolphin-emu/dolphin/blob/master/COPYING>

One data file from Dolphin's `Data/Sys` tree is redistributed here under GPL-2.0-or-later:

| File | Upstream path | Notes |
| --- | --- | --- |
| `runtime/assets/dsp/dsp_coef.bin` | `Data/Sys/GC/dsp_coef.bin` | Free DSP polyphase-resampling coefficient ROM written by the Dolphin team. 4096 bytes, SHA-256 `D7741279C2E8EC5C5FB318F8FBDD6DE6BF583520D288E836A5383233A4238179`. The runtime verifies this hash at build time. |

It contains no Nintendo executable code or game assets.

Dolphin was also used extensively as a behavioural reference during development of this project's
hardware high-level implementations; the GameCube AX microcode HLE (`runtime/src/hle/audio/ax_gc.cpp`) follows
Dolphin's `AXUCode`.

### toml11 4.4.0 - MIT

Copyright (c) 2017 Toru Niina.
The runtime configuration reader and scalar string writer use the single-header distribution,
vendored in `runtime/third_party/toml11`.
Source: <https://github.com/ToruNiina/toml11/tree/v4.4.0>. Full license text:
`runtime/third_party/toml11/LICENSE`.

### Luau 0.751 - MIT (Lua 5.1 parts: MIT)

Copyright (c) 2019-2026 Roblox Corporation; Copyright (c) 1994-2019 Lua.org, PUC-Rio.
The script language of user mods (`runtime/src/mods/script_host.cpp`). Its Common, Ast, Bytecode, Compiler and VM
sources are vendored unchanged in `runtime/third_party/luau` from tag `0.751`, commit
`658989e5a686c2983fc47bbf28c20a4733aef232` (`runtime/third_party/luau/UPSTREAM.txt`).
Source: <https://github.com/luau-lang/luau/tree/0.751>. Full license texts:
`runtime/third_party/luau/LICENSE.txt` and `runtime/third_party/luau/lua_LICENSE.txt`.

### YamlDotNet - MIT

Copyright (c) Antoine Aubry and contributors.
Referenced by `translator/src/Translator.Core`. Source: <https://github.com/aaubry/YamlDotNet>

### libco - ISC (valgrind.h: BSD-style)

Copyright byuu and the higan team.
Non-Windows builds use libco's symmetric stackful coroutines in place of Win32 Fibers for guest
OSThread scheduling (`runtime/src/fiber_manager.cpp`). Vendored in full (all non-Windows
CPU-architecture backends - amd64, x86, arm, aarch64, ppc, ppc64v2, plus the portable sjlj
fallback - though this project's x86_64-only target only ever compiles amd64.c) in
`runtime/third_party/libco` from commit `e18e09d634d612a01781168ad4d76be10a7e3bad`.
Source: <https://github.com/higan-emu/libco>. Full license text:
`runtime/third_party/libco/LICENSE`.

---

## Fetched at build time and redistributed in release builds

These are pinned in `third_party/aurora/extern/CMakeLists.txt`, `third_party/aurora/CMakeLists.txt` and
`third_party/aurora/cmake/AuroraDawnProvider.cmake`. They are not stored in this repository; the build
downloads them - each fetch is pinned to an exact version with a checked SHA-256 - and links or
redistributes the resulting binaries.

| Component | Version | License | Upstream |
| --- | --- | --- | --- |
| Dawn (WebGPU) | `v20260603.191052` prebuilt | BSD-3-Clause | <https://dawn.googlesource.com/dawn> |
| Tint (part of Dawn) | with Dawn | BSD-3-Clause | <https://dawn.googlesource.com/dawn> |
| DirectXShaderCompiler (`dxcompiler.dll`) | with Dawn | NCSA / University of Illinois Open Source | <https://github.com/microsoft/DirectXShaderCompiler> |
| SDL | 3.4.4 | zlib | <https://github.com/libsdl-org/SDL> |
| libusb (linked into SDL on Windows) | 1.0.30 | LGPL-2.1-or-later | <https://github.com/libusb/libusb> |
| Abseil | LTS 20240722.0 | Apache-2.0 | <https://github.com/abseil/abseil-cpp> |
| Dear ImGui | 1.91.9b-docking | MIT | <https://github.com/ocornut/imgui> |
| {fmt} | 11.1.4 | MIT | <https://github.com/fmtlib/fmt> |
| xxHash | 0.8.4 | BSD-2-Clause | <https://github.com/Cyan4973/xxHash> |
| zlib | 1.3.2 | zlib | <https://github.com/madler/zlib> |
| libpng | 1.6.58 | PNG Reference Library License v2 | <https://github.com/pnggroup/libpng> |
| FreeType | 2.14.3 | **FreeType License (FTL)** - see below | <https://freetype.org/> |
| Zstandard | 1.5.7 | **BSD-3-Clause** - see below | <https://github.com/facebook/zstd> |
| SQLite | 3.51.3 amalgamation | Public domain | <https://sqlite.org/> |
| Tracy Profiler | pinned commit | BSD-3-Clause | <https://github.com/wolfpld/tracy> |
| C++/WinRT | - | MIT (Microsoft) | <https://github.com/microsoft/cppwinrt> |
| nod (disc image reading, ported to C# in `launcher/OpgaRecomp.Setup.Common/Disc`) | v2.0.0-alpha.10 | MIT OR Apache-2.0 | <https://github.com/encounter/nod> |

### Bundled in the setup installers (`launcher/`)

The setup payload ships a portable build toolchain so a player's machine can compile the game. Pinned in
`launcher/Prepare-PortableTools.ps1` (Windows), `launcher/prepare-portable-tools.sh` (Linux) and the
`launcher/macos/` packaging scripts; each download is checked against a SHA-256.

| Component | License | Upstream |
| --- | --- | --- |
| LLVM-MinGW (Clang/LLD, mingw-w64 runtime) | Apache-2.0 WITH LLVM-exception; mingw-w64 under ZPL / public domain / MIT-style | <https://github.com/mstorsjo/llvm-mingw> |
| LLVM / Clang / LLD 22.1.8 (Linux AppImages; built by this project from `llvmorg-22.1.8` with one back end, `.github/workflows/toolchain.yml`) | Apache-2.0 WITH LLVM-exception | <https://github.com/llvm/llvm-project> |
| CMake | BSD-3-Clause | <https://cmake.org/> |
| Ninja | Apache-2.0 | <https://github.com/ninja-build/ninja> |
| .NET runtime (compiled into the Native AOT setup host and translator) | MIT | <https://github.com/dotnet/runtime> |
| Tomlyn | BSD-2-Clause | <https://github.com/xoofx/Tomlyn> |
| Microsoft Visual C++ runtime (Windows, app-local) | Microsoft redistributable terms | <https://visualstudio.microsoft.com/license-terms/> |

The setup itself is based on the WiiCompiled `Launcher/` (GPL-3.0); the license texts above are copied into
`licenses\` of every installation.

### Dual-licensed components - elections made by this project

- **FreeType** is offered under the FreeType License (FTL) or GPL-2.0. **This project elects the
  FreeType License.** The FTL requires the following credit, which is given here and reproduced in
  distributed builds:

  > Portions of this software are copyright © 2026 The FreeType Project (www.freetype.org).
  > All rights reserved.

- **Zstandard** is offered under BSD-3-Clause or GPL-2.0. **This project elects BSD-3-Clause.**
  Copyright (c) Meta Platforms, Inc. and affiliates.

## Development-only dependencies

Not redistributed in any release artifact.

| Component | License |
| --- | --- |
| xUnit.net 2.4.2, xunit.runner.visualstudio 2.4.5 | Apache-2.0 |
| Microsoft.NET.Test.Sdk 17.6.0 | MIT |
| coverlet.collector 6.0.0 | MIT |
| .NET 11 SDK | MIT |
| System.Drawing.Common 9.0.0 (draws the button icons, `tools/button-icons`) | MIT |
| Roboto Bold (`tools/button-icons/Roboto-Bold.ttf`; its letters are in the pictures of `button_icons/icons.png`) | Apache-2.0 |

---

## Reference material

Not code, but the documentation this project depends on:

- [WiiBrew](https://wiibrew.org/wiki/) - Wii hardware and IOS documentation.
- [Dolphin Emulator](https://github.com/dolphin-emu/dolphin) - behavioural reference for Wii hardware, IOS and
  the RVL SDK signature database used to name SDK functions in `main.dol`.

---

If you believe a component is missing or misattributed here, please open an issue.
