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
import nfrec  # noqa: E402
import operation_tests  # noqa: E402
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

    # @verifies nffwmgt-file-2@2
    def test_transfer_loses_power(self):
        """The power ends at each sector that a transfer writes: the card has the former or the new application.

        FAT has no rename that replaces a file, so the former one is gone for some sectors at the end. The new one is
        complete then, under its temporary name, and a host renames it after the next start.

        The sectors before the end are complete here. A real card can lose more when its power ends in a write, such as
        data that was written before.
        """
        old, new = COUNT.encode(), SCALE.encode()
        number, left = 1, []
        while None not in left:
            left += self.parallel(self.transfer_until, *((n,) for n in range(number, number + 12)))
            number += 12
        left = left[:left.index(None)]
        before = [files for files in left if files[0] == old]
        renaming = [files for files in left if files[0] is None]
        self.assertEqual(left, before + renaming)
        self.assertGreater(len(before), 4)
        self.assertEqual(set(renaming), {(None, new)})

    # @verifies nffwmgt-file-2@2
    def test_transfer_loses_connection(self):
        """The connection ends after each request of a transfer: the former application stays until the rename."""
        disk = self.disk("link", COUNT)
        _, log = self.spawn(disk, "link")
        self.assertIn(": load: complete\n", log)

        class Ends(Exception):
            pass

        complete, number = False, 1
        while not complete:
            link = nfcp_check.Link(self.path("link"))
            left, exchange = number, link.exchange

            def count(*args):
                nonlocal left
                left -= 1
                if left == 0:
                    raise Ends
                return exchange(*args)

            link.exchange = count
            try:
                self.deploy(link, SCALE)
                complete = True
            except Ends:
                self.assertEqual(self.read_disk(disk, "nf/main.nfnet"), COUNT.encode())
            link.port.close()
            number += 1
        self.assertGreater(number, 8)
        self.assertEqual(self.read_disk(disk, "nf/main.nfnet"), SCALE.encode())

    def transfer_until(self, number):
        """Returns (application, temporary file) after the power has ended at a sector, or None without that."""
        name = f"cut{number}"
        disk = self.disk(name, COUNT)
        process, log = self.spawn(disk, name, FAULT_DISK_WRITES=number)
        self.assertIn(": load: complete\n", log)
        link = self.link(self.path(name))
        try:
            self.deploy(link, SCALE)
            return None
        except (OSError, nfcp_check.CheckError):
            process.wait(sim_tests.TIMEOUT)
        files = self.read_disk(disk, "nf/main.nfnet"), self.read_disk(disk, "nf/main.tmp")
        if files[0] is None:
            self.finish(disk, f"again{number}")
        return files

    def finish(self, disk, name):
        """The device starts without an application, a host finishes the transfer, and the next start has the new one."""
        process, log = self.spawn(disk, name)
        self.assertNotIn(": load: complete\n", log)
        self.rename(self.link(self.path(name)))
        self.stop(process)
        self.assertEqual(self.read_disk(disk, "nf/main.nfnet"), SCALE.encode())
        _, log = self.spawn(disk, name + "b")
        self.assertIn(": load: complete\n", log)

    @staticmethod
    def deploy(link, text):
        """Replaces the application as docs/nfcp-specification.md asks for: a file of another name, then the rename."""
        nfcp_put.put(nfcp_check, link, text.encode(), "/ext/nf/main.tmp")
        PlatformTest.rename(link)

    @staticmethod
    def rename(link):
        link.call(nfcp_check.FILE, nfcp_check.F_RENAME, b"\x01/ext/nf/main.tmp\0" + PROJECT.encode())

    @staticmethod
    def read_disk(disk, path):
        """Returns the content of a file of a disk image, or None without one."""
        res = subprocess.run(["mcopy", "-i", disk, "::/" + path, "-"], capture_output=True, check=False)
        return res.stdout if res.returncode == 0 else None

    # @verifies nffw-mon-4@1
    # @verifies nffw-mon-7@1
    # @verifies nffwmgt-rec-3@1
    def test_recording_loses_power(self):
        """No host is connected, and the power ends at sectors in turn: the card has the recording and the fault.

        The radio has no signal and triggers the schedule by the clock, 10 times a second. Without a simulated
        schedule, the times are those of this clock.

        The fault report is the last module: if the faults are looked at between it and the end of the load, the file
        comes 10 s later. On a busy computer, this can still happen to some of the processes.

        The sectors before the end are complete here. A real card can lose more when its power ends in a write, such as
        data that was written before.
        """
        project = """\
begin operation 0.1
per port host_stdio
var step float 0.5
sch radio 2
mod rc crsf port radio 10
mod dt time_diff_f radio
mod sum add_f radio dt.out @step
mod broken report_fault radio 5
mod rec recorder radio ext 3 4096 1 -
mod - rec_f rec dt.out
mod - rec_f rec sum.out
mod - fault_report ext
end operation
"""
        boot = "begin boot 0.1\n" + HOST + "mod ext host_disk\nend boot\ninc " + PROJECT + "\n"
        self.boot = self.image(boot, "clock")
        ends = self.parallel(self.record_until, *((project, number) for number in range(1, 31)))
        # The power ended before anything is due, and later than 2 s after the start and 1 s after the fault and its
        # file
        self.assertGreater(ends.count((False, False)), 4)
        self.assertGreater(ends.count((True, True)), 2)

    def record_until(self, project, number):
        """Checks the card after the power has ended at a sector; returns whether a recording and a fault are due."""
        name = f"rec{number}"
        disk = self.disk(name, project)
        process, _ = self.spawn(disk, name, FAULT_DISK_WRITES=number)
        process.wait(sim_tests.TIMEOUT)
        with open(self.path(name + ".log"), encoding="ascii") as file:
            log = file.read()
        end = int(re.search(r"^power off at (\d+) ms$", log, re.MULTILINE)[1])
        times = {text: (int(m) * 60 + int(s)) * 1000 + int(ms)
                 for _, m, s, ms, _, text in operation_tests.LINE.findall(log)}

        # 2 s for the requirement, and the samples are later than the end of the load
        recording = "load: complete" in times and end - times["load: complete"] > 2000
        if recording:
            record = nfrec.decode(self.read_disk(disk, "rec/00001.nfrec"))
            samples = record.samples
            self.assertEqual([sample.number for sample in samples], list(range(len(samples))))
            self.assertLess(end - times["load: complete"] - sum(s.time_us for s in samples) / 1000, 2000)
            for sample in samples[1:]:
                period, total = sample.values
                # Both of the same clock, one after the other, and another task can run in between
                self.assertAlmostEqual(period, sample.time_us / 1e6, delta=0.5)
                self.assertEqual(total, struct.unpack(">f", struct.pack(">f", period + 0.5))[0])

        reported = [at for text, at in times.items() if text.startswith("[fault]: test.fault broken x")]
        # Created with the first line, up to 10 s after the load (docs/modules/recorder.md)
        created = [at for text, at in times.items() if text.startswith("fault report: ")]
        fault = bool(reported and created) and end - max(reported[0], created[0]) >= 1000
        if fault:
            self.assertIn(b"test.fault broken x", self.read_disk(disk, "fault/00001.txt"))
        return recording, fault

    # @verifies nffw-exec-10@1
    # @verifies nffw-mon-6@1
    def test_reports_change_nothing(self):
        """Faults and log lines in each run, more than the log takes: the outputs are those of a run without them.

        The control of a quadcopter, with its arming gate. The time of a call, and that it never waits, is in
        node_calls_test.c, and a log call that could wait ends this program.
        """
        switches = [("pre_arm", "bool"), ("arm", "bool")]
        inputs = self.record("in.nfrec", [("throttle",), ("push",), ("roll",), ("pitch",), ("yaw",), *switches], [
            (0, 0.5, 0.0, 0.0, 0.0, 0.0, 0, 0), (100000, 0.5, 0.0, 0.0, 0.0, 0.0, 1, 0),
            (100000, 0.5, 0.0, 1.0, -0.5, 0.3, 1, 1), (300000, 0.5, 5.0, 1.0, -0.5, 0.3, 0, 1),
            (1000000, 0.5, 0.0, 1.0, -0.5, 0.3, 0, 0)])
        netlist = sim_tests.quadcopter()
        first = "mod throttle sim_in_f loop throttle\n"
        self.assertEqual(netlist.count(first), 1)
        lines = {
            "plain": "",
            "faults": "".join(f"mod broken{i} report_fault loop 1\n" for i in range(4)),
            "log": "".join(f"mod line{i} print_f loop @gain 1\n" for i in range(20)),
        }

        def run(name):
            image = self.image(netlist.replace(first, lines[name] + first), name)
            res = subprocess.run(
                [fault_tests.PROGRAM], capture_output=True, text=True, timeout=sim_tests.TIMEOUT, check=False,
                env=self.environment(L1CONF=image, SIM_IN=inputs, SIM_OUT=self.path(name + "_out"),
                                     SIM_DURATION_US=2000000))
            self.assertEqual((res.returncode, res.stderr), (0, ""))
            return nfrec.read(self.path(name + "_out", "loop.nfrec")), res.stdout

        (plain, _), (faults, _), (full, log) = self.parallel(run, *((name,) for name in lines))
        self.assertIn("... dropped ", log)
        self.assertEqual(len(plain.samples), 2000)
        # The motors run from the arming on, until the end of it
        motor = [channel.name for channel in plain.channels].index("motor1")
        driven = [sum(sample.values[motor:motor + 4]) for sample in plain.samples]
        self.assertGreater(min(driven[250:1500]), 0)
        self.assertEqual(max(driven[1501:]), 0)
        self.assertEqual(faults.samples, plain.samples)
        self.assertEqual(full.samples, plain.samples)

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
            identity = nfcp_check.session_identity(link.info)
            result[name] = identity["build_id"] == firmware, identity["config"] == config
        self.assertEqual(result, {"same": (True, True), "value": (True, False), "comment": (True, True),
                                  "connection": (True, False), "firmware": (False, True)})
        self.assertEqual(nfcp_check.session_identity(links["firmware"].info)["build_id"],
                         self.build_id(FIRMWARE["native"]))

    @staticmethod
    def build_id(program):
        """Returns the build ID of an ELF file."""
        text = subprocess.run(["readelf", "-n", program], check=True, capture_output=True, text=True).stdout
        return bytes.fromhex(re.search(r"Build ID: ([0-9a-f]+)", text)[1])


if __name__ == "__main__":
    unittest.main()
