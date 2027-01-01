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

"""Verifies the requirements of the master file: writes the summary.

    verify.py --master <master.kdl> --commit <text> --out <summary.kdl> [--reports <report.kdl>...]

The summary has every entry of the master file, and for each requirement its
state, its coverage, the gaps in its design, its outdated links, the methods
without passed evidence, and the evidence. design/format.md has the format and
the rules. The summary has no layout, and a later tool calculates none of this
again.

The evidence comes from the reports of cases.py and board_cases.py. A failed
test does not fail this program, so that the report can show it. A report that
names an unknown requirement does.
"""

from __future__ import annotations

import argparse
import os
import sys
from collections import defaultdict
from dataclasses import dataclass, field
from typing import Dict, List, Sequence, Set, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from cases import EarlierRun  # noqa: E402
from entries import FORMAT, Entry, FileError, entries_of, read_nodes, split_link, write_nodes  # noqa: E402
from kdl import KdlError, Node, Value  # noqa: E402

# From the best to the worst. A program has the worst result of its cases. A case for a board that
# was not run has the result "none"
RESULTS = ("pass", "none", "skip", "fail")
# The reason in `missing` for each result that is no evidence
UNPASSED = {"none": "not-run", "skip": "skipped", "fail": "failed"}
ENVIRONMENTS = ("computer", "simulation", "board")
# The environments whose tests count for a method. The simulation is the whole firmware as a program of the computer
ACCEPTED = {"computer": ("computer", "simulation"), "simulation": ("simulation",), "board": ("board",)}


@dataclass(frozen=True)
class Environment:
    """Where a program runs."""

    on: str

    def props(self) -> Dict[str, Value]:
        return {"on": self.on}


@dataclass(frozen=True)
class Board(Environment):
    on: str = field(default="board", init=False)
    board: str

    def props(self) -> Dict[str, Value]:
        return {"on": self.on, "board": self.board}


@dataclass(frozen=True)
class ProgramLog:
    """What a program printed that belongs to none of its cases."""

    program: str
    where: Environment
    text: str

    def node(self) -> Node:
        return Node("program-log", [self.program], self.where.props(), _text_nodes("log", self.text), 0)


@dataclass(frozen=True)
class Evidence:
    """A test case, its environment, and the revision of the requirement that it names. Its outcome
    is the result, or a run with another commit, which is no evidence for this one."""

    case: str
    outcome: str | EarlierRun
    where: Environment
    checked: int
    place: str
    # What a scenario says, empty for a case in code
    text: str = field(default="", kw_only=True)
    log: str = field(default="", kw_only=True)
    program_log: ProgramLog | None = field(default=None, kw_only=True)

    @property
    def result(self) -> str:
        return "none" if isinstance(self.outcome, EarlierRun) else self.outcome

    def node(self) -> Node:
        earlier = [self.outcome.node()] if isinstance(self.outcome, EarlierRun) else []
        props: Dict[str, Value] = {"result": self.result, **self.where.props(), "checked": self.checked, "at": self.place}
        texts = _text_nodes("text", self.text) + _text_nodes("log", self.log)
        return Node("evidence", [self.case], props, earlier + texts, 0)


@dataclass(frozen=True)
class ProgramEvidence(Evidence):
    """All cases of a test program together. Their number shows a case that was removed."""

    count: int = field(kw_only=True)

    def node(self) -> Node:
        node = super().node()
        return Node(node.name, node.args, {**node.props, "cases": self.count}, node.children, 0)


