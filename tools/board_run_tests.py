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
Tests of board_run.py and of device.py, with the simulator in place of a board.

Run from the root of the repository, after a build, with:
    python3 -I tools/board_run_tests.py
"""

import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
sys.path.insert(0, os.path.join(TOOLS, "board"))
import board_run  # noqa: E402
import device  # noqa: E402
import nfcp_check  # noqa: E402
import sim_tests  # noqa: E402
from testresult import read_board_result  # noqa: E402

COMMIT = "0123456789" * 4
PROGRAM = """\
import os
import unittest
class A(unittest.TestCase):
    def test_settings(self):
        print({k: v for k, v in os.environ.items() if k.startswith("NODEFLIGHT_")})
    def test_bad(self):
        self.fail("x")
unittest.main()
"""


class TestRun(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = directory.name
        self.program = os.path.join(self.root, "tools", "a_tests.py")
        self.out = os.path.join(self.root, "board_results", "b1", "tools", "a_tests")
        os.mkdir(os.path.dirname(self.program))

    def run_program(self, text, seconds=60):
        with open(self.program, "w", encoding="utf-8") as f:
            f.write(text)
        settings = {"NODEFLIGHT_BOARD": "b1", "NODEFLIGHT_COMMIT": COMMIT, "NODEFLIGHT_PORT": "/dev/x"}
        with mock.patch.dict(os.environ, {"NODEFLIGHT_LOG_PORT": "/dev/y"}):
            result = board_run.run_program(self.root, self.program, seconds, settings)
        self.assertEqual(os.listdir(os.path.dirname(self.out)), ["a_tests"])
        self.assertEqual(read_board_result(self.out), result)
        return result

    def test_result(self):
        result = self.run_program(PROGRAM)
        self.assertEqual((result.program, result.status, result.board, result.commit),
                         ("tools/a_tests", 1, "b1", COMMIT))
        self.assertIn(b"test_bad (__main__.A.test_bad) ... FAIL", result.output)
        settings = {"NODEFLIGHT_BOARD": "b1", "NODEFLIGHT_COMMIT": COMMIT, "NODEFLIGHT_PORT": "/dev/x"}
        printed = next(line for line in result.output.decode().splitlines() if line.startswith("{"))
        self.assertEqual(eval(printed), settings)
        # In place of the one before
        self.assertEqual(self.run_program("pass").status, 0)

    def test_time_limit(self):
        self.assertEqual(self.run_program("import time\ntime.sleep(1000)", 0.5).status, 137)

    def test_interrupt(self):
        """It leaves the earlier result, and no other file."""
        earlier = self.run_program("pass")
        # The program sends the signal to its parent, which is this process
        with self.assertRaises(board_run.testlimit.Interrupted):
            self.run_program("import os, signal, time\nos.kill(os.getppid(), signal.SIGINT)\ntime.sleep(1000)")
        self.assertEqual(os.listdir(os.path.dirname(self.out)), ["a_tests"])
        self.assertEqual(read_board_result(self.out), earlier)

    def test_commit(self):
        def git(*args):
            command = ["git", "-C", self.root, "-c", "user.name=t", "-c", "user.email=t@localhost", *args]
            return subprocess.run(command, check=True, capture_output=True, text=True).stdout.strip()

        with mock.patch.dict(os.environ, {"GIT_CEILING_DIRECTORIES": os.path.dirname(self.root)}):
            self.assertEqual(board_run.work_tree_commit(self.root), "unknown")
            git("init", "-q")
            self.run_program("pass")
            git("add", "tools")
            git("commit", "-q", "--no-gpg-sign", "-m", "a")
            head = git("rev-parse", "HEAD")
            # The result is a file that git does not know
            self.assertEqual(board_run.work_tree_commit(self.root), head)
            self.run_program("x = 1")
            self.assertEqual(board_run.work_tree_commit(self.root), head + "-dirty")

    def test_commit_time(self):
        script = os.path.join(os.path.dirname(os.path.abspath(board_run.__file__)), "commit.sh")

        def commit_time():
            command = ["bash", "-ec", 'source "$1"; work_tree_commit_time "$2"', "bash", script, self.root]
            return subprocess.run(command, check=True, capture_output=True, text=True).stdout

        environment = {
            "GIT_CEILING_DIRECTORIES": os.path.dirname(self.root),
            "GIT_COMMITTER_DATE": "2027-01-01T00:32:28+0200",
            "TZ": "Asia/Tokyo",
        }
        with mock.patch.dict(os.environ, environment):
            self.assertEqual(commit_time(), "\n")
            git = ["git", "-C", self.root, "-c", "user.name=t", "-c", "user.email=t@localhost"]
            subprocess.run([*git, "init", "-q"], check=True)
            self.assertEqual(commit_time(), "\n")
            subprocess.run([*git, "commit", "-q", "--allow-empty", "--no-gpg-sign", "-m", "a"], check=True)
            self.assertEqual(commit_time(), "2026-12-31T22:32:28Z\n")

    def test_scenarios(self):
        """A file of scenarios runs with behave, limited to those for a board."""
        self.assertEqual(board_run.program_file("r", "scenarios/a/b"), "r/scenarios/a/b.feature")
        self.assertEqual(board_run.program_file("r", "tools/board/a"), "r/tools/board/a.py")
        with mock.patch.object(board_run, "ROOT", self.root):
            self.assertTrue(board_run.is_behave_missing(["a.py", "b.feature"]))
            self.assertFalse(board_run.is_behave_missing(["a.py"]))
            behave = os.path.join(self.root, board_run.BEHAVE)
            os.makedirs(os.path.dirname(behave))
            with open(behave, "w", encoding="utf-8") as f:
                f.write('#!/bin/sh\necho "$PYTHONPATH $*"\n')
            os.chmod(behave, 0o755)
            self.assertFalse(board_run.is_behave_missing(["b.feature"]))
            feature = os.path.join(self.root, "scenarios", "a", "b.feature")
            result = board_run.run_program(self.root, feature, 60, {"NODEFLIGHT_BOARD": "b1", "NODEFLIGHT_COMMIT": COMMIT})
        self.assertEqual((result.program, result.status), ("scenarios/a/b", 0))
        self.assertIn(f"{self.root}/scenarios:{self.root}/tools ".encode(), result.output)
        self.assertIn(b" --tags=@board ", result.output)

    def test_arguments(self):
        script = os.path.join(TOOLS, "board_run.py")
        for program in ("tools/missing.py", "tools/commit.sh", self.program):
            process = subprocess.run([sys.executable, "-I", script, "--board", "b1", "--port", "/dev/x", program],
                                     cwd=sim_tests.ROOT, capture_output=True, text=True)
            self.assertEqual(process.returncode, 1)
            self.assertIn("[argument error]: Invalid program", process.stderr)


class TestDevice(sim_tests.InteractiveTest):
    # The tests of the base class run in sim_tests.py
    for name in dir(sim_tests.InteractiveTest):
        if name.startswith("test_"):
            locals()[name] = None
    del name

    def test_commit_of_device(self):
        self.start()
        port = self.path("nfcp.sock")
        link = self.link()
        identity = nfcp_check.session_identity(link.info)
        link.close()
        commit = identity["commit"].hex() + ("-dirty" if identity["flags"] & device.IS_DIRTY else "")
        with mock.patch.dict(os.environ, {"NODEFLIGHT_PORT": port, "NODEFLIGHT_COMMIT": commit}):
            link = device.connect()
            self.assertEqual(link.info[0], 1)
            link.close()
        with mock.patch.dict(os.environ, {"NODEFLIGHT_PORT": port, "NODEFLIGHT_COMMIT": COMMIT}):
            with self.assertRaisesRegex(nfcp_check.CheckError, f"on device, expected {COMMIT}"):
                device.connect()

    def test_missing_port_skips(self):
        with mock.patch.dict(os.environ, {"NODEFLIGHT_LOG_PORT": "/dev/y"}):
            self.assertEqual(device.log_port(), "/dev/y")
            with self.assertRaisesRegex(unittest.SkipTest, "Missing debug port"):
                device.debug_port()


if __name__ == "__main__":
    unittest.main()
