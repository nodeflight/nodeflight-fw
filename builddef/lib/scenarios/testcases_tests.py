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

"""Tests for testcases.py, and the load of its netlist for the boards on this computer."""

import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path[:0] = [HERE, os.path.join(ROOT, "scenarios"), os.path.join(ROOT, "tools")]
from device import Native  # noqa: E402
from testcases import FileError, join  # noqa: E402

FEATURE = '''Feature: F

  {tag}
  Scenario: {name}
    Given the test case
      """
      begin {name}
      sch {schedule} 1
      mod - sch_decim fast {schedule} 1
      end {name}
      """
'''


def feature(name, schedule, tag="@board"):
    return FEATURE.format(name=name, schedule=schedule, tag=tag)


class TestJoin(unittest.TestCase):
    def test_only_scenarios_for_boards(self):
        text = join({"a.feature": feature("a", "x"), "b.feature": feature("b", "x", "@fixture"),
                     "c.feature": feature("c", "y")})
        self.assertEqual(text, "# a.feature:4\nbegin a\nsch x 1\nmod - sch_decim fast x 1\nend a\n\n"
                               "# c.feature:4\nbegin c\nsch y 1\nmod - sch_decim fast y 1\nend c\n")

    def test_errors(self):
        for features, message in (
            ({"a.feature": feature("a", "x"), "b.feature": feature("b", "x")}, "b.feature:4: Dup name `sch x`, also in a.feature:4"),
            ({"a.feature": feature("a", "<x>")}, "a.feature:4: Missing netlist for boards, or netlist with columns"),
            ({"a.feature": "@board\nScenario: A\n"}, "a.feature:2: Missing netlist for boards"),
        ):
            with self.subTest(message):
                with self.assertRaises(FileError) as caught:
                    join(features)
                self.assertIn(message, str(caught.exception))


class TestProgram(unittest.TestCase):
    def test_tag_in_file_that_no_board_runs(self):
        with tempfile.TemporaryDirectory() as root:
            path = os.path.join(root, "a.feature")
            for tag, status, message in (("@board", 1, "a.feature:1: Tag @board in file that no board runs"),
                                         ("@fixture", 0, "")):
                with open(path, "w", encoding="utf-8") as file:
                    file.write(feature("a", "x", tag))
                process = subprocess.run(
                    [sys.executable, os.path.join(HERE, "testcases.py"), "--root", root, "--out",
                     os.path.join(root, "out"), "--boards", "--computer", path], capture_output=True, text=True)
                self.assertEqual(process.returncode, status, process.stderr)
                self.assertIn(message, process.stderr)


class TestLoad(unittest.TestCase):
    def test_netlist_of_boards(self):
        with open(os.path.join(ROOT, "out", "scenarios", "testcases.nfnet"), encoding="ascii") as file:
            netlist = file.read()
        device = Native("out/driver-tests/native/nodeflight")
        self.addCleanup(device.close)
        self.assertEqual(device.load(netlist), "complete")


if __name__ == "__main__":
    unittest.main()
