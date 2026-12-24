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
Tests for config_digest.py: the reading of a configuration file as the FatFs
`f_gets()` of the firmware gives it, on temporary deployments.

Run with:
    python3 -I tools/config_digest_tests.py
"""

import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import config_digest as cd  # noqa: E402


class ReadLinesTest(unittest.TestCase):
    def read(self, data):
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "boot.nfll")
            with open(path, "wb") as file:
                file.write(data)
            return list(cd.read_lines(path))

    def test_nul_dropped(self):
        self.assertEqual(self.read(b"mod\0 a\0\nb\n"), ["mod a\n", "b\n"])

    def test_nul_only_line_is_empty(self):
        self.assertEqual(self.read(b"\0\0\n"), ["\n"])

    def test_nul_not_counted_in_line_length(self):
        line = b"a" * cd.LINE_MAX
        self.assertEqual(self.read(line[:10] + b"\0" * 20 + line[10:] + b"\n"), [line.decode() + "\n"])

    def test_line_too_long(self):
        with self.assertRaises(cd.DigestError):
            self.read(b"a" * (cd.LINE_MAX + 1) + b"\n")

    def test_non_ascii_rejected(self):
        with self.assertRaises(cd.DigestError):
            self.read(b"a\xc3\xa5\n")

    def test_digest_equal_with_and_without_nul(self):
        def stream(data):
            with tempfile.TemporaryDirectory() as directory:
                with open(os.path.join(directory, "boot.nfll"), "wb") as file:
                    file.write(data)
                return cd.canonical_stream(directory)

        self.assertEqual(stream(b"mod a\0 b\n"), stream(b"mod a b\n"))


if __name__ == "__main__":
    unittest.main()
