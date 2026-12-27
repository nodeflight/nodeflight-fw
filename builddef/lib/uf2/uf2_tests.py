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

"""
Tests for uf2.py: the parser of Intel HEX, the blocks of the UF2 file, and the
errors of the program.

Run with:
    python3 builddef/lib/uf2/uf2_tests.py
"""

import os
import struct
import subprocess
import sys
import tempfile
import unittest

import uf2

FAMILY = 0x12345678
END = ":00000001FF"


def record(kind: int, address: int, data: bytes) -> str:
    """Returns a record of Intel HEX, with its checksum."""
    body = bytes([len(data)]) + address.to_bytes(2, "big") + bytes([kind]) + data
    return ":" + (body + bytes([-sum(body) & 0xFF])).hex().upper()


def linear(address: int, data: bytes) -> list:
    """Returns the records of data at a 32-bit address, 16 bytes each."""
    out = []
    for i in range(0, len(data), 16):
        at = address + i
        out.append(record(4, 0, (at >> 16).to_bytes(2, "big")))
        out.append(record(0, at & 0xFFFF, data[i:i + 16]))
    return out


def text(*records: str) -> str:
    return "\n".join(records) + "\n"


def convert(*records: str) -> list:
    """Returns the blocks of the records as (address, payload), after a check of all that is the same in every block."""
    content = uf2.generate_uf2(uf2.parse_hex("t.hex", text(*records, END)), FAMILY)
    assert len(content) % 512 == 0
    count = len(content) // 512
    blocks = []
    for number in range(count):
        block = content[number * 512:(number + 1) * 512]
        head = struct.unpack("<8I", block[:32])
        address = head[3]
        assert head == (0x0A324655, 0x9E5D5157, 0x2000, address, 256, number, count, FAMILY), head
        assert address % 256 == 0, hex(address)
        assert block[288:508] == bytes(220)
        assert block[508:] == bytes.fromhex("306fb10a")
        blocks.append((address, block[32:288]))
    return blocks


class TestBlocks(unittest.TestCase):

    def test_layout(self):
        content = uf2.generate_uf2({0x10000000 + i: i for i in range(256)}, 0x89ABCDEF)
        self.assertEqual(content[:32].hex(),
                         "5546320a" "57515d9e" "00200000" "00000010" "00010000" "00000000" "01000000" "efcdab89")
        self.assertEqual(content[32:288], bytes(range(256)))
        self.assertEqual(content[288:508], bytes(220))
        self.assertEqual(content[508:].hex(), "306fb10a")
        self.assertEqual(len(content), 512)

    def test_pages(self):
        data = bytes(i * 7 & 0xFF for i in range(1024))
        self.assertEqual(convert(*linear(0x10000000, data)),
                         [(0x10000000 + i, data[i:i + 256]) for i in range(0, 1024, 256)])

    def test_gap(self):
        # A gap within a flash sector of 4K, and one across sectors
        blocks = convert(*linear(0x10000000, b"\x01" * 256), *linear(0x10000300, b"\x02" * 256),
                         *linear(0x101E0000, b"\x03" * 256))
        self.assertEqual(blocks, [(0x10000000, b"\x01" * 256), (0x10000300, b"\x02" * 256),
                                  (0x101E0000, b"\x03" * 256)])

    def test_unaligned_start(self):
        blocks = convert(*linear(0x100001F0, b"\x11" * 272))
        self.assertEqual(blocks, [(0x10000100, b"\xff" * 240 + b"\x11" * 16), (0x10000200, b"\x11" * 256)])

    def test_unaligned_end(self):
        blocks = convert(*linear(0x10000100, b"\x22" * 257))
        self.assertEqual(blocks, [(0x10000100, b"\x22" * 256), (0x10000200, b"\x22" + b"\xff" * 255)])

    def test_two_ranges_in_one_page(self):
        blocks = convert(*linear(0x10000010, b"\x33" * 8), *linear(0x100000F8, b"\x44" * 8))
        self.assertEqual(blocks, [
            (0x10000000, b"\xff" * 16 + b"\x33" * 8 + b"\xff" * 224 + b"\x44" * 8),
        ])

    def test_order(self):
        blocks = convert(*linear(0x10000200, b"\x02"), *linear(0x10000000, b"\x00"), *linear(0x10000100, b"\x01"))
        self.assertEqual([(a, p[0]) for a, p in blocks], [(0x10000000, 0), (0x10000100, 1), (0x10000200, 2)])


