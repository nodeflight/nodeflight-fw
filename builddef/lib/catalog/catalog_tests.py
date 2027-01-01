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
Tests for catalog.py: the nodes of catalog.nfcat, the version of version.h, the
build ID of a program, and the files of the catalog directory. A shell script
that prints fixed notes stands in for readelf.

Run with:
    python3 -I builddef/lib/catalog/catalog_tests.py
"""

import contextlib
import io
import os
import sys
import tempfile
import unittest

_HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _HERE)
sys.path.insert(0, os.path.dirname(_HERE))
import catalog  # noqa: E402
from kdl import format_string, parse_kdl  # noqa: E402

BUILD_ID = "00873237713c1a90aabbccddeeff001122334455"
COMMIT = "27393be28749ea84d527971958a15952dc4fb90d-dirty"

COMMIT_TIME = "2026-12-31T22:32:28Z"

VERSION_H = """\
/* `begin <name> <major>.<minor>` */
#pragma once
#define VERSION_MAJOR 3
#define VERSION_MINOR 14
"""

NOTES = f"""\
Displaying notes found in: .note.gnu.build-id
  Owner                Data size \tDescription
  GNU                  0x00000014\tNT_GNU_BUILD_ID (unique build ID bitstring)
    Build ID: {BUILD_ID}
