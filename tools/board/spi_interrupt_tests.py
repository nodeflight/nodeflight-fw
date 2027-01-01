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
Tests an SPI bus that transfers by interrupt, with a wire from MOSI to MISO. Run
by tools/board_run.py on the firmware
out/driver-tests/nucleo-f746zg-interrupt/flash.hex.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spi_bus  # noqa: E402
from spi_bus import FROM_NONE, LONG, MODES, NOTHING, ONES, SENT  # noqa: E402


LOOP = "spi_loop"


class InterruptTest(spi_bus.SpiTest):
    def test_sequence(self):
        for name, mode in MODES.items():
            for count in (1, 2, 3, 255, LONG):
                with self.subTest(mode=name, bytes=count):
                    self.check(self.transfer(LOOP, mode=mode, bytes=count))

    def test_one_direction(self):
        for source, expect in ((FROM_NONE, ONES), (spi_bus.FROM_RAM, NOTHING), (FROM_NONE, NOTHING)):
            with self.subTest(source=source, expect=expect):
                self.check(self.transfer(LOOP, bytes=255, source=source, expect=expect))

    def test_fast(self):
        """At a rate that the interrupt cannot follow, a transfer reports an error, and no wrong data without one."""
        for rate in (4000000, 8000000, 20000000):
            with self.subTest(rate=rate):
                res = self.transfer(LOOP, count=100, rate=rate, bytes=255)
                print(f"{rate} Hz: {res['failed']} of 100 transfers failed", flush=True)
                self.assertEqual((res["status"], res["wrong"], res["beyond"]), (0, -1, 0))
                # The bus works after an error
                self.check(self.transfer(LOOP))

    def test_longest(self):
        self.check_longest(LOOP, SENT)


if __name__ == "__main__":
    unittest.main()