class TestHex(unittest.TestCase):

    def parse(self, *records: str) -> dict:
        return uf2.parse_hex("t.hex", text(*records))

    def test_addresses(self):
        self.assertEqual(self.parse(record(0, 0x1234, b"\x01"), END), {0x1234: 1})
        self.assertEqual(self.parse(record(2, 0, b"\x12\x34"), record(0, 0x0010, b"\x01"), END), {0x12350: 1})
        self.assertEqual(self.parse(record(4, 0, b"\x10\x1e"), record(0, 0x0010, b"\x01"), END), {0x101E0010: 1})
        # Each replaces the one before
        self.assertEqual(
            self.parse(record(4, 0, b"\x10\x00"), record(0, 0, b"\x01"), record(2, 0, b"\x10\x00"),
                       record(0, 0, b"\x02"), record(4, 0, b"\x00\x02"), record(0, 0, b"\x03"), END),
            {0x10000000: 1, 0x10000: 2, 0x20000: 3})
        # A linear address goes on past 64K, to the last address of 32 bits
        self.assertEqual(self.parse(record(4, 0, b"\x10\x00"), record(0, 0xFFFF, b"\x01\x02"), END),
                         {0x1000FFFF: 1, 0x10010000: 2})
        self.assertEqual(self.parse(record(4, 0, b"\xff\xff"), record(0, 0xFFFF, b"\x01"), END), {0xFFFFFFFF: 1})

    def test_start_address_ignored(self):
        self.assertEqual(self.parse(record(3, 0, bytes(4)), record(0, 0, b"\x01"), record(5, 0, b"\x10\0\0\0"), END),
                         {0: 1})

    def test_lines(self):
        self.assertEqual(uf2.parse_hex("t.hex", record(0, 0, b"\xab").lower() + "\r\n\r\n" + END), {0: 0xAB})

    def test_errors(self):
        data = record(0, 0, b"\x01\x02")
        cases = [
            ([data[:-2] + "00", END], "t.hex:1: Invalid checksum"),
            ([data, ":0000000100"], "t.hex:2: Invalid checksum"),
            ([":03" + data[3:], END], "t.hex:1: Invalid record length"),
            ([":01" + data[3:], END], "t.hex:1: Invalid record length"),
            ([":00000001"], "t.hex:1: Invalid record length"),
            ([data[:-1], END], "t.hex:1: Invalid record, expected ':' and pairs of hexadecimal digits"),
            ([data[1:], END], "t.hex:1: Invalid record, expected ':' and pairs of hexadecimal digits"),
            ([":0G", END], "t.hex:1: Invalid record, expected ':' and pairs of hexadecimal digits"),
            ([data, record(6, 0, b""), END], "t.hex:2: Unknown record type 06"),
            ([record(1, 0, b"\x00")], "t.hex:1: Invalid data length 1 of record type 01"),
            ([record(2, 0, b"\x00"), END], "t.hex:1: Invalid data length 1 of record type 02"),
            ([record(3, 0, b"\x00"), END], "t.hex:1: Invalid data length 1 of record type 03"),
            ([record(4, 0, b""), END], "t.hex:1: Invalid data length 0 of record type 04"),
            ([record(5, 0, b""), END], "t.hex:1: Invalid data length 0 of record type 05"),
            ([data], "t.hex: Missing end record"),
            ([""], "t.hex: Missing end record"),
            ([END], "t.hex: Missing data"),
            ([record(0, 0, b""), END], "t.hex: Missing data"),
            ([data, END, data], "t.hex:3: Unexpected record after end record"),
            ([data, record(0, 1, b"\x02"), END], "t.hex:2: Overlapping data at 0x00000001"),
            ([record(0, 0xFFFF, b"\x01\x02"), END], "t.hex:1: Invalid address 0x0000ffff, data beyond 0x10000"),
            ([record(2, 0, b"\x10\x00"), record(0, 0xFFFF, b"\x01\x02"), END],
             "t.hex:2: Invalid address 0x0001ffff, data beyond 0x20000"),
            ([record(4, 0, b"\xff\xff"), record(0, 0xFFFF, b"\x01\x02"), END],
             "t.hex:2: Invalid address 0xffffffff, data beyond 0x100000000"),
        ]
        for records, message in cases:
            with self.subTest(records=records):
                with self.assertRaises(uf2.Uf2Error) as ctx:
                    self.parse(*records)
                self.assertEqual(str(ctx.exception), "[uf2 error]: " + message)


