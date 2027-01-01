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

"""Adds design/ to the documentation site, a hook of properdocs.yml.

The Markdown files of design/ become pages below design/, and each block of
requirements and designs becomes its items: title, state, text, and a breakdown
that opens. The states come from the verification summary, which the build
writes first. An identifier is a link to its item. The report and its tree are
files of the site as well.

The files stay as they are for a viewer of the repository, where docs/ is a
directory beside design/. In the site, docs/ is the root, and the hook changes
the links between the two.
"""

from __future__ import annotations

import os
import re
import sys
from typing import TYPE_CHECKING, Callable, Dict, List

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from blocks import find_blocks  # noqa: E402
from collect import find_files  # noqa: E402
from entries import read_nodes, split_link  # noqa: E402
from kdl import Node  # noqa: E402
from page import REPORT, TREE  # noqa: E402
from view import Summary, code, count, esc, mark  # noqa: E402

if TYPE_CHECKING:
    from properdocs.structure.files import File, Files
    from properdocs.structure.pages import Page

DESIGN = "design"
OUTPUTS = os.path.join("out", "requirements")
_LINK_TO_DOCS = re.compile(r"(\]\((?:\.\./)+)docs/")
_LINK_TO_DESIGN = re.compile(r"(\]\((?:\.\./)*)\.\./design/")


class DocError(Exception):
    """A block that does not belong to the summary."""


class Pages:
    """Shows the items of a file. `places` has the file of each identifier."""

    def __init__(self, summary: Summary):
        self.summary = summary
        self.places: Dict[str, str] = {}
        # The titles of the items that the summary does not have
        self.titles: Dict[str, str] = {}

    def add(self, path: str, text: str) -> None:
        for node in (n for block in find_blocks(path, text) for n in block.nodes):
            if node.name == "part":
                prefix = str(node.props["prefix"])
            elif node.name != "removed":
                name = f"{prefix}-{node.args[0]}"
                self.places[name] = path
                self.titles[name] = next(str(c.args[0]) for c in node.children if c.name == "title")

    def markdown(self, path: str, text: str, url_of: Callable[[str], str]) -> str:
        """Returns the text with HTML in place of its blocks. `url_of` gives the address of a file
        relative to the page."""

        def show(name: str) -> str:
            place = self.places.get(name)
            if place is None:
                return code(name)
            address = f"{'' if place == path else url_of(place)}#{esc(name)}"
            return f'<a href="{address}" title="{esc(self.titles[name])}">{code(name)}</a>'

        lines = text.split("\n")
        prefix = ""
        items: List[tuple[int, int, str]] = []
        for block in find_blocks(path, text):
            out = []
            for node in block.nodes:
                if node.name == "part":
                    prefix = str(node.props["prefix"])
                    out.append(f"<p>Prefix of the items in this file: {code(prefix)}</p>")
                elif node.name == "removed":
                    out.append(f"<p>Removed: {code(f'{prefix}-{node.args[0]}')}</p>")
                else:
                    out.append(self._item(f"{prefix}-{node.args[0]}", node, show))
            items.append((block.first, block.last, "\n".join(out)))
        # From the end, so that the lines before keep their numbers
        for first, last, html in reversed(items):
            lines[first - 1:last] = ["", f'<div class="nfreq">\n{html}\n</div>', ""]
        return "\n".join(lines)

    def _item(self, name: str, node: Node, show: Callable[[str], str]) -> str:
        marks, notes = "", []
        if node.name in ("requirement", "assumption"):
            entry = self.summary.entries.get(name)
            if entry is None or entry.rev != node.props["rev"]:
                raise DocError(f"[requirement error]: Missing in summary: {name}@{node.props['rev']}")
            marks = self.summary.marks(entry)
            notes = self._sources(entry, show) + self.summary.notes(entry, show)
            for design in entry.children("design"):
                decision = split_link(str(design.args[0]))[0]
                notes.append(f"Met by {show(decision)} {esc(design.props['title'])}")
                notes += [
                    f"Below it: {show(low.id)} {esc(low.value('title'))} {self.summary.marks(low)}"
                    for low, _ in self.summary.below[decision]
                ]
        else:
            notes = [self._line(child, show) for child in node.children if child.name not in ("title", "text", "goal")]
            if any(child.name == "open" for child in node.children):
                marks = mark("open", "△ open point")
            notes += [
                f"Leads to {show(low.id)} {esc(low.value('title'))} {self.summary.marks(low)}"
                for low, _ in self.summary.below[name]
            ]
        text = next((f"<p>{esc(c.args[0])}</p>\n" for c in node.children if c.name in ("text", "goal")), "")
        lines = "".join(f"<li>{note}</li>\n" for note in notes)
        return (
            f'<div class="item {node.name}" id="{esc(name)}">\n'
            f'<p class="head">{code(name + "@" + str(node.props["rev"]))} <strong>{esc(self.titles[name])}</strong> '
            f'<span class="label">{node.name.replace("-", " ")}</span> {marks}</p>\n{text}'
            f"<details><summary>{count(len(notes), 'detail')}</summary>\n<ul>\n{lines}</ul>\n</details>\n</div>"
        )

    def _sources(self, entry, show: Callable[[str], str]) -> List[str]:
        out = []
        for node, decision, _ in entry.sources():
            title = esc(self.titles.get(decision, ""))
            reason = "".join(f". Reason: {esc(c.args[0])}" for c in node.children)
            out.append(f"{node.name.capitalize()} from {show(decision)} {title}{reason}")
        return out

    def _line(self, node: Node, show: Callable[[str], str]) -> str:
        value = str(node.args[0])
        if node.name in ("meets", "serves", "shows", "uses"):
            name = split_link(value)[0]
            entry = self.summary.entries.get(name)
            marks = self.summary.marks(entry) if entry else ""
            return f"{node.name.capitalize()} {show(name)} {esc(self.titles.get(name, ''))} {marks}"
        return f"{node.name.capitalize()}: {esc(value)}"


_pages: Pages | None = None


def on_files(files: Files, config) -> Files:
    """Adds the files of design/, the report and its tree, and finds the place of each item."""
    from properdocs.structure.files import File

    global _pages
    root = os.path.dirname(config.config_file_path)
    _pages = Pages(Summary(read_nodes(os.path.join(root, OUTPUTS, "summary.kdl"), "summary")))
    for path in find_files(os.path.join(root, DESIGN))[0]:
        uri = os.path.relpath(path, root)
        with open(path, encoding="utf-8") as f:
            _pages.add(uri, f.read())
        files.append(File(uri, root, config.site_dir, config.use_directory_urls))
    for name in (REPORT, TREE):
        files.append(File.generated(config, f"{DESIGN}/{name}", abs_src_path=os.path.join(root, OUTPUTS, name)))
    return files


def on_page_markdown(markdown: str, page: Page, config, files: Files) -> str:
    uri = page.file.src_uri
    if not uri.startswith(f"{DESIGN}/"):
        return _LINK_TO_DESIGN.sub(r"\1design/", markdown)

    def url_of(path: str) -> str:
        target: File | None = files.get_file_from_path(path)
        assert target is not None, path
        return target.url_relative_to(page.file)

    assert _pages is not None
    return _LINK_TO_DOCS.sub(r"\1", _pages.markdown(uri, markdown, url_of))
