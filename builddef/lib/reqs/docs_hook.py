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
requirements and designs becomes one table for each item: title, state, text,
links, and the tests and reasons, which open. The states and results come from
the verification summary, which the build writes first. An identifier is a link
to its item. The report, its tree and the changes are pages as well.

The files stay as they are for a viewer of the repository, where docs/ is a
directory beside design/. In the site, docs/ is the root, and the hook changes
the links between the two.
"""

from __future__ import annotations

import os
import re
import sys
from typing import TYPE_CHECKING, Callable, Dict, List, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from blocks import find_blocks  # noqa: E402
from collect import find_files  # noqa: E402
from entries import Entry, read_nodes, split_link  # noqa: E402
from kdl import Node  # noqa: E402
from page import CHANGES, REPORT, TREE, embedded  # noqa: E402
from view import REASONS, RESULTS, Summary, code, count, esc, mark, where  # noqa: E402

if TYPE_CHECKING:
    from properdocs.structure.files import File, Files
    from properdocs.structure.pages import Page

DESIGN = "design"
OUTPUTS = os.path.join("out", "requirements")
_LINK_TO_DOCS = re.compile(r"(\]\((?:\.\./)+)docs/")
_LINK_TO_DESIGN = re.compile(r"(\]\((?:\.\./)*)\.\./design/")


# The label of a row, and the content of its cell
Row = Tuple[str, List[str]]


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
        marks = ""
        if node.name in ("requirement", "assumption"):
            entry = self.summary.entries.get(name)
            if entry is None or entry.rev != node.props["rev"]:
                raise DocError(f"[requirement error]: Missing in summary: {name}@{node.props['rev']}")
            marks = self.summary.marks(entry)
            rows = self._entry_rows(entry, show)
        else:
            if any(child.name == "open" for child in node.children):
                marks = mark("open", "△ open point")
            rows = self._node_rows(name, node, show)
        text = "".join(f'<tr><td colspan="2">{esc(c.args[0])}</td></tr>\n'
                       for c in node.children if c.name in ("text", "goal"))
        lines = "".join(f"<tr><th>{label}</th><td>{''.join(cells)}</td></tr>\n" for label, cells in rows if cells)
        return (
            f'<table class="item {node.name}" id="{esc(name)}">\n'
            f'<tr class="head"><th colspan="2">{code(name + "@" + str(node.props["rev"]))} {esc(self.titles[name])} '
            f'<span class="label">{node.name.replace("-", " ")}</span> {marks}</th></tr>\n{text}{lines}</table>'
        )

    def _entry_rows(self, entry: Entry, show: Callable[[str], str]) -> List[Row]:
        """Returns the rows of a requirement or an assumption: the links first, the tests and the reasons
        folded at the end."""
        met = []
        for design in entry.children("design"):
            decision = split_link(str(design.args[0]))[0]
            met.append(_line(f"{show(decision)} {esc(design.props['title'])}"))
            met += [_line(self._link(low.id, show), "below") for low, _ in self.summary.below[decision]]
        sources = list(entry.sources())
        reasons = self.summary.origin(entry) + [
            f"{node.name.capitalize()} from {show(decision)}: {esc(c.args[0])}"
            for node, decision, _ in sources for c in node.children]
        # A problem has no source, and its text is in the list
        places = dict.fromkeys(str(n.props.get("from", "Problem"))
                               for n in entry.children("need", "proposal", "problem"))
        return [
            ("From", [_line(f"{show(decision)} {esc(self.titles.get(decision, ''))}") for _, decision, _ in sources]),
            ("Met by", met),
            ("Owner", [_line(esc(n.args[0])) for n in entry.children("owner")]),
            ("Open", [_line(note) for note in self.summary.open_points(entry, show) + self.summary.old_links(entry)]),
            ("Verification", _folded(_result(entry), self.summary.verification(entry))),
            ("Reason", _folded(esc(", ".join(places)) or "Derivation", reasons)),
        ]

    def _node_rows(self, name: str, node: Node, show: Callable[[str], str]) -> List[Row]:
        """Returns the rows of an item that the summary does not have, such as a decision."""
        rows: Dict[str, List[str]] = {}
        for child in node.children:
            if child.name not in ("title", "text", "goal"):
                value = str(child.args[0])
                is_link = child.name in ("meets", "serves", "shows", "uses")
                cell = self._link(split_link(value)[0], show) if is_link else esc(value)
                rows.setdefault(child.name.capitalize(), []).append(_line(cell))
        return [*rows.items(), ("Leads to", [_line(self._link(low.id, show)) for low, _ in self.summary.below[name]])]

    def _link(self, name: str, show: Callable[[str], str]) -> str:
        """Returns the identifier, the title and the state of an item."""
        entry = self.summary.entries.get(name)
        return f"{show(name)} {esc(self.titles.get(name, ''))} {self.summary.marks(entry) if entry else ''}".rstrip()


def _line(text: str, css: str = "") -> str:
    return f'<div class="{css}">{text}</div>' if css else f"<div>{text}</div>"


def _folded(title: str, notes: List[str]) -> List[str]:
    """Returns the notes as a list that opens, nothing without notes."""
    if not notes:
        return []
    return [f"<details><summary>{title}</summary><ul>{''.join(f'<li>{note}</li>' for note in notes)}</ul></details>"]


def _result(entry: Entry) -> str:
    """Returns the results of an entry in one line: the number of cases for each result and environment,
    the analyses, and the reasons of what is missing."""
    cases: Dict[str, int] = {}
    for node in entry.children("evidence"):
        key = f"{RESULTS[str(node.props['result'])]}{where(node)}"
        cases[key] = cases.get(key, 0) + int(node.props.get("cases", 1))
    out = [f"{count(number, 'test case')} {key}" for key, number in cases.items()]
    out += [f"Analysis {code(str(node.args[0]))}" for node in entry.children("argument")]
    out += dict.fromkeys(f"{esc(node.args[0]).capitalize()}{where(node)}: {REASONS[str(node.props['reason'])]}"
                         for node in entry.children("missing"))
    return ", ".join(out)


_pages: Pages | None = None
PLACE = "<!-- content -->"
# The content of the pages that other tools write, by the path of the page
_embedded: Dict[str, str] = {}


def on_files(files: Files, config) -> Files:
    """Adds the files of design/, the pages of the report, and finds the place of each item."""
    from properdocs.structure.files import File

    global _pages
    root = os.path.dirname(config.config_file_path)
    _pages = Pages(Summary(read_nodes(os.path.join(root, OUTPUTS, "summary.kdl"), "summary")))
    for path in find_files(os.path.join(root, DESIGN))[0]:
        uri = os.path.relpath(path, root)
        with open(path, encoding="utf-8") as f:
            _pages.add(uri, f.read())
        files.append(File(uri, root, config.site_dir, config.use_directory_urls))
    for name in (REPORT, TREE, CHANGES):
        with open(os.path.join(root, OUTPUTS, name), encoding="utf-8") as f:
            _embedded[f"{DESIGN}/{os.path.splitext(name)[0]}.md"] = embedded(f.read())
            files.append(File.generated(config, f"{DESIGN}/{os.path.splitext(name)[0]}.md", content=PLACE))
    return files


def on_post_page(output: str, page: Page, config) -> str:
    """Adds the content after the search has read the page: it would find each requirement several times."""
    content = _embedded.get(page.file.src_uri)
    return output if content is None else output.replace(PLACE, content)


def on_page_markdown(markdown: str, page: Page, config, files: Files) -> str:
    uri = page.file.src_uri
    if uri in _embedded:
        return markdown
    if not uri.startswith(f"{DESIGN}/"):
        return _LINK_TO_DESIGN.sub(r"\1design/", markdown)

    def url_of(path: str) -> str:
        target: File | None = files.get_file_from_path(path)
        assert target is not None, path
        return target.url_relative_to(page.file)

    assert _pages is not None
    return _LINK_TO_DOCS.sub(r"\1", _pages.markdown(uri, markdown, url_of))
