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

"""Lays out the verification summary as one HTML page.

    report.py --summary <summary.kdl> --out <report.html> [--comparison <comparison.kdl>]
              [--tree <name of the tree>]

The page starts with the state of each part in one line, and with what the
requirements wait for. It has the requirements of each part with their tests,
the coverage of each part, and the gaps by name, and with a comparison what
changed since another version. The tree of the requirements is a page beside it,
see tree.py. It needs no network. Every state and step comes from the summary:
this program only counts and arranges them.
"""

from __future__ import annotations

import argparse
import os
import sys
from typing import List

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from entries import Entry, FileError, read_nodes, split_link, write_changed  # noqa: E402
from kdl import KdlError, Node  # noqa: E402
from page import TREE, document  # noqa: E402
from view import STATES, Summary, code, count, esc, has_no_decision, is_by_inspection, mark, step  # noqa: E402

# The steps of the coverage: name in the summary, title and condition
STEPS = (
    ("design", "Design decision", "A decision meets the present revision"),
    ("closed", "Design without a gap", "Neither the requirement nor its decisions leave something undefined"),
    ("lower", "Lower requirement", "A requirement on another part comes from one of the decisions"),
    ("test", "Test exists", "A test or an analysis names it, also in an old revision"),
    ("passed", "Verified", "Each verification method has passed evidence for the present revision"),
)

# The steps that a part without a design document cannot have
DESIGN_STEPS = ("design", "closed", "lower")
NO_DESIGN = "no design document"

# The columns of the overview: the states of each. Each requirement is in one of them
COLUMNS = (("verified",), ("not-tested",), ("open",), ("failed", "outdated"))

# The kinds of changes in a comparison
CHANGES = {
    "added": "Added",
    "removed": "Removed",
    "revised": "New revision",
    "unrevised": "Changed without a new revision",
    "open-point": "Open point added, changed or closed, same revision",
    "relinked": "Other links, same text",
}


