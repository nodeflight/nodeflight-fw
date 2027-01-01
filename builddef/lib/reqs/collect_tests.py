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
Tests for blocks.py and collect.py: the blocks in a Markdown file, each check of
the items and links, and the master file.

Run with:
    python3 -I builddef/lib/reqs/collect_tests.py
"""

import os
import subprocess
import sys
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from blocks import ReqError, find_blocks  # noqa: E402
from collect import Collector, find_files  # noqa: E402
from kdl import format_nodes, parse_kdl  # noqa: E402

SYSTEM = """\
part nodeflight prefix=nffw
requirement safe-1 rev=2 {
    title "Permit"
    text "An output shall need a permit."
    need "Outputs need a permit." from="nodeflight-fw#1"
    test "With and without a permit." on=board
}
"""

DESIGN = """\
part nodeflight prefix=nffwd
design des-1 rev=1 {
    title "Output checks the permit"
    text "The output checks it in each run."
    meets "nffw-safe-1@2"
}
"""

DSHOT = """\
part dshot in=nodeflight prefix=nffwdshot
requirement safe-1 rev=1 {
    title "Stop"
    text "Without a permit, dshot shall send the stop command."
    allocated "nffwd-des-1@1"
    test on=computer
}
"""


def markdown(kdl):
    return f"# Title\n\n```kdl {{nfreq}}\n{kdl}```\n"


def collect(*files):
    collector = Collector("nffw")
    for number, kdl in enumerate(files):
        collector.add_file(f"{number}.md", markdown(kdl))
    collector.check()
    return collector


class TestBlocks(unittest.TestCase):
    def test_lines_are_those_of_the_file(self):
        blocks = find_blocks("a.md", "text\n\n```kdl {nfreq}\na 1\n\nb 2\n```\nend\n")
        self.assertEqual([(b.first, b.last) for b in blocks], [(3, 7)])
        self.assertEqual([(n.name, n.line) for n in blocks[0].nodes], [("a", 4), ("b", 6)])

    def test_chapter_is_the_last_heading(self):
        block = "```kdl {nfreq}\na\n```\n"
        text = f"# T\n{block}## A\n```\n## in a block\n```\n{block}### B \n{block}"
        self.assertEqual([b.chapter for b in find_blocks("a.md", text)], ["", "A", "B"])

    def test_other_blocks_are_skipped(self):
        text = "```kdl\na\n```\n````\n```kdl {nfreq}\nb\n```\n````\n~~~\n```kdl {nfreq}\nc\n```\n~~~\n"
        self.assertEqual(find_blocks("a.md", text), [])

    def test_errors(self):
        cases = {
            "```{nfreq}\na\n```\n": "a.md:1: Invalid tag of block",
            "```kdl{nfreq}\na\n```\n": "a.md:1: Invalid tag of block",
            "- x\n\n  ```kdl {nfreq}\n  a\n  ```\n": "a.md:3: Invalid tag of block",
            "\n```kdl {nfreq}\na\n": "a.md:2: Missing end of block",
            '\n```kdl {nfreq}\na "b\n```\n': "a.md:3: Unterminated string",
        }
        for text, message in cases.items():
            with self.subTest(message=message, text=text):
                with self.assertRaises(ReqError) as cm:
                    find_blocks("a.md", text)
                self.assertIn(message, str(cm.exception))

    def test_block_without_end_hides_no_requirement(self):
        tagged = "```kdl {nfreq}\na\n```\n"
        for text, expected in (
            # The end of the tagged block is taken as that of the first one
            ("```\ntext\n" + tagged, ["a.md:3: Tagged block inside block from line 1"]),
            ("~~~\ntext\n" + tagged, ["a.md:1: Missing end of block"]),
            ("````\ntext\n" + tagged, ["a.md:1: Missing end of block"]),
            (tagged + "\n```\ntext\n", ["a.md:5: Missing end of block"]),
        ):
            with self.subTest(text=text):
                with self.assertRaises(ReqError) as cm:
                    find_blocks("a.md", text)
                self.assertEqual(cm.exception.errors, [f"[requirement error]: {e}" for e in expected])

    def test_every_block_is_checked(self):
        with self.assertRaises(ReqError) as cm:
            find_blocks("a.md", '```kdl {nfreq}\na "\n```\n```kdl {nfreq}\nb "\n```\n')
        self.assertEqual(len(cm.exception.errors), 2)


class TestChecks(unittest.TestCase):
    def check_error(self, message, *files):
        with self.assertRaises(ReqError) as cm:
            collect(*files)
        self.assertIn(message, str(cm.exception))
        return cm.exception.errors

    def test_valid(self):
        self.assertEqual(len(collect(SYSTEM, DESIGN, DSHOT).items), 3)

    def test_order_of_files_is_free(self):
        self.assertEqual(len(collect(DSHOT, DESIGN, SYSTEM).items), 3)

    def test_header(self):
        for old, new, message in (
            ("part nodeflight prefix=nffw\n", "", "0.md:4: Missing `part` before first item"),
            ("prefix=nffw", "", "0.md:4: Invalid `part`"),
            ("prefix=nffw", "prefix=NF", "0.md:4: Invalid prefix `NF`"),
            ("prefix=nffw", "prefix=xy", "0.md:4: Invalid prefix `xy`, expected start `nffw`"),
            ("prefix=nffw\n", "prefix=nffw\npart b prefix=nffwb\n", "0.md:5: Repeated `part`"),
        ):
            with self.subTest(message=message):
                self.check_error(message, SYSTEM.replace(old, new))

    def test_header_against_other_files(self):
        self.check_error("1.md:4: Repeated prefix `nffw`, also in 0.md:4", SYSTEM, SYSTEM)
        other = "part dshot in=libraries prefix=nffwx\n"
        self.check_error("3.md:4: Different `in` of part `dshot`", SYSTEM, DESIGN, DSHOT, other)

    def test_item(self):
        for old, new, message in (
            ("requirement", "requirment", "0.md:5: Unknown item `requirment`"),
            ("safe-1", "Safe-1", "0.md:5: Invalid identifier"),
            ("safe-1", "safe_1", "0.md:5: Invalid identifier"),
            (" rev=2", "", "0.md:5: Invalid properties of `nffw-safe-1`"),
            ("rev=2", "rev=0", "0.md:5: Invalid properties of `nffw-safe-1`"),
            ("title", "titel", "0.md:6: Unknown child `titel`"),
            ('    title "Permit"\n', "", "0.md:5: Missing `title`"),
            ('title "Permit"', 'title "Permit"; title "B"', "0.md:6: Repeated `title`"),
            ('title "Permit"', 'title ""', "0.md:6: Invalid `title`"),
            ("    need", "    //", "Missing `need` or `proposal` or `problem` or `allocated` or `derived`"),
            ("    test", "    //", "Missing `test` or `analysis` or `inspection`"),
            (' from="nodeflight-fw#1"', "", "0.md:8: Missing `from` of `need`"),
            ("on=board", "on=desk", "0.md:9: Invalid `on` of `test` in `nffw-safe-1`: desk"),
            ("on=board", "at=board", "0.md:9: Unknown property `at` of `test`"),
        ):
            with self.subTest(message=message):
                self.check_error(message, SYSTEM.replace(old, new))

    def test_required_link(self):
        self.check_error("1.md:5: Missing `meets`", SYSTEM, DESIGN.replace("    meets", "    //"))
        case = 'use-case uc-1 rev=1 {\n    title "A"\n    actor "B"\n    goal "C"\n}\n'
        self.check_error("0.md:11: Missing `serves` in `nffw-uc-1`", SYSTEM + case)

    def test_derived_needs_reason(self):
        derived = DSHOT.replace("allocated", "derived")
        self.check_error("2.md:8: Missing `reason` of `derived`", SYSTEM, DESIGN, derived)

    def test_identifier_is_unique(self):
        double = SYSTEM + SYSTEM.split("\n", 1)[1]
        self.check_error("0.md:11: Repeated identifier `nffw-safe-1`, also in 0.md:5", double)
        self.check_error("0.md:11: Repeated identifier `nffw-safe-1`", SYSTEM + "removed safe-1\n")

    def test_link(self):
        for new, message in (
            ("nffw-safe-1", "1.md:8: Invalid `meets` in `nffwd-des-1`, expected link"),
            ("nffw-safe-9@1", "1.md:8: Unknown identifier `nffw-safe-9`"),
            ("nffw-safe-1@3", "1.md:8: Link to future revision 3 of `nffw-safe-1`, present revision 2"),
            ("nffwd-des-1@1", "1.md:8: Invalid link `meets` to design `nffwd-des-1`"),
        ):
            with self.subTest(message=message):
                self.check_error(message, SYSTEM, DESIGN.replace("nffw-safe-1@2", new))

    def test_repeated_link(self):
        double = DESIGN.replace('@2"\n', '@2"\n    meets "nffw-safe-1@1"\n')
        self.check_error("1.md:9: Repeated link to `nffw-safe-1`", SYSTEM, double)

    def test_link_to_removed_item(self):
        removed = DESIGN.replace("nffw-safe-1@2", "nffw-safe-2@1")
        message = "1.md:8: Link to removed item `nffw-safe-2` in 0.md:11"
        self.check_error(message, SYSTEM + "removed safe-2\n", removed)

    def test_link_has_level(self):
        other = DSHOT.replace("in=nodeflight", "in=targets")
        self.check_error("expected decision of part above", SYSTEM, DESIGN, other)
        same = SYSTEM.replace('need "Outputs need a permit." from="nodeflight-fw#1"', 'allocated "nffwd-des-1@1"')
        self.check_error("0.md:8: Invalid link `allocated`", same, DESIGN)

    def test_circle(self):
        derived = 'derived "nffwd-des-1@1" { reason "A"; }'
        circle = SYSTEM.replace('need "Outputs need a permit." from="nodeflight-fw#1"', derived)
        errors = self.check_error("Links form a circle: `nffw-safe-1` `nffwd-des-1`", circle, DESIGN)
        self.assertEqual(len(errors), 1)

    def test_old_revision_is_no_error(self):
        collect(SYSTEM, DESIGN.replace("@2", "@1"))

    def test_other_subproject_is_a_warning(self):
        collector = collect(SYSTEM, DESIGN.replace('@2"\n', '@2"\n    meets "nftool-a-1@1"\n'))
        self.assertEqual(len(collector.warnings), 1)
        self.assertIn("1.md:9: Link to other subproject, not checked: nftool-a-1@1", collector.warnings[0])
        unchecked = [format_nodes([n]) for n in collector.master() if n.name == "unchecked"]
        self.assertEqual(unchecked, ['unchecked "nftool-a-1@1" from=nffwd-des-1 link=meets at="1.md:9"\n'])

    def test_all_errors_are_reported(self):
        bad = SYSTEM.replace("title", "titel").replace("on=board", "on=desk")
        self.assertEqual(len(self.check_error("titel", bad)), 3)


class TestMaster(unittest.TestCase):
    def test_entries(self):
        nodes = collect(SYSTEM, DESIGN, DSHOT).master()
        self.assertEqual(
            [(n.name, n.args) for n in nodes],
            [
                ("master", []),
                ("part", ["nodeflight"]),
                ("part", ["nodeflight"]),
                ("part", ["dshot"]),
                ("requirement", ["nffw-safe-1"]),
                ("requirement", ["nffwdshot-safe-1"]),
            ],
        )

    def test_requirement_is_as_written_with_its_decision(self):
        requirement = collect(SYSTEM, DESIGN).master()[3]
        self.assertEqual(
            format_nodes([requirement]),
            """\
