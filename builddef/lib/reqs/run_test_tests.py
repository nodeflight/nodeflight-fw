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
Tests for run_test.py: the marks in the source of a test, and the results in
the output of the program.

Run with:
    python3 -I builddef/lib/reqs/run_test_tests.py
"""

import os
import subprocess
import sys
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from entries import FileError  # noqa: E402
from kdl import format_nodes  # noqa: E402
from run_test import find_cases, report  # noqa: E402

# The mark in two parts, so that this file has none
AT = "@" + "verifies"

C_SOURCE = f"""\
static const char *text = "/* {AT} nffw-a-9@1 */";

/* One.
 * {AT} nffw-a-1@2
 * {AT} nffw-a-2@1
 */
TEST t_table(
    int x)
{{
}}

TEST t_table_module(void)
{{
}}

// {AT} nffw-a-3@1
TEST t_last(void)
"""

PY_SOURCE = f"""\
class A(unittest.TestCase):
    # Text
    # {AT} nffw-a-1@1
    @decorated
    def test_one(self):
        x = "{AT} nothing"

    def test_two(self):
        pass

class B(unittest.TestCase):
    def test_one(self):
        pass
"""


def results(path, source, output, status=0):
    nodes = report(path, "computer", find_cases(path, source), lambda: (status, output))
    return {str(c.args[0]): c.props["result"] for n in nodes[1:] for c in n.children}


class TestMarks(unittest.TestCase):
    def test_c(self):
        self.assertEqual(
            [(c.name, c.line, c.links) for c in find_cases("t.c", C_SOURCE)],
            [
                ("t_table", 7, ("nffw-a-1@2", "nffw-a-2@1")),
                ("t_table_module", 12, ()),
                ("t_last", 17, ("nffw-a-3@1",)),
            ],
        )

    def test_python(self):
        self.assertEqual(
            [(c.name, c.line, c.links) for c in find_cases("t.py", PY_SOURCE)],
            [("A.test_one", 5, ("nffw-a-1@1",)), ("A.test_two", 8, ()), ("B.test_one", 12, ())],
        )

    def test_errors(self):
        for source, message in (
            (f"/* {AT} nffw-a-1@1 */\n\nTEST t(void)\n", "t.c:1: Mark `@verifies` without test case directly below"),
            (f"/* {AT} nffw-a-1@1 */\nint x;\n", "t.c:1: Mark `@verifies` without test case"),
            (f"/* {AT} nffw-a-1 */\nTEST t(void)\n", "t.c:1: Invalid mark"),
            (f"/* {AT} */\nTEST t(void)\n", "t.c:1: Invalid mark"),
        ):
            with self.subTest(source=source):
                with self.assertRaises(FileError) as cm:
                    find_cases("t.c", source)
                self.assertIn(message, str(cm.exception))


class TestResults(unittest.TestCase):
    def test_c(self):
        output = "* Suite s:\nlog\nPASS t_table: \nPASS t_table_module_x: \nSKIP t_last: \n"
        self.assertEqual(
            results("t.c", C_SOURCE, output), {"t_table": "pass", "t_table_module": "pass", "t_last": "skip"}
        )

    def test_worst_of_several_runs(self):
        output = "PASS t_table: \nFAIL t_table: x (t.c:9)\nPASS t_table: \nPASS t_last_a: \nSKIP t_last_b: \n"
        self.assertEqual(results("t.c", C_SOURCE, output, 1), {"t_table": "fail", "t_table_module": "fail",
                                                               "t_last": "skip"})

    def test_crash_fails_every_case(self):
        found = results("t.c", C_SOURCE, "PASS t_table: \n", -11)
        self.assertEqual(set(found.values()), {"fail"})

    def test_python(self):
        output = """\
test_one (__main__.A.test_one)
Text ... printed
ok
test_two (__main__.A.test_two) ... skipped 'no'
test_one (__main__.B.test_one) ... FAIL

======================================================================
FAIL: test_one (__main__.A.test_one)
"""
        self.assertEqual(
            results("t.py", PY_SOURCE, output, 1), {"A.test_one": "pass", "A.test_two": "skip", "B.test_one": "fail"}
        )

    def test_marked_case_has_to_run(self):
        with self.assertRaises(FileError) as cm:
            results("t.c", C_SOURCE, "PASS t_table: \n")
        self.assertIn("t.c:17: Marked test case not run: `t_last`", str(cm.exception))

    def test_program_without_mark_is_not_run(self):
        nodes = report("t.c", "computer", find_cases("t.c", "TEST t(void)\n"), lambda: self.fail("Test was run"))
        self.assertEqual(format_nodes(nodes), "report format=1\n")


class TestProgram(unittest.TestCase):
    def test_unittest(self):
        """The real output of unittest, with a passed, a failed and a skipped case and a failed subtest."""
        source = f"""\
import sys
import unittest
class A(unittest.TestCase):
    # {AT} nffw-a-1@1
    def test_good(self):
        print("printed", file=sys.stderr)
    def test_bad(self):
        self.fail("x")
    @unittest.skip("later")
    def test_skip(self):
        pass
    def test_sub(self):
        \"\"\"Text of the test.\"\"\"
        for i in range(3):
            with self.subTest(i=i):
                self.assertNotEqual(i, 0)
unittest.main()
"""
        with tempfile.TemporaryDirectory() as root:
            with open(os.path.join(root, "a_tests.py"), "w", encoding="utf-8") as f:
                f.write(source)
            program = os.path.join(root, "a_tests")
            with open(program, "w", encoding="utf-8") as f:
                f.write(f'#!/bin/sh\nexec "{sys.executable}" "{program}.py" "$@"\n')
            os.chmod(program, 0o755)
            out = os.path.join(root, "out", "r.kdl")
            command = [sys.executable, "-I", os.path.join(_HERE, "run_test.py"), "--root", root, "--program", program]
            process = subprocess.run(
                [*command, "--source", program, "--on", "simulation", "--out", out], capture_output=True, text=True
            )
            self.assertEqual((process.returncode, process.stderr), (0, ""))
            with open(out, encoding="utf-8") as f:
                text = f.read()
        self.assertIn('program "a_tests" on=simulation {', text.replace("program a_tests", 'program "a_tests"'))
        for name, result in (("good", "pass"), ("bad", "fail"), ("skip", "skip"), ("sub", "fail")):
            self.assertRegex(text, rf'case "?A\.test_{name}"? result={result} ')


if __name__ == "__main__":
    unittest.main()
