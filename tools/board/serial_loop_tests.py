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
Tests a serial port of a board with a wire from its TX pin to its RX pin. Run by
tools/board_run.py with a log port, on the firmware
out/driver-tests/<board>/flash.hex, that of the nRF52840-DK in
nrf52840-dk-loop/. src/target/driver_test/<board>/boot.nfnet names the pins.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import serial_port  # noqa: E402
from serial_port import FULL, INVERTED_RX, INVERTED_TX, RECEIVE, SEND  # noqa: E402


class LoopTest(serial_port.SerialTest):
    """The port with a wire from TX to RX."""

    PORT = "loop"

    def test_full_rate(self):
        # Also the rate of CRSF, which this computer does not have
        for rate in sorted({*serial_port.RATES, 420000}):
            with self.subTest(rate=rate):
                count = serial_port.transfer_bytes(rate)
                res = self.run_module(SEND | RECEIVE, rate, count)
                self.assertEqual(res["status"], 0)
                self.check_received(res, count)
                self.assertEqual(res["sent"], count)
                if rate <= self.board.both_rate:
                    self.check_sent(res, count, rate)

    def test_full_read(self):
        self.check_full_read(self.run_module(SEND | RECEIVE | FULL, 115200, serial_port.FULL_BYTES))

    def test_inverted(self):
        """A port that inverts works with both levels inverted, and with one does not. Another one stays at normal
        levels, with a warning."""
        if not self.board.hardware:
            self.skipTest("A terminal has no levels")
        for flags in (INVERTED_TX | INVERTED_RX, INVERTED_TX, INVERTED_RX):
            with self.subTest(flags=flags):
                self.log.clear()
                res = self.run_module(SEND | RECEIVE, 115200, 2000, flags=flags)
                self.assertEqual(res["status"], 0)
                warned = self.log.wait(lambda text: "[uart warning]: No inversion" in text, 1)
                self.assertNotEqual(warned, self.board.inverts, "Warning in the log")
                if self.board.inverts and flags != INVERTED_TX | INVERTED_RX:
                    self.assertNotEqual((res["received"], res["wrong"]), (2000, -1), "Level not inverted")
                else:
                    self.check_received(res, 2000)


if __name__ == "__main__":
    unittest.main()
