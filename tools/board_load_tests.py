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
Tests of tools/board/processor_load_tests.py, the measurement of the load on a board,
with the simulator in place of the board. The simulated time has no load, so the
cases have to pass, and to fail with a disturbed setup.

Run from the root of the repository, after a build, with:
    python3 -I tools/board_load_tests.py
"""

import io
import os
import re
import subprocess
import sys
import time
import unittest
from unittest import mock

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
sys.path.insert(0, os.path.join(TOOLS, "board"))
import processor_load_tests  # noqa: E402
import nfcp_check  # noqa: E402
import reference_load_tests  # noqa: E402
import sim_tests  # noqa: E402

FORMER = "# Former file\n"
# Longest time in us from the first or last sample of a stream to its start or end, both together: two samples of 8 runs
# at half the rate of the fast schedule
LAST_SAMPLE = 2 * 8 * 250
TIMER = re.compile(r"^per tim_reference .*$", re.MULTILINE)


class SimulatedBench(processor_load_tests.Bench):
    """The time passes only in wait()."""

    def __init__(self, link):
        super().__init__(link)
        # Time of the start of each stream in us
        self.begun = {}

    def now(self):
        return sim_tests.InteractiveTest.state(self.link)[0] / 1000000

    def wait(self, seconds):
        start = round(self.now() * 1000000)
        end = start + round(seconds * 1000000)
        # A stream starts at the time of the first wait after its start
        self.begun.setdefault(self.link.stream, start)
        self.link.reached = None
        self.link.call(nfcp_check.SIM, nfcp_check.S_RUN_UNTIL, end.to_bytes(8, "big"))
        while self.link.reached is None:
            self.link.receive(0.01)
        # The time of the model is over before all frames are here, and one that is not full comes later
        stream = self.link.stream
        if stream is None or nfcp_check.Monitors(self.link).entry(stream.index)[3] != nfcp_check.M_RUNNING:
            return
        limit = time.monotonic() + sim_tests.TIMEOUT
        while self.begun[stream] + stream.elapsed < end - LAST_SAMPLE:
            if time.monotonic() > limit:
                raise nfcp_check.CheckError(f"Stream ends {end - self.begun[stream] - stream.elapsed} us early")
            self.link.receive(0.01)


class BoardLoadTest(sim_tests.InteractiveTest):
    # The tests of the base class run in sim_tests.py
    for name in dir(sim_tests.InteractiveTest):
        if name.startswith("test_"):
            locals()[name] = None
    del name

    def measure(self, edit=lambda name, text: text, added=processor_load_tests.ADDED, **limits):
        """Runs the program of the board on a disk of its own. Returns {case: outcome} and the output."""
        disk = self.path("disk")
        subprocess.run(["mformat", "-C", "-i", disk, "-T", "16384", "-h", "2", "-s", "32", "::"], check=True)
        subprocess.run(["mmd", "-i", disk, "::/nf"], check=True)
        with open(self.path("former"), "w", encoding="ascii") as file:
            file.write(FORMER)
        subprocess.run(["mcopy", "-i", disk, self.path("former"), "::/nf/main.nfnet"], check=True)
        port = self.path("nfcp.sock")
        # The process starts itself again at a reset, with the same log
        with open(self.path("log"), "wb") as log:
            process = subprocess.Popen(
                [reference_load_tests.PROGRAM], stdout=log, stderr=subprocess.STDOUT,
                env=self.environment(L1CONF=self.image(reference_load_tests.BOOT.replace("/main.", "/load.")), NFCP=port, FAULT_DISK=disk))
        self.addCleanup(self.stop, process)
        nfcp_check.wait_port(port, False, sim_tests.TIMEOUT)

        class Case(processor_load_tests.LoadTest):
            bench_type = SimulatedBench

            @staticmethod
            def main_file():
                return edit("main", TIMER.sub("", processor_load_tests.read_setup("nucleo-f746zg.nfnet")))

            @staticmethod
            def setup_file(name):
                text = processor_load_tests.read_setup(name)
                return edit(name, re.sub(r"\bsch_timer tim_reference\b", "sch_sim", text))

        # The task that advances the time has the priority of the busy task, so that run is slow here
        short = {"ALONE": 0.5, "WITH_ALL": 0.5, "WITH_FAULTS": 0.5, "STREAM": 0.4, "COMMON": 700,
                 "TRANSFER_SIZE": 2048, "PAUSE": 0.25, "CLOSING": 0.5, "BUSY": 0.25}
        with mock.patch.multiple(processor_load_tests, ADDED=added, **short, **limits), \
                mock.patch.object(processor_load_tests.device, "connect", self.link), \
                mock.patch("sys.stdout", new_callable=io.StringIO) as output:
            result = unittest.TestResult()
            unittest.defaultTestLoader.loadTestsFromTestCase(Case).run(result)
        self.stop(process)
        self.maxDiff = None
        self.assertEqual([text for case, text in result.errors], [])
        subprocess.run(["mcopy", "-n", "-i", disk, "::/nf/main.nfnet", self.path("after")], check=True)
        with open(self.path("after"), encoding="ascii") as file:
            self.assertEqual(file.read(), FORMER)
        listing = subprocess.run(["mdir", "-b", "-i", disk, "::/rec", "::/nf"], check=True, capture_output=True,
                                 text=True)
        self.assertNotIn(".nfrec", listing.stdout)
        self.assertNotIn("transfer", listing.stdout)
        failed = {re.search(r"test_\w+", str(case))[0] for case, _ in result.failures + result.errors}
        skipped = {re.search(r"test_\w+", str(case))[0] for case, _ in result.skipped}
        return failed, skipped, output.getvalue(), result

    def test_passes(self):
        failed, skipped, output, result = self.measure()
        self.assertEqual((failed, skipped), (set(), set()), str(result.failures + result.errors))
        self.assertRegex(output, r"alone +reference_fast +\d+ +125 +\d+\n")
        self.assertRegex(output, r"recording \d+ B, \d+ transfers of 2048 B\n")
        written = int(re.search(r"(\d+) B written to the card\n", output)[1])
        self.assertGreater(written, int(re.search(r"recording (\d+) B", output)[1]) + 2048)

    def test_lost_runs(self):
        """A source at half the rate loses each second run."""
        def edit(name, text):
            return text.replace("sch_sim reference_fast 8000", "sch_sim reference_fast 4000")
        self.assertEqual(self.measure(edit)[0], {"test_alone", "test_with_all", "test_faults", "test_busy"})

    def test_other_outputs(self):
        """A slightly different parameter in the run with faults, whose file is made last."""
        made = []

        def edit(name, text):
            made.append(name)
            return text.replace("ref_base float 0.4 ", "ref_base float 0.4001 ") if made.count(name) == 2 else text
        self.assertEqual(self.measure(edit)[0], {"test_faults"})

    def test_firmware_without_test_modules(self):
        added = {name: lines.replace(" report_fault ", " report_faultx ").replace(" busy_task ", " busy_taskx ")
                 for name, lines in processor_load_tests.ADDED.items()}
        failed, skipped, output, _ = self.measure(added=added)
        self.assertEqual((failed, skipped), ({"test_faults", "test_busy"}, set()))
        self.assertIn("Unknown type busy_taskx", output)

    def test_task_not_busy(self):
        added = {**processor_load_tests.ADDED, "busy": processor_load_tests.ADDED["busy"].replace(
            "@ref_busy_run\n", "@ref_reset\n")}
        self.assertEqual(self.measure(added=added, BUSY_START=0)[0], {"test_busy"})

    def test_error_is_no_missing_directory(self):
        """The run removes each recording that was not there before, so an error must not look like no recordings."""
        link = mock.Mock()
        link.call.side_effect = nfcp_check.CheckError("Status BUSY")
        with self.assertRaises(nfcp_check.CheckError):
            processor_load_tests.remote_sizes(link, "/ext/rec")
        self.assertEqual(link.call.call_args.kwargs["ok"], (0, nfcp_check.NOT_FOUND))

    def test_failed_load(self):
        """One wrong file fails the run that uses it, and the others go on."""
        def edit(name, text):
            return text + "\nunknown\n" if name == "around.nfnet" else text
        self.assertEqual(self.measure(edit)[0], {"test_with_all"})


if __name__ == "__main__":
    unittest.main()
