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

The report has the log of each case: what the program printed for it, with the
details of a failure. What belongs to no single case is the log of the program.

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
from dataclasses import dataclass, field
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
# What the frameworks print about all cases together
_C_FRAME = re.compile(r"^\* Suite \w+:\n|^\d+ tests? - \d+ passed, .*\n|^Total: .*\nPass: .*$", re.MULTILINE)
_PY_TOTAL = re.compile(r"^-{70}\nRan \d+ tests? in .*\n\n(?:OK|FAILED|NO TESTS RAN)\b.*$", re.MULTILINE)
# The start of the part of a test, and of what its class or module does once
_PY_PART = re.compile(r"^((?:test|setUp|tearDown)\w*) \(([\w.]+)\)", re.MULTILINE)
_PY_DETAILS = re.compile(r"[A-Z ]+: (\w+) \(([\w.]+)\)")
_CONTROL = re.compile(r"[\x00-\x08\x0b-\x1f\x7f-\x9f\u202a-\u202e\u2066-\u2069]")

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
class Scenario(Case):
    """A case whose source is a text for the reader, see features.py."""

    on_boards: bool
    text: str


@dataclass(frozen=True)
class Log:
    """What a program printed: the part of each case that printed more than its name and result,
    and the rest, which belongs to no single case. Any reader of results can make one."""

    cases: Mapping[str, str] = field(default_factory=dict)
    rest: str = ""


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
        name = _c_name(printed, cases)
        if name:
            found.setdefault(name, []).append(result.lower())
    return found


def _c_name(printed: str, cases: Sequence[Case]) -> str:
    """Returns the case that a printed name belongs to, empty for none."""
    return max((c.name for c in cases if f"{printed}_".startswith(f"{c.name}_")), key=len, default="")


def c_log(output: str, cases: Sequence[Case]) -> Log:
    """Returns the log of greatest, which prints the result of a case behind what the case prints."""
    output = _C_FRAME.sub("", output)
    parts = []
    end = 0
    for match in _C_RESULT.finditer(output):
        start, end = end, output.find("\n", match.end()) + 1 or len(output)
        printed = output[start:match.start()] + output[match.end():end].lstrip(":")
        parts.append((_c_name(match[2], cases), output[start:end], bool(printed.strip())))
    return make_log([*parts, ("", output[end:], True)], cases)


def py_results(output: str, cases: Sequence[Case]) -> Dict[str, List[str]]:
    """Returns the results of each case in the output of unittest with `-v`. Lines that the test
    prints can stand between its name and its result."""
    # The summary behind the cases repeats the failed ones
    output = re.split(r"^={70}$|^-{70}$", output, maxsplit=1, flags=re.MULTILINE)[0]
    known = {c.name for c in cases}
    found: Dict[str, List[str]] = {}
    starts = list(_PY_START.finditer(output))
    for i, match in enumerate(starts):
        name = _py_name(match)
        end = starts[i + 1].start() if i + 1 < len(starts) else len(output)
        for word in _PY_RESULT.findall(output, match.end(), end):
            result = "skip" if word.startswith("skipped") else "pass" if word in ("ok", "expected failure") else "fail"
            if name in known:
                found.setdefault(name, []).append(result)
    return found


def _py_name(match: re.Match[str]) -> str:
    """Returns the class and the method from what unittest prints, `method (path)`."""
    path = match[2].split(".")
    # Before Python 3.11, the path ends with the class
    return ".".join(path[-2:]) if path[-1] == match[1] else f"{path[-1]}.{match[1]}"


def py_log(output: str, cases: Sequence[Case]) -> Log:
    """Returns the log of unittest, which prints the details of the failures behind all cases."""
    total = _PY_TOTAL.search(output)
    # A program that does not flush its output prints behind the total
    late = output[total.end():] if total else ""
    printed, *details = re.split(r"^={70}\n", output[:total.start()] if total else output, flags=re.MULTILINE)
    starts = list(_PY_PART.finditer(printed))
    parts = [("", printed[:starts[0].start()] if starts else printed, True)]
    for i, match in enumerate(starts):
        part = printed[match.start():starts[i + 1].start() if i + 1 < len(starts) else len(printed)]
        results = list(_PY_RESULT.finditer(part))
        # What follows the result comes from the start of the next class
        end = results[-1].end() if results else len(part)
        said = _PY_RESULT.sub("", part[match.end() - match.start():end]).strip(" .\n")
        parts += [(_py_name(match), part[:end], bool(said)), ("", part[end:], True)]
    for text in details:
        heading = _PY_DETAILS.match(text)
        parts.append((_py_name(heading) if heading else "", text, True))
    return make_log([*parts, ("", late, True)], cases)


