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
What the scripts spi_*_tests.py share: a case that runs the module test_spi on a
bus of the board.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import driver_test  # noqa: E402

OUTPUTS = ("done", "status", "failed", "wrong", "beyond", "second", "changes", "cs_level", "time_us", "longest_us")

# if_spi_mode_t of core/interface_types.h
MODES = {"leading, high": 0, "leading, low": 1, "trailing, high": 2, "trailing, low": 3}
# The parameters source, expect and select of test_spi.c
FROM_NONE, FROM_RAM, FROM_FLASH = 0, 1, 2
NOTHING, SENT, ONES, ANYTHING = 0, 1, 2, 3
RELEASE, KEEP, OFF, KEEP_RELEASE = 0, 1, 2, 3

# Bytes of a transfer that shows the clock rate
LONG = 4096
# What a transfer may take longer than its clocks, in us: nffwtgt-drv-3
LIMIT = 100

# The fastest clock of the bus under test, in Hz. The terminal of the native program has no clock
FASTEST = {"nucleo-f746zg": 27000000, "nucleo-f722ze": 54000000, "nrf52840-dk": 8000000, "native": None}


class SpiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fastest = FASTEST[device.board()]
        cls.link = device.connect()
        cls.addClassCleanup(cls.link.close)

    def transfer(self, bus, count=1, **params):
        """Makes transfers on the bus `bus`, and returns the outputs."""
        values = {"mode": 3, "rate": 1000000, "bytes": 16, "source": FROM_RAM, "first": -1, "expect": SENT,
                  "select": RELEASE, "count": count} | params
        # At 100 kHz, below each rate of the cases but one
        timeout = values["bytes"] * 8 * count / 100000 + 5
        res = driver_test.Module(self.link, bus, OUTPUTS).run(timeout, **values)
        print(f"{self.id().rpartition('.')[2]}, {bus}, {values['rate']} Hz: {count} x {values['bytes']} bytes in "
              f"{res['time_us']} us, longest {res['longest_us']} us", flush=True)
        return res

    def check(self, res):
        self.assertEqual((res["status"], res["failed"]), (0, 0), "(configuration, failed transfers)")
        self.assertEqual((res["wrong"], res["beyond"]), (-1, 0), "(first wrong byte, bytes after the end)")

    def check_longest(self, bus, expect):
        """No one of 1000 short transfers takes longer than its clocks and LIMIT."""
        res = self.transfer(bus, count=1000, expect=expect)
        self.check(res)
        if self.fastest is None:
            return
        # The time of a byte, from a transfer in which all else is small
        byte_us = self.transfer(bus, bytes=LONG, source=FROM_NONE, expect=NOTHING)["time_us"] / LONG
        print(f"{self.id().rpartition('.')[2]}, {bus}: longest transfer {res['longest_us'] - 16 * byte_us:.0f} us more "
              f"than its clocks, limit {LIMIT} us", flush=True)
        self.assertLessEqual(res["longest_us"], 16 * byte_us + LIMIT)
