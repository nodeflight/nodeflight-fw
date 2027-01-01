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
Tests of board_suite.py and board_flash.py, with a program in place of openocd
that keeps the flash of each board in a file. The firmware of a board answers
with the commit at the start of its flash.

Run from the root of the repository with:
    python3 -I tools/board_suite_tests.py
"""

import contextlib
import fcntl
import io
import json
import os
import signal
import socket
import struct
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import board_flash  # noqa: E402
import board_suite  # noqa: E402
import nfcp_check  # noqa: E402
from testresult import read_board_result  # noqa: E402

IDENTIFY = board_suite.identify
COMMIT = "0123456789" * 4
FORMER = "a" * 40

# Files beside it, for the serial number <n> of a debugger: <n>.flash, <n>.id, <n>.uicr, and <n>.fail with the kind and
# number of the access that fails, such as `write 2`. <n>.log gets a line for each access
OPENOCD = """\
#!%s -I
import os, re, sys
text = "\\n".join(sys.argv[1:])
here = os.path.dirname(os.path.abspath(__file__))
def file(name, mode="rb"):
    return open(os.path.join(here, serial + name), mode)
serial = re.search(r"adapter serial (\\w+)", text)[1]
if not os.path.exists(os.path.join(here, serial + ".fail")):
    sys.exit("Error: open failed")
dumps = re.findall(r"dump_image \\{(.*?)\\} (\\w+) (\\w+)", text)
kind = "read" if dumps else "write"
with file(".log", "a+") as log:
    log.write(kind + "\\n")
    log.seek(0)
    number = log.read().split().count(kind)
with file(".fail", "r") as fail:
    fails = fail.read() == f"{kind} {number}"
with file(".flash") as f:
    flash = bytearray(f.read())
base = 0 if "nrf52.cfg" in text else 0x08000000
if kind == "read":
    for path, address, size in dumps:
        address, size = int(address, 16), int(size, 16)
        with file(".id") as i, file(".uicr") as u:
            other = {12: i, 8: i, 0x400: u}.get(size)
            data = other.read() if other else flash[address - base:address - base + size]
        with open(path, "wb") as out:
            out.write(b"x" + data[1:] if fails else data)
else:
    with open(re.search(r"set image \\{(.*?)\\}", text)[1]) as image:
        high = 0
        for line in image:
            record = bytes.fromhex(line[1:])
            if record[3] == 4:
                high = int.from_bytes(record[4:6], "big") << 16
            if record[3] == 0:
                at = high + int.from_bytes(record[1:3], "big") - base
                flash[at:at + record[0]] = record[4:-1]
                if fails:
                    break
    with file(".flash", "wb") as f:
        f.write(flash)
    if fails:
        sys.exit("[flash error]: Cannot write image")
