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

"""The result of one run of a test program, as a file.

`testrun/run.py` writes it, and the test report and the report for the
requirements are made from it. The first line is a JSON object with the program,
its exit status as in a shell and its time in seconds. The output of the
program follows, unchanged. The result of a run on a board, which
`tools/board_run.py` writes, also has the board and the git commit.
"""

from __future__ import annotations

import json
from dataclasses import dataclass


@dataclass(frozen=True)
class Result:
    program: str
    status: int
    seconds: float
    output: bytes


@dataclass(frozen=True)
class BoardResult(Result):
    board: str
    # As configure.sh gives it to the build, with `-dirty` for uncommitted changes
    commit: str


def write_result(path: str, result: Result) -> None:
    head = {"program": result.program, "status": result.status, "seconds": result.seconds}
    if isinstance(result, BoardResult):
        head.update({"board": result.board, "commit": result.commit})
    with open(path, "wb") as f:
        f.write(json.dumps(head).encode() + b"\n" + result.output)


def read_result(path: str) -> Result:
    with open(path, "rb") as f:
        head = json.loads(f.readline())
        return Result(head["program"], head["status"], head["seconds"], f.read())


def read_board_result(path: str) -> BoardResult:
    with open(path, "rb") as f:
        head = json.loads(f.readline())
        return BoardResult(head["program"], head["status"], head["seconds"], f.read(), head["board"], head["commit"])