def read_report(path: str, revisions: Dict[str, int]) -> Dict[str, List[Evidence]]:
    """Returns the evidence of a test report by requirement. `revisions` has every requirement."""
    found: Dict[str, List[Evidence]] = defaultdict(list)
    head, *programs = read_nodes(path, "report")

    def linked(link: Node, place: str) -> Tuple[List[Evidence], int]:
        name, rev = _verified_link(path, link)
        if name not in revisions:
            raise FileError(path, link.line, f"Unknown requirement `{name}` in {place}")
        if rev > revisions[name]:
            raise FileError(path, link.line, f"Future revision {rev} of `{name}` in {place}")
        return found[name], rev

    for program in programs:
        where = _environment(program)
        if program.name != "program" or len(program.args) != 1 or where is None:
            raise FileError(path, program.line, "Invalid program, expected name, `on`, and `board` for a board")
        links = [n for n in program.children if n.name == "verifies"]
        cases = [n for n in program.children if n.name not in ("verifies", "log")]
        name = str(program.args[0])
        rest = _text_of(path, program, "log")
        program_log = ProgramLog(name, where, rest) if rest else None
        outcomes: List[str | EarlierRun] = []
        for case in cases:
            result = case.props.get("result")
            if case.name != "case" or len(case.args) != 1 or result not in RESULTS or "at" not in case.props:
                raise FileError(path, case.line, "Invalid case, expected name, `result` and `at`")
            place = str(case.props["at"])
            outcomes.append(_outcome(path, case))
            text, log = _text_of(path, case, "text"), _text_of(path, case, "log")
            for link in case.children:
                if link.name not in ("earlier", "text", "log"):
                    evidence, rev = linked(link, place)
                    evidence.append(Evidence(str(case.args[0]), outcomes[-1], where, rev, place,
                                             text=text, log=log, program_log=program_log))
        for link in links:
            if not cases or "at" not in link.props:
                raise FileError(path, link.line, "Invalid link of program, expected cases and `at`")
            place = str(link.props["at"])
            evidence, rev = linked(link, place)
            log = "\n".join(text for text in (_text_of(path, case, "log") for case in cases) if text)
            evidence.append(ProgramEvidence(name, _of_all(outcomes), where, rev, place, count=len(cases),
                                            log=log, program_log=program_log))
    return found


def _text_of(path: str, node: Node, name: str) -> str:
    """Returns the `log` or the `text` of a program or a case in a test report, empty without one."""
    found = [n for n in node.children if n.name == name]
    if len(found) > 1 or any(len(n.args) != 1 for n in found):
        raise FileError(path, node.line, f"Invalid {name}, expected one text")
    return str(found[0].args[0]) if found else ""


def _text_nodes(name: str, text: str) -> List[Node]:
    return [Node(name, [text], {}, [], 0)] if text else []


def _outcome(path: str, case: Node) -> str | EarlierRun:
    result = str(case.props["result"])
    earlier = [n for n in case.children if n.name == "earlier"]
    if not earlier:
        return result
    run = earlier[0]
    if result != "none" or len(earlier) != 1 or len(run.args) != 1 or run.props.get("result") not in RESULTS:
        raise FileError(path, run.line, "Invalid earlier run, expected one with commit and `result` in case without result")
    return EarlierRun(str(run.args[0]), str(run.props["result"]))


def _of_all(outcomes: Sequence[str | EarlierRun]) -> str | EarlierRun:
    """Returns the outcome of cases together: the worst one. Runs with another commit are one
    only when each case has the same commit, as a part of them would claim too much."""
    runs = [o for o in outcomes if isinstance(o, EarlierRun)]
    if len(runs) == len(outcomes) and len({r.commit for r in runs}) == 1:
        return EarlierRun(runs[0].commit, max((r.result for r in runs), key=RESULTS.index))
    return max(("none" if isinstance(o, EarlierRun) else o for o in outcomes), key=RESULTS.index)


def _worst(evidence: List[Evidence]) -> str:
    return max((e.result for e in evidence), key=RESULTS.index)


def _gap(name: str, reason: str) -> Node:
    return Node("gap", [name], {"reason": reason}, [], 0)


def _missing(method: Node, reason: str) -> Node:
    """Returns the line for a method, with its text, as an entry can have two in one environment."""
    return Node("missing", [method.name, *method.args], {**method.props, "reason": reason}, [], 0)


def _environment(program: Node) -> Environment | None:
    on, board = program.props.get("on"), program.props.get("board")
    if on not in ENVIRONMENTS or (on == "board") != (board is not None):
        return None
    return Environment(str(on)) if board is None else Board(str(board))


def _verified_link(path: str, node: Node) -> Tuple[str, int]:
    try:
        if node.name == "verifies" and len(node.args) == 1:
            return split_link(str(node.args[0]))
    except ValueError:
        pass
    raise FileError(path, node.line, "Invalid link of case, expected `verifies` with `<identifier>@<revision>`")


