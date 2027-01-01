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

"""Reads the verification summary and shows its items as HTML.

The page of the report and the pages of the documents show an item with the
same marks and notes.
"""

from __future__ import annotations

import html
import os
import sys
from collections import defaultdict
from typing import Callable, Dict, List, Set, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from entries import Entry, entries_of, split_link  # noqa: E402
from kdl import Node  # noqa: E402

# The sign and the name of each state, the same in each part of the page
STATES = {
    "verified": ("✓", "verified"),
    "failed": ("✗", "failed"),
    "outdated": ("↻", "outdated"),
    "not-tested": ("◌", "waits for a board"),
    "open": ("○", "open"),
}
# The reasons in `missing`: what the requirement waits for
REASONS = {
    "no-test": "no test names it",
    "no-analysis": "no analysis shows it",
    "not-run": "not run for this commit",
    "skipped": "skipped",
    "failed": "failed",
    "old-revision": "only for an old revision",
    "unverified-basis": "a requirement that it uses is not verified",
    "not-stored": "no result is stored",
}
# The digits of a commit in the text
SHORT = 8
RESULTS = {"pass": "passed", "fail": "failed", "skip": "skipped", "none": "not run"}


def esc(text: object) -> str:
    return html.escape(str(text))


def code(name: str) -> str:
    return f"<code>{esc(name)}</code>"


def step(entry: Entry, key: str) -> bool:
    return bool(entry.children("coverage")[0].props[key])


def gaps_of(entry: Entry) -> List[str]:
    """Returns what has a gap, each once: an entry can have two reasons."""
    return list(dict.fromkeys(str(n.args[0]) for n in entry.children("gap")))


def has_no_decision(entry: Entry) -> bool:
    return any(n.props["reason"] == "no-decision" for n in entry.children("gap"))


def where(node: Node) -> str:
    """Returns the text for the environment of a method or of evidence, empty for one without."""
    if "on" not in node.props:
        return ""
    board = f" {code(str(node.props['board']))}" if "board" in node.props else ""
    return f" on {node.props['on']}{board}"


def earlier(node: Node) -> str:
    """Returns the text for the run with another commit of evidence or of a missing test, if it has one."""
    runs = [n for n in node.children if n.name == "earlier"]
    return "".join(f", {RESULTS[str(n.props['result'])]} with {code(str(n.args[0])[:SHORT])}" for n in runs)


def with_log(line: str, node: Node) -> str:
    """Returns the line for a node, which opens the log of the node if it has one."""
    logs = [n for n in node.children if n.name == "log"]
    if not logs:
        return line
    return f'<details class="log"><summary>{line}</summary><pre>{esc(logs[0].args[0])}</pre></details>'


def _scenario(node: Node) -> str:
    """Returns the text of a scenario, empty for a test in code."""
    return next((str(n.args[0]) for n in node.children if n.name == "text"), "")


def _test(node: Node) -> str:
    """Returns what a piece of evidence is, where it ran, and its name. The text of a scenario has the name already."""
    if _scenario(node):
        return f"Scenario{where(node)}"
    if "cases" in node.props:
        return f"All {node.props['cases']} cases{where(node)} of {code(str(node.args[0]))}"
    return f"Test case{where(node)} {code(str(node.args[0]))}"


def _names(names: Dict[str, None]) -> str:
    return ", ".join(code(name) for name in names)


def is_by_inspection(entry: Entry) -> bool:
    """Returns whether only an inspection can verify the entry. It stays open, as no result is stored."""
    return bool(entry.children("inspection")) and not entry.children("test", "analysis")


def mark(css: str, text: str) -> str:
    return f'<b class="{css}">{text}</b>'


def count(number: int, noun: str) -> str:
    return f"{number} {noun}{'' if number == 1 else 's'}"


