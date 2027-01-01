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
Tests of a program that runs for some time, with its clock and its log, over
NFCP. Uses the program of the target fault, a test build of the simulator:
NODEFLIGHT_FAULT_CLOCK_S=<s> sets the time at its start, and the module
report_fault reports a fault in the runs of a schedule.

Run from the root of the repository, after a build, with:
    python3 -I tools/operation_tests.py
"""

import os
import re
import struct
import subprocess
import sys
import time
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import nfcp_check  # noqa: E402
import nfrec  # noqa: E402
import sim_tests  # noqa: E402

PROGRAM = os.path.join(sim_tests.ROOT, "out", "fault", "nodeflight")

# A log line: the time, the task and the text
LINE = re.compile(r"^ *(\d+):(\d\d):(\d\d)\.(\d{3})  (.{16,}?): (.*)$", re.MULTILINE)

WRAP_US = 2**32


def recording_example():
    """Returns the lines of docs/modules/recorder.md that record a flight."""
    with open(os.path.join(sim_tests.ROOT, "docs", "modules", "recorder.md"), encoding="utf-8") as file:
        text = file.read().split("## Recording of a flight\n")[1].split("\n## ")[0]
    return re.search(r"^```\n(.*?)^```$", text, re.DOTALL | re.MULTILINE).group(1)


class OperationTest(sim_tests.InteractiveTest):
    # The tests of the base class run in sim_tests.py
    for name in dir(sim_tests.InteractiveTest):
        if name.startswith("test_"):
            locals()[name] = None
    del name

    def operate(self, netlist, **settings):
        """Starts the program, and returns it with an open session after a complete load."""
        with open(self.path("log"), "wb") as log:
            process = subprocess.Popen(
                [PROGRAM], stdout=log, stderr=subprocess.STDOUT,
                env=self.environment(L1CONF=self.image(netlist), NFCP=self.path("nfcp.sock"), **settings))
        self.addCleanup(self.stop, process)
        self.wait(process, lambda: b": load: complete\n" in self.read_log())
        return process, self.link()

    def wait(self, process, condition):
        limit = time.monotonic() + sim_tests.TIMEOUT
        while not condition():
            self.assertIsNone(process.poll(), self.read_log())
            self.assertLess(time.monotonic(), limit, self.read_log())
            time.sleep(0.02)

    def lines(self):
        """Returns [(time in ms, text)] of the log so far."""
        return [(((int(h) * 60 + int(m)) * 60 + int(s)) * 1000 + int(ms), text)
                for h, m, s, ms, _, text in LINE.findall(self.read_log().decode("ascii"))]

    # @verifies nffw-mon-5@1
    def test_reported_faults(self):
        """A fault in each run and a rare one: the log has both with the right numbers, and a few lines in all."""
        process, link = self.operate("""\
begin boot 0.1
per ser_nfcp host_socket
var lock bool false
mod - nfcp ser_nfcp @lock
sch base 2
mod - sch_sim base 1000
mod often report_fault base 1
mod rare report_fault base 1500
end boot
""")

        def faults():
            """Returns {name: [(time in ms, number)]}."""
            found = {}
            for at, text in self.lines():
                if text.startswith("[fault]: "):
                    kind, name, number = re.fullmatch(r"\[fault\]: (\S+) (\S+) x(\d+)", text).groups()
                    self.assertEqual(kind, "test.fault")
                    found.setdefault(name, []).append((at, int(number)))
            return found

        def total(name):
            return sum(number for _, number in faults().get(name, []))

        self.run_until(link, 1000000)
        self.wait(process, lambda: total("often") > 0)
        self.assertNotIn("rare", faults())
        self.run_until(link, 4000000)
        self.wait(process, lambda: (total("often"), total("rare")) == (4000, 2))
        for name, lines in faults().items():
            times = [at for at, _ in lines]
            # The time of a line is a little after that of the comparison, so two can be closer by that much
            self.assertTrue(all(b - a >= 9900 for a, b in zip(times, times[1:])), (name, times))
        # Nothing new, no line
        count = len(self.lines())
        time.sleep(0.5)
        self.assertEqual([text for _, text in self.lines()[count:] if text.startswith("[fault]")], [])

    def test_recording_of_flights(self):
        """The example with two recorders behind the arming gate, which records until 2 s after the disarming."""
        disk = self.path("ext.disk")
        subprocess.run(["mformat", "-C", "-i", disk, "-T", "8192", "-h", "2", "-s", "32", "::"], check=True)
        # The same lines, with parameters in place of the receiver and the sensor
        example = re.sub(r"\b(rc|imu)\.(\w+)", r"@\2", recording_example())
        process, link = self.operate(f"""\
