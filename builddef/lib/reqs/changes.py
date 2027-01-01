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
"""Lays out a comparison of two verification summaries as one HTML page.

    changes.py --summary <summary.kdl> --out <changes.html> [--comparison <comparison.kdl>]

The summary is that of the newer version. The page starts with the number of
requirements for each kind of change, and then names each one with its text
before and after. Without a comparison, it says that there is no older version,
so that the link of the other pages and the menu of the site always work.
"""

from __future__ import annotations

import argparse
import os
import sys
from typing import Dict, List, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from entries import FileError, read_nodes, write_changed  # noqa: E402
from kdl import KdlError, Node  # noqa: E402
from page import CHANGES, TREE, document  # noqa: E402
from view import SHORT, STATES, Summary, code, esc, mark  # noqa: E402

# The kinds of changes of an item, each with what it means
KINDS = {
    "added": ("New", ""),
    "revised": ("Changed", "The meaning has changed, so the requirement has a new revision."),
    "removed": ("Removed", ""),
    "unrevised": ("Changed without a new revision", "The tests still count for the old text."),
    "open-point": ("Open point added, changed or closed", ""),
    "relinked": ("Other links, same text", ""),
}
# Without a requirement, these are not in the table
RARE = ("unrevised", "open-point", "relinked")
# Those that need a look also when a push has many others
WARNED = ("unrevised",)
FIELDS = {
    "text": "Text",
    "owner": "Owner",
    "open": "Not defined",
    "verification": "Verification",
    "reason": "Reason",
    "sources": "Comes from",
    "decisions": "Met by",
}
# From the worst to the best, to tell whether a new state is a step forward
ORDER = ("failed", "outdated", "open", "not-tested", "verified")


