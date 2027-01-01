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

"""The devices that run a scenario: what they share, and the firmware on this computer. board_device.py has the boards."""

import os
import struct
import subprocess
import tempfile
import time

import nfcp_check
import nfrec

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAKE_IMAGE = os.path.join(ROOT, "builddef", "lib", "l1conf", "l1conf.sh")
# Seconds of real time before a device that hangs fails its step
LIMIT = 30
# Seconds of real time in which a line of the log arrives: a fault takes up to 0.2 s (nffwplt-rep-1)
LOG_DELAY = 0.5
# Seconds of real time before a line of the log counts as missing
LOG_LIMIT = 5
# Seconds of real time after the time of a wait before its runs count as missing
MARGIN = 1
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


class Device:
    """The steps that are the same on each device. A derived class has load(), wait(), log() and close(), the path
    `program` of its firmware and the path `BASE` of what it gives to each test case."""

    # The result of MGMT RESET while the write protection is active
    RESTART_REFUSED = 2

    link = schedule = recording = None

    def record(self, schedule, outputs):
        assert self.runs_of(schedule) is not None, f"Unknown schedule {schedule}"
        monitors = nfcp_check.Monitors(self.link)
        if self.schedule is not None:
            # A recording takes the place of the one before
            monitors.stop(0)
        self.period = monitors.open(0, 1, schedule)
        formats = [FORMATS[monitors.set_channel(0, i, output)] for i, output in enumerate(outputs)]
        self.schedule = schedule
        self.recording = monitors.start(0, len(outputs), Recording)
        self.recording.outputs = dict(zip(outputs, enumerate(formats)))

    def count_runs(self):
        """Returns the runs of the recorded schedule since the load."""
        return self.runs_of(self.schedule)

    def runs_of(self, schedule):
        """Returns the runs of a schedule since the load, None if the device does not have it."""
        return {name: runs for name, runs, _ in nfcp_check.schedules(self.link)}.get(schedule)

    def expect_runs(self, time_ms):
        """Returns the runs that the recorded schedule has at least in a time, and never none."""
        # The period is a float of 32 bits
        return max(1, int(time_ms / 1000 / self.period + 0.001))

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

    def get(self, name):
        """Returns the value of a variable."""
        _, answer = self.link.call(nfcp_check.PARAM, 2, name.encode())
        return struct.unpack_from(FORMATS[answer[0]], answer, 1)[0]

    @staticmethod
    def status_of(request):
        """Returns the name of the status with which the device answers a request."""
        try:
            request()
        except nfcp_check.CheckError as error:
            return str(error).removeprefix("Status ").split(" ")[0]
        return "OK"

    def load_answer(self):
        """Returns the result of the load as NFCP gives it, in the words of the log."""
        _, answer = self.link.call(nfcp_check.STATE, 1)
        state, stages, line = struct.unpack_from(">BHI", answer)
        if state == nfcp_check.LOAD_COMPLETE:
            return "complete"
        path, _, reason = answer[7:].decode().partition("\0")
        return f"{'degraded, ' if stages else ''}stop {path}:{line}: {reason}"

    def identity(self):
        """Returns the digest of the loaded lines, as the device gave it at the start of the session."""
        return nfcp_check.session_identity(self.link.info)["config"]

    def file_sizes(self, directory):
        """Returns {name: size}, empty for a directory that does not exist yet."""
        try:
            return {name: size for name, _, size in nfcp_check.list_dir(self.link, directory)}
        except nfcp_check.CheckError as error:
            if "NOT_FOUND" not in str(error):
                raise
            return {}

    def has_file(self, path):
        return os.path.basename(path) in self.file_sizes(os.path.dirname(path))

    def read(self, path):
        sizes = self.file_sizes(os.path.dirname(path))
        name = os.path.basename(path)
        assert name in sizes, f"Missing file, found {' '.join(sizes) or 'none'}"
        return nfcp_check.read_file(self.link, path, sizes[name])

    def read_lines(self, path):
        """Returns the lines of a text file, none as long as it does not exist."""
        return self.read(path).decode("ascii").splitlines() if self.has_file(path) else []

    def recorded_values(self, path, output):
        """Returns the values of an output in a file of the recorder, none as long as it has no header."""
        data = self.read(path)
        if not data:
            return []
        recording = nfrec.decode(data)
        names = [channel.name for channel in recording.channels]
        assert output in names, f"Missing output, found {' '.join(names)}"
        return [sample.values[names.index(output)] for sample in recording.samples]

    def remove(self, path):
        self.link.call(nfcp_check.FILE, nfcp_check.F_REMOVE, path.encode())

    def request_restart(self):
        """Returns the result in the answer. After a restart, the link is lost."""
        return self.link.request(nfcp_check.MGMT, 4)[0]

    def retry(self, read, is_expected):
        """Returns the first value of `read` that is as expected, or the last one after the limit."""
        end = time.monotonic() + LOG_LIMIT
        while not is_expected(value := read()) and time.monotonic() < end:
            self.link.receive(0.05)
        return value

    def log_with(self, line):
        """Returns the log as soon as it has a line, which can arrive later than the end of the simulated time. Without
        the line, returns the log after the limit."""
        end = time.monotonic() + LOG_LIMIT
        while line not in (lines := self.log()) and time.monotonic() < end:
            self.link.receive(0.01)
        return lines

    def log_at_rest(self):
        """Returns the log when all lines until now have arrived."""
        self.link.receive(LOG_DELAY)
        return self.log()


