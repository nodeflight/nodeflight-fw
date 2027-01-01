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

"""Flashes an STM32 through an ST-LINK, with OpenOCD.

    python3 -I tools/flash_stm32.py <target> <flash.hex>

ST_SERIAL selects the ST-LINK by its serial number when several are connected;
without it, OpenOCD takes the first one it finds. ST_SPEED sets the clock of the
debug port in kHz, for a board on which a write at the normal one fails. Needs
openocd 0.12 or later on PATH.

OpenOCD opens only USB devices with a product ID of an ST-LINK
(interface/stlink.cfg), and the one with the serial number: no other device of
ST, such as a board in the STM32 boot loader, is opened.

A chip of another kind than the target is refused before the first write. Erases
only the sectors that the image writes, verifies the image and starts it. An
image with data outside the flash, such as option bytes, is refused before
OpenOCD starts. Prints the output of OpenOCD, then a line `[<code> error]: ...`
if it failed, with exit code 1.
"""

from __future__ import annotations

import os
import re
import sys

# -I leaves the directory of the script out of the path
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from flash_openocd import FlashError, check_image, clock_args, read_commands, run_openocd, tcl_path  # noqa: E402

# The largest flash of the chips below, 2 MB
FLASH_START = 0x08000000
FLASH_END = 0x08200000

# By the start of the target: the configuration of OpenOCD, and DEV_ID of DBGMCU_IDCODE (RM0431 34.6.1, RM0385 40.6.1,
# RM0410 44.6.1, RM0090 38.6.1, RM0383 23.6.1, RM0390 33.6.1). The F745 and the F746 share theirs
CHIPS = {
    "stm32f722": ("stm32f7x", 0x452),
    "stm32f745": ("stm32f7x", 0x449),
    "stm32f746": ("stm32f7x", 0x449),
    "stm32f765": ("stm32f7x", 0x451),
    "stm32f405": ("stm32f4x", 0x413),
    "stm32f411": ("stm32f4x", 0x431),
    "stm32f446": ("stm32f4x", 0x421),
}

# Errors of the ST-LINK driver of OpenOCD, by a part of their text
PROBE_ERRORS = {
    "Error: open failed": "[probe error]: Missing ST-LINK",
}

# Connects under reset: running firmware can disturb the loader that OpenOCD puts into the RAM.
#
# OpenOCD leaves C_DEBUGEN set in DHCSR and VC_CORERESET in DEMCR. With both set, the next software reset halts the
# core at the reset vector (RM0431 34.10), and only a power-on reset clears them.
#
# The reset takes the USB port of the board itself off the bus, about 0.3 s later. Transfers of the ST-LINK on the same
# hub were lost at that time, each for the 6 s of the USB timeout of OpenOCD, and an erase failed. The event is the
# likely cause, not a proven one. The wait puts it before the erase, and the read after it shows that the debug port
# works. `busy` keeps OpenOCD from polling the core meanwhile.
#
# FLASH_SR and FLASH_CR tell why a write failed, and the next reset clears them. Same addresses on the F4 and the F7.
FLASH = """
proc fail {message} { echo $message; shutdown error }
proc show {name address} {
    if {[catch {read_memory $address 32 1} value]} { set value unreadable }
    echo "$name $value"
}
reset_config srst_only srst_nogate connect_assert_srst
init
if {[catch {reset halt}]} { fail {[debug error]: Cannot halt core} }
sleep 2000 busy
if {[catch {read_memory 0xe0042000 32 1} idcode]} { fail {[debug error]: Cannot read chip ID, nothing erased} }
if {($idcode & 0xfff) != $dev_id} { fail {[chip error]: Invalid chip for target} }
if {[catch {flash write_image erase $image 0 ihex}]} {
    show FLASH_SR 0x40023c0c
    show FLASH_CR 0x40023c10
    fail {[flash error]: Cannot write image}
}
if {[catch {verify_image $image 0 ihex}]} { fail {[flash error]: Image mismatch after write} }
if {[catch {reset run}]} { fail {[debug error]: Cannot reset core, image written} }
poll off
if {[catch {
    mww 0xe000edfc 0
    mww 0xe000edf0 0xa05f0000
}]} { fail {[debug error]: Cannot clear debug state, image written} }
shutdown
"""

# Without a reset and without a halt: the firmware runs on. $dump has the commands
READ = """
proc fail {message} { echo $message; shutdown error }
if {[catch {init}]} { fail {[debug error]: Cannot access core} }
if {[catch {read_memory 0xe0042000 32 1} idcode] || ($idcode & 0xfff) != $dev_id} {
    fail {[chip error]: Invalid chip for target}
}
eval $dump
poll off
if {[catch {
    mww 0xe000edfc 0
    mww 0xe000edf0 0xa05f0000
}]} { fail {[debug error]: Cannot clear debug state} }
shutdown
"""


def openocd_args(target: str, serial: str, speed: int, commands: str) -> list[str]:
    """Returns the arguments of OpenOCD that run the commands on the chip of a target."""
    if target[:9] not in CHIPS:
        raise FlashError(f"[usage error]: Unknown target {target}")
    if serial and not re.fullmatch(r"[0-9A-Fa-f]+", serial):
        raise FlashError(f"[usage error]: Invalid ST_SERIAL {serial}, expected hexadecimal digits")
    config, dev_id = CHIPS[target[:9]]
    args = ["-f", "interface/stlink.cfg"]
    if serial:
        args += ["-c", f"adapter serial {serial}"]
    args += ["-f", f"target/{config}.cfg"]
    args += ["-c", "gdb_port disabled; tcl_port disabled; telnet_port disabled"]
    args += clock_args(speed, f"{config}.cpu")
    return args + ["-c", f"set dev_id {dev_id:#x}\n{commands}"]


def flash(target: str, path: str, serial: str, speed: int = 0) -> None:
    """Flashes the image, or raises FlashError."""
    path = tcl_path(path)
    args = openocd_args(target, serial, speed, f"set image {{{path}}}\n{FLASH}")
    check_image(path, FLASH_START, FLASH_END)
    run_openocd(args, PROBE_ERRORS)


def read(target: str, regions: dict[str, tuple[int, int]], serial: str, speed: int = 0) -> None:
    """Writes memory to files, {path: (address, size)}, while the firmware runs, or raises FlashError."""
    commands = f"set dump {{\n{read_commands(regions)}}}\n{READ}"
    run_openocd(openocd_args(target, serial, speed, commands), PROBE_ERRORS)


def main() -> int:
    if len(sys.argv) != 3:
        print("[usage error]: Expected flash_stm32.py <target> <flash.hex>", file=sys.stderr)
        return 1
    try:
        speed = os.environ.get("ST_SPEED", "0")
        if not speed.isdecimal():
            raise FlashError(f"[usage error]: Invalid ST_SPEED {speed}, expected kHz")
        flash(sys.argv[1], sys.argv[2], os.environ.get("ST_SERIAL", ""), int(speed))
    except FlashError as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
