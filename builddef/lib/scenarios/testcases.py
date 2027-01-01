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

"""Joins the test cases of the scenarios with the tag @board to one netlist, for the image of a board.

    testcases.py --root <repo> --out <testcases.nfnet> --boards <file.feature>... --computer <file.feature>...

All of them run at the same time, so a name that two of them define is an error. scenarios/board_device.py compares a
scenario with the file on the board. The tag in a file of `--computer`, which no board runs, is an error.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
import textwrap
from typing import Dict, List

_LIB = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, _LIB)
sys.path.insert(0, os.path.join(_LIB, "reqs"))
from entries import FileError  # noqa: E402
from features import read_features  # noqa: E402

_NETLIST = re.compile(r'^ *Given the test case\n *"""\n(.*?)^ *"""$', re.MULTILINE | re.DOTALL)
_NAME = re.compile(r"(begin|per|var|sch|mod) (\S+)")


def join(features: Dict[str, str]) -> str:
    """Returns the netlist of {path: text} of the feature files."""
    parts: List[str] = []
    places: Dict[tuple[str, str], str] = {}
    for path, text in features.items():
        for case in read_features(path, text).cases:
            if not case.on_boards:
                continue
            found = _NETLIST.search(case.text)
            # The values of a row are not in the text
            if found is None or "<" in found[1]:
                raise FileError(path, case.line, "Missing netlist for boards, or netlist with columns")
            netlist = textwrap.dedent(found[1])
            for line in netlist.splitlines():
                match = _NAME.match(line)
                if match and match[2] != "-":
                    earlier = places.setdefault((match[1], match[2]), f"{path}:{case.line}")
                    if earlier != f"{path}:{case.line}":
                        raise FileError(path, case.line, f"Dup name `{match[0]}`, also in {earlier}")
            parts.append(f"# {path}:{case.line}\n{netlist}")
    return "\n".join(parts)


def read_files(root: str, files: List[str]) -> Dict[str, str]:
    """Returns {path in the repository: text}."""
    texts = {}
    for name in files:
        with open(name, encoding="utf-8") as file:
            texts[os.path.relpath(name, root)] = file.read()
    return texts


def main() -> int:
    parser = argparse.ArgumentParser(description="Joins the test cases of the scenarios for the boards.")
    parser.add_argument("--root", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--boards", nargs="*", default=[])
    parser.add_argument("--computer", nargs="*", default=[])
    args = parser.parse_args()
    try:
        text = join(read_files(args.root, args.boards))
        for path, other in read_files(args.root, args.computer).items():
            if join({path: other}):
                raise FileError(path, 1, "Tag @board in file that no board runs, see builddef/scenarios.pbb")
    except FileError as e:
        print(e, file=sys.stderr)
        return 1
    with open(args.out, "w", encoding="ascii") as file:
        file.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
