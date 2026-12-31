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
Tests for moddoc.py: the units table, the module chapters and the list of
modules, the markers, and the documentation set.

Run with:
    python3 builddef/lib/moddesc/moddoc_tests.py
"""

import argparse
import os
import tempfile
import textwrap
import unittest

import moddesc
import moddoc

UNITS = moddesc.parse_units("units.nfunits", textwrap.dedent("""\
    nodeflight-units version=1
    unit time symbol="s" {
        doc "Time, in seconds."
    }
    unit angle symbol="rad" {
        doc "Plane angle | in radians."
    }
    """))

# A module of every kind of argument, and outputs with and without a range
EVERY_KIND = """\
nodeflight-modules version=1

module every_f {
    doc "Takes every kind of argument. Shows `a.b` as code."
    arg bus kind=peripheral type=spi {
        doc "Bus."
    }
    arg cs kind=peripheral type=gpio optional=#true {
        doc "Chip select | or none."
    }
    arg trigger kind=scheduler dir=out rate=8000 {
        doc "Triggered."
    }
    arg schedule kind=scheduler dir=in optional=#true {
        doc "Runs it."
    }
    arg in kind=link type=float quantity="x" min=-1.0 max=1.0 downsample=#true {
        doc "Input."
    }
    arg rate kind=const type=int quantity="1/time" min=1 default=100 {
        doc "Rate."
    }
    arg gain kind=const type=float quantity="x*angle/time" max=2.5 {
        doc "Gain."
    }
    arg on kind=const type=bool default=#true {
        doc "On."
    }
    arg label kind=string {
        doc "Label."
    }
    output out type=float quantity="x*time" min=0.0 {
        doc "Output."
    }
    output flag type=bool {
        doc "Flag."
    }
}

