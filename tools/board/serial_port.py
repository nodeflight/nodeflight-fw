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
What serial_line_tests.py and serial_loop_tests.py share: the serial ports of
each board, and a case that runs the module test_serial on one of them.
"""

import os
import sys
import unittest
from dataclasses import dataclass

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import driver_test  # noqa: E402

OUTPUTS = ("ready", "done", "status", "sent", "received", "wrong", "bad_reads", "time_us", "write_us", "read_us")

SEND, RECEIVE, FULL = 1, 2, 4
# Bytes that the buffer of the module holds: one slot of its 512 stays free
FULL_BYTES = 511
# IF_SERIAL_* of core/interface_types.h
INVERTED_TX, INVERTED_RX, DELIMITER, WAKE_ON_IDLE = 1, 2, 4, 8

# Of both ports of each board, and on this computer
RATES = (9600, 115200, 460800, 1000000)
# Seconds of a transfer: longer than the buffers of the port take, also at the highest rate
LENGTH = 0.5
# Of the time of a transfer. The receiver of a UART accepts about 4 %
RATE_TOLERANCE = 0.03
# Between two blocks of a transmission, and at its end, in us
PAUSES = 3000


@dataclass
class Board:
    # The peripheral of each port
    line: str
    loop: str
    # The levels of the UART can be inverted
    inverts: bool
    # Largest rate that the port keeps while it sends and receives at once. Above it, all bytes still arrive
    both_rate: int = 1000000
    # The terminals of the native program have no levels and no rate, and lose nothing
    hardware: bool = True


BOARDS = {
    "nucleo-f746zg": Board("uart3", "uart2", True),
    "nucleo-f722ze": Board("uart3", "uart6", True),
    # Each port in an image of its own, nrf52840-dk and nrf52840-dk-loop
    "nrf52840-dk": Board("uart0", "uart0", False, both_rate=460800),
    "native": Board("host_tty_line", "host_tty_loop", False, hardware=False),
}


def pattern(count):
    """The sequence of test_serial_pattern() in test_serial.c."""
    return bytes((i * 167 + (i >> 8) * 59 + (i >> 16) * 13) & 0xFF for i in range(count))


def transfer_bytes(rate):
    return int(rate / 10 * LENGTH)


def first_difference(got, expected):
    """Describes the first difference of two byte strings, None if they are equal."""
    for i, (a, b) in enumerate(zip(got, expected)):
        if a != b:
            return f"byte {i} is 0x{a:02x}, expected 0x{b:02x}, {len(got)} of {len(expected)} received"
    return None if len(got) == len(expected) else f"{len(got)} of {len(expected)} bytes received"


class SerialTest(unittest.TestCase):
    """One port of the board, the attribute PORT of a subclass: line or loop."""

    PORT = ""

    @classmethod
    def setUpClass(cls):
        cls.board = BOARDS[device.board()]
        cls.uart = getattr(cls.board, cls.PORT)
        link = device.connect()
        cls.addClassCleanup(link.close)
        cls.log = driver_test.Log(link)
        cls.addClassCleanup(cls.log.close)
        cls.module = driver_test.Module(link, cls.PORT, OUTPUTS)

    def run_module(self, mode, rate, count, flags=0, wait=0, when_ready=None):
        # The pauses at the start and at the end of a reception are of the module
        timeout = 2 * count * 10 / max(rate, 9600) + wait / 1000 + 5
        res = self.module.run(timeout, when_ready, mode=mode, rate=rate, bytes=count, flags=flags, wait=wait)
        print(f"{self.id().rpartition('.')[2]}, {self.uart}, {rate} baud: {count} bytes in {res['time_us']} us, "
              f"longest write {res['write_us']} us" +
              (f", read of a full buffer {res['read_us']} us" if mode & FULL else ""), flush=True)
        return res

    def check_full_read(self, res):
        """The longest read returns in time. No byte arrives during it, as the time of the interrupts is not part of the
        limit. A write waits for room in the port, so it is not for a schedule."""
        self.assertEqual(res["status"], 0)
        self.check_received(res, FULL_BYTES)
        if self.board.hardware:
            self.assertLessEqual(res["read_us"], driver_test.LIMIT)

    def check_sent(self, res, count, rate):
        self.assertEqual(res["sent"], count)
        if self.board.hardware:
            expected = count * 10e6 / rate
            self.assertGreater(res["time_us"], expected * (1 - RATE_TOLERANCE), "Ends before the last byte")
            self.assertLess(res["time_us"], expected * (1 + RATE_TOLERANCE) + PAUSES, "Pauses, or a lower rate")

    def check_received(self, res, count):
        self.assertEqual((res["received"], res["wrong"]), (count, -1), "(bytes, first wrong one)")