class Report:
    def __init__(self, nodes: List[Node], comparison: List[Node] | None = None, tree: str = TREE):
        self.tree = tree
        self.comparison = comparison
        self.summary = Summary(nodes)

    def of_part(self, part: str) -> List[Entry]:
        return [r for r in self.summary.requirements if r.part == part]

    # Parts of the page

    def page(self) -> str:
        changes_link = ' · <a href="#changes">Changes</a>' if self.comparison else ""
        return document("Requirements of NodeFlight", self.summary, f"""<p><a href="{esc(self.tree)}">Tree of the requirements</a></p>
<p><a href="#missing">What is missing</a> · <a href="#parts">Requirements</a> · <a href="#coverage">Coverage</a> ·
<a href="#gaps">Gaps</a>{changes_link}</p>
{self.overview()}
<h2 id="missing">What is missing</h2>
{self.missing()}
<h2 id="parts">Requirements</h2>
<p>Each requirement once, below its part, with the tests that name it. An identifier leads to its place in the tree.</p>
{self.parts()}<h2 id="coverage">Coverage</h2>
<p>How many requirements have reached each step.</p>
{self.coverage()}
<h2 id="gaps">Gaps</h2>
{self.gaps()}
{self.changes() if self.comparison else ""}""", script="reveal();")

    def overview(self) -> str:
        """Returns the table with the state of each part. The column of the failures is left out
        when it is empty, and is never hidden otherwise."""
        states = [str(r.value("state")) for r in self.summary.requirements]
        columns = [of for of in COLUMNS if "failed" not in of or any(s in of for s in states)]

        def line(title: str, entries: List[Entry]) -> str:
            numbers = [sum(1 for r in entries if r.value("state") in of) for of in columns]
            shown = [
                f'<td class="num{" failed" if "failed" in of and number else "" if number else " none"}">{number}</td>'
                for number, of in zip(numbers, columns)
            ]
            return f'<tr><td>{title}</td>{"".join(shown)}<td class="num">{len(entries)}</td></tr>\n'

        head = "".join(f'<th class="num">{" or ".join(STATES[s][1] for s in of).capitalize()}</th>' for of in columns)
        rows = [
            line(f'<a href="#part-{esc(p)}">{self.summary.part_title(p)}</a>', self.of_part(p))
            for p in self.summary.parts
            if self.of_part(p)
        ]
        return (
            f'<table class="overview">\n<tr><th>Part</th>{head}<th class="num">Requirements</th></tr>\n'
            f'{"".join(rows)}{line("<b>All</b>", self.summary.requirements)}</table>'
        )

    def missing(self) -> str:
        """Returns the lists of the requirements that are not verified, each with what it waits for."""
        return "".join(self.waiting(state) for state in ("failed", "outdated", "not-tested", "open"))

    def parts(self) -> str:
        """Returns the requirements of each part, each once: its text, its state and its tests."""
        out = []
        for part in self.summary.parts:
            own = self.of_part(part)
            if not own:
                continue
            title = f"{self.summary.part_title(part)}: {count(len(own), 'requirement')}"
            out.append(f'<details id="part-{esc(part)}"><summary>{title}</summary>\n')
            chapter = ""
            for entry in own:
                if entry.chapter != chapter:
                    chapter = entry.chapter
                    out.append(f"<h3>{esc(chapter)}</h3>\n")
                lines = [f"Not defined: {esc(n.args[0])}" for n in entry.children("open")]
                lines += self.summary.verification(entry)
                notes = "".join(f'<div class="note">{line}</div>\n' for line in lines)
                out.append(
                    f'<section id="{esc(entry.id)}"><p>{self.in_tree(entry.id)} '
                    f"<strong>{esc(entry.value('title'))}</strong> "
                    f"{self.summary.marks(entry)}</p>\n<p>{esc(entry.value('text'))}</p>\n{notes}</section>\n"
                )
            out.append("</details>\n")
        return "".join(out)

    def coverage(self) -> str:
        out = []
        for part in self.summary.parts:
            own = self.of_part(part)
            if not own:
                continue
            out.append(f"<h3>{self.summary.part_title(part)}, {count(len(own), 'requirement')}</h3>\n<table>\n")
            for key, title, hint in STEPS:
                number = sum(1 for r in own if step(r, key))
                # The parts below the subsystems have no requirements yet, so a 0 there is no gap
                if key == "lower" and number == 0 and part not in self.summary.tops:
                    continue
                if key in DESIGN_STEPS and part in self.summary.without_design:
                    out.append(
                        f'<tr><td class="name">{title}<small>{hint}</small></td>'
                        f'<td class="num none" colspan="2">{NO_DESIGN}</td></tr>\n'
                    )
                    continue
                width = 100 * number / len(own)
                out.append(
                    f'<tr><td class="name">{title}<small>{hint}</small></td>'
                    f'<td class="wide"><div class="bar"><i style="width:{width:.1f}%"></i></div></td>'
                    f'<td class="num">{number} of {len(own)}</td></tr>\n'
                )
            out.append("</table>\n")
            unfinished = [r for r in own if r.value("state") == "verified" and r.children("gap")]
            if unfinished:
                number = count(len(unfinished), "verified requirement")
                out.append(f'<p class="open"><b>△ Not finished, gap in the design or below: {number}</b></p>\n')
        return "".join(out)

    def gaps(self) -> str:
        out = [
            f'<p class="open">△ {self.summary.part_title(part)}: {NO_DESIGN} for its '
            f'{count(len(self.of_part(part)), "requirement")}</p>\n'
            for part in self.summary.without_design
        ]
        verified = [r for r in self.summary.requirements if r.value("state") == "verified" and r.children("gap")]
        out.append(self.listed("Verified requirements with a gap in the design or below", verified))
        inspected = [r for r in self.summary.requirements if is_by_inspection(r)]
        out.append(self.listed("Open requirements, by inspection only", inspected))
        for part in self.summary.parts:
            missing = [r for r in self.of_part(part) if has_no_decision(r)]
            if self.of_part(part) and part not in self.summary.without_design:
                title = f"{self.summary.part_title(part)}: requirements without a design decision"
                out.append(self.listed(title, missing))
        opened = [r for r in self.summary.requirements if r.children("open")]
        decisions = [n for n, node in self.summary.decisions.items() if any(c.name == "open" for c in node.children)]
        out.append(self.listed("Items with an open point", opened, decisions))
        single = [
            name
            for name in self.summary.decisions
            if all(low.part in self.summary.parts_of(name) for low, _ in self.summary.below[name])
        ]
        out.append(self.listed("Decisions without a requirement on a part below", [], single))
        old = [e for e in self.summary.entries.values() if e.children("outdated")]
        out.append(self.listed("Items with a link to an old revision", old))
        lines = [
            f"<li><code>{esc(n.args[0])}</code> from <code>{esc(n.props['from'])}</code>, {esc(n.props['at'])}</li>"
            for n in self.summary.unchecked
        ]
        out.append(_folded("Links to another subproject, not checked", lines))
        return "".join(out)

    def waiting(self, state: str) -> str:
        """Returns the list of the requirements in a state, each with what it waits for."""
        lines = [
            f"<li>{self.reference(r.id)} {esc(r.value('title'))}"
            + "".join(f'<p class="note">{line}</p>' for line in self.summary.waits_for(r, self.reference))
            + "</li>"
            for r in self.summary.requirements
            if r.value("state") == state
        ]
        return _folded(STATES[state][1].capitalize(), lines)

    def listed(self, title: str, entries: List[Entry], decisions: List[str] | None = None) -> str:
        items = [(e.id, e.value("title")) for e in entries]
        items += [(name, self.summary.decisions[name].props["title"]) for name in decisions or []]
        return _folded(title, [f"<li>{self.reference(name)} {esc(text)}</li>" for name, text in items])

    def reference(self, name: str) -> str:
        """Returns the identifier, with a link to the requirement on this page, or to another item
        in the tree. An item that only the other version of a comparison has gets none."""
        entry = self.summary.entries.get(name)
        if entry is not None and entry.kind == "requirement":
            return f'<a href="#{esc(name)}">{code(name)}</a>'
        return self.in_tree(name) if entry is not None or name in self.summary.decisions else code(name)

    def in_tree(self, name: str) -> str:
        return f'<a href="{esc(self.tree)}#{esc(name)}">{code(name)}</a>'

    # The comparison

    def changes(self) -> str:
        assert self.comparison is not None
        head, *nodes = self.comparison
        by_name = {name: [n for n in nodes if n.name == name] for name in ("part", "effect", *CHANGES)}
        out = [
            f'<h2 id="changes">Changes from {code(str(head.props["from"]))} to {code(str(head.props["to"]))}</h2>\n',
            '<table>\n<tr><th>Part</th><th>Step</th>'
            '<th class="num">Before</th><th class="num">After</th><th></th></tr>\n',
        ]
        titles = {key: title for key, title, _ in STEPS}
        for part in by_name["part"]:
            is_top = str(part.args[0]) in self.summary.tops
            steps = [s for s in part.children if is_top or s.args[0] != "lower" or _is_used(s)]
            for index, step_node in enumerate(steps):
                # A side is missing for a part without a design document
                sides = [step_node.props.get(side) for side in ("before", "after")]
                before, after = (
                    NO_DESIGN if number is None else _share(int(number), int(part.props[side]))
                    for side, number in zip(("before", "after"), sides)
                )
                change = "" if None in sides else _difference(int(sides[1]) - int(sides[0]))
                first = f'<td rowspan="{len(steps)}">{esc(part.props["title"])}</td>' if index == 0 else ""
                out.append(
                    f"<tr>{first}<td>{titles[str(step_node.args[0])]}</td>"
                    f'<td class="num">{before}</td>'
                    f'<td class="num">{after}</td><td>{change}</td></tr>\n'
                )
        out.append("</table>\n")
        out.append('<p class="note">The text of a design decision is not compared, only its revision.</p>\n')
        for name, title in CHANGES.items():
            out.append(_folded(title, [self.change(node) for node in by_name[name]]))
        out.append(_folded("Requirements with another state or step", [self.effect(n) for n in by_name["effect"]]))
        return "".join(out)

    def change(self, node: Node) -> str:
        revisions = f" @{node.props['before']} → @{node.props['after']}" if node.name == "revised" else ""
        kind = "" if node.props["kind"] == "requirement" else f' <span class="label">{esc(node.props["kind"])}</span>'
        out = [f"<li>{self.reference(str(node.args[0]))}{revisions} {esc(node.props['title'])}{kind}"]
        for field in node.children:
            if field.name == "field":
                before, after = (esc(field.props[side] or "nothing") for side in ("before", "after"))
                name = str(field.args[0]).capitalize()
                out.append(f'<p class="note">{name} before: {before}</p><p class="note">{name} now: {after}</p>')
        unchecked = [code(str(n.args[0])) for n in node.children if n.name == "unchecked"]
        if unchecked:
            out.append(f'<p class="open">Not checked for the new revision: {", ".join(unchecked)}</p>')
        return "".join(out) + "</li>"

    def effect(self, node: Node) -> str:
        titles = {key: title for key, title, _ in STEPS}
        out = [f"<li>{self.reference(str(node.args[0]))} {esc(node.props['title'])}"]
        if node.props["before"] != node.props["after"]:
            before, after = (STATES[str(node.props[side])][1] for side in ("before", "after"))
            out.append(f": {before} → {after}")
        for step_node in node.children:
            is_gain = step_node.name == "gained"
            text = f"{'▲ gained' if is_gain else '▼ lost'}: {titles[str(step_node.args[0])]}"
            out.append(" " + mark("verified" if is_gain else "failed", text))
        return "".join(out) + "</li>"


