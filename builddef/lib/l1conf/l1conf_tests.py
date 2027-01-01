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

"""Tests for l1conf.sh: the build ID in the image of the internal disk.

A shell script stands in for readelf. mtools reads the images.

    python3 -I builddef/lib/l1conf/l1conf_tests.py
"""

import os
import subprocess
import tempfile
import unittest

SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "l1conf.sh")

BUILD_ID = "00873237713c1a90aabbccddeeff001122334455"
OTHER_ID = "ffeeddccbbaa99887766554433221100aabbccdd"

# The output of readelf -sW, 64 KiB, and of readelf -n
SYMBOLS = """
   Num:    Value          Size Type    Bind   Vis      Ndx Name
     1: 08060000     0 NOTYPE  GLOBAL DEFAULT  ABS __l1conf_start
     2: 08070000     0 NOTYPE  GLOBAL DEFAULT  ABS __l1conf_end
"""
NOTES = """
Displaying notes found in: .note.gnu.build-id
  Owner                Data size \tDescription
  GNU                  0x00000014\tNT_GNU_BUILD_ID (unique build ID bitstring)
    Build ID: {}
"""


class TestBuildId(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = tmp.name
        self.image = os.path.join(self.tmp, "l1conf.img")
        self.boot = self.write("boot.nfnet", "boot\n")
        self.write("modules/a.nfmod", "a\n")
        self.modules = os.path.join(self.tmp, "modules")
        self.write_readelf(NOTES.format(BUILD_ID))

    def write(self, name, text):
        path = os.path.join(self.tmp, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        return path

    def write_readelf(self, notes):
        """Writes the readelf that gives these notes, in English only if the locale is C."""
        self.write("symbols", SYMBOLS)
        self.write("notes", notes)
        self.readelf = self.write("readelf", f"""#!/bin/sh
case "$1" in
    -sW) cat "{self.tmp}/symbols" ;;
    -n) [ "$LC_ALL" = C ] && cat "{self.tmp}/notes" ;;
esac
""")
        os.chmod(self.readelf, 0o755)

    def make(self, *files):
        """Makes the image and returns the exit status and the standard error."""
        result = subprocess.run([SCRIPT, "image", self.readelf, self.image, "app.elf", *files],
                                capture_output=True, text=True)
        return result.returncode, result.stderr

    def names(self, directory):
        out = subprocess.run(["mdir", "-b", "-i", self.image, directory], capture_output=True, text=True, check=True)
        return sorted(line.rsplit("/", 1)[-1] for line in out.stdout.split() if not line.endswith("/"))

    def read(self, path):
        return subprocess.run(["mtype", "-i", self.image, path], capture_output=True, check=True).stdout

    def read_image(self):
        with open(self.image, "rb") as f:
            return f.read()

    def test_file(self):
        self.assertEqual(self.make(self.boot, self.modules), (0, ""))
        self.assertEqual(self.names("::/modules"), ["a.nfmod", "build.id"])
        self.assertEqual(self.read("::/modules/build.id"), BUILD_ID.encode() + b"\n")
        # The source stays as it was
        self.assertEqual(os.listdir(self.modules), ["a.nfmod"])

    def test_follows_program(self):
        self.make(self.boot, self.modules)
        first = self.read_image()
        self.make(self.boot, self.modules)
        self.assertEqual(self.read_image(), first)
        self.write_readelf(NOTES.format(OTHER_ID))
        self.make(self.boot, self.modules)
        self.assertEqual(self.read("::/modules/build.id"), OTHER_ID.encode() + b"\n")

    def test_order_of_files(self):
        """The image does not depend on the order in which the file system of the host returns the files."""
        names = ["b.nfmod", "a.nfmod", "sub/z.nfmod", "sub/c.nfmod", "Z.nfmod"]
        images = []
        for directory, order in (("first", names), ("second", names[::-1])):
            for name in order:
                self.write(f"{directory}/modules/{name}", name)
            self.assertEqual(self.make(self.boot, os.path.join(self.tmp, directory, "modules")), (0, ""))
            images.append(self.read_image())
        self.assertEqual(images[0], images[1])
        listing = subprocess.run(["mdir", "-b", "-i", self.image, "::/modules", "::/modules/sub"],
                                 capture_output=True, text=True, check=True).stdout.split()
        self.assertEqual(listing, [
            "::/modules/Z.nfmod", "::/modules/a.nfmod", "::/modules/b.nfmod", "::/modules/build.id",
            "::/modules/sub/", "::/modules/sub/c.nfmod", "::/modules/sub/z.nfmod",
        ])
        self.assertEqual(self.read("::/modules/sub/z.nfmod"), b"sub/z.nfmod")

    def test_without_modules(self):
        self.write_readelf("")
        self.assertEqual(self.make(self.boot), (0, ""))
        self.assertEqual(self.names("::/"), ["boot.nfnet"])

    def test_missing_build_id(self):
        for notes in ("", NOTES.format(BUILD_ID[:16])):
            with self.subTest(notes=notes):
                self.write_readelf(notes)
                self.assertEqual(self.make(self.boot, self.modules),
                                 (1, "[build error]: Missing build ID in app.elf\n"))
                self.assertFalse(os.path.exists(self.image))


if __name__ == "__main__":
    unittest.main()
