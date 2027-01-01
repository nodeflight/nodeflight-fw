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
Tests that NFCP and the log, which share the USB connector, do not wait for each
other, and that both come back after the device has left the bus. Run by
tools/board_run.py with a log port, on the firmware
out/driver-tests/<board>/flash.hex.
"""

import os
import re
import struct
import sys
import termios
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import driver_test  # noqa: E402
import nfcp_check  # noqa: E402

FILE, F_OPEN, F_READ, F_CLOSE = nfcp_check.FILE, nfcp_check.F_OPEN, 3, nfcp_check.F_CLOSE

# Seconds of a request while another function is stuck: below the time after which this computer repeats it
REQUEST_MAX = nfcp_check.TIMEOUT / 2
# Seconds until the ports have gone, and until they are back
RECONNECT = 5
# More than all buffers from the board to this program take: 4096 bytes on the board, and some 10 KB in the kernel
FULL_LINES = 3000


def is_gone(port):
    """Whether the device of an open port has left the bus. Its name can be back already."""
    try:
        termios.tcgetattr(port.fd)
        return False
    except termios.error:
        return True


def dropped(data):
    """Returns the number of lines that the log reports as lost, in a text."""
    return sum(int(number) for number in re.findall(rb"\.\.\. dropped (\d+) messages\r?\n", bytes(data)))


class UsbTest(unittest.TestCase):
    def setUp(self):
        self.native = device.board() == "native"
        self.link = device.connect()
        self.addCleanup(lambda: self.link.close())
        self.run_number = int(time.monotonic() * 1000) % 1000000000

    def write_lines(self, count, pause):
        """Starts the output of lines to the log, and returns a function that gives the numbers of the complete lines in
        a text, in their order."""
        self.run_number += 1
        driver_test.set_param(self.link, "lines_count", count)
        driver_test.set_param(self.link, "lines_pause", pause)
        driver_test.set_param(self.link, "lines_run", self.run_number)
        pattern = re.compile(rf"\[test\]: run {self.run_number} line (\d+)\r?\n")
        return lambda data: [int(number) for number in pattern.findall(bytes(data).decode(errors="replace"))]

    def open_log(self):
        line = driver_test.Line(device.log_port(), None)
        self.addCleanup(line.close)
        return line

    def check_file(self):
        """Reads a file, and returns the longest time of a request."""
        longest = 0
        exchange = self.link.exchange

        def timed(*args):
            nonlocal longest
            start = time.monotonic()
            try:
                return exchange(*args)
            finally:
                longest = max(longest, time.monotonic() - start)
        self.link.exchange = timed
        try:
            driver_test.largest_file(self.link)
        finally:
            self.link.exchange = exchange
        return longest

    def wait_lines(self, numbers, line, count, timeout):
        """Reads a file over and over until the log has a number of lines, and returns the longest time of a request."""
        longest = 0
        end = time.monotonic() + timeout
        while len(numbers(line.received)) < count and time.monotonic() < end:
            longest = max(longest, self.check_file())
        return longest

    # @verifies nffwmgt-usb-1@1
    def test_log_not_read(self):
        """Files can be read while nobody reads the log, and all its buffers are full."""
        log = nfcp_check.Port(device.log_port(), None)
        try:
            numbers = self.write_lines(FULL_LINES, 1)
            longest = 0
            # The lines take one tick of the RTOS or more
            end = time.monotonic() + FULL_LINES / 1000 * 2
            while time.monotonic() < end:
                longest = max(longest, self.check_file())
            data = bytearray()
            while part := log.read(0.3):
                data += part
        finally:
            log.close()
        print(f"Log not read: longest request {longest * 1000:.0f} ms, {len(numbers(data))} of {FULL_LINES} lines kept",
              flush=True)
        self.assertLess(len(numbers(data)), FULL_LINES, "The log was never full")
        self.assertLess(longest, REQUEST_MAX)
        # The log works on
        line = self.open_log()
        numbers = self.write_lines(20, 5)
        self.wait_lines(numbers, line, 20, 5)
        self.assertEqual(numbers(line.received), list(range(20)))

    # @verifies nffwmgt-usb-1@1
    def test_replies_not_read(self):
        """The log goes on while this computer sends requests and does not read the replies, and NFCP works afterwards.

        The log may lose lines meanwhile, and then reports their number.
        """
        if self.native:
            self.skipTest("A socket, whose writes wait without an end")
        count = 500
        line = self.open_log()
        path, _ = max(nfcp_check.walk_int(self.link, "/int"), key=lambda entry: entry[1])
        self.link.call(FILE, F_OPEN, b"\x00" + path.encode())
        numbers = self.write_lines(count, 5)
        sent = 0
        end = time.monotonic() + 20
        while len(numbers(line.received)) + dropped(line.received) < count and time.monotonic() < end:
            request = nfcp_check.request_header(FILE, F_READ, self.link.next_seq()) + struct.pack(">IH", 0, 120)
            try:
                os.write(self.link.port.fd, nfcp_check.frame(request))
                sent += 1
            except BlockingIOError:
                pass
            time.sleep(0.001)
        received = numbers(line.received)
        replies = 0
        while data := self.link.port.read(0.3):
            replies += data.count(nfcp_check.FLAG)
        lost = dropped(line.received)
        print(f"Replies not read: {len(received)} of {count} lines, {lost} reported as dropped, {sent} requests, "
              f"{replies} replies kept", flush=True)
        self.assertLess(replies, sent, "The port of NFCP was never full")
        self.assertEqual(received, sorted(set(received)), "Lines twice or in another order")
        # The number has the lines of other tasks too
        self.assertLessEqual(count - len(received), lost, "Lines missing without a report")
        # NFCP works on
        self.link.open_session()
        self.check_file()

    # @verifies nffwmgt-usb-1@1
    def test_both_used(self):
        """Both functions transfer at the same time, and both are complete."""
        count = 1000
        line = self.open_log()
        numbers = self.write_lines(count, 2)
        longest = self.wait_lines(numbers, line, count, 20)
        print(f"Both used: longest request {longest * 1000:.0f} ms", flush=True)
        self.assertEqual(numbers(line.received), list(range(count)))
        self.assertLess(longest, REQUEST_MAX)

    def reconnect(self, log, received):
        """Lets the board leave the bus and come back. Returns a new port of the log, with the link connected anew."""
        driver_test.set_param(self.link, "usb_run", self.run_number)
        start = time.monotonic()
        ports = [self.link.port, log]
        while not all(is_gone(port) for port in ports):
            self.assertLess(time.monotonic(), start + RECONNECT, "Ports stay")
            try:
                received += log.read(0.01)
            except OSError:
                # The device went between the two calls
                time.sleep(0.01)
        gone = time.monotonic()
        for port in ports:
            port.close()
        for path in (self.link.path, device.log_port()):
            self.assertTrue(nfcp_check.wait_port(path, False, RECONNECT), f"Port missing {RECONNECT} s after reconnect")
        # The name of the old device can still be there
        while True:
            try:
                new_log = nfcp_check.Port(device.log_port(), None)
                break
            except OSError:
                self.assertLess(time.monotonic(), gone + RECONNECT, "Log port not back")
                time.sleep(0.05)
        while True:
            try:
                self.link = device.connect()
                break
            except OSError:
                self.assertLess(time.monotonic(), gone + RECONNECT, "NFCP port not back")
                time.sleep(0.05)
        print(f"Reconnect: gone after {gone - start:.2f} s, back {time.monotonic() - gone:.2f} s later", flush=True)
        return new_log

    def test_reconnect(self):
        """Both ports come back, with the lines that were written meanwhile."""
        if self.native:
            self.skipTest("No USB")
        # Few enough for the buffer of the port during the whole time without a terminal
        count = 100
        received = bytearray()
        log = nfcp_check.Port(device.log_port(), None)
        try:
            numbers = self.write_lines(count, 50)
            end = time.monotonic() + 1
            while time.monotonic() < end:
                received += log.read(0.05)
            before = len(numbers(received))
            log = self.reconnect(log, received)
            at_cut = numbers(received)
            after = bytearray()
            end = time.monotonic() + 10
            while (not (found := numbers(after)) or found[-1] != count - 1) and time.monotonic() < end:
                self.link.refresh()
                after += log.read(0.05)
        finally:
            try:
                log.close()
            except OSError:
                # Closed by reconnect(), which failed afterwards
                pass
        self.assertGreater(before, 0, "No line before the reconnect")
        print(f"Lines: {len(at_cut)} before the reconnect, {len(found)} after it", flush=True)
        for lines in (at_cut, found):
            self.assertEqual(lines, sorted(set(lines)), "Lines out of order")
        # What was on its way is sent again as a whole or from its middle on, so a line can be there twice or be cut
        missing = set(range(count)) - set(at_cut) - set(found)
        self.assertLessEqual(len(missing), 1, f"Missing lines {sorted(missing)}")
        self.check_file()


if __name__ == "__main__":
    unittest.main()
