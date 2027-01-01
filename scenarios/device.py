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

"""The devices that run a scenario. Each has the functions of Native, and a base file with the same names."""

import os
import struct
import subprocess
import tempfile
import time

import nfcp_check

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAKE_IMAGE = os.path.join(ROOT, "builddef", "lib", "l1conf", "l1conf.sh")
# Seconds of real time before a device that hangs fails its step
LIMIT = 30
# Seconds of real time in which a line of the log arrives: a fault takes up to 0.2 s (nffwplt-rep-1)
LOG_DELAY = 0.5
# Seconds of real time before a line of the log counts as missing
LOG_LIMIT = 5
FLOAT, BOOL, INT = (nfcp_check.VTYPE[name] for name in ("float", "bool", "int"))
# How a value of each type is sent, in 4 bytes
FORMATS = {FLOAT: ">f", BOOL: ">3x?", INT: ">i"}


class Recording(nfcp_check.Stream):
    """The runs of a recorded schedule, with a value for each output."""

    def __init__(self, index, channels):
        super().__init__(index, channels)
        # {output: (place in the run, format)}
        self.outputs = {}
        self.runs = []

    def add(self, payload, size):
        super().add(payload, size)
        for at in range(nfcp_check.M_FRAME_HEAD, len(payload), self.sample_size):
            self.runs.append(payload[at + 4:at + self.sample_size])

    def values(self, output):
        assert not self.errors and not self.gaps, f"Lost runs: {self.errors} {self.gaps}"
        at, layout = self.outputs[output]
        return [struct.unpack_from(layout, run, 4 * at)[0] for run in self.runs]


class Native:
    """The firmware as a program of this computer, in simulated time."""

    BASE = "scenarios/base/native.nfnet"

    def __init__(self, program):
        """`program` is the path of the firmware in the repository."""
        self.program = program
        self.dir = tempfile.TemporaryDirectory()
        self.process = self.link = self.schedule = None
        self.time_ms = self.runs = 0

    def path(self, name):
        return os.path.join(self.dir.name, name)

    def close(self):
        if self.link is not None:
            self.link.port.close()
        if self.process is not None:
            self.process.kill()
            self.process.wait()
        self.dir.cleanup()

    def load(self, netlist):
        """Starts the firmware with a test case, and returns the result of the load. The test case is a file of its own,
        so that the device counts its lines as the scenario does."""
        with open(os.path.join(ROOT, self.BASE), encoding="ascii") as file:
            files = {"boot.nfnet": file.read(), "testcase.nfnet": netlist + "\n"}
        for name, text in files.items():
            with open(self.path(name), "w", encoding="ascii") as file:
                file.write(text)
        image = self.path("l1conf.img")
        subprocess.run([MAKE_IMAGE, "image", "readelf", image, os.path.join(ROOT, self.program), *map(self.path, files)], check=True)
        environment = {"NODEFLIGHT_L1CONF": image, "NODEFLIGHT_NFCP": self.path("nfcp.sock")}
        with open(self.path("log"), "wb") as log:
            self.process = subprocess.Popen([os.path.join(ROOT, self.program)], env=environment, stdout=log, stderr=subprocess.STDOUT)
        result = self.until(self.load_result)
        self.link = nfcp_check.Link(self.path("nfcp.sock"))
        self.link.open_session()
        return result

    def load_result(self):
        assert self.process.poll() is None, "Program ended"
        return next((line.removeprefix("load: ") for line in self.log() if line.startswith("load: ")), None)

    def log(self):
        """Returns the complete lines of the log, without time and task."""
        with open(self.path("log"), encoding="ascii") as log:
            return [line.split(": ", 1)[-1] for line in log.read().split("\n")[:-1]]

    def log_with(self, line):
        """Returns the log as soon as it has a line, which can arrive later than the end of the simulated time. Without
        the line, returns the log after the limit."""
        end = time.monotonic() + LOG_LIMIT
        while line not in (lines := self.log()) and time.monotonic() < end:
            time.sleep(0.01)
        return lines

    def log_at_rest(self):
        """Returns the log when all lines until now have arrived."""
        time.sleep(LOG_DELAY)
        return self.log()

    @staticmethod
    def until(condition):
        """Returns the first true value of `condition`."""
        end = time.monotonic() + LIMIT
        while not (value := condition()):
            assert time.monotonic() < end, f"No answer within {LIMIT} s"
            time.sleep(0.01)
        return value

    def record(self, schedule, outputs):
        monitors = nfcp_check.Monitors(self.link)
        monitors.open(0, 1, schedule)
        formats = [FORMATS[monitors.set_channel(0, i, output)] for i, output in enumerate(outputs)]
        self.schedule = schedule
        self.recording = monitors.start(0, len(outputs), Recording)
        self.recording.outputs = dict(zip(outputs, enumerate(formats)))

    def wait(self, time_ms):
        """Runs the simulation for a time. Returns the number of runs recorded in it, and the one that the last period
        of the schedule gives."""
        self.time_ms += time_ms
        self.link.reached = None
        self.link.call(nfcp_check.SIM, nfcp_check.S_RUN_UNTIL, struct.pack(">Q", self.time_ms * 1000))
        self.until(lambda: self.link.receive(0.01) or self.link.reached is not None)
        # The last frame arrives later than the end
        runs, period_us = {name: found for name, *found in nfcp_check.schedules(self.link)}[self.schedule]
        self.until(lambda: self.link.receive(0.01) or self.recording.next >= runs)
        before, self.runs = self.runs, runs
        # The period is 0 before the second run
        return runs - before, max(1, time_ms * 1000 // period_us) if period_us else 1

    def set(self, name, value):
        """Changes a variable, and returns its value in the answer of the device."""
        _, answer = self.link.call(nfcp_check.PARAM, 2, name.encode())
        kind = answer[0]
        assert (kind == BOOL) == isinstance(value, bool), "Invalid type of variable"
        if kind == INT:
            assert value == int(value), "Expected integer"
            value = int(value)
        request = bytes([kind]) + struct.pack(FORMATS[kind], value) + name.encode()
        _, answer = self.link.call(nfcp_check.PARAM, 3, request)
        return struct.unpack_from(FORMATS[kind], answer, 1)[0]

    def values(self, output):
        """Returns the value of a recorded output in each run until now."""
        return self.recording.values(output)
