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

"""Reads and writes the files between the tools for requirements.

The master file, the summary and a test report are KDL. Each starts with a node
that names the kind of the file and the version of its format. The formats are
in design/format.md.
"""

from __future__ import annotations

import os
import re
import sys
from dataclasses import dataclass
from typing import Iterator, List, Optional, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(_HERE))
from kdl import Node, format_nodes, parse_kdl  # noqa: E402

FORMAT = 1
LINK = re.compile(r"(([a-z0-9]+)-[a-z0-9]+(?:-[a-z0-9]+)*)@([1-9][0-9]*)")


class FileError(Exception):
    """A file that a tool cannot read, with its location (`path:line`)."""

    def __init__(self, path: str, line: int, message: str):
        super().__init__(f"[file error]: {path}:{line}: {message}")


def split_link(link: str) -> Tuple[str, int]:
    """Returns the identifier and the revision of `<identifier>@<revision>`."""
    name, _, rev = link.partition("@")
    return name, int(rev)


@dataclass(frozen=True)
class Entry:
    """A requirement or an assumption of the master file or the summary."""

    node: Node

    @property
    def id(self) -> str:
        return str(self.node.args[0])

    @property
    def kind(self) -> str:
        return self.node.name

    @property
    def rev(self) -> int:
        return int(self.node.props["rev"])

    @property
    def part(self) -> str:
        return str(self.node.props["part"])

    @property
    def place(self) -> str:
        return str(self.node.props["at"])

    @property
    def chapter(self) -> str:
        return str(self.node.props.get("chapter", ""))

    def children(self, *names: str) -> List[Node]:
        return [c for c in self.node.children if c.name in names]

    def value(self, name: str) -> Optional[str]:
        found = self.children(name)
        return str(found[0].args[0]) if found else None

    def sources(self) -> Iterator[Tuple[Node, str, int]]:
        """Returns the decisions that the entry comes from: node, identifier and revision."""
        for node in self.children("allocated", "derived"):
            yield (node, *split_link(str(node.args[0])))


def entries_of(nodes: List[Node]) -> List[Entry]:
    return [Entry(n) for n in nodes if n.name in ("requirement", "assumption")]


def read_nodes(path: str, kind: str) -> List[Node]:
    """Returns the nodes of a file, the first of them the one with its kind."""
    with open(path, encoding="utf-8") as f:
        nodes = parse_kdl(path, f.read())
    if not nodes or nodes[0].name != kind:
        raise FileError(path, 1, f"Missing `{kind}` as first line")
    if nodes[0].props.get("format") != FORMAT:
        raise FileError(path, nodes[0].line, f"Unknown format of `{kind}`, expected {FORMAT}")
    return nodes


def write_nodes(path: str, nodes: List[Node]) -> None:
    """Writes the nodes with an empty line before each that has children. An equal file stays untouched."""
    text = "".join(("\n" if node.children else "") + format_nodes([node]) for node in nodes)
    write_changed(path, text)


def write_depfile(out: str, paths: List[str]) -> None:
    """Writes `<out>.d`, by which ninja runs a tool again when one of the files or directories changes."""
    # Absolute, as the relative path of a directory can be the name of a ninja target
    names = [os.path.abspath(p).replace("$", "$$").replace(" ", "\\ ") for p in paths]
    with open(f"{out}.d", "w", encoding="utf-8") as f:
        f.write(f"{out}: {' '.join(names)}\n")


def write_changed(path: str, text: str) -> None:
    try:
        with open(path, encoding="utf-8") as f:
            if f.read() == text:
                return
    except FileNotFoundError:
        pass
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
