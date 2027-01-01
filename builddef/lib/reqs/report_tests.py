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
Tests for report.py: the counts, the gaps, the lists and the marks of the page.

Run with:
    python3 -I builddef/lib/reqs/report_tests.py
"""

import os
import re
import subprocess
import sys
import tempfile
import unittest
from html.parser import HTMLParser

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from cases import EarlierRun  # noqa: E402
from kdl import format_nodes, parse_kdl  # noqa: E402
from report import Report  # noqa: E402
from verify import Board, Environment, Evidence, ProgramLog, Verifier  # noqa: E402

MASTER = """\
master format=1
part product prefix=nffw at="s.md:1"
part product prefix=nffwd at="d.md:1"
part common-library in=product prefix=nffwlib at="l.md:1"
part common-library in=product prefix=nffwlibd at="e.md:1"
requirement nffw-sys-1 rev=2 part=product at="s.md:2" chapter="Start" {
    title "A <b>"
    text "Text & more"
    need "Words of the user" from="x#1"
    proposal "Words of the author" from="x#2"
    test on=board
    design "nffwd-des-1@3" meets=2 at="d.md:2" title="Decision"
}
requirement nffw-sys-2 rev=1 part=product at="s.md:9" chapter="Stop" {
    title "Second"
    text "Text"
    problem "x#3"
    inspection "Look"
    design "nffwd-des-1@3" meets=1 at="d.md:2" title="Decision"
}
requirement nffwlib-low-1 rev=1 part=common-library at="l.md:2" chapter="" {
    title "Lower"
    text "Text"
    derived "nffwd-des-1@3" {
        reason "Because"
    }
    test "Try" on=computer
    design "nffwlibd-des-1@1" meets=1 at="d.md:5" title="Other"
}
assumption nffwd-asm-1 rev=1 part=product at="d.md:7" chapter="" {
    title "Assumed"
    text "Text"
    owner "Product"
    allocated "nffwd-des-1@3"
}
"""


def page(master=MASTER, evidence=None):
    nodes = parse_kdl("master.kdl", master)
    return Report(Verifier(nodes, evidence or {}).summary("abc")).page()


def case(checked, result="pass", on="computer", board="b1"):
    return Evidence("case_1", result, Board(board) if on == "board" else Environment(on), checked, "t.c:1")


class Balance(HTMLParser):
    """Checks that each element is closed in the right order."""

    VOID = ("meta", "br", "input")

    def __init__(self):
        super().__init__()
        self.stack = []

    def handle_starttag(self, tag, attrs):
        if tag not in self.VOID:
            self.stack.append(tag)

    def handle_endtag(self, tag):
        assert self.stack and self.stack[-1] == tag, f"{tag} closes {self.stack[-1:]}"
        self.stack.pop()


class TestPage(unittest.TestCase):
    def entry_of(self, text, name):
        """Returns a requirement in the list of its part."""
        return re.search(rf'<section id="{name}">(.*?)</section>', text, re.DOTALL)[1]

    def test_html(self):
        text = page(evidence={"nffwlib-low-1": [case(1)]})
        parser = Balance()
        parser.feed(text)
        self.assertEqual(parser.stack, [])
        ids = re.findall(r' id="([^"]+)"', text)
        self.assertEqual(len(ids), len(set(ids)))
        for target in re.findall(r'href="#([^"]+)"', text):
            self.assertIn(target, ids)

    def test_page_needs_no_other_file(self):
        """The tree is a page beside it, and only a link leads there."""
        text = page()
        self.assertEqual(re.findall(r"src=|url\(|<link|@import|https?:", text), [])
        self.assertEqual({t.partition("#")[0] for t in re.findall(r'href="([^"]*)"', text)}, {"", "tree.html", "changes.html"})

    def test_text_is_escaped(self):
        self.assertIn("A &lt;b&gt;", page())
        self.assertIn("Text &amp; more", page())

    def test_coverage(self):
        text = page(evidence={"nffwlib-low-1": [case(1)]})
        self.assertIn("System, 2 requirements", text)
        library = text[text.index("Common library, 1 requirement<"):text.index('id="gaps"')]
        self.assertEqual(re.findall(r'class="num">(.*?)<', library), ["1 of 1"] * 4)

    def test_part_without_a_design_document(self):
        """Its steps of the design have no number, and one line names it. Nothing else is a gap."""
        design = '    design "nffwlibd-des-1@1" meets=1 at="d.md:5" title="Other"\n'
        evidence = {"nffwlib-low-1": [case(1)]}
        without = page(MASTER.replace(design, ""), evidence)
        library = without[without.index("Common library, 1 requirement<"):without.index('id="gaps"')]
        self.assertEqual(re.findall(r'class="num[^>]*>(.*?)<', library), ["no design document"] * 2 + ["1 of 1"] * 2)
        line = "△ Common library: no design document for its 1 requirement<"
        self.assertEqual(without.count(line), 1)
        self.assertNotIn("not finished", without)
        self.assertNotIn("Common library: requirements without a design decision", without)
        # An open point is a gap of its own, and no missing decision
        opened = page(MASTER.replace(design, '    open "Limit"\n'), evidence)
        self.assertIn("△ not finished: gap in the design", self.entry_of(opened, "nffwlib-low-1"))

        self.assertNotIn("no design document", page(evidence=evidence))

    def rows(self, text):
        table = re.search(r'<table class="overview">(.*?)</table>', text, re.DOTALL)[1]
        return [re.sub(r"(<[^>]*>)+", "|", row).strip("|").split("|")
                for row in re.findall(r"<tr>(.*?)</tr>", table)]

    def test_overview(self):
        """Each requirement is in one column of its part."""
        master = MASTER.replace('test "Try" on=computer', 'test "Try" on=board')
        text = page(master, {"nffw-sys-1": [case(2, on="board")], "nffwlib-low-1": [case(1, "none", "board")]})
        self.assertEqual(self.rows(text), [
            ["Part", "Verified", "Waits for a board", "Open", "Requirements"],
            ["System", "1", "0", "1", "2"],
            ["Common library", "0", "1", "0", "1"],
            ["All", "1", "1", "1", "3"],
        ])
        self.assertLess(text.index('class="overview"'), text.index("<h2"))

    def test_overview_shows_failures(self):
        text = page(evidence={"nffw-sys-1": [case(1, on="board")], "nffwlib-low-1": [case(1, "fail")]})
        self.assertEqual(self.rows(text), [
            ["Part", "Verified", "Waits for a board", "Open", "Failed or outdated", "Requirements"],
            ["System", "0", "0", "1", "1", "2"],
            ["Common library", "0", "0", "0", "1", "1"],
            ["All", "0", "0", "1", "2", "3"],
        ])
        self.assertIn("Failed: 1<", text)
        self.assertIn("Outdated: 1<", text)

    def test_board_without_result(self):
        master = MASTER.replace('test "Try" on=computer', 'test "Try" on=board')
        evidence = [case(1, on="board"), case(1, "none", "board", "b2")]
        text = page(master, {"nffwlib-low-1": evidence})
        self.assertIn("◌ waits for a board: b2</b>", self.entry_of(text, "nffwlib-low-1"))
        self.assertIn("Waits for a board: 1<", text)
        self.assertIn("Test case on board <code>b2</code> <code>case_1</code>, not run, for @1", text)
        self.assertIn("Missing: test on board <code>b2</code>, not run for this commit", text)

    def test_earlier_run(self):
        master = MASTER.replace('test "Try" on=computer', 'test "Try" on=board')
        text = page(master, {"nffwlib-low-1": [case(1, EarlierRun("0123456789" * 4, "pass"), "board")]})
        line = "Test on board <code>b1</code>: not run for this commit, passed with <code>01234567</code>"
        self.assertIn(f'<p class="note">{line}</p>', text)
        self.assertIn("◌ waits for a board: b1</b>", self.entry_of(text, "nffwlib-low-1"))
        self.assertIn("<code>case_1</code>, not run, passed with <code>01234567</code>, for @1", text)

    def test_boards_of_the_results(self):
        self.assertIn("Boards with results for this commit: none.</p>", page())
        ran, waits = case(1, on="board"), case(1, "none", "board", "b2")
        earlier = case(1, EarlierRun("0123456789" * 4, "pass"), "board", "b3")
        text = page(evidence={"nffwlib-low-1": [ran, waits, earlier]})
        self.assertIn("Boards with results for this commit: <code>b1</code>. No run: <code>b2</code>. "
                      "Earlier run with <code>01234567</code>: <code>b3</code>.</p>", text)

    def test_marks(self):
        for evidence, mark in (
            ([], "○ open"),
            ([case(1)], "✓ verified"),
            ([case(1, "fail")], "✗ failed: computer"),
        ):
            with self.subTest(mark=mark):
                text = page(evidence={"nffwlib-low-1": evidence})
                self.assertIn(mark, self.entry_of(text, "nffwlib-low-1"))
        self.assertIn("↻ outdated", page(evidence={"nffw-sys-1": [case(1, on="board")]}))

    def test_mark_names_where_a_test_failed(self):
        """A board without a failure, and a failed test for an old revision, are not in the mark."""
        master = MASTER.replace('test "Try" on=computer', 'test "Try" on=board')
        fails = [case(1, "fail", "board", "b1"), case(1, "fail", "board", "b1"), case(1, on="board", board="b2"),
                 case(1, "none", "board", "b3")]
        for more, where in (
            ([], "b1"),
            ([case(1, "fail", "board", "b4")], "b1, b4"),
            ([case(1, "fail")], "b1, computer"),
        ):
            with self.subTest(where=where):
                text = page(master, {"nffwlib-low-1": [*fails, *more]})
                self.assertIn(f"✗ failed: {where}</b>", self.entry_of(text, "nffwlib-low-1"))
        text = page(evidence={"nffw-sys-1": [case(1, "fail", "board", "b1"), case(2, "fail", "board", "b2")]})
        self.assertIn("✗ failed: b2</b>", self.entry_of(text, "nffw-sys-1"))

    def test_log_is_folded(self):
        computer = Environment("computer")
        rest = ProgramLog("a_test", computer, "one run")
        evidence = [Evidence("case_1", "fail", computer, 1, "t.c:1", log="a < b\n\nc", program_log=rest),
                    Evidence("case_2", "pass", computer, 1, "t.c:9", program_log=rest)]
        text = page(evidence={"nffwlib-low-1": evidence})
        self.assertIn('<details class="log"><summary>Test case on computer <code>case_1</code>, failed, for @1: t.c:1</summary>'
                      "<pre>a &lt; b\n\nc</pre></details>", text)
        self.assertIn('<div class="note">Test case on computer <code>case_2</code>, passed, for @1: t.c:9, no log</div>', text)
        # Once for the program, and not for each of its cases
        self.assertEqual(text.count("<pre>one run</pre>"), 1)
        self.assertIn("Log of <code>a_test</code> on computer outside of its test cases</summary>", text)

    def test_scenario_shows_its_text(self):
        """Before the tests in code, and also without a run."""
        on = Environment("simulation")
        for result, log, line in (("pass", "ok", '<details class="log"><summary>Scenario on simulation, passed, for @1: '
                                                 "s.feature:4</summary><pre>ok</pre></details>"),
                                  ("none", "", "Scenario on simulation, not run, for @1: s.feature:4")):
            with self.subTest(result=result):
                scenario = Evidence("It stops", result, on, 1, "s.feature:4", text="Scenario: It stops\n  Given <a>", log=log)
                text = self.entry_of(page(evidence={"nffwlib-low-1": [case(1), scenario]}), "nffwlib-low-1")
                shown = f'<pre class="scenario">Scenario: It stops\n  Given &lt;a&gt;</pre>{line}</div>'
                self.assertIn(shown, text)
                self.assertLess(text.index(shown), text.index("Test case on computer"))

    def test_text_of_scenario_is_there_once(self):
        """Above its results on the computer and on each board, also with another scenario in the reports between."""
        def scenario(name, where):
            return Evidence(name, "pass", where, 1, "s.feature:4", text=f"Scenario: {name}", log="ok")

        places = [Environment("simulation"), Board("b1"), Board("b2")]
        evidence = [scenario(name, where) for where in places for name in ("A", "B")]
        text = self.entry_of(page(evidence={"nffwlib-low-1": evidence}), "nffwlib-low-1")
        first, second = (text.index(f'<pre class="scenario">Scenario: {name}</pre>') for name in ("A", "B"))
        self.assertEqual(text.count('<pre class="scenario">'), 2)
        for part in (text[first:second], text[second:]):
            found = [part.index(f"Scenario{where}, passed") for where in
                     (" on simulation", " on board <code>b1</code>", " on board <code>b2</code>")]
            self.assertEqual(found, sorted(found))

    def test_case_without_a_run_has_no_word_about_a_log(self):
        text = page(evidence={"nffwlib-low-1": [case(1, "none", "board")]})
        self.assertNotIn("no log", text)

    def test_inspection_is_no_forgotten_test(self):
        text = page()
        self.assertIn("○ open, by inspection only", self.entry_of(text, "nffw-sys-2"))
        self.assertNotIn("by inspection only", self.entry_of(text, "nffw-sys-1"))
        self.assertIn("Open requirements, by inspection only: 1", text)

    def test_open_requirement_has_the_reason(self):
        def listed(text):
            return text[text.index(">Open: "):text.index('id="parts"')]

        opened = MASTER.replace('test "Try" on=computer', 'test "Try" on=computer\n    open "Limit"')
        opened = opened.replace('title="Decision"', 'title="Decision" { open "Time"; }')
        text = listed(page(opened))
        self.assertIn(">Open: 3<", text)
        for line in ("Test on board: no test names it", "Inspection: no result is stored. Intended: Look",
                     "Test on computer: no test names it. Intended: Try", "Not defined: Limit"):
            self.assertEqual(text.count(f'<p class="note">{line}</p>'), 1, line)
        self.assertEqual(len(re.findall("Not defined in <a [^>]*><code>nffwd-des-1</code></a>: Time", text)), 2)
        # A verified requirement is not in the list, also with an open point
        self.assertNotIn("Limit", listed(page(opened, {"nffwlib-low-1": [case(1)]})))

    def part_of(self, text, name):
        """Returns the list of one part."""
        return re.search(rf'<details id="part-{name}">(.*?)</details>', text, re.DOTALL)[1]

    def test_each_requirement_is_in_the_list_of_its_part(self):
        text = page(evidence={"nffwlib-low-1": [case(1)]})
        product, library = self.part_of(text, "product"), self.part_of(text, "common-library")
        self.assertEqual(re.findall(r'<section id="(.*?)"><p><a href="tree.html#\1">', product), ["nffw-sys-1", "nffw-sys-2"])
        self.assertEqual(re.findall(r'<section id="(.*?)"><p><a href="tree.html#\1">', library), ["nffwlib-low-1"])
        self.assertIn("<summary>System: 2 requirements</summary>", product)
        self.assertEqual(re.findall("<h3>(.*?)</h3>", product), ["Start", "Stop"])
        for line in ("<p>Text &amp; more</p>", '<b class="none">○ open</b>', "Intended test on board",
                     '<b class="open">Missing: no test names it</b>'):
            self.assertIn(line, product)
        self.assertIn("✓ verified", library)
        self.assertIn("Test case on computer <code>case_1</code>, passed, for @1: t.c:1, no log", library)
        self.assertNotIn("Missing", library)
        # The table leads to the lists
        self.assertIn('<a href="#part-common-library">Common library</a>', text)

    def test_missing_test_is_named(self):
        """Each of two methods in one environment has its own line."""
        two = MASTER.replace('    test on=board', '    test "One" on=board\n    test "Two" on=board')
        text = page(two)
        waiting = text[text.index(">Open: "):text.index('id="parts"')]
        for name in ("One", "Two"):
            self.assertIn(f"Test on board: no test names it. Intended: {name}<", waiting)
        lines = re.findall(r'class="note">(.*?)</div>', self.part_of(text, "product"))
        missing = '<b class="open">Missing: no test names it</b>'
        self.assertEqual(lines[:4], ["Intended test on board: One", missing, "Intended test on board: Two", missing])
        # Both wait for the same run
        ran = page(two, {"nffw-sys-1": [case(2, "none", "board")]})
        self.assertEqual(self.part_of(ran, "product").count("Missing: test on board <code>b1</code>"), 1)
        self.assertIn("◌ waits for a board: b1</b>", self.entry_of(ran, "nffw-sys-1"))

    def test_states_have_one_name(self):
        """The table, the lists and the marks use the same words."""
        text = page(evidence={"nffw-sys-1": [case(1, on="board")]})
        for state in ("Verified", "Open"):
            self.assertIn(state, self.rows(text)[0])
        self.assertIn(">Outdated: 1<", text)
        self.assertIn("↻ outdated", self.entry_of(text, "nffw-sys-1"))
        self.assertNotIn("not verified", text)
        self.assertNotIn("not tested", text)

    def test_verified_with_a_gap_is_not_finished(self):
        opened = MASTER.replace('test "Try" on=computer', 'test "Try" on=computer\n    open "Limit"')
        text = page(opened, {"nffwlib-low-1": [case(1)]})
        self.assertIn("✓ verified", self.entry_of(text, "nffwlib-low-1"))
        self.assertIn("△ not finished: gap in the design", self.entry_of(text, "nffwlib-low-1"))
        self.assertIn("△ Not finished, gap in the design or below: 1 verified requirement<", text)
        self.assertIn("Verified requirements with a gap in the design or below: 1", text)
        self.assertIn("△ gap below", self.entry_of(text, "nffw-sys-1"))
        self.assertNotIn("not finished", page(evidence={"nffwlib-low-1": [case(1)]}))

    def test_link_to_another_subproject(self):
        line = 'unchecked "nftool-a-1@1" from=nffwd-des-1 link=meets at="d.md:9"\n'
        text = page(MASTER.replace("requirement nffw-sys-1", line + "requirement nffw-sys-1"))
        self.assertIn("Links to another subproject, not checked: 1", text)
        self.assertIn("nftool-a-1@1", text)


class TestProgram(unittest.TestCase):
    def test_program(self):
        with tempfile.TemporaryDirectory() as directory:
            source, out = os.path.join(directory, "summary.kdl"), os.path.join(directory, "report.html")
            with open(source, "w", encoding="utf-8") as f:
                f.write(format_nodes(Verifier(parse_kdl("master.kdl", MASTER)).summary("abc")))
            program = [sys.executable, "-I", os.path.join(_HERE, "report.py"), "--out", out, "--summary"]
            process = subprocess.run([*program, source], capture_output=True, text=True)
            self.assertEqual((process.returncode, process.stderr), (0, ""))
            with open(out, encoding="utf-8") as f:
                self.assertIn("Commit <code>abc</code>", f.read())
            with open(source, "w", encoding="utf-8") as f:
                f.write(MASTER)
            process = subprocess.run([*program, source], capture_output=True, text=True)
            self.assertEqual(process.returncode, 1)
            self.assertIn("Missing `summary` as first line", process.stderr)


if __name__ == "__main__":
    unittest.main()
