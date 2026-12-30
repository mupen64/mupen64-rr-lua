#!/usr/bin/env bash
# Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Runs the core tests. Every nemu64 configuration (core and accuracy settings) gets its own process, and they all run in
# parallel with the remaining tests. With arguments, runs a single process and passes them on to it.

set -euo pipefail

rom_path=tools/roms/nemu64_test.z64
log_dir=build/test/logs

if [[ -x build/test/out/Core.Tests ]]; then
    tests=(build/test/out/Core.Tests)
elif [[ -f build/test/out/Core.Tests.exe ]]; then
    tests=(wine build/test/out/Core.Tests.exe)
    export WINEDEBUG=-all WINEPATH=build/out
    # Crashes shouldn't open a debugger window.
    export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:+$WINEDLLOVERRIDES;}winedbg.exe="
else
    printf 'Core.Tests not found in build/test/out/. Build first.\n' >&2
    exit 1
fi
export MUPEN64RR_NEMU64_TEST_ROM="${MUPEN64RR_NEMU64_TEST_ROM:-$rom_path}"

if (($#)); then
    exec "${tests[@]}" "$@"
fi

mapfile -t nemu64_tests < <("${tests[@]}" '[nemu64-test]' --list-tests --verbosity quiet | tr -d '\r' | sed '/^$/d')
if ((${#nemu64_tests[@]} == 0)); then
    printf 'Failed to list the nemu64 tests.\n' >&2
    exit 1
fi

rm -rf "$log_dir"
mkdir -p "$log_dir"

pids=()
logs=()
names=()
trap 'kill "${pids[@]}" 2>/dev/null || true' EXIT

# Usage: start <name> <test filter>
start() {
    local log
    log="$log_dir/$(tr -cs '[:alnum:]\n' '_' <<<"$1").txt"
    "${tests[@]}" "$2" >"$log" 2> >(tee -a "$log.err" | grep --line-buffered '^\[nemu64-test\]' >&2) &
    pids+=($!)
    logs+=("$log")
    names+=("$1")
}

start 'other tests' '~[nemu64-test]'
for name in "${nemu64_tests[@]}"; do start "$name" "$name"; done

failed=()
for i in "${!pids[@]}"; do
    wait "${pids[$i]}" || failed+=("$i")
done
trap - EXIT

printf '\n'
cat "${logs[0]}"
for i in "${failed[@]}"; do
    printf 'FAILED: %s (see %s)\n' "${names[$i]}" "${logs[$i]}"
done
((${#failed[@]} == 0))
