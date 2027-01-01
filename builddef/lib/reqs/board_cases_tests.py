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
Tests for board_cases.py: which results of a run on a board count, and when
the report is made again.

Run with:
    python3 -I builddef/lib/reqs/board_cases_tests.py
"""

import os
import subprocess
import sys
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from testresult import BoardResult, write_result  # noqa: E402

COMMIT = "0123456789" * 4
# The mark in two parts, so that this file has none
SOURCE = f"""\
class A(unittest.TestCase):
    # {"@" + "verifies"} nffw-a-1@1
    def test_one(self):
        pass

    def test_two(self):
        pass
"""
OUTPUT = b"test_one (__main__.A.test_one) ... ok\ntest_two (__main__.A.test_two) ... FAIL\n"


class TestBoardCases(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = directory.name
        self.out = os.path.join(self.root, "out", "a.kdl")
        self.results = os.path.join(self.root, "board_results")
        self.file = os.path.join(self.results, "b1", "tools", "board", "a_tests")
        os.makedirs(os.path.join(self.root, "tools", "board"))
        os.mkdir(self.results)
        self.write(os.path.join(self.root, "tools", "board", "a_tests.py"), SOURCE)

    def write(self, path, text):
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def write_result(self, status=1, output=OUTPUT, board="b1", commit=COMMIT):
        os.makedirs(os.path.dirname(self.file), exist_ok=True)
        write_result(self.file, BoardResult("tools/board/a_tests", status, 2.5, output, board, commit))

    def run_program(self, commit=COMMIT, program="tools/board/a_tests.py"):
        return subprocess.run(
            [sys.executable, "-I", os.path.join(_HERE, "board_cases.py"), "--root", self.root, "--results", self.results,
             "--source", os.path.join(self.root, program), "--board", "b1", "--commit", commit,
             "--out", self.out], capture_output=True, text=True)

    def check(self, one, two, commit=COMMIT, earlier=("", "")):
        process = self.run_program(commit)
        self.assertEqual((process.returncode, process.stderr), (0, ""))
        with open(self.out, encoding="utf-8") as f:
            self.assertEqual(f.read(), f"""\
report format=1

