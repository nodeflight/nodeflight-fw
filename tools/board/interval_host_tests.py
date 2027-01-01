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
Measures the jitter of a schedule at 8 kHz beside a full log and the host access,
on the firmware <board>-interval of the driver tests. Needs no wire, and writes
nothing to the card. tools/board_run.py starts it.
"""

import os
import sys
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from interval import ANY, SECONDS, IntervalTest  # noqa: E402
import nfcp_check  # noqa: E402

FILE = "/int/reference.nfnet"


class HostTest(IntervalTest):
    def test_counts(self):
        """The module counts each interval once, and those below the limit."""
        for limit, below in ((ANY, 50), (0, 0)):
            with self.subTest(limit=limit):
                res = self.module.run(10, count=50, limit=limit)
                self.assertEqual((res["intervals"], res["below"]), (50, below))
                self.assertLessEqual(res["shortest"], res["longest"])

    def test_log(self):
        """4000 lines of the log per second."""
        self.measure()

    def test_host(self):
        """The log, live values, and a file that the computer reads again and again."""
        def load():
            size = {name: size for name, _, size in nfcp_check.list_dir(self.link, "/int")}[os.path.basename(FILE)]
            end = time.monotonic() + SECONDS
            while time.monotonic() < end:
                nfcp_check.read_file(self.link, FILE, size)
        self.measure(load)


if __name__ == "__main__":
    unittest.main()
