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

"""Writes the report of a test program from the result of its run.

    cases.py --root <repo> --result <result> --source <path without extension>
                --on <environment> --out <report.kdl>

A case names a requirement with the mark `@verifies <identifier>@<revision>` in
the comment directly above it, see design/format.md. The mark
`@program-verifies <identifier>@<revision>` in a comment before the first case
is for all cases of the program together. The source is a C test with greatest
or a Python test with unittest. The result is a file of testresult.py. The
report of a program without a mark is empty.

A failed test does not fail this program, so that the report can show it. A
mark that belongs to no case, or to one that the program does not run, does.
With a mark for the program, so does each case that the program does not run.
"""

from __future__ import annotations

import argparse
import ast
import io
import os
import re
import sys
import tokenize
from dataclasses import dataclass
from typing import Dict, Iterator, List, Mapping, Sequence, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from entries import FORMAT, LINK, FileError, write_nodes  # noqa: E402
from kdl import Node, Value  # noqa: E402
from testresult import read_result  # noqa: E402

MARK = "@verifies"
PROGRAM_MARK = "@program-verifies"
# Strings and characters are matched to skip a comment sign inside them
_C_TOKEN = re.compile(r"/\*.*?\*/|//[^\n]*|\"(?:\\.|[^\"\\\n])*\"|'(?:\\.|[^'\\\n])*'", re.DOTALL)
_C_CASE = re.compile(r"^(?:GREATEST_)?TEST\s+(\w+)\s*\(", re.MULTILINE)
_C_RESULT = re.compile(r"^\.*(PASS|FAIL|SKIP) (\w+)", re.MULTILINE)
_PY_START = re.compile(r"^(test\w*) \(([\w.]+)\)", re.MULTILINE)
_PY_RESULT = re.compile(r"(?:^|\s)(ok|FAIL|ERROR|expected failure|unexpected success|skipped .*)$", re.MULTILINE)

# From the best to the worst. A case that runs several times has its worst result
RESULTS = ("pass", "skip", "fail")


@dataclass(frozen=True)
class Comment:
    first: int
    last: int
    text: str


@dataclass(frozen=True)
class Case:
    """A test case of a source: its name in the output of the program, and its line."""

    name: str
    line: int
    links: Tuple[str, ...]


@dataclass(frozen=True)
class EarlierRun:
    """The result of a case with another commit, in place of one that counts."""

    commit: str
    result: str

    def node(self) -> Node:
        return Node("earlier", [self.commit], {"result": self.result}, [], 0)


@dataclass(frozen=True)
class Source:
    """The cases of a source, and the marks for all of them together: link and line."""

    program_links: Tuple[Tuple[str, int], ...]
    cases: Tuple[Case, ...]

    def is_marked(self) -> bool:
        return bool(self.program_links) or any(c.links for c in self.cases)


def _c_comments(text: str) -> Iterator[Comment]:
    for match in _C_TOKEN.finditer(text):
        if match[0].startswith("/"):
            first = text.count("\n", 0, match.start()) + 1
            yield Comment(first, first + match[0].count("\n"), match[0])


def _c_cases(text: str) -> List[Tuple[str, int, int]]:
    found = []
    for match in _C_CASE.finditer(text):
        line = text.count("\n", 0, match.start()) + 1
        found.append((match[1], line, line))
    return found


def _py_comments(text: str) -> Iterator[Comment]:
    for token in tokenize.generate_tokens(io.StringIO(text).readline):
        if token.type == tokenize.COMMENT:
            yield Comment(token.start[0], token.start[0], token.string)


def _py_cases(text: str) -> List[Tuple[str, int, int]]:
    return [
        (f"{group.name}.{node.name}", node.lineno, min([node.lineno, *(d.lineno for d in node.decorator_list)]))
        for group in ast.parse(text).body
        if isinstance(group, ast.ClassDef)
        for node in group.body
        if isinstance(node, ast.FunctionDef) and node.name.startswith("test")
    ]


def read_source(path: str, text: str) -> Source:
    """Returns the cases of a source with the links of the marks. `path` is for the messages."""
    python = path.endswith(".py")
    comments = list(_py_comments(text) if python else _c_comments(text))
    by_end = {c.last: c for c in comments}
    marked = {c for c in comments if MARK in c.text}
    cases = []
    found = _py_cases(text) if python else _c_cases(text)
    for name, line, start in found:
        above: List[Comment] = []
        while start - 1 in by_end:
            above.insert(0, by_end[start - 1])
            start = above[0].first
        links: List[str] = []
        for comment in above:
            links += _links(path, comment, MARK)
            marked.discard(comment)
        cases.append(Case(name, line, tuple(links)))
    for comment in sorted(marked, key=lambda c: c.first):
        raise FileError(path, comment.first, f"Mark `{MARK}` without test case directly below")
    first = min((start for _, _, start in found), default=0)
    program_links = []
    for comment in comments:
        links = _links(path, comment, PROGRAM_MARK)
        # Directly above a case, it is not clear which of the two marks is meant
        if links and comment.last >= first - 1:
            raise FileError(path, comment.first, f"Mark `{PROGRAM_MARK}` not before first test case")
        program_links += [(link, comment.first) for link in links]
    return Source(tuple(program_links), tuple(cases))


