# Compiling

Only Windows supports compiling the full emulator. However, the core and VCR tests can be (experimentally) compiled on other platforms.

## Windows dependencies

Install Visual Studio 2026 with:

- MSVC
- Windows SDK
- LLVM tools
- CMake
- Ninja
- vcpkg

Most of these are included by default on the **Desktop Development with C++** workload.

### Qt frontend

Install Qt via the official installer. When prompted, select the **MSVC** libraries and the following modules:

- Qt Canvas Painter
- Qt Task Tree

Add `C:\Qt\[version]\msvc2022_64` to your `CMAKE_PREFIX_PATH` (it's a semicolon-separated list). Adjust accordingly if your Qt installation is at a different path.

If you want to save space, you can skip installing Qt Creator, CMake, and Ninja; the only thing needed from the Qt install is the prebuilt libraries.

## Linux dependencies

There are two ways you can provide dependencies for Linux: from your system, or from vcpkg.

### System packages

For distros where dependencies are reasonably up-to-date (e.g. latest Ubuntu, latest Fedora, Arch). On Arch, these are the necessary packages:

```sh
# core dependencies
sudo pacman -S --needed base-devel cmake ninja clang pkgconf catch2 libdeflate lz4 lua
yay -S --needed libsafec asmjit-git

# Qt frontend
sudo pacman -S --needed qt6-base qt6-declarative qt6-tools qt6-canvaspainter
```

Find equivalent packages for your distro as needed.

With the dynarec enabled (x86_64 only), CMake also needs the AsmJit development package (`libasmjit-dev` on Ubuntu or `asmjit-devel` on Fedora). For a local AsmJit installation, add its prefix to `CMAKE_PREFIX_PATH`.

### vcpkg + manual Qt install

For distros tracking LTS releases (e.g. Debian stable, Linux Mint). You will still need some newer tooling and libraries, some from external repositories:

```sh
packages=(
    # Build tools (project + vcpkg ports)
    build-essential ninja-build pkg-config
    autoconf autoconf-archive automake libtool nasm
    python3 python3-pip python3-venv
    # Newer CMake (from https://apt.kitware.com)
    cmake
    # Newer Clang (from https://apt.llvm.org)
    clang-22 lld-22 clang-tidy-22
    # Newer GCC/libstdc++ (from ppa:ubuntu-toolchain-r/test)
    gcc-16 libstdc++-16-dev
)
sudo apt-get install "${packages[@]}"
```

The presets expect `clang`/`clang++` to be at their default paths, which is not true for the Ubuntu packages listed above. You can get around this by manually specifying `CMAKE_C_COMPILER`/`CMAKE_CXX_COMPILER`:

```
cmake --preset vcpkg-linux -DCMAKE_C_COMPILER=clang-22 -DCMAKE_CXX_COMPILER=clang++-22
```

Install Qt via the official installer. When prompted, add the following modules:

- Qt Canvas Painter
- Qt Task Tree

Add `/opt/Qt/[version]/gcc_64` to your `CMAKE_PREFIX_PATH` (it's a colon-separated list). Adjust accordingly if your Qt installation is at a different path.

Install vcpkg to a folder of your choice. Ensure the vcpkg binary is available on your `PATH`.

### Cross-compiling from Linux to Windows via MinGW

It is possible to cross-compile the Windows frontend from Linux. On Arch, these are the necessary packages:

```sh
# only for cross-compiling to Windows via MinGW
sudo pacman -S mingw-w64-gcc vcpkg
source /etc/profile.d/vcpkg.sh
```

Note that this is not entirely supported.

## CMake Presets and Options

Compiling is as easy as using one of the provided configure presets. All platforms generally use `clang` as the compiler and `Ninja` as the generator. All presets have release-build counterparts bearing a `-release` suffix (`vcpkg-win64-x64-release`, `sys-linux-release`, etc.).

| Preset            | Platform                                                                                                  |
| :---------------- | :-------------------------------------------------------------------------------------------------------- |
| `vcpkg-win64-x64` | **64-bit target** on **64-bit Windows** host, dependencies via `vcpkg`                                    |
| `vcpkg-win64-x86` | **32-bit target** on **64-bit Windows** host, dependencies via `vcpkg`                                    |
| `sys-linux`       | compile for **Linux** host, dependencies via system                                                       |
| `vcpkg-linux`     | compile for **Linux** host, dependencies via `vcpkg`                                                      |
| `mingw-linux-x64` | **64-bit** MinGW cross-compile from **Linux** to **Windows**, dependencies via system or optional `vcpkg` |
| `mingw-linux-x86` | **32-bit** MinGW cross-compile from **Linux** to **Windows**, dependencies via system or optional `vcpkg` |

The two available GUI frontends are:

- Win32 (option `MUPEN64RR_BUILD_WIN32`): enabled by default on Windows, disabled elsewhere
- Qt (_**experimental**_, option `MUPEN64RR_BUILD_QT6`): enabled by default on Linux, disabled elsewhere

Additional options are described at the top of the root `CMakeLists.txt` file; see there or use `ccmake` for more information.

### Command line

This should be familiar to CMake users. _(Windows)_ Ensure this is run in a Visual Studio developer console.

```sh
# building
cmake --preset "<preset-name>"
cmake --build build
# testing
ctest --test-dir build
```

### Visual Studio Code + CMake Tools

- Configure presets should be made available via CMake Tools, see above.
- _(Windows)_ Add `"cmake.useVsDeveloperEnvironment": "always"` in your workspace settings to ensure CMake Tools sets up a Visual Studio environment.

### CLion

- Make sure to set the CMake profile to use the desired preset (`vcpkg-win64-x86` or `vcpkg-win64-x64`), enabling it if needed.
- If you aren't presented with a CMake profile selection dialog on startup, you can change the active profile by going to `File -> Settings -> Build, Execution, Deployment -> CMake`.

### Zed

- All tasks required for development are available in the task panel.
- Visual Studio 2026 must be installed on the `C:` drive.

## MinGW cross-compilation

Compile and build using the provided `mingw-linux-*` presets. MinGW runtime DLLs (`libgcc_s_seh-1.dll`, `libstdc++-6.dll`, `libwinpthread-1.dll`) will be automatically copied to the output directory at build time.

Use `mingw-linux-x64-release-with-symbols` or `mingw-linux-x86-release-with-symbols` for an optimized build with DWARF debug information.

# Dependencies

## Major dependencies

If you need to include a large cross-platform library, it should be found via `find_package`.

- Add it to `vcpkg.json`; be sure to specify platform restrictions if they are necessary.
- Restrict versions to those available in the **latest Ubuntu** and **latest Fedora**.
  - These are updated every 6 months; it should be a decent baseline for not requiring bundled packages.

> **Note:** This excludes Qt; Qt should be provided by a Qt installation.

Ensure that dependencies specific to a frontend and/or certain plugins are wrapped inside an `if()` block.

```cmake
# example: GLEW and SDL3 are specifically for the windows
if (MUPEN64RR_BUILD_WIN32)
  find_package(glew CONFIG REQUIRED)
  find_package(SDL3 CONFIG REQUIRED)
endif()
```

## Vendored dependencies

Smaller libraries may be directly vendored in the `vendor/` subdirectory. Make sure to setup an alias target for each library.

```cmake
add_subdirectory(argh)
add_library(vendor::argh ALIAS argh)
```

# Branching and Pull Requests

### For contributors

- **Target branch:** All pull requests should target `main`.
- **Branching:** Always branch from an up-to-date `origin/main` to avoid accidentally including commits from other branches:
  ```bash
  git fetch origin
  git checkout -b <type>/<short-description> origin/main
  ```
  Recommended branch prefixes include `feat/`, `fix/`, `docs/`, `refactor/`, `chore/`, etc.
- **Keeping your branch updated:** Rebase onto `origin/main` rather than creating merge commits:
  ```bash
  git fetch origin
  git rebase origin/main
  ```
- **Checking your work:** Before opening a PR, verify that only your intended commits and changes are present:
  ```bash
  git log origin/main..HEAD
  git diff origin/main...HEAD
  ```
- **AI-assisted contributions:** Follow the guidelines in `AGENTS.md` (attribution Git trailers, code reuse, clean comments).

### Pull Request Guidelines

- **Title:** Adhere to Conventional Commits (e.g. `feat(VCR): ...` or `fix(Views.Win32): ...`), matching what will become the squash merge commit.
- **Description:** Provide a clear overview:
  - **Summary & Context:** What problem does this PR address and why?
  - **Changes:** Bullet points of modified components or key logic.
  - **Testing:** Describe how the changes were verified (Linux/Windows build, core tests, Lua test scripts).
- **Checks:** Ensure CI passes (formatting, copyright headers, and tests).

### For maintainers

Release branches are named `release/<version>` and created from `main`.

All development happens on `main`. We cherry-pick from `main` into release branches as needed and are free to rewrite history in release branches if necessary.

# Copyright Header

Every non-library file must contain a copyright header with this content:

```
Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)

SPDX-License-Identifier: GPL-2.0-or-later
```

The header is the same everywhere; only the comment syntax changes per file type. Project-specific credits to
original authors belong in the `NOTICE` file, not in per-file headers.

# Commit Style

Commits to the `main` branch must adhere to [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/#specification).

Only squash merge commits to `main` are allowed.

Example commits:

```
fix(VCR): fix crash when playing a movie while holding B
```

```
feat(ConfigDialog): add plugin config API
```

# Code Style

Code formatting must abide by the [.clang-format](https://github.com/mupen64/mupen64-rr-lua/blob/master/.clang-format) file provided in the repository root.

Failure to comply will fail the check-format workflow.

Naming must abide by the [.clang-tidy](https://github.com/mupen64/mupen64-rr-lua/blob/master/.clang-tidy) file provided in the repository root, except for the `Views.Qt6` module, where they should follow Qt conventions.

CMake targets must remain valid C identifiers.

# Merge/Release Checklist

Before merging a pull request into main or pushing out a release, verify that:

1. The code is formatted according to the `.clang-format` file
2. The core tests (`src/Core.Tests`) pass
3. The automatic Lua tests (`src/Lua/tests.lua`) pass
4. The manual Lua tests (`src/Lua/manual/*.lua`) pass
5. The docs (`docs/win`) have been kept up-to-date
6. There are no regressions in plugin compatibility (test Jabo's plugins)
7. New stuff is documented in `CHANGELOG.md` (non-user-facing stuff doesnt have to go in there)

# Shipping releases

_Nightly releases_

No work is necessary to ship a nightly release.

It's automated in the [repack](https://github.com/mupen64/repack) repository.

_Stable releases_

To create a stable release:

1. Ensure there's a release branch for the version you're releasing
2. Ensure the version numbers have been bumped in the code
3. On the repo page, navigate to the `Actions` tab and run the pinned `Stable Release` workflow, targeting the release branch
4. Navigate to the release page, find the draft release, double-check that the changelog looks good, and publish it
5. In the [repack](https://github.com/mupen64/repack) repository, run the `Sync` workflow.

# Reading and using Crashlogs

If you have a `mupen.dmp`, open it in WinDbg and run `!analyze-v`.

If you only have the stacktrace from `mupen.log`:

1. Identify the faulting address
2. Open x32dbg
3. Open the "Go to" dialog by pressing Ctrl + G
4. Navigate to `0x00400000` + `[Your Address]`

# First-party Plugins and Plugin Compatibility

The "TAS [Video|Audio|Input|RSP]" and "No [Video|Audio|Input|RSP]" plugins are our statically-linked first-party plugins that aim to be lightweight and fast.

Mupen64 remains compatible with Zilmar-spec plugin (e.g. Jabo's plugins, GLideN64), however, these are only supported via a shim on the Win32 frontend. The upcoming Qt frontend will likely not support Zilmar-spec plugins, as the additional development effort to support it seems too great to be helpful.
