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

"""Converts an Intel HEX file to a UF2 file of one family ID.

    uf2.py --family <id> <hex> <uf2>

`<id>` is a 32-bit number, decimal or hexadecimal with 0x. The UF2 format is
specified in https://github.com/microsoft/uf2.

Each block writes one page of 256 bytes at an address that is a multiple of
256. Only pages that hold data of the HEX file get a block, in the order of
their addresses, and the rest of a page is filled with 0xff, the value of
erased flash.

A boot loader erases whole flash sectors, so a page without a block in the
same sector as a page with one is erased too, and its content is not defined
by the file. The HEX file must not rely on the content of such a gap.
"""

from __future__ import annotations

import argparse
import os
import re
import struct
import sys
from typing import Dict

MAGIC_START0 = 0x0A324655
MAGIC_START1 = 0x9E5D5157
MAGIC_END = 0x0AB16F30
FLAG_FAMILY_ID = 0x00002000

PAGE_SIZE = 256
# The header, the 476 bytes of data padded with zeros, and the final magic
BLOCK = struct.Struct("<8I476sI")

REC_DATA = 0x00
REC_END = 0x01
REC_SEGMENT = 0x02
REC_START_SEGMENT = 0x03
REC_LINEAR = 0x04
REC_START_LINEAR = 0x05

# The data length of each record type but REC_DATA, which has any
REC_LENGTHS = {
    REC_END: 0,
    REC_SEGMENT: 2,
    REC_START_SEGMENT: 4,
    REC_LINEAR: 2,
    REC_START_LINEAR: 4,
}


class Uf2Error(Exception):
    """An invalid input, as `[uf2 error]: <message>`."""

    def __init__(self, message: str) -> None:
        super().__init__(f"[uf2 error]: {message}")


def parse_family(text: str) -> int:
    """Parses a family ID, a 32-bit number."""
    if not re.fullmatch(r"0[xX][0-9a-fA-F]+|[0-9]+", text, re.ASCII):
        raise Uf2Error(f"Invalid family ID '{text}', expected 32-bit number")
    family = int(text, 16 if text[:2] in ("0x", "0X") else 10)
    if family > 0xFFFFFFFF:
        raise Uf2Error(f"Invalid family ID '{text}', expected 32-bit number")
    return family


def parse_hex(path: str, text: str) -> Dict[int, int]:
    """Parses Intel HEX to the byte at each address that it sets."""
    memory: Dict[int, int] = {}
    # What the last record 02 or 04 adds to the address of a data record, and
    # the end of the addresses that a record can reach from there
    base = 0
    limit = 0x10000
    ended = False
    for number, line in enumerate(text.splitlines(), 1):
        where = f"{path}:{number}"
        line = line.strip()
        if not line:
            continue
        if ended:
            raise Uf2Error(f"{where}: Unexpected record after end record")
        if not re.fullmatch(r":([0-9a-fA-F]{2})+", line):
            raise Uf2Error(f"{where}: Invalid record, expected ':' and pairs of hexadecimal digits")
        record = bytes.fromhex(line[1:])
        # Length, address, type and checksum take 5 bytes
        if len(record) < 5 or len(record) != record[0] + 5:
            raise Uf2Error(f"{where}: Invalid record length")
        if sum(record) & 0xFF:
            raise Uf2Error(f"{where}: Invalid checksum")
        kind = record[3]
        data = record[4:-1]
        if kind != REC_DATA:
            if kind not in REC_LENGTHS:
                raise Uf2Error(f"{where}: Unknown record type {kind:02x}")
            if len(data) != REC_LENGTHS[kind]:
                raise Uf2Error(f"{where}: Invalid data length {len(data)} of record type {kind:02x}")

        if kind == REC_DATA:
            start = base + int.from_bytes(record[1:3], "big")
            if start + len(data) > limit:
                raise Uf2Error(f"{where}: Invalid address {start:#010x}, data beyond {limit:#x}")
            for address, value in enumerate(data, start):
                if address in memory:
                    raise Uf2Error(f"{where}: Overlapping data at {address:#010x}")
                memory[address] = value
        elif kind == REC_END:
            ended = True
        elif kind == REC_SEGMENT:
            base = int.from_bytes(data, "big") << 4
            # The offset wraps within the segment of 64K, which no tool of the
            # build writes: an error rather than data at the wrong address
            limit = base + 0x10000
        elif kind == REC_LINEAR:
            base = int.from_bytes(data, "big") << 16
            limit = 1 << 32
    if not ended:
        raise Uf2Error(f"{path}: Missing end record")
    if not memory:
        raise Uf2Error(f"{path}: Missing data")
    return memory


def generate_uf2(memory: Dict[int, int], family: int) -> bytes:
    """Returns the UF2 file of the bytes by address."""
    pages: Dict[int, bytearray] = {}
    for address, value in memory.items():
        offset = address % PAGE_SIZE
        page = pages.setdefault(address - offset, bytearray(b"\xff" * PAGE_SIZE))
        page[offset] = value
    return b"".join(
        BLOCK.pack(MAGIC_START0, MAGIC_START1, FLAG_FAMILY_ID, address, PAGE_SIZE, number, len(pages), family,
                   bytes(page), MAGIC_END)
        for number, (address, page) in enumerate(sorted(pages.items()))
    )


def read_hex(path: str) -> Dict[int, int]:
    """Reads an Intel HEX file, see parse_hex."""
    try:
        with open(path, encoding="ascii") as f:
            text = f.read()
    except OSError as e:
        raise Uf2Error(f"Cannot read {path}: {e.strerror}") from None
    except UnicodeDecodeError:
        raise Uf2Error(f"{path}: Invalid character, expected ASCII") from None
    return parse_hex(path, text)


def write_output(path: str, content: bytes) -> None:
    """Writes a file by renaming a complete temporary file, so a failed run leaves no partial output."""
    tmp = path + ".tmp"
    try:
        try:
            with open(tmp, "wb") as f:
                f.write(content)
            os.replace(tmp, path)
        except OSError:
            if os.path.exists(tmp):
                os.remove(tmp)
            raise
    except OSError as e:
        raise Uf2Error(f"Cannot write {path}: {e.strerror}") from None


def main() -> int:
    parser = argparse.ArgumentParser(description="Converts an Intel HEX file to a UF2 file")
    parser.add_argument("--family", required=True, help="the family ID, a 32-bit number")
    parser.add_argument("hex", help="the Intel HEX file to read")
    parser.add_argument("uf2", help="the UF2 file to write")
    args = parser.parse_args()
    try:
        family = parse_family(args.family)
        write_output(args.uf2, generate_uf2(read_hex(args.hex), family))
    except Uf2Error as e:
        print(e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