def _links(path: str, comment: Comment, mark: str) -> List[str]:
    links = re.findall(rf"{mark}\b[ \t]*([^\s*]*)", comment.text)
    for link in links:
        if not LINK.fullmatch(link):
            raise FileError(path, comment.first, f"Invalid mark, expected `{mark} <identifier>@<revision>`")
    return links


def c_results(output: str, cases: Sequence[Case]) -> Dict[str, List[str]]:
    """Returns the results of each case in the output of greatest with `-v`. A name in it can have
    a suffix, so it belongs to the longest name of a case that it starts with."""
    found: Dict[str, List[str]] = {}
    for result, printed in _C_RESULT.findall(output):
        names = [c.name for c in cases if f"{printed}_".startswith(f"{c.name}_")]
        if names:
            found.setdefault(max(names, key=len), []).append(result.lower())
    return found


def py_results(output: str, cases: Sequence[Case]) -> Dict[str, List[str]]:
    """Returns the results of each case in the output of unittest with `-v`. Lines that the test
    prints can stand between its name and its result."""
    # The summary behind the cases repeats the failed ones
    output = re.split(r"^={70}$|^-{70}$", output, maxsplit=1, flags=re.MULTILINE)[0]
    known = {c.name for c in cases}
    found: Dict[str, List[str]] = {}
    starts = list(_PY_START.finditer(output))
    for i, match in enumerate(starts):
        path = match[2].split(".")
        # Before Python 3.11, the path ends with the class
        name = ".".join(path[-2:]) if path[-1] == match[1] else f"{path[-1]}.{match[1]}"
        end = starts[i + 1].start() if i + 1 < len(starts) else len(output)
        for word in _PY_RESULT.findall(output, match.end(), end):
            result = "skip" if word.startswith("skipped") else "pass" if word in ("ok", "expected failure") else "fail"
            if name in known:
                found.setdefault(name, []).append(result)
    return found


def case_results(path: str, source: Source, status: int, output: str) -> Dict[str, str]:
    """Returns the result of each case of a program with this exit status and output. A case that
    a program without an error did not run is left out."""
    results = (py_results if path.endswith(".py") else c_results)(output, source.cases)
    # A program that ends without a failed case has crashed, or failed outside of its cases, and
    # proves nothing
    crashed = status != 0 and not any("fail" in found for found in results.values())
    found = {}
    for case in source.cases:
        if crashed or (case.name not in results and status != 0):
            found[case.name] = "fail"
        elif case.name in results:
            found[case.name] = max(results[case.name], key=RESULTS.index)
    return found


def report_nodes(path: str, source: Source, where: Dict[str, Value],
                 results: Mapping[str, str | EarlierRun]) -> List[Node]:
    """Returns the nodes of the report of a program with the results of its cases. `where` has the
    properties for the environment."""
    nodes = [Node("report", [], {"format": FORMAT}, [], 0)]
    if not source.is_marked():
        return nodes
    children = [Node("verifies", [link], {"at": f"{path}:{line}"}, [], 0) for link, line in source.program_links]
    for case in source.cases:
        if case.name in results:
            links = [Node("verifies", [link], {}, [], 0) for link in case.links]
            result = results[case.name]
            if isinstance(result, EarlierRun):
                links.append(result.node())
                result = "none"
            props: Dict[str, Value] = {"result": result, "at": f"{path}:{case.line}"}
            children.append(Node("case", [case.name], props, links, 0))
    return nodes + [Node("program", [os.path.splitext(path)[0]], where, children, 0)]


def report(path: str, on: str, source: Source, status: int, output: str) -> List[Node]:
    """Returns the nodes of the report of a program that the build ran."""
    results = case_results(path, source, status, output)
    for case in source.cases:
        if case.name not in results and (case.links or source.program_links):
            raise FileError(path, case.line, f"Marked test case not run: `{case.name}`")
    return report_nodes(path, source, {"on": on}, results)


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the report of a test program from the result of its run.")
    parser.add_argument("--root", required=True)
    parser.add_argument("--result", required=True)
    parser.add_argument("--source", required=True)
    parser.add_argument("--on", required=True, choices=("computer", "simulation"))
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    source = next((args.source + e for e in (".c", ".py") if os.path.exists(args.source + e)), None)
    if source is None:
        print(f"[file error]: Missing source of test program: {args.source}", file=sys.stderr)
        return 1
    path = os.path.relpath(source, args.root)
    result = read_result(args.result)
    try:
        with open(source, encoding="utf-8") as f:
            nodes = report(path, args.on, read_source(path, f.read()), result.status, result.output.decode("utf-8", "replace"))
    except FileError as e:
        print(e, file=sys.stderr)
        return 1
    write_nodes(args.out, nodes)
    return 0


if __name__ == "__main__":
    sys.exit(main())
