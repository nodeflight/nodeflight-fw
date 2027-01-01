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
Measures the jitter of a schedule at 8 kHz beside a recording of 4 of its values,
on the firmware <board>-interval of the driver tests. Needs no wire. Writes a
recording of about 2 MB to the card, and removes it. tools/board_run.py starts
it.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from interval import IntervalTest  # noqa: E402
import nfcp_check  # noqa: E402
import processor_load_tests  # noqa: E402

# The setup ends the recording after this time in s
RECORDING = 10


class CardTest(IntervalTest):
    def test_recording(self):
        """The recording lasts as long as the measurement."""
        bench = processor_load_tests.Bench(self.link)
        before = processor_load_tests.remote_sizes(self.link, "/ext/rec")
        try:
            self.measure(lambda: bench.switch("ref_record", True), RECORDING)
        finally:
            bench.switch("ref_record", False)
            bench.wait(processor_load_tests.CLOSING)
            sizes = processor_load_tests.remote_sizes(self.link, "/ext/rec")
            made = {name: size for name, size in sizes.items() if name not in before}
            for name in made:
                self.link.call(nfcp_check.FILE, nfcp_check.F_REMOVE, f"/ext/rec/{name}".encode())
        print(f"Recordings, removed again: {made}", flush=True)
        # 4 values of 4 bytes in each run
        self.assertGreater(sum(made.values()), RECORDING * 8000 * 16 * 0.9, "No whole recording")


if __name__ == "__main__":
    unittest.main()