begin boot 0.1
per ser_nfcp host_socket
var lock bool false
mod - nfcp ser_nfcp @lock
mod ext host_disk
sch radio 2
mod - sch_sim radio 100
sch fast 3
mod - sch_sim fast 8000
var pre_arm bool false
var arm bool false
var good bool true
var ch1 float 0.25
var ch2 float 0
var ch3 float 0
var ch4 float 0
var gyro_x float 1.5
var gyro_y float 0
var gyro_z float 0
mod gate arming_gate radio @pre_arm @arm @good @good
{example}end boot
""", FAULT_DISK=disk)
        now = 0

        def run(seconds):
            """Runs in steps that are shorter than the buffers last, since the simulation is faster than the disk."""
            nonlocal now
            end = now + round(seconds * 1000000)
            while now < end:
                now = min(now + 200000, end)
                self.run_until(link, now)
                time.sleep(0.01)

        def switch(name, value):
            link.call(nfcp_check.PARAM, 3, struct.pack(">BI", 2, value) + name.encode())

        def fly(seconds):
            """The arming sequence, a flight, and the disarming by the switch."""
            switch("pre_arm", 1)
            run(0.05)
            switch("arm", 1)
            run(seconds)
            switch("arm", 0)
            switch("pre_arm", 0)

        def finished():
            return [text for _, text in self.lines() if text.startswith("recorded ")]

        run(3)
        self.assertEqual(nfcp_check.list_dir(link, "/ext/rec"), [])
        fly(1)
        run(1.9)
        self.assertEqual(finished(), [])
        run(0.5)
        self.wait(process, lambda: len(finished()) == 2)
        # Disarmed for 0.5 s
        fly(1)
        run(0.45)
        fly(1)
        run(1.9)
        self.assertEqual(len(finished()), 2)
        run(0.5)
        self.wait(process, lambda: len(finished()) == 4)
        self.assertTrue(all(text.endswith(" samples, 0 dropped") for text in finished()), finished())

        records = {}
        for name, _, size in nfcp_check.list_dir(link, "/ext/rec"):
            record = nfrec.decode(nfcp_check.read_file(link, "/ext/rec/" + name, size))
            self.assertEqual([sample.number for sample in record.samples], list(range(len(record.samples))))
            records.setdefault(record.schedule, []).append(record)
        # Armed for 100 runs of 10 ms, and recorded for the 199 after them in which time is left
        flights = [[1] * 100 + [0] * 199, [1] * 100 + [0] * 50 + [1] * 100 + [0] * 199]
        sticks, tuning = records["radio"], records["fast"]
        self.assertEqual([[int(sample.values[4]) for sample in record.samples] for record in sticks], flights)
        self.assertEqual({sample.values[0] for record in sticks for sample in record.samples}, {0.25})
        self.assertEqual({sample.values[0] for record in tuning for sample in record.samples}, {1.5})
        self.assertEqual([channel.name for channel in tuning[0].channels], ["@gyro_x", "@gyro_y", "@gyro_z"])
        for record, flight in zip(tuning, flights):
            # 20 samples in each run of `radio`, which can start and end a part of one earlier or later
            self.assertAlmostEqual(len(record.samples), 20 * len(flight), delta=20)

    # @verifies nffw-exec-15@1
    def test_clock_wrap(self):
        """The clock of the process as that of a device, from shortly before its microseconds wrap in 32 bits.

        A radio without a signal triggers the schedule, so that it runs by the clock. The model time past this point is
        in test_clock_wraps of sim_tests.py. The clock of a chip is below this one, and not in a simulation.
        """
        ahead = 3
        process, link = self.operate("""\
begin boot 0.1
per ser_nfcp host_socket
var lock bool false
mod - nfcp ser_nfcp @lock
mod mon monitor 4 4096
per port host_stdio
sch radio 2
mod rc crsf port radio 10
mod dt time_diff_f radio
sch slow 1
mod - sch_decim radio slow 4
mod beat heartbeat_source slow
mod runs heartbeat_monitor radio beat.out 10
mod permit arming_always radio
mod armed arming_to_bool radio permit.out
end boot
""", FAULT_CLOCK_S=WRAP_US // 1000000 - ahead)
        samples = []

        class Recorder(nfcp_check.Stream):
            def add(self, payload, size):
                super().add(payload, size)
                for at in range(nfcp_check.M_FRAME_HEAD, len(payload), self.sample_size):
                    samples.append(struct.unpack(">IfII", payload[at:at + self.sample_size]))

        self.monitor(link, "radio", ["dt.out", "runs.healthy", "armed.out"])
        link.stream = Recorder(0, 3)
        # The first table of the log is after 1 s, before the wrap, and the second one after 11 s
        table = "ID ................name ....state time ...prio free"
        limit = time.monotonic() + sim_tests.TIMEOUT
        while [text for _, text in self.lines()].count(table) < 2 or not self.lines()[-1][1].startswith("radio "):
            self.assertIsNone(process.poll(), self.read_log())
            self.assertLess(time.monotonic(), limit, self.read_log())
            link.receive(0.1)
        self.assertEqual((link.stream.errors, link.stream.gaps), ([], []))

        # The schedule slow runs after the first ones of radio, and its heartbeat is from before the wrap in some runs
        # No time is near 2^32 us, which a wrong difference over the wrap would be
        self.assertGreater(link.stream.elapsed, (ahead + 2) * 1000000)
        self.assertLess(link.stream.elapsed, sim_tests.TIMEOUT * 1000000)
        for time_us, seconds, healthy, armed in samples[8:]:
            # Both from the same clock, one after the other, and another task can run in between
            self.assertAlmostEqual(seconds, time_us / 1e6, delta=1)
            self.assertEqual((healthy, armed), (1, 1))
        _, rsp = link.call(nfcp_check.STATE, 3, struct.pack(">H", 0))
        for duration in struct.unpack(">4I", rsp[6:22]):
            self.assertLess(duration, sim_tests.TIMEOUT * 1000000)

        text = [text for _, text in self.lines()]
        shares = [int(share) for line in text[len(text) - text[::-1].index(table):]
                  for share in re.findall(r" +(-?\d+)% ", line)]
        self.assertTrue(all(0 <= share <= 100 for share in shares), shares)
        # Each share is rounded down, and the tasks of the kernel take the rest
        self.assertGreater(sum(shares), 100 - 2 * len(shares), shares)


if __name__ == "__main__":
    unittest.main()
