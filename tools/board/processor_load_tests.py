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

"""Measures the load of the reference setup, applications/reference_load/, on a
board: alone, with everything around it, with a reported fault in each run, and
with a task of lower priority that never pauses.

Run by tools/board_run.py. It takes about 2 min, and needs the firmware
`<board>-load` of the driver tests and a card. That firmware ends its
configuration with /ext/nf/load.nfnet, which no other one uses. The run writes
it and four files beside it, and makes one recording of about 2 MB and removes
it. It leaves /ext/nf/main.nfnet and all other files alone, so one that ends
early leaves nothing to repair.

The cases read one run each. The table in the output has the measured times. The
execution times have no limit here, as no requirement gives one.
"""

import os
import struct
import sys
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import nfcp_check  # noqa: E402
import nfcp_put  # noqa: E402

SETUP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "applications", "reference_load")
MAIN = "/ext/nf/load.nfnet"
AROUND = "inc /ext/nf/around.nfnet\n"
# Lines of the runs with a test module, each in a copy of the reference setup: a module belongs to the stage of its
# schedule
ADDED = {
    "faults": "mod ref_fault report_fault reference_fast 1\n",
    "busy": "var ref_busy_run bool false\nmod ref_busy busy_task @ref_busy_run\n",
}
# Period of each schedule in us
PERIODS = {"reference_fast": 125, "reference_slow": 500}
OUTPUTS = [f"ref_out_{i}.out" for i in range(1, 5)]
# Time of each run in s
ALONE, WITH_ALL, WITH_FAULTS = 20, 60, 20
# Time of the busy task in s, which ends by itself after 5 s
BUSY = 4
# Longest time in s until the task is busy, which looks at its input every 10 ms. Only a task that does not start, or a
# simulation on a busy computer, needs more than a moment
BUSY_START = 30
# Time in s until a recording is closed
CLOSING = 3
# Time of a stream in s. The streams of two runs start at different times after the reset and have to overlap
STREAM = 8
# Smallest number of equal samples, 2 s
COMMON = 4000
# File for the transfer
TRANSFER = "/ext/nf/transfer.bin"
TRANSFER_SIZE = 65536
# Time between two transfers in s, in which the live values arrive
PAUSE = 0.01


def read_setup(name):
    with open(os.path.join(SETUP, name), encoding="ascii") as file:
        return file.read()


def remote_sizes(link, directory):
    """Returns {name: size} of a directory of the device, empty without the directory. Any other error stops the run,
    which removes the recordings that were not there before."""
    request = struct.pack(">H", 0) + directory.encode()
    status, _ = link.call(nfcp_check.FILE, 1, request, ok=(0, nfcp_check.NOT_FOUND))
    return {} if status else {name: size for name, _, size in nfcp_check.list_dir(link, directory)}


class Samples(nfcp_check.Stream):
    """A stream that keeps the values of each sample as they arrive."""

    def __init__(self, index, channels):
        super().__init__(index, channels)
        self.kept = []

    def add(self, payload, size):
        super().add(payload, size)
        for at in range(nfcp_check.M_FRAME_HEAD, len(payload), self.sample_size):
            self.kept.append(payload[at + 4:at + self.sample_size])


class Timing:
    """The figures of a schedule since the reset (NFCP STATE GET_SCHEDULE)."""

    def __init__(self, rsp):
        self.runs, _, self.period_max, _, self.exec_max = struct.unpack(">5I", rsp[2:22])
        self.name = rsp[22:].decode()


def timings(link):
    found = {}
    while True:
        status, rsp = link.call(nfcp_check.STATE, 3, struct.pack(">H", len(found)), ok=(0, nfcp_check.NOT_FOUND))
        if status:
            return found
        timing = Timing(rsp)
        found[timing.name] = timing