def _is_used(node: Node) -> bool:
    """A part without parts below has no lower requirements, so a 0 there is no gap."""
    return bool(node.props.get("before") or node.props.get("after"))


def _share(number: int, total: int) -> str:
    return f"{number} of {total}" if total else "–"


def _difference(number: int) -> str:
    if number == 0:
        return '<span class="none">no change</span>'
    return mark("verified", f"▲ {number} more") if number > 0 else mark("failed", f"▼ {-number} fewer")


def _folded(title: str, lines: List[str]) -> str:
    if not lines:
        return f'<p class="none">{title}: 0</p>\n'
    return f"<details><summary>{title}: {len(lines)}</summary>\n<ul>{''.join(lines)}</ul></details>\n"


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the report of the requirements.")
    parser.add_argument("--summary", required=True)
    parser.add_argument("--comparison")
    parser.add_argument("--tree", default=TREE, help="file name of the tree in the same directory")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    try:
        nodes = read_nodes(args.summary, "summary")
        comparison = read_nodes(args.comparison, "comparison") if args.comparison else None
    except (FileError, KdlError) as e:
        print(e, file=sys.stderr)
        return 1
    write_changed(args.out, Report(nodes, comparison, args.tree).page())
    return 0


if __name__ == "__main__":
    sys.exit(main())
