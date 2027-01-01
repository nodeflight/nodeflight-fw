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
Tests for flash_stm32.py: the check of image and target, and the errors of a
run against a stand-in for openocd. The records of the image are covered by
flash_nrf52_tests.py.

Run with:
    python3 -I tools/flash_stm32_tests.py
"""

import contextlib
import io
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import flash_stm32 as fs  # noqa: E402


def record(kind: int, address: int, payload: bytes) -> str:
    """Returns a record of an Intel HEX file."""
    data = bytes([len(payload)]) + address.to_bytes(2, "big") + bytes([kind]) + payload
    return ":" + (data + bytes([-sum(data) & 0xFF])).hex().upper() + "\n"


def image(address: int) -> str:
    """Returns an Intel HEX file with 16 bytes at the address."""
    text = record(4, 0, (address >> 16).to_bytes(2, "big"))
    return text + record(0, address & 0xFFFF, bytes(range(16))) + record(1, 0, b"")


GOOD = image(0x08000000)


class FlashTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.dir = directory.name
        self.hex = os.path.join(self.dir, "flash.hex")
        self.calls = os.path.join(self.dir, "calls")

    def run_tool(self, text: str, target: str = "stm32f722xe", serial: str = "", output: str = "", code: int = 0) -> str:
        """Runs flash() on the image `text` and returns its error, or an empty string.

        The stand-in for openocd writes its arguments to a file, prints `output` and exits with `code`.
        """
        with open(self.hex, "w", encoding="ascii") as file:
            file.write(text)
        stub = os.path.join(self.dir, "openocd")
        with open(stub, "w", encoding="ascii") as file:
            file.write(f"#!/bin/sh\nprintf '%s\\n' \"$@\" > {self.calls}\necho '{output}' >&2\nexit {code}\n")
        os.chmod(stub, 0o755)
        with mock.patch.dict(os.environ, {"PATH": self.dir}), contextlib.redirect_stderr(io.StringIO()):
            try:
                fs.flash(target, self.hex, serial)
            except fs.FlashError as error:
                return str(error)
        return ""

    def arguments(self) -> list[str]:
        with open(self.calls, encoding="ascii") as file:
            return file.read().splitlines()

    def test_image_in_flash(self):
        self.assertEqual(self.run_tool(GOOD), "")
        self.assertIn("interface/stlink.cfg", self.arguments())
        self.assertIn("target/stm32f7x.cfg", self.arguments())
        self.assertIn("set dev_id 0x452", self.arguments())
        self.assertNotIn("adapter serial", "\n".join(self.arguments()))

    def test_image_outside_flash(self):
        # An address in the ITCM, the option bytes of the F4 and of the F7, and the RAM
        for address in (0x00000000, 0x1FFFC000, 0x1FFF0000, 0x20000000):
            with self.subTest(address=hex(address)):
                self.assertIn("[image error]: Data outside flash", self.run_tool(image(address)))
                self.assertFalse(os.path.exists(self.calls))

    def test_target(self):
        self.assertEqual(self.run_tool(GOOD, target="stm32f405xg"), "")
        self.assertIn("target/stm32f4x.cfg", self.arguments())
        self.assertEqual(self.run_tool(GOOD, target="stm32f103xb"), "[usage error]: Unknown target stm32f103xb")

    def test_serial(self):
        self.assertEqual(self.run_tool(GOOD, serial="0672FF32"), "")
        self.assertIn("adapter serial 0672FF32", self.arguments())
        self.assertIn("[usage error]: Invalid ST_SERIAL", self.run_tool(GOOD, serial="1; exit"))

    def test_speed(self):
        """OpenOCD sets a clock of its own in each reset."""
        self.run_tool(GOOD)
        self.assertNotIn("adapter speed", "\n".join(self.arguments()))
        with mock.patch.dict(os.environ, {"PATH": self.dir}), contextlib.redirect_stderr(io.StringIO()):
            fs.flash("stm32f746xg", self.hex, "", 950)
        self.assertIn("stm32f7x.cpu configure -event reset-start { adapter speed 950 }", self.arguments())

    def test_read(self):
        """The firmware runs on, and another chip is refused before the access."""
        self.run_tool(GOOD)
        with mock.patch.dict(os.environ, {"PATH": self.dir}), contextlib.redirect_stderr(io.StringIO()):
            fs.read("stm32f746xg", {"/a.bin": (0x08000000, 0x100000)}, "AB")
        text = "\n".join(self.arguments())
        self.assertIn("dump_image {/a.bin} 0x8000000 0x100000}", text)
        self.assertNotRegex(text, r"(?m)^\s*(reset|reset_config|halt|flash)\b")
        self.assertLess(text.index("$dev_id"), text.index("eval $dump"))

    def test_openocd_errors(self):
        for output, error in (
            ("Error: open failed", "[probe error]: Missing ST-LINK"),
            ("[chip error]: Invalid chip for target", "[chip error]: Invalid chip for target"),
            ("Error: other", "[tool error]: Cannot flash, openocd exit code 1"),
        ):
            with self.subTest(output=output):
                self.assertEqual(self.run_tool(GOOD, output=output, code=1), error)

    def test_registers_of_failed_write(self):
        """Shown before OpenOCD ends, and without an access after them."""
        write, rest = fs.FLASH.split("write_image", 1)
        self.assertNotIn("show FLASH", write)
        shown = rest.index("show FLASH_SR 0x40023c0c"), rest.index("show FLASH_CR 0x40023c10")
        self.assertLess(max(shown), rest.index("Cannot write image"))

    def test_chip_checked_before_write(self):
        self.assertNotIn("mass_erase", fs.FLASH)
        self.assertLess(fs.FLASH.index("$dev_id"), fs.FLASH.index("write_image"))

    def test_wait_before_erase(self):
        """The chip ID is read after the wait, and a failed read ends the run."""
        steps = ["reset halt", "sleep 2000 busy", "read_memory 0xe0042000", "nothing erased", "write_image"]
        places = [fs.FLASH.index(step) for step in steps]
        self.assertEqual(places, sorted(places))


if __name__ == "__main__":
    unittest.main()
