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
Tests the bursts of a timer output, on a board whose timer has them, with a wire
from the output to the input. Does not test the answer of an ESC after a burst
with capture: the input never drives the wire. tools/board_run.py starts it.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import driver_test  # noqa: E402
from timer_output import (BURST_CAPTURE, BURST_EDGES, BURST_WRONG, LONGEST, MODE_BURST, MODE_CAPTURE,  # noqa: E402
                          REFUSED_RECEIVE, REFUSED_SECOND_SEND, TimerTest, level)

# Widths of a DShot frame in 1/1000 of a period, and the first pulses, with no symmetry
SHORT, LONG, PATTERN = 374, 748, 0b1101_0011_0010
# TEST_TIMER_WRONG_PULSE of test_timer.c, a long one
WRONG_PULSE = 5


class BurstTest(TimerTest):
    log = None

    def run_module(self, action, **params):
        """Also waits for the line of the run in the log: an empty log would hide an error."""
        res = super().run_module(action, **params)
        if self.log:
            line = f"[test timer]: Run {res['done']}"
            self.assertTrue(self.log.wait(lambda text: line in text, 2), "No line of the run in the log")
        return res

    def set_up_burst(self, mode, rate, pulses):
        super().set_up_burst(mode, rate, pulses)
        self.log = driver_test.Log(self.link)
        self.addCleanup(self.log.close)
        self.addCleanup(self.check_log)

    def check_log(self):
        """Shows the log of the runs, without a refused request for memory."""
        text = self.log.read()
        print("".join(f"log: {line}\n" for line in text.splitlines()), end="", flush=True)
        self.assertNotIn("[memory error]", text, "Request for memory after the load")

    def check_measured(self, res):
        self.assertEqual(res["status"], 0)
        self.assertEqual(res["lost"], 0, "Measurement missed an edge, no result for the pulses")

    def check_burst(self, res, count):
        self.check_measured(res)
        self.assertEqual((res["pulses"], res["other"]), (count, 0), "(pulses, other widths)")
        self.assertEqual(res["bits"], PATTERN, "Order of the widths")

    def send(self, rate, mode, action=BURST_CAPTURE, pulses=12):
        # Half of the difference of the widths, without the ends
        return self.run_module(action, mode=mode, rate=rate, pulses=pulses, width=SHORT, width2=LONG, pattern=PATTERN,
                               tolerance=int(1e9 / rate * 0.18))

    def check_rate(self, rate, mode):
        """Ten bursts, without another call while they run: it could miss an edge."""
        self.set_up_burst(mode, rate, 12)
        for i in range(10):
            with self.subTest(burst=i):
                res = self.send(rate, mode)
                self.check_burst(res, 12)
                self.assertEqual(res["refused"], 0)
                self.assertAlmostEqual(res["period_mean"], 1e9 / rate, delta=1e9 / rate * 0.05)
                if mode == MODE_CAPTURE:
                    self.assertEqual((res["received"], level(res, 0)), (0, 1), "(widths without an answer, idle level)")
                else:
                    self.assertEqual(level(res, 0), 0, "Idle level")

    def check_slow(self, rate, mode, refused):
        """The widths to the delay of an interrupt. The calls during the burst are refused, and leave it whole."""
        self.set_up_burst(mode, rate, 16)
        res = self.run_module(BURST_EDGES, mode=mode, rate=rate, pulses=16, width=SHORT, width2=LONG,
                              pattern=PATTERN, tolerance=min(self.tolerance, int(1e9 / rate * 0.18)), time=20)
        self.check_burst(res, 16)
        self.assertEqual(res["edges"], 32)
        self.assertEqual(res["refused"], refused)
        self.assertAlmostEqual(res["period_mean"], 1e9 / rate, delta=1e9 / rate * 0.01)

    def test_slow(self):
        self.check_slow(5000, MODE_BURST, REFUSED_SECOND_SEND)

    def test_capture_slow(self):
        # The counter has 16 bits for four pulses, so the rate has to be above 13184 Hz
        self.check_slow(14000, MODE_CAPTURE, REFUSED_SECOND_SEND | REFUSED_RECEIVE)

    # @verifies nffwtgt-drv-7@1
    def test_wrong_pulse(self):
        """The measurement finds a pulse with a width between the two right ones, and only that one."""
        self.set_up_burst(MODE_BURST, 600000, 12)
        for i in range(10):
            with self.subTest(burst=i):
                res = self.send(600000, MODE_BURST, BURST_WRONG)
                self.check_measured(res)
                self.assertEqual((res["pulses"], res["other"]), (12, 1), "(pulses, other widths)")
                self.assertEqual(res["bits"], PATTERN & ~(1 << WRONG_PULSE), "Order of the widths")

    # @verifies nffwtgt-drv-7@1
    def test_rate_300000(self):
        self.check_rate(300000, MODE_BURST)

    # @verifies nffwtgt-drv-7@1
    def test_rate_600000(self):
        self.check_rate(600000, MODE_BURST)

    # @verifies nffwtgt-drv-7@1
    def test_capture_300000(self):
        self.check_rate(300000, MODE_CAPTURE)

    # @verifies nffwtgt-drv-7@1
    def test_capture_600000(self):
        self.check_rate(600000, MODE_CAPTURE)

    def check_longest_call(self, mode):
        self.set_up_burst(mode, 600000, 16)
        res = self.run_module(LONGEST, mode=mode, rate=600000, pulses=16, width=SHORT, width2=LONG, pattern=PATTERN)
        self.assertEqual((res["status"], res["refused"]), (0, 0))
        self.check_longest(res)

    def test_longest_burst(self):
        """The start of a burst returns in time."""
        self.check_longest_call(MODE_BURST)

    def test_longest_capture(self):
        """The start of a burst with capture, and a reception without an answer, return in time."""
        self.check_longest_call(MODE_CAPTURE)


if __name__ == "__main__":
    unittest.main()
