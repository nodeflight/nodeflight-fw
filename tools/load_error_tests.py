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
Tests that each error in a configuration is reported with its file, its line and
its reason. Loads one configuration for each message of docs/load_errors.md that
a computer can cause, on the program of the target fault, or on that of the
driver tests, which has more peripherals.

Run from the root of the repository, after a build, with:
    python3 -I tools/load_error_tests.py
"""

import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile
import time
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import sim_tests  # noqa: E402

PROGRAM = os.path.join(sim_tests.ROOT, "out", "fault", "nodeflight")
DRIVER_TESTS = os.path.join(sim_tests.ROOT, "out", "driver-tests", "native", "nodeflight")
DOCUMENT = os.path.join(sim_tests.ROOT, "docs", "load_errors.md")

# The file of a case, which /int/boot.nfnet includes
PATH = "/int/case.nfnet"

# Before and after the lines of a case
BEGIN = """begin own 0.1
var k float 1
var n int 1
var on bool true
sch s 1
mod - sch_sim s 1000
mod x add_f s @k @k
"""
END = "end own\n"

# In the place of BEGIN, for the program of the driver tests, which has no simulation
DRIVER_BEGIN = """begin own 0.1
per log host_stdio
mod - stdout log
var k float 0
var permit bool false
sch s 1
per timer host_timer_1
mod - sch_timer timer s 10
mod permit arming_from_bool s @permit
per pwm host_pwm
per bus host_spi_open
"""
EARLIER = "begin earlier 0.1\nsch e 2\nmod - sch_sim e 1000\nmod ext host_disk\nmod rec recorder e ext 2 4096 1 -\nend earlier\n"

N64, N65 = "a" * 64, "a" * 65
DISK = "mod ext host_disk\n"
REC = DISK + "mod r recorder s ext 1 4096 1 -\n"

# (reason, lines). `>` marks the line of the error, and is not part of it. `.*` stands for a number that changes
IN_STAGE = [
    ("Out of memory: .* B, left .* B", ">mod m monitor 1 100000000\n"),
    ("Kernel objects >255", "mod - monitor 1 384\n" * 254 + ">mod - monitor 1 384\n"),
    ("Args 2, need 4", ">mod - sin_f\n"),
    ("Words >32", ">#" + " a" * 32 + "\n"),
    ("Line >509B", ">#" + "a" * 509 + "\n"),
    ("NUL byte", ">mod\0\n"),
    ("Unknown instr foo", ">foo\n"),
    ("Inc in stage", ">inc /int/boot.nfnet\n"),
    ("Begin in stage", ">begin b 0.1\n"),
    ("End b, open own", ">end b\n"),
    ("Bad int a", ">sch t a\n"),
    ("Bad float a", ">var f float a\n"),
    ("Bad bool a", ">var b bool a\n"),
    ("Unknown peripheral p", ">per a p\n"),
    ("Bad resource p", ">per a host_pins p pin_none\n"),
    ("Unknown per a", ">mod - stdout a\n"),
    ("Bad type host_pins", "per a host_pins pin_none pin_none\n>mod - stdout a\n"),
    ("Peripheral busy host_stdio", "per a host_stdio\nmod - stdout a\n>mod - stdout a\n"),
    ("Cannot init host_unusable", "per a host_unusable pin_none pin_none\n>mod - gpio_in a s none false\n"),
    ("Prio 8, 0<=x<8", ">sch t 8\n"),
    ("Dup sch s", ">sch s 2\n"),
    ("Unknown sch t", ">mod - sin_f t @k\n"),
    ("Sch s has source", ">mod - sch_sim s 1000\n"),
    ("Every 0, min 1", ">mod - print_f s @k 0\n"),
    ("Bad var name", f">var {N65} int 1\n"),
    ("Dup var k", ">var k int 1\n"),
    ("Range 3", ">var v int 3 1 2\n"),
    ("Unknown disk a", ">mod r recorder s a 1 4096 1 -\n"),
    ("Unknown type foo", ">mod - foo\n"),
    ("Unknown type foo", ">var v foo 1\n"),
    ("Bad cutoff, need > 0", ">mod - lowpass_f s @k 0\n"),
    ("Bad cutoff, need > 0", ">mod - der_f s @k 0\n"),
    ("Channels 30, 1<=x<=29", ">mod m monitor 30 4096\n"),
    ("Bad max_age, 0.001<=x<=60", "mod h heartbeat_source s\n>mod - heartbeat_monitor s h.out 0\n"),
    ("Bad wrap range", ">mod - int_wrap_f s @k 1 1\n"),
    ("Empty input range", ">mod - map_f s @k 1 1 0 1\n"),
    ("Hysteresis <0", ">mod - threshold_f s @k 0 -1\n"),
    ("Pull a, need none, up, down", "per a host_pins pin_none pin_none\n>mod - gpio_in a s a false\n"),
    ("Frequency 0, need >=1", "per a host_stdio\nsch t 2\n>mod - crsf a t 0\n"),
    ("Buffer 1, min 384", ">mod m monitor 1 1\n"),
    ("No recorder name", ">mod - recorder s int 1 4096 1 -\n"),
    ("Read-only disk int", ">mod - fault_report int\n"),
    ("Channels 0, 1<=x<=255", DISK + ">mod r recorder s ext 0 4096 1 -\n"),
    ("Decimation 0, min 1", "sch t 2\n>mod - sch_decim s t 0\n"),
    ("Sch t follows itself", "sch t 2\n>mod - sch_decim t t 2\n"),
    ("Decimation 0, min 1", DISK + ">mod r recorder s ext 1 4096 0 -\n"),
    ("Dup recorder r", REC + ">mod r recorder s ext 1 4096 1 -\n"),
    ("Sch name >64B", DISK + f"sch {N65} 2\n>mod r recorder {N65} ext 1 4096 1 -\n"),
    ("Dup channel x.out", DISK + "mod r recorder s ext 2 4096 1 -\nmod - rec_f r x.out\n>mod - rec_f r x.out\n"),
    ("Channels >1", REC + "mod - rec_f r x.out\n>mod - rec_f r a.out\n"),
    ("Channel name >64B", REC + f">mod - rec_f r {N65}.out\n"),
    ("Dup disk INT", ">mod INT host_disk\n"),
    ("Dup fault_report", DISK + "mod - fault_report ext\n>mod - fault_report ext\n"),
    ("Resource busy pin_a00", """per a host_pins pin_a00 pin_none
