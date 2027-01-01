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

"""Checks the board metadata of a deployment against its configuration.

    python3 -I tools/board_check.py [--stamp <file>] [--board <file>] [--target <name>] <deployment dir>

Parses `<dir>/board.nfboard` (docs/board_metadata.md) and compares it with the
target in `<dir>/<name>.pbb` and with the `boot.nfnet` of the deployment, in
both directions: each line of the metadata needs its counterpart in the
configuration, and each NFCP port, log port, SD card, USB disk and chained
file of the configuration needs its line in the metadata. `--board` names a
board.nfboard outside of the directory, which several configurations share, and
`--target` gives the target without a `<name>.pbb`. Prints nothing and
exits with 0 when they match; otherwise prints one `[board error]: ...` line
per difference to stderr and exits with 1. With `--stamp`, writes the file
when they match, as the output of the build rule.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from dataclasses import dataclass, field
from typing import Dict, List, Optional, Set

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "builddef", "lib"))
from kdl import KdlError, parse_kdl  # noqa: E402

FORMAT = "nodeflight-board"
VERSION = 1
BOARD_FILE = "board.nfboard"
BOOT_FILE = "boot.nfnet"
INT_DISK = "int"
DISK_KINDS = ("int", "sdcard")

_TARGET_RE = re.compile(r'^\s*target\s*=\s*"([^"]*)"\s*;', re.MULTILINE)


class BoardError(Exception):
    """A difference or a file that cannot be read, in the format of the error line."""

    def __init__(self, message: str):
        super().__init__(f"[board error]: {message}")


@dataclass
class Board:
    """The content of board.nfboard."""

    name: str = ""
    vendor: str = ""
    target: str = ""
    nfcp: List[str] = field(default_factory=list)
    log: List[str] = field(default_factory=list)
    disks: Dict[str, str] = field(default_factory=dict)  # name -> kind
    usb_msc: List[str] = field(default_factory=list)
    chain: List[str] = field(default_factory=list)


@dataclass
class Boot:
    """The lines of boot.nfnet that board.nfboard describes."""

    nfcp: List[str] = field(default_factory=list)
    log: List[str] = field(default_factory=list)
    sdcards: List[str] = field(default_factory=list)
    usb_msc: List[str] = field(default_factory=list)
    chain: List[str] = field(default_factory=list)


def _string_arg(node, errors: List[str]) -> str:
    """Returns the single string argument of a node, or "" with an error."""
    if len(node.args) != 1 or not isinstance(node.args[0], str):
        errors.append(f"Expected one string argument, {node.name} line {node.line}")
        return ""
    return node.args[0]


def parse_board(path: str, text: str) -> Board:
    """Parses the text of a board.nfboard; raises BoardError for the first violation of the format."""
    try:
        nodes = parse_kdl(path, text)
    except KdlError as e:
        raise BoardError(f"Invalid KDL, {e.where}: {e.message}") from None
    if not nodes or nodes[0].name != FORMAT:
        raise BoardError(f"Expected first node {FORMAT}, {path}")
    if nodes[0].props.get("version") != VERSION or nodes[0].args or nodes[0].children:
        raise BoardError(f"Invalid {FORMAT} node, expected version={VERSION} only, {path}")

    board = Board()
    errors: List[str] = []
    seen: Set[str] = set()
    for node in nodes[1:]:
        if node.children:
            errors.append(f"Unexpected children, {node.name} line {node.line}")
        arg = _string_arg(node, errors)
        if node.name in ("name", "vendor", "target"):
            if node.name in seen:
                errors.append(f"Duplicate {node.name} line {node.line}")
            seen.add(node.name)
            setattr(board, node.name, arg)
        elif node.name == "disk":
            kind = node.props.get("kind")
            if kind not in DISK_KINDS:
                errors.append(f"Invalid disk kind, line {node.line}: expected one of {', '.join(DISK_KINDS)}")
            elif arg in board.disks:
                errors.append(f"Duplicate disk {arg} line {node.line}")
            else:
                board.disks[arg] = kind
        elif node.name in ("nfcp", "log", "usb-msc", "chain"):
            getattr(board, node.name.replace("-", "_")).append(arg)
        else:
            errors.append(f"Unknown node {node.name} line {node.line}")
        extra = set(node.props) - ({"kind"} if node.name == "disk" else set())
        if extra:
            errors.append(f"Unknown property {sorted(extra)[0]}, {node.name} line {node.line}")
    for required in ("name", "vendor", "target"):
        if required not in seen:
            errors.append(f"Missing node {required}")
    if len(board.chain) > 1:
        errors.append("Duplicate chain")
    if errors:
        raise BoardError("; ".join(errors))
    return board


def parse_boot(text: str) -> Boot:
    """Reads the lines of a boot.nfnet: the `mod` lines of the boot stage and the `inc` lines after it."""
    boot = Boot()
    in_stage = False
    after_stage = False
    for line in text.splitlines():
        words = line.split()
        if not words or words[0].startswith("#"):
            continue
        if words[0] == "begin":
            in_stage = True
        elif words[0] == "end":
            in_stage = False
            after_stage = True
        elif words[0] == "inc" and after_stage and not in_stage and len(words) == 2:
            boot.chain.append(words[1])
        elif words[0] == "mod" and in_stage and len(words) >= 4:
            name, mtype, first = words[1], words[2], words[3]
            if mtype == "nfcp":
                boot.nfcp.append(first)
            elif mtype == "stdout":
                boot.log.append(first)
            elif mtype == "sdcard":
                boot.sdcards.append(name)
            elif mtype == "usb_msc":
                boot.usb_msc.append(first)
    return boot


def _compare(what: str, in_board: List[str], in_boot: List[str]) -> List[str]:
    errors = []
    for item in in_board:
        if item not in in_boot:
            errors.append(f"Unknown {what} {item}, not in {BOOT_FILE}")
    for item in in_boot:
        if item not in in_board:
            errors.append(f"Missing {what} {item}, in {BOOT_FILE}")
    return errors


def compare(board: Board, target: str, boot: Boot) -> List[str]:
    """Returns the differences between the metadata, the target of the deployment and its boot.nfnet."""
    errors = []
    if board.target != target:
        errors.append(f"Invalid target {board.target}, expected {target}")
    errors += _compare("nfcp", board.nfcp, boot.nfcp)
    errors += _compare("log", board.log, boot.log)
    board_cards = [n for n, k in board.disks.items() if k == "sdcard"]
    errors += _compare("disk", board_cards, boot.sdcards)
    if board.disks.get(INT_DISK) != "int":
        errors.append(f"Missing disk {INT_DISK} kind=\"int\"")
    for name, kind in board.disks.items():
        if kind == "int" and name != INT_DISK:
            errors.append(f"Invalid disk {name}, kind=\"int\" is only {INT_DISK}")
    errors += _compare("usb-msc", board.usb_msc, boot.usb_msc)
    for disk in board.usb_msc:
        if disk not in board.disks:
            errors.append(f"Unknown disk {disk}, usb-msc without disk node")
    errors += _compare("chain", board.chain, boot.chain)
    return errors


def deployment_target(directory: str) -> str:
    """Returns the `target` of the `<name>.pbb` of a deployment directory."""
    path = os.path.join(directory, os.path.basename(directory) + ".pbb")
    text = _read(path)
    m = _TARGET_RE.search(text)
    if m is None:
        raise BoardError(f"Missing target, {path}")
    return m.group(1)


def _read(path: str) -> str:
    try:
        with open(path, encoding="utf-8") as f:
            return f.read()
    except OSError as e:
        raise BoardError(f"Cannot read {path}: {e.strerror}") from None


def check(directory: str, board_path: Optional[str] = None, target: Optional[str] = None) -> List[str]:
    """Checks one deployment directory; returns the differences."""
    directory = os.path.normpath(directory)
    board_path = board_path or os.path.join(directory, BOARD_FILE)
    board = parse_board(board_path, _read(board_path))
    boot = parse_boot(_read(os.path.join(directory, BOOT_FILE)))
    return compare(board, target or deployment_target(directory), boot)


def main(argv: List[str]) -> int:
    parser = argparse.ArgumentParser(description="Checks board.nfboard of a deployment against its boot.nfnet")
    parser.add_argument("directory", help="deployment directory")
    parser.add_argument("--stamp", help="file to write when the check passes")
    parser.add_argument("--board", help="board.nfboard, by default that of the directory")
    parser.add_argument("--target", help="target, by default that of <name>.pbb in the directory")
    args = parser.parse_args(argv)
    try:
        errors = check(args.directory, args.board, args.target)
    except BoardError as e:
        errors = [str(e)]
    else:
        errors = [f"[board error]: {e}" for e in errors]
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    if args.stamp:
        os.makedirs(os.path.dirname(os.path.abspath(args.stamp)), exist_ok=True)
        with open(args.stamp, "w", encoding="utf-8") as f:
            f.write("ok\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
