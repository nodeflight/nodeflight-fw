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
Tests for verify.py and entries.py: the state, the coverage and the gaps of a
requirement, and the test reports.

Run with:
    python3 -I builddef/lib/reqs/verify_tests.py
"""

import os
import subprocess
import sys
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from cases import EarlierRun  # noqa: E402
from entries import Entry, FileError, entries_of  # noqa: E402
from kdl import Node, format_nodes, parse_kdl  # noqa: E402
from verify import Board, Environment, Evidence, Verifier, read_report  # noqa: E402

# The system asks for sys-1, its decision divides it to the subsystem and the component
MASTER = """\
master format=1
part system prefix=nffw at="s.md:1"
part system prefix=nffwd at="d.md:1"
part library in=system prefix=nffwlib at="l.md:1"
part library in=system prefix=nffwlibd at="e.md:1"
part driver in=library prefix=nffwdrv at="r.md:1"
unchecked "nftool-a-1@1" from=nffwd-des-1 link=meets at="d.md:9"
requirement nffw-sys-1 rev=2 part=system at="s.md:2" {
    title "A"
    text "A"
    need "A" from="x"
    test on=board
    design "nffwd-des-1@3" meets=2 at="d.md:2" title="D"
}
requirement nffwlib-low-1 rev=1 part=library at="l.md:2" {
    title "B"
    text "B"
    allocated "nffwd-des-1@3"
    test on=computer
    design "nffwlibd-des-1@1" meets=1 at="d.md:5" title="E"
}
requirement nffwdrv-low-1 rev=1 part=driver at="r.md:2" {
    title "C"
    text "C"
    allocated "nffwlibd-des-1@1"
    test on=computer
}
"""


def case(checked, result="pass", on="computer", board="b1"):
    return Evidence("case", result, Board(board) if on == "board" else Environment(on), checked, "t.c:1")


def summary(master=MASTER, evidence=None):
    nodes = parse_kdl("master.kdl", master)
    return Verifier(nodes, evidence or {}).summary("abc")


def result(name, master=MASTER, evidence=None):
    return next(e for e in entries_of(summary(master, evidence)) if e.id == name)


def coverage(entry: Entry):
    return {key for key, value in entry.children("coverage")[0].props.items() if value}


def names(entry: Entry, child: str):
    return [n.args[0] for n in entry.children(child)]


class TestState(unittest.TestCase):
    def check(self, state, evidence, name="nffwlib-low-1", master=MASTER):
        self.assertEqual(result(name, master, {name: evidence}).value("state"), state)

    def test_state(self):
        self.check("open", [])
        self.check("verified", [case(1)])
        self.check("failed", [case(1), case(1, "fail")])
        self.check("open", [case(1, "skip")])

    def test_old_revision_is_outdated(self):
        self.check("outdated", [case(1, on="board")], "nffw-sys-1")
        self.check("outdated", [case(2, on="board"), case(1, on="board")], "nffw-sys-1")
        self.check("outdated", [case(1, "fail", "board")], "nffw-sys-1")

    def test_environment_has_to_match(self):
        self.check("open", [case(2)], "nffw-sys-1")
        self.check("verified", [case(2, on="board")], "nffw-sys-1")

    def test_simulation_counts_for_the_computer(self):
        """And not the other way round."""
        name = "nffwlib-low-1"
        self.check("verified", [case(1, on="simulation")], name)
        self.check("open", [case(1, "none", "simulation")], name)
        self.check("failed", [case(1), case(1, "fail", "simulation")], name)
        simulation = MASTER.replace("test on=computer\n    design", "test on=simulation\n    design")
        self.check("verified", [case(1, on="simulation")], name, simulation)
        self.check("open", [case(1)], name, simulation)

    def test_each_method_needs_evidence(self):
        both = MASTER.replace("test on=board", "test on=board\n    test on=computer")
        entry = result("nffw-sys-1", both, {"nffw-sys-1": [case(2, on="board")]})
        self.assertEqual(entry.value("state"), "open")
        self.assertEqual([n.props for n in entry.children("missing")],
                         [{"on": "computer", "reason": "no-test"}])

    def test_board_without_result(self):
        """The state "not tested" needs a test for each missing method, and no other reason."""
        name = "nffw-sys-1"
        passed, none = case(2, on="board"), case(2, "none", "board", "b2")
        self.check("not-tested", [none], name)
        self.check("not-tested", [passed, none], name)
        self.check("failed", [case(2, "fail", "board"), none], name)
        self.check("open", [case(2, "skip", "board"), none], name)
        self.check("outdated", [passed, case(1, "none", "board")], name)
        both = MASTER.replace("test on=board", "test on=board\n    test on=computer")
        self.check("open", [none], name, both)
        self.check("not-tested", [none, case(2)], name, both)
        self.check("open", [none], name, MASTER.replace("test on=board", "test on=board\n    inspection"))

    def test_each_board_has_to_pass(self):
        def missing(*evidence):
            entry = result("nffw-sys-1", evidence={"nffw-sys-1": list(evidence)})
            return [n.props for n in entry.children("missing")]

        self.assertEqual(missing(), [{"on": "board", "reason": "no-test"}])
        self.assertEqual(missing(case(2, on="board"), case(2, on="board", board="b2")), [])
        self.assertEqual(
            missing(case(2, on="board"), case(2, "none", "board", "b3"), case(2, "fail", "board", "b2")),
            [{"on": "board", "board": "b2", "reason": "failed"}, {"on": "board", "board": "b3", "reason": "not-run"}],
        )
        # A second test on the same board
        self.assertEqual(missing(case(2, on="board"), case(2, "none", "board")),
                         [{"on": "board", "board": "b1", "reason": "not-run"}])

    def test_reason(self):
        def reasons(master, *evidence):
            entry = result("nffwlib-low-1", master, {"nffwlib-low-1": list(evidence)})
            return [n.props["reason"] for n in entry.children("missing")]

        self.assertEqual(reasons(MASTER), ["no-test"])
        # A test in another environment is none for this method
        self.assertEqual(reasons(MASTER, case(1, on="board")), ["no-test"])
        self.assertEqual(reasons(MASTER, case(1, "skip")), ["skipped"])
        self.assertEqual(reasons(MASTER, case(1, "skip"), case(1, "fail")), ["failed"])
        self.assertEqual(reasons(MASTER, case(1, "skip"), case(1)), [])
        newer = MASTER.replace("requirement nffwlib-low-1 rev=1", "requirement nffwlib-low-1 rev=2")
        self.assertEqual(reasons(newer, case(1)), ["old-revision"])
        self.assertEqual(reasons(newer, case(1), case(2, "skip")), ["skipped"])
        board = MASTER.replace("test on=computer\n    design", "test on=board\n    design")
        self.assertEqual(reasons(board, case(1, "none", "board"), case(1, "skip", "board")), ["skipped"])
        self.assertEqual(reasons(MASTER.replace("test on=computer\n    design", "inspection\n    design")), ["not-stored"])

    def test_earlier_run_is_named_and_does_not_count(self):
        def check(expected, *outcomes):
            evidence = [case(2, outcome, "board") for outcome in outcomes]
            entry = result("nffw-sys-1", evidence={"nffw-sys-1": evidence})
            self.assertEqual(entry.value("state"), "not-tested")
            missing = entry.children("missing")
            self.assertEqual([n.props["reason"] for n in missing], ["not-run"])
            self.assertEqual([(c.args[0], c.props["result"]) for n in missing for c in n.children], expected)

        check([("aa", "pass")], EarlierRun("aa", "pass"))
        check([("aa", "pass")], EarlierRun("aa", "pass"), EarlierRun("aa", "pass"), "pass")
        check([("aa", "fail")], EarlierRun("aa", "pass"), EarlierRun("aa", "fail"))
        # No single commit has run all of them
        check([], EarlierRun("aa", "pass"), EarlierRun("bb", "pass"))
        check([], EarlierRun("aa", "pass"), "none")

    def test_inspection_stays_open(self):
        master = MASTER.replace("test on=board", "inspection")
        self.check("open", [], "nffw-sys-1", master)
        self.check("open", [case(2, on="board")], "nffw-sys-1", master)

    def test_gap_stays_beside_verified(self):
        opened = MASTER.replace("    test on=board", '    test on=board\n    open "Limit"')
        entry = result("nffw-sys-1", opened, {"nffw-sys-1": [case(2, on="board")]})
        self.assertEqual(entry.value("state"), "verified")
        self.assertEqual(names(entry, "gap"), ["nffw-sys-1"])
        self.assertEqual(coverage(entry), {"design", "lower", "test", "passed"})


class TestAnalysis(unittest.TestCase):
    def master(self, uses, shows=2):
        argument = f'argument "nffwv-ana-1@1" shows={shows} at="v.md:1" title="F" {{ uses "{uses}"; }}'
        return MASTER.replace("test on=board", "analysis\n    " + argument)

    def state(self, uses, shows=2, evidence=None):
        return result("nffw-sys-1", self.master(uses, shows), evidence).value("state")

    def test_holds_while_the_used_requirement_is_verified(self):
        self.assertEqual(self.state("nffwlib-low-1@1"), "open")
        self.assertEqual(self.state("nffwlib-low-1@1", evidence={"nffwlib-low-1": [case(1)]}), "verified")
        self.assertEqual(self.state("nffwlib-low-1@1", evidence={"nffwlib-low-1": [case(1, "fail")]}), "open")

    def test_old_revision(self):
        self.assertEqual(self.state("nffwlib-low-1@1", 1, {"nffwlib-low-1": [case(1)]}), "outdated")

    def test_reason(self):
        def reasons(master, evidence=None):
            entry = result("nffw-sys-1", master, evidence)
            return [(n.args[0], n.props["reason"]) for n in entry.children("missing")]

        uses = "nffwlib-low-1@1"
        self.assertEqual(reasons(self.master(uses)), [("analysis", "unverified-basis")])
        self.assertEqual(reasons(self.master(uses, 1)), [("analysis", "old-revision")])
        self.assertEqual(reasons(MASTER.replace("test on=board", "analysis")), [("analysis", "no-analysis")])
        self.assertEqual(reasons(self.master(uses), {"nffwlib-low-1": [case(1)]}), [])

    def test_used_requirement_not_tested(self):
        master = self.master("nffwlib-low-1@1").replace("test on=computer\n    design", "test on=board\n    design")
        evidence = {"nffwlib-low-1": [case(1, "none", "board")]}
        self.assertEqual(result("nffwlib-low-1", master, evidence).value("state"), "not-tested")
        self.assertEqual(result("nffw-sys-1", master, evidence).value("state"), "open")

    def test_circle_proves_nothing(self):
        self.assertEqual(self.state("nffw-sys-1@2"), "open")


class TestCoverage(unittest.TestCase):
    def test_steps(self):
        self.assertEqual(coverage(result("nffw-sys-1")), {"design", "closed", "lower"})
        self.assertEqual(coverage(result("nffwdrv-low-1")), {"closed"})
        verified = result("nffwdrv-low-1", evidence={"nffwdrv-low-1": [case(1)]})
        self.assertEqual(coverage(verified), {"closed", "test", "passed"})

    def test_subsystem_needs_a_design(self):
        design = '    design "nffwlibd-des-1@1" meets=1 at="d.md:5" title="E"\n'
        other = MASTER[MASTER.index("requirement nffwlib-low-1"):MASTER.index("requirement nffwdrv")]
        no_design = MASTER.replace(design, "") + other.replace("low-1", "low-2")
        self.assertEqual(names(result("nffwlib-low-1", no_design), "gap"), ["nffwlib-low-1"])
        # The gap is also one of the requirement above
        self.assertEqual(names(result("nffw-sys-1", no_design), "gap"), ["nffwlib-low-1"])

    def test_part_without_a_document_is_the_lowest_level(self):
        design = '    design "nffwlibd-des-1@1" meets=1 at="d.md:5" title="E"\n'
        without = MASTER.replace(design, "")
        for master, parts in ((MASTER, []), (without, ["library"])):
            with self.subTest(parts=parts):
                self.assertEqual([n.args[0] for n in summary(master) if n.name == "no-design"], parts)
                self.assertEqual(names(result("nffwlib-low-1", master), "gap"), [])
                self.assertEqual(names(result("nffw-sys-1", master), "gap"), [])
        # The steps do not claim a decision
        self.assertEqual(coverage(result("nffwlib-low-1", without)), {"closed"})
        # The other gaps stay
        opened = without.replace('    allocated "nffwd-des-1@3"', '    open "Limit"\n    allocated "nffwd-des-1@3"')
        entry = result("nffwlib-low-1", opened, {"nffwlib-low-1": [case(1)]})
        self.assertEqual(entry.value("state"), "verified")
        self.assertEqual([(n.args[0], n.props["reason"]) for n in entry.children("gap")],
                         [("nffwlib-low-1", "open-point")])
        self.assertEqual([(n.args[0], n.props["reason"]) for n in result("nffw-sys-1", opened).children("gap")],
                         [("nffwlib-low-1", "lower")])
        failed = result("nffwlib-low-1", without, {"nffwlib-low-1": [case(1, "fail")]})
        self.assertEqual(failed.value("state"), "failed")

    def test_first_decision_of_a_part_makes_the_others_gaps(self):
        other = MASTER[MASTER.index("requirement nffwlib-low-1"):MASTER.index("requirement nffwdrv")]
        design = '    design "nffwlibd-des-1@1" meets=1 at="d.md:5" title="E"\n'
        other = other.replace("low-1", "low-2").replace(design, "")
        entry = result("nffwlib-low-2", MASTER + other)
        self.assertEqual([(n.args[0], n.props["reason"]) for n in entry.children("gap")],
                         [("nffwlib-low-2", "no-decision")])

    def test_component_needs_no_design(self):
        self.assertEqual(names(result("nffwdrv-low-1"), "gap"), [])

    def test_gap_in_a_decision(self):
        opened = MASTER.replace('title="E"', 'title="E" { open "Limit"; }')
        self.assertEqual(names(result("nffwlib-low-1", opened), "gap"), ["nffwlibd-des-1"])
        self.assertEqual(names(result("nffw-sys-1", opened), "gap"), ["nffwlib-low-1"])

    def test_gap_reaches_the_top_over_two_levels(self):
        opened = MASTER.replace("    test on=computer\n}\n", '    test on=computer\n    open "Limit"\n}\n')
        self.assertEqual(names(result("nffwlib-low-1", opened), "gap"), ["nffwdrv-low-1"])
        self.assertEqual(names(result("nffw-sys-1", opened), "gap"), ["nffwlib-low-1"])

    def test_decision_for_an_old_revision(self):
        entry = result("nffw-sys-1", MASTER.replace("meets=2", "meets=1"))
        self.assertEqual(coverage(entry), set())
        self.assertEqual(names(entry, "gap"), ["nffw-sys-1"])
        self.assertEqual(
            format_nodes(entry.children("outdated"), "    "),
            '    outdated "nffw-sys-1@1" from="nffwd-des-1@3" link=meets present=2\n',
        )

    def test_link_to_an_old_decision(self):
        old = MASTER.replace('allocated "nffwd-des-1@3"', 'allocated "nffwd-des-1@2"')
        self.assertEqual(coverage(result("nffw-sys-1", old)), {"design", "closed"})
        outdated = result("nffwlib-low-1", old).children("outdated")
        self.assertEqual(
            [(n.args, n.props) for n in outdated],
            [(["nffwd-des-1@2"], {"link": "allocated", "present": 3})],
        )

    def test_everything_of_the_master_file_stays(self):
        nodes = summary()
        self.assertEqual(nodes[0].props, {"format": 1, "commit": "abc"})
        master = parse_kdl("master.kdl", MASTER)
        self.assertEqual([(n.name, n.args) for n in nodes[1:]], [(n.name, n.args) for n in master[1:]])
        self.assertIn("unchecked", [n.name for n in nodes])
        text = format_nodes(nodes)
        self.assertEqual(format_nodes(parse_kdl("summary.kdl", text)), text)


REPORT = """\
report format=1
program "a_test" on=computer {
    case "one" result=pass at="a.c:1" {
        verifies "nffw-sys-1@2"
        verifies "nffwlib-low-1@1"
    }
    case "two" result=fail at="a.c:9"
}
"""


class TestReport(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.dir = directory.name

    def write(self, name, text):
        path = os.path.join(self.dir, name)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        return path

    def test_cases_by_requirement(self):
        found = read_report(self.write("r.kdl", REPORT), {"nffw-sys-1": 2, "nffwlib-low-1": 1})
        self.assertEqual(found["nffw-sys-1"], [Evidence("one", "pass", Environment("computer"), 2, "a.c:1")])
        self.assertEqual(set(found), {"nffw-sys-1", "nffwlib-low-1"})

    def test_board(self):
        text = REPORT.replace("on=computer", "on=board board=b1").replace("result=pass", "result=none")
        found = read_report(self.write("r.kdl", text), {"nffw-sys-1": 2, "nffwlib-low-1": 1})
        self.assertEqual(found["nffw-sys-1"], [Evidence("one", "none", Board("b1"), 2, "a.c:1")])
        self.assertEqual(format_nodes([found["nffw-sys-1"][0].node()]),
                         'evidence one result=none on=board board=b1 checked=2 at="a.c:1"\n')

    def test_program_mark(self):
        for results, worst in ((("pass", "pass"), "pass"), (("pass", "skip"), "skip"), (("skip", "fail"), "fail")):
            with self.subTest(results=results):
                text = 'report format=1\nprogram "p" on=computer {\n    verifies "nffw-sys-1@1" at="p.c:3"\n' + "".join(
                    f'    case "c{i}" result={result} at="p.c:9"\n' for i, result in enumerate(results)) + "}\n"
                evidence = read_report(self.write("r.kdl", text), {"nffw-sys-1": 2})["nffw-sys-1"]
                self.assertEqual(format_nodes([e.node() for e in evidence]),
                                 f'evidence p result={worst} on=computer checked=1 at="p.c:3" cases=2\n')

    def test_log(self):
        """The log of a case is in its evidence, and that of the program once in the requirement."""
        text = REPORT.replace('on=computer {\n', 'on=computer {\n    log "all"\n').replace(
            '        verifies "nffw-sys-1@2"\n', '        verifies "nffw-sys-1@2"\n        log "a\\n\\"b\\""\n')
        found = read_report(self.write("r.kdl", text), {"nffw-sys-1": 2, "nffwlib-low-1": 1})["nffw-sys-1"]
        self.assertEqual((found[0].log, found[0].program_log.text), ('a\n"b"', "all"))
        other = Evidence("x", "pass", Environment("computer"), 2, "a.c:2", program_log=found[0].program_log)
        entry = result("nffw-sys-1", evidence={"nffw-sys-1": [*found, other]})
        self.assertEqual(format_nodes(entry.children("program-log")), """\