class Changes:
    def __init__(self, nodes: List[Node], comparison: List[Node]):
        self.summary = Summary(nodes)
        self.head, *self.nodes = comparison
        self.old, self.new = (str(self.head.props[side])[:SHORT] for side in ("from", "to"))

    def page(self) -> str:
        versions = f"<p>From {code(self.old)} to {code(self.new)}.</p>\n"
        # The first version with requirements would list each of them as new
        is_first = not any(n.props["before"] for n in self.nodes if n.name == "part")
        text = "<p>The older version has no requirements.</p>\n" if is_first else self.sections()
        return _page(self.summary, versions + text)

    def sections(self) -> str:
        sections = [(key, self.items(key)) for key in KINDS]
        states = self.states()
        rows = [(f"#{key}", KINDS[key][0], len(lines)) for key, lines in sections if lines or key not in RARE]
        if states is not None:
            rows.append(("#states", "State changed", len(states)))
        body = ['<table class="overview">\n<tr><th>Requirements and assumptions</th><th class="num">Number</th></tr>\n']
        for target, title, number in rows:
            shown = f'<a href="{target}">{title}</a>' if number else title
            body.append(f'<tr><td>{shown}</td><td class="num{"" if number else " none"}">{number}</td></tr>\n')
        body.append("</table>\n")
        for key, lines in sections:
            if lines:
                title, hint = KINDS[key]
                css = ' class="open"' if key in WARNED else ""
                body.append(f'<h2 id="{key}"{css}>{title}: {len(lines)}</h2>\n')
                body.append(f'<p class="note">{hint}</p>\n' if hint else "")
                body += lines
        if states is None:
            body.append(f'<h2 id="states">States</h2>\n<p>Not compared: '
                        "one of the two versions has no results of tests.</p>\n")
        elif states:
            body.append(f'<h2 id="states">State changed: {len(states)}</h2>\n<table>\n{"".join(states)}</table>\n')
        body.append(self.decisions())
        return "".join(body)

    def items(self, key: str) -> List[str]:
        return [self.item(n) for n in self.nodes if n.name == key and n.props["kind"] != "design"]

    def item(self, node: Node) -> str:
        name = str(node.args[0])
        entry = self.summary.entries.get(name)
        revisions = f" @{node.props['before']} → @{node.props['after']}" if node.name == "revised" else ""
        kind = "" if node.props["kind"] == "requirement" else f' <span class="label">{esc(node.props["kind"])}</span>'
        marks = f" {self.summary.marks(entry)}" if entry is not None else ""
        out = [f"<section><p>{self.link(name)}{revisions} <strong>{esc(node.props['title'])}</strong>{kind}{marks}</p>\n"]
        fields = [n for n in node.children if n.name == "field"]
        if node.name in ("added", "removed"):
            out.append(f"<p>{esc(node.props['text'])}</p>\n")
        elif fields:
            out.append("<table>\n<tr><th></th><th>Before</th><th>Now</th></tr>\n")
            for field in fields:
                before, after = (esc(field.props[side]) or '<span class="none">nothing</span>' for side in ("before", "after"))
                out.append(f'<tr><th>{FIELDS[str(field.args[0])]}</th><td class="side">{before}</td><td class="side">{after}</td></tr>\n')
            out.append("</table>\n")
        unchecked = [code(str(n.args[0])) for n in node.children if n.name == "unchecked"]
        if unchecked:
            out.append(f'<p class="open">Not checked for the new revision: {", ".join(unchecked)}</p>\n')
        return "".join(out) + "</section>\n"

    def link(self, name: str) -> str:
        """Returns the identifier, with a link to its place in the tree if the new version has it."""
        known = name in self.summary.entries or name in self.summary.decisions
        return f'<a href="{TREE}#{esc(name)}">{code(name)}</a>' if known else code(name)

    def states(self) -> List[str] | None:
        """Returns the rows of the requirements with another state, the worse ones first, and nothing
        when a version has no results of tests."""
        if not self.head.props["results"]:
            return None
        found: List[Tuple[int, str]] = []
        for node in self.nodes:
            if node.name != "effect" or node.props["before"] == node.props["after"]:
                continue
            before, after = (str(node.props[side]) for side in ("before", "after"))
            step = ORDER.index(after) - ORDER.index(before)
            sign, title = STATES[after]
            found.append((step > 0, (
                f"<tr><td>{self.link(str(node.args[0]))} {esc(node.props['title'])}</td><td>{STATES[before][1]}</td>"
                f"<td>→ {mark({'verified': 'verified', 'failed': 'failed'}.get(after, 'open'), f'{sign} {title}')}</td></tr>\n")))
        return [line for _, line in sorted(found, key=lambda f: f[0])]

    def decisions(self) -> str:
        titles: Dict[str, str] = {"added": "new", "revised": "new revision", "removed": "removed"}
        lines = [f"<li>{self.link(str(n.args[0]))} {esc(n.props['title'])}, {titles[n.name]}</li>"
                 for n in self.nodes if n.name in titles and n.props["kind"] == "design"]
        if not lines:
            return '<h2>Design decisions</h2>\n<p class="none">No change</p>\n'
        return f'<h2>Design decisions: {len(lines)}</h2>\n<ul>{"".join(lines)}</ul>\n'


def _page(summary: Summary, body: str) -> str:
    return document(CHANGES, "Changes of the requirements", summary, body, CSS, "reveal();")


def page_without_comparison(summary: Summary) -> str:
    return _page(summary, "<p>No older version was given to compare with.</p>\n")


CSS = """td.side{width:45%}section table{font-size:.9rem;margin:.3rem 0}h2.open{color:var(--warn)}"""


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the page with the changes of the requirements.")
    parser.add_argument("--summary", required=True)
    parser.add_argument("--comparison")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    try:
        nodes = read_nodes(args.summary, "summary")
        if args.comparison:
            page = Changes(nodes, read_nodes(args.comparison, "comparison")).page()
        else:
            page = page_without_comparison(Summary(nodes))
    except (FileError, KdlError) as e:
        print(e, file=sys.stderr)
        return 1
    write_changed(args.out, page)
    return 0


if __name__ == "__main__":
    sys.exit(main())
