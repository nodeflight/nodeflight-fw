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
Tests for compare.py, and for its section in the page of report.py.

Run with:
    python3 -I builddef/lib/reqs/compare_tests.py
"""

import os
import subprocess
import sys
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from compare import Comparison  # noqa: E402
from kdl import format_nodes, parse_kdl  # noqa: E402
from report import Report  # noqa: E402
from verify import Environment, Evidence, Verifier  # noqa: E402
from view import Summary  # noqa: E402

MASTER = """\
master format=1
part product prefix=nffw at="s.md:1"
part product prefix=nffwd at="d.md:1"
part low in=product prefix=nffwl at="l.md:1"
requirement nffw-a-1 rev=1 part=product at="s.md:2" chapter="" {
    title "First"
    text "Old words"
    need "Wish" from="x#1"
    test "Try" on=computer
    design "nffwd-des-1@1" meets=1 at="d.md:2" title="Decision"
}
requirement nffwl-b-1 rev=1 part=low at="l.md:2" chapter="" {
    title "Lower"
    text "Text"
    derived "nffwd-des-1@1" {
        reason "Because"
    }
    test on=computer
}
"""

PASSED = {"nffw-a-1": [Evidence("case_1", "pass", Environment("computer"), 1, "t.c:1")]}


def summary(master=MASTER, evidence=None, commit="new"):
    return Verifier(parse_kdl("master.kdl", master), evidence or {}).summary(commit)


def compare(new, old=MASTER, old_evidence=None, new_evidence=None):
    before = Summary(summary(old, old_evidence, "old"))
    return Comparison(before, Summary(summary(new, new_evidence))).nodes()


def named(nodes, *names):
    return [n for n in nodes if n.name in names]


class TestComparison(unittest.TestCase):
    KINDS = ("added", "removed", "revised", "unrevised", "open-point", "relinked", "effect")

    def changes(self, new, **options):
        return [(n.name, n.args[0]) for n in named(compare(new, **options), *self.KINDS)]

    def test_no_change(self):
        nodes = compare(MASTER)
        self.assertEqual(nodes[0].props, {"format": 1, "from": "old", "to": "new"})
        self.assertEqual(self.changes(MASTER), [])

    def test_words_of_title_and_need_and_a_moved_line_are_no_change(self):
        new = MASTER.replace("First", "Other").replace("Wish", "Desire").replace("s.md:2", "s.md:9")
        self.assertEqual(self.changes(new), [])

    def test_added_and_removed(self):
        extra = MASTER + MASTER[MASTER.index("requirement nffwl"):].replace("b-1", "b-2")
        self.assertEqual(self.changes(extra), [("added", "nffwl-b-2")])
        self.assertEqual(self.changes(MASTER, old=extra), [("removed", "nffwl-b-2")])

    def test_change_without_a_new_revision(self):
        for old, new, field in (
            ("Old words", "New words", "text"),
            ('test "Try" on=computer', 'test "Try" on=board', "verification"),
            ('test "Try" on=computer', 'test "Another" on=computer', "verification"),
            ("Because", "Since", "reason"),
        ):
            with self.subTest(new=new):
                node, = named(compare(MASTER.replace(old, new)), "unrevised")
                self.assertEqual([c.args[0] for c in node.children], [field])

    def test_open_point_needs_no_new_revision(self):
        opened = MASTER.replace("Old words\"", "Old words\"\n    open \"Limit\"", 1)
        self.assertNotEqual(opened, MASTER)
        node, = named(compare(opened), "unrevised", "open-point")
        self.assertEqual((node.name, node.args), ("open-point", ["nffw-a-1"]))
        self.assertEqual([c.props for c in node.children], [{"before": "", "after": "Limit"}])
        # A changed text beside it is still one without a new revision
        node, = named(compare(opened.replace("Old words", "New words")), "unrevised", "open-point")
        self.assertEqual(node.name, "unrevised")

    def test_new_revision_names_what_is_not_checked(self):
        new = MASTER.replace("nffw-a-1 rev=1", "nffw-a-1 rev=2").replace("Old words", "New words")
        nodes = compare(new, old_evidence=PASSED, new_evidence=PASSED)
        node, = named(nodes, "revised")
        self.assertEqual((node.props["before"], node.props["after"]), (1, 2))
        self.assertEqual(node.children[0].props, {"before": "Old words", "after": "New words"})
        self.assertEqual([c.args[0] for c in named(node.children, "unchecked")], ["nffwd-des-1", "case_1"])
        effect, = named(nodes, "effect")
        self.assertEqual((effect.props["before"], effect.props["after"]), ("verified", "outdated"))
        self.assertEqual([(c.name, c.args[0]) for c in effect.children],
                         [("lost", "design"), ("lost", "closed"), ("lost", "lower"), ("lost", "passed")])

    def test_part_gets_a_design_document(self):
        new = MASTER.replace("part low in=product prefix=nffwl ", 'part low in=product prefix=nffwld at="e.md:1"\n'
                             "part low in=product prefix=nffwl ")
        new += MASTER[MASTER.index("requirement nffwl"):].replace("b-1", "b-2").replace(
            "    test on", '    design "nffwld-des-1@1" meets=1 at="e.md:2" title="Own"\n    test on')
        nodes = compare(new)
        steps = {s.args[0]: s.props for n in named(nodes, "part") if n.args[0] == "low" for s in n.children}
        self.assertEqual(steps["design"], {"after": 1})
        self.assertEqual(steps["closed"], {"after": 1})
        self.assertEqual(steps["passed"], {"before": 0, "after": 0})
        page = Report(summary(new), parse_kdl("c.kdl", format_nodes(nodes))).page()
        self.assertIn('<td>Design decision</td><td class="num">no design document</td><td class="num">1 of 2</td><td></td>',
                      page)

    def test_relinked(self):
        new = MASTER.replace('derived "nffwd-des-1@1"', 'derived "nffwd-des-2@1"')
        node = named(compare(new), "relinked")[0]
        self.assertEqual(node.children[0].props, {"before": "nffwd-des-1", "after": "nffwd-des-2"})

    def test_decision(self):
        new = MASTER.replace('design "nffwd-des-1@1"', 'design "nffwd-des-1@2"')
        node, = named(compare(new), "revised")
        self.assertEqual((node.args, node.props["kind"]), (["nffwd-des-1"], "design"))
        self.assertEqual([c.args[0] for c in node.children], ["nffwl-b-1"])
        new = MASTER.replace("nffwd-des-1", "nffwd-des-2")
        self.assertIn(("added", "nffwd-des-2"), self.changes(new))
        self.assertIn(("removed", "nffwd-des-1"), self.changes(new))

    def test_coverage_of_a_new_part(self):
        old = MASTER[:MASTER.index("requirement nffwl")].replace('part low in=product prefix=nffwl at="l.md:1"\n', "")
        low = next(n for n in named(compare(MASTER, old=old), "part") if n.args == ["low"])
        self.assertEqual((low.props["before"], low.props["after"]), (0, 1))

    def test_text_is_read_back_equal(self):
        text = format_nodes(compare(MASTER.replace("Old words", 'A \\"b\\"')))
        self.assertEqual(format_nodes(parse_kdl("comparison.kdl", text)), text)


class TestSection(unittest.TestCase):
    def test_page(self):
        new = MASTER.replace("nffw-a-1 rev=1", "nffw-a-1 rev=2").replace("Old words", "New words")
        nodes = compare(new, old_evidence=PASSED, new_evidence=PASSED)
        text = Report(summary(new, PASSED), nodes).page()
        for part in (
            '<a href="#changes">Changes</a>',
            "Changes from <code>old</code> to <code>new</code>",
            "New revision: 1",
            "@1 → @2 First",
            "Text before: Old words",
            "Text now: New words",
            "Not checked for the new revision: <code>nffwd-des-1</code>, <code>case_1</code>",
            "verified → evidence outdated",
            "▼ lost: Verified",
            "▼ 1 fewer",
            '<td rowspan="4">Low</td>',
        ):
            self.assertIn(part, text)

    def test_page_without_comparison(self):
        self.assertNotIn("changes", Report(summary()).page())


class TestProgram(unittest.TestCase):
    def test_programs(self):
        with tempfile.TemporaryDirectory() as directory:
            def path(name):
                return os.path.join(directory, name)

            for name in ("old", "new"):
                with open(path(name), "w", encoding="utf-8") as f:
                    f.write(format_nodes(summary(commit=name)))

            def run(program, *args):
                command = [sys.executable, "-I", os.path.join(_HERE, program), *args]
                process = subprocess.run(command, capture_output=True, text=True)
                self.assertEqual((process.returncode, process.stderr), (0, ""))

            run("compare.py", "--old", path("old"), "--new", path("new"), "--out", path("c"))
            run("report.py", "--summary", path("new"), "--comparison", path("c"), "--out", path("page"))
            with open(path("page"), encoding="utf-8") as f:
                self.assertIn("Changes from", f.read())


if __name__ == "__main__":
    unittest.main()
