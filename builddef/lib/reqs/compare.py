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

"""Compares two verification summaries: writes what changed as data.

    compare.py --old <summary.kdl> --new <summary.kdl> --out <comparison.kdl>

The comparison has the coverage of both, each item that changed, and for each
requirement the steps of the coverage that it gained or lost. changes.py shows
it as a page. design/format.md has the format.
"""

from __future__ import annotations

import argparse
import os
import sys
from typing import Dict, List

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from entries import FORMAT, Entry, FileError, read_nodes, split_link, write_nodes  # noqa: E402
from kdl import KdlError, Node, Value  # noqa: E402
from view import Summary  # noqa: E402

# The steps that a part without a design document cannot have
DESIGN_STEPS = ("design", "closed", "lower")
STEPS = ("design", "closed", "lower", "test", "passed")
# What decides the meaning of an entry. A title, the words of a need, and an open point can change without a new
# revision
MEANING = ("text", "owner", "verification", "reason")


def fields_of(entry: Entry) -> Dict[str, str]:
    """Returns what can change in an entry, each as one text."""
    found = {name: entry.value(name) or "" for name in ("text", "owner", "open")}
    methods = entry.children("test", "analysis", "inspection")
    found["verification"] = "; ".join(_method(m) for m in methods)
    found["reason"] = "; ".join(str(c.args[0]) for source, _, _ in entry.sources() for c in source.children)
    found["sources"] = _names(source for source, _, _ in entry.sources())
    found["decisions"] = _names(entry.children("design"))
    return found


def _method(node: Node) -> str:
    """Returns a verification method in one line, such as `Test on board: The rate of a timer`."""
    place = "".join(f" on {value}" for value in node.props.values())
    return ": ".join([node.name.capitalize() + place, *map(str, node.args)])


def _names(nodes) -> str:
    """Returns the identifiers without their revisions, as a new revision is a change of the other item."""
    return ", ".join(sorted({split_link(str(n.args[0]))[0] for n in nodes}))


class Comparison:
    def __init__(self, old: Summary, new: Summary):
        self.old, self.new = old, new
        # A version that was only read, and not built, has no results. Its states say nothing
        self.has_results = all(any(r.children("evidence") for r in s.requirements) for s in (old, new))

    def nodes(self) -> List[Node]:
        props: Dict[str, Value] = {"format": FORMAT, "from": self.old.commit, "to": self.new.commit,
                                   "results": self.has_results}
        head = Node("comparison", [], props, [], 0)
        return [head, *self._coverage(), *self._items(), *self._decisions(), *self._effects()]

    def _coverage(self) -> List[Node]:
        out = []
        for part in dict.fromkeys(self.new.parts + self.old.parts):
            rows = [[r for r in s.requirements if r.part == part] for s in (self.old, self.new)]
            if not any(rows):
                continue
            steps = []
            for step in STEPS:
                numbers: Dict[str, Value] = {
                    side: sum(1 for r in own if r.children("coverage")[0].props[step])
                    for side, summary, own in zip(("before", "after"), (self.old, self.new), rows)
                    if step not in DESIGN_STEPS or part not in summary.without_design
                }
                steps.append(Node("step", [step], numbers, [], 0))
            title = (self.new if part in self.new.parts else self.old).part_title(part)
            out.append(Node("part", [part], {"title": title, "before": len(rows[0]), "after": len(rows[1])}, steps, 0))
        return out

    def _items(self) -> List[Node]:
        gone = [e for e in self.old.entries.values() if e.id not in self.new.entries]
        out = [_whole("removed", e) for e in gone]
        for entry in self.new.entries.values():
            before = self.old.entries.get(entry.id)
            if before is None:
                out.append(_whole("added", entry))
                continue
            was, now = fields_of(before), fields_of(entry)
            changed = [name for name in was if was[name] != now[name]]
            if before.rev != entry.rev:
                change = "revised"
            elif set(changed) & set(MEANING):
                change = "unrevised"
            elif "open" in changed:
                change = "open-point"
            elif changed:
                change = "relinked"
            else:
                continue
            node = _item(change, entry.id, entry.kind, entry.value("title"))
            node.props.update({"before": before.rev, "after": entry.rev})
            for name in changed:
                node.children.append(Node("field", [name], {"before": was[name], "after": now[name]}, [], 0))
            node.children += [Node("unchecked", [name], {}, [], 0) for name in self._unchecked(entry)]
            out.append(node)
        return out

    def _unchecked(self, entry: Entry) -> List[str]:
        """Returns the decisions and tests that name an old revision of the entry."""
        found = [split_link(str(d.args[0]))[0] for d in entry.children("design") if d.props["meets"] != entry.rev]
        return found + [str(e.args[0]) for e in entry.children("evidence") if e.props["checked"] != entry.rev]

    def _decisions(self) -> List[Node]:
        """Compares the revisions only, so a text that changed without a new one is not found."""
        out = []
        old, new = self.old.decisions, self.new.decisions
        for name in [n for n in old if n not in new]:
            out.append(_item("removed", name, "design", str(old[name].props["title"])))
        for name, node in new.items():
            title = str(node.props["title"])
            if name not in old:
                out.append(_item("added", name, "design", title))
                continue
            before, after = (split_link(str(n.args[0]))[1] for n in (old[name], node))
            if before != after:
                revised = _item("revised", name, "design", title)
                revised.props.update({"before": before, "after": after})
                revised.children = [
                    Node("unchecked", [low.id], {}, [], 0)
                    for low, source in self.new.below[name]
                    if split_link(str(source.args[0]))[1] != after
                ]
                out.append(revised)
        return out

    def _effects(self) -> List[Node]:
        out = []
        for entry in self.new.requirements:
            before = self.old.entries.get(entry.id)
            if before is None or before.kind != "requirement":
                continue
            was, now = (e.children("coverage")[0].props for e in (before, entry))
            steps = [Node("gained" if now[s] else "lost", [s], {}, [], 0) for s in STEPS if was[s] != now[s]]
            states = [str(before.value("state")), str(entry.value("state"))]
            if steps or states[0] != states[1]:
                props: Dict[str, Value] = {"title": entry.value("title") or ""}
                props.update({"before": states[0], "after": states[1]})
                out.append(Node("effect", [entry.id], props, steps, 0))
        return out


def _whole(change: str, entry: Entry) -> Node:
    """Returns the node of an entry that only one version has, with its text."""
    node = _item(change, entry.id, entry.kind, entry.value("title"))
    node.props["text"] = entry.value("text") or ""
    return node


def _item(change: str, name: str, kind: str, title: str | None) -> Node:
    return Node(change, [name], {"kind": kind, "title": title or ""}, [], 0)


def main() -> int:
    parser = argparse.ArgumentParser(description="Compares two verification summaries.")
    parser.add_argument("--old", required=True)
    parser.add_argument("--new", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    try:
        old, new = (Summary(read_nodes(path, "summary")) for path in (args.old, args.new))
    except (FileError, KdlError) as e:
        print(e, file=sys.stderr)
        return 1
    write_nodes(args.out, Comparison(old, new).nodes())
    return 0


if __name__ == "__main__":
    sys.exit(main())
