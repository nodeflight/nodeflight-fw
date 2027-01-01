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
Tests for flash_nrf52.py: the check of the image, and the errors of a run
against a stand-in for openocd.

Run with:
    python3 -I tools/flash_nrf52_tests.py
"""

import contextlib
import io
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash_nrf52 as fn  # noqa: E402


def record(kind: int, address: int, payload: bytes) -> str:
    """Returns a record of an Intel HEX file."""
    data = bytes([len(payload)]) + address.to_bytes(2, "big") + bytes([kind]) + payload
    return ":" + (data + bytes([-sum(data) & 0xFF])).hex().upper() + "\n"


def image(*addresses: int) -> str:
    """Returns an Intel HEX file with 16 bytes at each address."""
    text = ""
    for address in addresses:
        text += record(4, 0, (address >> 16).to_bytes(2, "big"))
        text += record(0, address & 0xFFFF, bytes(range(16)))
    return text + record(1, 0, b"")


class FlashTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.dir = directory.name
        self.hex = os.path.join(self.dir, "flash.hex")
        self.calls = os.path.join(self.dir, "calls")

    def run_tool(self, text: str, output: str = "", code: int = 0, serial: str = "", openocd: bool = True) -> str:
        """Runs flash() on the image `text` and returns its error, or an empty string.

        The stand-in for openocd writes its arguments to a file, prints `output` and exits with `code`.
        """
        with open(self.hex, "w", encoding="ascii") as file:
            file.write(text)
        if openocd:
            stub = os.path.join(self.dir, "openocd")
            with open(stub, "w", encoding="ascii") as file:
                file.write(f"#!/bin/sh\nprintf '%s\\n' \"$@\" > {self.calls}\necho '{output}' >&2\nexit {code}\n")
            os.chmod(stub, 0o755)
        with mock.patch.dict(os.environ, {"PATH": self.dir}), contextlib.redirect_stderr(io.StringIO()):
            try:
                fn.flash(self.hex, serial)
            except fn.FlashError as error:
                return str(error)
        return ""

    def arguments(self) -> list[str]:
        with open(self.calls, encoding="ascii") as file:
            return file.read().splitlines()

    def test_image_in_flash(self):
        self.assertEqual(self.run_tool(image(0, 0xE0000, 0xFFFF0)), "")
        self.assertIn("interface/jlink.cfg", self.arguments())
        self.assertNotIn("adapter serial", "\n".join(self.arguments()))

    def test_image_outside_flash(self):
        for address in (0xFFFF8, 0x100000, 0x10001000, 0x100013F0, 0x20000000):
            with self.subTest(address=hex(address)):
                self.assertIn("[image error]: Data outside flash", self.run_tool(image(0, address)))
                self.assertFalse(os.path.exists(self.calls))

    def test_image_outside_flash_by_segment(self):
        text = record(2, 0, b"\xff\xff") + record(0, 0x0010, b"\x00") + record(1, 0, b"")
        self.assertIn("[image error]: Data outside flash at 0x00100000", self.run_tool(text))

    def test_image_invalid(self):
        good = image(0)
        for text in (good.replace("0F", "0E", 1), good + image(0), "abc\n", ":00\n"):
            with self.subTest(text=text):
                self.assertIn("[image error]: Invalid record", self.run_tool(text))
        for text in ("", record(1, 0, b""), record(0, 0, b"\x00")):
            with self.subTest(text=text):
                self.assertIn("[image error]: Incomplete image", self.run_tool(text))

    def test_serial(self):
        self.assertEqual(self.run_tool(image(0), serial="000123"), "")
        self.assertIn("adapter serial 123", self.arguments())
        self.assertIn("[usage error]: Invalid PROBE_SERIAL", self.run_tool(image(0), serial="1; exit"))

    def test_read(self):
        """The firmware runs on, and a protected chip is refused before the access."""
        self.run_tool(image(0))
        with mock.patch.dict(os.environ, {"PATH": self.dir}), contextlib.redirect_stderr(io.StringIO()):
            fn.read({"/a.bin": (0, 0x100000), "/b.bin": (0x10001000, 0x400)}, "5", 950)
        text = "\n".join(self.arguments())
        self.assertIn("dump_image {/a.bin} 0x0 0x100000}", text)
        self.assertIn("dump_image {/b.bin} 0x10001000 0x400}", text)
        self.assertIn("adapter speed 950\n", text)
        self.assertNotRegex(text, r"(?m)^\s*(reset|halt|flash|.*arp_waitstate)\b")
        self.assertLess(text.index("apreg 1 0x0c"), text.index("eval $dump"))

    def test_missing_openocd(self):
        self.assertEqual(self.run_tool(image(0), openocd=False), "[tool error]: Missing openocd")

    def test_openocd_errors(self):
        several = "[probe error]: Several J-Links, select one with PROBE_SERIAL"
        for output, error in (
            ("Error: Multiple devices found, specify the desired device", several),
            ("Error: No J-Link device found", "[probe error]: Missing J-Link"),
            ("[protection error]: Protected chip", "[protection error]: Protected chip"),
            ("Error: other", "[tool error]: Cannot flash, openocd exit code 1"),
        ):
            with self.subTest(output=output):
                self.assertEqual(self.run_tool(image(0), output=output, code=1), error)

    def test_watchdog(self):
        """The first page goes before the reset by the pin, and the image is written only after the watchdog has stopped."""
        self.run_tool(image(0))
        text = "\n".join(self.arguments())
        order = ["apreg 1 0x0c", "if {$running}", "        halt", "flash erase_sector 0 0 0", "adapter assert srst",
                 "reset_config none", "[watchdog error]", "reset halt", "flash write_image"]
        places = [text.index(part) for part in order]
        self.assertEqual(places, sorted(places))

    def test_no_forbidden_command(self):
        text = "\n".join(fn.openocd_args("", 0, fn.STOP_WATCHDOG + fn.FLASH + fn.READ))
        for word in ("mass_erase", "nrf52_recover", "0x10001"):
            self.assertNotIn(word, text)
        self.assertLess(text.index("apreg 1 0x0c"), text.index("arp_examine"))


if __name__ == "__main__":
    unittest.main()
