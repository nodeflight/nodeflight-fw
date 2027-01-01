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

"""Writes the tests that need a board as JSON, for tools/board_suite.py.

    board_list.py --out <file> [--test <name> <board> <image> <target> <writes_card or ->]...

The build gives one `--test` for each program and board of builddef/board_tests.pbb.
"""

import argparse
import json

FIELDS = ("name", "board", "image", "target", "writes_card")


def main() -> None:
    parser = argparse.ArgumentParser(description="Writes the tests that need a board as JSON.")
    parser.add_argument("--out", required=True)
    parser.add_argument("--test", nargs=len(FIELDS), action="append", default=[])
    args = parser.parse_args()
    seen = set()
    tests = []
    for values in args.test:
        test = dict(zip(FIELDS, values))
        test["writes_card"] = test["writes_card"] == "writes_card"
        # The results have one place for each program and board
        if (test["name"], test["board"]) in seen:
            parser.error(f"[build error]: Two images for {test['name']} on {test['board']}")
        seen.add((test["name"], test["board"]))
        tests.append(test)
    with open(args.out, "w", encoding="utf-8") as file:
        json.dump(tests, file, indent=1)


if __name__ == "__main__":
    main()
