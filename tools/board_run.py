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

"""Runs test programs on a board, and keeps their results for the build.

    python3 -I tools/board_run.py --board <name> --port <dev> [--log-port <dev>] [--debug-port <dev>]
        [--seconds <limit>] <program>...

A program is a file with unittest, such as `tools/board/serial_tests.py`, or one
with scenarios, of which those with the tag `@board` run. The
board has to run the firmware of the present commit: this script writes none.
The programs run one after the other, also after a failed one, each with the
time limit. `tools/board/device.py` has the settings that they get.

The result of a program is `board_results/<board>/<program without extension>`, in
place of the one before. The build takes it into the report of the requirements
when it is for the commit of the build, so one with uncommitted changes never
counts. Exits with 1 when a program fails. An interrupt ends the program and the
script, and leaves the earlier result.
"""

import argparse
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIB = os.path.join(ROOT, "builddef", "lib")
sys.path.insert(0, LIB)
sys.path.insert(0, os.path.join(LIB, "testlimit"))
sys.path.insert(0, os.path.join(LIB, "testrun"))
import testlimit  # noqa: E402
from run import run  # noqa: E402
from testresult import BoardResult, write_result  # noqa: E402

SCENARIOS = ".feature"
# Installed by tools/scenarios/install.sh
BEHAVE = os.path.join("assets", "scenarios", "venv", "bin", "behave")
MISSING_BEHAVE = "[file error]: Missing behave, see tools/scenarios/install.sh"


def work_tree_commit(root):
    script = os.path.join(ROOT, "tools", "commit.sh")
    command = ["bash", "-c", 'source "$1" && work_tree_commit "$2"', "bash", script, root]
    return subprocess.run(command, check=True, capture_output=True, text=True).stdout.strip()


def board_settings(board, commit, port, log_port, debug_port):
    """Returns the variables of tools/board/device.py. A port that is None is left out."""
    settings = {"NODEFLIGHT_BOARD": board, "NODEFLIGHT_COMMIT": commit, "NODEFLIGHT_PORT": port,
                "NODEFLIGHT_LOG_PORT": log_port, "NODEFLIGHT_DEBUG_PORT": debug_port}
    return {name: value for name, value in settings.items() if value is not None}


def program_file(root, name):
    """Returns the file of a program by its name in builddef/board_tests.pbb."""
    return os.path.join(root, name + (SCENARIOS if name.startswith("scenarios/") else ".py"))


def is_behave_missing(programs):
    """Returns whether one of the programs needs behave, which is not installed."""
    return any(program.endswith(SCENARIOS) for program in programs) and not os.path.exists(os.path.join(ROOT, BEHAVE))


def run_program(root, program, seconds, settings):
    """Runs a program of the repository `root`, writes its result, and returns it."""
    name = os.path.splitext(os.path.relpath(program, root))[0]
    board, commit = settings["NODEFLIGHT_BOARD"], settings["NODEFLIGHT_COMMIT"]
    out = os.path.join(root, "board_results", board, name)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    # A setting of the shell must not reach the program in place of a missing option
    environment = {k: v for k, v in os.environ.items() if not k.startswith("NODEFLIGHT_")} | settings
    if program.endswith(SCENARIOS):
        # The same as builddef/lib/scenarios/scenarios.sh, for the scenarios of the boards
        command = [os.path.join(ROOT, BEHAVE), "--no-color", "--no-summary", "--no-capture", "--no-skipped",
                   "--tags=@board", "-f", "review_log:ReviewLog", os.path.abspath(program)]
        environment["PYTHONPATH"] = os.pathsep.join(os.path.join(ROOT, name) for name in ("scenarios", "tools"))
    else:
        command = [sys.executable, os.path.abspath(program), "-v"]
    result = BoardResult(name, *run(command, seconds, out + ".partial", environment), board, commit)
    # In one step, as a build can read it at the same time
    write_result(out + ".partial", result)
    os.replace(out + ".partial", out)
    return result


def main():
    parser = argparse.ArgumentParser(description="Runs test programs on a board, and keeps their results.")
    parser.add_argument("--board", required=True, help="name as in builddef/board_tests.pbb")
    parser.add_argument("--port", required=True, help="port of NFCP")
    parser.add_argument("--log-port", help="port of the log")
    parser.add_argument("--debug-port", help="serial port of the debugger")
    parser.add_argument("--seconds", type=float, default=900, help="time limit of each program")
    parser.add_argument("program", nargs="+")
    args = parser.parse_args()

    for program in args.program:
        inside = os.path.abspath(program).startswith(ROOT + os.sep)
        if not (inside and program.endswith((".py", SCENARIOS)) and os.path.isfile(program)):
            print(f"[argument error]: Invalid program, expected Python or feature file in repository: {program}", file=sys.stderr)
            return 1
    if is_behave_missing(args.program):
        print(MISSING_BEHAVE, file=sys.stderr)
        return 1
    commit = work_tree_commit(ROOT)
    if commit.endswith("-dirty") or commit == "unknown":
        print("[commit warning]: Uncommitted changes or no commit, results do not count for requirements", file=sys.stderr)
    settings = board_settings(args.board, commit, args.port, args.log_port, args.debug_port)
    failed = 0
    for program in args.program:
        print(f"RUN   {program}", flush=True)
        result = run_program(ROOT, program, args.seconds, settings)
        sys.stdout.write(result.output.decode("utf-8", "replace"))
        print(f"{'FAIL' if result.status else 'PASS'}  {program}  ({result.seconds:.1f}s)", flush=True)
        failed += result.status != 0
    print(f"{len(args.program)} program(s), {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except testlimit.Interrupted as interrupted:
        print(interrupted, file=sys.stderr)
        sys.exit(128 + interrupted.number)
