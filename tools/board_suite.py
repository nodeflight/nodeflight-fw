#!/usr/bin/env python3
# NodeFlight - platform for embedded control systems
# Copyright (C) Max Sikström
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

"""Runs the tests of builddef/board_tests.pbb on all boards at once, and puts the
former firmware of each board back.

    python3 -I tools/board_suite.py [--boards <file>] [--only <board>]... [--trial]
    python3 -I tools/board_suite.py [--boards <file>] --restore <board>

`--boards`, or NODEFLIGHT_BOARDS, names a TOML file of the user, outside of the
repository. It has a table for each board, with the name as in the list:

    [nucleo-f746zg]
    probe = "<serial number of the debugger>"
    nfcp = "/dev/serial/by-id/<port of NFCP>"
    log = "/dev/serial/by-id/<port of the log>"
    debug = "/dev/serial/by-id/<serial port of the debugger>"
    speed = 950           # clock of the debugger in kHz, optional
    write_card = true     # lets tests write to the SD card, optional

No other board is touched. The steps for each one:

1. Lock, by the serial number of the debugger.
2. Save: the whole flash is read twice. The board has to answer over NFCP with the
   chip ID that the debugger reads, else nothing is written.
3. For each image: write it, and run its programs as tools/board_run.py does.
4. Write the saved flash back, read it again and compare, and wait for the former
   firmware to answer.

After a failed write or a failed comparison, nothing more is written to the
board. The saved flash stays in $XDG_STATE_HOME/nodeflight/boards/<serial
number>/, by default below ~/.local/state, with the file `not-restored`. The next
run refuses this board, until `--restore` has written the flash back.

An interrupt ends the running program, and each board is restored before the
script ends. Writes are never interrupted. Exits with 0 when each program has
passed and each board is restored.
"""

from __future__ import annotations

import argparse
import contextlib
import datetime
import fcntl
import json
import multiprocessing
import os
import shutil
import signal
import subprocess
import sys
import termios
import time
import tomllib
import traceback
from dataclasses import dataclass, field

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
sys.path.insert(0, os.path.join(TOOLS, "board"))
import board_flash  # noqa: E402
import board_run  # noqa: E402
import device  # noqa: E402
import nfcp_check  # noqa: E402
import testlimit  # noqa: E402
from flash_openocd import FlashError  # noqa: E402

LIST = "out/board-tests.json"
GET_CHIP_ID = 4
# Time limit of a program in s
PROGRAM_TIME = 900
# Time in s until a board answers after a write or a program
ANSWER_TIME = 30
# A port can stay for a moment after the reset, and answer before the one of the new firmware is there
SETTLE_TIME = 2
SAVES_KEPT = 3


class SuiteError(Exception):
    """A failure, in the format of the error line."""


class WriteError(SuiteError):
    """A write or its comparison failed: nothing more may be written to this board."""


@dataclass(frozen=True)
class Board:
    """A table of the file of the user."""
    name: str
    probe: str
    nfcp: str
    log: str | None = None
    debug: str | None = None
    speed: int = 0
    write_card: bool = False


@dataclass(frozen=True)
class Test:
    """An entry of LIST."""
    name: str
    board: str
    image: str
    target: str
    writes_card: bool


@dataclass(frozen=True)
class Identity:
    """What a board answers over NFCP."""
    chip_id: bytes
    commit: str
    build_id: bytes


@dataclass
class Summary:
    board: str
    passed: list[str] = field(default_factory=list)
    failed: list[str] = field(default_factory=list)
    not_run: list[str] = field(default_factory=list)
    # "unchanged" before the first write
    flash: str = "unchanged"
    errors: list[str] = field(default_factory=list)
    seconds: float = 0

    def good(self) -> bool:
        return not (self.failed or self.not_run or self.errors)


