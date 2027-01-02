#!/usr/bin/env bash
# Copyright (c) 2027, Mupen64 Organization (https://github.com/mupen64)
#
# SPDX-License-Identifier: GPL-2.0-or-later

set -euo pipefail

if [[ ! -f build/out/mupen64.exe ]]; then
    printf 'Build mupen64.exe with a mingw-linux-*-release-with-symbols preset first.\n' >&2
    exit 1
fi

case $(LC_ALL=C file -b build/out/mupen64.exe) in
    'PE32+ executable'*x86-64*)
        objcopy=x86_64-w64-mingw32-objcopy
        pe_format=pei-x86-64
        call_graph=dwarf,16384
        ;;
    'PE32 executable'*Intel*386*)
        objcopy=i686-w64-mingw32-objcopy
        pe_format=pei-i386
        # perf can't unwind 32-bit code running under WoW64 with DWARF, only with frame pointers.
        call_graph=fp
        ;;
    *)
        printf 'The sampler task only supports x86 and x64 builds of mupen64.exe.\n' >&2
        exit 1
        ;;
esac

for tool in wine perf samply "$objcopy"; do
    if ! command -v "$tool" >/dev/null; then
        printf 'The sampler task requires %s on PATH.\n' "$tool" >&2
        exit 1
    fi
done

profile_dir=$(mktemp -d "$PWD/build/mupen-profile.XXXXXX")
profile_exe="./${profile_dir##*/}.exe"
cd build/out

"$objcopy" -I "$pe_format" --file-alignment=4096 mupen64.exe "$profile_exe"

printf 'Close Mupen64 to finish recording and open Firefox Profiler.\n'
perf record --user-callchains --call-graph "$call_graph" -e cpu-clock:u -F 199 \
    --mmap-pages 64 --no-buildid-cache -o "$profile_dir/perf.data" \
    -- bash -c 'exec env WINEDEBUG=-all MUPEN64_PERF_MAP=1 MUPEN64_PERF_MAP_PID=$$ wine "$@"' _ "$profile_exe" "$@"

printf 'Profile files are in %s\n' "$profile_dir"
samply import --profile-name Mupen64 -o "$profile_dir/profile.json.gz" "$profile_dir/perf.data"
