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
What timer_pin_tests.py and timer_burst_tests.py share: a case that restarts the
board and runs the module test_timer. A timer keeps its first mode and rate until
a restart, so each case starts with one. A burst needs memory, which a driver gets
only during the load: its case stores the setup, and restarts the board again.
"""

import os
import sys
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import driver_test  # noqa: E402

OUTPUTS = ("done", "status", "period_ticks", "period_ns", "levels", "edges", "rises", "pulses", "first", "second",
           "other", "bits", "period_min", "period_max", "period_mean", "refused", "received", "longest_us", "lost",
           "width_error")

# test_timer_action_t of test_timer.c
PULL, PIN, CYCLIC, CHANGES, HOLD, BURST_EDGES, BURST_CAPTURE, LONGEST, STORE, BURST_WRONG = range(10)
# if_pwm_mode_t and if_gpio_edge_t of core/interface_types.h
MODE_CYCLIC, MODE_BURST, MODE_CAPTURE = 0, 2, 3
RISING, FALLING, BOTH = 0, 1, 2
# The output refused
REFUSED_SEND, REFUSED_SECOND_SEND, REFUSED_RECEIVE = 1, 2, 4

# Difference of a pulse from its width in ns. On the nRF52840, the hardware takes the time of an edge, in whole
# microseconds. Elsewhere, a task takes it, with a delay
TOLERANCES = {"nucleo-f746zg": 20000, "nucleo-f722ze": 20000, "nrf52840-dk": 2000, "native": 20000}

# Timers that have bursts. The native program has no exact times
BURSTS = {"nucleo-f746zg": True, "nucleo-f722ze": True, "nrf52840-dk": False, "native": False}


class TimerTest(unittest.TestCase):
    # After a restart that failed, no later case can run
    lost = False

    def setUp(self):
        if TimerTest.lost:
            self.skipTest("Board did not return after a restart")
        self.hardware = device.board() != "native"
        self.bursts = BURSTS[device.board()]
        self.tolerance = TOLERANCES[device.board()]
        self.restart()

    def restart(self):
        TimerTest.lost = True
        self.link = device.restart()
        TimerTest.lost = False
        self.addCleanup(self.link.close)
        self.module = driver_test.Module(self.link, "timer", OUTPUTS)

    def set_up_burst(self, mode, rate, pulses):
        """Restarts the board with the setup of a burst, which the runs of this case have to use."""
        res = self.run_module(STORE, mode=mode, rate=rate, pulses=pulses)
        self.assertEqual(res["status"], 0, "Setup not stored")
        # Closes the link
        self.doCleanups()
        self.restart()

    def run_module(self, action, **params):
        values = {"action": action, "mode": MODE_CYCLIC, "rate": 50, "pulses": 0, "width": 0, "width2": 0, "pattern": 0,
                  "tolerance": self.tolerance, "edge": BOTH, "time": 0} | params
        start = time.monotonic()
        res = self.module.run(30, **values)
        print(f"{self.id().rpartition('.')[2]}, {values['rate']} Hz: "
              + ", ".join(f"{name} {res[name]}" for name in OUTPUTS[1:] if res[name])
              + f", in {time.monotonic() - start:.1f} s", flush=True)
        return res

    def check_longest(self, res):
        if self.hardware:
            self.assertLessEqual(res["longest_us"], driver_test.LIMIT)


def level(res, bit):
    return res["levels"] >> bit & 1
