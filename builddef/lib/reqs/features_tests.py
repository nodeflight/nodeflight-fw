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

"""Tests for features.py: the scenarios of a file, the output of scenarios/review_log.py, and the report."""

import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
from entries import FileError  # noqa: E402
from features import read_features, read_output  # noqa: E402
from testresult import Result, write_result  # noqa: E402

FEATURE = '''Feature: Two

  @nffw-a-1:1 @nffw-b-2:3
  Scenario: First
    Given the test case
      """
      @no-tag
      Scenario: no scenario
      """
    Then it ends

  @nffw-c-3:1 @fixture
  Scenario Outline: Row (<a>, <b>)
    Given <a>

    Examples:
      | a | b |
      | 1 | 2 |
'''
OUTPUT = """USING RUNNER: behave.runner:Runner
Scenario: First
  passed    Given the test case
Result: passed
Scenario: Row (1, 2)
  passed    Given 1
Result: passed
Scenario: Row (3, 4)
  failed    Given 3
            Scenario: in the log
Result: failed
  HOOK-ERROR in after_scenario
"""


class TestFeatures(unittest.TestCase):
    def test_scenarios(self):
        first, row = read_features("a.feature", FEATURE).cases
        self.assertEqual((first.name, first.line, first.links), ("First", 4, ("nffw-a-1@1", "nffw-b-2@3")))
        self.assertEqual((row.name, row.line, row.links), ("Row (<a>, <b>)", 13, ("nffw-c-3@1",)))
        self.assertTrue(first.text.startswith("Scenario: First\n  Given the test case\n    \"\"\"\n    @no-tag\n"))
        self.assertTrue(first.text.endswith("\n  Then it ends"))
        self.assertTrue(row.text.endswith("| 1 | 2 |"))

    def test_errors(self):
        for text, expected in (
            ("@nffw-a-1@1\nScenario: A\n", "a.feature:1: Invalid tag `@nffw-a-1@1`, expected `@<identifier>:<revision>`"),
            ("@nffw-a-1:0\nScenario: A\n", "a.feature:1: Invalid tag `@nffw-a-1:0`, expected `@<identifier>:<revision>`"),
            ("@nffw-a-1:1\nFeature: F\n", "a.feature:2: Tag not directly above scenario"),
            ("Scenario: A\nScenario: A\n", "a.feature:2: Dup scenario `A`"),
            ("Background:\n", "a.feature:1: Unsupported `Background`"),
        ):
            with self.subTest(text), self.assertRaises(FileError) as caught:
                read_features("a.feature", text)
            self.assertIn(expected, str(caught.exception))


class TestOutput(unittest.TestCase):
    def test_results_and_log(self):
        results, log = read_output("a.feature", OUTPUT, read_features("a.feature", FEATURE).cases)
        self.assertEqual(results, {"First": ["pass"], "Row (<a>, <b>)": ["pass", "fail"]})
        self.assertEqual(log.rest, "")
        self.assertEqual(log.cases["First"], "Scenario: First\n  passed    Given the test case\nResult: passed")
        self.assertIn("Scenario: in the log\nResult: failed\n  HOOK-ERROR", log.cases["Row (<a>, <b>)"])

    def test_name_that_fits_two_scenarios(self):
        """The result would go to the wrong one."""
        cases = read_features("a.feature", "Scenario Outline: <x> ends\nScenario Outline: <x> never ends\n").cases
        self.assertEqual(read_output("a.feature", "Scenario: a ends\nResult: passed\n", cases)[0], {"<x> ends": ["pass"]})
        with self.assertRaises(FileError) as caught:
            read_output("a.feature", "Scenario: a never ends\nResult: passed\n", cases)
        self.assertIn("a.feature:2: Name of scenario fits that of line 1: `a never ends`", str(caught.exception))

    def test_other_output(self):
        """An error before the first scenario is the log of the program."""
        results, log = read_output("a.feature", "Traceback\n", read_features("a.feature", FEATURE).cases)
        self.assertEqual((results, log.rest, log.cases), ({}, "Traceback", {}))


class TestProgram(unittest.TestCase):
    def report(self, *result):
        with tempfile.TemporaryDirectory() as tmp:
            source, out, path = (os.path.join(tmp, name) for name in ("a.feature", "a.kdl", "result"))
            with open(source, "w", encoding="utf-8") as f:
                f.write(FEATURE)
            if result:
                write_result(path, Result("a", result[0], 1.0, result[1].encode()))
            subprocess.run([sys.executable, os.path.join(HERE, "features.py"), "--root", tmp, "--source", source,
                            "--out", out, "--result", *([path] if result else [])], check=True)
            with open(out, encoding="utf-8") as f:
                return f.read()

    def results(self, *result):
        return [word for word in self.report(*result).split() if word.startswith("result=")]

    def test_results(self):
        self.assertEqual(self.results(1, OUTPUT), ["result=pass", "result=fail"])
        # Without behave
        self.assertEqual(self.results(), ["result=none", "result=none"])
        # behave ends before the first scenario, or after it
        self.assertEqual(self.results(1, "Traceback\n"), ["result=fail", "result=fail"])
        self.assertEqual(self.results(0, OUTPUT.split("Scenario: Row")[0]), ["result=pass", "result=none"])

    def test_report(self):
        text = self.report(1, OUTPUT)
        self.assertIn('program a on=simulation {', text)
        self.assertIn('case "First" result=pass at="a.feature:4" {\n        verifies "nffw-a-1@1"', text)
        self.assertIn('text "Scenario: First\\n', text)


if __name__ == "__main__":
    unittest.main()