def make_log(parts: Sequence[Tuple[str, str, bool]], cases: Sequence[Case]) -> Log:
    """Joins the parts of a log: name of the case, text, and whether the text says more than the
    name and the result."""
    known = {c.name for c in cases}
    found: Dict[str, List[str]] = {}
    telling = set()
    for name, text, is_telling in parts:
        name = name if name in known else ""
        text = _CONTROL.sub("\ufffd", text.replace("\r\n", "\n")).strip("\n")
        if text.strip():
            found.setdefault(name, []).append(text)
            if is_telling:
                telling.add(name)
    joined = {name: "\n".join(texts) for name, texts in found.items() if name in telling}
    return Log({name: text for name, text in joined.items() if name}, joined.get("", ""))


def clean_output(output: bytes, root: str) -> str:
    """Returns the text of an output. The place of the checkout says nothing about the test."""
    return output.decode("utf-8", "replace").replace(os.path.join(os.path.abspath(root), ""), "")


def program_log(path: str, source: Source, output: str) -> Log:
    return (py_log if path.endswith(".py") else c_log)(output, source.cases)


def case_results(path: str, source: Source, status: int, output: str) -> Dict[str, str]:
    """Returns the result of each case of a program with this exit status and output. A case that
    a program without an error did not run is left out."""
    return outcomes(source, status, (py_results if path.endswith(".py") else c_results)(output, source.cases))


def outcomes(source: Source, status: int, results: Mapping[str, Sequence[str]]) -> Dict[str, str]:
    """Returns one result for each case from all results in the output of a program."""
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
                 results: Mapping[str, str | EarlierRun], log: Log = Log()) -> List[Node]:
    """Returns the nodes of the report of a program with the results of its cases and its log.
    `where` has the properties for the environment."""
    nodes = [Node("report", [], {"format": FORMAT}, [], 0)]
    if not source.is_marked():
        return nodes
    children = [Node("verifies", [link], {"at": f"{path}:{line}"}, [], 0) for link, line in source.program_links]
    children += _log_nodes(log.rest)
    for case in source.cases:
        if case.name in results:
            links = [Node("verifies", [link], {}, [], 0) for link in case.links]
            if isinstance(case, Scenario):
                links.append(Node("text", [case.text], {}, [], 0))
            result = results[case.name]
            if isinstance(result, EarlierRun):
                links.append(result.node())
                result = "none"
            if case.links or source.program_links:
                links += _log_nodes(log.cases.get(case.name, ""))
            props: Dict[str, Value] = {"result": result, "at": f"{path}:{case.line}"}
            children.append(Node("case", [case.name], props, links, 0))
    return nodes + [Node("program", [os.path.splitext(path)[0]], where, children, 0)]


def _log_nodes(text: str) -> List[Node]:
    return [Node("log", [text], {}, [], 0)] if text else []


def report(path: str, on: str, source: Source, status: int, output: str) -> List[Node]:
    """Returns the nodes of the report of a program that the build ran."""
    results = case_results(path, source, status, output)
    for case in source.cases:
        if case.name not in results and (case.links or source.program_links):
            raise FileError(path, case.line, f"Marked test case not run: `{case.name}`")
    return report_nodes(path, source, {"on": on}, results, program_log(path, source, output))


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
    output = clean_output(result.output, args.root)
    try:
        with open(source, encoding="utf-8") as f:
            nodes = report(path, args.on, read_source(path, f.read()), result.status, output)
    except FileError as e:
        print(e, file=sys.stderr)
        return 1
    write_nodes(args.out, nodes)
    return 0


if __name__ == "__main__":
    sys.exit(main())
