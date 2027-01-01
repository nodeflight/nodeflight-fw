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
Tests for board_check.py: the parsing of board.nfboard and boot.nfnet and the
comparison, on temporary deployments.

Run with:
    python3 -I tools/board_check_tests.py
"""

import contextlib
import io
import os
import sys
import tempfile
import textwrap
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import board_check as bc  # noqa: E402

BOARD = """\
nodeflight-board version=1
name "Test board"
vendor "Vendor"
target "stm32f722xe"
nfcp "ser_usb"
log "uart_st"
disk "int" kind="int"
disk "ext" kind="sdcard"
usb-msc "int"
usb-msc "ext"
chain "/ext/nf/main.nfnet"
"""

BOOT = """\
begin boot 0.1
per uart_st uart3 pin_d08 pin_none dma_1_4 dma_none
mod - stdout uart_st
# mod - nfcp commented_out
per ser_usb usb_vcp
mod - nfcp ser_usb @nfcp_lock
mod ext sdcard sdcard_spi sdcard_cs
mod - usb_msc int
mod - usb_msc ext
end boot
inc /ext/nf/main.nfnet
"""

PBB = '|{ cwd, ... }|\n{\n    target = "stm32f722xe";\n    files = [];\n}\n'


def write_deployment(board=BOARD, boot=BOOT, pbb=PBB, name="dep"):
    directory = tempfile.TemporaryDirectory()
    path = os.path.join(directory.name, name)
    os.mkdir(path)
    for file, text in ((bc.BOARD_FILE, board), (bc.BOOT_FILE, boot), (name + ".pbb", pbb)):
        if text is not None:
            with open(os.path.join(path, file), "w", encoding="utf-8") as f:
                f.write(text)
    return directory, path


class CheckTest(unittest.TestCase):
    def run_check(self, **kwargs):
        directory, path = write_deployment(**kwargs)
        with directory:
            return bc.check(path)

    def assert_error(self, expected, **kwargs):
        errors = self.run_check(**kwargs)
        self.assertTrue(any(expected in e for e in errors), errors)

    def test_matching_files_pass(self):
        self.assertEqual(self.run_check(), [])

    def test_trailing_slash_directory(self):
        directory, path = write_deployment()
        with directory:
            self.assertEqual(bc.check(path + "/"), [])

    def test_wrong_target(self):
        self.assert_error("Invalid target stm32f722xe, expected stm32f746xg",
                          pbb=PBB.replace("f722xe", "f746xg"))

    def test_nfcp_not_in_boot(self):
        self.assert_error("Unknown nfcp ser_usb", boot=BOOT.replace("mod - nfcp ser_usb @nfcp_lock\n", ""))

    def test_nfcp_not_in_board(self):
        self.assert_error("Missing nfcp ser_usb", board=BOARD.replace('nfcp "ser_usb"\n', ""))

    def test_commented_boot_line_ignored(self):
        self.assertEqual(self.run_check(boot=BOOT + "# mod - nfcp other\n"), [])

    def test_log_mismatch(self):
        self.assert_error("Unknown log uart_st", boot=BOOT.replace("mod - stdout uart_st\n", ""))
        self.assert_error("Missing log usb_log", boot=BOOT.replace("end boot", "mod - stdout usb_log\nend boot"))

    def test_sdcard_mismatch(self):
        self.assert_error("Missing disk ext", board=BOARD.replace('disk "ext" kind="sdcard"\n', ""))
        self.assert_error("Unknown disk ext", boot=BOOT.replace("mod ext sdcard sdcard_spi sdcard_cs\n", ""))

    def test_missing_int_disk(self):
        self.assert_error('Missing disk int kind="int"', board=BOARD.replace('disk "int" kind="int"\n', ""))

    def test_usb_msc_mismatch(self):
        self.assert_error("Missing usb-msc ext", board=BOARD.replace('usb-msc "ext"\n', ""))
        self.assert_error("Unknown usb-msc ext", boot=BOOT.replace("mod - usb_msc ext\n", ""))

    def test_usb_msc_unknown_disk(self):
        self.assert_error("Unknown disk card", board=BOARD + 'usb-msc "card"\n',
                          boot=BOOT.replace("end boot", "mod - usb_msc card\nend boot"))

    def test_chain_mismatch(self):
        self.assert_error("Missing chain /ext/nf/main.nfnet", board=BOARD.replace('chain "/ext/nf/main.nfnet"\n', ""))
        self.assert_error("Unknown chain /ext/nf/main.nfnet", boot=BOOT.replace("inc /ext/nf/main.nfnet\n", ""))
        self.assert_error("Missing chain /ext/nf/other.nfnet", boot=BOOT + "inc /ext/nf/other.nfnet\n")

    def test_inc_in_stage_is_not_chain(self):
        boot = BOOT.replace("end boot", "inc /x\nend boot")
        self.assertEqual(self.run_check(boot=boot), [])

    def test_missing_board_file(self):
        with self.assertRaises(bc.BoardError) as ctx:
            self.run_check(board=None)
        self.assertTrue(str(ctx.exception).startswith("[board error]: Cannot read "))

    def test_missing_pbb_target(self):
        with self.assertRaises(bc.BoardError) as ctx:
            self.run_check(pbb="{ files = []; }\n")
        self.assertIn("Missing target", str(ctx.exception))


class ParseBoardTest(unittest.TestCase):
    def parse(self, text):
        return bc.parse_board("board.nfboard", textwrap.dedent(text))

    def assert_error(self, expected, text):
        with self.assertRaises(bc.BoardError) as ctx:
            self.parse(text)
        self.assertEqual(str(ctx.exception).split(":")[0], "[board error]")
        self.assertIn(expected, str(ctx.exception))

    def test_fields(self):
        board = self.parse(BOARD)
        self.assertEqual((board.name, board.vendor, board.target), ("Test board", "Vendor", "stm32f722xe"))
        self.assertEqual(board.disks, {"int": "int", "ext": "sdcard"})
        self.assertEqual(board.usb_msc, ["int", "ext"])

    def test_wrong_first_node(self):
        self.assert_error("Expected first node nodeflight-board", "nodeflight-modules version=1\n")

    def test_wrong_version(self):
        self.assert_error("version=1", "nodeflight-board version=2\n")

    def test_missing_version(self):
        self.assert_error("version=1", "nodeflight-board\n")

    def test_invalid_kdl(self):
        self.assert_error("Invalid KDL", "nodeflight-board version=1\nname \"x\n")

    def test_unknown_node(self):
        self.assert_error("Unknown node connector", BOARD + 'connector "J1"\n')

    def test_unknown_disk_kind(self):
        self.assert_error("Invalid disk kind", BOARD + 'disk "x" kind="tape"\n')

    def test_missing_required(self):
        self.assert_error("Missing node vendor", BOARD.replace('vendor "Vendor"\n', ""))

    def test_duplicate_target(self):
        self.assert_error("Duplicate target", BOARD + 'target "x"\n')

    def test_two_chains(self):
        self.assert_error("Duplicate chain", BOARD + 'chain "/ext/b.nfnet"\n')


class MainTest(unittest.TestCase):
    def test_exit_codes_and_stamp(self):
        directory, path = write_deployment()
        with directory:
            stamp = os.path.join(directory.name, "out", "board.stamp")
            self.assertEqual(bc.main(["--stamp", stamp, path]), 0)
            self.assertTrue(os.path.exists(stamp))
            os.remove(stamp)
            with open(os.path.join(path, bc.BOARD_FILE), "w", encoding="utf-8") as f:
                f.write(BOARD.replace("f722xe", "f746xg"))
            with contextlib.redirect_stderr(io.StringIO()) as err:
                self.assertEqual(bc.main(["--stamp", stamp, path]), 1)
            self.assertTrue(err.getvalue().startswith("[board error]: Invalid target"))
            self.assertFalse(os.path.exists(stamp))

    def test_board_file_and_target_from_elsewhere(self):
        directory, path = write_deployment(board=None, pbb=None)
        with directory:
            board = os.path.join(directory.name, "shared.nfboard")
            with open(board, "w", encoding="utf-8") as f:
                f.write(BOARD)
            self.assertEqual(bc.main(["--board", board, "--target", "stm32f722xe", path]), 0)
            with contextlib.redirect_stderr(io.StringIO()) as err:
                self.assertEqual(bc.main(["--board", board, "--target", "stm32f746xg", path]), 1)
            self.assertTrue(err.getvalue().startswith("[board error]: Invalid target"))


if __name__ == "__main__":
    unittest.main()
