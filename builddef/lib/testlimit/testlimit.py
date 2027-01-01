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

At the limit, the program and the programs that it started get SIGKILL: the
host port of FreeRTOS blocks the other signals in its threads at times, and a
hung test can be in that state.
"""

from __future__ import annotations

import os
import signal
import subprocess
import time
from typing import BinaryIO, List, Mapping

# They end the program, and stop the runner
ENDS = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)


class Interrupted(Exception):
    """A signal to the runner has ended the program. Apart from a program that a signal ended by
    itself, which is a result."""

    def __init__(self, number: int):
        super().__init__(f"[test error]: Interrupted by signal {number}")
        self.number = number


def kill(process: subprocess.Popen) -> None:
    os.killpg(process.pid, signal.SIGKILL)
    process.wait()


def run(limit: float, command: List[str], output: BinaryIO, environment: Mapping[str, str]) -> int:
    """Runs a command with its output in the file `output`. Returns its exit status, or 128 plus
    the number of the signal that ended it, as a shell does. Raises Interrupted, once the program
    has ended, for a signal to this process. These signals stay blocked afterwards."""
    # Blocked to the end, and taken by sigtimedwait() only. An exception out of a signal handler can leave the program
    # unknown during its start, or a lock of Popen held, for which wait() then waits forever
    waited = (*ENDS, signal.SIGCHLD)
    signal.pthread_sigmask(signal.SIG_BLOCK, waited)
    # A parent can have it ignored, which loses the status of the program
    signal.signal(signal.SIGCHLD, signal.SIG_DFL)
    end = time.monotonic() + limit
    # A process group of its own, so that the end reaches what the test started
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
                               env=environment, start_new_session=True,
                               preexec_fn=lambda: signal.pthread_sigmask(signal.SIG_UNBLOCK, waited))
    while (status := process.poll()) is None:
        received = signal.sigtimedwait(waited, max(end - time.monotonic(), 0))
        if received is None:
            kill(process)
            os.write(output.fileno(), f"[test error]: Time limit of {limit:g} s exceeded\n".encode())
            return 128 + signal.SIGKILL
        if received.si_signo in ENDS:
            kill(process)
            raise Interrupted(received.si_signo)
    return status if status >= 0 else 128 - status
