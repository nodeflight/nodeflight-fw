#!/usr/bin/env python3
#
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
Tests of the platform as a whole: a device starts an application from its
files, a host reads and replaces it, and a stage that fails leaves the earlier
ones in operation. Uses the program of the target fault, a test build of the
simulator, with the writable disk host_disk in the place of a memory card, and
the program of the target native as another firmware.

Run from the root of the repository, after a build, with:
    python3 -I tools/platform_tests.py
"""

import concurrent.futures
import hashlib
import os
import re
import struct
import subprocess
import sys
import time
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import config_digest  # noqa: E402
import fault_tests  # noqa: E402
import nfcp_check  # noqa: E402
import nfcp_put  # noqa: E402
import sim_tests  # noqa: E402

FIRMWARE = {"fault": fault_tests.PROGRAM, "native": sim_tests.PROGRAM}
PROJECT = fault_tests.PROJECT

# Host access without a card
HOST = """per ser_nfcp host_socket
var lock bool false
mod - nfcp ser_nfcp @lock
mod mon monitor 2 1024
"""

# Two applications with other schedules, nodes and results
COUNT = """begin count 0.1
var step float 2
var limit float 1000000
sch loop 1
mod - sch_sim loop 1000
mod dt time_diff_f loop
mod sum int_f loop @step
mod twice add_f loop @step @step
end count
"""
SCALE = """begin scale 0.1
var gain float 3
sch slow 2
mod - sch_sim slow 100
mod product mul_f slow @gain @gain
end scale
"""
# (schedule, output, value) of each
COUNT_VALUE, SCALE_VALUE = ("loop", "twice.out", 4.0), ("slow", "product.out", 9.0)


class SerialPort(nfcp_check.SocketPort):
    """Sends as a serial port at 115200 baud does, 11 bytes in a millisecond, so a request arrives in many parts."""

    def write(self, data):
        for at in range(0, len(data), 11):
            super().write(data[at:at + 11])
            time.sleep(0.001)


class PacketPort(nfcp_check.SocketPort):
    """Sends as a USB port does, in packets of up to 64 bytes."""

    def write(self, data):
        for at in range(0, len(data), 64):
            super().write(data[at:at + 64])


class PlatformTest(fault_tests.FaultTest):
    # The tests of the base classes run in their own files
    for name in dir(fault_tests.FaultTest):
        if name.startswith("test_"):
            locals()[name] = None
    del name

    @staticmethod
    def parallel(function, *args):
        """Calls a function with each tuple of arguments at the same time, and returns the results in their order."""
        with concurrent.futures.ThreadPoolExecutor(len(args)) as pool:
            return [future.result() for future in [pool.submit(function, *each) for each in args]]

    def start_from_files(self, name, files, firmware="fault"):
        """Starts a process without a card from the files of a directory, waits for its load and returns a link."""
        directory = self.path(name)
        os.mkdir(directory)
        for file_name, text in files.items():
            with open(os.path.join(directory, file_name), "w", encoding="ascii") as file:
                file.write(text)
        image, log = self.path(name + ".img"), self.path(name + ".log")
        subprocess.run([sim_tests.MAKE_IMAGE, "image", "readelf", image, FIRMWARE[firmware],
                        *(os.path.join(directory, file_name) for file_name in files)], check=True)
        with open(log, "wb") as out:
            process = subprocess.Popen([FIRMWARE[firmware]], stdout=out, stderr=subprocess.STDOUT,
                                       env=self.environment(L1CONF=image, NFCP=self.path(name + ".sock")))
        self.addCleanup(self.stop, process)
        self.assertIn(": load: complete\n", self.wait_log(process, log, 1))
        return self.link(self.path(name + ".sock"))

    def value(self, link, schedule, output):
        """Returns the value of an output after 20 ms of simulated time."""
        now = self.state(link)[0]
        stream = self.monitor(link, schedule, [output])
        self.run_until(link, now + 20000)
        limit = time.monotonic() + sim_tests.TIMEOUT
        while stream.samples == 0:
            self.assertLess(time.monotonic(), limit)
            link.receive(0.01)
        nfcp_check.Monitors(link).stop(0)
        return struct.unpack(">f", stream.last)[0]

    def assert_runs(self, link, application, other):
        """One application runs with its value, and the schedules of the other one do not exist."""
        schedule, output, value = application
        self.assertEqual(self.value(link, schedule, output), value)
        self.assertNotIn(other[0], [name for name, _, _ in nfcp_check.schedules(link)])

    # @verifies nffw-exec-4@1
    # @verifies nffw-exec-6@1
    def test_application_from_card(self):
        """The same program and the same internal files start the application that the file on the card has."""
        disk = self.disk("card", COUNT)
        process, log = self.spawn(disk, "first")
        self.assertIn(": load: complete\n", log)
        link = self.link(self.path("first"))
        self.assert_runs(link, COUNT_VALUE, SCALE_VALUE)
        # The new file counts at the next start
        new = self.path("scale.nfnet")
        with open(new, "w", encoding="ascii") as file:
            file.write(SCALE)
        subprocess.run(["mcopy", "-o", "-i", disk, new, "::/nf/main.nfnet"], check=True)
        self.assert_runs(link, COUNT_VALUE, SCALE_VALUE)
        self.stop(process)
        _, log = self.spawn(disk, "second")
        self.assertIn(": load: complete\n", log)
        self.assert_runs(self.link(self.path("second")), SCALE_VALUE, COUNT_VALUE)

    # @verifies nffw-exec-5@1
    def test_application_from_internal_storage(self):
        boot = "begin boot 0.1\n" + HOST + "end boot\ninc /int/app.nfnet\n"
        link = self.start_from_files("internal", {"boot.nfnet": boot, "app.nfnet": COUNT})
        self.assertEqual([entry[0] for entry in nfcp_check.list_dir(link, "/")], ["int"])
        self.assert_runs(link, COUNT_VALUE, SCALE_VALUE)

    # @verifies nffw-exec-12@1
    def test_failed_stage(self):
        """Each kind of error in the last stage: host access and the application of the stages before run on."""
        cases = {
            "module": ("mod x no_such_module next\n", "Unknown type no_such_module"),
            "argument": ("mod x neg_f next\n", "Args "),
            "peripheral": ("mod - nfcp ser_nfcp @lock\n", "Peripheral busy"),
            "resource": ("per a host_pins pin_a00 pin_a01\nmod one gpio_out a next @lock false\n"
                         "per b host_pins2 pin_a01 pin_none\nmod two gpio_out b next @lock false\n", "Resource busy"),
            "memory": ("mod x monitor 4 2000000\n", "Out of memory"),
            "link": ("mod x add_f next @step missing.out\n", "missing.out"),
            "schedule": ("mod x add_f loop @step @step\n", "Sch loop of other stage"),
        }

        def fail(name, lines, reason):
            project = COUNT + "begin bad 0.1\nsch next 2\nmod - sch_sim next 1000\n" + lines + "end bad\n"
            process, log = self.spawn(self.disk(name, project), name)
            self.assertIn(": loaded stage: count\n", log)
            self.assertIn(": load: degraded, stop", log)
            link = self.link(self.path(name))
            _, rsp = link.call(nfcp_check.STATE, 1)
            self.assertNotEqual(rsp[0], nfcp_check.LOAD_COMPLETE)
            self.assertIn(reason.encode(), rsp)
            self.assert_alive(link, project)
            self.assertEqual(self.value(link, *COUNT_VALUE[:2]), COUNT_VALUE[2])
            # The way to correct it
            nfcp_put.put(nfcp_check, link, COUNT.encode(), PROJECT)
            self.assertIsNone(process.poll())

        self.parallel(fail, *((name, *case) for name, case in cases.items()))

    # @verifies nffw-exec-13@1
    def test_memory_in_use(self):
        """The memory use stays that after the load, with every module and every function of the host in use."""
        faults = "begin faults 0.1\nsch f 1\nmod - sch_sim f 1000\nmod broken report_fault f 2\nend faults\n"

        def use(name, project):
            _, log = self.spawn(self.disk(name, project + faults), name)
            self.assertIn(": load: complete\n", log)
            link = self.link(self.path(name))
            used = self.heap_used(link)
            self.use_everything(link, name)
            self.assertEqual(self.heap_used(link), used)
            with open(self.path(name + ".log"), encoding="ascii") as file:
                log = file.read()
            self.assertNotIn(fault_tests.REFUSED, log)
            self.assertNotIn("[assert error]", log)

        self.parallel(use, *fault_tests.PROJECTS.items())

    def use_everything(self, link, name):
        monitors = nfcp_check.Monitors(link)
        entries = monitors.entries()
        for index, entry in enumerate(entries):
            monitors.open(index, 1, "base")
            for channel in range(entry[1]):
                monitors.set_channel(index, channel, "time.out")
            monitors.start(index, entry[1])
        nfcp_put.put(nfcp_check, link, bytes(range(256)) * 20, "/ext/a/b/file")
        link.call(nfcp_check.FILE, nfcp_check.F_RENAME, b"\0/ext/a/b/file\0/ext/a/b/other")
        self.assertEqual(nfcp_check.read_file(link, "/ext/a/b/other", 5120), bytes(range(256)) * 20)
        link.call(nfcp_check.FILE, nfcp_check.F_REMOVE, b"/ext/a/b/other")
        for entry in ("/", "/int", "/ext", "/ext/a"):
            nfcp_check.list_dir(link, entry)
        if name != "log":
            for value in (4.0, 1.0):
                link.call(nfcp_check.PARAM, 3, struct.pack(">Bf", nfcp_check.VTYPE["float"], value) + b"gain")
        nfcp_check.schedules(link)
        now = self.state(link)[0]
        self.run_until(link, now + 1000000)
        link.receive(0.1)
        for index in range(len(entries)):
            monitors.stop(index)
        if name != "log":
            self.assertIn("ext", [entry[0] for entry in nfcp_check.list_dir(link, "/")])
            self.assertTrue([entry for entry in nfcp_check.list_dir(link, "/ext") if entry[0].startswith("rec")],
                            nfcp_check.list_dir(link, "/ext"))

    # @verifies nffw-host-1@1
    def test_host_replaces_application(self):
        """A host writes the new file and restarts the device, over a port that receives as a serial one and as USB."""
        def replace(name, port):
            process, log = self.spawn(self.disk(name, COUNT), name)
            self.assertIn(": load: complete\n", log)
            link = self.port_link(name, port)
            self.assert_runs(link, COUNT_VALUE, SCALE_VALUE)
            nfcp_put.put(nfcp_check, link, SCALE.encode(), PROJECT)
            link.request(nfcp_check.MGMT, fault_tests.MGMT_RESET)
            link.port.close()
            log = self.wait_log(process, self.path(name + ".log"), 2)
            self.assertIn(": loaded stage: scale\n", log)
            self.assert_runs(self.port_link(name, port), SCALE_VALUE, COUNT_VALUE)

        self.parallel(replace, ("serial", SerialPort), ("packet", PacketPort))

    def port_link(self, name, port):
        """Returns a link with an open session, whose requests are sent by a kind of port."""
        link = nfcp_check.Link(self.path(name))
        link.port.__class__ = port
        self.addCleanup(link.port.close)
        link.open_session()
        return link

    # @verifies nffw-mon-3@1
    def test_host_identifies_what_runs(self):
        """A host compares the identity of a device with the files and the program it has."""
        boot = "begin boot 0.1\n" + HOST + "end boot\ninc /int/app.nfnet\n"
        app = {"same": COUNT, "value": COUNT.replace("step float 2", "step float 3"),
               "comment": COUNT.replace("sch loop", "# Loop\nsch   loop"),
               "connection": COUNT.replace("twice add_f loop @step @step", "twice add_f loop @step @limit")}
        self.assertEqual(len(set(app.values())), 4)
        devices = [(name, {"boot.nfnet": boot, "app.nfnet": text}) for name, text in app.items()]
        devices.append(("firmware", {"boot.nfnet": boot, "app.nfnet": COUNT}, "native"))
        links = dict(zip([device[0] for device in devices], self.parallel(self.start_from_files, *devices)))
        config = hashlib.sha256(config_digest.canonical_stream(self.path("same"))).digest()
        firmware = self.build_id(FIRMWARE["fault"])
        result = {}
        for name, link in links.items():
            identity = nfcp_check.parse_identity(link.info[3:112])
            result[name] = identity["build_id"] == firmware, identity["config"] == config
        self.assertEqual(result, {"same": (True, True), "value": (True, False), "comment": (True, True),
                                  "connection": (True, False), "firmware": (False, True)})
        self.assertEqual(nfcp_check.parse_identity(links["firmware"].info[3:112])["build_id"],
                         self.build_id(FIRMWARE["native"]))

    @staticmethod
    def build_id(program):
        """Returns the build ID of an ELF file."""
        text = subprocess.run(["readelf", "-n", program], check=True, capture_output=True, text=True).stdout
        return bytes.fromhex(re.search(r"Build ID: ([0-9a-f]+)", text)[1])


if __name__ == "__main__":
    unittest.main()