program-log "a_test" on=computer {
    log "all"
}
""".replace('"a_test"', "a_test"))
        marked = text.replace('    log "all"\n', '    verifies "nffw-sys-1@2" at="a.c:3"\n')
        both = read_report(self.write("r.kdl", marked), {"nffw-sys-1": 2, "nffwlib-low-1": 1})["nffw-sys-1"]
        self.assertEqual([e.log for e in both], ['a\n"b"'] * 2)

    def test_text_of_scenario(self):
        text = REPORT.replace(
            '        verifies "nffw-sys-1@2"\n', '        verifies "nffw-sys-1@2"\n        text "Given"\n        log "passed"\n')
        found = read_report(self.write("r.kdl", text), {"nffw-sys-1": 2, "nffwlib-low-1": 1})["nffw-sys-1"]
        self.assertEqual([(n.name, n.args) for n in found[0].node().children], [("text", ["Given"]), ("log", ["passed"])])

    def test_earlier_run(self):
        def read(*earlier):
            cases = "".join(
                f'    case "c{i}" result=none at="p.py:9" {{\n        verifies "nffwlib-low-1@1"\n        {line}\n    }}\n'
                for i, line in enumerate(earlier))
            text = f'report format=1\nprogram "p" on=board board=b1 {{\n    verifies "nffw-sys-1@2" at="p.py:3"\n{cases}}}\n'
            return read_report(self.write("r.kdl", text), {"nffw-sys-1": 2, "nffwlib-low-1": 1})

        found = read('earlier "aa" result=pass', 'earlier "aa" result=fail')
        self.assertEqual([e.outcome for e in found["nffwlib-low-1"]], [EarlierRun("aa", "pass"), EarlierRun("aa", "fail")])
        self.assertEqual(found["nffw-sys-1"][0].outcome, EarlierRun("aa", "fail"))
        self.assertEqual(found["nffw-sys-1"][0].result, "none")
        self.assertEqual(read('earlier "aa" result=pass', "")["nffw-sys-1"][0].outcome, "none")
        for line in ("earlier result=pass", 'earlier "aa"', 'earlier "aa" result=good',
                     'earlier "aa" result=pass\n        earlier "bb" result=pass'):
            with self.subTest(line=line), self.assertRaises(FileError):
                read(line)

    def test_program_mark_without_case(self):
        text = 'report format=1\nprogram "p" on=computer {\n    verifies "nffw-sys-1@1" at="p.c:3"\n}\n'
        path = self.write("r.kdl", text)
        with self.assertRaises(FileError):
            read_report(path, {"nffw-sys-1": 2})

    def test_errors(self):
        for old, new, message in (
            ("report format=1", "report format=2", "Unknown format of `report`"),
            ("report format=1\n", "", "Missing `report` as first line"),
            ("on=computer", "on=desk", "Invalid program"),
            ("on=computer", "on=board", "Invalid program"),
            ("on=computer", "on=computer board=b1", "Invalid program"),
            ("result=pass", "result=good", "Invalid case"),
            ("verifies", "covers", "Invalid link of case"),
            ("nffw-sys-1@2", "nffw-sys-1", "Invalid link of case"),
            ("nffw-sys-1@2", "nffw-sys-9@2", "Unknown requirement `nffw-sys-9` in a.c:1"),
            ("nffw-sys-1@2", "nffw-sys-1@3", "Future revision 3 of `nffw-sys-1` in a.c:1"),
        ):
            with self.subTest(message=message, new=new):
                path = self.write("r.kdl", REPORT.replace(old, new, 1))
                with self.assertRaises(FileError) as cm:
                    read_report(path, {"nffw-sys-1": 2, "nffwlib-low-1": 1})
                self.assertIn(message, str(cm.exception))

    def run_program(self, *reports):
        program = os.path.join(_HERE, "verify.py")
        out = os.path.join(self.dir, "summary.kdl")
        command = [sys.executable, "-I", program, "--master", self.write("m.kdl", MASTER), "--commit", "abc"]
        return subprocess.run([*command, "--out", out, "--reports", *reports], capture_output=True, text=True), out

    def test_program(self):
        process, out = self.run_program(self.write("r.kdl", REPORT))
        self.assertEqual((process.returncode, process.stderr), (0, ""))
        with open(out, encoding="utf-8") as f:
            self.assertIn('evidence "one" result=pass on=computer checked=1 at="a.c:1"', f.read())

    def test_program_without_reports(self):
        self.assertEqual(self.run_program()[0].returncode, 0)

    def test_program_with_a_wrong_report(self):
        process, out = self.run_program(self.write("r.kdl", REPORT.replace("sys-1@2", "sys-9@2")))
        self.assertEqual(process.returncode, 1)
        self.assertIn("[file error]:", process.stderr)
        self.assertFalse(os.path.exists(out))


if __name__ == "__main__":
    unittest.main()
