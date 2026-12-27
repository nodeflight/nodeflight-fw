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

"""Flashes an nRF52840 through a J-Link, with OpenOCD.

    python3 -I tools/flash_nrf52.py <flash.hex>

PROBE_SERIAL selects the J-Link by its serial number when several are
connected. Needs openocd 0.12 or later on PATH.

Erases only the pages that the image writes, verifies the image and starts it.
The UICR stays as it is: an image with data outside the flash is refused before
OpenOCD starts. A chip with access port protection is refused before any access
to its memory: the only way in is an erase of the whole chip, with the UICR.
Prints the output of OpenOCD, then a line `[<code> error]: ...` if it failed,
with exit code 1.
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys

FLASH_END = 0x100000

# Errors of the J-Link driver of OpenOCD, by a part of their text
PROBE_ERRORS = {
    "Multiple devices found": "[probe error]: Several J-Links, select one with PROBE_SERIAL",
    "No J-Link device found": "[probe error]: Missing J-Link",
}

# The part before the image, in Tcl. nrf52.cfg only prints a warning for a
# protected chip, after the attempt to reach the core. Here the core is
# examined after the check of the CTRL-AP, access port 1 (nRF52840 Product
# Specification v1.7, 4.8.3).
PREPARE = """
proc fail {message} { echo $message; shutdown error }
nrf52.cpu configure -defer-examine
init
poll off
if {[catch {nrf52.dap apreg 1 0xfc} idr] || $idr != 0x02880000} {
    fail {[protection error]: Cannot read CTRL-AP}
}
if {[catch {nrf52.dap apreg 1 0x0c} status]} {
    fail {[protection error]: Cannot read APPROTECTSTATUS}
}
if {$status != 1} { fail {[protection error]: Protected chip} }
if {[catch {nrf52.cpu arp_examine}]} { fail {[debug error]: Cannot access core} }
if {[catch {read_memory 0x10000100 32 1} part] || $part != 0x52840} {
    fail {[chip error]: Invalid chip, expected nRF52840}
}
"""

# -defer-examine also applies to a reset, so each one is followed by arp_examine.
#
# `flash write_image erase` erases the pages of each section and leaves the
# pages between two sections.
#
# OpenOCD leaves C_DEBUGEN set in DHCSR, and an aborted `reset halt` also
# VC_CORERESET in DEMCR. With both set, the next software reset halts the core at
# the reset vector, and only a power-on reset clears them.
FLASH = """
if {[catch {
    reset halt
    nrf52.cpu arp_examine
    nrf52.cpu arp_waitstate halted 1000
}]} { fail {[debug error]: Cannot halt core} }
if {[catch {flash write_image erase $image 0 ihex}]} { fail {[flash error]: Cannot write image} }
if {[catch {verify_image $image 0 ihex}]} { fail {[flash error]: Image mismatch after write} }
if {[catch {reset run}]} { fail {[debug error]: Cannot reset core, image written} }
if {[catch {
    nrf52.cpu arp_examine
    nrf52.cpu mww 0xe000edfc 0
    nrf52.cpu mww 0xe000edf0 0xa05f0000
}]} { fail {[debug error]: Cannot clear debug state, image written} }
shutdown
"""


class FlashError(Exception):
    """A failure, in the format of the error line."""


def check_image(path: str) -> None:
    """Raises FlashError unless every data byte of the Intel HEX file is in the flash."""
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
            if start + len(payload) > FLASH_END:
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


def openocd_args(path: str, serial: str) -> list[str]:
    """Returns the arguments of OpenOCD that flash the image."""
    args = ["-f", "interface/jlink.cfg", "-c", "transport select swd"]
    if serial:
        args += ["-c", f"adapter serial {serial}"]
    args += ["-f", "target/nrf52.cfg"]
    args += ["-c", "gdb_port disabled; tcl_port disabled; telnet_port disabled"]
    return args + ["-c", PREPARE, "-c", f"set image {{{path}}}\n{FLASH}"]


def flash(path: str, serial: str) -> None:
    """Flashes the image, or raises FlashError."""
    path = os.path.abspath(path)
    if re.search(r"[{}\\\s]", path):
        # Special characters of a word in Tcl
        raise FlashError(f"[usage error]: Invalid image path {path}")
    if serial and not re.fullmatch(r"[0-9]+", serial):
        raise FlashError(f"[usage error]: Invalid PROBE_SERIAL {serial}, expected digits")
    check_image(path)
    openocd = shutil.which("openocd")
    if openocd is None:
        raise FlashError("[tool error]: Missing openocd")

    # The J-Link has leading zeros in its USB serial number
    args = openocd_args(path, serial.lstrip("0"))
    failure = None
    with subprocess.Popen(
        [openocd, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace"
    ) as process:
        for line in process.stdout:
            if re.match(r"\[\w+ error\]: ", line):
                failure = failure or line.strip()
                continue
            print(line, end="", file=sys.stderr, flush=True)
            for text, message in PROBE_ERRORS.items():
                if text in line:
                    failure = failure or message
    if process.returncode != 0 or failure:
        raise FlashError(failure or f"[tool error]: Cannot flash, openocd exit code {process.returncode}")


def main() -> int:
    if len(sys.argv) != 2:
        print("[usage error]: Expected flash_nrf52.py <flash.hex>", file=sys.stderr)
        return 1
    try:
        flash(sys.argv[1], os.environ.get("PROBE_SERIAL", ""))
    except FlashError as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
