#
#  Copyright (c) 2026, Mupen64 Organization (https://github.com/mupen64)
#
#  SPDX-License-Identifier: GPL-2.0-or-later
#

"""
Runs the core tests. Every configuration (core and accuracy settings) of the nemu64 and Accu64 suites gets its own
process, and they all run in parallel with the remaining tests. With arguments, runs a single process and passes them on
to it.
"""

import os
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = Path("build/test/out")
LOG_DIR = Path("build/test/logs")

USE_COLOR = "NO_COLOR" not in os.environ and sys.stdout.isatty()
BOLD, DIM, RED, GREEN, YELLOW = "1", "2", "31", "32", "33"


@dataclass
class Suite:
    title: str
    tag: str
    rom_env: str
    rom_path: str
    # Matches the summary that the tests print for each run.
    summary: re.Pattern
    columns: list[str]


SUITES = [
    Suite(
        title="nemu64-test",
        tag="nemu64-test",
        rom_env="MUPEN64RR_NEMU64_TEST_ROM",
        rom_path="tools/roms/nemu64_test.z64",
        summary=re.compile(
            r"(?P<core>.+), (?P<settings>.+) settings \((?P<speed>.+)\) finished with "
            r"(?P<total>\d+) tests and (?P<failed>\d+) failures"
        ),
        columns=["Core", "Settings", "Speed", "Passed", "Failed", "Pass rate"],
    ),
    Suite(
        title="Accu64",
        tag="accu64",
        rom_env="MUPEN64RR_ACCU64_TEST_ROM",
        rom_path="tools/roms/accu64.z64",
        summary=re.compile(
            r"(?P<core>.+), (?P<settings>.+) settings finished with "
            r"(?P<passed>\d+) passed, (?P<failed>\d+) failed and (?P<skipped>\d+) skipped tests"
        ),
        columns=["Core", "Settings", "Passed", "Failed", "Skipped", "Pass rate"],
    ),
]


@dataclass
class Run:
    name: str
    test_filter: str
    suite: Suite | None = None
    process: subprocess.Popen | None = None
    reader: threading.Thread | None = None
    messages: list[str] = field(default_factory=list)
    finished: bool = False

    @property
    def log(self) -> Path:
        return LOG_DIR / (re.sub(r"[^0-9A-Za-z]+", "_", self.name).strip("_") + ".txt")

    @property
    def failed(self) -> bool:
        return self.process is None or self.process.returncode != 0

    def start(self, command: list[str]):
        with open(self.log, "wb") as log:
            self.process = subprocess.Popen([*command, self.test_filter], stdout=log, stderr=subprocess.PIPE)
        self.reader = threading.Thread(target=self.read_messages, daemon=True)
        self.reader.start()

    def read_messages(self):
        prefix = f"[{self.suite.tag}] " if self.suite else None
        with open(f"{self.log}.err", "wb") as log:
            for line in self.process.stderr:
                log.write(line)
                text = line.decode(errors="replace").strip()
                if prefix and text.startswith(prefix):
                    self.messages.append(text.removeprefix(prefix))


def paint(text: str, *codes: str) -> str:
    return f"\033[{';'.join(codes)}m{text}\033[0m" if USE_COLOR and codes else text


def find_tests() -> list[str]:
    "Returns the command that runs the tests, and sets up the environment for it."
    exe = OUT_DIR / "Core.Tests.exe"
    if (OUT_DIR / "Core.Tests").is_file():
        return [str(OUT_DIR / "Core.Tests")]
    if not exe.is_file():
        sys.exit(f"Core.Tests not found in {OUT_DIR}. Build first.")
    if os.name == "nt":
        return [str(exe)]

    os.environ["WINEDEBUG"] = "-all"
    os.environ["WINEPATH"] = "build/out"
    # Crashes shouldn't open a debugger window.
    overrides = os.environ.get("WINEDLLOVERRIDES")
    os.environ["WINEDLLOVERRIDES"] = f"{overrides};winedbg.exe=" if overrides else "winedbg.exe="
    return ["wine", str(exe)]


def list_tests(command: list[str], suite: Suite) -> list[str]:
    result = subprocess.run(
        [*command, f"[{suite.tag}]", "--list-tests", "--order", "decl", "--verbosity", "quiet"],
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
    )
    names = [line.strip() for line in result.stdout.decode(errors="replace").splitlines() if line.strip()]
    if not names:
        sys.exit(f"Failed to list the {suite.title} tests.")
    return names


