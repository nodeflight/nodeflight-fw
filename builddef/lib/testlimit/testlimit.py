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

"""Runs a test program with a time limit.

    testlimit.py <seconds> <program> [<argument>...]

Exits with the status of the program, or with 128 plus the number of the
signal that ended it, as a shell does. At the limit, the program and the
programs that it started get SIGKILL: the host port of FreeRTOS blocks the
other signals in its threads at times, and a hung test can be in that state.
"""

from __future__ import annotations

import os
import signal
import subprocess
import sys
from typing import List


def run(limit: float, command: List[str]) -> int:
    """Returns the exit status for the shell."""
    # A process group of its own, so that the end reaches what the test started
    process = subprocess.Popen(command, start_new_session=True)
    try:
        status = process.wait(limit)
    except subprocess.TimeoutExpired:
        status = -signal.SIGKILL
        print(f"[test error]: Time limit of {limit:g} s exceeded", file=sys.stderr)
    finally:
        # Also after an interrupt by the user, who does not reach the group
        if process.returncode is None:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
    return status if status >= 0 else 128 - status


def main() -> int:
    for number in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(number, lambda n, _: sys.exit(128 + n))
    try:
        return run(float(sys.argv[1]), sys.argv[2:])
    except KeyboardInterrupt:
        return 128 + signal.SIGINT


if __name__ == "__main__":
    sys.exit(main())