def read_boards(path: str) -> dict[str, Board]:
    """Reads the file of the user. Each debugger and each NFCP port belongs to one board."""
    try:
        with open(path, "rb") as file:
            tables = tomllib.load(file)
    except (OSError, tomllib.TOMLDecodeError) as error:
        raise SuiteError(f"[config error]: Cannot read {path}: {error}") from None
    types = {"probe": str, "nfcp": str, "log": str, "debug": str, "speed": int, "write_card": bool}
    boards = {}
    for name, table in tables.items():
        if not isinstance(table, dict):
            raise SuiteError(f"[config error]: Expected table, found {name}")
        for key, value in table.items():
            if type(value) is not types.get(key):
                raise SuiteError(f"[config error]: Invalid setting {key} of {name}")
        for key in ("probe", "nfcp"):
            if not table.get(key):
                raise SuiteError(f"[config error]: Missing {key} of {name}")
        if not table["probe"].isalnum():
            raise SuiteError(f"[config error]: Invalid probe of {name}")
        boards[name] = Board(name, **table)
    for key in ("probe", "nfcp"):
        values = [getattr(board, key).lstrip("0").upper() for board in boards.values()]
        if len(set(values)) != len(values):
            raise SuiteError(f"[config error]: Same {key} for two boards")
    return boards


def identify(port: str) -> Identity:
    link = nfcp_check.Link(port)
    try:
        identity = nfcp_check.session_identity(link.open_session())
        _, rsp = link.call(nfcp_check.STATE, GET_CHIP_ID)
        return Identity(bytes(rsp), device.commit_text(identity), identity["build_id"])
    finally:
        link.close()


def wait_answer(port: str, accept) -> bool:
    """Returns whether the board answers with an accepted identity within ANSWER_TIME."""
    end = time.monotonic() + ANSWER_TIME
    while True:
        try:
            if accept(identify(port)):
                return True
        except (OSError, termios.error, nfcp_check.CheckError):
            pass
        if time.monotonic() > end:
            return False
        time.sleep(0.5)


def state_directory() -> str:
    base = os.environ.get("XDG_STATE_HOME") or os.path.expanduser("~/.local/state")
    return os.path.join(base, "nodeflight", "boards")


def write_synced(path: str, data: bytes) -> None:
    """Writes a file that a loss of power does not take back."""
    with open(path, "wb") as file:
        file.write(data)
        file.flush()
        os.fsync(file.fileno())
    directory = os.open(os.path.dirname(path), os.O_RDONLY)
    try:
        os.fsync(directory)
    finally:
        os.close(directory)


def read_file(path: str) -> bytes:
    with open(path, "rb") as file:
        return file.read()