def run_all(runs: list[Run], command: list[str]):
    "Starts as many runs at once as there are CPUs, waits for all of them to finish, and shows the progress."
    limit = os.cpu_count() or 1
    waiting = list(runs)
    start = time.monotonic()
    done = 0
    status = None
    while done < len(runs):
        while waiting and len(runs) - len(waiting) - done < limit:
            waiting.pop(0).start(command)
        for run in runs:
            if run.finished or run.process is None or run.process.poll() is None:
                continue
            run.reader.join()
            run.finished = True
            done += 1
            if USE_COLOR:
                print("\r\033[K", end="")
                status = None
            print(f"[{done}/{len(runs)}] {run.name} {paint(f'({time.monotonic() - start:.0f}s)', DIM)}", flush=True)
        new_status = f"{len(runs) - done} left after {time.monotonic() - start:.0f}s"
        if USE_COLOR and new_status != status:
            status = new_status
            print(f"\r\033[K{paint(status, DIM)}", end="", flush=True)
        time.sleep(0.1)
    if USE_COLOR:
        print("\r\033[K", end="", flush=True)


def print_table(title: str, columns: list[str], rows: list[list[tuple[str, ...]]]):
    "Prints a table. Every cell consists of its text, followed by its colors."
    widths = [max(len(cell[0]) for cell in column) for column in zip([(name,) for name in columns], *rows)]
    text_columns = {"Core", "Settings", "Speed"}

    def border(left: str, middle: str, right: str) -> str:
        return paint(left + middle.join("─" * (width + 2) for width in widths) + right, DIM)

    def line(cells: list[tuple[str, ...]]) -> str:
        separator = paint("│", DIM)
        padded = []
        for name, width, (text, *codes) in zip(columns, widths, cells):
            text = text.ljust(width) if name in text_columns else text.rjust(width)
            padded.append(f" {paint(text, *codes)} ")
        return separator + separator.join(padded) + separator

    print(f"\n{paint(title, BOLD)}")
    print(border("┌", "┬", "┐"))
    print(line([(name, BOLD) for name in columns]))
    print(border("├", "┼", "┤"))
    for row in rows:
        print(line(row))
    print(border("└", "┴", "┘"))


def result_row(suite: Suite, match: re.Match) -> list[tuple[str, ...]]:
    values = match.groupdict()
    failed = int(values["failed"])
    passed = int(values["passed"]) if "passed" in values else int(values["total"]) - failed
    rate = 100 * passed / max(passed + failed, 1)
    cells = {
        "Core": (values["core"],),
        "Settings": (values["settings"],),
        "Speed": (values.get("speed", ""),),
        "Passed": (str(passed), GREEN),
        "Failed": (str(failed), RED if failed else GREEN),
        "Skipped": (values.get("skipped", ""), DIM),
        "Pass rate": (f"{rate:.1f}%", GREEN if not failed else YELLOW),
    }
    return [cells[column] for column in suite.columns]


def print_results(runs: list[Run]) -> bool:
    "Prints the results of all runs. Returns whether everything passed."
    for run in runs:
        if run.suite is None:
            print()
            sys.stdout.flush()
            sys.stdout.buffer.write(run.log.read_bytes().replace(b"\r\n", b"\n"))
            sys.stdout.flush()

    incomplete = []
    for suite in SUITES:
        rows = []
        for run in (run for run in runs if run.suite is suite):
            matches = [match for match in map(suite.summary.fullmatch, run.messages) if match]
            rows += [result_row(suite, match) for match in matches]
            started = sum(message.startswith("Running ") for message in run.messages)
            if not matches or len(matches) < started:
                incomplete.append(run)
        if rows:
            print_table(suite.title, suite.columns, rows)

    print()
    for run in incomplete:
        print(f"{paint('Did not run to the end:', BOLD, RED)} {run.name} (see {run.log})")
    for run in runs:
        if run.suite is None and run.failed:
            print(f"{paint('Failed:', BOLD, RED)} {run.name} (see {run.log})")
    print(f"Logs: {LOG_DIR}")
    return not any(run.failed for run in runs)


def exit_on_signals():
    # SIGHUP gets sent when the terminal is closed, and doesn't exist on Windows.
    names = ["SIGINT", "SIGTERM", "SIGHUP"]
    signals = [getattr(signal, name) for name in names if hasattr(signal, name)]

    def handler(number, _):
        # Further signals would interrupt the cleanup and leave some of the tests running.
        for other in signals:
            signal.signal(other, signal.SIG_IGN)
        sys.exit(128 + number)

    for number in signals:
        signal.signal(number, handler)


def main() -> int:
    os.chdir(ROOT)
    command = find_tests()
    for suite in SUITES:
        if not os.environ.get(suite.rom_env):
            os.environ[suite.rom_env] = suite.rom_path

    if len(sys.argv) > 1:
        return subprocess.call([*command, *sys.argv[1:]])

    runs = [Run("other tests", "".join(f"~[{suite.tag}]" for suite in SUITES))]
    for suite in SUITES:
        runs += [Run(name, name, suite) for name in list_tests(command, suite)]

    shutil.rmtree(LOG_DIR, ignore_errors=True)
    LOG_DIR.mkdir(parents=True)

    exit_on_signals()
    try:
        run_all(runs, command)
    finally:
        for run in runs:
            if run.process and run.process.poll() is None:
                run.process.terminate()
    return 0 if print_results(runs) else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
