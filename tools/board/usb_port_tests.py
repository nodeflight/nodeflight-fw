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
Tests a serial port over USB with a known sequence of bytes. Run by
tools/board_run.py with a log port, on the firmware
out/driver-tests/<board>-usb/flash.hex. There, the USB port that has the log in
the other images is the one under test.
"""

import os
import sys
import termios
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import driver_test  # noqa: E402
import nfcp_check  # noqa: E402
import serial_port  # noqa: E402
from serial_port import DELIMITER, RECEIVE, SEND  # noqa: E402

COUNT = 1000000
# The buffer of a closed port, USB_VCP_TX_BUF_SIZE of usb_vcp.h
KEPT = 4096
# Milliseconds of a write that finds no room, USB_VCP_TX_TIMEOUT_MS of usb_vcp.c, and of the end of a run that waits for
# the port, TEST_SERIAL_DRAIN_MS of test_serial.c
WRITE_WAIT = 100
DRAIN = 2000


class PortTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.native = device.board() == "native"
        # A terminal, which is slow
        cls.count = 20000 if cls.native else COUNT
        link = device.connect()
        cls.addClassCleanup(link.close)
        cls.module = driver_test.Module(link, "line" if cls.native else "port", serial_port.OUTPUTS)

    def run_module(self, mode, count, flags=0, wait=0, when_ready=None):
        res = self.module.run(30, when_ready, mode=mode, rate=115200, bytes=count, flags=flags, wait=wait)
        rate = max(res["sent"], res["received"]) / max(res["time_us"], 1) * 1000
        print(f"{self.id().rpartition('.')[2]}: {res['sent']} bytes sent, {res['received']} received in "
              f"{res['time_us']} us, {rate:.0f} KB/s", flush=True)
        self.assertEqual(res["status"], 0)
        return res

    def transfer(self, mode, count, flags=0, wait=0):
        """One run with all bytes complete and in order."""
        pattern = serial_port.pattern(count)
        line = driver_test.Line(device.log_port(), None)
        try:
            res = self.run_module(mode, count, flags, wait, (lambda: line.send(pattern)) if mode & RECEIVE else None)
            got = line.wait_received(count if mode & SEND else 0, 1)
        finally:
            line.close()
        self.assertIsNone(serial_port.first_difference(got, pattern if mode & SEND else b""))
        if mode & RECEIVE:
            self.assertEqual((res["received"], res["wrong"]), (count, -1), "(bytes, first wrong one)")
        return res

    # @verifies nffwtgt-drv-6@1
    def test_send(self):
        self.transfer(SEND, self.count)

    # @verifies nffwtgt-drv-6@1
    def test_receive(self):
        self.transfer(RECEIVE, self.count)

    # @verifies nffwtgt-drv-6@1
    def test_both_directions(self):
        self.transfer(SEND | RECEIVE, self.count)

    # @verifies nffwtgt-drv-6@1
    def test_slow_reader(self):
        """USB holds the sender back until the board reads, so nothing is lost."""
        self.transfer(RECEIVE, 20000, wait=1000)

    def test_delimiter(self):
        res = self.transfer(SEND | RECEIVE, 20000, flags=DELIMITER)
        self.assertEqual(res["bad_reads"], 0, "Reads that went on after a delimiter")

    # @verifies nffwtgt-drv-6@1
    def test_not_read(self):
        """A write to a full port ends with an error, and the bytes before it arrive later."""
        if self.native:
            self.skipTest("Writes to a terminal wait without an end")
        port = nfcp_check.Port(device.log_port(), None)
        try:
            res = self.run_module(SEND, COUNT)
            got = bytearray()
            while data := port.read(0.3):
                got += data
        finally:
            port.close()
        self.assertLess(res["sent"], COUNT, "The port was never full")
        self.assertGreaterEqual(res["time_us"], WRITE_WAIT * 1000)
        # The buffers fill in much less than the last second
        self.assertLess(res["time_us"], (WRITE_WAIT + DRAIN + 1000) * 1000)
        self.assertIsNone(serial_port.first_difference(got, serial_port.pattern(res["sent"])))

    def test_closed(self):
        """Without a terminal, no write waits, and the next terminal gets the newest bytes."""
        if self.native:
            self.skipTest("A terminal is always open")
        count = 20000
        port = nfcp_check.Port(device.log_port(), None)
        try:
            # Linux takes DTR back at the close only with HUPCL, which Port clears. A terminal has it by default
            attr = termios.tcgetattr(port.fd)
            attr[2] |= termios.HUPCL
            termios.tcsetattr(port.fd, termios.TCSANOW, attr)
        finally:
            port.close()
        res = self.run_module(SEND, count)
        self.assertEqual(res["sent"], count)
        self.assertLess(res["write_us"], WRITE_WAIT * 1000 / 2)
        port = nfcp_check.Port(device.log_port(), None)
        try:
            got = bytearray()
            end = time.monotonic() + 2
            while len(got) < KEPT and time.monotonic() < end:
                got += port.read(0.1)
            got += port.read(0.1)
        finally:
            port.close()
        self.assertIsNone(serial_port.first_difference(got, serial_port.pattern(count)[-KEPT:]))


if __name__ == "__main__":
    unittest.main()
