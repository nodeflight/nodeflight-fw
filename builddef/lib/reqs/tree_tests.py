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
Tests for tree.py: the items of the tree, their links and the switches.

Run directly, or as part of the unit test suite by `ninja test`.
"""

import os
import re
import subprocess
import sys
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from kdl import format_nodes, parse_kdl  # noqa: E402
from report import Report  # noqa: E402
from report_tests import MASTER, Balance, case  # noqa: E402
from tree import Tree  # noqa: E402
from verify import Environment, Evidence, Verifier  # noqa: E402

# The second decision also leads to the lower requirement
TWO_SOURCES = MASTER.replace(
    'design "nffwd-des-1@3" meets=1 at="d.md:2" title="Decision"',
    'design "nffwd-des-2@1" meets=1 at="d.md:3" title="Another"',
).replace('        reason "Because"\n    }', '        reason "Because"\n    }\n    allocated "nffwd-des-2@1"')


def summary(master=MASTER, evidence=None):
    return Verifier(parse_kdl("master.kdl", master), evidence or {}).summary("abc")


def page(master=MASTER, evidence=None):
    return Tree(summary(master, evidence)).page()


class TestPage(unittest.TestCase):
    def line_of(self, text, name):
        """Returns the line of an item that the tree shows completely."""
        return re.search(rf'<details class="\w+" id="{name}" open><summary[^>]*>(.*?)</summary>', text)[1]

    def test_html(self):
        for master in (MASTER, TWO_SOURCES):
            text = page(master, {"nffwlib-low-1": [case(1)]})
            parser = Balance()
            parser.feed(text)
            self.assertEqual(parser.stack, [])
            ids = re.findall(r' id="([^"]+)"', text)
            self.assertEqual(len(ids), len(set(ids)))
            for target in re.findall(r'href="#([^"]+)"', text):
                self.assertIn(target, ids)
            # Each link of the report leads to an item
            for target in re.findall(r'href="tree.html#([^"]+)"', Report(summary(master)).page()):
                self.assertIn(target, ids)

    def test_page_needs_no_other_file(self):
        text = page()
        self.assertEqual(re.findall(r"src=|url\(|<link|@import|https?:", text), [])
        self.assertEqual(re.findall(r'href="([^#].*?)"', text), ["report.html"])

    def test_everything_is_shown_without_script(self):
        """Only the script folds the tree, hides the two groups, and shows their switches."""
        text = page()
        nodes = text[text.index('<div id="nodes">'):text.index("<script>")]
        self.assertEqual(nodes.count("<details"), len(re.findall("<details[^>]* open>", nodes)))
        self.assertNotIn("switched", nodes)
        self.assertNotIn("hidden", nodes)
        self.assertIn('<p id="controls" hidden>', text)

    def test_switches(self):
        """Each has its lines, and no other line of an item belongs to one."""
        text = page(evidence={"nffwlib-low-1": [case(1)]})
        need = re.findall(r'<div class="note need">(.*?)</div>', text)
        self.assertEqual(need, ["Need: “Words of the user” x#1", "Proposal, approved in x#2: Words of the author",
                                "Problem: x#3"])
        tests = re.findall(r'<div class="note tests">(.*?)</div>', text)
        self.assertEqual(tests, [
            "Intended test on board", '<b class="open">Missing: no test names it</b>',
            "Intended test on computer: Try", "Test case on computer <code>case_1</code>, passed, for @1: t.c:1, no log",
            "Intended inspection: Look", '<b class="open">Missing: no result is stored</b>',
        ])
        others = " ".join(re.findall(r'<div class="note">(.*?)</div>', text))
        self.assertIsNone(re.search("[Tt]est|Need|inspection", others))
        self.assertIn("✓ verified", self.line_of(text, "nffwlib-low-1"))

    def test_log_opens_only_with_a_click(self):
        text = page(evidence={"nffwlib-low-1": [Evidence("case_1", "pass", Environment("computer"), 1, "t.c:1", log="x")]})
        self.assertIn('<div class="note tests"><details class="log"><summary>Test case', text)
        self.assertIn("'details:not(.log)'", text)

    def test_tree(self):
        text = page()
        self.assertIn("<h3>Start</h3>", text)
        self.assertIn('Also for <a href="#nffw-sys-2"><code>nffw-sys-2</code></a>', text)
        self.assertIn("Common library, derived", self.line_of(text, "nffwlib-low-1"))
        self.assertIn("System, assumption, allocated", self.line_of(text, "nffwd-asm-1"))
        self.assertIn("Owner: Product", text)

    def test_requirement_is_complete_once(self):
        """Below another decision it is a line with a link, and the reason of that link."""
        text = page(TWO_SOURCES)
        self.assertEqual(text.count("<code>nffwlib-low-1@1</code>"), 2)
        again = re.search(r'<div class="low"><p><a href="#nffwlib-low-1">.*?</div>', text, re.DOTALL)[0]
        self.assertIn("Common library, allocated", again)
        self.assertNotIn("Because", again)
        self.assertNotIn("<p>Text</p>", again)
        self.assertEqual(text.count('Also from <a href="#nffwd-des-2"><code>nffwd-des-2</code></a>'), 1)
        self.assertNotIn("Also from", page())

    def test_decision_has_its_text(self):
        text = page(MASTER.replace('title="Decision"', 'title="Decision" { text "One & all"; }'))
        self.assertIn("<p>One &amp; all</p>", text)

    def test_open_point_of_a_decision(self):
        text = page(MASTER.replace('title="Decision"', 'title="Decision" { open "Limit"; }'))
        self.assertIn("△ open point", self.line_of(text, "nffwd-des-1"))
        self.assertIn("Not defined: Limit", text)

    def test_decision_for_an_old_revision(self):
        text = page(MASTER.replace("meets=2", "meets=1"))
        self.assertIn("↻ checked for @1", self.line_of(text, "nffwd-des-1"))
        self.assertEqual(text.count("Gap: no design decision"), 1)

    def test_part_without_a_design_document_has_no_gap(self):
        design = '    design "nffwlibd-des-1@1" meets=1 at="d.md:5" title="Other"\n'
        self.assertNotIn("Gap: no design decision", page(MASTER.replace(design, "")))
        self.assertNotIn("Gap: no design decision", page(MASTER.replace(design, '    open "Limit"\n')))

    def test_item_without_one_above_is_shown(self):
        other = MASTER.replace('derived "nffwd-des-1@3"', 'derived "x-a-1@3"')
        text = page(other.replace('allocated "nffwd-des-1@3"', 'allocated "x-a-1@3"'))
        below = text[text.index("Without a requirement above"):]
        for name in ("nffwlib-low-1", "nffwd-asm-1"):
            self.assertIn(name, self.line_of(below, name))
        self.assertNotIn("Without a requirement above", page())


class TestProgram(unittest.TestCase):
    def test_program(self):
        with tempfile.TemporaryDirectory() as directory:
            source, out = os.path.join(directory, "summary.kdl"), os.path.join(directory, "tree.html")
            with open(source, "w", encoding="utf-8") as f:
                f.write(format_nodes(summary()))
            program = [sys.executable, "-I", os.path.join(_HERE, "tree.py"), "--out", out, "--report", "other.html"]
            process = subprocess.run([*program, "--summary", source], capture_output=True, text=True)
            self.assertEqual((process.returncode, process.stderr), (0, ""))
            with open(out, encoding="utf-8") as f:
                self.assertIn('<a href="other.html">Report</a>', f.read())


if __name__ == "__main__":
    unittest.main()
