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

"""Runs a test program once, with a time limit, and writes its result.

    run.py --seconds <limit> --program <program> --out <result>

The result is the file of testresult.py. A failed test does not fail this
program, so that the reports can show it. It runs again in the next build. A
signal to this program ends the test, and leaves no result.
"""

from __future__ import annotations

import argparse
import os
import sys
import time
from typing import List, Mapping, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
_LIB = os.path.dirname(_HERE)
sys.path.insert(0, _LIB)
sys.path.insert(0, os.path.join(_LIB, "testlimit"))
import testlimit  # noqa: E402
from testresult import Result, write_result  # noqa: E402


def run(command: List[str], limit: float, log: str, environment: Mapping[str, str]) -> Tuple[int, float, bytes]:
    """Runs a command with a time limit in seconds. Returns its exit status, its time and its
    output. `log` is the path of a file for the output during the run."""
    start = time.monotonic()
    try:
        # A file and no pipe: a process that the test leaves behind could hold a pipe open
        with open(log, "wb") as f:
            status = testlimit.run(limit, command, f, environment)
        seconds = time.monotonic() - start
        with open(log, "rb") as f:
            return status, seconds, f.read()
    finally:
        os.remove(log)


def main() -> int:
    parser = argparse.ArgumentParser(description="Runs a test program and writes its result.")
    parser.add_argument("--seconds", type=float, required=True)
    parser.add_argument("--program", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    try:
        # -v names each case, for the report of the requirements
        command = [os.path.abspath(args.program), "-v"]
        status, seconds, output = run(command, args.seconds, args.out + ".partial", os.environ)
    except testlimit.Interrupted as e:
        print(e, file=sys.stderr)
        return 128 + e.number
    write_result(args.out, Result(args.program, status, seconds, output))
    if status != 0:
        # Older than the program: for ninja, the result of a failed test is out of date
        os.utime(args.out, (1, 1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
