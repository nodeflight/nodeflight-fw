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
Tests of the reference setup for the load, applications/reference_load/, in
the simulator: it loads, its schedules keep their rates, and its signals move.
The load itself is measured on a board. Uses the program of the target fault,
whose module host_disk is the disk `ext`.

Run from the root of the repository, after a build, with:
    python3 -I tools/reference_load_tests.py
"""

import collections
import math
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
SETUP = os.path.join(sim_tests.ROOT, "applications", "reference_load")
BOARD = "nucleo-f746zg.nfnet"

# Type of a parameter, docs/nfcp-specification.md
BOOL = 2

# As /int/boot.nfnet of a board
BOOT = """begin boot 0.1
per ser_nfcp host_socket
var lock bool false
mod - nfcp ser_nfcp @lock
mod mon monitor 4 8192
mod ext host_disk
end boot
inc /ext/nf/main.nfnet
"""


def read(name):
    with open(os.path.join(SETUP, name), encoding="ascii") as file:
        return file.read()


class ReferenceLoadTest(sim_tests.InteractiveTest):
    # The tests of the base class run in sim_tests.py
    for name in dir(sim_tests.InteractiveTest):
        if name.startswith("test_"):
            locals()[name] = None
    del name

    def load(self, main):
        """Starts the program with a disk that holds the setup, and returns it with a link after a complete load."""
        disk = self.path("disk")
        # Simulated time in place of the timer, which a computer does not have
        main, timers = re.subn(r"^per tim_reference .*$", "", main, flags=re.MULTILINE)
        reference, sources = re.subn(r"\bsch_timer tim_reference\b", "sch_sim", read("reference.nfnet"))
        self.assertEqual((timers, sources), (1, 1))
        for command in (["mformat", "-C", "-i", disk, "-T", "16384", "-h", "2", "-s", "32", "::"],
                        ["mmd", "-i", disk, "::/nf"]):
            subprocess.run(command, check=True)
        for name, text in (("main", main), ("reference", reference), ("around", read("around.nfnet"))):
            with open(self.path(name), "w", encoding="ascii") as file:
                file.write(text)
            subprocess.run(["mcopy", "-i", disk, self.path(name), f"::/nf/{name}.nfnet"], check=True)
        with open(self.path("log"), "wb") as log:
            process = subprocess.Popen(
                [PROGRAM], stdout=log, stderr=subprocess.STDOUT,
                env=self.environment(L1CONF=self.image(BOOT), NFCP=self.path("nfcp.sock"), FAULT_DISK=disk))
        self.addCleanup(self.stop, process)
        self.wait_log(process, ": load: complete\n")
        return process, self.link()

    def wait_log(self, process, text):
        limit = time.monotonic() + sim_tests.TIMEOUT
        while text.encode() not in self.read_log():
            self.assertIsNone(process.poll(), self.read_log())
            self.assertLess(time.monotonic(), limit, self.read_log())
            time.sleep(0.01)

    def runs(self, link):
        return {name: runs for name, runs, _ in nfcp_check.schedules(link)}

    def test_contents(self):
        """The numbers that the head of the file and the requirement give."""
        nodes = collections.defaultdict(collections.Counter)
        for line in read("reference.nfnet").splitlines():
            words = line.split()
            if words[:1] == ["mod"] and words[1] != "-":
                nodes[words[3]][words[2]] += 1
        fast, slow = nodes.pop("reference_fast"), nodes.pop("reference_slow")
        self.assertEqual(nodes, {})
        arithmetic = ("add_f", "sub_f", "mul_f", "clamp_f")
        self.assertEqual((fast["sin_f"], fast["lowpass2_f"] + fast["notch_f"], sum(fast[name] for name in arithmetic)),
                         (3, 12, 12))
        self.assertEqual((slow["int_limit_f"], slow["der_f"], sum(slow[name] for name in arithmetic)), (3, 3, 30))

    def test_alone(self):
        """Without the last line of the board: the two rates, and outputs that stay in their range and move."""
        main = read(BOARD)
        self.assertEqual(main.splitlines()[-1], "inc /ext/nf/around.nfnet")
        _, link = self.load(main.rsplit("inc ", 1)[0])
        samples = []

        class Recorder(nfcp_check.Stream):
            def add(self, payload, size):
                super().add(payload, size)
                for at in range(nfcp_check.M_FRAME_HEAD, len(payload), self.sample_size):
                    samples.append(struct.unpack(">I4f", payload[at:at + self.sample_size])[1:])

        self.monitor(link, "reference_slow", [f"ref_out_{i}.out" for i in range(1, 5)])
        link.stream = Recorder(0, 4)
        self.run_until(link, 1000000 - 1)
        self.receive_samples(link, link.stream, 2000)
        self.assertEqual(self.runs(link), {"reference_fast": 8000, "reference_slow": 2000})
        for values in zip(*samples):
            self.assertTrue(all(0 <= value <= 1 for value in values))
            self.assertGreater(len(set(values)), 1000)

    def test_with_all(self):
        """The recording has each run of the fast schedule, and the log has its lines."""
        process, link = self.load(read(BOARD))

        def record(on):
            link.call(nfcp_check.PARAM, 3, struct.pack(">BI", BOOL, on) + b"ref_record")

        # The simulated time does not wait for the disk, so each recording is shorter than the ring
        for number in (1, 2):
            record(True)
            self.run_until(link, number * 200000 - 100000)
            record(False)
            self.run_until(link, number * 200000)
            self.wait_log(process, f"recorded /ext/rec/{number:05}.nfrec: 800 samples, 0 dropped\n")
        self.assertEqual(self.runs(link), {"reference_fast": 3200, "reference_slow": 800, "reference_log": 200})
        log = self.read_log().decode("ascii")
        for name in re.findall(r"^mod (\S+) print_f", read("around.nfnet"), re.MULTILINE):
            self.assertRegex(log, rf": {name} -?\d+\.\d{{3}}\n")
        self.stop(process)
        subprocess.run(["mcopy", "-i", self.path("disk"), "::/rec/00002.nfrec", self.path("record")], check=True)
        record = nfrec.read(self.path("record"))
        self.assertEqual((record.schedule, len(record.samples)), ("reference_fast", 800))
        for values in zip(*(sample.values for sample in record.samples)):
            self.assertTrue(all(math.isfinite(value) for value in values))
            self.assertGreater(len(set(values)), 400)

    def test_recording_ends_by_itself(self):
        """A host that is gone leaves ref_record true. The card gets 10 s, and then nothing."""
        process, link = self.load(read(BOARD))
        link.call(nfcp_check.PARAM, 3, struct.pack(">BI", BOOL, True) + b"ref_record")
        self.run_until(link, 9900000)
        self.assertNotIn(b": recorded ", self.read_log())
        self.run_until(link, 12000000)
        # The simulated time is faster than the disk, so samples can be dropped
        self.wait_log(process, " dropped\n")
        self.run_until(link, 15000000)
        found = re.findall(r"recorded (\S+): (\d+) samples, (\d+) dropped\n", self.read_log().decode("ascii"))
        self.assertEqual([name for name, _, _ in found], ["/ext/rec/00001.nfrec"])
        self.assertAlmostEqual(int(found[0][1]) + int(found[0][2]), 80000, delta=32)
        self.stop(process)
        self.assertEqual(self.files("rec"), ["::/rec/00001.nfrec"])

    def files(self, directory):
        listing = subprocess.run(["mdir", "-b", "-i", self.path("disk"), f"::/{directory}"], check=True,
                                 capture_output=True, text=True)
        return [line for line in listing.stdout.splitlines() if not line.endswith("/")]


if __name__ == "__main__":
    unittest.main()
