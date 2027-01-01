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

"""Writes the report of a file of scenarios from the result of its run.

    features.py --root <repo> --source <file.feature> [--result <result>] --out <report.kdl>

The report is that of cases.py. Each scenario is a case, with its text. A
scenario names a requirement with the tag `@<identifier>:<revision>` in a line
directly above it. The tags of PLACES say where it runs instead:
@fixture with the firmware that has the nodes for tests, @real_time with that
firmware and without simulated time, @disk with that firmware and a writable
disk, and @board on the boards as well, see
board_cases.py. Without `--result`, as on a computer without behave, each case
has the result `none`. The output of the run is that of scenarios/review_log.py.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
import textwrap
from typing import Dict, List, Mapping, Sequence, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from cases import Case, Log, Scenario, Source, clean_output, make_log, outcomes, report_nodes  # noqa: E402
from entries import LINK, FileError, write_nodes  # noqa: E402
from kdl import Node  # noqa: E402
from testresult import read_result  # noqa: E402

BOARD = "@board"
# Where a scenario runs, in place of a requirement
PLACES = ("@fixture", "@disk", "@real_time", BOARD)
RESULTS = {"passed": "pass", "skipped": "skip"}
_SCENARIO = re.compile(r"Scenario(?: Outline)?: (.+)")
# Both put a part of a scenario where the reader does not look for it
_UNSUPPORTED = re.compile(r"(Background|Rule):")
# What behave prints about itself
_RUNNER = re.compile(r"^USING RUNNER: .*\n", re.MULTILINE)
_PART = re.compile(r"^Scenario: (.*)\n((?:.*\n)*?)Result: (\w+)\n((?: .*\n)*)", re.MULTILINE)


def read_features(path: str, text: str) -> Source:
    """Returns the scenarios of a file with their tags as links. `path` is for the messages."""
    lines = text.splitlines()
    starts: List[Tuple[int, int, str, Tuple[str, ...]]] = []
    tags: List[str] = []
    quoted = False
    for i, line in enumerate(lines):
        line = line.strip()
        if line.startswith('"""'):
            quoted = not quoted
        elif quoted:
            continue
        elif line.startswith("@"):
            tags += [tag if tag in PLACES else _link(path, i + 1, tag) for tag in line.split()]
        elif match := _SCENARIO.fullmatch(line):
            if any(match[1] == name for _, _, name, _ in starts):
                raise FileError(path, i + 1, f"Dup scenario `{match[1]}`")
            first = i
            while lines[first - 1].strip().startswith("@"):
                first -= 1
            starts.append((first, i, match[1], tuple(tags)))
            tags = []
        elif match := _UNSUPPORTED.match(line):
            raise FileError(path, i + 1, f"Unsupported `{match[1]}`")
        elif tags and line:
            raise FileError(path, i + 1, "Tag not directly above scenario")
    ends = [first for first, *_ in starts[1:]] + [len(lines)]
    return Source((), tuple(
        Scenario(name, at + 1, tuple(t for t in tags if t not in PLACES), BOARD in tags, textwrap.dedent("\n".join(lines[at:end])).strip("\n"))
        for (_, at, name, tags), end in zip(starts, ends)
    ))


def _link(path: str, line: int, tag: str) -> str:
    # behave finds no tag by its name when it has a second @
    link = tag[1:].replace(":", "@")
    if "@" in tag[1:] or not LINK.fullmatch(link):
        raise FileError(path, line, f"Invalid tag `{tag}`, expected `@<identifier>:<revision>`")
    return link


def _case_of(path: str, printed: str, cases: Sequence[Case]) -> str:
    """Returns the scenario that a printed name belongs to, empty for none. A row of an outline has
    its values in place of each `<column>`, so two names of a file can fit it, which is an error."""
    found = []
    for case in cases:
        pattern = ".*".join(re.escape(part) for part in re.split(r"<[^<>]+>", case.name))
        if re.fullmatch(pattern, printed):
            found.append(case)
    if len(found) > 1:
        raise FileError(path, found[1].line, f"Name of scenario fits that of line {found[0].line}: `{printed}`")
    return found[0].name if found else ""


def read_output(path: str, output: str, cases: Sequence[Case]) -> Tuple[Dict[str, List[str]], Log]:
    """Returns the results and the log of each scenario."""
    output = _RUNNER.sub("", output)
    results: Dict[str, List[str]] = {}
    parts = []
    end = 0
    for match in _PART.finditer(output):
        name = _case_of(path, match[1], cases)
        results.setdefault(name, []).append(RESULTS.get(match[3], "fail"))
        parts += [("", output[end:match.start()], True), (name, match[0], True)]
        end = match.end()
    return results, make_log([*parts, ("", output[end:], True)], cases)


def report(path: str, source: Source, results: Mapping[str, str], log: Log) -> List[Node]:
    """Returns the nodes of the report. A scenario without a result is not run."""
    found = {case.name: results.get(case.name, "none") for case in source.cases}
    return report_nodes(path, source, {"on": "simulation"}, found, log)


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the report of a file of scenarios.")
    parser.add_argument("--root", required=True)
    parser.add_argument("--source", required=True)
    parser.add_argument("--result", nargs="*", default=[])
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    path = os.path.relpath(args.source, args.root)
    try:
        with open(args.source, encoding="utf-8") as f:
            source = read_features(path, f.read())
        found: Mapping[str, str] = {}
        log = Log()
        for path_of_result in args.result:
            result = read_result(path_of_result)
            printed, log = read_output(path, clean_output(result.output, args.root), source.cases)
            found = outcomes(source, result.status, printed)
    except FileError as e:
        print(e, file=sys.stderr)
        return 1
    write_nodes(args.out, report(path, source, found, log))
    return 0


if __name__ == "__main__":
    sys.exit(main())
