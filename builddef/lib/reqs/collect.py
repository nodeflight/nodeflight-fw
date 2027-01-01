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

"""Collects the requirements of design/ into the master file.

    collect.py --root <repo> --src <design> --subproject <prefix> --out <master.kdl>

Reads the blocks of every Markdown file of `--src`. Checks the blocks and the
links between them, and prints every error, not only the first. The format of
the blocks, the checks and the format of the master file are in
design/format.md.

The master file is KDL. It has the parts, the requirements and the assumptions,
each as it is written, with its complete identifier, its part and its place.
A design decision and an analysis are references in the requirements that they
name. A link to another subproject cannot be checked, and is an entry of its
own. The paths are relative to `--root`.

The depfile `<out>.d` names every file and directory of `--src`, so that a new
file causes a run. `<out>` is written only when its content changes.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from dataclasses import dataclass, field
from typing import Callable, Dict, Iterator, List, Optional, Tuple

# Beside this file, also under `python3 -I`, which leaves the directory of the script out of the path
_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from blocks import ReqError, error_text, find_blocks  # noqa: E402
from entries import FORMAT, LINK, write_depfile, write_nodes  # noqa: E402
from kdl import Node, Value  # noqa: E402

_PREFIX = re.compile(r"[a-z0-9]+")
_ITEM = re.compile(r"[a-z0-9]+(-[a-z0-9]+)*")

Check = Callable[[Value], bool]


def _is_text(value: Value) -> bool:
    return isinstance(value, str) and value.strip() != ""


def _is_link(value: Value) -> bool:
    return isinstance(value, str) and LINK.fullmatch(value) is not None


def _is_revision(value: Value) -> bool:
    return isinstance(value, int) and not isinstance(value, bool) and value > 0


def _is_environment(value: Value) -> bool:
    return value in ("computer", "simulation", "board")


@dataclass(frozen=True)
class Child:
    """What a child of an item accepts. Every property is required."""

    arg: Check
    arg_required: bool = True
    props: Dict[str, Check] = field(default_factory=dict)
    repeated: bool = False
    children: Dict[str, "Child"] = field(default_factory=dict)
    required: Tuple[str, ...] = ()


@dataclass(frozen=True)
class Kind:
    children: Dict[str, Child]
    # Each entry is a group of names of which one or more has to be present
    required: Tuple[Tuple[str, ...], ...]


_ONE_TEXT = Child(_is_text)
_LINKS = Child(_is_link, repeated=True)
_SOURCES = {
    "need": Child(_is_text, props={"from": _is_text}, repeated=True),
    "proposal": Child(_is_text, props={"from": _is_text}, repeated=True),
    "problem": Child(_is_text, repeated=True),
    "allocated": _LINKS,
    "derived": Child(_is_link, repeated=True, children={"reason": _ONE_TEXT}, required=("reason",)),
}
_METHODS = {
    "test": Child(_is_text, arg_required=False, props={"on": _is_environment}, repeated=True),
    "analysis": Child(_is_text, arg_required=False, repeated=True),
    "inspection": Child(_is_text, arg_required=False, repeated=True),
}
KINDS = {
    "requirement": Kind(
        {"title": _ONE_TEXT, "text": _ONE_TEXT, **_SOURCES, **_METHODS, "open": _ONE_TEXT},
        (("title",), ("text",), tuple(_SOURCES), tuple(_METHODS)),
    ),
    "assumption": Kind(
        {"title": _ONE_TEXT, "text": _ONE_TEXT, "owner": _ONE_TEXT, **_SOURCES},
        (("title",), ("text",), ("owner",), tuple(_SOURCES)),
    ),
    "design": Kind(
        {"title": _ONE_TEXT, "text": _ONE_TEXT, "meets": _LINKS, "open": _ONE_TEXT},
        (("title",), ("text",), ("meets",)),
    ),
    "use-case": Kind(
        {"title": _ONE_TEXT, "actor": _ONE_TEXT, "goal": _ONE_TEXT, "serves": _LINKS},
        (("title",), ("actor",), ("goal",), ("serves",)),
    ),
    "analysis": Kind(
        {"title": _ONE_TEXT, "shows": _LINKS, "uses": _LINKS},
        (("title",), ("shows",), ("uses",)),
    ),
}

# The kinds of items that each link can lead to
TARGETS = {
    "meets": ("requirement",),
    "serves": ("requirement",),
    "allocated": ("design",),
    "derived": ("design",),
    "shows": ("requirement",),
    "uses": ("requirement", "assumption"),
}


@dataclass(frozen=True)
class Part:
    name: str
    parent: Optional[str]
    prefix: str
    path: str
    line: int


@dataclass(frozen=True)
class Item:
    id: str
    rev: int
    part: Part
    chapter: str
    node: Node

    @property
    def kind(self) -> str:
        return self.node.name

    @property
    def place(self) -> str:
        return f"{self.part.path}:{self.node.line}"

    def text_of(self, name: str) -> Optional[str]:
        return next((str(c.args[0]) for c in self.node.children if c.name == name), None)

    def links(self) -> Iterator[Tuple[Node, str, int]]:
        """Returns each link as its node, the identifier and the revision."""
        for child in self.node.children:
            if child.name in TARGETS and child.args:
                match = LINK.fullmatch(str(child.args[0]))
                if match:
                    yield child, match[1], int(match[3])


class Collector:
    """The items of all files. The errors are gathered, and check() raises them together."""

    def __init__(self, subproject: str):
        self.subproject = subproject
        self.parts: List[Part] = []
        self.items: Dict[str, Item] = {}
        self.removed: Dict[str, str] = {}
        self.errors: List[str] = []
        # The links to other subprojects, in the form of the master file
        self.unchecked: List[Node] = []

    @property
    def warnings(self) -> List[str]:
        return [
            f"[requirement warning]: {n.props['at']}: Link to other subproject, not checked: {n.args[0]}"
            for n in self.unchecked
        ]

    def error(self, path: str, line: int, message: str) -> None:
        self.errors.append(error_text(path, line, message))

    def add_file(self, path: str, text: str) -> None:
        try:
            blocks = find_blocks(path, text)
        except ReqError as e:
            self.errors += e.errors
            return
        nodes = [(node, block.chapter) for block in blocks for node in block.nodes]
        if not nodes:
            return
        part = self._header(path, nodes[0][0])
        if part is None:
            return
        self.parts.append(part)
        for node, chapter in nodes[1:]:
            self._add_node(part, node, chapter)

    def _header(self, path: str, node: Node) -> Optional[Part]:
        if node.name != "part":
            self.error(path, node.line, "Missing `part` before first item")
            return None
        if (
            len(node.args) != 1
            or not _is_text(node.args[0])
            or not {"prefix"} <= set(node.props) <= {"in", "prefix"}
            or node.children
        ):
            self.error(path, node.line, "Invalid `part`, expected name, `prefix` and optional `in`")
            return None
        prefix = str(node.props["prefix"])
        parent = node.props.get("in")
        part = Part(str(node.args[0]), None if parent is None else str(parent), prefix, path, node.line)
        if not _PREFIX.fullmatch(prefix):
            self.error(path, node.line, f"Invalid prefix `{prefix}`, expected lowercase letters and digits")
            return None
        if not prefix.startswith(self.subproject):
            self.error(path, node.line, f"Invalid prefix `{prefix}`, expected start `{self.subproject}`")
        for other in self.parts:
            if other.prefix == prefix:
                self.error(path, node.line, f"Repeated prefix `{prefix}`, also in {other.path}:{other.line}")
                return None
            if other.name == part.name and other.parent != part.parent:
                self.error(path, node.line, f"Different `in` of part `{part.name}` in {other.path}:{other.line}")
        return part

    def _add_node(self, part: Part, node: Node, chapter: str) -> None:
        def error(message: str) -> None:
            self.error(part.path, node.line, message)

        if node.name == "part":
            error("Repeated `part`, expected one in each file")
            return
        if node.name not in KINDS and node.name != "removed":
            error(f"Unknown item `{node.name}`")
            return
        if len(node.args) != 1 or not _ITEM.fullmatch(str(node.args[0])):
            error(f"Invalid identifier of `{node.name}`, expected lowercase words with hyphens")
            return
        name = f"{part.prefix}-{node.args[0]}"
        used = self.removed.get(name) or (self.items[name].place if name in self.items else None)
        if used:
            error(f"Repeated identifier `{name}`, also in {used}")
            return
        if node.name == "removed":
            if node.props or node.children:
                error(f"Unexpected content of `removed {node.args[0]}`")
            self.removed[name] = f"{part.path}:{node.line}"
            return
        if set(node.props) != {"rev"} or not _is_revision(node.props["rev"]):
            error(f"Invalid properties of `{name}`, expected `rev` from 1")
            return
        self.items[name] = Item(name, int(node.props["rev"]), part, chapter, node)
        kind = KINDS[node.name]
        self._check_children(part.path, name, node, kind.children)
        present = {c.name for c in node.children}
        for group in kind.required:
            if not present & set(group):
                names = " or ".join(f"`{n}`" for n in group)
                error(f"Missing {names} in `{name}`")

    def _check_children(self, path: str, name: str, node: Node, accepted: Dict[str, Child]) -> None:
        seen = set()
        for child in node.children:
            spec = accepted.get(child.name)
            if spec is None:
                self.error(path, child.line, f"Unknown child `{child.name}` in `{name}`")
                continue
            if child.name in seen and not spec.repeated:
                self.error(path, child.line, f"Repeated `{child.name}` in `{name}`")
            seen.add(child.name)
            count = len(child.args)
            if count > 1 or (count == 0 and spec.arg_required) or not all(map(spec.arg, child.args)):
                expected = "link `<identifier>@<revision>`" if spec.arg is _is_link else "one text"
                self.error(path, child.line, f"Invalid `{child.name}` in `{name}`, expected {expected}")
            for key in sorted(set(spec.props) - set(child.props)):
                self.error(path, child.line, f"Missing `{key}` of `{child.name}` in `{name}`")
            for key, value in child.props.items():
                if key not in spec.props:
                    self.error(path, child.line, f"Unknown property `{key}` of `{child.name}` in `{name}`")
                elif not spec.props[key](value):
                    self.error(path, child.line, f"Invalid `{key}` of `{child.name}` in `{name}`: {value}")
            self._check_children(path, name, child, spec.children)
            for key in spec.required:
                if key not in {c.name for c in child.children}:
                    self.error(path, child.line, f"Missing `{key}` of `{child.name}` in `{name}`")

    def check(self) -> None:
        """Checks the links between the files. Raises every error found so far."""
        for item in self.items.values():
            seen = set()
            for node, target, rev in item.links():
                if (node.name, target) in seen:
                    self.error(item.part.path, node.line, f"Repeated link to `{target}` in `{item.id}`")
                seen.add((node.name, target))
                self._check_link(item, node, target, rev)
        self._check_cycles()
        if self.errors:
            raise ReqError(self.errors)

    def _check_link(self, item: Item, node: Node, name: str, rev: int) -> None:
        def error(message: str) -> None:
            self.error(item.part.path, node.line, message)

        if not name.startswith(self.subproject):
            props: Dict[str, Value] = {"from": item.id, "link": node.name, "at": f"{item.part.path}:{node.line}"}
            self.unchecked.append(Node("unchecked", [f"{name}@{rev}"], props, [], 0))
            return
        if name in self.removed:
            error(f"Link to removed item `{name}` in {self.removed[name]}")
            return
        target = self.items.get(name)
        if target is None:
            error(f"Unknown identifier `{name}`")
        elif target.kind not in TARGETS[node.name]:
            error(f"Invalid link `{node.name}` to {target.kind} `{name}`")
        elif rev > target.rev:
            error(f"Link to future revision {rev} of `{name}`, present revision {target.rev}")
        elif node.name == "allocated" and target.part.name != item.part.parent:
            error(f"Invalid link `allocated` to `{name}`, expected decision of part above")
        elif node.name == "derived" and target.part.name not in (item.part.name, item.part.parent):
            error(f"Invalid link `derived` to `{name}`, expected decision of same part or part above")

    def _check_cycles(self) -> None:
        """A chain that leads back to its start has no source, and no end for a tool that follows it."""
        done = set()

        def visit(name: str, chain: List[str]) -> None:
            if name in chain:
                item = self.items[name]
                names = " ".join(f"`{n}`" for n in chain[chain.index(name):])
                self.error(item.part.path, item.node.line, f"Links form a circle: {names}")
            elif name not in done and name in self.items:
                for node, target, _ in self.items[name].links():
                    if node.name in ("meets", "allocated", "derived"):
                        visit(target, chain + [name])
                done.add(name)

        for name in self.items:
            visit(name, [])

    def master(self) -> List[Node]:
        """Returns the nodes of the master file, in the order of the files."""
        references: Dict[str, List[Node]] = {}
        for item in self.items.values():
            if item.kind not in ("design", "analysis"):
                continue
            for node, target, rev in item.links():
                if node.name in ("meets", "shows"):
                    references.setdefault(target, []).append(_reference(item, node.name, rev))

        nodes = [Node("master", [], {"format": FORMAT}, [], 0)]
        for part in self.parts:
            props: Dict[str, Value] = {} if part.parent is None else {"in": part.parent}
            props.update({"prefix": part.prefix, "at": f"{part.path}:{part.line}"})
            nodes.append(Node("part", [part.name], props, [], 0))
        nodes += self.unchecked
        for item in self.items.values():
            if item.kind in ("requirement", "assumption"):
                props = {"rev": item.rev, "part": item.part.name, "at": item.place, "chapter": item.chapter}
                children = item.node.children + references.get(item.id, [])
                nodes.append(Node(item.kind, [item.id], props, children, 0))
        return nodes


def _reference(item: Item, link: str, rev: int) -> Node:
    """Returns the node for a decision or an analysis in the requirement that it names in `rev`."""
    kept = [c for c in item.node.children if c.name in ("text", "open", "uses")]
    props: Dict[str, Value] = {link: rev, "at": item.place, "title": item.text_of("title") or ""}
    # In a requirement, `analysis` is the method
    name = "argument" if item.kind == "analysis" else item.kind
    return Node(name, [f"{item.id}@{item.rev}"], props, kept, 0)


def find_files(src: str) -> Tuple[List[str], List[str]]:
    """Returns the Markdown files of a directory and the directories read, both sorted."""
    files, dirs = [], []
    for root, names, found in os.walk(src):
        names.sort()
        dirs.append(root)
        files += [os.path.join(root, f) for f in sorted(found) if f.endswith(".md")]
    files.sort(key=lambda f: _order(os.path.relpath(f, src)))
    return files, dirs


def _order(path: str) -> Tuple[bool, str, bool, str]:
    """The files of the system come first, as they are the start of each chain, and in each
    directory the requirements."""
    directory, name = os.path.split(path)
    return (directory != "system", directory, name != "requirements.md", name)


def main() -> int:
    parser = argparse.ArgumentParser(description="Collects the requirements into the master file.")
    parser.add_argument("--root", required=True)
    parser.add_argument("--src", required=True)
    parser.add_argument("--subproject", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    files, dirs = find_files(args.src)
    collector = Collector(args.subproject)
    for path in files:
        with open(path, encoding="utf-8") as f:
            collector.add_file(os.path.relpath(path, args.root), f.read())
    try:
        collector.check()
    except ReqError as e:
        print(e, file=sys.stderr)
        return 1
    for warning in collector.warnings:
        print(warning, file=sys.stderr)

    write_nodes(args.out, collector.master())
    write_depfile(args.out, files + dirs)
    return 0


if __name__ == "__main__":
    sys.exit(main())
