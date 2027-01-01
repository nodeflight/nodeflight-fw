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
Tests the model time and the timers that start a schedule, against the clock of
this computer. Run by tools/board_run.py with a log port and a debug port, on
the firmware out/driver-tests/<board>/flash.hex.

Two runs, which the cases examine: one with the load of the other drivers, and
one in which the board switches its interrupts off at times. The second one has
no load, as a serial port that receives by interrupt loses bytes, and a timer
loses runs, while the interrupts are off.
"""

import os
import struct
import sys
import time
import unittest
from dataclasses import dataclass, field

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import driver_test  # noqa: E402
import nfcp_check  # noqa: E402
import serial_port  # noqa: E402
import spi_bus  # noqa: E402

TIME = ("active", "done", "now_us", "backs", "step_us", "step_off_us", "offs", "stops")
CLOCK = ("period", "runs", "time_us", "shortest_us", "longest_us")

# Of the model time, against this computer. The requirement has no limit: this one is of the test. The crystals of both
# sides stay well below it, and a wrong setting of the clock lies far above it
TIME_TOLERANCE = 0.0005
# nffwcom-src-1
RATE_TOLERANCE = 0.005
# Of the nominal period against the mean one, both by the clock of the chip
PERIOD_TOLERANCE = 10e-6
# Between two reads of the time with the interrupts off, in us
STEP_MAX = 10

LINE_RATE = 115200


@dataclass
class Board:
    # The rates of the modules clock_1 and up
    rates: tuple
    # The module on an SPI bus, and its transfers, of some seconds in all
    spi: str
    transfers: dict
    # Seconds of each run
    loaded: int = 60
    off: int = 30
    # Seconds at each end of a run from which the sample with the least delay is taken
    edge: int = 5
    # The native program has no timer and no interrupts
    hardware: bool = True


LOOP = {"bytes": 4096, "count": 200, "source": spi_bus.FROM_RAM, "first": -1, "expect": spi_bus.SENT}
# All values of the MPU6500 from ACCEL_XOUT_H on, read
SENSOR = {"bytes": 15, "count": 20000, "source": spi_bus.FROM_NONE, "first": 0x80 | 59, "expect": spi_bus.ANYTHING}

BOARDS = {
    "nucleo-f746zg": Board((7000, 333, 50, 1), "spi_loop", LOOP),
    "nucleo-f722ze": Board((7000, 333, 50, 1), "spi_sensor", SENSOR),
    "nrf52840-dk": Board((7000, 333, 4), "spi_loop", LOOP),
    "native": Board((100, 5), "spi_loop", LOOP, loaded=6, off=2, edge=1, hardware=False),
}


class TimedStream(nfcp_check.Stream):
    """Keeps the time of arrival of each sample, by the clock of this computer that NTP does not adjust."""

    def __init__(self, index, channels):
        super().__init__(index, channels)
        self.arrivals = []

    def add(self, payload, size):
        now = time.clock_gettime(time.CLOCK_MONOTONIC_RAW)
        super().add(payload, size)
        if self.last:
            self.arrivals.append((now, self.last))


@dataclass
class Run:
    time: dict
    clocks: list
    # The time of this computer in s, and that of the board in us, of each sample of the run
    samples: list = field(default_factory=list)


def unwrap(samples):
    """Returns (time of this computer in s, time of the board in s) from the lower 32 bits of the latter in us."""
    result = []
    total = 0
    for i, (host, now_us) in enumerate(samples):
        if i > 0:
            # Signed, so a time that goes back stays visible
            total += (now_us - samples[i - 1][1] + 0x80000000) % 0x100000000 - 0x80000000
        result.append((host, total / 1e6))
    return result


def speed(samples, edge):
    """Returns the seconds of the board in one second of this computer. The delay of a sample varies by milliseconds, so
    the one with the least delay counts, of the first and of the last `edge` seconds."""
    points = unwrap(samples)
    start, end = points[0][0], points[-1][0]
    first = min((p for p in points if p[0] <= start + edge), key=lambda p: p[0] - p[1])
    last = min((p for p in points if p[0] >= end - edge), key=lambda p: p[0] - p[1])
    return (last[1] - first[1]) / (last[0] - first[0])


def missing_runs(clock):
    """Returns the runs that the time from the first to the last run has room for, less those that came."""
    return clock["time_us"] / 1e6 / clock["period"] - (clock["runs"] - 1)


class ClockTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.board = BOARDS[device.board()]
        cls.link = device.connect()
        cls.addClassCleanup(cls.link.close)
        cls.log = driver_test.Log(cls.link)
        cls.addClassCleanup(cls.log.close)
        cls.monitor = driver_test.find_monitor(cls.link, "time_mon")
        cls.path, cls.data = driver_test.largest_file(cls.link)
        cls.number = 0
        cls.log.clear()
        cls.loaded = cls.measure_loaded()
        cls.lost = [driver_test.fault_count(cls.log.read(), "sch.lost", f"clock_{i}_sch")
                    for i in range(1, len(cls.board.rates) + 1)]
        cls.off = cls.measure(cls.board.off, 500)

    @classmethod
    def measure_loaded(cls):
        """A run while the serial port to this computer and an SPI bus transfer, and a file is read."""
        # Ends before the run, so the pause at the end of a reception is part of it
        count = LINE_RATE // 10 * cls.board.loaded * 85 // 100
        serial = driver_test.Module(cls.link, "line", serial_port.OUTPUTS)
        spi = driver_test.Module(cls.link, cls.board.spi, spi_bus.OUTPUTS)
        line = driver_test.Line(device.debug_port(), LINE_RATE)
        try:
            serial_run = serial.start(lambda: line.send(serial_port.pattern(count)),
                                      mode=serial_port.SEND | serial_port.RECEIVE, rate=LINE_RATE, flags=0, bytes=count,
                                      wait=0)
            spi_run = spi.start(mode=3, rate=1000000, select=spi_bus.RELEASE, **cls.board.transfers)

            def next_transfers():
                # A new number during a run starts the next one at its end
                nonlocal spi_run
                spi_run += 1
                spi.set_param("run", spi_run)

            run = cls.measure(cls.board.loaded, 0, next_transfers)
            cls.serial = serial.finish(serial_run, cls.board.loaded)
            cls.spi = spi.finish(spi_run, 60)
            cls.line_error = serial_port.first_difference(line.wait_received(count, 1), serial_port.pattern(count))
            cls.serial_count = count
        finally:
            line.close()
        return run

    @classmethod
    def measure(cls, seconds, off_us, each_second=None):
        """One run of the module test_time, in which a file is read over and over."""
        names = [f"time.{output}" for output in TIME]
        for i in range(1, len(cls.board.rates) + 1):
            names += [f"clock_{i}.{output}" for output in CLOCK]
        form = f">{len(TIME)}i" + "f4i" * len(cls.board.rates)
        monitors = nfcp_check.Monitors(cls.link)
        monitors.open(cls.monitor, 1, "time_sch")
        for i, name in enumerate(names):
            monitors.set_channel(cls.monitor, i, name)
        stream = monitors.start(cls.monitor, len(names), TimedStream)
        try:
            driver_test.set_param(cls.link, "time_duration", seconds * 1000)
            driver_test.set_param(cls.link, "time_off", off_us)
            end = time.monotonic() + driver_test.RESPONSE
            while not stream.last:
                if time.monotonic() > end:
                    raise AssertionError("No sample of time_mon")
                cls.link.receive(0.01)
            done = TIME.index("done")
            number = struct.unpack(form, stream.last)[done] % 0x7FFFFFFF + 1
            driver_test.set_param(cls.link, "time_run", number)
            limit = seconds + 10
            end = time.monotonic() + limit
            second = time.monotonic() + 1
            count = stream.samples
            while (values := struct.unpack(form, stream.last))[done] != number:
                # The native program loses ticks on a busy computer, and its run takes longer: it only has to go on
                if not cls.board.hardware and stream.samples != count:
                    count = stream.samples
                    end = time.monotonic() + limit
                if time.monotonic() > end:
                    raise AssertionError(f"Run not complete within {limit} s")
                if nfcp_check.read_file(cls.link, cls.path, len(cls.data)) != cls.data:
                    raise AssertionError(f"{cls.path} differs from the first read")
                if each_second and time.monotonic() > second:
                    each_second()
                    second += 1
        finally:
            monitors.stop(cls.monitor)
        samples = []
        for host, raw in stream.arrivals:
            sample = struct.unpack(form, raw)
            if sample[TIME.index("active")] == number:
                samples.append((host, sample[TIME.index("now_us")]))
        clocks = [dict(zip(CLOCK, values[i:])) for i in range(len(TIME), len(values), len(CLOCK))]
        return Run(dict(zip(TIME, values)), clocks, samples)

    def each_run(self):
        return ("load", self.loaded), ("interrupts off", self.off)

    def test_load(self):
        """The other drivers transferred without an error, so there was a load."""
        self.assertIsNone(self.line_error)
        self.assertEqual((self.serial["status"], self.serial["received"], self.serial["wrong"]),
                         (0, self.serial_count, -1), "(status, bytes, first wrong one)")
        self.assertEqual((self.spi["status"], self.spi["failed"], self.spi["wrong"]), (0, 0, -1),
                         "(status, failed transfers, first wrong byte)")

    # @verifies nffwtgt-chip-2@2
    def test_time_rate(self):
        for name, run in self.each_run():
            with self.subTest(run=name):
                ratio = speed(run.samples, self.board.edge)
                print(f"Model time, {name}: {(ratio - 1) * 1e6:+.0f} ppm against this computer, {len(run.samples)} "
                      f"samples, limit {TIME_TOLERANCE * 1e6:.0f} ppm", flush=True)
                if self.board.hardware:
                    self.assertAlmostEqual(ratio, 1, delta=TIME_TOLERANCE)

    # @verifies nffwtgt-chip-2@2
    def test_time_order(self):
        """The time never goes back, for a task and for the schedules that interrupt it."""
        for name, run in self.each_run():
            with self.subTest(run=name):
                self.assertEqual(run.time["backs"], 0)
                for i, clock in enumerate(run.clocks, 1):
                    self.assertGreater(clock["runs"], 1, f"clock_{i}")
                    self.assertGreaterEqual(clock["shortest_us"], 0, f"clock_{i}")
                times = [board for _, board in unwrap(run.samples)]
                self.assertEqual(times, sorted(times), "Samples with an earlier time than the one before")

    # @verifies nffwtgt-chip-2@2
    def test_time_interrupts_off(self):
        """The time goes on while the interrupts are off, also when its counter overflows in that time."""
        res = self.off.time
        print(f"Longest step of the model time: {res['step_off_us']} us with the interrupts off, {res['offs']} times, "
              f"and {res['step_us']} us with them on", flush=True)
        self.assertGreater(res["offs"], 0)
        self.assertEqual(res["stops"], 0)
        if self.board.hardware:
            self.assertLessEqual(res["step_off_us"], STEP_MAX)

    # @verifies nffwcom-src-1@1
    def test_timer_rate(self):
        """Each timer runs at its rate, by this computer, and gives the period that it has."""
        ratio = speed(self.loaded.samples, self.board.edge)
        for rate, clock in zip(self.board.rates, self.loaded.clocks):
            with self.subTest(rate=rate):
                period = clock["time_us"] / 1e6 / (clock["runs"] - 1)
                print(f"Timer of {rate} Hz: {ratio / period:.4f} Hz, nominal period {clock['period'] * 1e6:.3f} us, "
                      f"mean {period * 1e6:.3f} us, {clock['shortest_us']} to {clock['longest_us']} us", flush=True)
                self.assertAlmostEqual(clock["period"] * rate, 1, delta=RATE_TOLERANCE)
                if self.board.hardware:
                    self.assertAlmostEqual(ratio / period / rate, 1, delta=RATE_TOLERANCE)
                    self.assertAlmostEqual(period / clock["period"], 1, delta=PERIOD_TOLERANCE)

    # @verifies nffwcom-src-1@1
    def test_no_missing_run(self):
        if not self.board.hardware:
            self.skipTest("The native program loses ticks, and a busy computer runs a ready schedule too late")
        self.assertEqual(self.lost, [0] * len(self.lost), "Lost runs in the log, of each schedule")
        for rate, clock in zip(self.board.rates, self.loaded.clocks):
            with self.subTest(rate=rate):
                self.assertAlmostEqual(missing_runs(clock), 0, delta=0.5)


if __name__ == "__main__":
    unittest.main()
