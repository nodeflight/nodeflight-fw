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

"""
Tests for testlimit.py.

Run with:
    python3 -I builddef/lib/testlimit/testlimit_tests.py
"""

import os
import signal
import subprocess
import sys
import tempfile
import time
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))

# Added to the number of a signal to the runner. A program that a signal ends by itself gives 128
INTERRUPTED = 200

# Runs a program with a limit and ends with its status
RUNNER = f"""
import os, sys
sys.path.insert(0, {_HERE!r})
import testlimit
def main(limit, *command):
    try:
        sys.exit(testlimit.run(float(limit), command, sys.stdout.buffer, os.environ))
    except testlimit.Interrupted as e:
        sys.exit({INTERRUPTED} + e.number)
"""

# The same with a signal to itself: `start`, before Popen() returns, or `lock`, once Popen holds its lock for the
# first look at the program
OWN_SIGNAL = RUNNER + """
import subprocess
popen = subprocess.Popen
class Lock:
    def __init__(self, lock):
        self.lock = lock
        self.sent = False
    def acquire(self, *args):
        result = self.lock.acquire(*args)
        if not self.sent:
            self.sent = True
            os.kill(os.getpid(), int(number))
        return result
    def release(self):
        self.lock.release()
    def __enter__(self):
        self.acquire()
    def __exit__(self, *args):
        self.release()
def start(*args, **kwargs):
    process = popen(*args, **kwargs)
    print(process.pid, flush=True)
    if moment == "start":
        os.kill(os.getpid(), int(number))
    else:
        process._waitpid_lock = Lock(process._waitpid_lock)
    return process
moment, number, *rest = sys.argv[1:]
subprocess.Popen = start
main(*rest)
"""

SIGNALS = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)


class TestLimit(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = tmp.name

    def make(self, text, seconds):
        program = os.path.join(self.tmp, "program")
        with open(program, "w", encoding="utf-8") as f:
            f.write("#!/bin/bash\n" + text)
        os.chmod(program, 0o755)
        return [sys.executable, "-I", "-c", RUNNER + "main(*sys.argv[1:])", seconds, program]

    def run_limited(self, text, seconds="60", args=()):
        result = subprocess.run([*self.make(text, seconds), *args], capture_output=True, text=True, timeout=50)
        self.assertEqual(result.stderr, "")
        return result.returncode, result.stdout

    def test_status_and_output(self):
        self.assertEqual(self.run_limited('echo "out $1"; echo err >&2', args=["a b"]), (0, "out a b\nerr\n"))
        self.assertEqual(self.run_limited("exit 3"), (3, ""))
        self.assertEqual(self.run_limited("read x; echo end"), (0, "end\n"))

    def test_signal_of_the_program(self):
        for number in (signal.SIGABRT, signal.SIGINT):
            self.assertEqual(self.run_limited(f"kill -{int(number)} $$"), (128 + number, ""))

    def test_hang(self):
        """A program that ignores SIGTERM ends, and so does the one that it started, which holds the output open."""
        found = self.run_limited("trap '' TERM; echo begin; sleep 1000", "0.5")
        self.assertEqual(found, (128 + signal.SIGKILL, "begin\n[test error]: Time limit of 0.5 s exceeded\n"))

    def check_end(self, runner, pid, number):
        """The runner ends by a signal, and the program has ended before."""
        try:
            self.assertEqual(runner.wait(30), INTERRUPTED + number)
        finally:
            runner.kill()
            try:
                os.kill(pid, signal.SIGKILL)
                self.fail("The program runs on")
            except ProcessLookupError:
                pass

    def test_interrupt(self):
        """The end of the runner ends the program, at any time after its start."""
        program = self.make("echo $$; exec sleep 1000", "1000")
        for number in SIGNALS:
            for step in range(25):
                with self.subTest(number=number, step=step), \
                        subprocess.Popen(program, stdout=subprocess.PIPE, text=True) as process:
                    pid = int(process.stdout.readline())
                    # Up to 5 ms: the runner goes from the start of the program to its wait
                    time.sleep(step * 0.0002)
                    process.send_signal(number)
                    self.check_end(process, pid, number)

    def test_interrupt_of_popen(self):
        """A signal at the worst moments in Popen ends the program too."""
        for moment in ("start", "lock"):
            for number in SIGNALS:
                with self.subTest(moment=moment, number=number), subprocess.Popen(
                        [sys.executable, "-I", "-c", OWN_SIGNAL, moment, str(int(number)), "1000", "sleep", "1000"],
                        stdout=subprocess.PIPE, text=True) as process:
                    pid = int(process.stdout.readline())
                    self.check_end(process, pid, number)

    def test_signals_reach_the_program(self):
        """The program starts with no signal blocked."""
        self.assertEqual(self.run_limited("grep SigBlk /proc/self/status"), (0, "SigBlk:\t0000000000000000\n"))


if __name__ == "__main__":
    unittest.main()
