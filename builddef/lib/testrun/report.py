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

"""Writes the test report from the results of the test programs.

    report.py --out <report> [<result>...]

The report goes to the standard output as well. It has a line with PASS or FAIL
for each program, and the output of each failed one. A failed test does not
fail this program: build.sh looks for FAIL in the report.
"""

from __future__ import annotations

import argparse
import os
import signal
import sys
from typing import List

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(_HERE))
from testresult import Result, read_result  # noqa: E402


def describe(status: int) -> str:
    """Describes an exit status other than 0."""
    try:
        return f"killed by signal {signal.Signals(status - 128).name.removeprefix('SIG')}"
    except ValueError:
        return f"exit status {status}"


def report(results: List[Result]) -> str:
    lines = [f"Running {len(results)} test(s)", ""]
    for result in results:
        if result.status == 0:
            lines.append(f"PASS  {result.program}  ({result.seconds:.3f}s)")
            continue
        lines.append(f"FAIL  {result.program}  ({result.seconds:.3f}s, {describe(result.status)})")
        lines += [f"      | {line}" for line in result.output.decode("utf-8", "replace").splitlines()]
    failed = [result.program for result in results if result.status != 0]
    total = sum(result.seconds for result in results)
    lines += ["", f"{len(results)} test(s), {len(results) - len(failed)} passed, {len(failed)} failed ({total:.3f}s)"]
    if failed:
        lines += ["", "Failed tests:", *(f"  {program}" for program in failed)]
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the test report from the results of the test programs.")
    parser.add_argument("--out", required=True)
    parser.add_argument("results", nargs="*")
    args = parser.parse_args()
    text = report([read_result(path) for path in args.results])
    with open(args.out, "w", encoding="utf-8") as f:
        f.write(text)
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
