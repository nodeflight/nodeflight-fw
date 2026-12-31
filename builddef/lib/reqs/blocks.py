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

"""Finds the blocks of requirements and designs in Markdown files.

A block is a fenced block of KDL with the tag `{nfreq}`, see design/format.md.
The line of each node is its line in the Markdown file.
"""

from __future__ import annotations

import os
import re
import sys
from dataclasses import dataclass
from typing import List

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(_HERE))
from kdl import KdlError, Node, parse_kdl  # noqa: E402

TAG = "kdl {nfreq}"
_HEADING = re.compile(r"^#{2,3} +(.+?)\s*$")
_FENCE = re.compile(r"^( {0,3})(`{3,}|~{3,})(.*)$")


class ReqError(Exception):
    """One or more errors in the files, each with its location (`path:line`)."""

    def __init__(self, errors: List[str]):
        super().__init__("\n".join(errors))
        self.errors = errors


def error_text(path: str, line: int, message: str) -> str:
    return f"[requirement error]: {path}:{line}: {message}"


@dataclass
class Block:
    """The lines `first` to `last` of a file, counted from 1, with both fences. `chapter` is
    the title of the last heading of level 2 or 3 before it, empty without one."""

    first: int
    last: int
    chapter: str
    nodes: List[Node]


def find_blocks(path: str, text: str) -> List[Block]:
    """Returns the tagged blocks of a Markdown file. `path` is for the messages.

    A fence inside a longer one, or one of the other character, is text, so an
    example of a block is skipped. A block of any kind without an end would
    take the tagged blocks after it as its text, so it is an error.
    """
    blocks: List[Block] = []
    errors: List[str] = []
    lines = text.split("\n")
    pos = 0
    chapter = ""
    while pos < len(lines):
        fence = _FENCE.match(lines[pos])
        start = pos
        pos += 1
        if not fence:
            heading = _HEADING.match(lines[start])
            chapter = heading[1] if heading else chapter
            continue
        indent, marks, info = fence.groups()
        closing = re.compile(rf"^ {{0,3}}{re.escape(marks[0])}{{{len(marks)},}}\s*$")
        while pos < len(lines) and not closing.match(lines[pos]):
            inner = _FENCE.match(lines[pos])
            if inner and inner[2] == marks and "nfreq" in inner[3]:
                errors.append(error_text(path, pos + 1, f"Tagged block inside block from line {start + 1}"))
            pos += 1
        end = pos
        pos += 1
        if end == len(lines):
            errors.append(error_text(path, start + 1, "Missing end of block"))
            continue
        if "nfreq" not in info:
            continue
        # A tag that is nearly right would drop its requirements without a message
        if info.strip() != TAG or indent or marks != "```":
            errors.append(error_text(path, start + 1, f"Invalid tag of block, expected ```{TAG}"))
        else:
            # The empty lines give the nodes their line in the file
            body = "\n" * (start + 1) + "\n".join(lines[start + 1:end]) + "\n"
            try:
                blocks.append(Block(start + 1, end + 1, chapter, parse_kdl(path, body)))
            except KdlError as e:
                errors.append(str(e))
    if errors:
        raise ReqError(errors)
    return blocks