class RealTime(Device):
    """A device whose time never stands still."""

    def record(self, schedule, outputs):
        super().record(schedule, outputs)
        # At or after the first recorded run
        self.first = self.count_runs()

    def wait(self, time_ms):
        """Waits until the recorded schedule has had the runs of a time, by its own count. Returns this number, and the
        expected one. A schedule that stops ends the wait later."""
        start, expected = self.count_runs(), self.expect_runs(time_ms)
        end = time.monotonic() + time_ms / 1000 + MARGIN
        while (runs := self.count_runs()) < start + expected and time.monotonic() < end:
            self.link.receive(0.01)
        # The last frame arrives later than the run
        while self.recording.next < runs - self.first:
            assert time.monotonic() < end + MARGIN, "Missing recorded runs"
            self.link.receive(0.01)
        return runs - start, expected


class Native(Device):
    """The firmware as a program of this computer, in simulated time."""

    BASE = "scenarios/base/native.nfnet"
    DISK = "scenarios/base/disk.nfnet"

    def __init__(self, program):
        """`program` is the path of the firmware in the repository."""
        self.program = program
        self.dir = tempfile.TemporaryDirectory()
        self.process = None
        self.bases = [self.BASE]
        # Variables of the program, such as the path of a serial port that is a terminal
        self.environment = {}
        self.begin(0)

    def begin(self, start):
        """Sets what a start of the device begins again. `start` is its place in the log."""
        self.start = start
        self.schedule = self.recording = None
        self.time_ms = 0
        # The runs of the recorded schedule before the recording and until the end of the last wait
        self.first = self.runs = 0

    def path(self, name):
        return os.path.join(self.dir.name, name)

    def stop(self):
        if self.link is not None:
            self.link.port.close()
            self.link = None
        if self.process is not None:
            self.process.kill()
            self.process.wait()
            self.process = None

    def close(self):
        self.stop()
        self.dir.cleanup()

    def add_disk(self):
        """Gives the device an empty writable disk as /ext, before the load."""
        disk = self.path("ext.disk")
        subprocess.run(["mformat", "-C", "-i", disk, "-T", "8192", "-h", "2", "-s", "32", "::"], check=True)
        self.bases.insert(0, self.DISK)
        self.environment["NODEFLIGHT_FAULT_DISK"] = disk

    def add_file(self, path, text):
        """Puts a file on the disk /ext, before the load."""
        directory, name = os.path.split(path)
        assert directory == "/ext" and self.DISK in self.bases, "Expected a file on /ext, and the tag @disk"
        assert self.process is None, "Expected a file before the load"
        with open(self.path(name), "w", encoding="ascii") as file:
            file.write(text + "\n")
        subprocess.run(["mcopy", "-i", self.path("ext.disk"), self.path(name), f"::{name}"], check=True)

    def load(self, netlist):
        """Starts the firmware with a test case, and returns the result of the load. The test case is a file of its own,
        so that the device counts its lines as the scenario does. A second load starts the firmware again, with the
        same disk."""
        self.stop()
        self.begin(0)
        if os.path.exists(self.path("nfcp.sock")):
            os.remove(self.path("nfcp.sock"))
        base = ""
        for name in self.bases:
            with open(os.path.join(ROOT, name), encoding="ascii") as file:
                base += file.read()
        files = {"boot.nfnet": base, "testcase.nfnet": netlist + "\n"}
        for name, text in files.items():
            with open(self.path(name), "w", encoding="ascii") as file:
                file.write(text)
        image = self.path("l1conf.img")
        subprocess.run([MAKE_IMAGE, "image", "readelf", image, os.path.join(ROOT, self.program), *map(self.path, files)], check=True)
        environment = {"NODEFLIGHT_L1CONF": image, "NODEFLIGHT_NFCP": self.path("nfcp.sock"), **self.environment}
        with open(self.path("log"), "wb") as log:
            self.process = subprocess.Popen([os.path.join(ROOT, self.program)], env=environment, stdout=log, stderr=subprocess.STDOUT)
        result = self.until(self.load_result)
        self.link = nfcp_check.Link(self.path("nfcp.sock"))
        self.link.open_session()
        answer = self.load_answer()
        assert answer == result, f"Expected the same result in the log and over NFCP: {result}, {answer}"
        return result

    def restart(self):
        """Restarts the device over NFCP, and returns the result of the load. The log, the recording and the simulated
        time begin again."""
        start = os.path.getsize(self.path("log"))
        self.link, _ = nfcp_check.restart(self.link)
        self.begin(start)
        return self.load_answer()

    def record(self, schedule, outputs):
        super().record(schedule, outputs)
        self.first = self.runs = self.count_runs()

    def set_input(self, name, value):
        """Sets an input of the simulation. The device answers with an error for another name or type."""
        if isinstance(value, bool):
            operation, data = nfcp_check.S_SET_INPUT_BOOL, struct.pack(">I", value)
        else:
            operation, data = nfcp_check.S_SET_INPUT, struct.pack(">f", value)
        self.link.call(nfcp_check.SIM, operation, data + name.encode())

    def load_result(self):
        assert self.process.poll() is None, "Program ended"
        return next((line.removeprefix("load: ") for line in self.log() if line.startswith("load: ")), None)

    def log(self):
        """Returns the complete lines of the log since the start of the device, without time and task."""
        with open(self.path("log"), encoding="ascii") as log:
            log.seek(self.start)
            return [line.split(": ", 1)[-1] for line in log.read().split("\n")[:-1]]

    @staticmethod
    def until(condition):
        """Returns the first true value of `condition`."""
        end = time.monotonic() + LIMIT
        while not (value := condition()):
            assert time.monotonic() < end, f"No answer within {LIMIT} s"
            time.sleep(0.01)
        return value

    def wait(self, time_ms):
        """Runs the simulation for a time. Returns the number of runs recorded in it, and the expected one."""
        self.time_ms += time_ms
        self.link.reached = None
        self.link.call(nfcp_check.SIM, nfcp_check.S_RUN_UNTIL, struct.pack(">Q", self.time_ms * 1000))
        self.until(lambda: self.link.receive(0.01) or self.link.reached is not None)
        # The last frame arrives later than the end
        runs = self.count_runs()
        self.until(lambda: self.link.receive(0.01) or self.recording.next >= runs - self.first)
        before, self.runs = self.runs, runs
        return runs - before, self.expect_runs(time_ms)


class NativeRealTime(RealTime, Native):
    """The firmware as a program of this computer, in real time."""

    BASE = "scenarios/base/native_real_time.nfnet"