class Bench:
    """A device with the setup on its card."""

    def __init__(self, link):
        self.link = link
        nfcp_check.wait_load(link, nfcp_check.session_identity(link.info))
        # Bytes written to the card, without the recording
        self.written = 0

    def start(self, main):
        """Restarts the device with a main file. Returns the text of a failed load, else None."""
        self.put(MAIN, main.encode("ascii"))
        self.link, identity = nfcp_check.restart(self.link)
        if identity["load_state"] == nfcp_check.LOAD_COMPLETE:
            return None
        _, rsp = self.link.call(nfcp_check.STATE, 1)
        return rsp[5:].replace(b"\0", b": ").decode(errors="replace")

    def put(self, path, data):
        self.written += len(data)
        nfcp_put.put(nfcp_check, self.link, data, path)

    def now(self):
        return time.monotonic()

    def wait(self, seconds):
        self.link.receive(seconds)

    def stream(self, seconds, outputs):
        """Returns the values of the outputs in each run of the slow schedule."""
        monitors = nfcp_check.Monitors(self.link)
        index = next(i for i, e in enumerate(monitors.entries()) if e[3] == nfcp_check.M_FREE and e[1] >= len(outputs))
        monitors.open(index, 1, "reference_slow")
        for channel, output in enumerate(outputs):
            monitors.set_channel(index, channel, output)
        # Before START, as the first frame can arrive before its response
        self.link.stream = samples = Samples(index, len(outputs))
        self.link.call(nfcp_check.MONITOR, nfcp_check.M_START, bytes([index, len(outputs)]))
        self.wait(seconds)
        monitors.stop(index)
        if samples.errors or samples.gaps:
            raise nfcp_check.CheckError(f"Stream with gaps {samples.gaps[:3]}, errors {samples.errors[:3]}")
        return samples.kept

    def switch(self, name, on):
        value = struct.pack(">BI", nfcp_check.VTYPE["bool"], on)
        self.link.call(nfcp_check.PARAM, 3, value + name.encode())

    def transfer(self, seconds):
        """Live values, and a file to the device, from it and checked by it, until the time is over."""
        data = bytes(range(256)) * (TRANSFER_SIZE // 256)
        self.put(TRANSFER, data)
        monitors = nfcp_check.Monitors(self.link)
        index = next(i for i, e in enumerate(monitors.entries()) if e[3] == nfcp_check.M_FREE)
        # Every 8th run: 1000 samples per second beside the file
        monitors.open(index, 8, "reference_fast")
        monitors.set_channel(index, 0, "ref_rate_x.out")
        monitors.start(index, 1)
        end, count = self.now() + seconds, 0
        while count == 0 or self.now() < end:
            if nfcp_check.read_file(self.link, TRANSFER, len(data)) != data:
                raise nfcp_check.CheckError("Other content of transferred file")
            nfcp_check.file_crc_check(self.link, TRANSFER, data)
            count += 1
            self.wait(PAUSE)
        monitors.stop(index)
        self.link.call(nfcp_check.FILE, nfcp_check.F_REMOVE, TRANSFER.encode())
        return count


def common(first, second):
    """Returns the number of samples that two streams of the same signals have in common, 0 if they
    differ. The streams start at different runs, and a signal can repeat, so each place where the
    later one could start is tried."""
    found = 0
    for a, b in ((first, second), (second, first)):
        for at, sample in enumerate(a):
            count = min(len(a) - at, len(b))
            if count > found and sample == b[0] and a[at:at + count] == b[:count]:
                found = count
    return found


class LoadTest(unittest.TestCase):
    bench_type = Bench

    @classmethod
    def setUpClass(cls):
        cls.results = {}
        cls.notes = []
        bench = cls.bench_type(device.connect())
        main = cls.main_file()
        if not main.endswith(AROUND):
            raise ValueError("Expected around.nfnet in last line of main file")
        alone = main[:-len(AROUND)]
        try:
            for name in ("reference.nfnet", "around.nfnet"):
                bench.put(f"/ext/nf/{name}", cls.setup_file(name).encode("ascii"))
            head, end, rest = cls.setup_file("reference.nfnet").rpartition("end reference")
            for name, lines in ADDED.items():
                bench.put(f"/ext/nf/{name}.nfnet", (head + lines + end + rest).encode("ascii"))
            # A failed run is the failure of its cases, and the next one goes on
            for name, text, measure in (("alone", alone, cls.run_alone), ("with all", main, cls.run_with_all),
                                        ("faults", alone.replace("/reference.", "/faults."), cls.run_alone),
                                        ("busy", alone.replace("/reference.", "/busy."), cls.run_busy)):
                try:
                    stopped = bench.start(text)
                    cls.results[name] = stopped or (measure(bench), timings(bench.link))
                except nfcp_check.CheckError as error:
                    cls.results[name] = str(error)
        finally:
            cls.notes.append(f"{bench.written} B written to the card")
            bench.link.close()
        cls.print_table()

    @staticmethod
    def main_file():
        return read_setup(f"{device.board()}.nfnet")

    @staticmethod
    def setup_file(name):
        return read_setup(name)

    @classmethod
    def run_alone(cls, bench):
        values = bench.stream(STREAM, OUTPUTS)
        bench.wait(ALONE - STREAM)
        return values

    @classmethod
    def run_busy(cls, bench):
        """Returns the samples of the output that tells whether the task is busy."""
        bench.switch("ref_busy_run", True)
        end = time.monotonic() + BUSY_START
        # A short stream shows the output. The time of a simulation passes in it
        while not any(any(value) for value in bench.stream(0.1, ["ref_busy.busy"])[-1:]) and time.monotonic() < end:
            pass
        values = bench.stream(BUSY, ["ref_busy.busy"])
        bench.switch("ref_busy_run", False)
        return values

    @classmethod
    def run_with_all(cls, bench):
        before = remote_sizes(bench.link, "/ext/rec")
        # The setup itself ends the recording after 10 s, long before the end of the run
        bench.switch("ref_record", True)
        count = bench.transfer(WITH_ALL)
        bench.switch("ref_record", False)
        bench.wait(CLOSING)
        for name, size in remote_sizes(bench.link, "/ext/rec").items():
            if name not in before:
                cls.notes.append(f"recording {size} B, {count} transfers of {TRANSFER_SIZE} B")
                bench.written += size
                bench.link.call(nfcp_check.FILE, nfcp_check.F_REMOVE, f"/ext/rec/{name}".encode())
        return count

    @classmethod
    def print_table(cls):
        print(f"{'':10} {'schedule':16} {'runs':>8} {'period max us':>14} {'exec max us':>12}")
        for name, result in cls.results.items():
            if isinstance(result, str):
                print(f"{name:10} {result}")
                continue
            for timing in result[1].values():
                print(f"{name:10} {timing.name:16} {timing.runs:8} {timing.period_max:14} {timing.exec_max:12}")
        for note in cls.notes:
            print(note)

    def result(self, name):
        """Returns the values and the timings of a run."""
        result = self.results[name]
        if isinstance(result, str):
            self.fail(result)
        return result

    def check_rates(self, name, seconds):
        """No run is lost: the time between two runs never reaches one and a half periods."""
        found = self.result(name)[1]
        for schedule, period in PERIODS.items():
            timing = found[schedule]
            with self.subTest(schedule=schedule):
                self.assertGreater(timing.runs, seconds * 1000000 / period * 0.99)
                self.assertLess(timing.period_max, period * 1.5)

    # @verifies nffw-exec-8@3
    def test_alone(self):
        self.check_rates("alone", ALONE)

    # The log gets 4000 lines per second, more than a serial port at 115200 baud can send
    # @verifies nffw-exec-8@3
    # @verifies nffw-exec-10@1
    def test_with_all(self):
        """Live values, a recording, a file transfer and a full log."""
        self.check_rates("with all", WITH_ALL)

    # @verifies nffw-mon-6@1
    def test_faults(self):
        """A reported fault in each run changes neither the times nor the outputs."""
        self.check_rates("faults", WITH_FAULTS)
        self.assertGreater(common(self.result("alone")[0], self.result("faults")[0]), COMMON, "Outputs differ")

    # @verifies nffw-exec-9@2
    def test_busy(self):
        """A task of lower priority uses the processor without a pause."""
        self.check_rates("busy", BUSY)
        values = self.result("busy")[0]
        # Busy in each sample, else the run shows nothing
        self.assertGreater(len(values), 0.9 * BUSY * 1000000 / PERIODS["reference_slow"])
        self.assertTrue(all(any(value) for value in values), "Task not busy")


if __name__ == "__main__":
    unittest.main()
