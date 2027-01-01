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
"""Lays out the verification summary as the tree of the requirements, one HTML page.

    tree.py --summary <summary.kdl> --out <tree.html> [--report <name of the report>]

The tree leads from each requirement on the system over the decisions that meet
it to the requirements below. It shows how they fit together, so the tests and
the needs are hidden until a switch shows them. Without JavaScript, the page
shows everything.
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
from page import REPORT, document  # noqa: E402
from view import Summary, code, esc, mark  # noqa: E402


class Tree:
    def __init__(self, nodes: List[Node], report: str = REPORT):
        self.report = report
        self.summary = Summary(nodes)
        # The items that the tree has so far. The first place of an item gets its anchor
        self.shown: Set[str] = set()

    def page(self) -> str:
        return document("Tree of the requirements", self.summary, f"""<p><a href="{esc(self.report)}">Report</a></p>
<p>From a requirement on the system, over the decisions that meet it, to the requirements below. A click opens an item.
A requirement with several decisions above it is complete below the first one, and a link below the others.</p>
<p class="key"><span class="top">Requirement on the system</span> <span class="des">Design decision</span>
<span class="low">Requirement below</span></p>
<p id="controls" hidden>Show <label><input type="checkbox" id="tests" autocomplete="off"> Tests</label>
<label><input type="checkbox" id="need" autocomplete="off"> Need</label>
<button id="open">Open all</button> <button id="close">Close all</button></p>
<div id="nodes">
{self.tree()}</div>""", CSS, SCRIPT)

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
        # An item whose source is in another subproject has no place below a decision
        lost = [e for e in self.summary.entries.values() if e.id not in self.shown]
        if lost:
            out.append("<h3>Without a requirement above</h3>\n")
            out += [self.item(e, "low") for e in lost if e.id not in self.shown]
        return "".join(out)

    def anchor(self, name: str) -> str:
        if name in self.shown:
            return ""
        self.shown.add(name)
        return f' id="{esc(name)}"'

    def item(self, entry: Entry, css: str, source: Node | None = None) -> str:
        """Returns an entry, in one line with a link if the tree has it already. `source` is its
        link to the decision that it is below."""
        label = ""
        reasons: List[str] = []
        if source is not None:
            kind = "assumption, " if entry.kind == "assumption" else ""
            label = f'<span class="label">{self.summary.part_title(entry.part)}, {kind}{source.name}</span> '
            reasons = [f"Reason: {esc(reason.args[0])}" for reason in source.children]
        name = code(f"{entry.id}@{entry.rev}")
        line = f"{esc(entry.value('title'))} {label}{self.summary.marks(entry)}"
        if entry.id in self.shown:
            return f'<div class="{css}"><p>{_link(entry.id, name)} {line}</p>\n{_notes(reasons)}</div>\n'
        anchor = self.anchor(entry.id)
        above = split_link(str(source.args[0]))[0] if source is not None else None
        sources = dict.fromkeys(decision for _, decision, _ in entry.sources() if decision in self.summary.decisions)
        others = [_link(other) for other in sources if other != above]
        notes = self.summary.open_points(entry, _link)
        notes += [f"Owner: {esc(n.args[0])}" for n in entry.children("owner")]
        notes += reasons
        if others:
            notes.append(f"Also from {', '.join(others)}")
        notes += self.summary.old_links(entry)
        inner = "".join(self.decision(d, entry) for d in entry.children("design"))
        return (
            f'<details class="{css}"{anchor} open><summary title="{esc(entry.place)}">{name} {line}</summary>\n'
            f"<p>{esc(entry.value('text'))}</p>\n{_notes(notes)}"
            f'{_notes(self.summary.origin(entry), "need")}{_notes(self.summary.verification(entry), "tests")}'
            f"{inner}</details>\n"
        )

    def decision(self, node: Node, above: Entry) -> str:
        name, rev = split_link(str(node.args[0]))
        marks = []
        if node.props["meets"] != above.rev:
            marks.append(mark("outdated", f"↻ checked for @{node.props['meets']}"))
        opened = [f"Not defined: {esc(c.args[0])}" for c in node.children if c.name == "open"]
        marks += [mark("open", "△ open point") for _ in opened]
        others = [_link(other) for other in self.summary.met[name] if other != above.id]
        if others:
            opened.append(f"Also for {', '.join(others)}")
        text = "".join(f"<p>{esc(c.args[0])}</p>\n" for c in node.children if c.name == "text")
        anchor = self.anchor(name)
        inner = "".join(self.item(low, "low", source) for low, source in self.summary.below[name])
        return (
            f'<details class="des"{anchor} open><summary title="{esc(node.props["at"])}">{code(f"{name}@{rev}")} '
            f'{esc(node.props["title"])} {" ".join(marks)}</summary>\n{text}{_notes(opened)}{inner}</details>\n'
        )


def _link(name: str, shown: str | None = None) -> str:
    """Returns the identifier as a link to its item, which is complete in one place of the tree."""
    return f'<a href="#{esc(name)}">{shown or code(name)}</a>'


def _notes(lines: List[str], group: str = "") -> str:
    """Returns the notes of an item. `group` is the switch that shows them, if they have one."""
    return "".join(f'<div class="{f"note {group}" if group else "note"}">{line}</div>\n' for line in lines)


CSS = """.top,.des,.low{border-left:3px solid var(--top);padding-left:.6rem}
.des{border-color:var(--des)}.low{border-color:var(--low)}
.key span{display:inline-block;margin-right:1.2rem}
#controls{position:sticky;top:0;margin:0;padding:.5rem 0;background:var(--bg)}#controls[hidden]{display:none}
#nodes details,#nodes div{scroll-margin-top:3rem}
.switched .tests,.switched .need{display:none}
.switched.tests-on .tests,.switched.need-on .need{display:block}
"""

# Only the script hides something, so that nothing is lost without it. A log stays folded until a click
SCRIPT = """
const nodes=document.getElementById('nodes');
function fold(open){for(const d of nodes.querySelectorAll(open?'details:not(.log)':'details'))d.open=open}
for(const name of ['tests','need']){const box=document.getElementById(name);
const set=()=>nodes.classList.toggle(name+'-on',box.checked);box.onchange=set;set()}
document.getElementById('open').onclick=()=>fold(true);
document.getElementById('close').onclick=()=>fold(false);
nodes.classList.add('switched');fold(false);document.getElementById('controls').hidden=false;reveal();
"""


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the tree of the requirements.")
    parser.add_argument("--summary", required=True)
    parser.add_argument("--report", default=REPORT, help="file name of the report in the same directory")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    try:
        nodes = read_nodes(args.summary, "summary")
    except (FileError, KdlError) as e:
        print(e, file=sys.stderr)
        return 1
    write_changed(args.out, Tree(nodes, args.report).page())
    return 0


if __name__ == "__main__":
    sys.exit(main())