class TestFamily(unittest.TestCase):

    def test_valid(self):
        for value, family in [("0x89abcdef", 0x89ABCDEF), ("0XFF", 255), ("0", 0), ("4294967295", 0xFFFFFFFF)]:
            self.assertEqual(uf2.parse_family(value), family)

    def test_invalid(self):
        for value in ["", "0x", "name", "89abcdef", "-1", "0x100000000", "4294967296", "1.5", "0x1_0", " 1"]:
            with self.subTest(value=value):
                with self.assertRaises(uf2.Uf2Error) as ctx:
                    uf2.parse_family(value)
                self.assertEqual(str(ctx.exception),
                                 f"[uf2 error]: Invalid family ID '{value}', expected 32-bit number")


class TestProgram(unittest.TestCase):

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.hex = os.path.join(self.dir, "in.hex")
        self.uf2 = os.path.join(self.dir, "out.uf2")

    def run_uf2(self, family: str, output: str) -> subprocess.CompletedProcess:
        return subprocess.run([sys.executable, uf2.__file__, "--family", family, self.hex, output],
                              capture_output=True, text=True, check=False)

    def write(self, content: bytes) -> None:
        with open(self.hex, "wb") as f:
            f.write(content)

    def test_writes_file(self):
        self.write(text(*linear(0x10000000, b"\x01"), END).encode())
        result = self.run_uf2("0x12345678", self.uf2)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, "", ""))
        with open(self.uf2, "rb") as f:
            self.assertEqual(f.read(), uf2.generate_uf2({0x10000000: 1}, FAMILY))
        self.assertEqual(sorted(os.listdir(self.dir)), ["in.hex", "out.uf2"])

    def check_error(self, result: subprocess.CompletedProcess, message: str) -> None:
        self.assertEqual((result.returncode, result.stdout, result.stderr), (1, "", f"[uf2 error]: {message}\n"))
        self.assertLessEqual(set(os.listdir(self.dir)), {"in.hex"})

    def test_errors_leave_no_output(self):
        self.check_error(self.run_uf2("1", self.uf2), f"Cannot read {self.hex}: No such file or directory")
        self.write(b"")
        self.check_error(self.run_uf2("1", self.uf2), f"{self.hex}: Missing end record")
        self.write(b":\xff\n")
        self.check_error(self.run_uf2("1", self.uf2), f"{self.hex}: Invalid character, expected ASCII")
        self.write(text(record(0, 0, b"\x01"), END).encode())
        self.check_error(self.run_uf2("x", self.uf2), "Invalid family ID 'x', expected 32-bit number")
        missing = os.path.join(self.dir, "missing", "out.uf2")
        self.check_error(self.run_uf2("1", missing), f"Cannot write {missing}: No such file or directory")


if __name__ == "__main__":
    unittest.main()
