#!/usr/bin/env bash
# Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
#
# SPDX-License-Identifier: GPL-2.0-or-later

set -euo pipefail

rom_path=tools/roms/nemu64_test.z64

if [[ -x build/test/out/Core.Tests ]]; then
    export MUPEN64RR_NEMU64_TEST_ROM="${MUPEN64RR_NEMU64_TEST_ROM:-$PWD/$rom_path}"
    exec ctest --test-dir build --output-on-failure
elif [[ -f build/test/out/Core.Tests.exe ]]; then
    export MUPEN64RR_NEMU64_TEST_ROM="${MUPEN64RR_NEMU64_TEST_ROM:-$rom_path}"
    exec env WINEDEBUG=-all WINEPATH=build/out wine build/test/out/Core.Tests.exe "$@"
else
    printf 'Core.Tests not found in build/test/out/. Build first.\n' >&2
    exit 1
fi