class Summary:
    """The items of a summary, and what is above and below each."""

    def __init__(self, nodes: List[Node]):
        self.commit = str(nodes[0].props["commit"])
        self.without_design = [str(n.args[0]) for n in nodes if n.name == "no-design"]
        self.unchecked = [n for n in nodes if n.name == "unchecked"]
        self.entries = {e.id: e for e in entries_of(nodes)}
        self.requirements = [e for e in self.entries.values() if e.kind == "requirement"]
        parents = {str(n.args[0]): n.props.get("in") for n in nodes if n.name == "part"}
        # In the order of the files, the parts without a parent first
        self.parts = sorted(parents, key=lambda name: parents[name] is not None)
        self.tops = {name for name, parent in parents.items() if parent is None}
        # Each decision once, from the first requirement that has it
        self.decisions: Dict[str, Node] = {}
        self.met: Dict[str, List[str]] = defaultdict(list)
        for entry in self.requirements:
            for node in entry.children("design"):
                name = split_link(str(node.args[0]))[0]
                self.decisions.setdefault(name, node)
                self.met[name].append(entry.id)
        self.below: Dict[str, List[Tuple[Entry, Node]]] = defaultdict(list)
        for entry in self.entries.values():
            for node, decision, _ in entry.sources():
                self.below[decision].append((entry, node))

    def part_title(self, name: str) -> str:
        return "System" if name in self.tops else name.replace("-", " ").capitalize()

    def parts_of(self, decision: str) -> Set[str]:
        """Returns the parts of the requirements that a decision meets."""
        return {self.entries[name].part for name in self.met[decision]}

    def marks(self, entry: Entry) -> str:
        if entry.kind == "assumption":
            return ""
        state = str(entry.value("state"))
        sign, text = STATES[state]
        if state == "open" and is_by_inspection(entry):
            text = "open, by inspection only"
        if state == "not-tested":
            boards = dict.fromkeys(esc(n.props["board"]) for n in entry.children("missing"))
            text += ": " + ", ".join(boards)
        if state == "failed":
            # A test that passed on the other boards has failed only where the mark says
            failed = [n.props for n in entry.children("evidence")
                      if n.props["result"] == "fail" and n.props["checked"] == entry.rev]
            text += ": " + ", ".join(dict.fromkeys(esc(p.get("board", p["on"])) for p in failed))
        # The state "open" is that of most requirements, and "open" the style of a warning
        out = [mark("none" if state in ("open", "not-tested") else state, f"{sign} {text}")]
        gaps = gaps_of(entry)
        if gaps:
            own = [g for g in gaps if g == entry.id or g in self.decisions]
            where = "gap in the design" if own else "gap below"
            # Without this word, the mark "verified" beside it would look like the end of the work
            out.append(mark("open", f"△ not finished: {where}" if state == "verified" else f"△ {where}"))
        if entry.children("outdated"):
            out.append(mark("outdated", "↻ link outdated"))
        return " ".join(out)

    def waits_for(self, entry: Entry, show: Callable[[str], str]) -> List[str]:
        """Returns what an entry that is not verified waits for: each method without passed evidence
        with the reason, and the open points of the entry and its decisions."""
        out = [f"{esc(n.args[0]).capitalize()}{where(n)}: {REASONS[str(n.props['reason'])]}{earlier(n)}"
               + (f". Intended: {esc(n.args[1])}" if len(n.args) > 1 else "")
               for n in entry.children("missing")]
        out += [f"Not defined: {esc(n.args[0])}" for n in entry.children("open")]
        decisions = [g for g in gaps_of(entry) if g in self.decisions]
        out += [f"Not defined in {show(name)}: {esc(c.args[0])}"
                for name in decisions for c in self.decisions[name].children if c.name == "open"]
        # Two methods on the same board wait for the same run
        return list(dict.fromkeys(out))

    def notes(self, entry: Entry, show: Callable[[str], str]) -> List[str]:
        """Returns everything about an entry but its text and its links up and down. `show` gives
        the HTML of an identifier."""
        return [
            *self.open_points(entry, show),
            *self.origin(entry),
            *[f"Owner: {esc(n.args[0])}" for n in entry.children("owner")],
            *self.verification(entry),
            *self.old_links(entry),
        ]

    def open_points(self, entry: Entry, show: Callable[[str], str]) -> List[str]:
        """Returns what is not defined in an entry, and the items with a gap that it depends on."""
        out = [f"Not defined: {esc(n.args[0])}" for n in entry.children("open")]
        if has_no_decision(entry):
            out.append("Gap: no design decision")
        others = [show(g) for g in gaps_of(entry) if g != entry.id]
        return out + ([f"Gap in: {', '.join(others)}"] if others else [])

    def origin(self, entry: Entry) -> List[str]:
        """Returns where an entry comes from: the words of the user, or a problem that they reported."""
        return [
            *[f"Need: “{esc(n.args[0])}” {esc(n.props['from'])}" for n in entry.children("need")],
            *[f"Proposal, approved in {esc(n.props['from'])}: {esc(n.args[0])}" for n in entry.children("proposal")],
            *[f"Problem: {esc(n.args[0])}" for n in entry.children("problem")],
        ]

    def old_links(self, entry: Entry) -> List[str]:
        out = []
        for node in entry.children("outdated"):
            origin = f" from <code>{esc(node.props['from'])}</code>" if "from" in node.props else ""
            out.append(f"Link to old revision{origin}: <code>{esc(node.args[0])}</code>, present @{node.props['present']}")
        return out

    def board_runs(self) -> str:
        """Returns the boards whose results count for this commit, and the commits of the earlier runs of the others."""
        ran: Dict[str, None] = {}
        others: Dict[str, Dict[str, None]] = {}
        for entry in self.requirements:
            for node in entry.children("evidence"):
                if "board" in node.props:
                    board = str(node.props["board"])
                    earlier_runs = {str(n.args[0])[:SHORT]: None for n in node.children if n.name == "earlier"}
                    others.setdefault(board, {}).update(earlier_runs)
                    if node.props["result"] != "none":
                        ran[board] = None
        text = [f"Boards with results for this commit: {_names(ran) if ran else 'none'}."]
        groups: Dict[str, Dict[str, None]] = {}
        for board, commits in others.items():
            if board not in ran:
                groups.setdefault(f"Earlier run with {_names(commits)}" if commits else "No run", {})[board] = None
        return " ".join(text + [f"{title}: {_names(boards)}." for title, boards in groups.items()])

    def verification(self, entry: Entry) -> List[str]:
        """Returns how an entry is verified: each method, the tests and analyses that name the
        entry with their results, and what is missing."""
        out: List[str] = []
        note = out.append
        missing = entry.children("missing")

        for node in entry.children("test", "analysis", "inspection"):
            note(f"Intended {node.name}{where(node)}{': ' + esc(node.args[0]) if node.args else ''}")
            own = [n for n in missing if "board" not in n.props and n.args == [node.name, *node.args]
                   and n.props.get("on") == node.props.get("on")]
            for reason in own[:1]:
                note(mark("open", f"Missing: {REASONS[str(reason.props['reason'])]}"))
        evidence = entry.children("evidence")
        # A scenario says what it shows, so it comes before the tests in code. Its text is there once, above its
        # results on the computer and on each board
        texts = [*dict.fromkeys(text for n in evidence if (text := _scenario(n))), ""]
        shown = ""
        for node in sorted(evidence, key=lambda n: texts.index(_scenario(n))):
            text = _scenario(node)
            above = f'<pre class="scenario">{esc(text)}</pre>' if text and text != shown else ""
            shown = text
            # Without this word, a test that says nothing about its run would look like one of another kind
            silent = node.props["result"] != "none" and not any(n.name == "log" for n in node.children)
            note(above + with_log(
                f"{_test(node)}, {RESULTS[str(node.props['result'])]}{earlier(node)}, "
                f"for @{node.props['checked']}: {esc(node.props['at'])}{', no log' if silent else ''}", node))
        for node in entry.children("program-log"):
            note(with_log(f"Log of {code(str(node.args[0]))}{where(node)} outside of its test cases", node))
        for node in entry.children("argument"):
            note(f"Analysis <code>{esc(node.args[0])}</code> {esc(node.props['title'])}: {esc(node.props['at'])}")
        runs = [f"Missing: {esc(n.args[0])}{where(n)}, {REASONS[str(n.props['reason'])]}{earlier(n)}"
                for n in missing if "board" in n.props]
        # Two methods on the same board wait for the same run
        out += [mark("open", text) for text in dict.fromkeys(runs)]
        return out