module bare_f {
    doc "Has nothing."
}
"""

ROOT = "/repo"


def describe(path: str, text: str) -> list:
    return moddesc.parse_description(path, text, UNITS)


def modules() -> list:
    return describe("/repo/src/fundamentals/math/every.nfmod", EVERY_KIND)


def section(name: str) -> str:
    """Returns the generated chapter of the module name of EVERY_KIND."""
    (module,) = [m for m in modules() if m.name == name]
    return "\n".join(moddoc.module_chapter(module, UNITS, "../ref.md"))


class Units(unittest.TestCase):
    def test_table(self):
        self.assertEqual(moddoc.units_section(UNITS), [
            "| Quantity | Unit | Description |",
            "| --- | --- | --- |",
            '| <a id="unit-time"></a>`time` | s | Time, in seconds. |',
            '| <a id="unit-angle"></a>`angle` | rad | Plane angle \\| in radians. |',
        ])

    def test_expression(self):
        self.assertEqual(moddoc.unit_expression("x*time", UNITS), "x\\*[time](#unit-time)")
        self.assertEqual(moddoc.unit_expression("1/time", UNITS), "1/[time](#unit-time)")
        self.assertEqual(moddoc.unit_expression("angle/time", UNITS), "[angle](#unit-angle)/[time](#unit-time)")
        self.assertEqual(moddoc.unit_expression("1", UNITS), "1")
        self.assertEqual(moddoc.unit_expression("time", UNITS, "../ref.md"), "[time](../ref.md#unit-time)")


class Modules(unittest.TestCase):
    def test_header(self):
        text = section("every_f")
        self.assertIn('### <a id="module-every_f"></a>`every_f`\n\n'
                      "Takes every kind of argument. Shows `a.b` as code.\n\n"
                      "```\nmod <name> every_f <bus> [<cs>] <trigger> [<schedule>] <in> <rate> <gain> <on> <label>\n"
                      "```\n\n", text)

    def test_arguments(self):
        text = section("every_f")
        self.assertIn("| Argument | Takes | Unit | Range | Default | Description |\n", text)
        time, angle = "[time](../ref.md#unit-time)", "[angle](../ref.md#unit-angle)"
        rows = [
            "| `bus` | Peripheral `spi` |  |  |  | Bus. |",
            "| `cs` | Peripheral `gpio`, optional |  |  |  | Chip select \\| or none. |",
            "| `trigger` | Schedule, driven at 8000 Hz |  |  |  | Triggered. |",
            "| `schedule` | Schedule, optional |  |  |  | Runs it. |",
            "| `in` | Link `float`, sampled | x | -1.0..1.0 |  | Input. |",
            f"| `rate` | Constant `int` | 1/{time} | ≥ 1 | 100 | Rate. |",
            f"| `gain` | Constant `float` | x\\*{angle}/{time} | ≤ 2.5 |  | Gain. |",
            "| `on` | Constant `bool` |  |  | true | On. |",
            "| `label` | Word |  |  |  | Label. |",
        ]
        for row in rows:
            self.assertIn(row + "\n", text)

    def test_outputs(self):
        text = section("every_f")
        self.assertIn("| Output | Type | Unit | Range | Description |\n| --- | --- | --- | --- | --- |\n"
                      "| `out` | `float` | x\\*[time](../ref.md#unit-time) | ≥ 0.0 | Output. |\n"
                      "| `flag` | `bool` |  |  | Flag. |", text)

    def test_used_columns(self):
        self.assertEqual(moddoc.used_columns(["A", "B", "C"], [["1", "", ""], ["2", "", "x"]]),
                         ["| A | C |", "| --- | --- |", "| 1 |  |", "| 2 | x |"])

    def test_empty(self):
        self.assertIn("\n\nNo arguments.\n\nNo outputs.", section("bare_f"))

    def test_class(self):
        def quote(head):
            (module,) = describe("/repo/src/fundamentals/m.nfmod", "nodeflight-modules version=2\n"
                                 'module m {\n doc "M. More."\n' + head + "}\n")
            return moddoc.class_text(module), moddoc.summary(module)

        self.assertEqual(quote(""), ("", "M."))
        self.assertEqual(quote("class dangerous\n"), ("> Class `dangerous`.", "**Dangerous.** M."))
        self.assertEqual(quote('warning "Starts."\n'), ("> **Warning:** Starts.", "M."))
        self.assertEqual(quote('class dangerous\nwarning "Starts."\n'),
                         ("> **Warning** (class `dangerous`): Starts.", "**Dangerous.** M."))

    def test_list(self):
        for least, line in ((0, "[<in>...]"), (1, "<in>...")):
            (module,) = describe("/repo/src/fundamentals/m.nfmod", "nodeflight-modules version=2\nmodule m {\n doc \"M.\"\n"
                                 f" arg in kind=link type=bool list={least} {{\n doc \"I.\"\n }}\n}}\n")
            text = "\n".join(moddoc.module_chapter(module, UNITS, "ref.md"))
            self.assertIn(f"\nmod <name> m {line}\n", text)
            self.assertIn(f"| Argument | Takes | Description |\n| --- | --- | --- |\n"
                          f"| `in` | Link `bool`, {least} or more | I. |\n", text)

    def test_columns(self):
        # Every row of a table has the columns of its header
        text = section("every_f")
        for block in text.split("\n\n"):
            lines = block.split("\n")
            if not lines[0].startswith("| "):
                continue
            counts = {line.replace("\\|", "").count("|") for line in lines}
            self.assertEqual(len(counts), 1, block)

    def test_list_of_modules(self):
        usb = describe("/repo/src/management/usb/usb_msc.nfmod", "nodeflight-modules version=1\n"
                       'module usb_msc {\n doc "Exports a disk. More."\n}\n')
        out = "\n".join(moddoc.modules_section([("m/calc.md", "Calculation", modules()), ("usb.md", "USB", usb)]))
        self.assertEqual(out, "### Calculation\n\nUsage and chapters: [Calculation](m/calc.md)\n\n"
                         "| Module | Summary |\n| --- | --- |\n"
                         "| [`bare_f`](m/calc.md#module-bare_f) | Has nothing. |\n"
                         "| [`every_f`](m/calc.md#module-every_f) | Takes every kind of argument. |\n\n"
                         "### USB\n\nUsage and chapters: [USB](usb.md)\n\n"
                         "| Module | Summary |\n| --- | --- |\n"
                         "| [`usb_msc`](usb.md#module-usb_msc) | Exports a disk. |")

    def test_first_sentence(self):
        self.assertEqual(moddoc.first_sentence("One. Two."), "One.")
        self.assertEqual(moddoc.first_sentence("Pulses of 1.5 ms. Two."), "Pulses of 1.5 ms.")
        self.assertEqual(moddoc.first_sentence("Gives `mod a. b` here. Two."), "Gives `mod a. b` here.")
        self.assertEqual(moddoc.first_sentence("No end"), "No end")

    def test_category(self):
        self.assertEqual(moddoc.category("/repo/src/fundamentals/signal/print.nfmod", ROOT), "signal")
        self.assertEqual(moddoc.category("/repo/src/management/usb/usb_msc.nfmod", ROOT), "usb")
        for path in ("/repo/other/m.nfmod", "/repo/src/m.nfmod"):
            with self.subTest(path=path):
                with self.assertRaises(moddoc.ModdocError) as cm:
                    moddoc.category(path, ROOT)
                self.assertIn(f"[moddoc error]: {path}: Invalid location, expected a directory below /repo/src",
                              str(cm.exception))

    def test_duplicate(self):
        other = describe("/repo/src/fundamentals/b/other.nfmod", EVERY_KIND)
        with self.assertRaises(moddoc.ModdocError) as cm:
            moddoc.by_category(modules() + other, ROOT)
        self.assertIn("[moddoc error]: /repo/src/fundamentals/b/other.nfmod:3: Duplicate module every_f, "
                      "also /repo/src/fundamentals/math/every.nfmod", str(cm.exception))


TEMPLATE = "# Title\n\nText.\n\n<!-- moddoc: units -->\n\n## Modules\n\n<!-- moddoc: modules -->\n"


class Markers(unittest.TestCase):
    SECTIONS = {"units": ["U"], "chapters math": ["M1", "M2"]}

    def test_replaced(self):
        template = TEMPLATE.replace("modules -->", "chapters math -->")
        out = moddoc.fill("docs/r.md", template, self.SECTIONS, "docs/r.md")
        self.assertEqual(out, "# Title\n\n<!-- Generated by builddef/lib/moddesc/moddoc.py from docs/r.md. Do not "
                         "edit. -->\n\nText.\n\nU\n\n## Modules\n\nM1\nM2\n")
        self.assertEqual(moddoc.fill("docs/r.md", "# Title\n", self.SECTIONS, "docs/r.md"), "# Title\n")

    def test_rejected(self):
        cases = {
            "<!-- moddoc: units -->\n\n<!-- moddoc: units -->\n":
                "[moddoc error]: docs/r.md:3: Duplicate marker <!-- moddoc: units -->, also line 1",
            "<!-- moddoc: chapters usb -->\n":
                "[moddoc error]: docs/r.md:1: Unknown marker <!-- moddoc: chapters usb -->, expected one of units, "
                "chapters math",
        }
        for text, message in cases.items():
            with self.subTest(message=message):
                with self.assertRaises(moddoc.ModdocError) as cm:
                    moddoc.fill("docs/r.md", text, self.SECTIONS, "docs/r.md")
                self.assertIn(message, str(cm.exception))


class Files(unittest.TestCase):
    FILES = ["index.md", "ref.md", "mod/calc.md"]

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        for rel, text in {
            "docs/index.md": "# Index\n",
            "docs/ref.md": TEMPLATE,
            "docs/mod/calc.md": "# Calculation\n\n<!-- moddoc: chapters math -->\n",
            "docs/docs.pbb": "{}\n",
            "src/core/units.nfunits": "nodeflight-units version=1\nunit time symbol=\"s\" {\n doc \"Time.\"\n}\n",
            "src/fundamentals/math/every.nfmod": EVERY_KIND.replace("angle", "time"),
        }.items():
            path = os.path.join(self.root, rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "w", encoding="utf-8") as f:
                f.write(text)
        self.out = os.path.join(self.root, "out", "docs")

    def tearDown(self):
        self.tmp.cleanup()

    def run_docs(self, files, kdl=None):
        kdl = kdl or [os.path.join(self.root, "src/fundamentals/math/every.nfmod")]
        moddoc.cmd_docs(argparse.Namespace(
            units=os.path.join(self.root, "src/core/units.nfunits"), root=self.root, src=os.path.join(self.root, "docs"),
            dir=self.out, reference="ref.md", files=files, kdl=kdl))

    def test_docs(self):
        os.makedirs(self.out)
        with open(os.path.join(self.out, "stale.md"), "w") as f:
            f.write("old")
        every = os.path.join(self.root, "src/fundamentals/math/every.nfmod")
        # A description given twice, as by two targets, is read once
        self.run_docs(self.FILES, [every, every])
        self.assertEqual(sorted(os.listdir(self.out)), ["index.md", "mod", "ref.md"])
        with open(os.path.join(self.out, "index.md")) as f:
            self.assertEqual(f.read(), "# Index\n")
        with open(os.path.join(self.out, "ref.md"), encoding="utf-8") as f:
            text = f.read()
        self.assertIn('| <a id="unit-time"></a>`time` | s | Time. |', text)
        self.assertIn("| [`every_f`](mod/calc.md#module-every_f) | Takes every kind of argument. |", text)
        self.assertIn("from docs/ref.md. Do not edit.", text)
        with open(os.path.join(self.out, "mod", "calc.md"), encoding="utf-8") as f:
            text = f.read()
        self.assertIn('### <a id="module-every_f"></a>`every_f`', text)
        self.assertIn("1/[time](../ref.md#unit-time)", text)
        self.assertIn("from docs/mod/calc.md. Do not edit.", text)
        # Unchanged content leaves the files untouched, for restat
        mtime = os.stat(os.path.join(self.out, "ref.md")).st_mtime_ns
        self.run_docs(self.FILES)
        self.assertEqual(os.stat(os.path.join(self.out, "ref.md")).st_mtime_ns, mtime)

    def test_rejected(self):
        docs = os.path.join(self.root, "docs")
        cases = {
            f"[moddoc error]: {docs}/index.md: Missing from the list of files of the documentation": ["ref.md", "mod/calc.md"],
            f"[moddoc error]: {docs}/ref.md: Missing from the list of files of the documentation": ["index.md", "mod/calc.md"],
        }
        for message, files in cases.items():
            with self.subTest(message=message):
                with self.assertRaises(moddoc.ModdocError) as cm:
                    self.run_docs(files)
                self.assertIn(message, str(cm.exception))
        self.assertFalse(os.path.exists(self.out))

    def test_rejected_markers(self):
        docs = os.path.join(self.root, "docs")
        chapters = "<!-- moddoc: chapters math -->"
        cases = [
            ("mod/calc.md", "# C\n", f"{docs}: Missing marker {chapters}"),
            ("index.md", f"# Index\n{chapters}\n", f"{docs}/mod/calc.md:3: Duplicate marker {chapters}, also "
             f"{docs}/index.md:2"),
            ("mod/calc.md", f"{chapters}\n", f"{docs}/mod/calc.md:1: Missing title"),
            ("ref.md", "# R\n<!-- moddoc: units -->\n", f"{docs}/ref.md: Missing marker <!-- moddoc: modules -->"),
        ]
        for name, text, message in cases:
            with self.subTest(message=message):
                path = os.path.join(docs, name)
                with open(path, encoding="utf-8") as f:
                    before = f.read()
                with open(path, "w", encoding="utf-8") as f:
                    f.write(text)
                with self.assertRaises(moddoc.ModdocError) as cm:
                    self.run_docs(self.FILES)
                self.assertIn(f"[moddoc error]: {message}", str(cm.exception))
                with open(path, "w", encoding="utf-8") as f:
                    f.write(before)


if __name__ == "__main__":
    unittest.main()
