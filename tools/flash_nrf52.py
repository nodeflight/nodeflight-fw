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
If the watchdog of the chip runs, it also erases the first page, and resets the
chip by its pin: both stop the watchdog, which could reset the chip meanwhile.
The UICR stays as it is: an image with data outside the flash is refused before
OpenOCD starts. A chip with access port protection is refused before any access
to its memory: the only way in is an erase of the whole chip, with the UICR.
Prints the output of OpenOCD, then a line `[<code> error]: ...` if it failed,
with exit code 1.
"""

from __future__ import annotations

import os
import re
import sys

# -I leaves the directory of the script out of the path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from flash_openocd import FlashError, check_image, clock_args, read_commands, run_openocd, tcl_path  # noqa: E402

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

# Only a reset by the pin, a power cycle or the watchdog itself stops the
# watchdog (nRF52840 Product Specification v1.7, 5.3.6.8), and the firmware
# starts it again before a halt after the pin. So the first page goes before. The
# watchdog pauses while the core is halted, but the write and the verification
# run code on the core.
#
# The pin is used here only: `reset halt` below is a software reset.
STOP_WATCHDOG = """
proc watchdog_runs {} { expr {[read_memory 0x40010400 32 1] != 0} }
if {[catch {watchdog_runs} running]} { fail {[debug error]: Cannot read watchdog} }
if {$running} {
    echo {Watchdog runs: erasing first page, reset by pin}
    if {[catch {
        halt
        nrf52.cpu arp_waitstate halted 1000
    }]} { fail {[debug error]: Cannot halt core} }
    if {[catch {flash erase_sector 0 0 0}]} { fail {[flash error]: Cannot erase first page} }
    if {[catch {
        reset_config srst_only srst_nogate
        adapter assert srst
        sleep 100
        adapter deassert srst
        sleep 100
        reset_config none
    }]} { fail {[debug error]: Cannot reset by pin, first page erased} }
    # The core has no vector table now. Its lockup makes the first attempt fail
    if {[catch {nrf52.cpu arp_examine}] && [catch {nrf52.cpu arp_examine}]} {
        fail {[debug error]: Cannot access core, first page erased}
    }
    if {[catch {watchdog_runs} running] || $running} {
        fail {[watchdog error]: Cannot stop watchdog, first page erased: press reset, flash again}
    }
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

# Without a reset and without a halt: the firmware runs on. $dump has the commands
READ = """
eval $dump
if {[catch {
    nrf52.cpu mww 0xe000edfc 0
    nrf52.cpu mww 0xe000edf0 0xa05f0000
}]} { fail {[debug error]: Cannot clear debug state} }
shutdown
"""


def openocd_args(serial: str, speed: int, commands: str) -> list[str]:
    """Returns the arguments of OpenOCD that run the commands after the check of the chip."""
    if serial and not re.fullmatch(r"[0-9]+", serial):
        raise FlashError(f"[usage error]: Invalid PROBE_SERIAL {serial}, expected digits")
    args = ["-f", "interface/jlink.cfg", "-c", "transport select swd"]
    # The J-Link has leading zeros in its USB serial number
    if serial:
        args += ["-c", f"adapter serial {serial.lstrip('0')}"]
    args += ["-f", "target/nrf52.cfg"]
    args += ["-c", "gdb_port disabled; tcl_port disabled; telnet_port disabled"]
    args += clock_args(speed, "nrf52.cpu")
    return args + ["-c", PREPARE, "-c", commands]


def flash(path: str, serial: str, speed: int = 0) -> None:
    """Flashes the image, or raises FlashError."""
    path = tcl_path(path)
    args = openocd_args(serial, speed, f"set image {{{path}}}\n{STOP_WATCHDOG}{FLASH}")
    check_image(path, 0, FLASH_END)
    run_openocd(args, PROBE_ERRORS)


def read(regions: dict[str, tuple[int, int]], serial: str, speed: int = 0) -> None:
    """Writes memory to files, {path: (address, size)}, while the firmware runs, or raises FlashError."""
    run_openocd(openocd_args(serial, speed, f"set dump {{\n{read_commands(regions)}}}\n{READ}"), PROBE_ERRORS)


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