class Flash:
    """The flash of one board: the chip behind its debugger, and what was saved of it."""

    def __init__(self, board: Board, target: str):
        self.board = board
        self.chip = board_flash.open_chip(target, board.probe, board.speed)
        # A J-Link has leading zeros in its USB serial number, which its tools leave out
        self.directory = os.path.join(state_directory(), board.probe.lstrip("0").upper())
        self.note = os.path.join(self.directory, "not-restored")
        # Name of the saved flash in the directory
        self.saved = ""

    @contextlib.contextmanager
    def lock(self):
        os.makedirs(self.directory, mode=0o700, exist_ok=True)
        with open(os.path.join(self.directory, "lock"), "w", encoding="ascii") as file:
            try:
                fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                raise SuiteError("[board error]: Board in use by other run") from None
            yield

    def path(self, name: str) -> str:
        return os.path.join(self.directory, self.saved, name)

    def read(self, suffix: str) -> dict[str, bytes]:
        """Reads the flash, the chip ID and the settings of the chip, {name: content}."""
        regions = {"flash": self.chip.flash, "chip_id": self.chip.chip_id, **self.chip.settings}
        self.chip.read({self.path(name + suffix): region for name, region in regions.items()})
        found = {name: read_file(self.path(name + suffix)) for name in regions}
        for name, (_, size) in regions.items():
            if len(found[name]) != size:
                raise FlashError(f"[read error]: Incomplete {name}")
        return found

    def save(self) -> None:
        """Saves the flash. Nothing is written to the board."""
        if os.path.exists(self.note):
            raise SuiteError(f"[board error]: Not restored after earlier run, needs --restore {self.board.name}")
        try:
            identity = identify(self.board.nfcp)
        except nfcp_check.CheckError as error:
            # Firmware with an earlier NFCP has another CRC or a shorter identity
            raise SuiteError(f"[board error]: No valid NFCP answer, update firmware of board first: {error}") from None
        self.saved = datetime.datetime.now().strftime("%Y-%m-%d-%H%M%S-%f")
        os.makedirs(self.path(""), mode=0o700)
        try:
            first = self.read(".bin")
            second = self.read(".second")
            if first != second:
                raise SuiteError("[read error]: Two reads of flash differ")
            if identity.chip_id != first["chip_id"]:
                raise SuiteError("[board error]: Debugger and NFCP port of different boards, chip IDs "
                                 f"{first['chip_id'].hex()} and {identity.chip_id.hex() or 'empty'}")
        except BaseException:
            shutil.rmtree(self.path(""))
            raise
        for name in second:
            os.remove(self.path(name + ".second"))
        write_synced(self.path("flash.bin"), first["flash"])
        former = {"chip_id": identity.chip_id.hex(), "commit": identity.commit, "build_id": identity.build_id.hex()}
        write_synced(self.path("identity.json"), json.dumps(former).encode())
        self.prune()

    def prune(self) -> None:
        saves = sorted(entry.name for entry in os.scandir(self.directory) if entry.is_dir())
        for name in saves[:-SAVES_KEPT]:
            shutil.rmtree(os.path.join(self.directory, name))

    def write(self, path: str) -> None:
        """Writes an image. From here on the board counts as not restored."""
        if not os.path.exists(self.note):
            write_synced(self.note, self.saved.encode())
        try:
            self.chip.write(path)
        except FlashError as error:
            raise WriteError(str(error)) from None

    def restore(self) -> None:
        """Writes the saved flash back, and compares the whole flash and the settings of the chip."""
        image = self.path("flash.hex")
        board_flash.write_hex(image, read_file(self.path("flash.bin")), self.chip.flash[0])
        self.write(image)
        os.remove(image)
        try:
            found = self.read(".after")
        except FlashError as error:
            raise WriteError(str(error)) from None
        for name, content in found.items():
            if content != read_file(self.path(name + ".bin")):
                raise WriteError(f"[flash error]: Other {name} after restore")
            os.remove(self.path(name + ".after"))
        former = json.loads(read_file(self.path("identity.json")))
        former = Identity(bytes.fromhex(former["chip_id"]), former["commit"], bytes.fromhex(former["build_id"]))
        time.sleep(SETTLE_TIME)
        if not wait_answer(self.board.nfcp, lambda identity: identity == former):
            raise WriteError("[board error]: No answer of former firmware after restore")
        os.remove(self.note)

    def resume(self) -> None:
        """Takes the saved flash of a run that did not restore the board."""
        if not os.path.exists(self.note):
            raise SuiteError("[board error]: Nothing to restore")
        self.saved = read_file(self.note).decode()
        # The debugger can be on another board since then
        if self.read(".now")["chip_id"] != read_file(self.path("chip_id.bin")):
            raise SuiteError("[board error]: Saved flash of other chip")
        for name in ("flash", "chip_id", *self.chip.settings):
            os.remove(self.path(name + ".now"))


