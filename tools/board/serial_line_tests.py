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
Tests the serial port of a board that goes to this computer, which has a clock of
its own. Run by tools/board_run.py with a log port and a debug port, on the
firmware out/driver-tests/<board>/flash.hex.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import driver_test  # noqa: E402
import serial_port  # noqa: E402
from serial_port import DELIMITER, FULL, RECEIVE, SEND, WAKE_ON_IDLE  # noqa: E402


class LineTest(serial_port.SerialTest):
    """The port to this computer."""

    PORT = "line"

    def transfer(self, mode, rate, count=None, flags=0, line_rate=None, wait=0):
        """One run with this computer at the other end. Returns the outputs and what has arrived here."""
        count = count or serial_port.transfer_bytes(rate)
        line = driver_test.Line(device.debug_port(), line_rate or rate)
        try:
            res = self.run_module(mode, rate, count, flags, wait,
                                  (lambda: line.send(serial_port.pattern(count))) if mode & RECEIVE else None)
            return res, line.wait_received(count if mode & SEND else 0, 1)
        finally:
            line.close()

    def check_both(self, res, got, count):
        self.assertIsNone(serial_port.first_difference(got, serial_port.pattern(count)))
        self.check_received(res, count)

    # @verifies nffwtgt-drv-6@1
    def test_send(self):
        for rate in serial_port.RATES:
            with self.subTest(rate=rate):
                res, got = self.transfer(SEND, rate)
                self.assertEqual(res["status"], 0)
                self.assertIsNone(serial_port.first_difference(got, serial_port.pattern(serial_port.transfer_bytes(rate))))
                self.check_sent(res, serial_port.transfer_bytes(rate), rate)

    # @verifies nffwtgt-drv-6@1
    def test_receive(self):
        for rate in serial_port.RATES:
            with self.subTest(rate=rate):
                res, got = self.transfer(RECEIVE, rate)
                self.assertEqual((res["status"], res["sent"], got), (0, 0, b""))
                self.check_received(res, serial_port.transfer_bytes(rate))

    # @verifies nffwtgt-drv-6@1
    def test_both_directions(self):
        for rate in serial_port.RATES:
            with self.subTest(rate=rate):
                res, got = self.transfer(SEND | RECEIVE, rate)
                self.check_both(res, got, serial_port.transfer_bytes(rate))

    # @verifies nffwtgt-drv-6@1
    def test_slow_reader(self):
        if not self.board.hardware:
            self.skipTest("A terminal loses nothing")
        count = 2000
        self.log.clear()
        res, _ = self.transfer(RECEIVE, 115200, count, wait=1000)
        self.assertEqual(res["wrong"], -1, "The bytes before the loss are not the oldest ones in order")
        self.assertGreater(res["received"], 0)
        self.assertLess(res["received"], count, "No loss")
        # The log reports a fault at once and then every 10 s
        lost = count - res["received"]
        self.log.wait(lambda text: driver_test.fault_count(text, "serial.lost", self.uart) >= lost, 12)
        self.assertEqual(driver_test.fault_count(self.log.read(), "serial.lost", self.uart), lost)

    def test_full_read(self):
        # The bytes take 45 ms, and the wait has room for the start of this computer
        res, _ = self.transfer(RECEIVE | FULL, 115200, serial_port.FULL_BYTES, wait=1000)
        self.check_full_read(res)

    def test_delimiter(self):
        res, got = self.transfer(SEND | RECEIVE, 115200, flags=DELIMITER)
        self.assertEqual(res["bad_reads"], 0, "Reads that went on after a delimiter")
        self.check_both(res, got, serial_port.transfer_bytes(115200))

    def test_wake_on_idle(self):
        res, got = self.transfer(SEND | RECEIVE, 115200, flags=WAKE_ON_IDLE)
        self.check_both(res, got, serial_port.transfer_bytes(115200))

    def test_rate_out_of_range(self):
        for rate in (0, 100, 2000000000):
            with self.subTest(rate=rate):
                res, _ = self.transfer(SEND | RECEIVE, 115200)
                self.assertEqual(res["status"], 0)
                self.log.clear()
                res, got = self.transfer(SEND | RECEIVE, rate, 2000, line_rate=115200)
                self.assertEqual(res["status"], -1)
                self.assertTrue(self.log.wait(lambda text: f"Baud rate {rate} out of range" in text, 1), "No error")
                # It works on at the rate before
                self.check_both(res, got, 2000)


if __name__ == "__main__":
    unittest.main()
