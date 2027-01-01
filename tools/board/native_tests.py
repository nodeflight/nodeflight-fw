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
Checks the driver tests without a board: runs each script against the native
program out/driver-tests/native/nodeflight, whose ports are terminals of this
computer, and with errors on the line, which the script has to find.

Run from the root of the repository, after a build, with:
    python3 -I tools/board/native_tests.py
"""

import contextlib
import os
import pty
import re
import select
import subprocess
import sys
import tempfile
import threading
import time
import tty
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(TOOLS))
OUT = os.path.join(ROOT, "out", "driver-tests", "native")
sys.path.insert(0, TOOLS)
import clock_tests  # noqa: E402
import driver_test  # noqa: E402

# Seconds before a program that hangs fails its test
TIMEOUT = 120


def same(data, _start):
    return data


def flip_byte(at):
    """Returns a change of the byte at a place of the stream, counted from its start."""
    def change(data, start):
        if start <= at < start + len(data):
            data = bytearray(data)
            data[at - start] ^= 0x10
        return bytes(data)
    return change


def drop_byte(at):
    def change(data, start):
        return data[:max(at - start, 0)] + data[max(at - start + 1, 0):] if at < start + len(data) else data
    return change


class Wires:
    """Terminals, and the wires between them."""

    def __init__(self):
        self.fds = []
        self.ended = threading.Event()
        self.threads = []

    def terminal(self):
        """Returns the end of this process and the path of the other, which stays open here, so it never hangs up."""
        master, slave = pty.openpty()
        tty.setraw(slave)
        self.fds += [master, slave]
        return master, os.ttyname(slave)

    def connect(self, source, target, change=same, lossy=False):
        """Copies from one end to another in a thread. With `lossy`, drops what a full terminal does not take, such as
        a log that the script does not read: a write would wait without an end."""
        def copy():
            count = 0
            while not self.ended.is_set():
                if select.select([source], [], [], 0.05)[0]:
                    data = os.read(source, 4096)
                    if not lossy or select.select([], [target], [], 0)[1]:
                        os.write(target, change(data, count))
                    count += len(data)
        self.threads.append(threading.Thread(target=copy))
        self.threads[-1].start()

    def close(self):
        self.ended.set()
        for thread in self.threads:
            thread.join()
        for fd in self.fds:
            os.close(fd)


class NativeTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.dir = temp.name

    def read_log(self):
        with open(os.path.join(self.dir, "log"), "rb") as file:
            return file.read()

    def run_script(self, script, to_device=same, loop=same, log_is_line=False, **settings):
        """Runs a script against a new process, and returns its exit status and its output. With `log_is_line`, the
        port of the log is the serial port of the module `line`."""
        sock = os.path.join(self.dir, "nfcp.sock")
        with contextlib.closing(Wires()) as cables:
            device, device_path = cables.terminal()
            line, line_path = cables.terminal()
            cables.connect(device, line)
            cables.connect(line, device, to_device)
            echo, loop_path = cables.terminal()
            cables.connect(echo, echo, loop)
            log_device, log_device_path = cables.terminal()
            log, log_path = cables.terminal()
            cables.connect(log_device, log, lossy=True)
            env = {"PATH": os.environ.get("PATH", ""), "NODEFLIGHT_L1CONF": os.path.join(OUT, "l1conf.img"),
                   "NODEFLIGHT_NFCP": sock, "host_tty_line": device_path, "host_tty_loop": loop_path,
                   "host_tty_log": log_device_path, **settings}
            # The log of a program that ends with an error
            with open(os.path.join(self.dir, "log"), "wb") as own_log, subprocess.Popen(
                    [os.path.join(OUT, "nodeflight")], env=env, stdout=own_log, stderr=subprocess.STDOUT) as process:
                try:
                    end = time.monotonic() + 10
                    # Of the program, not of the work tree, which can have changed since the build
                    while not (commit := re.search(rb"build: \w+ (\S+)\n.*load: complete", self.read_log(), re.DOTALL)):
                        self.assertIsNone(process.poll(), "Program ended")
                        self.assertLess(time.monotonic(), end, "Load not complete\n" + self.read_log().decode())
                        time.sleep(0.01)
                    res = subprocess.run(
                        [sys.executable, "-I", os.path.join(TOOLS, script), "-v"], timeout=TIMEOUT, check=False, text=True,
                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                        env={"NODEFLIGHT_BOARD": "native", "NODEFLIGHT_PORT": sock,
                             "NODEFLIGHT_LOG_PORT": line_path if log_is_line else log_path,
                             "NODEFLIGHT_DEBUG_PORT": line_path, "NODEFLIGHT_COMMIT": commit[1].decode()})
                    self.assertIsNone(process.poll(), self.read_log().decode())
                finally:
                    process.kill()
        return res.returncode, res.stdout

    @staticmethod
    def failed(output):
        """Returns the names of the cases that failed."""
        return set(re.findall(r"^(?:FAIL|ERROR): (\w+)", output, re.MULTILINE))

    def check_passed(self, script, cases, skipped, **settings):
        """All cases pass, except a number of them that need a board."""
        status, output = self.run_script(script, **settings)
        self.assertEqual(status, 0, output)
        self.assertIn(f"Ran {cases} tests", output)
        self.assertIn(f"OK (skipped={skipped})", output)

    def test_serial_line(self):
        # Lost bytes
        self.check_passed("serial_line_tests.py", 7, 1)

    def test_serial_loop(self):
        # Levels
        self.check_passed("serial_loop_tests.py", 2, 1)

    def test_serial_line_error(self):
        """One wrong byte fails its case only, and the others run."""
        status, output = self.run_script("serial_line_tests.py", to_device=flip_byte(100))
        self.assertEqual(status, 1, output)
        self.assertEqual(self.failed(output), {"test_both_directions"}, output)
        self.assertIn("Ran 7 tests", output)

    def test_serial_loop_error(self):
        status, output = self.run_script("serial_loop_tests.py", loop=drop_byte(100))
        self.assertEqual(status, 1, output)
        self.assertEqual(self.failed(output), {"test_full_rate"}, output)

    def test_spi_loop(self):
        # The clock rate
        self.check_passed("spi_loop_tests.py", 8, 2)

    def test_spi_loop_error(self):
        """A wrong byte fails each case with a transfer that is long enough, and only those."""
        status, output = self.run_script("spi_loop_tests.py", host_spi_error="200")
        self.assertEqual(status, 1, output)
        self.assertEqual(self.failed(output), {"test_sequence", "test_from_flash", "test_one_direction"}, output)

    def test_timer_pin(self):
        # Rates above that of the simulated output
        self.check_passed("timer_pin_tests.py", 11, 2)

    def test_timer_pin_error(self):
        """A call without an effect fails its case only."""
        status, output = self.run_script("timer_pin_tests.py", host_pwm_error="1")
        self.assertEqual(status, 1, output)
        self.assertEqual(self.failed(output), {"test_hold_low"}, output)

    def test_interval(self):
        # The setup for the load
        self.check_passed("interval_host_tests.py", 3, 2)

    def test_usb_functions(self):
        # NFCP that is not read, and the reconnect
        self.check_passed("usb_functions_tests.py", 4, 2)

    def test_usb_port(self):
        # Without a reader, and without a terminal
        self.check_passed("usb_port_tests.py", 7, 2, log_is_line=True)

    def test_usb_port_error(self):
        """A lost byte fails its case only."""
        status, output = self.run_script("usb_port_tests.py", to_device=drop_byte(100), log_is_line=True)
        self.assertEqual(status, 1, output)
        self.assertEqual(self.failed(output), {"test_both_directions"}, output)

    def test_clock(self):
        # Missing runs
        self.check_passed("clock_tests.py", 6, 1)

    def test_clock_speed(self):
        """The time of a board that is 300 ppm fast, goes over the end of its 32 bits, and comes with delays."""
        samples = [(100 + i * 0.01 + (0.0005 if i % 100 == 7 else 0.004), (4290000000 + round(i * 10003)) % (1 << 32))
                   for i in range(6000)]
        self.assertAlmostEqual(clock_tests.speed(samples, 5), 1.0003, delta=1e-6)
        # A jump by an overflow of a counter of 16 bits that was lost, and by one that was counted twice
        for jump in (-65536, 65536):
            changed = samples[:3000] + [(host, (us + jump) % (1 << 32)) for host, us in samples[3000:]]
            self.assertGreater(abs(clock_tests.speed(changed, 5) - 1.0003), clock_tests.TIME_TOLERANCE)

    def test_clock_missing_runs(self):
        clock = {"period": 1 / 7000, "time_us": 60000000, "runs": 420001}
        self.assertAlmostEqual(clock_tests.missing_runs(clock), 0, delta=0.01)
        self.assertAlmostEqual(clock_tests.missing_runs(clock | {"runs": 420000}), 1, delta=0.01)

    def test_fault_count(self):
        text = ("0:01 [fault]: serial.lost uart3 x12\n0:11 [fault]: serial.lost uart3 x3\n"
                "0:11 [fault]: serial.lost uart2 x5\n")
        self.assertEqual(driver_test.fault_count(text, "serial.lost", "uart3"), 15)


if __name__ == "__main__":
    unittest.main()