per b host_unusable pin_a00 pin_none
mod - gpio_in a s none false
>mod - gpio_in b s none false
"""),
    ("Unknown recorder r", ">mod - rec_f r x.out\n"),
    ("Freq 0, 1<=x<=1000000", "sch t 2\n>mod - sch_sim t 0\n"),
    ("Pause 2 1, 0<=x<y", ">mod - sch_sim_pause s 2 1\n"),
    ("Pause 2 4 overlaps", "mod - sch_sim_pause s 1 3\n>mod - sch_sim_pause s 2 4\n"),
    ("No sch_sim t", "sch t 2\nmod - sch_decim s t 2\n>mod - sch_sim_pause t 1 2\n"),
    ("Bad channel name", f">mod i sim_in_f s {N65}\n"),
    ("Dup input a", "mod i sim_in_f s a\n>mod j sim_in_f s a\n"),
    ("Dup record a", "mod - sim_out_f s a x.out\n>mod - sim_out_f s a x.out\n"),
    # Names and links of a mod line
    ("Bad name a", ">mod - sin_f s a\n"),
    ("Dup source x", ">mod x sin_f s @k\n"),
    ("Unknown @a", ">mod - sin_f s @a\n"),
    ("Bad type @n", ">mod - sin_f s @n\n"),
    # At the end of the stage
    ("Unknown a.out", ">mod - sin_f s a.out\nmod - sin_f s x.out\n"),
    ("Bad type b.out", "mod b not_b s @on\n>mod - sin_f s b.out\nmod - sin_f s x.out\n"),
    ("No period t", ">sch t 2\nmod - sin_f t x.out\n"),
    ("Cutoff too high, sch s", "mod - lowpass_f s @k 1\n>mod - lowpass_f s @k 6000\nmod - lowpass_f s @k 2\n"),
]

# (reason, lines), on the program of the driver tests
ON_DRIVER_TESTS = [
    ("Rate 5, need 300 or 600", ">mod - dshot pwm s @k permit.out 5\n"),
    ("Pole pairs 0, need 1 or more", ">mod d dshot_bidir pwm s @k permit.out 300 0\n"),
    ("PWM: need pin, DMA, same rate", ">mod - dshot pwm s @k permit.out 300\n"),
    ("PWM: need capture, pin, DMA, same rate", ">mod d dshot_bidir pwm s @k permit.out 300 7\n"),
]

# (reason, whole file)
WHOLE = [
    ("Not in stage", ">var k float 1\n"),
    ("Bad version a", ">begin b a\n"),
    ("Version 9.0, need 0.1", ">begin b 9.0\n"),
    ("Bad stage name", f">begin {'b' * 32} 0.1\n"),
    ("Dup stage b", "begin b 0.1\nend b\n>begin b 0.1\n"),
    ("No end b", "#\n>begin b 0.1\nvar k float 1\n"),
    ("Inc queue full", "inc /int/boot.nfnet\n" * 15 + ">inc /int/boot.nfnet\n"),
    ("Sch e of other stage", EARLIER + "begin own 0.1\nvar k float 1\n>mod - sin_f e @k\nend own\n"),
    ("Recorder rec started", EARLIER + "begin own 0.1\nvar k float 1\n>mod - rec_f rec a.out\nend own\n"),
]


def split(text):
    """Returns the text without the mark, and the number of the marked line."""
    lines = text.split("\n")
    marked = [number for number, line in enumerate(lines, 1) if line.startswith(">")]
    return "\n".join(line.removeprefix(">") for line in lines), marked


# (reason, path of the socket), for a port host_socket
SOCKET = [
    ("Socket path >107B", "a" * 108),
    ("Socket path in use", "/dev/null"),
    ("Socket error 2", "/nonexistent/socket"),
]

# Messages of docs/load_errors.md that no configuration causes on a computer
CHIP = "Needs a peripheral of a chip"
USB = "Needs the USB device of a chip"
NOT_LOADED = {
    "Watchdog reset": "Comes before the load, in src/core/test/main_test.c",
    "Monitors >255": "The locks run out first",
    "Vars >65535": "The memory runs out first",
    "Fault handlers >16": "Needs 17 outputs",
    "Disks >4": "Needs 4 cards",
    "Cannot configure serial port": CHIP,
    "EXTI line <n> busy": CHIP,
    "Edge inputs >8": CHIP,
    "Need both dma or none": CHIP,
    "Baud rate too low": CHIP,
    "No rate <f> on <timer>": CHIP,
    "Other rate on <timer>": CHIP,
    "Other mode on tim<n>": CHIP,
    "No bursts": CHIP,
    "LUNs >2": USB,
    "USB funcs >4": USB,
    "USB itfs >n": USB,
    "USB IN eps >n": USB,
    "USB OUT eps >n": USB,
    "USB desc >256": USB,
    "USB pins busy": USB,
}


class LoadErrorTest(sim_tests.SimTest):
    def load(self, program, text, **settings):
        """Loads a configuration and returns the log up to the status of the load."""
        with tempfile.TemporaryDirectory(dir=self.dir) as directory:
            boot, case, image, log = (os.path.join(directory, name) for name in ("boot.nfnet", "case.nfnet", "image", "log"))
            with open(boot, "w", encoding="ascii") as file:
                file.write(f"inc {PATH}\n")
            with open(case, "w", encoding="ascii") as file:
                file.write(text)
            subprocess.run([sim_tests.MAKE_IMAGE, "image", "readelf", image, program, boot, case], check=True)
            with open(log, "wb") as out:
                process = subprocess.Popen([program], stdout=out, stderr=subprocess.STDOUT,
                                           env=self.environment(L1CONF=image, **settings))
            try:
                limit = time.monotonic() + sim_tests.TIMEOUT
                while True:
                    ended = process.poll() is not None
                    with open(log, encoding="ascii") as file:
                        output = file.read()
                    if ended or re.search(r": load: .*\n", output):
                        return output
                    self.assertLess(time.monotonic(), limit, output)
                    time.sleep(0.005)
            finally:
                process.kill()
                process.wait()

    def check(self, program, cases, **settings):
        """Loads each (reason, text), and compares the place and the reason in the status and in the log."""
        def load(case):
            return self.load(program, split(case[1])[0], **settings)

        with concurrent.futures.ThreadPoolExecutor() as pool:
            for (reason, text), output in zip(cases, pool.map(load, cases)):
                line, = split(text)[1]
                place = re.escape(f"{PATH}:{line}: ") + re.escape(reason).replace(r"\.\*", ".*") + "\n"
                with self.subTest(reason=reason, line=line):
                    self.assertRegex(output, r"\[config error\]: " + place)
                    self.assertRegex(output, r": load: (degraded, )?stop " + place)

    # @verifies nffwplt-load-6@1
    def test_lines(self):
        disk = self.path("disk")
        with open(disk, "wb") as file:
            file.truncate(1 << 20)
        self.check(PROGRAM, [(reason, BEGIN + lines + END) for reason, lines in IN_STAGE] + WHOLE, FAULT_DISK=disk)

    # @verifies nffwplt-load-6@1
    def test_driver_tests(self):
        self.check(DRIVER_TESTS, [(reason, DRIVER_BEGIN + lines + END) for reason, lines in ON_DRIVER_TESTS])

    # @verifies nffwplt-load-6@1
    def test_socket(self):
        text = "begin own 0.1\nper a host_socket\nvar lock bool false\n>mod - nfcp a @lock\nend own\n"
        for reason, path in SOCKET:
            self.check(PROGRAM, [(reason, text)], NFCP=path)

    # @verifies nffwplt-load-6@1
    def test_missing_file(self):
        output = self.load(PROGRAM, "inc /int/none.nfnet\n")
        self.assertIn(": load: stop /int/none.nfnet:0: Cannot open, error 1\n", output)

    # @verifies nffwplt-load-6@1
    def test_unreadable_file(self):
        """The disk ends before the content of the file."""
        disk, source = self.path("disk"), self.path("main.nfnet")
        with open(source, "w", encoding="ascii") as file:
            file.write("# content\n")
        for command in (["mformat", "-C", "-i", disk, "-T", "2048", "-h", "2", "-s", "32", "::"],
                        ["mcopy", "-i", disk, source, "::/main.nfnet"]):
            subprocess.run(command, check=True)
        with open(disk, "r+b") as file:
            file.truncate(file.read().index(b"# content"))
        output = self.load(PROGRAM, "begin own 0.1\nmod ext host_disk\nend own\ninc /ext/main.nfnet\n", FAULT_DISK=disk)
        self.assertIn("stop /ext/main.nfnet:1: Cannot read\n", output)

    def test_document(self):
        """Each message of the document has a configuration above, or a reason why it has none."""
        with open(DOCUMENT, encoding="utf-8") as file:
            section = file.read().split("## Messages\n")[1].split("\n## ")[0]
        documented = {cell for cell in re.findall(r"^\| `([^`]+)` +\|", section, re.MULTILINE)}
        caused = [reason for reason, _ in IN_STAGE + ON_DRIVER_TESTS + WHOLE + SOCKET] + ["Cannot open, error 1", "Cannot read"]
        missing = {message for message in documented
                   if not any(re.fullmatch(re.sub(r"<[^>]+>", ".+", re.escape(message)), reason) for reason in caused)}
        self.assertEqual(missing, set(NOT_LOADED))


if __name__ == "__main__":
    unittest.main()
