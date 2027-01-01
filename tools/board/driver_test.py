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
What the scripts of the driver tests share: one test module of
src/target/driver_test/ on a board, the log, and a serial port of this computer.
device.py has the board and its ports. The firmware is that of the directory of
the board in out/driver-tests/, with one module for each port under test.
"""

import contextlib
import os
import re
import struct
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import device  # noqa: E402
import nfcp_check  # noqa: E402

# Seconds from a parameter to an output that shows it
RESPONSE = 3
# Of a function that a node can call in a schedule, in us: nffwtgt-drv-3. The modules measure by the clock, so their
# times also have the interrupts and the tasks of a higher priority, which the limit excludes: a time above the limit
# is a question about its cause before it is an error of the driver
LIMIT = 100


def set_param(link, name, value):
    link.call(nfcp_check.PARAM, 3, struct.pack(">Bi", 3, value) + name.encode())


def find_monitor(link, name):
    """Returns the number of a monitor of the firmware."""
    names = [entry[4] for entry in nfcp_check.Monitors(link).entries()]
    if name not in names:
        raise nfcp_check.CheckError(f"Missing monitor {name} in firmware, monitors: {' '.join(names)}")
    return names.index(name)


class Module:
    """A test module `name`, with the schedule <name>_sch, the monitor <name>_mon and the parameters <name>_<input>."""

    def __init__(self, link, name, outputs):
        self.link = link
        self.name = name
        self.outputs = outputs
        self.monitors = nfcp_check.Monitors(link)
        self.monitor = find_monitor(link, f"{name}_mon")
        self.values = {}

    def set_param(self, name, value):
        set_param(self.link, f"{self.name}_{name}", value)

    def watch(self, output, value, timeout):
        """Returns the outputs once one of them has a value, from the running monitor."""
        end = time.monotonic() + timeout
        while self.values.get(output) != value:
            if time.monotonic() > end:
                raise AssertionError(f"Output {self.name}.{output} not {value} within {timeout:g} s: {self.values}")
            self.link.receive(0.01)
            last = self.link.stream.last
            if last:
                self.values = dict(zip(self.outputs, struct.unpack(f">{len(self.outputs)}i", last)))
        return self.values

    @contextlib.contextmanager
    def monitoring(self):
        """The time in which the monitor of the module has the link."""
        self.monitors.open(self.monitor, 1, f"{self.name}_sch")
        for i, output in enumerate(self.outputs):
            self.monitors.set_channel(self.monitor, i, f"{self.name}.{output}")
        self.values = {}
        self.monitors.start(self.monitor, len(self.outputs))
        try:
            yield
        finally:
            self.monitors.stop(self.monitor)

    def begin(self, when_ready, params):
        """Starts a run in the time of monitoring(), and returns its number."""
        for name, value in params.items():
            self.set_param(name, value)
        end = time.monotonic() + RESPONSE
        while not self.link.stream.last:
            if time.monotonic() > end:
                raise AssertionError(f"No sample of {self.name}_mon")
            self.link.receive(0.01)
        done = struct.unpack(">i", self.link.stream.last[4 * self.outputs.index("done"):][:4])[0]
        number = done % 0x7FFFFFFF + 1
        self.set_param("run", number)
        if when_ready:
            self.watch("ready", number, RESPONSE)
            when_ready()
        return number

    def run(self, timeout, when_ready=None, **params):
        """Makes one run and returns its outputs. Calls when_ready() once the module waits for data."""
        with self.monitoring():
            return self.watch("done", self.begin(when_ready, params), timeout)

    def start(self, when_ready=None, **params):
        """Starts a run and leaves the link to others, until finish(). Returns the number of the run."""
        with self.monitoring():
            return self.begin(when_ready, params)

    def finish(self, number, timeout):
        """Waits for the end of a run and returns its outputs."""
        with self.monitoring():
            return self.watch("done", number, timeout)


class Log:
    """The log of the device, from now on."""

    def __init__(self, link):
        self.link = link
        self.port = nfcp_check.Port(device.log_port(), None)
        self.data = b""
        self.read()
        self.clear()

    def close(self):
        self.port.close()

    def read(self):
        while data := self.port.read(0.05):
            self.data += data
        return self.data.decode(errors="replace")

    def clear(self):
        """Forgets the lines so far."""
        self.read()
        self.data = b""

    def wait(self, condition, timeout):
        """Reads until condition(text) is true, and returns its last result. Keeps the session of NFCP open, which the
        device ends after a few seconds without a request."""
        end = time.monotonic() + timeout
        while not (result := condition(self.read())) and time.monotonic() < end:
            self.link.refresh()
        return result


def fault_count(text, fault, instance):
    """Returns the occurrences of a fault that the lines of a log report."""
    line = rf"\[fault\]: {re.escape(fault)} {re.escape(instance)} x(\d+)"
    return sum(int(count) for count in re.findall(line, text))


def largest_file(link):
    """Returns the path and the content of the largest file of the internal disk, compared with the checksum that the
    device calculates."""
    path, size = max(nfcp_check.walk_int(link, "/int"), key=lambda entry: entry[1])
    data = nfcp_check.read_file(link, path, size)
    nfcp_check.file_crc_check(link, path, data)
    return path, data


class Line:
    """A serial port of this computer. Receives in a thread, as its driver has little room."""

    def __init__(self, path, rate):
        self.port = nfcp_check.Port(path, rate)
        # An adapter that changes its rate can give a wrong byte
        time.sleep(0.05)
        while self.port.read(0):
            pass
        self.received = bytearray()
        self.ended = threading.Event()
        self.threads = [threading.Thread(target=self.receive)]
        self.threads[0].start()

    def receive(self):
        while not self.ended.is_set():
            self.received += self.port.read(0.02)

    def send(self, data):
        """Sends in a thread, so this one keeps the session of NFCP."""
        self.threads.append(threading.Thread(target=self.port.write, args=(data,)))
        self.threads[-1].start()

    def wait_received(self, count, timeout):
        """Waits for a number of bytes, and a short time more for surplus ones, and returns what has come."""
        end = time.monotonic() + timeout
        while len(self.received) < count and time.monotonic() < end:
            time.sleep(0.01)
        time.sleep(0.05)
        return bytes(self.received)

    def close(self):
        self.ended.set()
        for thread in self.threads:
            thread.join()
        self.port.close()
