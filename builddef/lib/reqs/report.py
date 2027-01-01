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

The page starts with the state of each part in one line, and with what the
requirements wait for. It has the requirements of each part with their tests,
the coverage of each part, the gaps by name, and the tree from each requirement
on the system over its decisions to the requirements below, and with a
comparison what changed since another version. It needs no other file and no
network. Every state and step comes from the summary: this program only counts
and arranges them.
"""

from __future__ import annotations

import argparse
import os
import sys
from typing import List, Set

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from entries import Entry, FileError, read_nodes, split_link, write_changed  # noqa: E402
from kdl import KdlError, Node  # noqa: E402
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
    def __init__(self, nodes: List[Node], comparison: List[Node] | None = None):
        self.comparison = comparison
        self.summary = Summary(nodes)
        # The first place of an item in the tree gets its anchor
        self.anchored: Set[str] = set()

    def of_part(self, part: str) -> List[Entry]:
        return [r for r in self.summary.requirements if r.part == part]

    # Parts of the page

    def page(self) -> str:
        parts = len({r.part for r in self.summary.requirements})
        # The tree comes first, since the links of the other parts lead to its anchors
        tree = self.tree()
        changes_link = ' · <a href="#changes">Changes</a>' if self.comparison else ""
        return f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width">
<title>Requirements of NodeFlight</title>
<style>{CSS}</style>
</head>
<body>
<h1>Requirements of NodeFlight</h1>
<p>Commit <code>{esc(self.summary.commit)}</code>. {count(len(self.summary.requirements), "requirement")}
on {count(parts, "part")},
{count(len(self.summary.decisions), "design decision")}.</p>
<p><a href="#missing">What is missing</a> · <a href="#parts">Requirements</a> ·
<a href="#coverage">Coverage</a> · <a href="#gaps">Gaps</a> · <a href="#tree">Tree</a>{changes_link}</p>
{self.overview()}
<h2 id="missing">What is missing</h2>
{self.missing()}
<h2 id="parts">Requirements</h2>
<p>Each requirement once, below its part, with the tests that name it. An identifier leads to its place in the tree.</p>
<div id="lists">
{self.parts()}</div>
<h2 id="coverage">Coverage</h2>
<p>How many requirements have reached each step.</p>
{self.coverage()}
<h2 id="gaps">Gaps</h2>
{self.gaps()}
{self.changes() if self.comparison else ""}<h2 id="tree">Tree</h2>
<p>From a requirement on the system, over the decisions that meet it, to the requirements below. A click opens an item.
An item with several items above it appears below each of them.</p>
<p class="key"><span class="top">Requirement on the system</span> <span class="des">Design decision</span>
<span class="low">Requirement below</span></p>
<p><button onclick="fold(true)">Open all</button> <button onclick="fold(false)">Close all</button></p>
<div id="nodes">
{tree}</div>
<script>{SCRIPT}</script>
</body>
</html>
"""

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
                notes = "".join(f'<p class="note">{line}</p>\n' for line in lines)
                out.append(
                    f"<section><p>{self.reference(entry.id)} <strong>{esc(entry.value('title'))}</strong> "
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
        """Returns the identifier, with a link to its place in the tree if it has one."""
        code = f"<code>{esc(name)}</code>"
        return f'<a href="#{esc(name)}">{code}</a>' if name in self.anchored else code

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

    # The tree

    def tree(self) -> str:
        out: List[str] = []
        chapter = None
        for entry in self.summary.requirements:
            if entry.part not in self.summary.tops:
                continue
            if entry.chapter != chapter:
                chapter = entry.chapter
                out.append(f"<h3>{esc(chapter)}</h3>\n")
            out.append(self.item(entry, "top"))
        # A requirement whose source is in another subproject has no place below a decision
        lost = [e for e in self.summary.requirements if e.id not in self.anchored]
        if lost:
            out.append("<h3>Without a requirement above</h3>\n")
            for entry in lost:
                if entry.id not in self.anchored:
                    out.append(self.item(entry, "low"))
        return "".join(out)

    def anchor(self, name: str) -> str:
        if name in self.anchored:
            return ""
        self.anchored.add(name)
        return f' id="{esc(name)}"'

    def item(self, entry: Entry, css: str, source: Node | None = None) -> str:
        anchor = self.anchor(entry.id)
        label = ""
        if source is not None:
            kind = "assumption, " if entry.kind == "assumption" else ""
            label = f'<span class="label">{self.summary.part_title(entry.part)}, {kind}{source.name}</span> '
        inner = "".join(self.decision(d, entry) for d in entry.children("design"))
        lines = [*self.summary.notes(entry, source, code), esc(entry.place)]
        notes = "".join(f'<p class="note">{line}</p>\n' for line in lines)
        return (
            f'<details class="{css}"{anchor}><summary><code>{esc(entry.id)}@{entry.rev}</code> '
            f"{esc(entry.value('title'))} {label}{self.summary.marks(entry)}</summary>\n"
            f"<p>{esc(entry.value('text'))}</p>\n{notes}{inner}</details>\n"
        )

    def decision(self, node: Node, above: Entry) -> str:
        name, rev = split_link(str(node.args[0]))
        others = [code(other) for other in self.summary.met[name] if other != above.id]
        also = f' <span class="label">also for {", ".join(others)}</span>' if others else ""
        marks = []
        if node.props["meets"] != above.rev:
            marks.append(mark("outdated", f"↻ checked for @{node.props['meets']}"))
        opened = [str(c.args[0]) for c in node.children if c.name == "open"]
        marks += [mark("open", "△ open point") for _ in opened]
        inner = "".join(self.item(low, "low", source) for low, source in self.summary.below[name])
        text = "".join(f"<p>{esc(c.args[0])}</p>\n" for c in node.children if c.name == "text")
        text += "".join(f'<p class="note">Not defined: {esc(o)}</p>\n' for o in opened)
        return (
            f'<details class="des"{self.anchor(name)}><summary><code>{esc(name)}@{rev}</code> '
            f'{esc(node.props["title"])} {" ".join(marks)}{also}</summary>\n'
            f'{text}<p class="note">{esc(node.props["at"])}</p>\n{inner}</details>\n'
        )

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


CSS = """
:root{--bg:#fff;--ink:#1d2733;--soft:#5b6875;--line:#d9dfe5;--fill:#2a6fb5;--track:#e8edf2;
--top:#b8962e;--des:#4f81b8;--low:#5b9a6c;--bad:#a8321f;--warn:#8a5a00;--good:#2f6d3f}
@media(prefers-color-scheme:dark){:root{--bg:#14181d;--ink:#e4e9ee;--soft:#9aa7b4;--line:#323b45;
--fill:#5b9bdc;--track:#29313a;--top:#d3b04a;--des:#7ba7d6;--low:#7dbb8d;--bad:#f0917f;
--warn:#e0b060;--good:#86c998}}
body{margin:0 auto;max-width:60rem;padding:1.5rem 1rem 4rem;background:var(--bg);color:var(--ink);
font:15px/1.5 system-ui,sans-serif}
h1{font-size:1.6rem;margin:0 0 .3rem}
h2{font-size:1.25rem;margin:2.4rem 0 .5rem;padding-top:.8rem;border-top:1px solid var(--line)}
h3{font-size:1rem;margin:1.3rem 0 .4rem}
p{margin:.4rem 0}small,.note,.label,.none{color:var(--soft)}.note,.label{font-size:.88rem}
a{color:var(--fill)}code{font-size:.86rem}
table{border-collapse:collapse;width:100%}
th{text-align:left;color:var(--soft);font-weight:500}
td,th{padding:.35rem .6rem .35rem 0;border-bottom:1px solid var(--line);vertical-align:top}
.name{min-width:17rem}.name small{display:block}.wide{padding-top:.7rem;width:100%}
.num{white-space:nowrap;text-align:right;font-variant-numeric:tabular-nums}
.bar{height:10px;border-radius:4px;background:var(--track);overflow:hidden}
.bar i{display:block;height:100%;background:var(--fill)}
details{margin:.15rem 0}details>*:not(summary){margin-left:1.2rem}
summary{cursor:pointer;padding:.15rem 0}
.top,.des,.low{border-left:3px solid var(--top);padding-left:.6rem}
.des{border-color:var(--des)}.low{border-color:var(--low)}
.key span{display:inline-block;margin-right:1.2rem}
section{margin:.8rem 0;padding-top:.5rem;border-top:1px solid var(--line)}section p{margin:.2rem 0}
summary b,li b,td b,section b{font-weight:600;font-size:.82rem;white-space:nowrap}.note b{white-space:normal}
b.open,p.open,b.outdated{color:var(--warn)}b.failed,td.failed{color:var(--bad)}b.verified{color:var(--good)}
details:target>summary{background:var(--track)}
@media(max-width:40rem){.name{min-width:0}.wide{display:none}}
"""

# A link to an item opens the items around it
SCRIPT = """
function fold(open){for(const d of document.querySelectorAll('#nodes details'))d.open=open}
function reveal(){const t=document.getElementById(decodeURIComponent(location.hash.slice(1)));
if(!t||!t.closest('#nodes,#lists'))return;
for(let d=t;d;d=d.parentElement)if(d.tagName==='DETAILS')d.open=true;
t.scrollIntoView()}
addEventListener('hashchange',reveal);reveal();
"""


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the report of the requirements.")
    parser.add_argument("--summary", required=True)
    parser.add_argument("--comparison")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    try:
        nodes = read_nodes(args.summary, "summary")
        comparison = read_nodes(args.comparison, "comparison") if args.comparison else None
    except (FileError, KdlError) as e:
        print(e, file=sys.stderr)
        return 1
    write_changed(args.out, Report(nodes, comparison).page())
    return 0


if __name__ == "__main__":
    sys.exit(main())