class Run:
    """The run on one board, in a process of its own: testlimit takes the signals of its process."""

    def __init__(self, board: Board, tests: list[Test], commit: str, say):
        self.board, self.tests, self.commit, self.say = board, tests, commit, say
        self.summary = Summary(board.name)
        self.interrupted = False

    @contextlib.contextmanager
    def lock(self, flash: Flash):
        with flash.lock():
            try:
                yield
            finally:
                if os.path.exists(flash.note):
                    self.summary.flash = "NOT RESTORED"

    def stopped(self) -> bool:
        """The signals stay blocked, so a write is never interrupted and an early one is found here."""
        self.interrupted = self.interrupted or bool(signal.sigpending() & set(testlimit.ENDS))
        return self.interrupted

    def run_all(self) -> None:
        tests = [test for test in self.tests if self.board.write_card or not test.writes_card]
        self.summary.not_run += [f"{test.name}: No permission to write to card" for test in self.tests
                                 if test not in tests]
        if not tests:
            return
        reason = "Board not tested"
        try:
            for port in (self.board.nfcp, self.board.log, self.board.debug):
                if port is not None and not os.path.exists(port):
                    raise SuiteError(f"[board error]: Missing port {port}")
            flash = Flash(self.board, tests[0].target)
            with self.lock(flash):
                flash.save()
                self.say(f"saved, {flash.path('')}")
                try:
                    reason = self.run_images(flash, tests)
                except WriteError:
                    raise
                except Exception:  # pylint: disable=broad-except
                    # Of this script: the board is restored all the same
                    self.summary.errors.append(f"[script error]: {traceback.format_exc()}")
                if os.path.exists(flash.note):
                    self.restore(flash)
        finally:
            done = {*self.summary.passed, *self.summary.failed}
            self.summary.not_run += [f"{test.name}: {reason}" for test in tests if test.name not in done]

    def restore(self, flash: Flash) -> None:
        self.say("restore")
        flash.restore()
        self.summary.flash = "restored"

    def run_images(self, flash: Flash, tests: list[Test]) -> str:
        """Returns why it ended before the last program, if it did."""
        for image in dict.fromkeys(test.image for test in tests):
            if self.stopped():
                return "Interrupted"
            self.say(f"write {image}")
            flash.write(os.path.join(ROOT, "out", "driver-tests", image, "flash.hex"))
            time.sleep(SETTLE_TIME)
            for test in (test for test in tests if test.image == image):
                if self.stopped():
                    return "Interrupted"
                if not wait_answer(self.board.nfcp, lambda identity: identity.commit == self.commit):
                    return "No answer of test firmware"
                self.run_test(test)
        return "Interrupted" if self.interrupted else ""

    def run_test(self, test: Test) -> None:
        settings = board_run.board_settings(self.board.name, self.commit, self.board.nfcp, self.board.log,
                                            self.board.debug)
        try:
            result = board_run.run_program(ROOT, board_run.program_file(ROOT, test.name), PROGRAM_TIME, settings)
        except testlimit.Interrupted:
            self.interrupted = True
            return
        self.say(f"{'FAIL' if result.status else 'PASS'}  {test.name}  ({result.seconds:.1f}s)")
        (self.summary.failed if result.status else self.summary.passed).append(test.name)


def restore_only(run: Run) -> None:
    flash = Flash(run.board, run.tests[0].target)
    with run.lock(flash):
        flash.resume()
        run.restore(flash)


def work(board: Board, tests: list[Test], commit: str, action, result) -> None:
    """The process for one board. Sends its Summary through the connection `result`."""
    start = time.monotonic()
    terminal = os.fdopen(os.dup(1), "w", encoding="utf-8")

    def say(text: str) -> None:
        print(f"{board.name}: {text}", file=terminal, flush=True)

    os.makedirs(state_directory(), mode=0o700, exist_ok=True)
    log = os.path.join(state_directory(), f"{board.name}.log")
    with open(log, "wb") as file:
        os.dup2(file.fileno(), 1)
        os.dup2(file.fileno(), 2)
    run = Run(board, tests, commit, say)
    try:
        action(run)
    except (SuiteError, FlashError, OSError, termios.error, nfcp_check.CheckError) as error:
        run.summary.errors.append(str(error))
    except Exception:  # pylint: disable=broad-except
        run.summary.errors.append(f"[script error]: {traceback.format_exc()}")
    if run.summary.errors:
        run.summary.errors.append(f"Log of the debugger: {log}")
    run.summary.seconds = time.monotonic() - start
    terminal.close()
    result.send(run.summary)


def run_boards(boards: list[Board], tests: list[Test], commit: str, action) -> list[Summary]:
    """Runs the boards side by side, each in its process, which ends only when its board is restored."""
    context = multiprocessing.get_context("fork")
    waited = {*testlimit.ENDS, signal.SIGCHLD}
    # Also for the processes, and for the debugger tools that they start
    signal.pthread_sigmask(signal.SIG_BLOCK, waited)
    started = []
    for board in boards:
        receiver, sender = context.Pipe(duplex=False)
        own = [test for test in tests if test.board == board.name]
        process = context.Process(target=work, args=(board, own, commit, action, sender))
        process.start()
        sender.close()
        started.append((board, process, receiver))
    # The results are small enough to stay in the pipe until the process has ended
    while any(process.is_alive() for _, process, _ in started):
        received = signal.sigtimedwait(waited, 1)
        if received is not None and received.si_signo in testlimit.ENDS:
            print("Interrupted, boards are restored first", flush=True)
            for _, process, _ in started:
                if process.is_alive():
                    os.kill(process.pid, signal.SIGTERM)
    summaries = []
    for board, process, receiver in started:
        try:
            summaries.append(receiver.recv())
        except EOFError:
            summaries.append(Summary(board.name, flash="UNKNOWN", errors=[
                f"[script error]: Process ended with {process.exitcode}"]))
    return summaries