@dataclass
class Verifier:
    nodes: List[Node]
    evidence: Dict[str, List[Evidence]] = field(default_factory=dict)

    def __post_init__(self) -> None:
        self.entries = {e.id: e for e in entries_of(self.nodes)}
        self.requirements = [e for e in self.entries.values() if e.kind == "requirement"]
        self.parents = {str(n.args[0]): n.props.get("in") for n in self.nodes if n.name == "part"}
        # The present revision of each decision. A decision that meets nothing is an error of Collect
        self.decisions = dict(split_link(str(d.args[0])) for r in self.requirements for d in r.children("design"))
        prefixes = {name.partition("-")[0] for name in self.decisions}
        self.designed = {str(n.args[0]) for n in self.nodes if n.name == "part" and n.props["prefix"] in prefixes}
        self.below: Dict[str, List[Entry]] = defaultdict(list)
        for entry in self.requirements:
            for _, decision, rev in entry.sources():
                if self.decisions.get(decision) == rev:
                    self.below[decision].append(entry)
        self.verified = self._find_verified()

    def _is_component(self, part: str) -> bool:
        parent = self.parents.get(part)
        return parent is not None and (self.parents.get(str(parent)) is not None or parent not in self.parents)

    def without_design(self) -> List[str]:
        """Returns the system and the subsystems that have requirements and no design document."""
        parts = dict.fromkeys(r.part for r in self.requirements)
        return [p for p in parts if p not in self.designed and not self._is_component(p)]

    def needs_design(self, entry: Entry) -> bool:
        """The lowest level can fulfil a requirement without a decision: a component, and a part as
        long as it has no design document."""
        return entry.part in self.designed and not self._is_component(entry.part)

    def current_designs(self, entry: Entry) -> List[Node]:
        return [d for d in entry.children("design") if d.props["meets"] == entry.rev]

    def lower(self, entry: Entry) -> List[Entry]:
        """Returns the requirements on other parts that come from the decisions for this one."""
        found: Dict[str, Entry] = {}
        for design in self.current_designs(entry):
            for low in self.below[split_link(str(design.args[0]))[0]]:
                if low.part != entry.part:
                    found.setdefault(low.id, low)
        return list(found.values())

    def gaps(self, entry: Entry) -> List[Node]:
        """Returns what leaves the design of the entry undefined: its identifier, or that of a
        decision with an open point, each with the reason."""
        designs = self.current_designs(entry)
        found = [(entry.id, "no-decision")] if not designs and self.needs_design(entry) else []
        opened = [entry.id] if entry.children("open") else []
        opened += [split_link(str(d.args[0]))[0] for d in designs if any(c.name == "open" for c in d.children)]
        return [_gap(name, reason) for name, reason in found + [(name, "open-point") for name in opened]]

    def with_gap(self) -> Set[str]:
        """Returns the requirements with a gap of their own or in a requirement below."""
        found = {r.id for r in self.requirements if self.gaps(r)}
        size = -1
        while size != len(found):
            size = len(found)
            found |= {r.id for r in self.requirements if any(low.id in found for low in self.lower(r))}
        return found

    def missing(self, entry: Entry, verified: Set[str]) -> List[Node]:
        """Returns the methods of the entry without passed evidence for its present revision, each
        with the reason. A test on boards is there once for each board that it has not passed on."""
        found = []
        for method in entry.children("test", "analysis", "inspection"):
            if method.name == "test":
                found += self._missing_test(entry, method)
            elif method.name == "analysis":
                arguments = entry.children("argument")
                if not any(self._holds(a, entry, verified) for a in arguments):
                    shown = [a for a in arguments if a.props["shows"] == entry.rev]
                    reason = "unverified-basis" if shown else "old-revision" if arguments else "no-analysis"
                    found.append(_missing(method, reason))
            else:
                found.append(_missing(method, "not-stored"))
        return found

    def _missing_test(self, entry: Entry, method: Node) -> List[Node]:
        on = method.props["on"]
        tests = [e for e in self.evidence.get(entry.id, []) if e.where.on in ACCEPTED[str(on)]]
        present = [e for e in tests if e.checked == entry.rev]
        if not present:
            return [_missing(method, "old-revision" if tests else "no-test")]
        if on != "board":
            # One passed test is enough, as each of them runs in every build
            if any(e.result == "pass" for e in present):
                return []
            return [_missing(method, UNPASSED[_worst(present)])]
        boards: Dict[str, List[Evidence]] = defaultdict(list)
        for evidence in present:
            if isinstance(evidence.where, Board) and evidence.result != "pass":
                boards[evidence.where.board].append(evidence)
        return [self._missing_on(name, boards[name]) for name in sorted(boards)]

    def _missing_on(self, board: str, unpassed: List[Evidence]) -> Node:
        """Returns the line for a board, with the earlier run if all its tests had one with one commit."""
        outcome = _of_all([e.outcome for e in unpassed])
        props: Dict[str, Value] = {**Board(board).props(), "reason": UNPASSED[_worst(unpassed)]}
        return Node("missing", ["test"], props, [outcome.node()] if isinstance(outcome, EarlierRun) else [], 0)

    def _holds(self, argument: Node, entry: Entry, verified: Set[str]) -> bool:
        """An analysis is valid while all that it uses is verified in the revision that it names."""
        if argument.props["shows"] != entry.rev:
            return False
        for used in argument.children:
            if used.name == "uses":
                name, rev = split_link(str(used.args[0]))
                target = self.entries.get(name)
                if target is None or target.rev != rev:
                    return False
                if target.kind == "requirement" and name not in verified:
                    return False
        return True

    def _find_verified(self) -> Set[str]:
        """Starts with nothing verified, so analyses that use each other in a circle prove nothing."""
        found: Set[str] = set()
        while True:
            candidates = [r for r in self.requirements if self._state_without_open(r) is None]
            more = {r.id for r in candidates if not self.missing(r, found)}
            if more == found:
                return found
            found = more

    def _state_without_open(self, entry: Entry) -> str | None:
        """Returns the state that prevents "verified", if there is evidence for one."""
        evidence = self.evidence.get(entry.id, [])
        if any(e.checked == entry.rev and e.result == "fail" for e in evidence):
            return "failed"
        shown = [int(a.props["shows"]) for a in entry.children("argument")]
        if any(rev != entry.rev for rev in [e.checked for e in evidence] + shown):
            return "outdated"
        return None

    def state(self, entry: Entry) -> str:
        blocked = self._state_without_open(entry)
        if blocked or entry.id in self.verified:
            return blocked or "verified"
        return "not-tested" if self._waits_for_board(entry) else "open"

    def _waits_for_board(self, entry: Entry) -> bool:
        """Returns whether all that is missing are the results of board tests that exist."""
        results = {e.result for e in self.evidence.get(entry.id, []) if isinstance(e.where, Board)}
        return results <= {"pass", "none"} and all("board" in m.props for m in self.missing(entry, self.verified))

    def outdated(self, entry: Entry) -> List[Node]:
        """Returns the links of the entry, and those of its decisions to it, that name an old revision."""
        found = []
        for node, decision, rev in entry.sources():
            present = self.decisions.get(decision, rev)
            if present != rev:
                found.append(Node("outdated", [str(node.args[0])], {"link": node.name, "present": present}, [], 0))
        for node in entry.children("design"):
            if node.props["meets"] != entry.rev:
                props: Dict[str, Value] = {"from": str(node.args[0]), "link": "meets", "present": entry.rev}
                found.append(Node("outdated", [f"{entry.id}@{node.props['meets']}"], props, [], 0))
        return found

    def summary(self, commit: str) -> List[Node]:
        with_gap = self.with_gap()
        nodes = [Node("summary", [], {"format": FORMAT, "commit": commit}, [], 0)]
        nodes += [Node("no-design", [part], {}, [], 0) for part in self.without_design()]
        for node in self.nodes[1:]:
            if node.name == "requirement":
                node = Node(node.name, node.args, node.props, node.children + self._result(Entry(node), with_gap), 0)
            elif node.name == "assumption":
                node = Node(node.name, node.args, node.props, node.children + self.outdated(Entry(node)), 0)
            nodes.append(node)
        return nodes

    def _result(self, entry: Entry, with_gap: Set[str]) -> List[Node]:
        evidence = self.evidence.get(entry.id, [])
        lower = self.lower(entry)
        gaps = self.gaps(entry)
        coverage: Dict[str, Value] = {
            "design": bool(self.current_designs(entry)),
            "closed": not gaps,
            "lower": bool(lower),
            "test": bool(evidence or entry.children("argument")),
            "passed": entry.id in self.verified,
        }
        return [
            Node("state", [self.state(entry)], {}, [], 0),
            Node("coverage", [], coverage, [], 0),
            *gaps,
            *[_gap(low.id, "lower") for low in lower if low.id in with_gap],
            *self.outdated(entry),
            *self.missing(entry, self.verified),
            *[e.node() for e in evidence],
            *[log.node() for log in dict.fromkeys(e.program_log for e in evidence) if log],
        ]


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the verification summary of the master file.")
    parser.add_argument("--master", required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--reports", nargs="*", default=[])
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    try:
        nodes = read_nodes(args.master, "master")
        revisions = {e.id: e.rev for e in entries_of(nodes) if e.kind == "requirement"}
        evidence: Dict[str, List[Evidence]] = defaultdict(list)
        for path in args.reports:
            for name, found in read_report(path, revisions).items():
                evidence[name] += found
    except (FileError, KdlError) as e:
        print(e, file=sys.stderr)
        return 1
    write_nodes(args.out, Verifier(nodes, evidence).summary(args.commit))
    return 0


if __name__ == "__main__":
    sys.exit(main())
