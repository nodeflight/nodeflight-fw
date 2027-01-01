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
Reads the MPU6500 of the NUCLEO-F722ZE over its SPI bus, which transfers by
interrupt. The sensor samples on the trailing edge of a clock that rests high, or
on the leading edge of one that rests low. Run by tools/board_run.py on the
firmware out/driver-tests/nucleo-f722ze/flash.hex.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spi_bus  # noqa: E402
from spi_bus import ANYTHING, MODES  # noqa: E402


# The register WHO_AM_I, read, and the values of the sensors that motion_mpu6500 takes
WHO_AM_I = 0x80 | 117
VALUES = (0x70, 0x71, 0x73)


class SensorTest(spi_bus.SpiTest):
    def test_who_am_i(self):
        for name in ("trailing, high", "leading, low"):
            with self.subTest(mode=name):
                res = self.transfer("spi_sensor", count=1000, mode=MODES[name], bytes=2, first=WHO_AM_I, expect=ANYTHING)
                self.check(res)
                self.assertIn(res["second"], VALUES)
                self.assertEqual(res["changes"], 0)


if __name__ == "__main__":
    unittest.main()
