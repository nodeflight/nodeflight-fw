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

"""Checks an image and runs OpenOCD, for flash_nrf52.py and flash_stm32.py."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys


class FlashError(Exception):
    """A failure, in the format of the error line."""


def check_image(path: str, flash_start: int, flash_end: int) -> None:
    """Raises FlashError unless every data byte of the Intel HEX file is from flash_start up to flash_end."""
    base = 0
    data = False
    ended = False
    try:
        with open(path, encoding="ascii") as file:
            lines = file.read().split()
    except (OSError, UnicodeDecodeError) as error:
        raise FlashError(f"[image error]: Cannot read {path}") from error
    for number, line in enumerate(lines, 1):
        try:
            record = bytes.fromhex(line[1:])
        except ValueError:
            record = b""
        if line[0] != ":" or len(record) < 5 or len(record) != record[0] + 5 or sum(record) & 0xFF or ended:
            raise FlashError(f"[image error]: Invalid record {number} in {path}")
        kind = record[3]
        payload = record[4:-1]
        if kind == 0 and payload:
            start = base + int.from_bytes(record[1:3], "big")
            if start < flash_start or start + len(payload) > flash_end:
                raise FlashError(f"[image error]: Data outside flash at 0x{start:08x}")
            data = True
        elif kind == 1:
            ended = True
        elif kind == 2 and len(payload) == 2:
            base = int.from_bytes(payload, "big") << 4
        elif kind == 4 and len(payload) == 2:
            base = int.from_bytes(payload, "big") << 16
        elif kind not in (0, 3, 5):
            raise FlashError(f"[image error]: Invalid record {number} in {path}")
    if not data or not ended:
        raise FlashError(f"[image error]: Incomplete image {path}")


def tcl_path(path: str) -> str:
    """Returns the absolute path, or raises FlashError if it is not a plain word in Tcl."""
    path = os.path.abspath(path)
    if re.search(r"[{}\\\s]", path):
        raise FlashError(f"[usage error]: Invalid image path {path}")
    return path


def read_commands(regions: dict[str, tuple[int, int]]) -> str:
    """Returns the Tcl that writes memory to files, {path: (address, size)}. The core runs on meanwhile."""
    lines = [f"if {{[catch {{dump_image {{{tcl_path(path)}}} {address:#x} {size:#x}}}]}} "
             "{ fail {[read error]: Cannot read memory} }" for path, (address, size) in regions.items()]
    return "\n".join(lines) + "\n"


def clock_args(speed: int, core: str) -> list[str]:
    """Returns the arguments that set the clock of the debug port in kHz, none for 0. Some chips of OpenOCD set their
    own in each reset."""
    if not speed:
        return []
    return ["-c", f"adapter speed {speed}\n{core} configure -event reset-start {{ adapter speed {speed} }}"]


def run_openocd(args: list[str], probe_errors: dict[str, str]) -> None:
    """Runs OpenOCD and copies its output to stderr, or raises FlashError.

    The error is the first line `[<code> error]: ...` of the output, or the message of `probe_errors` whose key is
    part of a line.
    """
    openocd = shutil.which("openocd")
    if openocd is None:
        raise FlashError("[tool error]: Missing openocd")
    failure = None
    with subprocess.Popen(
        [openocd, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace"
    ) as process:
        for line in process.stdout:
            if re.match(r"\[\w+ error\]: ", line):
                failure = failure or line.strip()
                continue
            print(line, end="", file=sys.stderr, flush=True)
            for text, message in probe_errors.items():
                if text in line:
                    failure = failure or message
    if process.returncode != 0 or failure:
        raise FlashError(failure or f"[tool error]: Cannot flash, openocd exit code {process.returncode}")
