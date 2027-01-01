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
Tests for testlimit.py and testlimit.sh.

Run with:
    python3 -I builddef/lib/testlimit/testlimit_tests.py
"""

import os
import signal
import subprocess
import tempfile
import time
import unittest

SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "testlimit.sh")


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
        limited = os.path.join(self.tmp, "out", "limited")
        subprocess.run([SCRIPT, limited, seconds, program], check=True)
        return limited

    def run_limited(self, text, seconds="60", args=()):
        result = subprocess.run([self.make(text, seconds), *args], capture_output=True, text=True, timeout=50)
        return result.returncode, result.stdout, result.stderr

    def test_status_and_output(self):
        self.assertEqual(self.run_limited('echo "out $1"; echo err >&2', args=["a b"]), (0, "out a b\n", "err\n"))
        self.assertEqual(self.run_limited("exit 3"), (3, "", ""))
        self.assertEqual(self.run_limited("kill -ABRT $$"), (128 + signal.SIGABRT, "", ""))

    def test_hang(self):
        """A program that ignores SIGTERM ends, and so does the one that it started, which holds the output open."""
        status, out, err = self.run_limited("trap '' TERM; echo begin; sleep 1000", "0.5")
        self.assertEqual((status, out, err),
                         (128 + signal.SIGKILL, "begin\n", "[test error]: Time limit of 0.5 s exceeded\n"))

    def test_interrupt(self):
        """The end of the runner ends the program."""
        for number in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(number=number):
                process = subprocess.Popen([self.make("echo $$; exec sleep 1000", "1000")],
                                           stdout=subprocess.PIPE, text=True)
                pid = int(process.stdout.readline())
                process.send_signal(number)
                self.assertEqual(process.wait(30), 128 + number)
                process.stdout.close()
                with self.assertRaises(ProcessLookupError):
                    os.kill(pid, 0)


if __name__ == "__main__":
    unittest.main()
