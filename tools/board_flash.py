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

"""The flash of a board with a debugger, for tools/board_suite.py: read and written
as a whole by flash_stm32.py and flash_nrf52.py.

A class for each family of chips has the regions of the memory, (address, size):

    flash     The whole flash
    chip_id   The unique ID of the chip, as NFCP GET_CHIP_ID gives it
    settings  {name: region} of what a write never changes and a check compares
"""

from __future__ import annotations

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash_nrf52  # noqa: E402
import flash_stm32  # noqa: E402
from flash_openocd import FlashError  # noqa: E402

Region = "tuple[int, int]"


class Stm32:
    # UID_BASE of the CMSIS header of the device, by the start of the target
    CHIP_IDS = {"stm32f722": 0x1FF07A10, "stm32f745": 0x1FF0F420, "stm32f746": 0x1FF0F420}
    # By the letter for the size in the name of the chip
    SIZES = {"e": 0x80000, "g": 0x100000}
    settings: dict[str, Region] = {}

    def __init__(self, target: str, probe: str, speed: int):
        if target[:9] not in self.CHIP_IDS or target[-1] not in self.SIZES:
            raise FlashError(f"[usage error]: Unknown target {target}")
        self.target, self.probe, self.speed = target, probe, speed
        self.flash = (flash_stm32.FLASH_START, self.SIZES[target[-1]])
        self.chip_id = (self.CHIP_IDS[target[:9]], 12)

    def read(self, regions: dict[str, Region]) -> None:
        flash_stm32.read(self.target, regions, self.probe, self.speed)

    def write(self, path: str) -> None:
        flash_stm32.flash(self.target, path, self.probe, self.speed)


class Nrf52:
    flash = (0, flash_nrf52.FLASH_END)
    # DEVICEID of the FICR
    chip_id = (0x10000060, 8)
    settings = {"uicr": (0x10001000, 0x400)}

    def __init__(self, probe: str, speed: int):
        self.probe, self.speed = probe, speed

    def read(self, regions: dict[str, Region]) -> None:
        flash_nrf52.read(regions, self.probe, self.speed)

    def write(self, path: str) -> None:
        flash_nrf52.flash(path, self.probe, self.speed)


def open_chip(target: str, probe: str, speed: int) -> Stm32 | Nrf52:
    """Returns the chip of a target behind the debugger with this serial number."""
    # An empty one would select the first debugger that is found
    if not probe:
        raise FlashError("[usage error]: Missing serial number of debugger")
    return Nrf52(probe, speed) if target == "nrf52840" else Stm32(target, probe, speed)


def write_hex(path: str, data: bytes, address: int) -> None:
    """Writes an Intel HEX file with the data at the address."""
    def record(kind: int, offset: int, payload: bytes) -> str:
        body = bytes([len(payload)]) + offset.to_bytes(2, "big") + bytes([kind]) + payload
        return ":" + (body + bytes([-sum(body) & 0xFF])).hex().upper() + "\n"

    with open(path, "w", encoding="ascii") as file:
        for at in range(0, len(data), 32):
            if at == 0 or (address + at) & 0xFFFF == 0:
                file.write(record(4, 0, (address + at >> 16).to_bytes(2, "big")))
            file.write(record(0, address + at & 0xFFFF, data[at:at + 32]))
        file.write(record(1, 0, b""))