"""


class TestCatalogFile(unittest.TestCase):
    def test_text(self):
        text = catalog.generate_catalog("nucleo-f746zg", "stm32f746xg", (0, 1), COMMIT, COMMIT_TIME, BUILD_ID)
        lines = text.splitlines()
        self.assertTrue(lines[0].startswith("// Generated"))
        self.assertEqual(lines[1:], [
            "nodeflight-catalog version=1",
            "deployment nucleo-f746zg",
            "target stm32f746xg",
            'format "0.1"',
            f'firmware commit="{COMMIT}" date="{COMMIT_TIME}" build-id="{BUILD_ID}"',
        ])
        self.assertTrue(text.endswith("\n"))

    def test_parses(self):
        for name in ("native", "4-axis", "true", "inf", "a b", "-1", 'quo"te\\', ""):
            with self.subTest(name=name):
                text = catalog.generate_catalog(name, name, (0, 10), "unknown", "", BUILD_ID)
                nodes = parse_kdl("catalog.nfcat", text)
                self.assertEqual([(n.name, n.args, n.props) for n in nodes], [
                    ("nodeflight-catalog", [], {"version": 1}),
                    ("deployment", [name], {}),
                    ("target", [name], {}),
                    ("format", ["0.10"], {}),
                    ("firmware", [], {"commit": "unknown", "build-id": BUILD_ID}),
                ])

    def test_quotes_where_needed(self):
        self.assertEqual(format_string("nucleo-f746zg"), "nucleo-f746zg")
        self.assertEqual(format_string("4-axis"), '"4-axis"')
        self.assertEqual(format_string("null"), '"null"')


class TestVersion(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(catalog.parse_version("version.h", VERSION_H), (3, 14))

    def test_missing(self):
        for name in ("VERSION_MAJOR", "VERSION_MINOR"):
            with self.subTest(name=name):
                with self.assertRaises(catalog.CatalogError) as e:
                    catalog.parse_version("version.h", VERSION_H.replace(name, "OTHER"))
                self.assertEqual(str(e.exception), f"[build error]: Missing {name} in version.h")

    def test_not_a_number(self):
        with self.assertRaises(catalog.CatalogError):
            catalog.parse_version("version.h", VERSION_H.replace("14", "MINOR"))


class TestExport(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = tmp.name
        self.dir = os.path.join(self.tmp, "out", "catalog")
        self.version = self.write("version.h", VERSION_H)
        self.elf = self.write("app.elf", "")
        self.readelf = self.write_readelf(NOTES)
        self.groups = {
            "--root": [self.write("board.nfboard", "board"), self.write("units.nfunits", "units")],
            "--int": [self.write("boot.nfnet", "boot"), self.write("defaults.nfnet", "defaults")],
            "--modules": [self.write("a.nfmod", "a"), self.write("b.nfmod", "b")],
            "--hw": [self.write("uart.nfperiph", "uart"), self.write("chips.nfchip", "chips\r\n")],
        }

    def write(self, name, text):
        path = os.path.join(self.tmp, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(text)
        return path

    def write_readelf(self, notes, status=0):
        path = self.write("readelf", f"#!/bin/sh\ncat <<'EOF'\n{notes}EOF\nexit {status}\n")
        os.chmod(path, 0o755)
        return path

    def run_catalog(self):
        argv = ["--dir", self.dir, "--deployment", "board", "--target", "chip", "--commit", COMMIT,
                f"--commit-time={COMMIT_TIME}", "--version-header", self.version, "--readelf", self.readelf, "--elf", self.elf]
        for option, files in self.groups.items():
            argv += [option, *files]
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            status = catalog.main(argv)
        return status, err.getvalue()

    def files(self):
        return sorted(
            os.path.relpath(os.path.join(parent, name), self.dir)
            for parent, _, names in os.walk(self.dir) for name in names
        )

    def read(self, name):
        with open(os.path.join(self.dir, name), "rb") as f:
            return f.read()

    def test_layout(self):
        self.assertEqual(self.run_catalog(), (0, ""))
        self.assertEqual(self.files(), [
            "board.nfboard", "catalog.nfcat", "hw/chips.nfchip", "hw/uart.nfperiph", "int/boot.nfnet",
            "int/defaults.nfnet", "modules/a.nfmod", "modules/b.nfmod", "units.nfunits",
        ])
        self.assertEqual(self.read("hw/chips.nfchip"), b"chips\r\n")
        nodes = {n.name: n for n in parse_kdl("catalog.nfcat", self.read("catalog.nfcat").decode())}
        self.assertEqual(nodes["format"].args, ["3.14"])
        self.assertEqual(nodes["firmware"].props,
                         {"commit": COMMIT, "date": COMMIT_TIME, "build-id": BUILD_ID})

    def test_removes_strays(self):
        self.run_catalog()
        self.write("out/catalog/stray.txt", "")
        self.write("out/catalog/modules/old.nfmod", "")
        self.write("out/catalog/old/deep/file", "")
        os.symlink(self.tmp, os.path.join(self.dir, "link"))
        del self.groups["--int"][1]
        self.assertEqual(self.run_catalog(), (0, ""))
        self.assertEqual(self.files(), [
            "board.nfboard", "catalog.nfcat", "hw/chips.nfchip", "hw/uart.nfperiph", "int/boot.nfnet",
            "modules/a.nfmod", "modules/b.nfmod", "units.nfunits",
        ])
        self.assertEqual(sorted(os.listdir(self.dir)),
                         ["board.nfboard", "catalog.nfcat", "hw", "int", "modules", "units.nfunits"])
        self.assertTrue(os.path.exists(self.version))

    def test_unchanged_files_untouched(self):
        self.run_catalog()
        for name in self.files():
            os.utime(os.path.join(self.dir, name), (1, 1))
        self.write("a.nfmod", "changed")
        self.run_catalog()
        changed = [n for n in self.files() if os.stat(os.path.join(self.dir, n)).st_mtime != 1]
        self.assertEqual(changed, ["modules/a.nfmod"])

    def test_missing_build_id(self):
        for notes in ("", NOTES.replace(BUILD_ID, BUILD_ID[:16])):
            with self.subTest(notes=notes):
                self.write_readelf(notes)
                self.assertEqual(self.run_catalog(), (1, f"[build error]: Missing build ID in {self.elf}\n"))
                self.assertFalse(os.path.exists(self.dir))

    def test_readelf_failure(self):
        self.write_readelf(NOTES, status=1)
        status, err = self.run_catalog()
        self.assertEqual(status, 1)
        self.assertIn("[build error]: Cannot read notes of", err)
        self.readelf = os.path.join(self.tmp, "missing")
        status, err = self.run_catalog()
        self.assertEqual(status, 1)
        self.assertIn("[build error]: Cannot run", err)

    def test_duplicate_name(self):
        self.groups["--modules"].append(self.write("other/a.nfmod", ""))
        status, err = self.run_catalog()
        self.assertEqual(status, 1)
        self.assertIn("[build error]: Duplicate catalog file modules/a.nfmod", err)


if __name__ == "__main__":
    unittest.main()
