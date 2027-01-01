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
Tests for run.py and report.py.

Run with:
    python3 -I builddef/lib/testrun/testrun_tests.py
"""

import os
import signal
import subprocess
import sys
import tempfile
import time
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from report import report  # noqa: E402
from testresult import Result, read_result  # noqa: E402


class TestRun(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.program = os.path.join(directory.name, "program")
        self.out = os.path.join(directory.name, "results", "a", "program")

    def run_program(self, text, seconds="60"):
        with open(self.program, "w", encoding="utf-8") as f:
            f.write("#!/bin/bash\n" + text)
        os.chmod(self.program, 0o755)
        command = [sys.executable, "-I", os.path.join(_HERE, "run.py"), "--seconds", seconds]
        process = subprocess.run([*command, "--program", self.program, "--out", self.out], capture_output=True, timeout=50)
        self.assertEqual((process.returncode, process.stdout, process.stderr), (0, b"", b""))
        self.assertEqual(os.listdir(os.path.dirname(self.out)), ["program"])
        return read_result(self.out)

    def is_current(self):
        """Returns whether ninja leaves the result as it is."""
        return os.stat(self.out).st_mtime >= os.stat(self.program).st_mtime

    def test_passed(self):
        result = self.run_program(r"echo $1; printf '\xff\n' >&2; read x; echo end")
        self.assertEqual((result.program, result.status, result.output), (self.program, 0, b"-v\n\xff\nend\n"))
        self.assertTrue(self.is_current())

    def test_failed(self):
        """The result of a failed test is out of date, until the test has passed."""
        result = self.run_program("echo text; exit 3")
        self.assertEqual((result.status, result.output), (3, b"text\n"))
        self.assertFalse(self.is_current())
        self.assertEqual(self.run_program("exit 0").status, 0)
        self.assertTrue(self.is_current())

    def test_interrupt(self):
        """A signal to run.py ends the test, and leaves no result for the reports."""
        for number in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(number=number):
                pid_file = self.program + ".pid"
                with open(self.program, "w", encoding="utf-8") as f:
                    f.write(f"#!/bin/bash\necho $$ > {pid_file}.new; mv {pid_file}.new {pid_file}; exec sleep 1000\n")
                os.chmod(self.program, 0o755)
                process = subprocess.Popen(
                    [sys.executable, "-I", os.path.join(_HERE, "run.py"), "--seconds", "1000", "--program", self.program,
                     "--out", self.out], stderr=subprocess.PIPE, text=True)
                while not os.path.exists(pid_file):
                    self.assertIsNone(process.poll())
                    time.sleep(0.01)
                with open(pid_file, encoding="utf-8") as f:
                    pid = int(f.read())
                os.remove(pid_file)
                process.send_signal(number)
                _, err = process.communicate(timeout=30)
                self.assertEqual((process.returncode, err),
                                 (128 + number, f"[test error]: Interrupted by signal {int(number)}\n"))
                self.assertEqual(os.listdir(os.path.dirname(self.out)), [])
                with self.assertRaises(ProcessLookupError):
                    os.kill(pid, 0)

    def test_killed_by_own_signal(self):
        """A program that ends by the same signal itself is a failed test."""
        self.assertEqual(self.run_program("kill -INT $$").status, 128 + signal.SIGINT)

    def test_hang(self):
        """The output up to the limit stays, also with a process left that has it open."""
        result = self.run_program("trap '' TERM; echo begin; setsid sleep 5 & sleep 1000", "0.5")
        self.assertEqual((result.status, result.output),
                         (137, b"begin\n[test error]: Time limit of 0.5 s exceeded\n"))
        self.assertLess(result.seconds, 5)


class TestReport(unittest.TestCase):
    def test_passed(self):
        results = [Result("out/a", 0, 1.5, b"text\n"), Result("out/b", 0, 0.25, b"")]
        self.assertEqual(report(results), """\
Running 2 test(s)

PASS  out/a  (1.500s)
PASS  out/b  (0.250s)

2 test(s), 2 passed, 0 failed (1.750s)
""")

    def test_failed(self):
        results = [
            Result("out/a", 1, 1, b"one\n\ntwo"), Result("out/b", 0, 1, b"text"), Result("out/c", 134, 1, b""),
            Result("out/d", 137, 1, b"\xff\n"),
        ]
        self.assertEqual(report(results), """\
Running 4 test(s)

FAIL  out/a  (1.000s, exit status 1)
      | one
      | 
      | two
PASS  out/b  (1.000s)
FAIL  out/c  (1.000s, killed by signal ABRT)
FAIL  out/d  (1.000s, killed by signal KILL)
      | \ufffd

4 test(s), 1 passed, 3 failed (4.000s)

Failed tests:
  out/a
  out/c
  out/d
""")


if __name__ == "__main__":
    unittest.main()
