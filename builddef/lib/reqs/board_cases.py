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

"""Writes the report of a test program that needs a board.

    board_cases.py --root <repo> --results <board_results> --source <program>
                --board <board> --commit <text> --out <report.kdl>

The program is a file in Python, or one of scenarios, of which those with the tag
`@board` count. The build does not run it. tools/board_run.py does, and writes the file
`<results>/<board>/<program>` of testresult.py. It counts only when its commit is
that of the build, and never with uncommitted changes. In all other cases, each
case has the result `none`, as does a case that the run left out. A run of another
commit is named as `earlier` in each case, with the result of that time. The
marks are those of cases.py, and a wrong one fails this program also without a
result.

The depfile `<out>.d` names the file, or the nearest directory that can get it, so
that a new result causes a run.
"""

from __future__ import annotations

import argparse
import dataclasses
import os
import re
import sys
from typing import Dict, List, Tuple

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
from cases import EarlierRun, Log, Source, case_results, outcomes, program_log, read_source, report_nodes  # noqa: E402
from entries import FileError, write_depfile, write_nodes  # noqa: E402
from features import read_features, read_output  # noqa: E402
from kdl import Node  # noqa: E402
from testresult import read_board_result  # noqa: E402

DIRTY = "-dirty"
NO_COMMIT = "unknown"
SCENARIOS = ".feature"


def is_commit(text: str) -> bool:
    return not text.endswith(DIRTY) and text != NO_COMMIT


def read_program(path: str, text: str) -> Source:
    """Returns the cases that run on a board."""
    if path.endswith(SCENARIOS):
        source = read_features(path, text)
        return dataclasses.replace(source, cases=tuple(case for case in source.cases if case.on_boards))
    return read_source(path, text)


def run_results(path: str, source: Source, file: str, board: str,
                commit: str) -> Tuple[Dict[str, str | EarlierRun], Log]:
    """Returns the results of the cases in the file of a run and its log: those of this commit, or
    what a run of another one had, without the log."""
    if not os.path.isfile(file):
        return {}, Log()
    try:
        result = read_board_result(file)
    except (ValueError, KeyError, TypeError):
        raise FileError(file, 1, "Invalid result of board run") from None
    if result.board != board:
        raise FileError(file, 1, f"Result of other board: `{result.board}`")
    if not is_commit(result.commit):
        return {}, Log()
    output = result.output.decode("utf-8", "replace")
    # The place of the checkout of the run, which can be another one, says nothing about the test
    place = re.search(rf'"(/[^"\n]*/){re.escape(path)}"', output)
    if place:
        output = output.replace(place[1], "")
    if path.endswith(SCENARIOS):
        printed, log = read_output(path, output, source.cases)
        results = outcomes(source, result.status, printed)
    else:
        results, log = case_results(path, source, result.status, output), program_log(path, source, output)
    if result.commit == commit:
        return dict(results), log
    return {name: EarlierRun(result.commit, found) for name, found in results.items()}, Log()


def watched(file: str) -> List[str]:
    """Returns what changes when the file appears, changes or goes."""
    if os.path.isfile(file):
        return [file]
    while not os.path.isdir(file):
        file = os.path.dirname(file)
    return [file]


def main() -> int:
    parser = argparse.ArgumentParser(description="Writes the report of a test program that needs a board.")
    parser.add_argument("--root", required=True)
    parser.add_argument("--results", required=True)
    parser.add_argument("--source", required=True)
    parser.add_argument("--board", required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    path = os.path.relpath(args.source, args.root)
    file = os.path.abspath(os.path.join(args.results, args.board, os.path.splitext(path)[0]))
    # Before the file is read, so that a result of this moment is newer
    depends = watched(file)
    try:
        with open(args.source, encoding="utf-8") as f:
            cases = read_program(path, f.read())
        found, log = run_results(path, cases, file, args.board, args.commit)
        results = {c.name: "none" for c in cases.cases} | found
        nodes: List[Node] = report_nodes(path, cases, {"on": "board", "board": args.board}, results, log)
    except FileError as e:
        print(e, file=sys.stderr)
        return 1
    write_nodes(args.out, nodes)
    write_depfile(args.out, depends)
    return 0


if __name__ == "__main__":
    sys.exit(main())
