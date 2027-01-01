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
import time
from typing import List


# They end the runner, and with it the program
ENDS = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)


def kill(process: subprocess.Popen) -> None:
    os.killpg(process.pid, signal.SIGKILL)
    process.wait()


def run(limit: float, command: List[str]) -> int:
    """Returns the exit status for the shell."""
    # Blocked to the end, and taken by sigtimedwait() only. An exception out of a signal handler can leave the program
    # unknown during its start, or a lock of Popen held, for which wait() then waits forever
    waited = (*ENDS, signal.SIGCHLD)
    signal.pthread_sigmask(signal.SIG_BLOCK, waited)
    # A parent can have it ignored, which loses the status of the program
    signal.signal(signal.SIGCHLD, signal.SIG_DFL)
    end = time.monotonic() + limit
    # A process group of its own, so that the end reaches what the test started
    process = subprocess.Popen(command, start_new_session=True,
                               preexec_fn=lambda: signal.pthread_sigmask(signal.SIG_UNBLOCK, waited))
    while (status := process.poll()) is None:
        received = signal.sigtimedwait(waited, max(end - time.monotonic(), 0))
        if received is None:
            kill(process)
            print(f"[test error]: Time limit of {limit:g} s exceeded", file=sys.stderr)
            return 128 + signal.SIGKILL
        if received.si_signo in ENDS:
            kill(process)
            return 128 + received.si_signo
    return status if status >= 0 else 128 - status


if __name__ == "__main__":
    sys.exit(run(float(sys.argv[1]), sys.argv[2:]))
