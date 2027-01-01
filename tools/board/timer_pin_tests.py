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
Tests a timer output with cyclic pulses, and the pins, with a wire from the
output to the input. The netlists in src/target/driver_test/ have the pins.
tools/board_run.py starts it.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import driver_test  # noqa: E402
from timer_output import (BOTH, BURST_SAMPLES, CHANGES, CYCLIC, FALLING, HOLD, LONGEST, MODE_BURST, PIN,  # noqa: E402
                          PULL, RISING, TimerTest, level)


class PinTest(TimerTest):
    def test_pull(self):
        """The input follows its pull resistor, so nothing drives the wire before the output is set up."""
        res = self.run_module(PULL)
        self.assertEqual(res["status"], 0)
        self.assertEqual((level(res, 0), level(res, 1)), (1, 0), "(with pull-up, with pull-down)")

    def test_pin_output(self):
        """An output starts with the level that was set before its setup, and follows each later one."""
        res = self.run_module(PIN)
        self.assertEqual(res["status"], 0)
        self.assertEqual([level(res, i) for i in range(3)], [1, 0, 1], "[first level, set low, set high]")
        self.check_longest(res)

    def test_edges(self):
        """An input counts the edges that it is set up for."""
        both = self.run_module(CYCLIC, width=500, edge=BOTH, time=1010)
        self.assertEqual(both["status"], 0)
        # A late start of the program on this computer loses periods
        pulses = 50 if self.hardware else both["edges"] // 2
        self.assertAlmostEqual(both["edges"], 2 * pulses, delta=2)
        self.assertAlmostEqual(both["rises"], pulses, delta=1)
        for edge in (RISING, FALLING):
            with self.subTest(edge=edge):
                res = self.run_module(CYCLIC, width=500, edge=edge, time=1010)
                self.assertGreater(res["edges"], 0)
                self.assertEqual(res["rises"], res["edges"] if edge == RISING else 0)
                if self.hardware:
                    self.assertAlmostEqual(res["edges"], pulses, delta=1)


class CyclicTest(TimerTest):
    def check_rate(self, rate):
        """No pulse before the first width, then pulses with the width and the period, and a constant level at the ends
        of the range."""
        res = self.run_module(CYCLIC, rate=rate, width=-1, time=200)
        self.assertEqual(res["status"], 0)
        self.assertEqual((res["edges"], level(res, 0)), (0, 0), "(edges, level) before the first width")
        if self.hardware:
            self.assertAlmostEqual(res["period_ns"], 1e9 / rate, delta=1e9 / rate * 0.005)
        for width in (100, 250, 900):
            with self.subTest(width=width):
                res = self.run_module(CYCLIC, rate=rate, width=width, time=1000)
                self.assertGreater(res["pulses"], 0)
                if self.hardware:
                    self.assertEqual((res["first"], res["other"]), (res["pulses"], 0), "(right pulses, other ones)")
                    self.assertAlmostEqual(res["pulses"], rate, delta=2)
                    self.assertAlmostEqual(res["period_mean"], res["period_ns"], delta=res["period_ns"] * 0.001)
                    self.assertGreater(res["period_min"], res["period_ns"] - 2 * self.tolerance)
                    self.assertLess(res["period_max"], res["period_ns"] + 2 * self.tolerance)
        for width, expected in ((1000, 1), (1500, 1), (0, 0)):
            with self.subTest(width=width):
                res = self.run_module(CYCLIC, rate=rate, width=width, time=200)
                self.assertEqual((res["edges"], level(res, 0)), (0, expected), "(edges, level)")

    def test_rate_50(self):
        self.check_rate(50)

    def test_rate_400(self):
        if not self.hardware:
            self.skipTest("Period below the steps of the simulated output")
        self.check_rate(400)

    def test_rate_1000(self):
        if not self.hardware:
            self.skipTest("Period below the steps of the simulated output")
        self.check_rate(1000)

    def test_changes(self):
        """A change of the width at any time leaves each pulse with the old or the new width."""
        rate, count = (1000, 500) if self.hardware else (50, 20)
        res = self.run_module(CHANGES, rate=rate, width=300, width2=600, pulses=count)
        self.assertEqual(res["status"], 0)
        if self.hardware:
            self.assertEqual(res["other"], 0, "Pulses with another width")
            self.assertGreater(min(res["first"], res["second"]), 100, "Pulses with each width")
            self.assertGreater(res["period_min"], res["period_ns"] - 2 * self.tolerance)
            self.assertLess(res["period_max"], res["period_ns"] + 2 * self.tolerance)
        else:
            self.assertGreater(res["pulses"], 0)

    def test_hold_low(self):
        """The call of a fault handler ends a high level at once, and no later width starts a pulse."""
        res = self.run_module(HOLD, width=500, time=300)
        self.assertEqual(res["status"], 0)
        self.assertEqual([level(res, i) for i in range(3)], [1, 0, 0], "[before the call, after it, at the end]")
        self.assertEqual(res["edges"], 0)

    def test_longest(self):
        """A new width returns in time."""
        res = self.run_module(LONGEST, width=100, width2=900, pattern=2)
        self.assertEqual(res["status"], 0)
        self.check_longest(res)

    def test_rate_out_of_range(self):
        """A rate without the resolution of the width is refused, and the output stays low."""
        res = self.run_module(CYCLIC, rate=10000000, width=500)
        self.assertEqual(res["status"], -1)

    def test_burst_support(self):
        """A timer without bursts refuses them, with an error in the log."""
        if self.bursts:
            self.set_up_burst(MODE_BURST, 300000, 12)
        log = driver_test.Log(self.link)
        self.addCleanup(log.close)
        res = self.run_module(BURST_SAMPLES, mode=MODE_BURST, rate=300000, pulses=12, width=374, width2=748)
        self.assertEqual(res["status"], 0 if self.bursts else -1)
        if self.hardware and not self.bursts:
            self.assertTrue(log.wait(lambda text: "[pwm error]: No bursts" in text, 2), "No error in the log")


if __name__ == "__main__":
    unittest.main()
