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
What interval_host_tests.py and interval_card_tests.py share: the measurement of
the time between the runs of a schedule, at the place of a motor output. On a
board, the schedule is that of the reference setup for the load at 8 kHz.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import driver_test  # noqa: E402

OUTPUTS = ("ready", "done", "intervals", "below", "shortest", "longest")
RATE = 8000
# Time from a frame of dshot_bidir at rate 600 to the end of the longest answer, in us
FRAME = 99
# Time of a measurement in s
SECONDS = 60
# More than any interval, in us
ANY = 2**31 - 1


class IntervalTest(unittest.TestCase):
    def setUp(self):
        self.link = device.connect()
        self.addCleanup(self.link.close)
        self.hardware = device.board() != "native"
        self.module = driver_test.Module(self.link, "interval", OUTPUTS)

    def measure(self, load=None, seconds=SECONDS):
        """Returns the outputs of a measurement at the full rate, with load() beside it."""
        if not self.hardware:
            self.skipTest("No schedule with a load")
        res = self.module.run(seconds + 10, load, count=seconds * RATE, limit=FRAME)
        print(f"{self.id().rpartition('.')[2]}: {res['intervals']} intervals, shortest {res['shortest']} us, "
              f"longest {res['longest']} us, {res['below']} below {FRAME} us", flush=True)
        # The jitter has no limit here, as no requirement gives one
        self.assertEqual(res["intervals"], seconds * RATE)
        self.assertGreater(res["shortest"], 0)
        self.assertLess(res["longest"], 1.5 * 1000000 / RATE, "Lost run")
        return res
