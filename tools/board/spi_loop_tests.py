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
Tests an SPI bus with a wire from MOSI to MISO, and one with nothing on MISO, as
without the device. Run by tools/board_run.py on the firmware
out/driver-tests/<board>/flash.hex.
src/target/driver_test/<board>/boot.nfnet names the pins.

The loop does not show the edge of the clock: the sender and the receiver use the
same one.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spi_bus  # noqa: E402
from spi_bus import (
    FROM_FLASH, FROM_NONE, FROM_RAM, KEEP, KEEP_RELEASE, LONG, MODES, NOTHING, OFF, ONES, RELEASE, SENT)  # noqa: E402


LOOP, OPEN = "spi_loop", "spi_open"

# More bytes than the DMA of each chip counts
MANY = 70000


class LoopTest(spi_bus.SpiTest):
    def test_sequence(self):
        for name, mode in MODES.items():
            for count in (1, 2, 3, 255, LONG):
                with self.subTest(mode=name, bytes=count):
                    self.check(self.transfer(LOOP, mode=mode, bytes=count))

    def test_from_flash(self):
        self.check(self.transfer(LOOP, bytes=256, source=FROM_FLASH))

    def test_one_direction(self):
        """Without a send buffer the bus sends 0xff, without a receive buffer it drops the bytes."""
        for count in (1, 255, MANY):
            for source, expect in ((FROM_NONE, ONES), (FROM_RAM, NOTHING), (FROM_NONE, NOTHING)):
                with self.subTest(bytes=count, source=source, expect=expect):
                    self.check(self.transfer(LOOP, bytes=count, rate=4000000, source=source, expect=expect))

    def test_chip_select(self):
        for select, level in ((RELEASE, 1), (KEEP, 0), (KEEP_RELEASE, 1), (OFF, 1)):
            with self.subTest(select=select):
                res = self.transfer(LOOP, select=select, expect=SENT)
                self.check(res)
                self.assertEqual(res["cs_level"], level)

    def test_rate(self):
        """The clock is not above the permitted rate, and at least 45 % of it or of the fastest one."""
        if self.fastest is None:
            self.skipTest("Bus without a clock")
        for rate in (500000, 1000000, 4000000, 8000000, 20000000):
            with self.subTest(rate=rate):
                res = self.transfer(LOOP, rate=rate, bytes=LONG)
                self.check(res)
                measured = LONG * 8e6 / res["time_us"]
                self.assertLessEqual(measured, rate)
                # The dividers are powers of 2, so the clock can be just above half of the rate. The time has the
                # start and the end of the transfer too
                self.assertGreaterEqual(measured, 0.45 * min(rate, self.fastest))

    def test_rate_too_low(self):
        """A rate that the bus does not have is refused, or the clock is not above it."""
        if self.fastest is None:
            self.skipTest("Bus without a clock")
        res = self.transfer(LOOP, rate=100000, bytes=LONG)
        if res["status"] == 0:
            self.assertLessEqual(LONG * 8e6 / res["time_us"], 100000, "Clock above the permitted rate")

    def test_longest_with_device(self):
        self.check_longest(LOOP, SENT)

    def test_longest_without_device(self):
        """MISO has a pull-up, so a bus without a device reads 0xff."""
        self.check_longest(OPEN, ONES)


if __name__ == "__main__":
    unittest.main()
