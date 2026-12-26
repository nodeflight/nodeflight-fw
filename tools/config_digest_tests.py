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
Tests for config_digest.py: the reading of a netlist as the FatFs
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
            path = os.path.join(directory, "boot.nfnet")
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
                with open(os.path.join(directory, "boot.nfnet"), "wb") as file:
                    file.write(data)
                return cd.canonical_stream(directory)

        self.assertEqual(stream(b"mod a\0 b\n"), stream(b"mod a b\n"))


class ExtTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dep = os.path.join(self.tmp.name, "dep")
        self.ext = os.path.join(self.tmp.name, "ext")
        os.makedirs(os.path.join(self.dep))
        os.makedirs(os.path.join(self.ext, "nf"))

    def write(self, path, text):
        with open(path, "w") as file:
            file.write(text)

    def test_ext_file_resolves(self):
        self.write(os.path.join(self.dep, "boot.nfnet"), "a\ninc /ext/nf/main.nfnet\n")
        self.write(os.path.join(self.ext, "nf", "main.nfnet"), "# c\nb\n")
        result = cd.load(self.dep, self.ext)
        self.assertEqual(result.stream, b"a\ninc /ext/nf/main.nfnet\nb\n")
        self.assertEqual(result.outcome, cd.Complete())

    def test_ext_file_missing_in_directory(self):
        self.write(os.path.join(self.dep, "boot.nfnet"), "a\ninc /ext/nf/main.nfnet\nb\n")
        result = cd.load(self.dep, self.ext)
        self.assertEqual(result.stream, b"a\ninc /ext/nf/main.nfnet\nb\n")
        self.assertEqual(result.outcome, cd.StoppedAt("/ext/nf/main.nfnet"))

    def test_ext_without_directory_stops_load_and_later_files(self):
        self.write(os.path.join(self.dep, "boot.nfnet"), "inc /ext/x.nfnet\ninc /int/y.nfnet\n")
        self.write(os.path.join(self.dep, "y.nfnet"), "y\n")
        result = cd.load(self.dep)
        self.assertEqual(result.stream, b"inc /ext/x.nfnet\ninc /int/y.nfnet\n")
        self.assertEqual(result.outcome, cd.StoppedAt("/ext/x.nfnet"))
        self.assertEqual(cd.describe(result.outcome), "load: stopped outside a stage at /ext/x.nfnet, line 0")

    def test_int_file_missing_is_error(self):
        self.write(os.path.join(self.dep, "boot.nfnet"), "inc /int/none.nfnet\n")
        with self.assertRaises(cd.DigestError):
            cd.load(self.dep, self.ext)

    def test_cli_prints_digest_and_outcome(self):
        self.write(os.path.join(self.dep, "boot.nfnet"), "inc /ext/x.nfnet\n")
        self.assertEqual(cd.main(["cd", "--outcome", self.dep]), 0)


if __name__ == "__main__":
    unittest.main()