""" % sys.executable

PASSES = "import unittest\nclass A(unittest.TestCase):\n    def test_a(self):\n        pass\nunittest.main()\n"
FAILS = PASSES.replace("pass\n", "self.fail()\n")
WAITS = "import os, time\nopen(os.environ['NODEFLIGHT_LOG_PORT'] + '.started', 'w').close()\ntime.sleep(60)\n"


class SuiteTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = directory.name
        self.bin = os.path.join(self.root, "bin")
        os.mkdir(self.bin)
        self.write("bin/openocd", OPENOCD)
        os.chmod(os.path.join(self.bin, "openocd"), 0o755)
        self.boards = []
        self.tests = []
        self.add_board("nucleo-f746zg", "66AA", "stm32f746xg", 0x100000, b"stm32 746 id")
        self.add_board("nrf52840-dk", "683", "nrf52840", 0x100000, b"nrf5 id.")
        self.program("one", PASSES, "nucleo-f746zg")
        self.program("two", PASSES, "nrf52840-dk")
        # The signals stay blocked after a run
        mask = signal.pthread_sigmask(signal.SIG_BLOCK, [])
        self.addCleanup(signal.pthread_sigmask, signal.SIG_SETMASK, mask)
        for patch in (mock.patch.object(board_suite, "ROOT", self.root),
                      mock.patch.object(board_suite, "identify", self.identify),
                      mock.patch.object(board_suite, "build", lambda targets: None),
                      mock.patch.object(board_suite.board_run, "work_tree_commit", lambda root: self.commit),
                      mock.patch.multiple(board_suite, SETTLE_TIME=0, ANSWER_TIME=0.2),
                      mock.patch.dict(os.environ, {"XDG_STATE_HOME": os.path.join(self.root, "state"),
                                                   "PATH": self.bin + os.pathsep + os.environ["PATH"]})):
            patch.start()
            self.addCleanup(patch.stop)
        self.commit = COMMIT

    def write(self, name, content):
        path = os.path.join(self.root, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as file:
            file.write(content if isinstance(content, bytes) else content.encode())
        return path

    def read(self, name):
        with open(os.path.join(self.root, name), "rb") as file:
            return file.read()

    def add_board(self, name, serial, target, size, chip_id):
        """Adds a board with its former firmware, and the image of the same name."""
        self.write(f"bin/{serial}.flash", FORMER.encode() + os.urandom(size - 40))
        self.write(f"bin/{serial}.id", chip_id)
        self.write(f"bin/{serial}.uicr", b"u" * 0x400)
        self.write(f"bin/{serial}.fail", "")
        self.write(f"bin/{serial}.log", "")
        self.boards.append({"name": name, "probe": serial, "nfcp": self.write(f"port/{serial}", ""),
                            "log": self.write(f"port/{serial}-log", "")})
        self.image(name, target)

    def image(self, name, target, content=COMMIT.encode() + b"image"):
        path = self.write(f"out/driver-tests/{name}/flash.hex", "")
        board_flash.write_hex(path, content, 0 if target == "nrf52840" else 0x08000000)

    def program(self, name, text, board, image=None, writes_card=False):
        self.write(f"tools/board/{name}.py", text)
        target = "nrf52840" if board == "nrf52840-dk" else "stm32f746xg"
        self.tests.append({"name": f"tools/board/{name}", "board": board, "image": image or board, "target": target,
                           "writes_card": writes_card})

    def identify(self, port):
        serial = os.path.basename(port)
        flash = self.read(f"bin/{serial}.flash")
        if not flash[:40].isalnum():
            raise OSError("No answer")
        return board_suite.Identity(self.read(f"bin/{serial}.id"), flash[:40].decode(), flash[40:45])

    def accesses(self, serial):
        return self.read(f"bin/{serial}.log").decode().split()

    def run_suite(self, *args, status=0):
        """Runs the command, and returns its output and that of its processes."""
        self.write(board_suite.LIST, json.dumps(self.tests))
        text = "".join(f"[{board['name']}]\n" + "".join(
            f"{key} = {json.dumps(value)}\n" for key, value in board.items() if key != "name") for board in self.boards)
        config = self.write("boards.toml", text)
        # The processes write to the descriptor, not to sys.stdout
        with tempfile.TemporaryFile("w+") as output:
            former = os.dup(1)
            os.dup2(output.fileno(), 1)
            try:
                with mock.patch.object(sys, "argv", ["board_suite.py", "--boards", config, *args]), \
                        contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
                    found = board_suite.main()
            finally:
                os.dup2(former, 1)
                os.close(former)
            output.seek(0, os.SEEK_END)
            output.seek(0)
            text = output.read()
        self.assertEqual(found, status, text)
        return text

    def note(self, serial):
        return os.path.join(self.root, "state", "nodeflight", "boards", serial, "not-restored")

    def test_passes(self):
        before = {serial: self.read(f"bin/{serial}.flash") for serial in ("66AA", "683")}
        text = self.run_suite()
        for name in ("nucleo-f746zg", "nrf52840-dk"):
            self.assertRegex(text, name + r" +1 +0 +0 +restored")
        for serial, flash in before.items():
            self.assertEqual(self.read(f"bin/{serial}.flash"), flash)
            self.assertEqual(self.accesses(serial), ["read", "read", "write", "write", "read"])
            self.assertFalse(os.path.exists(self.note(serial)))
        result = read_board_result(os.path.join(self.root, "board_results/nucleo-f746zg/tools/board/one"))
        self.assertEqual((result.status, result.commit, result.board), (0, COMMIT, "nucleo-f746zg"))
        self.assertEqual(os.stat(os.path.join(self.root, "state/nodeflight/boards")).st_mode & 0o777, 0o700)

    def test_failed_program(self):
        """The next ones run. The programs of an image run together, so that it is written once."""
        self.program("bad", FAILS, "nucleo-f746zg", "other")
        self.program("three", PASSES, "nucleo-f746zg")
        self.program("four", PASSES, "nucleo-f746zg", "other")
        self.image("other", "stm32f746xg")
        text = self.run_suite("--only", "nucleo-f746zg", status=1)
        self.assertRegex(text, r"nucleo-f746zg +3 +1 +0 +restored")
        self.assertIn("FAIL  tools/board/bad, output in board_results/nucleo-f746zg/tools/board/bad", text)
        self.assertEqual(self.accesses("66AA").count("write"), 3)
        self.assertEqual(self.accesses("683"), [])

    def test_failed_write(self):
        """Nothing more is written, neither then nor by the next run. The other board goes on."""
        for number in (1, 2):
            with self.subTest(write=number):
                self.setUp()
                before = self.read("bin/66AA.flash")
                self.write("bin/66AA.fail", f"write {number}")
                text = self.run_suite(status=1)
                self.assertRegex(text, r"nucleo-f746zg +\d +0 +\d +NOT RESTORED")
                self.assertRegex(text, r"nrf52840-dk +1 +0 +0 +restored")
                self.assertIn("[flash error]: Cannot write image", text)
                accesses = self.accesses("66AA")
                self.assertEqual((accesses[-1], accesses.count("write")), ("write", number))
                self.assertIn("needs --restore nucleo-f746zg", self.run_suite(status=1))
                self.assertEqual(self.accesses("66AA"), accesses)
                self.assertRegex(self.run_suite("--restore", "nucleo-f746zg"), r"nucleo-f746zg +0 +0 +0 +restored")
                self.assertEqual(self.read("bin/66AA.flash"), before)
                self.assertFalse(os.path.exists(self.note("66AA")))

    def test_failed_comparison(self):
        """A difference after the restore: nothing more is written."""
        self.write("bin/66AA.fail", "read 3")
        text = self.run_suite(status=1)
        self.assertIn("[flash error]: Other flash after restore", text)
        self.assertRegex(text, r"nucleo-f746zg +1 +0 +0 +NOT RESTORED")
        self.assertEqual(self.accesses("66AA")[-2:], ["write", "read"])

    def test_nothing_written(self):
        """Each of these ends before the first write."""
        def missing_probe():
            os.remove(os.path.join(self.root, "bin/66AA.fail"))

        def other_board():
            self.boards[0]["nfcp"] = self.boards[1]["nfcp"]
            self.boards.pop()

        def missing_port():
            os.remove(self.boards[0]["nfcp"])

        def no_answer():
            self.write("bin/66AA.flash", b"\xff" * 0x100000)

        for change, error in ((missing_probe, "[probe error]: Missing ST-LINK"),
                              (other_board, "[board error]: Debugger and NFCP port of different boards, chip IDs "
                                            f"{b'stm32 746 id'.hex()} and {b'nrf5 id.'.hex()}"),
                              (missing_port, "[board error]: Missing port"), (no_answer, "No answer"),
                              (lambda: self.write("bin/66AA.fail", "read 2"),
                               "[read error]: Two reads of flash differ")):
            with self.subTest(error=error):
                self.setUp()
                change()
                text = self.run_suite("--only", "nucleo-f746zg", status=1)
                self.assertIn(error, text)
                self.assertRegex(text, r"nucleo-f746zg +0 +0 +1 +unchanged")
                self.assertNotIn("write", self.accesses("66AA"))
                self.assertFalse(os.path.exists(self.note("66AA")))

    def serve(self, answers, crc_start=0xFFFF):
        """Puts a device in place of the first board, which takes and gives a CRC with this start. `answers` returns
        the payload of each response, {(class, operation): payload}, and is called for each connection."""
        path = os.path.join(self.root, "device.sock")
        server = socket.socket(socket.AF_UNIX)
        self.addCleanup(server.close)
        server.bind(path)
        server.listen()

        def crc16(data):
            return nfcp_check.binascii.crc_hqx(data, crc_start)

        def answer(connection):
            payloads = answers()
            received = bytearray()
            while data := connection.recv(4096):
                received += data
                while nfcp_check.FLAG in received:
                    body, _, received = received.partition(bytes([nfcp_check.FLAG]))
                    with mock.patch.object(nfcp_check, "crc16", crc16):
                        request = nfcp_check.unframe(bytes(body))
                        payload = payloads.get((request[0] >> 2, request[1])) if request else None
                        if payload is not None:
                            connection.sendall(nfcp_check.frame(bytes([request[0] | 3, *request[1:3]]) + payload))

        def accept():
            while True:
                with server.accept()[0] as connection, contextlib.suppress(OSError):
                    answer(connection)

        threading.Thread(target=accept, daemon=True).start()
        self.boards[0]["nfcp"] = path

    def test_passes_over_nfcp(self):
        """identify() itself, with a chip ID of each length."""
        for name, serial in (("nucleo-f746zg", "66AA"), ("nrf52840-dk", "683")):
            with self.subTest(board=name):
                self.setUp()
                self.boards.sort(key=lambda board: board["name"] != name)
                before = self.read(f"bin/{serial}.flash")

                def answers(serial=serial):
                    commit = bytes.fromhex(self.read(f"bin/{serial}.flash")[:40].decode())
                    block = bytes([0, board_suite.device.HAS_COMMIT, 20, 1, 0]) + b"b" * 20 + commit + bytes(64)
                    return {(nfcp_check.MGMT, 0): struct.pack(">BH", 1, 128) + block,
                            (nfcp_check.STATE, board_suite.GET_CHIP_ID): b"\0" + self.read(f"bin/{serial}.id")}

                self.serve(answers)
                with mock.patch.object(board_suite, "identify", IDENTIFY):
                    text = self.run_suite("--only", name)
                self.assertRegex(text, name + r" +1 +0 +0 +restored")
                self.assertEqual(self.read(f"bin/{serial}.flash"), before)

    def test_earlier_nfcp(self):
        """Firmware with a shorter identity, and with another CRC: a clear error, and no access by the debugger."""
        for crc_start, error in ((0xFFFF, "Invalid session information, 110 B"), (0, "No reply to 0/0")):
            with self.subTest(error=error):
                self.setUp()
                info = struct.pack(">BH", 1, 128) + bytes([1, 1, 20]) + b"\1" * 104
                self.serve(lambda info=info: {(nfcp_check.MGMT, 0): info}, crc_start)
                with mock.patch.object(board_suite, "identify", IDENTIFY), \
                        mock.patch.object(nfcp_check, "TIMEOUT", 0.2):
                    text = self.run_suite("--only", "nucleo-f746zg", status=1)
                self.assertIn("[board error]: No valid NFCP answer, update firmware of board first: " + error, text)
                self.assertRegex(text, r"nucleo-f746zg +0 +0 +1 +unchanged")
                self.assertEqual(self.accesses("66AA"), [])

    def test_board_in_use(self):
        os.makedirs(os.path.dirname(self.note("66AA")))
        with open(os.path.join(os.path.dirname(self.note("66AA")), "lock"), "w", encoding="ascii") as file:
            fcntl.flock(file, fcntl.LOCK_EX)
            self.assertIn("[board error]: Board in use", self.run_suite("--only", "nucleo-f746zg", status=1))
        self.assertEqual(self.accesses("66AA"), [])

    def test_no_answer_of_image(self):
        """The other programs do not run, and the board is restored."""
        self.program("three", PASSES, "nucleo-f746zg")
        self.image("nucleo-f746zg", "stm32f746xg", b"\xff" * 64)
        before = self.read("bin/66AA.flash")
        text = self.run_suite("--only", "nucleo-f746zg", status=1)
        self.assertRegex(text, r"nucleo-f746zg +0 +0 +2 +restored")
        self.assertIn("tools/board/one: No answer of test firmware", text)
        self.assertEqual(self.read("bin/66AA.flash"), before)

    def test_board_not_in_file(self):
        self.boards.pop()
        text = self.run_suite(status=1)
        self.assertRegex(text, r"nrf52840-dk +0 +0 +1 +unchanged")
        self.assertRegex(text, r"nucleo-f746zg +1 +0 +0 +restored")
        self.assertEqual(self.accesses("683"), [])

    def test_card(self):
        """A program that writes to the card runs only with the permission for the board."""
        self.program("card", PASSES, "nucleo-f746zg", writes_card=True)
        text = self.run_suite("--only", "nucleo-f746zg", status=1)
        self.assertIn("tools/board/card: No permission to write to card", text)
        self.assertRegex(text, r"nucleo-f746zg +1 +0 +1 +restored")
        self.boards[0]["write_card"] = True
        self.assertRegex(self.run_suite("--only", "nucleo-f746zg"), r"nucleo-f746zg +2 +0 +0 +restored")

    def test_interrupt(self):
        """Ends the program, leaves out the next ones, and restores each board. A second one changes nothing."""
        self.tests = []
        for name, board in (("wait_1", "nucleo-f746zg"), ("wait_2", "nrf52840-dk")):
            self.program(name, WAITS, board)
            self.program(name + "_next", PASSES, board)
        before = {serial: self.read(f"bin/{serial}.flash") for serial in ("66AA", "683")}
        started = [board["log"] + ".started" for board in self.boards]

        def interrupt():
            end = time.monotonic() + 60
            while time.monotonic() < end and not all(os.path.exists(path) for path in started):
                time.sleep(0.01)
            for _ in range(2):
                os.kill(os.getpid(), signal.SIGINT)
                time.sleep(0.05)

        # Blocked before the thread starts, so that the signal stays with the process
        signal.pthread_sigmask(signal.SIG_BLOCK, board_suite.testlimit.ENDS)
        thread = threading.Thread(target=interrupt)
        thread.start()
        text = self.run_suite(status=1)
        thread.join()
        signal.sigtimedwait(board_suite.testlimit.ENDS, 0)
        for serial, flash in before.items():
            self.assertEqual(self.read(f"bin/{serial}.flash"), flash, text)
            self.assertEqual(self.accesses(serial).count("write"), 2)
        self.assertEqual(text.count(": Interrupted\n"), 4, text)
        self.assertFalse(os.path.exists(os.path.join(self.root, "board_results/nucleo-f746zg/tools/board/wait_1")))

    def test_killed(self):
        """The next run refuses the board, and --restore brings the first saved flash back."""
        before = self.read("bin/66AA.flash")
        self.program("one", "import os, signal\nos.kill(os.getppid(), signal.SIGKILL)\n", "nucleo-f746zg")
        del self.tests[0]
        text = self.run_suite("--only", "nucleo-f746zg", status=1)
        self.assertRegex(text, r"nucleo-f746zg +0 +0 +0 +UNKNOWN")
        self.assertNotEqual(self.read("bin/66AA.flash"), before)
        self.assertIn("needs --restore", self.run_suite("--only", "nucleo-f746zg", status=1))
        self.run_suite("--restore", "nucleo-f746zg")
        self.assertEqual(self.read("bin/66AA.flash"), before)
        self.assertIn("Nothing to restore", self.run_suite("--restore", "nucleo-f746zg", status=1))

    def test_restore_of_other_chip(self):
        """The debugger has moved to another board since the failed run."""
        self.write("bin/66AA.fail", "write 1")
        self.run_suite("--only", "nucleo-f746zg", status=1)
        self.write("bin/66AA.id", b"other chip..")
        text = self.run_suite("--restore", "nucleo-f746zg", status=1)
        self.assertIn("[board error]: Saved flash of other chip", text)
        self.assertEqual(self.accesses("66AA").count("write"), 1)

    def test_three_saves_kept(self):
        directory = os.path.dirname(self.note("66AA"))
        for day in range(1, 5):
            os.makedirs(os.path.join(directory, f"2000-01-0{day}-000000"))
        self.run_suite("--only", "nucleo-f746zg")
        names = sorted(entry.name for entry in os.scandir(directory) if entry.is_dir())
        self.assertEqual(names[:2], ["2000-01-03-000000", "2000-01-04-000000"])
        self.assertEqual(len(names), 3)

    def test_uncommitted_changes(self):
        self.commit = COMMIT + "-dirty"
        self.assertIn("[commit error]: Uncommitted changes", self.run_suite(status=1))
        self.assertEqual(self.accesses("66AA"), [])

    def test_invalid_file(self):
        good = dict(self.boards[0])
        for change, error in (({"probe": ""}, "Missing probe"), ({"probe": "1; exit"}, "Invalid probe"),
                              ({"nfcp": ""}, "Missing nfcp"), ({"speed": "fast"}, "Invalid setting speed"),
                              ({"speed": True}, "Invalid setting speed"), ({"color": "red"}, "Invalid setting color"),
                              ({"probe": "0683"}, "Same probe for two boards"), ({"name": "x"}, "Unknown board x")):
            with self.subTest(error=error):
                self.boards[0] = {**good, **change}
                self.assertIn(error, self.run_suite(status=1))
        self.assertEqual(self.accesses("66AA"), [])


if __name__ == "__main__":
    unittest.main()
