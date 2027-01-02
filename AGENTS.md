# AGENTS.md

mupen64-rr-lua: an N64 emulator (Nintendo 64) focused on TAS tooling, in C++ with an embedded Lua engine.
Full contribution rules live in `CONTRIBUTING.md`; this file is a quick brief for coding agents.

## Build

Prefer to use the commands from the zed tasks at `.zed/tasks.json`.

If the user already has a CMake configuration loaded and hasn't specified otherwise, don't reconfigure, just build.

- CMake + Ninja + clang. Use a configure preset from `CMakePresets.json`, then build:
  - Linux (core + Qt frontend): `cmake --preset sys-linux && cmake --build build`
  - Windows (core + Win32 frontend): `vcpkg-win64-x64` (run from a Visual Studio developer console). Use the mingw preset(s) on Linux.
  - Release variants: append `-release` to the preset name.
- The emulator distributed to end users is the Windows build (core + Win32 frontend). The Qt frontend should compile on all platforms but lacks packaging infrastructure, so it cannot be tested by end users yet.
- GUI frontends are gated by options: `MUPEN64RR_BUILD_WIN32` (default on Windows) and `MUPEN64RR_BUILD_QT6` (default on Linux). Other options are documented at the top of the root `CMakeLists.txt`.

## Test

- `ctest --test-dir build` runs the core tests (`src/Core.Tests`).
- Automatic Lua tests: `src/Lua/tests.lua`. Manual Lua tests: `src/Lua/manual/*.lua`.
- Before merging, see the merge/release checklist in `CONTRIBUTING.md` (format, core tests, Lua tests, docs).

## Layout

- `src/Core`, `src/Common`: emulator core and shared code.
- `src/Views.*`, `src/Common.Views`: GUI frontends (Win32, Qt6).
- `src/Lua`: embedded Lua engine and its tests. `src/Plugins.*`: plugins (audio/video/RSP/input).
- `vendor/`: small vendored libraries, each exposed as a `vendor::<name>` CMake alias target.
- Larger dependencies go through `find_package`: `vcpkg.json` on Windows, system packages on Linux. Frontend-specific deps must stay inside `if()` blocks.

## Making core changes

- Sync matters: existing movies have to keep playing back. We only care about it for Super Mario 64 and most of its decomp romhacks.
  - Before changing anything that can affect timing, interrupt order or memory contents, check whether these games can observe it. Use the [SM64 decomp](https://github.com/n64decomp/sm64) and [HackerSM64](https://github.com/HackerN64/HackerSM64), which many decomp hacks are based on.
  - If a fix risks desyncs, don't make it. Leave a `// COMPAT:` comment detailing the inaccuracy and the risk instead.
  - If a risky-looking fix turns out to be safe, make it and add a `// NOTE:` comment explaining why. If there was a `// COMPAT:` comment, replace it.
- Compare with [mupen64plus-core](https://github.com/mupen64plus/mupen64plus-core) when fixing inaccuracies. When a comment refers to its code, add `(cf. <url>)`, with the URL pointing to the relevant lines at a specific commit hash.
- Run the core tests, including the nemu64 and Accu64 suites, before and after a change (`python3 .zed/run-tests.py`).
  - Both suites have to run to the end on all cores (cached interpreter, pure interpreter, and the dynarec, which only exists on x64). Not all of their tests have to pass, but there should be no new failures.
  - By default, they only run with all core and sync settings (ultra fast forward, WiiVC, accurate C.EQ.S, accurate RDP completion, float crashes) off and with all of them on. Use `--full` to run them with every combination of settings, which is very resource-intensive, or pass the name of a test to run a single combination.
  - `MUPEN64RR_NEMU64_TEST_TIMEOUT_SECONDS` and `MUPEN64RR_ACCU64_TEST_TIMEOUT_SECONDS` set the timeout of each run. Use a short one to find hangs (e.g. 10 for nemu64; Accu64 takes about a minute), and raise it if needed.
- Make one commit per batch of related changes, with a lowercase Conventional Commits title, authored by the user. Don't push unless asked.

## Making changes that affect Lua

- When a change affects behavior exposed to Lua, update the affected bindings in `src/Views.Win32/lua` and `src/Views.Qt6/Lua` where supported. Check exported functions, callbacks, and enum or constant names and values.
- Keep the API declarations and enum definitions in `src/Lua/api.lua` in sync with the bindings. Update any affected Lua tests, examples, and user documentation.

## Conventions

- In C/C++ code, include the headers you use where possible. CI is built without precompiled headers to check this.
- Formatting is enforced by CI (`.github/workflows/check-format.yml`) against the root `.clang-format`; naming follows `.clang-tidy`. Note that Qt modules have their own `.clang-tidy`.
- Copyright header on every non-library file (`SPDX-License-Identifier: GPL-2.0-or-later`); enforced by CI, see `tools/check_headers.py`. See `CONTRIBUTING.md` for the exact text. Credits belong in `NOTICE`, not in file headers.
- Commits to `main` follow Conventional Commits. Use the affected project layer as the scope (`feat(Views.Win32): ...`). See the Commit Style section of `CONTRIBUTING.md`. Only squash merges land on `main`.
- PRs target `main`.