def print_summaries(summaries: list[Summary]) -> None:
    print(f"\n{'board':16} {'passed':>6} {'failed':>6} {'not run':>7}  {'flash':13} {'time':>6}")
    for summary in summaries:
        counts = [len(names) for names in (summary.passed, summary.failed, summary.not_run)]
        print(f"{summary.board:16} {counts[0]:6} {counts[1]:6} {counts[2]:7}  {summary.flash:13} "
              f"{summary.seconds:4.0f} s")
    for summary in summaries:
        for name in summary.failed:
            print(f"{summary.board}: FAIL  {name}, output in board_results/{summary.board}/{name}")
        for text in summary.not_run:
            print(f"{summary.board}: not run  {text}")
        for text in summary.errors:
            print(f"{summary.board}: {text}")
        if summary.flash == "NOT RESTORED":
            print(f"{summary.board}: Nothing more is written. To restore it: board_suite.py --restore {summary.board}")


def build(targets: list[str]) -> None:
    subprocess.run(["./configure.sh", "-A", "driver_tests=1"], cwd=ROOT, check=True)
    subprocess.run(["ninja", *targets], cwd=ROOT, check=True)


def read_tests() -> list[Test]:
    build([LIST])
    return [Test(**entry) for entry in json.loads(read_file(os.path.join(ROOT, LIST)))]


def run_suite(args) -> int:
    path = args.boards or os.environ.get("NODEFLIGHT_BOARDS")
    if not path:
        raise SuiteError("[argument error]: Missing --boards or NODEFLIGHT_BOARDS")
    boards = read_boards(path)
    commit = board_run.work_tree_commit(ROOT)
    if not (args.restore or args.trial) and (commit.endswith("-dirty") or commit == "unknown"):
        raise SuiteError("[commit error]: Uncommitted changes or no commit, results do not count without one. "
                         "--trial runs anyway")
    tests = read_tests()
    names = list(dict.fromkeys(test.board for test in tests))
    for name in [*boards, *args.only, *([args.restore] if args.restore else [])]:
        if name not in names:
            raise SuiteError(f"[argument error]: Unknown board {name}, expected {' '.join(names)}")
    if args.restore:
        if args.restore not in boards:
            raise SuiteError(f"[config error]: Missing board {args.restore} in {path}")
        summaries = run_boards([boards[args.restore]], tests, commit, restore_only)
    else:
        names = [name for name in names if not args.only or name in args.only]
        # Before the first write to a board
        if board_run.is_behave_missing(board_run.program_file(ROOT, test.name) for test in tests if test.board in names):
            raise SuiteError(board_run.MISSING_BEHAVE)
        chosen = [boards[name] for name in names if name in boards]
        build([f"out/driver-tests/{image}/flash.hex"
               for image in dict.fromkeys(test.image for test in tests if test.board in names)])
        if board_run.work_tree_commit(ROOT) != commit:
            raise SuiteError("[commit error]: Work tree changed during build")
        summaries = run_boards(chosen, tests, commit, Run.run_all)
        summaries += [Summary(name, not_run=[f"{test.name}: Board not in {path}" for test in tests
                                             if test.board == name])
                      for name in names if name not in boards]
    print_summaries(summaries)
    return 0 if all(summary.good() for summary in summaries) else 1


def main() -> int:
    parser = argparse.ArgumentParser(description="Runs the tests on all boards, and restores their firmware.")
    parser.add_argument("--boards", help="file with the boards, default NODEFLIGHT_BOARDS")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--only", action="append", default=[], help="only this board")
    mode.add_argument("--restore", help="write the saved flash of an earlier run back to this board")
    parser.add_argument("--trial", action="store_true", help="run with uncommitted changes, results do not count")
    try:
        return run_suite(parser.parse_args())
    except SuiteError as error:
        print(error, file=sys.stderr)
    except KeyboardInterrupt:
        # Only during the build: run_boards() takes the signals
        return 128 + signal.SIGINT
    except subprocess.CalledProcessError as error:
        print(f"[build error]: Exit code {error.returncode}", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