program "tools/board/a_tests" on=board board=b1 {{
    case "A.test_one" result={one} at="tools/board/a_tests.py:3" {{
        verifies "nffw-a-1@1"
{earlier[0]}    }}
    case "A.test_two" result={two} at="tools/board/a_tests.py:6"{earlier[1]}
}}
""")

    def watched(self):
        with open(f"{self.out}.d", encoding="utf-8") as f:
            return f.read().split(": ")[1].strip()

    def test_result_of_this_commit(self):
        self.write_result()
        self.check("pass", "fail")

    def test_other_commit(self):
        """Its results are named, and count for nothing."""
        other = "f" * 40
        self.write_result(commit=other)

        def line(result):
            return f'        earlier "{other}" result={result}\n'

        self.check("none", "none", earlier=(line("pass"), " {\n" + line("fail") + "    }"))
        # The build can have no commit, the run has one
        self.check("none", "none", "unknown", (line("pass"), " {\n" + line("fail") + "    }"))
        # A case that the earlier run left out
        self.write_result(0, OUTPUT.splitlines()[0] + b"\n", commit=other)
        self.check("none", "none", earlier=(line("pass"), ""))

    def test_log_only_of_this_commit(self):
        output = OUTPUT.replace(b") ... ok", b") ... volts 3.3\nok", 1)
        self.write_result(output=output)
        self.assertEqual(self.run_program().returncode, 0)
        with open(self.out, encoding="utf-8") as f:
            self.assertIn('        log "test_one (__main__.A.test_one) ... volts 3.3\\nok"\n', f.read())
        self.write_result(output=output, commit="f" * 40)
        self.assertEqual(self.run_program().returncode, 0)
        with open(self.out, encoding="utf-8") as f:
            self.assertNotIn("log", f.read())

    def test_log_without_the_place_of_the_run(self):
        """The run can come from another checkout than the build."""
        details = (b"\n" + b"=" * 70 + b"\nFAIL: test_one (__main__.A.test_one)\n"
                   b'  File "/x/other/tools/board/a_tests.py", line 4\n  File "/x/other/tools/b.py", line 9\n'
                   b'  File "/usr/lib/c.py", line 1\n')
        self.write_result(output=OUTPUT.replace(b"ok", b"FAIL") + details)
        self.assertEqual(self.run_program().returncode, 0)
        with open(self.out, encoding="utf-8") as f:
            text = f.read()
        self.assertNotIn("/x/other/", text)
        for name in ("tools/board/a_tests.py", "tools/b.py", "/usr/lib/c.py"):
            self.assertIn(f'File \\"{name}\\"', text)

    def test_uncommitted_changes(self):
        for run, build in ((COMMIT + "-dirty", COMMIT), (COMMIT + "-dirty",) * 2, ("unknown",) * 2):
            with self.subTest(run=run, build=build):
                self.write_result(commit=run)
                self.check("none", "none", build)
        # The run is one of the commit that the changes are on
        self.write_result(0, b"", commit=COMMIT)
        self.check("none", "none", COMMIT + "-dirty")

    def test_crash(self):
        """The time limit, or a board that does not answer, is a failure of each case."""
        self.write_result(137, b"test_one (__main__.A.test_one) ... ok\n")
        self.check("fail", "fail")

    def test_case_left_out(self):
        self.write_result(0, b"setUpClass (__main__.A) ... skipped 'no wire'\n")
        self.check("none", "none")

    def test_new_file_causes_a_run(self):
        self.check("none", "none")
        self.assertEqual(self.watched(), self.results)
        os.makedirs(os.path.dirname(self.file))
        self.check("none", "none")
        self.assertEqual(self.watched(), os.path.dirname(self.file))
        self.write_result()
        self.check("pass", "fail")
        self.assertEqual(self.watched(), self.file)

    def test_errors(self):
        self.write_result(board="b2")
        process = self.run_program()
        self.assertEqual(process.returncode, 1)
        self.assertIn("Result of other board: `b2`", process.stderr)
        for text in ("", "x\n", "[]\n", '{"program": "a"}\n'):
            with self.subTest(text=text):
                self.write(self.file, text)
                process = self.run_program()
                self.assertEqual(process.returncode, 1)
                self.assertIn("Invalid result of board run", process.stderr)
        self.assertFalse(os.path.exists(self.out))

    def test_scenarios(self):
        """Only those with the tag `@board` are in the report, with their text and log."""
        path = os.path.join("scenarios", "a", "b.feature")
        os.makedirs(os.path.join(self.root, "scenarios", "a"))
        self.write(os.path.join(self.root, path),
                   "Feature: F\n  @board @nffw-a-1:1\n  Scenario: A\n    Given x\n\n  Scenario: B\n    Given y\n")
        file = os.path.join(self.results, "b1", "scenarios", "a", "b")
        os.makedirs(os.path.dirname(file))
        for result, status in (("pass", 0), ("fail", 1)):
            output = f"Scenario: A\n  {result}ed    Given x\nResult: {result}ed\n".encode()
            write_result(file, BoardResult("scenarios/a/b", status, 2.5, output, "b1", COMMIT))
            process = self.run_program(program=path)
            self.assertEqual((process.returncode, process.stderr), (0, ""))
            with open(self.out, encoding="utf-8") as f:
                report = f.read()
            self.assertIn('program "scenarios/a/b" on=board board=b1 {', report)
            self.assertIn(f'case "A" result={result} at="scenarios/a/b.feature:3"', report)
            self.assertIn('verifies "nffw-a-1@1"', report)
            self.assertNotIn('case "B"', report)

    def test_wrong_mark_without_result(self):
        self.write(os.path.join(self.root, "tools", "board", "a_tests.py"), SOURCE.replace("a-1@1", "a-1"))
        process = self.run_program()
        self.assertEqual(process.returncode, 1)
        self.assertIn("tools/board/a_tests.py:2: Invalid mark", process.stderr)


if __name__ == "__main__":
    unittest.main()
