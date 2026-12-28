#!/usr/bin/env bash
# Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
#
# SPDX-License-Identifier: GPL-2.0-or-later

set -euo pipefail

if [[ ! -f build/out/mupen64.exe ]]; then
    printf 'Build mupen64.exe with the mingw-linux-x64-release-with-symbols preset first.\n' >&2
    exit 1
fi

for tool in wine perf samply x86_64-w64-mingw32-objcopy; do
    if ! command -v "$tool" >/dev/null; then
        printf 'The sampler task requires %s on PATH.\n' "$tool" >&2
        exit 1
    fi
done

profile_dir=$(mktemp -d "$PWD/build/mupen-profile.XXXXXX")
profile_exe="./${profile_dir##*/}.exe"
cd build/out

x86_64-w64-mingw32-objcopy -I pei-x86-64 --file-alignment=4096 mupen64.exe "$profile_exe"

printf 'Close Mupen64 to finish recording and open Firefox Profiler.\n'
perf record --user-callchains --call-graph dwarf,16384 -e cpu-clock:u -F 199 \
    --mmap-pages 64 --no-buildid-cache -o "$profile_dir/perf.data" \
    -- bash -c 'exec env WINEDEBUG=-all MUPEN64_PERF_MAP=1 MUPEN64_PERF_MAP_PID=$$ wine "$@"' _ "$profile_exe" "$@"

printf 'Profile files are in %s\n' "$profile_dir"
samply import --profile-name Mupen64 -o "$profile_dir/profile.json.gz" "$profile_dir/perf.data"
