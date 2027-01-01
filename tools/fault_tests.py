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
Tests of a load that runs out of memory: the stages before it run on, with
NFCP, and a smaller project loads after a restart. Uses the program of the
target fault, a test build of the simulator: NODEFLIGHT_FAULT_ALLOC=<n> lets
the n-th allocation and all after it fail, an allocation by another task than
the loader during the load ends the program, the module host_disk is a writable
disk, on which the project is loaded as from an SD card, and the module
late_alloc requests memory after the load, which has to fail.

Run from the root of the repository, after a build, with:
    python3 -I tools/fault_tests.py
"""

import concurrent.futures
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import nfcp_check  # noqa: E402
import nfcp_put  # noqa: E402
import sim_tests  # noqa: E402

PROGRAM = os.path.join(sim_tests.ROOT, "out", "fault", "nodeflight")
MODULES = os.path.join(sim_tests.ROOT, "out", "fault", "modules")
PROJECT = "/ext/nf/main.nfnet"

FILE, STATE, SIM = nfcp_check.FILE, nfcp_check.STATE, nfcp_check.SIM

# As /int/boot.nfnet of a board: the way in and the disk, and a schedule that has to run on
BOOT = """begin boot 0.1
per ser_nfcp host_socket
var lock bool false
mod - nfcp ser_nfcp @lock
mod mon monitor 2 1024
sch base 2
mod - sch_sim base 1000
mod time time_diff_f base
mod ext host_disk
end boot
inc /ext/nf/main.nfnet
"""

# Every module type that a board has too, and that loads in the simulator. {rc} is a radio
ALL = """begin first 0.1
var gain float 1 0 5
var count int 3
var on bool true
per port host_stdio
sch ctrl 3
sch slow 1
{rc}
mod - sch_decim ctrl slow 10
mod beat heartbeat_source ctrl
mod gated heartbeat_source_gated ctrl @on
mod beats heartbeat_monitor slow beat.out 0.1
mod add add_f ctrl rc.ch1 @gain rc.ch4
mod sub sub_f ctrl rc.ch2 add.out
mod mul mul_f ctrl rc.ch3 @gain
mod div div_f ctrl mul.out @gain
mod neg neg_f ctrl div.out
mod min min_f ctrl add.out sub.out
mod max max_f ctrl add.out sub.out
mod clamp clamp_f ctrl max.out neg.out @gain
mod map map_f ctrl clamp.out -1 1 0 1
mod int int_f ctrl add.out
mod wrap int_wrap_f ctrl add.out -1 1
mod limit int_limit_f ctrl add.out @on - neg.out @gain
mod der der_f ctrl int.out 100
mod sin sin_f ctrl int.out
mod dt time_diff_f ctrl
mod - fault_report ext
end first
begin second 0.1
sch late 3
mod - sch_decim ctrl late 1
mod and and_b late rc.failsafe @on
mod or or_b late and.out @on rc.failsafe
mod not not_b late or.out
mod thr threshold_f late sin.out 0 0.1
mod sel select_f late thr.out add.out sub.out
mod hf hold_f late sel.out @on
mod hb hold_b late not.out @on
mod hi hold_i late @count @on
mod always arming_always late
mod from arming_from_bool late @on
mod gate arming_gate late thr.out not.out @on rc.signal_loss
mod to arming_to_bool late gate.out
mod armed nfcp_armed gate.out
mod lp lowpass_f late sel.out 10
mod lpc lowpass_coef_f late @gain 1
mod lpa lowpass_apply_f late sel.out lpc.coef
mod hp highpass_f late sel.out 10
mod hpc highpass_coef_f late @gain 1
mod hpa highpass_apply_f late sel.out hpc.coef
mod lp2 lowpass2_f late sel.out 10
mod lp2c lowpass2_coef_f late @gain 1
mod lp2a lowpass2_apply_f late sel.out lp2c.coef
mod bp bandpass_f late sel.out 10 5
mod bpc bandpass_coef_f late @gain 5 1
mod bpa bandpass_apply_f late sel.out bpc.coef
mod no notch_f late sel.out 10 5
mod noc notch_coef_f late @gain 5 1
mod noa notch_apply_f late sel.out noc.coef
mod - print_f late lp.out 10
mod mon2 monitor 4 2048
mod rec recorder ctrl ext 3 4096 1 @on
mod - rec_f rec lp.out
mod - rec_b rec to.out
mod - rec_i rec hi.out
end second
"""

RADIOS = {"crsf": "mod rc crsf port ctrl 100", "fport": "mod rc fport port ctrl"}

# No simulated peripheral for them, part of the simulation itself, or for operation_tests.py and board_load_tests.py
NOT_LOADED = {"gpio_in", "gpio_out", "dshot", "dshot_bidir", "servo", "sch_timer", "sdcard", "motion_mpu6000",
              "motion_mpu6500", "sch_sim", "sch_sim_pause", "sim_in_f", "sim_in_b", "sim_out_f", "sim_out_b", "report_fault",
              "busy_task"}

SMALL = "begin small 0.1\nsch s 1\nmod - sch_sim s 100\nmod dt time_diff_f s\nend small\n"


# The serial port is taken by the radio in the other projects
LOG = "begin log 0.1\nper port host_stdio\nmod - stdout port\nend log\n"

# Requests memory after the load
LATE = "begin late 0.1\nsch s 3\nmod - sch_sim s 1000\nmod - late_alloc s 64\nend late\n"
REFUSED = "[memory error]: Request after load: "

PROJECTS = {**{name: ALL.format(rc=line) for name, line in RADIOS.items()}, "log": LOG}

# The functions that take memory from the heap
ALLOCATION = re.compile(
    r"\b(rtos_alloc|rtos_alloc_fast|rtos_alloc_stage|heap_alloc|heap_alloc_fast|heap_alloc_stage|"
    r"stage_begin|str_dup|str_dup_argv|capture_buffer_init|disk_numbered_init|map_set|malloc|calloc)\(")

LOAD_COMPLETE, LOAD_STOPPED_AT_LINE = nfcp_check.LOAD_COMPLETE, nfcp_check.LOAD_STOPPED_AT_LINE

# Operations of docs/nfcp-specification.md
MGMT_RESET = 4
STATE_GET_HEALTH = 2


# @program-verifies nffwplt-mem-2@1
class FaultTest(sim_tests.InteractiveTest):
    # The tests of the base class run in sim_tests.py
    for name in dir(sim_tests.InteractiveTest):
        if name.startswith("test_"):
            locals()[name] = None
    del name

    def setUp(self):
        super().setUp()
        self.boot = self.image(BOOT, "boot")

    def disk(self, name, project):
        """Makes a disk with the project, and returns the path of its image."""
        path, source = self.path(name + ".disk"), self.path(name + ".nfnet")
        with open(source, "w", encoding="ascii") as file:
            file.write(project)
        for command in (["mformat", "-C", "-i", path, "-T", "2048", "-h", "2", "-s", "32", "::"],
                        ["mmd", "-i", path, "::/nf"], ["mcopy", "-i", path, source, "::/nf/main.nfnet"]):
            subprocess.run(command, check=True)
        return path

    def spawn(self, disk, name, fault=None, **settings):
        """Starts a process and waits until its load, or itself, has ended; returns the process and the log."""
        log = self.path(name + ".log")
        with open(log, "wb") as out:
            process = subprocess.Popen(
                [PROGRAM], stdout=out, stderr=subprocess.STDOUT,
                env=self.environment(L1CONF=self.boot, NFCP=self.path(name), FAULT_DISK=disk, FAULT_ALLOC=fault,
                                     **settings))
        self.addCleanup(self.stop, process)
        return process, self.wait_log(process, log, 1)

    def wait_log(self, process, log, loads):
        limit = time.monotonic() + sim_tests.TIMEOUT
        while True:
            ended = process.poll() is not None
            with open(log, encoding="ascii") as file:
                text = file.read()
            if ended or len(re.findall(r": load: .*\n", text)) >= loads:
                return text
            self.assertLess(time.monotonic(), limit, text)
            time.sleep(0.005)

    def assert_alive(self, link, project):
        """The first stage answers, reads the disks, and its schedule runs."""
        link.open_session()
        self.assertEqual([entry[0] for entry in nfcp_check.list_dir(link, "/")], ["int", "ext"])
        self.assertEqual(nfcp_check.list_dir(link, "/ext/nf")[0][2], len(project))
        now = self.state(link)[0]
        monitors = nfcp_check.Monitors(link)
        monitors.open(0, 1, "base")
        monitors.set_channel(0, 0, "time.out")
        stream = monitors.start(0, 1)
        self.run_until(link, now + 20000)
        self.assertGreater(stream.samples, 0)
        monitors.stop(0)

    def fail_at(self, name, project, disk, number):
        """Lets an allocation fail; returns the line of the project where the load stopped, or None without a stop."""
        tag = f"{name}{number}"
        shutil.copy(disk, self.path(tag + ".disk"))
        process, log = self.spawn(self.path(tag + ".disk"), tag, number)
        # Of the firmware, such as an allocation by another task than the loader
        self.assertNotIn("[assert error]", log)
        if "loaded stage: boot\n" not in log:
            return 0
        self.assertIsNone(process.poll(), log)
        link = nfcp_check.Link(self.path(tag))
        try:
            self.assert_alive(link, project)
            with open(self.path(tag + ".log"), encoding="ascii") as file:
                self.assertNotIn(REFUSED, file.read())
            _, rsp = link.call(STATE, 1)
            if rsp[0] == LOAD_COMPLETE:
                return None
            self.assertEqual(rsp[0], LOAD_STOPPED_AT_LINE)
            stages, line = struct.unpack(">HI", rsp[1:7])
            path, _, reason = rsp[7:].partition(b"\0")
            self.assertRegex(reason.decode(), r"\AOut of memory: \d+ B, left \d+ B\Z")
            if path.decode() == PROJECT:
                # The log shows each line before it is executed: the last one is the line of the report
                last = re.findall(r"  main +:  ([^\n]*)\n", log)[-1]
                self.assertEqual(last, project.splitlines()[line - 1] if line else "inc " + PROJECT)
            else:
                self.assertEqual((path.decode(), line), ("/int/boot.nfnet", len(BOOT.splitlines())))
                line = 0
            # The stage of BOOT, and the stages of the project that end before the line
            ended = [text for text in project.splitlines()[:max(line - 1, 0)] if text.startswith("end ")]
            self.assertEqual(stages, 1 + len(ended))
            # The project can be replaced
            nfcp_put.put(nfcp_check, link, SMALL.encode(), PROJECT)
            return line
        finally:
            link.close()
            self.stop(process)

    def test_every_allocation(self):
        """Each allocation of the project fails once: the first stage runs on, and the right line is reported."""
        for name, project in PROJECTS.items():
            with self.subTest(project=name):
                disk = self.disk(name, project)
                lines, number = [], 1
                with concurrent.futures.ThreadPoolExecutor(8) as pool:
                    while None not in lines:
                        lines += pool.map(lambda n: self.fail_at(name, project, disk, n), range(number, number + 24))
                        number += 24
                lines = lines[:lines.index(None)]
                self.assertEqual(lines, sorted(lines))
                # Each line that defines something allocates; sch_decim only links two schedules
                expected = [i + 1 for i, line in enumerate(project.splitlines())
                            if not line.startswith(("end", "mod - sch_decim "))]
                self.assertEqual(sorted(set(lines) - {0}), expected)
                print(f"{name}: {len(lines)} allocations, {sum(line > 0 for line in lines)} in the project")

    def test_internal_disk(self):
        """The first allocation is the internal disk, before the first line: the load stops, and nothing starts."""
        _, log = self.spawn(self.disk("internal", SMALL), "internal", 1)
        self.assertRegex(log, r"\[config error\]: /int/boot\.nfnet:0: Out of memory: \d+ B, left \d+ B\n")
        self.assertNotIn(": loaded stage: ", log)
        self.assertNotIn("[assert error]", log)

    def test_after_load(self):
        """Each request after the load fails and leaves the memory as it is, also after a load that stopped."""
        for name, project, load in (("complete", LATE, "load: complete"),
                                    ("stopped", LATE + "begin bad 0.1\nmod - foo\nend bad\n", "load: degraded, stop")):
            with self.subTest(load=name):
                process, log = self.spawn(self.disk(name, project), name)
                self.assertIn(": loaded stage: late\n", log)
                self.assertIn(f": {load}", log)
                link = nfcp_check.Link(self.path(name))
                self.addCleanup(link.port.close)
                link.open_session()
                used = self.heap_used(link)
                # The schedule runs with the simulated time, so not before
                self.assertNotIn(REFUSED, log)
                self.run_until(link, 2500)
                self.assertEqual(self.heap_used(link), used)
                self.assert_alive(link, project)
                self.assertIsNone(process.poll())
                with open(self.path(name + ".log"), encoding="ascii") as file:
                    self.assertIn(REFUSED + "64 B\n", file.read())

    @staticmethod
    def heap_used(link):
        return struct.unpack(">I", link.call(STATE, STATE_GET_HEALTH)[1][8:12])[0]

    def test_module_types(self):
        """The projects have every module type but those of NOT_LOADED."""
        types = set()
        for name in os.listdir(MODULES):
            with open(os.path.join(MODULES, name), encoding="utf-8") as file:
                types.update(re.findall(r"^module (\S+)", file.read(), re.MULTILINE))
        used = {line.split()[2] for text in (BOOT, LATE, *PROJECTS.values()) for line in text.splitlines()
                if line.startswith("mod ")}
        self.assertEqual(types - used, NOT_LOADED - {"sch_sim"})

    def test_module_sources(self):
        """The loader allocates for the modules: only those with sizes from the configuration do it themselves."""
        found = set()
        for top in ("fundamentals", "common", "management"):
            for path, dirs, names in os.walk(os.path.join(sim_tests.ROOT, "src", top)):
                dirs[:] = [name for name in dirs if name not in ("sim", "test")]
                for name in names:
                    with open(os.path.join(path, name), encoding="utf-8") as file:
                        if name.endswith((".c", ".h")) and ALLOCATION.search(file.read()):
                            found.add(name)
        self.assertEqual(found, {"fault_report.c", "recorder.c", "nfcp_monitor.c"})

    def test_way_back(self):
        """A project larger than the memory, replaced over NFCP: it loads after the restart, in the same process."""
        project = "begin big 0.1\nmod a monitor 4 2000000\nend big\n"
        process, log = self.spawn(self.disk("big", project), "nfcp")
        self.assertRegex(log, r"\[config error\]: /ext/nf/main\.nfnet:2: Out of memory: 2000000 B, left \d+ B\n")
        self.assertIn(": WARNING: DEGRADED, stage big not started\n", log)
        link = nfcp_check.Link(self.path("nfcp"))
        self.addCleanup(link.port.close)
        self.assert_alive(link, project)
        nfcp_put.put(nfcp_check, link, SMALL.encode(), PROJECT)
        link.request(nfcp_check.MGMT, MGMT_RESET)
        log = self.wait_log(process, self.path("nfcp.log"), 2)
        self.assertIn(": loaded stage: small\n", log)
        self.assertIn(": load: complete\n", log)


if __name__ == "__main__":
    unittest.main()