requirement nffw-safe-1 rev=2 part=nodeflight at="0.md:5" chapter="" {
    title "Permit"
    text "An output shall need a permit."
    need "Outputs need a permit." from="nodeflight-fw#1"
    test "With and without a permit." on=board
    design "nffwd-des-1@1" meets=2 at="1.md:5" title="Output checks the permit" {
        text "The output checks it in each run."
    }
}
""",
        )

    def test_open_point_of_a_decision(self):
        opened = DESIGN.replace("    meets", '    open "Limit"\n    meets')
        reference = collect(SYSTEM, opened).master()[3].children[-1]
        self.assertEqual([(c.name, c.args) for c in reference.children],
                         [("text", ["The output checks it in each run."]), ("open", ["Limit"])])

    def test_analysis_is_a_reference(self):
        analysis = """\
part nodeflight prefix=nffwv
analysis ana-1 rev=1 {
    title "Stop in each case"
    shows "nffw-safe-1@2"
    uses "nffwdshot-safe-1@1"
}
"""
        requirement = collect(SYSTEM, DESIGN, DSHOT, analysis).master()[5]
        reference = requirement.children[-1]
        self.assertEqual((reference.name, reference.args), ("argument", ["nffwv-ana-1@1"]))
        self.assertEqual(reference.props["shows"], 2)
        self.assertEqual([c.args for c in reference.children], [["nffwdshot-safe-1@1"]])

    def test_text_is_read_back_equal(self):
        nodes = collect(SYSTEM.replace("Permit", 'A \\"b\\" \\\\ c'), DESIGN).master()
        text = format_nodes(nodes)
        self.assertEqual(format_nodes(parse_kdl("master.kdl", text)), text)
        self.assertIn('A \\"b\\" \\\\ c', text)


class TestProgram(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = directory.name
        self.out = os.path.join(self.root, "out", "master.kdl")
        self.write("design/a/requirements.md", markdown(DSHOT))
        self.write("design/system/design.md", markdown(DESIGN))
        self.write("design/system/requirements.md", markdown(SYSTEM))
        self.write("design/plan.md", "# No blocks\n")

    def write(self, path, text):
        path = os.path.join(self.root, path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)

    def run_program(self):
        program = os.path.join(_HERE, "collect.py")
        src = os.path.join(self.root, "design")
        command = [sys.executable, "-I", program, "--root", self.root, "--src", src]
        command += ["--subproject", "nffw", "--out", self.out]
        return subprocess.run(command, capture_output=True, text=True)

    def test_files(self):
        files, dirs = find_files(os.path.join(self.root, "design"))
        names = [os.path.relpath(f, self.root) for f in files]
        self.assertEqual(
            names,
            ["design/system/requirements.md", "design/system/design.md", "design/plan.md", "design/a/requirements.md"],
        )
        self.assertEqual(len(dirs), 3)

    def test_output_and_depfile(self):
        result = self.run_program()
        self.assertEqual((result.returncode, result.stderr), (0, ""))
        with open(self.out, encoding="utf-8") as f:
            self.assertIn('at="design/a/requirements.md:5"', f.read())
        with open(self.out + ".d", encoding="utf-8") as f:
            self.assertIn(os.path.join(self.root, "design", "a"), f.read().split())

    def test_unchanged_output_is_not_written(self):
        self.run_program()
        os.utime(self.out, (1, 1))
        self.run_program()
        self.assertEqual(os.stat(self.out).st_mtime, 1)

    def test_error_writes_no_output(self):
        self.write("design/a/requirements.md", markdown(DSHOT.replace("@1", "@9")))
        result = self.run_program()
        self.assertEqual(result.returncode, 1)
        self.assertIn("[requirement error]: design/a/requirements.md:8: Link to future revision", result.stderr)
        self.assertFalse(os.path.exists(self.out))


if __name__ == "__main__":
    unittest.main()
