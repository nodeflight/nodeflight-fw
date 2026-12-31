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
Tests of the simulation on the process of the native target: the batch mode
with its records and errors, and the interactive mode on the Unix socket.
Uses the program out/native/nodeflight and the image of the deployment
native-sim, as built, and makes images of other netlists with mtools.

Run from the root of the repository, after a build, with:
    python3 -I tools/sim_tests.py
"""

import hashlib
import io
import itertools
import math
import os
import re
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
import config_digest  # noqa: E402
import nfcp_check  # noqa: E402
import nfrec  # noqa: E402

PROGRAM = os.path.join(ROOT, "out", "native", "nodeflight")
DEPLOYMENT = os.path.join(ROOT, "deployments", "native-sim")
IMAGE = os.path.join(ROOT, "out", "native-sim", "l1conf.img")
IMAGE_LOG_ONLY = os.path.join(ROOT, "out", "native", "l1conf.img")
MAKE_IMAGE = os.path.join(ROOT, "builddef", "lib", "l1conf", "l1conf.sh")

# Seconds before a process that hangs fails its test
TIMEOUT = 30

SIM, MONITOR = nfcp_check.SIM, nfcp_check.MONITOR

# The channels of the arming example, in the order of the gate
GATE_INPUTS = ("pre_arm", "arm", "arm_criteria", "run_criteria")


def arming_example():
    """Returns the netlist, the input table and the expected (number, time_us, armed) of docs/simulation.md."""
    with open(os.path.join(ROOT, "docs", "simulation.md"), encoding="utf-8") as file:
        text = file.read().split("## Example: arming sequence\n")[1].split("\n## ")[0]
    netlist = re.search(r"^```\n(begin .*?)^```$", text, re.DOTALL | re.MULTILINE).group(1)
    table = re.search(r"^```csv\n(.*?)^```$", text, re.DOTALL | re.MULTILINE).group(1)
    changes = [tuple(map(int, row)) for row in re.findall(r"^\| (\d+) +\| (\d+) +\| (\d+) +\|", text, re.MULTILINE)]
    return netlist, table, changes


def value_changes(samples):
    """Returns (number, time, values...) of the first sample and of each with other values than the one before."""
    changes, time_us, last = [], 0, None
    for number, (step, *values) in enumerate(samples):
        time_us += step
        if values != last:
            changes.append((number, time_us, *values))
        last = values
    return changes


class SimTest(unittest.TestCase):
    """A directory per test, and the processes and links of the test, which end with it."""

    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="nfsim-")
        self.addCleanup(directory.cleanup)
        self.dir = directory.name

    def path(self, *names):
        return os.path.join(self.dir, *names)

    def image(self, netlist, name="custom"):
        """Makes the image of a netlist and returns its path."""
        os.mkdir(self.path(name))
        with open(self.path(name, "boot.nfnet"), "w", encoding="ascii") as file:
            file.write(netlist)
        image = self.path(name + ".img")
        subprocess.run([MAKE_IMAGE, "image", "readelf", image, PROGRAM, self.path(name, "boot.nfnet")], check=True)
        return image

    def record(self, name, channels, samples):
        """Writes an input record; samples are (time since the last one in us, value...)."""
        record = nfrec.Record([nfrec.Channel(*channel) for channel in channels],
                              [nfrec.Sample(i, sample[0], sample[1:]) for i, sample in enumerate(samples)])
        nfrec.write(self.path(name), record)
        return self.path(name)

    def step_input(self):
        """An input for the deployment: a step to 1 at 0.1 s, and to -1 at 1.5 s."""
        return self.record("in.nfrec", [("setpoint",)], [(0, 0.0), (100000, 1.0), (1400000, -1.0)])

    @staticmethod
    def environment(**settings):
        env = {name: value for name, value in os.environ.items() if not name.startswith("NODEFLIGHT_")}
        env.update({"NODEFLIGHT_" + name: str(value) for name, value in settings.items() if value is not None})
        return env


class BatchTest(SimTest):
    def batch(self, image=IMAGE, duration=2000000, prefix=(), **settings):
        return subprocess.run(
            [*prefix, PROGRAM], env=self.environment(L1CONF=image, SIM_DURATION_US=duration, **settings),
            capture_output=True, text=True, timeout=TIMEOUT, check=False)

    def assert_done(self, res):
        self.assertEqual((res.returncode, res.stderr), (0, ""))

    def assert_failed(self, res, error):
        self.assertEqual((res.returncode, res.stderr), (1, error + "\n"))

    # @verifies nffwsim-io-2@1
    # @verifies nffw-exec-1@1
    def test_records(self):
        self.assert_done(self.batch(SIM_IN=self.step_input(), SIM_OUT=self.path("out")))
        self.assertEqual(sorted(os.listdir(self.path("out"))), ["control.nfrec", "slow.nfrec"])
        control = nfrec.read(self.path("out", "control.nfrec"))
        slow = nfrec.read(self.path("out", "slow.nfrec"))

        self.assertEqual((control.schedule, control.decimation), ("control", 1))
        self.assertEqual(control.period, struct.unpack(">f", struct.pack(">f", 0.001))[0])
        self.assertEqual([channel.name for channel in control.channels], ["setpoint", "position"])
        stream = config_digest.canonical_stream(DEPLOYMENT)
        self.assertEqual(control.config_digest, hashlib.sha256(stream).digest())
        self.assertEqual(control.param_digest, nfcp_check.param_digest(nfcp_check.expected_params(stream)))
        self.assertEqual(len(control.build_id), 20)

        self.assertEqual([sample.number for sample in control.samples], list(range(2000)))
        self.assertEqual([sample.time_us for sample in control.samples], [0] + [1000] * 1999)
        self.assertEqual([sample.time_us for sample in slow.samples], [0] + [20000] * 99)

        # The input holds from the time of its sample on; the loop follows with y += kp * T * (r - y)
        position = 0.0
        for number, sample in enumerate(control.samples):
            setpoint = 0.0 if number < 100 else 1.0 if number < 1500 else -1.0
            position += 0.5 * 0.001 * (setpoint - position)
            self.assertEqual(sample.values[0], setpoint, number)
            self.assertTrue(math.isclose(sample.values[1], position, abs_tol=1e-5), number)
        # The slow schedule runs after the control schedule of the same instant
        for number, sample in enumerate(slow.samples):
            setpoint, position = control.samples[20 * number].values
            self.assertEqual(sample.values[0], struct.unpack(">f", struct.pack(">f", setpoint - position))[0])

    # @verifies nffwfun-calc-4@1
    # @verifies nffwsim-time-3@1
    def test_deterministic(self):
        """The same bytes from every run, also on one CPU that other processes keep busy."""
        inputs = self.step_input()
        cpu = str(min(os.sched_getaffinity(0)))
        self.assert_done(self.batch(SIM_IN=inputs, SIM_OUT=self.path("out0"), duration=5000000))
        self.assert_done(self.batch(SIM_IN=inputs, SIM_OUT=self.path("out1"), duration=5000000))
        load = [subprocess.Popen(["taskset", "-c", cpu, sys.executable, "-c", "while True: pass"]) for _ in range(3)]
        try:
            for i in (2, 3):
                self.assert_done(self.batch(SIM_IN=inputs, SIM_OUT=self.path(f"out{i}"), duration=5000000,
                                            prefix=("taskset", "-c", cpu)))
        finally:
            for process in load:
                process.kill()
                process.wait()
        for name in ("control.nfrec", "slow.nfrec"):
            files = []
            for i in range(4):
                with open(self.path(f"out{i}", name), "rb") as file:
                    files.append(file.read())
            self.assertGreater(len(files[0]), 1000)
            self.assertTrue(all(data == files[0] for data in files), name)

    def test_log_apart(self):
        """The log goes to the standard output only."""
        res = self.batch(SIM_IN=self.step_input(), SIM_OUT=self.path("out"))
        self.assert_done(res)
        self.assertIn("load: complete", res.stdout)
        for name in os.listdir(self.path("out")):
            with open(self.path("out", name), "rb") as file:
                self.assertNotIn(b"load: complete", file.read())

    def test_inputs_of_directory(self):
        """Channels from two records with other times, one with a channel of no input, one cut in its last sample."""
        image = self.image("begin t 0.1\nsch a/b 1\nmod - sch_sim a/b 3000\n"
                           "mod x sim_in_f a/b x\nmod y sim_in_f a/b y\n"
                           "mod dt time_diff_f a/b\n"
                           "mod - sim_out_f a/b x x.out\nmod - sim_out_f a/b y y.out\nmod - sim_out_f a/b dt dt.out\n"
                           "end t\n")
        os.mkdir(self.path("in"))
        self.record("in/1.nfrec", [("other", "bool"), ("y",)], [(0, 1, 5.0), (400, 0, 6.0)])
        self.record("in/2.nfrec", [("x",)], [(0, 1.0), (1000, 2.0), (1, 3.0), (1, 4.0)])
        with open(self.path("in", "2.nfrec"), "r+b") as file:
            file.truncate(os.path.getsize(self.path("in", "2.nfrec")) - 1)
        with open(self.path("in", "notes.txt"), "w", encoding="ascii") as file:
            file.write("not a record\n")
        self.assert_done(self.batch(image, 2000, SIM_IN=self.path("in"), SIM_OUT=self.path("out")))
        self.assertEqual(os.listdir(self.path("out")), ["a%2fb.nfrec"])
        record = nfrec.read(self.path("out", "a%2fb.nfrec"))
        self.assertEqual([sample.time_us for sample in record.samples], [0, 333, 333, 334, 333, 333])
        self.assertEqual([sample.values[0] for sample in record.samples], [1.0, 1.0, 1.0, 2.0, 3.0, 3.0])
        self.assertEqual([sample.values[1] for sample in record.samples], [5.0, 5.0, 6.0, 6.0, 6.0, 6.0])
        self.assertEqual([round(sample.values[2] * 1e6) for sample in record.samples[1:]], [333, 333, 334, 333, 333])

    def test_duration_edges(self):
        """A run that is due at the end does not run; a duration of 0 gives records without samples."""
        for duration, count in ((0, 0), (1, 1), (1000, 1), (1001, 2)):
            out = self.path(f"out{duration}")
            self.assert_done(self.batch(SIM_IN=self.step_input(), SIM_OUT=out, duration=duration))
            self.assertEqual(len(nfrec.read(os.path.join(out, "control.nfrec")).samples), count)

    def test_settings(self):
        inputs = self.step_input()
        for duration in ("", "1s", "-1", " 1", "18446744073709551616"):
            self.assert_failed(
                self.batch(SIM_IN=inputs, SIM_OUT=self.path("out"), duration=duration),
                f"[config error]: Invalid NODEFLIGHT_SIM_DURATION_US {duration}, expected microseconds")
        self.assert_failed(self.batch(SIM_IN=inputs, SIM_OUT=self.path("out"), duration=None),
                           "[config error]: Missing environment variable NODEFLIGHT_SIM_DURATION_US")
        self.assert_failed(self.batch(SIM_IN=inputs), "[config error]: Missing environment variable NODEFLIGHT_SIM_OUT")
        self.assert_failed(self.batch(SIM_OUT=self.path("out")),
                           "[config error]: Missing channel setpoint in NODEFLIGHT_SIM_IN")

    def test_malformed_input(self):
        with open(self.step_input(), "rb") as file:
            good = file.read()
        header = int.from_bytes(good[10:12], "big")
        path = self.path("bad.nfrec")
        for data, error in (
                (b"", f"Truncated header in {path}"),
                (good[:header - 1], f"Truncated header in {path}"),
                (b"time_us,setpoint\n0,1\n", f"Invalid magic in {path}"),
                (good[:9] + b"\2" + good[10:], f"Unsupported version in {path}"),
                (good[:105] + b"\2" + good[106:], f"Invalid header in {path}"),
                (good[:header], f"Missing sample in {path}"),
                (good[:header + 11], f"Missing sample in {path}"),
                (good[:header + 7] + b"\1" + good[header + 8:], f"Invalid time of first sample in {path}"),
                (good[:header + 15] + b"\0" + good[header + 16:], f"Invalid sample number 0 in {path}")):
            with self.subTest(error=error):
                with open(path, "wb") as file:
                    file.write(data)
                self.assert_failed(self.batch(SIM_IN=path, SIM_OUT=self.path("out")), f"[format error]: {error}")

    def test_malformed_bool(self):
        """A bool other than 0 and 1 makes a file malformed, also in a channel that no input takes."""
        path = self.record("in.nfrec", [("setpoint",), ("armed", "bool")], [(0, 0.0, 0), (1000, 1.0, 1)])
        with open(path, "rb") as file:
            good = file.read()
        self.assert_done(self.batch(SIM_IN=path, SIM_OUT=self.path("out")))
        for number, end in ((0, len(good) - 16), (1, len(good))):
            with self.subTest(number=number):
                with open(path, "wb") as file:
                    file.write(good[:end - 1] + b"\2" + good[end:])
                self.assert_failed(self.batch(SIM_IN=path, SIM_OUT=self.path("out")),
                                   f"[format error]: Invalid bool in sample {number} in {path}")

    # @verifies nffwsim-ctl-2@1
    def test_input_channels(self):
        bad = self.record("bool.nfrec", [("setpoint", "bool")], [(0, 1)])
        self.assert_failed(self.batch(SIM_IN=bad, SIM_OUT=self.path("out")),
                           f"[config error]: Invalid type of channel setpoint in {bad}, expected float")
        other = self.record("other.nfrec", [("setpoint2",)], [(0, 1.0)])
        self.assert_failed(self.batch(SIM_IN=other, SIM_OUT=self.path("out")),
                           "[config error]: Missing channel setpoint in NODEFLIGHT_SIM_IN")
        os.mkdir(self.path("in"))
        self.record("in/1.nfrec", [("setpoint",)], [(0, 1.0)])
        self.record("in/2.nfrec", [("setpoint",)], [(0, 1.0)])
        self.assert_failed(self.batch(SIM_IN=self.path("in"), SIM_OUT=self.path("out")),
                           "[config error]: Duplicate channel setpoint in NODEFLIGHT_SIM_IN")

    def test_arming_example(self):
        """The example of the documentation; the other rows of its table would be further changes."""
        netlist, table, changes = arming_example()
        self.assertEqual(len(changes), 4)
        with open(self.path("arming.csv"), "w", encoding="ascii") as file:
            file.write(table)
        subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "nfrec.py"), "from-csv", "--type", "pre_arm=bool",
                        "--type", "arm=bool", "--type", "arm_criteria=bool", "--type", "run_criteria=bool",
                        self.path("arming.csv"), self.path("arming.nfrec")], check=True)
        self.assert_done(self.batch(self.image(netlist), 1000000, SIM_IN=self.path("arming.nfrec"),
                                    SIM_OUT=self.path("out")))
        record = nfrec.read(self.path("out", "radio.nfrec"))
        self.assertEqual([(channel.name, channel.type) for channel in record.channels], [("armed", "bool")])
        self.assertEqual(len(record.samples), 100)
        self.assertEqual(value_changes([(s.time_us, *s.values) for s in record.samples]), changes)

    def test_arming_slow_gate(self):
        """Each period of a gate at 4 Hz is a dropout, longer than the life of a permit: the sequence never arms."""
        netlist = arming_example()[0]
        path = self.record("in.nfrec", [(name, "bool") for name in GATE_INPUTS],
                           [(0, 0, 0, 1, 1), (1000000, 1, 0, 1, 1), (1000000, 1, 1, 1, 1)])
        for frequency, armed in ((4, 0), (10, 1)):
            with self.subTest(frequency=frequency):
                image = self.image(netlist.replace("sch_sim radio 100", f"sch_sim radio {frequency}"), f"f{frequency}")
                out = self.path(f"out{frequency}")
                self.assert_done(self.batch(image, 3000000, SIM_IN=path, SIM_OUT=out))
                samples = nfrec.read(os.path.join(out, "radio.nfrec")).samples
                self.assertEqual(max(sample.values[0] for sample in samples), armed)

    def test_pause(self):
        """The runs of a schedule at 3 kHz with pauses, and those of the schedules beside it and behind it."""
        clock = self.record("in.nfrec", [("ms_a",), ("ms_b",), ("ms_c",)],
                            [(1000 if i else 0, *[float(i)] * 3) for i in range(10)])
        # Run 1 is due at 333.3 us, run 3 at 1000 us; the pauses of a case are not in the order of the times
        for name, pauses in (("none", []), ("first_in", [(333, 1000)]), ("first_out", [(334, 1001)]),
                             ("no_run", [(334, 666)]), ("until_first", [(100, 333)]),
                             ("several", [(5000, 7000), (400, 2500), (2500, 3001)]), ("start", [(0, 4000)]),
                             ("start_two", [(2000, 4000), (0, 2000)]), ("end", [(8000, 2147483647)]),
                             ("all", [(0, 2147483647)])):
            with self.subTest(name=name):
                lines = "".join(f"mod - sch_sim_pause a {after} {until}\n" for after, until in pauses)
                image = self.image("begin t 0.1\nsch a 1\nsch b 2\nsch c 3\n"
                                   f"mod - sch_sim a 3000\n{lines}mod - sch_sim b 1000\nmod - sch_decim a c 3\n"
                                   "mod ms_a sim_in_f a ms_a\nmod ms_b sim_in_f b ms_b\n"
                                   "mod ms_c sim_in_f c ms_c\n"
                                   "mod - sim_out_f a ms_a ms_a.out\nmod - sim_out_f b ms_b ms_b.out\n"
                                   "mod - sim_out_f c ms_c ms_c.out\nend t\n", name)
                out = self.path("out_" + name)
                self.assert_done(self.batch(image, 10000, SIM_IN=clock, SIM_OUT=out))
                runs = [n for n in range(30)
                        if not any(after * 3000 <= n * 1000000 < until * 3000 for after, until in pauses)]
                for sched, due in (("a", [n * 1000000 // 3000 for n in runs]), ("b", range(0, 10000, 1000)),
                                   ("c", [n * 1000000 // 3000 for n in runs[2::3]])):
                    samples = nfrec.read(os.path.join(out, sched + ".nfrec")).samples
                    # The input shows the time of each run, the record the times since its first sample
                    self.assertEqual([sample.values[0] for sample in samples], [time_us // 1000 for time_us in due])
                    self.assertEqual([sample.number for sample in samples], list(range(len(due))))
                    self.assertEqual([sample.time_us for sample in samples],
                                     [time_us - due[i - 1] if i else 0 for i, time_us in enumerate(due)])

    def test_decim_of_earlier_stage(self):
        """A schedule follows one of an earlier stage as one of its own: every second run from the start on."""
        clock = self.record("in.nfrec", [("ms_a",), ("ms_c",)], [(1000 if i else 0, *[float(i)] * 2) for i in range(10)])
        for name, border in (("one", ""), ("two", "end t\nbegin u 0.1\n")):
            for priority in (0, 3):
                with self.subTest(name=name, priority=priority):
                    image = self.image(f"begin t 0.1\nsch a 1\nmod - sch_sim a 1000\nmod ms_a sim_in_f a ms_a\n"
                                       f"mod - sim_out_f a ms_a ms_a.out\n{border}"
                                       f"sch c {priority}\nmod - sch_decim a c 2\nmod ms_c sim_in_f c ms_c\n"
                                       f"mod - sim_out_f c ms_c ms_c.out\nmod - sim_out_f a late ms_a.out\n"
                                       f"end {'u' if border else 't'}\n",
                                       f"{name}{priority}")
                    out = self.path(f"out_{name}{priority}")
                    self.assert_done(self.batch(image, 10000, SIM_IN=clock, SIM_OUT=out))
                    for sched, due in (("a", range(10)), ("c", range(1, 10, 2))):
                        samples = nfrec.read(os.path.join(out, sched + ".nfrec")).samples
                        self.assertEqual([sample.values[0] for sample in samples], list(due))

    def test_pause_arming(self):
        """A pause of 200 ms or more between two runs of the gate is a dropout: it blocks until a new sequence."""
        netlist = arming_example()[0]
        path = self.record("in.nfrec", [(name, "bool") for name in GATE_INPUTS],
                           [(0, 0, 0, 1, 1), (100000, 1, 0, 1, 1), (100000, 1, 1, 1, 1)])
        watch = "sch watch 0\nmod - sch_sim watch 1000\nmod seen arming_to_bool watch gate.out\n" \
                "mod - sim_out_b watch seen seen.out\n"
        # The last run before the pause is at 0.29 s; the first one after it at 0.48 s or at 0.49 s
        for until, changes in ((480000, [(0, 0, 0), (200, 200000, 1)]),
                               (490000, [(0, 0, 0), (200, 200000, 1), (490, 490000, 0)])):
            with self.subTest(until=until):
                pause = f"mod - sch_sim_pause radio 300000 {until}\n"
                image = self.image(netlist.replace("end arming", pause + watch + "end arming"), f"u{until}")
                out = self.path(f"out{until}")
                self.assert_done(self.batch(image, 1000000, SIM_IN=path, SIM_OUT=out))
                samples = nfrec.read(os.path.join(out, "watch.nfrec")).samples
                self.assertEqual(value_changes([(s.time_us, *s.values) for s in samples]), changes)

    # @verifies nffw-exec-7@1
    def test_pause_other_rate(self):
        """Two schedules without a common rate, one of them with a pause: each keeps the times of its own rate."""
        image = self.image("begin t 0.1\nsch a 2\nsch b 1\nmod - sch_sim a 700\nmod - sch_sim b 300\n"
                           "mod - sch_sim_pause a 200000 600000\nvar x float 1\n"
                           "mod - sim_out_f a xa @x\nmod - sim_out_f b xb @x\nend t\n")
        self.assert_done(self.batch(image, 1000000, SIM_OUT=self.path("out")))
        for name, due in (("a", [n * 1000000 // 700 for n in range(700) if not 140 <= n < 420]),
                          ("b", [n * 1000000 // 300 for n in range(300)])):
            samples = nfrec.read(self.path("out", name + ".nfrec")).samples
            self.assertEqual(list(itertools.accumulate(sample.time_us for sample in samples)), due, name)

    # @verifies nffw-mon-1@1
    # @verifies nffwsim-time-4@1
    def test_pause_monitor(self):
        """The monitor reports a stopped schedule within its limit, and the permit of that schedule expires."""
        image = self.image("begin t 0.1\nsch ctrl 2\nsch watch 1\nmod - sch_sim ctrl 1000\nmod - sch_sim watch 100\n"
                           "mod - sch_sim_pause ctrl 500000 900000\n"
                           "mod beat heartbeat_source ctrl\nmod permit arming_always ctrl\n"
                           "mod runs heartbeat_monitor watch beat.out 0.05\nmod armed arming_to_bool watch permit.out\n"
                           "mod - sim_out_b watch runs runs.healthy\nmod - sim_out_b watch armed armed.out\nend t\n")
        self.assert_done(self.batch(image, 1000000, SIM_OUT=self.path("out")))
        samples = nfrec.read(self.path("out", "watch.nfrec")).samples
        # The last run before the pause is at 499 ms: too old from 549 ms on, and no permit from 699 ms on
        self.assertEqual(value_changes([(s.time_us, *s.values) for s in samples]),
                         [(0, 0, 1, 1), (55, 550000, 0, 1), (70, 700000, 0, 0), (90, 900000, 1, 1)])

    # @verifies nffw-safe-2@1
    def test_arming_orders(self):
        """Each order of three changes of the two switches, from each position at the start: only the switches off,
        then the first one on, then the second one start a permit."""
        image = self.image(arming_example()[0])
        for start in itertools.product((0, 1), repeat=2):
            for order in itertools.product((0, 1), repeat=3):
                with self.subTest(start=start, order=order):
                    states = [start]
                    for switch in order:
                        states.append(tuple(value ^ (i == switch) for i, value in enumerate(states[-1])))
                    expected, armed = [], 0
                    for i, (_, arm) in enumerate(states):
                        armed = int(armed and arm or states[max(i - 2, 0):i + 1] == [(0, 0), (1, 0), (1, 1)])
                        expected += [armed] * 5
                    path = self.record("in.nfrec", [(name, "bool") for name in GATE_INPUTS],
                                       [(50000 if i else 0, *state, 1, 1) for i, state in enumerate(states)])
                    self.assert_done(self.batch(image, 50000 * len(states), SIM_IN=path, SIM_OUT=self.path("out")))
                    samples = nfrec.read(self.path("out", "radio.nfrec")).samples
                    self.assertEqual([sample.values[0] for sample in samples], expected)

    def test_mixed_types(self):
        """Channels of both types in one input and one output, and an input before its first run."""
        image = self.image("begin t 0.1\nsch a 1\nsch b 2\nmod - sch_sim a 1000\nmod - sch_sim b 1000\n"
                           "mod x sim_in_f a x\nmod s sim_in_b a s\n"
                           "mod - sim_out_b a s s.out\nmod - sim_out_f a x x.out\nmod - sim_out_b b early s.out\n"
                           "end t\n")
        path = self.record("in.nfrec", [("x",), ("s", "bool")], [(0, 0.5, 1), (1000, 1.5, 0), (1000, 2.5, 1)])
        self.assert_done(self.batch(image, 4000, SIM_IN=path, SIM_OUT=self.path("out")))
        record = nfrec.read(self.path("out", "a.nfrec"))
        self.assertEqual([(channel.name, channel.type) for channel in record.channels], [("s", "bool"), ("x", "float")])
        self.assertEqual([sample.values for sample in record.samples], [(1, 0.5), (0, 1.5), (1, 2.5), (1, 2.5)])
        # b runs before a: it sees false first, then the value of the run before
        early = nfrec.read(self.path("out", "b.nfrec"))
        self.assertEqual([sample.values for sample in early.samples], [(0,), (1,), (0,), (1,)])

    def test_bool_channel_type(self):
        image = self.image(arming_example()[0])
        for wrong in ("float", "int"):
            with self.subTest(type=wrong):
                path = self.record("in.nfrec", [(name, wrong if name == "arm" else "bool") for name in GATE_INPUTS],
                                   [(0, 0, 1, 1, 1)])
                self.assert_failed(self.batch(image, SIM_IN=path, SIM_OUT=self.path("out")),
                                   f"[config error]: Invalid type of channel arm in {path}, expected bool")

    # @verifies nffwsim-ctl-2@1
    def test_files(self):
        missing = self.path("missing.nfrec")
        self.assert_failed(self.batch(SIM_IN=missing, SIM_OUT=self.path("out")),
                           f"[io error]: Cannot open {missing}: No such file or directory")
        self.assert_failed(self.batch(SIM_IN=self.step_input(), SIM_OUT=self.path("no", "out")),
                           f"[io error]: Cannot create {self.path('no', 'out')}: No such file or directory")
        # Every write fails as on a full disk
        os.mkdir(self.path("full"))
        os.symlink("/dev/full", self.path("full", "slow.nfrec"))
        self.assert_failed(self.batch(SIM_IN=self.step_input(), SIM_OUT=self.path("full")),
                           f"[io error]: Cannot write {self.path('full', 'slow.nfrec')}: No space left on device")

    def test_output_over_input(self):
        os.mkdir(self.path("io"))
        inputs = self.record("io/control.nfrec", [("setpoint",)], [(0, 1.0)])
        with open(inputs, "rb") as file:
            before = file.read()
        self.assert_failed(self.batch(SIM_IN=inputs, SIM_OUT=self.path("io")),
                           f"[config error]: Input and output {inputs}")
        with open(inputs, "rb") as file:
            self.assertEqual(file.read(), before)

    # @verifies nffwsim-ctl-2@1
    def test_failed_load(self):
        """A load that stops ends the process, before the first sch_sim, after it, and in a later stage."""
        sim = "sch a 1\nmod - sch_sim a 100\n"
        for name, netlist, error in (
                ("line", f"begin t 0.1\nmod - no_such_type\n{sim}end t\n", "Stop at /int/boot.nfnet:2: "),
                ("after", f"begin t 0.1\n{sim}mod - no_such_type\nend t\n", "Stop at /int/boot.nfnet:4: "),
                ("link", f"begin t 0.1\n{sim}mod - sim_out_f a x no.out\nend t\n", "Stop at end of stage t: "),
                ("float", f"begin t 0.1\n{sim}mod x sim_in_b a x\nmod - sim_out_f a y x.out\nend t\n",
                 "Stop at end of stage t: "),
                ("bool", f"begin t 0.1\n{sim}mod x sim_in_f a x\nmod - sim_out_b a y x.out\nend t\n",
                 "Stop at end of stage t: "),
                ("permit", f"begin t 0.1\n{sim}mod x arming_always a\nmod - sim_out_b a y x.out\nend t\n",
                 "Stop at end of stage t: "),
                ("source", f"begin t 0.1\n{sim}sch b 1\nend t\n", "Stop at end of stage t: "),
                ("degraded", f"begin t 0.1\n{sim}end t\nbegin u 0.1\nmod - no_such_type\nend u\n",
                 "Stop at /int/boot.nfnet:6: ")):
            with self.subTest(name=name):
                res = self.batch(self.image(netlist, name), SIM_OUT=self.path("out"))
                self.assertEqual(res.returncode, 1)
                self.assertRegex(res.stderr, rf"\A\[load error\]: {error}[^\n]+\n\Z")
        self.assert_failed(self.batch(IMAGE_LOG_ONLY), "[config error]: Missing module sch_sim")

    # @verifies nffw-exec-14@1
    def test_version(self):
        """A stage for an older minor version and for the same version starts, and one for a newer version does not."""
        for version, starts in (("0.0", True), ("0.1", True), ("0.2", False), ("1.0", False), ("1.1", False)):
            with self.subTest(version=version):
                image = self.image(f"begin t {version}\nsch a 1\nmod - sch_sim a 100\nmod x sim_in_f a x\n"
                                   "mod - sim_out_f a x x.out\nend t\n", version)
                path = self.record("in.nfrec", [("x",)], [(0, 1.0)])
                res = self.batch(image, 100000, SIM_IN=path, SIM_OUT=self.path("out" + version))
                if starts:
                    self.assert_done(res)
                    self.assertEqual(len(nfrec.read(self.path("out" + version, "a.nfrec")).samples), 10)
                else:
                    self.assert_failed(
                        res, f"[load error]: Stop at /int/boot.nfnet:1: Version {version}, need 0.1")

    def test_filter_limits(self):
        """The limits of the filters that depend on the period of the schedule, 1 ms, stop the load at the end of the
        stage; also where the source of the schedule comes after the filter. A vector connects to its own size only."""
        head = f"begin t 0.1\nsch a 1\nvar w float 1\nmod v sim_in_f a v\n"
        tail = "mod - sch_sim a 1000\nend t\n"
        for i, (line, reason) in enumerate((
                ("mod f lowpass_f a v.out 2830", "Cutoff too high, sch a"),
                ("mod f highpass_f a v.out 0.09", "Cutoff too low, sch a"),
                ("mod f lowpass2_f a v.out 2830", "Cutoff too high, sch a"),
                ("mod f notch_f a v.out 2830 30", "Frequency too high, sch a"),
                ("mod f notch_f a v.out 100 0.09", "Width too low, sch a"),
                ("mod f bandpass_f a v.out 100 2830", "Width too high, sch a"),
                ("mod f lowpass_coef_f a @w 0.09", "Min too low, sch a"),
                ("mod f highpass_coef_f a @w 2830", "Min too high, sch a"),
                ("mod f lowpass2_coef_f a @w 0.09", "Min too low, sch a"),
                ("mod f notch_coef_f a @w 0.09 50", "Width too low, sch a"),
                ("mod f bandpass_coef_f a @w 30 2830", "Min too high, sch a"),
                ("mod f der_f a v.out 2830", "Cutoff too high, sch a"),
                ("mod f lowpass2_coef_f a @w 50\nmod g notch_apply_f a v.out f.coef", "Bad type f.coef"),
                ("mod f lowpass2_coef_f a @w 50\nmod g lowpass_apply_f a v.out f.coef", "Bad type f.coef"),
                ("mod f lowpass_f a v.out 50\nmod g notch_apply_f a v.out f.out", "Bad type f.out"),
                ("mod f notch_coef_f a @w 30 50\nmod - sim_out_f a y f.coef", "Bad type f.coef"))):
            with self.subTest(line=line):
                res = self.batch(self.image(f"{head}{line}\n{tail}", f"f{i}"), SIM_OUT=self.path("out"))
                self.assert_failed(res, f"[load error]: Stop at end of stage t: {reason}")

    def test_log(self):
        """The log is on the standard output without a stdout module, to its last line, however short the simulation."""
        res = self.batch(self.image("begin t 0.1\nsch a 1\nmod - sch_sim a 100\nend t\n"), 1000)
        self.assert_done(res)
        for text in ("load: complete", "loaded stage: t", "NodeFlight loaded"):
            self.assertEqual(len(re.findall(rf"^  0:00:\d\d\.\d{{3}}  main +: {text}$", res.stdout, re.M)), 1, text)
        self.assertRegex(res.stdout, r"memory usage: [^\n]+\n[^\n]+: \n\Z")

    # @verifies nffw-safe-3@1
    def test_log_permit_sources(self):
        """The log warns of each source of a permit without the sequence, and not of the gate."""
        res = self.batch(self.image("begin t 0.1\nsch a 1\nmod - sch_sim a 100\nvar x bool false\n"
                                    "mod gate arming_gate a @x @x @x @x\nmod bench arming_always a\n"
                                    "mod switch arming_from_bool a @x\nend t\n"), 1000)
        self.assert_done(res)
        self.assertEqual(re.findall(r": (\[arming warning\]: .*)$", res.stdout, re.M),
                         ["[arming warning]: Permit at all times: bench",
                          "[arming warning]: Permit without sequence: switch"])

    # @verifies nffw-mon-2@1
    def test_log_lost_lines(self):
        """Each run writes more lines than the queue of the log holds: the log has each line, or counts it as lost."""
        lines, runs = 30, 20
        nodes = "".join(f"mod p{i} print_f a @x 1\n" for i in range(lines))
        res = self.batch(self.image(f"begin t 0.1\nsch a 1\nmod - sch_sim a 100\nvar x float 1\n{nodes}end t\n"),
                         runs * 10000)
        self.assert_done(res)
        written = len(re.findall(r": p\d+ 1\.000$", res.stdout, re.M))
        lost = [int(count) for count in re.findall(r": \.\.\. dropped (\d+) messages$", res.stdout, re.M)]
        self.assertGreater(sum(lost), 0)
        self.assertEqual(written + sum(lost), lines * runs)

    def test_log_wrong_line(self):
        res = self.batch(self.image("begin t 0.1\nmod - no_such_type\nend t\n"))
        self.assertEqual(res.returncode, 1)
        self.assertIn(": [config error]: /int/boot.nfnet:2: ", res.stdout)

    def test_out_of_memory(self):
        """A line that needs more memory than is left stops the load as a wrong line does."""
        res = self.batch(self.image("begin t 0.1\nsch a 1\nmod - sch_sim a 100\nmod m monitor 4 2000000\nend t\n"))
        self.assertEqual(res.returncode, 1)
        self.assertRegex(res.stderr, r"\A\[load error\]: Stop at /int/boot.nfnet:4: "
                                     r"Out of memory: 2000000 B, left \d+ B\n\Z")

    def test_unknown_disk(self):
        """An include from a disk that no driver registered stops the load at line 0 of the file."""
        res = self.batch(self.image("inc /foo/x.nfnet\n"), SIM_OUT=self.path("out"))
        self.assert_failed(res, "[load error]: Stop at /foo/x.nfnet:0: Cannot open, FR 11")

    def test_no_image(self):
        res = self.batch(None)
        self.assertEqual(res.returncode, 1)
        self.assertRegex(res.stderr, r"\[load error\]: Stop at [^\n]+\n\Z")


class InteractiveTest(SimTest):
    def start(self, sock=None, image=IMAGE):
        """Starts a process on a socket and waits until its load has ended."""
        sock = sock or self.path("nfcp.sock")
        with open(self.path("log"), "wb") as log:
            process = subprocess.Popen([PROGRAM], env=self.environment(L1CONF=image, NFCP=sock), stdout=log,
                                       stderr=subprocess.STDOUT)
        self.addCleanup(self.stop, process)
        limit = time.monotonic() + TIMEOUT
        while b"load: " not in (log := self.read_log()):
            self.assertIsNone(process.poll(), log)
            self.assertLess(time.monotonic(), limit, log)
            time.sleep(0.01)
        return process

    def read_log(self):
        with open(self.path("log"), "rb") as file:
            return file.read()

    @staticmethod
    def stop(process):
        if process.poll() is None:
            process.kill()
        process.wait()

    def link(self, sock=None):
        link = nfcp_check.Link(sock or self.path("nfcp.sock"))
        self.addCleanup(link.port.close)
        link.open_session()
        return link

    def run_until(self, link, time_us):
        """Runs the simulation and waits for the end."""
        link.reached = None
        link.call(SIM, nfcp_check.S_RUN_UNTIL, struct.pack(">Q", time_us))
        limit = time.monotonic() + TIMEOUT
        while link.reached is None:
            self.assertLess(time.monotonic(), limit)
            link.receive(0.01)
        self.assertEqual(link.reached, time_us)

    @staticmethod
    def receive_samples(link, stream, count):
        """Receives until a stream has `count` samples, and for a short time after that to find surplus ones.

        The process sends a frame that is not full with a delay in real time, which an overloaded computer prolongs. The
        caller checks the count, also after the time limit.
        """
        limit = time.monotonic() + TIMEOUT
        while stream.samples < count and time.monotonic() < limit:
            link.receive(0.01)
        link.receive(0.2)

    @staticmethod
    def state(link):
        return struct.unpack(">QB", link.call(SIM, nfcp_check.S_GET_STATE)[1])

    def monitor(self, link, schedule, outputs):
        """Starts a stream and returns it."""
        monitors = nfcp_check.Monitors(link)
        monitors.open(0, 1, schedule)
        for channel, output in enumerate(outputs):
            monitors.set_channel(0, channel, output)
        return monitors.start(0, len(outputs))

    def test_nfcp_check(self):
        """The checks of a device, with a restart of the process at the end."""
        self.start()
        res = subprocess.run(
            [sys.executable, "-I", os.path.join(TOOLS, "nfcp_check.py"), "--port", self.path("nfcp.sock"),
             "--deployment", DEPLOYMENT, "--reset"], capture_output=True, text=True, timeout=TIMEOUT, check=False)
        self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
        self.assertIn("ok: repeated SESSION_ID\n", res.stdout)
        self.assertIn("ok: SIM: 1000000 us, 1000 samples of control", res.stdout)

    # @verifies nffwfun-calc-4@1
    # @verifies nffwsim-ctl-1@1
    def test_equals_batch(self):
        """The frames of a stream have the values and times of the record of the batch mode."""
        self.start()
        link = self.link()
        values = []

        class Recorder(nfcp_check.Stream):
            def add(self, payload, size):
                super().add(payload, size)
                for at in range(nfcp_check.M_FRAME_HEAD, len(payload), self.sample_size):
                    values.append(struct.unpack(">Iff", payload[at:at + self.sample_size]))

        self.monitor(link, "control", ["in_setpoint.out", "position.out"])
        link.stream = Recorder(0, 2)
        for time_us, setpoint in ((100000, 0.0), (1500000, 1.0), (2000000, -1.0)):
            link.call(SIM, nfcp_check.S_SET_INPUT, struct.pack(">f", setpoint) + b"setpoint")
            self.run_until(link, time_us)
        self.receive_samples(link, link.stream, 2000)
        self.assertEqual((link.stream.errors, link.stream.gaps), ([], []))

        res = subprocess.run([PROGRAM], env=self.environment(
            L1CONF=IMAGE, SIM_IN=self.step_input(), SIM_OUT=self.path("out"), SIM_DURATION_US=2000000),
            capture_output=True, timeout=TIMEOUT, check=False)
        self.assertEqual((res.returncode, res.stderr), (0, b""))
        record = nfrec.read(self.path("out", "control.nfrec"))
        self.assertEqual(values, [(sample.time_us, *sample.values) for sample in record.samples])

    def test_arming(self):
        """The arming example, with the inputs from a host and the permit in a stream."""
        netlist, table, changes = arming_example()
        nfcp = "per nfcp_ser host_socket\nvar lock bool false\nmod - nfcp nfcp_ser @lock\nmod mon monitor 1 4096\n"
        self.start(image=self.image(netlist.replace("\n", "\n" + nfcp, 1)))
        link = self.link()
        values = []

        class Recorder(nfcp_check.Stream):
            def add(self, payload, size):
                super().add(payload, size)
                for at in range(nfcp_check.M_FRAME_HEAD, len(payload), self.sample_size):
                    values.append(struct.unpack(">II", payload[at:at + self.sample_size]))

        self.monitor(link, "radio", ["armed.out"])
        link.stream = Recorder(0, 1)
        types = {name: "bool" for name in GATE_INPUTS}
        steps = nfrec.read_csv(io.StringIO(table), types)
        time_us = 0
        for sample in steps.samples:
            time_us += sample.time_us
            if time_us:
                self.run_until(link, time_us)
            for channel, value in zip(steps.channels, sample.values):
                link.call(SIM, nfcp_check.S_SET_INPUT_BOOL, struct.pack(">I", value) + channel.name.encode())
        self.run_until(link, 1000000)
        self.receive_samples(link, link.stream, 100)
        self.assertEqual((link.stream.errors, link.stream.gaps, len(values)), ([], [], 100))
        self.assertEqual(value_changes(values), changes)

    def test_pause(self):
        """RUN_UNTIL reaches times in a pause, also with every run skipped, and the runs continue after it."""
        self.start(image=self.image("begin t 0.1\n"
                                    "per nfcp_ser host_socket\nvar lock bool false\nmod - nfcp nfcp_ser @lock\n"
                                    "mod mon monitor 1 4096\nsch a 1\nmod - sch_sim a 1000\n"
                                    "mod - sch_sim_pause a 0 5000\nmod dt time_diff_f a\nend t\n"))
        link = self.link()
        stream = self.monitor(link, "a", ["dt.out"])
        for time_us, samples in ((2000, 0), (5000, 0), (5001, 1), (8000, 3)):
            self.run_until(link, time_us)
            self.receive_samples(link, stream, samples)
            self.assertEqual((self.state(link), stream.samples), ((time_us, 0), samples))
        self.assertEqual((stream.gaps, stream.errors), ([], []))

    # @verifies nffwfun-calc-4@1
    # @verifies nffwsim-ctl-1@1
    def test_slow_host(self):
        """A host that stops reading makes the simulation wait: no frame is lost."""
        self.start()
        link = self.link()
        stream = self.monitor(link, "control", ["position.out"])
        link.reached = None
        link.call(SIM, nfcp_check.S_RUN_UNTIL, struct.pack(">Q", 40000000))
        time.sleep(0.5)
        limit = time.monotonic() + TIMEOUT
        while link.reached is None:
            self.assertLess(time.monotonic(), limit)
            link.receive(0.05)
        self.receive_samples(link, stream, 40000)
        self.assertEqual((stream.samples, stream.gaps, stream.errors), (40000, [], []))

    def test_disconnect_in_run(self):
        """A host that goes away in a run, with frames it did not read, stops the run; the next host continues."""
        process = self.start()
        link = self.link()
        self.monitor(link, "control", ["position.out"])
        link.call(SIM, nfcp_check.S_RUN_UNTIL, struct.pack(">Q", 10**15))
        # Long enough to fill the socket, which blocks the process
        time.sleep(0.5)
        link.port.close()

        link = self.link()
        self.assertIsNone(process.poll())
        limit = time.monotonic() + TIMEOUT
        while (state := self.state(link))[1]:
            self.assertLess(time.monotonic(), limit)
        self.assertLess(state[0], 10**15)
        self.assertGreater(state[0], 0)
        time.sleep(0.05)
        self.assertEqual(self.state(link), state)
        self.run_until(link, state[0] + 1000000)

    def test_incomplete_frame(self):
        """The rest of a frame does not spoil the first one of the next host."""
        self.start()
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
            sock.connect(self.path("nfcp.sock"))
            sock.sendall(b"\x02\x00\x01\x12")
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
            sock.connect(self.path("nfcp.sock"))
            sock.settimeout(5)
            # E1 of the specification, without an abort sequence before it
            sock.sendall(bytes.fromhex("0200011234abcdec7d5d7e"))
            # An abort sequence can arrive before the response, and follows every 5 s if the request was lost
            data = b""
            limit = time.monotonic() + 4
            while bytes.fromhex("03000101008001") not in data:
                self.assertLess(time.monotonic(), limit, data)
                data += sock.recv(4096)

    def test_second_host_waits(self):
        self.start()
        first = self.link()
        second = nfcp_check.Link(self.path("nfcp.sock"))
        self.addCleanup(second.port.close)
        second.port.write(b"\x7d\x7e")
        self.assertEqual(second.port.read(0.2), b"")
        self.assertEqual(self.state(first), (0, 0))
        first.port.close()
        second.open_session()
        self.assertEqual(self.state(second), (0, 0))

    def test_socket_file(self):
        """The file of an ended process is replaced; that of a running one and a file of another kind are not."""
        first = self.start()
        first.kill()
        first.wait()
        self.assertTrue(os.path.exists(self.path("nfcp.sock")))
        self.start()
        self.link().close()

        self.start_refused(self.path("nfcp.sock"), b"Socket path in use")
        self.link().close()
        with open(self.path("file"), "w", encoding="ascii") as file:
            file.write("keep\n")
        self.start_refused(self.path("file"), b"Socket path in use")
        with open(self.path("file"), encoding="ascii") as file:
            self.assertEqual(file.read(), "keep\n")
        self.start_refused(self.path("n" * 108), b"Socket path >107B")
        self.start_refused(self.path("no", "nfcp.sock"), b"Socket error 2")

    def start_refused(self, sock, reason):
        self.start(sock)
        self.assertIn(b"load: stop", self.read_log())
        self.assertIn(reason, self.read_log())

    def test_terminate_while_blocked(self):
        """The process ends on SIGTERM also while it waits for the host to read."""
        process = self.start()
        link = self.link()
        self.monitor(link, "control", ["position.out"])
        link.call(SIM, nfcp_check.S_RUN_UNTIL, struct.pack(">Q", 10**15))
        time.sleep(0.5)
        process.send_signal(signal.SIGTERM)
        self.assertEqual(process.wait(5), -signal.SIGTERM)

    def test_without_socket(self):
        """Without NODEFLIGHT_NFCP the same netlist loads, with the port closed."""
        process = subprocess.Popen([PROGRAM], env=self.environment(L1CONF=IMAGE), stdout=subprocess.PIPE)
        self.addCleanup(process.stdout.close)
        self.addCleanup(self.stop, process)
        log = b""
        while b"load: " not in log:
            data = os.read(process.stdout.fileno(), 4096)
            self.assertNotEqual(data, b"")
            log += data
        self.assertIn(b"host_socket: closed, no NODEFLIGHT_NFCP", log)
        self.assertIn(b"load: complete", log)


if __name__ == "__main__":
    unittest.main()
